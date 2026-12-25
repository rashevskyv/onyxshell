#pragma once
#include "app.hpp"
#include "icons.hpp"

namespace ui {
// Векторні значки (source/icons.hpp — ті самі, що в onyxoverlay) через nanovg.
struct NvgPen : icons::Pen {
    NVGcolor c;
    explicit NvgPen(Color col) : c(nvgRGBA(col.r, col.g, col.b, col.a)) {}
    void stroke(float w, int cap) { nvgStrokeWidth(vg, w); nvgStrokeColor(vg, c); nvgLineCap(vg, cap); nvgLineJoin(vg, NVG_ROUND); nvgStroke(vg); nvgLineCap(vg, NVG_BUTT); nvgLineJoin(vg, NVG_MITER); }
    void poly(const float* xy, int n, float w, bool closed) override {
        nvgBeginPath(vg); nvgMoveTo(vg, xy[0], xy[1]);
        for (int i = 1; i < n; i++) nvgLineTo(vg, xy[2 * i], xy[2 * i + 1]);
        if (closed) nvgClosePath(vg);
        stroke(w, NVG_ROUND);
    }
    void arc(float cx, float cy, float r, float a0, float a1, float w) override {
        nvgBeginPath(vg);
        if (a1 - a0 >= 2 * NVG_PI - 1e-3f) nvgCircle(vg, cx, cy, r); else nvgArc(vg, cx, cy, r, a0, a1, NVG_CW);
        stroke(w, NVG_ROUND);
    }
    void dot(float cx, float cy, float r) override { nvgBeginPath(vg); nvgCircle(vg, cx, cy, r); nvgFillColor(vg, c); nvgFill(vg); }
    void bar(float x0, float y0, float x1, float y1, float w) override { nvgBeginPath(vg); nvgMoveTo(vg, x0, y0); nvgLineTo(vg, x1, y1); stroke(w, NVG_BUTT); }
    void fill(const float* xy, int n) override {
        nvgBeginPath(vg); nvgMoveTo(vg, xy[0], xy[1]);
        for (int i = 1; i < n; i++) nvgLineTo(vg, xy[2 * i], xy[2 * i + 1]);
        nvgClosePath(vg); nvgFillColor(vg, c); nvgFill(vg);
    }
    void fillPaths(const float* xy, const int* counts, const bool* hole, int nc) override {
        nvgBeginPath(vg);
        for (int k = 0, o = 0; k < nc; o += counts[k], k++) {
            nvgMoveTo(vg, xy[2 * o], xy[2 * o + 1]);
            for (int i = 1; i < counts[k]; i++) nvgLineTo(vg, xy[2 * (o + i)], xy[2 * (o + i) + 1]);
            nvgClosePath(vg); nvgPathWinding(vg, hole[k] ? NVG_HOLE : NVG_SOLID);
        }
        nvgFillColor(vg, c); nvgFill(vg);
    }
};
}
