#include "sys.hpp"
#include "nacp_titles.hpp"
#include <unordered_set>
#include "haptics.hpp"
#include "theme.hpp"
#include "ports.hpp"
#include "bt_audio.hpp"
#include "i18n.hpp"
#include <thread>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <functional>
#include <memory>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <dirent.h>
#include <strings.h>
#include "homeswitch.h"
#include <sys/stat.h>
#include <sys/stat.h>
#include <cctype>
#include <cstdarg>
#include <algorithm>
#include <malloc.h>
#include "homeipc.hpp"
#include "uiport.hpp"
#include "logfile.hpp"

namespace sys {
// обмін з ядром onyxcore (реалізація — нижче, біля game)
static std::vector<homeipc::Msg> g_inbox;
static u64 g_flags = 0, g_arg = 0;
static bool g_quit = false;
static void ipcDrain();
static bool waitReply(u64& out, u64 ms);
static void homeStart();

static bool okNs, okPdm, okAcc, okPsm, okSetsys, okSpl, okBpc, okCaps, okSet, okSetcal;
static std::atomic<bool> okNifm{ false };                // мережа з'являється трохи згодом: див. statusLoop

static Event recordsEvent{}, cardFailure{}, cardUpdate{};

// Картридж питаємо не в головному циклі, а у фоновому потоці — і лише коли система сповістила про зміну
// (та раз на старті). Після сну з призупиненою грою nsIsGameCardInserted може довго не повертатися:
// коли його кликали щосекунди з головного циклу, на ньому зависало все меню (екран блокування після сну).
static std::atomic<int> g_card{ -1 };                    // -1 — ще не знаємо, 0 — немає, 1 — вставлено
static std::atomic<bool> g_cardQuit{ false };
static UEvent g_quitEv;                                  // закриваємось: будить фонові потоки одразу, а не за їхнім тайм-аутом
static Thread g_cardThread;
static void cardLoop(void*) {
    bool ask = true;
    while (!g_cardQuit.load(std::memory_order_relaxed)) {
        if (ask) {
            bool in = false;
            if (R_SUCCEEDED(nsIsGameCardInserted(&in))) g_card.store(in ? 1 : 0, std::memory_order_relaxed);
            ask = false;
        }
        s32 idx = 0;
        if (!eventActive(&cardUpdate)) { waitSingle(waiterForUEvent(&g_quitEv), 2'000'000'000ULL); ask = true; }   // без події — раз на 2 с
        else if (R_SUCCEEDED(waitMulti(&idx, UINT64_MAX, waiterForUEvent(&g_quitEv), waiterForEvent(&cardUpdate))) && idx == 1) { eventClear(&cardUpdate); ask = true; }
    }
}
static void startCardWatch() {
    if (R_SUCCEEDED(threadCreate(&g_cardThread, cardLoop, nullptr, nullptr, 0x4000, 0x3B, -2))) {
        if (R_SUCCEEDED(threadStart(&g_cardThread))) return;
        threadClose(&g_cardThread);
    }
    log("card watch: thread failed");
}

// Заряд і мережа для рядка статусу — так само у фоновому потоці (раз на секунду): після сну з призупиненою грою
// служби psm / nifm якийсь час не відповідають, і запит з головного циклу зупиняв усе меню.
static Mutex g_statMx;
static Power g_statPower;
static Net g_statNet;
static std::atomic<bool> g_statQuit{ false };
static Thread g_statThread;
// Колір рамки для onyxoverlay: пише фоновий потік. З «кольором від гри» він міняється майже на кожен рух по ряду,
// а запис на SD у головному потоці — це пропущені кадри.
static std::atomic<s64> g_accentWant{ -1 };
static void flushAccent() { const s64 v = g_accentWant.exchange(-1); if (v >= 0) theme::writeAccent(unsigned(v)); }
void saveAccent(unsigned rgb) { g_accentWant = rgb; }
static std::atomic<bool> g_parked{ false };
static UEvent g_unparkEv;                                // меню знову показують: будить потік статусу
static void statusLoop(void*) {
    // Після ввімкнення консолі nifm відповідає аж за 430–470 мс. Меню на неї не чекає: до того мережа — «не підключено».
    okNifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_System));
    if (!okNifm) log("nifm: not available");
    while (!g_statQuit.load(std::memory_order_relaxed)) {
        if (g_parked) {                                      // за грою — спати до показу меню
            flushAccent();
            s32 idx = 0;
            waitMulti(&idx, UINT64_MAX, waiterForUEvent(&g_quitEv), waiterForUEvent(&g_unparkEv));
            continue;
        }
        const Power p = power();
        const Net n = net();
        mutexLock(&g_statMx); g_statPower = p; g_statNet = n; mutexUnlock(&g_statMx);
        flushAccent();
        waitSingle(waiterForUEvent(&g_quitEv), 1'000'000'000ULL);
    }
}
static void startStatusWatch() {
    g_statPower = power();                               // перший знімок одразу
    if (R_SUCCEEDED(threadCreate(&g_statThread, statusLoop, nullptr, nullptr, 0x4000, 0x3B, -2))) {
        if (R_SUCCEEDED(threadStart(&g_statThread))) return;
        threadClose(&g_statThread);
    }
    log("status watch: thread failed");
}
Power powerNow() { mutexLock(&g_statMx); const Power p = g_statPower; mutexUnlock(&g_statMx); return p; }
Net netNow() { mutexLock(&g_statMx); const Net n = g_statNet; mutexUnlock(&g_statMx); return n; }

bool pollLibrary(CardChange& change) {
    change = CardChange::None;
    if (!okNs) return false;
    bool changed = eventActive(&recordsEvent) && R_SUCCEEDED(eventWait(&recordsEvent, 0));
    if (changed && !recordsEvent.autoclear) eventClear(&recordsEvent);
    static int fallback = 0;
    if (!eventActive(&recordsEvent) && ++fallback >= 30) { changed = true; fallback = 0; }
    static int lastCard = -1;
    const int card = g_card.load(std::memory_order_relaxed);
    if (card >= 0) {
        if (lastCard >= 0 && card != lastCard) {
            changed = true;
            change = card ? CardChange::Inserted : CardChange::Removed;
        }
        lastCard = card;
    }
    if (eventActive(&cardFailure) && R_SUCCEEDED(eventWait(&cardFailure, 0))) {
        if (!cardFailure.autoclear) eventClear(&cardFailure);
        log("card mount error: 0x%X",nsGetLastGameCardMountFailureResult());
        change = CardChange::Error;
    }
    return changed;
}

void init() {
    startupMark("");
    ueventCreate(&g_quitEv, false);
    ueventCreate(&g_unparkEv, true);
    okNs     = R_SUCCEEDED(nsInitialize());
    okPdm    = R_SUCCEEDED(pdmqryInitialize());
    okAcc    = R_SUCCEEDED(accountInitialize(AccountServiceType_System));
    okPsm    = R_SUCCEEDED(psmInitialize());
    okSetsys = R_SUCCEEDED(setsysInitialize());
    okSpl    = R_SUCCEEDED(splInitialize());
    okBpc    = R_SUCCEEDED(bpcInitialize());
    okCaps   = R_SUCCEEDED(capsaInitialize());
    okSet    = R_SUCCEEDED(setInitialize());
    okSetcal = R_SUCCEEDED(setcalInitialize());
    if (okNs) {
        nsGetApplicationRecordUpdateSystemEvent(&recordsEvent);
        nsGetGameCardMountFailureEvent(&cardFailure);
        nsGetGameCardUpdateDetectionEvent(&cardUpdate);
        startCardWatch();
    }
    startStatusWatch();
    homeStart();
}

static std::thread loader;
static std::mutex gamesMx;
static std::vector<Game> loaded;
static bool snapshotValid;
static std::atomic<bool> ready{ false };

static std::atomic<bool> g_cancel{ false };            // інтерфейс закривається: сканування ігор і .nro — обірвати
void cancelLoading() { g_cancel = g_cardQuit = g_statQuit = true; ueventSignal(&g_quitEv); }
static void fillStats(Game& g, AccountUid user) {
    if (!okPdm) return;
    PdmPlayStatistics st{};
    // гра, якій профіль не потрібен (Kefir Hub, форвардери): запуски за профілем не рахуються — беремо статистику консолі
    Result rc = accountUidIsValid(&user) && g.startupUser
        ? pdmqryQueryPlayStatisticsByApplicationIdAndUserAccountId(g.id, user, false, &st)
        : pdmqryQueryPlayStatisticsByApplicationId(g.id, false, &st);
    if (R_FAILED(rc)) { g.lastPlayed = 0; g.playMinutes = 0; g.launches = 0; return; }
    g.lastPlayed  = st.total_launches ? st.last_timestamp_user : 0;
    g.playMinutes = st.playtime / 60000000000ULL;
    g.launches    = st.total_launches;
}

void refreshStats(std::vector<Game>& games, AccountUid user) { for (auto& g : games) fillStats(g, user); }

// Колишній кеш логотипів заставки (напис видавця й анімація з гри): заставка їх більше не показує — прибрати теку з SD
static void removeOldLogoCache() {
    const char* dir = "sdmc:/config/onyxshell/logos";
    DIR* d = opendir(dir);
    if (!d) return;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        char p[300]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        remove(p);
    }
    closedir(d);
    rmdir(dir);
}

// Кеш списку ігор на картці: назва, версія, мови, обкладинка — те, що ns віддає повільно (nsGetApplicationControlData,
// десятки мілісекунд на гру). Меню стартує з нуля після кожного HOME і сну; з кешем ns питаємо лише про ігри, чий запис
// змінився (LastUpdated), а решту беремо звідси. Статистику гри (pdm) читаємо завжди — вона швидка й живе.
namespace gamecache {
constexpr const char* kPath = "sdmc:/config/onyxshell/cache/games.bin";
constexpr char kMagic[] = "OGC2";   // OGC1 міг зберегти нерозпаковану назву (NACP нового формату) — такий файл не беремо
struct Entry { u64 updated = 0; std::string name, version; u32 languages = 0; u8 startupUser = 0; std::vector<u8> jpg; };

// У порядку файла (так їх записав останній повний список)
std::vector<std::pair<u64, Entry>> read() {
    std::vector<std::pair<u64, Entry>> out;
    FILE* f = fopen(kPath, "rb");
    if (!f) return out;
    char magic[4]; u32 n = 0;
    auto rd = [&](void* p, size_t k) { return fread(p, 1, k, f) == k; };
    auto rdStr = [&](std::string& s) { u16 len = 0; if (!rd(&len, 2)) return false; s.resize(len); return !len || rd(s.data(), len); };
    if (rd(magic, 4) && !memcmp(magic, kMagic, 4) && rd(&n, 4) && n < 4096)
        for (u32 i = 0; i < n; i++) {
            u64 id = 0; Entry e; u32 jpg = 0;
            if (!rd(&id, 8) || !rd(&e.updated, 8) || !rd(&e.languages, 4) || !rd(&e.startupUser, 1) || !rdStr(e.name) || !rdStr(e.version)
                || !rd(&jpg, 4) || jpg > (1u << 20)) { out.clear(); break; }
            e.jpg.resize(jpg);
            if (jpg && !rd(e.jpg.data(), jpg)) { out.clear(); break; }
            out.emplace_back(id, std::move(e));
        }
    fclose(f);
    return out;
}

void write(const std::unordered_map<u64, Entry>& all, const std::vector<u64>& ids) {
    mkdir("sdmc:/config/onyxshell/cache", 0777);
    const std::string tmp = std::string(kPath) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    bool ok = true;
    auto wr = [&](const void* p, size_t k) { ok = ok && fwrite(p, 1, k, f) == k; };
    auto wrStr = [&](const std::string& s) { const u16 len = u16(std::min<size_t>(s.size(), 0xFFFF)); wr(&len, 2); wr(s.data(), len); };
    u32 n = 0;
    for (u64 id : ids) n += all.count(id);
    wr(kMagic, 4); wr(&n, 4);
    for (u64 id : ids) {
        const auto it = all.find(id);
        if (it == all.end()) continue;
        const Entry& e = it->second; const u32 jpg = u32(e.jpg.size());
        wr(&id, 8); wr(&e.updated, 8); wr(&e.languages, 4); wr(&e.startupUser, 1); wrStr(e.name); wrStr(e.version); wr(&jpg, 4); wr(e.jpg.data(), jpg);
    }
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(kPath); rename(tmp.c_str(), kPath); } else remove(tmp.c_str());
}
}

