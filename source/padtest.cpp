// Перевірка кнопок, стіків і сенсорного екрана та калібрування стіків: одна зона ZTest на весь екран, дві сторінки.
#include "app.hpp"
#include "stick_ring.hpp"
#include <cmath>

namespace ui {
namespace {
constexpr int CELL = 40, COLS = 1280 / CELL, ROWS = 720 / CELL;
constexpr float HOLD = 1.f;                                   // стільки тримати B чи Y (або палець на підказці)
constexpr Rect EXIT{ 1280 - 420, 720 - 70, 420, 70 };         // підказка з B; на сторінці малювання її не торкаються — там зафарбовують усе
constexpr Rect TO_CAL{ 0, 720 - 70, 420, 70 }, TO_PAINT{ 480, 500, 320, 48 };   // підказка з Y; кнопка на екрані
constexpr int MAX_POINTS = 2048;                              // точок сліду разом; далі зникає найстаріше, а клітинки лишаються

struct Key { u64 mask; const char* label; float x, y, w; };   // x, y — центр; висота 44
constexpr Key KEYS[] = {
    { HidNpadButton_ZL, "ZL", 130, 130, 92 }, { HidNpadButton_L, "L", 240, 130, 92 }, { HidNpadButton_Minus, "−", 350, 130, 44 },
    { HidNpadButton_Plus, "+", 930, 130, 44 }, { HidNpadButton_R, "R", 1040, 130, 92 }, { HidNpadButton_ZR, "ZR", 1150, 130, 92 },
    { HidNpadButton_Up, "↑", 210, 470, 44 }, { HidNpadButton_Left, "←", 156, 524, 44 }, { HidNpadButton_Right, "→", 264, 524, 44 }, { HidNpadButton_Down, "↓", 210, 578, 44 },
    { HidNpadButton_X, "X", 1070, 232, 44 }, { HidNpadButton_Y, "Y", 1016, 286, 44 }, { HidNpadButton_A, "A", 1124, 286, 44 }, { HidNpadButton_B, "B", 1070, 340, 44 },
    { HidNpadButton_AnySL, "SL", 370, 500, 70 }, { HidNpadButton_AnySR, "SR", 370, 556, 70 },
};
constexpr float STICK_X[2] = { 210, 1070 }, STICK_Y[2] = { 286, 524 }, STICK_R = 76;

// hid:sys 821–826 (libnx їх не має): UniquePadId, AnalogStickPosition (0 — правий, 1 — лівий; на чужий стік — 2202-0161)
struct StickArg { HidsysUniquePadId pad; u64 side; };
enum : u32 { CalStart = 821, CalCancel = 823, CalReset = 824, CalState = 825, CalStage = 826 };
Result stickCmd(u32 cmd, const StickArg& in) { return serviceDispatchIn(hidsysGetServiceSession(), cmd, in); }

// Стадії калібрування з системи
enum : u32 { StageRight, StageBottom, StageLeft, StageTop, StageRotate, StageUpdate, StageDone, StageClear, StageCleared };
const char* const STEP[] = {
    "Відхиліть стік до упору праворуч і відпустіть", "Відхиліть стік до упору вниз і відпустіть",
    "Відхиліть стік до упору ліворуч і відпустіть", "Відхиліть стік до упору вгору і відпустіть",
    "Повільно обертайте стік по колу до упору", "Зберігаю калібрування…", "Калібрування збережено",
    "Зберігаю калібрування…", "Повернуто заводське калібрування",
};
}

void App::openTest() {
    stopCal();
    test = {}; cal = {}; modalA = 0; hits.clear(); hintHits.clear(); zone = ZTest;
    hidGetTouchScreenStates(&test.ts, 1);                     // палець, який уже на екрані, — не новий дотик
}

void App::openPaint() {
    const bool back = zone == ZTest;
    openTest();
    test.paint = true; test.back = back;
}

void App::closeTest() {
    const bool calib = cal.show && cal.back, paint = test.paint && test.back;
    stopCal();
    cal = {};
    snd::play(snd::Back);
    if (paint) openTest();
    if (paint || calib) { waitRelease = true; return; }       // кнопка, якою вийшли (чи ще затиснута Y), тут нічого не починає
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
            CalStick c; c.pad = ids[i]; c.side = side; c.name = who + " · " + (side ? T("лівий стік") : T("правий стік"));
            out.push_back(std::move(c));
        }
    }
    return out;
}

void App::pickStick(bool reset) {
    Modal m{ reset ? T("Скинути калібрування стіка") : T("Калібрувати стік"),
             reset ? "" : T("Покладіть контролер рівно й не торкайтеся стіка до першої підказки"), {} };
    for (int n = -1; n < 8; n++)
        for (const auto& c : sticksOf(n < 0 ? HidNpadIdType_Handheld : HidNpadIdType(n)))
            m.opts.push_back({ c.name, "", reset, [this, c, reset] { closeModal(); startCal({ c }, reset); } });
    if (m.opts.empty()) { notify(T("Під'єднайте контролер")); return; }
    openModal(std::move(m));
}

