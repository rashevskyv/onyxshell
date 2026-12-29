#include "app.hpp"
#include <unordered_map>
#include <unordered_set>
#include <ctime>

namespace ui {
namespace {
constexpr auto file = "sdmc:/config/onyxshell/collections.txt";
constexpr auto backup = "sdmc:/config/onyxshell/collections.bak";
constexpr auto staged = "sdmc:/config/onyxshell/collections.tmp";
}

std::string App::tabName(int tab) const {
    if (tab == TabAll) return T("Усі ігри");
    if (tab == TabHb) return "Homebrew";
    return collections[tab-TabFixed].name;
}

// Поточна картка вкладки -> li (гра) / hi (.nro): ними користуються запуск, опції, підказки
void App::syncSelection() {
    if (!libraryCount()) return;
    int& cur = cursorFor(libTab);
    cur = std::clamp(cur, 0, libraryCount() - 1);
    const auto ref = cardAt(libTab, cur);
    (ref.hb ? hi : li) = ref.index;
}

// Головна вкладка зберігається за назвою, не за номером: колекції можна додавати, видаляти й переставляти
std::string App::tabKey(int tab) const {
    if (tab == TabHb) return "homebrew";
    if (collOf(tab) >= 0) return "c:" + collections[collOf(tab)].name;
    return "all";
}

int App::tabFromKey(const std::string& key) const {
    if (key == "homebrew") return TabHb;
    if (key.rfind("c:", 0) == 0)
        for (int i = 0; i < int(collections.size()); i++) if (collections[i].name == key.substr(2)) return TabFixed + i;
    return TabAll;
}

void App::rebuildTabOrder() {
    if (!moveFrom.empty() && int(tabOrder.size()) == tabCount()) return;   // саме переставляють — порядок не чіпати
    moveFrom.clear();
    tabOrder.clear();
    auto add = [&](int t) { if (std::find(tabOrder.begin(), tabOrder.end(), t) == tabOrder.end()) tabOrder.push_back(t); };
    for (const auto& key : cfg.tabOrder) if (const int t = tabFromKey(key); tabKey(t) == key) add(t);
    for (int t = 0; t < tabCount(); t++) add(t);
}

void App::startTabMove() { moveFrom = tabOrder; zone = ZMove; }

void App::moveTab(int dir) {
    const int dest = nextTab(dir);
    if (dest < 0) { snd::play(snd::Limit); tabNudge.v = dir * 190.f; return; }   // далі нікуди — капсула ледь пружинить
    const int from = tabPos(libTab), to = tabPos(dest);   // порожні колекції між ними перестрибуємо
    tabOrder.erase(tabOrder.begin() + from);
    tabOrder.insert(tabOrder.begin() + to, libTab);
    tabMoveAt = time; tabMoveDir = dir;
}

void App::endTabMove(bool keep) {
    if (!keep) tabOrder = moveFrom;
    else if (tabOrder != moveFrom) {
        cfg.tabOrder.clear();
        for (const int t : tabOrder) cfg.tabOrder.push_back(tabKey(t));
        markDirty();
    }
    moveFrom.clear();
    tabsShowAt = time;
}

// Розкладка сітки з налаштувань; позиції прокрутки скидаються — у новій розкладці вони інші
void App::applyLibraryLayout() {
    useLayout(libTab);
    startMorph();
    libScroll = 0; std::fill(libScrollTab.begin(), libScrollTab.end(), 0.f);
}

int App::lookOf(int tab) const {
    const std::string key = tabKey(tab);
    for (const auto& [k, code] : cfg.looks) if (k == key) return code;
    return -1;
}

void App::useLayout(int tab) {
    const int code = tab >= 0 && tab < tabCount() ? lookOf(tab) : -1;
    if (code < 0) LibraryScroll::configure(cfg.libHoriz, cfg.libRows, cfg.libSize);
    else LibraryScroll::configure(code / 100 != 0, code / 10 % 10, code % 10);
}

void App::setLook(int tab, int code) {
    const std::string key = tabKey(tab);
    std::erase_if(cfg.looks, [&](const auto& e) { return e.first == key; });
    if (code >= 0) cfg.looks.push_back({ key, code });
    markDirty();
    startMorph();
    if (tab < int(libScrollTab.size())) libScrollTab[tab] = 0;
    if (tab == libTab) { libScroll = 0; }
    useLayout(libTab);
}

// Спільний вигляд — для всіх вкладок без свого. Зміна в налаштуваннях спершу прибирає свої вигляди: інакше її не видно
void App::setSharedLook(int code) {
    cfg.libHoriz = code >= 100; cfg.libRows = code / 10 % 10; cfg.libSize = code % 10;
    markDirty();
    applyLibraryLayout();
}

// Зміна з панелі: у вкладки зі своїм виглядом — її, інакше — спільний
void App::changeLook(int tab, int code) {
    if (lookOf(tab) >= 0) setLook(tab, code); else setSharedLook(code);
}

// Вигляд вкладки — панель знизу: сітку над нею видно, і вона міняється одразу. Рядки: вмикач «Лише для цієї вкладки» (вимкнений —
// міняється спільний вигляд, той самий, що в налаштуваннях), розкладка, гортання вбік чи вниз, розмір плиток, фон. ↑↓ — рядок,
// ←→ — значення. Фон від вмикача не залежить: A — вибрати, X — знову як усюди.
// opts — для дотику: OptOwn вмикач, з OptLayout розкладки (LAYOUTS), з OptScroll «Убік» і «Вниз», з OptSize три розміри, OptBg фон, OptBgReset фон як усюди.
namespace {
constexpr auto& LAYOUTS = LibraryScroll::LAYOUTS;
constexpr int NLAYOUTS = LibraryScroll::NLAYOUTS;
enum : int { OptOwn, OptLayout, OptScroll = OptLayout + NLAYOUTS, OptSize = OptScroll + 2, OptBg = OptSize + 3, OptBgReset };
int layoutOf(int code) { return LibraryScroll::layoutOf(code); }
}
int App::sharedLook() const { return (cfg.libHoriz ? 100 : 0) + cfg.libRows * 10 + cfg.libSize; }
int App::lookCode(int tab) const {
    const int c = lookOf(tab);
    return c >= 0 ? c : sharedLook();
}

void App::tabLookMenu() {
    const int tab = libTab;
    Modal m{ i18n::fmt("Вигляд вкладки «%s»", tabName(tab).c_str()), "", {} };
    m.lookSheet = true;
    m.opts.push_back({ "", "", false, [this, tab] { setLook(tab, lookOf(tab) >= 0 ? -1 : lookCode(tab)); lookRow = LookOwn; } });
    for (int k = 0; k < NLAYOUTS; k++)
        m.opts.push_back({ "", "", false, [this, tab, k] { changeLook(tab, LibraryScroll::withLayout(lookCode(tab), k)); lookRow = LookLayout; } });
    for (const bool side : { true, false })
        m.opts.push_back({ "", "", false, [this, tab, side] { changeLook(tab, LibraryScroll::withSide(lookCode(tab), side)); lookRow = LookScroll; } });
    for (int k = 0; k < 3; k++)
        m.opts.push_back({ "", "", false, [this, tab, k] { changeLook(tab, lookCode(tab) / 10 * 10 + k); lookRow = LookSize; } });
    m.opts.push_back({ "", "", false, [this, tab] { closeModal(); refreshBgs(); openBgPicker(tab); bgDip = .8f; } });
    m.opts.push_back({ "", "", false, [this, tab] { setTabBg(tab, ""); lookRow = LookBg; } });
    lookRow = LookLayout;
    openModal(std::move(m));
}

void App::lookSheetPress(u64 k) {
    const int tab = libTab, c = lookCode(tab);
    if (k & (HidNpadButton_B | HidNpadButton_Minus)) { snd::play(snd::Back); closeModal(); return; }
    const int row = lookRow;
    if (k & HidNpadButton_AnyUp) lookRow = std::max(0, lookRow - 1);
    if (k & HidNpadButton_AnyDown) lookRow = std::min<int>(LookBg, lookRow + 1);
    if (lookRow != row) { snd::play(snd::AccFocus); return; }
    const int dir = (k & HidNpadButton_AnyRight) ? 1 : (k & HidNpadButton_AnyLeft) ? -1 : 0;
    if (lookRow == LookOwn) { if (dir || (k & HidNpadButton_A)) { modal.opts[OptOwn].fn(); snd::play(snd::Decide); } return; }
    if (lookRow == LookBg) {
        if (k & HidNpadButton_A) { snd::play(snd::Decide); const auto open = modal.opts[OptBg].fn; open(); }   // копія: вікно закриється
        else if ((k & HidNpadButton_X) && ownBg(tab)) { modal.opts[OptBgReset].fn(); snd::play(snd::Decide); }
        return;
    }
    if (!dir) return;
    if (lookRow == LookLayout) {
        const int next = layoutOf(c) + dir;
        if (next < 0 || next >= NLAYOUTS) { snd::play(snd::Limit); return; }
        modal.opts[OptLayout + next].fn();
    } else if (lookRow == LookScroll) {
        const bool side = dir < 0;
        if (side == (c >= 100) || !LibraryScroll::bothWays(c)) { snd::play(snd::Limit); return; }
        modal.opts[OptScroll + !side].fn();
    } else {
        const int next = c % 10 + dir;
        if (next < 0 || next > 2) { snd::play(snd::Limit); return; }
        modal.opts[OptSize + next].fn();
    }
    snd::play(snd::Decide);
}

void App::drawLookSheet(float a) {
    const int tab = libTab, c = lookCode(tab);
    const bool own = lookOf(tab) >= 0;
    constexpr float W = 960, H = 310, ROW = 56, X = (1280 - W) / 2, PAD = 32, SEG = 48, LBL = 148;
    const float y0 = 720 - H + 40 * (1 - a);
    fillRect(0, 0, 1280, 720, rgb(0x000000, Uint8(70 * a)));                   // сітку видно: лише легке затемнення
    hits.push_back({ { 0, 0, 1280, y0 }, HShade, 0, 0 });
    nvgSave(vg);
    nvgGlobalAlpha(vg, a);
    fillRound(X, y0, W, H + 40, 28, rgb(C_DIALOG));
    hits.push_back({ { X, y0, W, H }, HBlock, 0, 0 });
    const float ownW = float(textWidth(T("Лише для цієї вкладки"), 16, Medium));
    textMid(ellipsize(modal.title, 22, Semi, W - 2 * PAD - 90 - ownW), 22, Semi, X + PAD, y0 + 38, INK);
    // вмикач «Лише для цієї вкладки»
    lookKnob = approach(lookKnob, own ? 1.f : 0.f, 1.f / 60, 18);
    const float tx = X + W - PAD - 46, ty = y0 + 24;
    textMid(T("Лише для цієї вкладки"), 16,Medium, tx - 12, y0 + 38, INK2, Right);
    fillRound(tx, ty, 46, 28, 14, mix(rgb(C_TRACK), accent(), lookKnob));
    fillCircle(tx + 14 + 18 * lookKnob, ty + 14, 11, mix(INK, knobOn(), lookKnob));
    hits.push_back({ { tx - 22 - ownW, ty - 10, 68 + ownW, 48 }, HOpt, 0, 0 });
    if (lookRow == LookOwn) shimmerStroke(1.f, tx - 7, ty - 7, 60, 42, 21);
    // ряди-сегменти
    auto seg = [&](int row, float cy, const char* label, const std::vector<const char*>& names, int sel, int first) {
        textMid(T(label), 17, Medium, X + PAD, cy, INK2);
        const float sx = X + PAD + LBL, sw = W - 2 * PAD - LBL, g = 6;
        const int n = int(names.size());
        const float bw = (sw - g * (n + 1)) / n;
        fillRound(sx, cy - SEG / 2, sw, SEG, SEG / 2, rgb(0x000000, 90));
        int k = 0;
        for (const char* name : names) {
            const float bx = sx + g + k * (bw + g);
            if (k == sel) fillRound(bx, cy - SEG / 2 + g, bw, SEG - 2 * g, (SEG - 2 * g) / 2, withA(rgb(0xffffff), .22f));
            textMid(T(name), 16, k == sel ? Semi : Medium, bx + bw / 2, cy, k == sel ? INK : INK3, Center, int(bw - 12));
            hits.push_back({ { bx, cy - SEG / 2, bw, SEG }, HOpt, first + k, 0 });
            k++;
        }
        if (lookRow == row) shimmerStroke(1.f, sx - 5, cy - SEG / 2 - 5, sw + 10, SEG + 10, SEG / 2 + 5);
    };
    std::vector<const char*> layouts;
    for (const auto& l : LAYOUTS) layouts.push_back(l.name);
    float cy = y0 + 98;
    seg(LookLayout, cy, "Розкладка", layouts, layoutOf(c), OptLayout);
    if (LibraryScroll::bothWays(c)) seg(LookScroll, cy += ROW, "Гортання", { "Убік", "Вниз" }, c >= 100 ? 0 : 1, OptScroll);
    else seg(LookScroll, cy += ROW, "Гортання", { "Убік" }, 0, OptScroll);          // ряди гортаються лише вбік
    seg(LookSize, cy += ROW, "Розмір плиток",{ "Малі", "Звичайні", "Великі" }, c % 10, OptSize);
    if (!bgs.empty()) {                                       // фон: мініатюра й назва; свій — з кнопкою повернути спільний
        cy += ROW;
        const float sx = X + PAD + LBL, sw = W - 2 * PAD - LBL, g = 6, th = SEG - 2 * g, tw = th * 16 / 9;
        const bool mine = ownBg(tab) != nullptr;
        const std::string name = T(bgs[tabBg(tab)].name.c_str());
        textMid(T("Фон"), 17, Medium, X + PAD, cy, INK2);
        fillRound(sx, cy - SEG / 2, sw, SEG, SEG / 2, rgb(0x000000, 90));
        hits.push_back({ { sx, cy - SEG / 2, sw, SEG }, HOpt, OptBg, 0 });
        const float ix = sx + g + 8;
        if (lookThumb) imageFill(lookThumb, ix, cy - th / 2, tw, th, 8); else fillRound(ix, cy - th / 2, tw, th, 8, withA(rgb(0xffffff), .08f));
        const float nx = ix + tw + 14; float right = sx + sw - 18;
        if (mine) {
            const int lw = textWidth(T("Як усюди"), 15, Medium); float kw = 0, kx = right - lw - 8 - 26;
            textMid(T("Як усюди"), 15, Medium, right, cy, INK2, Right);
            hits.push_back({ { kx - 10, cy - SEG / 2, right - kx + 28, SEG }, HOpt, OptBgReset, 0 });
            right = kx - 12;
            keyGlyph("X", kx, cy - 13, false, kw);
            textMid(name, 16, Semi, nx, cy, INK, Left, int(right - nx));
        } else {
            textMid(T("Як усюди"), 16, Semi, nx, cy, INK);
            const float x2 = nx + textWidth(T("Як усюди"), 16, Semi) + 12;
            textMid(name, 16, Medium, x2, cy, INK3, Left, int(right - x2));
        }
        if (lookRow == LookBg) shimmerStroke(1.f, sx - 5, cy - SEG / 2 - 5, sw + 10, SEG + 10, SEG / 2 + 5);
    }
    nvgRestore(vg);
}

u64 App::cardUid(CardRef c) const {
    return c.hb ? (std::hash<std::string>{}(nros[c.index].path) | (1ULL << 63)) : tiles[view[lv(c.index)]].g.id;
}

// Місце картки (у координатах сітки, без прокрутки): поки йде перехід — їде від старого до нового, інакше — як є
Rect App::morphCard(int tab, CardRef c, float x, float y, float s, float dt) {
    CardAnim& m = cardAnim[cardUid(c) * 31 + u64(tab)];
    if (morphT <= 0 || m.s <= 0 || m.seen + 1 < frameNo) m.x = x, m.y = y, m.s = s;   // не було видно — одразу на місце
    else { m.x = approach(m.x, x, dt, 11); m.y = approach(m.y, y, dt, 11); m.s = approach(m.s, s, dt, 11); }
    m.seen = frameNo;
    return { m.x, m.y, m.s, m.s };
}

void App::focusRunning() {
    for (int k = 0; k < int(allCards.size()); k++) {
        if (cardActive(allCards[k]) && !isAppSlot(allCards[k])) { allCur = k; break; }
    }
    if (libTab == TabAll) syncSelection();
}

std::vector<App::CardRef> App::everyCard() const {
    std::vector<CardRef> out;
    for (int k = 0; k < int(libOrd.size()); k++) out.push_back({ false, k });
    for (int k = 0; k < int(nros.size()); k++) out.push_back({ true, k });
    return out;
}

namespace {
constexpr auto allFile = "sdmc:/config/onyxshell/allgames.txt";      // .nro, додані в «Усі ігри»
constexpr auto timesFile = "sdmc:/config/onyxshell/nrotimes.txt";    // коли що запускали з меню
constexpr auto pinsFile = "sdmc:/config/onyxshell/pins.txt";         // закріплені ігри
constexpr auto playFile = "sdmc:/config/onyxshell/nroplay.txt";      // хвилини в .nro
constexpr auto newFile = "sdmc:/config/onyxshell/new.txt";           // щойно встановлені ігри

// Усі файли — рядки «число ключ»
template<class F> void readTimes(const char* path, F&& add) {
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        unsigned long long t = 0; int n = 0;
        if (sscanf(line, "%llu %n", &t, &n) < 1 || !n) continue;
        std::string key = line + n;
        while (!key.empty() && (key.back() == '\n' || key.back() == '\r')) key.pop_back();
        if (!key.empty()) add(std::move(key), u64(t));
    }
    fclose(f);
}

template<class List> void writeTimes(const char* path, const List& list) {
    FILE* f = fopen(path, "w");
    if (!f) return;
    for (const auto& [key, t] : list) fprintf(f, "%llu %s\n", (unsigned long long)t, key.c_str());
    fclose(f);
}
}

