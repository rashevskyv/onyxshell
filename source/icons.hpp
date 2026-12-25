#pragma once
// Значки onyxshell одним стилем (лінія з заокругленими кінцями, як у Switch 2) — векторні й спільні:
// лаунчер малює їх через nanovg, onyxoverlay — своїм рушієм. Опис — у сітці 24×24, центр (12, 12).
// Рушій дає «перо» (Pen); icons::draw перетворює координати сітки в екранні (центр, розмір) і кличе його.
#include <cmath>
#include <initializer_list>
#include <utility>

namespace icons {

enum Id { Album, Search, Controller, Settings, Homebrew, Power, Wifi, Bluetooth, Plane, Speaker, Sun, Moon, Restart, Kefir,
          Joycons, Person, Amiibo, HomeScreen, LibGames, LibHomebrew, LibLayout, Clock, Screen, Storage, History, Card, Developer, Backup, ChevronRight, ChevronDown, Battery, Star, COUNT };

constexpr float W = 2.4f;                 // товщина лінії в сітці 24×24

struct Pen {
    virtual ~Pen() = default;
    virtual void poly(const float* xy, int n, float w, bool closed) = 0;          // ламана, кінці й стики заокруглені
    virtual void arc(float cx, float cy, float r, float a0, float a1, float w) = 0; // дуга за годинниковою, кути в радіанах, a0 < a1
    virtual void dot(float cx, float cy, float r) = 0;                             // зафарбоване коло
    virtual void bar(float x0, float y0, float x1, float y1, float w) = 0;         // відрізок з рівними кінцями
    virtual void fill(const float* xy, int n) = 0;                                 // суцільний многокутник (може бути увігнутим)
    // кілька контурів разом; hole[i] — контур вирізає отвір (як fill-rule evenodd у SVG)
    virtual void fillPaths(const float* xy, const int* counts, const bool* hole, int nc) = 0;
};

// Контур із SVG як ламана (криві Безьє — короткими відрізками): оп-коди 0 M x y, 1 C c1x c1y c2x c2y x y, 2 L x y; -1 — кінець.
// Точки переводяться з координат SVG: x' = ox + x·k, y' = oy + y·k.
inline int svgPath(const float* d, float ox, float oy, float k, float* v, int cap) {
    int n = 0; float px = 0, py = 0;
    for (int i = 0; d[i] >= 0;) {
        const int op = int(d[i]);
        if (op == 0 || op == 2) { px = d[i + 1]; py = d[i + 2]; if (n + 2 <= cap) { v[n++] = ox + px * k; v[n++] = oy + py * k; } i += 3; }
        else {
            for (int s2 = 1; s2 <= 8 && n + 2 <= cap; s2++) {
                const float u = s2 / 8.f, m = 1 - u;
                const float x = m * m * m * px + 3 * m * m * u * d[i + 1] + 3 * m * u * u * d[i + 3] + u * u * u * d[i + 5];
                const float y = m * m * m * py + 3 * m * m * u * d[i + 2] + 3 * m * u * u * d[i + 4] + u * u * u * d[i + 6];
                v[n++] = ox + x * k; v[n++] = oy + y * k;
            }
            px = d[i + 5]; py = d[i + 6]; i += 7;
        }
    }
    return n / 2;
}

// Заокруглений прямокутник як многокутник (кути — по 6 відрізків); повертає кількість точок
inline int rrect(float x, float y, float w, float h, float r, float* v) {
    int n = 0;
    const float cxs[4] = { x + w - r, x + w - r, x + r, x + r }, cys[4] = { y + r, y + h - r, y + h - r, y + r };
    for (int c = 0; c < 4; c++)
        for (int i = 0; i <= 6; i++) {
            const float a = (-90 + c * 90 + i * 15) * float(M_PI) / 180;
            v[n++] = cxs[c] + r * std::cos(a); v[n++] = cys[c] + r * std::sin(a);
        }
    return n / 2;
}

// Прямокутник з окремими радіусами кутів (ліво-верх, право-верх, право-низ, ліво-низ; 0 — гострий кут)
inline int rrect4(float x, float y, float w, float h, float tl, float tr, float br, float bl, float* v) {
    int n = 0;
    const float r[4] = { tr, br, bl, tl }, cxs[4] = { x + w - tr, x + w - br, x + bl, x + tl }, cys[4] = { y + tr, y + h - br, y + h - bl, y + tl };
    for (int c = 0; c < 4; c++) {
        if (r[c] <= 0) { const float px[4] = { x + w, x + w, x, x }, py[4] = { y, y + h, y + h, y }; v[n++] = px[c]; v[n++] = py[c]; continue; }
        for (int i = 0; i <= 6; i++) { const float a = (-90 + c * 90 + i * 15) * float(M_PI) / 180; v[n++] = cxs[c] + r[c] * std::cos(a); v[n++] = cys[c] + r[c] * std::sin(a); }
    }
    return n / 2;
}
// Коло як многокутник (24 точки)
inline int circlePts(float cx, float cy, float r, float* v) {
    for (int i = 0; i < 24; i++) { const float a = i * 15 * float(M_PI) / 180; v[2 * i] = cx + r * std::cos(a); v[2 * i + 1] = cy + r * std::sin(a); }
    return 24;
}

// Батарея — за стоковим значком (SVG 54×32: рамка товщиною 4, «носик», заливка рівня 32×16). (x, y) — лівий верхній кут,
// h — висота; повертає ширину. Кольори задають пера: рамка й носик — frame, рівень — level, блискавка (зарядка) — boltEdge / bolt.
inline float battery(Pen& frame, Pen& level, Pen* bolt, Pen* boltEdge, float x, float y, float h, float pct) {
    const float k = h / 32;
    float v[2 * 32];
    frame.poly(v, rrect(x + 2 * k, y + 2 * k, 44 * k, 28 * k, 3 * k, v), 4 * k, true);
    {   // носик: прямий лівий край, заокруглені праві кути
        int n = 0; v[n++] = x + 48 * k; v[n++] = y + 10 * k;
        for (int i = 0; i <= 6; i++) { const float a = (-90 + i * 15) * float(M_PI) / 180; v[n++] = x + 52 * k + 2 * k * std::cos(a); v[n++] = y + 12 * k + 2 * k * std::sin(a); }
        for (int i = 0; i <= 6; i++) { const float a = (i * 15) * float(M_PI) / 180; v[n++] = x + 52 * k + 2 * k * std::cos(a); v[n++] = y + 20 * k + 2 * k * std::sin(a); }
        v[n++] = x + 48 * k; v[n++] = y + 22 * k;
        frame.fill(v, n / 2);
    }
    const float p = pct < 0 ? 0 : pct > 1 ? 1 : pct, lw = 32 * k * p;
    if (lw > .5f) level.fill(v, rrect(x + 8 * k, y + 8 * k, lw < 4 * k ? 4 * k : lw, 16 * k, 2 * k, v));
    if (bolt) {                                                    // блискавка по центру, з темною обвідкою
        static const float b[] = { 1.6f, -6.4f, -4.6f, .6f, -.6f, .6f, -1.8f, 6.4f, 4.6f, -.9f, .3f, -.9f };
        const float bx = x + 24 * k, by = y + 16 * k, s = k * 1.55f;
        float w2[12];
        if (boltEdge) { for (int i = 0; i < 6; i++) { w2[2 * i] = bx + b[2 * i] * s; w2[2 * i + 1] = by + b[2 * i + 1] * s; } boltEdge->poly(w2, 6, 3.2f * k, true); boltEdge->fill(w2, 6); }
        for (int i = 0; i < 6; i++) { w2[2 * i] = bx + b[2 * i] * s; w2[2 * i + 1] = by + b[2 * i + 1] * s; }
        bolt->fill(w2, 6);
    }
    return 54 * k;
}

// Bluetooth-навушники в рядку статусу: дуга й дві чашки
inline void headset(Pen& pen, float cx, float cy) {
    pen.arc(cx, cy + 2, 7.5f, 3.1415927f, 6.2831853f, 2.2f);
    for (const float x : { cx - 7.5f, cx + 7.5f }) { const float cup[] = { x, cy + 3.5f, x, cy + 7.5f }; pen.poly(cup, 2, 5, false); }
}

// Wi-Fi — за стоковим значком (SVG 45×32): три суцільні частини. part: 0 — нижній сектор, 1 — середня дуга, 2 — зовнішня.
// Рядок статусу малює частини окремо: світиться стільки, скільки рівнів сигналу.
inline void wifiPart(Pen& pen, int part, float cx, float cy, float size) {
    // контури: оп-коди 0 M x y, 1 C c1x c1y c2x c2y x y, 2 L x y
    static const float outer[] = { 0, 44.3912f, 11.9298f,
        1, 41.7311f, 8.25949f, 38.3744f, 5.28726f, 34.5607f, 3.22545f,   1, 30.747f, 1.16365f, 26.5706f, .0631683f, 22.3298f, .00264011f,
        1, 18.089f, -.057888f, 13.8885f, .923029f, 10.0284f, 2.87531f,    1, 6.16837f, 4.82759f, 2.744f, 7.70304f, 0, 11.2962f,
        2, 3.20248f, 14.3155f,
        1, 5.54632f, 11.2463f, 8.4713f, 8.79023f, 11.7684f, 7.12266f,     1, 15.0656f, 5.45509f, 18.6535f, 4.61722f, 22.2759f, 4.66893f,
        1, 25.8982f, 4.72063f, 29.4656f, 5.66062f, 32.7231f, 7.42174f,    1, 35.9806f, 9.18287f, 38.8478f, 11.7217f, 41.1199f, 14.8567f, -1 };
    static const float middle[] = { 0, 36.944f, 19.0959f,
        1, 35.1437f, 16.5436f, 32.8579f, 14.465f, 30.2501f, 13.009f,      1, 27.6423f, 11.553f, 24.7771f, 10.7556f, 21.8596f, 10.6737f,
        1, 18.942f, 10.5919f, 16.0442f, 11.2277f, 13.3737f, 12.5357f,     1, 10.7031f, 13.8436f, 8.32579f, 15.7914f, 6.41188f, 18.2395f,
        2, 9.33265f, 21.0585f,
        1, 10.8726f, 19.0887f, 12.7854f, 17.5215f, 14.9341f, 16.4692f,    1, 17.0829f, 15.4168f, 19.4144f, 14.9052f, 21.7619f, 14.971f,
        1, 24.1094f, 15.0369f, 26.4148f, 15.6785f, 28.513f, 16.85f,       1, 30.6112f, 18.0215f, 32.4504f, 19.694f, 33.8989f, 21.7476f, -1 };
    static const float wedge[] = { 0, 28.7481f, 24.4575f,
        1, 27.8567f, 23.467f, 26.7984f, 22.6813f, 25.6337f, 22.1453f,     1, 24.4689f, 21.6092f, 23.2206f, 21.3333f, 21.9599f, 21.3333f,
        1, 20.6992f, 21.3333f, 19.4508f, 21.6092f, 18.2861f, 22.1453f,    1, 17.1214f, 22.6813f, 16.0631f, 23.467f, 15.1717f, 24.4575f,
        2, 21.9599f, 32, -1 };
    const float* d = part == 0 ? wedge : part == 1 ? middle : outer;
    const float k = size / 24.f * 22.f / 45.f;                    // 45×32 у сітці 22 завширшки, по центру
    float v[2 * 96];
    pen.fill(v, svgPath(d, cx - 22.5f * k, cy - 16 * k, k, v, 2 * 96));
}

namespace detail {
struct T {                                 // сітка 24×24 → екран
    Pen& p; float cx, cy, k;
    float X(float x) const { return cx + (x - 12) * k; }
    float Y(float y) const { return cy + (y - 12) * k; }
    void poly(std::initializer_list<float> v, bool closed = false, float w = W) const {
        float b[64]; int n = 0;
        for (auto it = v.begin(); it != v.end() && n < 64; it += 2, n += 2) { b[n] = X(*it); b[n + 1] = Y(*(it + 1)); }
        p.poly(b, n / 2, w * k, closed);
    }
    void polyv(const float* v, int pts, bool closed = false, float w = W) const {
        float b[128]; for (int i = 0; i < pts && i < 64; i++) { b[2 * i] = X(v[2 * i]); b[2 * i + 1] = Y(v[2 * i + 1]); }
        p.poly(b, pts, w * k, closed);
    }
    void arc(float x, float y, float r, float d0, float d1, float w = W) const {   // кути в градусах
        p.arc(X(x), Y(y), r * k, d0 * float(M_PI) / 180, d1 * float(M_PI) / 180, w * k);
    }
    void ring(float x, float y, float r, float w = W) const { arc(x, y, r, 0, 360, w); }
    void dot(float x, float y, float r) const { p.dot(X(x), Y(y), r * k); }
    void bar(float x0, float y0, float x1, float y1, float w = W) const { p.bar(X(x0), Y(y0), X(x1), Y(y1), w * k); }
};
}  // namespace detail

// size — розмір значка на екрані (сторона квадрата сітки 24×24)
inline void draw(Pen& pen, Id id, float cx, float cy, float size) {
    const detail::T t{ pen, cx, cy, size / 24.f };
    switch (id) {
    case Album: {                          // Альбом — за стоковим значком (SVG 57×42, лінія 5): рамка й «гори» з двох арок
        static const float frame[] = { 0, 47.5f, 2.5f, 2, 7.5f, 2.5f, 1, 4.73858f, 2.5f, 2.5f, 4.73858f, 2.5f, 7.5f, 2, 2.5f, 34.5f,
            1, 2.5f, 37.2614f, 4.73858f, 39.5f, 7.5f, 39.5f, 2, 49.5f, 39.5f, 1, 52.2614f, 39.5f, 54.5f, 37.2614f, 54.5f, 34.5f,
            2, 54.5f, 7.5f, 1, 54.5f, 4.73858f, 52.2614f, 2.5f, 49.5f, 2.5f, 2, 48, 2.5f, -1 };
        static const float hills[] = { 0, 14.5f, 37.5f, 2, 14.5f, 20.5f, 1, 14.5f, 16.634f, 17.634f, 13.5f, 21.5f, 13.5f,
            1, 25.366f, 13.5f, 28.5f, 16.634f, 28.5f, 20.5f, 2, 28.5f, 30, 1, 28.5f, 25.8579f, 31.8579f, 22.5f, 36, 22.5f,
            1, 40.1421f, 22.5f, 43.5f, 25.8579f, 43.5f, 30, 2, 43.5f, 37.5f, -1 };
        const float k = size / 24.f * 22.f / 57.f;                // 57×42 у сітці 22 завширшки, по центру
        float v[2 * 96];
        int n = svgPath(frame, cx - 28.5f * k, cy - 21 * k, k, v, 2 * 96); pen.poly(v, n, 5 * k, true);
        n = svgPath(hills, cx - 28.5f * k, cy - 21 * k, k, v, 2 * 96);     pen.poly(v, n, 5 * k, false);
        break;
    }
    case Search:
        t.ring(10.5f, 10.5f, 6); t.poly({ 15, 15, 20, 20 });
        break;
    case Controller: {                     // Joy-Con у стилі значка «Оболонки» (сітка 36): рамка 2,88 заокругленим боком донизу, нахил 45°,
                                           // кнопки сіткою 2×2 (при нахилі — ромб) і стік; розміри підібрано, щоб і на 24 px кнопки не зливались
        const float q = size / 36.f, cs = std::cos(float(M_PI) / 4), sn = std::sin(float(M_PI) / 4);
        float v[2 * 200]; int counts[7]; bool hole[7] = { false, true, false, false, false, false, false }; int n = 0;
        auto add = [&](int c, int pts) { counts[c] = pts; n += pts; };
        add(0, rrect4(0, 0, 17.2f, 35.67f, 0, 9.15f, 9.15f, 0, v + n * 2));                  // рамка: зовнішній контур
        add(1, rrect4(2.87f, 2.88f, 11.45f, 29.92f, 0, 6.27f, 6.27f, 0, v + n * 2));         //        отвір
        const float bx[4] = { 5.9f, 10.7f, 5.9f, 10.7f }, by[4] = { 9.8f, 9.8f, 14.6f, 14.6f };
        for (int b = 0; b < 4; b++) add(2 + b, circlePts(bx[b], by[b], 1.65f, v + n * 2));  // кнопки
        add(6, circlePts(8.3f, 25, 3.2f, v + n * 2));                                       // стік
        for (int i = 0; i < n; i++) {                                                        // центр фігури → центр значка, масштаб 0,9, нахил 45°
            const float x = (v[2 * i] - 8.6f) * .9f, y = (v[2 * i + 1] - 17.83f) * .9f;
            v[2 * i] = cx + (x * cs - y * sn) * q; v[2 * i + 1] = cy + (x * sn + y * cs) * q;
        }
        pen.fillPaths(v, counts, hole, 7);
        break;
    }
    case Settings:                         // порожнє кільце й вісім коротких променів з рівними кінцями (шестірня Switch 2)
        t.ring(12, 12, 7, W * .85f);
        for (int i = 0; i < 8; i++) {
            const float a = (i * 45 - 90) * float(M_PI) / 180;
            t.bar(12 + 7 * std::cos(a), 12 + 7 * std::sin(a), 12 + 10.2f * std::cos(a), 12 + 10.2f * std::sin(a), W * .85f);
        }
        break;
    case Homebrew:
        t.poly({ 5, 7.5f, 10, 12, 5, 16.5f }); t.poly({ 13, 17, 19, 17 });
        break;
    case Battery:
        t.poly({3,7,19,7,19,17,3,17,3,7}); t.poly({22,10.5f,22,13.5f}); t.poly({6.5f,10.5f,6.5f,13.5f}); t.poly({10,10.5f,10,13.5f}); break;
    case Power:
        t.arc(12, 12.8f, 7.6f, -55, 235); t.poly({ 12, 3.6f, 12, 11 });
        break;
    case Clock:
        t.arc(12,12,9,0,360); t.poly({12,6,12,12,16,14}); break;
    case Screen:
        t.poly({3,4,21,4,21,17,3,17,3,4}); t.poly({8,21,16,21}); break;
    case Storage:
        t.poly({3,14,6,5,18,5,21,14,21,19,3,19,3,14,21,14}); break;
    case Backup:                           // коробка архіву: кришка, скринька, ручка
        t.poly({3,4.5f,21,4.5f,21,9.5f,3,9.5f,3,4.5f}); t.poly({5,9.5f,5,20,19,20,19,9.5f}); t.poly({10,14,14,14}); break;
    case History:
        t.arc(12,12,9,-135,164); t.poly({3,3,3,9,9,9}); t.poly({12,7,12,12,16,15}); break;
    case ChevronDown:
    case ChevronRight: {
        // SVG path M9 5 L16 12 L9 19
        static constexpr float path[] = {0,9,5, 2,16,12, 2,9,19, -1};
        static constexpr float down[] = {0,5,9, 2,12,16, 2,19,9, -1};
        float pts[6];
        const float scale = size / 24.f;
        pen.poly(pts, svgPath(id == ChevronRight ? path : down,cx-12*scale,cy-12*scale,scale,pts,6), 2.4f*scale,false);
        break;
    }
    case Developer:
        t.poly({7,7,2,12,7,17}); t.poly({14,4,10,20}); t.poly({17,7,22,12,17,17}); break;
    case Card:
        t.poly({5,3,16,3,20,7,20,21,5,21,5,3});
        for (float x : {9.f, 12.f, 15.f}) t.poly({x,15,x,18});
        break;
    case Star: {                           // закріплене: суцільна п'ятикутна зірка
        float v[20];
        for (int i = 0; i < 10; i++) {
            const float a = (i * 36 - 90) * float(M_PI) / 180, r = (i & 1 ? 4.6f : 10.5f) * size / 24;
            v[2 * i] = cx + r * std::cos(a); v[2 * i + 1] = cy + r * std::sin(a);
        }
        pen.fill(v, 10);
        break;
    }
    case Wifi:
        for (int p = 0; p < 3; p++) wifiPart(pen, p, cx, cy, size);
        break;
    case Bluetooth:
        t.poly({ 6.5f, 7.5f, 17, 16.5f, 12, 21, 12, 3, 17, 7.5f, 6.5f, 16.5f });
        break;
    case Plane:                            // як у статус-барі: фюзеляж, крила й хвіст однією товщиною лінії
        t.poly({ 12, 2.5f, 12, 18.5f });
        t.poly({ 2, 14.5f, 12, 8.5f, 22, 14.5f });
        t.poly({ 7.5f, 21.5f, 12, 18.f, 16.5f, 21.5f });
        break;
    case Speaker:
        t.poly({ 3.5f, 9.5f, 7, 9.5f, 11.5f, 5.5f, 11.5f, 18.5f, 7, 14.5f, 3.5f, 14.5f }, true);
        t.arc(12, 12, 4.4f, -40, 40); t.arc(12, 12, 8, -45, 45);
        break;
    case Sun:
        t.ring(12, 12, 4);
        for (int i = 0; i < 8; i++) {
            const float a = i * 45 * float(M_PI) / 180;
            t.poly({ 12 + 7 * std::cos(a), 12 + 7 * std::sin(a), 12 + 9.2f * std::cos(a), 12 + 9.2f * std::sin(a) });
        }
        break;
    case Moon: {                           // серп: дуга великого кола поза вирізом і дуга кола-вирізу всередині
        const float x1 = 12, y1 = 12, r1 = 8.4f, x2 = 16.6f, y2 = 7.6f, r2 = 6.6f;
        const float dx = x2 - x1, dy = y2 - y1, d = std::sqrt(dx * dx + dy * dy);
        const float a = (r1 * r1 - r2 * r2 + d * d) / (2 * d), h = std::sqrt(std::fmax(0.f, r1 * r1 - a * a));
        const float mx = x1 + a * dx / d, my = y1 + a * dy / d;
        const float px = mx - h * dy / d, py = my + h * dx / d, qx = mx + h * dy / d, qy = my - h * dx / d;   // точки перетину
        float v[2 * 60]; int n = 0;
        float a0 = std::atan2(py - y1, px - x1), a1 = std::atan2(qy - y1, qx - x1);
        while (a1 <= a0) a1 += 2 * float(M_PI);                       // від p до q за годинниковою — довгою дугою поза вирізом
        for (int i = 0; i <= 36; i++) { const float t2 = a0 + (a1 - a0) * i / 36; v[n++] = x1 + r1 * std::cos(t2); v[n++] = y1 + r1 * std::sin(t2); }
        float b0 = std::atan2(qy - y2, qx - x2), b1 = std::atan2(py - y2, px - x2);
        while (b1 >= b0) b1 -= 2 * float(M_PI);                       // назад від q до p проти годинникової — короткою дугою всередині
        for (int i = 1; i < 22; i++) { const float t2 = b0 + (b1 - b0) * i / 22; v[n++] = x2 + r2 * std::cos(t2); v[n++] = y2 + r2 * std::sin(t2); }
        t.polyv(v, n / 2, true);
        break;
    }
    case Restart: {                        // дуга майже по колу, розрив угорі, стрілка на кінці дивиться за годинниковою (↻)
        t.arc(12, 12.5f, 7.6f, -40, 258);
        const float e = 258 * float(M_PI) / 180, nx = std::cos(e), ny = std::sin(e);
        const float tx = -ny, ty = nx;                                 // дотична за годинниковою
        const float ex = 12 + 7.6f * nx + tx * 1.6f, ey = 12.5f + 7.6f * ny + ty * 1.6f;   // вістря трохи попереду кінця дуги
        t.poly({ ex - tx * 3.6f + nx * 3.2f, ey - ty * 3.6f + ny * 3.2f, ex, ey, ex - tx * 3.6f - nx * 3.2f, ey - ty * 3.6f - ny * 3.2f });
        break;
    }
    case Joycons: {                        // пара Joy-Con (розділ «Оболонка»), сітка SVG 36×36: лівий — рамка 2,88 зі стіком, правий — суцільний з кнопкою-отвором
        const float k = size / 24.f * 21.f / 36.f, ox = cx - 18 * k, oy = cy - 18 * k;
        float v[2 * 160]; int counts[5]; bool hole[5] = { false, true, false, false, true }; int n = 0;
        auto add = [&](int c, int pts) { counts[c] = pts; n += pts; };
        add(0, rrect4(ox, oy, 17.2f * k, 35.67f * k, 9.15f * k, 0, 0, 9.15f * k, v + n * 2));                          // лівий: зовнішній контур
        add(1, rrect4(ox + 2.88f * k, oy + 2.88f * k, 11.45f * k, 29.92f * k, 6.27f * k, 0, 0, 6.27f * k, v + n * 2));  //        отвір рамки
        add(2, circlePts(ox + 8.91f * k, oy + 10.7f * k, 3.35f * k, v + n * 2));                                         // стік
        add(3, rrect4(ox + 20.77f * k, oy, 14.9f * k, 35.67f * k, 0, 9.15f * k, 9.15f * k, 0, v + n * 2));            // правий
        add(4, circlePts(ox + 27.83f * k, oy + 19.64f * k, 3.6f * k, v + n * 2));                                        // кнопка (отвір)
        pen.fillPaths(v, counts, hole, 5);
        break;
    }
    case Person:                           // профіль: голова й плечі
        t.ring(12, 8.4f, 4.1f);
        t.arc(12, 21.5f, 7.6f, 180, 360);
        break;
    case Amiibo:                           // amiibo: подвійне кільце (мітка NFC)
        t.ring(12, 12, 8.6f); t.ring(12, 12, 3.6f);
        break;
    case HomeScreen: {                     // HOME-меню: екран і ряд плиток, середня — вибрана
        float v[2 * 32]; int n = rrect(t.X(2.6f), t.Y(4.6f), 18.8f * t.k, 14.8f * t.k, 3 * t.k, v);
        pen.poly(v, n, 2.2f * t.k, true);
        n = rrect(t.X(5.6f), t.Y(10.6f), 3.4f * t.k, 3.4f * t.k, .9f * t.k, v); pen.fill(v, n);
        n = rrect(t.X(10.1f), t.Y(9.8f), 4.6f * t.k, 4.6f * t.k, 1.1f * t.k, v); pen.fill(v, n);
        n = rrect(t.X(15.8f), t.Y(10.6f), 3.4f * t.k, 3.4f * t.k, .9f * t.k, v); pen.fill(v, n);
        break;
    }
    case LibGames: {                       // вкладка «Ігри»: два Joy-Con, обидва нахилені вліво; на лівому хрестовина, на правому стік угорі
        const float ang = -14 * float(M_PI) / 180, c = std::cos(ang), sn = std::sin(ang), w = 2.2f * t.k, wd = 1.6f * t.k;
        for (int side = 0; side < 2; side++) {
            const float ox = side ? 17.1f : 6.9f, oy = 12;          // вісь повороту — центр половинки
            auto R = [&](float x, float y, float& X, float& Y) {    // сітка → поворот → екран
                const float dx = x - ox, dy = y - oy;
                X = t.X(ox + dx * c - dy * sn); Y = t.Y(oy + dx * sn + dy * c);
            };
            float v[2 * 32];
            const int n = side ? rrect4(13.6f, 3.4f, 7, 17.2f, 0, 4.2f, 4.2f, 0, v) : rrect4(3.4f, 3.4f, 7, 17.2f, 4.2f, 0, 0, 4.2f, v);
            for (int i = 0; i < n; i++) R(v[2 * i], v[2 * i + 1], v[2 * i], v[2 * i + 1]);
            pen.poly(v, n, w, true);
            if (!side) {                                            // хрестовина
                float a[4], b[4];
                R(6.9f, 11.2f, a[0], a[1]); R(6.9f, 15.2f, a[2], a[3]); pen.poly(a, 2, wd, false);
                R(4.9f, 13.2f, b[0], b[1]); R(8.9f, 13.2f, b[2], b[3]); pen.poly(b, 2, wd, false);
            } else {                                                // стік — кільце
                float x, y; R(17.1f, 8.4f, x, y);
                pen.arc(x, y, 1.6f * t.k, 0, 2 * float(M_PI), wd);
            }
        }
        break;
    }
    case LibHomebrew: {                    // вкладка «Homebrew»: плитка програми (відкрита справа) і гайковий ключ на куті
        t.poly({ 12.4f, 3.4f, 6.6f, 3.4f }, false, 2.2f); t.arc(6.6f, 6.6f, 3.2f, 180, 270, 2.2f);
        t.poly({ 3.4f, 6.6f, 3.4f, 17.4f }, false, 2.2f); t.arc(6.6f, 17.4f, 3.2f, 90, 180, 2.2f);
        t.poly({ 6.6f, 20.6f, 10, 20.6f }, false, 2.2f); t.poly({ 3.4f, 9, 12, 9 }, false, 2.2f);
        // гайковий ключ: контур (голова з пащею вгору-вправо, ручка вниз-вліво)
        static const float wr[] = { 20.20f, 12.60f, 20.36f, 13.33f, 20.35f, 14.09f, 20.18f, 14.82f, 19.85f, 15.49f, 19.38f, 16.08f, 18.79f, 16.55f, 18.12f, 16.88f, 17.39f, 17.05f, 16.63f, 17.06f, 15.90f, 16.90f, 12.60f, 20.20f, 11.95f, 20.48f, 11.24f, 20.43f, 10.64f, 20.06f, 10.27f, 19.46f, 10.22f, 18.75f, 10.50f, 18.10f, 13.80f, 14.80f, 13.64f, 14.07f, 13.65f, 13.31f, 13.82f, 12.58f, 14.15f, 11.91f, 14.62f, 11.32f, 15.21f, 10.85f, 15.88f, 10.52f, 16.61f, 10.35f, 17.37f, 10.34f, 18.10f, 10.50f, 16.40f, 12.20f, 16.80f, 13.90f, 18.50f, 14.30f };
        t.polyv(wr, int(sizeof wr / sizeof wr[0]) / 2, true, 2.2f);
        break;
    }
    case LibLayout: {                      // розділ «Бібліотека»: дві картки, задня виглядає з-під передньої зліва знизу
        float v[2 * 32];
        const int n = rrect(t.X(6.6f), t.Y(3), 13.8f * t.k, 12.6f * t.k, 2.7f * t.k, v);
        pen.poly(v, n, 2.2f * t.k, true);
        t.poly({ 16.8f, 16.4f, 16.8f, 18.3f }, false, 2.2f); t.arc(14.1f, 18.3f, 2.7f, 0, 90, 2.2f);
        t.poly({ 14.1f, 21, 5.7f, 21 }, false, 2.2f); t.arc(5.7f, 18.3f, 2.7f, 90, 180, 2.2f);
        t.poly({ 3, 18.3f, 3, 11.1f }, false, 2.2f); t.arc(5.7f, 11.1f, 2.7f, 180, 270, 2.2f);
        t.poly({ 5.7f, 8.4f, 6.6f, 8.4f }, false, 2.2f);
        break;
    }
    case Kefir:                            // літера K (Kefir Hub замість hbmenu)
        t.poly({ 7, 4, 7, 20 }); t.poly({ 17.5f, 4, 7.6f, 13.2f }); t.poly({ 10.6f, 10.6f, 17.5f, 20 });
        break;
    default: break;
    }
}

}  // namespace icons