// Файл кешу читаємо з картки раз за життя меню: першим його просить cachedGames (до першого кадру), потім ним
// користується фоновий список — уже з пам'яті. Доступ лише послідовний: список стартує після cachedGames.
static std::unordered_map<u64, gamecache::Entry> g_disk;
static std::vector<u64> g_diskOrder;                      // порядок у файлі — так ігри стояли в останньому повному списку
static bool g_diskRead = false;
static void readDisk() {
    if (g_diskRead) return;
    g_diskRead = true;
    for (auto& [id, e] : gamecache::read()) { g_diskOrder.push_back(id); g_disk[id] = std::move(e); }
}

std::vector<Game> cachedGames() {
    readDisk();
    std::vector<Game> out;
    out.reserve(g_diskOrder.size());
    for (u64 id : g_diskOrder) {
        const gamecache::Entry& e = g_disk[id];
        Game g; g.id = id; g.recordTime = e.updated; g.name = e.name; g.version = e.version;
        g.languages = e.languages; g.startupUser = e.startupUser; g.iconJpg = e.jpg;
        out.push_back(std::move(g));
    }
    return out;
}

std::string nacpName(NacpStruct& nacp) {
    static_assert(sizeof nacp.lang_data == nacptitles::BLOCK && sizeof(NacpLanguageEntry) == nacptitles::ENTRY);
    if (nacp.titles_data_format == 1) {
        if (!nacptitles::unpack(reinterpret_cast<u8*>(&nacp.lang_data))) return "";
        nacp.titles_data_format = 0;                     // далі це звичайні записи
    }
    NacpLanguageEntry* lang = nullptr;
    return R_SUCCEEDED(nacpGetLanguageEntry(&nacp, &lang)) && lang ? lang->name : "";
}

Game gameInfo(u64 id) {
    Game g;
    g.id = id;
    auto data = std::make_unique<NsApplicationControlData>();
    u64 size = 0;
    if (R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, id, data.get(), sizeof *data, &size)) && size >= sizeof(NacpStruct)) {
        g.name = nacpName(data->nacp);
        g.startupUser = data->nacp.startup_user_account;
    }
    return g;
}

void startLoadingGames(AccountUid user, std::vector<GameStamp> known) {
    if (loader.joinable()) loader.join();
    ready = false;
    loader = std::thread([user,known=std::move(known)] {
        onCore(2);
        std::vector<Game> out;
        bool valid = false;
        if (okNs) {
            static bool attempted=false;
            if (!attempted) {
                attempted=true;
                prepareForwarder();
                restoreKefir();
            }
            u64 card[64]{}; s32 countCard = 0;
            bool inserted = false;
            if (R_SUCCEEDED(nsIsGameCardInserted(&inserted)) && inserted) {
                if (R_FAILED(nsListApplicationIdOnGameCard(card,64,&countCard)) || !countCard) {
                    countCard=0;
                    if (R_SUCCEEDED(nsEnsureGameCardAccess()) &&
                        R_FAILED(nsListApplicationIdOnGameCard(card,64,&countCard))) countCard=0;
                }
            }
            auto data = std::make_unique<NsApplicationControlData>();
            readDisk();                                          // зазвичай уже прочитаний cachedGames
            auto& disk = g_disk;
            bool diskDirty = false;
            std::vector<u64> listed;
            auto append = [&](u64 id, u64 updated, bool onCard) {
                if (id == kAppSlotId && forwarderReady()) return;
                Game g;
                g.id=id; g.recordTime=updated; g.onCard=onCard;
                const bool cached = updated && std::any_of(known.begin(),known.end(),[&](const auto& k){
                    return k.id==id && k.updated==updated;
                });
                const auto hit = updated ? disk.find(id) : disk.end();
                if (hit != disk.end()) g.startupUser = hit->second.startupUser;   // для відомих ігор теж: від нього залежить, чию статистику брати
                if (!cached && hit != disk.end() && hit->second.updated == updated) {   // ns запис не змінювався — з кешу картки
                    const gamecache::Entry& e = hit->second;
                    g.name = e.name; g.version = e.version; g.languages = e.languages; g.startupUser = e.startupUser; g.iconJpg = e.jpg;
                } else if (!cached) {
                    u64 size = 0;
                    if (R_FAILED(nsGetApplicationControlData(NsApplicationControlSource_Storage,id,data.get(),sizeof(*data),&size))
                        || size < sizeof(NacpStruct)) return;
                    g.name = nacpName(data->nacp);
                    if (g.name.empty()) { char b[32]; snprintf(b,sizeof b,"%016lX",id); g.name=b; }
                    // A failed verification must not expose the internal title as a game.
                    if (id == kAppSlotId && g.name == "Onyx Box") return;
                    g.version=data->nacp.display_version;
                    g.languages=data->nacp.supported_language_flag;
                    g.startupUser=data->nacp.startup_user_account;
                    size_t iconSize=size-sizeof(NacpStruct);
                    g.iconJpg.assign(data->icon,data->icon+std::min<size_t>(iconSize,sizeof data->icon));
                    if (updated) { disk[id] = { updated, g.name, g.version, g.languages, g.startupUser, g.iconJpg }; diskDirty = true; }
                }
                if (updated) listed.push_back(id);
                fillStats(g,user);
                out.push_back(std::move(g));
            };
            std::vector<NsApplicationRecord> recs(64);
            s32 offset=0, count=0;
            countCard = std::clamp(countCard,0,64);
            for (;;) {
                if (R_FAILED(nsListApplicationRecord(recs.data(),s32(recs.size()),offset,&count))) break;
                if (g_cancel) break;
                if (!count) { valid=true; break; }
                for (int i=0; i<count && !g_cancel; ++i) {
                    const auto& r=recs[i];
                    append(r.application_id,r.last_updated,
                           std::find(card,card+countCard,r.application_id)!=card+countCard);
                }
                offset+=count;
            }
            for (int j=0; j<countCard && !g_cancel; ++j) {
                if (std::none_of(out.begin(),out.end(),[&](const Game& g){return g.id==card[j];}))
                    append(card[j],0,true);
            }
            if (known.empty()) removeOldLogoCache();
            // Кеш картки — лише ігри, що є зараз (видалені випадають); записуємо, коли щось додалось чи зникло
            if (valid && !g_cancel && (diskDirty || listed.size() != disk.size())) {
                const std::unordered_set<u64> now(listed.begin(), listed.end());
                for (auto it = disk.begin(); it != disk.end();) it = now.count(it->first) ? std::next(it) : disk.erase(it);
                gamecache::write(disk, listed);
            }
        }
        std::lock_guard<std::mutex> lk(gamesMx);
        snapshotValid = valid;
        loaded = std::move(out);
        ready = true;
    });
}

