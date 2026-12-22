#pragma once
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// Мови оболонки — ті самі, що в Kefir Hub. Номер у списку записаний у config.ini (lang=…), тож порядок не міняти:
// нові мови лише в кінець. Переклади — i18n/<код>.json, у збірку їх вставляє tools/i18n.py (у тому самому порядку).
namespace langs {
struct Lang { const char *code, *name; };
inline constexpr Lang ALL[] = {
    { "uk", "Українська" }, { "en", "English" }, { "engb", "English (UK)" }, { "be", "Беларуская" }, { "de", "Deutsch" },
    { "es", "Español" }, { "es419", "Español (Latinoamérica)" }, { "et", "Eesti" }, { "fr", "Français" }, { "frca", "Français (Canada)" },
    { "hu", "Magyar" }, { "id", "Bahasa Indonesia" }, { "it", "Italiano" }, { "kk", "Qazaqşa" }, { "lt", "Lietuvių" }, { "lv", "Latviešu" },
    { "nl", "Nederlands" }, { "pl", "Polski" }, { "pt", "Português" }, { "ptbr", "Português (Brasil)" }, { "se", "Svenska" },
    { "tr", "Türkçe" }, { "vi", "Tiếng Việt" }, { "ja", "日本語" }, { "ko", "한국어" }, { "zh", "简体中文" }, { "zhtw", "繁體中文" },
};
inline constexpr int COUNT = sizeof ALL / sizeof *ALL;
inline int clamp(int lang) { return lang >= 0 && lang < COUNT ? lang : 0; }

// Чи ті самі printf-шаблони (%s, %d…) у тому самому порядку: переклад із картки йде у vsnprintf, чужий шаблон — це падіння
inline bool sameFormat(const char* a, const char* b) {
    auto next = [](const char*& s) {
        s = strchr(s, '%');
        if (!s) return std::string();
        const char* from = s++;
        s += strspn(s, "-+ #0123456789.lhzjt*");
        if (*s) s++;
        return std::string(from, s);
    };
    while (a && b) if (next(a) != next(b)) return false;
    return !a && !b;
}

// Правки з JSON того самого вигляду, що й i18n/<код>.json: { "menu": { ключ: переклад }, "overlay": { … } }. Рядки
// розгортаються на місці, тож out вказує в сам buf. overlay — брати й розділ "overlay", він головніший за "menu".
inline void apply(char* buf, bool overlay, const char* const (*en)[2], const char** out, int n) {
    std::vector<bool> own(n);
    std::string section;
    const char* key = nullptr;
    int depth = 0;
    for (char* p = buf; *p;) {
        if (*p == '{') { if (++depth == 2) section = key ? key : ""; key = nullptr; p++; continue; }
        if (*p == '}' || *p == ',') { if (*p == '}') depth--; key = nullptr; p++; continue; }
        if (*p != '"') { p++; continue; }
        char *s = ++p, *w = s;
        auto hex = [&] { unsigned v = 0; for (int i = 0; i < 4 && isxdigit((unsigned char)*p); i++, p++) v = v * 16 + (*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); return v; };
        while (*p && *p != '"') {
            if (*p != '\\') { *w++ = *p++; continue; }
            const char e = *++p;
            if (!e) return;
            p++;
            if (e != 'u') { *w++ = e == 'n' ? '\n' : e == 't' ? ' ' : e; continue; }
            unsigned c = hex();
            if (c >= 0xD800 && c < 0xDC00 && p[0] == '\\' && p[1] == 'u') { p += 2; c = 0x10000 + ((c - 0xD800) << 10) + ((hex() - 0xDC00) & 0x3FF); }
            if (c < 0x80) { if (c) *w++ = char(c); }
            else if (c < 0x800) { *w++ = char(0xC0 | c >> 6); *w++ = char(0x80 | (c & 63)); }
            else if (c < 0x10000) { *w++ = char(0xE0 | c >> 12); *w++ = char(0x80 | (c >> 6 & 63)); *w++ = char(0x80 | (c & 63)); }
            else { *w++ = char(0xF0 | c >> 18); *w++ = char(0x80 | (c >> 12 & 63)); *w++ = char(0x80 | (c >> 6 & 63)); *w++ = char(0x80 | (c & 63)); }
        }
        if (!*p) return;                                     // файл обірвано посеред рядка
        p++; *w = 0;
        if (!key) { key = s; continue; }
        const bool mine = overlay && section == "overlay";
        if (depth == 2 && *s && (mine || section == "menu"))
            for (int i = 0; i < n; i++) if (!strcmp(en[i][0], key)) {
                if ((mine || !own[i]) && sameFormat(en[i][0], s)) { out[i] = s; own[i] = mine; }
                break;
            }
        key = nullptr;
    }
}

// Рядки мови: data[lang] — усі переклади поспіль, кожен закінчується нулем; порожній — рядок із таблиці. Поверх них —
// правки користувача з картки, config/onyxshell/i18n/<код>.json: достатньо самих змінених рядків.
inline void load(int lang, bool overlay, const char* const (*en)[2], const char* const* data, const char** out, int n) {
    const char* p = data[lang];
    for (int i = 0; i < n; i++) {
        out[i] = *p ? p : en[i][lang ? 1 : 0];
        p += strlen(p) + 1;
    }
    static std::string pool[2];                              // попередні рядки ще живі: хтось міг щойно взяти вказівник
    static int cur = 0;
    std::string& buf = pool[cur ^= 1];
    buf.clear();
    FILE* f = fopen((std::string("sdmc:/config/onyxshell/i18n/") + ALL[lang].code + ".json").c_str(), "rb");
    if (!f) return;
    buf.resize(256 * 1024);
    buf.resize(fread(buf.data(), 1, buf.size(), f));
    fclose(f);
    buf.shrink_to_fit();
    apply(buf.data(), overlay, en, out, n);
}

// Системні шрифти з ієрогліфами в порядку пошуку: ті самі знаки в японській і китайській виглядають по-різному.
// Значення — PlSharedFontType: 0 — японський, 1, 2 — спрощений китайський, 3 — традиційний, 4 — корейський.
inline constexpr int CJK_N = 5;
inline const int* cjkOrder(int lang) {
    static constexpr int JA[] = { 0, 1, 2, 3, 4 }, ZH[] = { 1, 2, 3, 0, 4 }, TW[] = { 3, 1, 2, 0, 4 }, KO[] = { 4, 0, 1, 2, 3 };
    const char* c = ALL[clamp(lang)].code;
    return !strcmp(c, "zh") ? ZH : !strcmp(c, "zhtw") ? TW : !strcmp(c, "ko") ? KO : JA;
}
}
