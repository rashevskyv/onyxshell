// Інтерфейс Onyx Shell: головний цикл, повідомлення ядра, кнопки й дотики, ігри та вікна-дії.
#include "app.hpp"
#include "overclock.hpp"
#include "preset.hpp"
#include "bridge.hpp"
#include "update.hpp"
#include "bridge_saves.hpp"
#include "covers.hpp"
#include "dates.hpp"
#include <malloc.h>
#include <thread>

namespace ui {

// ======================================================================
void App::loadResources() {
    hasHb = access("sdmc:/hbmenu.nro", F_OK) == 0;
    kefir = hasHb && sys::nroTitle("sdmc:/hbmenu.nro").find("Kefir") != std::string::npos;
}

void App::rebuildView() {
    view.clear();
    std::string q = lowerAscii(query);
    for (int i = 0; i < int(tiles.size()); i++)
        if (q.empty() || lowerAscii(tiles[i].g.name).find(q) != std::string::npos) view.push_back(i);
    // порядок системи (запущена — перша): ним стоять ігри, однакові за вибраним сортуванням
    std::stable_sort(view.begin(), view.end(), [&](int a, int b) {
        const auto& A = tiles[a].g; const auto& B = tiles[b].g;
        const u64 run = sys::game::active() ? sys::game::id() : 0;
        if ((A.id == run) != (B.id == run)) return A.id == run;
        return A.recordTime > B.recordTime;
    });
    kefirIdx = -1;
    for (int i = 0; i < int(view.size()); i++) {
        const auto& g = tiles[view[i]].g;
        if (!isKefirForwarder(g)) continue;
        if (kefirIdx < 0 || g.id == sys::kKefirId) kefirIdx = i;
    }
    libOrd.resize(view.size());
    for (int i = 0; i < int(view.size()); i++) libOrd[i] = i;
    std::stable_sort(libOrd.begin(), libOrd.end(), [&](int a, int b) {   // Y у бібліотеці: за назвою / остання гра / час у грі
        const auto& A = tiles[view[a]].g; const auto& B = tiles[view[b]].g;
        if (cfg.sort == 1) { const u64 a = playedAt(A), b = playedAt(B); if (a != b) return a > b; }
        if (cfg.sort == 2 && A.playMinutes != B.playMinutes) return A.playMinutes > B.playMinutes;
        return strcasecmp(A.name.c_str(), B.name.c_str()) < 0;
    });
    refreshCollections();
}

void App::notify(const std::string& m) {
    island(m);                                               // меню на екрані — повідомлення в «острові», не плашкою оверлею
    sys::log("notice: %s", m.c_str());
}

void App::updateLibrary(float dt) {
    if (rescanIn >= 0) rescanIn = std::max(0.f, rescanIn - dt);
    if (!scanningGames && rescanIn == 0) {
        rescanIn = -1;
        scanningGames = true;
        reloadGames();
    }
    // Не міняємо індекси та текстури під відкритим діалогом або відкладеною дією.
    if (!scanningGames || !sys::gamesReady() || pending || zone == ZModal || modalA >= .01f || drag != DNone) return;
    bool valid = false;
    auto games = sys::takeGames(valid);
    scanningGames = false;
    if (rescanIn >= 0) return;
    if (!valid) { rescanIn = 5.f; return; }
    applyGames(std::move(games));
}

// Новий список ігор: незмінені (без назви — «запис не змінився») беруть із плиток дані й текстуру, решта — нові плитки
void App::applyGames(std::vector<sys::Game> games) {
    const u64 selected = li < int(libOrd.size()) ? tiles[view[lv(li)]].g.id : 0;
    markNew(games);                                       // доки в tiles ще попередній список
    std::vector<Tile> next;
    next.reserve(games.size());
    for (auto& g: games) {
        if (g.name.empty()) {
            // Запис NS не змінився. Лишаємо JPEG та вже створену текстуру.
            for (auto& t:tiles) if (t.g.id==g.id) {
                t.g.onCard=g.onCard;
                t.g.lastPlayed=g.lastPlayed; t.g.playMinutes=g.playMinutes; t.g.launches=g.launches;
                next.push_back(std::move(t)); t.icon={};
                break;
            }
        } else {
            Tile t; t.tint=rgb(PLACEHOLDER[g.id % 6]); t.g=std::move(g);
            next.push_back(std::move(t));
        }
    }
    for (auto& t:tiles) freeImage(t.icon);                   // перенесені вже без текстури
    view.clear();
    tiles=std::move(next);
    loading = false;
    if (failedId) {
        notify(i18n::fmt("«%s» завершилась з помилкою", (failedGame.empty() ? nameOf(failedId) : failedGame).c_str()));
        failedId = 0;
    }
    invalidateSizes();
    countNro();
    rebuildView();
    li = std::clamp(li, 0, std::max(0, int(libOrd.size()) - 1));
    for (int k = 0; k < int(libOrd.size()); ++k) if (tiles[view[lv(k)]].g.id == selected) li = k;
    syncSelection();
    hits.clear(); hintHits.clear();
    if (zone == ZSet) buildSettings();
}

void App::updateStatus() {
    sys::stage("status: settings");
    settingsTick();
    if (overclock::changed()) {                               // перемкнули в оверлеї — це тепер і наш вибір
        const auto oc = overclock::state();
        if ((oc == overclock::On || oc == overclock::Off) && cfg.overclock != (oc == overclock::On)) { cfg.overclock = !cfg.overclock; markDirty(); }
        if (zone == ZSet && si < int(sets.size()) && sets[si].icon == icons::Settings) buildSettings();
    }
    sys::stage("status: game card");
    sys::CardChange card;
    if (sys::pollLibrary(card)) rescanIn = .45f;
    if (card == sys::CardChange::Inserted) notify(T("Картридж вставлено"));
    if (card == sys::CardChange::Removed) notify(T("Картридж вийнято"));
    if (card == sys::CardChange::Error) notify(T("Не вдалося прочитати картридж"));
    sys::stage("status: clock");
    u64 ts = 0;
    if (R_SUCCEEDED(timeGetCurrentTime(TimeType_UserSystemClock, &ts))) {
        TimeCalendarTime cal; TimeCalendarAdditionalInfo info;
        if (R_SUCCEEDED(timeToCalendarTimeWithMyRule(ts, &cal, &info))) {
            dateStr = dates::line(i18n::tr, info.wday, cal.month, cal.day);
            char b[8]; snprintf(b, sizeof b, "%02d:%02d", cal.hour, cal.minute);
            clockStr = b; tzOffset = info.offset;
        }
        nowPosix = ts;
    }
    sys::stage("status: power");
    sys::Power p = sys::powerNow();
    if (statusInit && p.docked != pw.docked) notify(p.docked ? T("Консоль у доку") : T("Консоль знято з дока"));
    if (statusInit && p.charger != pw.charger) {
        char b[64];
        if (p.charger) snprintf(b, sizeof b, T("Зарядку під'єднано · %d%%"), p.percent); else snprintf(b, sizeof b, T("Зарядку від'єднано"));
        notify(b);
    }
    if (!p.charger && p.percent <= 15 && !lowWarned) {
        char b[128]; snprintf(b, sizeof b, T("Низький заряд: %d%%. Під'єднай зарядку"), p.percent);
        notify(b); lowWarned = true;
    }
    if (p.charger || p.percent > 20) lowWarned = false;
    gfx::setDocked(p.docked);
    pw = p;
    const auto previousNet = nt;
    sys::stage("status: network");
    nt = sys::netNow();
    if (zone == ZSet && si == SetNetwork && (previousNet.connected != nt.connected || previousNet.wifiEnabled != nt.wifiEnabled))
        buildSettings();
    sys::stage("status: controllers");
    sys::Pads pd = sys::pads();
    if (statusInit && pd.any() != pads.any()) notify(pd.any() ? T("Контролер під'єднано") : T("Контролер від'єднано"));
    pads = pd;
    statusInit = true;                               // «Знімок збережено» показує onyxoverlay (сповіщення системи)
}

// ---------- дії ----------
// Слот спільний для всіх .nro. Після системного аплета інтерфейс стартує заново.

void App::finishNro() {
    runningNro.clear();
    sys::setAppRequest("");
    sys::restoreKefir();
    // The confirmation may still be fading out with the temporary tile's image.
    modalA = 0;
    modal.icon = {};
    modal.cover2 = {};
    hits.clear();
    hintHits.clear();
}

// Назва .nro: зі списку, а поки він не завантажений — ім'я файла
std::string App::nroTitle(const std::string& path) const {
    for (const auto& n : nros) if (n.path == path) return n.name;
    return path.empty() ? std::string("Homebrew") : path.substr(path.find_last_of('/') + 1);
}

App::Playing App::playing() {
    if (!sys::game::active()) return {};
    if (sys::game::id() == sys::kAppSlotId) {
        Playing p{ nroTitle(runningNro), nullptr, rgb(C_ROW_HI) };
        for (int i = 0; i < int(nros.size()); i++) if (nros[i].path == runningNro) { wantNroCover(i); p.icon = &nroIcon[i]; p.tint = rgb(PLACEHOLDER[i % 6]); break; }
        return p;
    }
    for (auto& t : tiles) if (t.g.id == sys::game::id()) { wantCover(t); return { t.g.name, &t.icon, t.tint }; }
    return {};
}

void App::askCloseGame() {
    Modal m = gameModal(tileOf(sys::game::id()), T("Закрити гру?"));
    if (sys::game::id() == sys::kAppSlotId) {                // запущено .nro через Onyx Box — його назва й значок
        const Playing p = playing();
        m = Modal{ i18n::fmt("Закрити «%s»?", p.name.c_str()), "", {} };
        if (p.icon) m.icon = *p.icon;
    } else if (kefirRunning()) {
        m = gameModal(tileOf(sys::game::id()), i18n::fmt("Закрити «%s»?", "Kefir Hub"));
    }
    m.pair = true;
    m.opts = { { T("Ні"), "", false, [this] { closeModal(); } },
               { T("Закрити"), "", false, [this] {
                   closeModal();
                   const u64 gid = sys::game::id();
                   sys::game::close();
                   if (gid == sys::kAppSlotId) finishNro();
                   rebuildView();
               } } };
    openModal(std::move(m));
}

void App::launch(int idx) {
    if (idx != Forward && (idx < 0 || idx >= int(view.size()))) return;
    auto& target = idx == Forward ? forwardTile : tiles[view[idx]];
    if (idx != Forward && target.g.id == sys::kAppSlotId) return;
    const auto& g = target.g;
    if (sys::game::active()) {
        if (sys::game::id() == g.id && (g.id != sys::kAppSlotId || runningNro == appNro)) { resumeGame(); return; }     // та сама гра — просто повертаємось
        Modal m = gameModal(tileOf(sys::game::id()), T("Закрити гру й запустити іншу?"));
        m.cover2 = target.icon; m.pair = true;
        if (sys::game::id() == sys::kAppSlotId) { const Playing p = playing(); m.icon = p.icon ? *p.icon : Image{}; }
        if (g.id == sys::kAppSlotId && !appNro.empty()) {
            m.cover2 = {};
            for (size_t i = 0; i < nros.size(); ++i)
                if (nros[i].path == appNro) { m.cover2 = nroIcon[i]; break; }
        }
        m.opts = { { T("Ні"), "", false, [this] { closeModal(); } },
                   { T("Запустити"), "", false, [this, id = g.id] {
                       closeModal();
                       const bool wasNro = sys::game::id() == sys::kAppSlotId;
                       sys::game::close();
                       if (wasNro) finishNro();
                       if (id == sys::kAppSlotId) { launch(Forward); return; }
                       // Dropping the temporary tile can change every view index.
                       for (int i=0; i<int(view.size()); ++i)
                           if (tiles[view[i]].g.id == id) { launch(i); return; }
                   } } };
        openModal(std::move(m));
        return;
    }
    // гра просить профіль — спершу «Хто грає?» (своє вікно замість системного); з одним профілем — як вирішує системне налаштування
    if (g.startupUser && !users.empty() && launchUser < 0 && (users.size() > 1 || !sys::skipUserSelect())) {
        openPeople([this, idx](int u) { closeModal(); launchUser = u; launch(idx); }, true);
        return;
    }
    // екран запуску малює onyxoverlay (як системний оверлей — логотип гри): ядро подає йому сигнал, щойно гра стартує
    startGame(idx);
}

void App::startGame(int idx) {
    if (idx != Forward && (idx < 0 || idx >= int(view.size()))) return;
    const auto& g = idx == Forward ? forwardTile.g : tiles[view[idx]].g;
    const u64 gid = g.id;
    AccountUid uid{};
    if (g.startupUser) {
        if (launchUser >= 0 && launchUser < int(users.size())) uid = users[launchUser].uid;
        else if (users.size() == 1) uid = users[0].uid;     // один профіль і вибір пропускається
    }
    launchUser = -1;
    bool slotConflict=false;
    if (gid == sys::kAppSlotId && !sys::setAppRequest(appNro,&slotConflict)) {
        snd::play(snd::Error);
        notify(slotConflict ? T("Не вдалося підготувати завантажувач Onyx Box") :
                              T("Не вдалося записати запит на SD-карту"));
        return;
    }   // що відкриє onyxloader у слоті гри
    writeLockBg();
    stopCopies();                                         // гра не відкриє збереження, поки його копіюють
    int r = sys::game::start(gid, g.startupUser, uid);
    resuming = r > 0;
    if (r > 0) {                                          // гру створено: закриваємось, і ядро її стартує
        markSaveDue(gid);                                 // записано на SD: копія буде й після вимкнення посеред гри
        if (gid != sys::kAppSlotId) touchLaunch(gameKey(gid));   // .nro запам'ятовує openNro
        else {
            runningNro = appNro;
            query.clear();
            countNro(appNro);
            touchInAll(appNro);
        }
    }
    // вибір гравця скасовано або помилка — екран запуску прибираємо
    if (gid == sys::kAppSlotId && r <= 0 && r!=-2) sys::setAppRequest("");
    if (r < 0) {
        snd::play(snd::Error);
        if (r==-2) notify(T("Немає відповіді від Onyx Core"));
        else if (r<=-0x1000000) notify(sys::operationError("Не вдалося створити процес гри",R_VALUE(-r)));
        else notify(i18n::fmt("Не вдалося запустити «%s»", g.name.c_str()));
    }
}

void App::confirmDelete(int idx) {
    if (idx < 0 || idx >= int(view.size())) return;
    confirmDeleteTile(tiles[view[idx]]);
}

void App::confirmDeleteTile(const Tile& tile) {
    if (tile.g.onCard || tile.g.id == sys::kAppSlotId || isKefirForwarder(tile.g)) return;
    const sys::Game& g = tile.g;
    Modal m = gameModal(&tile, i18n::fmt("Видалити «%s»?", ellipsize(g.name,24,Semi,330).c_str()));
    m.sub = T("Щоб грати знову, її доведеться встановити заново.");
    m.pair = true;
    m.focus = 0;                                              // безпечна кнопка у фокусі
    m.opts = {
        { T("Скасувати"), "", false, [this] { closeModal(); } },
        { T("Видалити"), "", true, [this, g] {
            closeModal();
            if (sys::game::active() && sys::game::id() == g.id) sys::game::close();
            if (auto error=sys::deleteGame(g.id); !error.empty()) { rescanIn=.5f; snd::play(snd::Error); notify(error); return; }
            invalidateSizes();
            rescanIn = .5f;
            modalA = 0; modal.icon = {};
            view.clear();   // після erase старі індекси вже недійсні
            for (int i = 0; i < int(tiles.size()); i++)
                if (tiles[i].g.id == g.id) { freeImage(tiles[i].icon); tiles.erase(tiles.begin() + i); break; }
            rebuildView();
            li = std::min(li, std::max(0, int(libOrd.size()) - 1));
            if (libOrd.empty()) { libScroll = 0; }
            if (zone == ZSet) buildSettings();
            notify(i18n::fmt("«%s» видалено", g.name.c_str()));
        } } };
    openModal(std::move(m));
}

// «Хто грає?» — профілі в ряд; те саме вікно і для запуску гри, і для зміни профілю на головному екрані.
void App::openPeople(std::function<void(int)> pick, bool withAdd) {
    Modal m{ T("Хто грає?"), "", {} };
    m.people = true;
    for (int i = 0; i < int(users.size()); i++)
        m.opts.push_back({ users[i].name, "", false, [pick, i] { pick(i); }, MIFace, i < int(avatars.size()) ? avatars[i] : Image{} });
    if (withAdd)
        m.opts.push_back({ T("Додати"), "", false, [this] { closeModal(); if (!sys::createUser()) notify(T("Не вдалося створити профіль")); reloadUsers(); }, MIPlus });
    openModal(std::move(m));
    mi = std::clamp(curUser, 0, std::max(0, int(users.size()) - 1));
    peopleLast = -1;
}

void App::openProfiles() {
    openPeople([this](int i) {
        closeModal();
        if (i == curUser) return;
        curUser = i;
        cfg.user = userKey(users[i].uid); markDirty();
        if (scanningGames) rescanIn = .1f;
        for (auto& t : tiles) { std::vector<sys::Game> one{ t.g }; sys::refreshStats(one, users[i].uid); t.g = one[0]; }
        rebuildView();
        notify(i18n::fmt("Профіль: %s", users[i].name.c_str()));
    }, true);
}

void App::search() {
    std::string q = query;
    if (!sys::keyboard(q, T("Назва гри"))) return;
    query = q;
    rebuildView();
    zone = ZLib;
    if (!query.empty()) setLibTab(TabAll);                   // результати — серед усіх ігор; B скидає пошук
    if (!query.empty() && view.empty()) notify(i18n::fmt("Нічого не знайдено за «%s»", query.c_str()));
}

void App::pauseNet() {
    if (netPaused++ > 0) return;
    bridge::stop();
    update::pause();
    sys::log("network: closed");
}

void App::resumeNet() {
    if (netPaused == 0 || --netPaused > 0) return;
    startBridge();
    update::resume();
    sys::log("network: open");
}

void App::startBridge() {
    if (!wantBridge() || netPaused || bridge::active() || bridge::start()) return;
    cfg.bridgeEnabled = false;
    markDirty();
    notify(T("Не вдалося запустити Onyx Bridge"));
}

// Меню темніє до чорного. Його останній кадр система тримає на екрані, доки програма не намалює свій перший, тож він має бути чорний
void App::fadeToBlack(float seconds) {
    if (!gfx::ready()) return;
    const u64 t0 = armGetSystemTick();
    for (float a = 0; a < 1.f;) {
        a = std::min(1.f, float(armTicksToNs(armGetSystemTick() - t0)) / 1e9f / seconds);
        beginFrame();
        if (a < 1.f) draw(0.f);
        fillRect(0, 0, 1280, 720, rgb(0x000000, Uint8(255 * a)));
        endFrame();
    }
}

// hbmenu та інші .nro відкриває ядро, коли меню завмре; поки екран темніє, дограє звук відкриття
void App::closeToLoader() {
    fadeToBlack(.35f);
    sys::openLoader();
}

// Перед перезавантаженням чи вимкненням екран плавно темніє, по центру — значок і підпис (як у стандартного меню).
void App::powerScreen(bool off) {
    soundsReady();
    if (!gfx::ready()) { snd::suspend(); return; }
    snd::fadeForPower();
    const u64 t0 = armGetSystemTick();
    for (;;) {
        const float t = float(armTicksToNs(armGetSystemTick() - t0)) / 1e9f;
        if (t > .2f) snd::suspend();
        if (t > 1.2f) break;
        const float a = std::clamp(t / .35f, 0.f, 1.f), ia = std::clamp((t - .2f) / .3f, 0.f, 1.f);
        beginFrame();
        draw(0.f);                                            // меню під затемненням
        fillRect(0, 0, 1280, 720, rgb(0x000000, Uint8(255 * a)));
        const float cx = 640, cy = 330, r = 30;
        const Color c = withA(INK, ia);
        if (off) {                                            // значок живлення
            nvgBeginPath(vg); nvgArc(vg, cx, cy, r, -float(M_PI) / 2 + .7f, -float(M_PI) / 2 - .7f + 2 * float(M_PI), NVG_CW);
            nvgStrokeWidth(vg, 4); nvgLineCap(vg, NVG_ROUND); nvgStrokeColor(vg, nvgRGBA(c.r, c.g, c.b, c.a)); nvgStroke(vg);
            line(cx, cy - r - 6, cx, cy - 4, 4, c);
        } else {                                              // кругова стрілка, що крутиться
            const float rot = t * 5.f, a0 = rot, a1 = rot + 1.6f * float(M_PI);
            nvgBeginPath(vg); nvgArc(vg, cx, cy, r, a0, a1, NVG_CW);
            nvgStrokeWidth(vg, 4); nvgLineCap(vg, NVG_ROUND); nvgStrokeColor(vg, nvgRGBA(c.r, c.g, c.b, c.a)); nvgStroke(vg);
            const float ex = cx + std::cos(a1) * r, ey = cy + std::sin(a1) * r, tx = -std::sin(a1), ty = std::cos(a1);   // дотична
            const float hx = ex + tx * 9, hy = ey + ty * 9, nx = std::cos(a1) * 7, ny = std::sin(a1) * 7;
            const float tri[] = { hx, hy, ex - tx * 3 + nx, ey - ty * 3 + ny, ex - tx * 3 - nx, ey - ty * 3 - ny };
            polygon(tri, 3, c);
        }
        textMid(off ? T("Вимкнення…") : T("Перезавантаження…"), 22, Medium, cx, cy + r + 46, withA(INK2, ia), Center);
        endFrame();
    }
}

// Система сама закриває програми, звук і живлення (як у стандартного меню). Поки вона це робить, тримаємо чорний кадр
// і відповідаємо на прохання закритися; якщо послідовність застрягла — пряме bpc.
void App::powerDown(bool off) {
    if (contentWorker.joinable()) { notify(T("Не вимикай консоль і не виймай SD-карту.")); return; }
    stopCopies();
    cfg.save();
    powerScreen(off);
    if (!sys::powerSequence(off)) return;
    const u64 t0 = armGetSystemTick();
    while (armTicksToNs(armGetSystemTick() - t0) < 15'000'000'000ULL) {
        if (gfx::ready()) { beginFrame(); fillRect(0, 0, 1280, 720, rgb(0x000000)); endFrame(); }
        svcSleepThread(50'000'000);
    }
    sys::log("power: sequence stalled, bpc");
    if (off) sys::shutdown(); else sys::reboot();
}

// Onyx Box запускає .nro як застосунок. Режим аплета працює окремо.
void App::openNro(const std::string& path, bool applet) {
    if (sys::arm32(path)) {
        if (applet || !sys::forwarderReady()) { notify(T("Для 32-бітних NRO потрібен Onyx Box")); return; }
        FILE* f=fopen("romfs:/onyx32.bin","rb");
        if (!f) { notify(T("У збірці немає hbl32")); return; }
        fclose(f);
    }
    if (!applet) {
        if (!sys::forwarderReady()) {
            notify(T("Onyx Box недоступний. Виберіть «Як аплет»."));
            return;
        }
        appNro = path;
        forwardTile.g.id = sys::kAppSlotId;
        forwardTile.g.name = path.substr(path.find_last_of('/') + 1);
        for (const auto& n : nros) if (path == n.path) { forwardTile.g.name = n.name; break; }
        launch(Forward);
        return;
    }
    if (!sys::launchNro(path.c_str())) { snd::play(snd::Error); return; }
    touchInAll(path);
    closeToLoader();
}

void App::libraryOptions() {
    const bool hb = homebrewSelected();
    const Tile* t = hb ? nullptr : &tiles[view[lv(li)]];
    const std::string path = hb ? nros[hi].path : "";
    const u64 id = hb ? 0 : t->g.id;
    Modal m = hb ? gameModal(nullptr,nros[hi].name) : Modal{};
    if (zone == ZLib) { m.fromX = focusRect.x; m.fromY = focusRect.y; m.fromW = focusRect.w; }   // картка виростає з плитки
    if (hb) m.icon = nroIcon[hi];
    // Після зміни сортування не застосовувати дію до сусідньої плитки.
    auto select = [this, hb, id, path] {
        closeModal();
        if (hb) {
            for (int k = 0; k < int(nros.size()); ++k)
                if (nros[k].path == path) { hi = k; return true; }
        } else {
            for (int k = 0; k < int(libOrd.size()); ++k)
                if (tiles[view[lv(k)]].g.id == id) { li = k; return true; }
        }
        return false;
    };
    const auto key = cardKey({hb, hb ? hi : li});
    if (hb) {
        const bool added = inAll(path);
        m.opts.push_back({ added ? T("Прибрати з Усіх ігор") : T("Додати в Усі ігри"), "", false, [this, path, added] {
            closeModal(); setInAll(path, !added);
            notify(added ? T("Прибрано з Усіх ігор") : T("Додано в Усі ігри"));
        } });
    }
    if (id != sys::kAppSlotId) m.opts.push_back({ pinned({hb, hb ? hi : li}) ? T("Відкріпити") : T("Закріпити"), "", false, [this,key] { closeModal(); togglePin(key); } });
    m.opts.push_back({ T("Додати до колекції"), "", false, [this,key] { chooseCollection(key); } });
    if (collOf(libTab) >= 0) m.opts.push_back({ T("Прибрати з колекції"), "", false, [this,key] {
        closeModal(); toggleMember(collOf(libTab),key);
    } });
    if (libraryActive()) m.opts.push_back({ T("Закрити"), "", false,
        [this, select] { if (select() && libraryActive()) askCloseGame(); } });
    if (hb && !libraryActive()) {
        if (!sys::arm32(path)) m.opts.push_back({ T("Як аплет"), "", false, [this, path, select] { if (select()) openNro(path, true); } });
        if (sys::canDeleteNro(nros[hi]))
            m.opts.push_back({ T("Видалити програму"), "", true, [this, select] { if (select()) confirmDeleteNro(); } });
    } else if (!hb && !t->g.onCard && !isKefirForwarder(t->g) && id != sys::kAppSlotId) {
        m.opts.push_back({ T("Видалити гру"), "", true, [this, select] { if (select()) confirmDelete(lv(li)); } });
    }
    if (hb) {
        m.sub = spaceLabel(nros[hi].size);
        openModal(std::move(m));
    }
    else showGameOptions(*t,std::move(m));
}

void Modal::addLines(const std::string& path) {
    std::string line;
    for (size_t i = 0; i < path.size();) {
        size_t end = i + 1;
        while (end < path.size() && (path[end] & 0xc0) == 0x80) ++end;
        const auto glyph = path.substr(i, end - i);
        if (textWidth(line + glyph, 16, Medium) > 570) { fileLines.push_back(line); line.clear(); }
        if (glyph=="\n") { fileLines.push_back(line); line.clear(); }
        else line += glyph;
        i = end;
    }
    fileLines.push_back(line);
}

void App::confirmDeleteNro() {
    if (!homebrewSelected() || hi < 0 || hi >= int(nros.size()) || libraryActive()) return;
    const auto& n = nros[hi];
    if (!sys::canDeleteNro(n)) return;
    Modal m{ i18n::fmt("Видалити «%s»?", ellipsize(n.name, 24, Semi, 370).c_str()),
             T("Інші файли залишаться на SD-карті."), {} };
    m.pair = true;
    m.focus = 0;
    // Повний шлях без скорочень. Переноси лише між символами UTF-8.
    m.addLines(n.path);
    m.opts = {
        { T("Скасувати"), "", false, [this] { closeModal(); } },
        { T("Видалити"), "", true, [this, path = n.path, name = n.name] {
            closeModal();
            if (!homebrewSelected() || hi < 0 || hi >= int(nros.size()) || nros[hi].path != path ||
                libraryActive() || !sys::deleteNro(nros[hi])) {
                snd::play(snd::Error);
                notify(i18n::fmt("Не вдалося видалити «%s»", name.c_str()));
                return;
            }
            freeImage(nroIcon[hi]);
            nros.erase(nros.begin() + hi);
            nroIcon.erase(nroIcon.begin() + hi);
            nroTried.erase(nroTried.begin() + hi);
            nroSeen.erase(nroSeen.begin() + hi);
            nroName.erase(nroName.begin() + hi);
            hi = std::min(hi, std::max(0, int(nros.size()) - 1));
            refreshCollections();
            if (nros.empty()) { libScroll = 0; }
            notify(i18n::fmt("«%s» видалено", name.c_str()));
        } }
    };
    openModal(std::move(m));
}

void App::openKefir() {
    if (kefirIdx >= 0) {                                  // форвардер Kefir Hub встановлено — запускаємо як гру (повна пам'ять)
        appNro.clear(); launch(kefirIdx);
        return;
    }
    // onyxloader запускає sdmc:/hbmenu.nro напряму, без R і форвардера
    if (!sys::launchNro("sdmc:/hbmenu.nro")) { snd::play(snd::Error); notify(T("Не вдалося записати запит на SD-карту")); return; }
    closeToLoader();
}

// Альбом (чи hbmenu через нього, з утриманою кнопкою) — відкриває саме меню
void App::albumHere() {
    // Альбом не виходить на екран, поки меню тримає відеокарту: на його час відпускаємо її цілком і віддаємо пам'ять
    gfx::release();
    sys::showAlbum();
    gfx::acquire();
    graphicsReset();
    snd::play(snd::EntAlbum);
}

void App::loadAvatars() {
    for (auto& a : avatars) freeImage(a);
    avatars.clear();
    for (auto& u : users) avatars.push_back(u.avatarJpg.empty() ? Image{} : imageFromMemory(u.avatarJpg.data(), u.avatarJpg.size()));
}

void App::graphicsReset() {
    for (auto& t : tiles) { t.icon = {}; t.tried = false; }   // обкладинки довантажаться, щойно їх знову побачать
    for (auto& im : nroIcon) im = {};
    kefirIcon = {}; kefirIconTried = false;
    std::fill(nroTried.begin(), nroTried.end(), u8(0));
    coverBorn.clear();
    for (auto& th : bgThumbs) th = {};
    for (auto& th : albumThumbs) th = {};
    albumFull = {}; bgOld = {}; lookThumb = {}; lookThumbFor.clear();
    modal.icon = {}; modal.cover2 = {}; modal.avatar = {};
    loadAvatars();
    bg::graphicsReset();
    bgForce = true; bgNext.clear();                           // bgSync заново поставить фон вкладки
    bgCoverFor = 0; bgCoverAsked = false;
}

void App::dockAction(DockAct act) {
    // Kefir Hub / hbmenu — на місці кнопки eShop у стоковому меню, з її звуками; уже запущений — звук продовження гри
    static const snd::Id open[DOCK_N] = { snd::StartAlbum, snd::Decide, snd::StartCtrl, snd::StartSet, snd::StartShop };
    snd::play(act == ActKefir && kefirRunning() ? snd::Resume : open[act]);
    switch (act) {
    case ActAlbum:
        // з override_key «!R» Альбом без утриманої кнопки відкриває hbmenu, а не знімки
        if (!hbl.needHeld && hbl.key && !keyHeld(hbl.key)) {
            Modal m{ i18n::fmt("Утримуй %s", sys::keyName(hbl.key).c_str()), i18n::fmt("і відкрий Альбом ще раз: без %s він відкриває hbmenu.", sys::keyName(hbl.key).c_str()), {
                { "hbmenu", "", false, [this] { closeModal(); albumHere(); }, MINone, Image{}, "X" },
                { T("Зрозуміло"), "", false, [this] { closeModal(); } } } };
            m.badge = MIAlbum; m.pair = true;
            openModal(std::move(m));
            break;
        }
        albumHere(); break;
    case ActSearch: search(); break;
    case ActControllers: sys::showControllers(); snd::play(snd::EntCtrl); break;
    case ActSettings: openSettings(); break;
    case ActKefir: openKefir(); break;
    case DOCK_N: break;
    }
}

// Пункт верхнього рядка: профіль — вибір профілю, «Грає» — назад у гру, пошук, налаштування
// ↓ із сітки — на кнопку доку, найближчу до вибраної плитки
void App::toDock() {
    const float fx = focusRect.x + focusRect.w / 2;
    int best = TopSearch; float bd = 1e9f;
    for (int t = TopAlbum; t <= TopPower; t++)
        if (topShown(t) && dockX[t] > 0 && std::fabs(dockX[t] - fx) < bd) { bd = std::fabs(dockX[t] - fx); best = t; }
    zone = ZTop; topSel = best; topFocusSound(best);
}

void App::openPower() {
    if (sys::showOverlayPower()) return;                     // та сама картка, що й на утримання кнопки живлення; звучить вона сама
    Modal m{ "", "", {                                       // стоковий оверлей — вікно живлення малює меню
        { T("Сон"), "", false, [this] { closeModal(); goSleep(); }, MISleep },
        { T("Перезавантажити"), "", false, [this] { closeModal(); powerDown(false); }, MIRestart },
        { T("Вимкнути"), "", false, [this] { closeModal(); powerDown(true); }, MIPower } } };
    openModal(std::move(m));
}

void App::topAction(int item) {
    switch (item) {
    case TopAvatar: pressFx("top"); later([this] { openProfiles(); }); break;
    case TopTabs: zone = ZLib; break;
    case TopPlaying:
        if (pending || !sys::game::active()) return;
        pressFx("playing", false); snd::play(snd::Resume); later([this] { resumeGame(); }, .16f); break;
    case TopUpdate: pressFx("topupdate"); later([this] { openUpdate(); }); break;
    case TopAlbum: pressFx("topalbum", false); later([this] { dockAction(ActAlbum); }, .16f); break;
    case TopKefir: pressFx("topkefir", false); later([this] { dockAction(ActKefir); }, .16f); break;
    case TopSearch: pressFx("topsearch", false); later([this] { dockAction(ActSearch); }, .16f); break;
    case TopSettings: pressFx("topset", false); later([this] { dockAction(ActSettings); }, .16f); break;
    case TopPower: pressFx("toppower", false); later([this] { openPower(); }, .16f); break;
    }
}

// ---------- ввід ----------
void App::press(u64 k) {
    if (dragMoved && (drag == DSettings || drag == DSettingsList)) return;
    flingT = 0;                                               // кнопка перебиває інерцію свайпа
    const int page = (k & HidNpadButton_ZR) ? 5 : (k & HidNpadButton_ZL) ? -5 : 0;   // ZL / ZR у списках налаштувань і вікон — на п'ять рядків
    if (zone == ZModal) {
        if (modal.lookSheet) { lookSheetPress(k); return; }
        if (modal.partConfirm && (k & HidNpadButton_B)) { cancelPart(); return; }
        if (modal.backToOptions && (k & HidNpadButton_B)) { snd::play(snd::Back); libraryOptions(); return; }
        if (k & HidNpadButton_B) { snd::play(snd::Back); launchUser = -1; closeModal(); return; }
        if (!modal.news.empty() && (k & (HidNpadButton_AnyUp | HidNpadButton_AnyDown))) {   // ↑ ↓ гортають новинки, кнопки — ← →
            const float to = std::clamp(newsTo + ((k & HidNpadButton_AnyDown) ? 100.f : -100.f), 0.f, choiceSwipe.limit);
            if (to == newsTo) snd::play(snd::Limit);
            newsTo = to;
            return;
        }
        const int n = int(modal.opts.size());
        const bool row = modal.pair || modal.people;
        const u64 prev = row ? HidNpadButton_AnyLeft : HidNpadButton_AnyUp, next = row ? HidNpadButton_AnyRight : HidNpadButton_AnyDown;
        if (k & prev) { if (mi == 0) snd::play(snd::Limit); mi = std::max(0, mi - 1); }
        if (k & next) { if (mi == n - 1) snd::play(snd::Limit); mi = std::min(n - 1, mi + 1); }
        if (page && !row && n) { const int to = std::clamp(mi + page, 0, n - 1); if (to == mi) snd::play(snd::Limit); mi = to; }
        for (int i = 0; i < n; i++)                          // кнопка з власною літерою (X — hbmenu у підказці Альбому)
            if (modal.opts[i].glyph == "X" && (k & HidNpadButton_X)) { mi = i; k |= HidNpadButton_A; }
        if ((k & HidNpadButton_A) && n) { auto fn = modal.opts[mi].fn; pressFx("opt" + std::to_string(mi)); if (fn) later(fn, .1f); }
        return;
    }
    if (zone == ZBg) { bgPickerPress(k); return; }
    if (zone == ZTest) { if (k & HidNpadButton_B) closeTest(); return; }   // лише Onyx Bridge: справжні кнопки читає testInput
    if (zone == ZMove) {
        if (k & (HidNpadButton_A | HidNpadButton_B)) { snd::play((k & HidNpadButton_A) ? snd::Decide : snd::Back); endTabMove(k & HidNpadButton_A); zone = ZLib; }
        else if (k & (HidNpadButton_L | HidNpadButton_AnyLeft)) moveTab(-1);
        else if (k & (HidNpadButton_R | HidNpadButton_AnyRight)) moveTab(1);
        return;
    }
    if (zone == ZSet) {
        const int ns = int(sets.size()), ni = int(sets[si].items.size());
        navFollow = true;
        auto pickSection = [&](int n) { if (n == si) return; updatePage = false; copyGame = 0; si = n; sj = 0; setScroll = 0; buildSettings(); };
        if (!setInItems) {
            if (k & HidNpadButton_AnyUp) { if (si == 0) snd::play(snd::Limit); pickSection(std::max(0, si - 1)); }
            if (k & HidNpadButton_AnyDown) { if (si == ns - 1) snd::play(snd::Limit); pickSection(std::min(ns - 1, si + 1)); }
            if (page) { const int to = std::clamp(si + page, 0, ns - 1); if (to == si) snd::play(snd::Limit); pickSection(to); return; }
            if ((k & (HidNpadButton_AnyRight | HidNpadButton_A)) && ni) { setInItems = true; sj = firstItem(); }
            if (k & HidNpadButton_B) { snd::play(snd::Back); zone = ZTop; topSel = TopSettings; }   // назад — на шестерню, звідки прийшли
            return;
        }
        if (sliding()) {                                      // повзунок у роботі: ← → змінюють, A чи B — готово
            if (const int d = (k & HidNpadButton_AnyRight) ? 1 : (k & HidNpadButton_AnyLeft) ? -1 : 0) settingsChange(d);
            else if (k & (HidNpadButton_A | HidNpadButton_B)) { snd::play((k & HidNpadButton_A) ? snd::Decide : snd::Back); setSlide = -1; }
            return;
        }
        if (k & HidNpadButton_AnyUp) sj = std::max(firstItem(), sj - 1);
        if (k & HidNpadButton_AnyDown) sj = std::min(ni - 1, sj + 1);
        if (page) { const int to = std::clamp(sj + page, firstItem(), std::max(firstItem(), ni - 1)); if (to == sj) snd::play(snd::Limit); sj = to; return; }
        const auto it = sets[si].items[sj].kind;
        if (k & HidNpadButton_AnyLeft) { setInItems = false; return; }   // ← → лише між розділами й пунктами; значення міняють через A
        if ((k & HidNpadButton_A) && it != SInfo && it != SNews && it != SStatus) {
            bool act = it == SAction;
            pressFx("set" + std::to_string(sj), act);
            if (act) later([this] { settingsChange(0); }); else settingsChange(0);
        }
        if (k & HidNpadButton_B) { snd::play(snd::Back); if (updatePage) closeUpdatePage(); else if (copyGame) closeGameCopies(); else setInItems = false; }
        return;
    }
    if (k & HidNpadButton_Minus) {
        if (zone == ZLib) manageCollections();
        else openQS();
        return;
    }
    if (zone == ZLib) {
        if (draggingLibrary() && dragMoved) return;
        if (k & (HidNpadButton_R | HidNpadButton_L)) {        // L / R — сусідня вкладка; порожні колекції пропускаються
            const int t = nextTab((k & HidNpadButton_R) ? 1 : -1);
            if (t >= 0) setLibTab(t); else snd::play(snd::Limit);
            return;
        }
        if (k & HidNpadButton_B) {                           // B: скинути пошук, інакше — на головну вкладку
            if (!query.empty()) { snd::play(snd::Back); query.clear(); rebuildView(); }
            else if (libTab != mainTab) { snd::play(snd::Back); setLibTab(mainTab); }
            return;
        }
        if ((k & HidNpadButton_Y) && libraryCount()) { cycleSort(); return; }
        int& cur = cursorFor(libTab);
        const int cnt = libraryCount();
        const int last = cnt - 1, prev = cur;
        if ((k & HidNpadButton_X) && !(cnt > 0 && libraryActive())) { toDock(); return; }   // X — одразу в док; на запущеному — закрити
        const auto toTop = [&] { zone = ZTop; topSel = TopTabs; snd::play(snd::AccFocus); };   // ↑ із сітки — на вкладки, вони найближчі
        if (cnt <= 0) {
            if (k & HidNpadButton_AnyUp) toTop();
            else if (k & HidNpadButton_AnyDown) toDock();
            else if (collOf(libTab) >= 0 && (k & HidNpadButton_A)) editMembers();
            return;
        }
        if (!LibraryScroll::horizontal) {                     // сітка вниз: ← → по черзі, ↑ ↓ — на ряд
            const int C = LibraryScroll::columns;
            if ((k & HidNpadButton_AnyUp) && cur < C) { toTop(); return; }   // з першого ряду — у верхній рядок
            if (k & HidNpadButton_AnyLeft) cur = std::max(0, cur - 1);
            if (k & HidNpadButton_AnyRight) cur = std::min(last, cur + 1);
            if (k & HidNpadButton_AnyUp) cur = cur - C;
            if ((k & HidNpadButton_AnyDown) && cur / C == last / C) { if (!repeatPress) toDock(); return; }   // з нижнього ряду — у док, лише окремим натисканням
            if (k & HidNpadButton_AnyDown) cur = std::min(last, cur + C);
        } else {                                              // екрани вбік: ↑ ↓ — у стовпці, ← → — на стовпець (через межу екрана теж)
            using L = LibraryScroll;
            const int R = L::rows, row = L::rowOf(cur), col = L::colOf(cur);
            if ((k & HidNpadButton_AnyUp) && row == 0) { toTop(); return; }   // з верхнього рядка — у верхній рядок меню
            if (k & HidNpadButton_AnyUp) cur = L::at(col, row - 1);
            if ((k & HidNpadButton_AnyDown) && (row == R - 1 || L::at(col, row + 1) > last)) { if (!repeatPress) toDock(); return; }   // нижче нікого — у док
            if (k & HidNpadButton_AnyDown) cur = L::at(col, row + 1);
            if ((k & HidNpadButton_AnyLeft) && col > 0) cur = L::at(col - 1, row);
            if (k & HidNpadButton_AnyRight)                   // праворуч у тому ж рядку; на неповному останньому екрані — у нижчий заповнений
                for (int r = row; r >= 0; r--) if (L::at(col + 1, r) <= last) { cur = L::at(col + 1, r); break; }
        }
        if (k & (HidNpadButton_ZL | HidNpadButton_ZR)) {     // ZL / ZR — на екран назад / вперед (у вертикальній — на три ряди)
            using L = LibraryScroll;
            const int jump = !L::horizontal ? L::columns * (L::view == L::List ? int((L::bottom - L::first) / L::step) : 3) : L::rows == 1 ? int((L::right - L::left) / L::step) : L::perPage();
            cur = std::clamp(cur + ((k & HidNpadButton_ZR) ? jump : -jump), 0, last);
        }
        syncSelection();
        if (cur != prev) libBarTime = 1.15f;
        if ((k & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight | HidNpadButton_AnyUp | HidNpadButton_AnyDown)) && cur == prev) snd::play(snd::Limit);
        if (k & HidNpadButton_Plus) { libraryOptions(); return; }
        if (k & HidNpadButton_StickL) { togglePin(cardKey(cardAt(libTab, cur))); return; }   // L3 — зірочка, як у Kefir Hub
        if (k & HidNpadButton_X) { askCloseGame(); return; }
        if (k & HidNpadButton_A) {
            if (!homebrewSelected()) {
                pressFx("lib" + std::to_string(li)); const int g = lv(li);
                later([this, g] { appNro.clear(); launch(g); }, .16f);
            } else {
                pressFx("hb" + std::to_string(hi)); const std::string p = nros[hi].path;
                later([this, p] { openNro(p); }, .16f);
            }
        }
        return;
    }
    if (zone == ZTop) {                                       // профіль · «Грає» · вкладки; док унизу
        if (!topShown(topSel)) topSel = TopAvatar;            // гру закрили — пігулки вже немає
        if (k & (HidNpadButton_R | HidNpadButton_L)) {
            zone = ZLib;
            if (const int t = nextTab((k & HidNpadButton_R) ? 1 : -1); t >= 0) setLibTab(t);
            return;
        }
        // Вгорі аватар · «Грає» · вкладки (↓ — у сітку), унизу док (↑ — у сітку); ← → — у межах своєї групи, B — у сітку.
        const bool inDock = topSel >= TopAlbum;
        const int dir = (k & HidNpadButton_AnyRight) ? 1 : (k & HidNpadButton_AnyLeft) ? -1 : 0;
        if (dir && topSel == TopTabs && nextTab(dir) >= 0) { setLibTab(nextTab(dir)); snd::play(snd::AccFocus); }   // на вкладках ← → їх перемикають
        else if (dir) topMove(dir);
        else if ((k & HidNpadButton_AnyUp) && !inDock) { if (!repeatPress) toDock(); }       // по колу: згори — у док, з доку — на вкладки;
        else if ((k & HidNpadButton_AnyDown) && inDock) {                                    // лише окремим натисканням, не утриманням
            if (!repeatPress) { topSel = TopTabs; snd::play(snd::AccFocus); }
        }
        else if (k & (HidNpadButton_AnyDown | HidNpadButton_AnyUp | HidNpadButton_B)) zone = ZLib;
        else if ((k & HidNpadButton_X) && (topSel == TopPlaying || (topSel == TopKefir && kefirRunning()))) askCloseGame();
        else if (k & HidNpadButton_X) { if (inDock) zone = ZLib; else toDock(); }            // X ще раз — назад у сітку
        else if (k & HidNpadButton_A) topAction(topSel);
    }
}