bool App::inAll(const std::string& path) const {
    return std::any_of(allHb.begin(), allHb.end(), [&](const auto& e) { return e.first == path; });
}

void App::setInAll(const std::string& path, bool on) {
    std::erase_if(allHb, [&](const auto& e) { return e.first == path; });
    if (on) allHb.push_back({ path, u64(::time(nullptr)) });
    writeTimes(allFile, allHb);
    buildAllCards();
    if (on) for (int k = 0; k < int(allCards.size()); k++)
        if (allCards[k].hb && nros[allCards[k].index].path == path) { allCur = k; break; }
    if (libTab == TabAll) syncSelection();
}

u64 App::launchTime(const std::string& key) const {
    const auto it = launchTimes.find(key);
    return it == launchTimes.end() ? 0 : it->second;
}

void App::loadLaunchTimes() {
    readTimes(timesFile, [&](std::string key, u64 t) { launchTimes[std::move(key)] = t; });
    readTimes(pinsFile, [&](std::string key, u64 t) { gamePins[std::move(key)] = t; });
    readTimes(playFile, [&](std::string key, u64 t) { nroPlay.minutes[std::move(key)] = t; });
    readTimes(newFile, [&](std::string key, u64 t) { newGames[std::move(key)] = t; });
}

void App::markNew(const std::vector<sys::Game>& games) {
    if (tiles.empty()) return;                            // першого списку порівнювати нема з чим
    std::unordered_set<u64> had;
    for (const auto& t : tiles) had.insert(t.g.id);
    bool changed = false;
    for (const auto& g : games)
        // recordTime 0 — картридж без запису: його немає в кеші, тож «новим» був би щоразу. Kefir ставить свій форвардер наново
        if (g.recordTime && !had.count(g.id) && g.id != sys::kAppSlotId && !isKefirForwarder(g)) {
            newGames[gameKey(g.id)] = u64(::time(nullptr));
            changed = true;
            sys::log("new game: %016lX", (unsigned long)g.id);
        }
    // Якщо нові всі ігри, то не нова жодна: мітка на кожній нічого не виділяє
    const bool allNew = !newGames.empty() && std::all_of(games.begin(), games.end(), [&](const sys::Game& g) {
        if (g.id == sys::kAppSlotId || isKefirForwarder(g)) return true;
        const auto it = newGames.find(gameKey(g.id));
        return it != newGames.end() && playedAt(g) < it->second;
    });
    if (allNew) { newGames.clear(); changed = true; }
    if (changed) writeTimes(newFile, newGames);
}

