// The tool icons. They are drawn by scripts/icons/draw.py and kept as plain shapes in IconData.cpp.
// Here they are painted at exactly the size they get on the screen, with smooth edges, the first time
// they are needed, and kept in one big picture after that.

#include "IconData.h"
#include "Ui.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <vector>

namespace ui {

namespace {
constexpr int kSheet = 1024;   // the big picture, in pixels each way

struct Key {
    int      icon, size, look;  // look: 0 light theme, 1 dark theme, 2 / 3 the same, but can't be used now
    unsigned ink;
    bool operator<(const Key& o) const { return std::tie(icon, size, look, ink) < std::tie(o.icon, o.size, o.look, o.ink); }
};
Texture2D                g_sheet{};
std::map<Key, Rectangle> g_places;
int                      g_x = 0, g_y = 0, g_rowH = 0;  // where the next one goes

struct Rgb { float r, g, b; };
Rgb rgb(int v) { return {(float)(v >> 16 & 255), (float)(v >> 8 & 255), (float)(v & 255)}; }

// Where the shapes of each icon start in the lists
struct Start { int shape, ring, point; };
const Start& startOf(int icon) {
    static const std::vector<Start> starts = [] {
        std::vector<Start> v;
        Start s{0, 0, 0};
        for (int i = 0; i < iconCount; i++) {
            v.push_back(s);
            for (int k = 0; k < iconShapes[i]; k++) {
                int rings = iconShape[s.shape++].rings;
                while (rings-- > 0) s.point += iconRings[s.ring++];
            }
        }
        return v;
    }();
    return starts[icon];
}

// Adds one edge to the sums that say how much of each pixel is inside (added up from left to right later).
void addEdge(std::vector<float>& sum, int n, float x0, float y0, float x1, float y1) {
    if (y0 == y1) return;
    const float dir = y0 < y1 ? 1.0f : -1.0f;
    if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); }
    const float slope = (x1 - x0) / (y1 - y0);
    for (int row = std::max(0, (int)y0); row < std::min(n, (int)std::ceil(y1)); row++) {
        const float a = std::max(y0, (float)row), b = std::min(y1, (float)row + 1);
        if (b <= a) continue;
        const float xa = x0 + (a - y0) * slope, xb = x0 + (b - y0) * slope, d = dir * (b - a);
        const float l = std::clamp(std::min(xa, xb), 0.0f, (float)n), r = std::clamp(std::max(xa, xb), 0.0f, (float)n);
        float* line = &sum[(size_t)row * (n + 2)];
        const int first = (int)l;
        if (r <= (float)first + 1) {  // within one pixel
            const float mid = (l + r) / 2 - (float)first;
            line[first] += d * (1 - mid);
            line[first + 1] += d * mid;
            continue;
        }
        // across several pixels: how much is to the right of the edge, pixel by pixel
        float before = 0;
        for (int px = first; px < n + 1; px++) {
            const float from = std::max(l, (float)px), to = std::min(r, (float)px + 1);
            float in = to > from ? (to - from) / (r - l) * ((float)px + 1 - (from + to) / 2) : 0;  // the part that crosses here
            in += std::clamp(((float)px - l) / (r - l), 0.0f, 1.0f);                                // and what crossed further left
            line[px] += d * (in - before);
            before = in;
            if ((float)px >= r) break;
        }
    }
}

