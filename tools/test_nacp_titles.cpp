// Перевірка розпаковки назв NACP (source/nacp_titles.hpp): g++ -std=c++20 -fsanitize=address tools/test_nacp_titles.cpp -lz -o /tmp/test_nacp && /tmp/test_nacp
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../source/nacp_titles.hpp"

using namespace nacptitles;
using Bytes = std::vector<uint8_t>;

static void put(Bytes& t, int i, const char* name) { strcpy((char*)&t[i * ENTRY], name); }
static const char* name(const Bytes& b, int i) { return (const char*)&b[i * ENTRY]; }

static Bytes pack(Bytes t, int cut = 0) {
    Bytes b(BLOCK);
    z_stream z{};
    assert(deflateInit2(&z, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
    z.next_in = t.data(); z.avail_in = uInt(t.size());
    z.next_out = &b[2]; z.avail_out = uInt(BLOCK - 2);
    assert(deflate(&z, Z_FINISH) == Z_STREAM_END);
    const uint16_t size = uint16_t(z.total_out - cut);
    deflateEnd(&z);
    memcpy(b.data(), &size, 2);
    return b;
}

int main() {
    Bytes t(UNPACKED);
    put(t, 0, "Zelda"); put(t, 2, "ゼルダ"); put(t, 14, "塞尔达");
    strcpy((char*)&t[5 * ENTRY + 0x200], "Nintendo");                  // автор без назви — запис вважаємо порожнім
    Bytes b = pack(t);
    assert(unpack(b.data()));
    assert(!strcmp(name(b, 0), "Zelda") && !strcmp(name(b, 2), "ゼルダ") && !strcmp(name(b, 14), "塞尔达"));
    assert(!*name(b, 1) && !b[5 * ENTRY + 0x200]);

    b = pack(t); b[0] = b[1] = 0xFF;                                   // розмір понад межу — читаємо лише сам блок
    assert(unpack(b.data()) && !strcmp(name(b, 0), "Zelda"));

    b = pack(t, 1);                                                    // усі записи є, бракує лише кінця потоку
    assert(unpack(b.data()) && !strcmp(name(b, 0), "Zelda"));

    Bytes high(UNPACKED); put(high, 17, "Zelda PL");                   // назва лише в нових мовах
    b = pack(high);
    assert(unpack(b.data()) && !strcmp(name(b, 0), "Zelda PL"));

    auto fails = [](Bytes x) { const Bytes was = x; return !unpack(x.data()) && x == was; };
    assert(fails(pack(t, 12)));                                         // обірвані дані
    assert(fails(pack(Bytes(UNPACKED))));                              // жодної назви
    assert(fails(Bytes(BLOCK)) && fails(Bytes(BLOCK, 0xFF)));          // не deflate
    puts("ok");
}