bool gamesReady() { return ready; }

std::vector<Game> takeGames(bool& valid) {
    std::lock_guard<std::mutex> lk(gamesMx);
    valid = snapshotValid;
    ready = false;
    return std::move(loaded);
}

Power power() {
    Power p;
    if (!okPsm) { p.percent = 100; return p; }
    u32 pc = 0; PsmChargerType ct = PsmChargerType_Unconnected;
    psmGetBatteryChargePercentage(&pc);
    psmGetChargerType(&ct);
    p.percent = int(pc);
    bool enough = false;
    psmIsEnoughPowerSupplied(&enough);                        // у доку живлення йде через док — тип зарядки може бути «не під'єднано»
    p.charger = ct != PsmChargerType_Unconnected || enough;
    p.charging = p.charger && pc < 100;
    // режим дока: питаємо am напряму (CommonStateGetter, cmd 5 GetOperationMode) — кеш libnx для системного меню може не оновлюватись
    u8 mode = 0;
    if (R_SUCCEEDED(serviceDispatchOut(appletGetServiceSession_CommonStateGetter(), 5, mode))) p.docked = mode == AppletOperationMode_Console;
    else p.docked = appletGetOperationMode() == AppletOperationMode_Console;
    return p;
}

Battery battery() {
    Battery b;
    if (okPsm) {
        double v = 0; PsmChargerType ct{};
        if (R_SUCCEEDED(psmGetRawBatteryChargePercentage(&v))) b.percent = float(v);
        if (R_SUCCEEDED(psmGetBatteryAgePercentage(&v))) b.health = float(v);
        if (R_SUCCEEDED(psmGetChargerType(&ct))) b.charger = int(ct);
        bool enough = false;                                  // у доку тип зарядки може бути «не під'єднано», як і в power()
        if (b.charger == PsmChargerType_Unconnected && R_SUCCEEDED(psmIsEnoughPowerSupplied(&enough)) && enough) b.charger = PsmChargerType_EnoughPower;
    }
    if (R_FAILED(i2cInitialize())) return b;
    I2cSession s;
    if (R_SUCCEEDED(i2cOpenSession(&s, I2cDevice_Max17050))) {
        // Одним списком команд: номер регістра і два байти. Двома окремими викликами між ними встигає psm зі своїм читанням.
        // Множники — для шунта 10 мОм, як у всіх Switch (формули ті самі, що в Kefir Hub)
        bool dead = false;                                    // не відповіла один раз — решту не питаємо, щоб не тримати кадр
        auto read = [&](u8 reg, float k, bool sign = false) {
            const u8 cmd[] = { 0x40, 0x01, reg, 0xC1, 0x02 };
            u16 v = 0;
            for (int i = 0; i < 5 && !dead; i++) {
                if (R_SUCCEEDED(i2csessionExecuteCommandList(&s, &v, sizeof v, cmd, sizeof cmd))) return (sign ? float(s16(v)) : float(v)) * k;
                svcSleepThread(1'000'000);
            }
            dead = true;
            return NAN;
        };
        b.left = read(0x05, .5f); b.full = read(0x10, .5f); b.design = read(0x18, .5f);
        b.cycles = read(0x17, .01f);
        b.current = read(0x0B, .15625f, true);
        b.voltage = read(0x09, .000625f / 8);
        b.temp = read(0x08, 1.f / 256, true);
        const float tte = read(0x11, 1);                     // 5,625 с на одиницю; 0xFFFF — не розряджається
        if (b.current < 0 && tte < 0xFFFF) b.minutes = int(tte * 5.625f / 60);
        i2csessionClose(&s);
    }
    i2cExit();
    return b;
}

Net net() {
    Net n;
    if (!okNifm) return n;
    bool en = true;
    if (R_SUCCEEDED(nifmIsWirelessCommunicationEnabled(&en))) n.wifiEnabled = en;
    n.airplane = !n.wifiEnabled && !bluetoothEnabled();
    NifmInternetConnectionType type; u32 strength = 0; NifmInternetConnectionStatus st;
    if (R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &st))) {
        n.connected = st == NifmInternetConnectionStatus_Connected;
        n.bars = n.connected ? int(std::min<u32>(strength, 3)) : 0;
        if (type == NifmInternetConnectionType_Ethernet && n.connected) n.bars = 3;
    }
    n.headset = !n.airplane && bluetoothEnabled() && btAudioConnected();
    return n;
}

Pads pads() {
    Pads p;
    u32 hh = hidGetNpadStyleSet(HidNpadIdType_Handheld);
    p.handheld = hh & HidNpadStyleTag_NpadHandheld;
    u32 st = hidGetNpadStyleSet(HidNpadIdType_No1);
    HidPowerInfo l{}, r{}, s{};
    if (st & HidNpadStyleTag_NpadJoyDual) {
        hidGetNpadPowerInfoSplit(HidNpadIdType_No1, &l, &r);
        p.left = true; p.right = true;
        p.leftBat = int(l.battery_level); p.rightBat = int(r.battery_level);
    } else if (st & (HidNpadStyleTag_NpadFullKey | HidNpadStyleTag_NpadSystemExt | HidNpadStyleTag_NpadSystem)) {
        hidGetNpadPowerInfoSingle(HidNpadIdType_No1, &s);
        p.pro = true; p.proBat = int(s.battery_level);
    } else if (st & HidNpadStyleTag_NpadJoyLeft) {
        hidGetNpadPowerInfoSingle(HidNpadIdType_No1, &s);
        p.left = true; p.leftBat = int(s.battery_level);
    } else if (st & HidNpadStyleTag_NpadJoyRight) {
        hidGetNpadPowerInfoSingle(HidNpadIdType_No1, &s);
        p.right = true; p.rightBat = int(s.battery_level);
    }
    if (p.handheld) { p.left = p.right = false; }
    return p;
}



bool wifiEnabled() { bool e = true; if (okNifm) nifmIsWirelessCommunicationEnabled(&e); return e; }
bool setWifi(bool on) { return okNifm && R_SUCCEEDED(nifmSetWirelessCommunicationEnabled(on)); }
bool bluetoothEnabled() { bool e = true; if (okSetsys) setsysGetBluetoothEnableFlag(&e); return e; }
void setBluetooth(bool on) { if (okSetsys) setsysSetBluetoothEnableFlag(on); }



std::string firmware() {
    SetSysFirmwareVersion v{};
    if (okSetsys && R_SUCCEEDED(setsysGetFirmwareVersion(&v))) return v.display_version;
    return "—";
}