void App::countNro(const std::string& next) {
    std::vector<sys::Game> box(1);
    box[0].id = sys::kAppSlotId;
    sys::refreshStats(box, {});
    bool changed = false;
    const std::string path = nroPlay.settle(box[0].playMinutes, box[0].launches > 0, next, changed);
    if (changed) { writeTimes(playFile, nroPlay.minutes); sys::log("onyx box: %lu min, %lu min in %s", (unsigned long)box[0].playMinutes, (unsigned long)nroPlay.of(path), path.c_str()); }
    // «Коли відкривали» система й іграм ставить на останній вихід, тож і тут кінець, а не старт: інакше програма, яку закрили
    // заради цього .nro, лишалася б новішою за нього
    if (!path.empty() && box[0].lastPlayed > launchTime(path)) { launchTimes[path] = box[0].lastPlayed; writeTimes(timesFile, launchTimes); }
}

// Закріпити чи відкріпити картку; курсор їде за нею на нове місце
void App::togglePin(const std::string& key) {
    if (key == gameKey(sys::kAppSlotId)) return;
    bool on = true;
    if (key[0] == 'N') {
        const auto n = std::find_if(nros.begin(), nros.end(), [&](const auto& e) { return "N " + e.path == key; });
        if (n == nros.end()) return;
        on = !n->star;
        if (!sys::starNro(*n, on)) { snd::play(snd::Error); notify(T("Не вдалося змінити налаштування")); return; }
    } else {
        if (gamePins.erase(key)) on = false; else gamePins[key] = u64(::time(nullptr));
        writeTimes(pinsFile, gamePins);
    }
    startMorph();
    refreshCollections();
    for (int k = 0; k < libraryCount(); k++) if (cardKey(cardAt(libTab, k)) == key) { cursorFor(libTab) = k; break; }
    syncSelection();
    snd::play(snd::Decide);
    notify(on ? T("Закріплено") : T("Відкріплено"));
}

