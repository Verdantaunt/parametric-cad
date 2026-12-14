#include "Ui.h"
#include "raymath.h"

#include <cmath>
#include <cstddef>
#include <map>
#include <vector>

extern const unsigned char font_regular[];
extern const std::size_t   font_regular_size;
extern const unsigned char font_semibold[];
extern const std::size_t   font_semibold_size;

namespace ui {

static std::map<int, Font> g_regular, g_bold;
static const int kSizes[] = {12, 13, 14, 15, 16, 18, 20, 22, 26};

void loadFonts() {
    std::vector<int> cps;
    for (int c = 32; c < 256; c++) cps.push_back(c);
    for (int s : kSizes) {
        Font r = LoadFontFromMemory(".ttf", font_regular, (int)font_regular_size, s * 2, cps.data(), (int)cps.size());
        Font b = LoadFontFromMemory(".ttf", font_semibold, (int)font_semibold_size, s * 2, cps.data(), (int)cps.size());
        // Rendered at 2x and scaled down: crisp and smooth.
        SetTextureFilter(r.texture, TEXTURE_FILTER_BILINEAR);
        SetTextureFilter(b.texture, TEXTURE_FILTER_BILINEAR);
        g_regular[s] = r;
        g_bold[s]    = b;
    }
}

void unloadFonts() {
    for (auto& [s, f] : g_regular) UnloadFont(f);
    for (auto& [s, f] : g_bold) UnloadFont(f);
    g_regular.clear();
    g_bold.clear();
}

static const Font& pick(int size, Weight w) {
    auto& m = (w == Weight::Bold) ? g_bold : g_regular;
    if (m.empty()) {
        static Font def = GetFontDefault();
        return def;
    }
    auto it = m.lower_bound(size);
    if (it == m.end()) --it;
    return it->second;
}

void text(const std::string& s, float x, float y, int size, Color c, Weight w) {
    DrawTextEx(pick(size, w), s.c_str(), {std::round(x), std::round(y)}, (float)size, 0.0f, c);
}

float textWidth(const std::string& s, int size, Weight w) {
    return MeasureTextEx(pick(size, w), s.c_str(), (float)size, 0.0f).x;
}

void textCentered(const std::string& s, Rectangle r, int size, Color c, Weight w) {
    float tw = textWidth(s, size, w);
    text(s, r.x + (r.width - tw) / 2, r.y + (r.height - size) / 2 - 1, size, c, w);
}

// ---------------------------------------------------------------------------
// Icons: simple line drawings on a 24x24 grid, scaled into the rectangle.
// ---------------------------------------------------------------------------
namespace {
struct Pen {
    Rectangle r;
    Color     c;
    float     s;
    float     w;
    Vector2 p(float x, float y) const { return {r.x + x * s, r.y + y * s}; }
    void line(float x1, float y1, float x2, float y2) const { DrawLineEx(p(x1, y1), p(x2, y2), w, c); }
    void rect(float x, float y, float ww, float hh) const {
        line(x, y, x + ww, y); line(x + ww, y, x + ww, y + hh);
        line(x + ww, y + hh, x, y + hh); line(x, y + hh, x, y);
    }
    void fillRect(float x, float y, float ww, float hh, Color fc) const { DrawRectangleV(p(x, y), {ww * s, hh * s}, fc); }
    void circle(float x, float y, float rad) const { DrawRing(p(x, y), rad * s - w / 2, rad * s + w / 2, 0, 360, 48, c); }
    void arc(float x, float y, float rad, float a0, float a1) const {
        DrawRing(p(x, y), rad * s - w / 2, rad * s + w / 2, a0, a1, 32, c);
    }
    void fillCircle(float x, float y, float rad) const { DrawCircleV(p(x, y), rad * s, c); }
    void tri(float x1, float y1, float x2, float y2, float x3, float y3) const {
        Vector2 a = p(x1, y1), b = p(x2, y2), cc = p(x3, y3);
        // raylib wants counter-clockwise order; draw both to be safe
        DrawTriangle(a, b, cc, c);
        DrawTriangle(a, cc, b, c);
    }
    void arrowHead(float x, float y, float dx, float dy) const {  // tip at (x,y), pointing along (dx,dy)
        float l = std::sqrt(dx * dx + dy * dy);
        dx /= l; dy /= l;
        float bx = x - dx * 4, by = y - dy * 4;
        tri(x, y, bx - dy * 3, by + dx * 3, bx + dy * 3, by - dx * 3);
    }
};
}  // namespace

void icon(Icon which, Rectangle r, Color c) {
    float s = std::min(r.width, r.height) / 24.0f;
    Rectangle sq = {r.x + (r.width - 24 * s) / 2, r.y + (r.height - 24 * s) / 2, 24 * s, 24 * s};
    Pen p{sq, c, s, std::max(1.4f, 1.6f * s)};
    Color soft = Fade(c, 0.18f);
    Color blue = {0, 120, 212, 255};

    switch (which) {
    case Icon::New:
        p.line(6, 3, 14, 3); p.line(14, 3, 19, 8); p.line(19, 8, 19, 21); p.line(19, 21, 6, 21); p.line(6, 21, 6, 3);
        p.line(14, 3, 14, 8); p.line(14, 8, 19, 8);
        break;
    case Icon::Open:
        p.line(3, 6, 9, 6); p.line(9, 6, 11, 8); p.line(11, 8, 20, 8); p.line(20, 8, 20, 11);
        p.line(3, 6, 3, 19); p.line(3, 19, 18, 19); p.line(18, 19, 21, 11); p.line(21, 11, 6, 11); p.line(6, 11, 3, 19);
        break;
    case Icon::Save:
        p.line(4, 4, 17, 4); p.line(17, 4, 20, 7); p.line(20, 7, 20, 20); p.line(20, 20, 4, 20); p.line(4, 20, 4, 4);
        p.rect(8, 4, 8, 5); p.rect(7, 13, 10, 7);
        break;
    case Icon::Export:
        p.line(4, 10, 4, 20); p.line(4, 20, 20, 20); p.line(20, 20, 20, 10);
        p.line(12, 15, 12, 4); p.arrowHead(12, 3, 0, -1);
        break;
    case Icon::Undo:
        p.arc(13, 13, 7, 200, 450);
        p.arrowHead(5, 12, -0.4f, 1);
        break;
    case Icon::Redo:
        p.arc(11, 13, 7, -90, 160 + 180);
        p.arrowHead(19, 12, 0.4f, 1);
        break;
    case Icon::Sketch:
        p.rect(3, 6, 13, 13);
        p.line(10, 15, 20, 5); p.line(20, 5, 22, 7); p.line(22, 7, 12, 17); p.line(12, 17, 9, 18); p.line(9, 18, 10, 15);
        break;
    case Icon::Extrude: {
        // a box rising from a flat outline
        p.fillRect(5, 11, 12, 9, soft);
        p.rect(5, 11, 12, 9);
        p.line(5, 11, 9, 7); p.line(17, 11, 21, 7); p.line(9, 7, 21, 7); p.line(21, 7, 21, 16); p.line(17, 20, 21, 16);
        Pen b = p; b.c = blue;
        b.line(13, 15, 13, 2); b.arrowHead(13, 1, 0, -1);
        break;
    }
    case Icon::Revolve: {
        p.line(12, 2, 12, 22);
        p.arc(12, 12, 8, 200, 520);
        Pen b = p; b.c = blue;
        b.arrowHead(4.5f, 9, -0.3f, -1);
        p.fillRect(14, 8, 4, 8, soft);
        p.rect(14, 8, 4, 8);
        break;
    }
    case Icon::Pattern:
        p.fillRect(3, 9, 5, 6, soft); p.rect(3, 9, 5, 6);
        p.rect(10, 9, 5, 6); p.rect(17, 9, 5, 6);
        p.line(3, 19, 21, 19); p.arrowHead(22, 19, 1, 0);
        break;
    case Icon::Mirror:
        for (int i = 0; i < 6; i++) p.line(12, 2 + i * 3.6f, 12, 3.8f + i * 3.6f);
        p.tri(3, 18, 10, 18, 10, 7);
        p.line(21, 18, 14, 18); p.line(14, 18, 14, 7); p.line(14, 7, 21, 18);
        break;
    case Icon::Measure:
        p.line(3, 16, 15, 4); p.line(15, 4, 21, 10); p.line(21, 10, 9, 22); p.line(9, 22, 3, 16);
        p.line(7, 12, 9, 14); p.line(10, 9, 13, 12); p.line(13, 6, 15, 8);
        break;
    case Icon::Fit:
        p.line(3, 8, 3, 3); p.line(3, 3, 8, 3); p.line(16, 3, 21, 3); p.line(21, 3, 21, 8);
        p.line(21, 16, 21, 21); p.line(21, 21, 16, 21); p.line(8, 21, 3, 21); p.line(3, 21, 3, 16);
        p.rect(8, 8, 8, 8);
        break;
    case Icon::Home:
        p.line(3, 12, 12, 4); p.line(12, 4, 21, 12); p.line(6, 10, 6, 20); p.line(18, 10, 18, 20);
        p.line(6, 20, 18, 20); p.rect(10, 14, 4, 6);
        break;
    case Icon::Line:
        p.line(4, 19, 20, 5); p.fillCircle(4, 19, 2.2f); p.fillCircle(20, 5, 2.2f);
        break;
    case Icon::Loft:
        // square at the bottom blending into a circle on top
        p.line(4, 15, 12, 19); p.line(12, 19, 20, 15); p.line(4, 15, 12, 12); p.line(12, 12, 20, 15);
        p.circle(12, 6, 5);
        p.line(4, 15, 7, 6); p.line(20, 15, 17, 6);
        break;
    case Icon::Arc:
        p.arc(12, 19, 9, 200, 340);
        p.fillCircle(12 + 9 * std::cos(200 * DEG2RAD), 19 + 9 * std::sin(200 * DEG2RAD), 2);
        p.fillCircle(12 + 9 * std::cos(340 * DEG2RAD), 19 + 9 * std::sin(340 * DEG2RAD), 2);
        break;
    case Icon::Rect:
        p.rect(3, 6, 18, 12); p.fillCircle(3, 6, 2); p.fillCircle(21, 18, 2);
        break;
    case Icon::Circle:
        p.circle(12, 12, 8.5f); p.fillCircle(12, 12, 1.8f);
        break;
    case Icon::Slot:
        p.arc(7, 12, 5, 90, 270); p.arc(17, 12, 5, -90, 90);
        p.line(7, 7, 17, 7); p.line(7, 17, 17, 17);
        p.fillCircle(7, 12, 1.5f); p.fillCircle(17, 12, 1.5f);
        break;
    case Icon::Polygon: {
        for (int i = 0; i < 6; i++) {
            float a0 = (90 + i * 60) * DEG2RAD, a1 = (90 + (i + 1) * 60) * DEG2RAD;
            p.line(12 + 9 * std::cos(a0), 12 + 9 * std::sin(a0), 12 + 9 * std::cos(a1), 12 + 9 * std::sin(a1));
        }
        p.fillCircle(12, 12, 1.5f);
        break;
    }
    case Icon::Select:
        p.tri(6, 3, 6, 19, 11, 14);
        p.tri(6, 3, 11, 14, 17, 14);
        p.line(10, 14, 14, 21);
        break;
    case Icon::Delete:
        p.line(4, 6, 20, 6); p.line(9, 6, 9, 3); p.line(9, 3, 15, 3); p.line(15, 3, 15, 6);
        p.line(6, 6, 7, 21); p.line(7, 21, 17, 21); p.line(17, 21, 18, 6);
        p.line(10, 10, 10, 17); p.line(14, 10, 14, 17);
        break;
    case Icon::LookAt:
        p.rect(4, 4, 16, 16); p.fillRect(4, 4, 16, 16, soft);
        p.line(12, 8, 12, 16); p.line(8, 12, 16, 12);
        break;
    case Icon::Finish: {
        Pen g = p; g.c = {40, 150, 80, 255}; g.w *= 1.6f;
        g.line(4, 13, 10, 19); g.line(10, 19, 20, 5);
        break;
    }
    case Icon::Plane:
        p.line(3, 16, 9, 7); p.line(9, 7, 21, 7); p.line(21, 7, 15, 16); p.line(15, 16, 3, 16);
        break;
    case Icon::Body:
        p.fillRect(5, 9, 11, 11, soft); p.rect(5, 9, 11, 11);
        p.line(5, 9, 9, 5); p.line(16, 9, 20, 5); p.line(9, 5, 20, 5); p.line(20, 5, 20, 16); p.line(16, 20, 20, 16);
        break;
    case Icon::Eye:
        p.arc(12, 17, 10, 210, 330); p.arc(12, 7, 10, 30, 150); p.fillCircle(12, 12, 2.6f);
        break;
    case Icon::EyeOff:
        p.arc(12, 17, 10, 210, 330); p.arc(12, 7, 10, 30, 150); p.line(5, 19, 19, 5);
        break;
    case Icon::Folder:
        p.line(3, 6, 9, 6); p.line(9, 6, 11, 8); p.line(11, 8, 21, 8); p.line(21, 8, 21, 19);
        p.line(21, 19, 3, 19); p.line(3, 19, 3, 6);
        break;
    case Icon::Fillet: {
        p.line(4, 20, 4, 12); p.line(12, 4, 20, 4); p.line(4, 20, 20, 20); p.line(20, 20, 20, 4);
        Pen b = p; b.c = blue;
        b.arc(12, 12, 8, 180, 270);
        break;
    }
    case Icon::Chamfer: {
        p.line(4, 20, 4, 11); p.line(13, 4, 20, 4); p.line(4, 20, 20, 20); p.line(20, 20, 20, 4);
        Pen b = p; b.c = blue;
        b.line(4, 11, 13, 4);
        break;
    }
    case Icon::Shell:
        p.line(3, 6, 3, 20); p.line(3, 20, 21, 20); p.line(21, 20, 21, 6);
        p.line(6, 6, 6, 17); p.line(6, 17, 18, 17); p.line(18, 17, 18, 6);
        p.line(3, 6, 6, 6); p.line(18, 6, 21, 6);
        p.fillRect(3, 17, 18, 3, soft);
        break;
    case Icon::Text:
        p.line(5, 5, 19, 5); p.line(12, 5, 12, 20); p.line(9, 20, 15, 20); p.line(5, 5, 5, 8); p.line(19, 5, 19, 8);
        break;
    case Icon::Offset: {
        p.rect(8, 8, 8, 8);
        Pen b = p; b.c = blue;
        b.arc(8, 8, 4, 180, 270); b.arc(16, 8, 4, 270, 360); b.arc(16, 16, 4, 0, 90); b.arc(8, 16, 4, 90, 180);
        b.line(8, 4, 16, 4); b.line(20, 8, 20, 16); b.line(16, 20, 8, 20); b.line(4, 16, 4, 8);
        break;
    }
    case Icon::Cut:
        p.rect(4, 4, 16, 16);
        { Pen rr = p; rr.c = {210, 60, 50, 255}; rr.line(8, 12, 16, 12); }
        break;
    }
}

}  // namespace ui
