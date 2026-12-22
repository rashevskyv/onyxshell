#pragma once
#include <string>
#include "langs.hpp"

// Мова інтерфейсу. Ключ — сам український рядок: T("Назад") повертає його переклад для вибраної мови.
namespace i18n {
    constexpr int Count = langs::COUNT;
    void set(int lang);
    int  get();
    const char* tr(const char* uk);                       // невідомий рядок повертається як є
    std::string fmt(const char* uk, ...);                 // переклад шаблону + printf
    const char* name(int lang);                           // назва мови її ж мовою
}

#define T(s) i18n::tr(s)
