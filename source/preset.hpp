#pragma once
#include "config.hpp"
#include <cstdint>
#include <iterator>

// Файл налаштувань, який можна перенести на іншу картку чи консоль: sd:/config/onyxshell/settings.onyx.
// Спершу текст, як у config.ini (перший рядок — onyxshell=1; рядок можна прибрати — тоді це налаштування не зміниться),
// по рядку photo=байтів|назва на кожен свій фон, рядок «---», а далі самі файли фонів підряд.
// Файл підхоплюється один раз: Config::preset пам'ятає, який уже застосовано (або щойно експортовано з цієї консолі).
namespace preset {

constexpr const char* kPath = "sdmc:/config/onyxshell/settings.onyx";
constexpr const char* kPhotos = "sdmc:/config/onyxshell/backgrounds";
constexpr uint64_t PHOTO_MAX = 34ull << 20;                  // більшого фону меню однаково не покаже (bgprobe::BUDGET)
constexpr size_t TEXT_MAX = 64 << 10;

struct Photo { std::string name; uint64_t size; };

// Назва приходить із чужого файлу: лише ім'я картинки, без шляху
inline bool safeName(const std::string& n) {
    if (n.empty() || n.size() > 200 || n[0] == '.' || n.find_first_of("/\\:*?\"<>|") != std::string::npos) return false;
    const size_t dot = n.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = n.substr(dot);
    for (char& c : ext) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".webp";
}

inline bool fileInfo(const std::string& path, uint64_t& size, uint64_t& time) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return false;
    size = uint64_t(st.st_size); time = uint64_t(st.st_mtime);
    return true;
}

// Текст і час запису: та сама копія, покладена на картку ще раз, — знову новий файл
inline unsigned stampOf(const std::string& text, uint64_t time) {
    unsigned h = 2166136261u;
    for (const char c : text + std::to_string(time)) h = (h ^ uint8_t(c)) * 16777619u;
    return h ? h : 1;                                        // 0 — «нічого не застосовано»
}

inline bool copyBytes(FILE* from, FILE* to, uint64_t n) {
    std::vector<char> buf(128 << 10);
    while (n) {
        const size_t want = size_t(std::min<uint64_t>(n, buf.size()));
        if (fread(buf.data(), 1, want, from) != want || fwrite(buf.data(), 1, want, to) != want) return false;
        n -= want;
    }
    return true;
}

inline bool replaceFile(const std::string& tmp, const std::string& path) {   // на SD rename поверх наявного файлу не працює
    remove(path.c_str());
    return rename(tmp.c_str(), path.c_str()) == 0;
}

// Записати файл; stamp — його позначка для Config::preset. Можна з іншого потоку.
inline bool write(const Config& cfg, unsigned& stamp, const std::string& path = kPath, const std::string& photos = kPhotos) {
    std::string text = "onyxshell=1\n" + cfg.text(false);
    std::vector<Photo> list;
    auto add = [&](const std::string& id) {
        if (id.rfind("file:", 0) != 0) return;
        Photo p{ id.substr(5), 0 };
        for (const auto& q : list) if (q.name == p.name) return;
        uint64_t time;
        if (!safeName(p.name) || !fileInfo(photos + "/" + p.name, p.size, time) || !p.size || p.size > PHOTO_MAX) return;
        text += "photo=" + std::to_string(p.size) + "|" + p.name + "\n";
        list.push_back(std::move(p));
    };
    add(cfg.background);
    for (const auto& [tab, id] : cfg.tabBgs) add(id);
    text += "---\n";

    const std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    for (const auto& p : list) {
        FILE* in = ok ? fopen((photos + "/" + p.name).c_str(), "rb") : nullptr;
        ok = in && copyBytes(in, f, p.size);
        if (in) fclose(in);
    }
    ok = fclose(f) == 0 && ok;
    uint64_t size, time;
    if (!ok || !replaceFile(tmp, path) || !fileInfo(path, size, time)) { remove(tmp.c_str()); return false; }
    stamp = stampOf(text, time);
    return true;
}

