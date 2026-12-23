// The filled tool icons: grey and blue solids seen at an angle, with small orange, green and red marks.
// All of them are drawn here on a 24x24 grid, so they stay sharp at every UI size.
// Icons that are not in this file fall back to the line drawings in Ui.cpp.

#include "Ui.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace ui {

namespace {
using Pts = std::vector<Vector2>;

// Draws on the 24x24 grid. Disabled icons (off) turn into dim greys.
struct Brush {
    Rectangle r;    // the 24x24 grid on screen
    float     s;    // size of one grid unit
    bool      off;
    Color tone(unsigned v) const {
        Color c = {(unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v, 255};
        if (off) { float grey = (c.r * 3 + c.g * 6 + c.b) / 10.0f; unsigned char g = (unsigned char)(theme.dark ? grey * 0.28f + 58 : grey * 0.25f + 165); c = {g, g, g, 255}; }
        return c;
    }
    Color grey() const { return tone(0xc3c7cc); } Color greyTop() const { return tone(0xeceef0); } Color greySide() const { return tone(0x8b9198); }
    Color blue() const { return tone(0x4aa3e4); } Color blueTop() const { return tone(0x8fd0ff); } Color blueSide() const { return tone(0x2478b8); }
    Color edge() const { return tone(0x17191c); }
    Color orange() const { return tone(0xf5a623); } Color green() const { return tone(0x35c26a); } Color red() const { return tone(0xe5483b); }
    Vector2 p(float x, float y) const { return {r.x + x * s, r.y + y * s}; }
    void fill(const Pts& v, Color c) const {
        for (size_t i = 1; i + 1 < v.size(); i++) {
            Vector2 a = p(v[0].x, v[0].y), b = p(v[i].x, v[i].y), d = p(v[i + 1].x, v[i + 1].y);
            DrawTriangle(a, b, d, c); DrawTriangle(a, d, b, c);
        }
    }
    void stroke(const Pts& v, Color c, float w = 1.0f, bool closed = false) const {
        for (size_t i = 0; i + (closed ? 0 : 1) < v.size(); i++) {
            Vector2 a = p(v[i].x, v[i].y), b = p(v[(i + 1) % v.size()].x, v[(i + 1) % v.size()].y);
            DrawLineEx(a, b, std::max(1.0f, w * s), c);
        }
        if (w > 1.2f) for (size_t i = closed ? 0 : 1; i + (closed ? 0 : 1) < v.size(); i++) DrawCircleV(p(v[i].x, v[i].y), w * s / 2, c);
    }
    void box(float x, float y, float w, float h, float d, bool isBlue) const {
        fill({{x, y}, {x + d, y - d}, {x + w + d, y - d}, {x + w, y}}, isBlue ? blueTop() : greyTop());
        fill({{x + w, y}, {x + w + d, y - d}, {x + w + d, y + h - d}, {x + w, y + h}}, isBlue ? blueSide() : greySide());
        fill({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}, isBlue ? blue() : grey());
        stroke({{x, y}, {x + d, y - d}, {x + w + d, y - d}, {x + w + d, y + h - d}, {x + w, y + h}, {x, y + h}}, edge(), 0.7f, true);
        stroke({{x, y}, {x + w, y}, {x + w + d, y - d}}, edge(), 0.5f);
        stroke({{x + w, y}, {x + w, y + h}}, edge(), 0.5f);
    }
    void ring(float x, float y, float a, float b, float t0, float t1, Color c) const { DrawRing(p(x, y), a * s, b * s, t0, t1, 40, c); }
    void dot(float x, float y, float q, Color c) const { DrawCircleV(p(x, y), q * s, c); }
    void square(float x, float y, Color c, float q = 1.7f) const { DrawRectangleV(p(x - q, y - q), {2 * q * s, 2 * q * s}, c); }
    void arrow(float x0, float y0, float x1, float y1, Color c, float w = 1.5f, float h = 4) const {
        float dx = x1 - x0, dy = y1 - y0, l = std::sqrt(dx * dx + dy * dy); dx /= l; dy /= l;
        stroke({{x0, y0}, {x1 - dx * h * 0.7f, y1 - dy * h * 0.7f}}, c, w);
        fill({{x1, y1}, {x1 - dx * h - dy * h * 0.6f, y1 - dy * h + dx * h * 0.6f}, {x1 - dx * h + dy * h * 0.6f, y1 - dy * h - dx * h * 0.6f}}, c);
    }
    Pts arcPts(float x, float y, float q, float t0, float t1, int n = 14) const {
        Pts v; for (int i = 0; i <= n; i++) { float a = (t0 + (t1 - t0) * i / n) * DEG2RAD; v.push_back({x + q * std::cos(a), y + q * std::sin(a)}); } return v;
    }
};
}  // namespace

bool filledIcon(Icon which, Rectangle r, Color ink) {
    float s = std::min(r.width, r.height) / 24.0f;
    bool off = ink.r == col::faint.r && ink.g == col::faint.g && ink.b == col::faint.b;
    Brush f{{r.x + (r.width - 24 * s) / 2, r.y + (r.height - 24 * s) / 2, 24 * s, 24 * s}, s, off};
    switch (which) {
    case Icon::Bulb: {
        Color glass = f.tone(theme.dark ? 0xffd25a : 0xf2b21c);
        f.dot(12, 9.5f, 7.4f, glass); f.fill({{6.8f, 14}, {17.2f, 14}, {15.4f, 17.6f}, {8.6f, 17.6f}}, glass);
        f.fill({{8.8f, 18.6f}, {15.2f, 18.6f}, {14, 23}, {10, 23}}, f.grey()); f.stroke({{8.8f, 20.6f}, {15, 20.6f}}, f.edge(), 0.8f);
        return true;
    }
    case Icon::New:
        f.fill({{5, 2}, {14, 2}, {14, 8}, {19, 8}, {19, 22}, {5, 22}}, ink); f.fill({{5, 8}, {19, 8}, {19, 22}, {5, 22}}, ink);
        f.fill({{15.2f, 2.2f}, {15.2f, 6.8f}, {19, 6.8f}}, ink); return true;
    case Icon::Open:
        f.fill({{2, 5}, {9, 5}, {11, 8}, {19, 8}, {19, 19}, {2, 19}}, ink);
        f.fill({{6, 10.5f}, {23, 10.5f}, {19, 20}, {2, 20}}, ink); f.stroke({{2.6f, 19}, {6, 10}, {20, 10}}, col::appBar, 1.1f);
        return true;
    case Icon::Folder:
        f.fill({{2, 5}, {9, 5}, {11, 8}, {2, 8}}, f.greySide()); f.fill({{2, 8}, {22, 8}, {22, 20}, {2, 20}}, f.grey());
        return true;
    case Icon::Save:
        f.fill({{3, 3}, {18, 3}, {21, 6}, {21, 21}, {3, 21}}, ink); f.fill({{8, 3}, {16, 3}, {16, 9}, {8, 9}}, col::appBar);
        f.fill({{12.5f, 4}, {14.5f, 4}, {14.5f, 8}, {12.5f, 8}}, ink);
        f.fill({{6.5f, 13}, {17.5f, 13}, {17.5f, 21}, {6.5f, 21}}, col::appBar); f.stroke({{8.5f, 16}, {15.5f, 16}}, ink, 1.2f);
        f.stroke({{8.5f, 18.7f}, {15.5f, 18.7f}}, ink, 1.2f); return true;
    case Icon::Body: f.box(3, 9, 12, 12, 5, false); return true;
    case Icon::Sketch: {
        Color g = f.tone(0xb9bec5);
        f.stroke({{3, 3}, {20, 3}}, g, 0.9f); f.stroke({{3, 3}, {3, 20}}, g, 0.9f); f.stroke({{20, 3}, {20, 12}}, g, 0.9f); f.stroke({{3, 20}, {12, 20}}, g, 0.9f);
        for (auto v : Pts{{3, 3}, {20, 3}, {3, 20}}) f.square(v.x, v.y, f.greyTop(), 1.5f);
        Pts a = f.arcPts(7, 7, 9, 0, 90); f.stroke({{16, 7}, {7, 7}, {7, 16}}, f.blue(), 1.5f); f.stroke(a, f.blue(), 1.5f);
        f.stroke({{18, 12.5f}, {18, 23.5f}}, f.green(), 3); f.stroke({{12.5f, 18}, {23.5f, 18}}, f.green(), 3); return true; }
    case Icon::Extrude:
        f.box(2, 18.5f, 12, 3.5f, 4.5f, false); f.box(2, 7, 12, 11.5f, 4.5f, true); f.arrow(21.5f, 20, 21.5f, 3, ink); return true;
    case Icon::PressPull:
        f.box(1, 8, 5, 13, 4, false); f.box(7.5f, 8, 5, 13, 4, true); f.arrow(16, 13, 23.5f, 13, ink); return true;
    case Icon::Revolve:
        f.ring(11, 25, 13, 17, 222, 322, f.blueTop()); f.ring(11, 26, 8, 15, 222, 322, f.blue()); f.ring(11, 26, 6.6f, 8, 222, 322, f.blueSide());
        f.fill({{17.2f, 20.8f}, {22.6f, 16.4f}, {24, 14.2f}, {18.6f, 18}}, f.greyTop()); f.stroke({{17.2f, 20.8f}, {22.6f, 16.4f}, {24, 14.2f}, {18.6f, 18}}, f.edge(), 0.7f, true);
        f.stroke(f.arcPts(11, 21, 15.5f, 243, 305), ink, 1.4f); f.arrow(5.5f, 6.6f, 1.6f, 9.4f, ink, 1.4f); return true;
    case Icon::Loft:
        f.fill({{2, 20}, {15, 20}, {22, 15}, {9, 15}}, f.greyTop()); f.fill({{2, 20}, {15, 20}, {15, 22.5f}, {2, 22.5f}}, f.grey()); f.fill({{15, 20}, {22, 15}, {22, 17.5f}, {15, 22.5f}}, f.greySide());
        f.fill({{4, 19.5f}, {14.5f, 19.5f}, {13, 6}, {7.5f, 5}}, f.blue()); f.fill({{14.5f, 19.5f}, {20, 15.5f}, {16.8f, 5}, {13, 6}}, f.blueSide());
        DrawEllipseV(f.p(12.2f, 4.8f), 4.9f * s, 2.6f * s, f.blueTop()); return true;
    case Icon::Sweep:
        f.ring(21, 22, 9, 17, 180, 262, f.blue()); f.ring(21, 22, 14.5f, 17, 180, 262, f.blueTop());
        f.ring(21, 22, 9, 11, 180, 262, f.blueSide()); DrawEllipseV(f.p(19.4f, 9), 2.4f * s, 4.2f * s, f.greyTop());
        DrawEllipseLinesV(f.p(19.4f, 9), 2.4f * s, 4.2f * s, f.edge()); f.stroke({{4, 21.8f}, {12, 21.8f}}, f.blueSide(), 0.8f);
        return true;
    case Icon::Thread:
        f.fill({{4, 5}, {7, 2}, {20, 2}, {17, 5}}, f.greyTop()); f.fill({{4, 5}, {17, 5}, {17, 9}, {4, 9}}, f.grey());
        f.fill({{17, 5}, {20, 2}, {20, 6}, {17, 9}}, f.greySide());
        f.fill({{6.5f, 9}, {14.5f, 9}, {14.5f, 22}, {6.5f, 22}}, f.blue()); f.fill({{12, 9}, {14.5f, 9}, {14.5f, 22}, {12, 22}}, f.blueSide());
        for (int i = 0; i < 4; i++) f.stroke({{5.7f, 13.0f + i * 3}, {15.3f, 11.0f + i * 3}}, f.blueTop(), 1.1f);
        return true;
    case Icon::Hole:
        f.box(2, 8, 14, 14, 5, false); f.dot(9, 15, 5, f.edge()); f.dot(9, 15, 4.3f, f.blueSide());
        f.ring(9, 15, 0, 4.3f, 60, 240, f.blue()); f.dot(10.8f, 13.4f, 2.7f, f.blueTop()); return true;
    case Icon::Pattern: { Color g = f.tone(0xb9bec5); f.stroke({{5, 5}, {19, 5}}, g, 0.9f); f.stroke({{5, 19}, {19, 19}}, g, 0.9f); f.stroke({{5, 5}, {5, 19}}, g, 0.9f);
        f.square(5, 5, f.greyTop(), 3); f.square(19, 5, f.blue(), 3); f.square(5, 19, f.blue(), 3); f.square(19, 19, f.blue(), 3); return true; }
    case Icon::Mirror:
        f.fill({{1.5f, 20}, {9.5f, 20}, {9.5f, 5}}, f.grey()); f.fill({{22.5f, 20}, {14.5f, 20}, {14.5f, 5}}, f.blue());
        for (int i = 0; i < 5; i++) f.stroke({{12, 1.5f + i * 4.6f}, {12, 4.1f + i * 4.6f}}, f.orange(), 1.3f);
        return true;
    case Icon::Mesh: { Color a = f.tone(0xb58cf0), b = f.tone(0x8f5fd8), d = f.tone(0xd9c2ff), e = f.tone(0x6d3fb5);
        f.fill({{12, 2}, {3, 8}, {12, 10}}, d); f.fill({{12, 2}, {21, 8}, {12, 10}}, a); f.fill({{3, 8}, {12, 10}, {5, 19}}, a); f.fill({{21, 8}, {12, 10}, {19, 19}}, b); f.fill({{12, 10}, {5, 19}, {19, 19}}, b); f.fill({{5, 19}, {19, 19}, {12, 23}}, e);
        f.stroke({{12, 2}, {3, 8}, {5, 19}, {12, 23}, {19, 19}, {21, 8}}, f.edge(), 0.6f, true); f.stroke({{3, 8}, {12, 10}, {21, 8}}, f.edge(), 0.5f); f.stroke({{5, 19}, {12, 10}, {19, 19}, {5, 19}}, f.edge(), 0.5f); f.stroke({{12, 2}, {12, 10}}, f.edge(), 0.5f); return true; }
    case Icon::Fillet: case Icon::Chamfer: {
        Pts a = which == Icon::Fillet ? f.arcPts(8, 17, 9, 270, 360) : Pts{{9, 8}, {17, 16}};
        f.fill({{2, 8}, {a[0].x, 8}, {a[0].x + 5, 3}, {7, 3}}, f.greyTop()); float ey = a.back().y;
        f.fill({{17, ey}, {22, ey - 5}, {22, 17}, {17, 22}}, f.greySide());
        Pts front = {{2, 22}, {2, 8}}; for (auto v : a) front.push_back(v); front.push_back({17, 22}); f.fill(front, f.grey()); f.stroke(front, f.edge(), 0.6f, true);
        for (size_t i = 0; i + 1 < a.size(); i++) f.fill({a[i], {a[i].x + 5, a[i].y - 5}, {a[i + 1].x + 5, a[i + 1].y - 5}, a[i + 1]}, i * 2 < a.size() && a.size() > 2 ? f.blueTop() : f.blue());
        return true; }
    case Icon::Shell:
        f.box(2, 8, 14, 14, 5, false); f.fill({{5, 11}, {13, 11}, {13, 19}, {5, 19}}, f.blueSide());
        f.fill({{5, 19}, {13, 19}, {13, 15.5f}, {8.5f, 15.5f}}, f.blueTop());
        f.fill({{8.5f, 11}, {13, 11}, {13, 15.5f}, {8.5f, 15.5f}}, f.blue());
        f.stroke({{5, 11}, {13, 11}, {13, 19}, {5, 19}}, f.edge(), 0.6f, true); return true;
    case Icon::Move:
        f.arrow(12, 12, 12, 1, ink, 1.9f, 5); f.arrow(12, 12, 12, 23, ink, 1.9f, 5); f.arrow(12, 12, 1, 12, ink, 1.9f, 5);
        f.arrow(12, 12, 23, 12, ink, 1.9f, 5); return true;
    case Icon::Combine:
        f.box(10, 6, 9, 10, 4, true); f.box(1.5f, 12, 11, 10, 3, true);
        f.fill({{10, 11}, {12.2f, 11}, {12.2f, 15.7f}, {10, 15.7f}}, f.blue()); return true;
    case Icon::Split:
        f.box(2, 6.5f, 14, 5, 5, true); f.box(2, 17.5f, 14, 5, 4, false);
        f.stroke({{1, 14.5f}, {17, 14.5f}, {23, 9}}, f.orange(), 1.3f); return true;
    case Icon::Params:
        f.fill({{2, 3}, {22, 3}, {22, 21}, {2, 21}}, f.greyTop()); f.fill({{2, 3}, {22, 3}, {22, 8}, {2, 8}}, f.blue());
        f.stroke({{2, 12.4f}, {22, 12.4f}}, f.greySide(), 0.9f); f.stroke({{2, 16.7f}, {22, 16.7f}}, f.greySide(), 0.9f);
        f.stroke({{10, 3}, {10, 21}}, f.greySide(), 0.9f); f.stroke({{12.5f, 14.6f}, {19, 14.6f}}, f.blueSide(), 1.4f);
        f.stroke({{12.5f, 19}, {17, 19}}, f.blueSide(), 1.4f); return true;
    case Icon::Joint:
        f.box(2, 16, 15, 6, 4.5f, false); f.box(6, 5, 8, 5, 3.5f, true); f.dot(11.8f, 14, 2.4f, f.orange()); return true;
    case Icon::Hinge:
        f.fill({{1, 5}, {9.5f, 5}, {9.5f, 19}, {1, 19}}, f.grey()); f.fill({{14.5f, 5}, {23, 5}, {23, 19}, {14.5f, 19}}, f.blue());
        for (float y : {8.5f, 15.5f}) { f.dot(5, y, 1.2f, f.edge()); f.dot(19, y, 1.2f, f.edge()); }
        for (int i = 0; i < 3; i++) { f.fill({{9.5f, 3.0f + i * 6.2f}, {14.5f, 3.0f + i * 6.2f}, {14.5f, 8.2f + i * 6.2f}, {9.5f, 8.2f + i * 6.2f}}, i == 1 ? f.blueTop() : f.greyTop()); f.fill({{12.6f, 3.0f + i * 6.2f}, {14.5f, 3.0f + i * 6.2f}, {14.5f, 8.2f + i * 6.2f}, {12.6f, 8.2f + i * 6.2f}}, i == 1 ? f.blueSide() : f.greySide()); } return true;
    case Icon::Motion:
        f.box(1.5f, 19, 18, 3.5f, 2, false); f.fill({{3, 16.5f}, {12, 4.5f}, {15.4f, 7}, {6.4f, 19}}, f.blue());
        f.fill({{12, 4.5f}, {15.4f, 7}, {16.6f, 5.4f}, {13.2f, 2.9f}}, f.blueTop()); f.dot(5.6f, 17, 1.4f, f.greyTop());
        f.stroke(f.arcPts(5, 17, 16.5f, 322, 345), f.orange(), 1.5f); f.arrow(20.8f, 12, 21.4f, 17, f.orange(), 1.5f, 4.2f);
        return true;
    case Icon::Play: f.fill({{6, 3}, {21, 12}, {6, 21}}, f.green()); return true;
    case Icon::Measure:
        f.stroke({{2, 3}, {2, 12}}, ink, 1); f.stroke({{22, 3}, {22, 12}}, ink, 1); f.arrow(12, 7, 3, 7, ink, 1.1f, 3.4f);
        f.arrow(12, 7, 21, 7, ink, 1.1f, 3.4f); f.fill({{2, 13.5f}, {22, 13.5f}, {22, 20.5f}, {2, 20.5f}}, f.orange());
        for (int i = 0; i < 7; i++) f.stroke({{4.2f + i * 2.6f, 13.5f}, {4.2f + i * 2.6f, i % 2 ? 15.8f : 17.2f}}, f.edge(), 0.8f);
        return true;
    case Icon::Dimension:
        f.stroke({{3, 9}, {3, 21}}, ink, 1); f.stroke({{21, 9}, {21, 21}}, ink, 1); f.arrow(12, 16, 4, 16, f.blue(), 1.4f);
        f.arrow(12, 16, 20, 16, f.blue(), 1.4f); f.stroke({{8, 4}, {9.5f, 3}, {9.5f, 10}}, ink, 1.3f);
        f.stroke({{13, 3}, {16.5f, 3}, {14, 10}}, ink, 1.3f); return true;
    case Icon::Paint:
        f.dot(10, 10, 6.2f, f.blue()); f.fill({{10, 0.5f}, {4.7f, 7}, {15.3f, 7}}, f.blue());
        f.ring(10, 10, 3.6f, 4.8f, 110, 190, f.blueTop()); f.square(4, 21, f.red(), 2.2f); f.square(10, 21, f.orange(), 2.2f);
        f.square(16, 21, f.green(), 2.2f); f.square(20.3f, 14.5f, f.greyTop(), 2.2f); return true;
    case Icon::Box: f.box(2, 8, 14, 14, 5, true); return true;
    case Icon::Cylinder: case Icon::Tube:
        f.fill({{3, 5}, {21, 5}, {21, 19}, {3, 19}}, f.blue()); f.fill({{15, 5}, {21, 5}, {21, 19}, {15, 19}}, f.blueSide());
        DrawEllipseV(f.p(12, 19), 9 * s, 3.4f * s, f.blue()); f.fill({{15, 17}, {21, 17}, {21, 19.2f}, {18.4f, 21.2f}, {15, 22}}, f.blueSide());
        DrawEllipseV(f.p(12, 5), 9 * s, 3.4f * s, f.blueTop());
        if (which == Icon::Tube) DrawEllipseV(f.p(12, 5), 5.4f * s, 1.9f * s, f.edge());
        return true;
    case Icon::Sphere:
        f.dot(12, 12, 10, f.blueSide()); f.dot(11, 11, 8.4f, f.blue()); f.dot(8.6f, 8.2f, 3.2f, f.blueTop()); return true;
    case Icon::Torus:
        DrawEllipseV(f.p(12, 13), 11 * s, 7.6f * s, f.blueSide()); DrawEllipseV(f.p(12, 11.6f), 11 * s, 7 * s, f.blue());
        DrawEllipseV(f.p(12, 10.4f), 7.6f * s, 4 * s, f.blueTop()); DrawEllipseV(f.p(12, 11.2f), 5 * s, 2.5f * s, f.edge());
        return true;
    case Icon::Nut:
        f.fill(f.arcPts(12, 12, 11, 0, 360, 6), f.greySide()); f.fill(f.arcPts(12, 11.2f, 10, 0, 360, 6), f.grey());
        f.dot(12, 11.2f, 5.6f, f.edge()); f.ring(12, 11.2f, 4.4f, 5.6f, 20, 200, f.blue()); return true;
    case Icon::LidBox:
        f.box(2, 14, 14, 8.5f, 5, false); f.box(2, 6, 14, 3, 4.5f, true); f.arrow(9, 13.5f, 9, 9.6f, f.orange(), 1.2f, 3);
        return true;
    case Icon::Hook:
        f.fill({{3, 22}, {3, 3}, {8, 3}, {8, 22}}, f.blue()); f.fill({{8, 3}, {15, 8.5f}, {8, 8.5f}}, f.blue());
        f.fill({{6.4f, 8.5f}, {8, 8.5f}, {8, 22}, {6.4f, 22}}, f.blueSide()); f.box(12, 13, 7, 9, 3.5f, false); return true;
    case Icon::Rib:
        f.box(2, 18.5f, 17, 3.5f, 3, false); f.fill({{2, 3}, {5.5f, 3}, {5.5f, 18.5f}, {2, 18.5f}}, f.grey());
        f.fill({{5.5f, 3}, {8.5f, 1}, {8.5f, 15.5f}, {5.5f, 18.5f}}, f.greySide()); f.fill({{7, 7}, {18, 17}, {7, 17}}, f.blue());
        f.fill({{7, 7}, {8.6f, 6}, {19.8f, 16}, {18, 17}}, f.blueTop()); return true;
    case Icon::Coil:
        for (int i = 0; i < 4; i++) f.stroke({{18.5f, 3.5f + i * 4.6f}, {5.5f, 6.4f + i * 4.6f}}, f.blueSide(), 1.7f);
        for (int i = 0; i < 5; i++) f.stroke({{5.5f, 1.8f + i * 4.6f}, {18.5f, 3.5f + i * 4.6f}}, i % 2 ? f.blue() : f.blueTop(), 2.4f);
        return true;
    case Icon::Pipe:
        f.box(1.5f, 9, 15, 9, 0.1f, true); f.fill({{1.5f, 9}, {17, 9}, {17, 11.5f}, {1.5f, 11.5f}}, f.blueTop());
        f.fill({{1.5f, 15.5f}, {17, 15.5f}, {17, 18}, {1.5f, 18}}, f.blueSide());
        DrawEllipseV(f.p(17.5f, 13.5f), 3.2f * s, 5 * s, f.greyTop());
        DrawEllipseV(f.p(17.5f, 13.5f), 1.9f * s, 3.2f * s, f.edge()); return true;
    case Icon::Gear: {
        for (int k = 0; k < 8; k++) f.stroke(f.arcPts(12, 12, 9.2f, k * 45 - 9.0f, k * 45 + 9.0f, 2), f.blue(), 3.8f);
        f.dot(12, 12, 8, f.blue()); f.dot(12, 12, 3, f.edge()); return true; }
    case Icon::Ellipse: { Pts a; for (int i = 0; i <= 36; i++) a.push_back({12 + 10 * std::cos(i * PI / 18), 12 + 6 * std::sin(i * PI / 18)}); f.stroke(a, f.blue(), 1.8f); f.square(12, 12, f.greyTop()); f.square(22, 12, f.greyTop()); return true; }
    case Icon::Circle3:
        f.ring(12, 12, 8.6f, 10.4f, 0, 360, f.blue()); f.square(12, 2.5f, f.greyTop()); f.square(3.8f, 16.8f, f.greyTop());
        f.square(20.2f, 16.8f, f.greyTop()); return true;
    case Icon::Rect3:
        f.stroke({{2.5f, 14}, {13, 3.5f}, {21.5f, 10}, {11, 20.5f}}, f.blue(), 1.8f, true); f.square(2.5f, 14, f.greyTop());
        f.square(13, 3.5f, f.greyTop()); f.square(21.5f, 10, f.greyTop()); return true;
    case Icon::Circle2:
        f.ring(12, 12, 7.6f, 9.4f, 0, 360, f.blue()); f.stroke({{3.5f, 12}, {20.5f, 12}}, f.orange(), 1.2f); f.square(3.5f, 12, f.greyTop());
        f.square(20.5f, 12, f.greyTop()); return true;
    case Icon::ArcCentre: {
        auto a = f.arcPts(6, 19, 14, -88, -4); f.stroke(a, f.blue(), 1.8f); f.stroke({{a[0].x, a[0].y}, {6, 19}, {a.back().x, a.back().y}}, f.orange(), 1.0f);
        f.square(6, 19, f.greyTop()); f.square(a[0].x, a[0].y, f.greyTop()); f.square(a.back().x, a.back().y, f.greyTop()); return true; }
    case Icon::Collinear:
        f.stroke({{2, 21}, {9.5f, 13.8f}}, f.blue(), 2.4f); f.stroke({{14.5f, 9}, {22, 1.8f}}, f.blue(), 2.4f); f.dot(12, 11.4f, 1.3f, f.orange()); return true;
    case Icon::CenterRect:
        f.stroke({{3.5f, 6}, {20.5f, 6}, {20.5f, 18}, {3.5f, 18}}, f.blue(), 1.8f, true); f.square(12, 12, f.greyTop());
        f.square(20.5f, 6, f.greyTop()); return true;
    case Icon::TurnJoint:
        f.box(2, 17, 15, 5, 4.5f, false); f.fill({{6, 8}, {16, 8}, {16, 14}, {6, 14}}, f.blue());
        DrawEllipseV(f.p(11, 14), 5 * s, 1.9f * s, f.blue()); DrawEllipseV(f.p(11, 8), 5 * s, 1.9f * s, f.blueTop());
        f.stroke(f.arcPts(11, 9, 8.2f, 215, 325), f.orange(), 1.5f); f.arrow(17, 3.6f, 19.4f, 7.4f, f.orange(), 1.5f, 3.8f);
        return true;
    case Icon::SliderJoint:
        f.box(1.5f, 17, 17, 5, 4, false); f.box(3, 9, 7, 6, 3.5f, true); f.arrow(15, 10.5f, 23, 10.5f, f.orange(), 1.6f);
        return true;
    case Icon::Explode:
        f.box(7.5f, 9.5f, 6.5f, 6.5f, 2.5f, true); f.arrow(5.8f, 6.8f, 1.5f, 2.5f, f.orange());
        f.arrow(18.2f, 6, 22.5f, 1.7f, f.orange()); f.arrow(5.8f, 17.2f, 1.5f, 21.5f, f.orange());
        f.arrow(17.4f, 17.2f, 21.7f, 21.5f, f.orange()); return true;
    case Icon::Contact:
        f.box(1.5f, 9, 7.5f, 12, 3, false); f.box(12.5f, 9, 7.5f, 12, 3, true);
        f.fill({{9.8f, 1}, {13.8f, 1}, {12.6f, 5.5f}, {11, 5.5f}}, f.orange());
        f.stroke({{12.2f, 8}, {12.2f, 21}}, f.orange(), 1.5f); return true;
    case Icon::ThinWall:
        f.box(2, 8, 14, 14, 5, false); f.fill({{4, 10}, {12, 10}, {12, 20}, {4, 20}}, f.edge());
        f.fill({{14.2f, 8.2f}, {16, 8.2f}, {16, 21.8f}, {14.2f, 21.8f}}, f.red()); return true;
    case Icon::Insert:
        f.box(1.5f, 9, 9.5f, 12, 4, false); f.arrow(23.5f, 12, 14.5f, 12, f.green(), 2.4f, 5.5f); return true;
    case Icon::Picture:
        f.fill({{2, 3}, {22, 3}, {22, 21}, {2, 21}}, f.blueTop());
        f.fill({{2, 21}, {2, 16}, {8.5f, 8.5f}, {15, 16.5f}, {17.5f, 13.5f}, {22, 18}, {22, 21}}, f.blueSide());
        f.dot(17.3f, 7.6f, 2.3f, f.tone(0xffe08a)); return true;
    case Icon::Trace:
        f.fill({{2, 3}, {15, 3}, {15, 15}, {2, 15}}, f.blueTop()); f.fill({{2, 15}, {2, 12}, {7, 6.5f}, {15, 15}}, f.blueSide());
        f.stroke({{10, 21}, {13, 12}, {21, 10}, {22, 19}}, f.orange(), 1.6f, true);
        for (auto v : Pts{{10, 21}, {13, 12}, {21, 10}, {22, 19}}) f.square(v.x, v.y, f.greyTop(), 1.5f);
        return true;
    case Icon::Film:
        f.fill({{1, 4}, {23, 4}, {23, 20}, {1, 20}}, f.grey()); f.fill({{6, 6}, {18, 6}, {18, 18}, {6, 18}}, f.edge());
        for (int i = 0; i < 4; i++) for (float x : {3.4f, 20.6f}) f.square(x, 6.6f + i * 3.6f, f.edge(), 1);
        f.fill({{9.5f, 8}, {16, 12}, {9.5f, 16}}, f.blue()); return true;
    case Icon::Import:  // an arrow down into an open tray
        f.fill({{2, 13}, {5.5f, 13}, {5.5f, 18.5f}, {18.5f, 18.5f}, {18.5f, 13}, {22, 13}, {22, 22}, {2, 22}}, f.blue());
        f.arrow(12, 1.5f, 12, 15.5f, f.green(), 3, 7); return true;
    case Icon::InsertStep: case Icon::ExportStep: {  // a block with a step in it, coming in or going out
        f.fill({{1.5f, 13}, {7, 13}, {7, 17}, {12.5f, 17}, {12.5f, 22.5f}, {1.5f, 22.5f}}, f.blue());
        f.fill({{1.5f, 13}, {7, 13}, {10, 10}, {4.5f, 10}}, f.blueTop()); f.fill({{7, 17}, {12.5f, 17}, {15.5f, 14}, {10, 14}}, f.blueTop());
        f.fill({{7, 13}, {10, 10}, {10, 14}, {7, 17}}, f.blueSide()); f.fill({{12.5f, 17}, {15.5f, 14}, {15.5f, 19.5f}, {12.5f, 22.5f}}, f.blueSide());
        if (which == Icon::InsertStep) f.arrow(20, 1.5f, 20, 14, f.green(), 2.2f, 5.5f);
        else f.arrow(20, 14, 20, 1.5f, f.orange(), 2.2f, 5.5f);
        return true; }
    case Icon::Export3mf:
        f.box(1.5f, 11, 11, 11, 4, true); f.arrow(20.5f, 14, 20.5f, 1.5f, f.orange(), 2.2f, 5.5f); return true;
    case Icon::FileDxf: case Icon::FilePdf:
        f.fill({{4, 1.5f}, {14, 1.5f}, {20, 7.5f}, {4, 7.5f}}, f.greyTop()); f.fill({{4, 7.5f}, {20, 7.5f}, {20, 22.5f}, {4, 22.5f}}, f.greyTop()); f.fill({{14, 1.5f}, {20, 7.5f}, {14, 7.5f}}, f.greySide());
        if (which == Icon::FilePdf) { f.fill({{4, 9.5f}, {20, 9.5f}, {20, 14.5f}, {4, 14.5f}}, f.red()); f.stroke({{7, 17}, {17, 17}}, f.greySide(), 1.2f); f.stroke({{7, 19.8f}, {14, 19.8f}}, f.greySide(), 1.2f); }
        else { f.stroke({{7.5f, 19}, {7.5f, 11}, {12, 11}}, f.blueSide(), 1.5f); f.stroke(f.arcPts(12, 15, 4, -90, 90), f.blueSide(), 1.5f); f.stroke({{12, 19}, {7.5f, 19}}, f.blueSide(), 1.5f); }
        return true;
    case Icon::PrintBed:
        f.fill({{5, 13}, {23, 13}, {19, 22}, {1, 22}}, f.greySide());
        f.stroke({{5, 13}, {23, 13}, {19, 22}, {1, 22}}, f.edge(), 0.6f, true); f.box(5, 11, 4, 6, 2, true);
        f.box(13, 9, 5, 8, 2.5f, true); return true;
    case Icon::Gravity:
        f.box(5, 4.5f, 10, 7, 3.5f, true); f.arrow(12, 13, 12, 20.5f, f.orange(), 2, 5);
        f.stroke({{2, 22.4f}, {22, 22.4f}}, f.grey(), 1.6f); return true;
    case Icon::Flange:
        f.fill({{1.5f, 17}, {13, 17}, {13, 20}, {1.5f, 20}}, f.grey());
        f.fill({{1.5f, 17}, {6, 12.5f}, {17.5f, 12.5f}, {13, 17}}, f.greyTop());
        f.fill({{13, 20}, {13, 6}, {17.5f, 1.5f}, {17.5f, 15.5f}}, f.blue());
        f.fill({{13, 20}, {15, 20}, {19.5f, 15.5f}, {17.5f, 15.5f}}, f.blueSide());
        f.fill({{17.5f, 1.5f}, {19.5f, 1.5f}, {19.5f, 15.5f}, {17.5f, 15.5f}}, f.blueSide()); return true;
    case Icon::Bend:
        f.fill({{1, 21}, {5, 15}, {13, 15}, {10, 21}}, f.greyTop());
        f.fill({{10, 21}, {13, 15}, {21.5f, 6}, {18.5f, 12}}, f.blue()); f.stroke({{10, 21}, {13, 15}}, f.orange(), 1.6f);
        f.stroke(f.arcPts(12, 16, 12, 268, 300), f.orange(), 1.3f); f.arrow(14, 4.2f, 10, 4, f.orange(), 1.3f, 3.6f); return true;
    case Icon::Unfold:
        f.fill({{2, 3}, {5, 3}, {5, 15}, {2, 15}}, f.greySide()); f.fill({{1, 19}, {23, 19}, {23, 22}, {1, 22}}, f.blue());
        f.stroke({{12, 18.4f}, {12, 22.6f}}, f.edge(), 1); f.stroke(f.arcPts(5, 16, 12, 275, 330), f.orange(), 1.5f);
        f.arrow(15.6f, 10.6f, 17.4f, 16.4f, f.orange(), 1.5f, 4); return true;
    case Icon::Plane:
        f.fill({{2, 18}, {8, 6}, {22, 6}, {16, 18}}, Fade(f.orange(), 0.75f));
        f.stroke({{2, 18}, {8, 6}, {22, 6}, {16, 18}}, f.orange(), 0.9f, true); return true;
    // the construction tools: what they are made from in blue and grey, what they make in orange
    case Icon::ConOffset: {
        f.fill({{1.5f, 22}, {7, 15.5f}, {22.5f, 15.5f}, {17, 22}}, f.blue());
        Pts q{{1.5f, 10}, {7, 3.5f}, {22.5f, 3.5f}, {17, 10}};
        f.arrow(12, 18.5f, 12, 10.5f, f.edge(), 3.0f, 5.5f); f.arrow(12, 18, 12, 11.2f, f.greyTop(), 1.6f, 4); f.fill(q, Fade(f.orange(), 0.75f)); f.stroke(q, f.orange(), 0.9f, true); return true; }
    case Icon::ConAngle: {
        f.fill({{1.5f, 21}, {7.5f, 14.5f}, {22.5f, 14.5f}, {16.5f, 21}}, f.blue());
        Pts q{{1.5f, 21}, {7.5f, 14.5f}, {17, 2}, {11, 8.5f}};
        f.fill(q, Fade(f.orange(), 0.75f)); f.stroke(q, f.orange(), 0.9f, true); f.stroke(f.arcPts(5, 19, 13, -50, -6), f.greyTop(), 1.3f); return true; }
    case Icon::ConTangent: {
        f.fill({{3, 9}, {15, 9}, {15, 20}, {3, 20}}, f.blue()); DrawEllipseV(f.p(9, 20), 6 * s, 2.4f * s, f.blue()); DrawEllipseV(f.p(9, 9), 6 * s, 2.4f * s, f.blueTop());
        Pts q{{15, 7}, {21, 1.5f}, {21, 16.5f}, {15, 22}};
        f.fill(q, Fade(f.orange(), 0.75f)); f.stroke(q, f.orange(), 0.9f, true); return true; }
    case Icon::ConMid: {
        for (float y : {8.5f, 22.5f}) f.fill({{1.5f, y}, {7, y - 6}, {22.5f, y - 6}, {17, y}}, f.blue());
        Pts q{{1.5f, 15.5f}, {7, 9.5f}, {22.5f, 9.5f}, {17, 15.5f}};
        f.fill(q, f.orange()); f.stroke(q, f.edge(), 0.5f, true); return true; }
    case Icon::ConThree: {
        Pts q{{1.5f, 19}, {7.5f, 5}, {22.5f, 5}, {16.5f, 19}};
        f.fill(q, Fade(f.orange(), 0.75f)); f.stroke(q, f.orange(), 0.9f, true);
        for (auto v : Pts{{5.5f, 17}, {18.5f, 12}, {9.5f, 7.5f}}) { f.dot(v.x, v.y, 2.6f, f.edge()); f.dot(v.x, v.y, 2.0f, f.blueTop()); }
        return true; }
    case Icon::ConCylinder:
        f.fill({{5, 8}, {19, 8}, {19, 18}, {5, 18}}, f.blue()); DrawEllipseV(f.p(12, 18), 7 * s, 2.6f * s, f.blue()); DrawEllipseV(f.p(12, 8), 7 * s, 2.6f * s, f.blueTop());
        f.stroke({{12, 0.8f}, {12, 8}}, f.orange(), 1.9f); f.stroke({{12, 10.6f}, {12, 12.4f}}, f.orange(), 1.9f); f.stroke({{12, 15}, {12, 23.2f}}, f.orange(), 1.9f); return true;
    case Icon::ConTwoPoints:
        f.stroke({{1, 21.5f}, {23, 2.5f}}, f.orange(), 1.9f);
        for (auto v : Pts{{6.5f, 16.8f}, {17.5f, 7.2f}}) { f.dot(v.x, v.y, 3.2f, f.edge()); f.dot(v.x, v.y, 2.6f, f.blueTop()); }
        return true;
    case Icon::ConEdge:
        f.box(3, 11, 11, 10, 5.5f, true); f.stroke({{9.6f, 23.4f}, {23.4f, 1.6f}}, f.edge(), 0.1f); f.stroke({{14, 1}, {14, 23.4f}}, f.orange(), 2.0f); return true;
    case Icon::ConVertex:
        f.box(3, 11, 11, 10, 5.5f, true); f.dot(14, 11, 3.6f, f.edge()); f.dot(14, 11, 2.9f, f.orange()); return true;
    case Icon::ConCentre:
        f.ring(12, 12, 7.8f, 9.8f, 0, 360, f.blue()); f.dot(12, 12, 3.2f, f.orange());
        f.stroke({{12, 5.5f}, {12, 18.5f}}, f.orange(), 1.0f); f.stroke({{5.5f, 12}, {18.5f, 12}}, f.orange(), 1.0f); return true;
    case Icon::LookAt:
        f.fill({{4, 4}, {20, 4}, {20, 20}, {4, 20}}, f.blue()); f.fill({{4, 4}, {20, 4}, {20, 7}, {4, 7}}, f.blueTop());
        f.stroke({{12, 8.5f}, {12, 17.5f}}, f.greyTop(), 1.5f); f.stroke({{7.5f, 13}, {16.5f, 13}}, f.greyTop(), 1.5f); return true;
    case Icon::Drawing:
        f.fill({{1.5f, 4}, {22.5f, 4}, {22.5f, 20}, {1.5f, 20}}, f.greyTop());
        f.stroke({{4.5f, 7}, {11, 7}, {11, 11}, {4.5f, 11}}, f.blueSide(), 1.1f, true);
        f.stroke({{4.5f, 13.5f}, {11, 13.5f}, {11, 17.5f}, {4.5f, 17.5f}}, f.blueSide(), 1.1f, true);
        f.stroke({{14, 7}, {18, 7}, {18, 11}, {14, 11}}, f.blueSide(), 1.1f, true);
        f.fill({{14, 15}, {22.5f, 15}, {22.5f, 20}, {14, 20}}, f.blue()); return true;
    case Icon::LayFlat:
        f.fill({{1, 19.5f}, {23, 19.5f}, {23, 22}, {1, 22}}, f.greySide()); f.fill({{4, 19}, {19, 19}, {10, 9}}, f.blue());
        f.fill({{10, 9}, {13, 7.5f}, {22, 17.5f}, {19, 19}}, f.blueSide());
        f.stroke(f.arcPts(12, 12, 9.5f, 215, 300), f.orange(), 1.5f); f.arrow(16.4f, 3.4f, 20.4f, 6.6f, f.orange(), 1.5f, 4);
        return true;
    case Icon::Scale:
        f.fill({{2, 2}, {22, 2}, {22, 22}, {2, 22}}, f.grey());
        f.stroke({{2, 2}, {22, 2}, {22, 22}, {2, 22}}, f.edge(), 0.6f, true);
        f.fill({{2, 13}, {11, 13}, {11, 22}, {2, 22}}, f.blue()); f.arrow(12, 12, 19.5f, 4.5f, f.orange(), 1.8f, 5); return true;
    case Icon::Project:
        f.fill({{2, 8}, {7, 2}, {22, 2}, {17, 8}}, f.blue()); f.fill({{2, 22}, {7, 16}, {22, 16}, {17, 22}}, f.grey());
        f.arrow(8, 9, 8, 17.5f, f.orange(), 1.4f, 4); f.arrow(16, 9, 16, 17.5f, f.orange(), 1.4f, 4); return true;
    case Icon::Honeycomb:
        for (auto v : Pts{{6.8f, 7}, {17.2f, 7}, {12, 16}}) { f.fill(f.arcPts(v.x, v.y, 5.9f, 30, 390, 6), f.blue()); f.fill(f.arcPts(v.x, v.y, 3.9f, 30, 390, 6), f.edge()); }
        return true;
    case Icon::Undo:
        f.stroke(f.arcPts(12, 16, 8, 215, 350), ink, 2.2f); f.fill({{1.2f, 13.6f}, {3.2f, 4.8f}, {9.6f, 11.4f}}, ink); return true;
    case Icon::Redo:
        f.stroke(f.arcPts(12, 16, 8, 190, 325), ink, 2.2f); f.fill({{22.8f, 13.6f}, {20.8f, 4.8f}, {14.4f, 11.4f}}, ink);
        return true;
    case Icon::Mass:
        f.dot(12, 4.5f, 3, f.greySide()); f.dot(12, 4.5f, 1.4f, col::ribbon);
        f.fill({{6, 7}, {18, 7}, {22, 22}, {2, 22}}, f.grey()); f.stroke({{9, 12}, {9, 19}}, f.blueSide(), 1.6f);
        f.stroke({{14, 12}, {9.5f, 15.6f}, {14, 19}}, f.blueSide(), 1.6f); return true;
    case Icon::Overhang:
        f.box(7, 12, 7, 10, 3, false); f.box(2, 6, 16, 5, 4, false); f.fill({{2, 11}, {7, 11}, {7, 13}, {2, 13}}, f.orange());
        f.fill({{14, 11}, {18, 11}, {18, 13}, {14, 13}}, f.orange()); return true;
    case Icon::Interference:
        f.box(2, 6, 10, 10, 3, false); f.box(9, 12, 10, 10, 3, true); f.fill({{9, 12}, {12, 12}, {12, 16}, {9, 16}}, f.red());
        f.fill({{9, 12}, {12, 9}, {15, 9}, {15, 9}, {12, 12}}, f.red()); return true;
    case Icon::Section:
        f.fill({{2, 8}, {7, 3}, {16, 3}, {11, 8}}, f.greyTop()); f.fill({{2, 8}, {11, 8}, {11, 22}, {2, 22}}, f.grey());
        f.fill({{11, 8}, {16, 3}, {16, 17}, {11, 22}}, f.blue());
        f.fill({{12.6f, 11}, {14.4f, 9.2f}, {14.4f, 13.7f}, {12.6f, 15.5f}}, f.blueSide());
        f.stroke({{2, 8}, {7, 3}, {16, 3}, {16, 17}, {11, 22}, {2, 22}}, f.edge(), 0.7f, true);
        f.stroke({{19, 1}, {19, 17}}, f.orange(), 1.2f); f.arrow(19, 10, 23.5f, 10, f.orange(), 1.2f, 3.4f); return true;
    case Icon::Fit:
        f.stroke({{2, 7}, {2, 2}, {7, 2}}, ink, 1.6f); f.stroke({{17, 2}, {22, 2}, {22, 7}}, ink, 1.6f);
        f.stroke({{22, 17}, {22, 22}, {17, 22}}, ink, 1.6f); f.stroke({{7, 22}, {2, 22}, {2, 17}}, ink, 1.6f);
        f.box(6.5f, 10, 8, 8, 3, true); return true;
    case Icon::Home:
        f.fill({{5, 11}, {19, 11}, {19, 21}, {5, 21}}, f.grey()); f.fill({{12, 2}, {1.5f, 12}, {22.5f, 12}}, f.blue());
        f.fill({{10, 14.5f}, {14, 14.5f}, {14, 21}, {10, 21}}, f.greySide()); return true;
    case Icon::Export:
        f.fill({{2, 12}, {5.5f, 12}, {5.5f, 18.5f}, {18.5f, 18.5f}, {18.5f, 22}, {2, 22}}, f.grey());
        f.fill({{2, 18.5f}, {22, 18.5f}, {22, 22}, {2, 22}}, f.grey());
        f.fill({{18.5f, 12}, {22, 12}, {22, 22}, {18.5f, 22}}, f.grey());
        f.fill({{10, 7}, {14, 7}, {14, 15.5f}, {10, 15.5f}}, f.blue()); f.fill({{12, 0.5f}, {5.5f, 8}, {18.5f, 8}}, f.blue());
        return true;
    case Icon::Sheet:
        f.fill({{1.5f, 14}, {11, 7}, {22.5f, 11}, {13, 18}}, f.blueTop());
        f.fill({{1.5f, 14}, {13, 18}, {13, 20.5f}, {1.5f, 16.5f}}, f.blue());
        f.fill({{13, 18}, {22.5f, 11}, {22.5f, 13.5f}, {13, 20.5f}}, f.blueSide()); return true;
    // sketch: white points, blue curves
    case Icon::Line:
        f.stroke({{4, 20}, {20, 4}}, f.blue(), 1.8f); f.square(4, 20, f.greyTop()); f.square(20, 4, f.greyTop()); return true;
    case Icon::Rect:
        f.stroke({{3.5f, 6}, {20.5f, 6}, {20.5f, 18}, {3.5f, 18}}, f.blue(), 1.8f, true); f.square(3.5f, 18, f.greyTop());
        f.square(20.5f, 6, f.greyTop()); return true;
    case Icon::Circle: f.ring(12, 12, 8.6f, 10.4f, 0, 360, f.blue()); f.square(12, 12, f.greyTop()); return true;
    case Icon::Arc: { auto a = f.arcPts(12, 18, 9.5f, 190, 350); f.stroke(a, f.blue(), 1.8f); f.square(a[0].x, a[0].y, f.greyTop()); f.square(a.back().x, a.back().y, f.greyTop()); f.square(12, 8.5f, f.greyTop()); return true; }
    case Icon::Spline: { Pts a; for (int i = 0; i <= 24; i++) a.push_back({3 + i * 0.75f, 12 - 7 * std::sin(i / 24.0f * 2 * PI)}); f.stroke(a, f.blue(), 1.8f); f.square(3, 12, f.greyTop()); f.square(12, 12, f.greyTop()); f.square(21, 12, f.greyTop()); return true; }
    case Icon::Slot:
        f.ring(7, 12, 4.6f, 6.4f, 90, 270, f.blue()); f.ring(17, 12, 4.6f, 6.4f, -90, 90, f.blue());
        f.stroke({{7, 6.5f}, {17, 6.5f}}, f.blue(), 1.8f); f.stroke({{7, 17.5f}, {17, 17.5f}}, f.blue(), 1.8f);
        f.square(7, 12, f.greyTop(), 1.4f); f.square(17, 12, f.greyTop(), 1.4f); return true;
    case Icon::Polygon: { auto a = f.arcPts(12, 12, 9.8f, 30, 390, 6); f.stroke(a, f.blue(), 1.8f); f.square(12, 12, f.greyTop()); return true; }
    case Icon::Text:
        f.fill({{4, 3}, {20, 3}, {20, 7.5f}, {4, 7.5f}}, f.blue());
        f.fill({{9.7f, 3}, {14.3f, 3}, {14.3f, 21}, {9.7f, 21}}, f.blue()); return true;
    case Icon::Delete:
        f.fill({{4, 5}, {7, 2}, {22, 19}, {19, 22}}, f.red()); f.fill({{19, 2}, {22, 5}, {5, 22}, {2, 19}}, f.red()); return true;
    case Icon::Stress: {  // a loaded beam, coloured from calm to stressed
        const unsigned c[5] = {0xe5483b, 0xf5a623, 0xe8d44a, 0x35c26a, 0x4aa3e4};
        f.fill({{1.5f, 5}, {4, 5}, {4, 22}, {1.5f, 22}}, f.greySide());
        for (int i = 0; i < 5; i++) f.fill({{4 + i * 3.6f, 11 + i * i * 0.2f}, {7.7f + i * 3.6f, 11 + (i + 1) * (i + 1) * 0.2f}, {7.7f + i * 3.6f, 17 + (i + 1) * (i + 1) * 0.2f}, {4 + i * 3.6f, 17 + i * i * 0.2f}}, f.tone(c[i]));
        f.arrow(19.5f, 2, 19.5f, 13, ink, 1.6f, 4.5f);
        return true;
    }
    case Icon::Render:  // a lit ball on a floor, with its shadow
        f.fill({{1, 19}, {7, 14}, {23, 14}, {18, 21.5f}, {1, 21.5f}}, f.greySide());
        f.fill({{11, 20}, {15, 17}, {21, 17}, {17, 20}}, f.edge());
        f.dot(10.5f, 11.5f, 8, f.edge()); f.dot(10.5f, 11.5f, 7.4f, f.blueSide()); f.dot(9.7f, 10.7f, 6, f.blue()); f.dot(8.2f, 8.8f, 2.6f, f.blueTop());
        f.dot(20, 4, 2.6f, f.orange());
        return true;
    case Icon::Material:
        f.dot(12, 12, 10, f.edge()); f.dot(12, 12, 9.4f, f.greySide()); f.dot(11, 11, 7.6f, f.grey()); f.dot(8.8f, 8.2f, 3, f.greyTop());
        return true;
    case Icon::MatPlastic:
        f.dot(12, 12, 10, f.edge()); f.dot(12, 12, 9.4f, f.tone(0xb8352a)); f.dot(11, 11, 7.6f, f.red()); f.dot(8.6f, 8, 2.4f, f.tone(0xffffff));
        return true;
    case Icon::MatMetal:  // brushed: fine lines across
        f.dot(12, 12, 10, f.edge()); f.dot(12, 12, 9.4f, f.grey());
        for (int i = -3; i <= 3; i++) { float h = std::sqrt(86.0f - i * i * 6.25f); f.stroke({{12 - h, 12 + i * 2.5f}, {12 + h, 12 + i * 2.5f}}, i % 2 ? f.greyTop() : f.greySide(), 0.9f); }
        return true;
    case Icon::MatChrome: {  // sky above, dark horizon, light ground
        f.dot(12, 12, 10, f.edge()); f.dot(12, 12, 9.4f, f.greyTop());
        f.fill(f.arcPts(12, 12, 9.4f, 180, 360), f.blueTop()); f.fill({{2.6f, 12}, {21.4f, 12}, {20.6f, 15.4f}, {12, 14}, {3.4f, 15.4f}}, f.tone(0x3a4450));
        f.dot(8.6f, 7.4f, 1.9f, f.tone(0xffffff));
        return true;
    }
    case Icon::MatWood:
        f.dot(12, 12, 10, f.edge()); f.dot(12, 12, 9.4f, f.tone(0xc58a4a));
        for (int i = 1; i <= 3; i++) f.ring(9.5f, 13, i * 2.0f - 0.9f, i * 2.0f, 0, 360, f.tone(0x8a5a2b));
        f.stroke(f.arcPts(9.5f, 13, 8.6f, -75, 40), f.tone(0x8a5a2b), 0.9f);
        return true;
    case Icon::MatGlass:
        f.ring(12, 12, 8.4f, 10, 0, 360, f.blueTop()); f.stroke(f.arcPts(12, 12, 6, 185, 265), ink, 1.5f); f.stroke(f.arcPts(12, 12, 6, 20, 70), f.blue(), 1.5f);
        return true;
    case Icon::Refine:  // the same edge, rough and then smooth
        for (int i = 0; i < 4; i++) f.fill({{2 + i * 2.5f, 19 - i * 4.0f}, {12, 19 - i * 4.0f}, {12, 22 - i * 4.0f}, {2 + i * 2.5f, 22 - i * 4.0f}}, f.grey());
        { Pts a = {{12, 22}}; for (const Vector2& v : f.arcPts(12, 17, 10, -90, 0)) a.push_back(v); a.push_back({22, 22}); f.fill(a, f.blue()); }
        f.stroke({{12, 2.5f}, {12, 22}}, f.orange(), 1.1f);
        return true;
    case Icon::FloorReflection:
        f.box(6, 5.5f, 9, 7, 3, true);
        f.stroke({{1, 13}, {23, 13}}, ink, 1.1f);
        f.fill({{6, 14}, {15, 14}, {14.2f, 20.5f}, {6.8f, 20.5f}}, f.tone(0x5d7f9c)); f.fill({{15, 14}, {18, 14}, {16.6f, 18}, {14.5f, 18}}, f.tone(0x45607a));
        return true;
    case Icon::FirstAngle: case Icon::ThirdAngle: {  // the cone symbol from the drawing standard
        bool first = which == Icon::FirstAngle;
        float c = first ? 6.5f : 17.5f, q = first ? 13 : 2;
        f.ring(c, 12, 4.4f, 5.6f, 0, 360, ink); f.ring(c, 12, 1.6f, 2.8f, 0, 360, ink);
        f.stroke({{q, 9.5f}, {q + 9, 6.5f}, {q + 9, 17.5f}, {q, 14.5f}}, f.blue(), 1.4f, true);
        return true;
    }
    case Icon::PrintedHinge:  // two leaves on the print bed with the knuckles between them
        f.fill({{1, 17}, {6, 9}, {10.5f, 9}, {10.5f, 17}}, f.grey()); f.fill({{13.5f, 17}, {13.5f, 9}, {18, 9}, {23, 17}}, f.blue());
        for (int i = 0; i < 3; i++) f.box(9.7f, 6 + i * 4.4f, 4, 4, 1.4f, i == 1);
        f.stroke({{1, 21}, {23, 21}}, f.orange(), 1.5f);
        return true;
    case Icon::AutoDims:
        f.fill({{8, 3}, {22, 3}, {22, 15}, {8, 15}}, f.grey()); f.dot(15, 9, 2.8f, f.edge());
        f.arrow(14, 20, 8, 20, f.blue(), 1.2f, 3.4f); f.arrow(16, 20, 22, 20, f.blue(), 1.2f, 3.4f);
        f.arrow(3.5f, 8, 3.5f, 3, f.blue(), 1.2f, 3.4f); f.arrow(3.5f, 10, 3.5f, 15, f.blue(), 1.2f, 3.4f);
        return true;
    case Icon::Finish: f.stroke({{3, 13}, {9.5f, 19.5f}, {21, 5}}, f.green(), 3.6f); return true;
    // ---- the library: home screen, data panel, projects, notes ----
    case Icon::Data:
        for (int i = 0; i < 4; i++) f.fill({{3.0f + i % 2 * 10, 3.0f + i / 2 * 10}, {11.0f + i % 2 * 10, 3.0f + i / 2 * 10}, {11.0f + i % 2 * 10, 11.0f + i / 2 * 10}, {3.0f + i % 2 * 10, 11.0f + i / 2 * 10}}, i ? f.grey() : f.blue());
        return true;
    case Icon::ProjectFolder: case Icon::NewProject: {
        float w = which == Icon::ProjectFolder ? 0 : 3;
        f.fill({{2, 4}, {9.5f, 4}, {11.5f, 7}, {22 - w, 7}, {22 - w, 9}, {2, 9}}, f.blueSide());
        f.fill({{2, 9}, {22 - w, 9}, {22 - w, 20 - w}, {2, 20 - w}}, f.blueTop());
        if (w > 0) { f.stroke({{18, 12.5f}, {18, 23.5f}}, f.green(), 3.4f); f.stroke({{12.5f, 18}, {23.5f, 18}}, f.green(), 3.4f); }
        return true; }
    case Icon::NewModel:
        f.box(2, 7, 11, 11, 4.5f, false); f.stroke({{18, 12.5f}, {18, 23.5f}}, f.green(), 3.4f); f.stroke({{12.5f, 18}, {23.5f, 18}}, f.green(), 3.4f); return true;
    case Icon::Note: case Icon::NewNote: {
        f.fill({{4, 1.5f}, {14, 1.5f}, {20, 7.5f}, {4, 7.5f}}, f.greyTop()); f.fill({{4, 7.5f}, {20, 7.5f}, {20, 22.5f}, {4, 22.5f}}, f.greyTop()); f.fill({{14, 1.5f}, {20, 7.5f}, {14, 7.5f}}, f.greySide());
        for (int i = 0; i < 3; i++) f.stroke({{7, 11.0f + i * 3.6f}, {i == 2 ? 13.0f : 17.0f, 11.0f + i * 3.6f}}, f.greySide(), 1.5f);
        if (which == Icon::NewNote) { f.stroke({{18, 12.5f}, {18, 23.5f}}, f.green(), 3.4f); f.stroke({{12.5f, 18}, {23.5f, 18}}, f.green(), 3.4f); }
        return true; }
    case Icon::Clip:
        f.stroke({{17, 6}, {17, 16}}, ink, 1.8f); f.stroke(f.arcPts(12, 16, 5, 0, 180), ink, 1.8f); f.stroke({{7, 16}, {7, 6}}, ink, 1.8f);
        f.stroke(f.arcPts(10.5f, 6, 3.5f, 180, 360), ink, 1.8f); f.stroke({{14, 6}, {14, 15}}, ink, 1.8f); f.stroke(f.arcPts(12, 15, 2, 0, 180), ink, 1.8f); f.stroke({{10, 15}, {10, 8}}, ink, 1.8f);
        return true;
    case Icon::List:
        for (int i = 0; i < 3; i++) { f.square(4.5f, 5.0f + i * 7, i ? f.grey() : f.blue(), 2.2f); f.stroke({{9, 5.0f + i * 7}, {22, 5.0f + i * 7}}, f.grey(), 3.2f); }
        return true;
    case Icon::Bullets:
        for (int i = 0; i < 3; i++) { f.dot(4.5f, 5.0f + i * 7, 2, f.blue()); f.stroke({{9.5f, 5.0f + i * 7}, {21, 5.0f + i * 7}}, ink, 1.8f); }
        return true;
    case Icon::Check:
        f.stroke({{3, 3}, {21, 3}, {21, 21}, {3, 21}}, ink, 1.8f, true); f.stroke({{7, 12.5f}, {11, 16.5f}, {17.5f, 7.5f}}, f.green(), 2.8f); return true;
    case Icon::Sort: f.arrow(7, 21, 7, 3, ink, 2.6f, 6.5f); f.arrow(17, 3, 17, 21, ink, 2.6f, 6.5f); return true;
    case Icon::Star: {
        Pts out;
        for (int i = 0; i < 10; i++) { float q = i % 2 ? 4.4f : 11, a = (i * 36 - 90) * DEG2RAD; out.push_back({12 + q * std::cos(a), 12.8f + q * std::sin(a)}); }
        for (int i = 0; i < 10; i++) f.fill({{12, 12.8f}, out[i], out[(i + 1) % 10]}, f.orange());
        return true; }
    case Icon::Bin:
        f.fill({{3, 4}, {21, 4}, {21, 7}, {3, 7}}, f.grey()); f.fill({{9, 1.5f}, {15, 1.5f}, {15, 4}, {9, 4}}, f.grey());
        f.fill({{5, 8.5f}, {19, 8.5f}, {18, 22.5f}, {6, 22.5f}}, f.greySide()); for (float x : {9.0f, 12.0f, 15.0f}) f.stroke({{x, 11}, {x, 20}}, f.edge(), 1); return true;
    case Icon::Computer:
        f.fill({{2, 3}, {22, 3}, {22, 17}, {2, 17}}, f.grey()); f.fill({{4, 5}, {20, 5}, {20, 15}, {4, 15}}, f.blue()); f.fill({{10, 17}, {14, 17}, {17, 21.5f}, {7, 21.5f}}, f.greySide()); return true;
    case Icon::Restore:
        f.stroke(f.arcPts(12, 13, 8, -150, 150), ink, 2.4f); f.arrow(9.5f, 6, 2.5f, 9.5f, ink, 2.4f, 6.5f); return true;
    case Icon::Rename:
        f.fill({{3, 21}, {5, 15}, {9, 19}}, f.orange()); f.fill({{5, 15}, {16, 4}, {20, 8}, {9, 19}}, f.blue()); f.fill({{16, 4}, {18, 2}, {22, 6}, {20, 8}}, f.greyTop()); return true;
    case Icon::Copy:
        f.fill({{3, 3}, {15, 3}, {15, 17}, {3, 17}}, f.greySide()); f.fill({{8, 7}, {21, 7}, {21, 22}, {8, 22}}, f.greyTop());
        for (int i = 0; i < 3; i++) f.stroke({{11, 11.0f + i * 3.6f}, {18, 11.0f + i * 3.6f}}, f.greySide(), 1.3f);
        return true;
    case Icon::Docs:
        f.fill({{2, 3}, {11, 5}, {11, 21}, {2, 19}}, f.blue()); f.fill({{13, 5}, {22, 3}, {22, 19}, {13, 21}}, f.greyTop());
        for (int i = 0; i < 3; i++) f.stroke({{15.5f, 9.0f + i * 3.6f}, {19.7f, 8.0f + i * 3.6f}}, f.greySide(), 1.3f);
        return true;
    case Icon::AddPicture: case Icon::AddModel: case Icon::AddDrawing: {  // the thing, between two lines of text
        f.stroke({{2, 2}, {22, 2}}, f.grey(), 1.6f); f.stroke({{2, 22}, {15, 22}}, f.grey(), 1.6f);
        Rectangle in = {f.r.x + 4 * s, f.r.y + 4 * s, 16 * s, 16 * s};
        return filledIcon(which == Icon::AddPicture ? Icon::Picture : which == Icon::AddModel ? Icon::Body : Icon::Drawing, in, ink); }
    case Icon::OpenOutside:
        f.stroke({{12, 5}, {4, 5}, {4, 20}, {19, 20}, {19, 13}}, ink, 2); f.arrow(10, 14, 21.5f, 2.5f, f.blue(), 2.4f, 7); return true;
    // ---- drawings: parts list, balloons, details, notes ----
    case Icon::PartsList:
        f.fill({{2, 3}, {22, 3}, {22, 21}, {2, 21}}, f.greyTop()); f.fill({{2, 16.5f}, {22, 16.5f}, {22, 21}, {2, 21}}, f.blue());
        for (float y : {7.5f, 12.0f}) f.stroke({{2, y}, {22, y}}, f.greySide(), 1.1f);
        f.stroke({{8, 3}, {8, 21}}, f.greySide(), 1.1f);
        for (float y : {5.2f, 9.8f, 14.3f}) { f.dot(5, y, 1.2f, f.orange()); f.stroke({{10.5f, y}, {19, y}}, f.edge(), 1.1f); }
        return true;
    case Icon::Balloon:
        f.box(2, 14, 9, 7, 2.5f, false); f.stroke({{7, 16.5f}, {13.5f, 10.5f}}, f.orange(), 1.4f); f.dot(7, 16.8f, 1.6f, f.orange());
        f.dot(16.5f, 7.5f, 6, f.blue()); f.stroke({{14.8f, 6}, {16.9f, 4.4f}, {16.9f, 11}}, f.greyTop(), 1.6f);
        return true;
    case Icon::AutoBalloons:
        f.box(7, 11, 8, 6, 2.5f, false);
        for (int i = 0; i < 3; i++) {
            float x = i == 0 ? 4.5f : i == 1 ? 19.5f : 12, y = i == 2 ? 20.5f : 4.5f;
            f.stroke({{11, 13}, {x, y}}, f.orange(), 1.2f); f.dot(x, y, 3.6f, f.blue()); f.dot(x, y, 1.2f, f.greyTop());
        }
        return true;
    case Icon::DetailView:
        f.fill({{2, 12}, {11, 12}, {11, 22}, {2, 22}}, f.grey()); f.ring(9, 14, 2.6f, 3.8f, 0, 360, f.orange());
        f.stroke({{11, 11.5f}, {12.5f, 9.5f}}, f.orange(), 1.3f); f.dot(16, 7.5f, 6.4f, f.blue()); f.fill({{11, 9}, {16, 9}, {16, 13.7f}, {13, 13.2f}, {11, 11.5f}}, f.greyTop());
        f.ring(16, 7.5f, 5.8f, 7, 0, 360, f.orange());
        return true;
    case Icon::Leader:
        f.stroke({{8, 12}, {12, 7}, {14, 7}}, f.orange(), 1.6f); f.arrow(11, 8.2f, 3, 18.2f, f.orange(), 1.6f, 5);
        for (int i = 0; i < 3; i++) f.stroke({{15.5f, 4.0f + i * 3.6f}, {i == 2 ? 19.5f : 22.5f, 4.0f + i * 3.6f}}, ink, 1.7f);
        f.fill({{9, 19}, {22, 19}, {22, 22}, {9, 22}}, f.grey());
        return true;
    // ---- assemblies ----
    case Icon::Component:
        f.box(2, 13, 9, 9, 3.5f, false); f.box(12, 13, 7.5f, 9, 3.5f, true); f.box(6.5f, 4.5f, 8, 6, 3.2f, true); return true;
    case Icon::MakeComponent:
        f.box(2, 12, 8, 8, 3.2f, false); f.box(11, 12, 7, 8, 3.2f, true);
        f.stroke({{19, 1.5f}, {19, 10.5f}}, f.green(), 3); f.stroke({{14.5f, 6}, {23.5f, 6}}, f.green(), 3); return true;
    case Icon::Lock: case Icon::Unlock: {
        bool open = which == Icon::Unlock;
        f.ring(open ? 16.5f : 12, 9.5f, 3.6f, 6, 180, 360, f.greySide());
        if (!open) f.fill({{15.6f, 9}, {18, 9}, {18, 13}, {15.6f, 13}}, f.greySide());
        f.fill({{open ? 10.5f : 6, 9}, {open ? 12.9f : 8.4f, 9}, {open ? 12.9f : 8.4f, 13}, {open ? 10.5f : 6, 13}}, f.greySide());
        f.fill({{4, 12}, {20, 12}, {20, 22.5f}, {4, 22.5f}}, f.orange()); f.dot(12, 16.2f, 1.7f, f.edge()); f.stroke({{12, 16.5f}, {12, 19.8f}}, f.edge(), 1.5f);
        return true; }
    case Icon::Collide:
        f.fill({{12, 1.5f}, {23.5f, 21.5f}, {0.5f, 21.5f}}, f.red()); f.stroke({{12, 8.5f}, {12, 15}}, f.tone(0xffffff), 2.4f); f.dot(12, 18.3f, 1.5f, f.tone(0xffffff)); return true;
    // ---- the kinds of hole and move, in their dialogs: one colour ----
    case Icon::HoleSimple: f.fill({{3, 4}, {9, 4}, {9, 20}, {3, 20}}, ink); f.fill({{15, 4}, {21, 4}, {21, 20}, {15, 20}}, ink); return true;
    case Icon::HoleBore:
        f.fill({{2, 4}, {6, 4}, {6, 20}, {2, 20}}, ink); f.fill({{5.5f, 11}, {10, 11}, {10, 20}, {5.5f, 20}}, ink);
        f.fill({{18, 4}, {22, 4}, {22, 20}, {18, 20}}, ink); f.fill({{14, 11}, {18.5f, 11}, {18.5f, 20}, {14, 20}}, ink); return true;
    case Icon::HoleSink:
        f.fill({{3, 4}, {9.5f, 11.5f}, {9.5f, 20}, {3, 20}}, ink); f.fill({{21, 4}, {14.5f, 11.5f}, {14.5f, 20}, {21, 20}}, ink); return true;
    case Icon::TipFlat: case Icon::TipAngled:
        f.fill({{3, 4}, {8, 4}, {8, 21}, {3, 21}}, ink); f.fill({{16, 4}, {21, 4}, {21, 21}, {16, 21}}, ink);
        if (which == Icon::TipFlat) f.fill({{7.5f, 14}, {16.5f, 14}, {16.5f, 21}, {7.5f, 21}}, ink);
        else { f.fill({{7.5f, 11}, {12.1f, 16}, {12.1f, 21}, {7.5f, 21}}, ink); f.fill({{16.5f, 11}, {11.9f, 16}, {11.9f, 21}, {16.5f, 21}}, ink); }
        return true;
    case Icon::MoveAlong: f.arrow(1.5f, 12, 22.5f, 12, ink, 2.0f, 6); return true;
    case Icon::MoveTurn: f.stroke(f.arcPts(12, 13, 8.5f, -75, 205), ink, 2.0f); f.arrow(4.6f, 8.6f, 9.6f, 3.4f, ink, 2.0f, 6); return true;
    case Icon::MovePoints:
        f.dot(4.5f, 19.5f, 3.2f, ink); f.dot(19.5f, 4.5f, 3.2f, ink);
        for (int i = 0; i < 3; i++) { float t = 7.6f + i * 3.7f; f.stroke({{t, 24 - t}, {t + 1.9f, 22.1f - t}}, ink, 1.7f); }
        return true;
    default: return false;
    }
}

}  // namespace ui
