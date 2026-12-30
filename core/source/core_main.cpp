// onyxcore — HOME-меню onyxshell. Стоїть на місці qlaunch (системний аплет).
//
// Меню — окремий потік цього ж процесу (source/, запускає uiport::open); шрифти, значки й шейдери воно бере з romfs
// onyxshell.nro на SD. Ядро тримає те, що може лише HOME-меню: кнопки HOME і живлення, сон, ігри, системні вікна.
// Повідомлення системи ядро пересилає меню, команди меню виконує (формат — source/homeipc.hpp, черги — source/uiport.cpp).
//
// Меню не закривається ніколи. Перед грою воно завмирає (App::park: ні кадрів, ні звуку, ні служб часу й знімків) і віддає
// екран; HOME у грі чи вихід із гри показують його знову. Перед важким системним вікном (Альбом) меню ще й повністю віддає
// графіку й її пам'ять системі (gfx::release, source/gfx_arena.cpp) і піднімає її після.
// hbmenu та інші .nro відкриває onyxloader окремим вікном: у слоті редактора Mii, якщо він там лежить, інакше — зареєстрованим
// кодом у слоті Альбому лише на час створення вікна.

#include "../../source/homeswitch.h"
#include "../../source/logfile.hpp"
#include "../../source/lock_card.hpp"
#include <switch.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <unistd.h>
#include <atomic>
#include <sys/stat.h>
#include "homeipc.hpp"
#include "ports.hpp"
#include "uiport.hpp"
#include <vector>
#include <string>

using namespace homeipc;

extern "C" {
u32 __nx_applet_type = AppletType_SystemApplet;
u32 __nx_fs_num_sessions = 3;
TimeServiceType __nx_time_service_type = TimeServiceType_Menu;
void __nx_win_init(void);

extern char* fake_heap_start;
extern char* fake_heap_end;
void __libnx_initheap(void) {
    // Меню живе тут увесь час. Відеопам'ять — не тут, а в графічній ділянці (source/gfx_arena.cpp), яку меню віддає системі
    // перед важким вікном; у купі — лише логіка й стан меню
    void* addr = nullptr; u64 size = 64ull << 20;   // у журналі: зайнято 16–19 МБ; ще до 34 — свій фон (bg_probe.hpp)
    while (R_FAILED(svcSetHeapSize(&addr, size)) && size > (24ull << 20)) size -= 8ull << 20;   // хоч раз; не дали — менше
    fake_heap_start = (char*)addr;
    fake_heap_end = (char*)addr + size;
}

// Лише потрібні служби. Стандартний старт libnx тримав би ще й службу часу (меню відкриває її лише на час показу):
// з'єднань у неї мало, і без вільного Kefir Hub у режимі гри падав на старті (2345-0038, InitFail_Time).
void __appInit(void) {
    if (R_FAILED(smInitialize())) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_SM));
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw)))
            hosversionSet((detectMesosphere() ? BIT(31) : 0) | MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
        setsysExit();
    }
    if (R_FAILED(appletInitialize())) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_AM));
    if (R_FAILED(fsInitialize())) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_FS));
    fsdevMountSdmc();
    hidInitialize();
    __nx_win_init();
}
void __appExit(void) {
    fsdevUnmountAll();
    fsExit();
    appletExit();
    smExit();
}
}

static const char* kGuard = "sdmc:/config/onyxshell/boot_guard";

static void log(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt); logLine("core: ", fmt, ap); va_end(ap);
}

// Сторож (діагностика): якщо головний цикл стоїть понад 2 с, окремий потік пише, на якому кроці. Мовчить і він — зависла вся система.
static std::atomic<const char*> g_stage{ "" };
static std::atomic<u64> g_stageTick{ 0 };
static Thread g_dog;
static void stage(const char* where) { g_stage = where; g_stageTick = armGetSystemTick(); }
static void dogLoop(void*) {
    for (bool stuck = false;;) {
        svcSleepThread(200'000'000ULL);
        const u64 at = g_stageTick;
        const u64 ms = at ? armTicksToNs(armGetSystemTick() - at) / 1'000'000ULL : 0;
        if (ms > 2000 && !stuck) { stuck = true; log("watchdog: core stuck %lu ms at \"%s\"", (unsigned long)ms, g_stage.load()); }
        else if (ms <= 2000 && stuck) { stuck = false; log("watchdog: core moving again"); }
    }
}
// На іншому ядрі процесора й з вищим пріоритетом, як у меню й оверлеї: інакше сторож стоїть разом із тим, за ким стежить
static void startWatchdog() {
    for (int core : { 1, 2, -2 }) {
        if (R_FAILED(threadCreate(&g_dog, dogLoop, nullptr, nullptr, 0x4000, 0x20, core))) continue;
        if (R_SUCCEEDED(threadStart(&g_dog))) { log("watchdog: core %d", core); return; }
        threadClose(&g_dog);
    }
    log("watchdog: not started");
}

// Головний потік — вище за звичайні потоки гри (0x2C): Hades, поки вантажиться, займає процесорне ядро 0 на 12–16 с, і HOME та
// кнопка живлення весь цей час чекали. Потік цей майже весь час спить, грі він не заважає. Потік меню лишається на 0x2C.
static void raisePriority() {
    const Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, 0x20);
    log("main thread priority: 0x%X", rc);
}

static double nowSec() { return double(armTicksToNs(armGetSystemTick()) / 1000000ULL) / 1000.0; }

// ---------- запобіжник: HOME-меню не може завершитися, а збій на старті не має зациклити консоль ----------
[[noreturn]] static void fallBackToStockMenu(const char* why) {
    log("FALLBACK to stock HOME menu: %s", why);
    homeswSet(0);                                          // разом з меню — і наш оверлей та onyxloader (стандартна система цілком)
    if (FILE* f = fopen(kGuard, "w")) { fputs("0", f); fclose(f); }
    if (R_SUCCEEDED(bpcInitialize())) bpcRebootSystem();
    for (;;) svcSleepThread(1000000000ULL);
}

static void bootGuard() {
    int n = 0;
    if (FILE* f = fopen(kGuard, "r")) { if (fscanf(f, "%d", &n) != 1) n = 0; fclose(f); }
    if (n >= 2) fallBackToStockMenu("two failed starts in a row");
    if (FILE* f = fopen(kGuard, "w")) { fprintf(f, "%d", n + 1); fclose(f); }
}

// ---------- гра ----------
static AppletApplication g_app;
static bool g_hasApp = false;
static u64 g_appId = 0;

// Як стандартне меню (і uLaunch): перед запуском переконатися, що в гри є всі збереження, які вона оголосила в NACP.
// Сама гра їх створити не може; без них вона може тихо закритися ще на старті (так поводилась Зельда).
static void ensureSave(u64 app, u64 owner, AccountUid uid, FsSaveDataType type, FsSaveDataSpaceId space, u64 size, u64 journal) {
    if (!size) return;
    FsSaveDataAttribute attr{};
    attr.application_id = app; attr.uid = uid; attr.save_data_type = type; attr.save_data_rank = FsSaveDataRank_Primary;
    FsFileSystem fs;
    if (R_SUCCEEDED(fsOpenSaveDataFileSystem(&fs, space, &attr))) { fsFsClose(&fs); return; }   // уже є
    FsSaveDataCreationInfo info{};
    info.save_data_size = s64(size); info.journal_size = s64(journal); info.available_size = 0x4000;
    info.owner_id = owner; info.save_data_space_id = u8(space);
    FsSaveDataMetaInfo meta{};
    if (type != FsSaveDataType_Bcat) { meta.size = 0x40060; meta.type = FsSaveDataMetaType_Thumbnail; }
    Result rc = fsCreateSaveDataFileSystem(&attr, &info, &meta);
    log("save data type %d for %016lX: created 0x%X (%lu KB)", int(type), (unsigned long)app, rc, (unsigned long)(size >> 10));
}