void App::input(float dt) {
    if (calBusy() && zone != ZTest) stopCal();                 // вийшли через HOME
    if (waitRelease) {
        padUpdate(&pad);
        if (padGetButtons(&pad) & 0xFFFF) return;             // 16–23 — відхилення стіків, їх не чекаємо
        waitRelease = false;
    }
    padUpdate(&pad);
    u64 down = padGetButtonsDown(&pad), held = padGetButtons(&pad);
    if (held) lastInputAt = time;                            // підказки знову видно, поки щось натиснуто

    // Як у стоковому qlaunch: замінюємо сирі діагональні псевдокнопки стіка з HOS на 4-позиційний фільтр
    // із вузьким вертикальним конусом і блокуванням осі під час гортання вліво/вправо, щоб не зривало в док чи профіль.
    constexpr u64 STICK_PSEUDO =
        HidNpadButton_StickLLeft | HidNpadButton_StickLRight | HidNpadButton_StickLUp | HidNpadButton_StickLDown |
        HidNpadButton_StickRLeft | HidNpadButton_StickRRight | HidNpadButton_StickRUp | HidNpadButton_StickRDown;
    u64 stickHeld = 0;
    for (int s = 0; s < 2; s++) {
        const HidAnalogStickState st = padGetStickPos(&pad, s);
        const float fx = st.x / float(JOYSTICK_MAX), fy = st.y / float(JOYSTICK_MAX);
        const float ax = std::fabs(fx), ay = std::fabs(fy);
        const u64 bL = s == 0 ? HidNpadButton_StickLLeft  : HidNpadButton_StickRLeft;
        const u64 bR = s == 0 ? HidNpadButton_StickLRight : HidNpadButton_StickRRight;
        const u64 bU = s == 0 ? HidNpadButton_StickLUp    : HidNpadButton_StickRUp;
        const u64 bD = s == 0 ? HidNpadButton_StickLDown  : HidNpadButton_StickRDown;
        u64 cur = stickLatch[s];
        if (cur == bL || cur == bR) {
            const bool keepX = (cur == bL ? fx <= -.36f : fx >= .36f);
            if (ay >= .72f && ay > ax * 2.2f) cur = fy > 0 ? bU : bD;     // явний перевід стіка строго по вертикалі
            else if (!keepX) cur = (fx <= -.56f && ax > ay * 1.45f) ? bL : (fx >= .56f && ax > ay * 1.45f) ? bR : 0;
        } else if (cur == bU || cur == bD) {
            const bool keepY = (cur == bU ? fy >= .38f : fy <= -.38f);
            if (ax >= .68f && ax > ay * 2.0f) cur = fx > 0 ? bR : bL;     // явний перевід стіка строго по горизонталі
            else if (!keepY) cur = (fy >= .60f && ay > ax * 1.75f) ? bU : (fy <= -.60f && ay > ax * 1.75f) ? bD : 0;
        } else if (fx * fx + fy * fy >= .58f * .58f) {
            if (ax >= .54f && ax > ay * 1.45f) cur = fx > 0 ? bR : bL;
            else if (ay >= .60f && ay > ax * 1.75f) cur = fy > 0 ? bU : bD;
        }
        stickLatch[s] = cur;
        stickHeld |= cur;
    }
    const u64 stickDown = stickHeld & ~stickPrev;
    stickPrev = stickHeld;
    held = (held & ~STICK_PSEUDO) | stickHeld;
    down = (down & ~STICK_PSEUDO) | stickDown;
    if (zone == ZTest) { testInput(dt, held); return; }      // після фільтра: стік, нахилений на виході, — не нове натискання в налаштуваннях
    // повтор напрямків при утриманні
    const u64 dirs = HidNpadButton_AnyLeft | HidNpadButton_AnyRight | HidNpadButton_AnyUp | HidNpadButton_AnyDown;
    // хтось набирає комбінацію оверлею (Ultrahand/Tesla): кнопки комбінації меню не обробляє
    if (ovlCombo) {
        u64 mods = ovlCombo & ~dirs;
        if (mods && (held & mods) == mods) down &= ~ovlCombo;
    }
    u64 dirDown = down & dirs;
    repeatPress = false;
    if (dirDown) { heldDir = dirDown; repeatT = .38f; }
    else if (held & heldDir) { repeatT -= dt; if (repeatT <= 0) { down |= heldDir & held; repeatT = .09f; repeatPress = true; } }
    else heldDir = 0;
    if (zone == ZLock) {
        if (down) lockPress(down & ~dirs ? (down & ~dirs) : down);
        HidTouchScreenState lt{}; hidGetTouchScreenStates(&lt, 1);
        if (lt.count > 0 && !touching) { touching = true; lockPress(1ULL << 63); }
        else if (lt.count == 0) touching = false;
        return;
    }
    if (contentWorker.joinable()) return;
    if (down && !pending) press(down);


    // сенсорний екран
    HidTouchScreenState ts{};
    hidGetTouchScreenStates(&ts, 1);
    if (ts.count > 0) {
        tx = float(ts.touches[0].x); ty = float(ts.touches[0].y);
        lastInputAt = time;
        if (!touching) {
            touching = true; tx0 = tx; ty0 = ty; dragMoved = false; velX = 0; lastTx = tx; flingT = 0;
            // ряд ігор і бібліотека тягнуться пальцем
            drag = DNone;
            if (const int sec = zone == ZSet && !pending ? sectionAt(tx, ty) : -1; sec >= 0) {
                drag = DSetNav;                               // торкання відкриває розділ, палець гортає список
                navSwipe.start = navScroll;
            } else if (bgSwipeStart(ty)) {
                drag = DBgStrip;
            } else if (zone == ZSet && settingsSwipe.contains(tx, ty)) {
                drag = DSettings;
                settingsSwipe.start = setScroll;
            } else if (zone == ZModal && choiceSwipe.contains(tx, ty)) {
                drag = DSettingsList;
                choiceSwipe.start = modalScroll;
            } else if (zone == ZLib && ty >= LibraryScroll::top && ty <= LibraryScroll::bottom) {
                const LibraryScroll bar(libraryCount());
                if (bar.hit(tx, ty)) {
                    drag = DLibBar;
                    dragMoved = true;  // торкання доріжки не повинне запускати картку
                    libDragStart = bar.grab(ty, libScroll);
                } else {
                    drag = DLib;
                    libDragStart = libScroll;
                }
            }
        }
        if (std::fabs(tx - tx0) > 12 || std::fabs(ty - ty0) > 12) dragMoved = true;
        if (dragMoved && drag == DSetNav && zone == ZSet) navScroll = navSwipe.offset(ty - ty0);
        if (dragMoved && drag == DBgStrip && zone == ZBg) bgSwipeMove(tx - tx0);
        if (dragMoved && drag == DSettings && zone == ZSet) {
            versionTaps = 0;
            setScroll = settingsSwipe.offset(ty - ty0);
        }
        if (dragMoved && drag == DSettingsList && zone == ZModal)
            modalScroll = choiceSwipe.offset(ty - ty0);
        // згладжена швидкість пальця, пікселі за секунду
        if (dt > 0) velX = velX * .6f + ((tx - lastTx) / dt) * .4f;
        lastTx = tx;
        if (draggingLibrary() && dragMoved && zone == ZLib) {
            const LibraryScroll bar(libraryCount());
            const float moved = LibraryScroll::horizontal ? tx - tx0 : ty - ty0;   // горизонтальна прокрутка — пальцем убік
            libScroll = drag == DLibBar ? bar.fromTouch(ty, libDragStart)
                                        : std::clamp(libDragStart - moved, 0.f, bar.limit);
            libBarTime = 1.15f;
        }
    } else if (touching) {
        touching = false;
        if (draggingLibrary() && dragMoved && zone == ZLib) {
            const LibraryScroll bar(libraryCount());
            int& cur = cursorFor(libTab);
            float stop = libScroll;
            if (LibraryScroll::horizontal && std::fabs(velX) > 300) { stop -= velX * .45f; flingT = .9f; }   // інерція — як у стрічці фонів
            cur = bar.visibleIndex(cur, std::clamp(stop, 0.f, bar.limit));
            syncSelection();
        } else if (drag == DBgStrip && dragMoved) {
            bgSwipeEnd(velX);
        } else if (drag == DSetNav) {
            if (const int sec = sectionAt(tx0, ty0); !dragMoved && zone == ZSet && sec >= 0) openSection(sec);
        } else if (!dragMoved) { snd::play(snd::Touch); handleTap(tx, ty); }
        drag = DNone;
    }
}

