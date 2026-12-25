#include "gfx.hpp"
#include "../../source/style.hpp"
#include "../../source/lock_bg.hpp"
#include "../../source/langs.hpp"
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <unordered_map>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include "onest_medium_ttf.h"
#include "onest_semibold_ttf.h"

extern "C" u64 __nx_vi_layer_id;

namespace gfx {
namespace {
ViDisplay g_display;
Event g_vsync{};
ViLayer g_layer;
NWindow g_win;
Framebuffer g_fb;
bool g_ok = false;
u8* g_px = nullptr;                   // W*H*4, RGBA8 з помноженою прозорістю (1,3 МБ — пам'яті в оверлея мало)

// Шар має бути над усім, що показує система, і потрапляти в знімки та записи екрана.
Result addToStack(ViLayer* l, u32 stack) {
    const struct { u32 stack; u64 id; } in = { stack, l->layer_id };
    return serviceDispatchIn(viGetSession_IManagerDisplayService(), 6000, in);
}

stbtt_fontinfo g_font[2];
float g_ascent[2], g_descent[2];
struct Glyph { int w = 0, h = 0, ox = 0, oy = 0; float adv = 0; std::vector<u8> bm; };
std::unordered_map<u64, Glyph> g_glyphs;

// Ієрогліфів у Onest немає: їх беремо із системних шрифтів. Вони в спільній пам'яті системи (наша купа ціла),
// а відкриваємо їх лише тоді, коли трапився перший такий знак.
int g_lang = 0;
stbtt_fontinfo g_cjk[langs::CJK_N];
bool g_cjkOk[langs::CJK_N], g_cjkTried = false;
const stbtt_fontinfo& fontFor(u32 cp, int f) {
    if (cp < 0x1100 || stbtt_FindGlyphIndex(&g_font[f], cp)) return g_font[f];
    if (!g_cjkTried) {
        g_cjkTried = true;
        if (R_SUCCEEDED(plInitialize(PlServiceType_User)))
            for (int i = 0; i < langs::CJK_N; i++) {
                PlFontData d;
                if (R_FAILED(plGetSharedFontByType(&d, PlSharedFontType(i)))) continue;
                const u8* p = (const u8*)d.address;
                g_cjkOk[i] = stbtt_InitFont(&g_cjk[i], p, stbtt_GetFontOffsetForIndex(p, 0));
            }
    }
    for (int k = 0; k < langs::CJK_N; k++) { const int i = langs::cjkOrder(g_lang)[k]; if (g_cjkOk[i] && stbtt_FindGlyphIndex(&g_cjk[i], cp)) return g_cjk[i]; }
    return g_font[f];
}

inline void blend(int x, int y, Col c, float cov) {
    if (x < 0 || y < 0 || x >= W || y >= H || cov <= 0.f) return;
    const float a = c.a * std::min(cov, 1.f), ia = 1.f - a;
    u8* p = g_px + (y * W + x) * 4;
    p[0] = u8(c.r * a * 255.f + p[0] * ia + .5f); p[1] = u8(c.g * a * 255.f + p[1] * ia + .5f);
    p[2] = u8(c.b * a * 255.f + p[2] * ia + .5f); p[3] = u8(a * 255.f + p[3] * ia + .5f);
}
inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// Відрізок рядка однаковим покриттям: колір рахуємо раз, непрозорий — просто записуємо, напівпрозорий — цілими числами.
// Так суцільні площі (фон панелі, середина рядків) не рахуються попіксельно з дробами — це головне на процесорі Switch.
static void span(int y, int xa, int xb, Col c, float cov) {
    if (y < 0 || y >= H) return;
    xa = std::max(xa, 0); xb = std::min(xb, W);
    if (xb <= xa || cov <= 0.f) return;
    const float a = c.a * std::min(cov, 1.f);
    const u32 a8 = u32(a * 255.f + .5f);
    if (!a8) return;
    u32* p = (u32*)(g_px + (size_t(y) * W + xa) * 4);
    const u32 r = u32(c.r * a * 255.f + .5f), g = u32(c.g * a * 255.f + .5f), b = u32(c.b * a * 255.f + .5f);
    if (a8 >= 255) { const u32 v = r | (g << 8) | (b << 16) | (255u << 24); for (int i = 0, n = xb - xa; i < n; i++) p[i] = v; return; }
    const u32 ia = 255 - a8;
    for (int i = 0, n = xb - xa; i < n; i++) {
        const u32 d = p[i];
        const u32 dr = d & 255, dg = (d >> 8) & 255, db = (d >> 16) & 255, da = d >> 24;
        p[i] = ((r + (dr * ia + 127) / 255)) | ((g + (dg * ia + 127) / 255) << 8) | ((b + (db * ia + 127) / 255) << 16) | ((a8 + (da * ia + 127) / 255) << 24);
    }
}

const Glyph& glyph(u32 cp, int size, int f) {
    const u64 key = (u64(cp) << 16) | (u64(size) << 1) | u64(f);
    auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) return it->second;
    if (g_glyphs.size()>=1024) g_glyphs.clear();
    Glyph g;
    const stbtt_fontinfo& font = fontFor(cp, f);
    const float sc = stbtt_ScaleForMappingEmToPixels(&font, float(size));
    int adv, lsb, x0, y0, x1, y1;
    stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
    stbtt_GetCodepointBitmapBox(&font, cp, sc, sc, &x0, &y0, &x1, &y1);
    g.adv = adv * sc; g.ox = x0; g.oy = y0; g.w = x1 - x0; g.h = y1 - y0;
    if (g.w > 0 && g.h > 0) {
        g.bm.resize(g.w * g.h);
        stbtt_MakeCodepointBitmap(&font, g.bm.data(), g.w, g.h, g.w, sc, sc, cp);
    }
    return g_glyphs.emplace(key, std::move(g)).first->second;
}

u32 nextCp(const char*& s) {
    const u8 c = u8(*s++);
    if (c < 0x80) return c;
    int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
    u32 cp = c & (0x3F >> n);
    while (n-- && (*s & 0xC0) == 0x80) cp = (cp << 6) | (u8(*s++) & 0x3F);
    return cp;
}
}  // namespace