void App::touchLaunch(const std::string& key) {
    launchTimes[key] = u64(::time(nullptr));
    writeTimes(timesFile, launchTimes);
}

void App::touchInAll(const std::string& path) {
    touchLaunch(path);
    // Запущений homebrew потрапляє в «Усі ігри» сам (а запущений знову — піднімається вгору)
    const auto it = std::find_if(allHb.begin(), allHb.end(), [&](const auto& e) { return e.first == path; });
    if (it != allHb.end()) it->second = launchTime(path); else allHb.push_back({ path, launchTime(path) });
    writeTimes(allFile, allHb);
    buildAllCards();
}

// Kefir Hub сам записує, що й коли запустив: розділ — шлях без «sdmc:», у ньому timestamp=<POSIX>. Переносимо новіші за наші.
// В «Усі ігри» йде лише те, що відкрили після останнього відомого нам запуску: інакше перше ж читання додало б туди всю історію,
// а прибране вручну поверталося б. Рядок самого Hub пропускаємо: там не час, а такти процесора.
void App::importHubLaunches() {
    if (!allHbLoaded) buildAllCards();                     // спершу прочитати наш список: нижче він переписується
    FILE* f = fopen("sdmc:/config/kefir/playlog.ini", "r");
    if (!f) return;
    const u64 now = u64(::time(nullptr));
    u64 known = 0;
    for (const auto& [key, t] : launchTimes) known = std::max(known, t);
    bool times = false, all = false;
    std::string path;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') {
            const char* e = strrchr(line, ']');
            path = e ? "sdmc:" + std::string(line + 1, size_t(e - line - 1)) : "";
            if (path == "sdmc:/hbmenu.nro" || std::none_of(nros.begin(), nros.end(), [&](const auto& n) { return n.path == path && n.name != "Kefir Hub"; })) path.clear();
            continue;
        }
        unsigned long long t = 0;
        if (path.empty() || sscanf(line, " timestamp = %llu", &t) != 1 || t <= launchTime(path) || t > now + 86400) continue;
        launchTimes[path] = t; times = true;
        if (!known || t <= known) continue;
        std::erase_if(allHb, [&](const auto& e) { return e.first == path; });
        allHb.push_back({ path, u64(t) }); all = true;
    }
    fclose(f);
    if (times) writeTimes(timesFile, launchTimes);
    if (all) writeTimes(allFile, allHb);
    if (times) sys::log("hub launches: imported%s", all ? ", new in all games" : "");
}

