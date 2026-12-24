#pragma once
// Час у .nro. Система рахує його лише для «Onyx Box» загалом (без сну й меню HOME), тож приріст від минулого разу
// дістається тому .nro, що в ньому працював. Рядок «B <шлях>» пам'ятає цей .nro і вже враховані хвилини: вимкнення
// консолі посеред гри нічого не губить.
// ponytail: режим аплета не рахується — у нього немає своєї статистики; знадобиться — міряти в park() мінус сон.
#include <cstdint>
#include <string>
#include <unordered_map>

struct NroPlay {
    std::unordered_map<std::string, uint64_t> minutes;

    uint64_t of(const std::string& path) const { const auto it = minutes.find(path); return it == minutes.end() ? 0 : it->second; }

    // total — хвилини Onyx Box; known — статистику прочитано; next — .nro, що стартує (порожньо — той самий).
    // Повертає .nro, що працював досі; changed — є що записати
    std::string settle(uint64_t total, bool known, const std::string& next, bool& changed) {
        std::string path; uint64_t base = total;
        changed = false;
        for (auto it = minutes.begin(); it != minutes.end(); ++it)
            if (it->first.starts_with("B ")) { path = it->first.substr(2); base = it->second; minutes.erase(it); break; }
        if (path.empty() && next.empty()) return "";
        const uint64_t now = known ? total : base;            // не прочитали — лишаємо старий відлік
        if (now > base && !path.empty()) minutes[path] += now - base;
        const std::string& cur = next.empty() ? path : next;
        minutes["B " + cur] = now;
        changed = now != base || cur != path;
        return path;
    }
};