// Єдиний шар 1280×720 на весь екран: смуга 520×720 (панель або індикатор гучності) малюється у зсуві g_offX,
// а екран запуску гри малюється прямо в цей самий шар 1280×720 без створення додаткових ViLayer.
const char* g_why = ""; Result g_whyRc = 0;
bool g_fullLayer = false;
static int g_offX = 0;
static bool g_stretch = false;
static bool g_parked = false;
constexpr int FW = 1280, FH = 720;

static void unpark() {
    if (g_parked && g_ok && !g_fullLayer) { viSetLayerPosition(&g_layer, 0, 0); g_parked = false; }
}
static void park() {
    if (!g_parked && g_ok && !g_fullLayer) { viSetLayerPosition(&g_layer, 1920, 0); g_parked = true; }
}

void setLayerX(float x) { g_offX = int(std::lround(x)); }
void setLayerFull(bool full) { g_stretch = full; }


#define STEP(what, call) do { Result _r = (call); if (R_FAILED(_r)) { g_why = what; g_whyRc = _r; return false; } } while (0)

static void closeManagedLayer(ViLayer& l) {
    ViLayer m = l;
    viCloseLayer(&l);
    viDestroyManagedLayer(&m);
}

// Основний шлях — єдиний керований шар 1280×720 (RGBA8888) поверх усього через vi:m.
static bool initManagerLayer() {
    STEP("vi:m", viInitialize(ViServiceType_Manager));
    STEP("display", viOpenDefaultDisplay(&g_display));
    const u64 aruid = appletGetAppletResourceUserId();
    STEP("managed layer", viCreateManagedLayer(&g_display, ViLayerFlags(0), aruid, &__nx_vi_layer_id));
    STEP("open layer", viCreateLayer(&g_display, &g_layer));
    viSetLayerScalingMode(&g_layer, ViScalingMode_FitToLayer);
    s32 z = 0;
    if (R_SUCCEEDED(viGetZOrderCountMax(&g_display, &z)) && z > 0) viSetLayerZ(&g_layer, z);
    const u32 stacks[] = { ViLayerStack_Default, ViLayerStack_Screenshot, ViLayerStack_Recording, ViLayerStack_Arbitrary,
                           ViLayerStack_LastFrame, ViLayerStack_Null, ViLayerStack_ApplicationForDebug, ViLayerStack_Lcd };
    for (u32 st : stacks) addToStack(&g_layer, st);
    viSetLayerSize(&g_layer, 1920, 1080);
    viSetLayerPosition(&g_layer, 0, 0);
    STEP("window", nwindowCreateFromLayer(&g_win, &g_layer));
    STEP("framebuffer", framebufferCreate(&g_fb, &g_win, FW, FH, PIXEL_FORMAT_RGBA_8888, 2));
    return true;
}

// Запасний шлях — власний шар вікна оверлея 1280×720 у 16 бітах.
static bool initAppletLayer() {
    viExit();
    __nx_vi_layer_id = 0;
    STEP("vi (applet)", viInitialize(ViServiceType_Default));
    STEP("display (applet)", viOpenDefaultDisplay(&g_display));
    STEP("applet layer", viCreateLayer(&g_display, &g_layer));
    STEP("window (applet)", nwindowCreateFromLayer(&g_win, &g_layer));
    STEP("framebuffer (applet)", framebufferCreate(&g_fb, &g_win, FW, FH, PIXEL_FORMAT_RGBA_4444, 2));
    g_fullLayer = true;
    return true;
}

// Кадр пишемо прямо в буфер шару (блочно-лінійний формат Tegra: GOB 64 байти × 8 рядків, блок — 16 GOB у висоту),
// смугами по 8 рядків через маленький проміжний буфер. Лінійна копія всього кадру (framebufferMakeLinear) з'їдала б
// ще 3,5 МБ — у системного оверлея пам'яті обмаль.
static u8 g_band[FW * 4 * 8];

static void bandToBlockLinear(u8* fbuf, u32 stride, int band, u32 bx0 = 0, u32 bx1 = ~0u) {   // bx0..bx1 — стовпці блоків (по 64 байти)
    const u32 widthBlocks = stride >> 6;
    bx1 = std::min(bx1, widthBlocks);
    u8* out = fbuf + (size_t(band >> 4) * widthBlocks * 16 + u32(band & 15)) * 512 + size_t(bx0) * 16 * 512;
    for (u32 bx = bx0; bx < bx1; bx++, out += 16 * 512) {
        const u8* in = g_band + bx * 64;
        u8* o = out;
        for (u32 i = 0; i < 32; i++, o += 16) {          // порядок 16-байтних шматків усередині GOB
            const u32 y = ((i >> 1) & 6) | (i & 1);
            const u32 x = ((i << 3) & 0x10) | ((i << 1) & 0x20);
            memcpy(o, in + y * stride + x, 16);
        }
    }
}

// Що вже лежить у кожному з буферів шару: стовпці [a, b), де є вміст (поза ними — прозоро). Дає змогу переписувати лише
// смугу панелі (520 з 1280 px) плюс те місце, де вона була в цьому буфері минулого разу.
// top, bottom — рядки, що змінилися, відколи цей буфер востаннє писали: частковий кадр дописує в кожен буфер усе пропущене.
struct BufCols { int top = 0, bottom = H; const u8* p = nullptr; int a = 0, b = FW, ya = 0, yb = FH; int splashBg = -1; u32 splashLogoK = 0; const u8* splashLogo = nullptr; };
static BufCols g_cols[3];
static void touchRows(int first, int last) { for (auto& c : g_cols) { c.top = std::min(c.top, first); c.bottom = std::max(c.bottom, last); } }
static BufCols& colsOf(const u8* p) {
    for (auto& c : g_cols) if (c.p == p) return c;
    for (auto& c : g_cols) if (!c.p) { c.p = p; c.a = 0; c.b = FW; c.ya = 0; c.yb = FH; return c; }   // новий буфер: вміст невідомий — увесь
    return g_cols[0];
}

