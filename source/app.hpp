#pragma once
#include "bridge_saves.hpp"
#include <bitset>
// Інтерфейс onyxshell: спільні типи, константи й клас App. Реалізація — app.cpp, home.cpp, modal.cpp, settings.cpp.
#include "gfx.hpp"
#include "sys.hpp"
#include "game_content.hpp"
#include "save_zip.hpp"
#include "style.hpp"
#include "icons.hpp"
#include "theme.hpp"
#include "config.hpp"
#include "update.hpp"
using namespace style;
#include <strings.h>
#include <unordered_map>
#include "homeipc.hpp"
#include "bg.hpp"
#include "library_scroll.hpp"
#include "nro_play.hpp"
#include "version.hpp"
#include "sound.hpp"
#include <unistd.h>
#include <cctype>
#include "i18n.hpp"
#include <switch.h>
#include <vector>
#include <string>
#include <functional>
#include <thread>
#include <cmath>
#include <cstdio>
using namespace gfx;

namespace ui {
std::string spaceLabel(u64 size);
std::string whenText(const std::string& stamp);              // РРРРММДДггххсс → «24 грудня, 01:13» (backups.cpp)
inline bool sameUser(AccountUid a, AccountUid b) { return a.uid[0] == b.uid[0] && a.uid[1] == b.uid[1]; }

// ---------- палітра й розміри (як у макеті) ----------
// текст і значки — ті самі сірі, що в оверлеї (style.hpp)
inline const Color INK = rgb(style::C_INK), INK2 = rgb(style::C_INK2), INK3 = rgb(style::C_INK3);
inline const Color DANGER = rgb(0xf09a8f);
// Номер кольору зберігається в config.ini, тож нові кольори додаються в кінець; порядок у налаштуваннях — ACCENT_ORDER
inline const uint32_t ACCENTS[8] = { 0x6b9bff, 0x4fc7b0, 0xf0a95e, 0xf2827a, 0xece8e1, 0xece8e1, 0xe8504f, 0xf07ac0 };
inline const char* ACCENT_NAMES[8] = { "Синій", "Бірюзовий", "Бурштин", "Корал", "Білий", "Від гри", "Червоний", "Рожевий" };
constexpr int ACCENT_N = 8;
static_assert(ACCENT_N == Config::ACCENT_MAX + 1);
inline const int ACCENT_ORDER[ACCENT_N] = { 0, 1, 2, 3, 6, 7, 4, 5 };
constexpr int ACCENT_GAME = 5;   // колір береться з обкладинки вибраної гри (як на Xbox)
inline const uint32_t PLACEHOLDER[6] = { 0x7a3b34, 0x2f6f5b, 0xa55a36, 0x35658f, 0x8f6a2c, 0x94485a };

constexpr float EDGE = 64;     // поля екрана: верхній рядок, бампери L/R, підказки
constexpr float TOP_Y = 38;   // верхній рядок: аватар, «Грає», пошук і налаштування, годинник і батарея
constexpr float STATUS_EDGE = 32;   // відступ статусу (годинник, Wi-Fi, батарея) від правого краю екрана

// Пружина (як у системному меню): швидко доходить до цілі з легким перельотом і відскоком.
struct Spring {
    float x = 0, v = 0;
    void step(float target, float dt, float freq = 5.f, float damping = .7f) {
        const float w = 2 * float(M_PI) * freq;
        if (std::fabs(x - target) < .0005f && std::fabs(v) < .001f) { x = target; v = 0; return; }   // вже стоїть
        int n = std::max(1, int(std::ceil(dt / .004f)));       // дрібні кроки — стабільно на будь-якому dt
        float h = dt / n;
        for (int i = 0; i < n; i++) { v += (-w * w * (x - target) - 2 * damping * w * v) * h; x += v * h; }
    }
};

inline float nowSec() { return float(armTicksToNs(armGetSystemTick()) / 1000000ULL) / 1000.f; }   // реальний час, с

inline float approach(float cur, float target, float dt, float speed = 14.f) {
    return cur + (target - cur) * (1.f - std::exp(-dt * speed));
}

inline std::string lowerAscii(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }

inline std::string firstLetter(const std::string& s) {
    if (s.empty()) return "?";
    size_t n = 1;
    while (n < s.size() && (Uint8(s[n]) & 0xC0) == 0x80) n++;
    return s.substr(0, n);
}

// Назва під плиткою бібліотеки рахується один раз: ширина повної назви і коротка версія з трикрапкою.
struct LibName { int width = -1; };   // ширина назви, виміряна один раз
struct Tile { sys::Game g; Image icon; bool tried = false; u32 seen = 0; Color tint{}; LibName ln; };
// Значки пунктів і круглого значка вгорі вікна
enum MIcon { MINone, MISleep, MIRestart, MIPower, MIPen, MIFace, MIPlus, MIPlay, MITrash, MIInfo, MIAlbum, MIKefir, MISwap, MIClose };
struct Opt { std::string label, hint; bool danger = false; std::function<void()> fn; int icon = MINone; Image img{}; std::string glyph; Color swatch{ 0, 0, 0, 0 }; };   // swatch — кружечок кольору зліва (a 0 — немає)
// Спливне вікно (як у SteamOS / Xbox): вузьке, по центру; вгорі картка гри, круглий значок або аватар, під ним заголовок.
// pair — дві кнопки поруч: opts[0] — «Ні» (B), opts[1] — головна (A, світла, у фокусі). Інакше — пункти списком.
struct Modal {
    std::string title, sub; std::vector<Opt> opts;
    void addLines(const std::string& path);
    std::vector<std::string> fileLines;
    Image icon{};                     // картка гри
    Image cover2{};                   // друга картка («закрити й запустити іншу»)
    int badge = MINone;               // круглий значок, коли картки немає
    Image avatar{}; std::string letter;   // аватар профілю
    bool pair = false;
    std::vector<std::pair<std::string, std::string>> stats;   // значення — підпис (награно, запусків)
    Color glow{}; bool hasGlow = false;                       // світіння кольору гри позаду вікна
    bool people = false;                                      // вибір профілю: аватари в ряд (opts — профілі, img — аватари)
    int focus = -1;                                           // кнопка у фокусі на старті (-1 — головна)
    uint64_t promptId = 0;
    bool partConfirm = false, backToOptions = false, lookSheet = false;
    std::vector<std::vector<std::string>> news;               // що нового в оновленні: пункти, вже перенесені по словах
    float fromX = 0, fromY = 0, fromW = 0;                    // вікно виростає з плитки (екранний квадрат), fromW 0 — з центру   // backToOptions: B — назад до опцій гри
};
enum Zone { ZTop, ZModal, ZLock, ZSet, ZLib, ZBg, ZMove, ZTest };   // ZMove — переміщення вкладки бібліотеки, ZTest — перевірка контролера (padtest.cpp)
enum HitKind { HTopItem, HOpt, HShade, HBlock, HSetSec, HSetItem, HTopIcon, HLib, HLibTab, HBgCard, HBgInfo };

// Вікно оновлення: ширина, рядок тексту, поля пункту, відступ тексту зліва
constexpr float NEWS_W = 760, NEWS_LINE = 26, NEWS_GAP = 26, NEWS_X = 54;

// Налаштування: розділи ліворуч, пункти праворуч.
enum SetKind { SToggle, SChoice, SAction, SInfo, SVersion, SPair, SCommand, SStatus, SNews };   // SStatus, SNews — сторінка оновлення
enum HeroIcon { HeroOk, HeroDown, HeroBusy, HeroFail };   // SetItem::glyph для SStatus
struct SetItem {
    SetKind kind; std::string label, value;     // value — для вибору, дії й відомостей
    bool on = false, danger = false;
    std::function<void(int)> change;            // перемикач/дія: 0; вибір: зсув на d варіантів
    std::string sub;                            // короткий підпис під пунктом — лише там, де без нього незрозуміло
    std::vector<std::string> opts; int cur = 0; // варіанти вибору: A відкриває їх списком
    int pct = -1;                               // ≥ 0 — вибір показано повзунком (відсотки)
    std::vector<Color> optC;                    // кольори варіантів: кружечок біля значення й у списку (колір акценту)
    std::function<void()> open;                 // A відкриває власний екран замість списку (вибір фону)
    int glyph = -1;                             // дія: значок праворуч замість стрілки (icons::Id)
    std::vector<std::string> subWrap;           // sub, перенесений по словах (рахується при першому малюванні)
    uint64_t game = 0;                          // ліворуч — обкладинка цієї гри
    std::string above;                          // заголовок над карткою, яку починає цей пункт
    bool cardEnd = false;                       // останній пункт своєї картки: далі — нова картка
};
struct SetSection { std::string name, note; std::vector<SetItem> items; int icon = -1; bool groupStart = false; std::string title; };   // title — заголовок праворуч, якщо інший, ніж name; groupStart: над розділом — лінія, що відділяє групу
struct Rect { float x, y, w, h; };
struct Hit { Rect r; HitKind kind; int idx, sub; };
// Калібрування одного стіка (padtest.cpp): wait — чекає черги, on — калібрується, begun — система вже почала; show — на екрані (і вже готовий чи failed).
// held — скільки секунд стік на краю, away — скільки минуло, як його відпустили; again — система не зарахувала крок
struct CalStick {
    bool show = false, wait = false, on = false, begun = false, refused = false, failed = false, again = false;
    HidNpadIdType npad{}; HidsysUniquePadId pad{}; u64 side = 0, ring = 0; u32 stage = 0; int laps = 0; float at = 0, held = 0, away = 0, peak = 0; HidAnalogStickState pos{}; std::string name;   // peak — найбільше відхилення за крок, для логу
};

// Дії доку під іграми (dockAction): Альбом, Kefir Hub / hbmenu, пошук, налаштування; контролери — індикатор унизу ліворуч.
// Живлення — лише в оверлеї.
enum DockAct { ActAlbum, ActSearch, ActControllers, ActSettings, ActKefir, DOCK_N };

class App {
public:
    int run();

private:
    // стан
    Config cfg;
    bool running = true, dirty = false;
    float dirtyTimer = 0;
    std::vector<Tile> tiles;
    std::vector<int> view;
    void libraryOptions();
    struct GamePanel {
        u64 id=0;
        int section=0;                                   // відкритий список (склад, пам'ять, мова) — щоб після підтвердження повернутись у нього
        bool protectedTitle=false;
        std::string version, location, size, language;
        u32 languages=0;
        sys::content::Details details;
        std::vector<Opt> actions;
    } panel;
    std::thread contentWorker;
    std::atomic<bool> contentReady{false};
    Result contentError=0;
    sys::content::Status contentResult{};
    void showGameOptions(const Tile& tile,Modal m);
    void openGameSub(int section);
    void gameSection(int section);
    void confirmPart(const std::string& title,const std::string& sub,NcmStorageId target,sys::content::Part part={});
    void finishContent();
    enum class SaveAction { None, List, Backup, Restore };
    SaveAction saveAction=SaveAction::None;
    saves::Profile saveProfile{};
    std::vector<saves::Found> saveCopies;
    void chooseSaves();
    void saveJob(SaveAction action,saves::Profile p,std::string path={});
    void confirmRestore(const saves::Profile& p,const saves::Found& copy,std::function<void()> back);

