// Малювання поверх NanoVG: текст, фігури, картинки. Сам графічний шар (deko3d) — gfx.cpp.
#include "gfx_impl.hpp"
#include "langs.hpp"
#include <switch.h>
#include <SDL_image.h>
#include <unordered_map>
#include <algorithm>
#include <string>
#include <vector>
#include <cmath>
#include <cstring>

namespace gfx {

static int fonts[3] = { -1, -1, -1 };                  // Regular, Medium, Semi — шрифти NanoVG
static int cjk[langs::CJK_N] = { -1, -1, -1, -1, -1 };     // системні, номер — PlSharedFontType

bool loadFonts() {
    fonts[Regular] = nvgCreateFont(vg, "regular", NXS_RES "fonts/Onest-Regular.ttf");
    fonts[Medium]  = nvgCreateFont(vg, "medium",  NXS_RES "fonts/Onest-Medium.ttf");
    fonts[Semi]    = nvgCreateFont(vg, "semi",    NXS_RES "fonts/Onest-SemiBold.ttf");
    // Ієрогліфів у Onest немає: їх беремо із системних шрифтів. Вони в спільній пам'яті системи, копії не робимо.
    if (R_SUCCEEDED(plInitialize(PlServiceType_User)))
        for (int i = 0; i < langs::CJK_N; i++) {
            PlFontData d;
            char n[8]; snprintf(n, sizeof n, "cjk%d", i);
            if (R_SUCCEEDED(plGetSharedFontByType(&d, PlSharedFontType(i)))) cjk[i] = nvgCreateFontMem(vg, n, (unsigned char*)d.address, int(d.size), 0);
        }
    cjkFonts(0);
    return fonts[Regular] >= 0;
}

void cjkFonts(int lang) {
    for (int f : fonts) {
        if (f < 0) continue;
        nvgResetFallbackFontsId(vg, f);                        // забуває й намальовані літери: у новій мові знак може бути з іншого шрифту
        for (int k = 0; k < langs::CJK_N; k++) if (const int c = cjk[langs::cjkOrder(lang)[k]]; c >= 0) nvgAddFallbackFontId(vg, f, c);
    }
}

// ---------- текст ----------
static void setFont(int size, Weight w) {
    nvgFontFaceId(vg, fonts[w] >= 0 ? fonts[w] : fonts[Regular]);
    nvgFontSize(vg, float(size));
}

int textWidth(const std::string& s, int size, Weight w) {
    if (s.empty()) return 0;
    setFont(size, w);
    return int(std::ceil(nvgTextBounds(vg, 0, 0, s.c_str(), nullptr, nullptr)));
}

static std::string ellipsizeRaw(const std::string& s, int size, Weight w, int maxw) {
    if (maxw <= 0 || textWidth(s, size, w) <= maxw) return s;
    // Найдовший початок, що вміщається разом із трикрапкою: двійковий пошук за межами символів UTF-8
    std::vector<size_t> ends;
    for (size_t i = 1; i < s.size(); i++) if ((Uint8(s[i]) & 0xC0) != 0x80) ends.push_back(i);
    auto cut = [&](size_t end) { while (end > 0 && s[end - 1] == ' ') end--; return s.substr(0, end) + "…"; };
    size_t lo = 0, hi = ends.size();                          // lo початків точно вміщаються
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        if (textWidth(cut(ends[mid - 1]), size, w) <= maxw) lo = mid; else hi = mid - 1;
    }
    return lo ? cut(ends[lo - 1]) : "…";
}