// Лише прямокутник [xa, xb) × [ya, yb) кадру плюс те місце, де вміст був у цьому буфері минулого разу (його стираємо):
// row(y, рядок, ua, ub) заповнює [ua, ub) для рядків у [ya, yb), решта рядків об'єднаної області — прозорі.
template <class RowFn> static bool emitCols(int xa, int xb, int ya, int yb, int bpp, RowFn row) {
    u32 stride = 0;
    u8* out = (u8*)framebufferBegin(&g_fb, &stride);
    if (!out) return false;
    BufCols& bc = colsOf(out);
    int ua = xa, ub = xb, va = ya, vb = yb;
    if (bc.b > bc.a && bc.yb > bc.ya) { ua = std::min(ua, bc.a); ub = std::max(ub, bc.b); va = std::min(va, bc.ya); vb = std::max(vb, bc.yb); }
    const int ppb = 64 / bpp;                                     // пікселів у блоці
    ua = std::max(0, ua / ppb * ppb); ub = std::min(FW, (ub + ppb - 1) / ppb * ppb);
    const int b0 = std::max(0, va / 8), b1 = std::min(FH / 8, (vb + 7) / 8);
    for (int band = std::max(b0, bc.top / 8), end = std::min(b1, (bc.bottom + 7) / 8); band < end; band++) {
        for (int r = 0; r < 8; r++) {
            const int y = band * 8 + r;
            u8* p = g_band + size_t(r) * stride;
            if (y >= ya && y < yb) row(y, p, ua, ub); else memset(p + size_t(ua) * bpp, 0, size_t(ub - ua) * bpp);
        }
        bandToBlockLinear(out, stride, band, u32(ua / ppb), u32(ub / ppb));
    }
    framebufferEnd(&g_fb);
    bc.top = H; bc.bottom = 0;
    bc.a = xa; bc.b = xb; bc.ya = ya; bc.yb = yb; bc.splashBg = -1;
    return true;
}

template <class RowFn> static bool emitFrame(RowFn row) {
    u32 stride = 0;
    u8* out = (u8*)framebufferBegin(&g_fb, &stride);
    if (!out) return false;
    BufCols& bc = colsOf(out);
    for (int band = bc.top / 8; band < (bc.bottom + 7) / 8; band++) {
        for (int r = 0; r < 8; r++) row(band * 8 + r, g_band + size_t(r) * stride);
        bandToBlockLinear(out, stride, band);
    }
    framebufferEnd(&g_fb);
    bc.top = H; bc.bottom = 0; bc.a = 0; bc.b = FW; bc.ya = 0; bc.yb = FH; bc.splashBg = -1;
    return true;
}

// Рядок зображення (RGBA8 без помноження) поверх чорного тла з прозорістю bgA.
static void blitRow32(u32* drow, int y, u32 bgA, const u8* src, int w, int h, int ox, int oy, u32 k) {
    const int sy = y - oy;
    if (!src || k == 0 || sy < 0 || sy >= h) return;
    const int x0 = std::max(0, -ox), x1 = std::min(w, FW - ox);
    const u8* srow = src + size_t(sy) * w * 4;
    for (int sx = x0; sx < x1; sx++) {
        const u32 sa = (u32(srow[sx * 4 + 3]) * k) >> 8;
        if (!sa) continue;
        const u32 r = (u32(srow[sx * 4]) * sa + 127) / 255;
        const u32 g = (u32(srow[sx * 4 + 1]) * sa + 127) / 255;
        const u32 b = (u32(srow[sx * 4 + 2]) * sa + 127) / 255;
        drow[ox + sx] = r | (g << 8) | (b << 16) | (bgA << 24);
    }
}

static void blitRow16(u16* drow, int y, u32 bgA4, const u8* src, int w, int h, int ox, int oy, u32 k) {
    const int sy = y - oy;
    if (!src || k == 0 || sy < 0 || sy >= h) return;
    const int x0 = std::max(0, -ox), x1 = std::min(w, FW - ox);
    const u8* srow = src + size_t(sy) * w * 4;
    for (int sx = x0; sx < x1; sx++) {
        const u32 sa = (u32(srow[sx * 4 + 3]) * k) >> 8;
        if (!sa) continue;
        const u32 r = ((u32(srow[sx * 4]) * sa + 127) / 255) >> 4;
        const u32 g = ((u32(srow[sx * 4 + 1]) * sa + 127) / 255) >> 4;
        const u32 b = ((u32(srow[sx * 4 + 2]) * sa + 127) / 255) >> 4;
        drow[ox + sx] = u16(r | (g << 4) | (b << 8) | (bgA4 << 12));
    }
}

static u32 itemK(float a) { return a <= .001f ? 0 : u32(std::clamp(a, 0.f, 1.f) * 256.f + .5f); }

void partsFrame(float bgAlpha, const u8* bg, const Part* parts, int n, int first, int last) {
    if (!g_ok) return;
    touchRows(first, last);
    const u32 a8 = u32(std::clamp(bgAlpha, 0.f, 1.f) * 255.f + .5f);
    static u32 line[FW];
    emitFrame([&](int y, u8* p) {
        if (bg && a8) lockbg::row(bg, y, line); else std::fill_n(line, int(FW), 0u);
        for (int i = 0; i < n && a8; i++) {
            const Part& q = parts[i];
            if (y < q.y || y >= q.y + q.h) continue;
            const u8* s = q.rgba + size_t(y - q.y) * q.w * 4;
            for (int x = q.x; x < q.x + q.w; x++, s += 4) {
                const u32 a = s[3];
                if (!a || x < 0 || x >= FW) continue;
                const u32 d = line[x], k = 255 - a;
                auto mix = [&](u32 c, int sh) { return ((c * a + ((d >> sh) & 255) * k + 127) / 255) << sh; };
                line[x] = mix(s[0], 0) | mix(s[1], 8) | mix(s[2], 16);
            }
        }
        if (!g_fullLayer) { u32* o = (u32*)p; for (int x = 0; x < FW; x++) o[x] = line[x] | a8 << 24; }
        else {
            u16* o = (u16*)p;
            for (int x = 0; x < FW; x++) o[x] = u16((line[x] >> 4 & 15) | (line[x] >> 12 & 15) << 4 | (line[x] >> 20 & 15) << 8 | (a8 >> 4) << 12);
        }
    });
    unpark();
}