void App::handleTap(float x, float y) {
    for (auto& [r, btn] : hintHits)                    // нижні підказки лежать поверх усього
        if (x >= r.x && y >= r.y && x <= r.x + r.w && y <= r.y + r.h) { if (!pending) press(btn); return; }
    for (int i = int(hits.size()) - 1; i >= 0; i--) {
        const Hit& h = hits[i];
        if (x < h.r.x || y < h.r.y || x > h.r.x + h.r.w || y > h.r.y + h.r.h) continue;
        switch (h.kind) {
        case HTopItem:                                 // верхній рядок, як плитки: перше торкання вибирає, друге — відкриває
            if (pending || !topShown(h.idx)) return;
            if (zone != ZTop || topSel != h.idx) { zone = ZTop; topSel = h.idx; topFocusSound(h.idx); return; }
            topAction(h.idx); return;
        case HOpt: if (zone != ZModal || pending || h.idx >= int(modal.opts.size())) return; mi = h.idx; pressFx("opt" + std::to_string(mi)); if (modal.opts[mi].fn) later(modal.opts[mi].fn, .1f); return;
        case HShade: if (!pending) { if (modal.partConfirm) cancelPart(); else if (modal.backToOptions) libraryOptions(); else closeModal(); } return;
        case HBlock: if (zone == ZBg) bgInfo = false; return;   // торкання поверхні (вікно, бібліотека) — нічого не робить
        case HBgCard:
            if (zone != ZBg || pending) return;
            if (h.idx != (bgAlbum ? albumSel : bgSel)) {          // перше торкання вибирає, друге — як A
                if (bgAlbum) { bgFree = false; albumSel = h.idx; albumFullAt = nowSec() + .2f; } else bgFocus(h.idx);
                return;
            }
            bgPickerPress(HidNpadButton_A);
            return;
        case HBgInfo: if (zone == ZBg && !pending) bgPickerPress(HidNpadButton_Y); return;
        case HTopIcon: {
            int k = h.idx;
            pressFx("topicon" + std::to_string(k), k == 1 || k == 2);   // контролери — зі своїми звуками (dockAction), без зайвого клацання
            later([this, k] {
                if (k == 1) openQS();
                else if (k == 2) openSettingsAt(SetNetwork);           // розділ «Інтернет»
                else dockAction(ActControllers);                                    // вікно контролерів зі звуками відкриття, як на Switch
            });
            return;
        }
        case HLib: {
            // з верхнього рядка (профіль, «Грає», док) торкання плитки лише вибирає її: курсор сітки стояв на ній і далі,
            // тож без цього друге «перше» торкання вважалось повторним і запускало гру
            const bool fromTop = zone == ZTop;
            if (fromTop) zone = ZLib;
            if (zone != ZLib) return;
            if (h.idx < 0) { if (collOf(libTab) >= 0 && !libraryCount()) editMembers(); return; }
            if (h.idx >= libraryCount()) return;
            int& cur = cursorFor(libTab);
            if (fromTop || cur != h.idx) { cur = h.idx; syncSelection(); return; }
            press(HidNpadButton_A); return;
        }
        case HLibTab:
            if (zone == ZMove) { if (h.idx != libTab) moveTab(tabPos(h.idx) > tabPos(libTab) ? 1 : -1); return; }
            zone = ZLib; tabsShowAt = time; setLibTab(h.idx); return;   // дотик по згорнутій смужці — та сама вкладка, лише розгорнути
        case HSetSec:
            openSection(h.idx); return;
        case HSetItem: {
            if (sj != h.idx) setSlide = -1;
            setInItems = true; sj = h.idx;
            if (sj < 0 || sj >= int(sets[si].items.size())) { sj=0; return; }
            const SetItem& it = sets[si].items[sj];
            if (it.kind == SInfo || it.kind == SNews) return;
            bool act = it.kind == SAction;
            pressFx("set" + std::to_string(sj), act);
            if (act) later([this] { settingsChange(0); }); else settingsChange(0);   // вибір: торкання відкриває список
            return;
        }
        }
    }
}

