// onyxoverlay — заміна системного оверлея (overlayDisp, 010000000000100C): працює як OverlayApplet.
// Система сама запускає його на старті й шле йому утримання HOME (21), утримання живлення (23/24), коротке HOME (20)
// і сповіщення ovln (гучність, заряд, знімки). Поруч з Ultrahand / Tesla, нічого в них не змінюючи.
// Відкат: python tools/home.py off або видалити теку atmosphere/contents/010000000000100C — повернеться системний оверлей.
// Відкрити: утримати HOME (onyxshell як HOME-меню подає сигнал через службу «onyx:ov») або кнопка − у меню.
// Сховати: B, свайп управо, HOME, кнопка живлення, торкання поза панеллю. Це єдина панель керування — і в меню, і в грі.
#include <switch.h>
#include <sys/stat.h>
#include "../../source/dates.hpp"
#include "../../source/lock_card.hpp"
#include "../../source/lock_bg.hpp"
#include "../../source/ports.hpp"
#include "../../source/logfile.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include "../../source/style.hpp"
#include "../../source/history.hpp"
#include "../../source/icons.hpp"
using namespace style;
#include <cstdlib>
#include <cstdarg>
#include <ctime>
#include <string>
#include <vector>
#include <algorithm>
#include "gfx.hpp"
#include "ovln.hpp"
#include "../../source/haptics.hpp"
#include "../../source/theme.hpp"
#include "osnd.hpp"

using namespace gfx;

extern "C" {
u32 __nx_applet_type = AppletType_OverlayApplet;

// Пам'ять служби — з системного пулу, тож купа своя й невелика (кадри, шрифти, кеш літер).
void __libnx_initheap(void) {
    static char heap[0xE00000];   // 14 МБ (більше системний оверлей не отримує): два буфери шару 1280×768 RGBA8888 (7,9 МБ), робоча смуга 520×720 (1,5 МБ), шрифти, латки GIF
    extern char* fake_heap_start;
    extern char* fake_heap_end;
    fake_heap_start = heap;
    fake_heap_end = heap + sizeof heap;
}
u32 __nx_fs_num_sessions = 1;
u32 __nx_nv_transfermem_size = 0x40000;
ViLayerFlags __nx_vi_stray_layer_flags = (ViLayerFlags)0;

static bool okLbl, okAud, okNifm, okTs, okTime, okPsm;

void __appInit(void) {
    if (R_FAILED(smInitialize())) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_SM));
    appletInitialize();                 // ми — системний оверлей: без цього система не шле повідомлень
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
    }
    fsInitialize();
    fsdevMountSdmc();
    hidInitialize();
    hidsysInitialize();
    pmdmntInitialize();
    okLbl = R_SUCCEEDED(lblInitialize());
    okAud = R_SUCCEEDED(audctlInitialize());
    okNifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_System));
    okTs = R_SUCCEEDED(tsInitialize());
    okTime = R_SUCCEEDED(timeInitialize());
    okPsm = R_SUCCEEDED(psmInitialize());
    // sm не закриваємо: своя служба «onyx:ov», шар зображення і назва гри — пізніше
}

void __appExit(void) {
    if (okPsm) psmExit();
    if (okTime) timeExit();
    if (okTs) tsExit();
    if (okNifm) nifmExit();
    if (okAud) audctlExit();
    if (okLbl) lblExit();
    pmdmntExit();
    hidsysExit();
    hidExit();
    fsdevUnmountAll();
    fsExit();
    setsysExit();
    appletExit();
    smExit();
}
}

// журнал оверлея: що прийшло від системи (повідомлення, сповіщення ovln, фоновий потік заставки)
static Mutex g_logMtx;
void olog(const char* fmt, ...) {
    mutexLock(&g_logMtx);
    FILE* f = fopen("sdmc:/config/onyxshell/overlay.log", "a");
    if (f) {
        char b[256]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
        fprintf(f, "[%8lu] %s\n", (unsigned long)(armTicksToNs(armGetSystemTick()) / 1000000ULL), b);
        fclose(f);
    }
    mutexUnlock(&g_logMtx);
}

// Сторож (діагностика): головний цикл позначає крок, окремий потік на іншому ядрі пише в журнал, якщо крок стоїть понад 2 с.
static std::atomic<const char*> g_stage{ "" };
static std::atomic<u64> g_stageTick{ 0 };
static Thread g_dog;
static void ostage(const char* where) { g_stage.store(where, std::memory_order_relaxed); g_stageTick.store(armGetSystemTick(), std::memory_order_relaxed); }
static void dogLoop(void*) {
    bool stuck = false;
    for (;;) {
        svcSleepThread(500'000'000ULL);
        const u64 at = g_stageTick.load(std::memory_order_relaxed);
        if (!at) continue;
        const u64 ms = armTicksToNs(armGetSystemTick() - at) / 1'000'000ULL;
        if (ms > 2000 && !stuck) { stuck = true; olog("watchdog: main loop stuck %lu ms at \"%s\"", (unsigned long)ms, g_stage.load()); }
        else if (ms <= 2000 && stuck) { stuck = false; olog("watchdog: main loop moving again"); }
    }
}
static void startDog() {
    for (int core : { 1, 2, -2 }) {
        if (R_FAILED(threadCreate(&g_dog, dogLoop, nullptr, nullptr, 0x2000, 0x20, core))) continue;
        if (R_SUCCEEDED(threadStart(&g_dog))) { olog("watchdog: core %d", core); return; }
        threadClose(&g_dog);
    }
    olog("watchdog: not started");
}

namespace {
// ---------- кольори (як в onyxshell) ----------
// Як швидкі налаштування Switch 2 у темній темі: нейтральний сірий фон, світліші рядки, чисто сірий текст
const Col INK = rgb(style::C_INK), INK2 = rgb(style::C_INK2), INK3 = rgb(style::C_INK3);
const Col PANEL = rgb(style::C_BG), CARD = rgb(style::C_ROW), CARD2 = rgb(style::C_ROW_HI), LINE = rgb(0xffffff, .06f);
unsigned ACCENT_HEX = 0x6b9bff;
Col ACCENT = rgb(0x6b9bff);                                      // колір акценту оболонки (theme.ini), читається при кожному відкритті
const Col DARK = rgb(style::C_INK_DARK), TRACK = rgb(style::C_TRACK), ON = rgb(style::C_INK);

// ---------- пружина для анімацій ----------
struct Spring {
    float x = 0, v = 0;
    // Дрібні кроки по 4 мс: кадр програмного рендера буває ~50 мс, і один великий крок робив пружину нестійкою —
    // коливання росли замість затухати, панель «скакала» без кінця.
    void step(float target, float dt, float freq, float damping) {
        const float w = 2 * float(M_PI) * freq;
        const int n = std::max(1, int(std::ceil(dt / .004f)));
        const float h = dt / n;
        for (int i = 0; i < n; i++) { v += (-w * w * (x - target) - 2 * damping * w * v) * h; x += v * h; }
    }
    bool moving(float target) const { return std::fabs(x - target) > .002f || std::fabs(v) > .01f; }
};

// ---------- мова: та сама, що в onyxshell (config.ini, lang=0 — українська, 1 — English) ----------
int g_lang = 0;
void loadLang() {
    g_lang = 0;
    if (FILE* f = fopen("sdmc:/config/onyxshell/config.ini", "r")) {
        char line[128];
        while (fgets(line, sizeof line, f)) if (!strncmp(line, "lang=", 5)) g_lang = atoi(line + 5);
        fclose(f);
    }
}
const char* T(const char* uk) {
    static const char* const EN[][2] = {
    { "Забути пристрій?  A — так · B — ні", "Forget device?  A yes · B no" },
    { "Знайти пристрій", "Find device" }, { "Зупинити пошук", "Stop scanning" }, { "Збережено", "Saved" },
    { "Увімкнути Bluetooth", "Turn on Bluetooth" }, { "Bluetooth недоступний", "Bluetooth unavailable" },
    { "Пристроїв немає", "No devices" }, { "Не вдалося змінити підключення", "Could not change connection" },
    { "Підключення…", "Connecting…" }, { "Увімкніть на навушниках режим сполучення", "Put the headphones in pairing mode" },
    { "A — підключити · Y — забути", "A connect · Y forget" }, { "A — відключити", "A disconnect" }, { "A — підключити", "A connect" },
    { "Панель", "Panel" }, { "Музика", "Music" }, { "Плеєр недоступний", "Player unavailable" },
    { "Додай MP3 до /music", "Add MP3 files to /music" }, { "Пошук…", "Scanning…" },
    { "Режим", "Mode" }, { "По порядку", "In order" }, { "Випадково", "Shuffle" },
    { "Повтор треку", "Repeat track" }, { "Не вдалося відтворити MP3", "Could not play MP3 files" },
    { " ГБ", " GB" },
    { "Автояскравість", "Auto-brightness" },
    { "Вимкнено", "Off" },
    { "Вільно на SD", "Free on SD" },
    { "Головна", "Home" },
    { "Гра працює", "Running" },
    { "За датчиком світла", "Uses the light sensor" },
    { "Звук і екран", "Sound & screen" },
    { "Літак", "Airplane" },
    { "Мережа", "Network" },
    { "Не підключено", "Not connected" },
    { "Продуктивність", "Performance" },
    { "Режим польоту", "Airplane mode" },
    { "Сховати", "Hide" },
    { "Сон", "Sleep" }, { "Закрити гру", "Close game" },
    { "Налаштування", "Settings" }, { "Живлення", "Power" }, { "Автояскравість", "Auto-brightness" }, { "Режим польоту", "Airplane mode" },
    { "Перезавантажити", "Restart" }, { "Вимкнути", "Power off" },
    { "Закрити гру?", "Close the game?" }, { "Ні", "No" }, { "Так", "Yes" }, { "Очистити все", "Clear all" }, { "ГБ", "GB" },
    { "Режим сну", "Sleep mode" }, { "Заряджено", "Charged" }, { "Заряджається", "Charging" }, { "Низький заряд", "Battery low" },
    { "Знімок збережено", "Screenshot saved" }, { "Знімок не вдався", "Screenshot failed" }, { "Відео збережено", "Video saved" }, { "Відео не вдалося", "Video failed" },
    { "Температура", "Temperature" },
    { "Передача на Switch", "Sending to Switch" }, { "Передача на ПК", "Sending to PC" }, { "Оновлення оболонки", "Shell update" },
    { "Натисни тричі", "Press any button 3 times" }, { "Готово", "Done" }, { "Помилка", "Failed" }, { " МБ", " MB" },
    };
    if (g_lang != 1) return uk;
    for (auto& e : EN) if (!strcmp(e[0], uk)) return e[1];
    return uk;
}

// ---------- система ----------
// Коротка плашка від onyxshell («гру видалено», «не вдалося запустити»…): один рядок у toast.txt
std::string loadToast() {
    std::string msg;
    if (FILE* f = fopen("sdmc:/config/onyxshell/toast.txt", "r")) {
        char line[512];
        if (fgets(line, sizeof line, f)) msg = line;
        fclose(f);
    }
    while (!msg.empty() && (msg.back() == '\n' || msg.back() == '\r')) msg.pop_back();
    return msg;
}

Result enableInput(bool enable, u64 aruid) {                   // hid:sys 503: кому з процесів іти кнопкам
    const struct { u8 permit; u64 aruid; } in = { enable, aruid };
    return serviceDispatchIn(hidsysGetServiceSession(), 503, in);
}

void takeInput(bool overlay) {                                   // поки панель відкрита — кнопки лише їй, а не грі
    u64 pid = 0;
    for (u64 id = 0x0100000000001000ULL; id < 0x0100000000001020ULL; id++) {
        if (id == 0x010000000000100CULL) continue;               // це ми самі
        pid = 0;
        if (R_SUCCEEDED(pmdmntGetProcessId(&pid, id)) && pid) enableInput(!overlay, pid);
    }
    pid = 0;
    if (R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid)) && pid) enableInput(!overlay, pid);
    enableInput(true, 0);
}

