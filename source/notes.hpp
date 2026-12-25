#pragma once
#include <string>
#include <string_view>
#include <vector>

// Новинки з опису релізу на GitHub — короткі рядки для вікна оновлення. Англійські — жирні початки пунктів до «## Install»;
// іншою мовою — пункти в коментарі «<!-- uk … -->», якого на сторінці релізу не видно. Без консольних бібліотек: перевіряється на ПК.
namespace notes {
struct Line { std::string lang, text; };
constexpr size_t kMax = 40;                               // більше у вікні ніхто не гортатиме

// Рядок JSON за ключем body: з екрануванням \n, \" і \uXXXX. Лапки всередині тексту завжди екрановані, тож ключ не сплутати
inline std::string body(const std::string& json) {
    size_t p = json.find("\"body\"");
    if (p == std::string::npos) return "";
    p = json.find_first_not_of(" \n\r\t:", p + 6);
    if (p == std::string::npos || json[p] != '"') return "";   // null — опису немає
    const auto hex = [&](size_t at) {
        unsigned v = 0;
        for (size_t i = at; i < at + 4; i++) {
            const char c = i < json.size() ? json[i] : '0';
            v = v * 16 + unsigned(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0');
        }
        return v;
    };
    std::string out;
    for (++p; p < json.size() && json[p] != '"'; p++) {
        if (json[p] != '\\') { out += json[p]; continue; }
        if (++p >= json.size()) break;
        const char c = json[p];
        if (c == 'n') out += '\n';
        else if (c == 't') out += ' ';
        else if (c == 'u') {
            unsigned u = hex(p + 1); p += 4;
            if (u >= 0xD800 && u < 0xDC00 && json.compare(p + 1, 2, "\\u") == 0) { u = 0x10000 + ((u - 0xD800) << 10) + ((hex(p + 3) - 0xDC00) & 0x3FF); p += 6; }
            if (u < 0x80) out += char(u);
            else if (u < 0x800) { out += char(0xC0 | u >> 6); out += char(0x80 | (u & 63)); }
            else if (u < 0x10000) { out += char(0xE0 | u >> 12); out += char(0x80 | (u >> 6 & 63)); out += char(0x80 | (u & 63)); }
            else { out += char(0xF0 | (u >> 18 & 7)); out += char(0x80 | (u >> 12 & 63)); out += char(0x80 | (u >> 6 & 63)); out += char(0x80 | (u & 63)); }
        }
        else if (c != 'r' && c != 'b' && c != 'f') out += c;
    }
    return out;
}

// Пункт без розмітки: лише жирний початок, а коли це тільки «Fix:» чи жирного немає — весь
inline std::string title(std::string s) {
    if (s.rfind("**", 0) == 0)
        if (const size_t e = s.find("**", 2); e != std::string::npos && e > 2 && s[e - 1] != ':') s = s.substr(2, e - 2);
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '`' || s.compare(i, 2, "**") == 0) { i += s[i] == '*'; continue; }
        if (s[i] == '[')                                  // [текст](адреса) → текст
            if (const size_t m = s.find("](", i), e = m == std::string::npos ? m : s.find(')', m); e != std::string::npos) { out += title(s.substr(i + 1, m - i - 1)); i = e; continue; }
        out += s[i];
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    return out;
}

inline std::vector<Line> parse(std::string_view text) {
    std::vector<Line> out;
    std::string lang = "en";
    bool done = false;                                    // англійські пункти скінчились (далі — як встановити)
    for (size_t i = 0; i < text.size() && out.size() < kMax * 2;) {
        const size_t e = std::min(text.find('\n', i), text.size());
        std::string l(text.substr(i, e - i));
        i = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.rfind("<!--", 0) == 0) { const size_t b = l.find_first_not_of(' ', 4); lang = b == std::string::npos ? "" : l.substr(b, l.find(' ', b) - b); if (l.find("-->") != std::string::npos) lang = "en"; }
        else if (l == "-->") lang = "en";
        else if (l.rfind("## Install", 0) == 0) done = true;
        else if (l.rfind("- ", 0) == 0 && !lang.empty() && !(done && lang == "en"))
            if (auto t = title(l.substr(2)); !t.empty()) out.push_back({ lang, std::move(t) });
    }
    return out;
}
}