void splashFrame(float bgAlpha,
                 const u8* logo, int lw, int lh, int lx, int ly, float logoItemAlpha,
                 const u8* movie, int mw, int mh, int mx, int my, float movieItemAlpha) {
    if (!g_ok) return;
    touchRows(0, H);
    const u32 kl = itemK(logoItemAlpha), km = itemK(movieItemAlpha);
    if (g_fullLayer) {
        const u32 a4 = u32(std::clamp(bgAlpha, 0.f, 1.f) * 15.f + .5f);
        const u16 bg = u16(a4 << 12);
        emitFrame([&](int y, u8* p) {
            u16* row = (u16*)p;
            for (int x = 0; x < FW; x++) row[x] = bg;
            if (a4 > 0) { blitRow16(row, y, a4, logo, lw, lh, lx, ly, kl); blitRow16(row, y, a4, movie, mw, mh, mx, my, km); }
        });
    } else {
        const u32 a8 = u32(std::clamp(bgAlpha, 0.f, 1.f) * 255.f + .5f);
        const u32 bg = a8 << 24;
        u32 stride = 0;
        u8* out = (u8*)framebufferBegin(&g_fb, &stride);
        if (!out) return;
        BufCols& bc = colsOf(out);
        // у цьому буфері вже той самий фон і лого — змінився лише кадр анімації: переписуємо тільки її прямокутник
        const bool part = movie && bc.splashBg == int(a8) && bc.splashLogoK == kl && bc.splashLogo == logo && mw > 0 && mh > 0;
        const int xa = part ? std::max(0, mx / 16 * 16) : 0, xb = part ? std::min(FW, (mx + mw + 15) / 16 * 16) : FW;
        const int b0 = part ? std::max(0, my / 8) : 0, b1 = part ? std::min(FH / 8, (my + mh + 7) / 8) : FH / 8;
        for (int band = b0; band < b1; band++) {
            for (int r = 0; r < 8; r++) {
                const int y = band * 8 + r;
                u32* row = (u32*)(g_band + size_t(r) * stride);
                for (int x = xa; x < xb; x++) row[x] = bg;
                if (a8 > 0) { blitRow32(row, y, a8, logo, lw, lh, lx, ly, kl); blitRow32(row, y, a8, movie, mw, mh, mx, my, km); }
            }
            bandToBlockLinear(out, stride, band, u32(xa / 16), u32(xb / 16));
        }
        framebufferEnd(&g_fb);
        bc.a = 0; bc.b = FW; bc.ya = 0; bc.yb = FH;
        bc.splashBg = int(a8); bc.splashLogoK = kl; bc.splashLogo = logo;
    }
    unpark();
}

bool init() {
    g_px = (u8*)malloc(W * H * 4);
    if (!g_px) { g_why = "memory"; return false; }
    const u8* data[2] = { onest_medium_ttf, onest_semibold_ttf };
    for (int f = 0; f < 2; f++) {
        if (!stbtt_InitFont(&g_font[f], data[f], stbtt_GetFontOffsetForIndex(data[f], 0))) { g_why = "font"; return false; }
        int a, d, l; stbtt_GetFontVMetrics(&g_font[f], &a, &d, &l);
        const float sc = stbtt_ScaleForMappingEmToPixels(&g_font[f], 1.f);
        g_ascent[f] = a * sc; g_descent[f] = d * sc;
    }
    if (!initManagerLayer()) {
        static char first[96];
        snprintf(first, sizeof first, "%s 0x%X", g_why, g_whyRc);
        g_why = first;                                       // перший збій лишається в журналі, навіть якщо запасний шлях вдасться
        if (!initAppletLayer()) return false;
    }
    g_ok = true;
    if (R_FAILED(viGetDisplayVsyncEvent(&g_display, &g_vsync))) g_vsync = {};
    clearShown();
    return true;
}

// Подія накопичується, поки її ніхто не чекає: скидаємо перед очікуванням, щоб не взяти вчорашній кадр
void waitVsync() {
    if (!eventActive(&g_vsync)) { svcSleepThread(16'000'000); return; }
    eventClear(&g_vsync);
    eventWait(&g_vsync, 34'000'000ULL);                     // екран вимкнено — кадрів немає, далі за тайм-аутом
}

void exit() {
    if (g_ok) {
        framebufferClose(&g_fb);
        nwindowClose(&g_win);
        if (g_fullLayer) viCloseLayer(&g_layer);
        else closeManagedLayer(g_layer);
        eventClose(&g_vsync);
        viCloseDisplay(&g_display);
    }
    viExit();
    free(g_px); g_px = nullptr;
    g_ok = false;
}

// Скільки рядків зверху зайнято (індикатор гучності — лише смужка вгорі): решту не чистимо й не виводимо
static int g_rows = H;
void setActiveRows(int rows) { g_rows = std::clamp(rows, 1, int(H)); }
// Пікселі різнокольорової рамки поточного кадру: зсув у смузі, що під рамкою, місце на колесі й покриття
struct WheelPx { u32 at, under; u16 pos; u8 cov; };
static std::vector<WheelPx> g_wheel;
static int g_wheelTop = 0, g_wheelBottom = 0;
void begin() { g_wheel.clear(); memset(g_px, 0, size_t(W) * g_rows * 4); }