std::string atmosphere() {
    u64 v = 0;
    if (!okSpl || R_FAILED(splGetConfig(SplConfigItem(65000), &v))) return "—";
    char b[32]; snprintf(b, sizeof b, "%u.%u.%u", unsigned((v >> 56) & 0xFF), unsigned((v >> 48) & 0xFF), unsigned((v >> 40) & 0xFF));
    return b;
}

bool rebootGoesToPayload() { return access("sdmc:/atmosphere/reboot_payload.bin", F_OK) == 0; }

std::vector<User> users() {
    std::vector<User> out;
    if (!okAcc) return out;
    AccountUid uids[ACC_USER_LIST_SIZE]; s32 n = 0;
    if (R_FAILED(accountListAllUsers(uids, ACC_USER_LIST_SIZE, &n))) return out;
    for (s32 i = 0; i < n; i++) {
        User u; u.uid = uids[i];
        AccountProfile prof;
        if (R_SUCCEEDED(accountGetProfile(&prof, uids[i]))) {
            AccountUserData ud; AccountProfileBase base;
            if (R_SUCCEEDED(accountProfileGet(&prof, &ud, &base))) u.name = base.nickname;
            u32 sz = 0;
            if (R_SUCCEEDED(accountProfileGetImageSize(&prof, &sz)) && sz > 0 && sz < 0x100000) {
                u.avatarJpg.resize(sz);
                u32 got = 0;
                if (R_FAILED(accountProfileLoadImage(&prof, u.avatarJpg.data(), sz, &got))) u.avatarJpg.clear();
                else u.avatarJpg.resize(got);
            }
            accountProfileClose(&prof);
        }
        if (u.name.empty()) u.name = T("Гравець");
        out.push_back(std::move(u));
    }
    return out;
}

AccountUid lastUser() {
    AccountUid u{};
    if (okAcc) accountGetLastOpenedUser(&u);
    return u;
}

// ---------- налаштування консолі ----------
std::string deviceName() {
    SetSysDeviceNickName n{};
    if (okSetsys && R_SUCCEEDED(setsysGetDeviceNickname(&n))) return n.nickname;
    return "";
}
void setDeviceName(const std::string& s) {
    if (!okSetsys || s.empty()) return;
    SetSysDeviceNickName n{};
    strncpy(n.nickname, s.c_str(), sizeof n.nickname - 1);
    setsysSetDeviceNickname(&n);
}

// біти SleepSettings::flags: 0 — засинати під час відео, 1 — прокидатися при під'єднанні/від'єднанні живлення
Sleep sleepSettings() {
    Sleep s; SetSysSleepSettings r{};
    if (okSetsys && R_SUCCEEDED(setsysGetSleepSettings(&r))) {
        s.handheld = r.handheld_sleep_plan; s.console = r.console_sleep_plan;
        s.media = r.flags & 1; s.wakeOnPower = r.flags & 2;
    }
    return s;
}
void setSleepSettings(const Sleep& s) {
    if (!okSetsys) return;
    SetSysSleepSettings r{};
    setsysGetSleepSettings(&r);
    r.handheld_sleep_plan = s.handheld; r.console_sleep_plan = s.console;
    r.flags = (r.flags & ~3u) | (s.media ? 1u : 0u) | (s.wakeOnPower ? 2u : 0u);
    setsysSetSleepSettings(&r);
}

bool albumOnSd() { SetSysPrimaryAlbumStorage v = SetSysPrimaryAlbumStorage_SdCard; if (okSetsys) setsysGetPrimaryAlbumStorage(&v); return v == SetSysPrimaryAlbumStorage_SdCard; }
void setAlbumOnSd(bool sd) { if (okSetsys) setsysSetPrimaryAlbumStorage(sd ? SetSysPrimaryAlbumStorage_SdCard : SetSysPrimaryAlbumStorage_Nand); }

// однакова форма для простих прапорців setsys
#define NXS_FLAG(getName, setName, getFn, setFn, def) \
    bool getName() { bool v = def; if (okSetsys) getFn(&v); return v; } \
    void setName(bool on) { if (okSetsys) setFn(on); }
NXS_FLAG(nfcEnabled,   setNfc,          setsysGetNfcEnableFlag,                   setsysSetNfcEnableFlag,                   true)
NXS_FLAG(usb3Enabled,  setUsb3,         setsysGetUsb30EnableFlag,                 setsysSetUsb30EnableFlag,                 false)
NXS_FLAG(autoUpdate,   setAutoUpdate,   setsysGetAutoUpdateEnableFlag,            setsysSetAutoUpdateEnableFlag,            true)
NXS_FLAG(autoDownload, setAutoDownload, setsysGetAutomaticApplicationDownloadFlag, setsysSetAutomaticApplicationDownloadFlag, true)
NXS_FLAG(infoUpload,   setInfoUpload,   setsysGetConsoleInformationUploadFlag,    setsysSetConsoleInformationUploadFlag,    true)

bool skipUserSelect() {
    SetSysAccountSettings a{};
    return okSetsys && R_SUCCEEDED(setsysGetAccountSettings(&a)) && (a.settings.flags & SetSysUserSelectorFlag_SkipsIfSingleUser);
}
void setSkipUserSelect(bool on) {
    SetSysAccountSettings a{};
    if (!okSetsys || R_FAILED(setsysGetAccountSettings(&a))) return;
    if (on) a.settings.flags |= SetSysUserSelectorFlag_SkipsIfSingleUser; else a.settings.flags &= ~u32(SetSysUserSelectorFlag_SkipsIfSingleUser);
    setsysSetAccountSettings(a);
}
#undef NXS_FLAG

std::vector<u64> languages() {
    std::vector<u64> out;
    if (!okSet) return out;
    u64 codes[SetLanguage_Total + 8]; s32 n = 0;
    if (R_SUCCEEDED(setGetAvailableLanguageCodes(&n, codes, sizeof codes / sizeof codes[0]))) out.assign(codes, codes + n);
    return out;
}
u64 language() { u64 c = 0; if (okSet) setGetSystemLanguage(&c); return c; }
void setLanguage(u64 code) { if (okSetsys) setsysSetLanguageCode(code); }

// Назви мов — мовою оболонки
std::string languageName(u64 code) {
    static const char* names[SetLanguage_Total] = {
        "Японська", "Англійська (США)", "Французька", "Німецька", "Італійська", "Іспанська", "Китайська (спрощена)",
        "Корейська", "Нідерландська", "Португальська", "Російська", "Китайська (традиційна)", "Англійська (Британія)",
        "Французька (Канада)", "Іспанська (Латинська Америка)", "Китайська (спрощена)", "Китайська (традиційна)",
        "Португальська (Бразилія)" };
    SetLanguage l;
    if (okSet && R_SUCCEEDED(setMakeLanguage(code, &l)) && l < SetLanguage_Total) {
        return T(names[l]);
    }
    char b[9] = {}; memcpy(b, &code, 8); return b;
}

std::string region() {
    static const char* names[] = { "Японія", "Америка", "Європа", "Австралія", "Гонконг / Тайвань / Корея", "Китай" };
    SetRegion r;
    if (okSet && R_SUCCEEDED(setGetRegionCode(&r)) && int(r) >= 0 && int(r) < 6) return T(names[r]);
    return "—";
}

std::string serial() {
    SetSysSerialNumber s{};
    if (okSetsys && R_SUCCEEDED(setsysGetSerialNumber(&s)) && s.number[0]) return s.number;
    return "—";
}

std::string ssid() {
    if (!okNifm) return "";
    NifmInternetConnectionType type; u32 strength; NifmInternetConnectionStatus st;
    if (R_FAILED(nifmGetInternetConnectionStatus(&type, &strength, &st)) || st != NifmInternetConnectionStatus_Connected) return "";
    if (type == NifmInternetConnectionType_Ethernet) return T("Дротова мережа");
    auto p = std::make_unique<NifmNetworkProfileData>();
    if (R_FAILED(nifmGetCurrentNetworkProfile(p.get()))) return "Wi-Fi";
    std::string s(p->wireless_setting_data.ssid, strnlen(p->wireless_setting_data.ssid, sizeof p->wireless_setting_data.ssid));
    return s.empty() ? "Wi-Fi" : s;
}

std::string ipAddress() {
    u32 a = 0;
    if (!okNifm || R_FAILED(nifmGetCurrentIpAddress(&a)) || !a) return "—";
    char b[20]; snprintf(b, sizeof b, "%u.%u.%u.%u", a & 0xFF, (a >> 8) & 0xFF, (a >> 16) & 0xFF, a >> 24);
    return b;
}

std::string macAddress() {
    SetCalMacAddress m{};
    if (!okSetcal || R_FAILED(setcalGetWirelessLanMacAddress(&m))) return "—";
    char b[24]; snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", m.addr[0], m.addr[1], m.addr[2], m.addr[3], m.addr[4], m.addr[5]);
    return b;
}

