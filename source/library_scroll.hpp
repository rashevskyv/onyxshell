#pragma once
#include <algorithm>
#include <cmath>
#include <iterator>

namespace ui {

// Спільна геометрія сітки бібліотеки для малювання, кнопок, повзунка й сенсорного вводу (1280 × 720).
// Розкладка залежить від налаштувань (configure): вертикальна прокрутка — сітка гортається вниз, «columns» плиток у ряд;
// горизонтальна — «rows» рядків, гортається вбік «екранами»: на екрані плитки йдуть рядками зліва направо, як на домашньому
// екрані телефона, далі — наступний екран праворуч. Назва — лише під вибраною плиткою (в одному рядку — над нею).
struct LibraryScroll {
    static constexpr float top = 96, bottom = 592;       // видима зона сітки: від верхнього рядка (у ньому й вкладки) до доку
    static constexpr float barBottom = 64;              // низ верхнього рядка
    static constexpr float left = 64, right = 1216;      // поля, як у верхнього рядка
    static constexpr float x = 1240, track = bottom - top - 40;
    static inline bool horizontal = false;
    static inline int columns = 6, rows = 1, pageCols = 1;   // pageCols — стовпців на екрані (горизонтальна)
    static inline float tile = 168, gap = 24, step = 216, first = 172;   // step — крок рядка (вертикально) чи стовпця (горизонтально)
    static inline float rowStep = 208, pageW = 1176;    // горизонтально: крок рядка на екрані й відстань між екранами
    static constexpr float rowGrow = 256.f / 216.f;     // один рядок: вибрана більша, як на колишньому головному екрані
    // Вигляди з подробицями (файл, версія, автор), як у Kefir Hub. Клітинка cellW × cellH, у ній зліва значок tile × tile
    // з полем pad і текст.
    enum View { Tiles, List, Details };
    static inline View view = Tiles;
    static inline float cellW = 168, cellH = 168, pad = 0;
    static bool textCells() { return view == List || view == Details; }

    // Розкладки для вибору — одні й ті самі в налаштуваннях і в «Вигляді вкладки». Коди — без розміру: 100 — горизонтально, десятки —
    // nRows. down — гортання вниз (0 — такого немає), side — вбік
    struct Layout { const char* name; int down, side; };
    static constexpr Layout LAYOUTS[] = { { "1 ряд", 0, 110 }, { "2 ряди", 0, 120 }, { "3 ряди", 0, 130 }, { "Сітка", 10, 160 },
                                          { "Список", 40, 170 }, { "Деталі", 50, 180 } };
    static constexpr int NLAYOUTS = int(std::size(LAYOUTS));
    static int layoutOf(int code) {
        code = code / 10 * 10;
        for (int k = 0; k < NLAYOUTS; k++) if (code && (LAYOUTS[k].down == code || LAYOUTS[k].side == code)) return k;
        return code >= 100 ? 0 : 3;                           // вертикальна сітка — з будь-якою кількістю рядків
    }
    static bool bothWays(int code) { return LAYOUTS[layoutOf(code)].down != 0; }
    // той самий розмір і, де можна, той самий напрям — в іншій розкладці; той самий вигляд — в іншому напрямі
    static int withLayout(int code, int k) { return (code >= 100 || !LAYOUTS[k].down ? LAYOUTS[k].side : LAYOUTS[k].down) + code % 10; }
    static int withSide(int code, bool side) { const Layout& l = LAYOUTS[layoutOf(code)]; return (side || !l.down ? l.side : l.down) + code % 10; }

