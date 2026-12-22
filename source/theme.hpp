#pragma once
// Колір акценту, спільний для onyxshell і onyxoverlay: оболонка записує поточний (і «Від гри» теж),
// оверлей читає, коли відкривається, — рамка фокуса й підсвітка однакові всюди. Мова — у config.ini (lang=).
#include <cstdio>
#include <cstdlib>

namespace theme {
inline const char* kPath = "sdmc:/config/onyxshell/theme.ini";
// ring — колір рамки вибору, −1 — різнокольорова (рядка немає)
inline void write(unsigned rgb, int ring) {
    if (FILE* f = fopen(kPath, "w")) {
        fprintf(f, "accent=%06X\n", rgb & 0xFFFFFF);
        if (ring >= 0) fprintf(f, "ring=%06X\n", unsigned(ring) & 0xFFFFFF);
        fclose(f);
    }
}
inline int readRing() {
    int v = -1;
    if (FILE* f = fopen(kPath, "r")) {
        char line[64]; unsigned c;
        while (fgets(line, sizeof line, f)) if (sscanf(line, "ring=%6x", &c) == 1) v = int(c);
        fclose(f);
    }
    return v;
}
inline unsigned readAccent(unsigned fallback) {
    unsigned v = fallback;
    if (FILE* f = fopen(kPath, "r")) {
        char line[64];
        while (fgets(line, sizeof line, f)) if (line[0] == 'a' && line[6] == '=') v = unsigned(strtoul(line + 7, nullptr, 16));
        fclose(f);
    }
    return v;
}
}  // namespace theme