static void prepareGame(u64 id, AccountUid uid) {
    if (R_FAILED(nsInitialize())) return;
    Result t = nsTouchApplication(id);
    auto* d = (NsApplicationControlData*)malloc(sizeof(NsApplicationControlData));
    u64 sz = 0;
    Result rc = d ? nsGetApplicationControlData(NsApplicationControlSource_Storage, id, d, sizeof *d, &sz) : -1;
    nsExit();
    log("prepare %016lX: touch 0x%X, control 0x%X", (unsigned long)id, t, rc);
    if (R_SUCCEEDED(rc)) {
        const NacpStruct& n = d->nacp;
        if (accountUidIsValid(&uid))
            ensureSave(id, n.save_data_owner_id, uid, FsSaveDataType_Account, FsSaveDataSpaceId_User, n.user_account_save_data_size, n.user_account_save_data_journal_size);
        ensureSave(id, n.save_data_owner_id, {}, FsSaveDataType_Device, FsSaveDataSpaceId_User, n.device_save_data_size, n.device_save_data_journal_size);
        ensureSave(id, n.save_data_owner_id, {}, FsSaveDataType_Temporary, FsSaveDataSpaceId_Temporary, n.temporary_storage_size, 0);
        ensureSave(id, n.save_data_owner_id, {}, FsSaveDataType_Cache, FsSaveDataSpaceId_User, n.cache_storage_size, n.cache_storage_journal_size);
        ensureSave(id, 0x010000000000000CULL, {}, FsSaveDataType_Bcat, FsSaveDataSpaceId_User, n.bcat_delivery_cache_storage_size, 0x200000);
    }
    free(d);
}

// Гра запускається у два кроки: створити (інтерфейс ще на екрані й покаже помилку), а стартувати — коли він закрився.
static bool g_created = false;
static u64 g_createdId = 0;

static int createGame(u64 id, AccountUid uid) {
    prepareGame(id, uid);
    Result rc = appletCreateApplication(&g_app, id);
    log("create app %016lX: 0x%X", id, rc);
    if (R_FAILED(rc)) return -int(0x1000000 | R_VALUE(rc));
    {   // Як стандартне HOME-меню: сказати системі, які профілі грають (від цього залежать права на цифрові ігри).
        // Вибраний профіль — якщо гра його просила; інакше — усі профілі консолі.
        AccountUid uids[ACC_USER_LIST_SIZE] = {};
        s32 n = 0;
        if (accountUidIsValid(&uid)) { uids[0] = uid; n = 1; }
        else if (R_SUCCEEDED(accountInitialize(AccountServiceType_System))) { accountListAllUsers(uids, ACC_USER_LIST_SIZE, &n); accountExit(); }
        rc = appletApplicationSetUsers(&g_app, uids, n, false);
        log("set users (%d): 0x%X", int(n), rc);
    }
    if (accountUidIsValid(&uid)) {   // параметр запуску PreselectedUser (як читає accountGetPreselectedUser у libnx)
        struct { u32 magic; u8 selected; u8 pad[3]; AccountUid uid; u8 unk[0x70]; } pu{};
        pu.magic = 0xC79497CA; pu.selected = 1; pu.uid = uid;
        AppletStorage st;
        if (R_SUCCEEDED(appletCreateStorage(&st, sizeof pu))) {
            appletStorageWrite(&st, 0, &pu, sizeof pu);
            rc = appletApplicationPushLaunchParameter(&g_app, AppletLaunchParameterKind_PreselectedUser, &st);
            log("push preselected user: 0x%X", rc);
        }
    }
    {   // Як стандартне меню: права на гру (цифрові ігри перевіряють права власника). Емулятор Lichii реалізує обидві команди —
        // справжнє меню їх кличе; що саме вони вмикають у системі, достеменно не відомо, тому все — у журнал.
        bool avail = false; u64 rh = 0;
        Result r1 = appletApplicationCheckRightsEnvironmentAvailable(&g_app, &avail);
        Result r2 = appletApplicationGetNsRightsEnvironmentHandle(&g_app, &rh);
        log("rights: available %d (0x%X), environment %016lX (0x%X)", int(avail), r1, (unsigned long)rh, r2);
    }
    g_created = true; g_createdId = id;
    return 1;
}

// Гри більше немає — закрили з меню (closeGame) чи закрилась сама (головний цикл). Усе, що прибираємо після гри, — лише тут.
static bool g_hadApp = false;
static u64 g_requestedId = 0;                              // гра, яку попросила запустити запущена програма
static void forgetGame() {
    g_hadApp = true;
    appletApplicationClose(&g_app);
    g_hasApp = false; g_appId = 0; g_requestedId = 0;
    remove(lockcard::kPath);                               // картка гри на екрані блокування — лише поки гра запущена
}

// Програма просить запустити іншу (Kefir Hub: «Запустити гру», демо → повна версія). Стандартне меню закриває її й
// запускає названу; тут запуск — через меню (з вибором профілю), коли ця закриється.
// Параметр запуску, який міг передати той, хто просить, не переноситься.
static void onLaunchRequest() {
    AppletApplication a;
    u64 id = 0;
    Result rc = appletPopLaunchRequestedApplication(&a);
    if (R_SUCCEEDED(rc)) { rc = appletApplicationGetApplicationId(&a, &id); appletApplicationClose(&a); }
    log("launch request: %016lX (0x%X)", (unsigned long)id, rc);
    if (R_FAILED(rc) || !g_hasApp) return;
    g_requestedId = id;
    appletApplicationRequestExit(&g_app);                  // примусово не завершуємо: Kefir Hub виходить сам і ще пише на SD
}

static void closeGame() {
    if (!g_hasApp) return;
    appletApplicationTerminateAllLibraryApplets(&g_app);
    Result rc = appletApplicationRequestExit(&g_app);
    log("request exit: 0x%X", rc);
    for (int i = 0; i < 150 && !appletApplicationCheckFinished(&g_app); i++) svcSleepThread(20000000ULL);   // до 3 с
    if (!appletApplicationCheckFinished(&g_app)) { rc = appletApplicationTerminate(&g_app); log("terminate: 0x%X", rc); }
    forgetGame();
}

// ---------- вікна: меню, вибір мережі, homebrew ----------
static AppletId g_windowId = AppletId_LibraryAppletMiiEdit;   // яке вікно ядра: мережа чи homebrew (слот редактора Mii)
static AppletHolder g_window;
static bool g_uiOpen = false, g_uiReady = false, g_windowOpen = false, g_windowPending = false;
static double g_uiStartedAt = 0, g_uiExitAskedAt = -1;
static int g_uiQuickFails = 0;
static bool g_front = false;                       // ядро (HOME) на передньому плані — повідомлення 1 / 2
enum After { AfterNothing, AfterStart, AfterResume };
static After g_after = AfterNothing;               // що зробити, коли інтерфейс закриється
static u64 g_noteFlag = 0, g_noteArg = 0;          // про що інтерфейс має сказати після старту (помилка гри)
static bool g_menuWanted = false;                  // чекаємо передній план, щоб запустити інтерфейс
static u64 g_menuFlags = 0;
static double g_menuAt = 0, g_closeAt = 0;
static int g_menuTries = 0;
static bool g_asleep = false, g_wokeByHome = false;   // заснули без інтерфейсу: сон і пробудження веде саме ядро
static bool g_bootMarked = false;
static double g_readyAt = -1;

static void send(const Msg& m) { if (g_uiOpen) uiport::toUi(m); }
static void sendEvent(u64 ev) { Msg m; m.kind = AmEvent; m.a = ev; send(m); }
static void reply(u64 v) { Msg m; m.kind = Reply; m.a = v; send(m); }

// ---------- onyxloader без постійної підміни редактора Mii ----------
// Atmosphère дозволяє на мить віддати системі код для програми («зовнішній код», ldr:shel 65000 / 65001).
// Ядро реєструє onyxloader для слоту Альбому лише на час створення вікна homebrew і саме роздає його файли
// (з config/onyxshell/onyxloader.nsp). Решту часу Альбом — справжній. Що запускати, onyxloader отримує
// як аргументи програми (ldr:shel SetProgramArguments), без файла-запиту.
// Системний завантажувач у такої файлової системи лише відкриває файли й читає їх: обслуговуємо OpenFile, Read, GetSize.
// Слот Альбому — як у uLaunch, OmniLaunch і SwitchU. Справжній Альбом від цього не страждає: система сама прибирає
// зареєстрований код одразу після створення процесу, тож наступне відкриття Альбому — справжнє.
static constexpr u64 kUiSlot = 0x010000000000100DULL;
static volatile bool g_ecsServed = false;   // система справді взяла файли з нашого сервера
static bool g_ecsBroken = false;            // ні — до кінця сесії запускаємо по-старому (onyxloader у слоті редактора Mii)
static const char* kLoaderNsp = "sdmc:/config/onyxshell/onyxloader.nsp";
struct EcsFile { std::string name; u64 off, size; };
static std::vector<u8> g_nsp;
static std::vector<EcsFile> g_nspFiles;
static Thread g_ecsThread;
static bool g_ecsThreadOn = false, g_ldrOk = false;
static Handle g_ecsServer = INVALID_HANDLE;
alignas(16) static u8 g_ecsPtrBuf[0x400];

