// Кільце калібрування стіка (source/stick_ring.hpp): g++ -std=c++20 tools/test_stick_ring.cpp -o /tmp/test_stick_ring && /tmp/test_stick_ring
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "../source/stick_ring.hpp"

int main() {
    using namespace ring;
    constexpr uint64_t ALL = (1ull << BINS) - 1;
    auto at = [](float deg, float r = 1) { struct P { float x, y; }; return P{ r * std::cos(deg * 3.14159265f / 180), r * std::sin(deg * 3.14159265f / 180) }; };
    auto go = [&](uint64_t m, float a, float b, float ra = 1, float rb = 1) { const auto p = at(a, ra), q = at(b, rb); return sweep(m, p.x, p.y, q.x, q.y); };
    assert(bin(1, .01f) == 0 && bin(1, -.01f) == BINS - 1 && bin(.01f, 1) == 8 && bin(-1, .01f) == 17 && bin(-1, -.01f) == 18);
    assert(go(0, 5, 5, 0, .5f) == 0);                         // біля центра — нічого
    assert(go(0, 5, 5, 0, 1) == 1);                           // з центра до краю — одна ділянка
    assert(go(0, 5, 35) == 0b1111 && go(0, 35, 5) == 0b1111); // обидва напрямки
    assert(go(0, 355, 15) == (1ull << 35 | 0b11));            // через нуль
    assert(go(0, 15, 355) == (1ull << 35 | 0b11));
    assert(go(0, 5, 185) == 1ull << 18);                      // стрибок через центр не зафарбовує півкола
    for (int step : { 7, -7, 40, -40 }) {                     // повне коло за будь-якої швидкості й напрямку — без дірок
        uint64_t m = 0;
        for (int a = 0; std::abs(a) <= 400; a += step) m = go(m, a, a + step);
        assert(m == ALL);
    }
    puts("ok");
}