// Кінець шматка, який не можна розривати, починаючи з i: слово до пробілу або один японський чи китайський знак
// разом із розділовим знаком після нього (рядок не починається з «。»). Корейська ділиться пробілами, як і решта.
static size_t unitEnd(const std::string& s, size_t i) {
    auto cpAt = [&](size_t p, size_t& next) {
        const Uint8 c = Uint8(s[p]);
        const int n = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        next = std::min(p + n, s.size());
        Uint32 v = c & (0xFF >> (n > 1 ? n + 1 : 0));
        for (size_t k = p + 1; k < next; k++) v = v << 6 | (Uint8(s[k]) & 0x3F);
        return v;
    };
    auto han = [](Uint32 c) { return (c >= 0x2E80 && c < 0xA000) || (c >= 0xFF00 && c < 0xFFF0); };
    auto in = [](Uint32 c, const char32_t* set) { for (; *set; set++) if (c == *set) return true; return false; };
    size_t next = i;
    bool word = false, latin = true;                          // word — уже є що залишити на рядку; latin — слово ще триває
    while (i < s.size() && s[i] != ' ') {
        const Uint32 c = cpAt(i, next);
        if (word && !in(c, U"、。，．：；！？）」』】》〉ー…") && (han(c) || !latin)) break;
        word = !in(c, U"（「『【《〈");
        if (han(c) && word) latin = false;
        i = next;
    }
    return i;
}

// Підписи з обмеженням ширини малюються щокадру: результат запам'ятовуємо (рядок, розмір, вага, ширина → що малювати),
// щоб не міряти текст 60 разів на секунду. Кеш невеликий і просто очищається, коли розростається.
std::string ellipsize(const std::string& s, int size, Weight w, int maxw) {
    if (maxw <= 0) return s;
    static std::unordered_map<std::string, std::string> cache;
    std::string key = s;
    key += '\x1f'; key += char(size); key += char(int(w)); key += std::to_string(maxw);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    if (cache.size() > 1024) cache.clear();
    return cache.emplace(std::move(key), ellipsizeRaw(s, size, w, maxw)).first->second;
}

// Вікна переносять свій текст щокадру, тож результат теж запам'ятовуємо
std::vector<std::string> wrap(const std::string& s, int size, Weight w, int maxw, int maxLines) {
    if (s.empty()) return {};
    static std::unordered_map<std::string, std::vector<std::string>> cache;
    std::string key = s;
    key += '\x1f'; key += char(size); key += char(int(w)); key += std::to_string(maxw) + "/" + std::to_string(maxLines);
    if (const auto it = cache.find(key); it != cache.end()) return it->second;
    std::vector<std::string> out;
    size_t start = 0, end = 0;                                // рядок — s[start, end)
    for (size_t b = 0; b < s.size();) {
        if (s[b] == ' ') { b++; continue; }
        const size_t e = unitEnd(s, b);
        if (end > start && textWidth(s.substr(start, e - start), size, w) > maxw) {
            if (maxLines && int(out.size()) == maxLines - 1) { end = s.size(); break; }
            out.push_back(s.substr(start, end - start));
            start = b;
        } else if (end == 0) start = b;
        end = b = e;
    }
    if (end > start) out.push_back(ellipsizeRaw(s.substr(start, end - start), size, w, maxLines ? maxw : 0));
    if (cache.size() > 256) cache.clear();
    return cache.emplace(std::move(key), std::move(out)).first->second;
}

void text(const std::string& s0, int size, Weight w, float x, float y, Color c, Align a, int maxw) {
    if (s0.empty() || c.a == 0) return;
    const std::string s = maxw > 0 ? ellipsize(s0, size, w, maxw) : s0;
    setFont(size, w);
    int al = NVG_ALIGN_TOP | (a == Center ? NVG_ALIGN_CENTER : a == Right ? NVG_ALIGN_RIGHT : NVG_ALIGN_LEFT);
    nvgTextAlign(vg, al);
    nvgFillColor(vg, C(c));
    nvgText(vg, std::round(x), std::round(y), s.c_str(), nullptr);
}

// Текст, вирівняний по вертикалі за центром великих літер (cap height Onest = 0.707 em),
// а не за верхом рядка — тоді підписи стоять рівно по центру іконок і кнопок.
void textMid(const std::string& s0, int size, Weight w, float x, float cy, Color c, Align a, int maxw) {
    if (s0.empty() || c.a == 0) return;
    const std::string s = maxw > 0 ? ellipsize(s0, size, w, maxw) : s0;
    setFont(size, w);
    nvgTextAlign(vg, NVG_ALIGN_BASELINE | (a == Center ? NVG_ALIGN_CENTER : a == Right ? NVG_ALIGN_RIGHT : NVG_ALIGN_LEFT));
    nvgFillColor(vg, C(c));
    nvgText(vg, std::round(x), std::round(cy + size * 0.3535f), s.c_str(), nullptr);
}

