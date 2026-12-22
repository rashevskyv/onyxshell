#pragma once
#include <cstring>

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

// Рядки мови: переклад, а де його немає — англійський. data[k] — усі рядки мови k + 2 поспіль, кожен закінчується нулем.
inline void load(int lang, const char* const (*en)[2], const char* const* data, const char** out, int n) {
    const char* p = lang >= 2 ? data[lang - 2] : nullptr;
    for (int i = 0; i < n; i++) {
        out[i] = lang == 0 ? en[i][0] : p && *p ? p : en[i][1];
        if (p) p += strlen(p) + 1;
    }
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
