// Перегляд onyxoverlay на ПК: той самий код (source/main.cpp, source/gfx.cpp) з заглушками системних функцій (host/switch.h).
// Кадри пишуться в out/*.rgba (сирі RGBA 520×720); preview.py кладе їх на фон гри й зберігає PNG.
// Збирати: python preview/preview.py (викликає компілятор Visual Studio).
#define LOCK_CARD_PATH "out/lock_game.bin"
#define LOCK_BG_PATH "out/lock_bg.bin"
#include "host/switch.h"
#include <string>
#include <chrono>

inline void* framebufferBegin(Framebuffer* fb, u32* stride) {
    static u8 aux[1280 * 720 * 4];
    if (fb && fb->w != 1280) { *stride = fb->w * 4; return aux; }
    *stride = getenv("ONYX_FALLBACK") ? 1280 * 2 : 1280 * 4;
    return host::fb = host::fb == host::fbs[0] ? host::fbs[1] : host::fbs[0];
}

#define main overlay_main
#include "../source/gfx.cpp"
#include "../source/main.cpp"
#undef main

extern "C" { u64 __nx_vi_layer_id = 0; char* fake_heap_start = nullptr; char* fake_heap_end = nullptr; }

// Плеєр без MP3: кілька назв, трек на 1:15 з 3:50, хвиля — з умовної гучності
namespace music {
static View fake = [] {
    View v; v.count = 9; v.index = 2; v.playing = true; v.frame = 75 * 48000ULL; v.length = 230 * 48000ULL; v.volume = 45;
    v.title = "Night Drive — Neon Coast";
    for (int i = 0; i < 48; i++) v.envelope[i] = .35f + .45f * std::fabs(std::sin(i * .45f)) * (.6f + .4f * std::sin(i * .13f));
    return v;
}();
static const char* names[] = { "Low Tide — Paper Moons", "Glass Harbor — Afterglow", "Night Drive — Neon Coast", "Static Bloom — Signal",
                               "Velvet Hours — Slow Orbit", "North Pines — Long Way Home", "Mirror Lake — Quiet Rooms", "Amber Line — Rain Study", "Cold Arcade — Last Level" };
bool scan() { return true; }
View view() { return fake; }
std::string title(int i) { return i >= 0 && i < 9 ? names[i] : ""; }
void toggle() { fake.playing = !fake.playing; } void play(int i) { fake.index = i; } void step(int) {} void cycle() {}
void volume(int p) { fake.volume = std::clamp(p, 0, 100); } void seek(u64 f) { fake.frame = f; }
void mix(s16*, int) {} void pause() {}
}

// Шар на консолі блочно-лінійний (так само пише gfx.cpp): розгортаємо в звичайні рядки перед збереженням.
// Повертає розгорнуту копію кадру (сам буфер не чіпає: оверлей дописує в нього лише смугу панелі)
static const u8* unswizzle(u32 bpp) {
    const u32 stride = 1280 * bpp, wb = stride >> 6;
    static u8 lin[1280 * 720 * 4];
    for (u32 y = 0; y < 720; y++)
        for (u32 x = 0; x < stride; x += 16) {
            const u32 gob = ((y >> 7) * wb + (x >> 6)) * 16 + ((y >> 3) & 15);
            const u32 xi = x & 63, yi = y & 7;
            const u32 off = ((xi >> 5) << 8) | ((yi >> 1) << 6) | (((xi >> 4) & 1) << 5) | ((yi & 1) << 4);
            memcpy(lin + y * stride + x, host::fb + gob * 512 + off, 16);
        }
    return lin;
}

static void dump(const char* name) {
    const u8* lin = unswizzle(getenv("ONYX_FALLBACK") ? 2 : 4);
    std::string p = std::string("out/") + name + ".rgba";
    if (getenv("ONYX_FALLBACK")) {                                         // запасний шлях: кадр 1280×720 RGBA4444
        p = std::string("out/fb_") + name + ".rgba4444";
        if (FILE* f = fopen(p.c_str(), "wb")) { fwrite(lin, 1, size_t(1280) * 720 * 2, f); fclose(f); }
        return;
    }
    if (FILE* f = fopen(p.c_str(), "wb")) { fwrite(lin, 1, size_t(1280) * 720 * 4, f); fclose(f); }
}
// кілька «кадрів» по 16 мс — пружини доходять до кінця
static void settle(void (*frame)(float), int n = 120) { for (int i = 0; i < n; i++) { host::extraNs += 16'000'000ULL; frame(.016f); } }
static void press(u64 k) { host::fakeDown = k; handleButtons(k); }