    // --- резервні копії збережень (backups.cpp) ---
    std::set<u64> savesDue;                                  // у ці ігри грали, а копії ще немає
    std::thread copyWorker, scanWorker;                      // робить копії; збирає список копій для розділу
    std::atomic<bool> copyStop{false}, copyDone{false}, copySpace{false}, scanStop{false}, scanDone{false};
    std::atomic<int> copyAt{0}, copyTotal{0}, copyMade{0};
    int copyShown=0, copyButton=0;                           // показане число; рядок кнопки на відкритій сторінці, -1 — немає
    bool copyEvery=false, copiesValid=false;                 // copyEvery — на прохання, а не автокопія
    float copyIdle=0;
    std::string copyFailed;                                  // ці два пише лише потік, читають після join
    std::vector<u64> copyPaid;
    std::vector<saves::Found> copies, scanResult;
    std::set<u64> savedGames, scanGames;                     // ігри, що мають збереження на консолі
    u64 copyGame=0; int copyRow=0;                           // відкрита сторінка гри й пункт, з якого її відкрили
    void startCopies(const std::set<u64>& ids,bool every);
    void copyGames(const std::vector<std::pair<u64,std::string>>& games,const std::vector<std::pair<AccountUid,std::string>>& people,int days);   // у потоці
    std::string copyProgress() const { return copyTotal ? std::to_string(copyAt)+" / "+std::to_string(copyTotal) : "…"; }
    void stopCopies();
    void finishCopies();
    void markSaveDue(u64 id);
    void copiesTick(float dt);
    bool onCopiesPage() const;
    void invalidateCopies();
    void scanCopies();
    void copiesItems(SetSection& s);
    void gameCopiesItems(SetSection& s);
    bool isRealGame(const Tile* t) const { return t && !t->g.name.empty() && !isKefirForwarder(t->g); }   // а не ярлик Kefir
    void copyNowItem(SetSection& s,const char* label,std::set<u64> ids);
    void openGameCopies(u64 id);
    void closeGameCopies();
    void openCopy(const saves::Found& f);
    void confirmDropCopies(const std::string& title,const std::string& sub,std::vector<std::string> paths);
    void saveList();
    void cancelPart();
    void finishNro();
    bool activeNro(const std::string& path) const {
        return !path.empty() && sys::game::id() == sys::kAppSlotId && path == runningNro;
    }
    void confirmDeleteNro();
    std::string runningNro;
    bool libraryActive() const {
        if (!libraryCount()) return false;
        if (!homebrewSelected()) return li >= 0 && li < int(libOrd.size()) && isActive(lv(li));
        return hi >= 0 && hi < int(nros.size()) && activeNro(nros[hi].path);
    }
    int kefirIdx = -1;
    static constexpr int Forward = -2;  // internal launch target, never a view index
    Tile forwardTile;
    std::string appNro;
    static bool isKefirForwarder(const sys::Game& g) { return g.id == sys::kKefirId || g.name == "Kefir Hub"; }
    // Kefir Hub запущений як програма (форвардер): кнопка в доці продовжує його, X — закриває
    bool kefirRunning() const { return kefirIdx >= 0 && kefirIdx < int(view.size()) && sys::game::active() && sys::game::id() == tiles[view[kefirIdx]].g.id; }
    bool loading = true, scanningGames = true;
    float rescanIn = -1;
    void updateLibrary(float dt);
    void applyGames(std::vector<sys::Game> games);
    int mi = 0;
    Zone zone = ZLib, beforeModal = ZLib;
    std::string query;
    Modal modal;
    std::vector<Hit> hits;
    std::vector<std::pair<Rect, u64>> hintHits;