    // nRows: горизонтально 1–3 — рядки, 6 — сітка на всю ширину, 7 — List, 8 — Details; вертикально 4 — List, 5 — Details, решта — сітка
    static void configure(bool horiz, int nRows, int size) {
        horizontal = horiz;
        size = std::clamp(size, 0, 2);
        view = nRows == (horiz ? 7 : 4) ? List : nRows == (horiz ? 8 : 5) ? Details : Tiles;
        pad = 0;
        if (textCells()) {
            static constexpr float listH[3] = { 56, 70, 84 }, icon[3] = { 92, 116, 140 };
            static constexpr int cols[3] = { 4, 3, 2 };
            columns = view == List ? 1 : cols[size]; rows = 0;
            gap = view == List ? 8 : 20;
            pad = view == List ? 8 : 12;
            tile = view == List ? listH[size] - 2 * pad : icon[size];
            cellH = tile + 2 * pad;
            cellW = (right - left - gap * (columns - 1)) / columns;
            step = rowStep = cellH + gap;
            first = top + 14;
            if (horiz) {                                 // стільки рядків, скільки цілком влазить; сусідній екран — повністю за краєм
                const float room = bottom - 8 - first + gap;
                rows = int(room / rowStep); pageCols = columns;
                first += (room - rows * rowStep) / 2;
                step = cellW + gap; pageW = 1280;
            }
            return;
        }
        if (horiz && nRows == 6) {                       // та сама сітка 8 / 6 / 5 у ряд, але не нижча за екран: 3 / 2 / 2 ряди
            static constexpr int cols[3] = { 8, 6, 5 }, lines[3] = { 3, 2, 2 };
            constexpr float from = top + 12, name = 44;  // name — місце під назву вибраної
            pageCols = cols[size]; rows = lines[size]; columns = 0;
            tile = std::min((right - left - 24 * (pageCols - 1)) / pageCols, (bottom - from) / rows - name);
            gap = (right - left - pageCols * tile) / (pageCols - 1);
            step = tile + gap; rowStep = tile + name; pageW = right - left + gap;
            first = from + (bottom - from - rows * rowStep) / 2;
            cellW = cellH = tile;
            return;
        }
        if (!horiz) {                                    // 8 / 6 / 5 у ряд на всю ширину між полями
            static constexpr int cols[3] = { 8, 6, 5 };
            static constexpr float gaps[3] = { 18, 24, 28 };
            columns = cols[size]; rows = 0; gap = gaps[size];
            tile = (right - left - gap * (columns - 1)) / columns;
            step = tile + 44;                              // місце під назву вибраної
            first = top + 18;
        } else {
            rows = nRows > 3 ? 1 : std::max(nRows, 1); columns = 0;   // 4 — прибраний вигляд «hbmenu» зі старих налаштувань: один ряд
            static constexpr float sizes[3][3] = { { 200, 236, 268 }, { 150, 170, 190 }, { 100, 112, 124 } };
            tile = sizes[rows - 1][size];
            gap = rows == 1 ? 28 : 20;
            step = pageW = tile + gap;
            pageCols = rows == 1 ? 1 : int((right - left + gap) / step);
            if (rows > 1) {                                // стовпці — на всю ширину: інакше праворуч видно цілий стовпець сусіднього екрана
                gap = (right - left - pageCols * tile) / (pageCols - 1);
                step = tile + gap; pageW = right - left + gap;
            }
            rowStep = tile + 40;
            // блок рядків — по центру видимої зони; в одному рядку плитка стоїть ближче до низу, назва — над нею
            const float block = rows * rowStep - 40 + 30;
            // один ряд: блок «назва + збільшена вибрана плитка» — рівно посередині між верхнім рядком і доком
            const float rowBlock = tile * rowGrow + 62, rowBottom = (barBottom + bottom) / 2 + rowBlock / 2;
            first = rows == 1 ? rowBottom - tile : barBottom + std::max(14.f, (bottom - barBottom - block) / 2);   // 2–3 ряди — теж рівно між верхнім рядком і доком
        }
        cellW = cellH = tile;
    }
    // позиція картки: лівий верхній кут без прокрутки
    // горизонтальна: екран — pageCols × rows плиток, усередині рядками
    static int perPage() { return pageCols * rows; }
    static int pageOf(int i) { return i / perPage(); }
    static int colOf(int i) { return pageOf(i) * pageCols + i % perPage() % pageCols; }
    static int rowOf(int i) { return i % perPage() / pageCols; }
    static int at(int col, int row) { return col / pageCols * perPage() + row * pageCols + col % pageCols; }   // може бути ≥ count
    static float pageX(int i) { return pageOf(i) * pageW; }      // прокрутка, з якою екран картки стоїть від лівого поля
    static float cellX(int i) { return horizontal ? left + pageX(i) + i % perPage() % pageCols * step : left + (i % columns) * (cellW + gap); }
    static float cellY(int i) { return horizontal ? first + rowOf(i) * rowStep : first + (i / columns) * step; }
    static int lineOf(int i) { return horizontal ? colOf(i) : i / columns; }   // номер стовпця / рядка вздовж прокрутки

