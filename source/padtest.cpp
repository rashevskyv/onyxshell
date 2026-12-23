// Перевірка кнопок, стіків і сенсорного екрана та калібрування стіків: одна зона ZTest на весь екран, три сторінки.
#include "app.hpp"
#include "stick_ring.hpp"
#include <cmath>

namespace ui {
namespace {
constexpr int CELL = 40, COLS = 1280 / CELL, ROWS = 720 / CELL;
constexpr float HOLD = 1.f;                                   // стільки тримати B (чи палець на підказці), щоб вийти
constexpr Rect EXIT{ 1280 - 420, 720 - 70, 420, 70 };         // підказка з B; на сторінці малювання її не торкаються — там зафарбовують усе
constexpr Rect TO_CAL{ 480, 466, 320, 48 }, TO_PAINT{ 480, 526, 320, 48 };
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
    const bool back = cal.show ? cal.back : test.paint && test.back;
    stopCal();
    snd::play(snd::Back);
    if (back) { openTest(); waitRelease = true; return; }
    cal = {};
    zone = ZSet;
    waitRelease = touching = dragMoved = true;                // кнопка й палець, якими вийшли, у налаштуваннях нічого не натискають
    drag = DNone;
    buildSettings();
}

void App::stopCal() {
    if (cal.on && !cal.reset) sys::log("stick calibration: cancel 0x%X", stickCmd(CalCancel, { cal.pad, cal.side }));
    cal.on = false;
}

void App::pickStick(bool reset) {
    Modal m{ reset ? T("Скинути калібрування стіка") : T("Калібрувати стік"),
             reset ? "" : T("Покладіть контролер рівно й не торкайтеся стіка до першої підказки"), {} };
    for (int n = -1; n < 8; n++) {
        HidsysUniquePadId ids[2]{}; s32 count = 0;
        if (R_FAILED(hidsysGetUniquePadsFromNpad(n < 0 ? HidNpadIdType_Handheld : HidNpadIdType(n), ids, 2, &count))) continue;
        for (int i = 0; i < std::min(count, 2); i++) {
            HidsysUniquePadType type{};
            if (R_FAILED(hidsysGetUniquePadType(ids[i], &type))) continue;
            std::string who = type == HidsysUniquePadType_FullKeyController ? T("Геймпад") : type == HidsysUniquePadType_Embedded ? "Nintendo Switch" : "Joy-Con";
            if (n >= 0) who += " " + std::to_string(n + 1);
            for (u64 side : { 1, 0 }) {
                if (type == HidsysUniquePadType_LeftController && side == 0) continue;
                if (type == HidsysUniquePadType_RightController && side == 1) continue;
                const std::string name = who + " · " + (side ? T("лівий стік") : T("правий стік"));
                m.opts.push_back({ name, "", reset, [this, pad = ids[i], side, name, reset] { closeModal(); startCal(pad, side, name, reset); } });
            }
        }
    }
    if (m.opts.empty()) { notify(T("Під'єднайте контролер")); return; }
    openModal(std::move(m));
}

void App::startCal(HidsysUniquePadId pad, u64 side, const std::string& name, bool reset) {
    const Result rc = stickCmd(reset ? CalReset : CalStart, { pad, side });
    sys::log("stick calibration: %s side %d: 0x%X", reset ? "reset" : "start", int(side), rc);
    if (R_FAILED(rc)) { snd::play(snd::Error); notify(sys::operationError("Не вдалося калібрувати стік", rc)); return; }
    const bool back = zone == ZTest;                          // стік вибрали у вікні над сторінкою кнопок
    openTest();
    cal.show = cal.on = true; cal.back = back; cal.reset = reset; cal.pad = pad; cal.side = side; cal.name = name;
    cal.stage = reset ? StageClear : StageRight; cal.at = time;
}

void App::calTick() {
    const StickArg in{ cal.pad, cal.side };
    const HidAnalogStickState was = cal.pos;
    if (R_FAILED(serviceDispatchInOut(hidsysGetServiceSession(), CalState, in, cal.pos))) cal.pos = {};
    if (!cal.on) return;
    constexpr float k = 1.f / JOYSTICK_MAX;
    if (cal.stage == StageRotate) cal.ring = ring::sweep(cal.ring, was.x * k, was.y * k, cal.pos.x * k, cal.pos.y * k);
    u64 out = 0;
    Result rc = serviceDispatchInOut(hidsysGetServiceSession(), CalStage, in, out);
    const u32 stage = u32(out);
    // «Готово» від минулого разу ще може стояти одразу після старту — чекаємо, поки почнеться саме це калібрування
    const bool fresh = cal.reset ? stage == StageClear : stage < StageDone;
    if (fresh) cal.begun = true;
    // Скидання може закінчитись між двома кадрами, тож «Повернуто» без початку теж приймаємо, але не з перших кадрів
    const bool done = cal.reset ? (cal.begun && stage == StageDone) || (stage == StageCleared && (cal.begun || time - cal.at > .5f)) : cal.begun && stage == StageDone;
    if (R_SUCCEEDED(rc) && stage > StageCleared) rc = MAKERESULT(Module_Libnx, LibnxError_BadInput);
    if (R_SUCCEEDED(rc) && !cal.begun && !done && time - cal.at > 3) rc = MAKERESULT(Module_Libnx, LibnxError_Timeout);
    if (R_FAILED(rc)) {
        sys::log("stick calibration: stage %u, 0x%X", stage, rc);
        snd::play(snd::Error); notify(sys::operationError("Не вдалося калібрувати стік", rc));
        closeTest();
        return;
    }
    if (done) { cal.on = false; cal.stage = cal.reset ? StageCleared : StageDone; }
    else if (fresh) { if (stage == cal.stage) return; cal.stage = stage; }
    else return;
    sys::log("stick calibration: stage %u", cal.stage);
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
    if (cal.show) {
        calTick();
        if (zone == ZTest && cal.show && (padGetButtonsDown(&pad) & HidNpadButton_B || tapped(EXIT))) closeTest();
        return;
    }
    if (test.paint) { if (padGetButtonsDown(&pad) & HidNpadButton_B) closeTest(); return; }
    test.held = held; test.seen |= held;
    for (int s = 0; s < 2; s++) test.stick[s] = padGetStickPos(&pad, s);
    if (!pw.docked && tapped(TO_PAINT)) { snd::play(snd::Decide); openPaint(); return; }
    if (!pw.docked && tapped(TO_CAL) && hosversionAtLeast(5, 0, 0)) { test.exit = 0; test.held = 0; pickStick(false); return; }
    test.exit = (held & HidNpadButton_B) || pressing(EXIT) ? test.exit + dt : 0;
    if (test.exit >= HOLD) closeTest();
}

void App::drawTest() {
    using namespace style;
    fillRect(0, 0, 1280, 720, rgb(C_BG));
    // стік: коло, точка положення, відхилення у відсотках (у спокої має бути близько 0)
    auto stick = [&](float x, float y, float r, HidAnalogStickState st, bool press, bool seen) {
        const float k = 1.f / JOYSTICK_MAX, fx = st.x * k, fy = st.y * k;
        fillCircle(x, y, r, rgb(press ? C_ROW_HI : C_ROW));
        strokeCircle(x, y, r, 2, seen ? rgb(C_BAT_CHARGE) : INK3);
        line(x - r, y, x + r, y, 1, rgb(C_TRACK)); line(x, y - r, x, y + r, 1, rgb(C_TRACK));
        fillCircle(x + fx * r, y - fy * r, r * .16f, press ? accent() : INK);
        char b[48]; snprintf(b, sizeof b, "%d%%   %d%%", int(std::lround(fx * 100)), int(std::lround(fy * 100)));
        textMid(b, 15, Regular, x, cal.show ? 610 : y + r + 22, INK2, Center);
    };
    const float hy = EXIT.y + 38;
    auto hintB = [&](const char* s) {
        float gx = 1280 - EDGE - textWidth(s, 15, Medium) - 36, gw;
        keyGlyph("B", gx, hy - 13, false, gw);
        textMid(s, 15, Medium, 1280 - EDGE, hy, INK, Right);
    };
    if (cal.show) {
        // Як у налаштуваннях Switch: чотири крайні точки по черзі, потім коло. Зелене — уже пройдено, акцент — зараз
        constexpr float CX = 640, CY = 320, R = 120, PR = R + 40;
        textMid(cal.name, 24, Semi, CX, 70, INK, Center);
        stick(CX, CY, R, cal.pos, false, !cal.on);
        if (!cal.reset) {
            constexpr struct { float x, y; const char* arrow; } P[] = { { 1, 0, "→" }, { 0, 1, "↓" }, { -1, 0, "←" }, { 0, -1, "↑" } };   // порядок стадій системи
            const float beat = .5f + .5f * std::sin(time * 6);
            for (u32 i = 0; i < 4; i++) {
                const float px = CX + P[i].x * PR, py = CY + P[i].y * PR;
                const bool now = cal.on && cal.stage == i;
                if (now) fillCircle(px, py, 22 + 6 * beat, withA(accent(), .35f));
                fillCircle(px, py, 20, now ? accent() : rgb(cal.stage > i ? C_BAT_CHARGE : C_ROW_HI));
                textCentered(P[i].arrow, 17, Semi, px, py, now ? knobOn() : cal.stage > i ? rgb(C_INK_DARK) : INK);
            }
            if (cal.stage >= StageRotate)
                for (int i = 0; i < ring::BINS; i++) {
                    const bool got = cal.ring >> i & 1;
                    float xy[6];
                    for (int j = 0; j < 3; j++) {
                        const float a = (i + .12f + .38f * j) * 2 * float(M_PI) / ring::BINS;
                        xy[j * 2] = CX + std::cos(a) * (R + 10); xy[j * 2 + 1] = CY - std::sin(a) * (R + 10);
                    }
                    polyline(xy, 3, 8, got ? rgb(C_BAT_CHARGE) : rgb(C_TRACK));
                }
        }
        textMid(T(STEP[cal.stage]), 22, Medium, CX, 560, INK, Center, 1160);
        hintB(cal.on ? T("Скасувати") : T("Готово"));
        return;
    }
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
        hintB(T("Назад"));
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
        stick(STICK_X[s], STICK_Y[s], STICK_R, test.stick[s], test.held & m, test.seen & m);
    }
    float y = 250;
    for (const char* t : { "Перевірена кнопка має зелену рамку. Стік теж натискається.", "Кнопку HOME і кнопку знімка тут перевірити не можна." }) {
        for (const auto& l : wrapText(T(t), 17, Regular, 400)) { textMid(l, 17, Regular, 640, y, INK2, Center); y += 26; }
        y += 16;
    }
    // Лише дотиком: кнопки контролера тут перевіряють. У доку екрана не торкнутись — ті самі пункти є в налаштуваннях
    auto button = [&](const Rect& r, const char* s) {
        const bool on = pressing(r);
        fillRound(r.x, r.y, r.w, r.h, r.h / 2, on ? accent() : rgb(C_ROW_HI));
        textMid(s, 18, Medium, r.x + r.w / 2, r.y + r.h / 2, on ? knobOn() : INK, Center, int(r.w) - 32);
    };
    if (!pw.docked) {
        if (hosversionAtLeast(5, 0, 0)) button(TO_CAL, T("Калібрувати стік"));
        button(TO_PAINT, T("Перевірка екрана"));
    }
    if (zone == ZModal) return;                               // підказки вікна малює drawHints
    const char* leave = T("Утримуйте, щоб вийти");
    hintB(leave);
    const float lw = textWidth(leave, 15, Medium) + 36;
    if (test.exit > 0) fillRect(1280 - EDGE - lw, hy + 18, lw * std::min(1.f, test.exit / HOLD), 3, accent());
}

} // namespace ui
