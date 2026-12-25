#pragma once
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <switch.h>

// Журнали лише дописуються. Раз на старті консолі завеликий стає попереднім (.old.log), а старіший за нього зникає,
// тож на картці щонайбільше близько двох меж на журнал і завжди є історія про останні запуски.
inline void rotateLog(const char* name) {
    constexpr long LIMIT = 512 * 1024;
    const std::string base = std::string("sdmc:/config/onyxshell/") + name, now = base + ".log", old = base + ".old.log";
    struct stat st;
    if (stat(now.c_str(), &st) != 0 || st.st_size < LIMIT) return;
    remove(old.c_str());
    rename(now.c_str(), old.c_str());
}

// Рядок у shell.log. Ядро й меню — один процес: файл, відкритий на запис, удруге не відкривається, тож без черги
// рядок, що прийшов водночас з іншим, просто губився.
inline void logLine(const char* who, const char* fmt, va_list ap) {
    static std::mutex mx;
    std::lock_guard<std::mutex> lock(mx);
    FILE* f = fopen("sdmc:/config/onyxshell/shell.log", "a");
    if (!f) return;
    fprintf(f, "[%8lu] %s", (unsigned long)(armTicksToNs(armGetSystemTick()) / 1000000ULL), who);
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    fclose(f);
}