void App::calHeld() {
    std::vector<CalStick> pick;
    for (int n = 0; n <= 8; n++) {                            // портативний — останнім: у доці на ньому можуть лишатися Joy-Con на рейках
        const HidNpadIdType id = n == 8 ? HidNpadIdType_Handheld : HidNpadIdType(n);
        auto sticks = sticksOf(id);
        if (sticks.empty()) continue;
        PadState p; padInitialize(&p, id); padUpdate(&p);
        const bool here = padGetButtons(&p) & HidNpadButton_Y;
        if (here || pick.empty()) pick = std::move(sticks);   // тримали палець на підказці, а не Y — перший контролер
        if (here) break;
    }
    if (pick.empty()) notify(T("Під'єднайте контролер")); else startCal(pick, false);
}

// Самі команди системі дає calStep: стіки одного контролера калібруються по черзі, різних — разом
void App::startCal(const std::vector<CalStick>& sticks, bool reset) {
    const bool back = zone == ZTest;                          // почали зі сторінки кнопок — туди й повернемось
    if (!back) openTest();
    stopCal();
    test.exit = test.calHold = 0;
    cal = {}; cal.show = true; cal.back = back; cal.reset = reset;
    for (const auto& s : sticks) {
        CalStick& c = cal.stick[s.side ? 0 : 1];
        c = s; c.show = c.wait = true; c.stage = reset ? StageClear : StageRight;
    }
}

void App::calTick() {
    for (auto& c : cal.stick) if (c.show) calStep(c);
    if (std::none_of(std::begin(cal.stick), std::end(cal.stick), [](const auto& c) { return c.show; })) closeTest();   // жоден не почався
}

void App::calStep(CalStick& c) {
    const StickArg in{ c.pad, c.side };
    const auto fail = [&](Result rc) {                        // другий стік калібрується далі
        snd::play(snd::Error); notify(sys::operationError("Не вдалося калібрувати стік", rc));
        c = {};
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
    if (!c.on) return;
    constexpr float k = 1.f / JOYSTICK_MAX;
    if (c.stage == StageRotate) c.ring = ring::sweep(c.ring, was.x * k, was.y * k, c.pos.x * k, c.pos.y * k);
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
    sys::log("stick calibration: side %d stage %u", int(c.side), c.stage);
    snd::play(done ? snd::Decide : snd::Focus);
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
        if (padGetButtonsDown(&pad) & HidNpadButton_B || tapped(EXIT)) closeTest(); else calTick();
        return;
    }
    if (!pw.docked && tapped(TO_PAINT)) { snd::play(snd::Decide); openPaint(); return; }
    test.exit = (held & HidNpadButton_B) || pressing(EXIT) ? test.exit + dt : 0;
    test.calHold = hosversionAtLeast(5, 0, 0) && ((held & HidNpadButton_Y) || pressing(TO_CAL)) ? test.calHold + dt : 0;
    if (test.exit >= HOLD) closeTest();
    else if (test.calHold >= HOLD) { snd::play(snd::Decide); calHeld(); test.calHold = 0; }
}