// Центр за висотою великих літер (0.707 em в Onest): межі рядка NanoVG включають простір під хвостики,
// тому центрування за ними піднімало літеру вище кружка.
void textCentered(const std::string& s, int size, Weight w, float cx, float cy, Color c) {
    // перевірено на знімку з консолі: за висотою великих літер гліф стає по центру з точністю до пів пікселя
    textMid(s, size, w, cx, cy, c, Center, 0);
}

// Літера рівно по центру (кнопки-підказки). fontstash округлює місце гліфа вниз (floorf), тому дрібна літера стояла до пікселя
// лівіше й нижче центру. Тут гліф малюємо з цілої точки 0,0, а дробовий зсув робить матриця: вона нічого не округлює.
void letterCentered(const std::string& s, int size, Weight w, float cx, float cy, Color c) {
    setFont(size, w);
    nvgTextAlign(vg, NVG_ALIGN_BASELINE | NVG_ALIGN_LEFT);
    nvgFillColor(vg, C(c));
    nvgSave(vg);
    nvgTranslate(vg, cx - nvgTextBounds(vg, 0, 0, s.c_str(), nullptr, nullptr) / 2, cy + size * 0.3535f);
    nvgText(vg, 0, 0, s.c_str(), nullptr);
    nvgRestore(vg);
}

// ---------- фігури ----------
void fillRect(float x, float y, float w, float h, Color c) {
    if (w <= 0 || h <= 0 || c.a == 0) return;
    nvgBeginPath(vg); nvgRect(vg, x, y, w, h); nvgFillColor(vg, C(c)); nvgFill(vg);
}

void fillRound(float x, float y, float w, float h, float r, Color c) {
    if (w <= 0 || h <= 0 || c.a == 0) return;
    nvgBeginPath(vg); nvgRoundedRect(vg, x, y, w, h, std::min(r, std::min(w, h) / 2)); nvgFillColor(vg, C(c)); nvgFill(vg);
}

void strokeRound(float x, float y, float w, float h, float r, float t, Color c) {
    if (w <= 0 || h <= 0 || c.a == 0) return;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x + t / 2, y + t / 2, w - t, h - t, std::max(0.f, std::min(r - t / 2, std::min(w - t, h - t) / 2)));
    nvgStrokeWidth(vg, t); nvgStrokeColor(vg, C(c)); nvgStroke(vg);
}

void fillCircle(float cx, float cy, float r, Color c) {
    if (c.a == 0) return;
    nvgBeginPath(vg); nvgCircle(vg, cx, cy, r); nvgFillColor(vg, C(c)); nvgFill(vg);
}

void strokeCircle(float cx, float cy, float r, float t, Color c) {
    if (c.a == 0) return;
    nvgBeginPath(vg); nvgCircle(vg, cx, cy, r - t / 2); nvgStrokeWidth(vg, t); nvgStrokeColor(vg, C(c)); nvgStroke(vg);
}

void line(float x1, float y1, float x2, float y2, float t, Color c) {
    nvgBeginPath(vg); nvgMoveTo(vg, x1, y1); nvgLineTo(vg, x2, y2);
    nvgLineCap(vg, NVG_ROUND); nvgStrokeWidth(vg, t); nvgStrokeColor(vg, C(c)); nvgStroke(vg);
}

void polyline(const float* xy, int n, float t, Color c) {
    if (n < 2) return;
    nvgBeginPath(vg); nvgMoveTo(vg, xy[0], xy[1]);
    for (int i = 1; i < n; i++) nvgLineTo(vg, xy[2 * i], xy[2 * i + 1]);
    nvgLineJoin(vg, NVG_ROUND); nvgStrokeWidth(vg, t); nvgStrokeColor(vg, C(c)); nvgStroke(vg);
}