static bool loadLoaderNsp() {
    g_nsp.clear(); g_nspFiles.clear();
    FILE* f = fopen(kLoaderNsp, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); const long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz > 0x10 && sz < (4 << 20)) { g_nsp.resize(sz); if (fread(g_nsp.data(), 1, sz, f) != size_t(sz)) g_nsp.clear(); }
    fclose(f);
    if (g_nsp.size() < 0x10 || memcmp(g_nsp.data(), "PFS0", 4) != 0) { g_nsp.clear(); return false; }
    u32 n, strSize; memcpy(&n, &g_nsp[4], 4); memcpy(&strSize, &g_nsp[8], 4);
    const u64 table = 0x10, strs = table + u64(n) * 0x18, data = strs + strSize;
    if (data > g_nsp.size()) { g_nsp.clear(); return false; }
    for (u32 i = 0; i < n; i++) {
        u64 off, size; u32 nameOff;
        memcpy(&off, &g_nsp[table + i * 0x18], 8); memcpy(&size, &g_nsp[table + i * 0x18 + 8], 8); memcpy(&nameOff, &g_nsp[table + i * 0x18 + 16], 4);
        if (nameOff >= strSize || data + off + size > g_nsp.size()) continue;
        g_nspFiles.push_back({ std::string((const char*)&g_nsp[strs + nameOff]), data + off, size });
    }
    return !g_nspFiles.empty();
}

static void ecsServe(void*) {
    Handle hs[8]; int kind[8];                      // 0 — файлова система, k > 0 — відкритий файл g_nspFiles[k - 1]
    int n = 1; hs[0] = g_ecsServer; kind[0] = 0;
    auto drop = [&](int i) { svcCloseHandle(hs[i]); hs[i] = hs[n - 1]; kind[i] = kind[n - 1]; n--; };
    while (n > 0) {
        void* tls = armGetTls();
        HipcRequest rq = hipcMakeRequest(tls, (HipcMetadata){ .num_recv_statics = HIPC_AUTO_RECV_STATIC });
        rq.recv_list[0] = hipcMakeRecvStatic(g_ecsPtrBuf, sizeof g_ecsPtrBuf);
        s32 idx = -1;
        Result rc = svcReplyAndReceive(&idx, hs, n, INVALID_HANDLE, UINT64_MAX);
        if (rc == 0xF601) { log("loader code: session %d closed by client", idx); if (idx >= 0 && idx < n) drop(idx); continue; }        // клієнт закрив сесію
        if (R_FAILED(rc) || idx < 0 || idx >= n) { log("loader code: receive 0x%X", rc); break; }
        const HipcParsedRequest p = hipcParseRequest(tls);
        log("loader code: msg type %u on %d (kind %d), statics %u, recv bufs %u", p.meta.type, idx, kind[idx], p.meta.num_send_statics, p.meta.num_recv_buffers);
        if (p.meta.type == CmifCommandType_Close) { drop(idx); continue; }
        const CmifInHeader* ih = (const CmifInHeader*)cmifGetAlignedDataStart(p.data.data_words, tls);
        const u8* raw = (const u8*)(ih + 1);
        Result res = 0; u8 out[8] = {}; u32 outSize = 0; Handle moveH = INVALID_HANDLE;
        if (p.meta.type == CmifCommandType_Control || p.meta.type == CmifCommandType_ControlWithContext) {
            if (ih->command_id == 3) { const u16 sz = sizeof g_ecsPtrBuf; memcpy(out, &sz, 2); outSize = 2; }    // QueryPointerBufferSize
            else res = MAKERESULT(Module_Libnx, LibnxError_BadInput);
        } else if (kind[idx] == 0) {                 // IFileSystem
            if (ih->command_id == 8 && p.meta.num_send_statics > 0) {   // OpenFile(mode, path)
                char path[0x302] = {};
                const size_t plen = hipcGetStaticSize(&p.data.send_statics[0]);
                memcpy(path, hipcGetStaticAddress(&p.data.send_statics[0]), plen < sizeof path - 1 ? plen : sizeof path - 1);
                const char* name = path[0] == '/' ? path + 1 : path;
                int found = -1;
                for (size_t i = 0; i < g_nspFiles.size(); i++) if (g_nspFiles[i].name == name) found = int(i);
                if (found >= 0 && n < 8) {
                    g_ecsServed = true;
                    Handle srv, cli;
                    if (R_SUCCEEDED(svcCreateSession(&srv, &cli, false, 0))) { hs[n] = srv; kind[n] = found + 1; n++; moveH = cli; }
                    else res = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
                } else res = MAKERESULT(2, 1);           // fs: PathNotFound — так завантажувач дізнається, що rtld/sdk/subsdk немає
                log("loader code: open %s -> %s", path, found >= 0 ? "ok" : "none");
            } else res = MAKERESULT(2, 6000);
        } else {                                     // IFile
            const EcsFile& f = g_nspFiles[kind[idx] - 1];
            if (ih->command_id == 0 && p.meta.num_recv_buffers > 0) {   // Read(option, offset, size)
                s64 off = 0, size = 0; memcpy(&off, raw + 8, 8); memcpy(&size, raw + 16, 8);
                const size_t cap = hipcGetBufferSize(&p.data.recv_buffers[0]);
                u64 done = 0;
                if (off >= 0 && u64(off) < f.size) {
                    done = f.size - u64(off);
                    if (done > u64(size)) done = u64(size);
                    if (done > cap) done = cap;
                    memcpy(hipcGetBufferAddress(&p.data.recv_buffers[0]), &g_nsp[f.off + u64(off)], done);
                }
                memcpy(out, &done, 8); outSize = 8;
            } else if (ih->command_id == 4) { const s64 sz = s64(f.size); memcpy(out, &sz, 8); outSize = 8; }   // GetSize
            else res = MAKERESULT(2, 6000);
        }
        HipcRequest r = hipcMakeRequest(tls, (HipcMetadata){ .num_data_words = 12, .num_move_handles = moveH != INVALID_HANDLE ? 1u : 0u });
        CmifOutHeader* oh = (CmifOutHeader*)cmifGetAlignedDataStart(r.data_words, tls);
        oh->magic = CMIF_OUT_HEADER_MAGIC; oh->version = 0; oh->result = res; oh->token = 0;
        memcpy(oh + 1, out, outSize);
        if (moveH != INVALID_HANDLE) r.move_handles[0] = moveH;
        const Handle to = hs[idx];
        Result rr = svcReplyAndReceive(&idx, nullptr, 0, to, 0);   // лише відповідь (тайм-аут прийому тут очікуваний)
        log("loader code: cmd %u -> 0x%X, reply 0x%X", ih->command_id, res, rr);
    }
    log("loader code: server done");
}

// Перед створенням вікна homebrew: віддати onyxloader системі й передати, що йому запускати.
static bool loaderBegin(const char* nro) {
    if (!g_ldrOk) g_ldrOk = R_SUCCEEDED(ldrShellInitialize());
    if (!g_ldrOk || (g_nsp.empty() && !loadLoaderNsp())) { log("loader code: not available (ldr %d, nsp %d)", int(g_ldrOk), int(!g_nsp.empty())); return false; }
    if (g_ecsThreadOn) { threadWaitForExit(&g_ecsThread); threadClose(&g_ecsThread); g_ecsThreadOn = false; }
    char args[600];
    snprintf(args, sizeof args, strchr(nro, ' ') ? "onyxloader \"%s\"" : "onyxloader %s", nro);
    Result rc = ldrShellSetProgramArguments(kUiSlot, args, strlen(args) + 1);
    if (R_FAILED(rc)) { log("loader code: arguments 0x%X", rc); return false; }
    g_ecsServer = INVALID_HANDLE;
    rc = serviceDispatchIn(ldrShellGetServiceSession(), 65000, kUiSlot, .out_handle_attrs = { SfOutHandleAttr_HipcMove }, .out_handles = &g_ecsServer);
    if (R_FAILED(rc)) { log("loader code: register 0x%X", rc); return false; }
    log("loader code: registered, server handle 0x%X, %d files in nsp", g_ecsServer, int(g_nspFiles.size()));
    rc = threadCreate(&g_ecsThread, ecsServe, nullptr, nullptr, 0x8000, 0x2C, -2);
    if (R_SUCCEEDED(rc)) rc = threadStart(&g_ecsThread);
    if (R_FAILED(rc)) { log("loader code: thread 0x%X", rc); serviceDispatchIn(ldrShellGetServiceSession(), 65001, kUiSlot); svcCloseHandle(g_ecsServer); return false; }
    g_ecsThreadOn = true;
    return true;
}