void App::onMessage(u32 msg) {
    switch (msg) {
    case 20:   // коротке натискання HOME
        if (asleep) {                                        // HOME будить консоль (як у стоковому меню): далі — як після «прокинулись»
            sys::log("HOME while asleep -> wake");
            homeAt = nowSec();
            onMessage(26);
            break;
        }
        if (contentWorker.joinable()) break;
        if (nowSec() - homeAt < .4f) break;                 // уже оброблено іншим каналом (реальний час: поки йде гра, time стоїть)
        homeAt = nowSec();
        if (zone == ZLock) { lockPress(1ULL << 62); break; }
        if (zone != ZLib || libTab != mainTab) {             // налаштування, вікно, інша вкладка — HOME веде на головну вкладку
            snd::play(snd::Back);
            goMainTab(false);
        } else if (sys::game::active()) resumeGame();   // уже на головній вкладці — назад у призупинену гру
        break;
    case 21:   // утримання HOME — швидкі налаштування
        if (zone != ZLock && sys::showOverlay()) break;      // панель одна — onyxoverlay; без його служби — своя
        if (zone != ZLock && !contentWorker.joinable()) openQS();
        break;
    case 22: goSleep(); break;                               // коротке натискання живлення — сон
    case 23: case 24: break;                                 // утримання живлення — вікно живлення малює onyxoverlay сам
    case 26:   // прокинулись — екран блокування (вимкнено — лишається те, що було на екрані)
        wakeUp("system");
        if (cfg.lockScreen) showLock();
        break;
    case 33: notify(T("SD-карту вийнято")); break;
    default: break;
    }
}