// Файл фону з пакета на картку. Однойменний файл користувача не чіпаємо: тоді фон отримує іншу назву (вона ж у name).
inline bool unpackPhoto(FILE* f, long at, Photo& p, const std::string& photos) {
    const size_t dot = p.name.rfind('.');
    const std::string base = p.name.substr(0, dot), ext = p.name.substr(dot);
    uint64_t size, time;
    for (int n = 2; fileInfo(photos + "/" + p.name, size, time); n++) {
        if (size == p.size) return true;                     // цей фон тут уже є
        if (n > 99) return false;
        p.name = base + " (" + std::to_string(n) + ")" + ext;
    }
    const std::string path = photos + "/" + p.name, tmp = path + ".tmp";
    FILE* out = fseek(f, at, SEEK_SET) == 0 ? fopen(tmp.c_str(), "wb") : nullptr;
    if (!out) return false;
    bool ok = copyBytes(f, out, p.size);
    ok = fclose(out) == 0 && ok && rename(tmp.c_str(), path.c_str()) == 0;
    if (!ok) remove(tmp.c_str());
    return ok;
}

enum Result { None, Applied, Incomplete, Failed };           // Incomplete — файл пошкоджено або ще копіюється: спробуємо наступного разу

// Підхопити файл, якщо він є і його ще не застосовували. cfg змінюється лише за Applied (за Failed — тільки cfg.preset).
inline Result read(Config& cfg, const std::string& path = kPath, const std::string& photos = kPhotos) {
    uint64_t size, time;
    if (!fileInfo(path, size, time)) return None;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return None;
    struct Closer { FILE* f; ~Closer() { fclose(f); } } closer{ f };

    std::string text;
    std::vector<std::pair<std::string, std::string>> lines;
    std::vector<Photo> list;
    uint64_t total = 0;
    bool end = false;
    char line[512];
    while (!end && text.size() < TEXT_MAX && fgets(line, sizeof line, f)) {
        text += line;
        std::string k, v;
        if (!strncmp(line, "---", 3)) end = true;
        else if (Config::split(line, k, v)) {
            if (k != "photo") { lines.push_back({ k, v }); continue; }
            const size_t bar = v.find('|');
            Photo p{ bar == std::string::npos ? "" : v.substr(bar + 1), strtoull(v.c_str(), nullptr, 10) };
            if (!safeName(p.name) || !p.size || p.size > PHOTO_MAX) return Incomplete;
            total += p.size;
            list.push_back(std::move(p));
        }
    }
    if (!end || lines.empty() || lines[0].first != "onyxshell") return Incomplete;   // без «---» файл обрізаний
    const unsigned stamp = stampOf(text, time);
    if (stamp == cfg.preset) return None;
    long at = long(text.size());
    if (!list.empty() && uint64_t(at) + total != size) return Incomplete;

    Config next = cfg;
    next.preset = stamp;
    auto has = [&](const char* key) { return std::any_of(lines.begin(), lines.end(), [&](const auto& l) { return l.first == key; }); };
    if (has("look")) next.looks.clear();                     // списки замінюються цілком, а не доповнюються
    if (has("tabbg")) next.tabBgs.clear();
    if (has("taborder")) next.tabOrder.clear();
    for (const auto& [k, v] : lines) if (!Config::personal(k)) next.set(k, v);
    for (auto& p : list) {
        const std::string was = "file:" + p.name;
        if (!unpackPhoto(f, at, p, photos)) { cfg.preset = stamp; return Failed; }
        at += long(p.size);
        if (next.background == was) next.background = "file:" + p.name;
        for (auto& e : next.tabBgs) if (e.second == was) e.second = "file:" + p.name;
    }
    cfg = std::move(next);
    return Applied;
}
}  // namespace preset