void App::drawTest() {
    using namespace style;
    fillRect(0, 0, 1280, 720, rgb(C_BG));
    // стік: коло, точка положення, відхилення у відсотках (у спокої має бути близько 0; під час калібрування їх заступають точки)
    auto stick = [&](float x, float y, float r, HidAnalogStickState st, bool press, bool seen, bool percent) {
        const float k = 1.f / JOYSTICK_MAX, fx = st.x * k, fy = st.y * k;
        fillCircle(x, y, r, rgb(press ? C_ROW_HI : C_ROW));
        strokeCircle(x, y, r, 2, seen ? rgb(C_BAT_CHARGE) : INK3);
        line(x - r, y, x + r, y, 1, rgb(C_TRACK)); line(x, y - r, x, y + r, 1, rgb(C_TRACK));
        fillCircle(x + fx * r, y - fy * r, r * .16f, press ? accent() : INK);
        if (!percent) return;
        char b[48]; snprintf(b, sizeof b, "%d%%   %d%%", int(std::lround(fx * 100)), int(std::lround(fy * 100)));
        textMid(b, 15, Regular, x, y + r + 22, INK2, Center);
    };
    // Калібрування навколо стіка, як у налаштуваннях Switch: чотири крайні точки по черзі, потім коло. Зелене — уже пройдено, акцент — зараз
    auto marks = [&](float cx, float cy, const CalStick& c) {
        constexpr float R = STICK_R, PR = R + 28;
        constexpr struct { float x, y; const char* arrow; } P[] = { { 1, 0, "→" }, { 0, 1, "↓" }, { -1, 0, "←" }, { 0, -1, "↑" } };   // порядок стадій системи
        if (c.stage >= StageRotate)
            for (int i = 0; i < ring::BINS; i++) {
                float xy[6];
                for (int j = 0; j < 3; j++) {
                    const float a = (i + .12f + .38f * j) * 2 * float(M_PI) / ring::BINS;
                    xy[j * 2] = cx + std::cos(a) * (R + 8); xy[j * 2 + 1] = cy - std::sin(a) * (R + 8);
                }
                polyline(xy, 3, 6, c.stage > StageRotate || c.ring >> i & 1 ? rgb(C_BAT_CHARGE) : rgb(C_TRACK));
            }
        const float beat = .5f + .5f * std::sin(time * 6);
        for (u32 i = 0; i < 4; i++) {
            const float px = cx + P[i].x * PR, py = cy + P[i].y * PR;
            const bool now = c.on && c.stage == i;
            if (now) fillCircle(px, py, 14 + 5 * beat, withA(accent(), .35f));
            fillCircle(px, py, 13, now ? accent() : rgb(c.stage > i ? C_BAT_CHARGE : C_ROW_HI));
            textCentered(P[i].arrow, 14, Semi, px, py, now ? knobOn() : c.stage > i ? rgb(C_INK_DARK) : INK);
        }
    };
    // підказка внизу: B праворуч, Y ліворуч; k — скільки вже тримають (0–1)
    const float hy = EXIT.y + 38;
    auto hint = [&](const char* key, const char* s, float k) {
        const float w = textWidth(s, 15, Medium) + 36, x = key[0] == 'B' ? 1280 - EDGE - w : EDGE;
        float gx = x, gw;
        keyGlyph(key, gx, hy - 13, false, gw);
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
        hint("B", T("Назад"), 0);
        return;
    }
    textMid(T("Перевірка кнопок і стіків"), 24, Semi, 640, 60, INK, Center);
    for (const Key& b : KEYS) {
        const bool on = test.held & b.mask, seen = test.seen & b.mask;
        fillRound(b.x - b.w / 2, b.y - 22, b.w, 44, 22, on ? accent() : rgb(C_ROW));
        if (seen) strokeRound(b.x - b.w / 2, b.y - 22, b.w, 44, 22, 2, rgb(C_BAT_CHARGE));
        textCentered(b.label, 17, Semi, b.x, b.y, on ? knobOn() : INK);
    }
    for (int s = 0; s < 2; s++) {
        const u64 m = s ? HidNpadButton_StickR : HidNpadButton_StickL;
        const CalStick& c = cal.stick[s];
        const bool marked = c.show && !cal.reset;
        stick(STICK_X[s], STICK_Y[s], STICK_R, c.show ? c.pos : test.stick[s], test.held & m, c.show ? !c.on && !c.wait : bool(test.seen & m), !marked);
        if (marked) marks(STICK_X[s], STICK_Y[s], c);
    }
    float y = 250;
    auto note = [&](const char* s, int size, Weight w, Color color) {
        for (const auto& l : wrapText(s, size, w, 400)) { textMid(l, size, w, 640, y, color, Center); y += 26; }
    };
    if (cal.show) {                                           // що робити — для кожного стіка своє
        for (const auto& c : cal.stick) {
            if (!c.show) continue;
            note(c.name.c_str(), 20, Semi, INK);
            note(c.wait ? T("Зачекайте…") : T(STEP[c.stage]), 17, Medium, c.on || c.wait ? INK2 : rgb(C_BAT_CHARGE));
            y += 30;
        }
        hint("B", calBusy() ? T("Скасувати") : T("Готово"), 0);
        return;
    }
    if (test.calHold > 0) note(T("Покладіть контролер рівно й не торкайтеся стіка до першої підказки"), 17, Medium, INK);
    else {
        note(T("Перевірена кнопка має зелену рамку. Стік теж натискається."), 17, Regular, INK2); y += 16;
        note(T("Кнопку HOME і кнопку знімка тут перевірити не можна."), 17, Regular, INK2);
    }
    // Лише дотиком: кнопки контролера тут перевіряють. У доку екрана не торкнутись — той самий пункт є в налаштуваннях
    if (!pw.docked) {
        constexpr Rect r = TO_PAINT;
        const bool on = pressing(r);
        fillRound(r.x, r.y, r.w, r.h, r.h / 2, on ? accent() : rgb(C_ROW_HI));
        textMid(T("Перевірка екрана"), 18, Medium, r.x + r.w / 2, r.y + r.h / 2, on ? knobOn() : INK, Center, int(r.w) - 32);
    }
    if (hosversionAtLeast(5, 0, 0)) hint("Y", T("Утримуйте, щоб калібрувати стіки"), test.calHold / HOLD);
    hint("B", T("Утримуйте, щоб вийти"), test.exit / HOLD);
}

} // namespace ui
