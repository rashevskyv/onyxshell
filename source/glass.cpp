// Homebrew — скляна лопасть поверх «Усіх ігор»: ігри повертаються й відходять убік, скло прилітає з боку камери.
// Без власних шейдерів: шари — текстури, поворот — вузькими вертикальними смугами NanoVG, розмиття — кількома
// зсунутими копіями в малій текстурі. Розмиваємо один раз на перехід, а не щокадру.
#include "app.hpp"

namespace ui {
namespace {
constexpr float CY = 347, FOCAL = 1000, SECS = .36f;
// Скло — на весь екран праворуч від SHEET_L (без рамки, шпалера видна); ліворуч «карткою за карткою» визирає край «Усіх ігор»
constexpr float SHEET_L = 44, PANE_R = 1340, PANE_Y = -40, PANE_B = 760;
constexpr float BAND_Y = 82, BAND_H = 512;                    // смуга екрана, де живуть плитки (між вкладками й доком)

struct Pose { float x, y, z, yaw, px; };
// Старий шар гойдається лише під час переходу, а в спокої тільки зсунутий: плитки стоять рівно з верхніми
Pose oldPose(float e) { const float s = 4 * e * (1 - e); return { -52 * e - 100 * s, 0, 1000 + 90 * s, -.14f * s, 640 }; }
Pose panePose(float e) { const float q = 1 - e; return { 520 * q, -70 * q, 1000 - 180 * q, .7f * q, 1180 }; }

float depth(const Pose& p, float u) { return std::max(120.f, p.z + (u - p.px) * std::sin(p.yaw)); }
void project(const Pose& p, float u, float v, float& sx, float& sy) {
    const float Z = depth(p, u);
    sx = 640 + FOCAL * (p.px - 640 + p.x + (u - p.px) * std::cos(p.yaw)) / Z;
    sy = CY + FOCAL * (p.y + v - CY) / Z;
}

// Шар 1280×720, повернутий навколо вертикальної осі: кожна смуга — своє афінне перетворення
void warp(const Image& img, const Pose& p, float alpha, float right = 1280) {
    constexpr int N = 96;
    constexpr float W0 = 1280.f / N;
    for (int i = 0; i < N; i++) {
        const float u0 = i * W0, u1 = u0 + W0;
        float x0, x1, unused;
        project(p, u0, CY, x0, unused); project(p, u1, CY, x1, unused);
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

// Контур скла: у перспективі прямі лишаються прямими, тож досить чотирьох кутів
void panePath(const Pose& p) {
    const float u[4] = { SHEET_L, PANE_R, PANE_R, SHEET_L }, v[4] = { PANE_Y, PANE_Y, PANE_B, PANE_B };
    nvgBeginPath(vg);
    for (int i = 0; i < 4; i++) {
        float x, y;
        project(p, u[i], v[i], x, y);
        if (!i) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
    }
    nvgClosePath(vg);
}

// 9 копій зі зсувом, складені додаванням по 1/9 — середнє й для прозорого шару
Image smear(const Image& src, float dx, float dy) {
    return renderThumb(320, 180, {}, [&] {
        nvgGlobalCompositeBlendFunc(vg, NVG_ONE, NVG_ONE);
        for (int i = 0; i < 9; i++) {
            const float ox = (i - 4) * dx, oy = (i - 4) * dy;
            nvgBeginPath(vg); nvgRect(vg, 0, 0, 1280, 720);
            nvgFillPaint(vg, nvgImagePattern(vg, ox, oy, 1280, 720, 0, src.id, 1.f / 9)); nvgFill(vg);
        }
    }, true);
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
        Image posed = renderThumb(320, 180, {}, [&] { warp(glass.games, oldPose(1), 1); }, true);
        Image across = smear(posed, 7, 0);
        glass.frost = smear(across, 0, 7);
        freeImage(posed); freeImage(across);
        glass.shot = time; glass.again = again;
    }
    glass.t = want > glass.t ? std::min(want, glass.t + dt / SECS) : std::max(want, glass.t - dt / SECS);
}

// Кадр вкладки замість звичайної сітки. false — скло зараз ні до чого
bool App::drawGlass(float dt, float alpha) {
    if (glass.t <= 0 || !glass.games || !glass.frost) return false;
    if (libSwitch < .999f && libPrevTab != libTab && libPrevTab != TabAll && libPrevTab != TabHb) return false;
    const float e = glass.t * glass.t * (3 - 2 * glass.t);
    const Pose p = panePose(e);
    float edge, unused;
    project(p, SHEET_L, CY, edge, unused);                       // лівий край скла (вертикальний у будь-якій позі)

    // Старий шар — лише там, де його не накрило скло: під склом він видний тільки розмитим
    if (edge > 0) {
        nvgSave(vg);
        nvgScissor(vg, 0, 0, std::min(edge, 1280.f), 720);
        warp(glass.games, oldPose(e), alpha * (1 - .5f * e), edge);
        nvgRestore(vg);
    }

    const float a = alpha * std::min(1.f, e * 2.2f);
    if (a > .01f && edge < 1280) {
        // Легка вуаль (під час польоту густіша) з м'яким лівим краєм, поверх — розмиті «Усі ігри»; шпалера видна
        const NVGcolor veil = nvgRGBA(8, 14, 22, Uint8((70 + 360 * e * (1 - e)) * a));
        nvgBeginPath(vg); nvgRect(vg, edge - 30, 0, 30, 720);
        nvgFillPaint(vg, nvgLinearGradient(vg, edge - 30, 0, edge, 0, nvgRGBA(8, 14, 22, 0), veil));
        nvgFill(vg);
        panePath(p);
        nvgFillColor(vg, veil); nvgFill(vg);
        nvgFillPaint(vg, nvgImagePattern(vg, 0, 0, 1280, 720, 0, glass.frost.id, .6f * a)); nvgFill(vg);
        if (glass.t < 1) {                                    // відблиск, що пробігає склом під час повороту
            const float at = 250 + 1100 * e;
            const NVGcolor lit = nvgRGBA(255, 255, 255, Uint8(30 * a)), none = nvgRGBA(255, 255, 255, 0);
            for (int side = 0; side < 2; side++) {
                nvgSave(vg);
                nvgScissor(vg, at - 90 + 90 * side, 0, 90, 720);
                panePath(p);
                nvgFillPaint(vg, nvgLinearGradient(vg, at - 90 + 90 * side, 0, at + 90 * side, 0, side ? lit : none, side ? none : lit));
                nvgFill(vg);
                nvgRestore(vg);
            }
        }
    }

    // Скло стоїть — звичайна жива сітка на своєму місці
    if (glass.t >= 1 && libTab == TabHb) drawLibGrid(TabHb, 0, alpha, true, dt);
    else if (a > .01f) warp(glass.brew, p, a);
    return true;
}
}