bool App::pickPreset() {
    uint64_t size, at;
    if (!preset::fileInfo(preset::kPath, size, at) || (size == presetSeen[0] && at == presetSeen[1])) return false;
    const auto r = preset::read(cfg);
    if (r != preset::Incomplete) { presetSeen[0] = size; presetSeen[1] = at; }   // недокопійований прочитаємо ще раз
    if (r == preset::None) return false;
    sys::log("settings.onyx: %s", r == preset::Applied ? "applied" : r == preset::Failed ? "could not write backgrounds" : "broken or still being copied");
    if (r == preset::Incomplete) return false;
    markDirty();
    i18n::set(cfg.lang); cjkFonts(cfg.lang);
    notify(r == preset::Applied ? T("Налаштування застосовано з файлу") : T("Не вдалося застосувати файл налаштувань"));
    return r == preset::Applied;
}

void App::exportSettings() {
    if (exportWorker.joinable()) return;
    exportState = 1;
    exportWorker = std::thread([this, copy = cfg] { sys::onCore(1); exportState = preset::write(copy, exportStamp) ? 2 : -1; });
}

void App::finishExport(bool wait) {
    if (!exportWorker.joinable() || (!wait && exportState == 1)) return;
    exportWorker.join();
    const bool ok = exportState.exchange(0) == 2;
    if (ok) { cfg.preset = exportStamp; markDirty(); }
    else snd::play(snd::Error);
    notify(ok ? T("Налаштування збережено у файл") : T("Не вдалося записати на SD-карту"));
}

