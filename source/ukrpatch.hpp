#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// Українізатор прошивки (NX-Translation) підміняє тексти однієї зі стандартних мов: консоль і далі каже «російська»
// чи «англійська», хоч на екрані українська. Впізнаємо його за літерою «ї» у файлі перекладу — в інших мов її немає.
namespace ukrpatch {

// Yaz0 → сирі байти; порожньо — не Yaz0 або файл обрізано
inline std::vector<uint8_t> unyaz(const std::vector<uint8_t>& b) {
    if (b.size() < 16 || b[0] != 'Y' || b[1] != 'a' || b[2] != 'z' || b[3] != '0') return {};
    const size_t n = size_t(b[4]) << 24 | b[5] << 16 | b[6] << 8 | b[7];
    if (n > (4u << 20)) return {};
    std::vector<uint8_t> o; o.reserve(n);
    size_t i = 16;
    while (o.size() < n) {
        if (i >= b.size()) return {};
        const uint8_t h = b[i++];
        for (int k = 7; k >= 0 && o.size() < n; k--) {
            if (h >> k & 1) { if (i >= b.size()) return {}; o.push_back(b[i++]); continue; }
            if (i + 1 >= b.size()) return {};
            const size_t back = size_t((b[i] & 15) << 8 | b[i + 1]) + 1; size_t len = b[i] >> 4; i += 2;
            if (len) len += 2; else { if (i >= b.size()) return {}; len = b[i++] + 0x12; }
            if (back > o.size()) return {};
            while (len-- && o.size() < n) o.push_back(o[o.size() - back]);
        }
    }
    return o;
}

// dir — тека мови в romfs системних вікон: EUru, USen, EUen
inline bool installed(const std::string& dir, const std::string& contents = "sdmc:/atmosphere/contents") {
    // common.msbt є в усіх системних вікон; на консолі буває лише частина перекладу, тож годиться будь-яке з них
    for (const char* id : { "010000000000100C", "0100000000001003", "0100000000001008", "0100000000001048" }) {
        FILE* f = fopen((contents + "/" + id + "/romfs/message/" + dir + "/common.msbt.szs").c_str(), "rb");
        if (!f) continue;
        std::vector<uint8_t> b(256 << 10);
        b.resize(fread(b.data(), 1, b.size(), f));
        fclose(f);
        const auto t = unyaz(b);
        int n = 0;
        for (size_t i = 0; i + 1 < t.size(); i += 2) n += t[i] == 0x57 && t[i + 1] == 0x04;   // U+0457 в UTF-16LE
        if (n >= 2) return true;
    }
    return false;
}

}  // namespace ukrpatch