// Запобіжник: два старти поспіль без 15 с стабільної роботи — вимикаємо себе й перезавантажуємось у системний оверлей.
const char* kOvlGuard = "sdmc:/config/onyxshell/ovl_guard";
void bootGuard() {
    int n = 0;
    if (FILE* f = fopen(kOvlGuard, "r")) { if (fscanf(f, "%d", &n) != 1) n = 0; fclose(f); }
    if (n >= 2) {
        olog("boot guard: %d failed starts -> back to the system overlay", n);
        rename("sdmc:/atmosphere/contents/010000000000100C/exefs.nsp", "sdmc:/atmosphere/contents/010000000000100C/exefs.nsp.off");
        if (FILE* f = fopen(kOvlGuard, "w")) { fputs("0", f); fclose(f); }
        if (R_SUCCEEDED(bpcInitialize())) bpcRebootSystem();
        for (;;) svcSleepThread(1'000'000'000ULL);
    }
    if (FILE* f = fopen(kOvlGuard, "w")) { fprintf(f, "%d", n + 1); fclose(f); }
}
void bootOk() { if (FILE* f = fopen(kOvlGuard, "w")) { fputs("0", f); fclose(f); } }

float brightness() { float v = .5f; if (okLbl) lblGetCurrentBrightnessSetting(&v); return v; }
void setBrightness(float v) { if (okLbl) lblSetCurrentBrightnessSetting(std::clamp(v, 0.f, 1.f)); }
bool autoBrightness() { bool b = false; if (okLbl) lblIsAutoBrightnessControlEnabled(&b); return b; }
void setAutoBrightness(bool on) { if (okLbl) { if (on) lblEnableAutoBrightnessControl(); else lblDisableAutoBrightnessControl(); } }
// Гучність — та, що й у кнопок гучності та швидких налаштувань: рівень поточного виходу (min…max), а не «головна
// гучність виходу» (окрема шкала поверх, її змінюють лише явні команди). Так само робить Ultrahand Overlay.
bool volumeRange(AudioTarget& tg, s32& lo, s32& hi) {
    lo = 0; hi = 15;
    if (!okAud || R_FAILED(audctlGetActiveOutputTarget(&tg))) return false;
    if (R_FAILED(audctlGetTargetVolumeMin(&lo))) lo = 0;
    if (R_FAILED(audctlGetTargetVolumeMax(&hi)) || hi <= lo) hi = lo + 15;
    return true;
}
s32 volumeSteps() { AudioTarget tg; s32 lo, hi; volumeRange(tg, lo, hi); return hi - lo; }
// Read-only snapshot for troubleshooting routing changes. Never log on every key repeat.
void logAudioRoute(const char* reason) {
    if (!okAud) { olog("audio %s: audctl unavailable",reason); return; }
    AudioTarget target=AudioTarget_Invalid;
    Result rc=audctlGetActiveOutputTarget(&target);
    if (R_FAILED(rc) || target==AudioTarget_Invalid) {
        olog("audio %s: no output, rc=0x%X",reason,rc);
        return;
    }
    s32 level=-1, maxLevel=-1;
    float master=-1.f;
    bool mute=false;
    if (R_FAILED(audctlGetTargetVolume(&level,target))) level=-1;
    if (R_FAILED(audctlGetTargetVolumeMax(&maxLevel))) maxLevel=-1;
    if (R_FAILED(audctlGetSystemOutputMasterVolume(&master))) master=-1.f;
    int muted=R_SUCCEEDED(audctlIsTargetMute(&mute,target)) ? int(mute) : -1;
    olog("audio %s: target=%d level=%d/%d mute=%d masterPct=%d",
         reason,int(target),int(level),int(maxLevel),muted,master<0 ? -1 : int(std::lround(master*100)));
}

float volume() {
    AudioTarget tg; s32 lo, hi, v = 0;
    if (!volumeRange(tg, lo, hi) || R_FAILED(audctlGetTargetVolume(&v, tg))) return .5f;
    return std::clamp(float(v - lo) / float(hi - lo), 0.f, 1.f);
}
void setVolume(float f) {
    AudioTarget tg; s32 lo, hi;
    if (!volumeRange(tg, lo, hi)) return;
    const s32 lvl = lo + s32(std::lround(std::clamp(f, 0.f, 1.f) * (hi - lo)));
    audctlSetTargetVolume(tg, lvl);
    // як кнопки гучності: рівень зберігається в налаштуваннях свого виходу — після перезавантаження не скидається
    SetSysAudioDevice dev;
    if (tg == AudioTarget_Speaker) dev = SetSysAudioDevice_Console;
    else if (tg == AudioTarget_Headphone) dev = SetSysAudioDevice_Headphone;
    else if (tg == AudioTarget_Tv) dev = SetSysAudioDevice_Tv;
    else return;                                                  // USB / Bluetooth — лише встановити
    SetSysAudioVolume sv{};
    if (R_SUCCEEDED(setsysGetAudioVolume(dev, &sv)) && sv.volume != lvl) { sv.volume = u8(lvl); setsysSetAudioVolume(dev, &sv); }
}
bool wifiOn() { bool e = true; if (okNifm) nifmIsWirelessCommunicationEnabled(&e); return e; }
void setWifi(bool on) { if (okNifm) nifmSetWirelessCommunicationEnabled(on); }
int wifiBars() {                                                 // 0..3 — як у верхній панелі оболонки; -1 — немає з'єднання
    NifmInternetConnectionType t; u32 s = 0; NifmInternetConnectionStatus st;
    if (!okNifm || R_FAILED(nifmGetInternetConnectionStatus(&t, &s, &st)) || st != NifmInternetConnectionStatus_Connected) return -1;
    if (t == NifmInternetConnectionType_Ethernet) return 3;
    return int(std::min<u32>(3, s));
}
u32 batteryPct() { u32 p = 100; if (okPsm) psmGetBatteryChargePercentage(&p); return p; }
bool charging() { PsmChargerType c = PsmChargerType_Unconnected; if (okPsm) psmGetChargerType(&c); return c != PsmChargerType_Unconnected; }
bool hapticsOn() {                                               // як в оболонці: config.ini haptics=
    bool on = true;
    if (FILE* f = fopen("sdmc:/config/onyxshell/config.ini", "r")) {
        char line[128];
        while (fgets(line, sizeof line, f)) if (!strncmp(line, "haptics=", 8)) on = atoi(line + 8) != 0;
        fclose(f);
    }
    return on;
}
bool soundsOn() {                                                // як в оболонці: config.ini sounds=
    bool on = true;
    if (FILE* f = fopen("sdmc:/config/onyxshell/config.ini", "r")) {
        char line[128];
        while (fgets(line, sizeof line, f)) if (!strncmp(line, "sounds=", 7)) on = atoi(line + 7) != 0;
        fclose(f);
    }
    return on;
}
bool btOn() { bool e = true; setsysGetBluetoothEnableFlag(&e); return e; }
void setBt(bool on) { setsysSetBluetoothEnableFlag(on); }

float temperature() {
    if (!okTs) return 0;
    if (hosversionAtLeast(14, 0, 0)) {
        TsSession s; float t = 0;
        if (R_SUCCEEDED(tsOpenSession(&s, TsDeviceCode_LocationExternal))) { tsSessionGetTemperature(&s, &t); tsSessionClose(&s); }
        return t;
    }
    s32 t = 0; tsGetTemperature(TsLocation_External, &t); return float(t);
}

void sdSpace(s64& freeB, s64& totalB) {
    freeB = totalB = 0;
    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    if (fs) { fsFsGetFreeSpace(fs, "/", &freeB); fsFsGetTotalSpace(fs, "/", &totalB); }
}

std::string clockNow() {
    u64 t = 0;
    if (!okTime || R_FAILED(timeGetCurrentTime(TimeType_UserSystemClock, &t))) return "";
    TimeCalendarTime c; TimeCalendarAdditionalInfo ai;
    if (R_FAILED(timeToCalendarTimeWithMyRule(t, &c, &ai))) return "";
    char b[8]; snprintf(b, sizeof b, "%02d:%02d", c.hour, c.minute);
    return b;
}

// ---------- стан панелі ----------
// Панель керування — як швидкі налаштування Switch 2: справа на всю висоту, рядки пунктів, унизу круглі кнопки
// налаштувань і живлення. Одна й та сама панель і в меню, і в грі; лаунчер лише відкриває її.
// Рядки, як у швидких налаштуваннях Switch 2: сон, автояскравість, яскравість, гучність, режим польоту;
// унизу — круглі кнопки налаштувань оболонки й живлення
enum Row { RSleep, RAuto, RBright, RVol, RPlane, RSys };

// Розмітка шару 520×720 (у пікселях екрана 1280×720)
constexpr float LX = 1280 - gfx::W;                               // де стоїть панель на екрані
constexpr float PX = (1280 - gfx::W) / 2.f;                        // вікно живлення — по центру
constexpr float MX0 = 22, MX1 = gfx::W - 22, MW = MX1 - MX0;

struct Hit { float x, y, w, h; int kind, row, col; };          // kind: 0 пункт, 2 пункт живлення
struct Ui {
    int row = 0, col = 0;
    std::vector<int> rows;
    float bright = .5f, vol = .5f, temp = 0;
    bool wifi = true, bt = true, plane = false, autoB = false, charging = false, headset = false;
    int bars = 0; u32 pct = 100;
    s64 sdFree = 0, sdTotal = 0;
    std::string clock;
    float brightShown = .5f, volShown = .5f, autoFill = 0, planeFill = 0, knobB = 0, knobV = 0;
    Spring slide, ring[5];
    Spring press[16];                                             // «підстрибування» при натисканні: 0–5 рядки, 6–7 налаштування / живлення, 9–11 пункти живлення
    bool power = false; int prow = 0;
    bool copy = false;                                            // вікно передачі файлів (Onyx Bridge)
    bool ringInit = false;
    std::vector<Hit> hits;
    int dragRow = -1;
} ui;
// Де на екрані смуга того, що зараз відкрите
float layerX() { return ui.power && !ui.copy ? PX : LX; }
void openPower() { ui.power = true; ui.prow = 0; ui.ringInit = false; ui.slide = { 0, 0 }; }   // з панелі — картка з'являється сама
float pressK(int k) { return 1.f + ui.press[k].x * .03f; }      // масштаб кнопки, що «підстрибує»
void pressFx(int k) { ui.press[k].v = -2.5f; }

// ---------- передача файлів через Onyx Bridge ----------
// onyxshell пише стан у transfer.txt і на початку передачі підключається до «onyx:cp». Тоді оверлей читає файл
// чотири рази на секунду, поки передача не скінчиться. Поруч із налаштуваннями — кругла кнопка з кільцем прогресу.
struct CopyUi {
    u32 seq = 0; char kind = 'U'; int state = -1;                 // -1 — передач ще не було; 0 іде, 1 готово, 2 помилка
    u64 done = 0, total = 0; std::string name;
    u64 changedAt = 0, endedAt = 0, polledAt = 0;
    bool polling = false, button = false, autoOpened = false, dismissed = false, seen = false;   // seen — помилку вже показали у вікні
    float shown = 0;                                              // кільце прогресу, плавно
} cp;
float copyFrac() { return cp.state == 1 ? 1.f : cp.total ? float(double(cp.done) / double(cp.total)) : 0.f; }
int sysBtn(int col) { return cp.button ? col : col + 1; }         // кнопки внизу: 0 передача, 1 налаштування, 2 живлення

bool readCopy(u64 now) {                                          // true — стан змінився
    FILE* f = fopen("sdmc:/config/onyxshell/transfer.txt", "r");
    if (!f) return false;
    unsigned seq = 0; char k[4] = {}; int st = 0; unsigned long long d = 0, t = 0; char name[256] = {};
    const bool ok = fscanf(f, "%u %3s %d %llu %llu", &seq, k, &st, &d, &t) == 5;
    if (ok) { fgetc(f); if (!fgets(name, sizeof name, f)) name[0] = 0; }
    fclose(f);
    if (!ok || st < 0 || st > 2) return false;
    std::string nm = name;
    while (!nm.empty() && (nm.back() == '\n' || nm.back() == '\r')) nm.pop_back();
    if (seq == cp.seq && st == cp.state && d == cp.done && t == cp.total) return false;
    const bool ended = st > 0 && (seq != cp.seq || cp.state <= 0);
    cp.seq = seq; cp.kind = k[0]; cp.state = st; cp.done = d; cp.total = t; cp.name = nm;
    cp.changedAt = now;
    if (ended) cp.endedAt = now;
    return true;
}

std::string sizeText(u64 b) {
    char t[32];
    if (b >= 1000ULL * 1024 * 1024) snprintf(t, sizeof t, "%.2f", double(b) / (1024.0 * 1024 * 1024));
    else snprintf(t, sizeof t, "%.1f", double(b) / (1024.0 * 1024));
    return std::string(t) + T(b >= 1000ULL * 1024 * 1024 ? " ГБ" : " МБ");
}

void buildRows() {
    ui.rows = { RSleep, RAuto, RBright, RVol, RPlane, RSys };
    ui.row = std::clamp(ui.row, 0, std::max(0, int(ui.rows.size()) - 1));
}
int colsOf(int row) { return row == RSys ? (cp.button ? 3 : 2) : 1; }

bool headsetNow();                                                // нижче, поруч із вкладкою Bluetooth
void refresh() {
    ui.bright = brightness(); ui.vol = volume(); ui.autoB = autoBrightness();
    ui.wifi = wifiOn(); ui.bt = btOn(); ui.plane = !ui.wifi && !ui.bt; ui.bars = wifiBars();
    ui.headset = headsetNow();
    ui.pct = batteryPct(); ui.charging = charging();
    sdSpace(ui.sdFree, ui.sdTotal);
    ui.clock = clockNow();
    ui.temp = temperature();
}

void togglePlane() { ui.plane = !ui.plane; setWifi(!ui.plane); setBt(!ui.plane); ui.wifi = ui.bt = !ui.plane; }   // режим польоту: Wi-Fi і Bluetooth разом

// ---------- значки (k — масштаб: 1 ≈ 22 px) ----------
// Значки — спільні векторні (source/icons.hpp), той самий вигляд, що в доці лаунчера; тут лише «перо» для нашого рушія.
struct OvPen : icons::Pen {
    Col c;
    explicit OvPen(Col col) : c(col) {}
    void poly(const float* xy, int n, float w, bool closed) override {
        for (int i = 0; i + 1 < n; i++) line(xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], w, c);
        if (closed && n > 2) line(xy[2 * n - 2], xy[2 * n - 1], xy[0], xy[1], w, c);
    }
    void arc(float cx, float cy, float r, float a0, float a1, float w) override { gfx::arc(cx, cy, r, a0, a1, w, c); }
    void dot(float cx, float cy, float r) override { circle(cx, cy, r, c); }
    void fill(const float* xy, int n) override { polygon(xy, n, c); }
    void fillPaths(const float* xy, const int* counts, const bool*, int nc) override { polygons(xy, counts, nc, c); }   // парність сама робить отвори
    void bar(float x0, float y0, float x1, float y1, float w) override {   // рівні кінці: коротший на пів товщини з кожного боку
        const float dx = x1 - x0, dy = y1 - y0, l = std::max(1e-3f, std::sqrt(dx * dx + dy * dy)), e = std::min(w / 2, l / 2) / l;
        line(x0 + dx * e, y0 + dy * e, x1 - dx * e, y1 - dy * e, w, c);
    }
};
#include "player_svg.hpp"
void ico(icons::Id id, float cx, float cy, Col c, float k = 1) { OvPen p(c); icons::draw(p, id, cx, cy, 25 * k); }
void iconPlane(float cx, float cy, Col c, float k = 1) { ico(icons::Plane, cx, cy, c, k); }
void iconSpeaker(float cx, float cy, Col c, float k = 1) { ico(icons::Speaker, cx, cy, c, k); }
void iconSun(float cx, float cy, Col c, float k = 1) { ico(icons::Sun, cx, cy, c, k); }
void iconGear(float cx, float cy, Col c, float k = 1) { ico(icons::Settings, cx, cy, c, k); }
void iconPower(float cx, float cy, Col c, float k = 1) { ico(icons::Power, cx, cy, c, k); }
void iconMoon(float cx, float cy, Col c, float k = 1) { ico(icons::Moon, cx, cy, c, k); }
void iconRestart(float cx, float cy, Col c, float k = 1) { ico(icons::Restart, cx, cy, c, k); }
void iconBell(float cx, float cy, Col c, float k = 1) {
    arc(cx, cy - 1 * k, 6 * k, float(M_PI), 2 * float(M_PI), 1.9f * k, c);
    line(cx - 6 * k, cy - 1 * k, cx - 6 * k, cy + 5 * k, 1.9f * k, c); line(cx + 6 * k, cy - 1 * k, cx + 6 * k, cy + 5 * k, 1.9f * k, c);
    line(cx - 8.5f * k, cy + 6 * k, cx + 8.5f * k, cy + 6 * k, 1.9f * k, c);
    arc(cx, cy + 8 * k, 2.2f * k, 0, float(M_PI), 1.9f * k, c);
}
void iconBell(float cx, float cy, Col c, float k);
void iconTransfer(float cx, float cy, bool up, Col c, float k = 1) {   // стрілка в лоток: вгору — на Switch, вниз — на ПК
    const float w = 2.2f * k, tip = up ? cy - 9 * k : cy + 4 * k, tail = up ? cy + 4 * k : cy - 9 * k, head = up ? cy - 3.5f * k : cy - 1.5f * k;
    line(cx, tail, cx, tip, w, c);
    line(cx - 5.5f * k, head, cx, tip, w, c); line(cx + 5.5f * k, head, cx, tip, w, c);
    line(cx - 8 * k, cy + 9 * k, cx + 8 * k, cy + 9 * k, w, c);
    line(cx - 8 * k, cy + 5 * k, cx - 8 * k, cy + 9 * k, w, c); line(cx + 8 * k, cy + 5 * k, cx + 8 * k, cy + 9 * k, w, c);
}
// кільце прогресу передачі: доріжка й заповнення від верху за годинниковою стрілкою; помилка — червоним
void copyRing(float cx, float cy, float r, float w) {
    const float f = std::clamp(cp.shown, 0.f, 1.f), a0 = -float(M_PI) / 2;
    arc(cx, cy, r, 0, 2 * float(M_PI), w, TRACK);
    if (f > .005f) arc(cx, cy, r, a0, a0 + 2 * float(M_PI) * f, w, cp.state == 2 ? rgb(0xff8a80) : ACCENT);
}
void iconOsd(int kind, float cx, float cy, Col c) {               // плашки сповіщень: 0 камера, 1 батарея, 2 заряджання, 3 відео, 4 дзвіночок
    if (kind == 4) { iconBell(cx, cy, c, 1.1f); return; }
    if (kind == 0 || kind == 3) {
        roundStroke(cx - 11, cy - 7, 22, 15, 4, 2, c);
        if (kind == 0) { roundStroke(cx - 4, cy - 3.5f, 8, 8, 4, 1.9f, c); round(cx - 5, cy - 10, 10, 4, 1.5f, c); }
        else tri(cx + 11, cy, cx + 15, cy - 4, cx + 15, cy + 4, c);
        return;
    }
    roundStroke(cx - 12, cy - 6, 22, 12, 3, 2, c);
    rect(cx + 10, cy - 2.5f, 2.5f, 5, c);
    if (kind == 2) { tri(cx + 1, cy - 5, cx - 4, cy + 1, cx, cy + 1, c); tri(cx - 1, cy + 5, cx + 4, cy - 1, cx, cy - 1, c); }
    else rect(cx - 9, cy - 3, 4, 6, c);
}