void App::loadState() {
    if (!cfg.load()) { cfg.save(); markDirty(); }            // перший запуск: створити файл і теку фонів
    pickPreset();
    sys::syncLockScreen(cfg.lockScreen);
    overclock::start(cfg.overclock);
    loadLaunchTimes();
    loadCollections();
    if (cfg.saveCopies) savesDue = saves::due();
    rebuildTabOrder();                                       // файлу колекцій може й не бути
    applyLibraryLayout();
    mainTab = tabFromKey(cfg.mainTab); libTab = mainTab;
    sys::setAppRequest("");                                // меню стартує раз, з консоллю: запит homebrew міг лишитись лише від минулого ввімкнення
    i18n::set(cfg.lang); cjkFonts(cfg.lang);
    users = sys::users();
    AccountUid last = sys::lastUser();
    for (int i = 0; i < int(users.size()); i++) if (accountUidIsValid(&last) && users[i].uid.uid[0] == last.uid[0] && users[i].uid.uid[1] == last.uid[1]) curUser = i;
    if (curUser < 0 && !users.empty()) curUser = 0;
    if (!cfg.user.empty()) { cfg.user.clear(); markDirty(); }

    // Ігри з кешу картки — одразу, з першого кадру; ns лише звіряє у фоні й міняє те, що змінилось
    if (auto cached = sys::cachedGames(); !cached.empty()) applyGames(std::move(cached));
    reloadGames();
}