    // анімації
    Spring dockPop{ 1.f, 0.f }, dockGrow[5] = { { 1 }, { 1 }, { 1 }, { 1 }, { 1 } }; int dockFocus = -1, dockMove = -1; float dockMoveT = 0;   // док: рамка, ріст значків, чий рух триває
    Spring ringPop{ 1.f, 0.f }; int ringFor = -1;      // «підскок» рамки при зміні вибраної гри (ряд і бібліотека)
    void askCloseGame();
    float drawStatus(float right, float cy, bool interactive, bool withClock);
    // Рамка фокуса (плитки, кнопки, значки доку): x, y, w, h, rad — зовнішній край
    void shimmerStroke(float alpha, float x, float y, float w, float h, float rad) {
        if (cfg.wheel) { wheelStroke(alpha, x, y, w, h, rad); return; }
        // Перелив з кольору акценту (style::SHIMMER_*): два градієнти, що повільно обертаються, другий — на чверть оберту далі.
        // Кут рахуємо в частках сторін: тоді в кожній точці колір ходить рівною хвилею за будь-якої форми. У пікселях на широких
        // рядках він за кадр перескакував з краю в край. SPAN — край градієнта за кутом рамки, щоб колір ніде не завмирав.
        constexpr float SPAN = 1.35f;
        auto nc = [](Color c, float a) { return nvgRGBA(c.r, c.g, c.b, Uint8(255 * std::clamp(a, 0.f, 1.f))); };
        const float cx = x + w / 2, cy = y + h / 2, t = FOCUS_W;
        auto pass = [&](const SoftColor& c0, const SoftColor& c1, float a, float angle) {
            const float gx = std::cos(angle) * 2 / w, gy = std::sin(angle) * 2 / h, k = SPAN / (gx * gx + gy * gy);
            nvgBeginPath(vg); nvgRoundedRect(vg, x + t / 2, y + t / 2, w - t, h - t, std::max(0.f, rad - t / 2));
            nvgStrokeWidth(vg, t);
            nvgStrokePaint(vg, nvgLinearGradient(vg, cx - gx * k, cy - gy * k, cx + gx * k, cy + gy * k, nc(c0.color(), a), nc(c1.color(), a)));
            nvgStroke(vg);
        };
        const float an = time * .9f;
        pass(ringCur[0], ringCur[1], alpha, an);
        pass(ringCur[2], ringCur[3], alpha * style::SHIMMER_HA, an + NVG_PI / 2);
    }
    // Колесо кольорів. NanoVG не має градієнта вздовж контуру, тож рамку складено з відрізків із лінійним градієнтом:
    // пряма сторона ділиться лише там, де на ній опора колеса (це точно), кут — на короткі дуги.
    void wheelStroke(float alpha, float x, float y, float w, float h, float rad) {
        const style::Wheel wheel(time);
        const float t = FOCUS_W / 2, cx = x + w / 2, cy = y + h / 2, ew = w / 2 - t, eh = h / 2 - t;   // ew, eh — осьова лінія рамки
        const float r = std::clamp(rad - t, 1.f, std::max(1.f, std::min(ew, eh))), hw = ew - r, hh = eh - r;
        const Uint8 a8 = Uint8(255 * std::clamp(alpha, 0.f, 1.f));
        auto col = [&](float px, float py) {
            const auto c = wheel.at(style::Wheel::pos((px - cx) / ew, (py - cy) / eh));
            return nvgRGBA(Uint8(c.r), Uint8(c.g), Uint8(c.b), a8);
        };
        nvgStrokeWidth(vg, FOCUS_W);
        auto stroke = [&](float ax, float ay, float bx, float by) {
            nvgStrokePaint(vg, nvgLinearGradient(vg, ax, ay, bx, by, col(ax, ay), col(bx, by)));
            nvgStroke(vg);
        };
        const int arcs = std::clamp(int(std::ceil(r * NVG_PI / 2 / 8)), 3, 6);
        for (int k = 0; k < 4; k++) {                          // чверть: сторона за годинниковою стрілкою (верх, право, низ, ліво), тоді кут
            const float nx = k == 1 ? 1.f : k == 3 ? -1.f : 0.f, ny = k == 0 ? -1.f : k == 2 ? 1.f : 0.f, dx = -ny, dy = nx;
            const float half = k % 2 ? hh : hw, ox = cx + nx * ew, oy = cy + ny * eh;
            auto side = [&](float a, float b) {
                if (b - a < .5f) return;
                nvgBeginPath(vg);                              // нахлист пів пікселя — щоб між відрізками не було щілин
                nvgMoveTo(vg, ox + dx * (a - .5f), oy + dy * (a - .5f)); nvgLineTo(vg, ox + dx * (b + .5f), oy + dy * (b + .5f));
                stroke(ox + dx * a, oy + dy * a, ox + dx * b, oy + dy * b);
            };
            const float cut = std::clamp((2 * wheel.stop() - 1) * (half + r), -half, half);
            side(-half, cut); side(cut, half);
            const float qx = cx + (k < 2 ? hw : -hw), qy = cy + (k == 1 || k == 2 ? hh : -hh), a0 = NVG_PI / 2 * (k - 1), o = .5f / r;
            for (int i = 0; i < arcs; i++) {
                const float a = a0 + NVG_PI / 2 * i / arcs, b = a0 + NVG_PI / 2 * (i + 1) / arcs;
                nvgBeginPath(vg); nvgArc(vg, qx, qy, r, a - o, b + o, NVG_CW);
                stroke(qx + r * std::cos(a), qy + r * std::sin(a), qx + r * std::cos(b), qy + r * std::sin(b));
            }
        }
    }
    void gameRing(float x, float y, float w, float h, float rad, float alpha, int key, float dt) {
        if (key != ringFor) { ringFor = key; ringPop = { 1.07f, 0.f }; }   // нова гра — рамка з'являється трохи більшою
        ringPop.step(1.f, dt, 7.f, .42f);
        const float g = 4, t = FOCUS_W;                      // зазор від плитки і товщина
        const float pop = (std::min(w, h) + 2 * (g + t)) * (ringPop.x - 1);   // від меншого боку: довгий рядок списку не вистрибує за екран
        const float ew = w + 2 * (g + t) + pop, eh = h + 2 * (g + t) + pop;
        const float ex = x + w / 2 - ew / 2, ey = y + h / 2 - eh / 2;
        const float rr = rad + g + t;
        // відступ між плиткою і рамкою — суцільний темний (як фон теми на Switch), щоб не просвічувало світле тло
        nvgBeginPath(vg);
        nvgRoundedRect(vg, ex + t, ey + t, ew - 2 * t, eh - 2 * t, std::max(0.f, rr - t));
        nvgRoundedRect(vg, x, y, w, h, rad); nvgPathWinding(vg, NVG_HOLE);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, Uint8(255 * std::clamp(alpha, 0.f, 1.f)))); nvgFill(vg);
        shimmerStroke(alpha, ex, ey, ew, eh, rr);
    }   // прямокутники плиток у ряду (для екрана запуску) і рамка фокуса
    float modalA = 0;
    float lastInputAt = 0, hintA = 1;                     // остання дія кнопкою чи пальцем; видимість підказок (згасають)
    std::string lastFocusSig;
    float time = 0;

    // статус
    sys::Power pw; sys::Net nt; sys::Pads pads;
    bool statusInit = false, lowWarned = false;
    float statusTimer = 0;
    std::string clockStr = "--:--", dateStr;
    s32 tzOffset = 0;
    u64 nowPosix = 0;

    // профілі
    std::vector<sys::User> users;
    std::vector<Image> avatars;
    int curUser = -1;
    static std::string userKey(const AccountUid& u) { char b[40]; snprintf(b, sizeof b, "%016llx%016llx", (unsigned long long)u.uid[0], (unsigned long long)u.uid[1]); return b; }

    // натискання: елемент коротко «присідає», а дія виконується після цього (як у системному меню)
    std::string pressKey; float pressT = 1;
    std::function<void()> pending; float pendingT = 0;
    Spring pressSp{ 1.f, 0.f };
    void pressFx(const std::string& k, bool sound = true) {
        if (!sound) {}
        else if (k.rfind("lib", 0) == 0) snd::play(isActive(lv(atoi(k.c_str() + 3))) ? snd::Resume : snd::LibDecide);
        else if (k == "top") snd::play(snd::AccDecide);
        else snd::play(snd::Decide);
        if (cfg.haptics) sys::vibratePress();
        pressKey = k; pressT = 0; pressSp.x = 1.f; pressSp.v = -3.6f; }   // «удар» вниз, далі пружина повертає
    float pressScale(const std::string& k) const {
        if (pressT > 1.2f || k != pressKey) return 1.f;
        return pressSp.x;
    }
    float pressScale(const char* prefix, int idx) const {
        if (pressT > 1.2f || pressKey.empty()) return 1.f;
        char b[24]; snprintf(b, sizeof b, "%s%d", prefix, idx);
        return pressKey == b ? pressSp.x : 1.f;
    }
    void later(std::function<void()> f, float d = .13f) { pending = std::move(f); pendingT = d; }
    std::vector<bg::Option> bgs;
    int bgIndex = 0;

    // ресурси
    Image kefirIcon; bool kefirIconTried = false;          // значок Kefir Hub із hbmenu.nro — на кнопці в доці замість літери
    static constexpr u64 kKefirIconKey = 0xE0FEF1B0B0000001ULL;
    bool kefir = false;                                  // sdmc:/hbmenu.nro — це Kefir Hub: на кнопці hbmenu значок Kefir
    bool hasHb = false;                                   // є sdmc:/hbmenu.nro — у верхній панелі й доку кнопка hbmenu
    void openKefir();
    void powerDown(bool off);                           // зберегти, екран зі значком, системна послідовність (запасне — bpc)
    void powerScreen(bool off);                         // як у стандартного меню: екран зі значком перед перезавантаженням / вимкненням

    // ввід
    PadState pad;
    u64 heldDir = 0, stickPrev = 0, stickLatch[2] = {}; float repeatT = 0;
    bool touching = false; float tx0 = 0, ty0 = 0, tx = 0, ty = 0;
    enum Drag { DNone, DLib, DLibBar, DSettings, DSettingsList, DSetNav, DBgStrip } drag = DNone;
    int sectionAt(float x, float y) const { for (auto& q : hits) if (q.kind == HSetSec && x >= q.r.x && x < q.r.x + q.r.w && y >= q.r.y && y < q.r.y + q.r.h) return q.idx; return -1; }
    void openSection(int i) { if (i != si || updatePage || copyGame) { updatePage = false; copyGame = 0; si = i; sj = 0; setScroll = 0; buildSettings(); snd::play(snd::Touch); } setInItems = false; setSlide = -1; navFollow = true; }
    struct SwipeList {
        Rect area{};
        float limit = 0, start = 0;
        bool contains(float x, float y) const {
            return limit > 0 && x >= area.x && x < area.x + area.w && y >= area.y && y < area.y + area.h;
        }
        float offset(float dy) const { return std::clamp(start - dy, 0.f, limit); }
    } settingsSwipe, choiceSwipe, navSwipe;
    bool dragMoved = false;
    float velX = 0, lastTx = 0, flingT = 0;   // швидкість пальця для «вжуху» і час плавного гальмування (стрічка фонів)

    // Колір, що плавно перетікає до цільового. Дробовий: у цілих числах малі кроки губились, і колір ішов сходинками
    struct SoftColor {
        float r, g, b;
        SoftColor(Color c) : r(c.r), g(c.g), b(c.b) {}
        void step(Color to, float k) { r += (to.r - r) * k; g += (to.g - g) * k; b += (to.b - b) * k; }
        Color color() const { return { Uint8(r + .5f), Uint8(g + .5f), Uint8(b + .5f), 255 }; }
    };
    SoftColor accSoft{ rgb(0xece8e1) };
    Color accCur = accSoft.color();                   // поточний акцент
    // Кольори переливу рамки (style::SHIMMER_*) від цільового акценту, кожен перетікає сам. Рахувати їх від проміжного не можна:
    // між двома іграми він проходить майже через сірий, і відтінок рамки перескакував
    SoftColor ringCur[4]{ accSoft, accSoft, accSoft, accSoft };
    Color accent() const { return accCur; }
    // кружечок увімкненого перемикача: на світлому акценті (білий, жовтий, сіра обкладинка) — темний, інакше його не видно
    Color knobOn() const { return .299f * accCur.r + .587f * accCur.g + .114f * accCur.b > 205 ? rgb(C_INK_DARK) : INK; }
    Color accentColor(int id) {
        if (id == ACCENT_GAME)
            if (const int n = libraryCount(); n > 0) {         // колір обкладинки плитки, вибраної в бібліотеці (гра чи homebrew)
                const CardRef c = cardAt(libTab, std::clamp(cursorAt(libTab), 0, n - 1));
                const Image& im = c.hb ? nroIcon[c.index] : tiles[view[lv(c.index)]].icon;
                if (im && im.tone) return rgb(im.tone);
            }
        return rgb(ACCENTS[std::clamp(id, 0, ACCENT_N - 1)]);   // «Від гри» без обкладинки — білий
    }
    void updateAccent(float dt) {
        const Color tgt = accentColor(cfg.accent);
        accSoft.step(tgt, 1.f - std::exp(-dt * 7.f)); accCur = accSoft.color();
        const float k = 1.f - std::exp(-dt * 4.f);
        ringCur[0].step(hueShift(tgt, style::SHIMMER_A0), k); ringCur[1].step(hueShift(tgt, style::SHIMMER_A1), k);
        ringCur[2].step(hueShift(tgt, style::SHIMMER_H0, style::SHIMMER_HV), k); ringCur[3].step(hueShift(tgt, style::SHIMMER_H1, style::SHIMMER_HV), k);
        // той самий колір — оверлею (рамка фокуса в панелі керування); пишемо лише коли ціль змінилась, не частіше ніж раз на 0,4 с
        const unsigned want = (cfg.wheel ? theme::WHEEL : 0u) | (unsigned(tgt.r) << 16) | (unsigned(tgt.g) << 8) | tgt.b;
        if (want != accWritten && armTicksToNs(armGetSystemTick() - accWrittenAt) > 400000000ULL) { sys::saveAccent(want); accWritten = want; accWrittenAt = armGetSystemTick(); }
    }
    unsigned accWritten = 0xFFFFFFFF; u64 accWrittenAt = 0;
    Color ground() const { return rgb(bgs.empty() ? 0x000000 : bgs[bgIndex].ground); }
    void drawBgDim() { if (bg::dimmable()) fillRect(0, 0, 1280, 720, withA(ground(), cfg.dim / 100.f)); }   // затемнення фону з налаштувань

    // --- логіка ---
    void loadResources();
    void rebuildView();
    void updateStatus();
    void notify(const std::string& m);                    // повідомлення в «острові» біля аватара
    // екран блокування (режим HOME-меню)
    u64 lockKey = 0; int lockN = 0; bool resumeAfterUnlock = false;
    Spring lockSp[3];
    std::string nameOf(u64 id) const { for (auto& t : tiles) if (t.g.id == id) return t.g.name; return T("гру"); }
    // Верхній рядок (зона ZTop): профіль, пігулка «Грає» (лише коли гра запущена), далі капсула: Альбом, Kefir Hub
    // (лише коли є hbmenu.nro), пошук, налаштування
    // вгорі: аватар · «Грає» · «Є оновлення» · вкладки; док унизу: Альбом · Kefir · пошук · налаштування · живлення (порядок — як на екрані)
    enum : int { TopAvatar, TopPlaying, TopUpdate, TopTabs, TopAlbum, TopKefir, TopSearch, TopSettings, TopPower };
    float dockX[TopPower + 1] = {};                    // центри кнопок доку (для переходу на найближчу)
    bool repeatPress = false;                             // натискання — повтор від утримання (у док з сітки так не переходимо)
    void toDock();
    int topSel = TopAvatar;
    bool topOn(int item) const { return zone == ZTop && topSel == item; }
    // Плавність бібліотеки: плитки доїжджають на нові місця (сортування, розкладка, склад), поки morphT > 0;
    // обкладинки проявляються; вікно опцій виростає з плитки; запуск — обкладинка росте з плитки.
    struct CardAnim { float x = 0, y = 0, s = 0; u32 seen = 0; };
    std::unordered_map<u64, CardAnim> cardAnim;
    std::unordered_map<u64, float> coverBorn;             // коли обкладинка картки вперше намалювалась (для появи)
    float morphT = 0;
    void startMorph() { morphT = .6f; }
    Rect focusRect{};                                     // екранний квадрат вибраної плитки
    // Те, що запущено, показуємо капсулою біля аватара або (cfg.playingTile) першою плиткою в «Усіх іграх». Плитки немає
    // (інша вкладка, пошук, .nro не зі списку) — лишається капсула.
    bool playingPill() const {
        return sys::game::active() && !(cfg.playingTile && libTab == TabAll && std::any_of(allCards.begin(), allCards.end(), [&](CardRef c) { return cardActive(c) && !isAppSlot(c); }));
    }
    bool topShown(int item) const { return item == TopPlaying ? playingPill() : item == TopUpdate ? !updateReady.empty() : item == TopKefir ? hasHb : true; }
    void topMove(int dir) {                               // стіком між пунктами; приховані пропускаються
        const bool dock = topSel >= TopAlbum;              // дві групи: верхній рядок і док; ← → не перескакують між ними
        const int lo = dock ? TopAlbum : TopAvatar, hi = dock ? TopPower : TopTabs;
        int t = topSel + dir;
        while (t >= lo && t <= hi && !topShown(t)) t += dir;
        if (t < lo || t > hi) { snd::play(snd::Limit); return; }
        topSel = t; topFocusSound(t);
    }
    void openPower();                                     // вікно живлення: картка onyxoverlay, без нього — своє
    void topAction(int item);                             // A чи другий дотик по пункту верхнього рядка
    // звук фокуса: у доці — як у системних кнопок Switch (Альбом — свій), вгорі — звук рядка профілю
    static void topFocusSound(int item) { snd::play(item == TopAlbum ? snd::AlbumFocus : item >= TopKefir ? snd::AppletFocus : snd::AccFocus); }
    float tabsL = 250, tabsR = 860;                       // межі капсули вкладок у верхньому рядку (рахує drawTop)
    bool isActive(int idx) const {
        if (idx < 0 || idx >= int(view.size()) || !sys::game::active()) return false;
        return tiles[view[idx]].g.id == sys::game::id();
    }
    void onMessage(u32 msg);
    void lockPress(u64 key);
    void drawLock(float dt);
    void fadeToBlack(float seconds);
    void closeToLoader();                            // попросити ядро відкрити .nro з LAUNCH_REQUEST і завмерти
    Zone lastZone = ZLib;
    float newsTo = 0;                                     // куди доїжджає список новинок
    float modalScroll = 0; bool modalScrollSnap = true;      // прокрутка довгого списку у вікні
    void openModal(Modal m) { if (zone != ZModal) { beforeModal = zone; snd::play(snd::DialogOpen); } modal = std::move(m); modalScroll = newsTo = 0; modalScrollSnap = true; choiceSwipe = {}; mi = modal.focus >= 0 ? modal.focus : modal.pair && modal.opts.size() > 1 ? 1 : 0; zone = ZModal; }
    void mIcon(int k, float cx, float cy, Color c);
    Modal gameModal(const Tile* t, const std::string& title);
    void drawGameCard(float a);
    bool drawButtonBar(float x, float by, float W, float BAR, float a, float* rt);
    const Tile* tileOf(u64 id) const {                    // слот Onyx Box — не гра: запущений у ньому .nro дає playing()
        if (id != sys::kAppSlotId) for (const auto& t : tiles) if (t.g.id == id) return &t;
        return nullptr;
    }
    // Що зараз запущено — гра чи .nro в Onyx Box: назва, обкладинка (одразу й замовляється), колір без обкладинки
    struct Playing { std::string name; const Image* icon = nullptr; Color tint{}; };
    Playing playing();
    std::string nroTitle(const std::string& path) const;
    void closeModal() { zone = beforeModal; if (zone == ZTest) waitRelease = true; }   // B, що закрила вікно, — не «утримуйте, щоб вийти»
    void openQS();
    void launch(int idx);
    void startGame(int idx);
    void confirmDelete(int idx);
    void confirmDeleteTile(const Tile& tile);
    void openProfiles();
    void openPeople(std::function<void(int)> pick, bool withAdd);   // «Хто грає?»: pick(i) — індекс у users
    int launchUser = -1;                                // профіль, вибраний для наступного запуску гри
    float peopleAt = 0; int peopleLast = -1;            // коли фокус перейшов на інший аватар — для «вистрибування» рамки
    void drawPeople(float a);
    void search();
    void dockAction(DockAct act);
    void applyBg(int i);                                  // фон для всіх вкладок, у яких немає свого
    void markDirty() { dirty = true; dirtyTimer = 1.f; }

    // --- налаштування ---
    std::vector<SetSection> sets;
    int si = 0, sj = 0; bool setInItems = false;
    int setSlide = -1;                                    // рядок повзунка, який зараз рухають (A — почати, B — закінчити)
    bool sliding() const { return zone == ZSet && setInItems && setSlide == sj && sj < int(sets[si].items.size()) && sets[si].items[sj].pct >= 0; }
    int versionTaps = 0;
    float versionDeadline = 0;
    bool bridgeDiagnostics(const std::string& op);
    void bridgeInput(float dt);
    uint64_t bridgePrompt = 0;
    bool bridgeTools(const std::string& op);
    std::string bridgeResult = "idle";
    std::string updateReady;                              // завантажена версія, що чекає в «острові»
    int updateState = -1;
    bool captureFrame = false;
    float frameWindow = 0, bridgeFps = 0;
    int frameCount = 0;
    float setA = 0, setScroll = 0;
    // Смуга прокрутки списку, як в Android: тонка, без доріжки; з'являється, коли список гортається або щойно відкрився, і тане
    struct ScrollHint {
        static constexpr float W = 4, MIN = 40, HOLD = .9f, FADE = .35f;
        float at = -1, limit = 0, left = 0;               // left — скільки ще видно, с
        void draw(float x, float top, float view, float limitNow, float offset, float dt) {
            left = std::max(0.f, left - dt);
            if (std::fabs(offset - at) > .3f || limitNow != limit) left = HOLD + FADE;
            at = offset; limit = limitNow;
            if (limit <= 0 || left <= 0) return;
            const float h = std::max(MIN, view * view / (view + limit));
            gfx::fillRound(x, top + (view - h) * std::clamp(offset / limit, 0.f, 1.f), W, h, W / 2, withA(rgb(C_INK2), .55f * std::min(1.f, left / FADE)));
        }
    } navBar, setBar, newsBar;
    void fadeEdges(Color bg, float x, float w, float top, float view, float limit, float offset);
    float navScroll = -1; bool navFollow = true;         // список розділів: -1 — одразу стати на вибраний; після свайпу за вибором не їде
    std::vector<float> setKnob;
    // сумісність з утилітами на SD
    // Сон: перед ним малювання повністю зупиняється — інакше програма може застрягти на виводі кадру,
    // коли система вимикає екран, і консоль не прокинеться. Знову малюємо після «прокинулись» (26) або першого вводу.
    bool asleep = false;
    std::atomic<bool> soundsOk{ false };
    std::thread soundThread;
    // «Готове» ядро отримує не з першим кадром, а коли меню вже не смикатиметься: список ігор прийшов, обкладинки видимих
    // плиток уже в текстурах, кадри йдуть рівно. Доти ядро тримає на екрані чорну заслінку оверлея, а тоді вона
    // розчиняється над готовим меню. Довше 1,2 с не чекаємо.
    bool readyWait = false, framesOn = false; float shownAt = 0;
    void reportFrames(int minSlow);                       // рядок «frames:» у журнал і новий відлік
    const char* worstStep = ""; float worstStepMs = 0;        // журнал кадрів: найдовший крок циклу в найгіршому кадрі
    bool appletWasOpen = false;                           // з минулого кадру було відкрите системне вікно
    bool menuSettled(float frameMs) const {
        if (time - shownAt > 1.2f) return true;
        if (loading || frameMs > 25.f) return false;
        for (int i = 0; i < std::min(libraryCount(), 8); i++) {   // перші плитки вкладки вже з обкладинками
            const CardRef c = cardAt(libTab, i);
            if (c.hb ? !nroIcon[c.index] && !nros[c.index].iconJpg.empty() : !tiles[view[lv(c.index)]].icon && !tiles[view[lv(c.index)]].g.iconJpg.empty()) return false;
        }
        return true;
    }
    void soundsReady() { if (soundThread.joinable()) soundThread.join(); }
    void goSleep() {
        if (asleep || resuming) return;                   // друге натискання живлення поспіль; або вже йдемо в гру
        // Як стандартне меню й uMenu (uLaunch): меню живе весь сон. Нове меню після пробудження діставало контролер лише
        // через ~2,7 с (журнал: «pad connected»), тож перезапускати його через сон не можна. Звук на час сну закритий,
        // після пробудження відкривається наново (як у uMenu: інакше після сну audout заїкається), блокування — меню саме.
        stopCopies();
        soundsReady();
        snd::suspend();
        pauseNet();
        asleep = true; sys::log("sleep requested"); sys::sleepNow();
    }
    void wakeUp(const char* why) {
        if (asleep) resumeNet();                          // лише той сон, що закривав мережу
        asleep = false; sys::log("wake: %s", why);
        snd::resume();
    }
    // Мережа меню (Onyx Bridge, перевірка оновлень) закрита на час сну й будь-якого системного вікна меню: відкрите
    // з'єднання під час сну після вікна контролерів вбивало мережеву службу всієї консолі (перевірено вимкненням Bridge).
    // Лічильник — бо сон буває й поки відкрите системне вікно.
    int netPaused = 0;
    void park();                                          // завмерти, поки на екрані гра чи Альбом, і показатися знову
    bool waitRelease = false;                             // щойно показались: кнопки, затиснуті ще в грі, не рахуються
    void pauseNet();
    void resumeNet();
    bool wantBridge() const { return cfg.developer && cfg.bridgeEnabled; }
    void startBridge();                                   // запустити, якщо ввімкнений; не вдалося — вимкнути з повідомленням
    std::vector<u32> deferredEvents;                      // прийшли, поки відкрите системне вікно: обробити після нього
    void loadState();                                     // до графіки: налаштування, профілі, запуск списку ігор у фоні
    void reloadGames();                                   // перечитати список ігор у фоні (з урахуванням того, що вже на плитках)
    void openStart(u64 flags);                            // з чого починаємо: блокування, гра, налаштування, помилка
    void showLock() { zone = ZLock; lockN = 0; lockKey = 0; for (auto& s : lockSp) s = {}; snd::play(snd::LockIn); }
    std::string failedGame;                               // гра впала, поки інтерфейсу не було: назвати її, щойно завантажиться список
    u64 failedId = 0;
    float homeAt = -10;        // час останньої дії HOME: повідомлення системи й подія hid можуть прийти обидва   // HOME-меню: запобіжник від циклу падінь уже скинуто
    u64 ovlCombo = 0; sys::HblKey hbl;
    bool keyHeld(u64 k) { return k && (padGetButtons(&pad) & k); }
    void openSettings();
    // бібліотека: сітка всіх ігор, як у SteamOS
    int li = 0; float libScroll = 0, libDragStart = 0;
    float libBarTime = 0, libBarAlpha = 0;
    bool draggingLibrary() const { return drag == DLib || drag == DLibBar; }
    struct CardRef { bool hb; int index; };   // картка бібліотеки: гра (index — позиція в libOrd) чи .nro (index у nros)
    u64 cardUid(CardRef c) const;                         // стійкий ключ картки (id гри чи хеш шляху .nro)
    Rect morphCard(int tab, CardRef c, float x, float y, float s, float dt);
    struct Collection {
        std::string name;
        std::vector<std::string> keys;
        std::vector<CardRef> cards;
        int cursor = 0;
    };
    std::vector<Collection> collections;
    // Вкладки: «Усі ігри» (сортування — Y), Homebrew (.nro з SD), далі колекції
    enum : int { TabAll, TabHb, TabFixed };
    int mainTab = TabAll;                                 // з неї меню стартує, на неї веде HOME (налаштування «Головна вкладка»)
    int hbCur = 0;
    int collOf(int tab) const { return tab >= TabFixed ? tab - TabFixed : -1; }
    int tabCount() const { return int(collections.size()) + TabFixed; }
    std::string tabName(int tab) const;
    int countFor(int tab) const {
        return tab == TabAll ? int(allCards.size())
             : tab == TabHb ? int(nros.size()) : int(collections[tab-TabFixed].cards.size());
    }
    int libraryCount() const { return countFor(libTab); }
    int& cursorFor(int tab) { return tab == TabAll ? allCur : tab == TabHb ? hbCur : collections[tab-TabFixed].cursor; }
    int cursorAt(int tab) const { return const_cast<App*>(this)->cursorFor(tab); }
    CardRef cardAt(int tab, int pos) const {
        if (tab == TabAll) return pos >= 0 && pos < int(allCards.size()) ? allCards[pos] : CardRef{ false, pos };
        if (tab == TabHb) return { true, pos >= 0 && pos < int(hbOrd.size()) ? hbOrd[pos] : pos };
        return collections[tab-TabFixed].cards[pos];
    }
    bool homebrewSelected() const {
        if (!libraryCount()) return libTab == TabHb;
        return cardAt(libTab, std::clamp(cursorAt(libTab), 0, libraryCount() - 1)).hb;
    }
    void syncSelection();
    std::string cardKey(CardRef card) const;
    const std::string& cardName(CardRef card) const;
    void loadCollections();
    bool saveCollections();
    void refreshCollections();
    void focusRunning();                                  // курсор «Усіх ігор» — на запущену гру
    void albumHere();
    // Відеокарту відпустили й підняли (gfx::release/acquire): усі текстури меню вже не існують — забути й довантажити
    void graphicsReset();
    void loadAvatars();

    bool snapLibrary = false;                             // наступний кадр — сітка одразу на місці, без доїзду (меню знову показали)
    // «Усі ігри»: ігри системи + homebrew, доданий вручну (+ → «Додати в Усі ігри»). allHb — шлях .nro і час додавання
    // чи останнього запуску з меню: за ним homebrew стоїть серед ігор у сортуванні «Нещодавні».
    int allCur = 0;
    bool cardActive(CardRef c) const { return c.hb ? activeNro(nros[c.index].path) : isActive(lv(c.index)); }
    bool isAppSlot(CardRef c) const { return !c.hb && tiles[view[lv(c.index)]].g.id == sys::kAppSlotId; }   // «Onyx Box» — обгортка, а не програма
    // Закріплене — перше в кожній вкладці, а між собою — за вибраним порядком. Homebrew — зірочка поруч із .nro (спільна з hbmenu
    // і Kefir Hub), ігри — pins.txt: рядки «час G <id>»
    std::unordered_map<std::string,u64> gamePins;
    bool pinned(CardRef c) const { return c.hb ? nros[c.index].star : gamePins.count(gameKey(tiles[view[lv(c.index)]].g.id)) > 0; }
    void togglePin(const std::string& key);
    // Щойно встановлені ігри (new.txt: «час G <id>»): в «Усіх іграх» — одразу за першою і з крапкою, поки не запустили
    std::unordered_map<std::string,u64> newGames;
    u64 newSince(CardRef c) const {                       // 0 — не нова
        if (c.hb) return 0;
        const auto& g = tiles[view[lv(c.index)]].g;
        const auto it = newGames.find(gameKey(g.id));
        return it != newGames.end() && playedAt(g) < it->second ? it->second : 0;
    }
    void markNew(const std::vector<sys::Game>& games);    // порівняти новий список із плитками
    std::vector<CardRef> allCards;
    std::vector<std::string> allKeys;                     // ключі allCards з минулої збірки: щоб курсор лишався на тій самій картці
    std::vector<std::pair<std::string,u64>> allHb;
    bool allHbLoaded = false;
    void buildAllCards();
    bool inAll(const std::string& path) const;
    void setInAll(const std::string& path, bool on);      // додати (час — зараз, тож у «Нещодавніх» стає першим) чи прибрати
    void touchInAll(const std::string& path);             // .nro стартував з меню — запам'ятати час (для сортування «Останній запуск»)
    NroPlay nroPlay;                                      // хвилини в .nro (файл nroplay.txt)
    void countNro(const std::string& next = "");          // врахувати, скільки працював останній .nro; next — той, що стартує
    std::vector<int> hbOrd;                               // порядок вкладки Homebrew: індекси nros за cfg.sort
    // Час останнього запуску з меню: ключ — шлях .nro або «G <id гри>» (файл nrotimes.txt)
    std::unordered_map<std::string,u64> launchTimes;
    void loadLaunchTimes();
    void importHubLaunches();                             // homebrew, запущене з Kefir Hub, — теж у «Останній запуск»
    void touchLaunch(const std::string& key);             // щойно запущено — запам'ятати час
    u64 launchTime(const std::string& key) const;
    static std::string gameKey(u64 id) { char b[20]; snprintf(b, sizeof b, "G %016llX", (unsigned long long)id); return b; }
    // коли гру востаннє запускали: статистика системи чи запуск з меню — що пізніше
    u64 playedAt(const sys::Game& g) const { return std::max(g.lastPlayed, launchTime(gameKey(g.id))); }
    void cycleSort();                                     // Y: за назвою → останній запуск → час у грі → …
    void pickHomebrew();                                  // список .nro: додати в «Усі ігри» чи прибрати
    std::vector<CardRef> everyCard() const;               // кожна гра й кожна .nro — по разу (для колекцій)
    // Порожні колекції не показуються (крім відкритої зараз — щоб її можна було наповнити)
    bool tabShown(int t) const { return t == libTab || collOf(t) < 0 || countFor(t) > 0; }
    // Порядок вкладок на екрані — окремо від їхніх номерів (TabAll, TabHb, колекції): номери лишаються, міняється лише місце.
    std::vector<int> tabOrder{ TabAll, TabHb };
    int tabPos(int t) const { return int(std::find(tabOrder.begin(), tabOrder.end(), t) - tabOrder.begin()); }
    int nextTab(int dir) const { for (int p = tabPos(libTab) + dir; p >= 0 && p < int(tabOrder.size()); p += dir) if (tabShown(tabOrder[p])) return tabOrder[p]; return -1; }
    void rebuildTabOrder();                               // із cfg.tabOrder; нові колекції — у кінець
    void startTabMove();                                  // − → «Перемістити вкладку»: L / R — рухати, A — готово, B — як було
    void moveTab(int dir);
    void endTabMove(bool keep);
    std::vector<int> moveFrom;                            // порядок до переміщення; порожньо — нічого не рухають
    std::vector<Spring> tabXs;                            // місця вкладок у капсулі (за номером): сусіди розступаються на пружині
    float tabMoveA = 0, tabMoveAt = -10; int tabMoveDir = 1; Spring tabNudge;
    std::string tabKey(int tab) const;                    // вкладка <-> рядок у config.ini (cfg.mainTab)
    int tabFromKey(const std::string& key) const;
    void applyLibraryLayout();                            // розкладка сітки з налаштувань (прокрутка, рядки, розмір)
    int lookOf(int tab) const;                            // свій вигляд вкладки (код з cfg.looks) чи -1
    void useLayout(int tab);                              // геометрія сітки під вкладку: свій вигляд чи з налаштувань
    void setLook(int tab, int code);                      // -1 — як у налаштуваннях
    int sharedLook() const;                               // спільний вигляд: налаштування → «Бібліотека»
    void setSharedLook(int code);
    void changeLook(int tab, int code);                   // свій вигляд вкладки, якщо він є, інакше спільний
    void tabLookMenu();                                   // − → «Вигляд вкладки»: панель знизу
    int lookCode(int tab) const;                          // чинний код вигляду вкладки (свій чи з налаштувань)
    void lookSheetPress(u64 k);
    void drawLookSheet(float a);
    enum : int { LookOwn, LookLayout, LookScroll, LookSize, LookBg };   // рядки панелі
    int lookRow = LookLayout; float lookKnob = 0;
    void manageCollections();
    void nameCollection(int index, std::string key = {});
    void chooseCollection(std::string key);
    void editMembers();
    void toggleMember(int index, const std::string& key);
    float tabOffset = 0;
    int libTab = TabAll, hi = 0; std::vector<float> libScrollTab{0,0};
    int libGrowFor = -1; float libMarq = 0, libGrowA = 1; // біжучий рядок назви вибраної плитки; зріст вибраної (один рядок)
    Spring libTabSp;                                      // підкладка вибраної вкладки їде між вкладками
    int libPrevTab = 0; float libSwitch = 1, libSwitchDir = 1;   // анімація перемикання сіток між вкладками
    std::vector<sys::Nro> nros; std::vector<Image> nroIcon; std::vector<u8> nroTried; std::vector<u32> nroSeen; std::vector<LibName> nroName; bool nrosLoaded = false;
    // Обкладинки: розпаковка — у covers.cpp, тут — замовити потрібні, прийняти готові, звільнити давно не потрібні
    u32 frameNo = 0;
    static u64 nroKey(const std::string& path) { return 0xE000000000000000ULL | (std::hash<std::string>{}(path) & 0x0FFFFFFFFFFFFFFFULL); }
    void wantCover(Tile& t);
    void wantNroCover(int i);
    void pumpCovers();
    void writeLockBg();                                   // кадр вибраного фону — туди ж
    bool resuming = false;                               // ідемо в гру (запуск чи повернення): чекаємо, поки оверлей накриє екран
    void resumeGame();
    void writeLockCard();                                 // обкладинка й назва гри — для екрана блокування в onyxoverlay
    u64 bgCoverFor = 0, bgCoverGame = 0; bool bgCoverAsked = false; float bgCoverAt = 0;   // фон «Обкладинка гри»
    // Частини кадру, мс: логіка (ввід, списки, стан), очікування вільного буфера (beginFrame), малювання (draw), вивід (endFrame)
    struct FrameParts { float logic = 0, wait = 0, draw = 0, present = 0; };
    void countFrame(float ms, FrameParts parts);
    float lastPresentMs = 0;
    int slowFrames = 0, allFrames = 0; float worstFrame = 0, framesAt = 0;
    FrameParts sumParts, worstParts;                      // за 5 с: сума (для середнього) і частини найповільнішого кадру
    void setLibTab(int t) {
        if (t == libTab || t < 0 || t >= tabCount()) return;
        libBarTime = 1.15f;
        libScrollTab[libTab] = libScroll; libPrevTab = libTab; libSwitchDir = tabPos(t) > tabPos(libTab) ? 1.f : -1.f; libSwitch = 0; tabsShowAt = time;
        libTab = t; useLayout(t); syncSelection(); libScroll = libScrollTab[t];   // звук і вібрація — від зміни фокуса
    }
    // Порядок ігор за вибраним сортуванням (Y). libOrd: позиція в бібліотеці -> індекс у view.
    std::vector<int> libOrd;
    // вибрана плитка бібліотеки — гра (nullptr, якщо вибрано homebrew чи вкладка порожня): з неї колір акценту й фон «Обкладинка гри»
    const Tile* selectedGame() const {
        const int n = libraryCount();
        if (n <= 0) return nullptr;
        const CardRef c = cardAt(libTab, std::clamp(cursorAt(libTab), 0, n - 1));
        return c.hb ? nullptr : &tiles[view[lv(c.index)]];
    }
    int lv(int k) const { return k >= 0 && k < int(libOrd.size()) ? libOrd[k] : k; }
    // Бібліотека — і є головний екран: зона ZLib, головна вкладка. snap — без анімації переходу (старт меню).
    void goMainTab(bool snap) {
        zone = ZLib; setInItems = false; setSlide = -1;
        if (libTab != mainTab) setLibTab(mainTab);
        if (snap) { libSwitch = 1; libTabSp = { float(tabPos(libTab)), 0.f }; }
    }
    void drawLibrary(float dt);
    void drawLibGrid(int tab, float dx, float alpha, bool live, float dt);
    void drawPageStrip(float a);
    void drawLibRow(int tab, float dx, float a0, bool live, float dt);   // один рядок — як колишній головний ряд
    struct CardInfo { std::string file, version, author, stat; };   // stat — розмір .nro чи час у грі; порожнє не показуємо
    CardInfo cardInfo(CardRef c) const;
    void drawCellText(CardRef c, const Rect& cell, float a, bool focused);   // назва й подробиці у виглядах «Список» і «Деталі»
    void drawCard(int tab, int pos, float tx, float ty, float w, float a, bool ring, int focusKey, float lift, float dt);
    std::string cardPressKey(int tab, int pos) const;
    LibName& cardLibName(int tab, int pos);
    std::vector<Spring> libRowSp; int libRowTab = -1;     // пружини розміру карток в одному рядку (своя на кожну)
    std::string noteKey; std::vector<std::string> noteLines;   // перенесена по словах примітка налаштувань
    void drawLibName(const std::string& name, LibName& ln, float x, float cy, float w, bool focused, float a);
    void openNro(const std::string& path, bool applet = false);   // .nro з бібліотеки — як гра (Onyx Box) або аплетом
    static constexpr int SetNetwork = 2;                  // розділи налаштувань: 0 Оболонка, 1 Бібліотека, 2 Інтернет…
    void openSettingsAt(int section) { openSettings(); si = section; sj = 0; buildSettings(); }
    void buildSettings();
    // Перевірка контролера й екрана, калібрування стіків (padtest.cpp)
    // Три сторінки: кнопки зі стіками, малювання пальцем (paint), калібрування двох стіків (cal.show). exit — скільки вже тримають B
    struct {
        u64 held = 0, seen = 0; float exit = 0; HidAnalogStickState stick[2]{};
        HidTouchScreenState ts{}; HidTouchState from[16]{}, tapFrom{}, tapAt{}; bool tap = false;   // from — де торкнувся кожен палець; tap — один щойно відпустили
        bool paint = false; std::bitset<32 * 18> cells;
        struct Trail { u32 finger; std::vector<float> xy; }; std::vector<Trail> trails; int points = 0;
    } test;
    struct { bool show = false, reset = false; CalStick stick[2]; } cal;   // стіки — за місцем на екрані: лівий, правий
    bool calBusy() const { for (const auto& c : cal.stick) if (c.on || c.wait) return true; return false; }
    bool testOpen() const { return zone == ZTest || (zone == ZModal && beforeModal == ZTest); }
    void openTest();
    void openPaint();
    void testTouch();
    bool tapped(const Rect& r) const;
    bool pressing(const Rect& r) const;
    void closeTest();
    void testInput(float dt, u64 held);
    void drawTest();
    void resetStick();
    void calibrate();                                     // обидва стіки контролера, на якому натиснули A
    void startCal(const std::vector<CalStick>& sticks, bool reset);
    void calStep(CalStick& c, float dt);
    void stopCal();
    void deviceSettings();
    void settingsTick();
    void removeProfile(AccountUid uid, std::string name);
    void stopAudioScan();
    bool audioReady = false, audioScanning = false;
    struct SizeEntry { u64 id, internal, sd; };
    std::vector<SizeEntry> sizes, sizeResult;
    std::thread sizeThread;
    std::atomic<bool> sizesDone{false}, stopSizes{false};
    bool sizesValid = false;
    void invalidateSizes() { sizesValid = false; sizes.clear(); if (sizeThread.joinable()) stopSizes = true; }
    u64 audioDeadline = 0;
    void audioItems(SetSection& section);
    void storageItems(SetSection& section);
    void clockItems(SetSection& section);
    void batteryItems(SetSection& section);
    float batteryAt = 0;                                      // коли востаннє читали мікросхему акумулятора
    void tvItems(SetSection& section);
    void historyItems(SetSection& section);
    void settingsChange(int dir);

    // --- вибір фону (bg_picker.cpp): живе прев'ю на весь екран, стрічка мініатюр, знімки з Альбому ---
    struct Thumb { Image img; bool asked = false; };
    bool bgOpen = false, bgBack = false, bgAlbum = false, bgInfo = false, bgBuiltins = false;
    // Стрічку можна тягнути пальцем: вибір при цьому не міняється, доки не торкнулись картки чи не натиснули кнопку
    bool bgFree = false; float bgFreeTo = 0, bgDragFrom = 0; int bgTick = 0;
    bool bgSwipeStart(float y);
    void bgSwipeMove(float dx);
    void bgSwipeEnd(float velocity);
    int bgSel = 0, bgWas = 0, bgGen = 0, albumSel = 0, albumFullFor = -1;
    float bgA = 0, bgInfoA = 0, bgScroll = 0, albumScroll = 0, bgDip = 0, bgPageA = 1, bgApplyAt = -1, albumFullAt = -1;
    std::vector<Thumb> bgThumbs, albumThumbs;               // bgThumbs[0] — картка «З Альбому», далі — bgs
    std::vector<CapsAlbumEntry> albumShots;
    Image albumFull;
    // Фон: спільний (cfg.background) або свій у вкладки (cfg.tabBgs). bgIndex — той, що на екрані зараз
    int bgDefault() const;
    const std::string* ownBg(int tab) const;              // id свого фону вкладки чи nullptr — «як усюди»
    int tabBg(int tab) const;
    void setTabBg(int tab, const std::string& id);        // порожній id — як усюди
    // Файл налаштувань (preset.hpp): експорт — у фоні, бо свої фони бувають на десятки мегабайтів
    std::thread exportWorker;
    std::atomic<int> exportState{ 0 };                    // 0 — нічого, 1 — пишеться, 2 — записано, −1 — не вдалося
    unsigned exportStamp = 0;
    void exportSettings();
    void finishExport(bool wait);
    uint64_t presetSeen[2] = {};                          // розмір і час файлу, який уже розглянули: без змін — не читаємо
    bool pickPreset();                                    // на картці з'явився новий файл налаштувань — застосувати
    void refreshBgs();                                    // перечитати теку своїх фонів
    void bgSync();                                        // перед кадром: показати фон відкритої вкладки
    void drawBgFade(float dt);                            // попередній фон тане поверх нового
    void lookThumbPoll();                                 // перед кадром: мініатюра для рядка «Фон» у вигляді вкладки
    void stopBgLoader();
    std::string bgNext;                                   // id фону, що готується
    bool bgForce = false;                                 // поставити фон заново, навіть якщо він той самий (графіку підняли знову)
    Image bgOld; float bgOldA = 0;
    Image lookThumb; std::string lookThumbFor; int lookThumbGen = 0;
    int bgPickTab = -1;                                   // для кого вибір: -1 — для всіх, інакше вкладка
    void openBgPicker(int tab = -1);
    void closeBgPicker(bool keep);
    void bgPickerPress(u64 k);
    void bgFocus(int i);                                    // фокус на картці i сторінки фонів: прев'ю
    void bgPrepare();                                       // перед кадром: мініатюри вбудованих фонів
    void bgPoll();                                          // готові мініатюри з потоку, відкладене прев'ю
    bool drawBgScreen(float dt);                            // кадр вибору фону; false — не зараз
    void drawBgPicker(float dt);
    void leaveBgPicker(bool keep);
    void openAlbumPage();
    void closeAlbumPage();
    void importShot(int i);
    void deleteBg(int i);
    void rescanBgs(const std::string& previewId, const std::string& savedId);
    void freeBgThumbs();
    void reloadUsers();
    void confirmHomeSwitch(bool toOriginal);
    void openUpdate();                                    // вікно оновлення: що нового, «Пізніше» / «Оновити»
    // Сторінка оновлення в налаштуваннях: займає місце пунктів відкритого розділу
    bool updatePage = false; int updateRow = 0;           // updateRow — пункт, з якого її відкрили
    update::News updateNews;
    int firstItem() const { return updatePage && sets[si].items.size() > 1 ? 1 : 0; }   // стан угорі сторінки не вибирається
    void openUpdatePage();
    void closeUpdatePage();
    void buildUpdatePage(SetSection& s);
    std::string updateValue() const;
    void updateTick();
    void drawUpdateStatus(const SetItem& it, float x, float cy);
    void installUpdate();
    void drawSettings(float dt);

    // --- ввід ---
    void input(float dt);
    void press(u64 k);
    void handleTap(float x, float y);

    // --- малювання ---
    void draw(float dt);
    void drawTop(float dt);
    void drawNotice(float dt);
    void drawDock(float dt);                              // пігулка значків по центру внизу
    void backing(float x, float y, float w, float h, float r, int alpha = 110);   // підкладка капсул (лівий «острів» — темніший)
    float tabsA = 0, tabsShowAt = -10;                    // вкладки видно, поки ними користуються (L/R, стік на них), далі ховаються
    // Скляна лопасть Homebrew (glass.cpp): t — 0 «Усі ігри», 1 Homebrew
    struct { Image games, brew, frost; float t = 0, shot = 0; int behind = -1; bool again = false; } glass;
    void glassPrepare(float dt);                          // перед кадром
    bool drawGlass(float dt, float alpha);
    void glassDrop();
    Image glassLayer(int tab);
    Image glassFrost();
    bool snapping = false;                                // малюємо знімок шару
    float drawPlaying(float x, float cy, float labelA);   // «Грає» біля аватара: обкладинка запущеної гри; дотик — назад у гру
    float playingWidth();
    void pillRing(float cx, float cy, float w, float h, float a = 1.f);   // рамка фокуса довкола пігулки «острова»
    void drawUpdate(float x, float cy, float a);          // «Є оновлення» в «острові»
    float updateWidth();
    // «Острів» — пігулка біля аватара (там, де «Грає»): на 3 с розгортається під повідомлення меню, поки йде завантаження
    // оновлення — під відсотки з кільцем. Вкладки праворуч на цей час стискаються.
    std::string islandMsg, islandShown;                   // islandShown — що видно, поки капсула згортається
    float islandT = 0, islandA = 0, islandW = 0;
    void island(const std::string& m, float secs = 3.f) { islandMsg = m; islandT = secs; }
    void drawHints();
    void drawModal(float dt);
    void drawNews(float x, float top, float w, float h, float full, float a, float dt);
    void keyGlyph(const std::string& k, float& x, float y, bool measureOnly, float& width);
    void icon(int i, float cx, float cy, float size, Color c);
};

} // namespace ui
