#pragma once
#include <SDL.h>
#include <string>
#include <vector>
#include <functional>
#include <cstdint>
#include <algorithm>
#include "nanovg/nanovg.h"
#include "style.hpp"

// Шрифти й іконки вбудовані в romfs самої onyxshell.nro.
#define NXS_RES "romfs:/"

struct Color { Uint8 r, g, b, a; };
inline Color rgb(uint32_t hex, Uint8 a = 255) { return { Uint8(hex >> 16), Uint8(hex >> 8), Uint8(hex), a }; }
inline Color withA(Color c, float a) { c.a = Uint8(std::clamp(a, 0.f, 1.f) * c.a); return c; }
// Той самий колір зі зсувом відтінку (див. style::hueShift)
inline Color hueShift(Color c, float deg, float val = 1.f) { return rgb(style::hueShift((unsigned(c.r) << 16) | (unsigned(c.g) << 8) | c.b, deg, val), c.a); }
inline Color mix(Color a, Color b, float t) {
    auto l = [t](Uint8 x, Uint8 y) { return Uint8(x + (y - x) * t); };
    return { l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), l(a.a, b.a) };
}

// Графіка на NanoVG поверх deko3d: усе векторне згладжене, рух на частки пікселя.
namespace gfx {
    extern NVGcontext* vg;
    constexpr int W = 1280, H = 720;

    bool init();
    void shutdown();
    // Відпустити відеокарту цілком і віддати її пам'ять системі (перед важким системним вікном) — і підняти знову.
    // Після acquire усі старі Image порожні: меню довантажує їх само (App::graphicsReset).
    void release();
    bool acquire();
    bool ready();     // графіка зараз є
    void setDocked(bool docked);
void beginFrame();
    void setUnderlay(std::function<void()> f);   // малювати до NanoVG (шейдерний фон)
    void hideUnderlay(bool on);                   // екран повністю закритий (налаштування) — шейдерний фон не рахувати
    void drawTopo(float t);                       // фон «Топографія» шейдером
    bool topoAvailable();
    void endFrame(bool capture = false);
    void finishFrame();                          // дочекатись, поки відеокарта закінчить усе, що їй дали
    void beginHidden();                           // кадр, якого не буде на екрані (лише прочитати пікселі): далі — endHidden
    void endHidden(std::vector<uint8_t>& rgba);  // закінчити кадр, не показуючи: пікселі W×H, рядки знизу вгору

    enum Weight { Regular = 0, Medium = 1, Semi = 2 };
    enum Align { Left = 0, Center = 1, Right = 2 };

    int  textWidth(const std::string& s, int size, Weight w);
    void text(const std::string& s, int size, Weight w, float x, float y, Color c, Align a = Left, int maxw = 0);
    void cjkFonts(int lang);                      // порядок системних шрифтів з ієрогліфами — під мову оболонки
    std::string ellipsize(const std::string& s, int size, Weight w, int maxw);
    std::vector<std::string> wrap(const std::string& s, int size, Weight w, int maxw, int maxLines = 0);   // по словах, а японською й китайською — між знаками; не влазить у maxLines — останній рядок з трикрапкою
    void textMid(const std::string& s, int size, Weight w, float x, float cy, Color c, Align a = Left, int maxw = 0);   // cy — центр рядка
    void textCentered(const std::string& s, int size, Weight w, float cx, float cy, Color c);   // точно по центру видимих літер
    void letterCentered(const std::string& s, int size, Weight w, float cx, float cy, Color c);   // одна літера: центр за її шириною, без округлення до пікселя

    void fillRect(float x, float y, float w, float h, Color c);
    void fillRound(float x, float y, float w, float h, float r, Color c);
    void strokeRound(float x, float y, float w, float h, float r, float t, Color c);   // лінія всередину
    void fillCircle(float cx, float cy, float r, Color c);
    void strokeCircle(float cx, float cy, float r, float t, Color c);
    void line(float x1, float y1, float x2, float y2, float t, Color c);
    void polyline(const float* xy, int n, float t, Color c);
    void polygon(const float* xy, int n, Color c);
    void radial(float cx, float cy, float r, Color inner, bool additive);
    void scissor(float x, float y, float w, float h);
    void resetScissor();

    // Покоління графіки: щоразу, як меню відпускає й знову піднімає відеокарту (release/acquire), воно зростає.
    // Картинка з минулого покоління вже не існує: вважається порожньою, її не малюють і не видаляють (id міг дістатись новій).
    extern uint32_t generation;
    struct Image { int id = 0, w = 0, h = 0; uint32_t tone = 0; uint32_t gen = 0;   // tone — яскравий колір картинки (для акценту від гри)
                   explicit operator bool() const { return id != 0 && gen == generation; } };
    Image imageFromMemory(const void* data, size_t size, bool nearest = false);
    // Лише процесор, без відеокарти — можна з будь-якого потоку: розпакувати обкладинку в RGBA і порахувати її колір
    bool  decodeCover(const void* data, size_t size, int& w, int& h, std::vector<uint8_t>& px, uint32_t& tone);
    Image imageRGBA(int w, int h, const uint8_t* rgba, bool nearest);
    void  updateImage(const Image& img, const uint8_t* rgba);
    void  freeImage(Image& img);
    void  image(const Image& img, float x, float y, float w, float h, float radius = 0, float alpha = 1);
    void  imageCircle(const Image& img, float cx, float cy, float r, float part);           // круг із середини картинки: part — частка її ширини
    void  imageCover(const Image& img, float alpha = 1);                                  // на весь екран
    void  imageFill(const Image& img, float x, float y, float w, float h, float radius, float alpha = 1);   // заповнити рамку з обрізанням, як cover
    // Мініатюра, намальована в окрему текстуру (до beginFrame, не всередині кадру): спершу under — шейдер на всю текстуру,
    // потім draw — NanoVG у координатах екрана 1280×720. Текстура з mip-рівнями, тож у малій картці без «драбинок».
    // transparent — шар із прозорим тлом (пікселі з домноженою прозорістю), а не картинка на чорному
    Image renderThumb(int w, int h, const std::function<void()>& under, const std::function<void()>& draw, bool transparent = false);
    void drawTopoRaw(float t);                    // «Топографія» в поточний кадровий буфер, без копіювання на екран
}