    int count;
    float limit, thumb;

    explicit LibraryScroll(int n) : count(n) {
        if (horizontal) {
            if (rows == 1) limit = std::max(0.f, n * step - gap - (right - left) + tile * (rowGrow - 1));   // в одному рядку вибрана ширша
            else limit = n > 0 ? pageX(n - 1) : 0.f;       // останній екран теж стає від лівого поля
        } else {
            const int lines = (n + columns - 1) / columns;
            limit = std::max(0.f, first + lines * step + 10 - bottom);
        }
        thumb = std::max(48.f, track * track / (track + limit));
    }
    // Горизонтально: скільки екранів і на якому з них прокрутка (дробове — між двома). Один рядок їде по плитці, екран у ньому — скільки їх видно
    int pages() const { return rows == 1 ? limit > 0 ? 1 + int(std::ceil(limit / (right - left))) : 1 : count > 0 ? pageOf(count - 1) + 1 : 1; }
    float pageAt(float offset) const { return limit > 0 ? std::clamp(offset / limit, 0.f, 1.f) * (pages() - 1) : 0.f; }
    bool hit(float px, float py) const {
        // Повзунок — лише у вертикальній прокрутці, поза картками і смугою системного жесту (останні 24 px).
        return !horizontal && limit > 0 && std::fabs(px - x) <= 22 && py >= top && py <= top + track;
    }
    float thumbY(float offset) const {
        return limit > 0 ? top + (track - thumb) * std::clamp(offset / limit, 0.f, 1.f) : top;
    }
    float grab(float y, float offset) const {
        const float dy = y - thumbY(offset);
        return dy >= 0 && dy <= thumb ? dy : thumb * .5f;
    }
    float fromTouch(float y, float grip) const {
        if (limit <= 0) return 0;
        return limit * std::clamp((y - top - grip) / (track - thumb), 0.f, 1.f);
    }
    // Яку картку вибрати після свайпа, що зупиниться на offset. Горизонтальна прокрутка сама стає за вибраною карткою, тож
    // вибираємо ту, з якою вона зупиниться найближче; вертикальна лишає фокус у тому самому стовпці на видимій картці.
    int visibleIndex(int index, float offset) const {
        if (count <= 0) return 0;
        if (horizontal) {
            if (rows == 1) {
                const int last = std::min(count - 1, int(std::ceil(limit / step)));   // з нею (і всіма правіше) ряд стоїть у самому кінці
                const int c = std::clamp(int(std::lround(offset / step)), 0, last);
                if (std::fabs(limit - offset) <= std::fabs(c * step - offset)) return std::max(index, last);
                return c;
            }
            const int page = std::clamp(int(std::lround(offset / pageW)), std::max(0, pageOf(index) - 1),
                                        std::min(pageOf(count - 1), pageOf(index) + 1));   // за один свайп — щонайбільше сусідній екран
            return std::min(count - 1, page * perPage() + index % perPage());
        }
        const int lo = std::max(0, int(std::ceil((offset + top + 12 - first) / step)));
        const int hi = std::max(lo, int(std::floor((offset + bottom - 10 - first - step) / step)));
        const int r = std::clamp(index / columns, lo, hi);
        return std::min(count - 1, r * columns + index % columns);
    }
};

} // namespace ui