// ---------- системні вікна ----------
bool showNetworkSettings() {
    homeipc::Msg msg;
    msg.kind = homeipc::OpenNetwork;
    uiport::toCore(msg);
    g_quit = true;
    return true;
}

bool createUser() {
    // Як з Альбомом: системний аплет спершу явно забирає передній план, інакше вікно виходить позаду й одразу закривається
    const Result fg = appletRequestToGetForeground();
    const Result rc = pselShowUserCreator();
    const Result back = appletRequestToGetForeground();
    log("user creator: 0x%X (foreground before 0x%X, after 0x%X)", rc, fg, back);
    return R_SUCCEEDED(rc);
}
bool editUserName(AccountUid uid) { return R_SUCCEEDED(pselShowUserNicknameEditor(uid)); }
bool editUserIcon(AccountUid uid) { return R_SUCCEEDED(pselShowUserIconEditor(uid)); }

bool updateControllers() {
    HidLaControllerFirmwareUpdateArg arg{};
    return R_SUCCEEDED(hidLaShowControllerFirmwareUpdateForSystem(&arg, HidLaControllerSupportCaller_System));
}

bool showAmiibo(Amiibo what) {
    NfpLaAmiiboSettingsStartParam p{};
    NfcDeviceHandle h{};
    Result rc;
    switch (what) {
    case AmiiboOwner:   rc = nfpLaStartNicknameAndOwnerSettings(&p, nullptr, nullptr, nullptr, &h, nullptr, nullptr); break;
    case AmiiboErase:   rc = nfpLaStartGameDataEraser(&p, nullptr, nullptr, &h); break;
    case AmiiboRestore: rc = nfpLaStartRestorer(&p, nullptr, nullptr, &h); break;
    default:            rc = nfpLaStartFormatter(&p, nullptr, &h); break;
    }
    log("amiibo %d: 0x%X", int(what), rc);
    return R_SUCCEEDED(rc);
}

// ---------- сумісність з утилітами ----------
static const struct { const char* n; u64 k; } KEYS[] = {
    { "A", HidNpadButton_A }, { "B", HidNpadButton_B }, { "X", HidNpadButton_X }, { "Y", HidNpadButton_Y },
    { "LS", HidNpadButton_StickL }, { "RS", HidNpadButton_StickR }, { "L", HidNpadButton_L }, { "R", HidNpadButton_R },
    { "ZL", HidNpadButton_ZL }, { "ZR", HidNpadButton_ZR }, { "PLUS", HidNpadButton_Plus }, { "MINUS", HidNpadButton_Minus },
    { "DLEFT", HidNpadButton_Left }, { "DUP", HidNpadButton_Up }, { "DRIGHT", HidNpadButton_Right }, { "DDOWN", HidNpadButton_Down },
    { "SL", HidNpadButton_AnySL }, { "SR", HidNpadButton_AnySR } };

static u64 parseKey(std::string s) {
    for (auto& c : s) c = toupper((unsigned char)c);
    for (auto& k : KEYS) if (s == k.n) return k.k;
    return 0;
}

std::string keyName(u64 key) {
    std::string out;
    for (auto& k : KEYS) if (key & k.k) { if (!out.empty()) out += "+"; out += k.n; key &= ~k.k; }
    return out;
}

// значення ключа з ini: секція може бути порожньою — тоді перший збіг у файлі
static std::string iniValue(const char* path, const char* section, const char* key) {
    FILE* f = fopen(path, "r");
    if (!f) return "";
    char line[512]; std::string cur, out; bool found = false;
    while (!found && fgets(line, sizeof line, f)) {
        std::string l = line;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') { cur = l.substr(1, l.find(']') - 1); continue; }
        size_t eq = l.find('=');
        if (eq == std::string::npos || (section[0] && cur != section)) continue;
        std::string k = l.substr(0, eq);
        while (!k.empty() && k.back() == ' ') k.pop_back();
        if (k == key) { out = l.substr(eq + 1); while (!out.empty() && out[0] == ' ') out.erase(0, 1); found = true; }
    }
    fclose(f);
    return out;
}

u64 overlayCombo() {
    std::string c = iniValue("sdmc:/config/ultrahand/config.ini", "ultrahand", "key_combo");
    if (c.empty()) c = iniValue("sdmc:/config/tesla/config.ini", "tesla", "key_combo");
    if (c.empty()) return 0;
    u64 mask = 0; size_t p = 0;
    while (p <= c.size()) { size_t e = c.find('+', p); if (e == std::string::npos) e = c.size(); mask |= parseKey(c.substr(p, e - p)); p = e + 1; }
    return mask;
}

HblKey hblKey() {
    HblKey h;
    std::string v = iniValue("sdmc:/atmosphere/config/override_config.ini", "hbl_config", "override_key");
    if (v.empty()) v = "!R";                              // типове значення Atmosphère
    bool inv = v[0] == '!';
    h.key = parseKey(inv ? v.substr(1) : v);
    h.needHeld = !inv && h.key;                           // без «!» — hbmenu лише з утриманою кнопкою
    return h;
}

// libnx при старті резервує під купу всю доступну процесу пам'ять, тож UsedMemorySize показує резерв, а не споживання.
// Реальне споживання — з malloc: uordblks зайнято зараз, arena — до скількох купа доростала (назад вона не зменшується).

// ---------- яке HOME-меню запускається ----------
// Меню, системний оверлей і onyxloader перемикаються разом (homeswitch.h), інакше після «оригінального меню»
// лишається наш оверлей, а редактор Mii — зайнятий.
Home homeState() {
    const int st = homeswState();
    return st == 1 ? Home::Shell : st == 0 ? Home::Original : Home::NotInstalled;
}

bool useOriginalHome() {
    const bool ok = homeswSet(0);
    log("use original HOME (menu, overlay, loader): %d", int(ok));
    return ok;
}

bool useShellHome() {
    const bool ok = homeswSet(1);
    log("use onyxshell HOME (menu, overlay, loader): %d", int(ok));
    return ok;
}

std::string operationError(const char* stage, Result rc) {
    if (!rc) return T(stage);
    if (R_MODULE(rc)==Module_Kernel) {
        switch (R_DESCRIPTION(rc)) {
            case KernelError_OutOfMemory: stage="Недостатньо оперативної пам’яті"; break;
            case KernelError_OutOfResource:
            case KernelError_OutOfHandles:
            case KernelError_OutOfSessions: stage="Вичерпано системні ресурси"; break;
        }
    }
    return i18n::fmt("%s · %04u-%04u",T(stage),2000u+R_MODULE(rc),R_DESCRIPTION(rc));
}

std::string deleteGame(u64 id) {
    if (!okNs) return T("Служба керування іграми недоступна");
    Result rc=nsDeleteApplicationCompletely(id);
    log("delete %016lX: 0x%X",id,rc);
    NsApplicationRecord page[64];
    for (int attempt=0;attempt<3;++attempt) {
        if (attempt) svcSleepThread(60000000);
        for (s32 offset=0;;) {
            s32 count=0;
            Result check=nsListApplicationRecord(page,64,offset,&count);
            if (R_FAILED(check) || count<0 || count>64)
                return operationError("Не вдалося перевірити видалення",check);
            if (!count) return {};
            if (std::any_of(page,page+count,[id](auto& r){return r.application_id==id;})) break;
            offset+=count;
        }
    }
    return operationError("Гра залишилась у бібліотеці",rc);
}

void reboot() { if (okBpc) bpcRebootSystem(); }
void shutdown() { if (okBpc) bpcShutdownSystem(); }

bool keyboard(std::string& inout, const char* guide) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return false;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetGuideText(&kbd, guide);
    swkbdConfigSetInitialText(&kbd, inout.c_str());
    char out[256] = {};
    Result rc = swkbdShow(&kbd, out, sizeof out);
    swkbdClose(&kbd);
    if (R_FAILED(rc)) return false;
    inout = out;
    return true;
}

// Системні вікна: у HOME-меню — їхні варіанти «для системи», звичайні (як для гри) там зависають або не працюють
Result showControllers() {
    HidLaControllerSupportArg arg;
    hidLaCreateControllerSupportArg(&arg);
    HidLaControllerSupportResultInfo res;
    Result rc = hidLaShowControllerSupportForSystem(&res, &arg, true);   // як у uLaunch; «ігровий» варіант закривається сам (0x5D59)
    log("controllers: 0x%X", rc);
    return rc;
}

