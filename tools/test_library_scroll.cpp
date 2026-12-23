// Геометрія бібліотеки (source/library_scroll.hpp): g++ -std=c++20 tools/test_library_scroll.cpp -o /tmp/test_library_scroll && /tmp/test_library_scroll
// Гортання вбік: кожна картка екрана цілком видна, нічого не йде вниз за край.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../source/library_scroll.hpp"
using L = ui::LibraryScroll;

int main() {
    for (int k = 0; k < L::NLAYOUTS; k++)
        for (int size = 0; size < 3; size++)
            for (bool side : { false, true }) {
                const int code = L::withSide(L::LAYOUTS[k].side + size, side);
                assert(L::layoutOf(code) == k && code % 10 == size);
                assert((code >= 100) == (side || !L::bothWays(code)));
                L::configure(code / 100 != 0, code / 10 % 10, code % 10);
                assert(L::textCells() == (k >= 4));
                if (!L::horizontal) { assert(L::columns > 0); continue; }
                assert((L::rows == 1) == (k == 0));           // один рядок малює drawLibRow, решту — екранами
                if (L::rows == 1) { for (int n = 0; n < 300; n++) { const L bar(n); assert(bar.pages() >= 1 && (bar.pages() > 1) == (bar.limit > 0)); } continue; }
                const float under = L::textCells() ? 0 : 36;  // назва під вибраною плиткою: центр +24, шрифт 18
                for (int i = 0; i < 300; i++) {
                    const float x = L::cellX(i) - L::pageX(i), y = L::cellY(i);
                    assert(x > L::left - .5f && x + L::cellW < L::right + .5f);
                    assert(y >= L::barBottom + 14 && y + L::cellH + under <= L::bottom + .5f);
                    assert(L::at(L::colOf(i), L::rowOf(i)) == i);
                    const L bar(i + 1);
                    assert(bar.limit == L::pageX(i) && bar.pages() == L::pageOf(i) + 1);
                    assert(std::fabs(bar.pageAt(L::pageX(i)) - L::pageOf(i)) < .01f);
                    assert(bar.visibleIndex(i, bar.limit) == i);
                }
                assert(L::pageW >= L::right - L::left);
                printf("%-14s size %d: %d x %d, tile %.0f\n", L::LAYOUTS[k].name, size, L::pageCols, L::rows, L::tile);
            }
    assert(L::layoutOf(140) == 0 && L::layoutOf(0) == 3 && L::layoutOf(22) == 3);   // старі налаштування: «hbmenu» — один ряд
    puts("ok");
}