// Після старту вікна: прибрати свій код і аргументи — наступне відкриття Альбому буде справжнім.
static void loaderEnd() {
    Result rc = serviceDispatchIn(ldrShellGetServiceSession(), 65001, kUiSlot);
    const char none[1] = { 0 };
    ldrShellSetProgramArguments(kUiSlot, none, sizeof none);
    log("loader code: unregistered 0x%X", rc);
}

static constexpr char uiBackup[] = "sdmc:/config/onyxshell/onyxshell.nro.previous";
static bool uiTrial = false;

static void applyUiUpdate() {
    constexpr char staged[] = "sdmc:/config/onyxshell/onyxshell.nro.new";
    if (access(UI_NRO,F_OK) != 0 && access(uiBackup,F_OK) == 0)
        rename(uiBackup,UI_NRO);
    if (access(staged,F_OK) != 0 || uiTrial) return;
    const bool existing = access(UI_NRO,F_OK) == 0;
    if (existing) {
        remove(uiBackup);
        if (rename(UI_NRO,uiBackup) != 0) { log("ui: backup failed"); return; }
    }
    int r = rename(staged,UI_NRO);
    if (r && existing) rename(uiBackup,UI_NRO);
    uiTrial = !r && existing;
    log("ui: new version applied: %d", r);
}

// Нова onyxshell.nro не дійшла до Ready — повернути попередню
static void restorePreviousUi() {
    if (!uiTrial || access(uiBackup, F_OK) != 0) return;
    constexpr char failed[] = "sdmc:/config/onyxshell/onyxshell.nro.failed";
    remove(failed);
    if (rename(UI_NRO, failed) == 0) {
        if (rename(uiBackup, UI_NRO) != 0) rename(failed, UI_NRO);
        else log("ui: restored previous build after failure before Ready");
    }
    uiTrial = false;
}

// onyxloader постійно в слоті редактора Mii (так на Kefir, де зареєстрований код не працює) — homebrew одразу через нього.
// Без нього (звичайний Atmosphère) — зареєстрований код у слоті Альбому, як у uLaunch, OmniLaunch і SwitchU.
static bool staticLoader() {
    static const bool here = access("sdmc:/atmosphere/contents/0100000000001009/exefs.nsp", F_OK) == 0;
    return here;
}

static bool launchUi(u64 flags) {
    static bool first = true;
    if (first) { applyUiUpdate(); first = false; }          // шрифти, значки й шейдери меню — у romfs onyxshell.nro; поки меню живе, вона відкрита
    if (access(UI_NRO, F_OK) != 0) fallBackToStockMenu("onyxshell.nro is missing");
    Msg init; init.kind = Init; init.a = g_hasApp ? g_appId : 0; init.b = flags | g_noteFlag; init.c = g_noteArg;
    if (!uiport::open(init)) return false;
    log("ui: show (flags %lu, front %d)", (unsigned long)flags, int(g_front));
    g_noteFlag = g_noteArg = 0;
    g_menuWanted = false;
    g_uiOpen = true; g_uiReady = false; g_uiStartedAt = nowSec(); g_uiExitAskedAt = -1;
    return true;
}

// ---------- інтерфейс ↔ гра ----------
// Запустити інтерфейс поверх гри чи після неї: спершу забрати екран собі, і лише коли система це підтвердить (повідомлення 1).
static void takeFront(u64 flags) {
    Result rc = appletRequestToGetForeground();
    log("menu: to foreground 0x%X (flags %lu, front %d)", rc, (unsigned long)flags, int(g_front));
    g_menuWanted = true; g_menuFlags = flags; g_menuAt = nowSec(); g_menuTries = 0;
}

// Засинати, коли на екрані меню, а за ним призупинена гра, не можна: система раз на кілька снів не доходить до кінця — екран
// гасне, пробудження (26) не настає, нові спроби вона відхиляє (0x3E880), служби мовчать. Чому — невідомо; з грою на екрані
// сон не підвів жодного разу. Тому спершу під чорним прикриттям закриваємо меню й повертаємо гру, і засинаємо вже з неї.
static bool g_viaGame = false;                             // чекаємо гру на екрані, щоб заснути
static bool g_wakeToMenu = false;                          // засинали з меню: після пробудження — знову меню
static bool g_sleepOnReady = false;                        // сон попросили, поки меню стартує
static double g_viaSince = 0, g_settleAt = -1;
static bool g_gameComing = false;                          // гру попросили на екран, але система ще не підтвердила (повідомлення 2)
static bool g_lockNext = false;                            // наступне меню відкрити заблокованим

// Поки меню стартує (~1 с) чи закривається (~0,7 с), на екрані нема нічого — чорне блимання. Тому перехід закриває onyxoverlay:
// плавно накриває екран чорним, відповідає COVERED, і лише тоді гра чи меню йде з екрана; зникає, коли наступне вже видно.
enum CoverNext { CoverNothing, CoverMenu };
static CoverNext g_coverNext = CoverNothing;
static double g_coverBy = -1;
static bool g_covered = false;                             // на екрані заслінка або екран блокування onyxoverlay
static double g_uncoverBy = -1;                            // гра повертається; прибираємо, щойно вона на екрані (повідомлення 2)

static bool cover(CoverNext next) {
    if (!ports::knock(ports::COVER)) { log("cover: overlay did not take the signal"); return false; }   // стоковий оверлей — як є
    g_covered = true; g_coverNext = next; g_coverBy = nowSec() + .5;
    return true;
}

static void coverDone() {
    const CoverNext next = g_coverNext;
    g_coverNext = CoverNothing; g_coverBy = -1;
    if (next == CoverMenu) takeFront(g_menuFlags);
}

// Меню завмирає не одразу (звук затухає, останній кадр лишається на екрані), а заслінка проявляється за ~0,15 с.
// Тож присипляємо його одразу, разом із заслінкою, а не після неї: гра однаково стартує лише тоді, коли меню
// вже завмерло (pollUi), — під повністю непрозорою заслінкою.
static void coverAndClose() {
    cover(CoverNothing);
    sendEvent(1013);
}

static void openMenu(u64 flags) {
    if (g_uiOpen || g_windowOpen) return;
    if (g_menuWanted || g_coverNext == CoverMenu) { g_menuFlags |= flags; return; }
    g_uncoverBy = -1;                                      // HOME одразу після повернення в гру: заслінка лишається до меню
    if (g_hasApp && !g_front && !g_covered) {              // гра на екрані — спершу накрити її
        g_menuFlags = flags;
        if (cover(CoverMenu)) return;
    } else if (!g_covered) cover(CoverNothing);            // екран уже порожній (гра закрилась): чекати нема на що
    takeFront(flags);
}

static void pollMenu() {
    if (!g_menuWanted || g_asleep || g_uiOpen || g_windowOpen) return;
    if (!g_front && (g_hasApp || g_hadApp)) {              // HOME натиснули, поки гра ще тільки виходила на екран: запит загубився — повторюємо
        if (nowSec() - g_menuAt < .7) return;
        if (++g_menuTries <= 4) {
            log("menu: no foreground message, asking again");
            appletRequestToGetForeground();
            g_menuAt = nowSec();
            return;
        }
        log("menu: no foreground message, starting anyway");
    }
    g_menuWanted = false;
    launchUi(g_menuFlags);
}

static bool lockScreenOn();
static void gameToFront() {
    Result rc = appletApplicationRequestForApplicationToGetForeground(&g_app);
    log("game: to foreground 0x%X", rc);
    g_gameComing = R_SUCCEEDED(rc);
    if (R_SUCCEEDED(rc)) { g_front = false; if (g_covered && !g_viaGame) g_uncoverBy = nowSec() + 1; }
    else { const bool lock = g_viaGame && lockScreenOn(); g_viaGame = false; openMenu(FlagFromGame | (lock ? FlagLock : 0)); }   // закрилась, поки засинали
}

static void startCreated() {
    g_created = false;
    appletUnlockForeground();
    Result rc = appletApplicationStart(&g_app);
    log("start: 0x%X", rc);
    if (R_FAILED(rc)) {
        forgetGame();                                      // картку меню вже записало перед запуском
        g_noteFlag = FlagStartFailed; g_noteArg = R_VALUE(rc);
        openMenu(0);
        return;
    }
    g_hasApp = true; g_appId = g_createdId;
    gameToFront();                                         // екран запуску малює onyxoverlay — за повідомленням системи 55
}

// Системний прапорець екрана блокування: інтерфейс тримає його рівним своєму перемикачу.
static bool lockScreenOn() {
    bool on = false;
    if (R_FAILED(setsysInitialize())) return false;
    if (R_FAILED(setsysGetLockScreenFlag(&on))) on = false;
    setsysExit();
    return on;
}