// Верх панелі: Wi-Fi, батарея, відсоток, годинник — ті самі розміри й кольори, що у верхній панелі оболонки.
// Рядок статусу: годинник, Wi-Fi (або літак), відсоток, батарея — ті самі розміри й кольори, що в лаунчері (App::drawStatus).
void drawStatus(float right, float cy) {
    const bool low = ui.pct <= 15 && !ui.charging;
    const Col dim = rgb(style::C_ICON_DIM), red = rgb(style::C_BAT_LOW);
    const float bh = 18, bw = bh * 54 / 32;                       // батарея — за стоковим значком (icons::battery), як у лаунчері
    float x = right - bw;
    {
        OvPen frame(low ? red : INK), level(ui.charging ? rgb(style::C_BAT_CHARGE) : low ? red : INK), bolt(INK), edge(rgb(0x000000));
        icons::battery(frame, level, ui.charging ? &bolt : nullptr, &edge, x, cy - bh / 2, bh, ui.pct / 100.f);
    }
    const Col pc = low ? red : INK;
    x -= 10;
    text("%", 12, Medium, x, cy + 2, pc, Right);
    x -= textWidth("%", 12, Medium) + 1;
    char num[8]; snprintf(num, sizeof num, "%u", ui.pct);
    text(num, 18, Medium, x, cy, pc, Right);
    x -= textWidth(num, 18, Medium) + 14 + 24;
    if (ui.plane) {
        const float cx = x + 12;
        line(cx, cy - 9.5f, cx, cy + 6.5f, 2.4f, INK);
        line(cx - 10, cy + 2.5f, cx, cy - 3.5f, 2.4f, INK); line(cx, cy - 3.5f, cx + 10, cy + 2.5f, 2.4f, INK);
        line(cx - 4.5f, cy + 9.5f, cx, cy + 6, 2.4f, INK); line(cx, cy + 6, cx + 4.5f, cy + 9.5f, 2.4f, INK);
    } else {
        const bool conn = ui.wifi && ui.bars >= 0;
        for (int p = 0; p < 3; p++) {                             // сектор — є з'єднання; середня — 2 рівні; зовнішня — 3
            OvPen pen(conn && (p == 0 || ui.bars >= p + 1) ? INK : dim);
            icons::wifiPart(pen, p, x + 12, cy, 26);
        }
    }
    if (ui.headset && !ui.plane) {                                // навушники з Bluetooth: ліворуч від Wi-Fi
        const float bx = x - 18, hx = x - 34;                     // bx — значок Bluetooth, hx — навушники
        arc(hx, cy + 2, 7.5f, float(M_PI), 2 * float(M_PI), 2.2f, INK);
        round(hx - 10, cy + 1, 5, 9, 2, INK); round(hx + 5, cy + 1, 5, 9, 2, INK);
        ico(icons::Bluetooth, bx, cy, INK, .56f);
        x -= 44;
    }
    x -= 14;
    text(ui.clock, 20, Semi, x, cy, INK, Right);
}

void focusRing(float rt[5], bool has, float dt) {
    if (!has) return;
    if (!ui.ringInit) { for (int k = 0; k < 5; k++) ui.ring[k] = { rt[k], 0 }; ui.ringInit = true; }
    for (int k = 0; k < 5; k++) ui.ring[k].step(rt[k], dt, 5.5f, .62f);   // рамка їде на пружині, як у меню
    // перелив, як у рамки в оболонці (з акценту); кут сталий — панель над грою не перемальовується без потреби
    const float w = ui.ring[2].x, h = ui.ring[3].x;
    roundStrokeShimmer(ui.ring[0].x, ui.ring[1].x, w, h, std::max(4.f, ui.ring[4].x), FOCUS_W,
                       rgb(style::hueShift(ACCENT_HEX, style::SHIMMER_A0)), rgb(style::hueShift(ACCENT_HEX, style::SHIMMER_A1)),
                       rgb(style::hueShift(ACCENT_HEX, style::SHIMMER_H0, style::SHIMMER_HV)), rgb(style::hueShift(ACCENT_HEX, style::SHIMMER_H1, style::SHIMMER_HV)),
                       style::SHIMMER_HA, w * .5f, h * .35f);
}

// ---------- вікно живлення (утримання кнопки живлення або значок на панелі): картка по центру екрана ----------
namespace pw {
constexpr float W = 400, PAD = 18, ROW = 72, GAP = 12, H = 2 * PAD + 3 * ROW + 2 * GAP;
constexpr float X = (gfx::W - W) / 2, Y = (gfx::H - H) / 2;       // у смузі 520×720, що стоїть посередині екрана
}

void drawPower(float dt) {
    setActiveRows(gfx::H);
    begin();
    ui.hits.clear();
    const float k = std::clamp(ui.slide.x, 0.f, 1.f), oy = (1 - k) * 18;
    round(pw::X, pw::Y + oy, pw::W, pw::H, R_L, PANEL);
    roundStroke(pw::X, pw::Y + oy, pw::W, pw::H, R_L, 1, LINE);   // тонкий край — щоб картку було видно й на темній грі
    const char* names[3] = { "Режим сну", "Перезавантажити", "Вимкнути" };
    const float x = pw::X + pw::PAD, w = pw::W - 2 * pw::PAD, h = pw::ROW;
    float y = pw::Y + pw::PAD + oy, rt[5] = {};
    for (auto& sp : ui.press) sp.step(0, dt, 6.f, .45f);
    for (int i = 0; i < 3; i++) {
        const float pk = pressK(9 + i);
        round(x + w * (1 - pk) / 2, y + h * (1 - pk) / 2, w * pk, h * pk, R_S, CARD);
        const float ix = x + 36, iy = y + h / 2;
        if (i == 0) iconMoon(ix, iy, INK2, 1.25f); else if (i == 1) iconRestart(ix, iy, INK2, 1.25f); else iconPower(ix, iy, INK2, 1.25f);
        text(T(names[i]), 20, Medium, x + 72, iy, INK);
        if (ui.prow == i) { rt[0] = x - 6; rt[1] = y - 6; rt[2] = w + 12; rt[3] = h + 12; rt[4] = R_S + 6; }
        ui.hits.push_back({ x, y, w, h, 2, i, 0 });
        y += h + pw::GAP;
    }
    if (k < 1) ui.ringInit = false;                               // поки картка з'являється, рамка їде разом із нею
    focusRing(rt, true, dt);
    fade(k);
    end();
}

// ---------- вікно передачі файлів (саме, коли почалась передача, або кнопка біля налаштувань) ----------
void drawCopy(float dt) {
    setActiveRows(gfx::H);
    begin();
    ui.hits.clear();
    const float ox = (1 - ui.slide.x) * (gfx::W + 40);
    rect(ox, 0, gfx::W, gfx::H, PANEL);
    rect(ox, 0, 1, gfx::H, LINE);
    cp.shown += (copyFrac() - cp.shown) * std::min(1.f, dt * 10);
    if (cp.state == 2) cp.seen = true;
    const float cx = ox + gfx::W / 2.f, cy = 286, R = 78;
    circle(cx, cy, R, CARD);
    copyRing(cx, cy, R + 12, 6.f);
    char pct[8]; snprintf(pct, sizeof pct, "%d%%", int(std::lround(std::clamp(cp.shown, 0.f, 1.f) * 100)));
    text(pct, 34, Semi, cx, cy, cp.state == 2 ? rgb(0xff8a80) : INK, Center);
    float y = cy + R + 56;
    text(cp.name, 20, Medium, cx, y, INK, Center, gfx::W - 80);
    y += 34;
    const char* dir = cp.kind == 'D' ? "Передача на ПК" : cp.kind == 'S' ? "Оновлення оболонки" : "Передача на Switch";
    std::string status = cp.state == 2 ? T("Помилка") : cp.state == 1 ? std::string(T(dir)) + " · " + T("Готово") : T(dir);
    text(status, 17, Medium, cx, y, cp.state == 2 ? rgb(0xff8a80) : INK2, Center, gfx::W - 80);
    y += 30;
    if (cp.total) text(sizeText(cp.state == 1 ? cp.total : cp.done) + " / " + sizeText(cp.total), 15, Medium, cx, y, INK3, Center);
    end();
}

// ---------- панель ----------

struct Player {
    bool open=false, unavailable=false, tick=false;
    int row=1,col=1,first=0;
    unsigned revision=0;
    float preview=-1, amp=0, level=0, knob=0, volKnob=0;
    u64 waveTick=0;
} player;

// Вкладка Bluetooth: навушники (btm:sys) — підключені, збережені й знайдені. Рядок 0 — пошук, далі пристрої.
enum class BtState { Found, Saved, Connected };
struct BtDev { BtdrvAddress addr; std::string name; BtState state; };
struct Bt {
    bool confirmForget=false, open=false, ready=false, scanning=false, connecting=false, unavailable=false, failed=false;
    int row=0, first=0;
    u64 deadline=0;
    std::vector<BtDev> devs;
} bt;
constexpr int BT_ROWS=9;                                          // пристроїв на екрані; рядок пошуку стоїть окремо зверху
constexpr float BT_Y=72, BT_H=52, BT_STEP=56, BT_LIST_Y=BT_Y+BT_STEP+10;
int curTab() { return bt.open ? 2 : player.open ? 1 : 0; }

// Які вкладки показувати: у налаштуваннях оболонки (config.ini qmusic= / qbt=) «Музику» й «Bluetooth» можна вимкнути; «Панель» є завжди
bool g_tabMusic=true, g_tabBt=true;
void loadTabs() {
    g_tabMusic=g_tabBt=true;
    if (FILE* f=fopen("sdmc:/config/onyxshell/config.ini","r")) {
        char line[128];
        while (fgets(line,sizeof line,f)) {
            if (!strncmp(line,"qmusic=",7)) g_tabMusic=atoi(line+7)!=0;
            else if (!strncmp(line,"qbt=",4)) g_tabBt=atoi(line+4)!=0;
        }
        fclose(f);
    }
}
bool tabOn(int t) { return t==0 || (t==1 ? g_tabMusic : g_tabBt); }
int stepTab(int d) { for (int t=curTab()+d;t>=0 && t<=2;t+=d) if (tabOn(t)) return t; return curTab(); }

// Розкладка плеєра: одна картка (назва, хвиля-перемотка, кнопки), під нею гучність і список
namespace pl {
constexpr float CARD_Y=72, TITLE_Y=100, ARTIST_Y=124, SEEK_Y=166, TIME_Y=192, CTRL_Y=240, CARD_H=211;
constexpr float VOL_Y=CARD_Y+CARD_H+10, VOL_H=52, LIST_Y=VOL_Y+VOL_H+16, ROW_H=44, ROW_STEP=46;
constexpr int ROWS=7;
// Смуга, що перемальовується під час відтворення: хвиля з кільцем фокуса і час під нею. Нижче не заходить —
// інакше заливка зрізає верх кільця фокуса навколо кнопок (CTRL_Y - 27 - 5 = 208).
constexpr float WAVE_TOP=SEEK_Y-26, WAVE_BOT=TIME_Y+9;
static_assert(WAVE_BOT + 4 <= CTRL_Y - 27 - 5, "смуга хвилі заходить на кільце фокуса кнопок");
constexpr float SEEK_X0=22, SEEK_PAD=44;                          // доріжка перемотки: від x+22 до x+MW-22
constexpr float VOL_X0=56, VOL_PAD=84;                            // доріжка гучності: від x+56 завширшки MW-84 (праворуч — місце для рамки фокуса на 100 %)
}

void musicTab(bool open) {
    if (open==player.open) return;
    player.open=open;
    player.preview=-1;
    ui.dragRow=-1;
    ui.ringInit=false;
    if (open) player.unavailable=!music::scan();
}

void drawTabs(float ox) {
    float x=ox+MX0;
    if (!tabOn(1) && !tabOn(2)) return;                               // одна вкладка — перемикати нічого
    for (int i=0;i<3;++i) {
        if (!tabOn(i)) continue;
        auto label=i==2 ? "Bluetooth" : i ? T("Музика") : T("Панель");
        const float width=textWidth(label,15,Semi)+22;
        if (i==curTab()) round(x,20,width,36,18,CARD2);
        text(label,15,Semi,x+width/2,38,i==curTab() ? INK : INK2,Center);
        ui.hits.push_back({x,14,width,48,3,i,0});
        x+=width+4;
    }
}

std::string musicClock(u64 frames) {
    unsigned seconds=unsigned(frames/48000);
    char time[24];
    snprintf(time,sizeof time,"%u:%02u",seconds/60,seconds%60);
    return time;
}

// «Виконавець — Пісня» (або через « - ») → пісня крупно, виконавець під нею
void splitTitle(const std::string& s,std::string& song,std::string& artist) {
    for (const char* sep : { " — ", " – ", " - " }) {
        const size_t p=s.find(sep);
        if (p!=std::string::npos && p>0 && p+strlen(sep)<s.size()) { artist=s.substr(0,p); song=s.substr(p+strlen(sep)); return; }
    }
    song=s; artist.clear();
}