// Список ігор у фоні; ігри, що вже є на плитках з тим самим записом ns, повертаються без повільних даних (назва, обкладинка)
void App::reloadGames() {
    std::vector<sys::GameStamp> known;
    for (auto& t : tiles) known.push_back({ t.g.id, t.g.recordTime });
    sys::startLoadingGames(curUser >= 0 ? users[curUser].uid : AccountUid{}, std::move(known));
}

void App::openStart(u64 flags) {
    if (cfg.lockScreen && (flags & (homeipc::FlagBoot | homeipc::FlagLock))) {   // екран блокування — після ввімкнення і після сну з гри
        showLock();
        resumeAfterUnlock = (flags & homeipc::FlagLock) && sys::game::active();   // розблокували — назад у гру, з якої засинали
    } else if (flags & homeipc::FlagFromGame) {
        if (!(flags & homeipc::FlagUnderLock)) snd::play(snd::MenuFromGame);
        lastFocusSig.clear();                                // фокус одразу на грі — без звуку руху поверх звуку HOME
    }
    if (zone != ZLock) goMainTab(true);                     // меню відкривається на головній вкладці
    focusRunning();                                         // курсор — на запущену гру
    snapLibrary = true;                                     // меню живе між показами: прокрутка лишилась старою — без анімації центрування
    if (flags & homeipc::FlagAfterHomebrew) snd::play(snd::EntAlbum);   // повернулись із hbmenu чи іншої .nro
    if (flags & homeipc::FlagStartFailed) { snd::play(snd::Error); notify(sys::operationError("Помилка запуску гри", Result(sys::homeArg()))); }
    if ((flags & homeipc::FlagLaunchRequest) && zone != ZLock)   // програма попросила іншу гру: запуск, як із бібліотеки
        later([this, id = sys::homeArg()] { forwardTile.g = sys::gameInfo(id); appNro.clear(); launch(Forward); }, .3f);
    if ((flags & homeipc::FlagOpenSettings) && zone != ZLock) openSettings();
    if (flags & homeipc::FlagAfterNetwork) {
        openSettingsAt(SetNetwork);
        setInItems = true;
        sj = sys::wifiEnabled() ? 1 : 0;
        if (flags & homeipc::FlagNetworkError) notify(T("Не вдалося відкрити вікно підключення"));
    }
}

static u64 shownTick = 0;

// Усе, що чіпає звук і відеокарту, — до parkUntilShown(): після нього екран переходить до гри, і меню тієї миті не робить нічого.
void App::park() {
    const u64 from = armGetSystemTick();
    copyStop = true;                                          // поки згасає звук, копія встигне зупинитись
    snd::fadeForClose();
    if (resuming) fadeToBlack(.13f);                         // стільки ж проявляється чорна заслінка оверлея
    writeLockCard();
    if (bgOpen) closeBgPicker(false);
    if (zone == ZModal) closeModal();
    modal = {}; modalA = 0; pending = nullptr;
    stopAudioScan();
    stopCal();
    bridge::finishSave(true);
    stopCopies();
    invalidateCopies();                                       // поки меню не видно, копії може змінити Kefir Hub
    if (scanWorker.joinable()) scanWorker.join();
    if (dirty) { cfg.save(); dirty = false; }
    pauseNet();
    bg::pause();
    soundsReady();
    snd::shutdown();
    finishFrame();
    { struct mallinfo mi = mallinfo(); sys::log("parked: quiet in %d ms, heap used %u MB of %u", int(armTicksToNs(armGetSystemTick() - from) / 1'000'000ULL), unsigned(mi.uordblks >> 20), unsigned(mi.arena >> 20)); }
    sys::parkUntilShown();

    shownTick = armGetSystemTick();
    running = waitRelease = touching = dragMoved = true;     // палець, що ще на екрані, — не дотик
    resuming = asleep = setInItems = false;
    drag = DNone; flingT = 0; setA = 0; zone = ZLib;
    snd::resume();
    resumeNet();
    if (sys::game::id() != sys::kAppSlotId) { runningNro.clear(); sys::setAppRequest(""); }
    if (sys::homeFlags() & homeipc::FlagGameFailed) {
        failedId = sys::homeArg();
        if (failedId == sys::kAppSlotId) failedGame = "Homebrew";
    }
    countNro();
    finishExport(true);                                       // інакше власний щойно записаний файл здався б новим
    if (pickPreset()) {
        snd::setEnabled(cfg.sounds);
        sys::syncLockScreen(cfg.lockScreen);
        rebuildTabOrder();
        applyLibraryLayout();
        mainTab = tabFromKey(cfg.mainTab);
        refreshBgs();                                         // показаний фон змінить bgSync
    }
    rebuildView();
    reloadGames();                                            // час у грі й порядок — оновляться, коли меню вже на екрані
    sys::startScanNros(nros);                                 // поки меню не було на екрані, .nro могли додати, оновити чи видалити (Sphaira, FTP)
    statusTimer = 0;
    openStart(sys::homeFlags());
}