// Сон без інтерфейсу (на екрані гра, Альбом чи hbmenu). Гру призупиняє й відновлює сама система.
// Спершу просимо onyxoverlay затихнути (ввід поверх гри, звук, вікна) і засинаємо на його відповідь: тоді система
// бачить оверлей таким самим, як стоковий. Не відповів за 0,4 с (стоковий оверлей або завис) — засинаємо без нього.
static double g_sleepBy = -1;
static double g_sleepAt = -1;                              // система засинає або спить: до пробудження (26) нового сну не просимо
static void onWake();
static const char* g_sleepWhy = "";
// Екран блокування після сну з гри — у onyxoverlay, без меню (воно стартує понад секунду): ще до сну оверлей накриває гру,
// на пробудженні показує блокування, а ядро тим часом призупиняє гру. Розблокували — гра одразу повертається.
// onyx:lk — накрити, onyx:lh — прибрати, onyx:ul (від оверлея) — розблоковано. Без нашого оверлея блокування показує меню.
static bool g_locked = false;
static double g_pauseSince = -1;                          // сон із гри: чекаємо, поки вона стане на паузу (повідомлення 1), тоді спимо

static void uncover() { g_uncoverBy = -1; g_locked = false; if (g_covered) { g_covered = false; ports::knock(ports::LOCK_END); } }

static void unlock() {
    if (!g_locked) return;
    g_locked = false;
    log("unlocked by overlay%s", g_wakeToMenu ? ", menu next" : "");
    if (!g_wakeToMenu && g_hasApp) { gameToFront(); return; }
    g_wakeToMenu = false;                                  // меню стартувало ще під блокуванням
    if (g_uiReady) uncover(); else ports::knock(ports::COVER);
}

// ---------- Bluetooth-навушники: після сну повернути ті, що були підключені, коли засинали ----------
static const double kBtFirstTry = 1.5, kBtRetry = 3.0, kBtGiveUp = 25.0;   // с: перша спроба після пробудження, пауза між спробами, ліміт
static bool g_btHave = false;
static BtdrvAddress g_btAddr;
static double g_btNext = -1, g_btUntil = 0;

static bool btOpen() { return hosversionAtLeast(13, 0, 0) && ports::exists("btm:sys") && R_SUCCEEDED(btmsysInitialize()); }
static void btSnapshot() {                                 // перед сном: чи є підключені навушники (сесію btm:sys одразу віддаємо)
    g_btHave = false; g_btNext = -1;
    if (!btOpen()) return;
    BtmAudioDevice list[8]{}; s32 n = 0;
    if (R_SUCCEEDED(btmsysGetConnectedAudioDevices(list, 8, &n)) && n > 0) { g_btAddr = list[0].addr; g_btHave = true; }
    btmsysExit();
}
static void btPoll() {
    if (!g_btHave || g_btNext < 0 || nowSec() < g_btNext) return;
    if (nowSec() > g_btUntil) { g_btHave = false; g_btNext = -1; log("bt reconnect: gave up"); return; }
    g_btNext = nowSec() + kBtRetry;
    if (!btOpen()) return;
    BtmAudioDevice list[10]{}; s32 n = 0;
    // Retry later if any service query failed. Never guess connection state.
    auto check = [&] {
        if (R_FAILED(btmsysGetConnectedAudioDevices(list, 8, &n)) || n < 0) return;
        if (n > 0) { g_btHave = false; return; }
        if (R_FAILED(btmsysGetPairedAudioDevices(list, 10, &n)) || n < 0 || n > 10) return;
        for (s32 i = 0; i < n; ++i) {
            if (memcmp(&list[i].addr, &g_btAddr, sizeof g_btAddr)) continue;
            bool busy = true;
            if (R_SUCCEEDED(btmsysIsConnectingAudioDevice(&busy)) && !busy) {
                // Signal before connecting: volume notifications can arrive during the call.
                ports::knock(ports::BT_SYNC);
                log("bt reconnect: 0x%X", btmsysConnectAudioDevice(g_btAddr));
            }
            return;
        }
        g_btHave = false; // no longer paired
    };
    check();
    if (!g_btHave) { g_btNext = -1; log("bt reconnect: done"); }
    btmsysExit();
}

static void sleepNow() {
    if (g_sleepBy < 0) return;
    g_sleepBy = -1;
    // перехідний шар — останній кадр гри: скинути, щоб він не блимнув перед екраном блокування
    if (lockScreenOn()) { Result ri = appletInvalidateTransitionLayer(); log("transition layer: 0x%X", ri); }
    btSnapshot();
    Result rc = appletStartSleepSequence(true);
    log("sleep (%s, bt headset %d): 0x%X", g_sleepWhy, int(g_btHave), rc);
    g_asleep = !g_uiOpen;
    g_wokeByHome = false;
    g_sleepAt = R_SUCCEEDED(rc) ? nowSec() : -1;
    if (R_FAILED(rc)) onWake();                            // не заснули — усе, як після пробудження: блокування лишається на екрані
}

// Кілька натискань живлення поспіль: друге приходить, коли система вже засинає, і вона відмовляє. Приймати цю відмову за
// «сну не буде» не можна — блокування зникало, гра була на паузі, меню не було, і лишався чорний екран.
// Межа в 10 с — якщо повідомлення 26 чомусь не прийшло, кнопка має знову працювати.
static bool sleeping() { return g_sleepAt >= 0 && nowSec() - g_sleepAt < 10; }

static void startSleep(const char* why) {
    if (g_sleepBy >= 0 || sleeping()) return;              // уже засинаємо
    g_sleepWhy = why;
    g_sleepBy = nowSec() + .4;
    g_locked = false; g_uncoverBy = -1;
    if (lockScreenOn() && !g_covered) g_covered = !g_uiOpen && !g_windowOpen && g_hasApp && ports::knock(ports::LOCK);   // уже накрито (сон з меню чи гри) — лишаємо
    if (!ports::knock(ports::QUIET)) sleepNow();
}

// Гра призупинена за меню чи блокуванням: одразу чорний екран, далі гра повертається під ним (pollUi або gameToFront),
// повідомлення 2 каже, що вона на екрані, і за пів секунди, коли перемикання вже позаду, засинаємо (pollSleep).
static void sleepViaGame(const char* why, bool backToMenu) {
    log("sleep (%s): game first", why);
    g_viaGame = true; g_viaSince = nowSec(); g_settleAt = -1;
    g_sleepWhy = why; g_wakeToMenu = backToMenu;
    g_locked = false; g_uncoverBy = -1; g_coverNext = CoverNothing; g_coverBy = -1;
    g_covered = ports::knock(lockScreenOn() ? ports::LOCK : ports::COVER);
}

static void pollSleep() {
    if (g_pauseSince >= 0 && (g_front || nowSec() - g_pauseSince > 1.5)) {
        if (!g_front) log("sleep: no foreground message, sleeping anyway");
        g_pauseSince = -1;
        startSleep(g_sleepWhy);
    }
    if (!g_viaGame) return;
    const bool late = nowSec() - g_viaSince > 8;
    if (late) log("sleep: game did not come back, sleeping anyway");
    if (!late && (g_settleAt < 0 || nowSec() < g_settleAt)) return;
    g_viaGame = false; g_settleAt = -1;
    startSleep(g_sleepWhy);
}

static void onSleepKey(const char* why) {
    if (sleeping() || g_sleepBy >= 0 || g_viaGame || g_pauseSince >= 0) { log("sleep (%s): already", why); return; }
    const bool starting = g_uiOpen && !g_uiReady && g_after == AfterNothing && nowSec() - g_uiStartedAt < 8;
    if (starting || g_menuWanted || g_coverNext == CoverMenu) { log("sleep (%s): when the menu is ready", why); g_sleepOnReady = true; return; }
    if (g_after == AfterStart || g_after == AfterResume) { sleepViaGame(why, false); sendEvent(1013); return; }   // гра вже на шляху до екрана
    if (g_uiReady) { sendEvent(22); return; }              // меню саме вирішує, чи може закритися (команда Sleep)
    // Екран блокування оверлея, гра на паузі, меню закрите: на екрані лише ядро — засинаємо одразу, як стандартне меню.
    // Повертати гру лише заради сну не можна: часті сни смикали її туди-сюди, і Silksong від цього застигла.
    if (g_locked && g_hasApp && !g_uiOpen) { const bool toMenu = g_wakeToMenu; startSleep(why); g_wakeToMenu = toMenu; return; }
    if (g_locked && g_hasApp) { sleepViaGame(why, g_wakeToMenu); gameToFront(); return; }
    if (g_gameComing && g_hasApp) { sleepViaGame(why, false); return; }
    g_wakeToMenu = false;
    // Гра на екрані, блокування ввімкнене: спершу пауза гри, як від HOME, — під чорним екраном оверлея, і лише тоді сон з одним
    // ядром на передньому плані. Інакше гра втрачала екран у саму мить пробудження (пауза під блокуванням), і Silksong від цього
    // зависала. Паузу й повернення ігри переносять щодня — це те саме, що HOME і назад.
    if (g_hasApp && !g_uiOpen && !g_windowOpen && !g_front && lockScreenOn() && ports::knock(ports::LOCK)) {
        g_covered = true; g_locked = false; g_uncoverBy = -1;
        g_sleepWhy = why; g_pauseSince = nowSec();
        Result rc = appletRequestToGetForeground();
        log("sleep (%s): game paused first 0x%X", why, rc);
        return;
    }
    startSleep(why);
}

