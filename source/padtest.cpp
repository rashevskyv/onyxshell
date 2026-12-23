// Перевірка кнопок, стіків і сенсорного екрана та калібрування стіків: одна зона ZTest на весь екран.
#include "app.hpp"
#include <cmath>

namespace ui {
namespace {
constexpr int CELL = 40, COLS = 1280 / CELL, ROWS = 720 / CELL;
constexpr float HOLD = 1.f;                                   // стільки тримати B (чи палець на підказці), щоб вийти
constexpr Rect EXIT{ 1280 - 420, 720 - 70, 420, 70 };

struct Key { u64 mask; const char* label; float x, y, w; };   // x, y — центр; висота 44
constexpr Key KEYS[] = {
    { HidNpadButton_ZL, "ZL", 130, 130, 92 }, { HidNpadButton_L, "L", 240, 130, 92 }, { HidNpadButton_Minus, "−", 350, 130, 44 },
    { HidNpadButton_Plus, "+", 930, 130, 44 }, { HidNpadButton_R, "R", 1040, 130, 92 }, { HidNpadButton_ZR, "ZR", 1150, 130, 92 },
    { HidNpadButton_Up, "↑", 210, 470, 44 }, { HidNpadButton_Left, "←", 156, 524, 44 }, { HidNpadButton_Right, "→", 264, 524, 44 }, { HidNpadButton_Down, "↓", 210, 578, 44 },
    { HidNpadButton_X, "X", 1070, 232, 44 }, { HidNpadButton_Y, "Y", 1016, 286, 44 }, { HidNpadButton_A, "A", 1124, 286, 44 }, { HidNpadButton_B, "B", 1070, 340, 44 },
    { HidNpadButton_AnySL, "SL", 370, 500, 70 }, { HidNpadButton_AnySR, "SR", 370, 556, 70 },
};
constexpr float STICK_X[2] = { 210, 1070 }, STICK_Y[2] = { 286, 524 }, STICK_R = 76;

// hid:sys 821–824 і 826 (libnx їх не має): UniquePadId, AnalogStickPosition (0 — правий, 1 — лівий; на чужий стік — 2202-0161)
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

void App::openTest() { stopCal(); test = {}; cal = {}; modalA = 0; hits.clear(); hintHits.clear(); zone = ZTest; }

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
    openTest();
    cal.show = cal.on = true; cal.reset = reset; cal.pad = pad; cal.side = side; cal.name = name;
    cal.stage = reset ? StageClear : StageRight; cal.at = time;
}

void App::calTick() {
    const StickArg in{ cal.pad, cal.side };
    if (R_FAILED(serviceDispatchInOut(hidsysGetServiceSession(), CalState, in, cal.pos))) cal.pos = {};
    if (!cal.on) return;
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

void App::testInput(float dt, u64 held) {
    if (cal.show) {
        calTick();
        if (zone != ZTest) return;
        HidTouchScreenState ts{}; hidGetTouchScreenStates(&ts, 1);
        const bool tap = ts.count > 0 && ts.touches[0].x >= EXIT.x && ts.touches[0].y >= EXIT.y;
        if (padGetButtonsDown(&pad) & HidNpadButton_B || tap) closeTest();
        return;
    }
    test.held = held; test.seen |= held;
    for (int s = 0; s < 2; s++) test.stick[s] = padGetStickPos(&pad, s);

    const HidTouchScreenState old = test.ts;
    test.ts = {}; hidGetTouchScreenStates(&test.ts, 1);
    test.ts.count = std::clamp(test.ts.count, 0, 16);
    bool onExit = false;
    for (int i = 0; i < test.ts.count; i++) {
        const auto& p = test.ts.touches[i];
        float x0 = p.x, y0 = p.y;                             // швидкий рух: клітинки між двома кадрами теж торкнуті
        for (int j = 0; j < old.count; j++) if (old.touches[j].finger_id == p.finger_id) { x0 = old.touches[j].x; y0 = old.touches[j].y; }
        const float dx = p.x - x0, dy = p.y - y0;
        const int steps = 1 + int(std::hypot(dx, dy) / (CELL / 2));
        for (int k = 0; k <= steps; k++) {
            const int cx = std::clamp(int(x0 + dx * k / steps) / CELL, 0, COLS - 1), cy = std::clamp(int(y0 + dy * k / steps) / CELL, 0, ROWS - 1);
            test.cells.set(cy * COLS + cx);
        }
        onExit |= p.x >= EXIT.x && p.y >= EXIT.y;
    }
    if (test.ts.count) lastInputAt = time;
    test.exit = (held & HidNpadButton_B) || onExit ? test.exit + dt : 0;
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
        textMid(b, 15, Regular, x, y + r + 22, INK2, Center);
    };
    const float hy = EXIT.y + 38;
    if (cal.show) {
        textMid(cal.name, 24, Semi, 640, 90, INK, Center);
        stick(640, 330, 130, cal.pos, false, !cal.on);
        textMid(T(STEP[cal.stage]), 22, Medium, 640, 560, INK, Center, 1160);
        float gx = 1280 - EDGE - textWidth(cal.on ? T("Скасувати") : T("Готово"), 15, Medium) - 36, gw;
        keyGlyph("B", gx, hy - 13, false, gw);
        textMid(cal.on ? T("Скасувати") : T("Готово"), 15, Medium, 1280 - EDGE, hy, INK, Right);
        return;
    }
    // торкнуті клітинки екрана — смугами по рядку
    const Color paint = withA(accent(), .28f);
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS;) {
            int e = x;
            while (e < COLS && test.cells[y * COLS + e]) e++;
            if (e > x) fillRect(x * CELL, y * CELL, (e - x) * CELL, CELL, paint);
            x = e + 1;
        }
    textMid(T("Перевірка кнопок і екрана"), 24, Semi, 640, 60, INK, Center);
    for (const Key& b : KEYS) {
        const bool on = test.held & b.mask, seen = test.seen & b.mask;
        fillRound(b.x - b.w / 2, b.y - 22, b.w, 44, 22, on ? accent() : rgb(C_ROW));
        if (seen) strokeRound(b.x - b.w / 2, b.y - 22, b.w, 44, 22, 2, rgb(C_BAT_CHARGE));
        textCentered(b.label, 17, Semi, b.x, b.y, INK);
    }
    for (int s = 0; s < 2; s++) {
        const u64 m = s ? HidNpadButton_StickR : HidNpadButton_StickL;
        stick(STICK_X[s], STICK_Y[s], STICK_R, test.stick[s], test.held & m, test.seen & m);
    }
    float y = 250;
    for (const char* t : { "Перевірена кнопка має зелену рамку. Стік теж натискається.", "Проведіть пальцем по всьому екрану: незафарбоване місце не відчуває дотику.",
                           "Кнопку HOME і кнопку знімка тут перевірити не можна." }) {
        for (const auto& l : wrapText(T(t), 17, Regular, 400)) { textMid(l, 17, Regular, 640, y, INK2, Center); y += 26; }
        y += 16;
    }
    for (int i = 0; i < test.ts.count; i++) strokeCircle(test.ts.touches[i].x, test.ts.touches[i].y, 44, 3, INK);

    const char* leave = T("Утримуйте, щоб вийти");
    const float lw = textWidth(leave, 15, Medium);
    float gx = 1280 - EDGE - lw - 36, gw;
    const float x0 = gx;
    keyGlyph("B", gx, hy - 13, false, gw);
    textMid(leave, 15, Medium, 1280 - EDGE, hy, INK, Right);
    if (test.exit > 0) fillRect(x0, hy + 18, (lw + 36) * std::min(1.f, test.exit / HOLD), 3, accent());
}

} // namespace ui