// Лівий верхній прямокутник робочої смуги w×h → RGBA з прямою прозорістю (для полотна анімації заставки)
void stripToRgba(u8* dst, int w, int h, int y0) {
    w = std::min(w, int(W)); h = std::min(h, int(H) - y0);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const u8* s = g_px + (size_t(y0 + y) * W + x) * 4; u8* d = dst + (size_t(y) * w + x) * 4;
            const u32 a = s[3];
            if (!a) { d[0] = d[1] = d[2] = d[3] = 0; continue; }
            d[0] = u8(std::min<u32>(255, (s[0] * 255u + a / 2) / a)); d[1] = u8(std::min<u32>(255, (s[1] * 255u + a / 2) / a));
            d[2] = u8(std::min<u32>(255, (s[2] * 255u + a / 2) / a)); d[3] = u8(a);
        }
}

static inline u32 unpremul(u32 px) {
    const u32 a = px >> 24;
    if (a == 0) return 0;
    if (a == 255) return px;
    const u32 r = ((px & 0xFF) * 255 + a / 2) / a, g = (((px >> 8) & 0xFF) * 255 + a / 2) / a, b = (((px >> 16) & 0xFF) * 255 + a / 2) / a;
    return (r > 255 ? 255 : r) | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b) << 16 | a << 24;
}

void fade(float k) {
    const u32 m = u32(std::clamp(k, 0.f, 1.f) * 256.f + .5f);
    if (m == 256) return;
    for (u8 *p = g_px, *e = g_px + size_t(W) * g_rows * 4; p < e; p++) *p = u8(*p * m >> 8);   // колір уже помножено на альфу
}

void end(int first,int last) {
    if (!g_ok) return;
    touchRows(first, last);
    if (g_fullLayer) {                                      // запасний шлях: кадр 1280×720, 16 біт, смуга — на своє місце
        emitFrame([&](int y, u8* p) {
            u16* row = (u16*)p;
            const u8* src = g_px + size_t(y) * W * 4;
            for (int x = 0; x < FW; x++) {
                int sxp;
                if (g_stretch) sxp = x * W / FW;
                else { sxp = x - g_offX; if (sxp < 0 || sxp >= W) { row[x] = 0; continue; } }
                const u8* q8 = src + sxp * 4;
                const u32 a = q8[3];
                if (!a) { row[x] = 0; continue; }
                auto q = [&](u32 v) { u32 s = (v * 255 + a / 2) / a; return (s > 255 ? 255 : s) >> 4; };
                row[x] = u16(q(q8[0]) | (q(q8[1]) << 4) | (q(q8[2]) << 8) | ((a >> 4) << 12));
            }
        });
        return;
    }
    // Кадр 1280×720 у 32 бітах: смуга 520×720 копіюється у зсув g_offX, решта рядка — прозора.
    const int x0 = std::clamp(g_offX, 0, FW), x1 = std::clamp(g_offX + W, 0, FW);
    if (g_stretch) {
        emitFrame([&](int y, u8* p) {
            u32* row = (u32*)p;
            const u32* src = (const u32*)(g_px + size_t(y) * W * 4);
            for (int x = 0; x < FW; x++) row[x] = unpremul(src[x * W / FW]);
        });
    } else {
        emitCols(x0, x1, 0, g_rows, 4, [&](int y, u8* p, int ua, int ub) {   // лише смуга панелі (і лише зайняті рядки) й місце, де вона була
            u32* row = (u32*)p;
            const u32* src = (const u32*)(g_px + size_t(y) * W * 4);
            if (x0 > ua) memset(row + ua, 0, size_t(x0 - ua) * 4);
            for (int x = x0; x < x1; x++) row[x] = unpremul(src[x - g_offX]);
            if (ub > x1) memset(row + x1, 0, size_t(ub - x1) * 4);
        });
    }
    unpark();
}

void clearShown() {
    touchRows(0, H);
    if (!g_ok) return;
    park();
    for (int i = 0; i < 2; i++) {
        u32 stride = 0;
        u8* out = (u8*)framebufferBegin(&g_fb, &stride);
        if (!out) break;
        memset(out, 0, g_fb.fb_size);                        // увесь буфер (з вирівнюванням висоти до блоку)
        framebufferEnd(&g_fb);
        BufCols& bc = colsOf(out); bc.a = bc.b = 0; bc.ya = bc.yb = 0; bc.splashBg = -1;   // порожній
    }
}

void rect(float x, float y, float w, float h, Col c) {
    const int x0 = std::max(0, int(std::floor(x))), y0 = std::max(0, int(std::floor(y)));
    const int x1 = std::min(W, int(std::ceil(x + w))), y1 = std::min(H, int(std::ceil(y + h)));
    for (int py = y0; py < y1; py++) {
        const float cy = clamp01(std::min(py + 1.f, y + h) - std::max(float(py), y));
        const float cl = clamp01(std::min(x0 + 1.f, x + w) - std::max(float(x0), x)), cr = clamp01(std::min(x1 + 0.f, x + w) - std::max(float(x1 - 1), x));
        if (x1 - x0 <= 2) { for (int px = x0; px < x1; px++) blend(px, py, c, cy * clamp01(std::min(px + 1.f, x + w) - std::max(float(px), x))); continue; }
        blend(x0, py, c, cy * cl);                                // краї — з частковим покриттям, середина — одним відрізком
        span(py, x0 + 1, x1 - 1, c, cy);
        blend(x1 - 1, py, c, cy * cr);
    }
}

// Покриття пікселя округлим прямокутником: відстань до краю зі знаком (від'ємна — всередині).
static float roundDist(float px, float py, float x, float y, float w, float h, float r) {
    const float cx = x + w / 2, cy = y + h / 2;
    const float qx = std::fabs(px - cx) - (w / 2 - r), qy = std::fabs(py - cy) - (h / 2 - r);
    const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - r;
}