// Правило: прикриття (чорний екран, блокування, заслінка) не знімаємо, доки під ним немає гри чи меню.
static void onWake() {
    if (g_btHave) ports::knock(ports::BT_SYNC);
    ports::knock(ports::WOKE);
    const bool slept = g_asleep;
    g_asleep = false; g_sleepAt = -1;
    if (g_uiOpen) { if (!g_locked) sendEvent(26); return; }
    if (g_locked) return;                                  // те саме пробудження вдруге: блокування вже на екрані
    if (g_windowOpen) { uncover(); return; }
    const bool lock = slept && lockScreenOn();
    const u64 from = g_hasApp ? FlagFromGame : 0;
    if (lock && g_covered) {                               // блокування показує оверлей
        g_locked = true;
        if (!g_hasApp) g_wakeToMenu = true;                // гра закрилась уві сні — далі лише меню
        log("locked by overlay%s", g_wakeToMenu ? ", menu starts under it" : "");
        if (!g_wakeToMenu) { Result rc = appletRequestToGetForeground(); log("game paused 0x%X", rc); }
        else if (g_menuWanted) g_menuFlags |= FlagUnderLock;
        else takeFront(from | FlagUnderLock);
        return;
    }
    const bool toMenu = g_wakeToMenu || !g_hasApp || g_front || lock;
    g_wakeToMenu = false;
    if (!toMenu || g_after != AfterNothing) { uncover(); return; }   // гра й так на екрані
    const u64 flags = from | (lock ? FlagLock : 0);
    if (g_menuWanted) { g_menuFlags |= flags; if (!g_covered) cover(CoverNothing); }
    else openMenu(flags);
}

static void logMemory(const char* name) {
    u64 used = 0, total = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    log("%s: memory limit %lu MB, menu holds %lu MB", name, (unsigned long)(total >> 20), (unsigned long)(used >> 20));
}

// Вікна, для яких меню має завмерти: вибір мережі й homebrew. Альбом відкриває саме меню (sys::showAlbum).
static void openSystemWindow() {
    const bool net = g_windowId == AppletId_LibraryAppletNetConnect;
    const char* name = net ? "netConnect" : "homebrew";
    logMemory(name);
    // homebrew без onyxloader у слоті редактора Mii: onyxloader на час створення вікна — у слоті Альбому, .nro йому — аргументом
    bool ecs = false;
    if (!net && !staticLoader() && !g_ecsBroken)
        if (FILE* f = fopen(LAUNCH_REQUEST, "r")) {
            char nro[512] = {};
            if (fgets(nro, sizeof nro, f)) { nro[strcspn(nro, "\r\n")] = 0; ecs = nro[0] && loaderBegin(nro); }
            fclose(f);
        }
    g_ecsServed = false;
    Result rc = appletCreateLibraryApplet(&g_window, ecs ? AppletId_LibraryAppletPhotoViewer : g_windowId, LibAppletMode_AllForeground);
    if (R_FAILED(rc) && ecs) loaderEnd();
    log("%s: create 0x%X%s", name, rc, ecs ? " in album slot" : "");
    if (R_SUCCEEDED(rc)) {
        LibAppletArgs args;
        libappletArgsCreate(&args, net ? 1 : ecs ? 0x10000 : 0);
        libappletArgsSetPlayStartupSound(&args, true);
        rc = libappletArgsPush(&args, &g_window);
        if (R_SUCCEEDED(rc) && net) {
            const u32 homeMenuMode = 1; // повний список мереж, навіть за активного з'єднання
            rc = libappletPushInData(&g_window, &homeMenuMode, sizeof homeMenuMode);
        } else if (R_SUCCEEDED(rc) && ecs) {                  // справжній Альбом замість нашого коду — хай отримає свої дані й просто відкриється
            const u8 mode = AlbumLaArg_ShowAllAlbumFilesForHomeMenu;
            rc = libappletPushInData(&g_window, &mode, sizeof mode);
        }
        if (R_SUCCEEDED(rc)) rc = appletHolderStart(&g_window);
        log("%s: start 0x%X", name, rc);
        if (ecs) {
            loaderEnd();
            if (!g_ecsServed) {                                   // система обійшла наш код: це справжній Альбом — закрити й по-старому
                log("loader code: system did not use it -> mii editor slot for this session");
                g_ecsBroken = true;
                if (R_SUCCEEDED(rc)) appletHolderRequestExitOrTerminate(&g_window, 3000000000ULL);
                appletHolderClose(&g_window);
                openSystemWindow();
                return;
            }
            remove(LAUNCH_REQUEST);                               // інакше onyxloader у слоті редактора Mii відкрив би її замість редактора для гри
        }
        if (R_SUCCEEDED(rc)) { g_windowOpen = true; return; }
        appletHolderClose(&g_window);
    }
    launchUi(net ? (FlagAfterNetwork | FlagNetworkError) : FlagAfterHomebrew);
}

// ---------- кнопка HOME ----------
static ::Event g_homeEv;
static bool g_homeOk = false;
static double g_homeAt = -10, g_holdAt = -10;
static double g_menuHidAt = -1;
static bool g_menuHomeDown = false;
static constexpr double kHomeDuplicate = .4;

static bool menuHandlesHome() {
    return g_uiOpen && g_uiReady && !g_windowOpen && !g_locked && !g_viaGame &&
           !g_asleep && g_sleepAt < 0 && g_sleepBy < 0 && g_pauseSince < 0 && g_after == AfterNothing;
}

static void onHome() {
    g_menuHidAt = -1;
    if (nowSec() - g_holdAt < kHomeDuplicate || nowSec() - g_homeAt < kHomeDuplicate) return;                     // те саме натискання прийшло іншим шляхом
    g_homeAt = nowSec();
    if (g_windowOpen) {
        Result rc = g_windowId == AppletId_LibraryAppletMiiEdit ? appletHolderRequestExitOrTerminate(&g_window, 600000000ULL) : appletHolderRequestExit(&g_window);
        log("HOME: close system applet 0x%X", rc); return;
    }
    if (g_locked || g_viaGame || g_sleepBy >= 0 || g_pauseSince >= 0) return;                         // це натискання рахує екран блокування; або вже засинаємо
    if (g_asleep && !g_uiOpen) { log("HOME while asleep -> wake"); g_wokeByHome = true; onWake(); return; }   // HOME будить консоль
    if (!g_uiOpen) { openMenu(g_hasApp ? FlagFromGame : 0); return; }
    if (g_after != AfterNothing) { log("HOME: ignored, interface is closing"); return; }
    if (!g_uiReady) { log("HOME: ignored, interface is not ready"); return; }   // стартує або ось-ось відкриється вікно
    sendEvent(20);
}

// HID signals state changes before the system distinguishes a tap from a hold.
// Only a missing system message needs the delayed fallback in the active menu.
static void menuHomeHid() {
    if (!menuHandlesHome()) { onHome(); return; }
    const double now = nowSec();
    if (g_menuHidAt >= 0 || now - g_homeAt < kHomeDuplicate || now - g_holdAt < kHomeDuplicate) return;
    g_menuHidAt = now;
    HidHomeButtonState state{};
    g_menuHomeDown = hidGetHomeButtonStates(&state, 1) && state.buttons;
}

