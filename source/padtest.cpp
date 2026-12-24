// Перевірка кнопок і стіків, перевірка сенсорного екрана, калібрування стіків: одна зона ZTest на весь екран, три окремі сторінки.
#include "app.hpp"
#include "stick_ring.hpp"
#include <bit>
#include <cmath>

namespace ui {
namespace {
constexpr int CELL = 40, COLS = 1280 / CELL, ROWS = 720 / CELL;
constexpr float HOLD = 1.f;                                   // стільки тримати B (або палець на підказці), щоб вийти, і стік на краю під час калібрування
constexpr Rect EXIT{ 1280 - 420, 720 - 70, 420, 70 };         // підказка з B; на сторінці малювання її не торкаються — там зафарбовують усе
constexpr int MAX_POINTS = 2048;                              // точок сліду разом; далі зникає найстаріше, а клітинки лишаються

struct Key { u64 mask; const char* label; float x, y, w; };   // x, y — центр; висота 44
constexpr Key KEYS[] = {
    { HidNpadButton_ZL, "ZL", 130, 130, 92 }, { HidNpadButton_L, "L", 240, 130, 92 }, { HidNpadButton_Minus, "−", 350, 130, 44 },
    { HidNpadButton_Plus, "+", 930, 130, 44 }, { HidNpadButton_R, "R", 1040, 130, 92 }, { HidNpadButton_ZR, "ZR", 1150, 130, 92 },
    { HidNpadButton_Up, "↑", 210, 470, 44 }, { HidNpadButton_Left, "←", 156, 524, 44 }, { HidNpadButton_Right, "→", 264, 524, 44 }, { HidNpadButton_Down, "↓", 210, 578, 44 },
    { HidNpadButton_X, "X", 1070, 232, 44 }, { HidNpadButton_Y, "Y", 1016, 286, 44 }, { HidNpadButton_A, "A", 1124, 286, 44 }, { HidNpadButton_B, "B", 1070, 340, 44 },
    { HidNpadButton_LeftSL, "SL", 370, 496, 70 }, { HidNpadButton_LeftSR, "SR", 370, 552, 70 },
    { HidNpadButton_RightSL, "SL", 910, 496, 70 }, { HidNpadButton_RightSR, "SR", 910, 552, 70 },
};
constexpr float STICK_X[2] = { 210, 1070 }, STICK_Y[2] = { 286, 524 }, STICK_R = 76;
constexpr float CAL_X[2] = { 370, 910 }, CAL_Y = 280, CAL_R = 110;   // сторінка калібрування: лише два стіки

// SL і SR натискаються лише на знятому з консолі Joy-Con
bool detached(u64 key) {
    const u32 style = HidNpadStyleTag_NpadJoyDual | (key & (HidNpadButton_LeftSL | HidNpadButton_LeftSR) ? HidNpadStyleTag_NpadJoyLeft : HidNpadStyleTag_NpadJoyRight);
    for (int n = 0; n < 8; n++) if (hidGetNpadStyleSet(HidNpadIdType(n)) & style) return true;
    return false;
}

// hid:sys 821–826 (libnx їх не має): UniquePadId, AnalogStickPosition (0 — правий, 1 — лівий; на чужий стік — 2202-0161)
struct StickArg { HidsysUniquePadId pad; u64 side; };
enum : u32 { CalStart = 821, CalCancel = 823, CalReset = 824, CalState = 825, CalStage = 826 };
Result stickCmd(u32 cmd, const StickArg& in) { return serviceDispatchIn(hidsysGetServiceSession(), cmd, in); }

// Стадії калібрування з системи. Перші чотири в неї звуться ReleaseFrom…: край вона зараховує, коли стік відпустили,
// тому «досить, відпускайте» показуємо самі (calReady), а пройденим крок вважаємо лише за стадією системи
enum : u32 { StageRight, StageBottom, StageLeft, StageTop, StageRotate, StageUpdate, StageDone, StageClear, StageCleared };
constexpr const char* TILT = "Відхиліть стік до упору в бік стрілки й тримайте";
const char* const STEP[] = {
    TILT, TILT, TILT, TILT, "Зробіть декілька повних кіл по самому краю й відпустіть стік", "Зберігаю калібрування…", "Калібрування збережено",
    "Зберігаю калібрування…", "Повернуто заводське калібрування",
};
// Одного кола системі замало (перевірено на консолі): крок зараховує після кількох кіл поспіль, без відпускання
constexpr int LAPS = 3;
bool calReady(const CalStick& c) { return c.on && (c.stage < StageRotate ? c.held >= HOLD : c.stage == StageRotate && c.laps >= LAPS); }
}

void App::openTest() {
    stopCal();
    test = {}; cal = {}; modalA = 0; hits.clear(); hintHits.clear(); zone = ZTest;
    hidGetTouchScreenStates(&test.ts, 1);                     // палець, який уже на екрані, — не новий дотик
}

void App::openPaint() {
    openTest();
    test.paint = true;
}

void App::closeTest() {
    stopCal();
    cal = {};
    snd::play(snd::Back);
    zone = ZSet;
    waitRelease = touching = dragMoved = true;                // кнопка й палець, якими вийшли, у налаштуваннях нічого не натискають
    drag = DNone;
    buildSettings();
}

void App::stopCal() {
    for (auto& c : cal.stick) {
        if (c.on && !cal.reset) sys::log("stick calibration: side %d cancel 0x%X", int(c.side), stickCmd(CalCancel, { c.pad, c.side }));
        c.on = c.wait = false;
    }
}

// Стіки контролера: у пари Joy-Con — по одному на кожному, у геймпада й Switch Lite обидва на одному
static std::vector<CalStick> sticksOf(HidNpadIdType npad) {
    std::vector<CalStick> out;
    HidsysUniquePadId ids[2]{}; s32 count = 0;
    if (R_FAILED(hidsysGetUniquePadsFromNpad(npad, ids, 2, &count))) return out;
    for (int i = 0; i < std::min(count, 2); i++) {
        HidsysUniquePadType type{};
        if (R_FAILED(hidsysGetUniquePadType(ids[i], &type))) continue;
        std::string who = type == HidsysUniquePadType_FullKeyController ? T("Геймпад") : type == HidsysUniquePadType_Embedded ? "Nintendo Switch" : "Joy-Con";
        if (npad != HidNpadIdType_Handheld) who += " " + std::to_string(int(npad) + 1);
        for (u64 side : { 1, 0 }) {
            if (type == HidsysUniquePadType_LeftController && side == 0) continue;
            if (type == HidsysUniquePadType_RightController && side == 1) continue;
            CalStick c; c.npad = npad; c.pad = ids[i]; c.side = side; c.name = who + " · " + (side ? T("лівий стік") : T("правий стік"));
            out.push_back(std::move(c));
        }
    }
    return out;
}

void App::resetStick() {
    Modal m{ T("Скинути калібрування стіка"), "", {} };
    for (int n = -1; n < 8; n++)
        for (const auto& c : sticksOf(n < 0 ? HidNpadIdType_Handheld : HidNpadIdType(n)))
            m.opts.push_back({ c.name, "", true, [this, c] { closeModal(); startCal({ c }, true); } });
    if (m.opts.empty()) { notify(T("Під'єднайте контролер")); return; }
    openModal(std::move(m));
}

void App::calibrate() {
    std::vector<CalStick> all, pick;
    for (int n = 0; n <= 8; n++) {                            // портативний — останнім: у доці на ньому можуть лишатися Joy-Con на рейках
        const HidNpadIdType id = n == 8 ? HidNpadIdType_Handheld : HidNpadIdType(n);
        const auto sticks = sticksOf(id);
        PadState p; padInitialize(&p, id); padUpdate(&p);     // контролер, на якому натиснули A, — першим
        all.insert(padGetButtons(&p) & HidNpadButton_A ? all.begin() : all.end(), sticks.begin(), sticks.end());
    }
    for (const auto& s : all)                                 // по одному на бік: у Joy-Con окремих гравців стіки на різних контролерах
        if (std::none_of(pick.begin(), pick.end(), [&](const auto& c) { return c.side == s.side; })) pick.push_back(s);
    if (pick.empty()) notify(T("Під'єднайте контролер")); else startCal(pick, false);
}

// Самі команди системі дає calStep: стіки одного контролера калібруються по черзі, різних — разом
void App::startCal(const std::vector<CalStick>& sticks, bool reset) {
    openTest();
    cal.show = true; cal.reset = reset;
    for (const auto& s : sticks) {
        CalStick& c = cal.stick[s.side ? 0 : 1];
        c = s; c.show = c.wait = true; c.stage = reset ? StageClear : StageRight;
    }
}

void App::calStep(CalStick& c, float dt) {
    if (c.failed) return;
    if (!c.on && !c.wait) {                                   // готово: положення вже за новим калібруванням, саме з цього контролера
        PadState p; padInitialize(&p, c.npad); padUpdate(&p);
        c.pos = padGetStickPos(&p, c.side ? 0 : 1);
        return;
    }
    const StickArg in{ c.pad, c.side };
    const auto fail = [&](Result rc) {                        // другий стік калібрується далі
        snd::play(snd::Error); notify(sys::operationError("Не вдалося калібрувати стік", rc));
        c.on = c.wait = false; c.failed = true;
    };
    const HidAnalogStickState was = c.pos;
    if (R_FAILED(serviceDispatchInOut(hidsysGetServiceSession(), CalState, in, c.pos))) c.pos = {};
    if (c.wait) {
        const CalStick& other = cal.stick[&c == &cal.stick[0]];
        if (other.on && (c.refused || other.pad.id == c.pad.id)) return;
        const Result rc = stickCmd(cal.reset ? CalReset : CalStart, in);
        sys::log("stick calibration: %s side %d: 0x%X", cal.reset ? "reset" : "start", int(c.side), rc);
        if (R_FAILED(rc)) { if (other.on) c.refused = true; else fail(rc); return; }   // разом не можна — після сусіднього
        c.wait = false; c.on = true; c.at = time;
        return;
    }
    constexpr float k = 1.f / JOYSTICK_MAX;
    const float x = c.pos.x * k, y = c.pos.y * k;
    const bool ready = calReady(c);
    c.peak = std::max(c.peak, std::hypot(x, y));
    if (c.stage == StageRotate && !ready) {                   // коло — усі ділянки краю й щонайменше HOLD: надто швидкі кола система може не встигнути порахувати
        c.ring = ring::sweep(c.ring, was.x * k, was.y * k, x, y);
        if (std::hypot(x, y) >= ring::REACH) c.held += dt;
        if (c.ring == ring::FULL && c.held >= HOLD) { c.laps++; c.ring = 0; c.held = 0; }
    } else if (c.stage < StageRotate && !ready) c.held = ring::hold(c.held, x, y, c.stage, dt);
    if (!ready && calReady(c)) {
        sys::log("stick calibration: side %d stage %u ready", int(c.side), c.stage);
        c.again = false; c.away = 0;
        snd::play(snd::Focus);
    } else if (ready || (c.stage == StageRotate && (c.ring || c.laps))) {   // стік відпустили, а система кроку не зарахувала — повторити
        c.away = std::hypot(x, y) < ring::REACH ? c.away + dt : 0;
        if (c.away > HOLD) {
            sys::log("stick calibration: side %d stage %u not accepted, laps %d", int(c.side), c.stage, c.laps);
            c.held = c.away = 0; c.ring = 0; c.laps = 0; c.again = true;
        }
    }
    u64 out = 0;
    Result rc = serviceDispatchInOut(hidsysGetServiceSession(), CalStage, in, out);
    const u32 stage = u32(out);
    // «Готово» від минулого разу ще може стояти одразу після старту — чекаємо, поки почнеться саме це калібрування
    const bool fresh = cal.reset ? stage == StageClear : stage < StageDone;
    if (fresh) c.begun = true;
    // Скидання може закінчитись між двома кадрами, тож «Повернуто» без початку теж приймаємо, але не з перших кадрів
    const bool done = cal.reset ? (c.begun && stage == StageDone) || (stage == StageCleared && (c.begun || time - c.at > .5f)) : c.begun && stage == StageDone;
    if (R_SUCCEEDED(rc) && stage > StageCleared) rc = MAKERESULT(Module_Libnx, LibnxError_BadInput);
    if (R_SUCCEEDED(rc) && !c.begun && !done && time - c.at > 3) rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
    if (R_FAILED(rc)) {
        sys::log("stick calibration: side %d stage %u, 0x%X", int(c.side), stage, rc);
        stickCmd(CalCancel, in);
        fail(rc);
        return;
    }
    if (done) { c.on = false; c.stage = cal.reset ? StageCleared : StageDone; }
    else if (fresh) { if (stage == c.stage) return; c.stage = stage; }
    else return;
    sys::log("stick calibration: side %d stage %u, stick %.2f %.2f, before it: peak %.2f, held %.2f, laps %d, ring %d", int(c.side), c.stage, x, y, c.peak, c.held, c.laps, std::popcount(c.ring));
    c.held = c.away = c.peak = 0; c.ring = 0; c.laps = 0; c.again = false;
    if (done) snd::play(snd::Decide);                         // решту кроків уже озвучило «відпускайте»
}

static bool within(const Rect& r, const HidTouchState& p) { return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h; }

// Кнопку на екрані натиснуто, коли той самий палець і торкнувся, і відпустив її: рух через неї чи долоня поруч нічого не змінюють
bool App::tapped(const Rect& r) const { return test.tap && within(r, test.tapFrom) && within(r, test.tapAt); }
bool App::pressing(const Rect& r) const {
    for (int i = 0; i < test.ts.count; i++) if (within(r, test.from[i]) && within(r, test.ts.touches[i])) return true;
    return false;
}

void App::testTouch() {
    const HidTouchScreenState old = test.ts;
    test.ts = {}; hidGetTouchScreenStates(&test.ts, 1);
    test.ts.count = std::clamp(test.ts.count, 0, 16);
    if (test.ts.count) lastInputAt = time;
    HidTouchState was[16]; std::copy_n(test.from, 16, was);
    const auto find = [](const HidTouchScreenState& s, u32 id) { int i = 0; while (i < s.count && s.touches[i].finger_id != id) i++; return i; };
    for (int i = 0; i < test.ts.count; i++) { const int j = find(old, test.ts.touches[i].finger_id); test.from[i] = j < old.count ? was[j] : test.ts.touches[i]; }
    test.tap = false;
    for (int j = 0; j < old.count; j++)
        if (find(test.ts, old.touches[j].finger_id) == test.ts.count) { test.tap = true; test.tapFrom = was[j]; test.tapAt = old.touches[j]; }
    if (!test.paint) return;
    for (int i = 0; i < test.ts.count; i++) {
        const auto& p = test.ts.touches[i];
        float x0 = p.x, y0 = p.y;                             // швидкий рух: клітинки між двома кадрами теж торкнуті
        bool fresh = true;
        for (int j = 0; j < old.count; j++) if (old.touches[j].finger_id == p.finger_id) { x0 = old.touches[j].x; y0 = old.touches[j].y; fresh = false; }
        auto t = std::find_if(test.trails.rbegin(), test.trails.rend(), [&](const auto& a) { return a.finger == p.finger_id; });
        if (fresh || t == test.trails.rend()) { test.trails.push_back({ p.finger_id, {} }); t = test.trails.rbegin(); }
        if (t->xy.empty() || std::hypot(p.x - t->xy.end()[-2], p.y - t->xy.end()[-1]) >= 3) { t->xy.push_back(p.x); t->xy.push_back(p.y); test.points++; }
        const float dx = p.x - x0, dy = p.y - y0;
        const int steps = 1 + int(std::hypot(dx, dy) / (CELL / 2));
        for (int k = 0; k <= steps; k++) {
            const int cx = std::clamp(int(x0 + dx * k / steps) / CELL, 0, COLS - 1), cy = std::clamp(int(y0 + dy * k / steps) / CELL, 0, ROWS - 1);
            test.cells.set(cy * COLS + cx);
        }
    }
    while (test.points > MAX_POINTS) {
        auto& xy = test.trails.front().xy;
        const int n = std::min(int(xy.size()) / 2, 64);
        xy.erase(xy.begin(), xy.begin() + n * 2); test.points -= n;
        if (xy.empty()) test.trails.erase(test.trails.begin());
    }
}

void App::testInput(float dt, u64 held) {
    testTouch();
    if (test.paint) { if (padGetButtonsDown(&pad) & HidNpadButton_B) closeTest(); return; }
    test.held = held; test.seen |= held;
    for (int s = 0; s < 2; s++) test.stick[s] = padGetStickPos(&pad, s);
    if (cal.show) {
        if (padGetButtonsDown(&pad) & HidNpadButton_B || tapped(EXIT)) { closeTest(); return; }
        for (auto& c : cal.stick) if (c.show) calStep(c, dt);
        return;
    }
    test.exit = (held & HidNpadButton_B) || pressing(EXIT) ? test.exit + dt : 0;
    if (test.exit >= HOLD) closeTest();
}

void App::drawTest() {
    using namespace style;
    fillRect(0, 0, 1280, 720, rgb(C_BG));
    // стік: коло, точка положення, відхилення у відсотках (у спокої має бути близько 0; pctY — рядок під стіком, 0 — без відсотків)
    auto stick = [&](float x, float y, float r, HidAnalogStickState st, bool press, bool seen, float pctY) {
        const float k = 1.f / JOYSTICK_MAX, fx = st.x * k, fy = st.y * k;
        fillCircle(x, y, r, rgb(press ? C_ROW_HI : C_ROW));
        strokeCircle(x, y, r, 2, seen ? rgb(C_BAT_CHARGE) : INK3);
        line(x - r, y, x + r, y, 1, rgb(C_TRACK)); line(x, y - r, x, y + r, 1, rgb(C_TRACK));
        fillCircle(x + fx * r, y - fy * r, r * .16f, press ? accent() : INK);
        if (!pctY) return;
        char b[48]; snprintf(b, sizeof b, "%d%%   %d%%", int(std::lround(fx * 100)), int(std::lround(fy * 100)));
        textMid(b, 15, Regular, x, pctY, INK2, Center);
    };
    // Калібрування навколо стіка, як у налаштуваннях Switch: чотири крайні точки по черзі, потім коло. Зелене — пройдено, акцент — зараз;
    // дуга навколо точки росте, поки стік тримають на краю
    auto marks = [&](float cx, float cy, const CalStick& c) {
        constexpr float R = CAL_R, PR = R + 34, M = 16;
        constexpr struct { float x, y; const char* arrow; } P[] = { { 1, 0, "→" }, { 0, 1, "↓" }, { -1, 0, "←" }, { 0, -1, "↑" } };   // порядок стадій системи
        if (c.stage >= StageRotate)
            for (int i = 0; i < ring::BINS; i++) {
                float xy[6];
                for (int j = 0; j < 3; j++) {
                    const float a = (i + .12f + .38f * j) * 2 * float(M_PI) / ring::BINS;
                    xy[j * 2] = cx + std::cos(a) * (R + 8); xy[j * 2 + 1] = cy - std::sin(a) * (R + 8);
                }
                // з кожним колом ділянка зеленіша; повністю зелена — досить
                const float part = c.stage > StageRotate ? 1.f : std::min(1.f, float(c.laps + int(c.ring >> i & 1)) / LAPS);
                polyline(xy, 3, 6, rgb(C_TRACK));
                if (part > 0) polyline(xy, 3, 6, withA(rgb(C_BAT_CHARGE), part));
            }
        const float beat = .5f + .5f * std::sin(time * 6);
        for (u32 i = 0; i < 4; i++) {
            const float px = cx + P[i].x * PR, py = cy + P[i].y * PR;
            const bool done = c.stage > i || (c.stage == i && calReady(c)), now = c.on && c.stage == i && !done;
            if (now && !c.held) fillCircle(px, py, M + 1 + 6 * beat, withA(accent(), .35f));
            fillCircle(px, py, M, now ? accent() : rgb(done ? C_BAT_CHARGE : C_ROW_HI));
            textCentered(P[i].arrow, 17, Semi, px, py, now ? knobOn() : done ? rgb(C_INK_DARK) : INK);
            if (now && c.held) {
                float xy[50];
                for (int j = 0; j < 25; j++) {
                    const float a = std::min(1.f, c.held / HOLD) * j / 24 * 2 * float(M_PI);
                    xy[j * 2] = px + std::sin(a) * (M + 5); xy[j * 2 + 1] = py - std::cos(a) * (M + 5);
                }
                polyline(xy, 25, 4, rgb(C_BAT_CHARGE));
            }
        }
    };
    // підказка внизу; k — скільки вже тримають (0–1)
    const float hy = EXIT.y + 38;
    auto hint = [&](const char* s, float k) {
        const float w = textWidth(s, 15, Medium) + 36, x = 1280 - EDGE - w;
        float gx = x, gw;
        keyGlyph("B", gx, hy - 13, false, gw);
        textMid(s, 15, Medium, x + 36, hy, INK);
        if (k > 0) fillRect(x, hy + 18, w * std::min(1.f, k), 3, accent());
    };
    if (test.paint) {
        // торкнуті клітинки екрана — смугами по рядку, далі слід кожного пальця, текст поверх
        const Color paint = withA(accent(), .28f);
        for (int y = 0; y < ROWS; y++)
            for (int x = 0; x < COLS;) {
                int e = x;
                while (e < COLS && test.cells[y * COLS + e]) e++;
                if (e > x) fillRect(x * CELL, y * CELL, (e - x) * CELL, CELL, paint);
                x = e + 1;
            }
        for (const auto& t : test.trails) polyline(t.xy.data(), int(t.xy.size() / 2), 6, accent());
        textMid(T("Перевірка екрана"), 24, Semi, 640, 60, INK, Center);
        float y = 320;
        for (const auto& l : wrapText(T("Проведіть пальцем по всьому екрану: незафарбоване місце не відчуває дотику."), 20, Regular, 700)) { textMid(l, 20, Regular, 640, y, INK2, Center); y += 30; }
        const int n = int(test.cells.count());
        char b[96]; snprintf(b, sizeof b, T("Перевірено: %d%%"), n * 100 / (COLS * ROWS));
        textMid(n == COLS * ROWS ? T("Працює весь екран") : b, 20, Semi, 640, y + 16, n == COLS * ROWS ? rgb(C_BAT_CHARGE) : INK, Center);
        for (int i = 0; i < test.ts.count; i++) strokeCircle(test.ts.touches[i].x, test.ts.touches[i].y, 44, 3, INK);
        hint(T("Назад"), 0);
        return;
    }
    if (cal.show) {                                           // лише два стіки: кожен зі своєю підказкою, а наприкінці — з результатом
        textMid(T(cal.reset ? "Скинути калібрування стіка" : "Калібрування стіків"), 24, Semi, 640, 60, INK, Center);
        bool saved = false;
        for (int s = 0; s < 2; s++) {
            const CalStick& c = cal.stick[s];
            if (!c.show && cal.reset) continue;
            const float x = CAL_X[s];
            const bool done = c.show && !c.on && !c.wait && !c.failed, ready = calReady(c);
            saved |= done;
            stick(x, CAL_Y, CAL_R, c.pos, false, done, done ? CAL_Y + CAL_R + 72 : 0);
            if (!c.show) { textMid(T("Під'єднайте контролер"), 18, Medium, x, 510, INK3, Center); continue; }
            if (!cal.reset) marks(x, CAL_Y, c);
            textMid(c.name, 20, Semi, x, 510, INK, Center, 500);
            if (done || c.failed) {
                const char* text = T(done ? STEP[c.stage] : "Не вдалося калібрувати стік");
                const float w = std::min(500, int(textWidth(text, 20, Semi)) + 56);
                fillRound(x - w / 2, 540, w, 52, 26, rgb(done ? C_BAT_CHARGE : C_ROW_HI));
                textMid(text, 20, Semi, x, 566, done ? rgb(C_INK_DARK) : INK, Center, int(w) - 40);
                continue;
            }
            float y = 548;
            auto say = [&](const char* s, Color color) { for (const auto& l : wrapText(s, 19, Medium, 480)) { textMid(l, 19, Medium, x, y, color, Center); y += 28; } };
            if (c.again) say(T("Не зараховано, повторіть"), INK);
            say(T(c.wait ? "Спершу відкалібруйте інший стік" : ready ? "Є! Тепер відпустіть стік" : STEP[c.stage]), ready ? rgb(C_BAT_CHARGE) : INK2);
            if (c.on && c.stage == StageRotate) say((std::to_string(c.laps) + " / " + std::to_string(LAPS)).c_str(), ready ? rgb(C_BAT_CHARGE) : INK);
        }
        hint(calBusy() && !saved ? T("Скасувати") : T("Готово"), 0);   // збережений стік лишається збереженим, навіть коли другого не чіпали
        return;
    }
    textMid(T("Перевірка кнопок і стіків"), 24, Semi, 640, 60, INK, Center);
    for (const Key& b : KEYS) {
        const bool on = test.held & b.mask, seen = test.seen & b.mask;
        const bool rail = b.mask & (HidNpadButton_AnySL | HidNpadButton_AnySR) && !seen && !detached(b.mask);
        fillRound(b.x - b.w / 2, b.y - 22, b.w, 44, 22, on ? accent() : rgb(C_ROW));
        if (seen) strokeRound(b.x - b.w / 2, b.y - 22, b.w, 44, 22, 2, rgb(C_BAT_CHARGE));
        textCentered(b.label, 17, Semi, b.x, b.y, on ? knobOn() : rail ? INK3 : INK);
    }
    for (int s = 0; s < 2; s++) {
        const u64 m = s ? HidNpadButton_StickR : HidNpadButton_StickL;
        stick(STICK_X[s], STICK_Y[s], STICK_R, test.stick[s], test.held & m, test.seen & m, STICK_Y[s] + STICK_R + 22);
    }
    float y = 250;
    auto note = [&](const char* s) { for (const auto& l : wrapText(s, 17, Regular, 400)) { textMid(l, 17, Regular, 640, y, INK2, Center); y += 26; } y += 16; };
    note(T("Перевірена кнопка має зелену рамку. Стік теж натискається."));
    note(T("Кнопку HOME і кнопку знімка тут перевірити не можна."));
    note(T("Кнопки SL і SR працюють, коли Joy-Con від'єднано від консолі."));
    hint(T("Утримуйте, щоб вийти"), test.exit / HOLD);
}

} // namespace ui
