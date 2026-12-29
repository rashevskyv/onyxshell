// Малювання головного екрана: верхній рядок, ряд ігор, меню-значки, підказки, бібліотека, блокування.
#include "app.hpp"
#include "nvg_pen.hpp"
#include "covers.hpp"
#include "lock_card.hpp"
#include "lock_bg.hpp"
#include "ports.hpp"
#include "update.hpp"

namespace ui {

void App::icon(int i, float cx, float cy, float size, Color c) { NvgPen p(c); icons::draw(p, icons::Id(i), cx, cy, size); }

// ---------- малювання ----------
// Кнопка-підказка як на Switch: білий кружок із темною літерою; + і − намальовані лініями, рівно по центру.
void App::keyGlyph(const std::string& k, float& x, float y, bool measureOnly, float& width) {
    const float D = 26;
    bool wide = k.size() > 1 && k != "−";
    float w = wide ? std::max(D, textWidth(k, 12, Semi) + 16.f) : D;
    width = w;
    if (measureOnly) return;
    float cy = y + D / 2;
    fillRound(x, y, w, D, D / 2, INK);
    Color dark = rgb(0x000000);
    if (k == "+") { line(x + w / 2 - 5.5f, cy, x + w / 2 + 5.5f, cy, 2.2f, dark); line(x + w / 2, cy - 5.5f, x + w / 2, cy + 5.5f, 2.2f, dark); }
    else if (k == "−") line(x + w / 2 - 5.5f, cy, x + w / 2 + 5.5f, cy, 2.2f, dark);
    else letterCentered(k, 13, Semi, x + w / 2, cy, dark);
    x += w;
}

// Рядок статусу: годинник, Wi-Fi (або літак), відсоток, батарея — праворуч від right. Повертає лівий край.
// Ті самі розміри й кольори, що в оверлеї (overlay/source/main.cpp, drawStatus).
float App::drawStatus(float right, float cy, bool interactive, bool withClock) {
    using namespace style;
    const bool low = pw.percent <= 15 && !pw.charger;
    const Color dim = rgb(C_ICON_DIM);
    // батарея — за стоковим значком (icons::battery): біла; мало заряду — червона; зарядка — зелена з блискавкою
    const float bh = 18, bw = bh * 54 / 32;
    float x = right - bw;
    {
        NvgPen frame(low ? rgb(C_BAT_LOW) : INK), level(pw.charger ? rgb(C_BAT_CHARGE) : low ? rgb(C_BAT_LOW) : INK), bolt(INK), edge(rgb(0x000000));
        icons::battery(frame, level, pw.charger ? &bolt : nullptr, &edge, x, cy - bh / 2, bh, pw.percent / 100.f);
    }
    const float batX = x;
    // відсоток: число й дрібніший «%»
    const Color pc = low ? rgb(C_BAT_LOW) : INK;
    x -= 10;
    textMid("%", 12, Medium, x, cy + 2, pc, Right);
    x -= textWidth("%", 12, Medium) + 1;
    const std::string num = std::to_string(pw.percent);
    textMid(num, 18, Medium, x, cy, pc, Right);
    x -= textWidth(num, 18, Medium);
    if (interactive) hits.push_back({ { x - 6, cy - 30, right - x + 6, 60 }, HTopIcon, 1, 0 });   // батарея -> швидкі налаштування
    (void)batX;
    // Wi-Fi 24×20: три дуги й крапка; світиться стільки дуг, скільки рівнів сигналу; без мережі — усе тьмяне
    x -= 14 + 24;
    const float wx = x;
    if (nt.airplane) {
        const float cx = wx + 12, cyy = cy;
        line(cx, cyy - 9.5f, cx, cyy + 6.5f, 2.4f, INK);
        line(cx - 10, cyy + 2.5f, cx, cyy - 3.5f, 2.4f, INK); line(cx, cyy - 3.5f, cx + 10, cyy + 2.5f, 2.4f, INK);
        line(cx - 4.5f, cyy + 9.5f, cx, cyy + 6, 2.4f, INK); line(cx, cyy + 6, cx + 4.5f, cyy + 9.5f, 2.4f, INK);
    } else {
        const bool conn = nt.wifiEnabled && nt.connected;
        for (int p = 0; p < 3; p++) {                             // сектор — є з'єднання; середня — 2 рівні; зовнішня — 3 (той самий значок, що в оверлеї)
            NvgPen pen(conn && (p == 0 || nt.bars >= p + 1) ? INK : dim);
            icons::wifiPart(pen, p, wx + 12, cy, 26);
        }
    }
    if (interactive) hits.push_back({ { wx - 6, cy - 30, 36, 60 }, HTopIcon, 2, 0 });              // Wi-Fi -> Налаштування → Інтернет
    if (nt.headset) {                                         // Bluetooth-навушники: ліворуч від Wi-Fi (такий самий значок, як в оверлеї)
        const float hx = x - 20;
        NvgPen pen(INK);
        icons::headset(pen, hx, cy);
        x -= 30;
    }
    if (!withClock) return x;                                 // екран блокування: там свій великий годинник
    // годинник
    x -= 14;
    const int cw = textWidth(clockStr, 20, Semi);
    textMid(clockStr, 20, Semi, x, cy, INK, Right);
    return x - cw;
}

// Повідомлення там, де верхнього рядка з «островом» немає: налаштування й сторінки перевірки
void App::drawNotice(float dt) {
    if (islandT <= 0) return;
    islandT -= dt;
    const std::string s = ellipsize(islandMsg, 18, Medium, 1040);
    const float a = std::min(1.f, islandT * 4), w = textWidth(s, 18, Medium) + 48;
    fillRound(640 - w / 2, 630, w, 44, 22, withA(rgb(C_DIALOG_HI), a));
    textMid(s, 18, Medium, 640, 652, withA(INK, a), Center);
}

void App::drawTop(float dt) {
    // профіль: лише аватар в обводці кольору підкладки (як капсула доку), без імені — як на Switch 2; фокус — переливна рамка
    const float AV = 44, RING = 5;
    const float acx = EDGE + AV / 2, acy = TOP_Y;
    const std::string uname = curUser >= 0 ? users[curUser].name : T("Гравець");
    const float ps = pressScale("top"), ar = AV / 2 * ps;
    // ліва капсула: аватар, а коли гра запущена — він і «Грає» (обкладинка) на одній підкладці;
    // «острів» розгортає її праворуч під подію (повідомлення, завантаження оновлення), обкладинка лишається.
    const bool playing = playingPill();
    std::string itext; int prog = -1;
    if (islandT > 0) { islandT -= dt; itext = islandMsg; }
    else if (update::status() == update::Downloading) { prog = std::clamp(update::progress(), 0, 100); itext = i18n::fmt("Оновлення · %d%%", prog); }
    const bool open = !itext.empty();
    islandA = approach(islandA, open ? 1.f : 0.f, dt, open ? 12.f : 8.f);
    const bool hasUpdate = topShown(TopUpdate);
    const float playW = playing ? playingWidth() : 0.f;
    constexpr float ISLAND_MAX = 240;                        // «острів» не ширший: довше — трикрапкою
    const float px = acx + AV / 2 + RING + 10, lead =   // +10: рамки фокуса аватара й «Грає» не заходять одна на одну
                 playing ? 49.f : 8.f + (prog >= 0 ? 16.f : 0.f);   // lead — до тексту (після обкладинки)
    const float want = open ? std::min(ISLAND_MAX + (playing ? 41.f : 0.f), lead + textWidth(itext, 15, Medium) + 14) : playW + (hasUpdate ? updateWidth() : 0.f);
    islandW = approach(islandW, want, dt, 12);
    const float pw = islandW;
    if (pw > 1) backing(acx - AV / 2 - RING, acy - AV / 2 - RING, px + pw + 6 - (acx - AV / 2 - RING), AV + 2 * RING, AV / 2 + RING, 175);
    else backing(acx - ar - RING, acy - ar - RING, 2 * (ar + RING), 2 * (ar + RING), ar + RING, 175);
    if (curUser >= 0 && avatars[curUser]) image(avatars[curUser], acx - ar, acy - ar, 2 * ar, 2 * ar, ar);
    else { fillCircle(acx, acy, ar, rgb(C_ROW_HI)); textCentered(firstLetter(uname), 18, Semi, acx, acy, INK); }
    if (topOn(TopAvatar)) {
        const float fr = ar + RING + 4 + FOCUS_W;
        shimmerStroke(1.f, acx - fr, acy - fr, 2 * fr, 2 * fr, fr);
    }
    hits.push_back({ { acx - AV / 2 - 8, acy - AV / 2 - 8, AV + 16, AV + 16 }, HTopItem, TopAvatar, 0 });
    if (users.size() > 1 && curUser >= 0) {                  // кілька профілів: ім'я під аватаром і стрілка — видно, що профіль можна змінити
        const std::string nm = ellipsize(uname, 14, Medium, 130);
        const float lh = 26, lw = textWidth(nm, 14, Medium) + 40, lx = acx - AV / 2 - RING, ly = acy + AV / 2 + RING + 6;
        backing(lx, ly, lw, lh, lh / 2, 175);
        textMid(nm, 14, Medium, lx + 14, ly + lh / 2, INK, Left, int(lw));
        const float ax = lx + lw - 16, ay = ly + lh / 2;
        line(ax - 4, ay - 2, ax, ay + 2, 2, INK); line(ax, ay + 2, ax + 4, ay - 2, 2, INK);
        hits.push_back({ { lx, ly, lw, lh }, HTopItem, TopAvatar, 0 });
    }
    if (playing && pw > 30) drawPlaying(px, acy, 1 - islandA);
    if (hasUpdate && islandA < .99f) drawUpdate(px + playW, acy, (1 - islandA) * std::clamp(pw / std::max(1.f, want), 0.f, 1.f));
    if (islandA > .01f && pw > lead) {                       // текст «острова» — у межах капсули, що розгортається
        if (open) islandShown = itext;
        scissor(px, acy - 24, pw, 48);
        if (prog >= 0) {                                     // кільце прогресу: довкола обкладинки чи маленьке перед текстом
            nvgBeginPath(vg); nvgArc(vg, playing ? px + 22 : px + 14, acy, playing ? 20.f : 7.f, -NVG_PI / 2, -NVG_PI / 2 + 2 * NVG_PI * prog / 100.f, NVG_CW);
            nvgStrokeColor(vg, nvgRGBAf(1, 1, 1, islandA)); nvgStrokeWidth(vg, 2.5f); nvgStroke(vg);
        }
        const float tx = px + lead;
        textMid(ellipsize(islandShown, 15, Medium, ISLAND_MAX + (playing ? 41.f : 0.f) - lead - 14), 15, Medium, tx, acy, withA(INK, islandA), Left, int(pw - lead - 8));
        resetScissor();
    }

    // праворуч — лише статус; значки (Альбом, Kefir Hub, пошук, налаштування, живлення) — у доці внизу (drawDock)
    tabsL = (pw > 1 ? px + pw + 6 : acx + AV / 2 + RING) + 14;
    tabsR = drawStatus(1280 - EDGE, TOP_Y, true, true) - 24;   // статус без підкладки; поле справа — як зліва до аватара
}

// Підкладка капсул (аватар, вкладки, док): скрізь однакова — напівпрозора чорна або колір, який задає сам фон
void App::backing(float x, float y, float w, float h, float r, int alpha) {
    const uint32_t own = bgs.empty() ? 0 : bgs[bgIndex].capsule;
    fillRound(x, y, w, h, r, own ? rgb(own) : rgb(0x000000, Uint8(alpha)));
}

// Рух значка доку, коли на нього прийшов фокус, як у стоковому HOME; t — секунди від початку. Завжди згасає до спокою.
constexpr float DOCK_MOVE = 1.5f;
struct Motion { float rot = 0, dy = 0, scale = 1; };
static Motion dockMotion(int icon, float t) {
    const auto hop = [t](float len) { return std::sin(std::min(t / len, 1.f) * NVG_PI); };   // один плавний горбик
    switch (icon) {
    case icons::Album:    return { -.22f * std::exp(-7 * t) * std::cos(14 * t), 0, 1 + .08f * std::exp(-6 * t) };   // нахил і вирівнювання
    case icons::Kefir: case icons::Homebrew: return { 0, -6 * hop(.32f), 1 + .06f * std::exp(-6 * t) };             // підстрибує
    case icons::Search:   return { .35f * std::exp(-5 * t) * std::sin(18 * t) };                                    // лупа погойдується
    case icons::Settings: { const float u = std::min(t / .55f, 1.f) - 1; return { NVG_PI / 4 * u * u * (2.70158f * u + 1.70158f) }; }   // на зубець (45°) з перельотом
    case icons::Power:    return { 0, 4 * hop(.3f) };                                                              // «кивок» униз
    }
    return {};
}

// Док — пігулка по центру під сіткою (кнопки як на класичному Switch, але однією капсулою, як решта меню). Стіком: ↓ з нижнього ряду (окремим натисканням) —
// на кнопку під вибраною плиткою, ↑ — назад у сітку. Рамка не їде між кнопками, а вистрибує на новій і пружинисто сідає.
void App::drawDock(float dt) {
    constexpr float B = 72, P = 8, H = 64, Y = 624;          // над підказками (центр 688) з проміжком 20
    struct Button { int item, icon; const char* key; };
    const Button buttons[] = { { TopAlbum, icons::Album, "topalbum" }, { TopKefir, kefir ? icons::Kefir : icons::Homebrew, "topkefir" },
                               { TopSearch, icons::Search, "topsearch" }, { TopSettings, icons::Settings, "topset" }, { TopPower, icons::Power, "toppower" } };
    int n = 0;
    for (const auto& b : buttons) n += topShown(b.item);
    const float w = n * B + 2 * P;
    float cx = 640 - w / 2 + P + B / 2;
    backing(640 - w / 2, Y - H / 2, w, H, H / 2);

    const int focus = zone == ZTop && topSel >= TopAlbum ? topSel : -1;
    if (focus != dockFocus && focus >= 0) { dockPop = { 1.28f, 0.f }; dockMove = focus; dockMoveT = 0; }
    dockFocus = focus;
    dockPop.step(1.f, dt, 6.f, .42f);
    dockMoveT = std::min(dockMoveT + dt, DOCK_MOVE);
    for (int k = 0; k < int(std::size(buttons)); k++) {
        const Button& b = buttons[k];
        if (!topShown(b.item)) continue;
        const bool on = b.item == focus;
        dockGrow[k].step(on ? 1.06f : 1.f, dt, 6.5f, .4f);
        const float ps = pressScale(b.key);
        const Motion m = b.item == dockMove && dockMoveT < DOCK_MOVE ? dockMotion(b.icon, dockMoveT) : Motion{};
        if (m.rot != 0) { nvgSave(vg); nvgTranslate(vg, cx, Y); nvgRotate(vg, m.rot); nvgTranslate(vg, -cx, -Y); }
        const float size = ps * dockGrow[k].x * m.scale;
        const bool color = b.item == TopKefir && kefir && !cfg.kefirLetter;       // справжній значок Kefir Hub (кольоровий) замість літери
        if (color && !kefirIconTried) {
            const auto jpg = sys::nroIconJpg("sdmc:/hbmenu.nro");
            kefirIconTried = jpg.empty() || covers::request(kKefirIconKey, jpg);   // черга повна — спитаємо в наступному кадрі
        }
        // Значок — круг діаметром 199 з 256 точок на темно-зеленому тлі: беремо лише круг (196 — без зеленої облямівки) і на 20 % більшим
        if (color && kefirIcon) imageCircle(kefirIcon, cx, Y + m.dy, 19 * size, 196.f / 256);
        else icon(b.icon, cx, Y + m.dy, 32 * size, INK);
        if (m.rot != 0) nvgRestore(vg);
        if (on) {
            const float fr = (H / 2 - 4 + FOCUS_W) * dockPop.x * ps;
            shimmerStroke(1.f, cx - fr, Y - fr, 2 * fr, 2 * fr, fr);
        }
        dockX[b.item] = cx;
        hits.push_back({ { cx - B / 2, Y - H / 2, B, H }, HTopItem, b.item, 0 });
        cx += B;
    }
}

void App::pillRing(float cx, float cy, float w, float h, float a) {
    w += 2 * (4 + FOCUS_W); h += 2 * (4 + FOCUS_W);
    shimmerStroke(a, cx - w / 2, cy - h / 2, w, h, h / 2);
}

// Запущена гра — біля аватара: кругла обкладинка й «Грає» (підкладка спільна з аватаром). Фокус — переливна рамка.
float App::playingWidth() { return 49 + textWidth(T("Грає"), 19, Semi) + 16; }   // обкладинка 34 з полями, відступ 10, текст, поле 16

float App::drawPlaying(float x, float cy, float labelA) {
    const Playing run = playing();
    constexpr float H = 44, C = 34;
    const float w = playingWidth(), ps = pressScale("playing"), sh = H * ps, sw = w * ps;
    const float ccx = x + H / 2, cr = C / 2 * ps;
    if (run.icon && *run.icon) image(*run.icon, ccx - cr, cy - cr, 2 * cr, 2 * cr, cr);
    else { fillCircle(ccx, cy, cr, run.icon ? run.tint : rgb(C_ROW_HI)); if (!run.name.empty()) textCentered(firstLetter(run.name), 15, Semi, ccx, cy, INK); }
    if (labelA > .01f) textMid(T("Грає"), 19, Semi, x + H / 2 + C / 2 + 10, cy, withA(rgb(C_BAT_CHARGE), labelA));
    if (topOn(TopPlaying)) {
        pillRing(x + w / 2, cy, sw, sh);
    }
    hits.push_back({ { x, cy - H / 2, w, H }, HTopItem, TopPlaying, 0 });
    return w;
}

// «Є оновлення»: висить, доки завантажену версію не встановлять. Перше торкання виділяє, друге (або A) відкриває вікно.
float App::updateWidth() { return textWidth(T("Є оновлення"), 15, Medium) + 32; }

void App::drawUpdate(float x, float cy, float a) {
    constexpr float H = 44;
    const float w = updateWidth(), ps = pressScale("topupdate");
    textMid(T("Є оновлення"), 15, Medium, x + w / 2, cy, withA(INK, a * a), Center);
    if (topOn(TopUpdate)) pillRing(x + w / 2, cy, w * ps, H * ps, a);
    hits.push_back({ { x, cy - H / 2, w, H }, HTopItem, TopUpdate, 0 });
}

void App::drawHints() {
    struct Hint { const char* k; const char* l; };
    Hint h[6]; int hn = 0;
    auto add = [&](const char* k, const char* l) { if (hn < 6) h[hn++] = { k, l }; };
    switch (zone) {
    case ZTop:
        add("B", T("Назад"));
        if ((topSel == TopPlaying && topShown(TopPlaying)) || (topSel == TopKefir && kefirRunning())) { add("X", T("Закрити")); add("A", T("Продовжити")); }
        else add("A", topSel == TopAvatar ? T("Змінити профіль") : topSel == TopTabs ? T("Вибрати") : T("Відкрити"));
        break;
    case ZModal: add("B", T("Назад")); add("A", "OK"); break;
    case ZMove: add("B", T("Скасувати")); add("L R", T("Перемістити")); add("A", T("Готово")); break;
    case ZSet:
        if (!setInItems) { add("B", T("Назад")); add("A", T("Вибрати")); }
        else {
            SetKind kd = sets[si].items[sj].kind;
            if (sliding()) { add("B", T("Готово")); add("← →", T("Змінити")); break; }
            add("B", T("Назад"));
            if (kd == SChoice) add("A", T("Змінити"));
            else if (kd != SInfo && kd != SVersion && kd != SNews && kd != SStatus) add("A", kd == SToggle ? T("Змінити") : "OK");
        }
        break;
    case ZLib:
        if (!query.empty()) add("B", T("Скинути пошук"));
        add("−",T("Вкладка"));
        if (libraryCount()) {
            add("Y", T("Сортування"));
            const bool active = libraryActive();
            add("+", T("Опції"));
            add("X", active ? T("Закрити") : T("Нижня панель"));
            add("A", active ? T("Продовжити") : T("Запустити"));
        } else if (collOf(libTab) >= 0) add("A",T("Змінити склад"));
        break;
    case ZLock: case ZTest: break;
    case ZBg:
        add("B", T("Назад"));
        if (bgAlbum) { if (!albumShots.empty()) add("A", T("Зробити фоном")); }
        else {
            if (bgSel > 0 && bgSel - 1 < int(bgs.size()) && bgs[bgSel - 1].isFile()) add("X", T("Видалити"));
            add("A", bgSel == 0 ? T("Відкрити") : T("Вибрати"));
        }
        break;
    }
    const float cy = 720 - 32, gy = cy - 13;

    // Зліва внизу (як на Switch 2): індикатор активних контролерів (портатив, пара Joy-Con, геймпад або 1 Joy-Con)
    if (zone != ZLock && zone != ZSet && !bgOpen && setA < .5f) {
        // тьмяніший за підказки (мінімалізм): видно завжди, але не тягне погляд
        const NVGcolor inkC = nvgRGBA(INK.r, INK.g, INK.b, Uint8(INK.a * .6f));
        const NVGcolor okC = nvgRGBA(0x5c, 0xcf, 0x5a, 170), lowC = nvgRGBA(0xe5, 0x53, 0x4b, 200);
        const NVGcolor dimC = nvgRGBA(INK3.r, INK3.g, INK3.b, Uint8(INK3.a * .42f));
        auto bars = [&](int bat, auto rectFn) {                   // згруповані виклики: щонайбільше 2 nvgFill замість 4
            bat = std::clamp(bat, 0, 4);
            if (bat > 0) {
                nvgBeginPath(vg);
                for (int i = 0; i < bat; i++) rectFn(i);
                nvgFillColor(vg, bat <= 1 ? lowC : okC); nvgFill(vg);
            }
            if (bat < 4) {
                nvgBeginPath(vg);
                for (int i = bat; i < 4; i++) rectFn(i);
                nvgFillColor(vg, dimC); nvgFill(vg);
            }
        };
        auto hBars = [&](float x0, float y0, int bat, float bw = 5.8f, float gap = 2.4f) {
            bars(bat, [&](int i) { nvgRoundedRect(vg, x0 + i * (bw + gap), y0, bw, 3.6f, 1.2f); });
        };
        auto vBars = [&](float x0, float yBot, int bat) {
            bars(bat, [&](int i) { nvgRoundedRect(vg, x0, yBot - (i + 1) * 5.8f + 1.4f, 4.2f, 4.0f, 1.2f); });
        };
        if (pads.pro) {                                           // геймпад / Pro Controller з ручками + 4 поділки зверху
            const float gx = EDGE + 2, gy0 = cy - 7;
            hBars(gx + 3, gy0 - 10, pads.proBat, 6.f, 2.5f);
            nvgBeginPath(vg);
            nvgMoveTo(vg, gx + 9, gy0);
            nvgLineTo(vg, gx + 27, gy0);
            nvgQuadTo(vg, gx + 33, gy0, gx + 34.5f, gy0 + 6);
            nvgLineTo(vg, gx + 36, gy0 + 15);
            nvgQuadTo(vg, gx + 36.5f, gy0 + 20, gx + 32, gy0 + 20);
            nvgQuadTo(vg, gx + 29, gy0 + 20, gx + 26.5f, gy0 + 14.5f);
            nvgLineTo(vg, gx + 24, gy0 + 13.5f);
            nvgLineTo(vg, gx + 12, gy0 + 13.5f);
            nvgLineTo(vg, gx + 9.5f, gy0 + 14.5f);
            nvgQuadTo(vg, gx + 7, gy0 + 20, gx + 4, gy0 + 20);
            nvgQuadTo(vg, gx - 0.5f, gy0 + 20, gx, gy0 + 15);
            nvgLineTo(vg, gx + 1.5f, gy0 + 6);
            nvgQuadTo(vg, gx + 3, gy0, gx + 9, gy0);
            nvgClosePath(vg);
            nvgCircle(vg, gx + 11, gy0 + 6.5f, 2.2f); nvgPathWinding(vg, NVG_HOLE);
            nvgCircle(vg, gx + 25, gy0 + 7.5f, 2.0f); nvgPathWinding(vg, NVG_HOLE);
            nvgFillColor(vg, inkC); nvgFill(vg);
            hits.push_back({ { EDGE - 8, cy - 24, 56, 48 }, HTopIcon, 3, 0 });
        } else if (pads.left && pads.right) {                     // пара знятих Joy-Con L + R — обидві половинки за один nvgFill
            const float topY = cy - 12, H0 = 24, W0 = 11.5f, t = 2.2f, R = 5.8f, lx = EDGE + 8, rx = lx + W0 + 4.5f;
            vBars(EDGE, topY + H0, pads.leftBat);
            nvgBeginPath(vg);
            nvgRoundedRectVarying(vg, lx, topY, W0, H0, R, 1.2f, 1.2f, R);
            nvgRoundedRectVarying(vg, lx + t, topY + t, W0 - 2 * t, H0 - 2 * t, R - t, 0, 0, R - t); nvgPathWinding(vg, NVG_HOLE);
            nvgCircle(vg, lx + W0 * .5f, topY + 7.6f, 2.0f); nvgPathWinding(vg, NVG_SOLID);
            nvgRoundedRectVarying(vg, rx, topY, W0, H0, 1.2f, R, R, 1.2f);
            nvgCircle(vg, rx + W0 * .5f, topY + 15.2f, 2.15f); nvgPathWinding(vg, NVG_HOLE);
            nvgFillColor(vg, inkC); nvgFill(vg);
            vBars(rx + W0 + 3.8f, topY + H0, pads.rightBat);
            hits.push_back({ { EDGE - 8, cy - 24, 62, 48 }, HTopIcon, 3, 0 });
        } else if (pads.left || pads.right) {                     // один горизонтальний Joy-Con — весь силует за один nvgFill
            const float sx = EDGE + 2, sy = cy - 5, W0 = 32, H0 = 15, t = 2.2f;
            hBars(sx + 1, sy - 10, pads.left ? pads.leftBat : pads.rightBat, 5.8f, 2.4f);
            nvgBeginPath(vg);
            nvgRoundedRectVarying(vg, sx, sy, W0, H0, 1.5f, 1.5f, 7.5f, 7.5f);
            nvgRoundedRectVarying(vg, sx + t, sy + t, W0 - 2 * t, H0 - 2 * t, 0, 0, 5.3f, 5.3f); nvgPathWinding(vg, NVG_HOLE);
            nvgCircle(vg, sx + 9.5f, sy + 7.5f, 2.1f); nvgPathWinding(vg, NVG_SOLID);
            nvgCircle(vg, sx + 22.5f, sy + 7.5f, 1.6f); nvgPathWinding(vg, NVG_SOLID);
            nvgFillColor(vg, inkC); nvgFill(vg);
            hits.push_back({ { EDGE - 8, cy - 24, 52, 48 }, HTopIcon, 3, 0 });
        } else {                                                  // портатив: увесь корпус Switch зі стіками й екраном за один nvgFill
            const float hx = EDGE, topY = cy - 12, H0 = 24, W0 = 52, jw = 11.5f, t = 2.2f, R = 6.2f;
            nvgBeginPath(vg);
            nvgRoundedRect(vg, hx, topY, W0, H0, R);
            nvgRoundedRectVarying(vg, hx + t, topY + t, jw - 1.5f * t, H0 - 2 * t, R - t, 0, 0, R - t); nvgPathWinding(vg, NVG_HOLE);
            nvgCircle(vg, hx + jw * .5f + .3f, topY + 7.6f, 2.0f); nvgPathWinding(vg, NVG_SOLID);
            nvgRoundedRect(vg, hx + jw + .5f * t, topY + t, W0 - 2 * jw - .5f * t, H0 - 2 * t, 1.f); nvgPathWinding(vg, NVG_HOLE);
            nvgCircle(vg, hx + W0 - jw * .5f, topY + 15.2f, 2.15f); nvgPathWinding(vg, NVG_HOLE);
            nvgFillColor(vg, inkC); nvgFill(vg);
            hits.push_back({ { EDGE - 8, cy - 24, 68, 48 }, HTopIcon, 3, 0 });
        }
    }
    float x = 1280 - EDGE;
    hintHits.clear();
    // На головному екрані підказки згасають через 3,5 с без дій і повертаються з першим натисканням (мінімалізм)
    const bool fades = zone == ZLib || zone == ZTop;
    hintA = approach(hintA, !fades || time - lastInputAt < 3.5f ? 1.f : 0.f, 1.f / 60, hintA > .5f ? 6.f : 14.f);
    if (hintA < .01f) return;
    nvgSave(vg);
    nvgGlobalAlpha(vg, hintA);
    const bool tappable = hintA > .5f;
    for (int i = hn - 1; i >= 0; i--) {
        int lw = textWidth(h[i].l, 15, Medium);
        std::string ks(h[i].k);
        float kw; float dummy = 0; keyGlyph(ks, dummy, 0, true, kw);
        float right = x;
        x -= lw;
        textMid(h[i].l, 15, Medium, x, cy, INK);
        x -= 10 + kw;
        float kx = x; keyGlyph(ks, kx, gy, false, kw);
        // підказка — це й кнопка: торкання спрацьовує як натискання показаної клавіші
        u64 btn = ks == "A" ? HidNpadButton_A : ks == "B" ? HidNpadButton_B : ks == "X" ? HidNpadButton_X : ks == "Y" ? HidNpadButton_Y
                : ks == "+" ? HidNpadButton_Plus : ks == "−" ? HidNpadButton_Minus : ks == "L R" ? HidNpadButton_R : ks == "R" ? HidNpadButton_R : ks == "L" ? HidNpadButton_L
                : ks == "← →" ? HidNpadButton_Right : 0;
        if (btn && tappable) hintHits.push_back({ { x - 10, gy - 12, right - x + 20, 26 + 24 }, btn });
        x -= 32;
    }
    nvgRestore(vg);
}

// ---------- панель керування (згори, як на телефоні) ----------
// Панель керування одна — onyxoverlay (і в меню, і в грі).
void App::openQS() { sys::showOverlay(); }

// Власний колір вкладки: «Усі ігри» — синій, Homebrew — бурштиновий (як скло під ним)
static Color tabColor(int tab, Color other) { return tab == 0 ? rgb(0x6b9bff) : tab == 1 ? rgb(0xffa84c) : other; }

// Бібліотека (як у SteamOS): сітка всіх ігор по 6 у ряд, одна рамка фокуса їде на пружині, сітка прокручується.
void App::drawLibrary(float dt) {
    // Без власної шторки: бібліотека лежить на тому самому живому фоні, що й головний екран.
    hits.push_back({ { 0, LibraryScroll::top, 1280, 696 - LibraryScroll::top }, HBlock, 0, 0 });
    nvgSave(vg);
    // «Усі ігри» ↔ Homebrew — скляною лопастю, а не гортанням. До вкладок: скло лежить під ними
    const bool onGlass = drawGlass(dt, 1 - .65f * tabMoveA);

    // Вкладки — у верхньому рядку, в капсулі за розміром вмісту, по центру екрана. Між аватаром («островом») і значками
    // (tabsL / tabsR з drawTop) капсула лише зсувається, щоб не налізти; не влазить — займає весь проміжок і прокручується.
    // L і R — тьмяні літери по краях усередині; вибрана — світліша пігулка, що їде між вкладками.
    // Розгорнуті, поки ними користуються: стік на вкладках або щойно перемикали (L/R, дотик); далі за 2,5 с згортаються
    // в смужку «L ▬▬ ▬ R» (по відрізку на вкладку) — видно, скільки вкладок і яка вибрана.
    tabMoveA = approach(tabMoveA, zone == ZMove ? 1.f : 0.f, dt, 14);
    const bool tabsUsed = topOn(TopTabs) || zone == ZMove || time - tabsShowAt < 2.5f;
    tabsA = approach(tabsA, tabsUsed ? 1.f : 0.f, dt, tabsUsed ? 14.f : 5.f);
    int shownTabs = 0;
    for (int t : tabOrder) shownTabs += tabShown(t);
    if (tabsA > .01f || shownTabs > 1) {                      // одна вкладка — згортати нема в що
        nvgSave(vg);
        if (shownTabs < 2) nvgGlobalAlpha(vg, tabsA);
        const float open = shownTabs > 1 ? tabsA : 1.f;       // 1 — розгорнуті, 0 — смужка
        const float H = 30 + 22 * open, side = 30 + 10 * open;   // side — місце під L / R усередині капсули
        constexpr float P = 6, gap = 2;
        const float cy = TOP_Y, y = cy - H / 2;
        constexpr float TABS_MAX = 480;                       // вкладки не ширші: більше — прокручуються всередині капсули
        const float avail = std::clamp(tabsR - tabsL - 2 * side, 0.f, TABS_MAX);
        const int n = tabCount(), cur = tabPos(libTab);
        std::vector<float> pos(n), widths(n);                // за місцем у порядку
        float total = 0;
        for (int p=0; p<n; ++p) {                            // порожні колекції не показуються (нульова ширина)
            const int t = tabOrder[p];
            pos[p] = total;
            widths[p] = tabShown(t) ? std::min(248.f,40.f+textWidth(tabName(t),18,Semi)) : 0.f;
            total += widths[p] + (widths[p] > 0 ? gap : 0.f);
        }
        total -= gap;
        const bool moving = tabMoveA > .01f && int(tabXs.size()) == n;   // переставляють (чи щойно поставили) — вкладки їдуть на місця
        tabXs.resize(n);
        for (int p=0; p<n; ++p) {
            Spring& sp = tabXs[tabOrder[p]];
            if (moving) { sp.step(pos[p],dt,5.f,.75f); pos[p] = sp.x; } else sp = { pos[p], 0.f };
        }
        tabNudge.step(0,dt,6.f,.5f);
        constexpr float SEG = 18, ON = 18, DOT_H = 5, DOT_GAP = 6;   // згорнуті: як смужка гортання під доком
        const float stripW = shownTabs * (SEG + DOT_GAP) - DOT_GAP + ON;
        const float fullW = std::min(avail,total);
        const float width = stripW + (fullW - stripW) * open;
        const float capW = width + 2 * side, capL = std::clamp(640 - capW / 2, tabsL, std::max(tabsL, tabsR - capW)) + tabNudge.x, capR = capL + capW;
        const float left = capL + side;
        const float target = std::clamp(pos[cur]+widths[cur]/2-fullW/2,0.f,total-fullW);
        tabOffset = std::clamp(approach(tabOffset,target,dt,12),0.f,total-fullW);
        if (moving) libTabSp = { float(cur), 0.f };          // підкладка їде разом із вкладкою
        else libTabSp.step(float(cur),dt,5.f,.85f);
        const float f = std::clamp(libTabSp.x,0.f,float(n-1));
        const int i = int(f), j = std::min(i+1,n-1);
        const float x = left-tabOffset;
        backing(capL, y, capW, H, H / 2);
        if (open < .99f) {                                    // смужка: довший акцентний відрізок — вибрана вкладка
            float dx = left;
            for (int p=0; p<n; ++p) {
                if (widths[p] <= 0) continue;
                const float on = std::max(0.f, 1-std::fabs(f-p)), w = SEG + ON * on;
                fillRound(dx, cy - DOT_H / 2, w, DOT_H, DOT_H / 2, withA(mix(INK, tabColor(tabOrder[p], accent()), on), (1-open) * (.32f + .68f * on)));
                dx += w + DOT_GAP;
            }
            if (open < .5f) hits.push_back({{left,y,width,H},HLibTab,libTab,0});   // дотик по смужці розгортає вкладки
        }
        nvgSave(vg);
        nvgGlobalAlpha(vg, open);
        scissor(left,y,width,H);
        const float sx = x+pos[i]+(pos[j]-pos[i])*(f-i), sw = widths[i]+(widths[j]-widths[i])*(f-i), sh = H - 2 * P;
        // «Усі ігри» — синя пігулка, Homebrew — бурштинова (щоб вкладку було видно одразу), колекції — біла, як була
        const auto pill = [&](int t) { const bool own = t == TabAll || t == TabHb; return own ? tabColor(t, INK) : rgb(0xffffff, Uint8(40 + 21 * tabMoveA)); };
        fillRound(sx, y + P, sw, sh, sh / 2, mix(pill(tabOrder[i]), pill(tabOrder[j]), f - i));
        constexpr float FADE = 28;                            // обрізана край капсули вкладка плавно гасне
        for (int p=0; p<n; ++p) {
            const int t = tabOrder[p];
            const float l = std::max(left,x+pos[p]), r = std::min(left+width,x+pos[p]+widths[p]);
            if (l>=r || widths[p] <= 0) continue;
            const float on = 1-std::min(1.f,std::fabs(f-p)), mid = x+pos[p]+widths[p]/2;
            const float edge = std::clamp(std::min(mid-left, left+width-mid) / FADE, 0.f, 1.f);
            const Color lit = t == TabAll || t == TabHb ? rgb(0x0e1420) : INK;   // на кольоровій пігулці — темний текст
            textMid(tabName(t),18,Semi,mid,cy,withA(mix(INK3,lit,on),edge),Center,int(widths[p]-28));
            if (open > .5f) hits.push_back({{l,y,r-l,H},HLibTab,t,0});
        }
        resetScissor();
        nvgRestore(vg);
        if (const float ra = topOn(TopTabs) ? 1.f : tabMoveA; ra > .01f) {   // фокус стіком чи переміщення — та сама переливна рамка, по вибраній вкладці
            const float g = 3 + FOCUS_W, fx = std::max(left, sx) - g, fw = std::min(left + width, sx + sw) - std::max(left, sx) + 2 * g, fy = y + P - g, fh = sh + 2 * g;
            shimmerStroke(ra, fx, fy, fw, fh, fh / 2);
        }
        // L і R на мить яскравішають, коли ними перемикають вкладку; де нема куди перейти — ледь видно
        auto bumper = [&](float bx, const char* label, int dest) {
            const bool enabled = dest >= 0 && dest < tabCount();
            const bool isL = label[0] == 'L';
            const float flash = zone == ZMove ? (isL == (tabMoveDir < 0) ? std::clamp(1.f - (time - tabMoveAt) / .25f, 0.f, 1.f) : 0.f)
                              : libSwitch < 1.f && (isL == (libSwitchDir < 0)) ? 1.f - libSwitch : 0.f;
            textCentered(label,15,Semi,bx,cy,enabled ? mix(INK2,INK,flash) : withA(INK3,.5f));
            if (enabled) hits.push_back({{bx-side/2,y,side,H},HLibTab,dest,0});
        };
        bumper(capL + side / 2 + 2,"L",nextTab(-1));
        bumper(capR - side / 2 - 2,"R",nextTab(1));
        nvgRestore(vg);
    }

    // перемикання вкладок: стара сітка їде вбік і гасне, нова заїжджає з протилежного боку
    libSwitch = approach(libSwitch, 1.f, dt, 7);
    morphT = std::max(0.f, morphT - dt);
    if (snapLibrary) morphT = 0;                              // показали знову — плитки на місцях без доїзду (знімається після кадру)
    const float e = 1 - (1 - libSwitch) * (1 - libSwitch) * (1 - libSwitch);   // ease-out
    if (!onGlass) {
        if (libSwitch < .999f && libPrevTab != libTab) {
            const float outE = std::min(1.f, libSwitch * 1.6f);
            drawLibGrid(libPrevTab, -libSwitchDir * 140 * outE, 1 - outE, false, dt);
        }
        drawLibGrid(libTab, libSwitchDir * 140 * (1 - e), e * (1 - .65f * tabMoveA), true, dt);   // вкладку рухають — сітка тьмяніє
    }
    drawPageStrip((onGlass ? 1.f : e) * (1 - .65f * tabMoveA));
    nvgRestore(vg);
    snapLibrary = false;                                      // перший кадр після показу вже на місці
}

// Назва вибраної плитки: біла; якщо не вміщається — повністю біжучим рядком: пауза, плавно до кінця, пауза, на початок.
// Невибрані плитки без підписів (мінімалізм): так сітка спокійна, як на Switch і PS5.
void App::drawLibName(const std::string& name, LibName& ln, float cx, float cy, float w, bool focused, float a) {
    constexpr int SZ = 18;                                    // середній рівень тексту (style.hpp)
    if (!focused) return;
    if (ln.width < 0) ln.width = textWidth(name, SZ, Semi);           // міряємо один раз
    const int tw = ln.width;
    if (tw <= int(w)) { textMid(name, SZ, Semi, cx, cy, withA(INK, a), Center); return; }
    const float left = cx - w / 2;
    const float over = float(tw) - w + 12, run = 1.f + over / 40, cycle = 1.f + run + 1.f + .4f;
    const float t = std::fmod(libMarq, cycle);
    float off = 0;
    if (t > 1.f && t <= 1.f + run) { const float k = (t - 1.f) / run; off = over * (k * k * (3 - 2 * k)); }
    else if (t > 1.f + run && t <= 2.f + run) off = over;
    else if (t > 2.f + run) off = over * (1 - (t - 2.f - run) / .4f);
    scissor(left, cy - 14, w, 28);
    textMid(name, SZ, Semi, left + 6 - off, cy, withA(INK, a));
    resetScissor();
}

// Одна картка бібліотеки в квадраті (tx, ty, w): обкладинка чи літера, значок картриджа, тінь «піднятої» і рамка фокуса
void App::drawCard(int tab, int pos, float tx, float ty, float w, float a, bool ring, int focusKey, float lift, float dt) {
    const CardRef card = cardAt(tab, pos);
    Image* im; Color tint; std::string letter;
    if (!card.hb) {
        Tile& t = tiles[view[lv(card.index)]];
        wantCover(t);
        im = &t.icon; tint = t.tint; letter = firstLetter(t.g.name);
    } else {
        wantNroCover(card.index);
        im = &nroIcon[card.index]; tint = rgb(PLACEHOLDER[card.index % 6]); letter = firstLetter(nros[card.index].name);
    }
    const float r = std::min(R_S, w * .09f);
    if (lift > .01f) {                                        // плитка «піднімається»: м'яка тінь під нею
        NVGpaint sh = nvgBoxGradient(vg, tx, ty + 14 * lift, w, w, r, 30, nvgRGBA(0, 0, 0, Uint8(170 * lift * a)), nvgRGBA(0, 0, 0, 0));
        nvgBeginPath(vg); nvgRect(vg, tx - 40, ty - 20, w + 80, w + 80); nvgFillPaint(vg, sh); nvgFill(vg);
    }
    // обкладинка проявляється за 0,22 с поверх кольорової заглушки, а не з'являється різко
    const u64 uid = cardUid(card);
    float fade = 0;
    if (*im) { const auto it = snapping ? coverBorn.end() : coverBorn.try_emplace(uid, time).first; fade = snapping ? 1.f : std::clamp((time - it->second) / .22f, 0.f, 1.f); }
    else if (!snapping) coverBorn.erase(uid);
    if (fade < 1) { fillRound(tx, ty, w, w, r, withA(tint, a)); textCentered(letter, int(w * .31f), Semi, tx + w / 2, ty + w / 2, withA(INK, a * (1 - fade))); }
    if (*im) image(*im, tx, ty, w, w, r, a * fade);
    if (ring) focusRect = { tx, ty, w, w };
    if (!card.hb && w >= 90 && tiles[view[lv(card.index)]].g.onCard) {
        fillRound(tx+6, ty+6, 26, 26, 7, withA(rgb(0x121212), a*.82f));
        icon(icons::Card, tx+19, ty+19, 19, withA(INK,a));
    }
    if (w >= 90 && pinned(card)) {                            // закріплена: зірочка навпроти картриджа (на дрібних значках — у drawCellText)
        fillRound(tx + w - 32, ty + 6, 26, 26, 7, withA(rgb(0x121212), a * .82f));
        icon(icons::Star, tx + w - 19, ty + 19, 19, withA(INK, a));
    }
    if (cfg.playingLabel && cardActive(card) && w >= 90) {                      // (на дрібних значках списку «Грає» пише drawCellText) запущена — чорна плашка «Грає» знизу, як на Switch 2
        const float k = std::clamp(w / 216.f, .7f, 1.25f), ph = 42 * k, room = w - 32 * k;
        const std::string label = T("Грає");
        float fs = 24 * k;                                    // довге слово (інша мова) — дрібніше, але вміщається
        if (const float tw = float(textWidth(label, int(fs), Semi)); tw > room) fs *= room / tw;
        const float pw = std::min(w - 16 * k, textWidth(label, int(fs), Semi) + 36 * k);
        fillRound(tx + (w - pw) / 2, ty + w - ph - 10 * k, pw, ph, ph / 2, withA(rgb(0x000000), a * .78f));
        textCentered(label, int(fs), Semi, tx + w / 2, ty + w - ph / 2 - 10 * k, withA(rgb(C_BAT_CHARGE), a));
    }
    if (newSince(card)) {                                     // щойно встановлена: зелена плашка «Нова» на значку й зелена риска під ним
        fillRound(tx + w * .15f, ty + w + 6, w * .7f, 5, 2.5f, withA(rgb(C_BAT_CHARGE), a));
        if (w >= 90) {                                        // на дрібних значках списку лишається тільки риска
            const float k = std::clamp(w / 216.f, .7f, 1.25f), ph = 34 * k;
            const std::string label = T("Нова");
            float fs = 22 * k;
            if (const float tw = float(textWidth(label, int(fs), Semi)); tw > w - 32 * k) fs *= (w - 32 * k) / tw;
            const float pw = textWidth(label, int(fs), Semi) + 28 * k;
            fillRound(tx + (w - pw) / 2, ty + w - ph - 8 * k, pw, ph, ph / 2, withA(rgb(C_BAT_CHARGE), a));
            textCentered(label, int(fs), Semi, tx + w / 2, ty + w - ph / 2 - 8 * k, withA(rgb(0x0b1f10), a));
        }
    }
    if (ring) gameRing(tx, ty, w, w, r, a, focusKey, dt);
}

App::CardInfo App::cardInfo(CardRef c) const {
    const int m = int(c.hb ? nroPlay.of(nros[c.index].path) : tiles[view[lv(c.index)]].g.playMinutes);
    const std::string played = m >= 60 ? i18n::fmt("%d год %d хв", m / 60, m % 60) : m > 0 ? i18n::fmt("%d хв", m) : "";
    if (c.hb) {                                               // розмір — лише доки в програмі ще не грали
        const auto& n = nros[c.index];
        return { n.path.substr(n.path.rfind('/') + 1), n.version, n.author, m ? played : i18n::fmt("%.1f МБ", double(n.size) / 1048576) };
    }
    return { "", tiles[view[lv(c.index)]].g.version, "", played };
}

static std::string joinDots(std::initializer_list<std::string> parts) {
    std::string out;
    for (const auto& p : parts) if (!p.empty()) out += (out.empty() ? "" : "  ·  ") + p;
    return out;
}

void App::drawCellText(CardRef c, const Rect& cell, float a, bool focused) {
    using L = LibraryScroll;
    const CardInfo in = cardInfo(c);
    const bool active = cfg.playingLabel && cardActive(c);
    const float cy = cell.y + cell.h / 2, x = cell.x + L::tile + 2 * L::pad + 6, right = cell.x + cell.w - 16;
    const Color name = withA(INK, a), sub = withA(focused ? INK2 : INK3, a);
    const int star = L::tile < 90 && pinned(c) ? 24 : 0;      // зірочка перед назвою, коли на значку їй тісно
    const auto drawStar = [&](float y) { if (star) icon(icons::Star, x + 8, y, 18, name); };
    if (L::view == L::List) {                                 // ліворуч назва й файл, праворуч версія, розмір і автор
        const std::string top = joinDots({ in.version, in.stat }), play = !active ? "" : top.empty() ? T("Грає") : std::string(T("Грає")) + "  ·  ";
        const float half = cell.h * .17f, topW = std::min(260.f, float(textWidth(top, 15, Medium))), playW = textWidth(play, 19, Semi);
        const float rw = std::max(topW + playW, std::min(360.f, float(textWidth(in.author, 14, Medium))));
        const int lw = int(right - rw - 24 - x);
        const float ny = in.file.empty() ? cy : cy - half;
        drawStar(ny);
        textMid(cardName(c), 18, Semi, x + star, ny, name, Left, lw - star);
        textMid(in.file, 14, Medium, x, cy + half, sub, Left, lw);
        const float ty = in.author.empty() ? cy : cy - half;
        textMid(top, 15, Medium, right, ty, withA(active ? INK : INK2, a), Right, 260);
        if (active) textMid(play, 19, Semi, right - topW - playW, ty, withA(rgb(C_BAT_CHARGE), a));
        textMid(in.author, 14, Medium, right, cy + half, sub, Right, 360);
        return;
    }
    const std::string lines[] = { cardName(c), in.author, joinDots({ in.version, in.stat }), in.file };
    const int n = int(std::count_if(std::begin(lines), std::end(lines), [](const auto& s) { return !s.empty(); }));
    const float pitch = std::min(28.f, L::tile / 4);
    float y = cy - pitch * (n - 1) / 2;
    for (const auto& s : lines) {
        if (s.empty()) continue;
        const bool head = &s == lines;
        const int dx = head ? star : 0;
        if (head) drawStar(y);
        textMid(s, head ? 17 : 14, head ? Semi : Medium, x + dx, y, head ? name : sub, Left, int(right - x) - dx);
        y += pitch;
    }
}

std::string App::cardPressKey(int tab, int pos) const {
    const CardRef c = cardAt(tab, pos);
    return (c.hb ? "hb" : "lib") + std::to_string(c.index);
}

LibName& App::cardLibName(int tab, int pos) {
    const CardRef c = cardAt(tab, pos);
    return c.hb ? nroName[c.index] : tiles[view[lv(c.index)]].ln;
}

// Горизонтальна прокрутка в один рядок — логіка колишнього головного ряду: у кожної картки своя пружина розміру
// (вибрана плавно росте, колишня — плавно меншає, сусіди розсуваються), ряд «прилипає» лівим краєм — вибрана перша
// зліва, поки праворуч є що показати; назва — над вибраною, по її центру.
void App::drawLibRow(int tab, float dx, float a0, bool live, float dt) {
    using L = LibraryScroll;
    const int n = countFor(tab);
    int& cur = cursorFor(tab);
    float& scroll = live ? libScroll : libScrollTab[tab];
    const float S = L::tile, big = S * L::rowGrow, gap = L::gap, bottom = L::first + S;
    if (live && snapLibrary) libRowTab = -1;                  // показали знову — розміри з нуля, вибрана одразу велика
    if (libRowTab != tab || int(libRowSp.size()) != n) {     // інша вкладка чи список — розміри з нуля, вибрана одразу велика
        libRowTab = tab; libRowSp.assign(n, Spring{ 0.f, 0.f });
        if (cur >= 0 && cur < n) libRowSp[cur] = { 1.f, 0.f };
    }
    if (live) for (int i = 0; i < n; i++) libRowSp[i].step(i == cur && zone == ZLib ? 1.f : 0.f, dt, 4.2f, .74f);
    const L bar(n);
    if (live) flingT = std::max(0.f, flingT - dt);
    if (live && !draggingLibrary()) scroll = snapLibrary ? std::min(cur * (S + gap), bar.limit) : approach(scroll, std::min(cur * (S + gap), bar.limit), dt, flingT > 0 ? 5.f : 9.f);
    scroll = std::clamp(scroll, 0.f, bar.limit);
    // реальні (анімовані) розміри й місця
    std::vector<Rect> rc(n);
    float x = L::left - scroll + dx;
    for (int i = 0; i < n; i++) {
        const float w = S + (big - S) * std::clamp(libRowSp[i].x, -.1f, 1.15f);
        const Rect m = morphCard(tab, cardAt(tab, i), x + scroll - dx, bottom - w, w, dt);   // плитка доїжджає при зміні порядку
        rc[i] = { m.x - scroll + dx, m.y, m.w, m.w };
        x += w + gap;
    }
    const int focusKey = tab * 100000 + cur;
    if (live && focusKey != libGrowFor) { libGrowFor = focusKey; libMarq = 0; libGrowA = 0; }   // назва проявляється заново
    if (live) libGrowA = approach(libGrowA, zone == ZLib ? 1.f : 0.f, dt, 12);   // фокус пішов угору чи в док — назва гасне
    auto drawOne = [&](int i) {
        const Rect& r = rc[i];
        if (r.x > 1280 + 40 || r.x + r.w < -40) return;
        const float a = a0 * std::clamp((1300.f - r.x) / 90.f, 0.f, 1.f);
        const float ps = pressScale(cardPressKey(tab, i)), w = r.w * ps, tx = r.x + (r.w - w) / 2, ty = r.y + (r.h - w);
        const float lift = std::clamp(libRowSp[i].x, 0.f, 1.f);
        drawCard(tab, i, tx, ty, w, a, live && i == cur && zone == ZLib, focusKey, lift, dt);
        if (live) hits.push_back({ { tx, ty, w, w }, HLib, i, cardAt(tab, i).hb ? 1 : 0 });
    };
    for (int i = 0; i < n; i++) if (i != cur) drawOne(i);
    drawOne(cur);                                             // вибрана — поверх сусідів
    if (live) {                                               // назва над вибраною, по її центру; не виходить за краї екрана
        const std::string& name = cardName(cardAt(tab, cur));
        const float maxW = 1280 - 2 * EDGE, tw = std::min(maxW, float(textWidth(name, 22, Medium)));
        const float cx = std::clamp(rc[cur].x + rc[cur].w / 2, EDGE + tw / 2, 1280 - EDGE - tw / 2);
        text(name, 22, Medium, cx - tw / 2, bottom - big - 42 + (1 - libGrowA) * 4, withA(INK, a0 * libGrowA), Left, int(maxW));
    }
    for (int i = 0; i < n; i++) {                             // сусіди за краєм екрана — наперед, щоб при гортанні вже були
        const Rect& r = rc[i];
        if ((r.x > 1280 && r.x < 1280 + 5 * (S + gap)) || (r.x + r.w < 0 && r.x + r.w > -3 * (S + gap))) {
            const CardRef c = cardAt(tab, i);
            if (c.hb) wantNroCover(c.index); else wantCover(tiles[view[lv(c.index)]]);
        }
    }
}

// Сітка вкладки за розкладкою з налаштувань (LibraryScroll): вертикальна — ряди вниз, горизонтальна — екранами вбік,
// один рядок — як колишній головний ряд (drawLibRow). Назва — лише під вибраною.
void App::drawLibGrid(int tab, float dx, float alpha, bool live, float dt) {
    using L = LibraryScroll;
    useLayout(tab);                                              // у кожної вкладки може бути свій вигляд; живу малюють останньою
    const bool horiz = L::horizontal;
    const bool cells = L::textCells();                           // значок і текст поруч: рамка, дотик і тло — на всю клітинку
    const float S = L::tile, pad = L::pad, under = cells ? pad : 40, viewTop = L::top, viewBot = L::bottom;   // under — місце під плиткою
    const float a0 = alpha;
    if (a0 < .01f) return;
    const int n = countFor(tab);
    int& cur = cursorFor(tab);
    float& scroll = live ? libScroll : libScrollTab[tab];
    if (n == 0) {
        if (collOf(tab) >= 0) {
            textCentered(T("Додати ігри та Homebrew"),18,Medium,640+dx,400,withA(INK2,a0));
            if (live) hits.push_back({{480,365,320,70},HLib,-1,0});
        } else if (!loading) textCentered(T("Тут поки порожньо"), 18, Medium, 640 + dx, 400, withA(INK3, a0));
        return;
    }
    cur = std::clamp(cur, 0, n - 1);
    if (horiz && L::rows == 1) { drawLibRow(tab, dx, a0, live, dt); return; }
    const L bar(n);
    if (live && !draggingLibrary()) {                            // кнопками — тримати фокус у видимій зоні
        float want = scroll;
        if (!horiz) {
            const float top = L::cellY(cur) - scroll;
            if (top - 12 < viewTop) want = L::lineOf(cur) == 0 ? 0.f : want - (viewTop - (top - 12));
            if (top + L::step + 10 > viewBot) want = L::lineOf(cur) == L::lineOf(n - 1) ? bar.limit : want + top + L::step + 10 - viewBot;
        } else {
            want = L::pageX(cur);                                   // екран вибраної плитки — цілком, від лівого поля
        }
        want = std::clamp(want, 0.f, bar.limit);
        if (std::fabs(want - scroll) > 1.f) libBarTime = 1.15f;
        scroll = snapLibrary ? want : approach(scroll, want, dt, 10);
    }
    scroll = std::clamp(scroll, 0.f, bar.limit);
    const int focusKey = tab * 100000 + cur;
    if (live && focusKey != libGrowFor) { libGrowFor = focusKey; libMarq = 0; libGrowA = 0; }   // біжучий рядок назви — з початку
    if (live) { libMarq += dt; libGrowA = approach(libGrowA, zone == ZLib ? 1.f : 0.f, dt, 12); }   // назва й тінь — лише поки фокус у сітці
    scissor(0, viewTop - 14, 1280, viewBot - viewTop + 14);
    for (int pos = 0; pos < n; pos++) {
        const Rect mc = morphCard(tab, cardAt(tab, pos), L::cellX(pos) + pad, L::cellY(pos) + pad, S, dt);  // доїжджає при зміні порядку чи розкладки
        const float x = mc.x + dx - (horiz ? scroll : 0.f), y = mc.y - (horiz ? 0.f : scroll), cs = mc.w;
        const float right = cells ? x - pad + L::cellW : x + cs;
        if (horiz ? (right < -60 || x > 1340) : (y + cs + 40 < viewTop - 20 || y > viewBot)) continue;
        const bool focused = live && pos == cur;
        const float ps = pressScale(cardPressKey(tab, pos)), w = cs * ps, tx = x + (cs - w) / 2, ty = y + (cs - w) / 2;
        // краї зони прозоро гасять плитки, що виходять за неї
        float a = a0;
        if (horiz) a *= std::clamp((1280.f - tx) / 90.f, 0.f, 1.f) * std::clamp(right / 90.f, 0.f, 1.f);
        else {
            const float vb = std::clamp((viewBot - ty) / (S + under), 0.f, 1.f), vt = std::clamp((ty + S + under - viewTop) / (S + under), 0.f, 1.f);
            a *= vb * vb * vt * vt;
        }
        if (a < .01f) continue;
        if (cells) {
            const Rect cell{ x - pad, y - pad, L::cellW, cs + 2 * pad };
            const bool ring = focused && zone == ZLib;
            fillRound(cell.x, cell.y, cell.w, cell.h, R_S, withA(rgb(0x000000), a * (ring ? .5f : .3f)));   // темне тло: текст читається на будь-якому фоні
            drawCard(tab, pos, tx, ty, w, a, false, focusKey, 0, dt);
            drawCellText(cardAt(tab, pos), cell, a, ring);
            if (ring) { focusRect = { tx, ty, w, w }; gameRing(cell.x, cell.y, cell.w, cell.h, R_S, a, focusKey, dt); }
            if (live) hits.push_back({ cell, HLib, pos, cardAt(tab, pos).hb ? 1 : 0 });
            continue;
        }
        drawCard(tab, pos, tx, ty, w, a, focused && zone == ZLib, focusKey, focused ? .8f * libGrowA : 0.f, dt);   // вибрана — з тінню
        if (focused) drawLibName(cardName(cardAt(tab, pos)), cardLibName(tab, pos), tx + w / 2, ty + w + 24, std::max(w + 40, 200.f), true, a * libGrowA);
        if (live) hits.push_back({ { tx, ty, w, w }, HLib, pos, cardAt(tab, pos).hb ? 1 : 0 });
    }
    resetScissor();
    if (!live) return;
    libBarTime = std::max(0.f, libBarTime - dt);
    const bool held = drag == DLibBar;
    const bool show = !horiz && bar.limit > 0 && zone == ZLib && (held || libBarTime > 0);
    libBarAlpha = approach(libBarAlpha, show ? 1.f : 0.f, dt, show ? 24.f : 6.f);
    if (!horiz && bar.limit > 0 && libBarAlpha > .01f) {
        const float opacity = libBarAlpha * a0, w = held ? 9.f : 5.f;
        fillRound(bar.x - 2, viewTop, 4, bar.track, 2, withA(INK, opacity * .13f));
        fillRound(bar.x - w / 2, bar.thumbY(scroll), w, bar.thumb, w / 2,
                  withA(INK, opacity * (held ? .95f : .65f)));
    }
    // ряди чи екрани поруч із видимими — обкладинки наперед
    const auto want = [&](int from, int to) {
        for (int pos = std::max(0, from); pos < std::min(n, to); pos++) {
            const CardRef c = cardAt(tab,pos);
            if (c.hb) wantNroCover(c.index); else wantCover(tiles[view[lv(c.index)]]);
        }
    };
    if (horiz) {
        const int per = L::perPage(), page = int(std::lround(scroll / L::pageW));
        want((page + 1) * per, (page + 2) * per); want((page - 1) * per, page * per);
        return;
    }
    const int C = L::columns, line0 = int(std::max(0.f, scroll - (L::first - viewTop)) / L::step), line1 = line0 + int((viewBot - viewTop) / L::step) + 1;
    want(line1 * C, (line1 + 2) * C); want((line0 - 2) * C, line0 * C);
}

// Смужка під доком: скільки екранів має вкладка вбік і котрий зараз видно. Довша частка їде разом із гортанням
void App::drawPageStrip(float a) {
    const LibraryScroll bar(libraryCount());
    if (!LibraryScroll::horizontal || bar.limit <= 0 || a < .01f) return;
    constexpr float Y = 666, H = 5, GAP = 6, SEG = 22, ON = 22, MAX = 376;   // не ширша за док
    const int pages = bar.pages(), n = std::min(pages, 32);   // більше часток злилися б у лінію — далі кожна означає кілька екранів
    const float at = bar.pageAt(libScroll) * (n - 1) / (pages - 1), w = std::min(SEG, (MAX - ON) / n - GAP);
    float x = 640 - (n * (w + GAP) - GAP + ON) / 2;
    for (int i = 0; i < n; i++) {
        const float on = std::max(0.f, 1 - std::fabs(at - i)), sw = w + ON * on;
        fillRound(x, Y - H / 2, sw, H, H / 2, withA(mix(INK, accent(), on), a * (.32f + .68f * on)));
        x += sw + GAP;
    }
}

void App::wantCover(Tile& t) {
    t.seen = frameNo;
    if (!t.icon && !t.tried && !t.g.iconJpg.empty()) t.tried = covers::request(t.g.id, t.g.iconJpg);
}

void App::wantNroCover(int i) {
    nroSeen[i] = frameNo;
    if (!nroIcon[i] && !nroTried[i] && !nros[i].iconJpg.empty()) nroTried[i] = covers::request(nroKey(nros[i].path), nros[i].iconJpg);
}

// Перед запуском гри чи поверненням у неї: заслінка переходу й екран блокування мають бути в нинішньому фоні.
// Лише коли він інший, ніж у файлі. Кадр малюється, але не показується.
void App::writeLockBg() {
    if (bgs.empty()) return;
    const Color ac = accent();
    const bool tinted = bgs[bgIndex].kind == bg::Waves;   // решта фонів від акценту не залежить
    // kBgLook — версія того, як малюються фони: змінилась (як з переходом на deko3d) — збережений кадр перемальовується
    constexpr int kBgLook = 2;
    char sig[96];
    snprintf(sig, sizeof sig, "%d|%zx|%d|%02x%02x%02x|%016llX", kBgLook, std::hash<std::string>{}(bgs[bgIndex].id), cfg.dim, tinted ? ac.r : 0, tinted ? ac.g : 0, tinted ? ac.b : 0,
             (unsigned long long)(bgs[bgIndex].kind == bg::Cover ? bgCoverFor : 0));
    if (lockbg::isFor(sig)) return;
    std::vector<uint8_t> px;
    hideUnderlay(false);
    beginHidden();
    bg::draw(time, ground(), ac, INK, false);
    drawBgDim();
    endHidden(px);
    lockbg::write(sig, px.data());
    ports::knock(ports::MENU_BG);
}

void App::resumeGame() {
    if (resuming) return;
    writeLockBg();
    sys::game::resume();
    resuming = true;
}

void App::writeLockCard() {
    const u64 id = sys::game::id();
    if (!id) return;
    const std::string* name = nullptr; const std::vector<u8>* jpg = nullptr;
    const bool hb = id == sys::kAppSlotId && !runningNro.empty();
    if (hb) { for (auto& n : nros) if (n.path == runningNro) { name = &n.name; jpg = &n.iconJpg; } }
    else for (auto& t : tiles) if (t.g.id == id) { name = &t.g.name; jpg = &t.g.iconJpg; }
    const u64 key = hb ? nroKey(runningNro) : 0;
    if (!name || jpg->empty() || lockcard::isFor(id, key)) return;   // список ще не завантажився або картка вже на місці
    int w = 0, h = 0; uint32_t tone = 0; std::vector<uint8_t> px;
    if (decodeCover(jpg->data(), jpg->size(), w, h, px, tone)) lockcard::write(id, key, *name, px.data(), w, h);
}

void App::pumpCovers() {
    frameNo++;
    if (const Tile* sel = selectedGame()) wantCover(*const_cast<Tile*>(sel));   // колір акценту — з обкладинки вибраної гри: її не звільняємо
    covers::Done d;
    for (int k = 0; k < 2 && covers::pop(d); k++) {            // дві текстури за кадр: саме завантаження у відеопам'ять
        if (d.blur) {
            bgCoverAsked = false; bgCoverFor = d.key;
            if (!d.px.empty() && bg::coverWanted()) bg::setCover(imageRGBA(d.w, d.h, d.px.data(), false));
            continue;
        }
        if (d.px.empty()) continue;                           // зіпсована — лишається літера
        Image* im = nullptr;
        if (d.key == kKefirIconKey) im = &kefirIcon;
        for (auto& t : tiles) if (t.g.id == d.key && t.tried) im = &t.icon;
        for (size_t i = 0; !im && i < nros.size(); i++) if (nroTried[i] && nroKey(nros[i].path) == d.key) im = &nroIcon[i];
        if (!im) continue;                                    // гри вже немає в списку
        freeImage(*im);
        *im = imageRGBA(d.w, d.h, d.px.data(), false);
        im->tone = d.tone;
    }
    // Фон «Обкладинка гри»: міняється, коли вибір на мить зупинився, — під час гортання нічого зайвого не розпаковуємо
    if (bg::coverReset()) bgCoverFor = 0;
    if (const Tile* sel = bg::coverWanted() ? selectedGame() : nullptr) {
        const Tile& t = *sel;
        if (t.g.id != bgCoverGame) { bgCoverGame = t.g.id; bgCoverAt = time; }
        if (t.g.id != bgCoverFor && !bgCoverAsked && time - bgCoverAt > .15f && !t.g.iconJpg.empty())
            bgCoverAsked = covers::request(t.g.id, t.g.iconJpg, true);
    }
    // Пам'ять: текстура обкладинки — 256 КБ, а ігор можуть бути сотні. Тримаємо до 96, зайві звільняємо, починаючи з давно не видимих.
    constexpr int kKeep = 96, kIdle = 120;
    if (frameNo % 30 || zone == ZModal || modalA > .01f) return;   // відкрите вікно показує ті самі текстури
    struct Old { u32 idle; Image* im; bool hb; int i; };
    std::vector<Old> old;
    int loaded = 0;
    for (int i = 0; i < int(tiles.size()); i++) if (tiles[i].icon) { loaded++; if (frameNo - tiles[i].seen > kIdle) old.push_back({ frameNo - tiles[i].seen, &tiles[i].icon, false, i }); }
    for (int i = 0; i < int(nros.size()); i++) if (nroIcon[i]) { loaded++; if (frameNo - nroSeen[i] > kIdle) old.push_back({ frameNo - nroSeen[i], &nroIcon[i], true, i }); }
    if (loaded <= kKeep) return;
    std::sort(old.begin(), old.end(), [](const Old& a, const Old& b) { return a.idle > b.idle; });
    for (auto& o : old) {
        if (loaded <= kKeep) break;
        freeImage(*o.im);
        if (o.hb) nroTried[o.i] = 0; else tiles[o.i].tried = false;
        loaded--;
    }
}

// Плавність: раз на 5 с — рядок у журнал, якщо були помітні затримки. Зі скарги «гальмує» видно, де саме й наскільки.
// ms — від кадру до кадру; p — з чого він складався. Велике wait — не встигає відеокарта (попередні кадри ще малюються),
// велике draw чи logic — процесор, велике present — вивід кадру.
void App::countFrame(float ms, FrameParts p) {
    const char* step; float stepMs;
    sys::slowestStage(step, stepMs);                          // де саме пішов час цього кадру
    if (!framesOn) return;                                    // до першого кадру — окремі заміри (startupMark); далі рахуємо все, і одразу після розблокування
    allFrames++;
    sumParts.logic += p.logic; sumParts.wait += p.wait; sumParts.draw += p.draw; sumParts.present += p.present;
    if (ms > 25) { slowFrames++; if (ms > worstFrame) { worstFrame = ms; worstParts = p; worstStep = step; worstStepMs = stepMs; } }
    // Перші 3 с після появи меню (там і розблокування) — звіт щосекунди й про кожен повільний кадр, далі — раз на 5 с
    const bool early = time - shownAt < 3;
    if (time - framesAt >= (early ? 1.f : 5.f)) reportFrames(early ? 1 : 3);
}

void App::reportFrames(int minSlow) {
    const float n = float(std::max(1, allFrames));
    if (slowFrames >= minSlow)
        sys::log("frames at %.1f s: %d slow of %d, worst %.0f ms (slowest step \"%s\" %.0f ms; logic %.1f wait %.1f draw %.1f present %.1f), avg logic %.1f wait %.1f draw %.1f present %.1f (bg %s, zone %d, games %d, homebrew %d, docked %d)",
                 time - shownAt, slowFrames, allFrames, worstFrame, worstStep, worstStepMs, worstParts.logic, worstParts.wait, worstParts.draw, worstParts.present,
                 sumParts.logic / n, sumParts.wait / n, sumParts.draw / n, sumParts.present / n,
                 bgs[bgIndex].id.c_str(), int(zone), int(tiles.size()), int(nros.size()), int(pw.docked));
    framesAt = time; slowFrames = allFrames = 0; worstFrame = 0; sumParts = worstParts = {};
}

void App::draw(float dt) {
    hits.clear();
    if (!moveFrom.empty() && zone != ZMove && zone != ZModal) endTabMove(false);   // переміщення перервали (HOME, сон, гра) — порядок як був
    updateAccent(dt);
    if (drawBgScreen(dt)) return;                             // вибір фону (bg_picker.cpp)
    if (testOpen()) {
        drawTest();
        drawNotice(dt);
        if (zone == ZModal) drawHints();
        modalA = approach(modalA, zone == ZModal ? 1.f : 0.f, dt, 20);
        drawModal(dt);
        return;
    }
    if (setA > .99f && (zone == ZSet || zone == ZModal)) {   // налаштування закривають усе — ні ряду, ні фону не малюємо
        // (живий фон тут малювався під непрозорим сірим фоном налаштувань — шейдер на весь екран без жодного видимого пікселя)
        drawSettings(dt);
        drawHints();
        drawNotice(dt);
        modalA = approach(modalA, zone == ZModal ? 1.f : 0.f, dt, 20);
        drawModal(dt);
        char sig[64]; snprintf(sig, sizeof sig, "s%d:%d:%d:%d:%d", int(zone), si, sj, int(setInItems), mi);
        if (lastFocusSig != sig) {
            if (!lastFocusSig.empty()) { if (cfg.haptics) sys::vibrateTick(); if (zone == lastZone) snd::play(setInItems ? snd::Focus : snd::NaviFocus); }
            lastFocusSig = sig; lastZone = zone;
        }
        return;
    }
    bool paused = (pw.percent <= 15 && !pw.charger);
    bg::draw(time, ground(), accent(), INK, paused);
    drawBgDim();
    if (zone == ZLock) { drawLock(dt); return; }
    drawBgFade(dt);

    // бібліотека — і є головний екран: сітка вкладки, над нею вкладки й верхній рядок
    drawLibrary(dt);
    drawTop(dt);
    drawHints();
    drawDock(dt);

    modalA = approach(modalA, zone == ZModal ? 1.f : 0.f, dt, 20);
    drawSettings(dt);
    drawModal(dt);

    // вібрація на кожен рух вибору
    char sig[64]; snprintf(sig, sizeof sig, "%d:%d:%d:%d:%d", int(zone), mi, zone == ZLib ? cursorFor(libTab) : -1, zone == ZLib ? libTab : -1, zone == ZTop ? topSel : zone == ZMove ? tabPos(libTab) : -1);
    if (lastFocusSig != sig) {
        if (!lastFocusSig.empty()) {
            if (cfg.haptics) sys::vibrateTick();
            if (zone == lastZone && zone != ZTop) snd::play(zone == ZLib ? snd::Move : snd::Focus);   // верхній рядок звучить сам (AccFocus)
        }
        lastFocusSig = sig; lastZone = zone;
    }
}


void App::lockPress(u64 key) {
    if (key == lockKey) lockN++;
    else { if (lockN > 0) snd::play(snd::UnlockReset); lockKey = key; lockN = 1; }
    sys::log("lock: press %d (key %llx)", lockN, (unsigned long long)key);
    if (cfg.haptics) sys::vibrateTick();
    // звук — як в оригіналі: свій для кожної кнопки
    snd::Id s = (key & HidNpadButton_L) ? snd::UnlockL : (key & HidNpadButton_R) ? snd::UnlockR
              : (key & HidNpadButton_ZL) ? snd::UnlockZL : (key & HidNpadButton_ZR) ? snd::UnlockZR
              : (key & HidNpadButton_StickL) ? snd::UnlockStickL : (key & HidNpadButton_StickR) ? snd::UnlockStickR
              : (key & HidNpadButton_Plus) ? snd::UnlockPlus : (key & HidNpadButton_Minus) ? snd::UnlockMinus
              : (key == (1ULL << 62)) ? snd::UnlockHome : (key == (1ULL << 63)) ? snd::UnlockTouch
              : (key & (HidNpadButton_A | HidNpadButton_B | HidNpadButton_X | HidNpadButton_Y)) ? snd::UnlockR : snd::UnlockL;
    snd::play(s);
    if (lockN >= 3) {
        snd::play(snd::Unlock);
        snd::play(snd::MenuFromLock);
        zone = ZLib; lockN = 0; lockKey = 0;
        if (resumeAfterUnlock && sys::game::active()) resumeGame();
        resumeAfterUnlock = false;
    }
}

void App::drawLock(float dt) {
    text(clockStr, 164, Semi, 60, 128, INK);
    textMid(dateStr, 28, Medium, 66, 344, INK2);
    drawStatus(1280 - EDGE, 54, false, false);               // статус екрана блокування — там само, де в оверлея (без годинника)

    if (const Playing run = playing(); !run.name.empty()) {  // призупинена гра чи homebrew: обкладинка й назва
        constexpr float S = 116, Y = 540, R = R_M;
        NVGpaint sh = nvgBoxGradient(vg, EDGE, Y + 10, S, S, R, 28, nvgRGBA(0, 0, 0, 150), nvgRGBA(0, 0, 0, 0));
        nvgBeginPath(vg); nvgRect(vg, EDGE - 36, Y - 20, S + 72, S + 72); nvgFillPaint(vg, sh); nvgFill(vg);
        if (run.icon && *run.icon) image(*run.icon, EDGE, Y, S, S, R);
        else {
            fillRound(EDGE, Y, S, S, R, run.tint);
            textCentered(firstLetter(run.name), 44, Semi, EDGE + S / 2, Y + S / 2, withA(INK, .9f));
        }
        textMid(run.name, 24, Medium, EDGE + S + 22, Y + S / 2, INK, Left, 640);
    }

    const float rx = 1280 - EDGE;
    textMid(T("Натисни тричі"), 26, Medium, rx, 588, INK, Right);

    constexpr float segW = 60, segH = 12, segGap = 14, totW = 3 * segW + 2 * segGap, segY = 628;
    const float sx0 = rx - totW;
    nvgBeginPath(vg);
    for (int i = 0; i < 3; i++) nvgRoundedRect(vg, sx0 + i * (segW + segGap), segY, segW, segH, segH / 2);
    nvgFillColor(vg, nvgRGBA(INK.r, INK.g, INK.b, 61));
    nvgFill(vg);

    nvgBeginPath(vg);
    bool anyLit = false;
    for (int i = 0; i < 3; i++) {
        lockSp[i].step(i < lockN ? 1.f : 0.f, dt, 6.2f, .5f);
        const float k = std::clamp(lockSp[i].x, 0.f, 1.f);
        if (k > .02f) {
            nvgRoundedRect(vg, sx0 + i * (segW + segGap), segY, segW * k, segH, segH / 2);
            anyLit = true;
        }
    }
    if (anyLit) {
        nvgFillColor(vg, nvgRGBA(INK.r, INK.g, INK.b, INK.a));
        nvgFill(vg);
    }
}

} // namespace ui