static void pollMenuHome() {
    if (g_menuHidAt < 0) return;
    if (!menuHandlesHome()) { g_menuHidAt = -1; return; }
    const double elapsed = nowSec() - g_menuHidAt;
    if (g_menuHomeDown) {
        HidHomeButtonState state{};
        if (hidGetHomeButtonStates(&state, 1)) {
            if (state.buttons) {
                if (elapsed > 2.0) g_menuHidAt = -1;
                return;
            }
            // Only infer a tap from a witnessed quick press and release.
            g_menuHomeDown = false;
            if (elapsed < .30) { onHome(); return; }
        }
    }
    if (elapsed >= .55) onHome();
}

// ---------- команди від onyxoverlay ----------
static void onHomeHold();
enum OvCmd { OvSleep, OvSettings, OvOff, OvReboot, OvQuiet, OvUnlock, OvCovered, OvHomeHold, OvCount };
static ports::Port g_ovPort[OvCount];
static double g_powerDeadline = -1;
static bool g_powerOff = false;

static void ovInit() {
    const char* names[OvCount] = { ports::SLEEP, ports::SETTINGS, ports::OFF, ports::REBOOT, ports::QUIET_OK, ports::UNLOCKED, ports::COVERED, ports::HOME_HOLD };
    for (int i = 0; i < OvCount; i++) {
        const Result rc = g_ovPort[i].open(names[i]);
        if (R_FAILED(rc)) log("overlay port %s: 0x%X", names[i], rc);
    }
}

// Вимкнути чи перезавантажити. Інтерфейс на екрані — робить він (зберегти налаштування, екран зі значком, Hekate, якщо так
// налаштовано); якщо він завис і за 2,5 с не впорався — ядро виконає дію напряму через bpc. Без інтерфейсу — системна послідовність.
static void powerCommand(bool off) {
    g_powerOff = off;
    if (g_uiReady) { sendEvent(off ? 1005 : 1006); g_powerDeadline = nowSec() + 2.5; return; }
    Result rc = off ? appletStartShutdownSequence() : appletStartRebootSequence();
    log("%s sequence (no ui): 0x%X", off ? "shutdown" : "reboot", rc);
    if (R_SUCCEEDED(rc)) g_powerDeadline = nowSec() + 10;
    else if (R_SUCCEEDED(bpcInitialize())) { if (off) bpcShutdownSystem(); else bpcRebootSystem(); }
}

static void ovPoll() {
    if (g_powerDeadline >= 0 && nowSec() >= g_powerDeadline) {
        g_powerDeadline = -1;
        log("power fallback -> %s", g_powerOff ? "shutdown" : "reboot");
        if (R_SUCCEEDED(bpcInitialize())) { if (g_powerOff) bpcShutdownSystem(); else bpcRebootSystem(); }
    }
    for (int i = 0; i < OvCount; i++) {
        if (!g_ovPort[i].knocked()) continue;
        log("overlay command %d", i);
        switch (i) {
        case OvHomeHold: onHomeHold(); break;
        case OvSleep: onSleepKey("overlay"); break;
        case OvUnlock: unlock(); break;
        case OvCovered: coverDone(); break;
        case OvQuiet: sleepNow(); break;                         // оверлей прибрав усе своє — можна засинати
        case OvOff: case OvReboot: powerCommand(i == OvOff); break;
        case OvSettings:
            if (g_uiReady) sendEvent(1010);
            else if (!g_uiOpen && g_hasApp) openMenu(FlagFromGame | FlagOpenSettings);
            break;                                               // інакше на екрані Альбом чи hbmenu
        }
    }
}

// Утримання HOME: панель керування (onyxoverlay) — одразу поверх того, що на екрані. Без служби — як раніше, через меню.
static void onHomeHold() {
    g_menuHidAt = -1;
    if (nowSec() - g_homeAt < kHomeDuplicate) return;
    if (nowSec() - g_holdAt < 1.f) return;                     // те саме утримання прийшло двома шляхами
    g_holdAt = nowSec();
    if (ports::knock(ports::PANEL)) log("HOME hold -> overlay");
    else sendEvent(21);
}

// Інтерфейс закривається сам і звільняє екран; що робити далі — вирішує pollUi.
static void closeUiFor(After next) {
    g_after = next; g_uiReady = false;
    g_closeAt = g_uiExitAskedAt = nowSec();
}

// Меню просить вікно ядра: відкриється, щойно воно завмре (pollUi)
static void requestWindow(AppletId id) {
    g_windowId = id; g_windowPending = true; g_uiReady = false; g_uiExitAskedAt = nowSec();
    log("ui requests system applet %u", unsigned(id));
}

static void handleCommand(const Msg& m) {
    switch (m.kind) {
    case Ready:
        uiTrial = false;
        g_uiReady = true; g_uiQuickFails = 0;
        if (g_readyAt < 0) g_readyAt = nowSec();
        if (!g_locked) uncover();
        log("ui ready in %d ms", int((nowSec() - g_uiStartedAt) * 1000));
        if (g_sleepOnReady) { g_sleepOnReady = false; sendEvent(22); }
        break;
    case StartGame: {
        AccountUid uid{}; uid.uid[0] = m.b; uid.uid[1] = m.c;
        const int res = createGame(m.a, uid);
        reply(u64(s64(res)));
        if (res > 0) { closeUiFor(AfterStart); coverAndClose(); }
        break;
    }
    case ResumeGame:
        if (g_after != AfterNothing) break;                      // гра вже стартує чи повертається
        log("resume: waiting for the interface to close");
        closeUiFor(AfterResume);
        coverAndClose();
        break;
    case CloseGame: closeGame(); reply(1); break;
    case Sleep:
        // Меню живе весь сон, як у uLaunch і стандартному меню (нове меню після сну діставало контролер лише за ~2,7 с);
        // блокування після сну — у ньому. Мережу на час сну меню закриває саме (App::pauseNet).
        startSleep("menu");
        break;
    case OpenNetwork: requestWindow(AppletId_LibraryAppletNetConnect); break;
    case Leaving: requestWindow(AppletId_LibraryAppletMiiEdit); break;
    case Power: {
        // Як стандартне меню: система сама закриває програми й служби (і звук), а тоді вимикає живлення.
        // Пряме bpc — лише запасний шлях: різке скидання клацає динаміком.
        g_powerOff = m.a != 0;
        Result rc = g_powerOff ? appletStartShutdownSequence() : appletStartRebootSequence();
        log("%s sequence: 0x%X", g_powerOff ? "shutdown" : "reboot", rc);
        if (R_SUCCEEDED(rc)) { g_powerDeadline = nowSec() + 10; reply(1); }
        else { g_powerDeadline = -1; reply(0); }
        break;
    }
    default: log("unknown command %u", m.kind); break;
    }
}

static void pollUi() {
    if (!g_uiOpen) return;
    for (Msg m; uiport::fromUi(m);) handleCommand(m);
    if (uiport::dead()) { restorePreviousUi(); fallBackToStockMenu("interface did not start"); }
    if (g_uiExitAskedAt >= 0 && nowSec() - g_uiExitAskedAt > (g_windowPending ? 3.0 : 5.0)) {   // потік не вбити: лише запис у журнал
        log("ui did not park in time (%s)", g_windowPending ? "system applet" : "game next");
        g_uiExitAskedAt = -1;
    }
    if (!uiport::parked()) return;
    g_uiOpen = false;
    const bool quick = !g_uiReady && !g_windowPending && g_after == AfterNothing && nowSec() - g_uiStartedAt < 10;
    log("ui finished%s", quick ? " (before ready)" : "");
    if (g_after != AfterNothing) log("ui closed in %d ms", int((nowSec() - g_closeAt) * 1000));
    g_uiReady = false;
    if (g_windowPending) { g_windowPending = false; openSystemWindow(); return; }
    const After next = g_after; g_after = AfterNothing;
    if (g_viaGame && !g_hasApp && !(next == AfterStart && g_created)) { g_viaGame = false; g_lockNext |= lockScreenOn(); }   // гра закрилась, поки засинали
    if (next == AfterStart && g_created) { startCreated(); return; }
    if (next == AfterResume && g_hasApp) { gameToFront(); return; }   // гри вже немає — нижче знову запускаємо інтерфейс
    restorePreviousUi();
    if (quick && ++g_uiQuickFails >= 3) fallBackToStockMenu("interface fails to start");
    const bool lock = g_lockNext; g_lockNext = false;
    launchUi(lock ? FlagLock : 0);
}

static void pollSystemWindow() {
    if (!g_windowOpen || !appletHolderCheckFinished(&g_window)) return;
    const auto reason = appletHolderGetExitReason(&g_window);
    log("system applet %u finished, reason %d", unsigned(g_windowId), int(reason));
    appletHolderClose(&g_window);
    g_windowOpen = false;
    u64 flags = FlagAfterHomebrew;
    if (g_windowId == AppletId_LibraryAppletNetConnect) {
        flags = FlagAfterNetwork;
        if (reason == LibAppletExitReason_Abnormal || reason == LibAppletExitReason_Unexpected) flags |= FlagNetworkError;
    }
    launchUi(flags);
}