// Y — наступний порядок; діє на всі вкладки.
void App::cycleSort() {
    static const char* names[] = { "За назвою", "Останній запуск", "Час у грі" };
    cfg.sort = (cfg.sort + 1) % 3;
    markDirty();
    startMorph();
    rebuildView();
    cursorFor(libTab) = 0;
    syncSelection();
    libScroll = 0;
    snd::play(snd::Decide);
    notify(T(names[cfg.sort]));                           // коротко: «острів» вузький, а що це порядок — видно з того, як переїхали плитки
    if (libraryCount()) sys::log("sort: %d, first «%s»", cfg.sort, cardName(cardAt(libTab, 0)).c_str());
}

// Склад «Усіх ігор»: ігри в порядку libOrd і додані .nro. Порядок спільний: за часом, за назвою чи за часом у грі.
void App::buildAllCards() {
    if (!allHbLoaded) {
        allHbLoaded = true;
        readTimes(allFile, [&](std::string path, u64 t) { allHb.push_back({ std::move(path), t }); });
    }
    hbOrd.resize(nros.size());                            // Homebrew: nros уже за назвою; інакше — останні запущені першими
    for (int k = 0; k < int(nros.size()); k++) hbOrd[k] = k;
    // «Останній запуск»: час запуску з меню, а ще не запущені — за датою файлу. «Час у грі» — так само, де хвилин порівну
    const auto recent = [&](int k) { const u64 t = launchTime(nros[k].path); return t ? t : nros[k].mtime; };
    if (cfg.sort) std::stable_sort(hbOrd.begin(), hbOrd.end(), [&](int a, int b) { return recent(a) > recent(b); });
    if (cfg.sort == 2) std::stable_sort(hbOrd.begin(), hbOrd.end(), [&](int a, int b) { return nroPlay.of(nros[a].path) > nroPlay.of(nros[b].path); });
    std::stable_partition(hbOrd.begin(), hbOrd.end(), [&](int k) { return nros[k].star; });
    const std::string keep = allCur >= 0 && allCur < int(allKeys.size()) ? allKeys[allCur] : "";
    allCards.clear();
    const std::string q = lowerAscii(query);
    for (int k = 0; k < int(libOrd.size()); k++) allCards.push_back({ false, k });
    std::vector<std::pair<int,u64>> hb;                  // індекс у nros, час
    for (int k = 0; k < int(nros.size()); k++)
        for (const auto& e : allHb)
            if (e.first == nros[k].path && (q.empty() || lowerAscii(nros[k].name).find(q) != std::string::npos)) { hb.push_back({ k, e.second }); break; }
    const auto when = [&](CardRef r) -> u64 {
        if (!r.hb) return playedAt(tiles[view[lv(r.index)]].g);
        for (const auto& [k, t] : hb) if (k == r.index) return std::max(t, launchTime(nros[k].path));
        return 0;
    };
    const auto played = [&](CardRef r) -> u64 { return r.hb ? nroPlay.of(nros[r.index].path) : tiles[view[lv(r.index)]].g.playMinutes; };
    for (const auto& [k, t] : hb) allCards.push_back({ true, k });
    if (!hb.empty()) std::stable_sort(allCards.begin(), allCards.end(), [&](CardRef a, CardRef b) {
        if (cfg.sort == 2) { if (played(a) != played(b)) return played(a) > played(b); if (a.hb != b.hb) return !a.hb; if (!a.hb) return a.index < b.index; return when(a) > when(b); }
        if (cfg.sort == 1 && when(a) != when(b)) return when(a) > when(b);
        if (cfg.sort == 1 && !a.hb && !b.hb) return a.index < b.index;
        return strcasecmp(cardName(a).c_str(), cardName(b).c_str()) < 0;
    });
    std::stable_partition(allCards.begin(), allCards.end(), [&](CardRef r) { return pinned(r); });   // закріплені — одразу за останнім відкритим
    // Останнє відкрите (cfg.lastFirst) — перше за будь-якого порядку; запущене зараз — перше поготів. Час додавання в «Усі ігри»
    // (when) тут не годиться: рахуємо лише запуски. Обгортка «Onyx Box» місця не забирає.
    int lead = 0;
    if (q.empty() && !allCards.empty() && (cfg.lastFirst || cfg.playingTile)) {
        const auto opened = [&](CardRef r) -> u64 {
            if (isAppSlot(r)) return 0;
            if (cardActive(r)) return ~0ull;
            if (!cfg.lastFirst) return 0;
            if (r.hb) return launchTime(nros[r.index].path);
            return playedAt(tiles[view[lv(r.index)]].g);
        };
        const auto it = std::max_element(allCards.begin(), allCards.end(), [&](CardRef a, CardRef b) { return opened(a) < opened(b); });
        if (opened(*it)) { std::rotate(allCards.begin(), it, it + 1); lead = 1; }
    }
    if (q.empty() && !newGames.empty()) {                 // нові — одразу за першою, найсвіжіші попереду, перед закріпленими
        const auto fresh = std::stable_partition(allCards.begin() + lead, allCards.end(), [&](CardRef r) { return newSince(r) > 0; });
        std::stable_sort(allCards.begin() + lead, fresh, [&](CardRef a, CardRef b) { return newSince(a) > newSince(b); });
    }
    // Kefir Hub — інструмент, його місце в доці; форвардер Kefir щоразу ставить наново, тож ховаємо плитку, а не програму. Запущений чи
    // відкритий останнім — перший, як усі: інакше після закриття плитка зникала на очах. Без hbmenu.nro кнопки в доці немає — плитка
    // лишається. Закріплений — теж. Пошук і колекції його бачать.
    if (hasHb && q.empty())
        allCards.erase(std::remove_if(allCards.begin() + lead, allCards.end(),
                                      [&](CardRef r) { return !r.hb && !pinned(r) && isKefirForwarder(tiles[view[lv(r.index)]].g); }), allCards.end());
    std::vector<std::string> keys;
    keys.reserve(allCards.size());
    for (const auto& r : allCards) keys.push_back(cardKey(r));
    if (!allKeys.empty() && keys != allKeys) startMorph();   // склад чи порядок змінився — плитки доїжджають
    allKeys = std::move(keys);
    allCur = std::clamp(allCur, 0, std::max(0, int(allCards.size()) - 1));
    for (int k = 0; k < int(allKeys.size()); k++) if (!keep.empty() && allKeys[k] == keep) { allCur = k; break; }
}