void polygon(const float* xy, int n, Color c) {
    if (n < 3) return;
    nvgBeginPath(vg); nvgMoveTo(vg, xy[0], xy[1]);
    for (int i = 1; i < n; i++) nvgLineTo(vg, xy[2 * i], xy[2 * i + 1]);
    nvgClosePath(vg); nvgFillColor(vg, C(c)); nvgFill(vg);
}

void radial(float cx, float cy, float r, Color inner, bool additive) {
    if (additive) nvgGlobalCompositeOperation(vg, NVG_LIGHTER);
    Color outer = inner; outer.a = 0;
    NVGpaint p = nvgRadialGradient(vg, cx, cy, 0, r, C(inner), C(outer));
    nvgBeginPath(vg); nvgCircle(vg, cx, cy, r); nvgFillPaint(vg, p); nvgFill(vg);
    if (additive) nvgGlobalCompositeOperation(vg, NVG_SOURCE_OVER);
}

void scissor(float x, float y, float w, float h) { nvgScissor(vg, x, y, w, h); }
void resetScissor() { nvgResetScissor(vg); }

// ---------- картинки ----------
Image imageRGBA(int w, int h, const uint8_t* rgba, bool nearest) {
    Image img;
    img.id = nvgCreateImageRGBA(vg, w, h, nearest ? NVG_IMAGE_NEAREST : 0, rgba);
    img.w = w; img.h = h; img.gen = generation;
    if (!img.id) img = {};
    return img;
}

void updateImage(const Image& img, const uint8_t* rgba) { if (img && vg) nvgUpdateImage(vg, img.id, rgba); }
void freeImage(Image& img) { if (img && vg) nvgDeleteImage(vg, img.id); img = {}; }   // з минулого покоління — лише забути

// Колір картинки для акценту: переважний відтінок (за насиченістю і яскравістю), далі підняти яскравість і насиченість,
// щоб колір годився для рамки фокуса на чорному тлі. Не середнє всіх кольорів: у різнобарвної обкладинки воно сіре.
static uint32_t vividTone(const uint8_t* px, int w, int h) {
    constexpr int N = 24;                                     // відтінки по 15°
    struct Bin { double wt = 0, c[3] = {}; } bins[N];
    int count = 0;
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4, count++) {
            const uint8_t* p = px + (size_t(y) * w + x) * 4;
            const int mx = std::max({ p[0], p[1], p[2] }), mn = std::min({ p[0], p[1], p[2] }), d = mx - mn;
            if (!d) continue;
            const double sat = double(d) / mx, wt = sat * sat * (mx / 255.0);
            double hue = mx == p[0] ? double(p[1] - p[2]) / d : mx == p[1] ? 2 + double(p[2] - p[0]) / d : 4 + double(p[0] - p[1]) / d;   // 0..6
            if (hue < 0) hue += 6;
            Bin& b = bins[int(hue / 6 * N) % N];
            b.wt += wt;
            for (int k = 0; k < 3; k++) b.c[k] += p[k] * wt;
        }
    Bin best;                                                 // відтінок разом із сусідніми — колір не рветься на межі
    for (int i = 0; i < N; i++) {
        Bin sum;
        for (int j : { i + N - 1, i, i + 1 }) { const Bin& b = bins[j % N]; sum.wt += b.wt; for (int k = 0; k < 3; k++) sum.c[k] += b.c[k]; }
        if (sum.wt > best.wt) best = sum;
    }
    if (!count || best.wt / count < .01) return 0xece8e1;     // майже сіра картинка — нейтральний світлий
    const double r = best.c[0] / best.wt, g = best.c[1] / best.wt, b = best.c[2] / best.wt;
    const double mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
    const double s = std::max((mx - mn) / mx, .55), v = 235;  // насиченість не нижче 55 %, яскравість висока
    auto ch = [&](double c) { double t = (c - mn) / (mx - mn + 1e-6); return int(v * (1 - s) + v * s * t); };
    return uint32_t(ch(r)) << 16 | uint32_t(ch(g)) << 8 | uint32_t(ch(b));
}