Result showAlbum() {
    // Меню живе в ядрі, тож Альбом відкривається звідси, як контролери: ядро й присипляння меню не потрібні.
    // Доступ до знімків Альбом бере сам — на час вікна віддаємо наш.
    if (okCaps) { capsaExit(); okCaps = false; }
    {   // скільки пам'яті пулу програм (меню, оверлей, системні вікна) вільно на момент відкриття — Альбому треба ~242 МБ
        u64 total = 0, used = 0, self = 0;
        svcGetSystemInfo(&total, 0, INVALID_HANDLE, PhysicalMemorySystemInfo_Applet);
        svcGetSystemInfo(&used, 1, INVALID_HANDLE, PhysicalMemorySystemInfo_Applet);
        svcGetInfo(&self, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        log("album: applet pool %lu MB, used %lu MB, free %lu MB; we hold %lu MB",
            (unsigned long)(total >> 20), (unsigned long)(used >> 20), (unsigned long)((total - used) >> 20), (unsigned long)(self >> 20));
    }
    // Як у SwitchU: системний аплет спершу явно забирає передній план, інакше вікно, яке він запускає, може лишитись позаду
    const Result fg = appletRequestToGetForeground();
    const Result rc = albumLaShowAllAlbumFilesForHomeMenu();
    const Result back = appletRequestToGetForeground();      // і повертає його собі після закриття
    log("album: 0x%X (foreground before 0x%X, after 0x%X)", rc, fg, back);
    okCaps = R_SUCCEEDED(capsaInitialize());
    return rc;
}

// ---------- системні вікна й HOME ----------
// libnx чекає на кожне системне вікно, питаючи appletHolderCheckFinished (клавіатура — у власному циклі),
// а наприкінці викликає appletHolderJoin. Обидві підміняє компоновщик (-Wl,--wrap): на кожне «вікно вже закрилось?»
// ми слухаємо систему і по HOME просимо вікно закритися (як стандартне меню й uLaunch, таймаут 15 с).
static std::function<bool()> g_pump;
static std::function<void()> g_appletOpened, g_appletClosed;
static AppletHolder* g_asked = nullptr;               // вікно, яке вже попросили закритися
void setAppletPump(std::function<bool()> pump) { g_pump = std::move(pump); }
void setAppletHooks(std::function<void()> opened, std::function<void()> closed) { g_appletOpened = std::move(opened); g_appletClosed = std::move(closed); }

// Кожне системне вікно меню створюється тут і закривається в appletHolderClose (libnx кличе його після кожного вдалого
// створення) — одна пара хуків на всі вікна (контролери, клавіатура, вибір профілю).
extern "C" Result __real_appletCreateLibraryApplet(AppletHolder* h, AppletId id, LibAppletMode mode);
extern "C" Result __wrap_appletCreateLibraryApplet(AppletHolder* h, AppletId id, LibAppletMode mode) {
    // Системні вікна показують позаду себе кадр того, хто їх відкрив; без нього Альбом ~30 с чекав і падав
    const Result cap = appletUpdateCallerAppletCaptureImage();
    log("applet %d: caller capture 0x%X", int(id), cap);
    Result rc = __real_appletCreateLibraryApplet(h, id, mode);
    log("applet %d: create 0x%X", int(id), rc);
    if (R_FAILED(rc) || !uiport::onUiThread()) return rc;   // вікна самого ядра меню не стосуються (так само й нижче)
    waiting("system applet");                              // меню чекає, поки вікно відкрите — це не зупинка
    if (g_appletOpened) g_appletOpened();
    return rc;
}

extern "C" void __real_appletHolderClose(AppletHolder* h);
extern "C" void __wrap_appletHolderClose(AppletHolder* h) {
    __real_appletHolderClose(h);
    if (uiport::onUiThread() && g_appletClosed) g_appletClosed();
}

extern "C" bool __real_appletHolderCheckFinished(AppletHolder* h);
extern "C" bool __wrap_appletHolderCheckFinished(AppletHolder* h) {
    bool done = __real_appletHolderCheckFinished(h);
    if (!uiport::onUiThread()) return done;
    if (!done && g_pump && g_asked != h && g_pump()) {
        Result rc = appletHolderRequestExitOrTerminate(h, 15000000000ULL);
        log("HOME while applet open: request exit 0x%X", rc);
        g_asked = h;
    }
    return done;
}

extern "C" void __real_appletHolderJoin(AppletHolder* h);
extern "C" void __wrap_appletHolderJoin(AppletHolder* h) {
    if (!uiport::onUiThread()) { __real_appletHolderJoin(h); return; }
    if (g_pump) while (!appletHolderCheckFinished(h)) svcSleepThread(10000000ULL);   // поки чекаємо — слухаємо HOME
    __real_appletHolderJoin(h);
    if (g_asked == h) g_asked = nullptr;
}

// ---------- вібрація: спільна з onyxoverlay (source/haptics.hpp) ----------
void vibrateTick()  { haptics::tick(); }
void vibratePress() { haptics::press(); }
void vibrateUpdate() { haptics::update(); }

// ---------- журнал і Альбом ----------
void log(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt); logLine("", fmt, ap); va_end(ap);
}


// ---------- HOME-режим під ядром onyxcore: усе, що вміє лише HOME-меню, робить ядро ----------
namespace game {
static u64 curId = 0;
static int exitReason = -1;
static bool exitPending = false;

int start(u64 appId, u8 startupUser, AccountUid uid) {
    if (startupUser && !accountUidIsValid(&uid)) {                 // профіль не вибрано в оболонці — системне вікно вибору
        PselUserSelectionSettings set{};
        set.is_skip_enabled = 1;
        Result rc = pselShowUserSelectorForLauncher(&uid, &set, appId);
        log("user selector: rc=0x%X valid=%d", rc, accountUidIsValid(&uid));
        if (R_FAILED(rc) || !accountUidIsValid(&uid)) return 0;
    }
    homeipc::Msg m; m.kind = homeipc::StartGame; m.a = appId; m.b = uid.uid[0]; m.c = uid.uid[1];
    uiport::toCore(m);
    u64 r = 0;
    if (!waitReply(r, 15000)) { log("start: no reply from core"); return -2; }
    const int res = int(s64(r));
    if (res > 0) { curId = appId; exitPending = false; }   // стартує, коли інтерфейс закриється (подія 1013)
    return res;
}
bool active() { return curId != 0; }
u64 id() { return curId; }
void resume() {                                                     // закриємось за подією 1013, коли екран накрито
    homeipc::Msg m; m.kind = homeipc::ResumeGame;
    uiport::toCore(m);
    log("resume game: asked core");
}
void close() {
    if (!curId) return;
    homeipc::Msg m; m.kind = homeipc::CloseGame; uiport::toCore(m);
    u64 r; waitReply(r, 6000);
    curId = 0; exitPending = false;
}
int poll() {
    ipcDrain();
    if (!exitPending) return -1;
    exitPending = false; curId = 0;
    return exitReason;
}
void onExited(u64 id, u64 reason) { if (id == curId) { exitPending = true; exitReason = int(reason); } }
void setInitial(u64 id) { curId = id; }
} // namespace game

// Перезавантаження / вимкнення — як у стандартного меню: просимо ядро (воно HOME-меню) запустити системну послідовність.
// Ядра немає, воно старе або система відмовила — одразу пряме bpc.
bool powerSequence(bool off) {
    homeipc::Msg m; m.kind = homeipc::Power; m.a = off ? 1 : 0;
    u64 r = 0;
    uiport::toCore(m);
    if (waitReply(r, 1500) && r == 1) { log("power: system %s sequence", off ? "shutdown" : "reboot"); return true; }
    log("power: no system sequence, bpc");
    if (off) shutdown(); else reboot();
    return false;
}