void App::pickHomebrew() {
    Modal m{ T("Homebrew в «Усіх іграх»"), "", {} };
    m.opts.push_back({ T("Готово"), "", false, [this] { closeModal(); } });
    for (int k = 0; k < int(nros.size()); k++) {
        const std::string path = nros[k].path;
        m.opts.push_back({ nros[k].name, inAll(path) ? T("Додано") : "", false, [this, path] {
            setInAll(path, !inAll(path));
            modal.opts[mi].hint = inAll(path) ? T("Додано") : "";
        } });
    }
    openModal(std::move(m));
}

std::string App::cardKey(CardRef ref) const {
    if (ref.hb) return "N " + nros[ref.index].path;
    char id[20];
    snprintf(id,sizeof id,"G %016llX",(unsigned long long)tiles[view[lv(ref.index)]].g.id);
    return id;
}

const std::string& App::cardName(CardRef ref) const {
    return ref.hb ? nros[ref.index].name : tiles[view[lv(ref.index)]].g.name;
}

void App::loadCollections() {
    if (access(file,F_OK) != 0) rename(backup,file);
    FILE* f = fopen(file,"r");
    if (!f) return;
    char line[2048];
    while (fgets(line,sizeof line,f)) {
        line[strcspn(line,"\r\n")] = 0;
        if (!strncmp(line,"C ",2) && line[2]) collections.push_back({line+2});
        else if (!collections.empty() && (!strncmp(line,"G ",2) || !strncmp(line,"N ",2)))
            collections.back().keys.emplace_back(line);
    }
    fclose(f);
    refreshCollections();
}