static int popGeneralChannel() {
    AppletStorage st;
    if (R_FAILED(appletPopFromGeneralChannel(&st))) return -1;
    u8 buf[0x10] = {}; s64 size = 0;
    appletStorageGetSize(&st, &size);
    appletStorageRead(&st, 0, buf, size < s64(sizeof buf) ? size : s64(sizeof buf));
    appletStorageClose(&st);
    u32 magic, msg;
    memcpy(&magic, buf, 4); memcpy(&msg, buf + 8, 4);
    log("general channel: magic %08X msg %u", magic, msg);
    return magic == 0x534D4153 ? int(msg) : 0;   // "SAMS"
}

// Звуки стандартного меню лежать у romfs qlaunch, а відкрити його може лише сам qlaunch (тобто ми).
// Інтерфейс працює в іншому слоті, тож копіюємо архів звуків на SD; лише якщо його там ще немає чи він інший.
static void cacheMenuSounds() {
    const char* dst = "sdmc:/config/onyxshell/cache/qlaunch.bfsar";
    FsStorage st;
    Result rc = fsOpenDataStorageByCurrentProcess(&st);
    if (R_SUCCEEDED(rc)) rc = romfsMountFromStorage(st, 0, "ql");
    if (R_FAILED(rc)) { log("sounds: own romfs 0x%X", rc); return; }
    FILE* in = fopen("ql:/sound/qlaunch.bfsar", "rb");
    if (in) {
        fseek(in, 0, SEEK_END); const long sz = ftell(in); fseek(in, 0, SEEK_SET);
        struct stat stt;
        if (stat(dst, &stt) == 0 && stt.st_size == sz) log("sounds: cache ok (%ld bytes)", sz);
        else {
            mkdir("sdmc:/config/onyxshell/cache", 0777);
            FILE* out = fopen("sdmc:/config/onyxshell/cache/qlaunch.bfsar.tmp", "wb");
            static char buf[64 << 10];
            long done = 0;
            if (out) { size_t n; while ((n = fread(buf, 1, sizeof buf, in)) > 0) { fwrite(buf, 1, n, out); done += long(n); } fclose(out); }
            if (done == sz) { remove(dst); rename("sdmc:/config/onyxshell/cache/qlaunch.bfsar.tmp", dst); }
            log("sounds: cached %ld of %ld bytes", done, sz);
        }
        fclose(in);
    } else log("sounds: qlaunch.bfsar not found in own romfs");
    romfsUnmount("ql");
}

int main(int, char**) {
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/onyxshell", 0777);
    bootGuard();
    rotateLog("shell"); rotateLog("loader");
    remove(lockcard::kPath);                               // після старту консолі гри ще немає
    log("onyxcore start");
    startWatchdog();
    cacheMenuSounds();
    raisePriority();
    { Result r = appletSetHandlesRequestToDisplay(false); log("handles request to display off: 0x%X", r); }
    { Result r = appletLoadAndApplyIdlePolicySettings(); log("idle policy: 0x%X", r); }
    {
        Result rc = hidsysInitialize();
        if (R_SUCCEEDED(rc)) { hidsysActivateHomeButton(); rc = hidsysAcquireHomeButtonEventHandle(&g_homeEv, true); }
        g_homeOk = R_SUCCEEDED(rc);
        log("home button event: 0x%X", rc);
    }
    ovInit();
    if (!launchUi(FlagBoot)) fallBackToStockMenu("cannot open the interface");

    for (;;) {
        u32 msg;
        while (R_SUCCEEDED(appletGetMessage(&msg))) {
            log("message %u", msg);
            switch (msg) {
            case 20: onHome(); break;
            case 23: case 24:                                     // утримання живлення: вікно живлення — в onyxoverlay, поверх усього
                if (ports::knock(ports::POWER)) log("power menu -> overlay"); else sendEvent(msg);
                break;
            case 21: onHomeHold(); break;
            // передній план / фон самого ядра: у фон воно йде, щойно поверх нього відкривається гра чи будь-яке його вікно
            case 1: g_front = true; break;
            case 2:
                g_front = g_gameComing = false;
                if (g_viaGame && !g_uiOpen) g_settleAt = nowSec() + .5;
                if (g_uncoverBy >= 0) uncover();
                break;
            case 22: onSleepKey("power button"); break;
            case 26:
                if (g_wokeByHome) g_wokeByHome = false;           // те саме пробудження вже оброблено за HOME
                else onWake();
                if (g_btHave) { g_btNext = nowSec() + kBtFirstTry; g_btUntil = nowSec() + kBtGiveUp; }
                break;
            case 50: onLaunchRequest(); break;
            case 51: { Result r = appletApproveToDisplay(); log("approve to display: 0x%X", r); break; }
            // Коди за переліком uLaunch (ul::system::AppletMessage): 27 — сон через перегрів, 28 — через низький заряд,
            // 29 — AutoPowerDown (автоматичний сон за бездіяльності з idle:sys), 33 — витягли SD-карту.
            case 27: case 28: case 29: onSleepKey(msg == 29 ? "auto" : "forced"); break;
            case 33: {                                            // усе наше живе на SD: без неї — перезавантаження, як у стандартного меню
                Result rc = appletStartRebootSequence(); log("sd card removed -> reboot: 0x%X", rc);
                if (R_FAILED(rc) && R_SUCCEEDED(bpcInitialize())) bpcRebootSystem();
                break;
            }
            default: break;
            }
            appletProcessMessage(msg);
        }
        for (int gm; (gm = popGeneralChannel()) >= 0;) {
            if (gm == 2) onHome();
            else if (gm == 16) onHomeHold();                    // 16 / 17 — «оверлей показано / сховано» від системного оверлея (наш їх не шле)
            else if (gm == 3) onSleepKey("system");
            else if (gm == 5 || gm == 6) powerCommand(gm == 5);
            else log("general channel %d: not handled", gm);    // 11 — оновлення системи, 32 — запустити гру, 33 — «історія»…
        }
        if (g_homeOk && R_SUCCEEDED(eventWait(&g_homeEv, 0))) { log("HOME (hid)"); menuHomeHid(); }

        stage("game state");
        if (g_hasApp && appletApplicationCheckFinished(&g_app)) {
            Msg m; m.kind = GameExited; m.a = g_appId; m.b = u64(appletApplicationGetExitReason(&g_app));
            log("app finished, reason %lu", (unsigned long)m.b);
            const u64 wanted = g_requestedId;
            forgetGame();
            if (g_uiOpen && g_after == AfterNothing && !g_windowPending) { send(m); appletRequestToGetForeground(); }   // і тому, що лише стартує
            else {                                               // інтерфейсу немає чи він закривається: запустити, а про збій гри скаже він
                const bool lock = (g_viaGame || g_asleep || g_pauseSince >= 0) && lockScreenOn();
                g_pauseSince = -1;   // закрилась, поки засинали: сну не буде, але блокування — так
                g_viaGame = false;
                if (m.b) { g_noteFlag = FlagGameFailed; g_noteArg = m.a; }
                else if (wanted) { g_noteFlag = FlagLaunchRequest; g_noteArg = wanted; }
                if (lock && g_uiOpen) g_lockNext = true;
                openMenu(lock && !g_asleep ? FlagLock : 0);
            }
        }
        stage("ui"); pollUi();
        if (g_readyAt < 0 && g_uiOpen && nowSec() - g_uiStartedAt > 25) fallBackToStockMenu("interface is not ready in 25 s");
        pollSystemWindow();
        pollMenu();
        pollSleep();
        stage("bt"); btPoll();
        if (g_uncoverBy >= 0 && nowSec() > g_uncoverBy) uncover();
        if (g_coverBy >= 0 && nowSec() > g_coverBy) { log("cover: overlay did not answer"); coverDone(); }
        if (g_sleepBy >= 0 && nowSec() > g_sleepBy) { log("sleep: overlay did not answer"); sleepNow(); }
        stage("overlay"); ovPoll();
        pollMenuHome();
        stage("messages");
        if (!g_bootMarked && g_readyAt >= 0 && nowSec() - g_readyAt > 5) {   // інтерфейс живе 5 с — старт вдався
            if (FILE* f = fopen(kGuard, "w")) { fputs("0", f); fclose(f); }
            g_bootMarked = true;
            log("boot ok");
        }
        svcSleepThread(10000000ULL);
    }
}
