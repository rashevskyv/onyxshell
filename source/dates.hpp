#pragma once
#include <string>

// Дата словами — однаково в меню й на екрані блокування, який після сну показує onyxoverlay. tr — переклад рядка (T)
namespace dates {
template <class Tr> std::string line(Tr tr, int wday, int month, int day) {   // wday: 0 — неділя, −1 — без дня тижня; month: 1–12
    static const char* WD[7] = { "Неділя", "Понеділок", "Вівторок", "Середа", "Четвер", "П'ятниця", "Субота" };
    static const char* MO[12] = { "січня", "лютого", "березня", "квітня", "травня", "червня", "липня", "серпня", "вересня", "жовтня", "листопада", "грудня" };
    std::string out;
    for (const char* p = tr(wday < 0 ? "{d} {m}" : "{w}, {d} {m}"); *p; p++) {   // порядок слів у кожній мові свій
        if (*p != '{') { out += *p; continue; }
        const char k = p[1];
        out += k == 'w' ? std::string(tr(WD[(wday + 7) % 7])) : k == 'm' ? std::string(tr(MO[(month + 11) % 12])) : std::to_string(day);
        p += 2;
    }
    return out;
}
}