bool App::saveCollections() {
    mkdir("sdmc:/config",0777);
    mkdir("sdmc:/config/onyxshell",0777);
    FILE* f = fopen(staged,"w");
    if (!f) return false;
    for (const auto& c : collections) {
        fprintf(f,"C %s\n",c.name.c_str());
        for (const auto& key : c.keys) fprintf(f,"%s\n",key.c_str());
    }
    bool ok = !ferror(f);
    if (fclose(f) || !ok) return false;
    remove(backup);
    if (access(file,F_OK)==0 && rename(file,backup)) return false;
    if (rename(staged,file)) { rename(backup,file); return false; }
    remove(backup);
    return true;
}

void App::refreshCollections() {
    buildAllCards();
    libScrollTab.resize(tabCount());
    rebuildTabOrder();
    mainTab = tabFromKey(cfg.mainTab);                    // колекцію видалили чи додали — номер головної міг змінитись
    if (collections.empty()) { syncSelection(); return; }
    std::unordered_map<std::string,CardRef> all;
    for (const auto r : everyCard()) all.emplace(cardKey(r),r);
    for (auto& c : collections) {
        c.cards.clear();
        for (const auto& key : c.keys) {
            auto it = all.find(key);
            if (it != all.end()) c.cards.push_back(it->second);
        }
        std::sort(c.cards.begin(),c.cards.end(),[this](CardRef a, CardRef b) {
            if (const bool p = pinned(a); p != pinned(b)) return p;
            if (cfg.sort && !a.hb && !b.hb) return a.index < b.index;
            if (cfg.sort && a.hb != b.hb) return !a.hb;
            return strcasecmp(cardName(a).c_str(),cardName(b).c_str()) < 0;
        });
        c.cursor = std::clamp(c.cursor,0,std::max(0,int(c.cards.size())-1));
    }
    syncSelection();
}

