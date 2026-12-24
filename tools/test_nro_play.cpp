// g++ -std=c++20 -I source tools/test_nro_play.cpp -o /tmp/t && /tmp/t
#include "nro_play.hpp"
#include <cassert>
#include <cstdio>

int main() {
    NroPlay p; bool ch;
    assert(p.settle(500, true, "", ch).empty() && !ch && p.minutes.empty());   // нічого не запускали — чужі хвилини не беремо
    p.settle(500, true, "a", ch);  assert(ch && p.of("a") == 0);
    assert(p.settle(530, true, "", ch) == "a" && ch && p.of("a") == 30);       // повернулись у меню
    p.settle(530, true, "", ch);   assert(!ch && p.of("a") == 30);             // те саме вдруге не додається
    p.settle(540, true, "b", ch);  assert(p.of("a") == 40 && p.of("b") == 0);  // незакрите — попередньому
    p.settle(0, false, "", ch);    assert(!ch && p.of("b") == 0);              // статистика недоступна
    p.settle(0, false, "a", ch);   assert(ch);
    p.settle(545, true, "", ch);   assert(p.of("a") == 45);                    // відлік пережив збій читання
    p.settle(3, true, "", ch);     assert(ch && p.of("a") == 45);              // статистику консолі стерли
    p.settle(10, true, "", ch);    assert(p.of("a") == 52);
    int marks = 0; for (auto& [k, v] : p.minutes) marks += k.starts_with("B ");
    assert(marks == 1);
    puts("ok");
}
