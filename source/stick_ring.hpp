#pragma once
#include <cmath>
#include <cstdint>

// Які ділянки кола вже обійшов стік: 36 бітів по 10°, біт 0 — від «праворуч» проти годинникової стрілки. Перевірка: tools/test_stick_ring.cpp
namespace ring {
constexpr int BINS = 36;
constexpr uint64_t FULL = (1ull << BINS) - 1;                 // коло пройдено
constexpr float REACH = .7f;                                  // ближче до центра — ще не край. Положення рахує старе калібрування, тож не 1

inline int bin(float x, float y) {
    const int b = int(std::floor(std::atan2(y, x) * (BINS / 2) / 3.14159265f));
    return (b + BINS) % BINS;
}

// Рух між двома кадрами: коротшою дугою, щоб швидке обертання не лишало дірок. Понад чверть кола за кадр — лише кінцева точка
inline uint64_t sweep(uint64_t mask, float x0, float y0, float x1, float y1) {
    if (std::hypot(x1, y1) < REACH) return mask;
    const int to = bin(x1, y1);
    mask |= 1ull << to;
    if (std::hypot(x0, y0) < REACH) return mask;
    const int from = bin(x0, y0), d = (to - from + BINS + BINS / 2) % BINS - BINS / 2;
    if (std::abs(d) > BINS / 4) return mask;
    for (int i = from; i != to; i = (i + (d > 0 ? 1 : BINS - 1)) % BINS) mask |= 1ull << i;
    return mask;
}

// Скільки секунд стік уже стоїть на краю в потрібний бік: 0 — праворуч, 1 — вниз, 2 — ліворуч, 3 — вгору (порядок стадій системи).
// Відійшов від краю чи вбік більш ніж на 35° — рахуємо спочатку
inline float hold(float held, float x, float y, int side, float dt) {
    constexpr float X[] = { 1, 0, -1, 0 }, Y[] = { 0, -1, 0, 1 };
    const float along = x * X[side] + y * Y[side], across = std::abs(x * Y[side] - y * X[side]);
    return along >= REACH && across <= along * .7f ? held + dt : 0;
}
}