int main(int argc, char** argv) {
    if (argc > 1) if (FILE* f = fopen(argv[1], "rb")) {                       // обкладинка гри — будь-який JPEG
        fseek(f, 0, SEEK_END); host::iconSize = size_t(ftell(f)); fseek(f, 0, SEEK_SET);
        host::iconJpg = (unsigned char*)malloc(host::iconSize); fread(host::iconJpg, 1, host::iconSize, f); fclose(f);
    }
    __appInit();                                                             // служби (заглушки) — як на консолі
    if (const char* l = getenv("ONYX_LANG")) { const int n = atoi(l); langs::load(n, true, EN, TR, g_text, TR_ROWS); gfx::setLang(n); }   // номер мови з langs.hpp
    if (!gfx::init()) { fprintf(stderr, "gfx init failed\n"); return 1; }
    printf("gfx: %s%s\n", gfx::g_why, gfx::g_fullLayer ? " (applet layer)" : "");
    ACCENT = rgb(0x6b9bff);
    auto open = [] { ui = Ui{}; ui.slide = { 1, 0 }; refresh();
                     ui.autoFill = ui.autoB; ui.planeFill = ui.plane; ui.brightShown = ui.bright; ui.volShown = ui.vol; };

    gfx::setLayerX(LX);                                                      // як show() в оверлеї
    open(); settle([](float dt) { draw(dt); }); dump("1_quick");
    if (getenv("ONYX_BENCH")) {                                              // заміри: скільки займає кадр і з чого він складається
        auto ms = [](auto f) { auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < 200; i++) f(); return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 200; };
        const double full = ms([] { draw(.016f); });
        const double out = ms([] { gfx::end(); });
        const double clr = ms([] { gfx::begin(); });
        printf("bench: draw() %.3f ms, of which end() %.3f ms, begin() %.3f ms, drawing %.3f ms\n", full, out, clr, full - out - clr);
        vui = {}; vui.on = true; vui.kind = 0; vui.level = 7; vui.max = 15; vui.slide = { 1, 0 }; vui.shown = 7 / 15.f;
        gfx::setLayerX((1280 - gfx::W) / 2.f);
        const double osdMs = ms([] { drawOsd(.016f); });
        static u8 movie[270 * 80 * 4]; for (auto& b : movie) b = 200;
        const double spl = ms([] { gfx::splashFrame(1.f, nullptr, 0, 0, 0, 0, 0, movie, 270, 80, 982, 626, 1.f); });
        printf("bench: osd %.3f ms, splash frame %.3f ms\n", osdMs, spl);
        gfx::setLayerX(LX);
        WHEEL = true; draw(.016f);
        printf("bench: wheel, full draw %.3f ms, turn only %.3f ms\n", ms([] { draw(.016f); }), ms([] { gfx::turnWheel(1.5); }));
        WHEEL = false;
    }
    press(HidNpadButton_AnyRight); settle([](float dt) { draw(dt); }); dump("2_focus_tile");
    press(HidNpadButton_AnyLeft);
    press(HidNpadButton_AnyDown); press(HidNpadButton_AnyDown); press(HidNpadButton_AnyDown);
    settle([](float dt) { draw(dt); }); dump("4_brightness_focus");
    press(HidNpadButton_AnyDown); press(HidNpadButton_AnyRight);
    settle([](float dt) { draw(dt); }); dump("6_power_button");
    openPower(); ui.slide = { .45f, 0 }; drawCurrent(.016f); dump("8_power_a_appearing");
    ui.slide = { 1, 0 }; settle([](float dt) { drawCurrent(dt); }); dump("8_power");
    gfx::setLayerX((1280 - gfx::W) / 2.f);                                   // як osd() в оверлеї
    vui = {}; vui.on = true; vui.kind = 0; vui.level = 7; vui.max = 15; vui.slide = { 1, 0 }; vui.shown = 7 / 15.f;
    settle([](float dt) { drawOsd(dt); }); dump("9_volume");
    vui.kind = 1; vui.icon = 0; vui.text = "Знімок збережено"; settle([](float dt) { drawOsd(dt); }); dump("10_toast");
    gfx::setLayerX((1280 - gfx::W) / 2.f);                                   // як повідомлення 55 в оверлеї
    gfx::clearShown();
    lui = {}; lui.on = true; lui.t0 = armGetSystemTick(); lui.fade = { 0, 0 };
    settle([](float dt) { drawLaunch(dt); }, 3); dump("11_launch_a_apart");          // ~0,05 с: половинки розсунуті
    settle([](float dt) { drawLaunch(dt); }, 37); dump("11_launch_b_snap");          // ~0,64 с: клацнули
    settle([](float dt) { drawLaunch(dt); }, 188); dump("11_launch_c_part");         // ~3,65 с: розходяться перед наступним «клац»
    { std::vector<u8> px(256 * 256 * 4);
      for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) { u8* p = &px[(y * 256 + x) * 4]; p[0] = u8(x); p[1] = u8(90 + y / 3); p[2] = u8(255 - y); p[3] = 255; }
      lockcard::write(0x0100000000010000ULL, 0, "Дуже довга назва гри, яка не вміститься", px.data(), 256, 256); }
    {   // умовний фон: темний градієнт із тонкими лініями — видно і різкість, і переходи кольору
        std::vector<u8> px(size_t(1280) * 720 * 4);
        for (int y = 0; y < 720; y++) for (int x = 0; x < 1280; x++) {
            u8* p = &px[(size_t(719 - y) * 1280 + x) * 4];
            const float l = std::fabs(std::fmod(y + 60 * std::sin(x * .006f) + 30 * std::sin(x * .017f), 90.f) - 45) < .8f ? .3f : 0;
            const float c[3] = { 19, 33 + x / 90.f, 45 + y / 40.f }, w[3] = { 159, 179, 189 };
            for (int k = 0; k < 3; k++) p[k] = u8(c[k] + (w[k] - c[k]) * l);
            p[3] = 255;
        }
        lockbg::write("test", px.data());
    }
    lockLoad(); refresh(); lk.app = 0x0100000000010000ULL; lk.on = lk.status = true; lk.n = 0; lockDraw(); lockDraw(); lk.n = 2; lockDraw(true); dump("19_lock"); lockDrop();
    lk.on = lk.plain = true; lk.a = .5f; lockShow(); dump("20_cover"); lockDrop(); gfx::clearShown();     // екран блокування після сну з гри
    gfx::setLayerX(LX);                                                      // стани батареї в рядку статусу
    host::pct = 9;   open(); settle([](float dt) { draw(dt); }, 20); dump("12_battery_low");
    host::pct = 64; host::charger = true; open(); settle([](float dt) { draw(dt); }, 20); dump("13_battery_charging");
    host::pct = 100; open(); settle([](float dt) { draw(dt); }, 20); dump("14_battery_full");
    gfx::setLayerX(LX);                                                      // плеєр: фокус на кнопці відтворення, потім на гучності
    host::pct = 64; host::charger = false; open(); musicTab(true); player.row = 1; player.col = 1;
    settle([](float dt) { drawMusic(dt, music::view(), false); }); dump("15_music");
    // відтворення: після повного кадру — кілька часткових (лише смуга хвилі), як в оверлеї на консолі
    for (int i = 0; i < 4; i++) { host::extraNs += 50'000'000ULL; drawMusic(.05f, music::view(), true); }
    dump("15b_music_partial");
    player.row = 2; settle([](float dt) { drawMusic(dt, music::view(), false); }); dump("16_music_volume");
    music::volume(100); settle([](float dt) { drawMusic(dt, music::view(), false); }); dump("16b_music_volume_max"); music::volume(45);
    player.row = 0; settle([](float dt) { drawMusic(dt, music::view(), false); }); dump("17_music_seek");
    music::fake.playing = false; player.row = 4; player.amp = 0;
    settle([](float dt) { drawMusic(dt, music::view(), false); }); dump("18_music_paused_list");
    music::fake.playing = true;
    gfx::setLayerX(LX);                                                      // вкладка Bluetooth: список, пошук, фокус на пристрої
    host::pct = 64; open(); setTab(2); bt.scanning = true; bt.deadline = ~0ULL; btRefresh();
    settle([](float dt) { drawBt(dt); }); dump("19_bluetooth");
    bt.row = 2; settle([](float dt) { drawBt(dt); }); dump("20_bluetooth_device");
    btKeys(HidNpadButton_Y);
    if (!bt.confirmForget || !bt.scanning) return 2;
    settle([](float dt) { drawBt(dt); }); dump("21_bluetooth_forget");
    btKeys(HidNpadButton_B);
    if (bt.confirmForget || bt.row!=2) return 3;
    btKeys(HidNpadButton_Y);
    host::btDevs[1].addr.address[5]^=1;
    btRefresh();
    if (bt.confirmForget || bt.row!=0) return 4;
    btStopScan();
    bt.row=0;
    bt.devs.resize(1);
    bt.devs.front().name="EDIFIER G2000";
    settle([](float dt) { drawBt(dt); }); dump("22_bluetooth_connected");
    // No Bluetooth reconnect: normal volume keys must always show the popup.
    BtVolumeSync sync;
    auto ms=[](u64 t){ return armNsToTicks(t*1000000ULL); };
    if (sync.suppress(0)) return 8;
    sync.begin(0);
    if (!sync.suppress(ms(1400)) || !sync.suppress(ms(1800)) || sync.suppress(ms(2400))) return 9;
    sync.begin(ms(3000));
    for (int t=3000; t<5800; t+=100) if (!sync.suppress(ms(t))) return 10;
    if (sync.suppress(ms(5800))) return 11;
    BtTouch touch;
    touch.begin(true,MX0+10,BT_LIST_Y+10);
    bt.devs[0].addr.address[0]^=1;
    touch.tap(1);
    if (bt.row!=0) return 5;
    bt.devs.resize(BT_ROWS+3);
    if (touch.scroll(10) || !touch.scroll(4*BT_STEP) || bt.first!=3) return 6;
    if (!touch.scroll(-BT_STEP) || bt.first!=0) return 7;
    btClose();
    // Різнокольорова рамка: turnWheel перефарбовує лише її. Після кожного часткового кадру на екрані має бути те саме,
    // що дає повне виведення смуги (інакше в одному з двох буферів лишилось старе).
    gfx::setLayerX(LX); WHEEL = true; open(); ui.row = 1; settle([](float dt) { draw(dt); }); dump("23_wheel");
    if (!getenv("ONYX_FALLBACK")) {
        const auto snap = [] { const u8* p = unswizzle(4); return std::vector<u8>(p, p + 1280 * 720 * 4); };
        const auto whole = [&] { const auto part = snap(); gfx::end(); gfx::end(); return part == snap(); };
        gfx::turnWheel(4.2); const auto first = snap();
        gfx::turnWheel(1.0); if (snap() == first) return 8;              // рамка справді обернулась
        gfx::turnWheel(4.2); if (snap() != first) return 9;              // і повернулась без сліду від попередніх кольорів
        musicTab(true); player.row = 1; player.col = 1; music::fake.playing = true;
        settle([](float dt) { drawMusic(dt, music::view(), false); });
        for (int i = 0; i < 12; i++) {                                   // хвиля й рамка — різні рядки, упереміш
            host::extraNs += 50'000'000ULL;
            if (i % 3 != 1) drawMusic(.05f, music::view(), true);
            if (i % 3 != 2) gfx::turnWheel(i * .4);
            if (i > 6 && !whole()) return 10;
        }
        for (int i = 0; i < 5; i++) { host::extraNs += 50'000'000ULL; drawMusic(.05f, music::view(), true); gfx::turnWheel(i * .4); }
        if (!whole()) return 11;
        dump("24_wheel_music");
    }
    WHEEL = false;
    printf("ok\n");
    return 0;
}
