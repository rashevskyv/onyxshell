// Homebrew — скляна лопасть поверх «Усіх ігор»: ігри повертаються й відходять убік, скло прилітає з боку камери.
// Без власних шейдерів: шари — текстури, поворот — вузькими вертикальними смугами NanoVG, розмиття — кількома
// зсунутими копіями в малій текстурі. Розмиваємо один раз на перехід, а не щокадру.
#include "app.hpp"

namespace ui {
namespace {
constexpr float CY = 347, FOCAL = 1000, SECS = .36f;
// Скло — на всю смугу плиток праворуч від SHEET_L (без рамки, шпалера видна); ліворуч «карткою за карткою» визирає край «Усіх ігор»
constexpr float SHEET_L = 44;
constexpr float BAND_Y = 82, BAND_H = 512;                    // смуга екрана, де живуть плитки (між вкладками й доком)
// Скло кінчається в цій смузі: зліва заокруглені кути, а згори й знизу матовість тане
constexpr float BAND_B = BAND_Y + BAND_H, ROUND = 18, FADE = 12;

struct Pose { float x, y, z, yaw, px; };
// Старий шар гойдається лише під час переходу, а в спокої тільки зсунутий: плитки стоять рівно з верхніми
Pose oldPose(float e) { const float s = 4 * e * (1 - e); return { -52 * e - 100 * s, 0, 1000 + 90 * s, -.14f * s, 640 }; }
Pose panePose(float e) { const float q = 1 - e; return { 520 * q, -70 * q, 1000 - 180 * q, .7f * q, 1180 }; }

float depth(const Pose& p, float u) { return std::max(120.f, p.z + (u - p.px) * std::sin(p.yaw)); }
float project(const Pose& p, float u) { return 640 + FOCAL * (p.px - 640 + p.x + (u - p.px) * std::cos(p.yaw)) / depth(p, u); }

// Шар 1280×720, повернутий навколо вертикальної осі: кожна смуга — своє афінне перетворення
void warp(const Image& img, const Pose& p, float alpha, float right = 1280) {
    constexpr int N = 96;
    constexpr float W0 = 1280.f / N;
    for (int i = 0; i < N; i++) {
        const float u0 = i * W0, u1 = u0 + W0;
        const float x0 = project(p, u0), x1 = project(p, u1);
        if (std::max(x0, x1) < 0 || std::min(x0, x1) > right) continue;       // зайві смуги — це зайва пам'ять команд GPU
        const float a = (x1 - x0) / W0, k = FOCAL / depth(p, (u0 + u1) / 2);
        nvgSave(vg);
        nvgShapeAntiAlias(vg, 0);                             // згладжені краї давали б шви між смугами
        nvgTransform(vg, a, 0, 0, k, x0 - a * u0, CY + k * (p.y - CY));
        nvgBeginPath(vg); nvgRect(vg, u0, BAND_Y, W0, BAND_H);
        nvgFillPaint(vg, nvgImagePattern(vg, 0, 0, 1280, 720, 0, img.id, alpha)); nvgFill(vg);
        nvgRestore(vg);
    }
}

// Колір, що тане біля верху й низу скла
NVGpaint endsPaint(NVGcolor colour, float fade) {
    NVGcolor none = colour;
    none.a = 0;
    return nvgBoxGradient(vg, -1280, BAND_Y + fade / 2, 3 * 1280, BAND_H - fade, 0, fade, colour, none);
}

// Ліва сторона скла з двома круглими кутами — вниз чи вгору. t — товщина (0 — саме переднє ребро): обидві лінії
// сходяться там, де кінчаються кути, тож товщина там сходить нанівець
void sideLine(float edge, float t, bool down) {
    constexpr float CURVE = .4477f;                           // від чверті кола
    const float x = edge - t, in = edge + ROUND, bend = x + (ROUND + t) * CURVE;
    const float from = down ? BAND_Y : BAND_B, to = down ? BAND_B : BAND_Y, step = down ? ROUND : -ROUND;
    nvgLineTo(vg, in, from);
    nvgBezierTo(vg, bend, from, x, from + step * CURVE, x, from + step);
    nvgLineTo(vg, x, to - step);
    nvgBezierTo(vg, x, to - step * CURVE, bend, to, in, to);
}

// Контур скла. Праворуч воно йде за екран: рамки навколо сторінки нема
void panePath(float edge) {
    nvgBeginPath(vg);
    nvgMoveTo(vg, 1300, BAND_Y);
    sideLine(edge, 0, true);
    nvgLineTo(vg, 1300, BAND_B);
    nvgClosePath(vg);
}

// 9 копій зі зсувом. Кожна лягає в середнє попередніх: сума по 1/9 лишила б темній шпалері лише кожен дев'ятий відтінок
Image smear(const Image& src, float dx, float dy, bool last = false) {
    return renderThumb(320, 180, {}, [&] {
        nvgShapeAntiAlias(vg, 0);
        for (int i = 0; i < 9; i++) {
            const float ox = (i - 4) * dx, oy = (i - 4) * dy;
            nvgBeginPath(vg); nvgRect(vg, 0, 0, 1280, 720);
            nvgFillPaint(vg, nvgImagePattern(vg, ox, oy, 1280, 720, 0, src.id, 1.f / (i + 1))); nvgFill(vg);
        }
        if (last) {                                           // верх і низ скла тануть
            nvgGlobalCompositeBlendFunc(vg, NVG_ZERO, NVG_SRC_ALPHA);
            nvgBeginPath(vg); nvgRect(vg, 0, 0, 1280, 720);
            nvgFillPaint(vg, endsPaint(nvgRGB(0, 0, 0), FADE)); nvgFill(vg);
        }
    }, true);
}

// Товщина скла: бічна грань ліворуч від краю (заломлення + відблиск на ребрах), тінь і світло в товщі біля краю
void glassSide(float edge, float t, const Image& frost, float a) {
    constexpr float SHADOW = 26;
    const auto white = [&](float v) { return nvgRGBA(226, 240, 255, Uint8(v * a)); };
    const auto black = [&](float v) { return nvgRGBA(0, 0, 0, Uint8(v * a)); };
    const auto sidePath = [&] {
        nvgBeginPath(vg);
        nvgMoveTo(vg, edge + ROUND, BAND_Y);
        sideLine(edge, t, true);
        sideLine(edge, 0, false);
        nvgClosePath(vg);
    };
    // Ребро: огинає кути й гасне за ними
    const auto glint = [&](float at, float thick, float w, float tail, NVGcolor colour) {
        const float in = at + ROUND;
        nvgBeginPath(vg);
        nvgMoveTo(vg, in + tail, BAND_Y);
        sideLine(at, thick, true);
        nvgLineTo(vg, in + tail, BAND_B);
        nvgStrokeWidth(vg, w);
        nvgStrokePaint(vg, nvgLinearGradient(vg, in - ROUND / 2, 0, in + tail, 0, colour, white(0)));
        nvgStroke(vg);
    };
    const float side = edge - t;

    nvgBeginPath(vg);                                         // тінь на тому, що знизу
    nvgMoveTo(vg, side - SHADOW, BAND_Y);
    sideLine(edge, t, true);
    nvgLineTo(vg, side - SHADOW, BAND_B);
    nvgClosePath(vg);
    nvgFillPaint(vg, nvgBoxGradient(vg, side + SHADOW / 2, BAND_Y + SHADOW / 2, 1280, BAND_H - SHADOW, ROUND, SHADOW, black(150), black(0)));
    nvgFill(vg);
    sidePath();
    nvgFillPaint(vg, nvgImagePattern(vg, t * 2, 0, 1280, 720, 0, frost.id, a)); nvgFill(vg);  // заломлення: картинка зсунута
    sidePath();
    nvgFillPaint(vg, nvgLinearGradient(vg, side, 0, edge, 0, white(96), white(30))); nvgFill(vg);
    panePath(edge);                                           // світло в товщі
    nvgFillPaint(vg, nvgLinearGradient(vg, edge, 0, edge + 22, 0, white(34), white(0))); nvgFill(vg);
    glint(edge, t, 1.5f, 0, white(120));                      // заднє ребро
    glint(edge - 1, 0, 2, 34, white(215));                    // переднє ребро
}
}

void App::glassDrop() { freeImage(glass.games); freeImage(glass.brew); freeImage(glass.frost); }

// Шар вкладки без фокуса й дотиків
Image App::glassLayer(int tab) {
    const auto row = libRowSp; const int rowTab = libRowTab;   // знімок не має чіпати пружини рядка
    snapping = true;                                           // обкладинки — одразу повні, без появи
    const Image img = renderThumb(1280, 720, {}, [&] {
        useLayout(tab);
        drawLibGrid(tab, 0, 1, false, 0);
    }, true);
    snapping = false;
    libRowSp = row; libRowTab = rowTab;
    useLayout(libTab);
    return img;
}

// Те, що за склом у спокої: шпалера, вуаль і «Усі ігри», усе розмите. Двічі: від одного разу видно сходинки.
// ponytail: шпалера під склом стоїть; якщо це помітно на відео чи хвилях — розмивати щокадру у сталі текстури
Image App::glassFrost() {
    Image img = bg::snapshot(320, 180, ground(), accent(), INK, [this] {
        drawBgDim();
        fillRect(0, 0, 1280, 720, Color{ 8, 14, 22, 70 });
        warp(glass.games, oldPose(1), .6f);
    });
    for (int i = 0; i < 4; i++) {
        const Image next = smear(img, i % 2 ? 0 : 7, i % 2 ? 7 : 0, i == 3);
        freeImage(img);
        img = next;
    }
    return img;
}

// Перед кадром (малювати в текстуру посеред кадру не можна): крок анімації та знімки шарів
void App::glassPrepare(float dt) {
    if (libTab != TabAll && libTab != TabHb) glass.t = 0;     // колекції гортаються, як і раніше
    const float want = libTab == TabHb ? 1.f : 0.f;
    // З колекції чи в неї — звичайне гортання, без польоту скла
    if (snapLibrary || (libSwitch < .999f && libPrevTab != TabAll && libPrevTab != TabHb)) glass.t = want;
    if (want == 0 && glass.t == 0) { glassDrop(); return; }
    const bool starts = glass.t != want && (glass.t == 0 || glass.t == 1);
    // Обкладинки могли ще не завантажитись: за секунду спокою знімаємо «Усі ігри» вдруге
    const bool again = glass.t == want && !glass.again && time - glass.shot > 1;
    if (starts || again || !glass.games || !glass.frost) {
        if (libTab >= 0 && libTab < int(libScrollTab.size())) libScrollTab[libTab] = libScroll;
        glassDrop();
        glass.games = glassLayer(TabAll);
        glass.brew = glassLayer(TabHb);
        glass.shot = time; glass.again = again;
    }
    const int behind = bgIndex * 100 + cfg.dim;               // шпалеру чи її затемнення могли змінити й потім
    if (!glass.frost || glass.behind != behind) {
        freeImage(glass.frost);
        glass.frost = glassFrost();
        glass.behind = behind;
    }
    glass.t = want > glass.t ? std::min(want, glass.t + dt / SECS) : std::max(want, glass.t - dt / SECS);
}

// Кадр вкладки замість звичайної сітки. false — скло зараз ні до чого
bool App::drawGlass(float dt, float alpha) {
    if (glass.t <= 0 || !glass.games || !glass.frost) return false;
    if (libSwitch < .999f && libPrevTab != libTab && libPrevTab != TabAll && libPrevTab != TabHb) return false;
    const float e = glass.t * glass.t * (3 - 2 * glass.t);
    const Pose p = panePose(e);
    const float edge = project(p, SHEET_L);                   // лівий край скла (вертикальний у будь-якій позі)

    // Усе скло — лише у смузі плиток: шапку (вкладки, годинник) і підвал (док, підказки) воно не чіпає
    nvgSave(vg);
    nvgIntersectScissor(vg, 0, BAND_Y, 1280, BAND_H);

    // Старий шар — лише там, де його не накрило скло: під склом він видний тільки розмитим
    if (edge > 0) {
        nvgSave(vg);
        nvgIntersectScissor(vg, 0, 0, std::min(edge, 1280.f), 720);
        warp(glass.games, oldPose(e), alpha * (1 - .5f * e), edge);
        nvgRestore(vg);
    }

    const float a = alpha * std::min(1.f, e * 2.2f);
    if (a > .01f && edge < 1280) {
        panePath(edge);
        nvgFillPaint(vg, nvgImagePattern(vg, 0, 0, 1280, 720, 0, glass.frost.id, a)); nvgFill(vg);
        if (glass.t < 1) {                                    // під час польоту густіше
            panePath(edge);
            nvgFillPaint(vg, endsPaint(nvgRGBA(8, 14, 22, Uint8(360 * e * (1 - e) * a)), FADE)); nvgFill(vg);
        }
        // що ближче скло до камери, то товстіше ребро
        glassSide(edge, 12 * std::clamp(FOCAL / depth(p, SHEET_L), 1.f, 2.5f), glass.frost, a);
        if (glass.t < 1) {                                    // відблиск, що пробігає склом під час повороту
            const float at = 250 + 1100 * e;
            const NVGcolor lit = nvgRGBA(255, 255, 255, Uint8(30 * a)), none = nvgRGBA(255, 255, 255, 0);
            for (int side = 0; side < 2; side++) {
                nvgSave(vg);
                nvgIntersectScissor(vg, at - 90 + 90 * side, 0, 90, 720);
                panePath(edge);
                nvgFillPaint(vg, nvgLinearGradient(vg, at - 90 + 90 * side, 0, at + 90 * side, 0, side ? lit : none, side ? none : lit));
                nvgFill(vg);
                nvgRestore(vg);
            }
        }
    }

    nvgRestore(vg);

    // Скло стоїть — звичайна жива сітка на своєму місці
    if (glass.t >= 1 && libTab == TabHb) drawLibGrid(TabHb, 0, alpha, true, dt);
    else if (a > .01f) {
        nvgSave(vg);
        nvgIntersectScissor(vg, 0, BAND_Y, 1280, BAND_H);
        warp(glass.brew, p, a);
        nvgRestore(vg);
    }
    return true;
}
}