void App::nameCollection(int index, std::string key) {
    closeModal();
    std::string name = index < 0 ? "" : collections[index].name;
    if (!sys::keyboard(name,T("Назва колекції"))) return;
    name.erase(0,name.find_first_not_of(" \t"));
    name.erase(name.find_last_not_of(" \t")+1);
    if (name.empty() || name.find_first_of("\r\n") != std::string::npos) return;
    for (int t=0; t<tabCount(); ++t)
        if ((index < 0 || t != index+TabFixed) && !strcasecmp(tabName(t).c_str(),name.c_str())) {
            notify(T("Така назва вже є")); return;
        }
    if (index < 0) {
        collections.push_back({name});
        if (!key.empty()) collections.back().keys.push_back(key);
    } else {
        if (cfg.mainTab == "c:" + collections[index].name) { cfg.mainTab = "c:" + name; markDirty(); }   // головна — перейменована колекція
        for (auto& e : cfg.looks) if (e.first == "c:" + collections[index].name) { e.first = "c:" + name; markDirty(); }
        for (auto& key : cfg.tabOrder) if (key == "c:" + collections[index].name) { key = "c:" + name; markDirty(); }
        for (auto& e : cfg.tabBgs) if (e.first == "c:" + collections[index].name) { e.first = "c:" + name; markDirty(); }
        name.swap(collections[index].name);
    }
    if (!saveCollections()) {
        if (index < 0) collections.pop_back(); else name.swap(collections[index].name);
        notify(T("Не вдалося зберегти колекції")); return;
    }
    refreshCollections();
    if (index < 0) {
        setLibTab(tabCount()-1);
        if (key.empty()) editMembers();
    }
}

void App::manageCollections() {
    // − : меню вкладки — її вигляд, склад «Усіх ігор» і колекції
    Modal m{tabName(libTab),"",{}};
    m.opts.push_back({T("Вигляд вкладки"),"",false,[this]{ closeModal(); later([this]{ tabLookMenu(); }); }});
    m.opts.push_back({T("Перемістити вкладку"),"",false,[this]{ closeModal(); startTabMove(); }});
    if (libTab == TabAll && !nros.empty()) m.opts.push_back({T("Додати homebrew…"),"",false,[this]{ closeModal(); later([this]{ pickHomebrew(); }); }});
    m.opts.push_back({T("Створити колекцію"),"",false,[this]{ nameCollection(-1); }});
    if (collOf(libTab) >= 0) {
        const int idx = collOf(libTab);
        m.opts.push_back({T("Змінити склад"),"",false,[this]{ editMembers(); }});
        m.opts.push_back({T("Перейменувати"),"",false,[this,idx]{ nameCollection(idx); }});
        m.opts.push_back({T("Видалити колекцію"),"",true,[this,idx]{
            Modal confirm{T("Видалити лише колекцію?"),collections[idx].name,{}};
            confirm.pair = true; confirm.focus = 0;
            confirm.opts = {{T("Скасувати"),"",false,[this]{ closeModal(); }},
                {T("Видалити"),"",true,[this,idx]{
                    closeModal();
                    int near = nextTab(-1);               // після видалення — сусідня зліва, а немає — справа
                    if (near < 0) near = nextTab(1);
                    if (near > idx + TabFixed) near--;    // номери колекцій після видаленої зсуваються
                    auto old = std::move(collections[idx]);
                    collections.erase(collections.begin()+idx);
                    if (!saveCollections()) {
                        collections.insert(collections.begin()+idx,std::move(old));
                        notify(T("Не вдалося зберегти колекції")); return;
                    }
                    std::erase_if(cfg.looks, [&](const auto& e) { return e.first == "c:" + old.name; });   // вигляд, фон і місце зникають разом із нею
                    std::erase_if(cfg.tabBgs, [&](const auto& e) { return e.first == "c:" + old.name; });
                    std::erase(cfg.tabOrder, "c:" + old.name);
                    markDirty();
                    libPrevTab = libTab = near; libSwitch = 1; libScroll = libScrollTab[libTab];
                    refreshCollections();
                }}};
            openModal(std::move(confirm));
        }});
    }
    openModal(std::move(m));
}

void App::toggleMember(int index, const std::string& key) {
    auto& keys = collections[index].keys;
    auto old = keys;
    if (!std::erase(keys,key)) keys.push_back(key);
    if (!saveCollections()) { keys.swap(old); notify(T("Не вдалося зберегти колекції")); return; }
    refreshCollections();
}

void App::chooseCollection(std::string key) {
    Modal m{T("Додати до колекції"),"",{}};
    m.opts.push_back({T("Нова колекція"),"",false,[this,key]{ nameCollection(-1,key); }});
    for (int i=0; i<int(collections.size()); ++i) {
        const auto& c = collections[i];
        if (std::find(c.keys.begin(),c.keys.end(),key) != c.keys.end()) continue;
        m.opts.push_back({c.name,"",false,[this,key,i]{ closeModal(); toggleMember(i,key); }});
    }
    openModal(std::move(m));
}

void App::editMembers() {
    const int index = collOf(libTab);
    if (index < 0) return;
    const auto& c = collections[index];
    Modal m{c.name,"",{}};
    m.opts.push_back({T("Готово"),"",false,[this]{closeModal();}});
    for (const auto r : everyCard()) {
        const auto key = cardKey(r);
        const bool has = std::find(c.keys.begin(),c.keys.end(),key) != c.keys.end();
        m.opts.push_back({cardName(r),has ? T("Додано") : "",false,[this,index,key] {
            toggleMember(index,key);
            const auto& keys = collections[index].keys;
            modal.opts[mi].hint = std::find(keys.begin(),keys.end(),key) != keys.end() ? T("Додано") : "";
        }});
    }
    openModal(std::move(m));
}
} // namespace ui
