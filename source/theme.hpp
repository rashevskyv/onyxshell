#pragma once
// Колір акценту, спільний для onyxshell і onyxoverlay: оболонка записує поточний (і «Від гри» теж),
// оверлей читає, коли відкривається, — рамка фокуса й підсвітка однакові всюди. Мова — у config.ini (lang=).
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace theme {
inline const char* kPath = "sdmc:/config/onyxshell/theme.ini";
constexpr unsigned WHEEL = 1u << 24;          // до кольору 0xRRGGBB: рамка фокуса — різнокольорове колесо (рядок wheel=1)
inline void writeAccent(unsigned v) {
    if (FILE* f = fopen(kPath, "w")) { fprintf(f, "accent=%06X\n%s", v & 0xFFFFFF, v & WHEEL ? "wheel=1\n" : ""); fclose(f); }
}
inline unsigned readAccent(unsigned fallback) {
    unsigned v = fallback, wheel = 0;
    if (FILE* f = fopen(kPath, "r")) {
        char line[64];
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "accent=", 7)) v = unsigned(strtoul(line + 7, nullptr, 16)) & 0xFFFFFF;
            else if (!strncmp(line, "wheel=1", 7)) wheel = WHEEL;
        }
        fclose(f);
    }
    return v | wheel;
}
}  // namespace theme