void round(float x, float y, float w, float h, float r, Col c, float sx) {
    if (sx != 1.f) {                                              // стиснуто по горизонталі: кути рахуємо в нестиснутих координатах
        const float W0 = w / sx; r = std::min(r, std::min(W0, h) / 2);
        const int x0 = std::max(0, int(x) - 1), y0 = std::max(0, int(y) - 1), x1 = std::min(W, int(x + w) + 2), y1 = std::min(H, int(y + h) + 2);
        for (int py = y0; py < y1; py++)
            for (int px = x0; px < x1; px++) {
                const float ux = x + (px + .5f - x) / sx;
                blend(px, py, c, clamp01(.5f * sx + (-roundDist(ux, py + .5f, x, y, W0, h, r)) * sx));
            }
        return;
    }
    r = std::min(r, std::min(w, h) / 2);
    const int x0 = std::max(0, int(x) - 1), y0 = std::max(0, int(y) - 1);
    const int x1 = std::min(W, int(x + w) + 2), y1 = std::min(H, int(y + h) + 2);
    for (int py = y0; py < y1; py++) {
        if (py > y + r + 1 && py < y + h - r - 2) {               // середні рядки: точно рахуємо лише крайні пікселі
            const int ia = int(x) + 2, ib = int(x + w) - 2;
            for (int px = x0; px < ia; px++) blend(px, py, c, clamp01(.5f - roundDist(px + .5f, py + .5f, x, y, w, h, r)));
            span(py, ia, ib, c, 1.f);
            for (int px = ib; px < x1; px++) blend(px, py, c, clamp01(.5f - roundDist(px + .5f, py + .5f, x, y, w, h, r)));
            continue;
        }
        // рядки біля кутів: між кутами покриття залежить лише від рядка
        const int ma = int(std::ceil(x + r)) + 1, mb = int(x + w - r) - 1;
        for (int px = x0; px < std::min(ma, x1); px++) blend(px, py, c, clamp01(.5f - roundDist(px + .5f, py + .5f, x, y, w, h, r)));
        if (mb > ma) span(py, ma, mb, c, clamp01(.5f - roundDist(ma + .5f, py + .5f, x, y, w, h, r)));
        for (int px = std::max(mb, ma); px < x1; px++) blend(px, py, c, clamp01(.5f - roundDist(px + .5f, py + .5f, x, y, w, h, r)));
    }
}

// Кожен піксель обвідки товщиною t усередину від краю: put(x, y, покриття)
template <class Put> static void strokePixels(float x, float y, float w, float h, float r, float t, Put put) {
    r = std::min(r, std::min(w, h) / 2);
    const int x0 = std::max(0, int(x) - 1), y0 = std::max(0, int(y) - 1);
    const int x1 = std::min(W, int(x + w) + 2), y1 = std::min(H, int(y + h) + 2);
    for (int py = y0; py < y1; py++) {
        const bool mid = py > y + std::max(r, t) + 1 && py < y + h - std::max(r, t) - 2;   // середні рядки: лише смужки біля країв
        const int la = int(x + t) + 2, rb = int(x + w - t) - 2;
        for (int px = x0; px < x1; px++) {
            if (mid && px == la && rb > la) px = rb;
            const float d = roundDist(px + .5f, py + .5f, x, y, w, h, r);   // лінія всередину: між -t і 0
            const float cov = clamp01(.5f - d) * clamp01(d + t + .5f);
            if (cov > 0) put(px, py, cov);
        }
    }
}

void roundStroke(float x, float y, float w, float h, float r, float t, Col c) {
    strokePixels(x, y, w, h, r, t, [&](int px, int py, float cov) { blend(px, py, c, cov); });
}

// Основний градієнт уздовж (dx, dy), поверх — відблиск упоперек. Те саме, що App::shimmerStroke в меню, але кут сталий:
// панель над грою не перемальовується без потреби
void roundStrokeShimmer(float x, float y, float w, float h, float r, float t, u32 accent) {
    using namespace style;
    const Col c0 = rgb(hueShift(accent, SHIMMER_A0)), c1 = rgb(hueShift(accent, SHIMMER_A1));
    const Col h0 = rgb(hueShift(accent, SHIMMER_H0, SHIMMER_HV)), h1 = rgb(hueShift(accent, SHIMMER_H1, SHIMMER_HV));
    const float cx = x + w / 2, cy = y + h / 2, dx = w * .5f, dy = h * .35f, l2 = std::max(1.f, dx * dx + dy * dy);
    const float px2 = -dy * w / h, py2 = dx * h / w, m2 = std::max(1.f, px2 * px2 + py2 * py2);
    strokePixels(x, y, w, h, r, t, [&](int px, int py, float cov) {
        const float ux = px + .5f - cx, uy = py + .5f - cy;
        blend(px, py, mixc(c0, c1, clamp01(.5f + (ux * dx + uy * dy) / l2 * .5f)), cov);
        blend(px, py, alpha(mixc(h0, h1, clamp01(.5f + (ux * px2 + uy * py2) / m2 * .5f)), SHIMMER_HA), cov);
    });
}

static void paintWheel(double seconds) {
    const style::Wheel wheel(seconds);
    constexpr int N = 512;
    static u32 lut[N];
    for (int i = 0; i < N; i++) { const auto c = wheel.at((i + .5f) / N); lut[i] = u32(c.r + .5f) | u32(c.g + .5f) << 8 | u32(c.b + .5f) << 16 | 255u << 24; }
    u32* px = (u32*)g_px;
    for (const auto& q : g_wheel) {
        const u32 c = lut[q.pos], k = q.cov, ik = 255 - k;
        u32 v = 0;
        for (int sh = 0; sh < 32; sh += 8) v |= (((c >> sh & 255) * k + (q.under >> sh & 255) * ik + 127) / 255) << sh;
        px[q.at] = v;
    }
}

void roundStrokeWheel(float x, float y, float w, float h, float r, float t, double seconds) {
    g_wheel.clear();
    g_wheelTop = H; g_wheelBottom = 0;
    strokePixels(x, y, w, h, r, t, [&](int px, int py, float cov) {
        const float s = style::Wheel::pos((px + .5f - x - w / 2) / (w / 2), (py + .5f - y - h / 2) / (h / 2));
        const u32 at = u32(py) * W + px;
        g_wheel.push_back({ at, ((const u32*)g_px)[at], u16(int(s * 512) & 511), u8(cov * 255 + .5f) });
        g_wheelTop = std::min(g_wheelTop, py); g_wheelBottom = std::max(g_wheelBottom, py + 1);
    });
    paintWheel(seconds);
}