void sleepNow() { homeipc::Msg m; m.kind = homeipc::Sleep; uiport::toCore(m); log("sleep: asked core"); }
// Сторож: головний цикл позначає, де він зараз (stage), окремий потік пише в журнал, якщо позначка стоїть понад 2 с.
static std::atomic<const char*> g_stage{ "" };
static std::atomic<u64> g_stageTick{ 0 };
static Thread g_dog;
// Найдовший крок головного циклу з минулого виклику slowestStage(): кожен stage() закриває попередній крок
static const char* g_slowName = ""; static u64 g_slowTicks = 0;
static UEvent g_movingEv;                             // навмисне чекання скінчилось: будить сторожа
static std::atomic<bool> g_waiting{ false };          // меню навмисно чекає (системне вікно, присипляння) — це не зупинка
void waiting(const char* where) { stage(where); g_waiting = true; }
void stage(const char* where) {
    const bool waited = g_waiting.exchange(false);
    const u64 now = armGetSystemTick(), prev = g_stageTick.load(std::memory_order_relaxed);
    if (prev && now - prev > g_slowTicks) { g_slowTicks = now - prev; g_slowName = g_stage.load(std::memory_order_relaxed); }
    g_stage.store(where, std::memory_order_relaxed); g_stageTick.store(now, std::memory_order_relaxed);
    if (waited) ueventSignal(&g_movingEv);                // після нової позначки: сторож не побачить стару
}
void slowestStage(const char*& name, float& ms) {
    name = g_slowName; ms = float(armTicksToNs(g_slowTicks)) / 1e6f;
    g_slowName = ""; g_slowTicks = 0;
}
static void watchdog(void*) {
    bool stuck = false;
    for (;;) {
        svcSleepThread(100'000'000ULL);
        if (g_waiting) {                                  // навмисно (гра, системне вікно) — спати, поки меню не рушить
            if (stuck) { stuck = false; log("watchdog: main loop moving again"); }
            waitSingle(waiterForUEvent(&g_movingEv), UINT64_MAX);
            continue;
        }
        const u64 at = g_stageTick.load(std::memory_order_relaxed);
        if (!at) continue;
        const u64 ms = armTicksToNs(armGetSystemTick() - at) / 1'000'000ULL;
        if (ms > 2000 && !stuck) { stuck = true; log("watchdog: main loop stuck %lu ms at \"%s\"", (unsigned long)ms, g_stage.load()); }
        else if (ms <= 2000 && stuck) { stuck = false; log("watchdog: main loop moving again"); }
    }
}
// На іншому ядрі процесора й з вищим пріоритетом, ніж головний потік: якщо той крутиться в циклі, а не чекає,
// сторож на тому ж ядрі не отримав би часу (так і було — після сну він мовчав).
void startWatchdog() {
    ueventCreate(&g_movingEv, true);
    for (int core : { 1, 2, -2 }) {
        if (R_FAILED(threadCreate(&g_dog, watchdog, nullptr, nullptr, 0x4000, 0x20, core))) continue;
        if (R_SUCCEEDED(threadStart(&g_dog))) { log("watchdog: core %d", core); return; }
        threadClose(&g_dog);
    }
    log("watchdog: not started");
}

void onCore(int core) { svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core); }   // не дозволено — лишається, де був

static std::string g_marks;
static u64 g_markAt = 0;
void startupMark(const char* step) {
    const u64 now = armGetSystemTick();
    if (g_markAt) {
        char b[64]; snprintf(b, sizeof b, " %s %lu", step, (unsigned long)(armTicksToNs(now - g_markAt) / 1'000'000ULL));
        g_marks += b;
    }
    g_markAt = now;
}
void startupDone() { startupMark("present"); log("startup, ms:%s", g_marks.c_str()); g_marks.clear(); }

// Системний прапорець екрана блокування = наш перемикач: за ним ядро вирішує, чи показати блокування після сну з гри.
void syncLockScreen(bool on) {
    if (!okSetsys) return;
    bool cur = false;
    const Result rg = setsysGetLockScreenFlag(&cur);
    Result rs = 0;
    if (R_FAILED(rg) || cur != on) rs = setsysSetLockScreenFlag(on);
    log("lock screen flag: was %d (0x%X), want %d, set 0x%X", int(cur), rg, int(on), rs);
}

static void ipcDrain() {
    for (homeipc::Msg m; uiport::fromCore(m);) {
        if (m.kind == homeipc::GameExited) { log("core: game %016lX exited, reason %lu", m.a, (unsigned long)m.b); game::onExited(m.a, m.b); }
        else g_inbox.push_back(m);
    }
}

static bool waitReply(u64& out, u64 ms) {
    for (u64 t = 0; t <= ms; t += 10) {
        ipcDrain();
        for (size_t i = 0; i < g_inbox.size(); i++)
            if (g_inbox[i].kind == homeipc::Reply) { out = g_inbox[i].a; g_inbox.erase(g_inbox.begin() + i); return true; }
        svcSleepThread(10000000ULL);
    }
    return false;
}

static void takeInit(const homeipc::Msg& m) {
    g_inbox.clear(); g_quit = false;
    g_flags = m.b; g_arg = m.c; game::setInitial(m.a);
    log("core init: game %016lX, flags %lu", m.a, (unsigned long)m.b);
}
static void homeStart() { takeInit(uiport::waitInit()); }

// Меню завмирає: від цієї миті до показу — жодного кадру, звуку й запиту до служб
void parkUntilShown() {
    g_parked = true;
    if (okCaps) { capsaExit(); okCaps = false; }           // доступ до знімків потрібен самому Альбому
    timeExit();                                            // з'єднань у служби часу мало: без вільного Kefir Hub падав на старті
    uiport::park();
    waiting("parked");                                     // до показу меню стоїть навмисно
    const homeipc::Msg m = uiport::waitInit();
    timeInitialize();
    okCaps = R_SUCCEEDED(capsaInitialize());
    g_parked = false;
    ueventSignal(&g_unparkEv);
    takeInit(m);
}

void homeReady() {
    homeipc::Msg r; r.kind = homeipc::Ready; uiport::toCore(r);
}

u64 homeFlags() { return g_flags; }
u64 homeArg() { return g_arg; }
bool quitRequested() { return g_quit; }
bool popEvent(u32& ev) {
    ipcDrain();
    for (size_t i = 0; i < g_inbox.size(); i++)
        if (g_inbox[i].kind == homeipc::AmEvent) { ev = u32(g_inbox[i].a); g_inbox.erase(g_inbox.begin() + i); return true; }
    return false;
}


} // namespace sys