// Розпакована SDL картинка → щільні RGBA-пікселі та їхній колір (поверхню звільняє)
static bool unpack(SDL_Surface* src, int& w, int& h, std::vector<uint8_t>& px, uint32_t& tone) {
    SDL_Surface* s = src ? SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_RGBA32, 0) : nullptr;
    if (src) SDL_FreeSurface(src);
    if (!s) return false;
    w = s->w; h = s->h;
    px.resize(size_t(w) * h * 4);
    for (int y = 0; y < h; y++) memcpy(&px[size_t(y) * w * 4], (const uint8_t*)s->pixels + size_t(y) * s->pitch, size_t(w) * 4);
    SDL_FreeSurface(s);
    tone = vividTone(px.data(), w, h);
    return true;
}

static Image fromSurface(SDL_Surface* src, bool nearest) {
    int w, h; std::vector<uint8_t> px; uint32_t tone;
    if (!unpack(src, w, h, px, tone)) return {};
    Image img = imageRGBA(w, h, px.data(), nearest);
    img.tone = tone;
    return img;
}

bool decodeCover(const void* data, size_t size, int& w, int& h, std::vector<uint8_t>& px, uint32_t& tone) {
    SDL_RWops* rw = SDL_RWFromConstMem(data, int(size));
    return unpack(rw ? IMG_Load_RW(rw, 1) : nullptr, w, h, px, tone);
}

Image imageFromMemory(const void* data, size_t size, bool nearest) {
    SDL_RWops* rw = SDL_RWFromConstMem(data, int(size));
    return fromSurface(rw ? IMG_Load_RW(rw, 1) : nullptr, nearest);
}


void image(const Image& img, float x, float y, float w, float h, float radius, float alpha) {
    if (!img || w <= 0 || h <= 0) return;
    NVGpaint p = nvgImagePattern(vg, x, y, w, h, 0, img.id, std::clamp(alpha, 0.f, 1.f));
    nvgBeginPath(vg);
    if (radius > 0) nvgRoundedRect(vg, x, y, w, h, radius); else nvgRect(vg, x, y, w, h);
    nvgFillPaint(vg, p); nvgFill(vg);
}

void imageFill(const Image& img, float x, float y, float w, float h, float radius, float alpha) {
    if (!img || img.w <= 0 || img.h <= 0 || w <= 0 || h <= 0) return;
    const float s = std::max(w / img.w, h / img.h), dw = img.w * s, dh = img.h * s;
    NVGpaint p = nvgImagePattern(vg, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh, 0, img.id, std::clamp(alpha, 0.f, 1.f));
    nvgBeginPath(vg);
    if (radius > 0) nvgRoundedRect(vg, x, y, w, h, radius); else nvgRect(vg, x, y, w, h);
    nvgFillPaint(vg, p); nvgFill(vg);
}

void imageCircle(const Image& img, float cx, float cy, float r, float part) {
    if (!img || r <= 0) return;
    const float s = 2 * r / part;
    NVGpaint p = nvgImagePattern(vg, cx - s / 2, cy - s / 2, s, s, 0, img.id, 1.f);
    nvgBeginPath(vg); nvgCircle(vg, cx, cy, r); nvgFillPaint(vg, p); nvgFill(vg);
}

void imageCover(const Image& img, float alpha) {
    if (!img || img.w <= 0 || img.h <= 0) return;
    float s = std::max(float(W) / img.w, float(H) / img.h), dw = img.w * s, dh = img.h * s;
    NVGpaint p = nvgImagePattern(vg, (W - dw) / 2, (H - dh) / 2, dw, dh, 0, img.id, std::clamp(alpha, 0.f, 1.f));
    nvgBeginPath(vg); nvgRect(vg, 0, 0, W, H); nvgFillPaint(vg, p); nvgFill(vg);
}

} // namespace gfx