bool turnWheel(double seconds) {
    if (g_wheel.empty()) return false;
    paintWheel(seconds);
    end(g_wheelTop, g_wheelBottom);
    return true;
}

// Суцільний многокутник (і увігнутий): по 4 підрядки на піксель, правило парності, згладжені краї по горизонталі.
void polygon(const float* xy, int n, Col c) { polygons(xy, &n, 1, c); }

// Кілька контурів разом за правилом парності (отвори — контури всередині інших)
void polygons(const float* xy, const int* counts, int nc, Col c) {
    int n = 0; for (int k = 0; k < nc; k++) n += counts[k];
    if (n < 3) return;
    float minY = xy[1], maxY = xy[1];
    for (int i = 1; i < n; i++) { minY = std::min(minY, xy[2 * i + 1]); maxY = std::max(maxY, xy[2 * i + 1]); }
    const int y0 = std::max(0, int(std::floor(minY))), y1 = std::min(H, int(std::ceil(maxY)) + 1);
    std::vector<float> cov(W + 2), xs;
    for (int py = y0; py < y1; py++) {
        std::fill(cov.begin(), cov.end(), 0.f);
        bool any = false;
        for (int sub = 0; sub < 4; sub++) {
            const float sy = py + (sub + .5f) / 4;
            xs.clear();
            for (int k = 0, o = 0; k < nc; o += counts[k], k++)
                for (int i = 0; i < counts[k]; i++) {
                    const int a = o + i, b = o + (i + 1) % counts[k];
                    const float ax = xy[2 * a], ay = xy[2 * a + 1], bx = xy[2 * b], by = xy[2 * b + 1];
                    if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) xs.push_back(ax + (sy - ay) / (by - ay) * (bx - ax));
                }
            std::sort(xs.begin(), xs.end());
            for (size_t k = 0; k + 1 < xs.size(); k += 2) {
                const float a = std::max(0.f, xs[k]), b = std::min(float(W), xs[k + 1]);
                if (b <= a) continue;
                any = true;
                const int ia = int(a), ib = int(b);
                if (ia == ib) { cov[ia] += (b - a) / 4; continue; }
                cov[ia] += (ia + 1 - a) / 4;
                for (int x = ia + 1; x < ib; x++) cov[x] += .25f;
                if (ib < W) cov[ib] += (b - ib) / 4;
            }
        }
        if (!any) continue;
        for (int px = 0; px < W; px++) if (cov[px] > 0) blend(px, py, c, clamp01(cov[px]));
    }
}

void circle(float cx, float cy, float r, Col c) {
    const int x0 = std::max(0, int(cx - r) - 1), x1 = std::min(W, int(cx + r) + 2);
    const int y0 = std::max(0, int(cy - r) - 1), y1 = std::min(H, int(cy + r) + 2);
    for (int py = y0; py < y1; py++)
        for (int px = x0; px < x1; px++) {
            const float dx = px + .5f - cx, dy = py + .5f - cy;
            blend(px, py, c, clamp01(r - std::sqrt(dx * dx + dy * dy) + .5f));
        }
}

void line(float x1, float y1, float x2, float y2, float w, Col c) {
    const float hw = w / 2;
    const int bx0 = std::max(0, int(std::min(x1, x2) - hw) - 1), bx1 = std::min(W, int(std::max(x1, x2) + hw) + 2);
    const int by0 = std::max(0, int(std::min(y1, y2) - hw) - 1), by1 = std::min(H, int(std::max(y1, y2) + hw) + 2);
    const float dx = x2 - x1, dy = y2 - y1, len2 = std::max(1e-4f, dx * dx + dy * dy);
    for (int py = by0; py < by1; py++)
        for (int px = bx0; px < bx1; px++) {
            const float qx = px + .5f - x1, qy = py + .5f - y1;
            const float t = clamp01((qx * dx + qy * dy) / len2);
            const float ex = qx - dx * t, ey = qy - dy * t;
            blend(px, py, c, clamp01(hw - std::sqrt(ex * ex + ey * ey) + .5f));
        }
}

void arc(float cx, float cy, float r, float a0, float a1, float w, Col c) {
    const float hw = w / 2, R = r + hw + 1;
    const int x0 = std::max(0, int(cx - R)), x1 = std::min(W, int(cx + R) + 1);
    const int y0 = std::max(0, int(cy - R)), y1 = std::min(H, int(cy + R) + 1);
    for (int py = y0; py < y1; py++)
        for (int px = x0; px < x1; px++) {
            const float dx = px + .5f - cx, dy = py + .5f - cy;
            float a = std::atan2(dy, dx);
            while (a < a0) a += 2 * float(M_PI);
            float cov;
            if (a <= a1) cov = clamp01(hw - std::fabs(std::sqrt(dx * dx + dy * dy) - r) + .5f);
            else {                                                   // круглі кінці
                const float e0x = cx + std::cos(a0) * r, e0y = cy + std::sin(a0) * r, e1x = cx + std::cos(a1) * r, e1y = cy + std::sin(a1) * r;
                const float d0 = std::hypot(px + .5f - e0x, py + .5f - e0y), d1 = std::hypot(px + .5f - e1x, py + .5f - e1y);
                cov = clamp01(hw - std::min(d0, d1) + .5f);
            }
            blend(px, py, c, cov);
        }
}

