// Налаштування: розділи, пункти, зміни, малювання.
#include "app.hpp"
#include "bridge.hpp"
#include "update.hpp"

namespace ui {

void App::applyBg(int i) {
    if (i < 0 || i >= int(bgs.size())) return;
    cfg.background = bgs[i].id;                           // на екрані його змінить bgSync
    markDirty();
}

// ---------- налаштування ----------
void App::reloadUsers() {
    AccountUid keep = curUser >= 0 ? users[curUser].uid : AccountUid{};
    users = sys::users();
    loadAvatars();
    curUser = users.empty() ? -1 : 0;
    for (int i = 0; i < int(users.size()); i++) if (users[i].uid.uid[0] == keep.uid[0] && users[i].uid.uid[1] == keep.uid[1]) curUser = i;
}

void App::confirmHomeSwitch(bool toOriginal) {
    bool payload = sys::rebootGoesToPayload();
    std::string sub = toOriginal ? T("Щоб повернути Onyx Shell, відкрий у hbmenu програму Onyx Shell і натисни A.") : "";
    if (sys::game::active()) sub += std::string(sub.empty() ? "" : " ") + T("Запущену гру буде закрито.");
    if (payload) sub += std::string(sub.empty() ? "" : " ") + T("У Hekate знову вибери Atmosphère.");
    Modal m{ toOriginal ? T("Перезавантажити в оригінальне меню?") : T("Повернути Onyx Shell?"), sub, {} };
    m.badge = MISwap; m.pair = true;
    m.opts = {
        { T("Ні"), "", false, [this] { closeModal(); } },
        { T("Перезавантажити"), "", false, [this, toOriginal] {
            bool ok = toOriginal ? sys::useOriginalHome() : sys::useShellHome();
            if (!ok) { closeModal(); snd::play(snd::Error); notify(T("Не вдалося змінити HOME-меню: файл на SD-карті недоступний")); return; }
            powerDown(false);
        } } };
    openModal(std::move(m));
}

// Встановити завантажене оновлення й перезавантажитись. Гру, якщо запущена, система закриє — спершу питаємо.
void App::installUpdate() {
    auto go = [this] {
        if (!update::install()) { if (zone == ZModal) closeModal(); snd::play(snd::Error); notify(T("Не вдалося встановити оновлення")); buildSettings(); return; }
        powerDown(false);
    };
    if (!sys::game::active()) { go(); return; }
    Modal m{ T("Встановити оновлення?"), T("Консоль перезавантажиться. Запущену гру буде закрито."), {} };
    m.badge = MIRestart; m.pair = true;
    m.opts = { { T("Ні"), "", false, [this] { closeModal(); } }, { T("Перезавантажити"), "", false, go } };
    openModal(std::move(m));
}

void App::buildSettings() {
    sets.clear();
    auto toggle = [](std::string label, bool on, std::function<void(int)> fn) { SetItem it{ SToggle, std::move(label), "" }; it.on = on; it.change = std::move(fn); return it; };
    auto choice = [](std::string label, std::string v, std::function<void(int)> fn, std::vector<std::string> opts = {}, int cur = 0, std::string sub = "") {
        SetItem it{ SChoice, std::move(label), std::move(v) }; it.change = std::move(fn); it.opts = std::move(opts); it.cur = cur; it.sub = std::move(sub); return it; };
    auto action = [](std::string label, std::string v, std::function<void(int)> fn, bool danger = false) { SetItem it{ SAction, std::move(label), std::move(v) }; it.danger = danger; it.change = std::move(fn); return it; };
    auto info = [](std::string label, std::string v) { return SetItem{ SInfo, std::move(label), std::move(v) }; };
    auto endCard = [](SetSection& s) { if (!s.items.empty()) s.items.back().cardEnd = true; };   // пункти до цього — одна картка

    // Оболонка: вигляд і відгук Onyx Shell (фон видно позаду, поки цей розділ відкритий)
    {
        SetSection s{ T("Оболонка"), "", {}, icons::Joycons };
        std::vector<std::string> langs; for (int k = 0; k < i18n::Count; k++) langs.push_back(i18n::name(k));
        s.items.push_back(choice(T("Мова оболонки"), i18n::name(cfg.lang), [this](int d) {
            cfg.lang = (langs::clamp(cfg.lang) + d + i18n::Count) % i18n::Count; i18n::set(cfg.lang); cjkFonts(cfg.lang); markDirty(); }, langs, cfg.lang));
        int pos = 0;
        for (int k = 0; k < ACCENT_N; k++) if (ACCENT_ORDER[k] == cfg.accent) pos = k;
        std::vector<std::string> acc; for (int k = 0; k < ACCENT_N; k++) acc.push_back(T(ACCENT_NAMES[ACCENT_ORDER[k]]));
        SetItem ai = choice(T("Колір акценту"), T(ACCENT_NAMES[std::clamp(cfg.accent, 0, ACCENT_N - 1)]), [this, pos](int d) {
            cfg.accent = ACCENT_ORDER[(pos + d + ACCENT_N * 4) % ACCENT_N]; markDirty(); }, acc, pos);
        if (cfg.accent != ACCENT_GAME) { ai.swatch = true; ai.swatchC = rgb(ACCENTS[std::clamp(cfg.accent, 0, ACCENT_N - 1)]); }
        s.items.push_back(ai);
        // рамка вибору: 0 — різнокольорова, 1 — як акцент, далі 2 + номер кольору з ACCENTS
        std::vector<int> ringCode{ 0, 1 };
        std::vector<std::string> ringName{ T("Як на Switch 2"), T("Як акцент") };
        for (const int k : ACCENT_ORDER) if (k != ACCENT_GAME) { ringCode.push_back(2 + k); ringName.push_back(T(ACCENT_NAMES[k])); }
        const int rp = int(std::find(ringCode.begin(), ringCode.end(), cfg.ring) - ringCode.begin()) % int(ringCode.size());
        SetItem ri = choice(T("Колір рамки"), ringName[rp], [this, rp, ringCode](int d) {
            const int n = int(ringCode.size());
            cfg.ring = ringCode[((rp + d) % n + n) % n]; markDirty(); }, ringName, rp);
        if (ringCode[rp] >= 2) { ri.swatch = true; ri.swatchC = rgb(ACCENTS[ringCode[rp] - 2]); }
        s.items.push_back(ri);
        if (!bgs.empty()) {
            std::vector<std::string> names; for (auto& b : bgs) names.push_back(T(b.name.c_str()));
            const int cur = bgDefault();
            s.items.push_back(choice(T("Фон"), T(bgs[cur].name.c_str()), [this, cur](int d) {
                const int n = int(bgs.size()), dir = d < 0 ? -1 : 1;
                int i = ((cur + d) % n + n) % n;
                while (bgs[i].blocked) i = (i + dir + n) % n;   // завеликі файли пропускаємо (вбудовані є завжди)
                applyBg(i); }, names, cur));
            s.items.back().open = [this] { openBgPicker(); };   // A — екран з прев'ю
        }
        SetItem dim = choice(T("Затемнення фону"), std::to_string(cfg.dim) + "%", [this](int d) { cfg.dim = std::clamp(cfg.dim + 10 * d, 0, 90); markDirty(); });
        dim.pct = cfg.dim;
        s.items.push_back(dim);
        endCard(s);
        s.items.push_back(toggle(T("Вібрація при навігації"), cfg.haptics, [this](int) { cfg.haptics = !cfg.haptics; markDirty(); }));
        s.items.push_back(toggle(T("Екран блокування"), cfg.lockScreen, [this](int) { cfg.lockScreen = !cfg.lockScreen; sys::syncLockScreen(cfg.lockScreen); markDirty(); }));
        s.items.back().sub = T("Після ввімкнення і сну");
        if (soundsOk) s.items.push_back(toggle(T("Звуки інтерфейсу"), cfg.sounds, [this](int) { cfg.sounds = !cfg.sounds; snd::setEnabled(cfg.sounds); markDirty(); }));
        endCard(s);
        // швидке меню (довге утримання HOME): вкладка «Панель» є завжди, решту можна вимкнути
        s.items.push_back(toggle(T("Вкладка «Музика» у швидкому меню"), cfg.quickMusic, [this](int) { cfg.quickMusic = !cfg.quickMusic; markDirty(); }));
        s.items.push_back(toggle(T("Вкладка «Bluetooth» у швидкому меню"), cfg.quickBt, [this](int) { cfg.quickBt = !cfg.quickBt; markDirty(); }));
        s.items.back().sub = T("Меню, що відкривається довгим утриманням HOME");
        endCard(s);
        {   // оновлення: сама перевіряє раз на добу й завантажує у фоні; тут — перевірити зараз або встановити завантажене
            const auto st = update::status();
            const std::string ready = update::readyVersion(), v = update::available();
            if (!ready.empty()) {
                s.items.push_back(action(T("Встановити оновлення"), "Onyx Shell " + ready, [this](int) { installUpdate(); }));
                s.items.back().sub = T("Консоль перезавантажиться");
            } else if (st == update::Downloading) {
                s.items.push_back(info(i18n::fmt("Завантаження %s", v.c_str()), std::to_string(update::progress()) + "%"));
            } else {
                const std::string val = st == update::Checking ? std::string(T("Перевірка…"))
                    : st == update::Installed ? std::string(T("Перезавантаження…"))
                    : st == update::DownloadFailed ? std::string(T("Не вдалося завантажити"))
                    : st == update::Latest ? std::string(T("Найновіша версія")) : st == update::Failed ? std::string(T("Не вдалося перевірити")) : std::string();
                s.items.push_back(action(T("Перевірити оновлення"), val, [this](int) { update::checkNow(); buildSettings(); }));
                s.items.back().sub = T("Сама — раз на добу, коли є інтернет");
            }
        }
        sets.push_back(std::move(s));
    }

    // Бібліотека (вона ж головний екран): з якої вкладки відкриватись і як лежить сітка; видно одразу, позаду
    {
        SetSection s{ T("Бібліотека"), "", {}, icons::LibLayout };
        std::vector<std::string> tabs; for (const int t : tabOrder) tabs.push_back(tabName(t));
        s.items.push_back(choice(T("Головна вкладка"), tabName(mainTab), [this](int d) {
            mainTab = tabOrder[(tabPos(mainTab) + d + tabCount() * 4) % tabCount()]; cfg.mainTab = tabKey(mainTab); markDirty(); }, tabs, tabPos(mainTab)));
        endCard(s);
        // ті самі розкладки й розміри, що в панелі «Вигляд вкладки» на головному екрані
        using L = LibraryScroll;
        std::vector<std::string> layouts; for (const auto& l : L::LAYOUTS) layouts.push_back(T(l.name));
        const int lay = L::layoutOf(sharedLook());
        s.items.push_back(choice(T("Розкладка"), layouts[lay], [this, lay](int d) {
            cfg.looks.clear(); setSharedLook(L::withLayout(sharedLook(), ((lay + d) % L::NLAYOUTS + L::NLAYOUTS) % L::NLAYOUTS)); }, layouts, lay,
            T("Те саме, що «Вигляд вкладки» на головному екрані")));
        if (L::bothWays(sharedLook()))                        // ряди гортаються лише вбік
            s.items.push_back(choice(T("Гортання"), cfg.libHoriz ? T("Убік") : T("Вниз"), [this](int d) {
                if (d % 2) { cfg.looks.clear(); setSharedLook(L::withSide(sharedLook(), !cfg.libHoriz)); } }, { T("Убік"), T("Вниз") }, cfg.libHoriz ? 0 : 1));
        const char* sizes[3] = { T("Малі"), T("Звичайні"), T("Великі") };
        s.items.push_back(choice(T("Розмір плиток"), sizes[cfg.libSize], [this](int d) {
            cfg.looks.clear(); setSharedLook(sharedLook() / 10 * 10 + (cfg.libSize + d + 3) % 3); }, { sizes[0], sizes[1], sizes[2] }, cfg.libSize));
        std::string ownTabs;                                  // вкладки зі своїм виглядом спільного не слухають — кажемо, які саме
        for (const int t : tabOrder) if (lookOf(t) >= 0) ownTabs += (ownTabs.empty() ? "" : ", ") + tabName(t);
        if (!ownTabs.empty()) {
            s.items.push_back(action(T("Спільний вигляд для всіх вкладок"), ownTabs, [this](int) { cfg.looks.clear(); markDirty(); applyLibraryLayout(); }));
            s.items.back().sub = T("Ці вкладки мають свій вигляд; A — прибрати його");
        }
        endCard(s);
        const std::vector<std::string> playing{ T("Велика плитка"), T("Значок біля профілю") };
        s.items.push_back(choice(T("Запущена програма"), playing[cfg.playingTile ? 0 : 1], [this](int d) {
            if (d % 2) { cfg.playingTile = !cfg.playingTile; markDirty(); refreshCollections(); } }, playing, cfg.playingTile ? 0 : 1,
            T("Плитка стоїть першою в «Усіх іграх»")));
        s.items.push_back(toggle(T("Напис «Грає» на значку гри"), cfg.playingLabel, [this](int) { cfg.playingLabel = !cfg.playingLabel; markDirty(); }));
        s.items.push_back(toggle(T("Останнє відкрите — першим"), cfg.lastFirst, [this](int) { cfg.lastFirst = !cfg.lastFirst; markDirty(); refreshCollections(); }));
        s.items.back().sub = T("Гра чи homebrew в «Усіх іграх», за будь-якого порядку");
        if (kefir) {
            const std::vector<std::string> dock{ T("Кольоровий значок"), T("Літера «К»") };
            s.items.push_back(choice(T("Кнопка Kefir Hub"), dock[cfg.kefirLetter ? 1 : 0], [this](int d) {
                if (d % 2) { cfg.kefirLetter = !cfg.kefirLetter; markDirty(); } }, dock, cfg.kefirLetter ? 1 : 0, T("У нижньому рядку головного екрана")));
        }
        sets.push_back(std::move(s));
    }
    // Інтернет
    {
        SetSection s{ T("Інтернет"), "", {}, icons::Wifi };
        s.groupStart = true;
        std::string net = sys::ssid();
        const bool wifi = sys::wifiEnabled();
        s.items.push_back(toggle("Wi-Fi", wifi, [this, wifi](int) {
            if (!sys::setWifi(!wifi)) notify(T("Не вдалося змінити стан Wi-Fi"));
        }));
        if (wifi) s.items.push_back(action(T("Налаштування мережі"), "", [this](int) {
            if (!sys::showNetworkSettings()) {
                snd::play(snd::Error);
                notify(T("Не вдалося відкрити вікно підключення"));
            }
        }));
        endCard(s);
        s.items.push_back(info(T("Мережа"), net.empty() ? T("Не підключено") : net));
        s.items.push_back(info(T("IP-адреса"), net.empty() ? "—" : sys::ipAddress()));
        s.items.push_back(info(T("MAC-адреса"), sys::macAddress()));
        sets.push_back(std::move(s));
    }
    // Профілі
    {
        SetSection s{ T("Профілі"), "", {}, icons::Person };
        for (int i = 0; i < int(users.size()); i++)
            s.items.push_back(action(users[i].name, T("Змінити"), [this, i](int) {
                AccountUid uid = users[i].uid;
                Modal m{ users[i].name, "", {
                    { T("Змінити ім'я"), "", false, [this, uid] { closeModal(); sys::editUserName(uid); reloadUsers(); buildSettings(); }, MIPen },
                    { T("Змінити аватар"), "", false, [this, uid] { closeModal(); sys::editUserIcon(uid); reloadUsers(); buildSettings(); }, MIFace } } };
                if (users.size() > 1 && !sys::game::active())
                    m.opts.push_back({ T("Видалити профіль"), "", true, [this, uid, name = users[i].name] { removeProfile(uid, name); } });
                if (i < int(avatars.size()) && avatars[i]) m.avatar = avatars[i]; else m.letter = firstLetter(users[i].name);
                openModal(std::move(m));
            }));
        endCard(s);
        s.items.push_back(action(T("Додати профіль"), "", [this](int) { if (!sys::createUser()) notify(T("Не вдалося створити профіль")); reloadUsers(); buildSettings(); }));
        {   // як у стоковому меню: діє, лише коли на консолі один профіль
            const bool skip = sys::skipUserSelect();
            s.items.push_back(toggle(T("Пропускати вибір користувача"), skip, [skip, this](int) { sys::setSkipUserSelect(!skip); buildSettings(); }));
            s.items.back().sub = T("Коли на консолі один профіль");
        }
        sets.push_back(std::move(s));
    }
    // Контролери
    {
        SetSection s{ T("Контролери"), "", {}, icons::Controller };
        s.items.push_back(action(T("Підключити геймпад"), "", [this](int) {
            Result rc=sys::showControllers();
            if (R_FAILED(rc)) notify(sys::operationError("Помилка сполучення",rc));
        }));
        s.items.push_back(action(T("Оновити контролери"), "", [](int) { sys::updateControllers(); }));
        endCard(s);
        s.items.push_back(action(T("Перевірка кнопок і стіків"), "", [this](int) { openTest(); }));
        s.items.push_back(action(T("Перевірка екрана"), "", [this](int) { openPaint(); }));
        if (hosversionAtLeast(5, 0, 0)) {
            s.items.push_back(action(T("Калібрувати стік"), "", [this](int) { pickStick(false); }));
            s.items.push_back(action(T("Скинути калібрування стіка"), "", [this](int) { pickStick(true); }));
        }
        SetSysTouchScreenMode touch{};
        if (hosversionAtLeast(9, 0, 0) && R_SUCCEEDED(setsysGetTouchScreenMode(&touch))) {
            endCard(s);
            const bool pen = touch == SetSysTouchScreenMode_Stylus;
            s.items.push_back(choice(T("Чутливість екрана"), pen ? T("Стилус") : T("Стандартна"), [this, pen](int d) {
                if (d % 2 && R_FAILED(setsysSetTouchScreenMode(pen ? SetSysTouchScreenMode_Standard : SetSysTouchScreenMode_Stylus))) notify(T("Не вдалося змінити налаштування"));
            }, { T("Стандартна"), T("Стилус") }, pen ? 1 : 0));
        }
        sets.push_back(std::move(s));
    }
    // amiibo
    {
        SetSection s{ "amiibo", T("Кожен пункт відкриває стандартне вікно: прикладіть amiibo до правого стіка."), {}, icons::Amiibo };
        s.items.push_back(action(T("Власник і ім'я"), "", [](int) { sys::showAmiibo(sys::AmiiboOwner); }));
        s.items.push_back(action(T("Видалити дані гри"), "", [](int) { sys::showAmiibo(sys::AmiiboErase); }));
        s.items.push_back(action(T("Відновити дані"), "", [](int) { sys::showAmiibo(sys::AmiiboRestore); }));
        s.items.push_back(action(T("Скинути amiibo"), "", [](int) { sys::showAmiibo(sys::AmiiboFormat); }, true));
        sets.push_back(std::move(s));
    }
    // Сон
    {
        static const char* HAND[6] = { "1 хв", "3 хв", "5 хв", "10 хв", "30 хв", "Ніколи" };
        static const char* DOCKP[6] = { "1 год", "2 год", "3 год", "6 год", "12 год", "Ніколи" };
        SetSection s{ T("Сон"), "", {}, icons::Moon };
        s.groupStart = true;
        sys::Sleep sl = sys::sleepSettings();
        int h = std::clamp(sl.handheld, 0, 5), c = std::clamp(sl.console, 0, 5);
        std::vector<std::string> ho, co; for (int k = 0; k < 6; k++) { ho.push_back(T(HAND[k])); co.push_back(T(DOCKP[k])); }
        s.items.push_back(choice(T("Автосон у руках"), T(HAND[h]), [sl](int d) { auto n = sl; n.handheld = ((n.handheld + d) % 6 + 6) % 6; sys::setSleepSettings(n); }, ho, h));
        s.items.push_back(choice(T("Автосон на телевізорі"), T(DOCKP[c]), [sl](int d) { auto n = sl; n.console = ((n.console + d) % 6 + 6) % 6; sys::setSleepSettings(n); }, co, c));
        endCard(s);
        s.items.push_back(toggle(T("Засинати під час відео"), sl.media, [sl](int) { auto n = sl; n.media = !n.media; sys::setSleepSettings(n); }));
        s.items.push_back(toggle(T("Прокидатися, коли під'єднано живлення"), sl.wakeOnPower, [sl](int) { auto n = sl; n.wakeOnPower = !n.wakeOnPower; sys::setSleepSettings(n); }));
        sets.push_back(std::move(s));
    }
    // Система
    {
        SetSection s{ T("Система"), "", {}, icons::Settings };
        std::string name = sys::deviceName();
        s.items.push_back(action(T("Ім'я консолі"), name, [this, name](int) {
            std::string n = name;
            if (sys::keyboard(n, T("Ім'я консолі")) && !n.empty() && n != name) { sys::setDeviceName(n); notify(i18n::fmt("Ім'я консолі: %s", n.c_str())); }
        }));
        auto langs = sys::languages();
        u64 cur = sys::language();
        int li = 0;
        for (int i = 0; i < int(langs.size()); i++) if (langs[i] == cur) li = i;
        if (!langs.empty()) {
            std::vector<std::string> ln; for (u64 l : langs) ln.push_back(sys::languageName(l));
            s.items.push_back(choice(T("Мова системи"), sys::languageName(cur), [langs, li](int d) { const int n = int(langs.size()); sys::setLanguage(langs[((li + d) % n + n) % n]); },
                                     ln, li, T("Для ігор і системних вікон, після перезавантаження")));
        }
        bool sd = sys::albumOnSd();
        s.items.push_back(choice(T("Зберігати знімки"), sd ? T("SD-карта") : T("Пам'ять консолі"), [sd](int d) { if (d % 2) sys::setAlbumOnSd(!sd); },
                                 { T("SD-карта"), T("Пам'ять консолі") }, sd ? 0 : 1));
        bool nfc = sys::nfcEnabled(), usb = sys::usb3Enabled(), au = sys::autoUpdate(), ad = sys::autoDownload(), up = sys::infoUpload();
        endCard(s);
        s.items.push_back(toggle("NFC", nfc, [nfc](int) { sys::setNfc(!nfc); }));
        s.items.push_back(toggle(T("USB 3.0 у доку"), usb, [usb](int) { sys::setUsb3(!usb); }));
        s.items.back().sub = T("Може заважати бездротовим контролерам");
        bool hpMute = false;
        if (R_SUCCEEDED(setsysGetSpeakerAutoMuteFlag(&hpMute))) {   // set:sys 45/46, раніше ForceMuteOnHeadphoneRemoved
            s.items.push_back(toggle(T("Вимикати звук без навушників"), hpMute, [this, hpMute](int) {
                if (R_FAILED(setsysSetSpeakerAutoMuteFlag(!hpMute))) notify(T("Не вдалося змінити налаштування"));
            }));
            s.items.back().sub = T("Коли їх від'єднано, динамік не вмикається сам");
        }
        endCard(s);
        s.items.push_back(toggle(T("Автооновлення ігор"), au, [au](int) { sys::setAutoUpdate(!au); }));
        s.items.push_back(toggle(T("Автозавантаження куплених ігор"), ad, [ad](int) { sys::setAutoDownload(!ad); }));
        s.items.push_back(toggle(T("Надсилати дані про консоль"), up, [up](int) { sys::setInfoUpload(!up); }));
        endCard(s);
        s.items.push_back(info(T("Прошивка"), sys::firmware()));
        s.items.push_back(info("Atmosphère", sys::atmosphere()));
        s.items.push_back(info(T("Регіон"), sys::region()));
        s.items.push_back(info(T("Серійний номер"), sys::serial()));
        s.items.push_back({ SVersion, T("Оболонка"), "Onyx Shell " NXS_VERSION });
        sets.push_back(std::move(s));
    }
    deviceSettings();
    // HOME-меню
    {
        SetSection s{ T("HOME-меню"), "", {}, icons::HomeScreen };
        s.groupStart = true;
        auto st = sys::homeState();
        s.items.push_back(info(T("Після перезавантаження"), st == sys::Home::Shell ? "Onyx Shell" : T("оригінальне меню")));
        if (st == sys::Home::Shell) {
            s.items.push_back(action(T("Перезавантажити в оригінальне меню"), "", [this](int) { confirmHomeSwitch(true); }));
            s.items.back().sub = T("Там є всі системні налаштування; повернення — програмою Onyx Shell у hbmenu");
            s.items.back().glyph = icons::Restart;
        } else if (st == sys::Home::Original) {
            s.items.push_back(action(T("Повернути Onyx Shell"), "", [this](int) { confirmHomeSwitch(false); }));
            s.items.back().glyph = icons::Restart;
            s.note = T("Зараз вимкнено: після перезавантаження стартує стандартне меню.");
        } else {
            s.note = T("Onyx Shell ще не встановлено як HOME-меню (немає atmosphere/contents/0100000000001000/exefs.nsp).");
        }
        sets.push_back(std::move(s));
    }
    if (cfg.developer) {
        SetSection s{ T("Для розробників"), "", {}, icons::Developer };
        s.items.push_back(toggle(T("Режим розробника"), true, [this](int) {
            cfg.developer = false;
            cfg.bridgeEnabled = cfg.bridgeTrust = false;
            bridge::forget();
            markDirty();
            si = sj = 0;
            setInItems = false;
            setScroll = 0;
            notify(T("Режим розробника вимкнено"));
        }));
        endCard(s);
        s.items.push_back(toggle("Onyx Bridge", bridge::active(), [this](int) {
            if (bridge::active()) {
                bridge::stop();
                cfg.bridgeEnabled = false;
            } else {
                const bool first = !bridge::paired();
                if (!bridge::start()) {
                    notify(T("Не вдалося запустити Onyx Bridge"));
                    return;
                }
                cfg.bridgeEnabled = true;
                if (first) bridge::beginPair();
            }
            markDirty();
        }));
        if (bridge::active()) {
            auto pair = action(T("Сполучити ПК"), "", [](int){ bridge::beginPair(); });
            pair.kind = SPair;
            s.items.push_back(std::move(pair));
            s.items.push_back(info(T("IP-адреса"), sys::ipAddress()));
        }
        if (bridge::paired()) {
            s.items.push_back(toggle(T("Керувати з ПК без підтверджень"), cfg.bridgeTrust, [this](int) { cfg.bridgeTrust = !cfg.bridgeTrust; markDirty(); }));
            s.items.back().sub = T("Файли на SD-карті, встановлення збірок і перезавантаження");
            auto forget = action(T("Забути ПК"), "", [this](int) {
                cfg.bridgeEnabled = cfg.bridgeTrust = false;
                bridge::forget();
                markDirty();
                sj = 1;
            });
            forget.kind = SCommand;
            s.items.push_back(std::move(forget));
        }
        s.items.push_back(info(T("Збірка"), NXS_VERSION " · " NXS_BUILT));
        sets.push_back(std::move(s));
    }
    si = std::clamp(si, 0, int(sets.size()) - 1);
    sj = std::clamp(sj, 0, std::max(0, int(sets[si].items.size()) - 1));
    setKnob.resize(sets[si].items.size());
    for (int i = 0; i < int(setKnob.size()); i++) setKnob[i] = sets[si].items[i].on ? 1.f : 0.f;
}

void App::openSettings() {
    if (bgOpen) closeBgPicker(false);
    settingsSwipe = navSwipe = {}; navScroll = -1; navFollow = true;
    versionTaps = 0;
    // нові файли в папці фонів підхоплюються при кожному відкритті
    refreshBgs();
    buildSettings();
    setInItems = false; setSlide = -1; sj = 0; setScroll = 0;
    zone = ZSet;
}

void App::settingsChange(int dir) {
    if (!setInItems || sj >= int(sets[si].items.size())) return;
    SetItem it = sets[si].items[sj];                 // копія: buildSettings перебудує список
    if (it.kind == SVersion && !dir) {
        if (cfg.developer) { notify(T("Режим розробника вже ввімкнено")); return; }
        const float now = nowSec();
        if (now >= versionDeadline) versionTaps = 0;
        versionDeadline = now + 3.f;
        if (++versionTaps == 7) {
            versionTaps = 0;
            cfg.developer = true;
            markDirty();
            buildSettings();
            snd::play(snd::Decide);
            notify(T("Режим розробника ввімкнено"));
        }
        return;
    }
    if (it.kind == SInfo || !it.change) return;
    if (it.kind == SChoice && !dir && it.open) { it.open(); return; }
    if (it.kind == SChoice && !dir && !it.opts.empty()) {        // A — список варіантів (як у Switch)
        Modal m{ it.label, "", {} };
        for (int k = 0; k < int(it.opts.size()); k++)
            m.opts.push_back({ it.opts[k], k == it.cur ? "•" : "", false, [this, it, k] {
                closeModal();
                if (k != it.cur) it.change(k - it.cur);       // звук вибору вже дав рядок вікна (pressFx) — без другого
                if (zone == ZSet || (zone == ZModal && beforeModal == ZSet)) buildSettings();
            } });
        openModal(std::move(m));
        if (it.cur >= 0 && it.cur < int(modal.opts.size())) mi = it.cur;
        return;
    }
    if (it.kind == SChoice && it.pct >= 0 && !dir) { setSlide = sliding() ? -1 : sj; return; }   // A чи торкання — взяти повзунок або відпустити
    if (it.kind == SChoice) { if (!dir) return; it.change(dir); snd::play(snd::SliderTick); }
    else if (dir) return;                             // ←/→ змінюють лише вибір
    else if (it.kind == SToggle) { it.change(0); snd::play(it.on ? snd::ToggleOff : snd::ToggleOn); }
    else { it.change(0); }
    std::vector<float> keep = setKnob;
    if (zone == ZSet || (zone == ZModal && beforeModal == ZSet)) buildSettings();
    if (keep.size() == setKnob.size()) setKnob = keep;   // перемикач доїжджає анімацією
}

// Екран налаштувань у стилі Switch 2: сірий фон, ліворуч розділи зі значками, праворуч пункти; зміна — просто в рядку
// (перемикач, повзунок або значення зі списком), підпис під пунктом — лише там, де без нього незрозуміло.
void App::drawSettings(float dt) {
    setA = approach(setA, zone == ZSet || (zone == ZModal && beforeModal == ZSet) ? 1.f : 0.f, dt, 18);
    if (setA < .01f || sets.empty()) return;
    nvgGlobalAlpha(vg, setA);
    const float slide = (1 - setA) * 16;
    const Color BG = rgb(C_BG), ROWC = rgb(C_ROW), SEP = rgb(C_SEP), TRK = rgb(C_TRACK);
    fillRect(0, 0, 1280, 720, BG);
    hits.push_back({ { 0, 0, 1280, 720 }, HBlock, 0, 0 });
    text(T("Налаштування"), 24, Semi, EDGE + 4, 46 + slide, INK);
    auto focusRect = [&](float x, float y, float w, float h, float r) {      // переливна рамка, як скрізь
        const float g = 6;
        shimmerStroke(1.f, x - g, y - g, w + 2 * g, h + 2 * g, r + g);
    };

    // розділи
    const float LX = EDGE, LW = 290, TOP = 96, SH = 68, GROUP = 21, DX = LX + LW + 26, viewH = 720 - TOP - 80;
    std::vector<float> secY(sets.size());                    // між групами — лінія з проміжком
    float navH = 0;
    for (int i = 0; i < int(sets.size()); i++) { if (i && sets[i].groupStart) navH += GROUP; secY[i] = navH; navH += SH + 4; }
    navSwipe.area = { 0, TOP, DX, viewH };
    navSwipe.limit = std::max(0.f, navH - 4 - viewH);
    if (drag == DSetNav && dragMoved) navFollow = false;
    if (navFollow || navScroll < 0) {                        // вибраний розділ видно повністю, і край сусіднього теж
        const float want = std::clamp(std::clamp(navScroll, secY[si] + SH * 1.5f - viewH, secY[si] - SH / 2), 0.f, navSwipe.limit);
        navScroll = navScroll < 0 ? want : approach(navScroll, want, dt, 14);
    }
    navScroll = std::clamp(navScroll, 0.f, navSwipe.limit);
    scissor(0, TOP - 10, DX, viewH + 20);
    for (int i = 0; i < int(sets.size()); i++) {
        const float y = TOP + secY[i] - navScroll + slide;
        if (y + SH < TOP - 30 || y > TOP + viewH + 10) continue;
        if (i && sets[i].groupStart) fillRect(LX + 18, y - GROUP / 2 - 2, LW - 36, 1, SEP);
        const bool sel = i == si;
        if (sel) fillRound(LX, y, LW, SH, R_S, ROWC);
        if (sel && !setInItems && zone == ZSet) focusRect(LX, y, LW, SH, R_S);
        if (sets[i].icon >= 0) icon(sets[i].icon, LX + 32, y + SH / 2, 28, sel ? INK : INK2);
        textMid(sets[i].name, 20, sel ? Medium : Regular, LX + 64, y + SH / 2, sel ? INK : INK2, Left, int(LW - 64 - 12));
        // зона дотику — від краю екрана до роздільника і впритул до сусідніх рядків: повз розділ не влучити
        const float top = std::max(TOP, y - 2), end = std::min(TOP + viewH, y + SH + 2);
        if (end > top) hits.push_back({ { 0, top, DX, end - top }, HSetSec, i, 0 });
    }
    resetScissor();
    if (navSwipe.limit > 0) {                                // роздільник водночас є смугою прокрутки списку розділів
        const float x = DX - 2, y0 = TOP + slide;
        const float contentH = navH - 4, thumbH = std::max(32.f, viewH * viewH / contentH);
        const float offset = (viewH - thumbH) * (navScroll / navSwipe.limit);
        fillRound(x, y0, 4, viewH, 2, TRK);
        fillRound(x, y0 + offset, 4, thumbH, 2, INK2);
    } else fillRect(DX, TOP, 1, 720 - TOP - 70, SEP);

    // пункти
    SetSection& sec = sets[si];                       // не const: перенесені підписи пунктів запам'ятовуються в них
    if (versionTaps && (zone != ZSet || !setInItems || sec.items.empty() ||
                        sec.items[sj].kind != SVersion || nowSec() >= versionDeadline))
        versionTaps = 0;
    const float RX = DX + 26, RW = 1280 - EDGE - RX;
    text(sec.name, 24, Semi, RX + 4, 46 + slide, INK, Left, int(RW));   // як у Switch 2: назва відкритого розділу над пунктами
    // Підпис під пунктом переноситься по словах (не більше двох рядків), а не обрізається трикрапкою.
    // Рядки рахуються один раз — при першому малюванні пункту (buildSettings створює пункти заново).
    const int subW = int(RW * .66f);
    auto subLines = [&](SetItem& it) -> const std::vector<std::string>& {
        if (!it.subWrap.empty() || it.sub.empty()) return it.subWrap;
        it.subWrap = wrapText(it.sub, 14, Regular, subW, 2);
        return it.subWrap;
    };
    auto rowH = [&](SetItem& it) { return it.sub.empty() ? 64.f : subLines(it).size() > 1 ? 98.f : 80.f; };
    // Пункти зібрані в картки: усередині — тонка лінія між рядками, між картками — проміжок
    constexpr float CARD_GAP = 18;
    const int nItems = int(sec.items.size());
    auto lastInCard = [&](int i) { return i == nItems - 1 || sec.items[i].cardEnd; };
    std::vector<float> ys(sec.items.size());
    float acc = 0;
    for (int i = 0; i < nItems; i++) { ys[i] = acc; acc += rowH(sec.items[i]) + (lastInCard(i) ? CARD_GAP : 1); }
    const float contentH = sec.note.empty() ? std::max(0.f, acc - CARD_GAP) : acc + 72;
    const float maxScroll = std::max(0.f, contentH - viewH);
    settingsSwipe.area = { DX, TOP, 1280 - DX - 24, viewH };
    settingsSwipe.limit = maxScroll;
    const bool swiping = drag == DSettings && dragMoved && zone == ZSet;
    float target = setScroll;
    if (swiping && !sec.items.empty()) {
        // Keep the nearest fully visible item selected without moving the list back.
        while (sj+1 < int(ys.size()) && ys[sj] < setScroll) ++sj;
        while (sj > 0 && ys[sj] + rowH(sec.items[sj]) > setScroll + viewH) --sj;
        setInItems = true; setSlide = -1;
    } else if (setInItems && !sec.items.empty()) {
        const float top = ys[sj], bot = top + rowH(sec.items[sj]);
        target = sj == int(sec.items.size()) - 1 ? maxScroll : std::clamp(setScroll, bot - viewH, top);
    }
    setScroll = std::clamp(approach(setScroll, target, dt, 11), 0.f, maxScroll);
    scissor(RX - 16, TOP - 10, RW + 32, viewH + 20);
    if (setKnob.size() != sec.items.size()) setKnob.assign(sec.items.size(), 0.f);
    for (int i = 0, first = 0; i < nItems; i++) {             // картки — під рядками
        if (!lastInCard(i)) continue;
        const float y0 = TOP - setScroll + slide + ys[first], y1 = TOP - setScroll + slide + ys[i] + rowH(sec.items[i]);
        if (y1 > TOP - 16 && y0 < TOP + viewH + 16) fillRound(RX, y0, RW, y1 - y0, R_M, ROWC);
        first = i + 1;
    }
    float y = TOP - setScroll + slide;
    for (int i = 0; i < int(sec.items.size()); i++) {
        SetItem& it = sec.items[i];
        y = TOP - setScroll + slide + ys[i];
        const float h = rowH(it);
        if (y + h < TOP - 16 || y > TOP + viewH + 16) continue;          // прокручено за межі — не малюємо
        const bool f = setInItems && i == sj;
        const bool top = i == 0 || lastInCard(i - 1), bottom = lastInCard(i);
        const float rr = top || bottom ? R_M : R_S;
        if (!bottom) fillRect(RX + 22, y + h, RW - 44, 1, BG);           // лінія до наступного рядка картки
        const float ps = f ? pressScale("set" + std::to_string(i)) : 1.f;
        const float dw = RW * (1 - ps) / 2, dh = h * (1 - ps) / 2;
        if (f) { fillRound(RX + dw, y + dh, RW - 2 * dw, h - 2 * dh, rr, rgb(C_ROW_HI)); if (zone == ZSet && !sliding()) focusRect(RX + dw, y + dh, RW - 2 * dw, h - 2 * dh, rr); }
        const float lx = RX + 22, rx = RX + RW - 22;
        const auto& wrap = subLines(it);
        const int nSub = int(wrap.size());
        const float ly = y + h / 2 - (nSub == 0 ? 0.f : nSub == 1 ? 11.f : 21.f);
        const Color lc = it.danger ? DANGER : (it.kind == SInfo || it.kind == SVersion) ? INK2 : INK;
        textMid(it.label, 17, Regular, lx, ly, lc, Left, int(RW * .58f));
        for (int k = 0; k < nSub; k++) textMid(wrap[k], 14, Regular, lx, ly + 23 + k * 20, INK3, Left, subW);
        const float cy = y + h / 2;
        const int room = int(RW * .4f);
        switch (it.kind) {
        case SToggle: {                                       // перемикач у кольорі акценту
            setKnob[i] = approach(setKnob[i], it.on ? 1.f : 0.f, dt, 18);
            const float kv = setKnob[i], sx = rx - 46, sy = cy - 14;
            fillRound(sx, sy, 46, 28, 14, mix(TRK, accent(), kv));
            fillCircle(sx + 14 + 18 * kv, sy + 14, 11, mix(INK, knobOn(), kv));
            break;
        }
        case SChoice:
            if (it.pct >= 0) {                               // відсотки — короткий повзунок
                const float tw = 150, tx = rx - 46 - tw, p = std::clamp(it.pct / 100.f, 0.f, 1.f);
                const bool live = f && sliding();            // повзунок у руках: рамка переходить з рядка на нього, доріжка — кольору акценту
                fillRound(tx, cy - 3, tw, 6, 3, TRK);
                fillRound(tx, cy - 3, std::max(6.f, tw * p), 6, 3, live ? accent() : INK);
                fillCircle(tx + tw * p, cy, f ? 12 : 10, INK);
                if (live) focusRect(tx - 14, cy - 14, tw + 28, 28, 14);
                textMid(std::to_string(it.pct) + "%", 15, Regular, rx, cy, INK2, Right);
            } else {                                          // значення й шевронка «⌄»: A відкриває список
                const Color cc = f ? INK : INK3;
                icon(it.open ? icons::ChevronRight : icons::ChevronDown, rx - 7, cy, 18, cc);   // «›» — відкриває окремий екран
                const int vw = std::min(textWidth(it.value, 17, Regular), room - 30);
                textMid(it.value, 17, Regular, rx - 22, cy, INK2, Right, room - 30);
                if (it.swatch) fillCircle(rx - 22 - vw - 16, cy, 9, it.swatchC);
            }
            break;
        case SPair: {
            const auto code = bridge::pairCode();
            if (!code.empty()) {
                textMid(code, 26, Semi, rx, cy, INK, Right);
                break;
            }
            break;
        }
        case SCommand: break;
        case SAction:
            if (it.glyph >= 0) { icon(it.glyph, rx - 11, cy, 22, f ? INK : INK2); break; }   // дія зі своїм значком — без стрілки
            if (!it.value.empty()) textMid(it.value, 16, Regular, rx - 22, cy, INK2, Right, room - 22);
            icon(icons::ChevronRight, rx - 7, cy, 18, f ? INK : INK3);
            break;
        case SVersion:
            if (versionTaps >= 3) {
                textMid(i18n::fmt("Режим розробника · %d/7", versionTaps), 17, Medium, rx, cy, INK, Right, room);
                break;
            }
            [[fallthrough]];
        case SInfo:
            textMid(it.value, 17, Medium, rx, cy, INK, Right, room);
            break;
        }
        const float hitTop = std::max(TOP,y), hitEnd = std::min(TOP+viewH,y+h);
        if (hitEnd > hitTop) hits.push_back({ { RX, hitTop, RW, hitEnd-hitTop }, HSetItem, i, 0 });
    }
    if (!sec.note.empty()) {
        // примітка під пунктами (лише де справді потрібна), з перенесенням по словах
        // рядки примітки рахуються один раз на текст (а не щокадру з виміром кожного слова)
        if (noteKey != sec.note) {
            noteKey = sec.note; noteLines = wrapText(sec.note, 14, Regular, int(RW - 36));
        }
        float ny = TOP - setScroll + slide + acc - CARD_GAP + 16;
        for (auto& l : noteLines) { text(l, 14, Regular, RX + 18, ny, INK3); ny += 21; }
    }
    resetScissor();
    if (maxScroll > 0) {
        const float x = RX + RW + 16, y0 = TOP + slide;
        const float thumbH = std::max(32.f, viewH * viewH / contentH);
        const float offset = (viewH - thumbH) * (setScroll / maxScroll);
        fillRound(x, y0, 4, viewH, 2, TRK);
        fillRound(x, y0 + offset, 4, thumbH, 2, INK2);
    }
    nvgGlobalAlpha(vg, 1.f);
}

} // namespace ui
