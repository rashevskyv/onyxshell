#pragma once
#include <string>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <sys/stat.h>
#include <vector>
#include <utility>
#include <algorithm>

// Налаштування оболонки: sdmc:/config/onyxshell/config.ini, формат key=value.
struct Config {
    int accent = 5;        // 5 — від гри (як на Xbox)
    int ring = 0;          // рамка вибору: 0 — різнокольорова, як на Switch 2; 1 — як акцент; 2 + номер кольору акценту
    std::string background = "topo";
    int dim = 50;          // затемнення фону, %
    int sort = 1;          // бібліотека (Y): 0 — за назвою, 1 — останній запуск (типово: важливе попереду), 2 — час у грі
    bool haptics = true;
    bool sounds = true;
    bool lockScreen = true;     // екран блокування після ввімкнення і сну (як «Блокування HOME-меню» у стоку)
    bool quickMusic = true;     // вкладки швидкого меню (довге утримання HOME): «Музика» і «Bluetooth»; оверлей читає це сам
    bool quickBt = true;
    bool playingTile = true;    // запущене — перша велика плитка в «Усіх іграх»; false — капсула «Грає» біля аватара
    bool playingLabel = true;   // напис «Грає» на значку запущеного
    bool lastFirst = true;     // останнє відкрите — перше в «Усіх іграх» за будь-якого порядку
    bool kefirLetter = false;   // кнопка Kefir Hub у доці: літера «К» замість кольорового значка
    bool developer = false;
    bool bridgeEnabled = false;
    bool bridgeTrust = false;       // сполучений ПК пише файли, ставить збірки й перезавантажує без згоди на консолі
    // Бібліотека (вона ж головний екран)
    std::string mainTab = "all";    // головна вкладка: all / homebrew / c:<назва колекції>
    bool libHoriz = true;           // прокрутка: горизонтальна (типово — один ряд, як колишній головний) чи вертикальна
    int libRows = 1;                // горизонтально — рядків, 1–3, далі 6 — сітка, 7 — список, 8 — деталі; вертикально 4 — список, 5 — деталі, решта — сітка
    int libSize = 2;                // розмір плиток: 0 — малі, 1 — звичайні, 2 — великі (типово)
    // свій вигляд вкладки (ключ як у mainTab): код = горизонтальна·100 + рядки·10 + розмір; немає запису — як вище
    std::vector<std::pair<std::string,int>> looks;
    std::vector<std::pair<std::string,std::string>> tabBgs;   // свій фон вкладки: ключ вкладки — id фону; немає запису — background
    std::vector<std::string> tabOrder;   // порядок вкладок (ключі як у mainTab); порожньо — звичайний
    std::string user;           // вибраний профіль (hex; після ввімкнення консолі — останній, хто грав)
    std::string updateShown;    // про яку нову версію вже сповістили
    int lang = 0;          // мова оболонки: номер у langs.hpp

    static constexpr const char* kPath = "sdmc:/config/onyxshell/config.ini";

    bool load() {                // false — файлу ще немає
        FILE* f = fopen(kPath, "r");
        if (!f) return false;
        char line[512];
        while (fgets(line, sizeof line, f)) {
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            std::string k = line, v = eq + 1;
            while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
            if (k == "accent") accent = atoi(v.c_str());
            else if (k == "ring") ring = std::clamp(atoi(v.c_str()), 0, 9);
            else if (k == "background") background = v;
            else if (k == "dim") dim = atoi(v.c_str());
            else if (k == "sort") sort = atoi(v.c_str());
            else if (k == "haptics") haptics = v == "1";
            else if (k == "sounds") sounds = v == "1";
            else if (k == "lock") lockScreen = v == "1";
            else if (k == "qmusic") quickMusic = v == "1";
            else if (k == "qbt") quickBt = v == "1";
            else if (k == "playingtile") playingTile = v == "1";
            else if (k == "playinglabel") playingLabel = v == "1";
            else if (k == "lastfirst")lastFirst = v == "1";
            else if (k == "kefirletter") kefirLetter = v == "1";
            else if (k == "developer") developer = v == "1";
            else if (k == "bridge") bridgeEnabled = v == "1";
            else if (k == "bridgetrust") bridgeTrust = v == "1";
            else if (k == "lang") lang = atoi(v.c_str());
            else if (k == "maintab") mainTab = v;
            else if (k == "libhoriz") libHoriz = v == "1";
            else if (k == "librows") libRows = std::clamp(atoi(v.c_str()), 1, 8);
            else if (k == "libsize") libSize = std::clamp(atoi(v.c_str()), 0, 2);
            else if (k == "look") {                       // look=код|вкладка
                const size_t bar = v.find('|');
                if (bar != std::string::npos) looks.push_back({ v.substr(bar + 1), atoi(v.substr(0, bar).c_str()) });
            }
            else if (k == "tabbg") {                      // tabbg=фон|вкладка (у назві файла «|» бути не може)
                const size_t bar = v.find('|');
                if (bar != std::string::npos) tabBgs.push_back({ v.substr(bar + 1), v.substr(0, bar) });
            }
            else if (k == "taborder") tabOrder.push_back(v);   // по рядку на вкладку, зліва направо
            else if (k == "user") user = v;
            else if (k == "updshown") updateShown = v;
        }
        fclose(f);
        return true;
    }

    void save() const {
        mkdir("sdmc:/config", 0777);
        mkdir("sdmc:/config/onyxshell", 0777);
        mkdir("sdmc:/config/onyxshell/backgrounds", 0777);
        FILE* f = fopen(kPath, "w");
        if (!f) return;
        fprintf(f, "ring=%d\n", ring);
        fprintf(f, "accent=%d\nbackground=%s\ndim=%d\nsort=%d\nhaptics=%d\nsounds=%d\nlock=%d\nlang=%d\n", accent, background.c_str(), dim, sort, haptics ? 1 : 0, sounds ? 1 : 0, lockScreen ? 1 : 0, lang);
        fprintf(f, "maintab=%s\nlibhoriz=%d\nlibrows=%d\nlibsize=%d\n", mainTab.c_str(), libHoriz ? 1 : 0, libRows, libSize);
        for (const auto& [tab, code] : looks) fprintf(f, "look=%d|%s\n", code, tab.c_str());
        for (const auto& [tab, id] : tabBgs) fprintf(f, "tabbg=%s|%s\n", id.c_str(), tab.c_str());
        for (const auto& tab : tabOrder) fprintf(f, "taborder=%s\n", tab.c_str());
        fprintf(f, "qmusic=%d\nqbt=%d\nplayingtile=%d\n", quickMusic ? 1 : 0, quickBt ? 1 : 0, playingTile ? 1 : 0);
        fprintf(f, "playinglabel=%d\nlastfirst=%d\nkefirletter=%d\n", playingLabel ? 1 : 0, lastFirst ? 1 : 0, kefirLetter ? 1 : 0);
        if (developer) fprintf(f, "developer=1\n");
        if (developer && bridgeEnabled) fprintf(f, "bridge=1\n");
        if (developer && bridgeTrust) fprintf(f, "bridgetrust=1\n");
        if (!user.empty()) fprintf(f, "user=%s\n", user.c_str());
        if (!updateShown.empty()) fprintf(f, "updshown=%s\n", updateShown.c_str());
        fclose(f);
    }
};