void tri(float x1, float y1, float x2, float y2, float x3, float y3, Col c) {
    const int bx0 = std::max(0, int(std::min({ x1, x2, x3 })) - 1), bx1 = std::min(W, int(std::max({ x1, x2, x3 })) + 2);
    const int by0 = std::max(0, int(std::min({ y1, y2, y3 })) - 1), by1 = std::min(H, int(std::max({ y1, y2, y3 })) + 2);
    const float area = (x2 - x1) * (y3 - y1) - (y2 - y1) * (x3 - x1), sg = area < 0 ? -1.f : 1.f;
    auto edge = [&](float ax, float ay, float bx, float by, float px, float py) {   // відстань зі знаком до ребра (додатна — всередині)
        const float ex = bx - ax, ey = by - ay, l = std::max(1e-4f, std::sqrt(ex * ex + ey * ey));
        return sg * (ex * (py - ay) - ey * (px - ax)) / l;
    };
    for (int py = by0; py < by1; py++)
        for (int px = bx0; px < bx1; px++) {
            const float qx = px + .5f, qy = py + .5f;
            const float d = std::min({ edge(x1, y1, x2, y2, qx, qy), edge(x2, y2, x3, y3, qx, qy), edge(x3, y3, x1, y1, qx, qy) });
            blend(px, py, c, clamp01(d + .5f));
        }
}

void image(const u8* rgba, int sw, int sh, float x, float y, float w, float h, float r, float a, float sx) {
    if (!rgba || sw <= 0 || sh <= 0 || w <= 0 || h <= 0) return;
    const float W0 = w / sx;                                      // ширина в нестиснутих координатах (для кутів)
    r = std::min(r, std::min(W0, h) / 2);
    const int x0 = std::max(0, int(x)), y0 = std::max(0, int(y));
    const int x1 = std::min(W, int(x + w) + 1), y1 = std::min(H, int(y + h) + 1);
    for (int py = y0; py < y1; py++)
        for (int px = x0; px < x1; px++) {
            const float cov = clamp01((.5f - roundDist(x + (px + .5f - x) / sx, py + .5f, x, y, W0, h, r)) * std::min(1.f, sx * 2));
            if (cov <= 0.f) continue;
            // білінійна вибірка — обкладинка менша за оригінал, без «сходинок»
            const float u = std::clamp((px + .5f - x) / w * sw - .5f, 0.f, float(sw - 1)), v = std::clamp((py + .5f - y) / h * sh - .5f, 0.f, float(sh - 1));
            const int ux = int(u), vy = int(v), ux1 = std::min(ux + 1, sw - 1), vy1 = std::min(vy + 1, sh - 1);
            const float fx = u - ux, fy = v - vy;
            auto at = [&](int xx, int yy, int ch) { return rgba[(yy * sw + xx) * 4 + ch] / 255.f; };
            Col c;
            float* ch[4] = { &c.r, &c.g, &c.b, &c.a };
            for (int k = 0; k < 4; k++)
                *ch[k] = (at(ux, vy, k) * (1 - fx) + at(ux1, vy, k) * fx) * (1 - fy) + (at(ux, vy1, k) * (1 - fx) + at(ux1, vy1, k) * fx) * fy;
            c.a *= a;
            blend(px, py, c, cov);
        }
}

float textWidth(const std::string& s, int size, Font f) {
    float w = 0;
    for (const char* p = s.c_str(); *p;) w += glyph(nextCp(p), size, f).adv;
    return w;
}

void text(const std::string& s, int size, Font f, float x, float cy, Col c, Align al, float maxw) {
    // One UTF-8 pass. Long music file names should not repeatedly measure their prefixes.
    float w=0;
    std::string str;
    const char* start=s.c_str();
    const char* cut=start;
    const float dots=maxw>0 ? textWidth("…",size,f) : 0;
    float cutWidth=0;
    for (auto p=start;*p;) {
        w+=glyph(nextCp(p),size,f).adv;
        if (maxw>0 && w+dots<=maxw) { cut=p; cutWidth=w; }
        if (maxw>0 && w>maxw) {
            str.assign(start,cut);
            str+="…";
            w=cutWidth+dots;
            break;
        }
    }
    const auto& visible=str.empty() ? s:str;
    float px = al == Center ? x - w / 2 : al == Right ? x - w : x;
    const float base = cy + (g_ascent[f] + g_descent[f]) * size / 2;   // базова лінія так, щоб рядок стояв по центру cy
    for (const char* p = visible.c_str(); *p;) {
        const Glyph& g = glyph(nextCp(p), size, f);
        const int gx = int(std::round(px)) + g.ox, gy = int(std::round(base)) + g.oy;
        for (int yy = 0; yy < g.h; yy++)
            for (int xx = 0; xx < g.w; xx++) {
                const u8 v = g.bm[yy * g.w + xx];
                if (v) blend(gx + xx, gy + yy, c, v / 255.f);
            }
        px += g.adv;
    }
}

void setLang(int lang) { if (lang != g_lang) { g_lang = lang; g_glyphs.clear(); } }

float centerOfTop(float y, int size, Font f) {
    const float base = y + g_ascent[f] / (g_ascent[f] - g_descent[f]) * size;
    return base - (g_ascent[f] + g_descent[f]) * size / 2;
}

void textToRgba(u8* dst, int dw, int dh, const char* s, int size, Font f, float cx, float cy) {
    if (!dst || dw <= 0 || dh <= 0 || !s) return;
    const std::string str(s);
    const float w = textWidth(str, size, f);
    float px = cx - w / 2.f;
    const float base = cy + (g_ascent[f] + g_descent[f]) * size / 2.f;
    for (const char* p = str.c_str(); *p;) {
        const Glyph& g = glyph(nextCp(p), size, f);
        const int gx = int(std::round(px)) + g.ox, gy = int(std::round(base)) + g.oy;
        for (int yy = 0; yy < g.h; yy++) {
            const int dy = gy + yy;
            if (dy < 0 || dy >= dh) continue;
            for (int xx = 0; xx < g.w; xx++) {
                const int dx = gx + xx;
                if (dx < 0 || dx >= dw) continue;
                const u8 v = g.bm[yy * g.w + xx];
                if (!v) continue;
                u8* o = dst + (size_t(dy) * dw + dx) * 4;
                const u32 a = v + (u32(o[3]) * (255 - v) + 127) / 255;
                o[0] = o[1] = o[2] = 255; o[3] = u8(std::min<u32>(255, a));
            }
        }
        px += g.adv;
    }
}
}  // namespace gfx
