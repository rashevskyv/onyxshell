#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
#include <zlib.h>

// Назви програми в NACP нового формату (прошивка 21+, titles_data_format == 1): замість 16 мовних записів — { u16 розмір;
// u8 дані[0x2FFE] }, сирий deflate, у якому 32 записи по 0x300 байт. Встановлена libnx сама його не розпаковує.
// Перевірка: tools/test_nacp_titles.cpp
namespace nacptitles {
constexpr size_t ENTRY = 0x300, BLOCK = 16 * ENTRY, UNPACKED = 32 * ENTRY;

// Розпаковує блок назв на місці у звичайні 16 записів (мови там у тому самому порядку). false — дані биті, блок не змінено.
inline bool unpack(uint8_t* block) {
    uint16_t size = 0;
    memcpy(&size, block, 2);
    std::vector<uint8_t> out(UNPACKED);
    z_stream z{};
    z.next_in = block + 2; z.avail_in = uInt(std::min<size_t>(size, BLOCK - 2));
    z.next_out = out.data(); z.avail_out = uInt(out.size());
    if (inflateInit2(&z, -15) != Z_OK) return false;
    const int rc = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    if (rc != Z_STREAM_END && z.avail_out) return false;               // усі 32 записи є — позначка кінця потоку не обов'язкова
    auto named = [&](size_t i) { return out[i * ENTRY] != 0; };
    size_t first = 0;
    while (first < 32 && !named(first)) first++;
    if (first == 32) return false;
    if (first >= 16) memcpy(out.data(), &out[first * ENTRY], ENTRY);   // назва лише в нових мовах — нехай буде першою
    for (size_t i = 0; i < 16; i++) {
        if (!named(i)) memset(&out[i * ENTRY], 0, ENTRY);              // запис без назви — порожній: libnx візьме інший
        out[i * ENTRY + 0x1FF] = 0;
    }
    memcpy(block, out.data(), BLOCK);
    return true;
}
}