// Перемотка-хвиля, як у плеєрі Samsung: пройдене — синусоїда, що біжить, поки грає (розмах трохи дихає з гучністю треку),
// решта — рівна доріжка, на межі кружечок. На паузі хвиля плавно випрямляється. Фокус — кільце навколо кружечка, як у панелі.
void drawSeek(float x,const music::View& v,float rt[5]) {
    using namespace pl;
    const u64 now=armGetSystemTick();
    const float dt=player.waveTick ? std::min(.1f,float(armTicksToNs(now-player.waveTick))/1e9f) : .016f;
    player.waveTick=now;
    player.amp+=((v.playing && player.preview<0 ? 1.f : 0.f)-player.amp)*std::min(1.f,dt*5);
    float lv=0;
    for (int i=40;i<48;++i) lv+=v.envelope[i];
    player.level+=(std::clamp(lv/8,0.f,1.f)-player.level)*std::min(1.f,dt*8);
    const bool focus=player.row==0;
    player.knob+=((focus ? 1.f : 0.f)-player.knob)*std::min(1.f,dt*14);

    rect(x,WAVE_TOP,MW,WAVE_BOT-WAVE_TOP,CARD);
    const float x0=x+SEEK_X0, w=MW-SEEK_PAD, cy=SEEK_Y;
    const float f=player.preview>=0 ? player.preview : v.length ? std::min(1.f,float(v.frame)/v.length) : 0;
    const float xk=x0+w*f;
    if (xk<x0+w-2) round(xk,cy-2,x0+w-xk,4,2,TRACK);
    const float A=player.amp*(2.5f+4.5f*std::sqrt(player.level));
    if (A<.05f) { if (xk>x0) round(x0,cy-2,xk-x0,4,2,ACCENT); }  // хвиля випрямилась — одна смужка замість відрізків
    else {
        const float phase=float(armTicksToNs(now)%120'000'000'000ULL)/1e9f*5.f, k=2*float(M_PI)/32;
        float px=x0, py=cy;
        for (float sx=x0+3;;sx+=3) {
            const float xx=std::min(sx,xk);
            const float e=std::min(std::clamp((xx-x0)/12,0.f,1.f),std::clamp((xk-xx)/16,0.f,1.f));   // хвиля сходить нанівець на кінцях
            const float yy=cy+A*e*std::sin(k*(xx-x0)-phase);
            if (xx>px) line(px,py,xx,yy,4,ACCENT);
            px=xx; py=yy;
            if (xx>=xk) break;
        }
    }
    circle(xk,cy,8+2*player.knob,INK);
    if (focus) { const float kr=15; rt[0]=xk-kr-6; rt[1]=cy-kr-6; rt[2]=rt[3]=2*kr+12; rt[4]=kr+6; }
    text(musicClock(player.preview>=0 ? u64(f*v.length) : v.frame),13,Medium,x0,TIME_Y,INK2);
    text(v.length ? musicClock(v.length) : "–:––",13,Medium,x0+w,TIME_Y,INK2,Right);
}

void musicAction(int row,int col) {
    player.row=row; player.col=col;
    if (row==1 && col==3) { music::cycle(); return; }
    if (row==2 || row==0) return;
    if (!osnd::init(true)) { player.unavailable=true; return; }
    player.unavailable=false;
    if (row>=3) music::play(row-3);
    else if (col==1) music::toggle();
    else music::step(col==0 ? -1 : 1);
}
void musicKeys(u64 down) {
    auto v=music::view();
    if (!v.count) { if (down&HidNpadButton_A) player.unavailable=!music::scan(); return; }
    int d=(down&HidNpadButton_AnyLeft) ? -1 : (down&HidNpadButton_AnyRight) ? 1 : 0;
    if (down&HidNpadButton_AnyUp) player.row=std::max(0,player.row-1);
    if (down&HidNpadButton_AnyDown) player.row=std::min(2+v.count,player.row+1);
    if (d && player.row==1) player.col=std::clamp(player.col+d,0,3);
    if (d && player.row==0 && v.length) music::seek(u64(std::max<s64>(0,s64(v.frame)+d*480000)));
    if (d && (player.row==0 || player.row==2)) player.tick=true;
    if (d && player.row==2) music::volume(v.volume+5*d);
    if (down&HidNpadButton_A) { player.tick=true; musicAction(player.row,player.col); }
}

void drawMusic(float dt,const music::View& v,bool partial) {
    using namespace pl;
    if (partial) {                                               // відтворення: лише смуга з хвилею (і кільцем, якщо фокус на ній)
        float rt[5]{};
        drawSeek(MX0,v,rt);
        if (rt[2]>0) focusRing(rt,true,dt);
        end(int(WAVE_TOP),int(WAVE_BOT));
        return;
    }
    player.revision=v.revision;
    setActiveRows(gfx::H);
    begin();
    ui.hits.clear();
    float ox=(1-ui.slide.x)*(gfx::W+40), x=ox+MX0;
    rect(ox,0,gfx::W,gfx::H,PANEL);
    rect(ox,0,1,gfx::H,LINE);
    drawStatus(ox+MX1,38);
    drawTabs(ox);
    if (!v.count) {
        ui.ringInit=false;
        player.waveTick=armGetSystemTick();
        text(player.unavailable ? T("Плеєр недоступний") : v.scanning ? T("Пошук…") : T("Додай MP3 до /music"),
             17,Medium,x+MW/2,360,INK2,Center);
        end();
        return;
    }
    player.row=std::clamp(player.row,0,2+v.count);
    float rt[5]{};
    auto item=[&](int row,int col,float bx,float by,float w,float h,float radius) {
        ui.hits.push_back({bx,by,w,h,4,row,col});
        if (player.row==row && (row!=1 || player.col==col)) {
            rt[0]=bx-5; rt[1]=by-5; rt[2]=w+10; rt[3]=h+10; rt[4]=radius+5;
        }
    };

    // картка: назва, перемотка-хвиля, кнопки
    round(x,CARD_Y,MW,CARD_H,R_M,CARD);
    const std::string track=player.unavailable ? T("Плеєр недоступний") : v.error ? T("Не вдалося відтворити MP3") :
        v.index>=0 ? v.title : music::title(0);
    std::string song,artist;
    splitTitle(track,song,artist);
    text(song,19,Semi,x+22,artist.empty() ? (TITLE_Y+ARTIST_Y)/2 : TITLE_Y,INK,Left,MW-44);
    if (!artist.empty()) text(artist,15,Medium,x+22,ARTIST_Y,INK2,Left,MW-44);
    drawSeek(x,v,rt);
    ui.hits.push_back({x,WAVE_TOP,MW,WAVE_BOT-WAVE_TOP,4,0,1});
    for (int i=0;i<4;++i) {                                       // ⏮ ⏯ ⏭ по центру, порядок відтворення — праворуч
        const float cx=i<3 ? x+MW/2+84*(i-1) : x+MW-46, cy=CTRL_Y, r=i==1 ? 27:22;
        OvPen pen(i==1 ? DARK : i==3 && v.mode!=music::Ordered ? ACCENT : i==3 ? INK2 : INK);
        if (i==1) {
            circle(cx,cy,r,INK);
            if (v.playing) playerSvg::pause(pen,cx,cy,26);
            else playerSvg::play(pen,cx+1,cy,26);
        } else if (i==3) {
            if (v.mode==music::Ordered) playerSvg::ordered(pen,cx,cy,23);
            else if (v.mode==music::Shuffle) playerSvg::shuffle(pen,cx,cy,23);
            else playerSvg::repeatOne(pen,cx,cy,23);
        } else playerSvg::skip(pen,cx,cy,26,i==0 ? -1:1);
        item(1,i,cx-r,cy-r,r*2,r*2,r);
    }

    // гучність — той самий повзунок, що в панелі: у фокусі кружечок більшає і стає в кільце
    round(x,VOL_Y,MW,VOL_H,R_S,CARD);
    const float vy=VOL_Y+VOL_H/2, tx0=x+VOL_X0, tw=MW-VOL_PAD, fv=std::clamp(v.volume*.01f,0.f,1.f);
    player.volKnob+=((player.row==2 ? 1.f : 0.f)-player.volKnob)*std::min(1.f,dt*14);
    iconSpeaker(x+28,vy,INK2,.92f);
    round(tx0,vy-3,tw,6,3,TRACK);
    if (fv>0) round(tx0,vy-3,std::max(6.f,tw*fv),6,3,INK);
    circle(tx0+tw*fv,vy,10+2*player.volKnob,INK);
    ui.hits.push_back({x,VOL_Y,MW,VOL_H,4,2,1});
    if (player.row==2) { const float kr=15, kx=tx0+tw*fv; rt[0]=kx-kr-6; rt[1]=vy-kr-6; rt[2]=rt[3]=2*kr+12; rt[4]=kr+6; }

    // список
    const int maxFirst=std::max(0,v.count-ROWS);
    if (player.row>=3) player.first=std::clamp(player.first,player.row-3-ROWS+1,player.row-3);
    player.first=std::clamp(player.first,0,maxFirst);
    for (int i=0;i<ROWS && i+player.first<v.count;++i) {
        const int id=i+player.first;
        const float y=LIST_Y+i*ROW_STEP, cy=y+ROW_H/2;
        const bool current=id==v.index;
        if (player.row==id+3) round(x,y,MW,ROW_H,R_S,CARD);
        if (current) {                                           // зараз грає — три смужки еквалайзера; на паузі вони рівні
            const float hs[3]={ 7,13,9 };
            for (int b=0;b<3;++b) { const float h=v.playing ? hs[b] : 4; round(x+12+b*5,cy-h/2,3,h,1.5f,ACCENT); }
        }
        text(music::title(id),16,Medium,x+(current ? 34:16),cy,current ? ACCENT : INK,Left,MW-(current ? 52:32));
        item(id+3,1,x,y,MW,ROW_H,R_S);
    }
    if (maxFirst) {
        const float trackH=ROWS*ROW_STEP-(ROW_STEP-ROW_H), h=std::max(20.f,trackH*ROWS/v.count);
        round(x+MW+10,LIST_Y+(trackH-h)*player.first/maxFirst,4,h,2,alpha(INK,.45f));
    }
    focusRing(rt,rt[2]>0,dt);
    end();
}

// ---------- вкладка Bluetooth ----------
void btStopScan() { if (bt.scanning) { btmsysStopAudioDeviceDiscovery(); bt.scanning=false; } }
void btClose() {                                                  // сесію btm:sys тримаємо, лише поки вкладку видно
    bt.confirmForget=false;
    if (bt.ready) { btStopScan(); btmsysExit(); bt.ready=false; }
    bt.scanning=false;
}
void btRefresh() {
    ui.bt=btOn();
    BtdrvAddress keep{}; const bool keepRow=bt.row>=1 && bt.row<=int(bt.devs.size());   // фокус тримається за пристроєм, а не за номером рядка
    if (keepRow) keep=bt.devs[bt.row-1].addr;
    bt.devs.clear();
    if (!ui.bt) { bt.unavailable=false; bt.row=0; btClose(); return; }
    if (!bt.ready) bt.ready=hosversionAtLeast(13,0,0) && ports::exists("btm:sys") && R_SUCCEEDED(btmsysInitialize());
    bt.unavailable=!bt.ready;
    if (!bt.ready) { bt.row=0; bt.confirmForget=false; return; }
    if (bt.scanning && armGetSystemTick()>bt.deadline) btStopScan();
    bt.connecting=false;
    btmsysIsConnectingAudioDevice(&bt.connecting);
    auto add=[&](auto get,int max,BtState state) {
        BtmAudioDevice list[15]{};
        s32 count=0;
        if (R_FAILED(get(list,max,&count))) return;
        for (int i=0;i<std::min<s32>(count,max);++i) {
            const auto addr=list[i].addr;
            if (std::any_of(bt.devs.begin(),bt.devs.end(),[&](const BtDev& d){ return !memcmp(&d.addr,&addr,sizeof addr); })) continue;
            std::string name(list[i].name,strnlen(list[i].name,sizeof list[i].name));
            if (name.empty()) { char b[32]; snprintf(b,sizeof b,"Bluetooth %02X%02X",addr.address[4],addr.address[5]); name=b; }
            bt.devs.push_back({addr,name,state});
        }
    };
    add(btmsysGetConnectedAudioDevices,8,BtState::Connected);
    add(btmsysGetPairedAudioDevices,10,BtState::Saved);
    if (bt.scanning) add(btmsysGetDiscoveredAudioDevice,15,BtState::Found);
    bt.row=0;
    if (keepRow) for (int i=0;i<int(bt.devs.size());++i) if (!memcmp(&bt.devs[i].addr,&keep,sizeof keep)) { bt.row=i+1; break; }
    if (!bt.row || bt.devs[bt.row-1].state!=BtState::Saved) bt.confirmForget=false;
}
// Підключені Bluetooth-навушники: для значка в рядку статусу. Коли вкладку відкрито — список уже свіжий; інакше коротка сесія btm:sys.
bool headsetNow() {
    if (!ui.bt) return false;
    if (bt.ready) { for (const auto& d : bt.devs) if (d.state==BtState::Connected) return true; return false; }
    if (!hosversionAtLeast(13,0,0) || !ports::exists("btm:sys") || R_FAILED(btmsysInitialize())) return false;
    BtmAudioDevice list[8]{}; s32 n=0;
    const bool on=R_SUCCEEDED(btmsysGetConnectedAudioDevices(list,8,&n)) && n>0;
    btmsysExit();
    return on;
}
void btEnter() { bt.open=true; bt.row=0; bt.first=0; bt.failed=false; bt.confirmForget=false; ui.dragRow=-1; ui.ringInit=false; btRefresh(); }
void setTab(int t) {                                               // 0 панель, 1 музика, 2 Bluetooth
    if (t==curTab() || !tabOn(t)) return;
    if (bt.open) { bt.open=false; btClose(); }
    musicTab(t==1);
    if (t==2) btEnter();
}
void btAction(int row,bool forget=false) {
    if (row<0 || row>int(bt.devs.size()) || (forget && (!bt.confirmForget || !row || row!=bt.row))) return;
    bt.confirmForget=false;
    bt.row=row; bt.failed=false;
    if (row==0) {
        if (!btOn()) setBt(true);
        else if (bt.scanning) btStopScan();
        else if (bt.ready && R_SUCCEEDED(btmsysStartAudioDeviceDiscovery())) { bt.scanning=true; bt.deadline=armGetSystemTick()+armNsToTicks(30'000'000'000ULL); }
        else bt.failed=true;
    } else if (row<=int(bt.devs.size())) {
        const BtDev d=bt.devs[row-1];
        if (forget && d.state!=BtState::Saved) return;                              // забути можна лише збережений; пошук від цього не зупиняємо
        btStopScan();
        Result rc=0;
        if (forget) rc=btmsysRemoveAudioDevicePairing(d.addr);
        else rc=d.state==BtState::Connected ? btmsysDisconnectAudioDevice(d.addr) : btmsysConnectAudioDevice(d.addr);
        bt.failed=R_FAILED(rc);
    }
    btRefresh();
}
void btKeys(u64 down) {
    const int n=int(bt.devs.size());
    if (bt.confirmForget) {
        if (down&HidNpadButton_B) bt.confirmForget=false;
        else if (down&HidNpadButton_A) btAction(bt.row,true);
        else if (down) bt.confirmForget=false;
        return;
    }
    if (down&HidNpadButton_AnyUp) bt.row=std::max(0,bt.row-1);
    if (down&HidNpadButton_AnyDown) bt.row=std::min(n,bt.row+1);
    if (down&HidNpadButton_A) btAction(bt.row);
    else if ((down&HidNpadButton_Y) && bt.row>=1 && bt.devs[bt.row-1].state==BtState::Saved) { bt.failed=false; bt.confirmForget=true; }
}

struct BtTouch {
    int row=-1, origin=0;
    BtdrvAddress addr{};

    void begin(bool active,float x,float y) {
        row=-1;
        if (!active || x<MX0 || x>MX1 || y<BT_LIST_Y || y>=BT_LIST_Y+BT_ROWS*BT_STEP) return;
        origin=bt.first;
        row=origin+1+int((y-BT_LIST_Y)/BT_STEP);
        if (row<=int(bt.devs.size())) addr=bt.devs[row-1].addr;
        else row=0;
    }

    bool scroll(float dy) {
        if (row<0 || std::fabs(dy)<=14) return false;
        bt.confirmForget=false;
        int last=std::max(0,int(bt.devs.size())-BT_ROWS);
        bt.first=std::clamp(origin+int(std::round(dy/BT_STEP)),0,last);
        if (bt.row<=bt.first || bt.row>bt.first+BT_ROWS) bt.row=0;
        return true;
    }

    void tap(int target) {
        if (bt.confirmForget) { bt.confirmForget=false; return; }
        // Discovery can reorder devices between touch-down and release.
        if (target<0 || target>int(bt.devs.size())) return;
        if (target && (target!=row || memcmp(&addr,&bt.devs[target-1].addr,sizeof addr))) return;
        btAction(target);
    }
};

void drawBtDevice(const BtDev& d,float x,float y) {
    const float cy=y+BT_H/2;
    round(x,y,MW,BT_H,R_S,CARD);
    const bool connected=d.state==BtState::Connected;
    ico(icons::Bluetooth,x+28,cy,connected ? INK : INK2,.8f);
    const char* status=d.state==BtState::Saved ? T("Збережено") : "";
    const float reserve=connected ? 32.f : d.state==BtState::Saved ? textWidth(status,13,Medium)+14 : 0.f;
    text(d.name,16,connected ? Semi : Medium,x+54,cy,INK,Left,MW-70-reserve);
    if (connected) {
        const float cx=x+MW-27;
        circle(cx,cy,10,rgb(0x8de3c1));
        line(cx-4.5f,cy,cx-1.4f,cy+3.1f,2.2f,PANEL);
        line(cx-1.4f,cy+3.1f,cx+4.6f,cy-3.1f,2.2f,PANEL);
    } else if (d.state==BtState::Saved) text(status,13,Medium,x+MW-16,cy,INK2,Right);
}

void drawBt(float dt) {
    setActiveRows(gfx::H);
    begin();
    ui.hits.clear();
    float ox=(1-ui.slide.x)*(gfx::W+40), x=ox+MX0;
    rect(ox,0,gfx::W,gfx::H,PANEL);
    rect(ox,0,1,gfx::H,LINE);
    drawStatus(ox+MX1,38);
    drawTabs(ox);
    float rt[5]{};
    auto item=[&](int row,float by) {
        ui.hits.push_back({x,by,MW,BT_H,5,row,0});
        if (bt.row==row) { rt[0]=x-5; rt[1]=by-5; rt[2]=MW+10; rt[3]=BT_H+10; rt[4]=R_S+5; }
    };
    // рядок пошуку (або вмикання Bluetooth)
    round(x,BT_Y,MW,BT_H,R_S,CARD);
    const char* head=!ui.bt ? T("Увімкнути Bluetooth") : bt.scanning ? T("Зупинити пошук") : bt.connecting ? T("Підключення…") : T("Знайти пристрій");
    ico(ui.bt ? icons::Search : icons::Bluetooth,x+28,BT_Y+BT_H/2,INK,.86f);
    text(head,16,Medium,x+54,BT_Y+BT_H/2,INK,Left,MW-70);
    item(0,BT_Y);
    float hy=BT_LIST_Y;
    if (bt.unavailable || bt.devs.empty() || !ui.bt) {
        const char* msg=!ui.bt ? "" : bt.unavailable ? T("Bluetooth недоступний") : bt.scanning ? T("Увімкніть на навушниках режим сполучення") : T("Пристроїв немає");
        text(msg,15,Medium,x+MW/2,hy+40,INK2,Center,MW-20);
    }
    if (bt.row>=1) bt.first=std::clamp(bt.first,bt.row-BT_ROWS,bt.row-1);
    bt.first=std::clamp(bt.first,0,std::max(0,int(bt.devs.size())-BT_ROWS));
    for (int i=0;i<BT_ROWS && i+bt.first<int(bt.devs.size());++i) {
        const float y=hy+i*BT_STEP;
        drawBtDevice(bt.devs[i+bt.first],x,y);
        item(i+bt.first+1,y);
    }
    if (bt.confirmForget) text(T("Забути пристрій?  A — так · B — ні"),14,Medium,x+MW/2,gfx::H-30,rgb(0xff8a80),Center,MW);
    else if (bt.failed) text(T("Не вдалося змінити підключення"),14,Medium,x+MW/2,gfx::H-48,rgb(0xff8a80),Center,MW);
    else if (bt.row>=1 && bt.row<=int(bt.devs.size()))
        text(bt.devs[bt.row-1].state==BtState::Saved ? T("A — підключити · Y — забути") : bt.devs[bt.row-1].state==BtState::Connected ? T("A — відключити") : T("A — підключити"),13,Medium,x+MW/2,gfx::H-30,INK3,Center,MW);
    if (int(bt.devs.size())>BT_ROWS) {                                // смуга прокрутки, як у списку музики
        const float trackH=BT_ROWS*BT_STEP-(BT_STEP-BT_H), h=std::max(20.f,trackH*BT_ROWS/int(bt.devs.size())), maxFirst=float(int(bt.devs.size())-BT_ROWS);
        round(x+MW+10,BT_LIST_Y+(trackH-h)*bt.first/maxFirst,4,h,2,alpha(INK,.45f));
    }
    focusRing(rt,rt[2]>0,dt);
    end();
}

void draw(float dt) {
    setActiveRows(gfx::H);
    begin();
    ui.hits.clear();
    buildRows();
    const float ox = (1 - ui.slide.x) * (gfx::W + 40);               // висувається справа
    auto focused = [&](int row) { return ui.row < int(ui.rows.size()) && ui.rows[ui.row] == row; };
    float rt[5] = {}; bool hasRing = false;
    auto target = [&](float x, float y, float w, float h, float r) { rt[0] = x - 6; rt[1] = y - 6; rt[2] = w + 12; rt[3] = h + 12; rt[4] = r + 6; hasRing = true; };

    rect(ox, 0, gfx::W, gfx::H, PANEL);
    rect(ox, 0, 1, gfx::H, LINE);

    for (auto& sp : ui.press) sp.step(0, dt, 6.f, .45f);
    drawStatus(ox + MX1, 38);
    drawTabs(ox);
    float y = 72;
    const float X = ox + MX0;

    // перемикач у рядку (як у Switch): доріжка 46×28, кружечок; увімкнене — колір акценту
    auto toggle = [&](float rx, float cy, float f) {
        round(rx - 46, cy - 14, 46, 28, 14, mixc(TRACK, ACCENT, f));
        circle(rx - 46 + 14 + 18 * f, cy, 11, ON);
    };
    const float RH = 62, RG = 8;
    for (int r : { RSleep, RAuto, RBright, RVol, RPlane }) {
        const float pk = pressK(r), cy = y + RH / 2;
        round(X + MW * (1 - pk) / 2, y + RH * (1 - pk) / 2, MW * pk, RH * pk, R_S, CARD);
        const float ix = X + 32, tx = X + 62;
        switch (r) {
        case RSleep: iconMoon(ix, cy, INK2, 1.f); text(T("Режим сну"), 17, Medium, tx, cy, INK); break;
        case RAuto:
            ui.autoFill += ((ui.autoB ? 1.f : 0.f) - ui.autoFill) * std::min(1.f, dt * 14);
            circle(ix, cy, 11, INK2); text("A", 13, Semi, ix, cy, CARD, Center);
            text(T("Автояскравість"), 17, Medium, tx, cy, INK);
            toggle(X + MW - 18, cy, ui.autoFill);
            break;
        case RPlane:
            ui.planeFill += ((ui.plane ? 1.f : 0.f) - ui.planeFill) * std::min(1.f, dt * 14);
            iconPlane(ix, cy, INK2, 1.f); text(T("Режим польоту"), 17, Medium, tx, cy, INK);
            toggle(X + MW - 18, cy, ui.planeFill);
            break;
        default: {                                               // повзунки: яскравість; гучність — з числом рівня
            const bool vol = r == RVol;
            const float v = vol ? ui.vol : ui.bright;
            float& shown = vol ? ui.volShown : ui.brightShown;
            shown = ui.dragRow == r ? v : shown + (v - shown) * std::min(1.f, dt * 18);
            float& kn = vol ? ui.knobV : ui.knobB;
            const bool fs = focused(r) || ui.dragRow == r;
            kn += ((fs ? 1.f : 0.f) - kn) * std::min(1.f, dt * 14);
            if (vol) iconSpeaker(ix, cy, INK2, 1.f); else iconSun(ix, cy, INK2, 1.f);
            const float trx = tx, trw = MW - (trx - X) - (vol ? 58 : 22);
            round(trx, cy - 3, trw, 6, 3, TRACK);
            round(trx, cy - 3, std::max(6.f, trw * shown), 6, 3, ON);
            circle(trx + trw * shown, cy, 11 + 2 * kn, ON);
            if (focused(r)) { const float kr = 15; target(trx + trw * shown - kr, cy - kr, 2 * kr, 2 * kr, kr); }   // фокус — на кружечку повзунка
            if (vol) { char b[8]; snprintf(b, sizeof b, "%d", int(std::lround(v * volumeSteps()))); text(b, 15, Medium, X + MW - 20, cy, INK2, Right); }
            ui.hits.push_back({ trx - 20, y, trw + 40, RH, 0, r, 0 });
            break;
        }
        }
        if (focused(r) && r != RBright && r != RVol) target(X, y, MW, RH, R_S);
        if (r != RBright && r != RVol) ui.hits.push_back({ X, y, MW, RH, 0, r, 0 });
        y += RH + RG;
    }
    // унизу праворуч — круглі кнопки: передача файлів (лише коли була передача), налаштування оболонки й вікно живлення
    {
        const float D = 62, by = gfx::H - 22 - D;
        const int nb = cp.button ? 3 : 2;
        cp.shown += (copyFrac() - cp.shown) * std::min(1.f, dt * 10);
        for (int c = 0; c < nb; c++) {
            const int b = sysBtn(c);
            const float pk = pressK(b == 0 ? 8 : 5 + b), bx = X + MW - (nb - c) * D - (nb - 1 - c) * 10, cx = bx + D / 2, cy = by + D / 2;
            circle(cx, cy, D / 2 * pk, CARD);
            if (b == 0) { copyRing(cx, cy, D / 2 * pk - 4, 3.f); iconTransfer(cx, cy, cp.kind != 'D', INK2, .95f); }
            else if (b == 1) iconGear(cx, cy, INK2, 1.f); else iconPower(cx, cy, INK2, 1.f);
            if (focused(RSys) && ui.col == c) target(bx, by, D, D, D / 2);
            ui.hits.push_back({ bx, by, D, D, 0, RSys, c });
        }
    }
    focusRing(rt, hasRing, dt);
    end();
}

// ---------- індикатор гучності / яскравості й короткі сповіщення: зверху по центру ----------
// kind: 0 — гучність, 1 — сповіщення з текстом (icon: 0 камера, 1 батарея, 2 заряджання, 3 відео), 2 — яскравість
// Bluetooth mute/level negotiation produces the same events as volume keys.
// Suppress only the popup, briefly extending the window for a burst of events.
struct BtVolumeSync {
    u64 until=0, limit=0;

    void begin(u64 now) {
        until=now+armNsToTicks(1'500'000'000ULL);
        limit=now+armNsToTicks(2'800'000'000ULL);
    }

    bool suppress(u64 now) {
        if (now>=until) return false;
        until=std::min(limit,std::max(until,now+armNsToTicks(600'000'000ULL)));
        return true;
    }
};

struct VolUi { bool on = false; int level = 0, max = 15; bool mute = false; float shown = 0, value = 0; Spring slide; u64 until = 0; int kind = 0, icon = 0; std::string text; } vui;

void drawOsd(float dt) {
    setActiveRows(100);                                           // плашка лише вгорі (до ~82 px): решту екрана не чистимо й не виводимо
    begin();
    const float slideY = (1 - vui.slide.x) * 110;
    if (vui.kind == 1) {                                          // плашка з текстом
        const float h = 64, tw = textWidth(vui.text, 18, Medium), w = std::min(float(gfx::W) - 20, tw + 26 + 26 + 46);
        const float x = (gfx::W - w) / 2, y = 18 - slideY;
        round(x, y, w, h, R_M, rgb(0x000000, .55f));             // та сама плашка, що в індикатора гучності
        iconOsd(vui.icon, x + 34, y + h / 2, INK2);
        text(vui.text, 18, Medium, x + 60, y + h / 2, INK, Left, w - 80);
        end();
        return;
    }
    // той самий повзунок, що й у панелі, на напівпрозорій темній плашці (гру видно крізь неї)
    const float w = 420, x = (gfx::W - w) / 2, y = 18 - slideY, h = 64;
    round(x, y, w, h, R_M, rgb(0x000000, .55f));                 // поверхня — радіус R_M (style.hpp), без обвідки (тонка лінія пікселить)
    const float cx = x, cw = w, iy = y + h / 2;
    const float v = vui.kind == 2 ? vui.value : (vui.mute ? 0.f : float(vui.level) / float(std::max(1, vui.max)));
    vui.shown += (v - vui.shown) * std::min(1.f, dt * 18);
    if (vui.kind == 2) iconSun(cx + 30, iy, INK2, 1.15f); else iconSpeaker(cx + 30, iy, INK2, 1.15f);
    if (vui.kind == 0 && (vui.mute || vui.level == 0)) { line(cx + 38, iy - 5, cx + 46, iy + 5, 2, INK2); line(cx + 46, iy - 5, cx + 38, iy + 5, 2, INK2); }
    const float tx = cx + 62, tw = cw - 62 - 22;
    round(tx, iy - 5, tw, 10, 5, TRACK);
    round(tx, iy - 5, std::max(10.f, tw * vui.shown), 10, 5, vui.mute ? INK3 : ON);
    circle(tx + tw * vui.shown, iy, 13, vui.mute ? INK3 : ON);
    end();
}

// ---------- екран запуску гри — як у стандартного системного оверлея (overlayDisp / SmaBase.bflyt) ----------
// Система (повідомлення 55) просить показати логотип гри. Як справжній оверлей, беремо з самої гри два файли її розділу логотипів
// (ns, IApplicationManagerInterface 40 GetApplicationLogoData): NintendoLogo.png — напис видавця вгорі ліворуч.
// Внизу праворуч замість анімації гри (майже завжди — стандартний логотип Switch) — наша: пара Joy-Con з'їжджається й клацає,
// як на Switch 2, безшовним циклом (перегляд — overlay/preview/out/launch-loop.html, варіант А). 56 — гра дозволила ховати, 57 — сховати негайно.
//
// Вмикається по кроках (на консолі впала Зельда, коли анімація крутилась довше за мить; тоді GIF розбирався на ходу старим stb).
// Крок — число у sdmc:/config/onyxshell/splash.txt (читається на кожному запуску гри, без перезбирання):
//   0, 1 — лише чорне тло (1 раніше додавав напис видавця з гри — тепер його немає)
//   2 — + перший кадр анімації (нерухомо)
//   3 — повна анімація Joy-Con
constexpr int kSplashStageDefault = 3;
const char* kSplashStageFile = "sdmc:/config/onyxshell/splash.txt";
// Наша анімація: знак 72×72 з правим нижнім кутом у (1216, 676); полотно 136×104 з запасом на розсунуті й нахилені половинки
constexpr int JOY_CW = 136, JOY_CH = 104, JOY_X = 1216 - 72 - 32, JOY_Y = 676 - 72 - 16;

int splashStage() {
    int s = kSplashStageDefault;
    if (FILE* f = fopen(kSplashStageFile, "r")) { if (fscanf(f, "%d", &s) != 1) s = kSplashStageDefault; fclose(f); }
    return std::clamp(s, 0, 3);
}

struct LaunchUi {
    bool on = false, ready = false, force = false; u64 t0 = 0; float readyAt = 0; Spring fade;
    int stage = kSplashStageDefault;
    u8* canvas = nullptr;                         // поточний кадр анімації Joy-Con (JOY_CW×JOY_CH, пряма прозорість)
    float joyKey[2] = { 1e9f, 0 };                // зсув і нахил намальованого кадру: перемальовуємо лише на зміну
    int framesShown = 0; bool movieDirty = false;
    float bgA = -1, movieA = -1;                  // останні показані прозорості — шар оновлюється лише на зміну
} lui;

void launchHide() {
    if (lui.canvas) olog("splash: hide, %d animation frames drawn", lui.framesShown);
    free(lui.canvas); lui.canvas = nullptr; lui.joyKey[0] = 1e9f;
    lui.framesShown = 0; lui.movieDirty = false;
    lui.bgA = lui.movieA = -1;
}

// Криві зі стокового overlayDisp (SmaBase_In.bflan: 6 кадрів 0.1 с ease-out; SmaBase_Out.bflan: 12 кадрів 0.2 с ease-in; Invisible: 1 кадр).
float splashAlpha(float t, float since) {
    const float uIn = std::clamp(t / .1f, 0.f, 1.f);
    const float inA = (-uIn * uIn + uIn + 1.f) * uIn;          // Hermite (0->1, s0=1, s1=0)
    float outA = 1.f;
    if (lui.ready) {
        if (lui.force) outA = 0.f;
        else {
            const float u = std::clamp(since / .2f, 0.f, 1.f);
            outA = std::clamp((2.f * u - 3.f) * u * u + 1.f - 0.6315f * (u - 1.f) * u * u, 0.f, 1.f);
        }
    }
    // Без межі часу: гра з NACP LogoHandling = Manual сама каже, коли ховати логотип (nn::oe::FinishStartupLogo → 56;
    // Зельда — на ~20-й секунді), закриття чи падіння гри — 57.
    return std::min(inA, outA);
}

// Анімація Joy-Con, безшовний цикл 4,6 с (перегляд — overlay/preview/out/launch-loop.html, варіант А): половинки розсунуті й нахилені,
// пауза, різке «клац» з відскоком, тримаються, плавно розходяться назад — і знову. Пара не зникає, тож у циклі немає стику.
// dx — зсув лівої половинки (у сітці значка 36), rot — її нахил (°); права — дзеркально.
struct JoyPose { float dx, rot; };
JoyPose joyPose(float t) {
    constexpr float kApartDx = -9, kApartRot = -10;
    const float s = std::fmod(t, 4.6f);
    auto mix = [](float a0, float r0, float a1, float r1, float e) { return JoyPose{ a0 + (a1 - a0) * e, r0 + (r1 - r0) * e }; };
    if (s < .35f) return { kApartDx, kApartRot };
    if (s < .61f) { const float u = (s - .35f) / .26f; return mix(kApartDx, kApartRot, 1, 1.5f, u * u * u); }               // з прискоренням
    if (s < .74f) { const float u = (s - .61f) / .13f; return mix(1, 1.5f, -1, -.5f, 1 - (1 - u) * (1 - u)); }               // відскок
    if (s < .87f) { const float u = (s - .74f) / .13f; return mix(-1, -.5f, 0, 0, u); }
    if (s < 3.2f) return { 0, 0 };
    if (s < 4.1f) { const float u = (s - 3.2f) / .9f; return mix(0, 0, kApartDx, kApartRot, u * u * (3 - 2 * u)); }          // плавно розходяться
    return { kApartDx, kApartRot };
}
// Кадр анімації на полотно: половинки з тих самих фігур, що й значок «Оболонки» (icons::Joycons), кожна — зі своїм зсувом і нахилом
void drawJoyFrame(u8* canvas, const JoyPose& q) {
    setActiveRows(JOY_CH);
    begin();                                                      // малюємо в робочу смугу (панелі зараз немає) і копіюємо
    float v[2 * 80]; int counts[3];
    auto half = [&](bool left) {
        int n = 0;
        if (left) {
            counts[0] = icons::rrect4(0, 0, 17.2f, 35.67f, 9.15f, 0, 0, 9.15f, v); n += counts[0];
            counts[1] = icons::rrect4(2.88f, 2.88f, 11.45f, 29.92f, 6.27f, 0, 0, 6.27f, v + n * 2); n += counts[1];
            counts[2] = icons::circlePts(8.91f, 10.7f, 3.35f, v + n * 2); n += counts[2];
        } else {
            counts[0] = icons::rrect4(20.77f, 0, 14.9f, 35.67f, 0, 9.15f, 9.15f, 0, v); n += counts[0];
            counts[1] = icons::circlePts(27.83f, 19.64f, 3.6f, v + n * 2); n += counts[1];
        }
        const float px = left ? 8.6f : 28.22f, py = 17.835f, dx = left ? q.dx : -q.dx;
        const float a = (left ? q.rot : -q.rot) * float(M_PI) / 180, c = std::cos(a), s = std::sin(a);
        for (int i = 0; i < n; i++) {
            const float x = v[2 * i] - px, y = v[2 * i + 1] - py;
            const float gx = px + dx + x * c - y * s, gy = py + x * s + y * c;              // нахил навколо центру половинки
            v[2 * i] = 32 + gx * 2; v[2 * i + 1] = 16 + gy * 2;                                // сітка 36 → 72 px
        }
        polygons(v, counts, left ? 3 : 2, rgb(0xffffff));
    };
    half(true); half(false);
    stripToRgba(canvas, JOY_CW, JOY_CH);
}

void drawLaunch(float dt) {
    (void)dt;
    const float t = float(armTicksToNs(armGetSystemTick() - lui.t0)) / 1e9f;
    const float since = lui.ready ? t - lui.readyAt : -1.f;
    const float a = splashAlpha(t, since);
    lui.fade.x = a;

    const u8* mpx = nullptr; int mw = 0, mh = 0, mx = 0, my = 0;
    float joyA = 0.f;
    if (lui.stage >= 2) {                                         // наша анімація — одразу, не чекає на файли гри
        if (!lui.canvas) lui.canvas = (u8*)calloc(size_t(JOY_CW) * JOY_CH, 4);
        if (lui.canvas) {
            const JoyPose q = joyPose(lui.stage >= 3 ? t : 0.f);
            joyA = 1.f;
            if (std::fabs(q.dx - lui.joyKey[0]) > .02f || std::fabs(q.rot - lui.joyKey[1]) > .02f) {
                drawJoyFrame(lui.canvas, q);
                lui.joyKey[0] = q.dx; lui.joyKey[1] = q.rot;
                lui.movieDirty = true; lui.framesShown++;
            }
            if (std::fabs(joyA - lui.movieA) > .002f) lui.movieDirty = true;
            mpx = lui.canvas; mw = JOY_CW; mh = JOY_CH; mx = JOY_X; my = JOY_Y;
        }
    }

    if (std::fabs(a - lui.bgA) > .002f || lui.movieDirty) {
        gfx::splashFrame(a, nullptr, 0, 0, 0, 0, 0.f, mpx, mw, mh, mx, my, joyA);
        lui.bgA = a; lui.movieA = joyA; lui.movieDirty = false;
    }
}

// ---------- екран блокування після сну з гри ----------
// Меню стартує понад секунду, тому тут його не чекаємо: блокування показує й приймає сам оверлей, а гра повертається одразу.
// Закриває гру ще до сну (чорним), на пробудженні малює годинник, дату, стан і «Натисни тричі» там само, де App::drawLock.
struct LockUi {
    bool on = false, out = false;
    bool plain = false, in = false;               // plain — лише фон меню: заслінка переходу гра ↔ меню; in — ще проявляється
    bool black = false;                           // заслінка перед запуском — чорна: далі одразу чорний екран запуску
    bool grab = false;                            // кнопки забрано в гри чи меню
    float a = 1;                                  // прозорість, коли проявляється чи зникає
    int n = 0; u64 key = 0;                       // скільки разів поспіль натиснуто ту саму кнопку
    u64 at = 0, polled = 0; bool status = false;
    std::string clock;
    u64 app = 0;                                  // гра на екрані (з повідомлення 55)
    std::string name; bool card = false;          // обкладинка й назва — з картки, яку підготувало меню (lock_card.hpp)
    u8 *px = nullptr, *cover = nullptr;           // усі намальовані шматки екрана підряд (LOCK_PARTS); обкладинка
} lk;
u8* menuBg = nullptr;                             // фон меню (lock_bg.hpp), завжди в пам'яті: перехід не чекає на SD; немає — чорний
// Шматки екрана: годинник з датою, картка гри, стан, підказка. Весь екран оверлей у пам'яті не тримає.
struct LockPart { int x, y, h; };
constexpr int LOCK_RX = 1280 - gfx::W, LOCK_CARD_Y = 540;
constexpr LockPart LOCK_PARTS[] = { { 0, 110, 260 }, { 0, LOCK_CARD_Y, lockcard::S }, { LOCK_RX, 38, 32 }, { LOCK_RX, 564, 80 } };
constexpr int LOCK_ROWS = 260 + lockcard::S + 32 + 80;

// hintOnly — переписати лише ці рядки (натискання міняє тільки підказку, перераховувати весь екран не треба)
void lockShow(bool hintOnly = false) {
    gfx::Part q[4]; int n = 0, row = 0;
    if (lk.px) for (auto& p : LOCK_PARTS) { q[n++] = { lk.px + size_t(row) * gfx::W * 4, gfx::W, p.h, p.x, p.y }; row += p.h; }
    gfx::partsFrame(lk.a, lk.px || (lk.plain && !lk.black) ? menuBg : nullptr, q, n, hintOnly ? LOCK_PARTS[3].y : 0, hintOnly ? LOCK_PARTS[3].y + LOCK_PARTS[3].h : gfx::H);   // до пробудження — просто чорне
}

void lockLoad() {
    if (!menuBg) menuBg = (u8*)malloc(lockbg::SIZE);
    if (menuBg && !lockbg::read(menuBg)) { free(menuBg); menuBg = nullptr; }
    olog("menu background %s", menuBg ? "ok" : "none");
}

void lockDraw(bool hintOnly = false) {
    if (!lk.px) {
        lk.px = (u8*)malloc(size_t(gfx::W) * LOCK_ROWS * 4);
        lk.cover = (u8*)malloc(size_t(lockcard::S) * lockcard::S * 4);
        lk.card = lk.cover && lk.app && lockcard::read(lk.app, lk.name, lk.cover);
    }
    if (!lk.px) { lockShow(); return; }
    gfx::setActiveRows(gfx::H);
    auto take = [](int from) {                                     // намальоване в смузі — у свої шматки
        int row = 0;
        for (auto& p : LOCK_PARTS) { if (p.x == from) gfx::stripToRgba(lk.px + size_t(row) * gfx::W * 4, gfx::W, p.h, p.y); row += p.h; }
    };
    if (!hintOnly) {
        u64 now = 0; TimeCalendarTime c{}; TimeCalendarAdditionalInfo ai{};
        gfx::begin();
        if (okTime && R_SUCCEEDED(timeGetCurrentTime(TimeType_UserSystemClock, &now)) && R_SUCCEEDED(timeToCalendarTimeWithMyRule(now, &c, &ai))) {
            lk.clock = clockNow();
            text(lk.clock, 164, Semi, 60, gfx::centerOfTop(128, 164, Semi), INK);
            text(dates::line(g_lang == 1, ai.wday, c.month, c.day), 28, Medium, 66, 344, INK2);
        }
        if (lk.card) {
            constexpr int S = lockcard::S;
            gfx::image(lk.cover, S, S, 64, LOCK_CARD_Y, S, S, 20);
            text(lk.name, 24, Medium, 64 + S + 22, LOCK_CARD_Y + S / 2, INK, Left, gfx::W - (64 + S + 22) - 8);
        }
        take(0);
    }
    gfx::begin();
    const float rx = gfx::W - 64;
    if (lk.status) { ui.clock.clear(); drawStatus(rx, 54); }          // годинник тут великий — у рядку стану його немає
    text(T("Натисни тричі"), 26, Medium, rx, 588, INK, Right);
    for (int i = 0; i < 3; i++) gfx::round(rx - 208 + i * 74.f, 628, 60, 12, 6, alpha(INK, i < lk.n ? 1.f : .24f));
    take(LOCK_RX);
    lockShow(hintOnly);
}

void lockDrop() {
    lk.on = lk.out = lk.status = lk.plain = lk.black = lk.in = false; lk.n = 0; lk.key = 0; lk.a = 1;
    free(lk.px); free(lk.cover); lk.px = lk.cover = nullptr; lk.card = false;
}

// true — розблоковано. Як у меню: тричі та сама кнопка, інша починає рахунок заново
bool lockPress(u64 key) {
    if (key == lk.key) lk.n++; else { lk.key = key; lk.n = 1; }
    if (hapticsOn()) haptics::tick();
    osnd::play(lk.n >= 3 ? snd::Decide : snd::Focus);
    lockDraw(true);
    return lk.n >= 3;
}

bool animating() {
    if (ui.slide.moving(1)) return true;
    if ((ui.copy || (curTab()==0 && cp.button)) && std::fabs(cp.shown - copyFrac()) > .002f) return true;
    if (ui.ringInit) for (auto& s : ui.ring) if (std::fabs(s.v) > .01f) return true;
    if ((player.open || bt.open) && !ui.power && !ui.copy) return false;
    for (auto& sp : ui.press) if (sp.moving(0)) return true;
    if (std::fabs(ui.autoFill - (ui.autoB ? 1.f : 0.f)) > .01f || std::fabs(ui.planeFill - (ui.plane ? 1.f : 0.f)) > .01f) return true;
    if (std::fabs(ui.brightShown - ui.bright) > .002f || std::fabs(ui.volShown - ui.vol) > .002f) return true;
    return (ui.knobB > .002f && ui.knobB < .998f) || (ui.knobV > .002f && ui.knobV < .998f);
}

// ActSleep — сховати панель миттєво (без анімації: під час сну не можна малювати) і лише тоді попросити сон
enum Act { ActNone, ActHide, ActSleep };

Act activate(int row, int col) {
    switch (row) {
    case RSleep: pressFx(RSleep); osnd::play(snd::Decide); return ActSleep;
    case RAuto: pressFx(RAuto); ui.autoB = !ui.autoB; setAutoBrightness(ui.autoB); osnd::play(ui.autoB ? snd::ToggleOn : snd::ToggleOff); break;
    case RPlane: pressFx(RPlane); togglePlane(); osnd::play(ui.plane ? snd::ToggleOn : snd::ToggleOff); break;
    case RSys: {
        const int b = sysBtn(col);
        pressFx(b == 0 ? 8 : 5 + b); osnd::play(snd::Decide);
        if (b == 0) { ui.copy = true; cp.autoOpened = false; ui.ringInit = false; break; }   // вікно передачі файлів
        if (b == 1) { ports::knock(ports::SETTINGS); return ActHide; }     // налаштування оболонки
        openPower();
        break;
    }
    }
    return ActNone;
}

Act powerAction(int i) {
    pressFx(9 + i); osnd::play(snd::Decide);
    if (i == 0) return ActSleep;
    if (ports::knock(i == 1 ? ports::REBOOT : ports::OFF)) osnd::fadeForPower();
    return ActHide;
}

void drawCurrent(float dt) { gfx::setLayerX(layerX()); if (ui.copy) drawCopy(dt); else if (ui.power) drawPower(dt); else if (bt.open) drawBt(dt); else if (player.open) drawMusic(dt,music::view(),false); else draw(dt); }

Act handleButtons(u64 down) {
    if (ui.copy) {
        if (down & (HidNpadButton_A | HidNpadButton_B)) { osnd::play(snd::Back); return ActHide; }
        return ActNone;
    }
    if (ui.power) {
        if (down & HidNpadButton_AnyUp) ui.prow = std::max(0, ui.prow - 1);
        if (down & HidNpadButton_AnyDown) ui.prow = std::min(2, ui.prow + 1);
        if (down & HidNpadButton_A) { haptics::press(); return powerAction(ui.prow); }
        if (down & HidNpadButton_B) { osnd::play(snd::Back); return ActHide; }
        return ActNone;
    }
    if (down & HidNpadButton_L) { setTab(stepTab(-1)); return ActNone; }
    if (down & HidNpadButton_R) { setTab(stepTab(1)); return ActNone; }
    if (bt.open) { if ((down&HidNpadButton_B) && !bt.confirmForget) return ActHide; btKeys(down); return ActNone; }
    if (player.open) { if (down&HidNpadButton_B) return ActHide; musicKeys(down); return ActNone; }
    buildRows();
    if (down & HidNpadButton_B) { osnd::play(snd::Back); return ActHide; }
    const int n = int(ui.rows.size());
    if ((down & HidNpadButton_AnyUp) && ui.row == 0) osnd::play(snd::Limit);
    if ((down & HidNpadButton_AnyDown) && ui.row == n - 1) osnd::play(snd::Limit);
    if (down & HidNpadButton_AnyUp) ui.row = std::max(0, ui.row - 1);
    if (down & HidNpadButton_AnyDown) ui.row = std::min(n - 1, ui.row + 1);
    const int row = ui.rows[ui.row], cols = colsOf(row);
    ui.col = std::min(ui.col, cols - 1);
    const int d = (down & HidNpadButton_AnyLeft) ? -1 : (down & HidNpadButton_AnyRight) ? 1 : 0;
    // повзунок у фокусі: ← → міняють значення
    if (d && (row == RVol || row == RBright)) {
        float& v = row == RBright ? ui.bright : ui.vol;
        const bool atEdge = (d < 0 && v <= 0.f) || (d > 0 && v >= 1.f);
        if (!atEdge) {
            if (row == RBright) { v = std::clamp(v + .1f * d, 0.f, 1.f); setBrightness(v); }
            else { const float st = 1.f / float(volumeSteps()); v = std::clamp(std::round(v / st + d) * st, 0.f, 1.f); setVolume(v); }   // крок — один рівень, як кнопкою
            osnd::play(snd::SliderTick);
            return ActNone;
        }
    }
    if (d) ui.col = std::clamp(ui.col + d, 0, cols - 1);
    if (down & HidNpadButton_A) { haptics::press(); return activate(row, ui.col); }
    return ActNone;
}
}  // namespace

int main(int argc, char** argv) {
    loadLang();
    bootGuard();
    rotateLog("overlay");
    olog("onyxoverlay start (system overlay)");
    logAudioRoute("boot");
    startDog();
    // Ввід собі лишається ввімкненим і в схованої панелі: саме в такому стані перевірено блокування й сон
    bool asleep = false;
    BtVolumeSync btSync;
    auto hiddenInput = [&](bool on) { hidsysEnableAppletToGetInput(on); };
    hiddenInput(true);
    lockLoad();
    { Result r = ovln::init(); olog("ovln:rcv 0x%X", r); }
    { const bool ok = osnd::init(); osnd::g_enabled = soundsOn(); olog("sounds %s", ok ? "ok" : "off"); }
    const u64 started = armGetSystemTick(); bool guardReset = false;

    ports::Port pPanel, pPower, pToast, pCopy, pQuiet, pWoke, pBtSync, pLock, pLockEnd, pCover, pCoverBlack, pMenuBg;   // сигнали — source/ports.hpp
    const std::pair<ports::Port*, const char*> allPorts[] = {
        { &pPanel, ports::PANEL }, { &pPower, ports::POWER }, { &pToast, ports::TOAST }, { &pCopy, ports::TRANSFER },
        { &pQuiet, ports::QUIET }, { &pWoke, ports::WOKE }, { &pBtSync, ports::BT_SYNC }, { &pLock, ports::LOCK }, { &pLockEnd, ports::LOCK_END },
        { &pCover, ports::COVER }, { &pCoverBlack, ports::COVER_BLACK }, { &pMenuBg, ports::MENU_BG } };
    for (auto& [port, name] : allPorts) if (const Result rc = port->open(name); R_FAILED(rc)) olog("port %s: 0x%X", name, rc);

    padConfigureInput(8, HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadSystemExt);
    PadState pad;
    padInitializeAny(&pad);
    hidInitializeTouchScreen();
    Event homeEv{}, powerEv{};
    const bool okHome = R_SUCCEEDED(hidsysAcquireHomeButtonEventHandle(&homeEv, false));
    const bool okPower = R_SUCCEEDED(hidsysAcquireSleepButtonEventHandle(&powerEv, false));

    bool lockTouch = false;
    bool visible = false, closing = false, gfxOk = false, touching = false, buzz = true;
    float lastBright = -1; u64 brightPoll = 0, brightOwnAt = 0;
    float t0x = 0, t0y = 0, tx = 0, ty = 0;
    u64 lastTick = armGetSystemTick(), refreshTick = 0, shownAt = 0;
    bool dirty = true;
    std::string lastSig;

    auto prepare = [&] {                                          // мова, колір і вібрація — як в оболонці зараз
        loadLang();
        ACCENT_HEX = theme::readAccent(0x6b9bff); ACCENT = rgb(ACCENT_HEX);
        buzz = hapticsOn();
        loadTabs(); if (!tabOn(curTab())) setTab(0);                        // вкладку вимкнули в налаштуваннях, поки вона була відкрита
        osnd::g_enabled = soundsOn();
        if (!osnd::g_ok || osnd::g_clips.empty()) osnd::init();             // файл звуків з'являється після першого старту onyxshell
    };
    // Кнопки — лише нам, гра й меню їх не бачать. Звичайний шлях — стежити за HOME, як системне вікно; відмовила система —
    // вимикаємо ввід процесам напряму (hid:sys 503). Повертаємо тим самим шляхом, яким забрали: зайві виклики hid:sys для
    // меню й гри (uLaunch і стоковий оверлей їх не роблять) лише заважають системі самій повернути їм кнопки.
    bool tookAll = false;                                         // забрали через hid:sys 503, а не стеженням за HOME
    auto grabInput = [&] {
        tookAll = R_FAILED(appletBeginToWatchShortHomeButtonMessage());
        if (tookAll) takeInput(true);
    };
    auto releaseInput = [&] {                                     // кнопки — знову грі й меню; ввід собі вмикаємо наново
        if (tookAll) { takeInput(false); tookAll = false; }
        else appletEndToWatchShortHomeButtonMessage();
        hiddenInput(true);
    };
    auto show = [&](int mode) {                                   // 0 панель, 1 вікно живлення, 2 вікно передачі
        const bool power = mode == 1, copy = mode == 2;
        cp.autoOpened = false;
        if (visible) { if (ui.power != power || ui.copy != copy) { if (power) openPower(); ui.power = power; ui.copy = copy; ui.prow = 0; ui.ringInit = false; dirty = true; } return; }
        if (!gfxOk) { gfxOk = gfx::init(); olog("gfx init: %s%s%s", gfxOk ? "ok" : "FAILED at ", gfx::g_why, gfx::g_fullLayer ? " (applet layer)" : ""); }   // шар — коли панель уперше потрібна
        if (!gfxOk || lk.on) return;                              // заблоковано: панель — після розблокування
        asleep = false;                                           // панель відкривають — отже, вже прокинулись
        prepare();
        vui.on = false; closing = false;
        if (lui.on) { lui.on = false; launchHide(); }
        if (!player.open || power || copy) osnd::play(snd::DialogOpen);
        visible = true; ui.slide = { 0, 0 }; ui.ringInit = false; ui.row = 0; ui.col = 0;
        ui.power = power; ui.copy = copy; ui.prow = 0;
        if (!power && !copy && player.open) player.unavailable=!music::scan();
        if (!power && !copy && bt.open) btEnter();
        cp.shown = copyFrac();
        refresh();
        ui.autoFill = ui.autoB ? 1.f : 0.f; ui.planeFill = ui.plane ? 1.f : 0.f; ui.brightShown = ui.bright; ui.volShown = ui.vol;
        if (!power && !copy) logAudioRoute("panel");
        refreshTick = shownAt = armGetSystemTick(); lastSig.clear();
        grabInput();
        dirty = true;
    };
    auto hide = [&] {
        if (!visible) return;
        if (cp.state == 0) cp.dismissed = true;                   // закрили під час передачі — до затишшя саме не відкриваємо
        player.preview=-1; ui.dragRow=-1;
        btClose();                                                // пошук не лишаємо ввімкненим, сесію btm:sys віддаємо
        visible = false; closing = true;                          // панель плавно від'їжджає (малюється далі), кнопки — одразу грі
        releaseInput();
    };
    // Кнопки — знову грі чи меню (hidsys наново; 0–2 мс)
    auto lockRelease = [&] {
        if (!lk.grab) return;
        lk.grab = false;
        releaseInput();
    };
    auto lockEnd = [&] { lockRelease(); lockDrop(); };          // блокування чи заслінка зникає зовсім — кнопки повертаються разом
    auto blackout = [&] {                                         // чорний екран поверх усього: далі — сон, під ним ядро повертає гру
        if (!gfxOk) { gfxOk = gfx::init(); olog("gfx init: %s%s%s", gfxOk ? "ok" : "FAILED at ", gfx::g_why, gfx::g_fullLayer ? " (applet layer)" : ""); }
        if (!gfxOk) return;
        hide(); closing = vui.on = false;
        if (lui.on) { lui.on = false; launchHide(); }
        lockEnd();
        lk.on = true;
        gfx::setLayerFull(false);
        lockShow();
    };
    auto unlock = [&] {                                           // ядро віддає екран грі й стукає в «onyx:lh», коли вона вже там
        olog("unlocked");
        lockRelease();                                            // кнопки — меню чи грі одразу (це 0–2 мс), блокування згасає вже над ними
        if (!ports::knock(ports::UNLOCKED)) lk.out = true;
    };
    auto startLaunch = [&] {                                      // екран запуску гри: сигнал ядра або повідомлення 55 від системи
        if (!gfxOk) { gfxOk = gfx::init(); olog("gfx init: %s%s%s", gfxOk ? "ok" : "FAILED at ", gfx::g_why, gfx::g_fullLayer ? " (applet layer)" : ""); }
        if (!gfxOk) return;
        closing = false; vui.on = false;
        const bool covered = lk.on;                              // під заслінкою переходу: чорний екран запуску стає на її місце одразу
        lockEnd();
        launchHide();
        if (!covered) gfx::clearShown();
        lui.on = true; lui.ready = lui.force = false; lui.t0 = armGetSystemTick() - (covered ? armNsToTicks(100'000'000) : 0); lui.readyAt = 0; lui.fade = { 0.f, 0.f };
        lui.stage = splashStage();
        gfx::setLayerFull(false); gfx::setLayerX((1280 - gfx::W) / 2.f);
        olog("launch screen: start (stage %d)", lui.stage);
    };
    auto osd = [&](int kind, int icon, const std::string& text) {   // індикатор / плашка, коли панель схована
        if (kind == 1) {
            std::string stamp = clockNow();
            u64 now = 0;
            TimeCalendarTime c{}; TimeCalendarAdditionalInfo info{};
            if (okTime && R_SUCCEEDED(timeGetCurrentTime(TimeType_UserSystemClock,&now)) &&
                R_SUCCEEDED(timeToCalendarTimeWithMyRule(now,&c,&info))) {
                char b[32]; snprintf(b,sizeof b,"%02d.%02d  %02d:%02d",c.day,c.month,c.hour,c.minute);
                stamp=b;
            }
            history::append(stamp,text);
        }
        if (visible) { if (kind == 1) osnd::play(snd::NtfIn); return; }
        if (!gfxOk) { gfxOk = gfx::init(); olog("gfx init: %s%s%s", gfxOk ? "ok" : "FAILED at ", gfx::g_why, gfx::g_fullLayer ? " (applet layer)" : ""); }
        if (!gfxOk) return;
        if (closing || lui.on || lk.on) return;
        if (!vui.on) { prepare(); vui.on = true; vui.slide = { 0, 0 }; gfx::setLayerFull(false); gfx::setLayerX((1280 - gfx::W) / 2.f); }
        if (kind == 1) osnd::play(snd::NtfIn);
        vui.kind = kind; vui.icon = icon; vui.text = text;
        vui.until = armGetSystemTick() + armNsToTicks(kind == 1 ? 2'600'000'000ULL : 1'800'000'000ULL);
    };

    // Сховані — спимо, доки щось не станеться: повідомлення am, сповіщення, кнопка, сигнал ядра чи інтерфейсу. Раніше цикл
    // 33 рази на секунду питав про все це службу am, навіть коли нічого не відбувалось.
    auto idle = [&](u64 ns) {
        Handle hs[20]; s32 n = 0;
        auto add = [&](Handle h) { if (h != INVALID_HANDLE && h != 0) hs[n++] = h; };
        if (Event* e = appletGetMessageEvent()) add(e->revent);
        if (Event* e = ovln::event()) add(e->revent);
        if (okHome) add(homeEv.revent);
        if (okPower) add(powerEv.revent);
        for (auto& q : allPorts) add(q.first->h);
        s32 idx = -1;
        const u64 from = armGetSystemTick();
        const Result rc = svcWaitSynchronization(&idx, hs, n, ns);
        // Подія лишилась піднятою, хоча все вичитано (або помилка): не крутимось без паузи
        static int instant = 0;
        instant = armTicksToNs(armGetSystemTick() - from) < 200'000 ? instant + 1 : 0;
        if (instant > 8 || (R_FAILED(rc) && R_VALUE(rc) != KERNELRESULT(TimedOut))) svcSleepThread(30'000'000);
    };

    for (;;) {
        const u64 now = armGetSystemTick();
        if (!guardReset && armTicksToNs(now - started) > 15'000'000'000ULL) { guardReset = true; bootOk(); }
        if (pLock.knocked()) blackout();
        if (pQuiet.knocked()) {
            btSync={};
            ostage("sleep");
            if (pLock.knocked()) blackout();                      // сигнали подано поспіль: цей міг прийти щойно
            hide();                                               // якщо панель відкрита — кнопки одразу грі
            const bool shown = closing || vui.on || lui.on;
            closing = vui.on = false;
            if (lui.on) { lui.on = false; launchHide(); }
            lockRelease();
            if (shown && !lk.on && gfxOk) gfx::clearShown();
            if (lk.in) { lk.in = false; lk.a = 1; lockShow(); }   // заслінка ще проявлялась — уві сні анімацій немає
            music::pause();
            osnd::closeAudio();
            asleep = true; touching = false;                      // ввід не чіпаємо: розподіл кнопок на сні й пробудженні — справа системи
            olog("sleep: quiet");
            ports::knock(ports::QUIET_OK);                        // ядро чекає на цю відповідь і лише тоді присипляє
        }
        if (pBtSync.knocked()) btSync.begin(now);
        if (pWoke.knocked() && asleep) {
            asleep = false;
            lk.at = lk.polled = now;
            const bool locked = lk.on && !lk.plain;
            if (locked) {
                prepare();
                lockDraw();                                       // спершу картинка, стан (батарея, Wi-Fi) — трохи згодом: мережа після сну відповідає не одразу
                grabInput(); lk.grab = true;
                padUpdate(&pad);                                  // що вже затиснуто на пробудженні — не натискання
            }
            olog("wake%s", locked ? ": locked" : "");
        }
        if (pMenuBg.knocked()) lockLoad();
        if (pCover.knocked()) {
            const bool black = pCoverBlack.knocked();             // ядро стукає сюди раніше, ніж у COVER, тож сигнал уже тут
            if (!gfxOk) { gfxOk = gfx::init(); olog("gfx init: %s%s%s", gfxOk ? "ok" : "FAILED at ", gfx::g_why, gfx::g_fullLayer ? " (applet layer)" : ""); }
            if (gfxOk && (!lk.on || lk.plain || lk.out)) {        // поверх екрана блокування накривати нічого, хіба що він уже зникає
                if (lk.on && !lk.plain) { const float a = lk.a; lockEnd(); lk.on = true; lk.a = a; }
                hide(); closing = vui.on = false;
                if (lui.on) { lui.on = false; launchHide(); }
                gfx::setLayerFull(false);
                if (!lk.on) lk.a = 0;                             // попередня ще зникає — продовжуємо з її прозорості
                lk.on = lk.plain = lk.in = true; lk.out = false; lk.at = now; lk.black = black;
                olog("cover: %s", black ? "black" : "menu background");
            } else {
                // Розблоковано, а меню ще стартує: лишається сам фон
                if (lk.on && !lk.plain && lk.n >= 3) { lockEnd(); lk.on = lk.plain = true; lk.at = now; lockShow(); }
                ports::knock(ports::COVERED);
            }
        }
        if (!asleep && lk.on && lk.plain && !lk.in && !lk.out && armTicksToNs(now - lk.at) > 6'000'000'000ULL) { lk.out = true; olog("cover: nobody took the screen"); }
        if (pLockEnd.knocked() && lk.on) {                 // гра вже на екрані (або меню відкриває ядро) — розчиняємо; кнопки — наприкінці
            lk.out = true; lk.in = false;
        }
        ostage("haptics");
        haptics::update();
        ostage("audio power");
        osnd::tickPower();
        ostage("messages");
        // повідомлення системи для оверлея
        for (u32 msg; R_SUCCEEDED(appletGetMessage(&msg));) {
            olog("message %u", msg);
            if (msg == 21) { if (!ports::knock(ports::HOME_HOLD)) show(0); }                                   // утримання HOME
            else if (msg == 23 || msg == 24) show(1);                  // утримання живлення
            else if (msg == 20 && visible) hide();                        // коротке HOME
            else if (msg == 20 && lk.grab && !lk.out && lk.n < 3 && armTicksToNs(now - lk.at) > 500'000'000ULL) { if (lockPress(1ULL << 62)) unlock(); }   // не те, що розбудило
            // 55 / 56 / 57 — ShowApplicationLogo / HideApplicationLogo / ForceHideApplicationLogo (перелік uLaunch)
            else if (msg == 55) {
                // Як справжній оверлей (команди, які реалізує емулятор Lichii, бо їх кличе overlayDisp): гра може чекати на це,
                // перш ніж показати перший кадр. Кожен результат — у журнал.
                u64 logoId = 0;
                Result r2 = appletGetApplicationIdForLogo(&logoId);
                lk.app = R_SUCCEEDED(r2) ? logoId : 0;
                bool hw = false;
                Result r31 = appletIsHealthWarningRequired(&hw);
                Result r30 = hw ? appletSetHealthWarningShowingState(false) : 0;
                // Недокументовану IOverlayFunctions 70 (21.0.0+) не шлемо: ігри стартують і без неї.
                olog("logo: app %016lX (0x%X), health warning %d (0x%X / 0x%X)", (unsigned long)logoId, r2, int(hw), r31, r30);
                if (!lui.on && !visible) startLaunch();
            }
            else if ((msg == 56 || msg == 57) && lui.on) {
                lui.ready = true; lui.readyAt = float(armTicksToNs(armGetSystemTick() - lui.t0)) / 1e9f; if (msg == 57) lui.force = true;
                olog("launch screen: %s at %.2f s", msg == 57 ? "force hide" : "hide", float(armTicksToNs(armGetSystemTick() - lui.t0)) / 1e9f);
            }
        }
        // сповіщення ovln: вичитуємо завжди
        ostage("notifications");
        if (ovln::pending())
            for (ovln::RawMessage m; ovln::next(m);) {
                u16 d0 = 0; memcpy(&d0, m.data, 2);
                switch (m.tag) {
                case 1000: case 1004: {                                   // кнопки гучності (на прошивці 23 — 1004, рівень у даних)
                    // A reconnect may have started after the port check above.
                    if (pBtSync.knocked()) btSync.begin(armGetSystemTick());
                    if (asleep || btSync.suppress(armGetSystemTick())) {
                        // The open panel still refreshes its actual volume on its normal timer.
                        break;
                    }
                    AudioTarget tg; s32 v = 0; bool mu = false;
                    if (okAud && R_SUCCEEDED(audctlGetActiveOutputTarget(&tg)) && R_SUCCEEDED(audctlGetTargetVolume(&v, tg))) {
                        audctlIsTargetMute(&mu, tg);
                        s32 mx = 15; if (R_SUCCEEDED(audctlGetTargetVolumeMax(&mx)) && mx > 0) vui.max = mx;   // індикатор: рівень від 0, як у системи
                        if (!vui.on || vui.kind != 0) vui.shown = float(v) / float(vui.max);
                        vui.level = v; vui.mute = mu;
                    } else vui.level = m.data[0];
                    if (visible) { ui.vol = volume(); dirty = true; } else osd(0, 0, "");
                    break;
                }
                case 3001: {
                    if (!charging()) break;
                    const u32 pct = batteryPct();
                    char b[64];
                    if (pct >= 100) snprintf(b, sizeof b, "%s", T("Заряджено"));
                    else snprintf(b, sizeof b, "%s · %u%%", T("Заряджається"), pct);
                    osd(1, 2, b); 
                    break;
                }
                case 3002: osd(1, 1, T("Низький заряд")); break;
                // знімок (прошивка 23, за журналом): 8004 — збережено, і одразу за ним 8001 — службове, не показуємо; 8003 — не вдався
                case 8004: osd(1, 0, T("Знімок збережено")); break;
                case 8003: osd(1, 0, T("Знімок не вдався")); break;
                case 8100: osd(1, 3, T("Відео збережено")); break;
                case 8102: osd(1, 3, T("Відео не вдалося")); break;
                default: break;
                }
                if (m.tag != 1000 && m.tag != 1004)                        // утримана кнопка гучності — десятки сповіщень, не пишемо на SD кожне
                    olog("ovln tag %u size %u data %02X %02X %02X %02X", m.tag, m.size, m.data[0], m.data[1], m.data[2], m.data[3]);
            }
        if (pPanel.knocked()) {
            show(0);
        }
        if (pPower.knocked()) {
            show(1);
        }
        if (pToast.knocked()) {      // нове сповіщення від onyxshell
            loadLang();
            const std::string msg = loadToast();
            if (!msg.empty()) osd(1, 4, msg);
        }
        if (pCopy.knocked()) {      // почалась передача файла
            if (cp.state != 0 && armTicksToNs(now - cp.endedAt) > 20'000'000'000ULL) cp.dismissed = false;   // після затишшя — знову саме
            readCopy(now);
            if (cp.state == 0) {
                cp.polling = true; cp.button = true; cp.seen = false; cp.polledAt = now;
                if (visible) dirty = true;
                else if (!cp.dismissed && !lui.on) { show(2); cp.autoOpened = true; }
            }
        }
        if (cp.polling && armTicksToNs(now - cp.polledAt) > 250'000'000ULL) {
            cp.polledAt = now;
            if (readCopy(now)) dirty = true;
            if (cp.state != 0) cp.polling = false;
            else if (armTicksToNs(now - cp.changedAt) > 20'000'000'000ULL) {   // onyxshell замовк посеред передачі
                cp.state = 2; cp.endedAt = now; cp.polling = false; dirty = true;
            }
        }
        // кнопка передачі зникає, щойно панель сховано: після успіху — одразу, після помилки — коли її вже показали у вікні
        if (cp.button && !visible && !closing && (cp.state == 1 || (cp.state == 2 && cp.seen))) cp.button = false;
        // вікно, яке відкрилось саме, після вдалої передачі ховається (наступний файл відкриє його знову)
        if (visible && ui.copy && cp.autoOpened && cp.state == 1 && armTicksToNs(now - cp.endedAt) > 2'000'000'000ULL) { hide(); continue; }
        ostage("input: buttons");
        u64 down = 0;
        if (visible) { padUpdate(&pad); down = padGetButtonsDown(&pad); }   // кнопки потрібні лише відкритій панелі
        static u64 repeatKey=0, repeatAt=0;
        if (visible && (player.open || bt.open) && !ui.copy && !ui.power) {
            u64 dirs=HidNpadButton_AnyUp|HidNpadButton_AnyDown|HidNpadButton_AnyLeft|HidNpadButton_AnyRight;
            if (down&dirs) { repeatKey=down&dirs; repeatAt=now+armNsToTicks(360000000); }
            else if (!(padGetButtons(&pad)&repeatKey)) repeatKey=0;
            else if (now>=repeatAt) { down|=repeatKey; repeatAt=now+armNsToTicks(105000000); }
        } else repeatKey=0;
        const float dt = std::min(.05f, float(armTicksToNs(now - lastTick)) / 1e9f);
        lastTick = now;
        ostage("input: home/power");
        const bool homeHit = okHome && R_SUCCEEDED(eventWait(&homeEv, 0));
        const bool powerHit = okPower && R_SUCCEEDED(eventWait(&powerEv, 0));
        if (homeHit) eventClear(&homeEv);
        if (powerHit) eventClear(&powerEv);
        if ((homeHit || powerHit) && armTicksToNs(now - shownAt) > 1'500'000'000ULL) { hide(); continue; }   // не те натискання, що відкрило

        // дотик: свайп управо по панелі чи торкання поза нею — ховає. Відкрити панель дотиком не можна
        ostage("input: touch");
        HidTouchScreenState ts{};
        const bool touchNow = hidGetTouchScreenStates(&ts, 1) && ts.count > 0;
        ostage("input: touch handling");
        static int listOrigin=0;
        static BtTouch btTouch;
        if (!visible) touching = false;                           // дотик до гри чи меню — не наш
        else if (touchNow) {
            tx = ts.touches[0].x; ty = ts.touches[0].y;
            if (!touching) {
                touching = true; t0x = tx; t0y = ty; ui.dragRow = -1;
                btTouch.begin(visible && bt.open && !ui.power && !ui.copy,tx-LX,ty);
                if (visible && player.open && !ui.power && !ui.copy && tx>=LX+MX0 && tx<=LX+MX1) {
                    if (ty>=pl::WAVE_TOP && ty<pl::WAVE_BOT) ui.dragRow=20;
                    if (ty>=pl::VOL_Y && ty<=pl::VOL_Y+pl::VOL_H) ui.dragRow=21;
                    if (ty>=pl::LIST_Y) listOrigin=player.first;
                }
                if (visible && !ui.power)
                    for (auto& h : ui.hits)
                        if (h.kind == 0 && (h.row == RBright || h.row == RVol) && h.col == 0 && tx - LX >= h.x && tx - LX <= h.x + h.w && ty >= h.y && ty <= h.y + h.h) ui.dragRow = h.row;
            }
            if (visible && !ui.power && ui.dragRow < 0 && t0x > LX && tx - t0x > 90 && std::fabs(ty - t0y) < 120) { hide(); touching = false; continue; }
            if (visible && bt.open && !ui.copy && !ui.power && btTouch.scroll(t0y-ty)) {
                ui.dragRow=23;
                dirty=true;
            }
            if (visible && player.open && !ui.copy && !ui.power && t0x>=LX && t0y>=pl::LIST_Y && std::fabs(ty-t0y)>14) {
                auto v=music::view();
                if (v.count>pl::ROWS) {
                    ui.dragRow=22;
                    player.first=std::clamp(listOrigin+int((t0y-ty)/pl::ROW_STEP),0,v.count-pl::ROWS);
                    player.row=std::clamp(player.row,3+player.first,2+pl::ROWS+player.first);
                    dirty=true;
                }
            }
            if (visible && ui.dragRow==20) {
                player.row=0;
                player.preview=std::clamp((tx-LX-MX0-pl::SEEK_X0)/(MW-pl::SEEK_PAD),0.f,1.f);
                dirty=true;
            } else if (visible && ui.dragRow==21) {
                player.row=2;
                music::volume(int((tx-LX-MX0-pl::VOL_X0)*100/(MW-pl::VOL_PAD)+.5f));
                dirty=true;
            } else if (visible && ui.dragRow >= 0 && ui.dragRow<20) {
                for (auto& h : ui.hits)
                    if (h.kind == 0 && h.row == ui.dragRow && h.col == 0) {
                        const float v = std::clamp((tx - LX - h.x - 24) / std::max(1.f, h.w - 48), 0.f, 1.f);
                        if (ui.dragRow == RBright) { ui.bright = v; setBrightness(v); } else { ui.vol = v; setVolume(v); }
                    }
                dirty = true;
            }
        }

        ostage("audio idle");
        osnd::closeIfIdle(visible || closing || vui.on || lui.on || music::view().playing);
        ostage("hidden");
        if (!visible) {
            if (closing) {                                            // панель від'їжджає вправо
                ui.slide.step(0, dt, 4.2f, 1.f);
                ostage("draw closing");
                drawCurrent(dt);
                if (ui.slide.x < .02f) {
                    closing = false; gfx::clearShown();
                }
                continue;
            }
            if (lk.out) {                                             // розчиняється за 0,2 с
                lk.a -= dt / .2f;
                if (lk.a <= 0) {
                    lockEnd(); gfx::clearShown();
                } else lockShow();
                gfx::waitVsync();
                continue;
            }
            if (lk.in) {                                              // накриває за ~0,13 с
                ostage("cover");
                lk.a = std::min(1.f, lk.a + dt / .13f);
                lockShow();
                gfx::waitVsync();
                if (lk.a >= 1) { lk.in = false; ports::knock(ports::COVERED); }
                continue;
            }
            if (lk.on && lk.plain) { idle(33'000'000); continue; }
            if (lk.on && !asleep) {
                ostage("lock");
                if (lk.n < 3 && lk.grab) {                        // без grab — лише чорний екран перед сном
                    constexpr u64 STICKS = HidNpadButton_StickLLeft | HidNpadButton_StickLUp | HidNpadButton_StickLRight | HidNpadButton_StickLDown |
                                           HidNpadButton_StickRLeft | HidNpadButton_StickRUp | HidNpadButton_StickRRight | HidNpadButton_StickRDown;
                    padUpdate(&pad);
                    u64 key = padGetButtonsDown(&pad) & ~STICKS;
                    if (!key && touchNow && !lockTouch) key = 1ULL << 63;
                    lockTouch = touchNow;
                    if (key && lockPress(key)) unlock();
                    const u64 every = lk.status ? 1'000'000'000ULL : 250'000'000ULL;
                    if (lk.n < 3 && armTicksToNs(now - lk.polled) > every) {
                        lk.polled = now;
                        const u32 pct = ui.pct; const bool chg = ui.charging; const int bars = ui.bars;
                        ui.pct = batteryPct(); ui.charging = charging();
                        ui.wifi = wifiOn(); ui.bt = btOn(); ui.plane = !ui.wifi && !ui.bt; ui.bars = wifiBars();
                        if (!lk.status || pct != ui.pct || chg != ui.charging || bars != ui.bars || lk.clock != clockNow()) { lk.status = true; lockDraw(); }
                    }
                }
                idle(16'000'000);
                continue;
            }
            if (lui.on) {                                             // екран запуску гри
                ostage("draw launch");
                drawLaunch(dt);
                if (lui.ready && lui.fade.x < .02f) { lui.on = false; gfx::clearShown(); launchHide(); }
                gfx::waitVsync();
                continue;
            }
            // яскравість змінилась не з панелі (налаштування оболонки, система) і без автояскравості — той самий повзунок зверху
            if (okLbl && armTicksToNs(now - brightPoll) > 250'000'000ULL) {
                brightPoll = now;
                const float b = brightness();
                if (lastBright >= 0 && std::fabs(b - lastBright) > .005f && !autoBrightness() && armTicksToNs(now - brightOwnAt) > 1'000'000'000ULL) {
                    vui.value = b;
                    if (!vui.on || vui.kind != 2) vui.shown = lastBright;
                    osd(2, 0, "");
                }
                lastBright = b;
            }
            if (vui.on) {
                vui.slide.step(now < vui.until ? 1.f : 0.f, dt, 3.8f, .9f);
                ostage("draw osd");
                drawOsd(dt);
                if (now >= vui.until && vui.slide.x < .02f) { vui.on = false; gfx::clearShown(); }
                gfx::waitVsync();
                continue;
            }
            // сигнали й повідомлення будять одразу; за годинником — лише передача файлу і яскравість (4 рази на секунду)
            idle(cp.polling ? 33'000'000 : 250'000'000);
            continue;
        }

        Act act = ActNone;
        if (down) { act = handleButtons(down); dirty = true; }
        if (!touchNow && touching) {
            touching = false;
            if (ui.dragRow==20 && player.preview>=0) {
                music::seek(u64(music::view().length*player.preview));
                player.preview=-1;
            }
            if (ui.dragRow < 0 && std::fabs(tx - t0x) < 14 && std::fabs(ty - t0y) < 14) {
                const float lx = tx - layerX();
                const bool outside = ui.power ? lx < pw::X || lx > pw::X + pw::W || ty < pw::Y || ty > pw::Y + pw::H : lx < 0;
                if (outside) act = ActHide;                            // торкання поза панеллю чи карткою
                else for (int i = int(ui.hits.size()) - 1; i >= 0; i--) {
                    const Hit& h = ui.hits[i];
                    if (lx < h.x || ty < h.y || lx > h.x + h.w || ty > h.y + h.h) continue;
                    if (h.kind==3 || h.kind==4) player.tick=true; else haptics::press();
                    if (h.kind==3) setTab(h.row);
                    else if (h.kind==4) musicAction(h.row,h.col);
                    else if (h.kind==5) btTouch.tap(h.row);
                    else if (h.kind == 2) { ui.prow = h.row; act = powerAction(h.row); }
                    else {
                        buildRows();
                        for (int r = 0; r < int(ui.rows.size()); r++) if (ui.rows[r] == h.row) ui.row = r;
                        ui.col = h.col;
                        act = activate(h.row, h.col);
                    }
                    break;
                }
            }
            ui.dragRow = -1; dirty = true;
        }
        if (act == ActHide) { hide(); continue; }
        if (act == ActSleep) {                                        // сон: панель зникає одразу (без анімації), тоді — команда ядру
            hide(); closing = false; gfx::clearShown();
            ports::knock(ports::SLEEP);
            continue;
        }
        lastBright = ui.bright; brightOwnAt = now;

        // вібрація на кожен рух вибору — як у меню
        char sig[64]; snprintf(sig, sizeof sig, "%d:%d:%d:%d:%d", int(ui.power), int(ui.copy), ui.prow, ui.row, ui.col);
        if (bt.open && !ui.power && !ui.copy) snprintf(sig,sizeof sig,"bt:%d",bt.row);
        else if (player.open && !ui.power && !ui.copy) snprintf(sig,sizeof sig,"music:%d:%d",player.row,player.col);
        const bool quiet=(player.open && !ui.power && !ui.copy) || lastSig.starts_with("music:");
        if (buzz && player.tick && lastSig==sig) haptics::tick();
        player.tick=false;
        if (lastSig != sig) {
            static int lastPow = -1;
            if (!lastSig.empty()) { if (buzz) haptics::tick(); if (!quiet && int(ui.power) == lastPow) osnd::play(snd::Focus); }
            lastSig = sig; lastPow = int(ui.power);
        }

        ostage("refresh");
        if (armTicksToNs(now - refreshTick) > 1'000'000'000ULL) { refreshTick = now; refresh(); if (bt.open && !ui.power && !ui.copy) btRefresh(); dirty = true; }
        ostage("draw panel");
        ui.slide.step(1, dt, 3.8f, .9f);
        if (dirty || animating()) { drawCurrent(dt); dirty = false; }
        else if (player.open && !ui.power && !ui.copy && armTicksToNs(now-player.waveTick)>=50'000'000ULL) {
            auto v=music::view();
            if (v.revision!=player.revision) drawMusic(dt,v,false);
            else if (v.playing || player.amp>.01f) drawMusic(dt,v,true);   // після паузи хвиля ще випрямляється
            else { player.waveTick=now; gfx::waitVsync(); }
        } else gfx::waitVsync();
    }
    return 0;
}
