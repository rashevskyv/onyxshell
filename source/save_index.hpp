#pragma once
// Облік своїх копій збережень: sdmc:/config/onyxshell/saves.txt. Лише те, що записано тут, оболонка може прибрати сама:
// немає файлу — нічого не видаляється. Без libnx, щоб перевіряти на ПК.
//   c <гра> <профіль> <позначка збереження> <остання копія>
//   a|m <гра> <профіль> <файл>     a — автокопія, m — зроблена вручну
//   p <гра>                        запускали, копію ще не зроблено
//   x <гра>                        без автокопій
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace saveindex {

struct Last { uint64_t commit; std::string path; };
struct File { std::string key, path; bool automatic; };      // key — «гра профіль», обидва шістнадцятковими

struct Index {
    std::map<std::string, Last> last;
    std::vector<File> files;
    std::set<uint64_t> due, off;
};

inline std::string hex(uint64_t v) { char b[17]; snprintf(b, sizeof b, "%016llx", (unsigned long long)v); return b; }
inline std::string key(uint64_t game, uint64_t user0, uint64_t user1) { return hex(game) + " " + hex(user0) + hex(user1); }

// «<TITLEID>_<тип>_<РРРРММДДггххсс>_<номер>.zip» — так називають копії Onyx Shell, Kefir Hub і DBI
struct Name { uint64_t game = 0; char type = 0; std::string date; explicit operator bool() const { return game != 0; } };
inline Name parseName(const std::string& path) {
    const std::string n = path.substr(path.rfind('/') + 1);
    auto digits = [&](size_t from, size_t to) { for (size_t i = from; i < to; i++) if (n[i] < '0' || n[i] > '9') return false; return to > from; };
    if (n.size() < 39 || n[16] != '_' || n[18] != '_' || n[33] != '_' || n.compare(n.size() - 4, 4, ".zip")) return {};
    if (n.find_first_not_of("0123456789abcdefABCDEF") != 16 || !digits(19, 33) || !digits(34, n.size() - 4)) return {};
    if (std::string("ABDTC").find(n[17]) == std::string::npos) return {};
    return { strtoull(n.substr(0, 16).c_str(), nullptr, 16), n[17], n.substr(19, 14) };
}

inline Index parse(const std::string& text) {
    Index out;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) break;                 // недописаний рядок — не рядок
        std::string l = text.substr(at, end - at);
        at = end + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.size() < 18 || l[1] != ' ') continue;
        const uint64_t game = strtoull(l.substr(2, 16).c_str(), nullptr, 16);
        if (!game) continue;
        if (l[0] == 'p') out.due.insert(game);
        else if (l[0] == 'x') out.off.insert(game);
        else if (l.size() > 52 && l[18] == ' ' && l[51] == ' ') {
            const std::string k = l.substr(2, 49), rest = l.substr(52);
            if (l[0] == 'c') { if (rest.size() > 17 && rest[16] == ' ') out.last[k] = { strtoull(rest.substr(0, 16).c_str(), nullptr, 16), rest.substr(17) }; }
            else if ((l[0] == 'a' || l[0] == 'm') && parseName(rest).game == game) out.files.push_back({ k, rest, l[0] == 'a' });
        }
    }
    return out;
}

inline std::string format(const Index& x) {
    std::string s;
    for (const auto& [k, l] : x.last) s += "c " + k + " " + hex(l.commit) + " " + l.path + "\n";
    for (const auto& f : x.files) s += std::string(f.automatic ? "a " : "m ") + f.key + " " + f.path + "\n";
    for (const uint64_t g : x.due) s += "p " + hex(g) + "\n";
    for (const uint64_t g : x.off) s += "x " + hex(g) + "\n";
    return s;
}

// Зайві автокопії одного збереження: на день — остання, і лише `days` останніх днів, коли грали. Ручні не чіпаємо.
inline std::vector<std::string> expired(const Index& x, const std::string& k, int days) {
    std::vector<std::pair<std::string, std::string>> mine;   // час — файл, від найновішого
    for (const auto& f : x.files) if (f.automatic && f.key == k) mine.push_back({ parseName(f.path).date, f.path });
    std::sort(mine.rbegin(), mine.rend());
    std::vector<std::string> out;
    std::string day;
    int kept = 0;
    for (const auto& [date, path] : mine) {
        const std::string d = date.substr(0, 8);
        if (d != day && kept < std::max(1, days)) { day = d; kept++; }
        else out.push_back(path);
    }
    return out;
}

inline void forget(Index& x, const std::string& path) {
    std::erase_if(x.files, [&](const File& f) { return f.path == path; });
    std::erase_if(x.last, [&](const auto& l) { return l.second.path == path; });
}

} // namespace saveindex
