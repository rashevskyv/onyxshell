// Малювання оверлею: власний програмний рушій. Кадр збирається в буфері RGBA8 (з попередньо помноженою прозорістю),
// а потім переганяється у RGBA4444 шару — так краї й прозорість виходять гладкими навіть на 4-бітному кольорі.
#pragma once
#include <switch.h>
#include <string>
#include "../../source/style.hpp"

struct Col { float r, g, b, a; };
inline Col rgb(u32 hex, float a = 1.f) { return { ((hex >> 16) & 255) / 255.f, ((hex >> 8) & 255) / 255.f, (hex & 255) / 255.f, a }; }
inline Col alpha(Col c, float a) { c.a *= a; return c; }
inline Col mixc(Col a, Col b, float t) { return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t }; }

namespace gfx {
constexpr int W = 520, H = 720;   // панель керування (як Quick Access у Steam Deck): смуга 520×720 у спільному шарі 1280×720
void setLayerX(float x);          // де в кадрі 1280×720 стоїть смуга 520 px
void setLayerFull(bool full);

// Кадр екрана запуску гри в тому ж єдиному шарі 1280×720 (другий ViLayer для OverlayApplet система не показує):
// чорне тло + логотип + кадр анімації зі спільним плавним згасанням bgAlpha, як N_Root у SmaBase.bflyt.
void splashFrame(float bgAlpha,
                 const u8* logo, int lw, int lh, int lx, int ly, float logoItemAlpha,
                 const u8* movie, int mw, int mh, int mx, int my, float movieItemAlpha);

struct Part { const u8* rgba; int w, h, x, y; };
void partsFrame(float bgAlpha, const u8* bg, const Part* parts, int n, int first = 0, int last = H);   // тло на весь екран (lock_bg.hpp; nullptr — чорне) і картинки на ньому
bool init();            // шар над грою + кадрові буфери + шрифти
extern const char* g_why; extern Result g_whyRc;    // на якому кроці не вдалося створити шар (для журналу)
extern bool g_fullLayer;                            // запасний шлях: власний шар системного вікна на весь екран
void exit();
void begin();           // очистити до прозорого
void fade(float k);     // усе намальоване — прозорішим (0–1), перед end()
void end(int first=0,int last=H);             // перегнати в шар і показати
void waitVsync();       // до наступного кадру екрана (не довше 34 мс): рух рівний, без зайвих пробуджень
void clearShown();      // показати порожній (прозорий) кадр — оверлей сховано

void rect(float x, float y, float w, float h, Col c);
void round(float x, float y, float w, float h, float r, Col c, float sx = 1.f);   // sx — стиск по горизонталі (шар на весь екран)
void roundStroke(float x, float y, float w, float h, float r, float t, Col c);
void roundStrokeShimmer(float x, float y, float w, float h, float r, float t, u32 accent);   // рамка фокуса з кольору акценту (style::SHIMMER_*)
// Різнокольорова рамка (style::Wheel). Малювати останньою перед end(): turnWheel потім перефарбовує лише її пікселі й
// виводить лише її рядки, без перемальовування панелі. false — у кадрі такої рамки немає.
void roundStrokeWheel(float x, float y, float w, float h, float r, float t, double seconds);
bool turnWheel(double seconds);
void circle(float cx, float cy, float r, Col c);
void stripToRgba(u8* dst, int w, int h, int y0 = 0);                            // лівий верхній прямокутник смуги → RGBA (пряма прозорість)
void setActiveRows(int rows);                                       // скільки рядків зверху малюємо (решта — прозора й не виводиться)
void polygon(const float* xy, int n, Col c);                       // суцільний (і увігнутий) многокутник
void polygons(const float* xy, const int* counts, int nc, Col c);  // кілька контурів, отвори — за правилом парності
void line(float x1, float y1, float x2, float y2, float w, Col c);
void arc(float cx, float cy, float r, float a0, float a1, float w, Col c);      // кути в радіанах, a0 < a1
void tri(float x1, float y1, float x2, float y2, float x3, float y3, Col c);
// картинка RGBA8 (звичайна прозорість) у прямокутник із заокругленими кутами; a — загальна прозорість
void image(const u8* rgba, int sw, int sh, float x, float y, float w, float h, float r, float a = 1.f, float sx = 1.f);

enum Font { Medium, Semi };
void setLang(int lang);               // порядок системних шрифтів з ієрогліфами — під мову оболонки
enum Align { Left, Center, Right };
float textWidth(const std::string& s, int size, Font f = Medium);
void text(const std::string& s, int size, Font f, float x, float cy, Col c, Align a = Left, float maxw = 0);   // cy — центр рядка
float centerOfTop(float y, int size, Font f);       // cy для text(), щоб верх рядка був на y, — як nvgText з NVG_ALIGN_TOP у меню
void textToRgba(u8* dst, int dw, int dh, const char* s, int size, Font f, float cx, float cy);                  // білий рядок по центру у буфер RGBA8
}