// Paints an icon n x n pixels big.
std::vector<unsigned char> paint(const Key& k) {
    const int   n = k.size;
    const float s = (float)n / 3200.0f;
    std::vector<float> out((size_t)n * n * 4, 0.0f), sum((size_t)n * (n + 2));
    Start at = startOf(k.icon);
    for (int i = 0; i < iconShapes[k.icon]; i++) {
        const IconShape& sh = iconShape[at.shape++];
        std::fill(sum.begin(), sum.end(), 0.0f);
        for (int r = 0; r < sh.rings; r++) {
            const int    count = iconRings[at.ring++];
            const short* p = &iconPoints[at.point * 2];
            for (int a = count - 1, b = 0; b < count; a = b++) addEdge(sum, n, p[a * 2] * s, p[a * 2 + 1] * s, p[b * 2] * s, p[b * 2 + 1] * s);
            at.point += count;
        }
        const int   v = k.look & 1 ? sh.dark : sh.light;
        Rgb c = v < 0 ? rgb((int)k.ink) : rgb(v);
        if (k.look >= 2 && v >= 0) {  // can't be used now: dim grey
            const float grey = (c.r * 3 + c.g * 6 + c.b) / 10, g = k.look & 1 ? grey * 0.24f + 62 : grey * 0.25f + 165;
            c = {g, g, g};
        }
        for (int y = 0; y < n; y++) {
            float in = 0;
            for (int x = 0; x < n; x++) {
                in += sum[(size_t)y * (n + 2) + x];
                const float a = std::min(1.0f, std::fabs(in));
                if (a < 0.002f) continue;
                float* o = &out[((size_t)y * n + x) * 4];
                o[0] += (c.r - o[0]) * a; o[1] += (c.g - o[1]) * a; o[2] += (c.b - o[2]) * a; o[3] += (1 - o[3]) * a;
            }
        }
    }
    std::vector<unsigned char> px(out.size());
    for (size_t i = 0; i < out.size(); i += 4) {
        const float a = out[i + 3];
        for (int c = 0; c < 3; c++) px[i + c] = a > 0 ? (unsigned char)std::lround(std::min(255.0f, out[i + c] / a)) : 0;
        px[i + 3] = (unsigned char)std::lround(a * 255);
    }
    return px;
}

void newSheet() {
    if (g_sheet.id) { rlDrawRenderBatchActive(); UnloadTexture(g_sheet); }  // (what is drawn already still needs it)
    Image blank = GenImageColor(kSheet, kSheet, BLANK);
    g_sheet = LoadTextureFromImage(blank);
    UnloadImage(blank);
    g_places.clear();
    g_x = g_y = g_rowH = 0;
}

Rectangle placeOf(const Key& k) {
    auto it = g_places.find(k);
    if (it != g_places.end()) return it->second;
    if (!g_sheet.id) newSheet();
    if (g_x + k.size > kSheet) { g_x = 0; g_y += g_rowH; g_rowH = 0; }
    if (g_y + k.size > kSheet) newSheet();
    const Rectangle r = {(float)g_x, (float)g_y, (float)k.size, (float)k.size};
    UpdateTextureRec(g_sheet, r, paint(k).data());
    g_x += k.size + 1;
    g_rowH = std::max(g_rowH, k.size + 1);
    return g_places[k] = r;
}

bool same(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b; }
}  // namespace

void icon(Icon which, Rectangle r, Color c) {
    const float side = std::min(r.width, r.height), s = scale();
    Key k;
    k.icon = (int)which;
    k.size = std::clamp((int)std::lround(side * s), 4, 512);
    // the top bar can be dark in a light theme
    const bool dark = same(c, col::appBarText) ? c.r + c.g + c.b > 384 : theme.dark;
    k.look = (dark ? 1 : 0) + (same(c, col::faint) || same(c, col::appBarFaint) ? 2 : 0);
    k.ink = (unsigned)c.r << 16 | (unsigned)c.g << 8 | c.b;
    const Rectangle from = placeOf(k);
    // on whole pixels, so that straight edges stay sharp
    const Rectangle to = {std::round((r.x + (r.width - side) / 2) * s) / s, std::round((r.y + (r.height - side) / 2) * s) / s, k.size / s, k.size / s};
    DrawTexturePro(g_sheet, from, to, {0, 0}, 0, {255, 255, 255, c.a});
}

void unloadIcons() {
    if (g_sheet.id) UnloadTexture(g_sheet);
    g_sheet = {};
    g_places.clear();
    g_x = g_y = g_rowH = 0;
}

}  // namespace ui