int App::run() {
    loadResources();                                         // до списку ігор: чи є Kefir Hub у доці
    loadState();
    sys::startupMark("state");
    snd::setEnabled(cfg.sounds);
    snd::expect();
    soundThread = std::thread([this] { sys::onCore(1); soundsOk = snd::start(); sys::log("sounds: %s", soundsOk ? "ok" : "OFF"); });
    if (!gfx::init()) { soundsReady(); sys::cancelLoading(); return 1; }
    sys::startupMark("graphics");

    ovlCombo = sys::overlayCombo();
    hbl = sys::hblKey();
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);   // як uMenu (uLaunch): усі гравці 1–8 і портативний режим, а не лише перший
    padInitializeAny(&pad);
    hidInitializeTouchScreen();
    loadAvatars();
    sys::startupMark("resources");
    bgs = bg::scan();
    bgIndex = tabBg(libTab);
    bg::apply(bgs[bgIndex]);
    sys::startupMark("background");
    sys::startScanNros();                                 // homebrew для бібліотеки — у фоні
    updateStatus();
    update::start();

    const u64 flags = sys::homeFlags();
    openStart(flags);

    u64 prev = armGetSystemTick();
    bool firstFrame = true, shown = false;
    sys::log("onyxshell " NXS_VERSION " started under onyxcore");
    startBridge();
    sys::setAppletHooks([this] { pauseNet(); }, [this] { resumeNet(); });
    // поки відкрите вікно інтерфейсу (клавіатура, вибір гравця…): HOME від ядра закриває його, сон і пробудження — як завжди,
    // решта повідомлень чекає, поки вікно закриється (раніше вони губились, і «прокинулись» серед них теж)
    sys::setAppletPump([this] {
        appletWasOpen = true;                             // кадр, що чекав на системне вікно, — не повільний кадр меню
        bool home = false;
        for (u32 ev; sys::popEvent(ev);) {
            sys::log("event %u (applet open)", ev);
            if (ev == 20 && !asleep) home = true;
            else if (ev == 20 || ev == 22 || ev == 26) { onMessage(ev); home |= !running; }   // закриваємось — системне вікно теж
            else deferredEvents.push_back(ev);
        }
        if (home) { goMainTab(false); homeAt = nowSec(); sys::log("HOME -> close applet"); }
        return home;
    });
    {   // скільки пам'яті система дала процесу HOME-меню і скільки з неї взяла купа
        u64 total = 0, used = 0;
        svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        sys::log("memory: limit %lu MB, used %lu MB", (unsigned long)(total >> 20), (unsigned long)(used >> 20));
    }
    sys::startWatchdog();                                 // діагностика: де застряг головний цикл, якщо застряг
    for (;;) {
        if (sys::quitRequested()) running = false;                  // просили ядро про гру чи Альбом — далі нічого не обробляємо
        if (!running) {
            park();
            prev = armGetSystemTick(); shown = appletWasOpen = true; updateState = -1;
            continue;
        }
        sys::stage("events");
        const auto handle = [this](u32 ev) {
            if (ev == 1005) powerDown(true);
            else if (ev == 1006) powerDown(false);
            else if (ev == 1010 && !contentWorker.joinable()) { if (zone == ZModal) closeModal(); openSettings(); }   // з панелі керування
            else if (ev == 1013) running = false;                    // екран накрито — закриваємось, під заслінкою цього не видно
            else if (resuming) {}                                    // уже йдемо в гру: решта — не до нас
            else onMessage(ev);
        };
        for (const u32 ev : std::exchange(deferredEvents, {})) { sys::log("event %u (after applet)", ev); handle(ev); }
        for (u32 ev; sys::popEvent(ev);) { sys::log("event %u", ev); handle(ev); }
        if (!running || sys::quitRequested()) continue;
        u64 gid = sys::game::id();
        sys::stage("game poll");
        int reason = sys::game::poll();
        if (reason >= 0) {
            const std::string name = gid == sys::kAppSlotId ? nroTitle(runningNro) : nameOf(gid);
            if (gid == sys::kAppSlotId) { finishNro(); countNro(); }
            if (reason != 0) notify(i18n::fmt("«%s» завершилась з помилкою", name.c_str()));   // звичайне закриття — без сповіщення
            for (auto& t : tiles) if (t.g.id == gid) { std::vector<sys::Game> one{ t.g }; sys::refreshStats(one, curUser >= 0 ? users[curUser].uid : AccountUid{}); t.g = one[0]; }
            rebuildView();
        }
        sys::stage("audio scan");
        if (audioReady && (asleep || !((zone == ZSet || (zone == ZModal && beforeModal == ZSet)) && sets[si].icon == icons::Bluetooth))) stopAudioScan();
        sys::stage("bridge allow");
        // На час сну Bridge і так зупинений (pauseNet). З довірою — і за екрана блокування: інакше після перезавантаження з ПК не зайти
        if (bridge::active()) { bridge::trust(cfg.bridgeTrust); bridge::allow(zone != ZLock || cfg.bridgeTrust); }
        if (asleep) {                                                // сон: жодних кадрів, лише повідомлення системи
            // Будить лише ядро — «прокинулись» (26) чи HOME; ввід під час сну не опитуємо
            sys::stage("asleep");
            svcSleepThread(16000000ULL);
            prev = armGetSystemTick();
            continue;
        }
        u64 now = armGetSystemTick();
        const float frameMs = float(armTicksToNs(now - prev)) / 1e6f;
        const bool skipStats = appletWasOpen; appletWasOpen = false;   // цей кадр чекав на системне вікно
        float dt = std::min(0.1f, frameMs / 1000);
        // Екран міняє кадр рівно раз на 1/60 с, а виміряний час трохи «тремтить»: беремо ціле число кадрів — рух рівніший
        if (const float k = std::round(dt * 60); k >= 1 && k <= 3 && std::fabs(dt * 60 - k) < .25f) dt = k / 60;
        prev = now; time += dt;
        pressT += dt;
        pressSp.step(1.f, dt, 6.f, .42f);
        sys::stage("pending action");
        if (pending && (pendingT -= dt) <= 0) { auto f = std::move(pending); pending = nullptr; f(); }

        sys::stage("homebrew list");
        if (!pending && zone != ZModal && modalA < .01f && sys::nrosReady()) {                               // список .nro готовий
            auto fresh = sys::takeNros();
            const std::string focused = hi < int(nros.size()) ? nros[hi].path : "";
            std::vector<Image> icons(fresh.size()); std::vector<u8> tried(fresh.size(), 0); std::vector<LibName> names(fresh.size());
            for (size_t k = 0; k < fresh.size(); k++) {      // незмінені програми: дані значка, текстура й назва — зі старого списку
                if (!fresh[k].same) continue;
                for (size_t o = 0; o < nros.size(); o++)
                    if (nros[o].path == fresh[k].path) {
                        fresh[k].iconJpg = std::move(nros[o].iconJpg);
                        icons[k] = nroIcon[o]; tried[k] = nroTried[o]; names[k] = std::move(nroName[o]); nroIcon[o] = {};
                        break;
                    }
            }
            for (auto& im : nroIcon) freeImage(im);
            nros = std::move(fresh); nroIcon = std::move(icons); nroTried = std::move(tried); nroSeen.assign(nros.size(), frameNo); nroName = std::move(names);
            hi = 0;
            for (int k = 0; k < int(nros.size()); k++) if (nros[k].path == focused) hi = k;
            importHubLaunches();
            refreshCollections();
            nrosLoaded = true;
            hits.clear(); hintHits.clear();
        }
        sys::stage("content");
        if (contentReady) finishContent();
        copiesTick(dt);
        sys::stage("library");
        if (!contentWorker.joinable()) updateLibrary(dt);
        statusTimer -= dt;
        sys::stage("status");
        if (statusTimer <= 0) { updateStatus(); statusTimer = 1.f; }
        finishExport(false);
        sys::stage("config save");
        if (dirty && (dirtyTimer -= dt) <= 0) { cfg.save(); dirty = false; }

        sys::stage("bridge save");
        if (int rc = bridge::finishSave()) {
            bridgeResult = rc > 0 ? "ok" : "failed";
            notify(rc > 0 ? T("Збереження оброблено") : T("Помилка збереження"));
        }
        sys::stage("input");
        if (!bridge::saveBusy() && !resuming) input(dt);
        if (bridge::active() && running && !asleep && (zone != ZLock || cfg.bridgeTrust) && !contentWorker.joinable()) bridgeInput(dt);
        sys::vibrateUpdate();
        updateTick();

        if (!running || sys::quitRequested()) continue;       // закриваємось (гра, Альбом, вимкнення) — без зайвого кадру
        sys::stage("prepare");
        pumpCovers();
        bgPrepare();                                          // мініатюри вбудованих фонів — у свої текстури, до кадру
        lookThumbPoll();
        bgSync();
        glassPrepare(dt);                                     // знімки шарів для скла Homebrew — теж до кадру
        sys::stage("begin frame");
        hideUnderlay(testOpen() || (setA > .99f && (zone == ZSet || zone == ZModal)));   // та сама умова, що в draw(): налаштування закривають усе
        const auto msSince = [](u64 t) { return float(armTicksToNs(armGetSystemTick() - t)) / 1e6f; };
        const u64 tBegin = armGetSystemTick();
        if (firstFrame) sys::startupMark("first loop");       // перший прохід циклу: списки, стан, ввід
        beginFrame();
        if (firstFrame) sys::startupMark("frame begin");      // підготовка кадру: шар фону (його шейдер — уперше)
        const u64 tDraw = armGetSystemTick();
        sys::stage("draw");
        draw(dt);
        if (firstFrame) sys::startupMark("draw");
        const u64 tPresent = armGetSystemTick();
        if (!skipStats) countFrame(frameMs, { float(armTicksToNs(tBegin - now)) / 1e6f, float(armTicksToNs(tDraw - tBegin)) / 1e6f,
                              float(armTicksToNs(tPresent - tDraw)) / 1e6f, lastPresentMs });
        sys::stage("present frame");
        endFrame(captureFrame);
        lastPresentMs = msSince(tPresent);
        if (firstFrame) {
            sys::startupDone(); firstFrame = false; readyWait = framesOn = true; shownAt = time;
        } else if (readyWait && menuSettled(frameMs)) {
            readyWait = false;
            sys::homeReady();
            sys::log("ready: settled %d ms after the first frame", int((time - shownAt) * 1000));
        }
        if (shown && !firstFrame) { shown = false; sys::homeReady(); sys::log("shown in %d ms", int(armTicksToNs(armGetSystemTick() - shownTick) / 1'000'000ULL)); }
        captureFrame = false;
    }
}

} // namespace ui

int runApp() { ui::App app; return app.run(); }
