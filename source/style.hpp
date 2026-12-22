#pragma once
#include <cmath>
// Дизайн-код onyxshell і onyxoverlay: спільні розміри, щоб усе виглядало однаково.
//
// Радіуси кутів — лише чотири варіанти:
//   R_S    = 12  — елементи всередині: картки, рядки, кнопки-плитки, обкладинки ігор, значки в картках
//   R_M    = 20  — поверхні: панель керування, панель оверлея, обкладинка у вікні
//   R_L    = 28  — вікна (діалоги) поверх усього
//   pill(h)      — висота / 2: перемикачі, доріжки повзунків, кнопки-«пігулки», аватари, кола
// Рамка фокуса має радіус елемента + свій відступ і товщину FOCUS_W (однакова всюди).
// Дрібні піктограми (батарея, Joy-Con, хрестик) малюються своїми розмірами — це не поверхні.
// Текст головного екрана — три рівні: 22 — назва вибраної гри в одному ряду; 18 — вкладки, годинник, назва в сітці,
// написи порожньої вкладки; 15 — підказки, «Грає», «острів», L / R. Літери в кружечках кнопок (12–13) — це значки.
// Кольори — як у темній темі Switch 2: нейтральні сірі без градієнтів, однакові в оболонці й в оверлеї.
//   BG       — екран чи панель (налаштування, панель оверлея); ROW — рядок / картка на ньому, ROW_HI — натиснута кнопка
//   DIALOG   — вікно поверх усього; DIALOG_HI — натиснута кнопка у вікні; SEP / SEP_DIALOG — тонкі розділювачі
//   TRACK    — доріжка повзунка чи вимкнений перемикач; INK, INK2, INK3 — текст і значки (головне, другорядне, підказки)
namespace style {
constexpr unsigned C_BG = 0x282828, C_ROW = 0x383838, C_ROW_HI = 0x4a4a4a, C_DIALOG = 0x2f2f2f, C_DIALOG_HI = 0x3d3d3d;
constexpr unsigned C_SEP = 0x343434, C_SEP_DIALOG = 0x474747, C_TRACK = 0x5a5a5a;
constexpr unsigned C_INK = 0xf2f2f2, C_INK2 = 0xbdbdbd, C_INK3 = 0x8c8c8c, C_INK_DARK = 0x1c1c1c;
// Рядок статусу (годинник, Wi-Fi, відсоток, батарея) — однаковий у лаунчері, на екрані блокування й в оверлеї
constexpr unsigned C_BAT_LOW = 0xe5534b, C_BAT_CHARGE = 0x5ccf5a, C_ICON_DIM = 0x4a4743;
constexpr float R_S = 12, R_M = 20, R_L = 28;
constexpr float FOCUS_W = 4;
// Рамка фокуса — колесо кольорів, як на Switch 2: ті самі кольори й рух, що в Ultrahand і Kefir Hub (або один колір із налаштувань).
// Чотири опори через чверть кола (синій, крижаний, барвінковий, рожевий), оберт за годинниковою стрілкою за 6 с;
// крижаний і рожевий пульсують чотири рази за оберт. Однаково в оболонці й оверлеї.
struct Wheel {
    struct C { float r, g, b; };                              // 0–255
    C c[4]; float rot;
    static C lerp(C a, C b, float t) { return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
    // one — свій колір рамки (0xRRGGBB): ті самі опори, але з його світлішого й темнішого відтінків; −1 — кольори Switch 2
    explicit Wheel(double seconds, int one = -1) : rot(float(std::fmod(seconds, 6.0) / 6.0)) {
        if (one >= 0) {
            const C b{ float(one >> 16 & 255), float(one >> 8 & 255), float(one & 255) };
            c[0] = b; c[1] = c[3] = lerp(b, { 255, 255, 255 }, .55f); c[2] = lerp(b, { 0, 0, 0 }, .25f);
            return;
        }
        auto pulse = [this](float lag) { return (std::cos(6.2831853f * (4 * rot - lag)) + 1) / 2; };
        c[0] = { 0x00, 0x66, 0xff };
        c[1] = lerp({ 0xee, 0xff, 0xff }, { 0xaa, 0xee, 0xff }, pulse(0));
        c[2] = { 0x88, 0x77, 0xff };
        c[3] = lerp({ 0xff, 0xdd, 0xdd }, { 0xff, 0xbb, 0xbb }, pulse(.2f));
    }
    // Місце на рамці 0–1 за годинниковою стрілкою від лівого верхнього кута; u, v — точка відносно центра (−1…1): кожна сторона — чверть
    static float pos(float u, float v) {
        const float au = std::fabs(u), av = std::fabs(v);
        if (av >= au) return av < 1e-6f ? 0 : v < 0 ? (u / av + 1) / 8 : .5f + (1 - u / av) / 8;
        return u > 0 ? .25f + (v / au + 1) / 8 : .75f + (1 - v / au) / 8;
    }
    C at(float s) const {
        s -= rot; s = (s - std::floor(s)) * 4;
        const int i = int(s) & 3;
        return lerp(c[(i + 3) & 3], c[i], s - std::floor(s));
    }
};
constexpr float pill(float h) { return h / 2; }
}