namespace sys {
// Форвардер — встановлена програма, у romfs якої лежить файл nextNroPath зі шляхом до .nro.

// .nro: розмір програми записаний у заголовку (0x18); за нею — блок ASET: зсув і розмір значка (0x08), NACP (0x18), romfs (0x28).
bool nroAssets(FILE* f, u32& size, u8 (&aset)[0x38]) {
    return fseek(f, 0x18, SEEK_SET) == 0 && fread(&size, 4, 1, f) == 1 && fseek(f, size, SEEK_SET) == 0 &&
           fread(aset, sizeof aset, 1, f) == 1 && memcmp(aset, "ASET", 4) == 0;
}

std::string nroTitle(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return "";
    std::string out;
    u32 size = 0; u8 aset[0x38];
    if (nroAssets(f, size, aset)) {
        u64 off = 0; memcpy(&off, aset + 0x18, 8);
        char name[0x201] = {};
        if (fseek(f, long(size + off), SEEK_SET) == 0 && fread(name, 1, 0x200, f) > 0) out = name;
    }
    fclose(f);
    return out;
}

// Значок (JPEG) і назва з NACP
static bool readNro(const char* path, Nro& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    u32 size = 0; u8 aset[0x38];
    if (nroAssets(f, size, aset)) {
        u64 iconOff = 0, iconSize = 0, nacpOff = 0, nacpSize = 0;
        memcpy(&iconOff, aset + 0x08, 8); memcpy(&iconSize, aset + 0x10, 8);
        memcpy(&nacpOff, aset + 0x18, 8); memcpy(&nacpSize, aset + 0x20, 8);
        if (nacpSize >= 0x3000) {                     // назва — з першого непорожнього мовного запису NACP (0x300 байт кожен)
            constexpr size_t VER = offsetof(NacpStruct, display_version);
            static char nacp[VER + 0x10];
            const size_t got = fseek(f, long(size + nacpOff), SEEK_SET) == 0 ? fread(nacp, 1, std::min<u64>(nacpSize, sizeof nacp), f) : 0;
            if (got >= 0x3000)
                for (int l = 0; l < 16 && out.name.empty(); l++) {
                    const char* e = nacp + l * 0x300;
                    out.name.assign(e, strnlen(e, 0x200));
                    if (!out.name.empty()) out.author.assign(e + 0x200, strnlen(e + 0x200, 0x100));
                }
            if (got == sizeof nacp) out.version.assign(nacp + VER, strnlen(nacp + VER, 0x10));
        }
        if (iconSize > 0 && iconSize < (256u << 10)) {
            out.iconJpg.resize(iconSize);
            if (fseek(f, long(size + iconOff), SEEK_SET) != 0 || fread(out.iconJpg.data(), 1, iconSize, f) != iconSize) out.iconJpg.clear();
        }
        ok = true;
    }
    fclose(f);
    if (!ok && size>=0x80 && out.size>=size) ok=arm32(path);
    if (ok && out.name.empty()) {                     // без NACP — ім'я файла без .nro
        const char* b = strrchr(path, '/'); out.name = b ? b + 1 : path;
        if (out.name.size() > 4) out.name.resize(out.name.size() - 4);
    }
    if (ok && !strcasecmp(out.name.c_str(),"onyxshell")) out.name="Onyx Shell";
    return ok;
}

std::vector<u8> nroIconJpg(const char* path) {
    Nro n; n.size = ~0ull;                            // лише значок; розмір тут не перевіряється
    readNro(path, n);
    return std::move(n.iconJpg);
}

static std::thread nroThread;
static std::mutex nroMx;
static std::vector<Nro> nroList;
static std::atomic<bool> nroReady{ false }, nroBusy{ false };

// Лише звичайні файли на двох рівнях, які читає сканер бібліотеки.
bool canDeleteNro(const Nro& n) {
    const std::string& path = n.path;
    constexpr char root[] = "sdmc:/switch/";
    if (!path.starts_with(root) || path.find_first_of("\\:", sizeof(root)-1) != std::string::npos ||
        path.find('\0') != std::string::npos) return false;
    std::string rel = path.substr(sizeof(root)-1);
    for (char& c : rel) c = char(std::tolower((unsigned char)c));
    if (rel.empty() || rel.front() == '.' || !rel.ends_with(".nro")) return false;
    const size_t slash = rel.find('/');
    if (slash != rel.rfind('/') || slash == 0) return false;
    const auto file = slash == std::string::npos ? rel : rel.substr(slash+1);
    if (file.front() == '.' || rel.starts_with("onyxshell/") || rel.starts_with("kefir/")) return false;
    return file != "onyxshell.nro" && file != "hbmenu.nro" && file != "kefir.nro" &&
           file != "kefirhub.nro" && file != "kefir hub.nro" && n.name != "Kefir Hub";
}

// Якщо сканування вже побачило файл, відкидаємо його зі знімка під час отримання.
static std::vector<std::string> deletedDuringScan;
static std::vector<std::pair<std::string,bool>> starredDuringScan;   // так само зірочки: сканування могло прочитати стару

static std::string starPath(const std::string& nro) {
    const size_t s = nro.rfind('/') + 1;
    return nro.substr(0, s) + "." + nro.substr(s) + ".star";
}

bool starNro(Nro& n, bool on) {
    const std::string p = starPath(n.path);
    if (on) {
        FILE* f = fopen(p.c_str(), "a");
        if (!f) return false;
        fclose(f);
    } else if (unlink(p.c_str()) != 0 && errno != ENOENT) return false;
    n.star = on;
    if (nroBusy || nroReady) starredDuringScan.push_back({ n.path, on });
    return true;
}

bool deleteNro(const Nro& n) {
    if (!canDeleteNro(n)) return false;
    struct stat st{};
    if (stat(n.path.c_str(), &st) || !S_ISREG(st.st_mode) || u64(st.st_size) != n.size) return false;
    if (unlink(n.path.c_str()) != 0) return false;
    unlink(starPath(n.path).c_str());
    if (nroBusy || nroReady) deletedDuringScan.push_back(n.path);
    return true;
}

void startScanNros(const std::vector<Nro>& prev) {
    if (nroBusy || nroReady) return;                  // пошук уже йде або результат ще не забрали
    if (nroThread.joinable()) nroThread.join();
    nroBusy = true;
    std::vector<Nro> old;
    old.reserve(prev.size());
    for (const auto& p : prev) { Nro k; k.path = p.path; k.name = p.name; k.author = p.author; k.version = p.version; k.size = p.size; old.push_back(std::move(k)); }
    nroThread = std::thread([old = std::move(old)]() mutable {
        onCore(2);
        std::vector<Nro> out;
        int reread = 0;
        auto isNro = [](const char* n) { const size_t l = strlen(n); return l > 4 && strcasecmp(n + l - 4, ".nro") == 0 && n[0] != '.'; };
        auto addFile = [&](const std::string& p) {
            if (g_cancel) return;
            struct stat st;
            if (stat(p.c_str(), &st) != 0) return;
            const bool star = access(starPath(p).c_str(), F_OK) == 0;
            for (auto& o : old)                       // не змінився — беремо готове
                if (o.size == u64(st.st_size) && o.path == p) { o.same = true; o.star = star; o.mtime = u64(st.st_mtime); out.push_back(std::move(o)); o.path.clear(); return; }
            Nro r; r.path = p; r.star = star; r.size = u64(st.st_size); r.mtime = u64(st.st_mtime);
            if (readNro(p.c_str(), r)) { out.push_back(std::move(r)); reread++; }
        };
        if (DIR* d = opendir("sdmc:/switch")) {
            while (dirent* e = readdir(d)) {
                if (e->d_name[0] == '.') continue;
                const std::string p = std::string("sdmc:/switch/") + e->d_name;
                if (e->d_type == DT_DIR) {
                    if (DIR* d2 = opendir(p.c_str())) {
                        while (dirent* e2 = readdir(d2)) if (e2->d_type != DT_DIR && isNro(e2->d_name)) addFile(p + "/" + e2->d_name);
                        closedir(d2);
                    }
                } else if (isNro(e->d_name)) addFile(p);
            }
            closedir(d);
        }
        std::sort(out.begin(), out.end(), [](const Nro& a, const Nro& b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; });
        log("homebrew: %d .nro, перечитано %d", int(out.size()), reread);
        std::lock_guard<std::mutex> lk(nroMx);
        nroList = std::move(out);
        nroReady = true; nroBusy = false;
    });
}
bool nrosReady() { return nroReady; }
std::vector<Nro> takeNros() {
    std::lock_guard<std::mutex> lk(nroMx);
    nroReady = false;
    for (const auto& path : deletedDuringScan)
        std::erase_if(nroList, [&](const Nro& n) { return n.path == path; });
    deletedDuringScan.clear();
    for (const auto& [path, on] : starredDuringScan)
        for (auto& n : nroList) if (n.path == path) n.star = on;
    starredDuringScan.clear();
    return std::move(nroList);
}

bool setAppRequest(const std::string& path, bool* slotConflict) {
    static const char* req = "sdmc:/config/onyxshell/launch_app.txt";
    if (path.empty()) { remove(req); return prepareBox(""); }
    if (!path.starts_with("sdmc:/switch/") || path.size()>=512 ||
        path.find_first_of("\r\n\"")!=std::string::npos) return false;
    constexpr auto temp = "sdmc:/config/onyxshell/launch_app.tmp";
    FILE* f = fopen(temp,"wb");
    if (!f) return false;
    bool ok = fprintf(f,"%s\n\"%s\"\n",path.c_str(),path.c_str())>0;
    if (fclose(f) || !ok) { remove(temp); return false; }
    remove(req);
    if (rename(temp,req)) { remove(temp); return false; }
    if (!prepareBox(path)) { if (slotConflict) *slotConflict=true; remove(req); return false; }
    log("app request %s", path.c_str());
    return true;
}

bool launchNro(const char* path) {
    FILE* f = fopen(homeipc::LAUNCH_REQUEST, "w");   // запит для onyxloader; вікно відкриє ядро, коли меню завмре
    if (!f) return false;
    fprintf(f, strchr(path, ' ') ? "%s\n\"%s\"\n" : "%s\n%s\n", path, path);
    fclose(f);
    return true;
}

void openLoader() {
    homeipc::Msg m; m.kind = homeipc::Leaving;       // onyxloader запустить .nro після нас, а потім знову інтерфейс
    uiport::toCore(m);
    g_quit = true;
}

bool deleteProfile(AccountUid uid) {
    // acc:su DeleteUser. Не видаляємо збереження окремими командами файлової системи.
    s32 count=0;
    if (!okAcc || game::active() || !accountUidIsValid(&uid) || R_FAILED(accountGetUserCount(&count))
        || count<2 || !ports::exists("acc:su")) return false;
    Service admin{};
    Result rc=smGetService(&admin,"acc:su");
    if (R_FAILED(rc)) return false;
    rc=serviceDispatchIn(&admin,203,uid);
    u8 exists=1;
    if (R_SUCCEEDED(rc)) rc=serviceDispatchInOut(&admin,1,uid,exists);
    serviceClose(&admin);
    log("DeleteUser: 0x%X, exists=%u",rc,exists);
    return R_SUCCEEDED(rc) && !exists;
}

// Панель, вікно живлення, плашки й передачу показує onyxoverlay — меню лише подає сигнал
bool showOverlay()         { const bool ok = ports::knock(ports::PANEL); log("overlay panel: %d", int(ok)); return ok; }
bool showOverlayPower()    { const bool ok = ports::knock(ports::POWER); log("overlay power: %d", int(ok)); return ok; }
bool showOverlayTransfer() { return ports::knock(ports::TRANSFER); }   // стан — у transfer.txt
} // namespace sys
