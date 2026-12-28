#include "Drawing.h"
#include "DrawTurned.h"
#include "Fits.h"
#include "Render.h"
#include "SheetMetal.h"

#include "raymath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <numeric>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace dwg {

const float kScales[] = {10, 5, 2, 1, 0.5f, 0.2f, 0.1f, 0.05f, 0.02f, 0.01f};
const int   kScaleCount = sizeof(kScales) / sizeof(kScales[0]);

const char* const kGeneralTol[5] = {"", "ISO 2768-f", "ISO 2768-m", "ISO 2768-c", "ISO 2768-v"};

const char* const kStyleNames[4] = {"Visible lines", "Visible and hidden", "Shaded", "Shaded and hidden"};
const char* const kOrientNames[10] = {"Front", "Back", "Top", "Bottom", "Left", "Right", "Corner, front right", "Corner, front left", "Corner, back right", "Corner, back left"};

std::string slotName(const DrawingSheet& sheet, int slot) {
    if (slot < FirstExtra) return std::string(viewName(slot)) + " view";
    if (slot - FirstExtra >= (int)sheet.views.size()) return "View";
    const DrawingView& v = sheet.views[slot - FirstExtra];
    if (v.kind == 0) return "Section " + v.letter + "-" + v.letter;
    if (v.kind == 1) return "Detail " + v.letter;
    if (v.kind == 2 && v.sheet > 0) return "Flat pattern";
    if (v.kind == 2) return kOrientNames[std::clamp(v.orient, 0, 9)] + std::string(" view");
    return std::string("Projected view, ") + (v.b.y > 0 ? "above" : v.b.y < 0 ? "below" : "") + (v.b.x && v.b.y ? " " : "") + (v.b.x > 0 ? "right" : v.b.x < 0 ? "left" : "");
}

const char* viewName(int view) {
    static const char* names[4] = {"Front", "Top", "Side", "Isometric"};
    return view >= 0 && view < 4 ? names[view] : "";
}

std::string scaleText(float s) {
    char buf[32];
    if (s >= 1) std::snprintf(buf, sizeof buf, "%g:1", s);
    else std::snprintf(buf, sizeof buf, "1:%g", std::round(1 / s));
    return buf;
}

const char* paperName(int paper) {
    static const char* n[kPaperCount] = {"A4", "A3", "A2", "A1", "A0", "ANSI A", "ANSI B", "ANSI C", "ANSI D"};
    return n[std::clamp(paper, 0, kPaperCount - 1)];
}

Vector2 paperSize(int paper, bool portrait) {
    static const Vector2 s[kPaperCount] = {{297, 210}, {420, 297}, {594, 420}, {841, 594}, {1189, 841}, {279.4f, 215.9f}, {431.8f, 279.4f}, {558.8f, 431.8f}, {863.6f, 558.8f}};
    Vector2 p = s[std::clamp(paper, 0, kPaperCount - 1)];
    return portrait ? Vector2{p.y, p.x} : p;
}

float fitScale(float most) {
    for (int i = 0; i < kScaleCount; i++)
        if (kScales[i] <= most) return kScales[i];
    return kScales[kScaleCount - 1];
}

void viewAxes(int view, Vector3& u, Vector3& v, Vector3& dir) {
    // The same directions as the 3D view's Front / Top / Right buttons (Y is up).
    switch (view) {
    case Front: u = {1, 0, 0};  v = {0, 1, 0};  dir = {0, 0, -1}; return;
    case Top:   u = {1, 0, 0};  v = {0, 0, -1}; dir = {0, -1, 0}; return;
    case Side:  u = {0, 0, -1}; v = {0, 1, 0};  dir = {-1, 0, 0}; return;
    default: {
        Axes a = orientAxes(kFlatOrients);  // from the front right, above
        u = a.u;
        v = a.v;
        dir = a.dir;
        return;
    }
    }
}

Axes orientAxes(int orient) {
    switch (orient) {
    case 0: return {{1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    case 1: return {{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    case 2: return {{1, 0, 0}, {0, 0, -1}, {0, -1, 0}};
    case 3: return {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
    case 4: return {{0, 0, 1}, {0, 1, 0}, {1, 0, 0}};
    case 5: return {{0, 0, -1}, {0, 1, 0}, {-1, 0, 0}};
    default: {
        // True isometric, from one of the corners above
        static const float yaws[4] = {45, -45, 135, -135};
        float yaw = yaws[std::clamp(orient - kFlatOrients, 0, 3)] * DEG2RAD, pitch = std::asin(1 / std::sqrt(3.0f));
        Axes a;
        a.dir = {-std::cos(pitch) * std::sin(yaw), -std::sin(pitch), -std::cos(pitch) * std::cos(yaw)};
        a.u = Vector3Normalize(Vector3CrossProduct(a.dir, {0, 1, 0}));
        a.v = Vector3CrossProduct(a.u, a.dir);
        return a;
    }
    }
}

// ---------------------------------------------------------------------------
// Hidden line removal
// ---------------------------------------------------------------------------
namespace {

struct Key3 {
    int64_t x, y, z;
    bool operator==(const Key3& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct Key3Hash {
    size_t operator()(const Key3& k) const {
        return (size_t)(k.x * 73856093LL) ^ (size_t)(k.y * 19349663LL) ^ (size_t)(k.z * 83492791LL);
    }
};

struct EdgeInfo {
    int a = 0, b = 0;
    int t[2] = {-1, -1};
    int count = 0;
};

// Front-facing triangles flattened into the view, binned in a grid for quick "what is in front of this point".
struct Occluders {
    struct Tri { Vector2 p[3]; float d[3]; };
    std::vector<Tri> tris;
    std::vector<std::vector<int>> cells;
    Vector2 lo{}, hi{};
    int nx = 1, ny = 1;
    float cw = 1, ch = 1;

    void build(Vector2 lo_, Vector2 hi_) {
        lo = lo_;
        hi = hi_;
        float w = std::max(hi.x - lo.x, 1e-3f), h = std::max(hi.y - lo.y, 1e-3f);
        int n = (int)std::clamp(std::sqrt((float)tris.size()) * 1.5f, 8.0f, 160.0f);
        nx = std::max(1, (int)(n * w / std::max(w, h)));
        ny = std::max(1, (int)(n * h / std::max(w, h)));
        cw = w / nx;
        ch = h / ny;
        cells.assign((size_t)nx * ny, {});
        for (int i = 0; i < (int)tris.size(); i++) {
            const Tri& t = tris[i];
            float x0 = std::min({t.p[0].x, t.p[1].x, t.p[2].x}), x1 = std::max({t.p[0].x, t.p[1].x, t.p[2].x});
            float y0 = std::min({t.p[0].y, t.p[1].y, t.p[2].y}), y1 = std::max({t.p[0].y, t.p[1].y, t.p[2].y});
            int cx0 = std::clamp((int)((x0 - lo.x) / cw), 0, nx - 1), cx1 = std::clamp((int)((x1 - lo.x) / cw), 0, nx - 1);
            int cy0 = std::clamp((int)((y0 - lo.y) / ch), 0, ny - 1), cy1 = std::clamp((int)((y1 - lo.y) / ch), 0, ny - 1);
            for (int y = cy0; y <= cy1; y++)
                for (int x = cx0; x <= cx1; x++) cells[(size_t)y * nx + x].push_back(i);
        }
    }

    // How deep the part is at point p (very far = nothing there)
    float nearest(Vector2 p) const {
        int cx = (int)((p.x - lo.x) / cw), cy = (int)((p.y - lo.y) / ch);
        float best = 1e30f;
        if (p.x < lo.x || p.y < lo.y || cx >= nx || cy >= ny) return best;
        for (int i : cells[(size_t)cy * nx + cx]) {
            const Tri& t = tris[i];
            Vector2 a = t.p[0], b = t.p[1], c = t.p[2];
            float den = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
            if (std::fabs(den) < 1e-12f) continue;
            float w0 = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / den;
            float w1 = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / den;
            float w2 = 1 - w0 - w1;
            if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;
            best = std::min(best, w0 * t.d[0] + w1 * t.d[1] + w2 * t.d[2]);
        }
        return best;
    }

    // Is something nearer than `depth` at point p? A point can land right on the joint of two triangles, which is inside
    // neither of them: then it is covered if everything around it is.
    bool covered(Vector2 p, float depth, float eps) const {
        if (inside(p, depth, eps)) return true;
        const float r = (hi.x - lo.x + hi.y - lo.y) * 1e-5f;
        return inside({p.x + r, p.y + r * 0.4f}, depth, eps) && inside({p.x - r, p.y - r * 0.4f}, depth, eps) &&
               inside({p.x - r * 0.4f, p.y + r}, depth, eps) && inside({p.x + r * 0.4f, p.y - r}, depth, eps);
    }

    bool inside(Vector2 p, float depth, float eps) const {
        int cx = (int)((p.x - lo.x) / cw), cy = (int)((p.y - lo.y) / ch);
        if (cx < 0 || cy < 0 || cx >= nx || cy >= ny) return false;
        for (int i : cells[(size_t)cy * nx + cx]) {
            const Tri& t = tris[i];
            Vector2 a = t.p[0], b = t.p[1], c = t.p[2];
            float den = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
            if (std::fabs(den) < 1e-12f) continue;
            float w0 = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / den;
            float w1 = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / den;
            float w2 = 1 - w0 - w1;
            const float in = 1e-5f;  // strictly inside: a point on the triangle's own edge is not covered by it
            if (w0 < in || w1 < in || w2 < in) continue;
            float d = w0 * t.d[0] + w1 * t.d[1] + w2 * t.d[2];
            if (d < depth - eps) return true;
        }
        return false;
    }
};

float segPointDist(Vector2 p, Vector2 a, Vector2 b) {
    Vector2 ab = Vector2Subtract(b, a);
    float l2 = Vector2DotProduct(ab, ab);
    float t = l2 > 0 ? std::clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / l2, 0.0f, 1.0f) : 0;
    return Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t)));
}

// Points that land in the same place get exactly the same place. The top and bottom rim of a hole never quite do, and by how
// much depends on the machine; left alone the rim falls to pieces.
struct Weld {
    float tol;
    std::map<std::pair<int64_t, int64_t>, std::vector<Vector2>> known;
    Vector2 operator()(Vector2 p) {
        const int64_t x = (int64_t)std::floor(p.x / tol), y = (int64_t)std::floor(p.y / tol);
        for (int64_t i = x - 1; i <= x + 1; i++)
            for (int64_t j = y - 1; j <= y + 1; j++) {
                auto it = known.find({i, j});
                if (it == known.end()) continue;
                for (Vector2 q : it->second) if (Vector2Distance(p, q) < tol) return q;
            }
        known[{x, y}].push_back(p);
        return p;
    }
};

// Join segments that share ends into polylines.
std::vector<std::vector<Vector2>> chain(std::vector<std::pair<Vector2, Vector2>> segs, float tol) {
    Weld weld{tol, {}};
    for (auto& s : segs) s = {weld(s.first), weld(s.second)};
    auto key = [&](Vector2 p) { return std::make_pair((int64_t)std::llround(p.x / tol), (int64_t)std::llround(p.y / tol)); };
    std::map<std::pair<int64_t, int64_t>, std::vector<int>> at;
    for (int i = 0; i < (int)segs.size(); i++) {
        at[key(segs[i].first)].push_back(i);
        at[key(segs[i].second)].push_back(i);
    }
    std::vector<bool> used(segs.size(), false);
    std::vector<std::vector<Vector2>> out;
    auto next = [&](Vector2 end, int& seg, bool& reversed) {
        auto it = at.find(key(end));
        if (it == at.end() || it->second.size() != 2) return false;  // stop at forks
        for (int s : it->second)
            if (!used[s]) {
                seg = s;
                reversed = key(segs[s].second) == key(end);
                return true;
            }
        return false;
    };
    for (int i = 0; i < (int)segs.size(); i++) {
        if (used[i]) continue;
        used[i] = true;
        std::vector<Vector2> line = {segs[i].first, segs[i].second};
        for (int dir = 0; dir < 2; dir++) {
            for (;;) {
                int s;
                bool rev;
                if (!next(line.back(), s, rev)) break;
                used[s] = true;
                line.push_back(rev ? segs[s].first : segs[s].second);
            }
            std::reverse(line.begin(), line.end());
        }
        // drop points in the middle of straight runs
        std::vector<Vector2> simple;
        for (size_t k = 0; k < line.size(); k++) {
            if (simple.size() >= 2 && k + 0 < line.size()) {
                Vector2 a = simple[simple.size() - 2], b = simple.back(), c = line[k];
                Vector2 ab = Vector2Subtract(b, a), bc = Vector2Subtract(c, b);
                float cr = ab.x * bc.y - ab.y * bc.x;
                if (std::fabs(cr) < 1e-6f * Vector2Length(ab) * Vector2Length(bc) + 1e-12f && Vector2DotProduct(ab, bc) > 0) {
                    simple.back() = c;
                    continue;
                }
            }
            simple.push_back(line[k]);
        }
        out.push_back(simple);
    }
    return out;
}

// Straight pieces that lie on the same line and touch or overlap become one piece (a circle seen
// edge-on is many short pieces on top of each other).
std::vector<std::pair<Vector2, Vector2>> mergeCollinear(const std::vector<std::pair<Vector2, Vector2>>& segs, float tol) {
    struct Item { float t0, t1; Vector2 dir, base; };
    std::map<std::pair<int64_t, int64_t>, std::vector<Item>> lines;
    std::vector<std::pair<Vector2, Vector2>> out;
    for (const auto& [a, b] : segs) {
        Vector2 d = Vector2Subtract(b, a);
        float L = Vector2Length(d);
        if (L < 1e-9f) continue;
        d = Vector2Scale(d, 1 / L);
        if (d.x < -1e-3f || (std::fabs(d.x) <= 1e-3f && d.y < 0)) d = Vector2Negate(d);  // one way along each line, also when an upright one leans by a hair
        float ang = std::atan2(d.y, d.x);
        float off = d.x * a.y - d.y * a.x;  // distance of the line from the origin
        std::pair<int64_t, int64_t> key = std::make_pair((int64_t)std::llround(ang / 2e-4f), (int64_t)std::llround(off / tol));
        if (!lines.count(key)) {  // a line known by a number just beside it is the same line
            bool found = false;
            for (int64_t i = -1; i <= 1 && !found; i++)
                for (int64_t j = -1; j <= 1 && !found; j++) {
                    auto it = lines.find({key.first + i, key.second + j});
                    if (it == lines.end()) continue;
                    const Item& l = it->second[0];
                    auto away = [&](Vector2 p) { p = Vector2Subtract(p, l.base); return std::fabs(l.dir.x * p.y - l.dir.y * p.x); };
                    if (away(a) < tol && away(b) < tol) { key = it->first; found = true; }
                }
        }
        // the line's own direction and base, so all pieces share one parameter
        auto& v = lines[key];
        Vector2 dir = v.empty() ? d : v[0].dir, base = v.empty() ? Vector2{-dir.y * off, dir.x * off} : v[0].base;
        float t0 = Vector2DotProduct(Vector2Subtract(a, base), dir), t1 = Vector2DotProduct(Vector2Subtract(b, base), dir);
        v.push_back({std::min(t0, t1), std::max(t0, t1), dir, base});
    }
    for (auto& [key, v] : lines) {
        std::sort(v.begin(), v.end(), [](const Item& x, const Item& y) { return x.t0 < y.t0; });
        float s0 = v[0].t0, s1 = v[0].t1;
        Vector2 dir = v[0].dir, base = v[0].base;
        auto emit = [&]() { out.push_back({Vector2Add(base, Vector2Scale(dir, s0)), Vector2Add(base, Vector2Scale(dir, s1))}); };
        for (size_t i = 1; i < v.size(); i++) {
            if (v[i].t0 <= s1 + tol) s1 = std::max(s1, v[i].t1);
            else { emit(); s0 = v[i].t0; s1 = v[i].t1; }
        }
        emit();
    }
    return out;
}

// Hidden lines of rounded parts come in bundles: the inside corner of a thin wall is many edges a hair apart, each broken
// off somewhere. On paper that is one line. Keeps the longest, joins what goes on across a small gap, and drops crumbs
// that hang in the air.
std::vector<std::vector<Vector2>> tidyHidden(std::vector<std::vector<Vector2>> lines, const std::vector<std::vector<Vector2>>& visible, float diag) {
    const float tol = diag * 2.5e-3f;
    auto length = [](const std::vector<Vector2>& l) {
        float sum = 0;
        for (size_t i = 0; i + 1 < l.size(); i++) sum += Vector2Distance(l[i], l[i + 1]);
        return sum;
    };
    auto joinEnds = [&]() {
        for (bool more = true; more;) {
            more = false;
            for (size_t i = 0; i < lines.size() && !more; i++)
                for (size_t k = i + 1; k < lines.size() && !more; k++)
                    for (int way = 0; way < 4 && !more; way++) {
                        std::vector<Vector2>&a = lines[i], &b = lines[k];
                        const Vector2 pa = way & 1 ? a.front() : a.back(), pb = way & 2 ? b.back() : b.front();
                        if (std::fabs(pa.x - pb.x) > tol || std::fabs(pa.y - pb.y) > tol) continue;
                        const Vector2 da = way & 1 ? Vector2Subtract(a[0], a[1]) : Vector2Subtract(a.back(), a[a.size() - 2]);
                        const Vector2 db = way & 2 ? Vector2Subtract(b[b.size() - 2], b.back()) : Vector2Subtract(b[1], b[0]);
                        if (Vector2DotProduct(Vector2Normalize(da), Vector2Normalize(db)) < 0.97f) continue;
                        if (way & 1) std::reverse(a.begin(), a.end());
                        if (way & 2) std::reverse(b.begin(), b.end());
                        a.insert(a.end(), b.begin() + (Vector2Equals(a.back(), b.front()) ? 1 : 0), b.end());
                        lines.erase(lines.begin() + k);
                        more = true;
                    }
        }
    };
    if (lines.size() > 1500) return lines;  // a picture made of hidden lines: nobody sees one from the other anyway
    joinEnds();

    struct Kept { Vector2 a, b, dir; };
    std::vector<Kept> kept;
    std::sort(lines.begin(), lines.end(), [&](const auto& a, const auto& b) { return length(a) > length(b); });
    std::vector<std::vector<Vector2>> out;
    for (const auto& l : lines) {
        std::vector<Vector2> run;
        const size_t before = kept.size();
        auto flush = [&]() {
            if (run.size() > 1) {
                for (size_t i = 0; i + 1 < run.size(); i++) kept.push_back({run[i], run[i + 1], Vector2Normalize(Vector2Subtract(run[i + 1], run[i]))});
                out.push_back(run);
            }
            run.clear();
        };
        for (size_t i = 0; i + 1 < l.size(); i++) {
            const Vector2 dir = Vector2Normalize(Vector2Subtract(l[i + 1], l[i]));
            const int n = std::clamp((int)std::ceil(Vector2Distance(l[i], l[i + 1]) / (tol * 2)), 1, 200);
            for (int k = 0; k < n; k++) {
                const Vector2 p = Vector2Lerp(l[i], l[i + 1], (k + 0.5f) / n);
                bool there = false;
                for (size_t q = 0; q < before && !there; q++)
                    there = std::fabs(Vector2DotProduct(kept[q].dir, dir)) > 0.97f && segPointDist(p, kept[q].a, kept[q].b) < tol;
                if (there) { flush(); continue; }
                if (run.empty()) run.push_back(Vector2Lerp(l[i], l[i + 1], (float)k / n));
                const Vector2 to = k + 1 == n ? l[i + 1] : Vector2Lerp(l[i], l[i + 1], (k + 1.0f) / n);
                if (k > 0 && run.size() > 1) run.back() = to;
                else run.push_back(to);
            }
        }
        flush();
    }
    lines.swap(out);
    joinEnds();

    out.clear();
    for (size_t i = 0; i < lines.size(); i++) {
        const auto& l = lines[i];
        if (length(l) < diag * 0.03f && Vector2Distance(l.front(), l.back()) > tol) {
            auto touches = [&](Vector2 p) {
                for (const auto& v : visible)
                    for (size_t k = 0; k + 1 < v.size(); k++) if (segPointDist(p, v[k], v[k + 1]) < tol) return true;
                for (size_t o = 0; o < lines.size(); o++) {
                    if (o == i) continue;
                    for (size_t k = 0; k + 1 < lines[o].size(); k++) if (segPointDist(p, lines[o][k], lines[o][k + 1]) < tol) return true;
                }
                return false;
            };
            if (!touches(l.front()) || !touches(l.back())) continue;
        }
        out.push_back(l);
    }
    return out;
}

}  // namespace

ViewGeom projectView(const std::vector<Triangle3>& tris, int view) {
    auto m = std::make_shared<Mesh>();
    m->tris = tris;
    m->body.assign(tris.size(), 1);
    Axes a;
    viewAxes(view, a.u, a.v, a.dir);
    return projectMesh(m, a);
}

// The circle through three points. False when they are on a line.
static bool circleThrough(Vector2 a, Vector2 b, Vector2 c, Vector2& m, float& r) {
    Vector2 p = Vector2Subtract(b, a), q = Vector2Subtract(c, a);
    float d = 2 * (p.x * q.y - p.y * q.x), pp = Vector2DotProduct(p, p), qq = Vector2DotProduct(q, q);
    if (std::fabs(d) < 1e-9f * (pp + qq)) return false;
    m = {(q.y * pp - p.y * qq) / d, (p.x * qq - q.x * pp) / d};
    r = Vector2Length(m);
    m = Vector2Add(m, a);
    return true;
}

// Round pieces in the lines you see (a fillet from the side), and the straight pieces between them.
static void findArcs(ViewGeom& g, float diag) {
    for (std::vector<Vector2> line : g.visible) {
        const int n = (int)line.size();
        if (n > 3 && Vector2Distance(line.front(), line.back()) < diag * 1e-4f) {  // closed: start after its longest piece, never inside an arc
            int from = 0;
            for (int i = 1; i + 1 < n; i++) if (Vector2Distance(line[i], line[i + 1]) > Vector2Distance(line[from], line[from + 1]) * 1.001f) from = i;
            line.pop_back();
            std::rotate(line.begin(), line.begin() + (from + 1) % (n - 1), line.end());
            line.push_back(line.front());
        }
        for (int i = 0; i + 1 < n;) {
            int end = i;
            Vector2 c{};
            float r = 0, sweep = 0;
            if (i + 4 < n && circleThrough(line[i], line[i + 2], line[i + 4], c, r) && r < diag * 2 && r > diag * 5e-4f) {
                const float tol = r * 2e-3f + 1e-3f, step = Vector2Distance(line[i + 1], line[i + 2]);
                int way = 0;
                for (int k = i; k + 1 < n; k++) {
                    float len = Vector2Distance(line[k], line[k + 1]);
                    if (std::fabs(Vector2Distance(line[k], c) - r) > tol || std::fabs(Vector2Distance(line[k + 1], c) - r) > tol) break;
                    if (len > step * 1.6f) break;  // a straight line that happens to end on the circle
                    Vector2 a = Vector2Subtract(line[k], c), b = Vector2Subtract(line[k + 1], c);
                    float turn = std::atan2(a.x * b.y - a.y * b.x, Vector2DotProduct(a, b));
                    if (std::fabs(turn) > 0.55f || (way && (turn > 0) != (way > 0))) break;
                    way = turn > 0 ? 1 : -1;
                    sweep += turn;
                    end = k + 1;
                }
            }
            if (end - i >= 4 && std::fabs(sweep) > 0.3f) {
                bool hole = std::fabs(sweep) >= 6.2f;  // a whole circle is in g.circles, and so is one of which only a part is seen
                for (const Circle& ci : g.circles) hole |= Vector2Distance(ci.c, c) < r * 0.02f + 1e-3f && std::fabs(ci.r - r) < r * 0.02f + 1e-3f;
                if (!hole) {
                    Vector2 a = Vector2Subtract(line[sweep > 0 ? i : end], c);
                    Arc arc{c, r, std::atan2(a.y, a.x), 0};
                    arc.a1 = arc.a0 + std::fabs(sweep);
                    g.arcs.push_back(arc);
                    for (Vector2 p : {line[i], line[end]}) {  // where a round corner meets the straight line there is something to measure to
                        bool known = false;
                        for (Vector2 q : g.points) known |= Vector2Distance(p, q) < diag * 2e-4f;
                        if (!known) g.points.push_back(p);
                    }
                }
                i = end;
                continue;
            }
            Vector2 mid = Vector2Scale(Vector2Add(line[i], line[i + 1]), 0.5f);
            bool round = false;
            for (const Circle& ci : g.circles) round |= std::fabs(Vector2Distance(line[i], ci.c) - ci.r) < ci.r * 0.01f && std::fabs(Vector2Distance(mid, ci.c) - ci.r) < ci.r * 0.03f;
            if (!round && Vector2Distance(line[i], line[i + 1]) > diag * 2e-3f) g.straight.push_back({line[i], line[i + 1]});
            i++;
        }
    }
}

ViewGeom projectMesh(std::shared_ptr<const Mesh> mesh, const Axes& axes, const std::vector<CutFace>& cut, float cutAt) {
    ViewGeom g;
    g.cut = cut;
    g.axes = axes;
    g.mesh = mesh;
    const std::vector<Triangle3>& tris = mesh->tris;
    if (tris.empty()) return g;
    const Vector3 u = axes.u, v = axes.v, dir = axes.dir;

    // Weld corners (the triangles repeat them) and find each edge's triangles.
    std::unordered_map<Key3, int, Key3Hash> ids;
    std::vector<Vector3> verts;
    auto vid = [&](Vector3 p) {
        Key3 k{std::llround(p.x * 1000.0), std::llround(p.y * 1000.0), std::llround(p.z * 1000.0)};
        auto it = ids.find(k);
        if (it != ids.end()) return it->second;
        int id = (int)verts.size();
        verts.push_back(p);
        ids.emplace(k, id);
        return id;
    };
    std::vector<Vector3> normals(tris.size());
    std::vector<char> sliver(tris.size(), 0);  // so thin that the way it faces means nothing
    std::vector<std::array<int, 3>> corners(tris.size());
    std::vector<int> facing(tris.size(), 0);  // -1 towards the viewer, +1 away, 0 edge-on
    std::unordered_map<uint64_t, EdgeInfo> edges;
    Occluders occ;
    Vector3 lo3 = tris[0].a, hi3 = tris[0].a;
    for (size_t i = 0; i < tris.size(); i++) {
        const Triangle3& t = tris[i];
        Vector3 n = Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a));
        float len = Vector3Length(n);
        normals[i] = len > 1e-12f ? Vector3Scale(n, 1 / len) : Vector3{0, 0, 0};
        float f = Vector3DotProduct(normals[i], dir);
        facing[i] = len <= 1e-12f ? 0 : f < -1e-4f ? -1 : f > 1e-4f ? 1 : 0;
        int c[3] = {vid(t.a), vid(t.b), vid(t.c)};
        const float longest = std::max({Vector3Distance(t.a, t.b), Vector3Distance(t.b, t.c), Vector3Distance(t.c, t.a)});
        sliver[i] = len < 0.005f * longest;
        corners[i] = {c[0], c[1], c[2]};
        for (int k = 0; k < 3; k++) {
            int a = c[k], b = c[(k + 1) % 3];
            if (c[0] == c[1] || c[1] == c[2] || c[2] == c[0]) break;  // nothing left of it: its neighbours meet
            uint64_t key = ((uint64_t)std::min(a, b) << 32) | (uint32_t)std::max(a, b);
            EdgeInfo& e = edges[key];
            e.a = std::min(a, b);
            e.b = std::max(a, b);
            if (e.count < 2) e.t[e.count] = (int)i;
            e.count++;
        }
        for (Vector3 p : {t.a, t.b, t.c}) { lo3 = Vector3Min(lo3, p); hi3 = Vector3Max(hi3, p); }
        if (facing[i] < 0) {
            Occluders::Tri o;
            const Vector3 p3[3] = {t.a, t.b, t.c};
            for (int k = 0; k < 3; k++) {
                o.p[k] = {Vector3DotProduct(p3[k], u), Vector3DotProduct(p3[k], v)};
                o.d[k] = Vector3DotProduct(p3[k], dir);
            }
            occ.tris.push_back(o);
        }
    }
    float size = Vector3Distance(lo3, hi3);
    float eps = std::max(size * 2e-4f, 1e-3f);

    // The edges a drawing shows: creases, outlines (silhouettes) and open borders.
    struct Edge3 { Vector3 a, b; bool outline = false; int va = -1, vb = -1; };
    std::vector<Edge3> shown;
    const float creaseCos = std::cos(25 * DEG2RAD);
    auto onCut = [&](Vector3 p) { return !cut.empty() && std::fabs(Vector3DotProduct(p, dir) - cutAt) < 2e-3f; };
    for (const CutFace& f : cut)
        for (const Polygon2& q : f.loops)
            for (size_t i = 0; i < q.size(); i++) {
                auto in3 = [&](Vector2 p) { return Vector3Add(Vector3Add(Vector3Scale(u, p.x), Vector3Scale(v, p.y)), Vector3Scale(dir, cutAt)); };
                shown.push_back({in3(q[i]), in3(q[(i + 1) % q.size()]), true});
            }
    // The face on one side of an edge: past the slivers that lie along it, to a triangle that has a direction
    auto faceBeside = [&](int from, uint64_t edge) {
        int t = from;
        for (int steps = 0; steps < 12 && sliver[t]; steps++) {
            uint64_t across = 0;
            float longest = -1;
            for (int k = 0; k < 3; k++) {
                const int a = corners[t][k], b = corners[t][(k + 1) % 3];
                const uint64_t key = ((uint64_t)std::min(a, b) << 32) | (uint32_t)std::max(a, b);
                if (const float l = Vector3Distance(verts[a], verts[b]); key != edge && l > longest) { longest = l; across = key; }
            }
            const EdgeInfo& e = edges[across];
            if (e.count != 2) break;
            t = e.t[0] == t ? e.t[1] : e.t[0];
            edge = across;
        }
        return t;
    };
    std::vector<uint64_t> keys;
    keys.reserve(edges.size());
    for (const auto& [key, e] : edges) keys.push_back(key);
    std::vector<EdgeInfo> sharp;
    for (const uint64_t key : keys) {
        const EdgeInfo e = edges[key];
        bool show = false;
        if (onCut(verts[e.a]) && onCut(verts[e.b])) continue;  // the fill of a cut face: its thin triangles leave stray lines
        if (e.count != 2) show = true;
        else {
            const int t0 = faceBeside(e.t[0], key), t1 = faceBeside(e.t[1], key);
            Vector3 n0 = normals[t0], n1 = normals[t1];
            if (Vector3LengthSqr(n0) < 0.5f || Vector3LengthSqr(n1) < 0.5f) show = false;
            else if (Vector3DotProduct(n0, n1) < creaseCos) show = true;
            else if ((facing[t0] < 0) != (facing[t1] < 0)) show = true;  // outline of a curved face
        }
        if (show) sharp.push_back(e);
    }
    // A short stretch with nothing at either end is no edge: a rounded face that happens to bend a little more just there
    {
        std::unordered_map<int, std::vector<int>> at;
        for (int i = 0; i < (int)sharp.size(); i++) { at[sharp[i].a].push_back(i); at[sharp[i].b].push_back(i); }
        std::vector<char> done(sharp.size(), 0);
        for (int i = 0; i < (int)sharp.size(); i++) {
            if (done[i]) continue;
            std::vector<int> group = {i};
            done[i] = 1;
            float length = 0;
            bool loose = false;
            for (size_t g0 = 0; g0 < group.size(); g0++) {
                const EdgeInfo& e = sharp[group[g0]];
                length += Vector3Distance(verts[e.a], verts[e.b]);
                for (int end : {e.a, e.b}) {
                    if (at[end].size() < 2) loose = true;
                    for (int o : at[end]) if (!done[o]) { done[o] = 1; group.push_back(o); }
                }
            }
            if (loose && length < size * 0.03f) continue;
            for (int k : group) shown.push_back({verts[sharp[k].a], verts[sharp[k].b], false, sharp[k].a, sharp[k].b});
        }
    }

    Vector2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    for (const Edge3& e : shown)
        for (Vector3 p : {e.a, e.b}) {
            Vector2 q{Vector3DotProduct(p, u), Vector3DotProduct(p, v)};
            lo = Vector2Min(lo, q);
            hi = Vector2Max(hi, q);
        }
    if (shown.empty()) return g;
    g.lo = lo;
    g.hi = hi;
    g.empty = false;
    occ.build(Vector2Subtract(lo, {1, 1}), Vector2Add(hi, {1, 1}));
    // A spot on each body that nothing covers: the middle of its biggest triangle you can see
    {
        std::map<int, std::vector<std::pair<float, size_t>>> faces;
        for (size_t i = 0; i < tris.size(); i++) {
            if (facing[i] >= 0) continue;
            Vector3 n = Vector3CrossProduct(Vector3Subtract(tris[i].b, tris[i].a), Vector3Subtract(tris[i].c, tris[i].a));
            faces[mesh->body[i]].push_back({-Vector3DotProduct(n, dir), i});
        }
        for (auto& [body, list] : faces) {
            size_t n = std::min<size_t>(list.size(), 400);
            std::partial_sort(list.begin(), list.begin() + n, list.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (size_t k = 0; k < n && !g.anchors.count(body); k++) {
                const Triangle3& t = tris[list[k].second];
                static const float w[4][3] = {{1 / 3.0f, 1 / 3.0f, 1 / 3.0f}, {0.7f, 0.15f, 0.15f}, {0.15f, 0.7f, 0.15f}, {0.15f, 0.15f, 0.7f}};
                for (const float* q : w) {
                    Vector3 p = Vector3Add(Vector3Add(Vector3Scale(t.a, q[0]), Vector3Scale(t.b, q[1])), Vector3Scale(t.c, q[2]));
                    Vector2 s{Vector3DotProduct(p, u), Vector3DotProduct(p, v)};
                    if (occ.covered(s, Vector3DotProduct(p, dir), eps)) continue;
                    g.anchors[body] = s;
                    break;
                }
            }
        }
    }
    float diag = std::max(Vector2Distance(lo, hi), 1e-3f);
    float step = diag / 400;
    float tiny = diag * 1e-5f;

    // Everything else lies behind the cut faces of a section. Asked of their outlines, not of the triangles that fill
    // them: a line right behind the joint of two triangles would show through.
    std::vector<std::pair<Vector2, Vector2>> faceBox;
    for (const CutFace& f : cut) {
        Vector2 a{1e30f, 1e30f}, b{-1e30f, -1e30f};
        for (const Polygon2& q : f.loops) for (Vector2 p : q) { a = Vector2Min(a, p); b = Vector2Max(b, p); }
        faceBox.push_back({a, b});
    }
    auto behindCut = [&](Vector2 p) {
        for (size_t i = 0; i < cut.size(); i++) {
            if (p.x < faceBox[i].first.x || p.y < faceBox[i].first.y || p.x > faceBox[i].second.x || p.y > faceBox[i].second.y) continue;
            bool in = false;
            for (const Polygon2& q : cut[i].loops) if (pointInPolygon(p, q)) in = !in;
            if (in) return true;
        }
        return false;
    };

    // Split every edge into pieces you see and pieces behind the part.
    std::vector<std::pair<Vector2, Vector2>> vis, hid;
    struct Proj { Vector2 a, b; float visibleFrac; int va, vb; };
    std::vector<Proj> projected;
    const float joinTol = std::max(diag * 1e-5f, 1e-4f);
    Weld weld{joinTol, {}};
    for (const Edge3& e : shown) {
        Vector2 a{Vector3DotProduct(e.a, u), Vector3DotProduct(e.a, v)};
        Vector2 b{Vector3DotProduct(e.b, u), Vector3DotProduct(e.b, v)};
        const Vector2 wa = weld(a), wb = weld(b);
        float len = Vector2Distance(a, b);
        if (len < tiny || Vector2Equals(wa, wb)) continue;  // seen end-on
        float da = Vector3DotProduct(e.a, dir), db = Vector3DotProduct(e.b, dir);
        int n = std::clamp((int)std::ceil(len / step), 1, 64);
        int seen = 0;
        int runStart = 0;
        bool runVis = true;
        for (int k = 0; k <= n; k++) {
            bool vk = true;
            if (k < n) {
                float t = (k + 0.5f) / n;
                Vector2 p = Vector2Lerp(a, b, t);
                vk = e.outline || (!occ.covered(p, da + (db - da) * t, eps) && !behindCut(p));
                if (vk) seen++;
            }
            if (k == 0) { runVis = vk; continue; }
            if (k == n || vk != runVis) {
                Vector2 p0 = Vector2Lerp(wa, wb, (float)runStart / n), p1 = Vector2Lerp(wa, wb, (float)k / n);
                (runVis ? vis : hid).push_back({p0, p1});
                runStart = k;
                runVis = vk;
            }
        }
        projected.push_back({wa, wb, (float)seen / n, e.va, e.vb});
    }

    // A hidden line exactly behind a line you see is not drawn.
    {
        float tol = diag * 1e-3f;
        int nb = 96;
        float cw = (hi.x - lo.x + 2) / nb, ch = (hi.y - lo.y + 2) / nb;
        std::vector<std::vector<int>> bins((size_t)nb * nb);
        auto binOf = [&](Vector2 p, int& x, int& y) {
            x = std::clamp((int)((p.x - lo.x + 1) / cw), 0, nb - 1);
            y = std::clamp((int)((p.y - lo.y + 1) / ch), 0, nb - 1);
        };
        for (int i = 0; i < (int)vis.size(); i++) {
            int x0, y0, x1, y1;
            Vector2 mn = Vector2Min(vis[i].first, vis[i].second), mx = Vector2Max(vis[i].first, vis[i].second);
            binOf(Vector2Subtract(mn, {tol, tol}), x0, y0);
            binOf(Vector2Add(mx, {tol, tol}), x1, y1);
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) bins[(size_t)y * nb + x].push_back(i);
        }
        auto onVisible = [&](Vector2 p) {
            int x, y;
            binOf(p, x, y);
            for (int i : bins[(size_t)y * nb + x])
                if (segPointDist(p, vis[i].first, vis[i].second) < tol) return true;
            return false;
        };
        std::vector<std::pair<Vector2, Vector2>> keep;
        for (const auto& s : hid) {
            // check a few points along it; drop the stretches that lie on visible lines
            int n = std::clamp((int)std::ceil(Vector2Distance(s.first, s.second) / step), 1, 64);
            int runStart = 0;
            bool runOn = false;
            for (int k = 0; k <= n; k++) {
                bool on = k < n && onVisible(Vector2Lerp(s.first, s.second, (k + 0.5f) / n));
                if (k == 0) { runOn = on; continue; }
                if (k == n || on != runOn) {
                    if (!runOn) keep.push_back({Vector2Lerp(s.first, s.second, (float)runStart / n), Vector2Lerp(s.first, s.second, (float)k / n)});
                    runStart = k;
                    runOn = on;
                }
            }
        }
        hid.swap(keep);
    }

    g.visible = chain(mergeCollinear(vis, joinTol * 10), joinTol);
    g.hidden = tidyHidden(chain(mergeCollinear(hid, joinTol * 10), joinTol), g.visible, diag);

    // Circles: closed loops of edges whose points are all the same distance from their middle.
    {
        auto key = [&](Vector2 p) { return std::make_pair((int64_t)std::llround(p.x / joinTol), (int64_t)std::llround(p.y / joinTol)); };
        // edges that land on top of each other (a hole's top and bottom rim seen from above) count once, also when
        // they are a hair apart after a pattern or a joint has turned the part
        Weld rough{joinTol * 5, {}};
        std::vector<std::pair<Vector2, Vector2>> all;
        {
            std::set<std::pair<std::pair<int64_t, int64_t>, std::pair<int64_t, int64_t>>> seenSeg;
            for (Proj& p : projected) {
                p.a = rough(p.a);
                p.b = rough(p.b);
                auto ka = key(p.a), kb = key(p.b);
                if (ka == kb) continue;
                if (seenSeg.insert({std::min(ka, kb), std::max(ka, kb)}).second) all.push_back({p.a, p.b});
            }
        }
        std::map<std::pair<int64_t, int64_t>, int> degree;
        for (const auto& s : all) { degree[key(s.first)]++; degree[key(s.second)]++; }
        std::vector<std::pair<Vector2, Vector2>> simple;  // only edges between plain (degree 2) points
        std::map<std::pair<std::pair<int64_t, int64_t>, std::pair<int64_t, int64_t>>, float> fracOf;
        for (const Proj& p : projected) {
            auto ka = key(p.a), kb = key(p.b);
            float& f = fracOf[{std::min(ka, kb), std::max(ka, kb)}];
            f = std::max(f, p.visibleFrac);  // of edges on top of each other, the one in front counts
        }
        for (size_t i = 0; i < all.size(); i++)
            if (degree[key(all[i].first)] == 2 && degree[key(all[i].second)] == 2) simple.push_back(all[i]);
        std::vector<std::vector<Vector2>> loops = chain(simple, joinTol);
        // Once more in space: a hole's rim is whole there also when another line happens to cross it on the paper
        {
            struct Node {
                std::pair<int64_t, int64_t> at;
                int64_t deep;
                bool operator<(const Node& o) const { return std::tie(at, deep) < std::tie(o.at, o.deep); }
                bool operator==(const Node& o) const { return at == o.at && deep == o.deep; }
            };
            auto node = [&](Vector2 p, int v) { return Node{key(p), (int64_t)std::llround(Vector3DotProduct(verts[v], dir) * 20 + 0.27f)}; };
            struct Side { Vector2 a, b; Node na, nb; bool used = false; };
            std::vector<Side> sides;
            std::map<Node, std::vector<int>> at;
            for (const Proj& p : projected) {
                if (p.va < 0) continue;
                const Side s{p.a, p.b, node(p.a, p.va), node(p.b, p.vb)};
                if (s.na == s.nb) continue;
                at[s.na].push_back((int)sides.size());
                at[s.nb].push_back((int)sides.size());
                sides.push_back(s);
            }
            for (Side& first : sides) {
                if (first.used) continue;
                first.used = true;
                std::vector<Vector2> loop = {first.a, first.b};
                Node end = first.nb;
                while (!(end == first.na)) {
                    const std::vector<int>& here = at[end];
                    if (here.size() != 2) break;
                    Side& o = sides[sides[here[0]].used ? here[1] : here[0]];
                    if (o.used) break;
                    o.used = true;
                    const bool turned = o.nb == end;
                    end = turned ? o.na : o.nb;
                    loop.push_back(turned ? o.a : o.b);
                }
                if (end == first.na) loops.push_back(loop);
            }
        }
        for (const auto& loop : loops) {
            if (loop.size() < 13 || Vector2Distance(loop.front(), loop.back()) > joinTol * 4) continue;
            Vector2 c{0, 0};
            int n = (int)loop.size() - 1;
            for (int i = 0; i < n; i++) c = Vector2Add(c, loop[i]);
            c = Vector2Scale(c, 1.0f / n);
            float r = 0;
            for (int i = 0; i < n; i++) r += Vector2Distance(c, loop[i]);
            r /= n;
            bool round = r > diag * 1e-3f;
            for (int i = 0; i < n && round; i++)
                if (std::fabs(Vector2Distance(c, loop[i]) - r) > r * 0.02f + 1e-3f || Vector2Distance(c, Vector2Scale(Vector2Add(loop[i], loop[i + 1]), 0.5f)) < r * 0.94f) round = false;  // (all corners of a long box are as far out)
            if (!round) continue;
            // Where something else meets it there are extra points halfway along its short straight sides, a little
            // inside the circle: fit it once to all points, then only to the outer ones.
            for (int pass = 0; pass < 2; pass++) {
                double xx = 0, xy = 0, yy = 0, xz = 0, yz = 0, sx = 0, sy = 0, sz = 0, count = 0;
                for (int i = 0; i < n; i++) {
                    const Vector2 d = Vector2Subtract(loop[i], c);
                    if (pass && Vector2Length(d) < r * 0.99999f) continue;
                    const double x = d.x, y = d.y, z = x * x + y * y;
                    xx += x * x; xy += x * y; yy += y * y; xz += x * z; yz += y * z; sx += x; sy += y; sz += z; count++;
                }
                if (count < 6) break;
                const double a = xx - sx * sx / count, b = xy - sx * sy / count, d = yy - sy * sy / count, e = (xz - sx * sz / count) / 2, f = (yz - sy * sz / count) / 2, det = a * d - b * b;
                if (det < 1e-6 * a * d || det <= 0) break;
                const double x = (e * d - f * b) / det, y = (a * f - b * e) / det, rr = std::sqrt((sz - 2 * (x * sx + y * sy)) / count + x * x + y * y);
                if (std::hypot(x, y) > r * 0.01 || std::fabs(rr - r) > r * 0.01) break;
                c = {c.x + (float)x, c.y + (float)y};
                r = (float)rr;
            }
            // seen or hidden: test points around it
            Circle ci{c, r, false};
            float seen = 0;
            for (int i = 0; i < n; i++) {
                auto ka = key(loop[i]), kb = key(loop[i + 1]);
                auto it = fracOf.find({std::min(ka, kb), std::max(ka, kb)});
                if (it != fracOf.end()) seen += it->second;
            }
            ci.hidden = seen * 2 < n;
            float rim = 1e30f, middle = 1e30f;  // how deep the part is just outside it and in the middle
            for (int i = 0; i < 8; i++) {
                Vector2 q = {c.x + r * 1.03f * std::cos(i * PI / 4 + 0.13f), c.y + r * 1.03f * std::sin(i * PI / 4 + 0.13f)};
                rim = std::min(rim, occ.nearest(q));
            }
            middle = occ.nearest({c.x + r * 0.013f, c.y + r * 0.007f});
            ci.hole = !ci.hidden && middle > rim + eps;
            bool dup = false;
            for (Circle& o : g.circles)
                if (Vector2Distance(o.c, c) < r * 0.01f + 1e-3f && std::fabs(o.r - r) < r * 0.01f + 1e-3f) {
                    dup = true;
                    if (!ci.hidden) o.hidden = false;
                }
            if (!dup) g.circles.push_back(ci);
        }
    }

    // Snap points for the dimension tool: line ends and corners.
    {
        std::map<std::pair<int64_t, int64_t>, Vector2> pts;
        float q = std::max(diag * 1e-4f, 1e-4f);
        auto add = [&](Vector2 p) { pts[{(int64_t)std::llround(p.x / q), (int64_t)std::llround(p.y / q)}] = p; };
        for (const auto* lines : {&g.visible, &g.hidden})
            for (const auto& l : *lines) {
                if (l.empty()) continue;
                const size_t e = l.size() - 1;
                bool corner = e < 3 || Vector2Distance(l.front(), l.back()) > q;  // an end, or where a line that closes happens to start
                if (!corner) corner = Vector2DotProduct(Vector2Normalize(Vector2Subtract(l[0], l[e - 1])), Vector2Normalize(Vector2Subtract(l[1], l[0]))) < 0.9f;
                if (corner) { add(l.front()); add(l.back()); }
                for (size_t i = 1; i + 1 < l.size(); i++) {
                    Vector2 d0 = Vector2Normalize(Vector2Subtract(l[i], l[i - 1])), d1 = Vector2Normalize(Vector2Subtract(l[i + 1], l[i]));
                    if (Vector2DotProduct(d0, d1) < 0.9f) add(l[i]);  // a corner, not a point along a curve
                }
            }
        for (const Circle& c : g.circles) add(c.c);
        for (const auto& [k, p] : pts) g.points.push_back(p);
    }
    findArcs(g, diag);

    // Threads and middle lines, from what is known about the holes and shafts
    const float far = cut.empty() ? -1e30f : cutAt;  // what lies before the cut of a section is not there
    auto flat = [&](Vector3 p) { return Vector2{Vector3DotProduct(p, u), Vector3DotProduct(p, v)}; };
    auto thin = [&](const std::vector<Vector3>& line, float forward, bool sure) {  // forward: how much nearer the surface over it is
        std::vector<Vector2> run;
        bool runVis = true;
        auto flush = [&] { if (run.size() > 1) (runVis ? g.thin : g.hidden).push_back(run); run.clear(); };
        const int parts = line.size() == 2 ? 48 : 1;
        for (size_t i = 0; i + 1 < line.size(); i++)
            for (int k = 0; k < parts; k++) {
                const Vector3 a = Vector3Lerp(line[i], line[i + 1], (float)k / parts), b = Vector3Lerp(line[i], line[i + 1], (float)(k + 1) / parts);
                const Vector3 m = Vector3Scale(Vector3Add(a, b), 0.5f);
                const bool vis = sure || (!occ.covered(flat(m), Vector3DotProduct(m, dir) - forward, eps) && !behindCut(flat(m)));
                if (vis != runVis) { flush(); runVis = vis; }
                if (run.empty()) run.push_back(flat(a));
                if (run.size() > 1 && parts > 1) run.back() = flat(b); else run.push_back(flat(b));
            }
        flush();
    };
    for (const Bore& b : mesh->bores) {
        const float tilt = Vector3DotProduct(b.dir, dir);
        const Vector3 end = Vector3Add(b.at, Vector3Scale(b.dir, b.depth)), start = Vector3Add(b.at, Vector3Scale(b.dir, b.from));
        const float d0 = Vector3DotProduct(b.at, dir), d1 = Vector3DotProduct(end, dir);
        if (std::fabs(tilt) < 1e-3f) {  // from the side
            if (d0 + b.r < far + 1e-3f) continue;
            const bool open = !cut.empty() && std::fabs(d0 - far) < b.r * 0.98f;  // the cut goes through it
            g.axisLines.push_back({flat(b.at), flat(end), open || !b.inside || !occ.covered(flat(Vector3Lerp(b.at, end, 0.5f)), d0 - b.r, eps)});
            if (!b.inside && b.thread.knurl > 0 && cut.empty()) {  // a grip pattern: thin lines on a piece of it
                const Vector3 side = Vector3Normalize(Vector3CrossProduct(b.dir, dir));
                const float gap = std::max(b.thread.knurl, b.r / 7), high = std::min(b.depth, std::max(b.r, b.depth * 0.4f));
                auto line = [&](float s0, float h0, float s1, float h1) {  // cut off at the edges of the piece
                    float from = 0, to = 1;
                    auto keep = [&](float a, float b, float lo, float hi) {
                        if (std::fabs(b - a) < 1e-6f) { if (a < lo || a > hi) to = -1; return; }
                        const float p = (lo - a) / (b - a), q = (hi - a) / (b - a);
                        from = std::max(from, std::min(p, q));
                        to = std::min(to, std::max(p, q));
                    };
                    keep(s0, s1, -b.r, b.r);
                    keep(h0, h1, 0, high);
                    if (to - from < 1e-3f) return;
                    auto at = [&](float t) { return Vector3Add(b.at, Vector3Add(Vector3Scale(side, s0 + (s1 - s0) * t), Vector3Scale(b.dir, h0 + (h1 - h0) * t))); };
                    thin({at(from), at(to)}, b.r + 2 * eps, false);
                };
                if (b.thread.straight) for (float s = 0; s < b.r * 0.98f; s += gap) for (float way : {-1.0f, 1.0f}) { if (s > 0 || way > 0) line(s * way, 0, s * way, high); }
                else for (float s = -b.r - high; s < b.r + high; s += gap * 1.414f) { line(s, 0, s + high, high); line(s, high, s + high, 0); }
            }
            if (!b.threaded()) continue;
            const float inner = b.inside ? b.r : b.r - (float)threadDepth(b.thread.pitch), outer = b.inside ? b.thread.d / 2 : b.r, r = b.inside ? outer : inner;
            const Vector3 side = Vector3Normalize(Vector3CrossProduct(b.dir, dir));
            const float off = open ? std::fabs(d0 - far) : 0, half = off < r ? std::sqrt(r * r - off * off) : 0;
            if (half <= 0) continue;
            for (float s : {-half, half})
                thin({Vector3Add(start, Vector3Scale(side, s)), Vector3Add(end, Vector3Scale(side, s))}, b.inside ? 0 : b.r + 2 * eps, open);
            for (int e = 0; e < 2; e++) {  // where the thread stops
                const Vector3 q = e ? end : start;
                if (b.inside && (b.through || !e)) continue;
                const Vector3 p0 = Vector3Add(q, Vector3Scale(side, -outer)), p1 = Vector3Add(q, Vector3Scale(side, outer));
                if (open || (!b.inside && !occ.covered(flat(q), Vector3DotProduct(q, dir) - b.r - 2 * eps, eps))) g.visible.push_back({flat(p0), flat(p1)});
                else g.hidden.push_back({flat(p0), flat(p1)});
            }
        } else if (std::fabs(tilt) > 0.99999f && b.threaded()) {  // from the end: three quarters of a circle
            const float near0 = Vector3DotProduct(start, dir);
            if (std::max(near0, d1) < far + 1e-3f) continue;
            const bool open = !cut.empty() && std::min(near0, d1) < far;
            const bool front = tilt > 0;  // do we look into the side it opens at?
            const Vector3 at = open ? Vector3Add(start, Vector3Scale(dir, far - near0)) : b.inside ? (front || !b.through ? start : end) : front ? start : end;
            const float r = b.inside ? b.thread.d / 2 : b.r - (float)threadDepth(b.thread.pitch);
            std::vector<Vector3> ring;
            for (int k = 0; k <= 54; k++) {
                const float t = (k * 5 + 95) * DEG2RAD;  // the open quarter up to the right
                ring.push_back(Vector3Add(at, Vector3Add(Vector3Scale(u, r * std::cos(t)), Vector3Scale(v, r * std::sin(t)))));
            }
            thin(ring, b.inside ? 0 : b.thread.pitch, open);
        }
    }
    {  // lines on top of each other are one
        std::vector<ViewGeom::Axis> one;
        for (ViewGeom::Axis x : g.axisLines) {
            const Vector2 way = Vector2Normalize(Vector2Subtract(x.b, x.a));
            if (Vector2Length(way) < 0.5f) continue;
            for (size_t i = 0; i < one.size();) {
                const ViewGeom::Axis& o = one[i];
                const Vector2 oa = Vector2Subtract(o.a, x.a), ob = Vector2Subtract(o.b, x.a);
                auto side = [&](Vector2 q) { return std::fabs(q.x * way.y - q.y * way.x); };
                const float len = Vector2DotProduct(Vector2Subtract(x.b, x.a), way), t0 = Vector2DotProduct(oa, way), t1 = Vector2DotProduct(ob, way);
                if (side(oa) > diag * 2e-3f || side(ob) > diag * 2e-3f || std::max(t0, t1) < -diag * 0.02f || std::min(t0, t1) > len + diag * 0.02f) { i++; continue; }
                const float lo2 = std::min({0.0f, t0, t1}), hi2 = std::max({len, t0, t1});
                const Vector2 from = x.a;
                x = {Vector2Add(from, Vector2Scale(way, lo2)), Vector2Add(from, Vector2Scale(way, hi2)), x.seen || o.seen};
                one.erase(one.begin() + i);
            }
            one.push_back(x);
        }
        g.axisLines = std::move(one);
    }
    return g;
}

// ---------------------------------------------------------------------------
// Shaded views: the part painted into a picture with a depth for every pixel
// ---------------------------------------------------------------------------
static uint64_t nextShade() {
    static uint64_t made = 0;
    return ++made;
}

std::shared_ptr<const Shade> pictureShade(const DrawingPicture& p) {
    // Copies of a design share the file, so where it lies says which one it is; it is kept here, so that place stays taken.
    struct Read { Shared<std::string> data; std::shared_ptr<const Shade> shade; uint64_t used = 0; };
    static std::map<const std::string*, Read> known;
    static uint64_t turn = 0;
    if (p.data.empty()) return nullptr;
    Read& r = known[&p.data.get()];
    r.used = ++turn;
    if (r.data.empty()) {
        r.data = p.data;
        const std::string bytes = fromBase64(p.data);
        Image img = LoadImageFromMemory(p.ext.c_str(), (const unsigned char*)bytes.data(), (int)bytes.size());
        if (img.data && img.width > 0 && img.height > 0) {
            const int big = std::max(img.width, img.height), most = 1600;  // 300 dots an inch when it is 135 mm wide
            if (big > most) ImageResize(&img, std::max(1, img.width * most / big), std::max(1, img.height * most / big));
            ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            auto s = std::make_shared<Shade>();
            s->id = nextShade();
            s->w = img.width;
            s->h = img.height;
            s->rgba.assign((const unsigned char*)img.data, (const unsigned char*)img.data + (size_t)img.width * img.height * 4);
            r.shade = s;
        }
        if (img.data) UnloadImage(img);
    }
    std::shared_ptr<const Shade> out = r.shade;
    if (known.size() > 24) {
        auto old = std::min_element(known.begin(), known.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
        known.erase(old);
    }
    return out;
}

std::shared_ptr<const Shade> shadeView(const ViewGeom& g, float px, const std::map<int, Color>& colours) {
    if (!g.mesh || g.mesh->tris.empty() || g.hi.x <= g.lo.x || g.hi.y <= g.lo.y) return nullptr;
    px = std::min(px, 2600 / std::max(g.hi.x - g.lo.x, g.hi.y - g.lo.y));
    double key = px;
    for (const auto& [b, c] : colours) key = key * 1.37 + b * 3.1 + c.r + c.g * 257.0 + c.b * 65537.0;
    if (g.shade && g.shade->key == key) return g.shade;
    auto s = std::make_shared<Shade>();
    s->id = nextShade();
    s->key = key;
    s->w = std::max(1, (int)std::ceil((g.hi.x - g.lo.x) * px));
    s->h = std::max(1, (int)std::ceil((g.hi.y - g.lo.y) * px));
    s->rgba.assign((size_t)s->w * s->h * 4, 0);
    std::vector<float> depth((size_t)s->w * s->h, 1e30f);
    const Vector3 light = Vector3Normalize({-0.35f, 0.55f, 0.76f});  // from the upper left, over your shoulder (view axes)
    for (size_t i = 0; i < g.mesh->tris.size(); i++) {
        const Triangle3& t = g.mesh->tris[i];
        Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
        Vector3 nv = {Vector3DotProduct(n, g.axes.u), Vector3DotProduct(n, g.axes.v), -Vector3DotProduct(n, g.axes.dir)};
        if (nv.z < 1e-4f) continue;
        const Vector3 p3[3] = {t.a, t.b, t.c};
        Vector2 p[3];
        float d[3];
        for (int k = 0; k < 3; k++) {
            p[k] = {(Vector3DotProduct(p3[k], g.axes.u) - g.lo.x) * px, (g.hi.y - Vector3DotProduct(p3[k], g.axes.v)) * px};
            d[k] = Vector3DotProduct(p3[k], g.axes.dir);
        }
        float den = (p[1].y - p[2].y) * (p[0].x - p[2].x) + (p[2].x - p[1].x) * (p[0].y - p[2].y);
        if (std::fabs(den) < 1e-9f) continue;
        auto c = colours.find(g.mesh->body[i]);
        Color base = c == colours.end() || !c->second.a ? Color{186, 194, 204, 255} : c->second;
        float lit = 0.62f + 0.42f * std::max(Vector3DotProduct(nv, light), 0.0f);
        unsigned char rgb[3] = {(unsigned char)std::min(base.r * lit, 255.0f), (unsigned char)std::min(base.g * lit, 255.0f), (unsigned char)std::min(base.b * lit, 255.0f)};
        int x0 = std::max(0, (int)std::floor(std::min({p[0].x, p[1].x, p[2].x}))), x1 = std::min(s->w - 1, (int)std::ceil(std::max({p[0].x, p[1].x, p[2].x})));
        int y0 = std::max(0, (int)std::floor(std::min({p[0].y, p[1].y, p[2].y}))), y1 = std::min(s->h - 1, (int)std::ceil(std::max({p[0].y, p[1].y, p[2].y})));
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                float qx = x + 0.5f, qy = y + 0.5f;
                float w0 = ((p[1].y - p[2].y) * (qx - p[2].x) + (p[2].x - p[1].x) * (qy - p[2].y)) / den;
                float w1 = ((p[2].y - p[0].y) * (qx - p[2].x) + (p[0].x - p[2].x) * (qy - p[2].y)) / den;
                float w2 = 1 - w0 - w1;
                if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                float z = w0 * d[0] + w1 * d[1] + w2 * d[2];
                size_t at = (size_t)y * s->w + x;
                if (z >= depth[at]) continue;
                if (g.clipped && Vector2Distance({g.lo.x + qx / px, g.hi.y - qy / px}, g.clipC) > g.clipR) continue;
                depth[at] = z;
                for (int k = 0; k < 3; k++) s->rgba[at * 4 + k] = rgb[k];
                s->rgba[at * 4 + 3] = 255;
            }
    }
    g.shade = s;
    return s;
}

// ---------------------------------------------------------------------------
// Section and detail views
// ---------------------------------------------------------------------------
static ViewGeom emptyLike(const ViewGeom& g) {
    ViewGeom out;
    out.axes = g.axes;
    out.mesh = g.mesh;
    out.lo = g.lo;
    out.hi = g.hi;
    return out;
}

// The stretch of a-b inside a circle, as fractions. False when it stays outside.
static bool insideCircle(Vector2 a, Vector2 b, Vector2 c, float r, float& t0, float& t1) {
    Vector2 d = Vector2Subtract(b, a), f = Vector2Subtract(a, c);
    float A = Vector2DotProduct(d, d), B = Vector2DotProduct(f, d), C = Vector2DotProduct(f, f) - r * r;
    if (A < 1e-18f) return false;
    float disc = B * B - A * C;
    if (disc <= 0) return false;
    float q = std::sqrt(disc);
    t0 = std::max(0.0f, (-B - q) / A);
    t1 = std::min(1.0f, (-B + q) / A);
    return t1 > t0 + 1e-6f;
}

ViewGeom clipView(const ViewGeom& g, Vector2 c, float radius) {
    ViewGeom out = emptyLike(g);
    out.clipped = true;
    out.clipC = c;
    out.clipR = radius;
    out.lo = {c.x - radius, c.y - radius};
    out.hi = {c.x + radius, c.y + radius};
    out.cut = g.cut;  // the hatching is trimmed when it is painted
    auto clip = [&](const std::vector<std::vector<Vector2>>& from, std::vector<std::vector<Vector2>>& to) {
        for (const auto& line : from) {
            std::vector<Vector2> run;
            auto flush = [&] {
                if (run.size() > 1) to.push_back(run);
                run.clear();
            };
            for (size_t i = 0; i + 1 < line.size(); i++) {
                float t0, t1;
                if (!insideCircle(line[i], line[i + 1], c, radius, t0, t1)) { flush(); continue; }
                if (t0 > 0) flush();
                if (run.empty()) run.push_back(Vector2Lerp(line[i], line[i + 1], t0));
                run.push_back(Vector2Lerp(line[i], line[i + 1], t1));
                if (t1 < 1) flush();
            }
            flush();
        }
    };
    clip(g.visible, out.visible);
    clip(g.hidden, out.hidden);
    clip(g.thin, out.thin);
    for (const ViewGeom::Axis& x : g.axisLines) {
        float t0, t1;
        if (insideCircle(x.a, x.b, c, radius, t0, t1)) out.axisLines.push_back({Vector2Lerp(x.a, x.b, t0), Vector2Lerp(x.a, x.b, t1), x.seen});
    }
    for (const Circle& ci : g.circles)
        if (Vector2Distance(ci.c, c) + ci.r <= radius) out.circles.push_back(ci);
    for (const Arc& a : g.arcs) {
        float m = (a.a0 + a.a1) / 2;
        if (Vector2Distance({a.c.x + a.r * std::cos(m), a.c.y + a.r * std::sin(m)}, c) <= radius) out.arcs.push_back(a);
    }
    for (const auto& [a, b] : g.straight) {
        float t0, t1;
        if (insideCircle(a, b, c, radius, t0, t1)) out.straight.push_back({Vector2Lerp(a, b, t0), Vector2Lerp(a, b, t1)});
    }
    for (const BendMark& b : g.bends) {
        float t0, t1;
        if (insideCircle(b.a, b.b, c, radius, t0, t1)) out.bends.push_back({Vector2Lerp(b.a, b.b, t0), Vector2Lerp(b.a, b.b, t1), b.note});
    }
    for (Vector2 p : g.points)
        if (Vector2Distance(p, c) <= radius) out.points.push_back(p);
    for (const auto& [b, p] : g.anchors)
        if (Vector2Distance(p, c) <= radius) out.anchors[b] = p;
    out.empty = out.visible.empty() && out.hidden.empty() && out.cut.empty();
    return out;
}

int bodyAt(const ViewGeom& g, Vector2 p) {
    if (!g.mesh || (g.clipped && Vector2Distance(p, g.clipC) > g.clipR)) return 0;
    int body = 0;
    float best = 1e30f;
    const Axes& ax = g.axes;
    for (size_t i = 0; i < g.mesh->tris.size(); i++) {
        const Triangle3& t = g.mesh->tris[i];
        Vector2 a{Vector3DotProduct(t.a, ax.u), Vector3DotProduct(t.a, ax.v)}, b{Vector3DotProduct(t.b, ax.u), Vector3DotProduct(t.b, ax.v)},
                c{Vector3DotProduct(t.c, ax.u), Vector3DotProduct(t.c, ax.v)};
        if ((p.x < a.x && p.x < b.x && p.x < c.x) || (p.x > a.x && p.x > b.x && p.x > c.x) ||
            (p.y < a.y && p.y < b.y && p.y < c.y) || (p.y > a.y && p.y > b.y && p.y > c.y)) continue;
        float den = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
        if (std::fabs(den) < 1e-12f) continue;
        float w0 = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / den;
        float w1 = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / den;
        float w2 = 1 - w0 - w1;
        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
        float d = w0 * Vector3DotProduct(t.a, ax.dir) + w1 * Vector3DotProduct(t.b, ax.dir) + w2 * Vector3DotProduct(t.c, ax.dir);
        if (d < best) { best = d; body = g.mesh->body[i]; }
    }
    return body;
}

// The looking direction in the parent view (view axes, y up).
static Vector2 sectionLook(const DrawingView& v) {
    Vector2 d = Vector2Normalize(Vector2Subtract(v.b, v.a));
    if (Vector2Length(d) < 0.5f) d = {1, 0};
    return v.flip ? Vector2{-d.y, d.x} : Vector2{d.y, -d.x};
}

Axes sectionAxes(const Axes& parent, const DrawingView& v) {
    Vector2 look = sectionLook(v);
    auto in3 = [&](Vector2 p) { return Vector3Add(Vector3Scale(parent.u, p.x), Vector3Scale(parent.v, p.y)); };
    Axes a;
    a.dir = Vector3Normalize(in3(look));
    // Turned the way a view projected from the parent would be: looking sideways keeps up as up,
    // looking down or up puts the parent's far side at the top or the bottom.
    if (std::fabs(look.x) >= std::fabs(look.y) - 1e-4f) {
        Vector2 up = {-look.y, look.x};
        if (up.y < 0) up = Vector2Negate(up);
        a.v = Vector3Normalize(in3(up));
    } else {
        a.v = look.y < 0 ? parent.dir : Vector3Negate(parent.dir);
    }
    a.u = Vector3CrossProduct(a.dir, a.v);
    return a;
}

void buildViews(Model& m, const BuildResult& b, const std::set<int>& hidden, bool exploded) {
    m.views.clear();
    m.bodies.clear();
    auto whole = std::make_shared<Mesh>();
    auto apart = exploded ? std::make_shared<Mesh>() : whole;
    Vector3 mid = Vector3Scale(Vector3Add(b.boundsMin, b.boundsMax), 0.5f);
    float size = Vector3Distance(b.boundsMin, b.boundsMax);
    for (size_t i = 0; i < b.bodyIds.size() && i < b.bodyTris.size(); i++) {
        if (hidden.count(b.bodyIds[i])) continue;
        std::vector<Triangle3> tris(b.tris.begin() + b.bodyTris[i].first, b.tris.begin() + b.bodyTris[i].second);
        if (tris.empty()) continue;
        m.bodies.push_back(bodyShape(b.bodyIds[i], tris));
        whole->tris.insert(whole->tris.end(), tris.begin(), tris.end());
        whole->body.insert(whole->body.end(), tris.size(), b.bodyIds[i]);
        if (!exploded) continue;
        // like the exploded view in DESIGN: away from the middle of the design
        Vector3 lo = tris[0].a, hi = tris[0].a;
        for (const Triangle3& t : tris)
            for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
        Vector3 d = Vector3Subtract(Vector3Scale(Vector3Add(lo, hi), 0.5f), mid);
        if (Vector3Length(d) < size * 0.02f) d = {0, ((float)i - (b.bodyIds.size() - 1) / 2.0f) * size * 0.3f, 0};
        for (Triangle3& t : tris)
            for (Vector3* p : {&t.a, &t.b, &t.c}) *p = Vector3Add(*p, d);
        apart->tris.insert(apart->tris.end(), tris.begin(), tris.end());
        apart->body.insert(apart->body.end(), tris.size(), b.bodyIds[i]);
    }
    std::vector<int> made;
    for (size_t i = 0; i < b.bodyIds.size() && i < b.bodyTris.size(); i++)
        if (!hidden.count(b.bodyIds[i]) && b.triFeature.size() >= b.bodyTris[i].second) made.insert(made.end(), b.triFeature.begin() + b.bodyTris[i].first, b.triFeature.begin() + b.bodyTris[i].second);
    whole->bores = findBores(whole->tris, whole->body, made, b.threads);
    for (int v = 0; v < FirstExtra; v++) {
        Axes a;
        viewAxes(v, a.u, a.v, a.dir);
        m.views.push_back(projectMesh(v == Iso ? apart : whole, a));
    }
}

Axes projectedAxes(const Axes& parent, Vector2 side, bool firstAngle) {
    Vector2 look = firstAngle ? side : Vector2Negate(side);
    if (look.x == 0 || look.y == 0) {
        DrawingView v;  // the same as a section that looks this way
        v.b = {-look.y, look.x};
        return sectionAxes(parent, v);
    }
    Axes a;  // from the corner
    a.dir = Vector3Normalize(Vector3Add(parent.dir, Vector3Add(Vector3Scale(parent.u, look.x), Vector3Scale(parent.v, look.y))));
    a.u = Vector3Normalize(Vector3CrossProduct(a.dir, parent.v));
    a.v = Vector3CrossProduct(a.u, a.dir);
    return a;
}

void readFlats(Model& m, const Document& doc, const BuildResult& b, const DrawingSheet& sheet) {
    for (const DrawingView& v : sheet.views) {
        if (v.kind != 2 || v.sheet <= 0 || m.flats.count(v.sheet)) continue;
        FlatSheet& f = m.flats[v.sheet];  // stays empty when there is no such sheet any more
        sheet::Layout L;
        std::string error, note;
        const Feature* step = doc.find(v.sheet);
        if (!step || step->type != FeatureType::SheetMetal || step->suppressed || !flatPattern(doc, b, v.sheet, L, error, note)) continue;
        const manifold::MeshGL mesh = sheet::solid(L, true).GetMeshGL();
        auto at = b.sheets.find(v.sheet);
        const int body = at != b.sheets.end() ? at->second.body : 1;
        auto flat = std::make_shared<Mesh>();
        auto corner = [&](size_t k) { const auto p = mesh.GetVertPos(mesh.triVerts[k]); return Vector3{p.x, p.y, p.z}; };
        for (size_t t = 0; t < mesh.NumTri(); t++) flat->tris.push_back({corner(t * 3), corner(t * 3 + 1), corner(t * 3 + 2)});
        flat->body.assign(flat->tris.size(), body);
        flat->bores = findBores(flat->tris, flat->body, std::vector<int>(flat->tris.size(), v.sheet), {});
        f.mesh = flat;
        f.axes = {L.plane.u, L.plane.v, Vector3CrossProduct(L.plane.v, L.plane.u)};
        for (const sheet::BendLine& line : L.bendLines) f.bends.push_back({L.plane.to3D(line.a), L.plane.to3D(line.b), sheet::bendNote(line), line.angle, line.radius, line.down});
    }
}

// One of the views added by hand; the ones before it are ready.
static ViewGeom buildExtra(const Model& m, const BuildResult& b, const std::set<int>& hidden, const DrawingSheet& sheet, const DrawingView& v) {
    const ViewGeom from = v.parent >= 0 && v.parent < (int)m.views.size() ? m.views[v.parent] : ViewGeom{};
    if (v.kind == 1) return clipView(from, v.a, std::max(v.b.x, 0.01f));
    auto flat = v.kind == 2 && v.sheet > 0 ? m.flats.find(v.sheet) : m.flats.end();
    if (v.kind == 2 && v.sheet > 0 && (flat == m.flats.end() || !flat->second.mesh)) return ViewGeom{};
    Axes a = flat != m.flats.end() ? flat->second.axes : v.kind == 2 ? orientAxes(v.orient) : v.kind == 3 ? projectedAxes(from.axes, v.b, sheet.projection == 0) : sectionAxes(from.axes, v);
    if (v.turn != 0) {
        float c = std::cos(v.turn * DEG2RAD), s = std::sin(v.turn * DEG2RAD);
        Vector3 u = a.u;
        a.u = Vector3Subtract(Vector3Scale(u, c), Vector3Scale(a.v, s));
        a.v = Vector3Add(Vector3Scale(u, s), Vector3Scale(a.v, c));
    }
    if (flat != m.flats.end()) {
        ViewGeom g = projectMesh(flat->second.mesh, a);
        for (const FlatSheet::Bend& b : flat->second.bends) {
            BendMark k{{Vector3DotProduct(b.a, a.u), Vector3DotProduct(b.a, a.v)}, {Vector3DotProduct(b.b, a.u), Vector3DotProduct(b.b, a.v)}, b.note, b.angle, b.radius, b.down};
            g.straight.push_back({k.a, k.b});  // dimensions can go to a bend
            g.points.insert(g.points.end(), {k.a, k.b});
            g.bends.push_back(std::move(k));
        }
        return g;
    }
    if (v.kind >= 2) {
        auto mesh = v.kind == 2 ? m.views[v.orient >= kFlatOrients ? Iso : Front].mesh : from.mesh;  // (corners show it pulled apart)
        return mesh ? projectMesh(mesh, a) : ViewGeom{};
    }
    Vector3 at = Vector3Add(Vector3Scale(from.axes.u, v.a.x), Vector3Scale(from.axes.v, v.a.y));
    SectionCut c = sectionCut(b, hidden, at, a.u, a.v, a.dir);
    auto mesh = std::make_shared<Mesh>();
    mesh->tris = std::move(c.tris);
    mesh->body = std::move(c.triBody);
    if (m.views[Front].mesh) mesh->bores = m.views[Front].mesh->bores;
    std::vector<CutFace> cut;
    for (auto& [body, loops] : c.faces) {
        int style = 0;
        for (size_t i = 0; i < m.bodies.size(); i++)
            if (m.bodies[i].body == body) style = (int)i;
        cut.push_back({body, style, std::move(loops)});
    }
    ViewGeom g = projectMesh(mesh, a, cut, Vector3DotProduct(a.dir, at));
    if (g.cut.empty()) { g = ViewGeom{}; g.axes = a; g.mesh = mesh; }  // the line misses the part: nothing to show
    return g;
}

void buildExtraViews(Model& m, const BuildResult& b, const std::set<int>& hidden, const DrawingSheet& sheet) {
    m.views.resize(FirstExtra);
    for (const DrawingView& v : sheet.views) m.views.push_back(buildExtra(m, b, hidden, sheet, v));
}

// ---------------------------------------------------------------------------
// Things on a view follow the part
// ---------------------------------------------------------------------------
// The view a detail shows a piece of: positions are the same in both
static int wholeView(const DrawingSheet& sheet, int slot) {
    while (slot >= FirstExtra && slot - FirstExtra < (int)sheet.views.size() && sheet.views[slot - FirstExtra].kind == 1) slot = sheet.views[slot - FirstExtra].parent;
    return slot;
}

// Every point (view mm) that sits on a view, and every circle (centre, radius)
template <class Point, class Round>
static void eachOn(DrawingSheet& sheet, int slot, const Point& point, const Round& round) {
    auto on = [&](int view) { return wholeView(sheet, view) == slot; };
    for (DrawingDim& d : sheet.dims) {
        if (!on(d.view)) continue;
        if (d.kind == 3 || d.kind == 4) { round(d.a, d.b.x); continue; }
        if (d.kind == 8) { point(d.a); continue; }  // (its radius: see followSlot)
        point(d.a);
        point(d.b);
        if (d.kind == 5) point(d.c);
    }
    for (DrawingNote& n : sheet.notes) if (n.view >= 0 && on(n.view)) point(n.at);
    for (DrawingBalloon& b : sheet.balloons) if (on(b.view)) point(b.at);
    for (DrawingSymbol& y : sheet.symbols) if (on(y.view)) point(y.at);
    for (DrawingMark& k : sheet.marks) {
        if (!on(k.view)) continue;
        if (k.kind == 1) { round(k.a, k.b.x); continue; }
        if (k.kind == 2) { point(k.a); continue; }
        point(k.a);
        point(k.b);
        if (k.kind == 3) point(k.c);
    }
    for (DrawingBreak& b : sheet.breaks) if (on(b.view)) { point(b.a); point(b.b); }
    for (DrawingShape& s : sheet.shapes) if (s.view >= 0 && on(s.view)) for (Vector2& p : s.pts) point(p);
    for (DrawingView& v : sheet.views) {
        if ((v.kind != 0 && v.kind != 1) || !on(v.parent)) continue;
        point(v.a);
        if (v.kind == 0) point(v.b);
    }
}

static DrawingFollow placesOf(const ViewGeom& g) {
    DrawingFollow f;
    for (Vector2 p : g.points) { f.x.push_back(p.x); f.y.push_back(p.y); }
    if (!g.empty) { f.x.insert(f.x.end(), {g.lo.x, g.hi.x}); f.y.insert(f.y.end(), {g.lo.y, g.hi.y}); }
    for (std::vector<float>* v : {&f.x, &f.y}) {
        std::sort(v->begin(), v->end());
        std::vector<float> one;
        for (float t : *v) if (one.empty() || t - one.back() > 2e-3f) one.push_back(t);
        v->swap(one);
    }
    for (const Circle& c : g.circles) f.round.push_back({c.c.x, c.c.y, c.r});
    for (const Arc& a : g.arcs) f.round.push_back({a.c.x, a.c.y, a.r});
    std::sort(f.round.begin(), f.round.end(), [](Vector3 a, Vector3 b) { return a.z < b.z; });
    return f;
}

static bool samePlaces(const DrawingFollow& a, const DrawingFollow& b) {
    auto same = [](const std::vector<float>& p, const std::vector<float>& q) {
        if (p.size() != q.size()) return false;
        for (size_t i = 0; i < p.size(); i++) if (std::fabs(p[i] - q[i]) > 2e-3f) return false;
        return true;
    };
    if (!same(a.x, b.x) || !same(a.y, b.y) || a.round.size() != b.round.size()) return false;
    for (size_t i = 0; i < a.round.size(); i++) if (std::fabs(a.round[i].z - b.round[i].z) > 2e-3f) return false;
    return true;
}

// Where a line across the view went. The part keeps its shape when only sizes change, so the corners keep their order:
// the third one from the left is still the third. When there are more or fewer of them, those that kept their place or their
// distance to one of the sides are known again, and between two of these the order counts as before. The rest stays where it was.
static std::vector<int> sameCorners(const std::vector<float>& was, const std::vector<float>& now) {
    const int n = (int)was.size(), m = (int)now.size();
    const float tol = 5e-3f;
    auto alike = [&](int i, int j) {
        if ((i == 0) != (j == 0) || (i == n - 1) != (j == m - 1)) return 0.0f;  // the sides are the sides
        if (i == 0 || i == n - 1) return 2.0f;
        if (std::fabs(was[i] - now[j]) <= tol) return 1.0f;
        if (std::fabs((was[i] - was.front()) - (now[j] - now.front())) <= tol || std::fabs((was.back() - was[i]) - (now.back() - now[j])) <= tol) return 0.9f;
        const float middle = (was[i] - was.front()) - (was.back() - was[i]) - (now[j] - now.front()) + (now.back() - now[j]);
        return std::fabs(middle) <= 2 * tol ? 0.8f : 0.0f;
    };
    if ((size_t)n * m >= 1000000) {  // too many to compare: by order, or not at all
        std::vector<int> to(n, -1);
        if (n == m) std::iota(to.begin(), to.end(), 0);
        return to;
    }
    // The most that can be known again with nothing crossing over
    std::vector<std::vector<float>> best(n + 1, std::vector<float>(m + 1, 0));
    for (int i = n - 1; i >= 0; i--)
        for (int j = m - 1; j >= 0; j--) {
            best[i][j] = std::max(best[i + 1][j], best[i][j + 1]);
            if (const float a = alike(i, j); a > 0) best[i][j] = std::max(best[i][j], a + best[i + 1][j + 1]);
        }
    std::vector<int> to(n, -1);
    if (n == m) {  // as many as before: by order, unless that forgets several that clearly stayed (one went while another came)
        float order = 0;
        for (int i = 0; i < n; i++) order += alike(i, i);
        if (best[0][0] < order + 1.5f) { std::iota(to.begin(), to.end(), 0); return to; }
    }
    for (int i = 0, j = 0; i < n && j < m;) {
        const float a = alike(i, j);
        if (a > 0 && best[i][j] <= a + best[i + 1][j + 1] + 1e-4f) to[i++] = j++;
        else if (best[i][j] == best[i + 1][j]) i++;
        else j++;
    }
    for (int i = 0; i < n; i++) {
        if (to[i] < 0) continue;
        int next = i + 1;
        while (next < n && to[next] < 0) next++;
        if (next < n && to[next] - to[i] == next - i) for (int k = i + 1; k < next; k++) to[k] = to[i] + k - i;
    }
    return to;
}
static float follows(float t, const std::vector<float>& was, const std::vector<float>& now) {
    if (was.empty() || now.empty()) return t;
    const float tol = 5e-3f;
    const std::vector<int> to = was.size() > 1 && now.size() > 1 ? sameCorners(was, now) : std::vector<int>(was.size(), was.size() == now.size() ? 0 : -1);
    const size_t i = std::lower_bound(was.begin(), was.end(), t - tol) - was.begin();
    if (i < was.size() && std::fabs(was[i] - t) <= tol) return to[i] >= 0 ? now[to[i]] : t;
    if (was.size() != now.size()) return t;
    if (i == 0) return t + now.front() - was.front();
    if (i == was.size()) return t + now.back() - was.back();
    if (to[i - 1] >= 0 && to[i] >= 0) {  // between two: the same share of the way
        const float k = (t - was[i - 1]) / (was[i] - was[i - 1]);
        return now[to[i - 1]] + k * (now[to[i]] - now[to[i - 1]]);
    }
    return t;
}

static bool sitsOn(DrawingSheet& sheet, int slot) {
    bool any = false;
    eachOn(sheet, slot, [&](Vector2&) { any = true; }, [&](Vector2&, float&) { any = true; });
    return any;
}

static void followSlot(DrawingSheet& sheet, const Model& m, int slot) {
    auto old = sheet.follow.find(slot);
    if (slot >= (int)m.views.size() || m.views[slot].empty) return;  // (nothing to see now: keep what is known for when it is back)
    if (!sitsOn(sheet, slot)) { if (old != sheet.follow.end()) sheet.follow.erase(old); return; }
    DrawingFollow now = placesOf(m.views[slot]);
    if (old == sheet.follow.end()) { sheet.follow[slot] = std::move(now); return; }
    const DrawingFollow was = old->second;
    if (samePlaces(was, now)) return;
    auto point = [&](Vector2& p) { p = {follows(p.x, was.x, now.x), follows(p.y, was.y, now.y)}; };
    auto round = [&](Vector2& c, float& r) {
        auto near = [](Vector3 q, Vector2 at) { return Vector2Distance({q.x, q.y}, at) < 0.02f; };
        std::vector<float> before, after;  // the circles round this middle, small to big
        for (Vector3 q : was.round) if (near(q, c)) before.push_back(q.z);
        point(c);
        for (Vector3 q : now.round) if (near(q, c)) after.push_back(q.z);
        if (after.empty()) return;
        size_t at = 0;
        for (size_t i = 0; i < before.size(); i++) if (std::fabs(before[i] - r) < std::fabs(before[at] - r)) at = i;
        if (before.size() == after.size()) r = after[at];
        else r = *std::min_element(after.begin(), after.end(), [&](float p, float q) { return std::fabs(p - r) < std::fabs(q - r); });
    };
    eachOn(sheet, slot, point, round);
    for (DrawingDim& d : sheet.dims) {  // the hole that opens there now
        if (d.kind != 8 || wholeView(sheet, d.view) != slot) continue;
        Vector2 mouth;
        const int i = boreBeside(m.views[slot], d.a, Vector2Distance(m.views[slot].lo, m.views[slot].hi) * 0.02f, mouth);
        if (i < 0) continue;
        d.a = mouth;
        d.b.x = m.views[slot].mesh->bores[i].r;
    }
    sheet.follow[slot] = std::move(now);
}

void remember(DrawingSheet& sheet, const Model& m) {
    for (int slot = 0; slot < (int)m.views.size(); slot++)
        if (!sheet.follow.count(slot) && !m.views[slot].empty && wholeView(sheet, slot) == slot && sitsOn(sheet, slot)) sheet.follow[slot] = placesOf(m.views[slot]);
}

void refresh(Model& m, const BuildResult& b, const std::set<int>& hidden, DrawingSheet& sheet, bool standard) {
    if (standard) buildViews(m, b, hidden, sheet.exploded);
    m.views.resize(FirstExtra);
    for (int i = 0; i < FirstExtra; i++) followSlot(sheet, m, i);
    for (int i = 0; i < (int)sheet.views.size(); i++) {
        m.views.push_back(buildExtra(m, b, hidden, sheet, sheet.views[i]));
        if (sheet.views[i].kind != 1) followSlot(sheet, m, FirstExtra + i);
    }
}

void turnView(DrawingSheet& sheet, int slot) {
    int i = slot - FirstExtra;
    if (i < 0 || i >= (int)sheet.views.size() || sheet.views[i].kind == 1) return;
    sheet.views[i].turn = std::fmod(sheet.views[i].turn + 90, 360.0f);
    for (DrawingDim& d : sheet.dims) {
        if (wholeView(sheet, d.view) != slot) continue;
        if (d.kind == 0 || d.kind == 6) { d.kind++; d.offset = -d.offset; }  // what was level stands up
        else if (d.kind == 1 || d.kind == 7) d.kind--;
        else if (d.kind == 3 || d.kind == 4 || d.kind == 8) {
            d.offset -= 90;
            if (d.c.x != d.c.y) d.c = Vector2AddValue(d.c, 90);
        }
    }
    for (DrawingBreak& b : sheet.breaks) if (b.view == slot) b.level = !b.level;
    auto point = [](Vector2& p) { p = {-p.y, p.x}; };
    eachOn(sheet, slot, point, [&](Vector2& c, float&) { point(c); });
    sheet.follow.erase(slot);
}

bool lineCross(Vector2 a, Vector2 b, Vector2 c, Vector2 d, Vector2& at) {
    Vector2 p = Vector2Subtract(b, a), q = Vector2Subtract(d, c);
    float k = p.x * q.y - p.y * q.x;
    if (std::fabs(k) < 1e-3f * Vector2Length(p) * Vector2Length(q)) return false;
    float t = ((c.x - a.x) * q.y - (c.y - a.y) * q.x) / k;
    at = Vector2Add(a, Vector2Scale(p, t));
    return true;
}

std::vector<Vector2> snapPoints(const DrawingSheet& sheet, const ViewGeom& g, int slot) {
    std::vector<Vector2> out = g.points;
    for (const Arc& a : g.arcs) out.push_back(a.c);
    for (const DrawingMark& m : sheet.marks) {
        if (m.view != slot) continue;
        if (m.kind == 3) out.push_back(m.c);
        else if (m.kind == 2) out.push_back(m.a);
        else if (m.kind == 0) { out.push_back(m.a); out.push_back(m.b); }
    }
    for (const DrawingShape& s : sheet.shapes)
        if (s.view == slot) for (Vector2 p : shapePoints(s)) out.push_back(p);
    return out;
}

bool arcThrough(Vector2 a, Vector2 b, Vector2 by, Vector2& c, float& r, float& from, float& to) {
    if (!circleThrough(a, b, by, c, r) || r > 50 * Vector2Distance(a, b) + 1) return false;
    auto angle = [&](Vector2 p) { return std::atan2(p.y - c.y, p.x - c.x); };
    auto past = [&](float t) { t = std::fmod(t - from, 2 * PI); return t < 0 ? t + 2 * PI : t; };
    from = angle(a);
    float end = past(angle(b));
    if (past(angle(by)) > end) end -= 2 * PI;  // it goes the other way round
    to = from + end;
    return true;
}

std::vector<Vector2> shapePoints(const DrawingShape& s) {
    std::vector<Vector2> out = s.pts;
    if (s.pts.size() < 2) return out;
    const Vector2 a = s.pts[0], b = s.pts[1];
    if (s.kind == 1) { out.push_back({a.x, b.y}); out.push_back({b.x, a.y}); }
    if (s.kind == 2) out.resize(1);
    if (s.kind == 3 && s.pts.size() > 2) {
        Vector2 c;
        float r, from, to;
        out.resize(2);
        if (arcThrough(a, b, s.pts[2], c, r, from, to)) out.push_back(c);
    }
    return out;
}

std::vector<std::pair<Vector2, Vector2>> shapeEdges(const DrawingSheet& sheet, int slot) {
    std::vector<std::pair<Vector2, Vector2>> out;
    for (const DrawingShape& s : sheet.shapes) {
        if (s.view != slot || s.kind > 1 || s.pts.size() < 2) continue;
        std::vector<Vector2> p = s.pts;
        if (s.kind == 1) p = {s.pts[0], {s.pts[1].x, s.pts[0].y}, s.pts[1], {s.pts[0].x, s.pts[1].y}};
        for (size_t i = 0; i + 1 < p.size(); i++) out.push_back({p[i], p[i + 1]});
        if (s.kind == 1 || s.closed) out.push_back({p.back(), p[0]});
    }
    return out;
}

std::vector<Circle> shapeCircles(const DrawingSheet& sheet, int slot) {
    std::vector<Circle> out;
    for (const DrawingShape& s : sheet.shapes)
        if (s.view == slot && s.kind == 2 && s.pts.size() > 1) { Circle c; c.c = s.pts[0]; c.r = Vector2Distance(s.pts[0], s.pts[1]); out.push_back(c); }
    return out;
}

bool holeCircle(const ViewGeom& g, const Circle& hole, Vector2& middle, float& radius) {
    std::vector<Vector2> others;
    for (const Circle& c : g.circles)
        if (c.hidden == hole.hidden && std::fabs(c.r - hole.r) < 5e-3f && Vector2Distance(c.c, hole.c) > 1e-3f) others.push_back(c.c);
    if (others.size() > 80) others.resize(80);
    int best = 0;
    for (size_t i = 0; i < others.size(); i++)
        for (size_t k = i + 1; k < others.size(); k++) {
            Vector2 m;
            float r;
            if (!circleThrough(hole.c, others[i], others[k], m, r) || r > 20 * Vector2Distance(g.lo, g.hi)) continue;
            int n = 0;
            for (Vector2 o : others) n += std::fabs(Vector2Distance(o, m) - r) < r * 2e-3f + 2e-3f;
            if (n > best || (n == best && r < radius - 1e-3f)) { best = n; middle = m; radius = r; }
        }
    return best >= 2;
}

bool canProject(const DrawingSheet& sheet, int slot) {
    if (slot < FirstExtra) return slot >= 0 && slot != Iso;
    return slot - FirstExtra < (int)sheet.views.size() && sheet.views[slot - FirstExtra].kind >= 2 && !sheet.views[slot - FirstExtra].sheet && isFlat(sheet, slot);
}

bool canBreak(const DrawingSheet& sheet, int slot) {
    return isFlat(sheet, slot) && (slot < FirstExtra || sheet.views[slot - FirstExtra].kind != 1);
}

// The view the others in its row or column were taken from: views with the same one can share a break
static int firstOf(const DrawingSheet& sheet, int slot) {
    while (slot >= FirstExtra && slot - FirstExtra < (int)sheet.views.size() && sheet.views[slot - FirstExtra].parent >= 0) slot = sheet.views[slot - FirstExtra].parent;
    return slot < Iso ? (int)Front : slot;
}

static bool inSection(const DrawingSheet& sheet, int slot) {  // sections, and details of them, have hatching instead of hidden lines
    slot = wholeView(sheet, slot);
    return slot >= FirstExtra && sheet.views[slot - FirstExtra].kind == 0;
}

int styleOf(const DrawingSheet& sheet, int slot) {
    int own = slot < FirstExtra ? sheet.style[slot] : sheet.views[slot - FirstExtra].style;
    if (own < 0 && slot >= FirstExtra && sheet.views[slot - FirstExtra].kind == 1) return styleOf(sheet, sheet.views[slot - FirstExtra].parent);
    if (own >= 0) return own;
    return sheet.hidden && isFlat(sheet, slot) && !inSection(sheet, slot) ? WithHidden : Lines;
}

bool isFlat(const DrawingSheet& sheet, int slot) {
    if (slot < FirstExtra) return slot >= 0 && slot != Iso;
    if (slot - FirstExtra >= (int)sheet.views.size()) return false;
    const DrawingView& v = sheet.views[slot - FirstExtra];
    switch (v.kind) {
    case 1: return isFlat(sheet, v.parent);
    case 2: return v.sheet > 0 || v.orient < kFlatOrients;
    case 3: return (v.b.x == 0 || v.b.y == 0) && isFlat(sheet, v.parent);
    default: return true;
    }
}

void removeView(DrawingSheet& sheet, int slot) {
    int i = slot - FirstExtra;
    if (i < 0 || i >= (int)sheet.views.size()) return;
    for (int k = (int)sheet.views.size() - 1; k > i; k--)  // details taken from it go too
        if (sheet.views[k].parent == slot) removeView(sheet, FirstExtra + k);
    sheet.views.erase(sheet.views.begin() + i);
    auto tidy = [&](auto& list) {
        list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& x) { return x.view == slot; }), list.end());
        for (auto& x : list) if (x.view > slot) x.view--;
    };
    tidy(sheet.dims);
    tidy(sheet.balloons);
    tidy(sheet.notes);
    tidy(sheet.marks);
    tidy(sheet.symbols);
    tidy(sheet.breaks);
    tidy(sheet.shapes);
    if (sheet.holeView == slot) sheet.holeView = -1;
    else if (sheet.holeView > slot) sheet.holeView--;
    if (sheet.bendView == slot) sheet.bendView = -1;
    else if (sheet.bendView > slot) sheet.bendView--;
    std::map<int, DrawingFollow> follow;
    for (auto& [k, f] : sheet.follow) if (k != slot) follow[k > slot ? k - 1 : k] = std::move(f);
    sheet.follow.swap(follow);
    for (DrawingView& v : sheet.views) if (v.parent > slot) v.parent--;
}

std::string nextLetter(const DrawingSheet& sheet) {
    for (char c = 'A'; c <= 'Z'; c++) {
        if (c == 'I' || c == 'O' || c == 'Q') continue;  // too much like 1 and 0
        bool taken = false;
        for (const DrawingView& v : sheet.views) taken |= v.letter == std::string(1, c);
        if (!taken) return std::string(1, c);
    }
    return "Z" + std::to_string(sheet.views.size());
}

// ---------------------------------------------------------------------------
// Parts list
// ---------------------------------------------------------------------------
BodyShape bodyShape(int body, const std::vector<Triangle3>& tris) {
    BodyShape s;
    s.body = body;
    if (tris.empty()) return s;
    // Volume integrals over the pyramids from a point near the part to each triangle
    const Vector3 o = tris[0].a;
    struct V { double x, y, z; };
    auto rel = [&](Vector3 p) { return V{(double)p.x - o.x, (double)p.y - o.y, (double)p.z - o.z}; };
    auto det = [](V a, V b, V c) { return a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x); };
    double vol = 0, mean[3] = {0, 0, 0}, m2[3][3] = {};
    for (const Triangle3& t : tris) {
        s.area += Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2;
        V p[3] = {rel(t.a), rel(t.b), rel(t.c)};
        double v = det(p[0], p[1], p[2]) / 6;
        vol += v;
        double q[3][3], sum[3] = {0, 0, 0};
        for (int k = 0; k < 3; k++) { q[k][0] = p[k].x; q[k][1] = p[k].y; q[k][2] = p[k].z; }
        for (int i = 0; i < 3; i++) { sum[i] = q[0][i] + q[1][i] + q[2][i]; mean[i] += v * sum[i] / 4; }
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) m2[i][j] += v / 20 * (q[0][i] * q[0][j] + q[1][i] * q[1][j] + q[2][i] * q[2][j] + sum[i] * sum[j]);
    }
    s.volume = std::fabs(vol);
    if (s.volume < 1e-9) return s;
    double a[3][3], e[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (double& x : mean) x /= vol;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) a[i][j] = m2[i][j] / vol - mean[i] * mean[j];
    // The body's own axes (Jacobi rotations): columns of e
    for (int sweep = 0; sweep < 30; sweep++)
        for (int p = 0; p < 2; p++)
            for (int q = p + 1; q < 3; q++) {
                if (std::fabs(a[p][q]) < 1e-15) continue;
                double th = 0.5 * std::atan2(2 * a[p][q], a[q][q] - a[p][p]), c = std::cos(th), n = std::sin(th);
                for (int k = 0; k < 3; k++) { double x = a[k][p], y = a[k][q]; a[k][p] = c * x - n * y; a[k][q] = n * x + c * y; }
                for (int k = 0; k < 3; k++) { double x = a[p][k], y = a[q][k]; a[p][k] = c * x - n * y; a[q][k] = n * x + c * y; }
                for (int k = 0; k < 3; k++) { double x = e[k][p], y = e[k][q]; e[k][p] = c * x - n * y; e[k][q] = n * x + c * y; }
            }
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&](int i, int j) { return a[i][i] > a[j][j]; });
    for (int k = 0; k < 3; k++) s.spread[k] = std::sqrt(std::max(a[order[k]][order[k]], 0.0));
    // Left or right hand: which way the material leans along each axis. Only for bodies whose axes are clear.
    if (s.spread[0] > s.spread[1] * 1.01 && s.spread[1] > s.spread[2] * 1.01 && s.spread[2] > 1e-6) {
        double lean = 1;
        V ax[3];
        for (int k = 0; k < 3; k++) {
            ax[k] = {e[0][order[k]], e[1][order[k]], e[2][order[k]]};
            double m = ax[k].x * mean[0] + ax[k].y * mean[1] + ax[k].z * mean[2], m3 = 0;
            for (const Triangle3& t : tris) {
                V p[3] = {rel(t.a), rel(t.b), rel(t.c)};
                double v = det(p[0], p[1], p[2]) / 6, f[3];
                for (int i = 0; i < 3; i++) f[i] = ax[k].x * p[i].x + ax[k].y * p[i].y + ax[k].z * p[i].z;
                double h = 0;  // all products of three of them
                for (int i = 0; i < 3; i++)
                    for (int j = i; j < 3; j++)
                        for (int n = j; n < 3; n++) h += f[i] * f[j] * f[n];
                m3 += v * h / 20;
            }
            double sd = s.spread[k];
            double skew = (m3 / vol - 3 * m * sd * sd - m * m * m) / (sd * sd * sd);
            lean *= std::fabs(skew) > 0.01 ? (skew > 0 ? 1 : -1) : 0;
        }
        s.hand = (int)(lean * (det(ax[0], ax[1], ax[2]) > 0 ? 1 : -1));
    }
    return s;
}

bool sameShape(const BodyShape& a, const BodyShape& b) {
    auto close = [](double x, double y, double part) { return std::fabs(x - y) <= part * std::max(std::fabs(x), std::fabs(y)) + 1e-6; };
    if (!close(a.volume, b.volume, 1e-3) || !close(a.area, b.area, 1e-3)) return false;
    for (int k = 0; k < 3; k++) if (!close(a.spread[k], b.spread[k], 1e-3)) return false;
    return !a.hand || !b.hand || a.hand == b.hand;
}

// "Bolt 2", "Bolt (2)" and "Bolt #2" are all a "Bolt".
static std::string nameStem(std::string n) {
    size_t e = n.find_last_not_of(" 0123456789()#:");
    return e == std::string::npos ? n : n.substr(0, e + 1);
}

std::vector<PartItem> partItems(const Document& doc, const std::vector<BodyShape>& bodies) {
    auto given = [&](int body) -> std::string {
        auto it = doc.bodyNames.find(body);
        if (it != doc.bodyNames.end() && !it->second.empty()) return it->second;
        for (const Feature& f : doc.features)  // a component or mesh is called after its file
            if (f.type == FeatureType::Import && f.body == body && !f.suppressed) {
                std::string file = f.linkPath.empty() ? f.meshFile : f.linkPath;
                size_t s = file.find_last_of("/\\"), d = file.rfind('.');
                size_t from = s == std::string::npos ? 0 : s + 1;
                file = file.substr(from, d == std::string::npos || d < from ? std::string::npos : d - from);
                if (!file.empty()) return file;
            }
        return "";
    };
    std::vector<PartItem> out;
    std::vector<const BodyShape*> first;
    std::vector<bool> named;
    for (const BodyShape& b : bodies) {
        std::string n = given(b.body);
        size_t k = 0;
        for (; k < out.size(); k++)
            if (sameShape(*first[k], b) && (n.empty() || !named[k] || nameStem(n) == nameStem(out[k].name))) break;
        if (k == out.size()) {
            PartItem it;
            it.number = (int)k + 1;
            it.name = n.empty() ? doc.bodyName(b.body) : n;
            out.push_back(it);
            first.push_back(&b);
            named.push_back(!n.empty());
        } else if (!n.empty()) {
            out[k].name = named[k] && n != out[k].name ? nameStem(n) : n;
            named[k] = true;
        }
        out[k].bodies.push_back(b.body);
    }
    for (PartItem& it : out) {
        const size_t colon = it.name.rfind(':');  // "plate:1" is one of the plates; the list counts them
        if (colon != std::string::npos && colon > 0 && colon + 1 < it.name.size() && it.name.find_first_not_of("0123456789", colon + 1) == std::string::npos)
            it.name.erase(colon);
        for (int b : it.bodies) {
            auto t = doc.drawing.partMaterials.find(b);
            if (it.material.empty() && t != doc.drawing.partMaterials.end()) it.material = t->second;
        }
        for (int b : it.bodies) {
            auto r = doc.render.materials.find(b);
            if (it.material.empty() && r != doc.render.materials.end() && r->second >= 0 && r->second < rnd::kMaterialCount)
                it.material = rnd::kMaterials[r->second].name;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
static const float kPartsCol[4] = {12, 12, 52, 34};  // item, quantity, name, material
static const float kPartsW = 110;
static float titleHeight(const DrawingSheet& s) { return s.titleStyle ? 46.0f + 10 * (((int)s.fields.size() + 3) / 4) : 32.0f; }
static const float kRevCol[4] = {12, 60, 24, 24}, kRevW = 120;     // number, what changed, date, by

Rectangle Layout::partsRow(int i) const {
    int block = i < 0 ? 0 : i / std::max(partsRows, 1), line = i < 0 ? 0 : i % std::max(partsRows, 1) + 1;
    return {parts.x + parts.width - (block + 1) * kPartsW, parts.y + parts.height - (line + 1) * partsRowH, kPartsW, partsRowH};
}

float Layout::run(int view, bool level, float t) const {
    const float k = scales[view];
    float out = k * t;
    for (const Cutout& c : cuts[view])
        if (c.level == level) out -= (k * (c.to - c.from) - c.gap) * std::clamp((t - c.from) / (c.to - c.from), 0.0f, 1.0f);
    return out;
}

float Layout::place(int view, bool level, float r) const {
    const float k = scales[view];
    float less = 0;  // sheet mm taken off so far
    for (const Cutout& c : cuts[view]) {
        if (c.level != level) continue;
        const float at = k * c.from - less;
        if (r <= at) break;
        if (r < at + c.gap) return c.from + (c.to - c.from) * (r - at) / c.gap;
        less += k * (c.to - c.from) - c.gap;
    }
    return (r + less) / k;
}

bool Layout::gone(int view, Vector2 p) const {
    if (!broken(view)) return false;
    for (const Cutout& c : cuts[view]) { float t = c.level ? p.y : p.x; if (t > c.from + 1e-4f && t < c.to - 1e-4f) return true; }
    return false;
}

std::vector<std::vector<Vector2>> Layout::trim(int view, const std::vector<Vector2>& line) const {
    std::vector<std::vector<Vector2>> out;
    if (!broken(view)) {
        out.emplace_back();
        out[0].reserve(line.size());
        for (Vector2 p : line) out[0].push_back(toSheet(view, p));
        return out;
    }
    std::vector<Vector2> now;
    auto flush = [&] { if (now.size() > 1) out.push_back(now); now.clear(); };
    for (size_t i = 0; i + 1 < line.size(); i++) {
        const Vector2 a = line[i], b = line[i + 1];
        std::vector<float> at = {0, 1};
        for (const Cutout& c : cuts[view]) {
            const float s = c.level ? a.y : a.x, e = c.level ? b.y : b.x;
            if (std::fabs(e - s) < 1e-6f) continue;
            for (float t : {(c.from - s) / (e - s), (c.to - s) / (e - s)}) if (t > 0 && t < 1) at.push_back(t);
        }
        std::sort(at.begin(), at.end());
        for (size_t k = 0; k + 1 < at.size(); k++) {
            if (at[k + 1] - at[k] < 1e-6f) continue;
            if (gone(view, Vector2Lerp(a, b, (at[k] + at[k + 1]) / 2))) { flush(); continue; }
            if (now.empty()) now.push_back(toSheet(view, Vector2Lerp(a, b, at[k])));
            now.push_back(toSheet(view, Vector2Lerp(a, b, at[k + 1])));
        }
    }
    flush();
    return out;
}

std::vector<std::pair<Vector2, Vector2>> Layout::pieces(int view, Vector2 lo, Vector2 hi) const {
    if (!broken(view)) return {{lo, hi}};
    std::vector<std::pair<float, float>> part[2];
    for (int way = 0; way < 2; way++) {
        float from = way ? lo.y : lo.x;
        for (const Cutout& c : cuts[view]) if (c.level == (way == 1)) { part[way].push_back({from, c.from}); from = c.to; }
        part[way].push_back({from, way ? hi.y : hi.x});
    }
    std::vector<std::pair<Vector2, Vector2>> out;
    for (auto [x0, x1] : part[0]) for (auto [y0, y1] : part[1]) out.push_back({{x0, y0}, {x1, y1}});
    return out;
}

// What is left out of a view: its own breaks, and those of the views lined up with it
static std::vector<Cutout> cutouts(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, int slot) {
    std::vector<Cutout> out;
    if (g[slot].empty || !canBreak(sheet, slot)) return out;
    for (int i = 0; i < (int)sheet.breaks.size(); i++) {
        const DrawingBreak& b = sheet.breaks[i];
        if (b.view < 0 || b.view >= (int)g.size()) continue;
        if (b.view != slot) {  // the same way across the sheet must be the same way along the part
            if (!b.along || !canBreak(sheet, b.view) || firstOf(sheet, slot) != firstOf(sheet, b.view)) continue;
            const Axes &p = g[slot].axes, &q = g[b.view].axes;
            if (Vector3Distance(b.level ? p.v : p.u, b.level ? q.v : q.u) > 1e-3f) continue;
        }
        Cutout c;
        c.index = i;
        c.level = b.level;
        c.gap = std::max(b.gap, 0.1f);
        c.style = b.style;
        c.from = b.level ? std::min(b.a.y, b.b.y) : std::min(b.a.x, b.b.x);
        c.to = b.level ? std::max(b.a.y, b.b.y) : std::max(b.a.x, b.b.x);
        const float lo = b.level ? g[slot].lo.y : g[slot].lo.x, hi = b.level ? g[slot].hi.y : g[slot].hi.x;
        c.from = std::max(c.from, lo + (hi - lo) * 0.01f);  // something is left at both ends
        c.to = std::min(c.to, hi - (hi - lo) * 0.01f);
        if (c.to - c.from > 1e-3f) out.push_back(c);
    }
    std::sort(out.begin(), out.end(), [](const Cutout& a, const Cutout& b) { return a.level != b.level ? a.level < b.level : a.from < b.from; });
    std::vector<Cutout> apart;
    for (Cutout c : out) {
        if (!apart.empty() && apart.back().level == c.level) c.from = std::max(c.from, apart.back().to + (c.to - c.from) * 0.01f + 1e-3f);
        if (c.to - c.from > 1e-3f) apart.push_back(c);
    }
    return apart;
}

// The hole table as it is written, and where it stands
struct HoleTable {
    std::vector<HoleRow> holes;
    std::vector<std::vector<std::string>> cells, all;  // the header first. all = also what there is no room for
    std::vector<float> cols;
    Table table;
};
static HoleTable makeHoleTable(const DrawingSheet& sheet, const ViewGeom& g, const Units& u, Rectangle frame);
static Table makeBendTable(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, Rectangle frame);

// Which sides of a flat view a cutting line comes out at, with its arrow and letter: sizes stand further out there
static void cutSides(const DrawingSheet& sheet, int view, bool& level, bool& upright) {
    level = upright = false;
    if (!sheet.fill) return;
    for (const DrawingView& v : sheet.views) {
        if (v.kind != 0 || v.parent != view) continue;
        const Vector2 way = Vector2Subtract(v.b, v.a);
        (std::fabs(way.x) > std::fabs(way.y) ? level : upright) = true;
    }
}

// How much room the sizes round a view need, sheet mm: left, top, right, bottom
struct Room { float left = 0, top = 0, right = 0, bottom = 0; };

static Rectangle withRoom(Rectangle r, const Room& m) { return {r.x - m.left, r.y - m.top, r.width + m.left + m.right, r.height + m.top + m.bottom}; }

// The views as big as they can be with nothing on top of anything: round the title block and the tables, and the isometric view
// wherever there is room for it. false = they don't fit at any scale (then they are laid out the old way).
static bool fillSheet(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, Layout& l, const Vector2 size[4], Vector2 middle[4]) {
    const bool first = sheet.projection == 0;
    std::vector<Rectangle> taken = {l.titleBlock};
    if (l.partsCount) taken.push_back(l.parts);
    if (!sheet.revisions.empty()) taken.push_back({l.frame.x + l.frame.width - kRevW, l.frame.y, kRevW, 6.0f * (sheet.revisions.size() + 1)});
    if (sheet.holeView >= 0 && sheet.holeView < (int)g.size() && sheet.holeMove.x == 0 && sheet.holeMove.y == 0) taken.push_back(makeHoleTable(sheet, g[sheet.holeView], l.units, l.frame).table.box);
    if (sheet.bendMove.x == 0 && sheet.bendMove.y == 0) if (const Table t = makeBendTable(sheet, g, l.frame); t.rows) taken.push_back(t.box);
    const Rectangle in = {l.frame.x + 3, l.frame.y + 3, l.frame.width - 6, l.frame.height - 6};
    auto isFree = [&](Rectangle r, const std::vector<Rectangle>& others) {
        if (r.x < in.x - 0.01f || r.y < in.y - 0.01f || r.x + r.width > in.x + in.width + 0.01f || r.y + r.height > in.y + in.height + 0.01f) return false;
        return std::none_of(others.begin(), others.end(), [&](Rectangle o) { return CheckCollisionRecs(r, o); });
    };
    const Turned turned = findTurned(sheet, g);
    const bool holes = std::any_of(g.begin(), g.begin() + 3, [](const ViewGeom& v) { return std::any_of(v.circles.begin(), v.circles.end(), [](const Circle& c) { return !c.hidden; }); });
    const Vector2 wish = {l.frame.x + l.frame.width / 2, (l.frame.y + l.titleBlock.y) / 2};  // the middle of what is over the title block

    struct Answer { float scale = 0, iso = 0; Vector2 at[4]; } best;
    auto use = [&](const Answer& a) {
        if (a.scale <= 0) return false;
        l.scale = a.scale;
        l.isoScale = a.iso > 0 ? a.iso : a.scale;
        if (a.iso <= 0) l.shown[Iso] = 0;
        for (int i = 0; i < 4; i++) middle[i] = a.at[i];
        return true;
    };
    // It is asked for every picture on the screen: the answers to the last questions are kept
    std::vector<float> asked = {in.x, in.y, in.width, in.height, (float)first, (float)sheet.scaleIndex, (float)sheet.autoDims, (float)sheet.autoBalloons, (float)holes, (float)l.units.unit, (float)l.units.decimals};
    for (const Rectangle& r : taken) asked.insert(asked.end(), {r.x, r.y, r.width, r.height});
    for (int i = 0; i < 4; i++) {
        bool level = false, upright = false;
        cutSides(sheet, i, level, upright);
        asked.insert(asked.end(), {(float)l.shown[i], size[i].x, size[i].y, (float)level, (float)upright});
    }
    asked.insert(asked.end(), {(float)turned.view, (float)turned.level, (float)turned.rows[0], (float)turned.rows[1]});
    asked.insert(asked.end(), turned.cuts.begin(), turned.cuts.end());
    static thread_local std::vector<std::pair<std::vector<float>, Answer>> known;
    for (const auto& [question, answer] : known) if (question == asked) return use(answer);
    auto keep = [&](const Answer& a) {
        if (known.size() >= 16) known.erase(known.begin());
        known.push_back({asked, a});
        return use(a);
    };
    auto tryScale = [&](float k, Answer& out) {
        Room room[4];
        for (Room& r : room) r = {4, 4, 4, 4};
        for (int view = 0; view < 3 && sheet.autoDims; view++) {
            bool level = false, upright = false;
            cutSides(sheet, view, level, upright);
            const bool said = turned.ok() && turned.view == view, plain = !turned.ok();
            float side = said || (plain && view != Side) ? 13 : 4, under = said || (plain && view == Front) ? 13 : 4, other = 4, over = 4;
            if (holes && !said && view != Side) { over = 11; if (view == Top) under = std::max(under, first ? 12.0f : 8.0f); }  // their notes
            if (said) {
                int rows = 0;
                lengthRows(turned, k, l.units, rows);
                const int far = first ? 1 : 0;
                if (turned.level) {
                    under += 8.0f * rows;
                    side += 8.0f * turned.rows[far];
                    if (const int n = turned.rows[1 - far]) other = 8.0f * n + 5;
                } else {
                    side += 8.0f * rows;
                    under += 8.0f * turned.rows[0];
                    if (const int n = turned.rows[1]) over = 8.0f * n + 8;
                }
            }
            if (level) { side += 9; other = std::max(other, 12.0f); }
            if (upright) { under += 9; over = std::max(over, 12.0f); }
            room[view] = first ? Room{other, over, side, under} : Room{side, over, other, under};
        }
        for (int i = 0; i < 3; i++) if (!l.shown[i]) room[i] = {};
        const Vector2 f = Vector2Scale(size[Front], k), t = Vector2Scale(size[Top], k), s = Vector2Scale(size[Side], k);
        // Everything from the middle of the front view
        const float down = first ? 1.0f : -1.0f;
        Vector2 at[3] = {{0, 0}, {0, 0}, {0, 0}};
        const float between = std::max(first ? room[Front].bottom + room[Top].top : room[Top].bottom + room[Front].top, 22.0f);
        at[Top].y = down * (std::max(f.y, l.shown[Side] ? s.y : 0) / 2 + between + t.y / 2);
        const float wide = std::max(f.x, t.x), beside = first ? std::max(room[Front].left, room[Top].left) + room[Side].right : std::max(room[Front].right, room[Top].right) + room[Side].left;
        at[Side].x = -down * (wide / 2 + std::max(beside, 22.0f) + s.x / 2);
        std::vector<Rectangle> boxes;
        Vector2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
        const Vector2 full[3] = {f, t, s};
        for (int i = 0; i < 3; i++) {
            if (!l.shown[i]) continue;
            boxes.push_back(withRoom({at[i].x - full[i].x / 2, at[i].y - full[i].y / 2, full[i].x, full[i].y}, room[i]));
            lo = Vector2Min(lo, {boxes.back().x, boxes.back().y});
            hi = Vector2Max(hi, {boxes.back().x + boxes.back().width, boxes.back().y + boxes.back().height});
        }
        const Vector2 slack = {in.width - (hi.x - lo.x), in.height - (hi.y - lo.y)};
        if (slack.x < 0 || slack.y < 0) return false;
        // The isometric view: how big it can be beside views that stand there
        const float around = sheet.autoBalloons ? 14.0f : 3.0f;
        const Vector2 iso = size[Iso];
        const float step = std::max(5.0f, in.width / 70);
        auto placeIso = [&](Vector2 from, float want, float& scale, Vector2& middleOf) {
            std::vector<Rectangle> others = taken;
            for (Rectangle b : boxes) others.push_back({b.x + from.x, b.y + from.y, b.width, b.height});
            const Vector2 home = {from.x + at[Side].x, from.y + at[Top].y};  // under or over the side view, where people look for it
            for (int i = 0; i < kScaleCount; i++) {
                const float q = kScales[i];
                if (q > k * 1.0001f || q < want) continue;
                const float w = iso.x * q + 2 * around, h = iso.y * q + 8;
                if (w > in.width || h > in.height) continue;
                float nearest = 1e30f;
                auto offer = [&](float x, float y) {
                    const Rectangle r = {x, y, w, h};
                    const Vector2 c = {x + w / 2, y + iso.y * q / 2 + 1};
                    const float d = Vector2Distance(c, home);
                    if (d < nearest && isFree(r, others)) { nearest = d; middleOf = c; }
                };
                offer(home.x - w / 2, home.y - iso.y * q / 2 - 1);
                if (nearest > 1) for (float y = in.y; y <= in.y + in.height - h; y += step) for (float x = in.x; x <= in.x + in.width - w; x += step) offer(x, y);
                if (nearest < 1e29f) { scale = q; return true; }
            }
            return false;
        };
        struct Place { Vector2 from; float away; };
        std::vector<Place> places;
        for (int i = -1; i <= 12; i++)
            for (int j = -1; j <= 12; j++) {
                Vector2 from = {in.x + slack.x * i / 12.0f - lo.x, in.y + slack.y * j / 12.0f - lo.y};
                if (i < 0) from.x = std::clamp(wish.x - (lo.x + hi.x) / 2, in.x - lo.x, in.x + slack.x - lo.x);
                if (j < 0) from.y = std::clamp(wish.y - (lo.y + hi.y) / 2, in.y - lo.y, in.y + slack.y - lo.y);
                bool ok = true;
                for (Rectangle b : boxes) ok &= isFree({b.x + from.x, b.y + from.y, b.width, b.height}, taken);
                if (ok) places.push_back({from, Vector2Distance({from.x + (lo.x + hi.x) / 2, from.y + (lo.y + hi.y) / 2}, wish)});
            }
        if (places.empty()) return false;
        std::sort(places.begin(), places.end(), [](const Place& a, const Place& b) { return a.away < b.away; });
        Vector2 from = places[0].from, isoAt{0, 0};
        float isoScale = 0;
        if (l.shown[Iso]) {
            // near the middle first; moving over is worth it when the isometric view gets bigger by it
            for (size_t i = 0; i < places.size() && isoScale < k * 0.999f; i += std::max<size_t>(1, places.size() / 24)) {
                float q = 0;
                Vector2 c{};
                if (placeIso(places[i].from, isoScale > 0 ? isoScale * 1.01f : 0, q, c) && q > isoScale) { isoScale = q; isoAt = c; from = places[i].from; }
            }
        }
        out.scale = k;
        out.iso = isoScale;
        for (int i = 0; i < 3; i++) out.at[i] = Vector2Add(from, at[i]);
        out.at[Iso] = isoAt;
        return true;
    };
    const float isoLong = std::max(size[Iso].x, size[Iso].y);
    for (int i = 0; i < kScaleCount; i++) {
        if (sheet.scaleIndex >= 0 && sheet.scaleIndex < kScaleCount && i != sheet.scaleIndex) continue;
        Answer now;
        if (!tryScale(kScales[i], now)) continue;
        // One step smaller is fine when the isometric view would be a crumb, or not there at all
        const bool good = !l.shown[Iso] || now.iso * isoLong >= std::min(28.0f, isoLong * now.scale * 0.99f);
        if (best.scale <= 0) { best = now; if (good) break; continue; }
        if (good) best = now;
        break;
    }
    return keep(best);
}

Layout layoutSheet(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, int items) {
    Layout l;
    l.units = {sheet.units, sheet.decimals};
    size_t slots = std::max(g.size(), (size_t)FirstExtra);
    l.shown.assign(slots, 0);
    l.centre.assign(slots, {0, 0});
    l.mid.assign(slots, {0, 0});
    l.box.assign(slots, Rectangle{});
    l.scales.assign(slots, 1.0f);
    l.cuts.assign(slots, {});
    l.midRun.assign(slots, {0, 0});
    if (!sheet.breaks.empty()) for (int i = 0; i < (int)g.size(); i++) l.cuts[i] = cutouts(sheet, g, i);
    l.paper = paperSize(sheet.paper, sheet.portrait);
    l.frame = {20, 10, l.paper.x - 30, l.paper.y - 20};
    const float titleH = titleHeight(sheet);
    l.titleBlock = {l.frame.x + l.frame.width - 180, l.frame.y + l.frame.height - titleH, 180, titleH};
    if (sheet.partsList && items > 0) {
        l.partsCount = items;
        l.partsRows = std::min(items, (int)((l.titleBlock.y - l.frame.y) / l.partsRowH) - 1);
        int blocks = (items + l.partsRows - 1) / l.partsRows;
        float w = blocks * kPartsW, h = (l.partsRows + 1) * l.partsRowH;
        l.parts = {l.frame.x + l.frame.width - w + sheet.partsMove.x, l.titleBlock.y - h + sheet.partsMove.y, w, h};
    }
    for (int i = 0; i < FirstExtra && i < (int)g.size(); i++) l.shown[i] = !g[i].empty && (i != Iso || sheet.iso) && !sheet.off[i];
    if (g.empty() || g[Front].empty) return l;

    auto whole = [&](int i) {  // without what is left out of it
        Vector2 s = Vector2Subtract(g[i].hi, g[i].lo);
        for (const Cutout& c : l.cuts[i]) (c.level ? s.y : s.x) -= c.to - c.from;
        return s;
    };
    auto sz = [&](int i) { return l.shown[i] ? whole(i) : Vector2{0, 0}; };
    Vector2 f = whole(Front), t = sz(Top), s = sz(Side), iso = sz(Iso);
    const float gap = 22;  // room for dimensions between views
    const float gapX = gap + (sheet.autoBalloons && l.shown[Iso] ? 24 : 0);  // ...and for balloons beside the isometric one
    Rectangle area = {l.frame.x + 6, l.frame.y + 6, l.frame.width - 12, l.frame.height - 12 - l.titleBlock.height};
    // The flat views decide the scale; the isometric view gets the corner that is left (smaller if it must).
    float colFT = std::max(f.x, t.x), rowFS = std::max(f.y, s.y);
    auto fitIn = [&](Rectangle a, float edge = 22) {
        return std::min((a.width - 2 * edge - gapX) / std::max(colFT + s.x, 1e-3f), (a.height - 2 * edge - gap) / std::max(rowFS + t.y, 1e-3f));
    };
    float atLeast = 0;
    if (l.partsCount) {  // the views go above the parts list, or beside it: whichever leaves them bigger
        Rectangle above = area, beside = area;
        above.height -= l.parts.height;
        beside.width -= l.parts.width;
        const float alone = fitIn(area);
        area = fitIn(above) >= fitIn(beside) ? above : beside;
        // Rather a narrower edge round the views than a whole step down in scale, just because the list was put on
        atLeast = std::min(alone, fitIn(area, 11));
        area.height = std::max(area.height, 3 * gap + 10);
        area.width = std::max(area.width, 3 * gap + 10);
    }
    float scale = fitScale(std::max({fitIn(area), atLeast, 1e-4f}));
    if (!l.shown[Front] && !l.shown[Top] && !l.shown[Side] && !sheet.views.empty()) {  // views put on by hand: about a third of the sheet each
        Vector2 a = whole(Top), b = whole(Side);
        scale = fitScale(std::max(std::min(l.paper.x * 0.36f / std::max({f.x, a.x, b.x, 1e-3f}), l.paper.y * 0.36f / std::max({f.y, a.y, b.y, 1e-3f})), 1e-4f));
    }
    if (sheet.scaleIndex >= 0 && sheet.scaleIndex < kScaleCount) scale = kScales[sheet.scaleIndex];
    l.scale = scale;
    float isoScale = scale;
    if (l.shown[Iso]) {
        float cellW = area.width - 2 * gap - gapX - colFT * scale, cellH = area.height - 3 * gap - rowFS * scale;
        if (sheet.autoBalloons) cellW -= 6;  // balloons on the outside too
        float fitIso = std::min(cellW / std::max(iso.x, 1e-3f), cellH / std::max(iso.y, 1e-3f));
        if (fitIso < scale) isoScale = fitScale(std::max(fitIso, 1e-4f));
    }
    l.isoScale = isoScale;
    for (int i = 0; i < FirstExtra; i++) l.scales[i] = i == Iso ? isoScale : scale;

    // Columns and rows: first angle puts the top view below the front and the side (seen from the right)
    // on the left; third angle puts the top view above and the side view on the right.
    bool first = sheet.projection == 0;
    float wFT = colFT * scale, wSI = std::max(s.x * scale, iso.x * isoScale);
    float hFS = rowFS * scale, hTI = std::max(t.y * scale, iso.y * isoScale);
    float totalW = wFT + wSI + gapX, totalH = hFS + hTI + gap;
    float x0 = area.x + (area.width - totalW) / 2, y0 = area.y + (area.height - totalH) / 2;
    float colFTx = first ? x0 + wSI + gapX + wFT / 2 : x0 + wFT / 2;
    float colSIx = first ? x0 + wSI / 2 : x0 + wFT + gapX + wSI / 2;
    float rowFSy = first ? y0 + hFS / 2 : y0 + hTI + gap + hFS / 2;
    float rowTIy = first ? y0 + hFS + gap + hTI / 2 : y0 + hTI / 2;
    Vector2 m0 = sheet.move[0];
    l.centre[Front] = {colFTx + m0.x, rowFSy + m0.y};
    l.centre[Top]   = {colFTx + m0.x, rowTIy + m0.y + sheet.move[1].y};
    l.centre[Side]  = {colSIx + m0.x + sheet.move[2].x, rowFSy + m0.y};
    l.centre[Iso]   = {colSIx + sheet.move[3].x, rowTIy + sheet.move[3].y};
    if (sheet.fill && (l.shown[Front] || l.shown[Top] || l.shown[Side])) {
        const Vector2 sizes[4] = {sz(Front), sz(Top), sz(Side), sz(Iso)};
        Vector2 at[4];
        if (fillSheet(sheet, g, l, sizes, at)) {
            for (int i = 0; i < FirstExtra; i++) {
                l.scales[i] = i == Iso ? l.isoScale : l.scale;
                l.centre[i] = Vector2Add(at[i], sheet.move[i]);
            }
            l.centre[Top].x += m0.x;
            l.centre[Top].y += m0.y;
            l.centre[Side].x += m0.x;
            l.centre[Side].y += m0.y;
        }
    }
    auto place = [&](int i) {
        l.mid[i] = Vector2Scale(Vector2Add(g[i].lo, g[i].hi), 0.5f);
        Vector2 d = Vector2Scale(Vector2Subtract(g[i].hi, g[i].lo), l.scales[i]);
        if (l.broken(i)) {
            const Vector2 r0 = {l.run(i, false, g[i].lo.x), l.run(i, true, g[i].lo.y)}, r1 = {l.run(i, false, g[i].hi.x), l.run(i, true, g[i].hi.y)};
            l.midRun[i] = Vector2Scale(Vector2Add(r0, r1), 0.5f);
            d = Vector2Subtract(r1, r0);
        }
        l.box[i] = {l.centre[i].x - d.x / 2, l.centre[i].y - d.y / 2, d.x, d.y};
    };
    for (int i = 0; i < FirstExtra; i++) place(i);

    // Views added by hand: where they were put, from the middle of their parent (base views: on the sheet)
    for (int i = FirstExtra; i < (int)g.size() && i - FirstExtra < (int)sheet.views.size(); i++) {
        const DrawingView& v = sheet.views[i - FirstExtra];
        l.shown[i] = !g[i].empty && (v.parent != Iso || sheet.iso);
        float ps = v.parent < 0 ? l.scale : l.scales[v.parent];
        l.scales[i] = v.scale > 0 ? v.scale : ps;
        if (v.scale <= 0 && v.kind == 1) {
            l.scales[i] = std::ceil(ps * 2);
            for (int k = kScaleCount - 1; k >= 0; k--)
                if (kScales[k] >= ps * 2 * 0.999f) { l.scales[i] = kScales[k]; break; }
        }
        l.centre[i] = v.parent < 0 ? v.pos : Vector2Add(l.centre[v.parent], v.pos);
        Vector2 d = Vector2Scale(sz(i), l.scales[i]);  // stay on the sheet, also when the paper gets smaller
        auto keep = [](float c, float size, float lo, float len) {
            return size + 4 >= len ? c : std::clamp(c, lo + size / 2 + 2, lo + len - size / 2 - 2);
        };
        l.centre[i].x = keep(l.centre[i].x, d.x, l.frame.x, l.frame.width);
        l.centre[i].y = keep(l.centre[i].y, d.y, l.frame.y, l.frame.height);
        place(i);
    }
    return l;
}

// How big a text is on paper, without a painter: for finding room
static const char* const kTimes = "\xC3\x97";  // ×
static float signWidth(const std::string& s, float h, const Measure& width);
static const Measure kPaper = [](const std::string& t, float h) { return helveticaWidth(t, h); };

// Automatic hole notes that were not dragged anywhere: the nearest place where they cover nothing.
static void placeNotes(Scene& s) {
    const Layout& l = s.l;
    std::vector<Rectangle> taken;  // where no text can be
    std::vector<std::pair<Vector2, Vector2>> lines;
    auto grown = [](Rectangle r, float by) { return Rectangle{r.x - by, r.y - by, r.width + 2 * by, r.height + 2 * by}; };
    auto textBox = [](const SheetText& t) {
        const float a = t.angle * DEG2RAD, x0 = t.align == 1 ? -t.w / 2 : 0;
        Vector2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
        for (int k = 0; k < 4; k++) {
            const float x = x0 + (k & 1 ? t.w : 0), y = k & 2 ? -t.h * 0.8f : t.h * 0.2f;
            const Vector2 p = {t.at.x + x * std::cos(a) - y * std::sin(a), t.at.y + x * std::sin(a) + y * std::cos(a)};
            lo = Vector2Min(lo, p);
            hi = Vector2Max(hi, p);
        }
        return Rectangle{lo.x, lo.y, hi.x - lo.x, hi.y - lo.y};
    };
    auto crosses = [](std::pair<Vector2, Vector2> p, std::pair<Vector2, Vector2> q) {
        auto side = [](Vector2 a, Vector2 b, Vector2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
        return side(p.first, p.second, q.first) * side(p.first, p.second, q.second) < 0 && side(q.first, q.second, p.first) * side(q.first, q.second, p.second) < 0;
    };
    auto touches = [&](std::pair<Vector2, Vector2> p, Rectangle r) {
        if (CheckCollisionPointRec(p.first, r) || CheckCollisionPointRec(p.second, r)) return true;
        const Vector2 a = {r.x, r.y}, b = {r.x + r.width, r.y}, c = {r.x + r.width, r.y + r.height}, d = {r.x, r.y + r.height};
        return crosses(p, {a, c}) || crosses(p, {b, d});
    };
    auto put = [&](const DimShape& shape) {
        for (const SheetText& t : shape.texts) taken.push_back(grown(textBox(t), 0.8f));
        lines.insert(lines.end(), shape.lines.begin(), shape.lines.end());
    };
    for (int v = 0; v < (int)l.shown.size(); v++) if (l.shown[v]) taken.push_back(grown(l.box[v], 1.5f));
    if (l.shown[Iso] && s.sheet->iso) taken.push_back({l.box[Iso].x + l.box[Iso].width / 2 - 14, l.box[Iso].y + l.box[Iso].height + 2, 28, 5});
    for (Rectangle r : {l.titleBlock, l.parts, s.holeTable.box, s.revTable.box, s.bendTable.box}) if (r.width > 0) taken.push_back(grown(r, 1));
    for (const Balloon& b : s.balloons) {
        taken.push_back(grown({b.centre.x - kBalloonR, b.centre.y - kBalloonR, 2 * kBalloonR, 2 * kBalloonR}, 1));
        lines.push_back({b.centre, b.tip});
    }
    for (const DrawingNote& n : s.sheet->notes) put(noteShape(n, l, kPaper));
    for (const DrawingSymbol& y : s.sheet->symbols) put(symbolShape(y, l, kPaper));
    std::vector<size_t> loose;
    for (size_t i = 0; i < s.dims.size(); i++) {
        const DrawingDim& d = s.dims[i];
        if (!l.has(d.view)) continue;
        if ((int)i < s.autoCount && d.kind == 3 && d.b.y < 0) loose.push_back(i);
        else put(dimShape(d, l, kPaper));
    }
    if (loose.empty()) return;
    // The sheet is drawn many times a second and the answer is the same until something moves
    static std::vector<std::pair<uint64_t, std::vector<Vector2>>> known;
    static std::mutex guard;
    uint64_t key = 1469598103934665603ull;
    auto mix = [&](float v) { key = (key ^ (uint64_t)std::lround(v * 256)) * 1099511628211ull; };
    for (Rectangle t : taken) for (float v : {t.x, t.y, t.width, t.height}) mix(v);
    for (const auto& [a, b] : lines) for (float v : {a.x, a.y, b.x, b.y}) mix(v);
    for (float v : {l.frame.width, l.frame.height, (float)loose.size()}) mix(v);
    for (size_t i : loose) {
        const DrawingDim& d = s.dims[i];
        const Vector2 c = l.toSheet(d.view, d.a);
        for (float v : {(float)d.view, c.x, c.y, d.b.x * l.viewScale(d.view), d.offset, helveticaWidth(dimText(d, l.units), 3.5f), helveticaWidth(d.note, 3)}) mix(v);
        for (const Circle& o : s.model->views[d.view].circles) for (float v : {o.c.x, o.c.y, o.r}) mix(v);
    }
    {
        std::lock_guard<std::mutex> hold(guard);
        for (const auto& [k, places] : known)
            if (k == key && places.size() == loose.size()) {
                for (size_t i = 0; i < loose.size(); i++) { s.dims[loose[i]].offset = places[i].x; s.dims[loose[i]].b.y = places[i].y; }
                return;
            }
    }
    std::vector<Vector2> places;
    for (size_t i : loose) {
        DrawingDim& d = s.dims[i];
        const Vector2 c = l.toSheet(d.view, d.a);
        const Rectangle box = l.box[d.view];
        const float r = d.b.x * l.viewScale(d.view);
        float best = 1e30f;
        DrawingDim pick = d;
        for (int turn = 0; turn < 24; turn++)
            for (float more : {5.0f, 11.0f, 17.0f, 24.0f, 32.0f}) {
                DrawingDim e = d;
                e.offset = std::remainder(d.offset + (turn & 1 ? 1 : -1) * ((turn + 1) / 2) * 15.0f, 360.0f);
                const float a = e.offset * DEG2RAD, level = std::fabs(std::remainder(e.offset, 180.0f));
                if (level < 14 || level > 80) continue;  // along the text, or straight up
                const Vector2 dir = {std::cos(a), std::sin(a)};
                const float tx = dir.x > 0 ? (box.x + box.width - c.x) / dir.x : (box.x - c.x) / dir.x, ty = dir.y > 0 ? (box.y + box.height - c.y) / dir.y : (box.y - c.y) / dir.y;
                const float out = std::max(std::min(tx, ty) - r, 0.0f);
                e.b.y = out + more;
                const DimShape shape = dimShape(e, l, kPaper);
                float cost = out * 0.35f + more * 0.5f + turn * 0.4f;
                for (const SheetText& t : shape.texts) {
                    const Rectangle at = textBox(t);
                    if (at.x < l.frame.x + 1 || at.y < l.frame.y + 1 || at.x + at.width > l.frame.x + l.frame.width - 1 || at.y + at.height > l.frame.y + l.frame.height - 1) cost += 400;
                    for (Rectangle o : taken) if (CheckCollisionRecs(at, o)) cost += 150;
                    for (const auto& q : lines) if (touches(q, grown(at, 0.5f))) cost += 60;
                }
                for (const auto& mine : shape.lines) {
                    for (const auto& q : lines) if (crosses(mine, q)) cost += 25;
                    for (size_t k = 0; k < taken.size(); k++) if (touches(mine, taken[k]) && (k >= l.shown.size() || taken[k].width < 60)) cost += 6;
                }
                for (const Circle& o : s.model->views[d.view].circles)  // through other holes
                    if (!o.hidden && Vector2Distance(o.c, d.a) > 0.05f && segPointDist(l.toSheet(d.view, o.c), shape.lines[0].first, shape.lines[0].second) < o.r * l.viewScale(d.view)) cost += 8;
                if (cost < best) { best = cost; pick = e; }
            }
        d.offset = pick.offset;
        d.b.y = pick.b.y;
        put(dimShape(d, l, kPaper));
        places.push_back({d.offset, d.b.y});
    }
    std::lock_guard<std::mutex> hold(guard);
    if (known.size() > 24) known.erase(known.begin(), known.begin() + 12);
    known.push_back({key, places});
}

static HoleTable makeHoleTable(const DrawingSheet& sheet, const ViewGeom& g, const Units& u, Rectangle fr) {
    HoleTable out;
    out.holes = holeRows(g, sheet.holeNotes, u);
    std::vector<std::vector<std::string>>& cells = out.cells;
    const char* const size = sheet.holeNotes ? "Size" : "\xC3\x98";
    auto what = [&](const HoleRow& h) { return sheet.holeNotes ? h.what : lengthText(h.d, u, false); };
    if (sheet.holeGroup) {
        cells = {{"Hole", "Qty", size}};
        for (HoleRow& h : out.holes) {
            h.tag.erase(h.tag.find_first_of("0123456789"));
            if (cells.size() > 1 && cells.back()[0] == h.tag) cells.back()[1] = std::to_string(std::stoi(cells.back()[1]) + 1);
            else cells.push_back({h.tag, "1", what(h)});
        }
    } else {
        cells = {{"Hole", "X", "Y", size}};
        for (const HoleRow& h : out.holes) cells.push_back({h.tag, lengthText(h.x, u, false), lengthText(h.y, u, false), what(h)});
    }
    out.cols = sheet.holeGroup ? std::vector<float>{16, 12, 18} : std::vector<float>{16, 18, 18, 18};
    for (const auto& row : cells) out.cols.back() = std::clamp(signWidth(row.back(), 3, kPaper) + 3.5f, out.cols.back(), 120.0f);
    Table& t = out.table;
    const float wide = std::accumulate(out.cols.begin(), out.cols.end(), 0.0f);
    t.tall = std::max(1, (int)(fr.height / t.rowH) - 1);
    out.all = cells;
    if (const int most = std::max(1, (int)(fr.width / wide)); (int)cells.size() - 1 > most * t.tall) {  // more holes than the whole sheet has room for: say so
        const int left = (int)cells.size() - most * t.tall;
        cells.resize(most * t.tall);
        std::vector<std::string> last(cells[0].size());
        last[0] = "+ " + std::to_string(left);
        last.back() = "more";
        cells.push_back(last);
    }
    t.rows = (int)cells.size() - 1;
    if (t.rows > t.tall) {  // side by side, about as long as each other
        const int n = t.blocks();
        t.tall = (t.rows + n - 1) / n;
    }
    t.box = {fr.x + sheet.holeMove.x, fr.y + sheet.holeMove.y, wide * t.blocks(), (std::min(t.rows, t.tall) + 1) * t.rowH};
    return out;
}

static const float kBendCol[4] = {14, 16, 18, 18};

std::vector<std::vector<std::string>> bendCells(const DrawingSheet& sheet, const std::vector<ViewGeom>& g) {
    if (sheet.bendView < 0 || sheet.bendView >= (int)g.size() || g[sheet.bendView].bends.empty()) return {};
    const Units u{sheet.units, sheet.decimals};
    std::vector<std::vector<std::string>> cells = {{"Bend", "Way", "Angle", "Radius"}};
    int n = 0;
    for (const BendMark& b : g[sheet.bendView].bends)
        cells.push_back({std::to_string(++n), b.down ? "Down" : "Up", fmtMm(b.angle) + "\xC2\xB0", lengthText(b.radius, u, false)});
    return cells;
}

static Table makeBendTable(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, Rectangle fr) {
    Table t;
    t.rows = std::max(0, (int)bendCells(sheet, g).size() - 1);
    if (!t.rows) return t;
    t.tall = std::max(1, (int)(fr.height / t.rowH) - 1);
    const float wide = std::accumulate(kBendCol, kBendCol + 4, 0.0f);
    t.box = {fr.x + sheet.bendMove.x, fr.y + sheet.bendMove.y, wide * t.blocks(), (std::min(t.rows, t.tall) + 1) * t.rowH};
    return t;
}

Scene makeScene(const Document& doc, const DrawingSheet& sheet, int index, const Model& m, const std::string& title) {
    Scene s;
    s.sheet = &sheet;
    s.model = &m;
    s.title = title;
    s.items = partItems(doc, m.bodies);
    s.l = layoutSheet(sheet, m.views, (int)s.items.size());
    if (sheet.autoDims && m.views.size() >= FirstExtra) s.dims = autoDimensions(sheet, m.views, &s.l);
    s.autoCount = (int)s.dims.size();
    s.dims.insert(s.dims.end(), sheet.dims.begin(), sheet.dims.end());
    s.balloons = placeBalloons(sheet, s.l, m.views, s.items);
    s.sheetNo = index + 1;
    s.sheetCount = doc.sheetCount();
    for (const BodyShape& b : m.bodies) s.colours[b.body] = doc.bodyColor(b.body);
    for (size_t i = 0; i < s.dims.size(); i++) {
        DrawingDim& d = s.dims[i];
        const bool note = d.hole < 0 ? (int)i < s.autoCount && sheet.holeNotes : d.hole == 1;
        if (!note || (d.kind != 3 && d.kind != 8) || d.view < 0 || d.view >= (int)m.views.size() || !describeHole(d, m.views[d.view], s.l.units) || (int)i < s.autoCount) continue;
        if (d.prefix.empty())
            if (const int n = sameHoles(m.views[d.view], boreOf(d, m.views[d.view])); n > 1) d.prefix = std::to_string(n) + kTimes + " ";
        if (d.kind == 8) continue;
        // placed by hand: the automatic one about the same holes is not needed any more
        for (int k = s.autoCount - 1; k >= 0; k--) {
            const DrawingDim& a = s.dims[k];
            if (a.kind != 3 || a.view != d.view || a.holeDia <= 0 || std::fabs(a.holeDia - d.holeDia) > 0.01f || a.holeSize != d.holeSize || a.holeMore != d.holeMore) continue;
            s.dims.erase(s.dims.begin() + k);
            s.autoCount--;
            i--;
            break;
        }
    }
    // Dimensions placed by hand that have nothing to measure any more
    s.loose.assign(s.dims.size(), 0);
    for (size_t i = s.autoCount; i < s.dims.size(); i++) {
        const DrawingDim& d = s.dims[i];
        if (d.view < 0 || d.view >= (int)m.views.size() || m.views[d.view].empty || d.kind == 5) continue;
        const ViewGeom& g = m.views[d.view];
        const float tol = std::max(Vector2Distance(g.lo, g.hi) * 1e-3f, 5e-3f);
        if (d.kind == 8) { s.loose[i] = boreOf(d, g) < 0; continue; }
        if (d.kind == 3 || d.kind == 4) {
            bool there = false;
            for (const Circle& c : shapeCircles(sheet, d.view)) there |= Vector2Distance(c.c, d.a) < tol && std::fabs(c.r - d.b.x) < tol;
            for (const Circle& c : g.circles) there |= Vector2Distance(c.c, d.a) < tol && std::fabs(c.r - d.b.x) < tol;
            for (const Arc& a : g.arcs) there |= Vector2Distance(a.c, d.a) < tol && std::fabs(a.r - d.b.x) < tol;
            s.loose[i] = !there;
            continue;
        }
        bool a = false, b = false;
        for (Vector2 p : snapPoints(sheet, g, d.view)) { a |= Vector2Distance(p, d.a) < tol; b |= Vector2Distance(p, d.b) < tol; }
        s.loose[i] = !(a && b);
    }
    const Rectangle fr = s.l.frame;
    if (s.l.has(sheet.holeView)) {
        const Units& u = s.l.units;
        HoleTable t = makeHoleTable(sheet, m.views[sheet.holeView], u, fr);
        s.holes = std::move(t.holes);
        s.holeCells = std::move(t.cells);
        s.allHoles = std::move(t.all);
        s.holeCols = std::move(t.cols);
        s.holeTable = t.table;
    }
    s.bendCells = dwg::bendCells(sheet, m.views);
    s.bendTable = makeBendTable(sheet, m.views, fr);
    if (!sheet.revisions.empty()) {
        Table& t = s.revTable;
        t.rows = std::min((int)sheet.revisions.size(), (int)(fr.height / t.rowH) - 1);
        t.box = {fr.x + fr.width - kRevW, fr.y, kRevW, (t.rows + 1) * t.rowH};
    }
    if (sheet.holeNotes && m.views.size() >= FirstExtra) placeNotes(s);
    return s;
}

Scene makeScene(const Document& doc, const Model& m, const std::string& title) { return makeScene(doc, doc.drawing, doc.sheetAt, m, title); }

std::unique_ptr<SheetWork> workOut(const Document& doc, int index, const BuildResult& b, const std::set<int>& hidden, const std::string& title, const Model* like) {
    auto w = std::make_unique<SheetWork>();
    w->sheet = doc.sheet(index);
    if (like) {
        w->model.bodies = like->bodies;
        w->model.views.assign(like->views.begin(), like->views.begin() + std::min<size_t>(FirstExtra, like->views.size()));
    }
    readFlats(w->model, doc, b, w->sheet);
    refresh(w->model, b, hidden, w->sheet, !like);
    w->scene = makeScene(doc, w->sheet, index, w->model, title);
    return w;
}

std::string weightText(const DrawingSheet& sheet, const std::vector<PartItem>& items, const std::vector<BodyShape>& bodies) {
    static const std::pair<const char*, float> known[] = {  // g/cm3; the first word that is found counts
        {"nylon-cf", 1.06f}, {"pla-cf", 1.22f}, {"petg", 1.27f}, {"pla", 1.24f}, {"abs", 1.04f}, {"asa", 1.07f}, {"nylon", 1.12f}, {"pa6", 1.14f}, {"pa12", 1.01f},
        {"pom", 1.41f}, {"delrin", 1.41f}, {"polycarb", 1.2f}, {"acryl", 1.18f}, {"pmma", 1.18f}, {"hdpe", 0.95f}, {"ptfe", 2.2f}, {"resin", 1.18f},
        {"alumin", 2.7f}, {"6061", 2.7f}, {"6082", 2.7f}, {"7075", 2.81f}, {"stainless", 7.9f}, {"304", 7.9f}, {"316", 7.98f}, {"steel", 7.85f}, {"s235", 7.85f}, {"s355", 7.85f},
        {"cast iron", 7.2f}, {"brass", 8.5f}, {"bronze", 8.8f}, {"copper", 8.96f}, {"titan", 4.43f}, {"gold", 19.3f}, {"oak", 0.7f}, {"pine", 0.5f}, {"plywood", 0.65f}, {"mdf", 0.75f}, {"glass", 2.5f}};
    double grams = 0;
    for (const PartItem& it : items) {
        std::string m = it.material.empty() || !sheet.partMaterials.count(it.bodies[0]) ? (sheet.material.empty() ? it.material : sheet.material) : it.material;
        for (char& c : m) c = (char)std::tolower((unsigned char)c);
        float density = 0;
        for (const auto& [word, d] : known) if (density <= 0 && m.find(word) != std::string::npos) density = d;
        if (density <= 0) return "";
        for (const BodyShape& b : bodies) if (std::find(it.bodies.begin(), it.bodies.end(), b.body) != it.bodies.end()) grams += b.volume / 1000 * density;
    }
    if (grams <= 0) return "";
    char buf[32];
    if (grams < 1000) std::snprintf(buf, sizeof buf, grams < 10 ? "%.1f g" : "%.0f g", grams);
    else std::snprintf(buf, sizeof buf, grams < 100000 ? "%.2f kg" : "%.0f kg", grams / 1000);
    return buf;
}

std::vector<HoleRow> holeRows(const ViewGeom& g, bool what, const Units& u) {
    std::vector<Circle> holes;
    for (const Circle& c : g.circles) {
        if (!c.hole) continue;
        bool inside = false;  // a countersink or counterbore: the hole in the middle counts
        for (Circle& o : holes)
            if (Vector2Distance(o.c, c.c) < 0.02f) { inside = true; if (c.r < o.r) o = c; }
        if (!inside) holes.push_back(c);
    }
    // by size, then from left to right and upwards
    struct Item { Circle c; std::string what; };
    std::vector<Item> list;
    for (const Circle& c : holes) {
        DrawingDim d;
        d.kind = 3;
        d.a = c.c;
        d.b = {c.r, 0};
        std::string text = "\xC3\x98" + lengthText(c.r * 2, u, false);
        if (what && describeHole(d, g, u)) {
            text = d.holeSize.empty() ? "\xC3\x98" + lengthText(d.holeDia, u, false) + d.holeMore : d.holeSize + d.holeMore;
            for (size_t k; (k = text.find('\n')) != std::string::npos;) text.replace(k, 1, "  ");
        }
        list.push_back({c, text});
    }
    std::sort(list.begin(), list.end(), [&](const Item& p, const Item& q) {
        const Circle &a = p.c, &b = q.c;
        if (std::fabs(a.r - b.r) > 5e-3f) return a.r < b.r;
        if (what && p.what != q.what) return p.what < q.what;
        if (std::fabs(a.c.x - b.c.x) > 5e-3f) return a.c.x < b.c.x;
        return a.c.y < b.c.y;
    });
    std::vector<HoleRow> out;
    int size = -1, n = 0;
    for (size_t i = 0; i < list.size(); i++) {
        const Circle& c = list[i].c;
        if (!i || std::fabs(c.r - list[i - 1].c.r) > 5e-3f || (what && list[i].what != list[i - 1].what)) { size++; n = 0; }
        std::string letter(1, (char)('A' + size % 26));
        if (size >= 26) letter = std::string(1, (char)('A' + size / 26 - 1)) + letter;
        out.push_back({letter + std::to_string(++n), c.c, c.c.x - g.lo.x, c.c.y - g.lo.y, c.r * 2, list[i].what});
    }
    return out;
}

void arrangeDims(DrawingSheet& sheet, const Scene& s, int slot) {
    struct Item { int at; float from, to; };
    for (int view = 0; view < (int)s.model->views.size(); view++) {
        if ((slot >= 0 && view != slot) || !s.l.has(view)) continue;
        const Rectangle b = s.l.box[view];
        for (int kind = 0; kind < 2; kind++)
            for (int far = 0; far < 2; far++) {  // above / left of the view, then below / right
                std::vector<Item> items;
                for (int i = 0; i < (int)s.dims.size(); i++) {
                    const DrawingDim& d = s.dims[i];
                    if (d.view != view || d.kind != kind) continue;
                    Vector2 p = s.l.toSheet(view, d.a), q = s.l.toSheet(view, d.b);
                    float line = kind == 0 ? p.y + d.offset : p.x - d.offset;
                    if ((line > (kind == 0 ? b.y + b.height / 2 : b.x + b.width / 2)) != (far == 1)) continue;
                    float f = kind == 0 ? p.x : p.y, t = kind == 0 ? q.x : q.y;
                    items.push_back({i, std::min(f, t), std::max(f, t)});
                }
                std::stable_sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.to - x.from < y.to - y.from; });
                std::vector<std::vector<Item>> rows;
                size_t lowest = 0;
                for (const Item& it : items) {
                    size_t row = lowest;
                    for (size_t k = 0; k < rows.size(); k++)
                        for (const Item& o : rows[k])
                            if (it.from < o.to - 0.05f && it.to > o.from + 0.05f) row = std::max(row, k + 1);
                    if (rows.size() <= row) rows.resize(row + 1);
                    rows[row].push_back(it);
                }
                for (size_t k = 0; k < rows.size(); k++)
                    for (const Item& it : rows[k]) {
                        const DrawingDim& d = s.dims[it.at];
                        Vector2 p = s.l.toSheet(view, d.a);
                        float out = 10 + 8.0f * k;
                        float offset = kind == 0 ? (far ? b.y + b.height + out : b.y - out) - p.y : p.x - (far ? b.x + b.width + out : b.x - out);
                        if (it.at >= s.autoCount) { sheet.dims[it.at - s.autoCount].offset = offset; continue; }
                        DrawingDim* e = nullptr;
                        for (DrawingDim& x : sheet.autoEdits) if (x.key == d.key) e = &x;
                        if (!e) { DrawingDim n; n.key = d.key; sheet.autoEdits.push_back(n); e = &sheet.autoEdits.back(); }
                        e->offset = offset;
                        e->moved = true;
                    }
            }
    }
}
// ---------------------------------------------------------------------------
// Dimensions
// ---------------------------------------------------------------------------
std::string fmtMm(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

// American drawings write inches without a zero in front, and with the zeros at the end.
static std::string inches(float mm, int least, int most, bool sign = false) {
    char buf[32];
    std::snprintf(buf, sizeof buf, sign ? "%+.*f" : "%.*f", most, mm / 25.4f);
    std::string s = buf;
    size_t dot = s.find('.');
    while (dot != std::string::npos && (int)(s.size() - dot) - 1 > least && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s.find_first_of("123456789") == std::string::npos) return "0";
    size_t digit = s[0] == '-' || s[0] == '+' ? 1 : 0;
    if (s.size() > digit + 1 && s[digit] == '0' && s[digit + 1] == '.') s.erase(digit, 1);
    return s;
}

std::string lengthText(float mm, const Units& u, bool both) {
    auto metric = [&](int decimals) {
        if (decimals < 0) return fmtMm(mm);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.*f", decimals, mm);
        std::string s = buf;
        if (decimals) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
        return s == "-0" ? std::string("0") : s;
    };
    const int in = u.inch() && u.decimals >= 0 ? u.decimals : 3;
    std::string s = u.inch() ? inches(mm, in, in) : metric(u.decimals);
    if (both && u.unit == 2) s += " [" + inches(mm, in, in) + "]";
    if (both && u.unit == 3) s += " [" + metric(-1) + "]";
    return s;
}

// Up to three decimals (inches four): tolerances are often finer than the sizes.
static std::string fmtTol(float v, bool sign, const Units& u) {
    if (u.inch()) { const int least = u.decimals >= 0 ? u.decimals : 3; return inches(v, least, std::max(least, 4), sign); }
    char buf[32];
    std::snprintf(buf, sizeof buf, sign ? "%+.3f" : "%.3f", v);
    std::string s = buf;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s == "-0" || s == "+0" ? "0" : s;
}

int boreAt(const ViewGeom& g, Vector2 c, float r) {
    if (!g.mesh) return -1;
    int best = -1;
    float nearest = 1e30f;
    for (int i = 0; i < (int)g.mesh->bores.size(); i++) {
        const Bore& b = g.mesh->bores[i];
        const float tilt = Vector3DotProduct(b.dir, g.axes.dir);
        if ((!b.inside && !b.threaded() && b.thread.knurl <= 0) || !b.whole || std::fabs(tilt) < 0.99999f) continue;
        const Vector2 at = {Vector3DotProduct(b.at, g.axes.u), Vector3DotProduct(b.at, g.axes.v)};
        if (Vector2Distance(at, c) > std::max(b.r * 0.01f, 0.01f)) continue;
        auto same = [&](float q) { return q > 0 && std::fabs(q - r) < q * 0.004f + 5e-3f; };
        bool on = same(b.r) || same(b.thread.d / 2);
        for (const Bore::Step& s : b.steps) on |= same(s.r);
        if (!on || (b.inside && !b.through && tilt < 0)) continue;  // (you can't look into it from behind)
        const float deep = std::min(Vector3DotProduct(b.at, g.axes.dir), Vector3DotProduct(Vector3Add(b.at, Vector3Scale(b.dir, b.depth)), g.axes.dir));
        if (deep < nearest) { nearest = deep; best = i; }
    }
    return best;
}


// "M8", "M8x1" when it isn't the usual pitch
static std::string threadName(const ThreadInfo& t) {
    static const float usual[][2] = {{1, 0.25f}, {1.2f, 0.25f}, {1.6f, 0.35f}, {2, 0.4f}, {2.5f, 0.45f}, {3, 0.5f}, {4, 0.7f}, {5, 0.8f}, {6, 1}, {8, 1.25f}, {10, 1.5f}, {12, 1.75f},
                                     {14, 2}, {16, 2}, {18, 2.5f}, {20, 2.5f}, {22, 2.5f}, {24, 3}, {27, 3}, {30, 3.5f}, {33, 3.5f}, {36, 4}, {39, 4}, {42, 4.5f}, {48, 5}};
    std::string s = "M" + fmtMm(t.d);
    for (const auto& u : usual) if (std::fabs(u[0] - t.d) < 1e-3f && std::fabs(u[1] - t.pitch) < 1e-3f) return s;
    return s + kTimes + fmtMm(t.pitch);
}

static void boreText(const Bore& b, const Vector3 look, const Units& u, std::string& size, std::string& more) {
    size = b.threaded() ? threadName(b.thread) : "";
    more.clear();
    if (!b.inside) { if (!b.thread.note.empty()) more = " " + b.thread.note; return; }
    more = b.through ? " THRU" : " " SIGN_DEPTH + lengthText(b.depth, u, false);
    const bool turned = Vector3DotProduct(b.dir, look) < 0;  // we look at the other end of it
    for (const Bore::Step& s : b.steps) {
        more += std::string("\n") + (s.cone ? SIGN_SINK : SIGN_BORE) + "\xC3\x98" + lengthText(s.r * 2, u, false);
        more += s.cone ? std::string(" ") + kTimes + " " + fmtMm(s.angle) + "\xC2\xB0" : " " SIGN_DEPTH + lengthText(s.depth, u, false);
        if (s.far != turned) more += " FAR SIDE";
    }
    if (!b.thread.note.empty()) more += "\n" + b.thread.note;
}

int boreBeside(const ViewGeom& g, Vector2 p, float near, Vector2& mouth) {
    if (!g.mesh) return -1;
    const bool section = !g.cut.empty();
    int best = -1;
    float cost = 1e30f;
    for (int i = 0; i < (int)g.mesh->bores.size(); i++) {
        const Bore& b = g.mesh->bores[i];
        if (!b.inside || std::fabs(Vector3DotProduct(b.dir, g.axes.dir)) > 1e-3f) continue;
        const Vector3 end = Vector3Add(b.at, Vector3Scale(b.dir, b.depth));
        const Vector2 from = {Vector3DotProduct(b.at, g.axes.u), Vector3DotProduct(b.at, g.axes.v)}, to = {Vector3DotProduct(end, g.axes.u), Vector3DotProduct(end, g.axes.v)};
        const float away = segPointDist(p, from, to);
        if (away > near) continue;
        // Of two behind each other the one you look at first. In a section only what the cut goes through or lies behind it.
        const float deep = Vector3DotProduct(b.at, g.axes.dir);
        if (section && std::none_of(g.axisLines.begin(), g.axisLines.end(), [&](const ViewGeom::Axis& x) { return Vector2Distance(x.a, from) < 1e-2f && Vector2Distance(x.b, to) < 1e-2f; })) continue;
        const float now = away + deep * 1e-4f;
        if (now >= cost) continue;
        cost = now;
        best = i;
        mouth = from;
    }
    return best;
}

bool acrossRound(const ViewGeom& g, Vector2 a, Vector2 b) {
    if (!g.mesh) return false;
    const float size = Vector2Distance(a, b);
    if (size < 1e-3f) return false;
    const Vector2 mid = Vector2Scale(Vector2Add(a, b), 0.5f), way = Vector2Scale(Vector2Subtract(b, a), 1 / size);
    for (const Bore& o : g.mesh->bores) {
        if (std::fabs(Vector3DotProduct(o.dir, g.axes.dir)) > 1e-3f) continue;
        const Vector2 at = {Vector3DotProduct(o.at, g.axes.u), Vector3DotProduct(o.at, g.axes.v)}, along = {Vector3DotProduct(o.dir, g.axes.u), Vector3DotProduct(o.dir, g.axes.v)};
        const Vector2 rel = Vector2Subtract(mid, at);
        const float t = Vector2DotProduct(rel, along);
        if (std::fabs(Vector2DotProduct(way, along)) > 1e-3f || std::fabs(rel.x * along.y - rel.y * along.x) > 0.01f + size * 1e-3f || t < -size * 0.05f || t > o.depth + size * 0.05f) continue;
        auto same = [&](float r) { return std::fabs(2 * r - size) < 0.01f + size * 2e-3f; };
        if (same(o.r) || std::any_of(o.steps.begin(), o.steps.end(), [&](const Bore::Step& s) { return same(s.r); })) return true;
    }
    return false;
}

// The hole a note is about
int boreOf(const DrawingDim& d, const ViewGeom& g) {
    if (d.kind == 3) return boreAt(g, d.a, d.b.x);
    Vector2 mouth{};
    const int i = d.kind == 8 ? boreBeside(g, d.a, std::max(Vector2Distance(g.lo, g.hi) * 1e-3f, 0.02f), mouth) : -1;
    return i >= 0 && Vector2Distance(mouth, d.a) < std::max(Vector2Distance(g.lo, g.hi) * 2e-3f, 0.02f) ? i : -1;
}

bool describeHole(DrawingDim& d, const ViewGeom& g, const Units& u) {
    d.holeSize.clear();
    d.holeMore.clear();
    d.holeDia = 0;
    const int i = boreOf(d, g);
    if (i < 0) return false;
    const Bore& b = g.mesh->bores[i];
    boreText(b, d.kind == 8 ? b.dir : g.axes.dir, u, d.holeSize, d.holeMore);  // (from the side: said as if you look into it)
    d.holeDia = b.r * 2;
    return true;
}

int sameHoles(const ViewGeom& g, int bore) {
    if (!g.mesh || bore < 0 || bore >= (int)g.mesh->bores.size()) return 0;
    std::string size, more;
    const Bore& it = g.mesh->bores[bore];
    const bool beside = std::fabs(Vector3DotProduct(it.dir, g.axes.dir)) < 0.5f;
    boreText(it, beside ? it.dir : g.axes.dir, {}, size, more);
    int n = 0;
    if (beside) {  // seen from the side: all that go the same way
        for (const Bore& b : g.mesh->bores) {
            if (!b.inside || b.body != it.body || std::fabs(Vector3DotProduct(b.dir, it.dir)) < 0.99999f || std::fabs(b.r - it.r) > 5e-3f) continue;
            std::string s, m;
            boreText(b, b.dir, {}, s, m);
            n += s == size && m == more;
        }
        return n;
    }
    std::vector<int> seen;
    for (const Circle& c : g.circles) {
        const int i = c.hidden ? -1 : boreAt(g, c.c, c.r);
        if (i < 0 || std::find(seen.begin(), seen.end(), i) != seen.end()) continue;
        seen.push_back(i);
        std::string s, m;
        boreText(g.mesh->bores[i], g.axes.dir, {}, s, m);
        n += s == size && m == more && std::fabs(g.mesh->bores[i].r - it.r) < 5e-3f;
    }
    return n;
}

static const char* const kSigns[3] = {SIGN_DEPTH, SIGN_BORE, SIGN_SINK};

std::string plainSigns(const std::string& s) {
    static const char* const words[3] = {"depth ", "counterbore ", "countersink "};
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        int sign = -1;
        for (int k = 0; k < 3; k++) if (s.compare(i, 3, kSigns[k]) == 0) sign = k;
        if (sign >= 0) { out += words[sign]; i += 2; }
        else if (s[i] == '\n') out += ", ";
        else out += s[i];
    }
    return out;
}

// A text in pieces: letters, and the signs that are drawn. fn(piece, sign, x, width); returns how wide it all is.
static float eachPiece(const std::string& s, float h, const Measure& width, const std::function<void(const std::string&, int, float)>& fn) {
    float x = 0;
    std::string run;
    auto flush = [&] { if (run.empty()) return; if (fn) fn(run, -1, x); x += width(run, h); run.clear(); };
    for (size_t i = 0; i < s.size(); i++) {
        int sign = -1;
        for (int k = 0; k < 3; k++) if (s.compare(i, 3, kSigns[k]) == 0) sign = k;
        if (sign < 0) { run += s[i]; continue; }
        flush();
        if (fn) fn("", sign, x);
        x += h * 1.12f;
        i += 2;
    }
    flush();
    return x;
}

static float signWidth(const std::string& s, float h, const Measure& width) {
    return s.find("\xE2") == std::string::npos ? width(s, h) : eachPiece(s, h, width, nullptr);
}

// The pieces of a dimension's text: the number, two small ones over each other, what comes after, and the lines under it.
struct DimParts { std::string main, upper, lower, tail; std::vector<std::string> below; };
static DimParts dimParts(const DrawingDim& d, Units u) {
    float value = 0;
    switch (d.kind) {
    case 0: case 6: value = std::fabs(d.b.x - d.a.x); break;
    case 1: case 7: value = std::fabs(d.b.y - d.a.y); break;
    case 3: case 8: value = d.b.x * 2; break;
    case 4: value = d.b.x; break;
    case 5: value = Vector2Angle(Vector2Subtract(d.b, d.a), Vector2Subtract(d.c, d.a)) * RAD2DEG; value = std::fabs(value); break;
    default: value = Vector2Distance(d.a, d.b);
    }
    const bool note = (d.kind == 3 || d.kind == 8) && d.holeDia > 0;
    if (note) value = d.holeDia;
    std::string before = d.prefix + (d.kind == 3 || d.kind == 8 ? "\xC3\x98" : d.kind == 4 ? "R" : "");  // Ø
    std::string unit = d.kind == 5 ? "\xC2\xB0" : "";                                      // °
    if (d.kind == 5) u = {};
    std::string size = lengthText(value, u, false) + unit;
    std::string other;  // the same in the other unit, in brackets
    if (u.unit >= 2) { Units o; o.unit = u.unit == 2 ? 1 : 0; other = " [" + lengthText(value, o, false) + "]"; }
    DimParts p;
    if (d.kind < 2 && !d.holeSize.empty()) { before = d.prefix; size = d.holeSize; other.clear(); }  // a thread on a shaft, from the side
    std::string more;  // of a hole: how deep, on the first line
    if (note) {
        if (!d.holeSize.empty()) { before = d.prefix; size = d.holeSize; other.clear(); }
        std::istringstream in(d.holeMore);
        std::getline(in, more);
        for (std::string line; std::getline(in, line);) p.below.push_back(line);
    }
    int tol = d.tol;
    float up = std::max(d.tolUp, d.tolLo), lo = std::min(d.tolUp, d.tolLo);
    if (!d.holeSize.empty() && (note || d.kind < 2) && tol != 4) tol = tol > 4 ? 4 : 0;  // a thread has its own classes: 6H
    if (tol >= 4) {
        if (d.fit.empty()) tol = 0;
        else size += (!d.holeSize.empty() && (note || d.kind < 2) ? "-" : " ") + d.fit;
        if (tol > 4 && !fits::limits(d.fit, value, lo, up)) tol = 4;
    }
    if (tol == 1) p.main = before + size + d.suffix + " \xC2\xB1" + fmtTol(std::fabs(d.tolUp), false, u) + unit + other + more;
    else if (tol == 2 || tol == 5) { p.main = before + size + d.suffix; p.upper = fmtTol(up, true, u); p.lower = fmtTol(lo, true, u); p.tail = other + more; }
    else if (tol == 3) { p.main = before; p.upper = fmtTol(value + up, false, u); p.lower = fmtTol(value + lo, false, u); p.tail = unit + d.suffix + other + more; }
    else if (tol == 6) { p.main = before + size + d.suffix; p.upper = fmtTol(value + up, false, u); p.lower = fmtTol(value + lo, false, u); p.tail = other + more; }
    else p.main = before + size + d.suffix + other + more;
    return p;
}

std::string dimText(const DrawingDim& d, const Units& u) {
    DimParts p = dimParts(d, u);
    std::string s = p.upper.empty() ? p.main : p.main + (d.tol == 3 ? "" : " ") + p.upper + " / " + p.lower + p.tail;
    for (const std::string& line : p.below) s += "\n" + line;
    return plainSigns(s);
}

// The sizes of a turned part on the view from the side: every diameter once, a chain of lengths, and the overall sizes outermost
static void turnedDimensions(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, const Turned& t, const Layout* l, const Units& units, std::vector<DrawingDim>& out) {
    const ViewGeom& v = g[t.view];
    const bool first = sheet.projection == 0;
    const float k = l && l->has(t.view) ? l->viewScale(t.view) : 1;
    const std::string name = viewName(t.view);
    bool cutLevel = false, cutUp = false;
    cutSides(sheet, t.view, cutLevel, cutUp);
    const float under = 10 + (cutUp ? 9.0f : 0.0f), beside = 10 + (cutLevel ? 9.0f : 0.0f);  // first row below, first row at the sides
    // How far apart two places are on the sheet (a broken view leaves some out)
    auto far = [&](bool level, float from, float to) { return l && l->broken(t.view) ? l->run(t.view, !level, to) - l->run(t.view, !level, from) : (to - from) * k; };
    auto point = [&](float along, float across) { return t.level ? Vector2{along, across} : Vector2{across, along}; };
    // A size across the part, outside the end `side`, at place `at` along it
    auto across = [&](float at, float r, int side, int row, const ThreadInfo& thread, const std::string& key) {
        DrawingDim d;
        d.view = t.view;
        d.kind = t.level ? 1 : 0;
        d.a = point(at, t.mid - r);
        d.b = point(at, t.mid + r);
        const float out1 = (side ? far(t.level, at, t.hi) : far(t.level, t.lo, at)) + (t.level ? beside : under) + 8.0f * row;
        d.offset = t.level ? (side ? -out1 : out1) : (side ? -out1 : out1);
        if (thread.d > 0) d.holeSize = threadName(thread);
        else d.prefix = "\xC3\x98";
        if (thread.knurl > 0) d.suffix = " KNURLED";
        d.key = key;
        out.push_back(d);
    };
    int n = 0;
    for (const TurnedStep& s : t.steps) {
        n++;
        if (s.size) across(s.side ? s.t1 : s.t0, s.r, s.side, s.row, s.thread, name + " step " + std::to_string(n) + " dia");
    }
    ThreadInfo whole = t.whole;
    for (const TurnedStep& s : t.steps) if (std::fabs(s.r - t.r) < 0.01f && s.thread.knurl > 0) whole.knurl = s.thread.knurl;
    const int end = t.level ? (first ? 1 : 0) : 0;
    // The overall diameter starts at the widest step nearest to its end
    float at = end ? t.hi : t.lo;
    if (const auto big = [&] { const TurnedStep* b = nullptr; for (const TurnedStep& s : t.steps) if (std::fabs(s.r - t.r) < 0.01f && (!b || end)) b = &s; return b; }()) at = end ? big->t1 : big->t0;
    across(at, t.r, end, t.rows[end], whole, name + (t.level ? " height" : " width"));
    // Lengths: under the view, or beside it on the outer side
    auto along = [&](float from, float to, int row, const std::string& key) {
        auto rim = [&](float c) {
            float r = 0;
            for (const TurnedStep& s : t.steps) if (c > s.t0 - 0.35f * s.r && c < s.t1 + 0.35f * s.r) r = std::max(r, s.r);
            return r > 0 ? r : t.r;
        };
        DrawingDim d;
        d.view = t.view;
        d.kind = t.level ? 0 : 1;
        const float side = t.level || !first ? -1.0f : 1.0f;
        const float ra = rim(from), rb = rim(to);
        d.a = point(from, t.mid + side * ra);
        d.b = point(to, t.mid + side * rb);
        const float out1 = far(!t.level, t.mid - t.r, t.mid - ra) + (t.level ? under : beside) + 8.0f * row;
        d.offset = side < 0 ? out1 : -out1;
        d.key = key;
        out.push_back(d);
    };
    int rows = 0;
    const std::vector<int> row = lengthRows(t, k, units, rows);
    if (rows) for (int i = 0; i + 1 < (int)t.cuts.size(); i++) {
        along(t.cuts[i], t.cuts[i + 1], row[i], name + " step " + std::to_string(i + 1) + " length");
        if (i == longestPiece(t)) { out.back().prefix = "("; out.back().suffix = ")"; }
    }
    along(t.lo, t.hi, rows, name + (t.level ? " width" : " height"));
    (void)v;
}

std::vector<DrawingDim> autoDimensions(const DrawingSheet& sheet, const std::vector<ViewGeom>& g, const Layout* l) {
    std::vector<DrawingDim> out;
    bool first = sheet.projection == 0;
    auto linear = [&](int view, int kind, Vector2 a, Vector2 b, float offset) {
        DrawingDim d;
        d.view = view;
        d.kind = kind;
        d.a = a;
        d.b = b;
        d.offset = offset;
        d.key = std::string(viewName(view)) + (kind == 0 ? " width" : " height");
        if (std::fabs(kind == 0 ? b.x - a.x : b.y - a.y) > 1e-3f) out.push_back(d);
    };
    // Vertical sizes go on the outside: right in first angle (the side view is on the left), left in third angle.
    auto vertical = [&](int view) {
        const ViewGeom& v = g[view];
        bool level = false, upright = false;
        cutSides(sheet, view, level, upright);
        const float out1 = level ? 19 : 10;
        if (first) linear(view, 1, {v.hi.x, v.lo.y}, {v.hi.x, v.hi.y}, -out1);
        else linear(view, 1, {v.lo.x, v.lo.y}, {v.lo.x, v.hi.y}, out1);
    };
    const Units units{sheet.units, sheet.decimals};
    std::vector<int> round = {Front, Top, Side};  // the views where holes and rounds get their size
    const Turned turned = findTurned(sheet, g);
    if (turned.ok()) turnedDimensions(sheet, g, turned, l, units, out);
    // (a turned part has said its width, height and depth already: two of them are the same diameter)
    if (!g[Front].empty && !turned.ok()) {
        const ViewGeom& v = g[Front];
        bool level = false, upright = false;
        cutSides(sheet, Front, level, upright);
        linear(Front, 0, {v.lo.x, v.lo.y}, {v.hi.x, v.lo.y}, upright ? 19 : 10);  // width, under the front view
        vertical(Front);                                                            // height
    }
    if (!g[Top].empty && !turned.ok()) vertical(Top);  // depth
    for (int i = FirstExtra; i < (int)g.size(); i++) {  // a flat pattern: how big a piece to cut
        if (g[i].empty || i - FirstExtra >= (int)sheet.views.size() || sheet.views[i - FirstExtra].sheet <= 0 || !sheet.fill) continue;
        linear(i, 0, {g[i].lo.x, g[i].lo.y}, {g[i].hi.x, g[i].lo.y}, 10);
        linear(i, 1, {g[i].hi.x, g[i].lo.y}, {g[i].hi.x, g[i].hi.y}, -10);
        for (size_t k = out.size() >= 2 ? out.size() - 2 : 0; k < out.size(); k++) if (out[k].view == i) out[k].key += " " + std::to_string(i);
        round.push_back(i);
    }
    // Hole and boss diameters: one per size and view, "3x" when there are more of the same
    for (const int view : round) {
        struct Size { Circle c; int n = 1; float dia = 0; std::string text, kind; };
        std::vector<Size> sizes;
        std::vector<int> done;  // holes that have their note
        for (const Circle& c : g[view].circles) {
            if (c.hidden) continue;
            const Vector2 middle = {Vector3DotProduct(turned.at, g[view].axes.u), Vector3DotProduct(turned.at, g[view].axes.v)};  // of a turned part
            const int at = boreAt(g[view], c.c, c.r);
            const bool hole = at >= 0 && g[view].mesh->bores[at].inside;
            if (!hole && turned.ok() && view != turned.view && Vector2Distance(c.c, middle) < 0.02f && turned.says(c.r)) continue;
            if (hole && sheet.fill && sheet.holeView == view) continue;  // it is in the hole table
            if (at < 0 && sheet.holeNotes && g[view].mesh) {  // the far end of a hole, a hair beside its mouth: said already
                const Axes& x = g[view].axes;
                if (std::any_of(g[view].mesh->bores.begin(), g[view].mesh->bores.end(), [&](const Bore& b) {
                        const float near = 0.05f + b.r * 0.02f;
                        return b.inside && std::fabs(Vector3DotProduct(b.dir, x.dir)) > 0.9999f && std::fabs(b.r - c.r) < near && Vector2Distance(c.c, {Vector3DotProduct(b.at, x.u), Vector3DotProduct(b.at, x.v)}) < near; })) continue;
            }
            Size s{c, 1, c.r * 2, "", ""};
            if (sheet.holeNotes)
                if (const int bore = boreAt(g[view], c.c, c.r); bore >= 0) {
                    const Bore& b = g[view].mesh->bores[bore];
                    for (const Circle& o : g[view].circles)  // the arrow goes to the widest ring of it that you see
                        if (!o.hidden && o.r > s.c.r && Vector2Distance(o.c, c.c) < 0.01f && boreAt(g[view], o.c, o.r) == bore) s.c = o;
                    if (std::find(done.begin(), done.end(), bore) != done.end()) continue;
                    done.push_back(bore);
                    std::string more;
                    boreText(b, g[view].axes.dir, units, s.text, more);
                    s.text += more;
                    s.dia = b.r * 2;
                    for (const Bore::Step& t : b.steps) s.kind += t.cone ? " sink" : " bore";
                    if (b.threaded()) s.kind += " thread";
                    if (!b.through) s.kind += " blind";
                }
            bool found = false;
            for (Size& o : sizes)
                if (std::fabs(o.dia - s.dia) < 0.01f && o.text == s.text) { o.n++; found = true; }
            if (!found) sizes.push_back(s);
        }
        // Leaders point away from the middle of the view and end outside it.
        Vector2 mid = Vector2Scale(Vector2Add(g[view].lo, g[view].hi), 0.5f);
        Vector2 half = Vector2Scale(Vector2Subtract(g[view].hi, g[view].lo), 0.5f);
        std::vector<float> used;
        std::map<std::string, int> names;
        for (const Size& size : sizes) {
            const Circle& c = size.c;
            const int n = size.n;
            Vector2 rel = Vector2Subtract(c.c, mid);
            float ang = -45;
            if (std::fabs(rel.x) > half.x * 0.15f || std::fabs(rel.y) > half.y * 0.15f) {
                ang = -std::atan2(rel.y, rel.x) * RAD2DEG;  // view y is up, sheet y is down
                ang = std::round(ang / 15) * 15;
                float folded = std::fmod(std::fabs(ang), 180.0f);
                if (std::fabs(folded - 90) < 20) ang += ang > 0 ? -30 : 30;  // straight up / down reads badly
                if (folded < 25 || folded > 155) ang += ang > 0 || ang <= -180 ? 30 : -30;  // flat: the text would run along the leader
                if (std::fabs(ang) < 25) ang = -35;
                if (std::fabs(ang) > 155) ang = -145;
            }
            for (int tries = 0; tries < 12; tries++) {  // not on top of another leader
                bool clash = false;
                for (float u : used)
                    if (std::fabs(std::remainder(u - ang, 360.0f)) < 14) clash = true;
                if (!clash) break;
                ang -= 20;
            }
            used.push_back(ang);
            DrawingDim d;
            d.view = view;
            d.kind = 3;
            d.a = c.c;
            d.b = {c.r, -1};  // leader length: to just outside the view
            d.offset = ang;
            if (n > 1) d.prefix = std::to_string(n) + "\xC3\x97 ";  // ×
            d.key = std::string(viewName(view)) + " dia " + std::to_string((int)std::lround(size.dia * 100)) + size.kind;
            if (const int same = names[d.key]++) d.key += " " + std::to_string(same + 1);
            out.push_back(d);
        }
    }
    // What was changed by hand
    std::vector<DrawingDim> kept;
    for (DrawingDim& d : out) {
        bool hide = false;
        for (const DrawingDim& e : sheet.autoEdits) {
            if (e.key != d.key) continue;
            hide = e.hide;
            if (d.prefix == "(") {  // in brackets, because it follows from the others
                d.prefix += e.prefix;
                d.suffix = (dwg::endsWith(e.suffix, ")") ? e.suffix.substr(0, e.suffix.size() - 1) : e.suffix) + ")";
            } else {
                if (!e.prefix.empty()) d.prefix = e.prefix + (d.kind != 3 && dwg::endsWith(d.prefix, "\xC3\x98") && !dwg::endsWith(e.prefix, "\xC3\x98") ? "\xC3\x98" : "");
                d.suffix = e.suffix == ")" ? "" : e.suffix;
            }
            d.tol = e.tol;
            d.tolUp = e.tolUp;
            d.tolLo = e.tolLo;
            d.note = e.note;
            d.fit = e.fit;
            d.hole = e.hole;
            d.gaps = e.gaps;
            if (e.moved) {
                d.offset = e.offset;
                if (d.kind == 3) d.b.y = e.b.y;
            }
        }
        if (!hide) kept.push_back(d);
    }
    return kept;
}

bool hitText(const SheetText& t, Vector2 p) {
    float ang = t.angle * DEG2RAD;  // turn the point into the text's own direction
    Vector2 rel = Vector2Subtract(p, t.at);
    float along = rel.x * std::cos(ang) + rel.y * std::sin(ang), up = rel.x * std::sin(ang) - rel.y * std::cos(ang);
    float x0 = t.align == 1 ? -t.w / 2 : 0;
    return along > x0 - 1 && along < x0 + t.w + 1 && up > -1 && up < t.h + 1;
}

DimShape dimShape(const DrawingDim& d, const Layout& l, const Measure& letters) {
    const Measure width = [&](const std::string& t, float h) { return signWidth(t, h, letters); };
    DimShape s;
    const float big = 3.5f, small = 2.5f, tiny = 2.5f;
    DimParts parts = dimParts(d, l.units);
    float mainW = parts.main.empty() ? 0 : width(parts.main, big);
    float stackW = parts.upper.empty() ? 0 : std::max(width(parts.upper, small), width(parts.lower, small));
    float textW = mainW + (stackW > 0 ? stackW + 0.8f : 0) + (parts.tail.empty() ? 0 : width(parts.tail, big) + 0.5f);
    // Write it all from `at` along direction t; `up` points to the top of the letters.
    auto write = [&](Vector2 at, Vector2 t, float angle) {
        Vector2 up = {t.y, -t.x};
        auto put = [&](const std::string& str, float x, float y, float h) {
            if (!str.empty()) s.texts.push_back({str, Vector2Add(at, Vector2Add(Vector2Scale(t, x), Vector2Scale(up, y))), h, angle, width(str, h), 0});
        };
        put(parts.main, 0, 0, big);
        if (stackW > 0) {
            put(parts.upper, mainW + 0.8f, small, small);
            put(parts.lower, mainW + 0.8f, 0, small);
            put(parts.tail, mainW + stackW + 1.3f, 0, big);
        }
    };
    const float arrowL = 3, arrowW = 0.6f, textGap = 1.0f;
    auto arrow = [&](Vector2 tip, Vector2 dirIn) {  // dirIn: from the tip back along the line
        Vector2 n = {-dirIn.y, dirIn.x};
        Vector2 back = Vector2Add(tip, Vector2Scale(dirIn, arrowL));
        s.arrows.push_back({tip, Vector2Add(back, Vector2Scale(n, arrowW)), Vector2Subtract(back, Vector2Scale(n, arrowW))});
    };
    auto arc = [&](Vector2 c, float r, float from, float to) {  // sheet angles, radians
        int n = std::max(2, (int)std::ceil(std::fabs(to - from) / 0.09f));
        std::vector<Vector2> pts;
        for (int i = 0; i <= n; i++) { float t = from + (to - from) * i / n; pts.push_back({c.x + r * std::cos(t), c.y + r * std::sin(t)}); }
        s.curves.push_back(pts);
    };
    if (d.kind == 5) {
        Vector2 v = l.toSheet(d.view, d.a), legs[2] = {l.toSheet(d.view, d.b), l.toSheet(d.view, d.c)};
        const float r = std::max(std::fabs(d.offset), 4.0f);
        float t[2];
        for (int k = 0; k < 2; k++) {
            Vector2 leg = Vector2Subtract(legs[k], v);
            t[k] = std::atan2(leg.y, leg.x);
            float len = Vector2Length(leg);
            if (len > 1e-3f && r > len + 1) {  // the arc lies outside the edge: carry the edge on
                Vector2 u = Vector2Scale(leg, 1 / len);
                s.lines.push_back({Vector2Add(legs[k], u), Vector2Add(v, Vector2Scale(u, r + 2))});
            }
        }
        float sweep = std::remainder(t[1] - t[0], 2 * PI);
        const bool room = std::fabs(sweep) * r > 2 * arrowL + 1;
        const float w = sweep < 0 ? -1.0f : 1.0f, more = room ? 0 : (arrowL + 2) / r;
        arc(v, r, t[0] - w * more, t[1] + w * more);
        for (int k = 0; k < 2; k++) {
            Vector2 tip = {v.x + r * std::cos(t[k]), v.y + r * std::sin(t[k])};
            float side = (k ? -w : w) * (room ? 1.0f : -1.0f);  // along the arc, away from the tip
            float bent = t[k] + side * arrowL / 2 / r;          // the arrow follows the curve
            arrow(tip, {-std::sin(bent) * side, std::cos(bent) * side});
        }
        float m = t[0] + sweep / 2;
        Vector2 out = {std::cos(m), std::sin(m)};
        // level text just outside the arc
        Vector2 mid = Vector2Add(v, Vector2Scale(out, r + 1.5f + std::fabs(out.x) * textW / 2 + std::fabs(out.y) * big / 2));
        write({mid.x - textW / 2, mid.y + big * 0.36f}, {1, 0}, 0);
        if (!d.note.empty()) s.texts.push_back({d.note, {mid.x, mid.y + big + 1.5f}, tiny, 0, width(d.note, tiny), 1});
        return s;
    }
    if (d.kind == 6 || d.kind == 7) {
        Vector2 at = l.toSheet(d.view, d.a), o = l.toSheet(d.view, d.b);
        Vector2 n = d.kind == 6 ? Vector2{0, 1} : Vector2{-1, 0};
        float way = d.offset < 0 ? -1.0f : 1.0f;
        Vector2 end = Vector2Add(at, Vector2Scale(n, d.offset));
        if (std::fabs(d.offset) > 1.5f) s.lines.push_back({Vector2Add(at, Vector2Scale(n, way)), end});
        arc(o, 1.3f, 0, 2 * PI);  // where it is measured from
        Vector2 from = Vector2Add(end, Vector2Scale(n, way));
        if (d.kind == 6) write({from.x + big * 0.36f, from.y + (way > 0 ? textW : 0)}, {0, -1}, -90);
        else write({from.x - (way > 0 ? textW : 0), from.y + big * 0.36f}, {1, 0}, 0);
        if (!d.note.empty()) s.texts.push_back({d.note, d.kind == 6 ? Vector2{from.x + big + 1.5f, from.y + (way > 0 ? textW : 0)} : Vector2{from.x - (way > 0 ? textW : 0), from.y + big + 1.5f},
                                                tiny, d.kind == 6 ? -90.0f : 0.0f, width(d.note, tiny), 0});
        return s;
    }
    if (d.kind == 3 || d.kind == 4 || d.kind == 8) {
        Vector2 c = l.toSheet(d.view, d.a);
        float r = d.kind == 8 ? 0 : d.b.x * l.viewScale(d.view), len = std::max(d.b.y, 3.0f);
        float a = d.offset * DEG2RAD;
        Vector2 dir = {std::cos(a), std::sin(a)};
        if (d.b.y < 0) {
            // out of the view's box, then 5 mm more
            Rectangle b = l.box[d.view];
            float tx = dir.x > 1e-4f ? (b.x + b.width - c.x) / dir.x : dir.x < -1e-4f ? (b.x - c.x) / dir.x : 1e9f;
            float ty = dir.y > 1e-4f ? (b.y + b.height - c.y) / dir.y : dir.y < -1e-4f ? (b.y - c.y) / dir.y : 1e9f;
            // past the overall size dimensions when it leaves on their side (left / right, under the front view)
            bool dimSide = tx < ty || ((d.view == Front || d.view >= FirstExtra) && dir.y > 0);
            len = std::max(std::min(tx, ty) - r, 0.0f) + (dimSide ? 17.0f : 5.0f);
        }
        Vector2 onCircle = Vector2Add(c, Vector2Scale(dir, r));
        Vector2 knee = Vector2Add(c, Vector2Scale(dir, r + len));
        float side = dir.x >= 0 ? 1.0f : -1.0f;
        Vector2 end = {knee.x + side * (textW + 2), knee.y};
        if (d.c.x != d.c.y) {  // on a round corner: where the leader misses it, the curve is carried on
            float t = -d.offset, mid = (d.c.x + d.c.y) / 2, half = (d.c.y - d.c.x) / 2, off = std::remainder(t - mid, 360.0f);
            if (std::fabs(off) > half) arc(c, r, -(mid + (off > 0 ? half : -half)) * DEG2RAD, -(mid + off + (off > 0 ? 1 : -1) * 90 / r) * DEG2RAD);
        }
        s.lines.push_back({onCircle, knee});
        s.lines.push_back({knee, end});
        arrow(onCircle, dir);
        Vector2 at = {side > 0 ? knee.x + 1 : end.x + 1, knee.y - textGap};
        write(at, {1, 0}, 0);
        float under = knee.y + 1.2f;
        for (const std::string& line : parts.below) {
            const float w = width(line, big);
            s.texts.push_back({line, {side > 0 ? at.x : knee.x - 1 - w, under + big * 0.75f}, big, 0, w, 0});
            under += big + 1.3f;
        }
        if (!d.note.empty()) s.texts.push_back({d.note, {at.x, under + 1.8f}, tiny, 0, width(d.note, tiny), 0});
        return s;
    }
    Vector2 a = l.toSheet(d.view, d.a), b = l.toSheet(d.view, d.b);
    Vector2 dirS = d.kind == 0 ? Vector2{1, 0} : d.kind == 1 ? Vector2{0, 1} : Vector2Normalize(Vector2Subtract(b, a));
    if (Vector2Length(dirS) < 0.5f) dirS = {1, 0};
    Vector2 n = {-dirS.y, dirS.x};
    Vector2 pA = Vector2Add(a, Vector2Scale(n, d.offset));
    float along = Vector2DotProduct(Vector2Subtract(b, a), dirS);
    Vector2 pB = Vector2Add(pA, Vector2Scale(dirS, along));
    // extension lines: a small gap at the part, a little past the dimension line
    auto ext = [&](Vector2 from, Vector2 to) {
        Vector2 dd = Vector2Subtract(to, from);
        float L = Vector2Length(dd);
        if (L < 1e-3f) return;
        Vector2 u = Vector2Scale(dd, 1 / L);
        if (L > 1.0f) s.lines.push_back({Vector2Add(from, Vector2Scale(u, 1.0f)), Vector2Add(to, Vector2Scale(u, 2.0f))});
    };
    ext(a, pA);
    ext(b, pB);
    s.lines.push_back({pA, pB});
    float L = std::fabs(along);
    Vector2 u = along >= 0 ? dirS : Vector2Negate(dirS);
    if (L > 2 * arrowL + 1) {  // arrows inside
        arrow(pA, u);
        arrow(pB, Vector2Negate(u));
    } else {  // too short: arrows outside, pointing in
        arrow(pA, Vector2Negate(u));
        arrow(pB, u);
        s.lines.push_back({pA, Vector2Subtract(pA, Vector2Scale(u, arrowL + 2))});
        s.lines.push_back({pB, Vector2Add(pB, Vector2Scale(u, arrowL + 2))});
    }
    // Text above the line, reading from the bottom or the right (ISO 129)
    float ang = std::atan2(dirS.y, dirS.x) * RAD2DEG;
    Vector2 t = dirS;
    if (ang > 89.9f || ang < -90.1f) { ang += 180; t = Vector2Negate(t); }
    if (ang > 180) ang -= 360;
    Vector2 up = {t.y, -t.x};
    Vector2 mid = Vector2Scale(Vector2Add(pA, pB), 0.5f);
    if (textW > L) {  // no room between the extension lines: beside them, on the line carried on
        const Vector2 end = Vector2Add(mid, Vector2Scale(t, L / 2)), from = Vector2Add(end, Vector2Scale(t, arrowL + 1));
        s.lines.push_back({end, Vector2Add(from, Vector2Scale(t, textW + 1))});
        write(Vector2Add(from, Vector2Scale(up, textGap)), t, ang);
    } else write(Vector2Add(Vector2Subtract(mid, Vector2Scale(t, textW / 2)), Vector2Scale(up, textGap)), t, ang);
    if (!d.note.empty()) s.texts.push_back({d.note, Vector2Subtract(mid, Vector2Scale(up, 3)), tiny, ang, width(d.note, tiny), 1});
    return s;
}

DimShape noteShape(const DrawingNote& n, const Layout& l, const Measure& letters) {
    const Measure width = [&](const std::string& t, float h) { return signWidth(t, h, letters); };
    DimShape s;
    const float h = 3.5f, step = 5;
    bool led = l.has(n.view);
    Vector2 at = led ? Vector2Add(l.centre[n.view], n.pos) : n.pos;
    float w = 0, y = at.y;
    std::string line;
    for (char c : n.text + "|") {
        if (c != '|') { line += c; continue; }
        s.texts.push_back({line, {at.x, y}, h, 0, width(line, h), 0});
        w = std::max(w, s.texts.back().w);
        line.clear();
        y += step;
    }
    if (led) {
        Vector2 tip = l.toSheet(n.view, n.at);
        bool left = tip.x < at.x + w / 2;
        Vector2 end = {left ? at.x - 1 : at.x + w + 1, at.y - 1.2f}, knee = {end.x + (left ? -3.0f : 3.0f), end.y};
        s.lines = {{tip, knee}, {knee, end}};
        Vector2 u = Vector2Normalize(Vector2Subtract(knee, tip)), side = {-u.y * 0.6f, u.x * 0.6f}, back = Vector2Add(tip, Vector2Scale(u, 3));
        s.arrows.push_back({tip, Vector2Add(back, side), Vector2Subtract(back, side)});
    }
    return s;
}

DimShape markShape(const DrawingMark& m, const Layout& l, const ViewGeom& g) {
    DimShape s;
    if (!l.has(m.view)) return s;
    const float k = l.viewScale(m.view);
    Vector2 a = l.toSheet(m.view, m.a), b = l.toSheet(m.view, m.b);
    auto past = [](Vector2 from, Vector2 to, float mm) {  // `to`, carried on
        Vector2 d = Vector2Subtract(to, from);
        float len = Vector2Length(d);
        return len < 1e-4f ? to : Vector2Add(to, Vector2Scale(d, mm / len));
    };
    auto cross = [&](Vector2 c, float r) {
        s.chain.push_back({{c.x - r, c.y}, {c.x + r, c.y}});
        s.chain.push_back({{c.x, c.y - r}, {c.x, c.y + r}});
    };
    if (m.kind == 0) s.chain.push_back({past(b, a, 3), past(a, b, 3)});
    if (m.kind == 1) cross(a, m.b.x * k + 2.5f);
    if (m.kind == 2) {
        const float r = m.b.x * k;
        std::vector<Vector2> ring;
        for (int i = 0; i <= 96; i++) ring.push_back({a.x + r * std::cos(i * PI / 48), a.y + r * std::sin(i * PI / 48)});
        s.chain.push_back(ring);
        for (const Circle& c : g.circles) {
            if (std::fabs(c.r - m.b.y) > c.r * 0.02f + 5e-3f || std::fabs(Vector2Distance(c.c, m.a) - m.b.x) > m.b.x * 5e-3f + 5e-3f) continue;
            Vector2 h = l.toSheet(m.view, c.c);
            s.chain.push_back({past(h, past(a, h, -c.r * k), 2.5f), past(a, h, c.r * k + 2.5f)});
        }
        cross(a, 3);
    }
    if (m.kind == 3) {
        Vector2 c = l.toSheet(m.view, m.c);
        s.lines.push_back({past(c, a, -1), past(a, c, 1.5f)});
        s.lines.push_back({past(c, b, -1), past(b, c, 1.5f)});
    }
    return s;
}

std::vector<std::vector<Vector2>> shapeLines(const DrawingShape& s, const Layout& l) {
    if (s.pts.size() < 2 || (s.view >= 0 && !l.has(s.view))) return {};
    std::vector<Vector2> line;
    const Vector2 a = s.pts[0], b = s.pts[1];
    if (s.kind == 0) {
        line = s.pts;
        if (s.closed) line.push_back(a);
    } else if (s.kind == 1) {
        line = {a, {b.x, a.y}, b, {a.x, b.y}, a};
    } else if (s.kind == 2) {
        const float r = Vector2Distance(a, b);
        for (int i = 0; i <= 96; i++) line.push_back({a.x + r * std::cos(i * PI / 48), a.y + r * std::sin(i * PI / 48)});
    } else {
        Vector2 c;
        float r, from, to;
        if (s.pts.size() < 3 || !arcThrough(a, b, s.pts[2], c, r, from, to)) line = {a, b};
        else {
            const int n = std::max(8, (int)std::ceil(std::fabs(to - from) * 16));
            for (int i = 0; i <= n; i++) { float t = from + (to - from) * i / n; line.push_back({c.x + r * std::cos(t), c.y + r * std::sin(t)}); }
        }
    }
    if (s.view < 0) return {line};
    return l.trim(s.view, line);
}

std::vector<std::vector<Vector2>> breakLines(const Layout& l, int slot, const Cutout& c) {
    const Rectangle b = l.box[slot];
    const float past = 3;
    std::vector<std::vector<Vector2>> out;
    for (int side = 0; side < 2; side++) {
        const Vector2 p = l.toSheet(slot, c.level ? Vector2{0, side ? c.to : c.from} : Vector2{side ? c.to : c.from, 0});
        const float at = c.level ? p.y : p.x, from = (c.level ? b.x : b.y) - past, to = (c.level ? b.x + b.width : b.y + b.height) + past, len = to - from;
        std::vector<Vector2> line;  // along the break, and out from it
        if (c.style == 0) {
            const int zigs = std::max(1, (int)std::lround(len / 45));
            line.push_back({from, 0});
            for (int i = 0; i < zigs; i++) {
                const float m = from + len * (i + 0.5f) / zigs, w = std::min(1.0f, len / 12);
                line.insert(line.end(), {{m - 1.5f * w, 0}, {m - 0.5f * w, -2 * w}, {m + 0.5f * w, 2 * w}, {m + 1.5f * w, 0}});
            }
            line.push_back({to, 0});
        } else {
            const int waves = std::max(1, (int)std::lround(len / 14)), n = waves * 16;
            for (int i = 0; i <= n; i++) line.push_back({from + len * i / n, 0.7f * std::sin(i * PI / 8)});
        }
        for (Vector2& q : line) q = c.level ? Vector2{q.x, at + q.y} : Vector2{at + q.y, q.x};
        out.push_back(line);
    }
    return out;
}

void giveWay(DimShape& s, const std::vector<const DimShape*>& others) {
    const float half = 1.2f, end = 0.3f;  // mm to each side of what crosses; what only touches an end doesn't cross
    std::vector<std::pair<Vector2, Vector2>> kept;
    for (const auto& line : s.lines) {
        const Vector2 a = line.first, b = line.second, d = Vector2Subtract(b, a);
        const float len = Vector2Length(d);
        std::vector<std::pair<float, float>> out;  // mm along the line
        auto cross = [&](Vector2 p, Vector2 q) {
            Vector2 at;
            if (len < 1e-3f || !lineCross(a, b, p, q, at)) return;
            const Vector2 e = Vector2Subtract(q, p);
            const float t = Vector2DotProduct(Vector2Subtract(at, a), d) / len, m = Vector2Length(e), u = Vector2DotProduct(Vector2Subtract(at, p), e) / m;
            if (t > end && t < len - end && u > end && u < m - end) out.push_back({t - half, t + half});
        };
        for (const DimShape* o : others) {
            for (const auto& [p, q] : o->lines) cross(p, q);
            for (const auto& c : o->curves) {
                for (size_t i = 0; i + 1 < c.size(); i++) {  // (short pieces: their joints count too)
                    Vector2 at;
                    if (len < 1e-3f || !lineCross(a, b, c[i], c[i + 1], at)) continue;
                    const float t = Vector2DotProduct(Vector2Subtract(at, a), d) / len;
                    if (t > end && t < len - end && segPointDist(at, c[i], c[i + 1]) < 1e-3f) out.push_back({t - half, t + half});
                }
            }
            for (const SheetText& w : o->texts) {
                if (w.s.empty() || len < 1e-3f) continue;
                const float ang = w.angle * DEG2RAD, x0 = (w.align == 1 ? -w.w / 2 : 0) - 0.6f, x1 = x0 + w.w + 1.2f;
                auto local = [&](Vector2 p) { Vector2 r = Vector2Subtract(p, w.at); return Vector2{r.x * std::cos(ang) + r.y * std::sin(ang), r.x * std::sin(ang) - r.y * std::cos(ang)}; };
                const Vector2 p = local(a), v = Vector2Subtract(local(b), p);
                float t0 = 0, t1 = 1;
                for (auto [at, step, lo, hi] : {std::tuple{p.x, v.x, x0, x1}, std::tuple{p.y, v.y, -0.6f, w.h * 0.75f + 0.6f}}) {
                    if (std::fabs(step) < 1e-6f) { if (at < lo || at > hi) t1 = -1; continue; }
                    float q0 = (lo - at) / step, q1 = (hi - at) / step;
                    if (q0 > q1) std::swap(q0, q1);
                    t0 = std::max(t0, q0);
                    t1 = std::min(t1, q1);
                }
                if (t1 > t0) out.push_back({t0 * len, t1 * len});
            }
        }
        std::sort(out.begin(), out.end());
        float from = 0;
        auto keep = [&](float x, float y) { if (y - x > 0.05f) kept.push_back({Vector2Add(a, Vector2Scale(d, x / len)), Vector2Add(a, Vector2Scale(d, y / len))}); };
        for (auto [x, y] : out) { if (x > from) keep(from, x); from = std::max(from, y); }
        if (out.empty()) kept.push_back({a, b});
        else keep(from, len);
    }
    s.lines.swap(kept);
}

const char* const kWeldNames[6] = {"Fillet", "V", "Bevel", "Square", "Plug", "Spot"};
const char* const kGeoNames[14] = {"Straightness", "Flatness", "Circularity", "Cylindricity", "Profile of a line", "Profile of a surface", "Angularity",
                                   "Perpendicularity", "Parallelism", "Position", "Concentricity", "Symmetry", "Circular runout", "Total runout"};

// The sign for a kind of geometric tolerance (ISO 1101), about 4 mm big, drawn round c.
static void geoSign(DimShape& s, int type, Vector2 c) {
    auto line = [&](float x0, float y0, float x1, float y1) { s.lines.push_back({{c.x + x0, c.y + y0}, {c.x + x1, c.y + y1}}); };
    auto arc = [&](float x, float y, float r, float from, float to) {
        std::vector<Vector2> pts;
        for (int i = 0; i <= 32; i++) { float t = (from + (to - from) * i / 32) * DEG2RAD; pts.push_back({c.x + x + r * std::cos(t), c.y + y + r * std::sin(t)}); }
        s.curves.push_back(pts);
    };
    auto arrow = [&](float x0, float y0, float x1, float y1) {
        line(x0, y0, x1, y1);
        Vector2 u = Vector2Normalize({x1 - x0, y1 - y0}), tip = {c.x + x1, c.y + y1}, back = Vector2Subtract(tip, Vector2Scale(u, 1.5f)), n = {-u.y * 0.5f, u.x * 0.5f};
        s.arrows.push_back({tip, Vector2Add(back, n), Vector2Subtract(back, n)});
    };
    switch (type) {
    case 0: line(-2, 0, 2, 0); break;
    case 1: line(-2.2f, 1.2f, 0.9f, 1.2f); line(0.9f, 1.2f, 2.2f, -1.2f); line(2.2f, -1.2f, -0.9f, -1.2f); line(-0.9f, -1.2f, -2.2f, 1.2f); break;
    case 2: arc(0, 0, 1.8f, 0, 360); break;
    case 3: arc(0, 0, 1.2f, 0, 360); line(-2.2f, 1.9f, -0.3f, -1.9f); line(0.3f, 1.9f, 2.2f, -1.9f); break;
    case 4: arc(0, 1, 2, 180, 360); break;
    case 5: arc(0, 1, 2, 180, 360); line(-2, 1, 2, 1); break;
    case 6: line(2.1f, 1.5f, -2.1f, 1.5f); line(-2.1f, 1.5f, 1.5f, -1.5f); break;
    case 7: line(-2, 1.7f, 2, 1.7f); line(0, 1.7f, 0, -1.8f); break;
    case 8: line(-1.7f, 1.8f, 0.3f, -1.8f); line(-0.3f, 1.8f, 1.7f, -1.8f); break;
    case 9: arc(0, 0, 1.3f, 0, 360); line(-2.2f, 0, 2.2f, 0); line(0, -2.2f, 0, 2.2f); break;
    case 10: arc(0, 0, 1.9f, 0, 360); arc(0, 0, 1, 0, 360); break;
    case 11: line(-2.2f, 0, 2.2f, 0); line(-1.3f, -1.1f, 1.3f, -1.1f); line(-1.3f, 1.1f, 1.3f, 1.1f); break;
    case 12: arrow(-1.5f, 1.8f, 1.5f, -1.8f); break;
    default: arrow(-2.2f, 1.6f, 0.3f, -1.8f); arrow(-0.3f, 1.6f, 2.2f, -1.8f); line(-2.2f, 1.6f, -0.3f, 1.6f); break;
    }
}

DimShape symbolShape(const DrawingSymbol& y, const Layout& l, const Measure& letters) {
    const Measure width = [&](const std::string& t, float h) { return signWidth(t, h, letters); };
    DimShape s;
    if (!l.has(y.view)) return s;
    const float h = 3.5f;
    const Vector2 at = l.toSheet(y.view, y.at), pos = Vector2Add(at, y.pos);
    auto leader = [&](Vector2 to) {
        Vector2 d = Vector2Subtract(to, at);
        float len = Vector2Length(d);
        if (len < 1) return;
        s.lines.push_back({at, to});
        Vector2 u = Vector2Scale(d, 1 / len), back = Vector2Add(at, Vector2Scale(u, std::min(3.0f, len))), n = {-u.y * 0.6f, u.x * 0.6f};
        s.arrows.push_back({at, Vector2Add(back, n), Vector2Subtract(back, n)});
    };
    auto box = [&](Rectangle r) { s.curves.push_back({{r.x, r.y}, {r.x + r.width, r.y}, {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}, {r.x, r.y}}); };
    auto ringAt = [&](Vector2 c, float r) {
        std::vector<Vector2> ring;
        for (int i = 0; i <= 32; i++) ring.push_back({c.x + r * std::cos(i * PI / 16), c.y + r * std::sin(i * PI / 16)});
        s.curves.push_back(ring);
    };
    if (y.kind == 0) {  // a tick standing on the surface, or at the end of a leader
        const Vector2 v = Vector2Length(y.pos) > 3 ? pos : at;
        const float up = 5, high = 10.5f, lean = 0.577f;
        if (v.x != at.x || v.y != at.y) leader(v);
        const Vector2 left = {v.x - up * lean, v.y - up}, right = {v.x + high * lean, v.y - high};
        s.lines.push_back({left, v});
        s.lines.push_back({v, right});
        if (y.type == 1) s.lines.push_back({left, {v.x + up * lean, v.y - up}});
        if (y.type == 2) {
            std::vector<Vector2> ring;
            const float r = up * lean * 0.577f;  // it touches both legs and the bar that isn't there
            for (int i = 0; i <= 32; i++) ring.push_back({v.x + r * std::cos(i * PI / 16), v.y - up + r + r * std::sin(i * PI / 16)});
            s.curves.push_back(ring);
        }
        float w = width(y.text, h);
        s.lines.push_back({right, {right.x + w + 2, right.y}});
        if (!y.text.empty()) s.texts.push_back({y.text, {right.x + 1, right.y + h + 0.6f}, h, 0, w, 0});
        if (y.around) ringAt(right, 1.4f);
        return s;
    }
    if (y.kind == 3) {  // a weld (ISO 2553, the way with a dashed line)
        const bool ahead = at.x <= pos.x;  // the line runs away from what it points at
        const float gap = 1.6f, under = y.side == 1 ? gap : 0;
        const std::string one = y.text, two = y.side == 2 && !y.text2.empty() ? y.text2 : y.text;
        const std::string& runTwo = y.side == 2 && !y.run2.empty() ? y.run2 : y.run;
        const float after = std::max(width(y.run, h), y.side == 2 ? width(runTwo, h) : 0.0f);  // how long, behind the sign
        const float w = std::max(width(one, h), y.side == 2 ? width(two, h) : 0.0f), all = 5 + w + 1.2f + 5 + (after > 0 ? after + 3 : 4);
        const float x0 = ahead ? pos.x : pos.x - all, x1 = x0 + all, sx = x0 + 5 + w + 1.2f;
        leader(pos);
        s.lines.push_back({{x0, pos.y}, {x1, pos.y}});
        if (y.side < 2) for (float x = x0; x < x1 - 0.1f; x += 2.4f) s.lines.push_back({{x, pos.y + gap}, {std::min(x + 1.5f, x1), pos.y + gap}});
        auto sign = [&](float base, float up) {  // up = -1: standing on the line, 1: hanging under it
            auto line = [&](float ax, float ay, float bx, float by) { s.lines.push_back({{sx + ax, base + ay * up}, {sx + bx, base + by * up}}); };
            switch (y.type) {
            case 0: line(0, 0, 0, 3.6f); line(0, 3.6f, 3.6f, 0); break;
            case 1: line(0, 3.6f, 2.1f, 0); line(2.1f, 0, 4.2f, 3.6f); break;
            case 2: line(0, 0, 0, 3.6f); line(0, 0, 3.2f, 3.6f); break;
            case 3: line(0.8f, 0, 0.8f, 3.6f); line(2.4f, 0, 2.4f, 3.6f); break;
            case 4: line(0, 0, 0, 2.4f); line(0, 2.4f, 4.4f, 2.4f); line(4.4f, 2.4f, 4.4f, 0); break;
            default: ringAt({sx + 1.8f, base + 1.8f * up}, 1.8f); break;
            }
        };
        if (y.side != 1) sign(pos.y, -1);
        if (y.side) sign(pos.y + under, 1);
        if (!one.empty()) s.texts.push_back({one, {x0 + 5, y.side == 1 ? pos.y + gap + h * 0.72f + 0.9f : pos.y - 0.9f}, h, 0, width(one, h), 0});
        if (y.side == 2 && !two.empty()) s.texts.push_back({two, {x0 + 5, pos.y + h * 0.72f + 0.9f}, h, 0, width(two, h), 0});
        if (!y.run.empty()) s.texts.push_back({y.run, {sx + 5.6f, y.side == 1 ? pos.y + gap + h * 0.72f + 0.9f : pos.y - 0.9f}, h, 0, width(y.run, h), 0});
        if (y.side == 2 && !runTwo.empty()) s.texts.push_back({runTwo, {sx + 5.6f, pos.y + h * 0.72f + 0.9f}, h, 0, width(runTwo, h), 0});
        if (y.around) ringAt(pos, 1.4f);
        if (y.site) {
            s.lines.push_back({pos, {pos.x, pos.y - 7}});
            s.arrows.push_back({{pos.x, pos.y - 7}, {pos.x, pos.y - 4.4f}, {pos.x + (ahead ? 3.2f : -3.2f), pos.y - 5.7f}});
        }
        if (!y.datums.empty()) {  // a fork at the end, and what is written in it
            const float end = ahead ? x1 : x0, way = ahead ? 1.0f : -1.0f;
            s.lines.push_back({{end, pos.y}, {end + 2.4f * way, pos.y - 2.4f}});
            s.lines.push_back({{end, pos.y}, {end + 2.4f * way, pos.y + 2.4f}});
            const float tw = width(y.datums, h);
            s.texts.push_back({y.datums, {end + 3 * way - (ahead ? 0 : tw), pos.y + 1.25f}, h, 0, tw, 0});
        }
        return s;
    }
    if (y.kind == 2) {  // a filled triangle on the surface, and the letter in a square
        Vector2 u = Vector2Length(y.pos) > 1 ? Vector2Normalize(y.pos) : Vector2{0, 1}, n = {-u.y, u.x};
        s.arrows.push_back({Vector2Add(at, Vector2Scale(n, 1.7f)), Vector2Subtract(at, Vector2Scale(n, 1.7f)), Vector2Add(at, Vector2Scale(u, 2.9f))});
        const float half = 3.3f, reach = half / std::max(std::fabs(u.x), std::fabs(u.y)), len = std::max(Vector2Length(y.pos), 4 + reach);
        Vector2 c = Vector2Add(at, Vector2Scale(u, len));
        s.lines.push_back({Vector2Add(at, Vector2Scale(u, 2.9f)), Vector2Subtract(c, Vector2Scale(u, reach))});
        box({c.x - half, c.y - half, 2 * half, 2 * half});
        s.texts.push_back({y.text, {c.x, c.y + 1.4f}, 4, 0, width(y.text, 4), 1});
        return s;
    }
    // Feature control frame: sign, tolerance, datums
    const float H = 7;
    float right = pos.x;
    auto row = [&](int type, bool dia, const std::string& text, int material, const std::string& datums, float mid) {
        float x = pos.x;
        auto cell = [&](float w) { box({x, mid - H / 2, w, H}); x += w; };
        geoSign(s, std::clamp(type, 0, 13), {x + H / 2, mid});
        cell(H);
        const std::string tol = (dia ? "\xC3\x98" : "") + text;
        const float w = width(tol, h);
        s.texts.push_back({tol, {x + 1.5f, mid + 1.25f}, h, 0, w, 0});
        if (material) {
            Vector2 c = {x + w + 4.4f, mid};
            ringAt(c, 2.1f);
            const char* sign = material == 1 ? "M" : "L";
            s.texts.push_back({sign, {c.x, c.y + 1}, 2.8f, 0, width(sign, 2.8f), 1});
        }
        cell(w + 3 + (material ? 5.0f : 0));
        std::istringstream in(datums);
        for (std::string d; in >> d;) {
            float dw = width(d, h);
            s.texts.push_back({d, {x + std::max(H, dw + 3) / 2, mid + 1.25f}, h, 0, dw, 1});
            cell(std::max(H, dw + 3));
        }
        right = std::max(right, x);
    };
    row(y.type, y.dia, y.text, y.material, y.datums, pos.y);
    const float first = right;
    if (y.two) row(y.type2, y.dia2, y.text2, 0, y.datums2, pos.y + H);
    bool left = at.x < (pos.x + first) / 2;
    Vector2 end = {left ? pos.x : first, pos.y}, knee = {end.x + (left ? -4.0f : 4.0f), pos.y};
    leader(knee);
    s.lines.push_back({knee, end});
    if (y.around) ringAt(knee, 1.4f);
    return s;
}

CutMark cutMark(const DrawingView& v, const Layout& l) {
    CutMark m;
    if (v.kind > 1 || !l.has(v.parent)) return m;
    Vector2 a = l.toSheet(v.parent, v.a);
    if (v.kind == 1) {
        float r = v.b.x * l.viewScale(v.parent);
        for (int i = 0; i <= 64; i++) m.line.push_back({a.x + r * std::cos(i * PI / 32), a.y + r * std::sin(i * PI / 32)});
        m.letters.push_back({v.letter, {a.x + r * 0.707f + 1, a.y - r * 0.707f - 1}, 5, 0, 4, 0});
        return m;
    }
    Vector2 look = sectionLook(v);
    look.y = -look.y;  // on the sheet y goes down
    Vector2 d = {-look.y, look.x};
    // the line runs a bit past the view on both sides
    Rectangle b = l.box[v.parent];
    float t0 = 1e30f, t1 = -1e30f;
    for (Vector2 c : {Vector2{b.x, b.y}, Vector2{b.x + b.width, b.y}, Vector2{b.x, b.y + b.height}, Vector2{b.x + b.width, b.y + b.height}}) {
        float t = Vector2DotProduct(Vector2Subtract(c, a), d);
        t0 = std::min(t0, t);
        t1 = std::max(t1, t);
    }
    auto at = [&](float t) { return Vector2Add(a, Vector2Scale(d, t)); };
    m.line = {at(t0 - 5.5f), at(t1 + 5.5f)};
    m.thick = {{at(t0 - 5.5f), at(t0 - 1)}, {at(t1 + 1), at(t1 + 5.5f)}};
    for (float t : {t0 - 4, t1 + 4}) {  // arrows point at the cut, the way you look
        Vector2 tip = at(t), from = Vector2Subtract(tip, Vector2Scale(look, 9)), back = Vector2Subtract(tip, Vector2Scale(look, 3.5f));
        m.shafts.push_back({from, tip});
        m.arrows.push_back({tip, Vector2Add(back, Vector2Scale(d, 0.8f)), Vector2Subtract(back, Vector2Scale(d, 0.8f))});
        Vector2 mid = Vector2Subtract(from, Vector2Scale(look, 3.2f));
        m.letters.push_back({v.letter, {mid.x, mid.y + 1.8f}, 5, 0, 4, 1});
    }
    return m;
}

// ---------------------------------------------------------------------------
// Balloons
// ---------------------------------------------------------------------------
std::vector<Balloon> placeBalloons(const DrawingSheet& sheet, const Layout& l, const std::vector<ViewGeom>& g, const std::vector<PartItem>& items) {
    std::vector<Balloon> out;
    std::map<int, std::vector<Balloon>> free;  // by view, to be spread around it
    for (int i = 0; i < (int)items.size(); i++) {
        const std::vector<int>& bodies = items[i].bodies;
        bool done = false;
        for (int k = 0; k < (int)sheet.balloons.size(); k++) {
            const DrawingBalloon& b = sheet.balloons[k];
            if (std::find(bodies.begin(), bodies.end(), b.body) == bodies.end()) continue;
            if (b.hide) { done = true; continue; }
            if (!l.has(b.view)) continue;
            Vector2 at = b.at;
            if (bodyAt(g[b.view], at) != b.body) {
                auto a = g[b.view].anchors.find(b.body);
                if (a == g[b.view].anchors.end()) continue;  // can't be seen in this view now
                at = a->second;
            }
            out.push_back({i, b.body, b.view, l.toSheet(b.view, at), Vector2Add(l.centre[b.view], b.pos), k});
            done = true;
        }
        if (!sheet.autoBalloons) continue;
        // The place it would get by itself is kept free, so the others stay put when one is moved by hand.
        // The isometric view shows most parts; else the first view this one can be seen in
        std::vector<int> order = {Iso, Front, Top, Side};
        for (int v = FirstExtra; v < (int)g.size(); v++) order.push_back(v);
        bool found = false;
        for (int v : order) {
            if (found || !l.has(v)) continue;
            for (int b : bodies) {
                auto a = g[v].anchors.find(b);
                if (a == g[v].anchors.end()) continue;
                free[v].push_back({i, b, v, l.toSheet(v, a->second), {0, 0}, done ? 0 : -1});
                found = true;
                break;
            }
        }
    }
    // Two columns, left and right of the view, in the order of what they point at, so the lines don't cross
    const float step = 2 * kBalloonR + 2.5f;
    for (auto& [v, list] : free) {
        std::sort(list.begin(), list.end(), [](const Balloon& a, const Balloon& b) { return a.tip.x < b.tip.x; });
        size_t half = list.size() / 2;
        if (list.size() == 1) half = list[0].tip.x < l.centre[v].x ? 1 : 0;
        Rectangle b = l.box[v];
        for (int side = 0; side < 2; side++) {
            auto from = side ? list.begin() + half : list.begin(), to = side ? list.end() : list.begin() + half;
            std::sort(from, to, [](const Balloon& a, const Balloon& b) { return a.tip.y < b.tip.y; });
            size_t n = to - from;
            if (!n) continue;
            // outside the height dimension, which is on the right in first angle and on the left in third
            float away = sheet.autoDims && v <= Top && (side == 1) == (sheet.projection == 0) ? 18.0f : 8.0f;
            float x = side ? b.x + b.width + away : b.x - away;
            x = std::clamp(x, l.frame.x + kBalloonR + 1, l.frame.x + l.frame.width - kBalloonR - 1);
            float y = -1e30f, shift = 0;
            for (auto it = from; it != to; ++it) {
                y = std::max(y + step, it->tip.y);
                it->centre = {x, y};
                shift += y - it->tip.y;
            }
            shift /= n;  // pushed down on average this much: take it back
            float top = l.frame.y + kBalloonR + 1, bottom = l.frame.y + l.frame.height - kBalloonR - 1;
            shift = std::max(shift, (to - 1)->centre.y - bottom);
            shift = std::min(shift, from->centre.y - top);
            for (auto it = from; it != to; ++it) { it->centre.y -= shift; if (it->hand < 0) out.push_back(*it); }
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------
void dashes(const std::vector<Vector2>& pts, int style, const std::function<void(Vector2, Vector2)>& out) {
    if (style == 0) {
        for (size_t i = 0; i + 1 < pts.size(); i++) out(pts[i], pts[i + 1]);
        return;
    }
    static const float hidden[] = {3, 1.5f}, centre[] = {10, 1.5f, 1.2f, 1.5f};
    const int np = style == 1 ? 2 : 4;
    float pat[4] = {0, 0, 0, 0}, whole = 0, total = 0;
    for (int i = 0; i < np; i++) whole += pat[i] = (style == 1 ? hidden : centre)[i];
    for (size_t i = 0; i + 1 < pts.size(); i++) total += Vector2Distance(pts[i], pts[i + 1]);
    if (total < 1e-6f) return;
    // Stretched to fit: a line starts and ends with a dash (so centre lines cross in the middle), a small circle still
    // looks round, and a long one has no odd dash where it closes.
    const bool loop = pts.size() > 3 && Vector2Distance(pts.front(), pts.back()) < 1e-3f;
    const float last = loop ? 0 : pat[0];
    float times = std::round((total - last) / whole);
    if (loop) times = std::max(times, 6.0f);
    else if (style == 1 && total > 2) times = std::max(times, 1.0f);
    if (times < 1) {  // too short for a pattern
        for (size_t i = 0; i + 1 < pts.size(); i++) out(pts[i], pts[i + 1]);
        return;
    }
    for (float& d : pat) d *= total / (times * whole + last);
    int k = 0;
    float left = pat[0];
    for (size_t i = 0; i + 1 < pts.size(); i++) {
        Vector2 a = pts[i], b = pts[i + 1];
        float L = Vector2Distance(a, b), pos = 0;
        if (L < 1e-6f) continue;
        Vector2 u = Vector2Scale(Vector2Subtract(b, a), 1 / L);
        while (pos < L) {
            float run = std::min(left, L - pos);
            if (k % 2 == 0) out(Vector2Add(a, Vector2Scale(u, pos)), Vector2Add(a, Vector2Scale(u, pos + run)));
            pos += run;
            left -= run;
            if (left <= 1e-5f) { k = (k + 1) % np; left = pat[k]; }
        }
    }
}

static const Color kInk = {0, 0, 0, 255};
static const float kThick = 0.5f, kThin = 0.25f;

static void projectionSymbol(Painter& p, Vector2 at, bool firstAngle) {
    // A truncated cone: side view (trapezoid) and end view (two circles). First angle: circles on the left.
    float h1 = 2.5f, h2 = 5, w = 7;
    Vector2 cone = firstAngle ? Vector2{at.x + 6, at.y} : Vector2{at.x - 6 - w, at.y};
    Vector2 circ = firstAngle ? Vector2{at.x - 1, at.y} : Vector2{at.x + 1, at.y};
    p.polyline({{cone.x, cone.y - h2 / 2}, {cone.x + w, cone.y - h1 / 2}, {cone.x + w, cone.y + h1 / 2}, {cone.x, cone.y + h2 / 2}, {cone.x, cone.y - h2 / 2}}, kThin, 0, kInk);
    auto circle = [&](Vector2 c, float r) {
        std::vector<Vector2> pts;
        for (int i = 0; i <= 32; i++) pts.push_back({c.x + r * std::cos(i * 2 * PI / 32), c.y + r * std::sin(i * 2 * PI / 32)});
        p.polyline(pts, kThin, 0, kInk);
    };
    circle(circ, h2 / 2);
    circle(circ, h1 / 2);
    p.layer(2);
    p.polyline({{cone.x - 1.5f, cone.y}, {cone.x + w + 1.5f, cone.y}}, 0.18f, 2, kInk);
    p.polyline({{circ.x - h2 / 2 - 1.5f, circ.y}, {circ.x + h2 / 2 + 1.5f, circ.y}}, 0.18f, 2, kInk);
    p.polyline({{circ.x, circ.y - h2 / 2 - 1.5f}, {circ.x, circ.y + h2 / 2 + 1.5f}}, 0.18f, 2, kInk);
    p.layer(4);
}

// Hatching for a cut face, in sheet mm: 45 degree lines, turned and spaced differently for each body.
static void hatch(Painter& p, const ViewGeom& g, int slot, const Layout& l, Color ink) {
    static const float angles[] = {45, 135, 45, 135, 30, 60}, gaps[] = {2.5f, 2.5f, 1.6f, 1.6f, 2.5f, 2.0f};
    const float scale = l.viewScale(slot);
    for (auto [lo2, hi2] : l.pieces(slot, g.lo, g.hi))
    for (const CutFace& f : g.cut) {
        // (each piece of a broken view is hatched for itself, cut off at its sides)
        const Vector2 corner = l.toSheet(slot, lo2), least = {corner.x, corner.y - (hi2.y - lo2.y) * scale}, most = {corner.x + (hi2.x - lo2.x) * scale, corner.y};
        const bool broken = l.broken(slot);
        const float a = angles[f.style % 6] * DEG2RAD;
        const Vector2 u = {std::cos(a), -std::sin(a)}, n = {std::sin(a), std::cos(a)};
        float lo = 1e30f, hi = -1e30f, area = 0;
        std::vector<Polygon2> loops;
        for (const Polygon2& q : f.loops) {
            Polygon2 s;
            for (Vector2 c : q) {
                Vector2 m = broken ? Vector2{corner.x + (c.x - lo2.x) * scale, corner.y - (c.y - lo2.y) * scale} : l.toSheet(slot, c);
                s.push_back({Vector2DotProduct(m, u), Vector2DotProduct(m, n)});
                lo = std::min(lo, s.back().y);
                hi = std::max(hi, s.back().y);
            }
            area += signedArea(s);
            loops.push_back(s);
        }
        float gap = gaps[f.style % 6];
        if (std::fabs(area) < 60) gap *= 0.6f;  // small faces need closer lines to show at all
        long k0 = (long)std::ceil(lo / gap), k1 = (long)std::floor(hi / gap);
        std::vector<std::vector<float>> cross(k1 >= k0 ? k1 - k0 + 1 : 0);
        for (const Polygon2& q : loops)
            for (size_t i = 0; i < q.size(); i++) {
                Vector2 c = q[i], d = q[(i + 1) % q.size()];
                if (c.y > d.y) std::swap(c, d);
                for (long k = std::max(k0, (long)std::ceil(c.y / gap)); k <= k1 && k * gap < d.y; k++)
                    cross[k - k0].push_back(c.x + (d.x - c.x) * (k * gap - c.y) / (d.y - c.y));
            }
        for (long k = k0; k <= k1; k++) {
            std::vector<float>& x = cross[k - k0];
            std::sort(x.begin(), x.end());
            for (size_t i = 0; i + 1 < x.size(); i += 2) {
                auto at = [&](float t) { return Vector2Add(Vector2Scale(u, t), Vector2Scale(n, k * gap)); };
                Vector2 s = at(x[i]), e = at(x[i + 1]);
                if (broken) {  // the lines slope, never level or upright
                    const Vector2 v = Vector2Subtract(e, s);
                    if (std::fabs(v.x) < 1e-6f || std::fabs(v.y) < 1e-6f) continue;
                    float x0 = (least.x - s.x) / v.x, x1 = (most.x - s.x) / v.x, y0 = (least.y - s.y) / v.y, y1 = (most.y - s.y) / v.y;
                    float t0 = std::max({0.0f, std::min(x0, x1), std::min(y0, y1)}), t1 = std::min({1.0f, std::max(x0, x1), std::max(y0, y1)});
                    if (t1 <= t0) continue;
                    e = Vector2Add(s, Vector2Scale(v, t1));
                    s = Vector2Add(s, Vector2Scale(v, t0));
                }
                if (g.clipped) {
                    float t0, t1;
                    if (!insideCircle(s, e, l.toSheet(slot, g.clipC), g.clipR * l.viewScale(slot), t0, t1)) continue;
                    Vector2 s0 = s;
                    s = Vector2Lerp(s0, e, t0);
                    e = Vector2Lerp(s0, e, t1);
                }
                if (Vector2Distance(s, e) > 0.05f) p.polyline({s, e}, 0.18f, 0, ink);
            }
        }
    }
}

static void circleLine(Painter& p, Vector2 c, float r, float width, Color ink) {
    std::vector<Vector2> pts;
    for (int i = 0; i <= 48; i++) pts.push_back({c.x + r * std::cos(i * PI / 24), c.y + r * std::sin(i * PI / 24)});
    p.polyline(pts, width, 0, ink);
}

// Cut a text so it fits a table cell (whole UTF-8 letters).
static std::string fitText(Painter& p, std::string s, float h, float w) {
    const Measure width = [&](const std::string& t, float hh) { return p.textWidth(t, hh); };
    if (signWidth(s, h, width) <= w) return s;
    while (!s.empty() && signWidth(s + "...", h, width) > w) {
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    return s + "...";
}

void writeText(Painter& p, const std::string& s, Vector2 at, float h, float angle, int align, Color c) {
    if (s.empty()) return;
    if (s.find("\xE2") == std::string::npos) { p.text(s, at, h, angle, align, c); return; }
    const Measure width = [&](const std::string& t, float hh) { return p.textWidth(t, hh); };
    const Vector2 t = {std::cos(angle * DEG2RAD), std::sin(angle * DEG2RAD)}, up = {t.y, -t.x};
    const float all = align ? signWidth(s, h, width) : 0;
    at = Vector2Subtract(at, Vector2Scale(t, align == 1 ? all / 2 : align == 2 ? all : 0));
    eachPiece(s, h, width, [&](const std::string& piece, int sign, float x) {
        if (sign < 0) { p.text(piece, Vector2Add(at, Vector2Scale(t, x)), h, angle, 0, c); return; }
        const float w = h * 0.8f, top = h * 0.72f;
        auto q = [&](float px, float py) { return Vector2Add(at, Vector2Add(Vector2Scale(t, x + h * 0.06f + px), Vector2Scale(up, py))); };
        if (sign == 0) {
            p.polyline({q(0, top), q(w, top)}, kThin, 0, c);
            p.polyline({q(w / 2, top), q(w / 2, 0)}, kThin, 0, c);
            p.fill({q(w / 2, 0), q(w * 0.76f, top * 0.5f), q(w * 0.24f, top * 0.5f)}, c);
        } else if (sign == 1) p.polyline({q(0, top), q(0, 0), q(w, 0), q(w, top)}, kThin, 0, c);
        else p.polyline({q(0, top), q(w / 2, 0), q(w, top)}, kThin, 0, c);
    });
}

void paintSheet(Painter& p, const Scene& sc, const Highlight& hl) {
    const DrawingSheet& sheet = *sc.sheet;
    const Layout& l = sc.l;
    const std::vector<ViewGeom>& g = sc.model->views;
    const Measure width = [&](const std::string& s, float h) { return p.textWidth(s, h); };
    auto ink = [&](Pick::Kind kind, int index, const std::string& key = "") {
        Pick me{kind, index, key};
        return hl.selected == me ? hl.select : hl.hover == me ? hl.hot : kInk;
    };
    auto paintShape = [&](const DimShape& s, Color c) {
        for (const auto& [a, b] : s.lines) p.polyline({a, b}, kThin, 0, c);
        for (const auto& line : s.curves) p.polyline(line, kThin, 0, c);
        for (const auto& line : s.chain) p.polyline(line, 0.18f, 2, c);
        for (const auto& ar : s.arrows) p.fill(ar, c);
        for (const SheetText& t : s.texts) writeText(p, t.s, t.at, t.h, t.angle, t.align, c);
    };
    // A small table: header, then rows
    auto table = [&](const Table& t, const float* col, int cols, const std::vector<std::vector<std::string>>& rows, Color c) {
        for (int i = -t.blocks(); i < t.rows; i++) {
            Rectangle row = t.row(i);
            const float h = i < 0 ? 2.5f : 3;
            float x = row.x;
            p.layer(4);
            p.polyline({{row.x, row.y}, {row.x + row.width, row.y}, {row.x + row.width, row.y + row.height}, {row.x, row.y + row.height}, {row.x, row.y}}, i < 0 ? kThick : kThin, 0, kInk);
            for (int k = 0; k < cols; k++) {
                p.layer(5);
                std::string cell = fitText(p, rows[std::max(i, -1) + 1][k], h, col[k] - 2.5f);
                if (!cell.empty()) writeText(p, cell, {x + 1.5f, row.y + row.height / 2 + h * 0.36f}, h, 0, 0, c);
                x += col[k];
                p.layer(4);
                if (k + 1 < cols) p.polyline({{x, row.y}, {x, row.y + row.height}}, kThin, 0, kInk);
            }
        }
    };
    for (int k = 0; k < (int)sheet.pictures.size(); k++) {
        const DrawingPicture& pic = sheet.pictures[k];
        const Rectangle r = {pic.pos.x, pic.pos.y, pic.width, pic.width * pic.ratio};
        auto shade = pictureShade(pic);
        if (shade) p.image(*shade, r);
        const Color c = ink(Pick::Picture, k);
        p.layer(4);
        if (pic.frame || !shade || !p.hasImages() || c.r != kInk.r || c.g != kInk.g || c.b != kInk.b)
            p.polyline({{r.x, r.y}, {r.x + r.width, r.y}, {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}, {r.x, r.y}}, kThin, 0, c);
    }
    // Frame and centring marks
    p.layer(4);
    Rectangle fr = l.frame;
    p.polyline({{fr.x, fr.y}, {fr.x + fr.width, fr.y}, {fr.x + fr.width, fr.y + fr.height}, {fr.x, fr.y + fr.height}, {fr.x, fr.y}}, 0.7f, 0, kInk);
    float cx = l.paper.x / 2, cy = l.paper.y / 2;
    p.polyline({{cx, 0}, {cx, fr.y + 5}}, 0.7f, 0, kInk);
    bool underTitle = cx > l.titleBlock.x;  // the title block covers the bottom middle: stop at the frame
    p.polyline({{cx, l.paper.y}, {cx, fr.y + fr.height - (underTitle ? 0 : 5)}}, 0.7f, 0, kInk);
    p.polyline({{5, cy}, {fr.x + 5, cy}}, 0.7f, 0, kInk);
    bool besideParts = l.partsCount && CheckCollisionPointRec({fr.x + fr.width - 2, cy}, l.parts);
    p.polyline({{l.paper.x, cy}, {fr.x + fr.width - (besideParts ? 0 : 5), cy}}, 0.7f, 0, kInk);

    if (sheet.zones) {  // fields of 50 mm counted from the middle (ISO 5457): "look at C4"
        const float in = 5;
        p.polyline({{fr.x - in, fr.y - in}, {fr.x + fr.width + in, fr.y - in}, {fr.x + fr.width + in, fr.y + fr.height + in}, {fr.x - in, fr.y + fr.height + in}, {fr.x - in, fr.y - in}}, kThin, 0, kInk);
        for (int way = 0; way < 2; way++) {
            const float from = way ? fr.y : fr.x, len = way ? fr.height : fr.width, mid = way ? cy : cx;
            std::vector<float> cuts = {from - in};
            for (int k = -20; k <= 20; k++) if (mid + k * 50 > from + 8 && mid + k * 50 < from + len - 8) cuts.push_back(mid + k * 50.0f);
            cuts.push_back(from + len + in);
            char letter = 'A';
            for (size_t k = 0; k + 1 < cuts.size(); k++) {
                std::string name = way ? std::string(1, letter) : std::to_string(k + 1);
                if (way) { letter++; if (letter == 'I' || letter == 'O') letter++; }
                float m = (std::max(cuts[k], from) + std::min(cuts[k + 1], from + len)) / 2;
                for (float side : {(way ? fr.x : fr.y) - in, way ? fr.x + fr.width : fr.y + fr.height}) {
                    if (k && std::fabs(cuts[k] - mid) > 0.1f) {  // (the middle has its own mark)
                        if (way) p.polyline({{side, cuts[k]}, {side + in, cuts[k]}}, kThin, 0, kInk);
                        else p.polyline({{cuts[k], side}, {cuts[k], side + in}}, kThin, 0, kInk);
                    }
                    Vector2 at = way ? Vector2{side + in / 2, m + 0.9f} : Vector2{m, side + in / 2 + 0.9f};
                    p.text(name, at, 2.5f, 0, 1, kInk);
                }
            }
        }
    }

    // Views
    for (int i = 0; i < (int)g.size(); i++) {
        if (!l.has(i)) continue;
        const DrawingView* extra = i >= FirstExtra ? &sheet.views[i - FirstExtra] : nullptr;
        const bool section = inSection(sheet, i);
        const int style = styleOf(sheet, i);
        bool flat = isFlat(sheet, i);
        Color c = kInk;
        float k = l.viewScale(i);
        auto lines = [&](const std::vector<Vector2>& line, float w, int dash) { for (const auto& s : l.trim(i, line)) p.polyline(s, w, dash, c); };
        if (style >= Shaded)
            if (auto picture = shadeView(g[i], 8 * k, sc.colours)) {
                const Vector2 lo = g[i].lo, all = Vector2Subtract(g[i].hi, lo);
                if (!l.broken(i)) p.image(*picture, l.box[i]);
                else for (auto [a, b] : l.pieces(i, g[i].lo, g[i].hi)) {
                    const Vector2 s = l.toSheet(i, {a.x, b.y}), size = Vector2Subtract(b, a);
                    p.image(*picture, {s.x, s.y, size.x * k, size.y * k}, {(a.x - lo.x) / all.x, (g[i].hi.y - b.y) / all.y, size.x / all.x, size.y / all.y});
                }
            }
        if (!g[i].cut.empty()) {
            p.layer(6);
            hatch(p, g[i], i, l, c);
        }
        if (style == WithHidden || style == ShadedHidden) {
            p.layer(1);
            for (const auto& line : g[i].hidden) lines(line, kThin, 1);
        }
        p.layer(0);
        for (const auto& line : g[i].visible) lines(line, kThick, 0);
        for (const auto& line : g[i].thin) lines(line, kThin, 0);
        if (l.broken(i))
            for (const Cutout& cut : l.cuts[i])
                for (const auto& line : breakLines(l, i, cut)) p.polyline(line, kThin, 0, ink(Pick::Break, cut.index));
        if (sheet.axes && flat) {
            p.layer(2);
            for (const ViewGeom::Axis& x : g[i].axisLines) {
                if (!x.seen && style != WithHidden && style != ShadedHidden) continue;
                const float len = Vector2Distance(x.a, x.b);
                if (len * k < 1) continue;
                const Vector2 past = Vector2Scale(Vector2Subtract(x.b, x.a), 2.5f / k / len);
                lines({Vector2Subtract(x.a, past), Vector2Add(x.b, past)}, 0.18f, 2);
            }
        }
        if (sheet.centreLines && flat) {
            p.layer(2);
            for (const Circle& ci : g[i].circles) {
                if (ci.hidden && (section || (style != WithHidden && style != ShadedHidden))) continue;
                if (l.gone(i, ci.c)) continue;
                Vector2 m = l.toSheet(i, ci.c);
                float r = ci.r * k + 2.5f;
                if (ci.r * k < 0.75f) continue;  // too small for a cross
                p.polyline({{m.x - r, m.y}, {m.x + r, m.y}}, 0.18f, 2, c);
                p.polyline({{m.x, m.y - r}, {m.x, m.y + r}}, 0.18f, 2, c);
            }
        }
        int bendNo = 0;
        for (const BendMark& b : g[i].bends) {  // where to bend, and which way
            bendNo++;
            p.layer(2);
            lines({b.a, b.b}, 0.18f, 2);
            const Vector2 at = Vector2Scale(Vector2Add(b.a, b.b), 0.5f);
            if (l.gone(i, at)) continue;
            const Vector2 from = l.toSheet(i, b.a), to = l.toSheet(i, b.b);
            Vector2 t = Vector2Normalize(Vector2Subtract(to, from));
            if (t.x < -1e-3f || (std::fabs(t.x) <= 1e-3f && t.y > 0)) t = Vector2Negate(t);  // to be read from below or from the right
            p.layer(5);
            p.text(sheet.bendView == i ? std::to_string(bendNo) : b.note, Vector2Add(l.toSheet(i, at), Vector2{t.y, -t.x}), sheet.bendView == i ? 3.5f : 2.5f, std::atan2(t.y, t.x) * RAD2DEG, 1, c);
        }
        p.layer(5);
        float middle = l.box[i].x + l.box[i].width / 2;
        if (i == Iso)
            p.text(l.isoScale != l.scale ? "ISOMETRIC  " + scaleText(l.isoScale) : std::string("ISOMETRIC"), {middle, l.box[i].y + l.box[i].height + 6}, 2.5f, 0, 1, kInk);
        if (extra && extra->kind >= 2 && std::fabs(k - l.scale) > 1e-5f)
            p.text("SCALE  " + scaleText(k), {middle, l.box[i].y + l.box[i].height + 6}, 2.5f, 0, 1, ink(Pick::View, i));
        if (extra && extra->kind < 2) {  // named above: A-A, or B with its scale
            Color ec = ink(Pick::View, i);
            std::string name = extra->kind == 0 ? extra->letter + "-" + extra->letter : extra->letter;
            if (extra->kind == 1 || k != l.scale) name += "  (" + scaleText(k) + ")";
            p.text(name, {middle, l.box[i].y - 4}, 5, 0, 1, ec);
            if (extra->kind == 1) {
                p.layer(0);
                circleLine(p, l.toSheet(i, g[i].clipC), g[i].clipR * k, kThin, ec);
            }
        }
    }

    // Where the sections are cut and the details taken
    for (int i = 0; i < (int)sheet.views.size(); i++) {
        const DrawingView& v = sheet.views[i];
        CutMark m = cutMark(v, l);
        Color c = ink(Pick::Cut, FirstExtra + i);
        p.layer(2);
        if (v.kind > 1) continue;
        if (v.kind == 0 && !m.line.empty()) p.polyline(m.line, kThin, 2, c);
        p.layer(3);
        if (v.kind == 1 && !m.line.empty()) p.polyline(m.line, kThin, 0, c);
        for (const auto& [a, b] : m.thick) p.polyline({a, b}, 0.7f, 0, c);
        for (const auto& [a, b] : m.shafts) p.polyline({a, b}, kThin, 0, c);
        for (const auto& a : m.arrows) p.fill(a, c);
        for (const SheetText& t : m.letters) p.text(t.s, t.at, t.h, t.angle, t.align, c);
    }

    // Drawn by hand
    for (int k = 0; k < (int)sheet.shapes.size(); k++) {
        static const float widths[4] = {kThick, kThin, kThin, 0.18f};
        static const int styles[4] = {0, 0, 1, 2};
        const DrawingShape& s = sheet.shapes[k];
        const int way = std::clamp(s.line, 0, 3);
        p.layer(8);
        for (const auto& line : shapeLines(s, l)) p.polyline(line, widths[way], styles[way], ink(Pick::Shape, k));
    }

    // Dimensions, signs and notes
    struct Annotation { DimShape s; Color c; int layer; bool gaps; };
    std::vector<Annotation> all;
    for (int k = 0; k < (int)sc.dims.size(); k++) {
        const DrawingDim& d = sc.dims[k];
        if (!l.has(d.view) || !isFlat(sheet, d.view)) continue;
        Color c = k < sc.autoCount ? ink(Pick::AutoDim, k, d.key) : ink(Pick::Dim, k - sc.autoCount);
        if (hl.marksLoose && sc.loose[k] && c.r == kInk.r && c.g == kInk.g && c.b == kInk.b) c = Color{214, 40, 40, 255};
        all.push_back({dimShape(d, l, width), c, 3, d.gaps});
    }
    for (int k = 0; k < (int)sheet.symbols.size(); k++) all.push_back({symbolShape(sheet.symbols[k], l, width), ink(Pick::Symbol, k), 3, false});
    for (int k = 0; k < (int)sheet.notes.size(); k++) all.push_back({noteShape(sheet.notes[k], l, width), ink(Pick::Note, k), 5, sheet.notes[k].gaps});
    if (std::any_of(all.begin(), all.end(), [](const Annotation& a) { return a.gaps; })) {  // of two that both break, the first one does
        std::vector<Annotation> whole = all;
        DimShape balloons;
        for (const Balloon& b : sc.balloons) balloons.lines.push_back({b.centre, b.tip});
        for (size_t i = 0; i < all.size(); i++) {
            if (!all[i].gaps) continue;
            std::vector<const DimShape*> others = {&balloons};
            for (size_t j = 0; j < whole.size(); j++) if (j != i && (!whole[j].gaps || j > i)) others.push_back(&whole[j].s);
            giveWay(all[i].s, others);
        }
    }
    for (const Annotation& a : all) { p.layer(a.layer); paintShape(a.s, a.c); }
    p.layer(2);
    for (int k = 0; k < (int)sheet.marks.size(); k++)
        if (l.has(sheet.marks[k].view)) paintShape(markShape(sheet.marks[k], l, g[sheet.marks[k].view]), ink(Pick::Mark, k));

    // Balloons: a dot on the part, a line, and the item number in a circle
    p.layer(7);
    for (const Balloon& b : sc.balloons) {
        int first = sc.items[b.item].bodies[0];
        Color c = ink(Pick::Balloon, first);
        if (c.r == kInk.r && c.g == kInk.g && c.b == kInk.b) c = ink(Pick::Row, first);
        Vector2 d = Vector2Subtract(b.tip, b.centre);
        float len = Vector2Length(d);
        if (len > kBalloonR) {
            p.polyline({Vector2Add(b.centre, Vector2Scale(d, kBalloonR / len)), b.tip}, kThin, 0, c);
            std::vector<Vector2> dot;
            for (int i = 0; i < 10; i++) dot.push_back({b.tip.x + 0.6f * std::cos(i * PI / 5), b.tip.y + 0.6f * std::sin(i * PI / 5)});
            p.fill(dot, c);
        }
        circleLine(p, b.centre, kBalloonR, 0.35f, c);
        p.text(std::to_string(sc.items[b.item].number), {b.centre.x, b.centre.y + 1.25f}, 3.5f, 0, 1, c);
    }

    // Parts list: header at the bottom, items upwards, more blocks to the left when it gets too tall
    if (l.partsCount) {
        const int rows = std::max(l.partsRows, 1);
        for (int i = 0; i < l.partsCount; i++) {
            auto row = [&](Rectangle r, const std::string cells[4], float h, Color c, float lineW) {
                float x = r.x;
                p.layer(4);
                p.polyline({{r.x, r.y}, {r.x + r.width, r.y}, {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}, {r.x, r.y}}, lineW, 0, kInk);
                for (int k = 0; k < 4; k++) {
                    p.layer(5);
                    std::string t = fitText(p, cells[k], h, kPartsCol[k] - 2.5f);
                    if (!t.empty()) p.text(t, {k < 2 ? x + kPartsCol[k] / 2 : x + 1.5f, r.y + r.height / 2 + h * 0.36f}, h, 0, k < 2 ? 1 : 0, c);
                    x += kPartsCol[k];
                    p.layer(4);
                    if (k < 3) p.polyline({{x, r.y}, {x, r.y + r.height}}, kThin, 0, kInk);
                }
            };
            const PartItem& it = sc.items[i];
            Rectangle r = l.partsRow(i);
            if (i % rows == 0) {
                static const std::string head[4] = {"Item", "Qty", "Part", "Material"};
                row({r.x, r.y + r.height, r.width, r.height}, head, 2.5f, kInk, kThick);
            }
            const std::string cells[4] = {std::to_string(it.number), std::to_string(it.bodies.size()), it.name, it.material};
            Color c = ink(Pick::Row, it.bodies[0]);
            if (c.r == kInk.r && c.g == kInk.g && c.b == kInk.b) c = ink(Pick::Balloon, it.bodies[0]);
            row(r, cells, 3, c, kThin);
        }
    }

    if (sc.holeTable.rows || !sc.holes.empty() || sheet.holeView >= 0) {
        Color c = ink(Pick::Holes, 0);
        if (sc.holeTable.box.width > 0) table(sc.holeTable, sc.holeCols.data(), (int)sc.holeCols.size(), sc.holeCells, c);
        p.layer(5);
        for (const HoleRow& h : sc.holes) {  // the name, just outside the hole
            if (l.gone(sheet.holeView, h.at)) continue;
            Vector2 at = l.toSheet(sheet.holeView, h.at);
            float r = h.d / 2 * l.viewScale(sheet.holeView) * 0.71f + 0.8f;
            p.text(h.tag, {at.x + r, at.y - r}, 3, 0, 0, c);
        }
        if (sc.holeTable.box.width > 0) {  // where X and Y are measured from
            Vector2 o = l.toSheet(sheet.holeView, g[sheet.holeView].lo);
            circleLine(p, o, 1.3f, kThin, c);
        }
    }
    if (sc.bendTable.rows) table(sc.bendTable, kBendCol, 4, sc.bendCells, ink(Pick::Bends, 0));
    if (sc.revTable.rows) {
        std::vector<std::vector<std::string>> rows = {{"Rev", "What changed", "Date", "By"}};
        for (const DrawingRevision& v : sheet.revisions) rows.push_back({v.rev, v.text, v.date, v.by});
        table(sc.revTable, kRevCol, 4, rows, ink(Pick::Revs, 0));
    }

    // Title block (after ISO 7200) in the bottom right corner: 180 x 32 mm, or the big one
    p.layer(4);
    Rectangle tb = l.titleBlock;
    auto box = [&](float x, float y, float w, float h) {
        p.polyline({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x, y}}, x == tb.x && y == tb.y && w == tb.width ? 0.7f : kThin, 0, kInk);
    };
    const Color titleInk = ink(Pick::Title, 0);
    box(tb.x, tb.y, tb.width, tb.height);
    p.layer(5);
    auto cell = [&](float x, float y, float w, float h, const char* label, const std::string& value, float vh) {
        p.layer(4);
        box(x, y, w, h);
        p.layer(5);
        p.text(label, {x + 1.2f, y + 2.6f}, 1.8f, 0, 0, Color{90, 90, 90, 255});
        if (!value.empty()) writeText(p, fitText(p, value, vh, w - 2.5f), {x + 1.5f, y + h - 1.6f}, vh, 0, 0, titleInk);
    };
    float x = tb.x, y = tb.y;
    std::string title = sheet.title.empty() ? sc.title : sheet.title;
    std::string date = sheet.date;
    if (date.empty()) {
        std::time_t now = std::time(nullptr);
        char buf[16];
        std::strftime(buf, sizeof buf, "%Y-%m-%d", std::localtime(&now));
        date = buf;
    }
    const std::string units = std::string(l.units.inch() ? "inches" : "mm") + (l.units.unit == 2 ? " [inches]" : l.units.unit == 3 ? " [mm]" : "");
    const std::string sheetOf = std::to_string(sc.sheetNo) + " / " + std::to_string(sc.sheetCount);
    if (sheet.titleStyle) {
        const float whole = tb.width;
        // row 1: who made it, title, part number
        cell(x, y, 50, 16, sheet.logo.data.empty() || !sheet.company.empty() ? "Company" : "", "", 3);
        if (const auto shade = sheet.logo.data.empty() ? nullptr : pictureShade(sheet.logo)) {
            const float top = y + (sheet.company.empty() ? 1.2f : 3.4f), room = y + (sheet.company.empty() ? 14.8f : 11) - top, high = std::min(room, 47 * sheet.logo.ratio), w = high / sheet.logo.ratio;
            p.image(*shade, {x + 25 - w / 2, top + (room - high) / 2, w, high});
            p.layer(5);
            if (!sheet.company.empty()) writeText(p, fitText(p, sheet.company, 3, 47), {x + 25, y + 14.6f}, 3, 0, 1, titleInk);
        } else if (!sheet.company.empty()) writeText(p, fitText(p, sheet.company, 4, 47), {x + 1.5f, y + 11}, 4, 0, 0, titleInk);
        cell(x + 50, y, 90, 16, "Title", title, 5);
        cell(x + 140, y, 40, 16, "Part number", sheet.partNo, 4);
        y += 16;
        // row 2: what it is made of and how well
        cell(x, y, 60, 10, "Material", sheet.material, 3);
        cell(x + 60, y, 30, 10, "Weight", sheet.weight.empty() ? weightText(sheet, sc.items, sc.model->bodies) : sheet.weight, 3);
        cell(x + 90, y, 45, 10, "Surface, where nothing else is said", "", 3);
        if (!sheet.surface.empty()) {
            p.layer(4);
            p.polyline({{x + 92, y + 6}, {x + 93.4f, y + 8.4f}, {x + 96, y + 3.9f}}, kThin, 0, titleInk);
            p.polyline({{x + 92, y + 6}, {x + 94.8f, y + 6}}, kThin, 0, titleInk);
            p.layer(5);
            writeText(p, fitText(p, sheet.surface, 3, 35), {x + 97.5f, y + 8.4f}, 3, 0, 0, titleInk);
        }
        cell(x + 135, y, 45, 10, "General tolerances", kGeneralTol[std::clamp(sheet.generalTol, 0, 4)], 3);
        y += 10;
        for (size_t i = 0; i < sheet.fields.size(); i++) {  // boxes of one's own, four in a row
            const size_t in = std::min<size_t>(4, sheet.fields.size() - i / 4 * 4);
            cell(x + whole / in * (i % 4), y + 10.0f * (i / 4), whole / in, 10, sheet.fields[i].first.c_str(), sheet.fields[i].second, 3);
        }
        y += 10 * (((int)sheet.fields.size() + 3) / 4);
        // names
        cell(x, y, 45, 10, "Drawn by", sheet.drawnBy, 3);
        cell(x + 45, y, 45, 10, "Checked by", sheet.checkedBy, 3);
        cell(x + 90, y, 45, 10, "Approved by", sheet.approvedBy, 3);
        cell(x + 135, y, 45, 10, "Date", date, 3);
        y += 10;
        cell(x, y, 40, 10, "Projection", "", 3);
        projectionSymbol(p, {x + 17, y + 5.7f}, sheet.projection == 0);
        p.layer(5);
        p.text(sheet.projection == 0 ? "1st" : "3rd", {x + 32.5f, y + 8.2f}, 2, 0, 0, kInk);
        cell(x + 40, y, 30, 10, "Scale", scaleText(l.scale), 3);
        cell(x + 70, y, 25, 10, "Size", paperName(sheet.paper), 3);
        cell(x + 95, y, 35, 10, "Units", units, 3);
        cell(x + 130, y, 25, 10, "Revision", sheet.revisions.empty() ? "" : sheet.revisions.back().rev, 3);
        cell(x + 155, y, 25, 10, "Sheet", sheetOf, 3);
        return;
    }
    // row 1: title (wide), part number
    cell(x, y, 120, 13, "Title", title, 5);
    cell(x + 120, y, 60, 13, "Part number", sheet.partNo, 3.5f);
    // row 2: material, drawn by, date, scale
    cell(x, y + 13, 60, 10, "Material", sheet.material, 3);
    cell(x + 60, y + 13, 45, 10, "Drawn by", sheet.drawnBy, 3);
    cell(x + 105, y + 13, 40, 10, "Date", date, 3);
    cell(x + 145, y + 13, 35, 10, "Scale", scaleText(l.scale), 3);
    // row 3: projection, paper, sheet, made with
    cell(x, y + 23, 40, 9, "Projection", "", 3);
    projectionSymbol(p, {x + 17, y + 23 + 5.2f}, sheet.projection == 0);
    p.layer(5);
    p.text(sheet.projection == 0 ? "1st" : "3rd", {x + 32.5f, y + 23 + 7.4f}, 2, 0, 0, kInk);
    cell(x + 40, y + 23, 25, 9, "Size", paperName(sheet.paper), 3);
    cell(x + 65, y + 23, 25, 9, "Sheet", sheetOf, 3);
    cell(x + 90, y + 23, 90, 9, (std::string("Units: ") + units + (sheet.generalTol ? ".  General tolerances" : "")).c_str(), kGeneralTol[std::clamp(sheet.generalTol, 0, 4)], 3);
    p.text("ParametricCAD", {x + 178, y + 23 + 7.2f}, 2.5f, 0, 2 /*right*/, Color{90, 90, 90, 255});
}

// ---------------------------------------------------------------------------
// PDF
// ---------------------------------------------------------------------------
static const short kHelv[95] = {
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278,  // space .. /
    556, 556, 556, 556, 556, 556, 556, 556, 556, 556,                                // 0..9
    278, 278, 584, 584, 584, 556, 1015,                                              // : .. @
    667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667,  // A..P
    778, 722, 667, 611, 722, 667, 944, 667, 667, 611,                                // Q..Z
    278, 278, 278, 469, 556, 333,                                                    // [ .. `
    556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500, 222, 833, 556, 556, 556,  // a..p
    556, 333, 500, 278, 556, 500, 722, 500, 500, 500,                                // q..z
    334, 260, 334, 584};                                                             // { | } ~

// UTF-8 to Latin-1 / WinAnsi bytes (letters outside become '?')
static std::string toLatin1(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        unsigned cp = c;
        int len = 1;
        if (c >= 0xF0) { len = 4; cp = 0x3F; }
        else if (c >= 0xE0) { len = 3; cp = 0x3F; }
        else if (c >= 0xC0 && i + 1 < s.size()) { len = 2; cp = ((c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F); }
        else if (c >= 0x80) cp = 0x3F;
        out.push_back((char)(cp < 256 ? cp : '?'));
        i += len;
    }
    return out;
}

// zlib wrapping (header, check sum) round raylib's raw deflate: what PDF calls FlateDecode
std::string deflated(const std::vector<unsigned char>& raw) {
    int size = 0;
    unsigned char* d = CompressData(raw.data(), (int)raw.size(), &size);
    std::string out = "\x78\x01";
    if (d) out.append((const char*)d, size);
    MemFree(d);
    unsigned a = 1, b = 0;
    for (unsigned char c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (unsigned v : {b >> 8, b, a >> 8, a}) out.push_back((char)(v & 255));
    return out;
}

float helveticaWidth(const std::string& s, float h) {
    float w = 0;
    for (unsigned char c : toLatin1(s)) {
        if (c >= 32 && c < 127) w += kHelv[c - 32];
        else if (c == 0xD7 || c == 0xB1) w += 584;   // × ±
        else if (c == 0xD8 || c == 0xC6) w += 778 + (c == 0xC6 ? 222 : 0);
        else if (c == 0xB0) w += 400;
        else if (c == 0xE6) w += 889;
        else if (c == 0xF8) w += 611;
        else w += 556;
    }
    return w * h / 1000;
}

namespace {

class PdfPainter : public Painter {
public:
    explicit PdfPainter(float paperH) : m_h(paperH) {}
    std::ostringstream out;

    void polyline(const std::vector<Vector2>& pts, float width, int style, Color c) override {
        if (pts.size() < 2) return;
        colour(c, false);
        out << pt(width) << " w ";
        out << "[] 0 d ";
        if (style != 0) {  // the same dashes as on the screen: PDF's own pattern makes a small circle a "C"
            dashes(pts, style, [&](Vector2 p, Vector2 q) { out << X(p.x) << " " << Y(p.y) << " m " << X(q.x) << " " << Y(q.y) << " l "; });
            out << "S\n";
            return;
        }
        out << X(pts[0].x) << " " << Y(pts[0].y) << " m";
        for (size_t i = 1; i < pts.size(); i++) out << " " << X(pts[i].x) << " " << Y(pts[i].y) << " l";
        out << " S\n";
    }
    void fill(const std::vector<Vector2>& pts, Color c) override {
        if (pts.size() < 3) return;
        colour(c, true);
        out << X(pts[0].x) << " " << Y(pts[0].y) << " m";
        for (size_t i = 1; i < pts.size(); i++) out << " " << X(pts[i].x) << " " << Y(pts[i].y) << " l";
        out << " h f\n";
    }
    void text(const std::string& s, Vector2 at, float h, float angleDeg, int align, Color c) override {
        std::string l1 = toLatin1(s);
        float w = helveticaWidth(s, h);
        float a = -angleDeg * DEG2RAD;  // PDF y goes up
        float shift = align == 1 ? w / 2 : align == 2 ? w : 0;
        Vector2 o = {at.x - shift * std::cos(-a), at.y - shift * std::sin(-a)};
        colour(c, true);
        std::string esc;
        for (char ch : l1) {
            if (ch == '(' || ch == ')' || ch == '\\') esc.push_back('\\');
            esc.push_back(ch);
        }
        out << "BT /F1 " << pt(h) << " Tf " << std::cos(a) << " " << std::sin(a) << " " << -std::sin(a) << " " << std::cos(a) << " "
            << X(o.x) << " " << Y(o.y) << " Tm (" << esc << ") Tj ET\n";
    }
    float textWidth(const std::string& s, float h) override { return helveticaWidth(s, h); }
    void image(const Shade& s, Rectangle r, Rectangle part) override {
        auto [it, fresh] = m_known.emplace(s.id, pictures.size());  // a picture used twice is in the file once
        const float w = r.width / part.width, h = r.height / part.height, x = r.x - part.x * w, y = r.y - part.y * h;
        out << "q ";
        if (part.width < 1 || part.height < 1) out << X(r.x) << " " << Y(r.y + r.height) << " " << pt(r.width) << " " << pt(r.height) << " re W n ";
        out << pt(w) << " 0 0 " << pt(h) << " " << X(x) << " " << Y(y + h) << " cm /P" << it->second << " Do Q\n";
        if (!fresh) return;
        std::vector<unsigned char> raw;
        raw.reserve((size_t)s.w * s.h * 3);
        for (size_t i = 0; i < s.rgba.size(); i += 4)  // on white paper
            for (int k = 0; k < 3; k++) raw.push_back((unsigned char)(255 - (255 - s.rgba[i + k]) * s.rgba[i + 3] / 255));
        pictures.push_back("<< /Type /XObject /Subtype /Image /Width " + std::to_string(s.w) + " /Height " + std::to_string(s.h) +
                           " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length ");
        std::string data = deflated(raw);
        pictures.back() += std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
    }
    std::vector<std::string> pictures;

private:
    std::map<uint64_t, size_t> m_known;
    float m_h;
    static float pt(float mm) { return mm * 72.0f / 25.4f; }
    float X(float x) const { return pt(x); }
    float Y(float y) const { return pt(m_h - y); }
    void colour(Color c, bool fillC) {
        out << c.r / 255.0f << " " << c.g / 255.0f << " " << c.b / 255.0f << (fillC ? " rg " : " RG ");
    }
};

}  // namespace

static std::string pdfText(const std::string& s) {
    std::string esc;
    for (char ch : toLatin1(s)) {
        if (ch == '(' || ch == ')' || ch == '\\') esc.push_back('\\');
        esc.push_back(ch);
    }
    return esc;
}

static std::string writeFile(const std::string& path, const std::string& data) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return "Could not write " + path;
    f.write(data.data(), (std::streamsize)data.size());
    return f ? "" : "Could not write " + path;
}

std::string writePdf(const std::string& path, const std::vector<Scene>& sheets) {
    if (sheets.empty()) return "There is no sheet to write";
    std::string pdf = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::vector<size_t> offs;
    auto obj = [&](const std::string& body) {
        offs.push_back(pdf.size());
        pdf += std::to_string(offs.size()) + " 0 obj\n" + body + "\nendobj\n";
        return (int)offs.size();
    };
    // Objects 1-4 are the same in every file; then come the pages, each with its pictures and lines before it.
    struct Page { std::vector<std::string> pictures; std::string content; Vector2 size; int id = 0; };
    std::vector<Page> pages;
    int next = 5;
    std::string kids;
    for (const Scene& sc : sheets) {
        PdfPainter p(sc.l.paper.y);
        p.out.setf(std::ios::fixed);
        p.out.precision(3);
        p.out << "1 J 1 j\n";
        paintSheet(p, sc);
        Page g{std::move(p.pictures), p.out.str(), {sc.l.paper.x * 72 / 25.4f, sc.l.paper.y * 72 / 25.4f}, 0};
        next += (int)g.pictures.size() + 1;
        g.id = next++;
        kids += (kids.empty() ? "" : " ") + std::to_string(g.id) + " 0 R";
        pages.push_back(std::move(g));
    }
    const Scene& first = sheets[0];
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    obj("<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages.size()) + " >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    obj("<< /Title (" + pdfText(first.sheet->title.empty() ? first.title : first.sheet->title) + ") /Producer (ParametricCAD) >>");
    for (const Page& g : pages) {
        std::string pictures;
        for (size_t i = 0; i < g.pictures.size(); i++) pictures += " /P" + std::to_string(i) + " " + std::to_string(obj(g.pictures[i])) + " 0 R";
        int content = obj("<< /Length " + std::to_string(g.content.size()) + " >>\nstream\n" + g.content + "endstream");
        char box[64];
        std::snprintf(box, sizeof box, "[0 0 %.2f %.2f]", g.size.x, g.size.y);
        obj("<< /Type /Page /Parent 2 0 R /MediaBox " + std::string(box) + " /Resources << /Font << /F1 3 0 R >>" +
            (pictures.empty() ? "" : " /XObject <<" + pictures + " >>") + " >> /Contents " + std::to_string(content) + " 0 R >>");
    }
    size_t xref = pdf.size();
    pdf += "xref\n0 " + std::to_string(offs.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t o : offs) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", o);
        pdf += buf;
    }
    pdf += "trailer\n<< /Size " + std::to_string(offs.size() + 1) + " /Root 1 0 R /Info 4 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return writeFile(path, pdf);
}

std::string writeCsv(const std::string& path, const Scene& sc) {
    std::string out = "\xEF\xBB\xBF";  // so Excel reads letters outside a-z right
    auto line = [&](const std::vector<std::string>& cells) {
        for (size_t i = 0; i < cells.size(); i++) {
            std::string c;
            for (char ch : cells[i]) { if (ch == '"') c += '"'; c += ch; }
            out += (i ? ",\"" : "\"") + c + "\"";
        }
        out += "\r\n";
    };
    auto gap = [&] { if (out.size() > 3) out += "\r\n"; };
    if (sc.sheet->partsList) {
        line({"Item", "Qty", "Part", "Material"});
        for (const PartItem& it : sc.items) line({std::to_string(it.number), std::to_string(it.bodies.size()), it.name, it.material});
    }
    if (!sc.holes.empty()) {
        gap();
        for (size_t i = 0; i < sc.allHoles.size(); i++) {
            std::vector<std::string> cells = sc.allHoles[i];
            for (std::string& c : cells) c = plainSigns(c);
            // the diameter as a number of its own, to sort by and count with
            std::string d = "Diameter";
            if (i) for (const HoleRow& h : sc.holes) if (h.tag == cells[0]) { d = lengthText(h.d, sc.l.units, false); break; }
            if (sc.sheet->holeNotes) cells.insert(cells.end() - 1, d);
            else cells.back() = d;
            line(cells);
        }
    }
    if (sc.bendTable.rows) {
        gap();
        for (const std::vector<std::string>& cells : sc.bendCells) line(cells);
    }
    if (!sc.sheet->revisions.empty()) {
        gap();
        line({"Rev", "What changed", "Date", "By"});
        for (const DrawingRevision& v : sc.sheet->revisions) line({v.rev, v.text, v.date, v.by});
    }
    if (out.size() <= 3) return "There is no table on this sheet: add a parts list, a hole table or a revision table first";
    return writeFile(path, out);
}

// ---------------------------------------------------------------------------
// DXF (R12, paper size in mm, layers with line types for hidden and centre lines)
// ---------------------------------------------------------------------------
namespace {

class DxfPainter : public Painter {
public:
    explicit DxfPainter(float paperH) : m_h(paperH) {}
    std::ostringstream ents;
    void layer(int l) override { m_layer = l; }
    bool hasImages() const override { return false; }  // R12 has none: a frame stands where a picture is

    void polyline(const std::vector<Vector2>& line, float, int style, Color) override {
        // the line type comes from the layer, so hidden / centre lines stay real dashed lines in CAD
        const char* lay = style == 1 ? "HIDDEN" : style == 2 ? "CENTER" : layerName();
        std::vector<Vector2> pts;
        for (Vector2 p : line) pts.push_back({p.x, m_h - p.y});
        const int n = (int)pts.size();
        if (n > 5 && Vector2Distance(pts.front(), pts.back()) < 1e-3f) {  // closed: start after its longest piece, never inside a round corner
            int from = 0;
            for (int i = 1; i + 1 < n; i++) if (Vector2Distance(pts[i], pts[i + 1]) > Vector2Distance(pts[from], pts[from + 1]) * 1.001f) from = i;
            pts.pop_back();
            std::rotate(pts.begin(), pts.begin() + (from + 1) % (n - 1), pts.end());
            pts.push_back(pts.front());
        }
        for (int i = 0; i + 1 < n;) {
            Vector2 c{};
            float r = 0, sweep = 0;
            const int end = roundUntil(pts, i, c, r, sweep);
            if (end > i) {
                const bool whole = std::fabs(sweep) > 2 * PI - 0.01f;
                g(0, whole ? "CIRCLE" : "ARC"); g(8, lay);
                g(10, c.x); g(20, c.y); g(30, 0.0f); g(40, r);
                if (!whole) {  // counterclockwise, in degrees
                    auto angle = [&](Vector2 p) { const float a = std::atan2(p.y - c.y, p.x - c.x) * RAD2DEG; return a < 0 ? a + 360 : a; };
                    g(50, angle(pts[sweep > 0 ? i : end]));
                    g(51, angle(pts[sweep > 0 ? end : i]));
                }
                i = end;
                continue;
            }
            g(0, "LINE"); g(8, lay);
            g(10, pts[i].x); g(20, pts[i].y); g(30, 0.0f);
            g(11, pts[i + 1].x); g(21, pts[i + 1].y); g(31, 0.0f);
            i++;
        }
    }
    void fill(const std::vector<Vector2>& pts, Color) override {
        if (pts.size() < 3) return;
        for (size_t i = 1; i + 1 < pts.size(); i++) {
            g(0, "SOLID"); g(8, layerName());
            Vector2 q[4] = {pts[0], pts[i], pts[i + 1], pts[i + 1]};
            for (int k = 0; k < 4; k++) { g(10 + k, q[k].x); g(20 + k, m_h - q[k].y); g(30 + k, 0.0f); }
        }
    }
    void text(const std::string& s, Vector2 at, float h, float angleDeg, int align, Color) override {
        std::string t;
        for (unsigned char c : toLatin1(s)) {
            if (c == 0xD8) t += "%%c";
            else if (c == 0xB0) t += "%%d";
            else if (c == 0xB1) t += "%%p";
            else t.push_back((char)c);
        }
        g(0, "TEXT"); g(8, layerName());
        g(10, at.x); g(20, m_h - at.y); g(30, 0.0f);
        g(40, h * 0.72f);  // DXF text height is the height of capital letters
        g(1, t);
        if (std::fabs(angleDeg) > 1e-3f) g(50, -angleDeg);
        if (align) {
            g(72, align);
            g(11, at.x); g(21, m_h - at.y); g(31, 0.0f);
        }
    }
    float textWidth(const std::string& s, float h) override { return helveticaWidth(s, h); }

    void g(int code, const std::string& v) { ents << code << "\n" << v << "\n"; }
    void g(int code, const char* v) { ents << code << "\n" << v << "\n"; }
    void g(int code, int v) { ents << code << "\n" << v << "\n"; }
    void g(int code, float v) { ents << code << "\n" << v << "\n"; }

private:
    float m_h;
    int   m_layer = 0;
    // Round edges come as many short lines. How far the ones from i on lie on one circle (i = they don't), with small
    // even steps: a drawn polygon must stay a polygon.
    static int roundUntil(const std::vector<Vector2>& pts, int i, Vector2& c, float& r, float& sweep) {
        const int n = (int)pts.size();
        if (i + 5 >= n || !circleThrough(pts[i], pts[i + 2], pts[i + 4], c, r) || r > 5000) return i;
        const float step = Vector2Distance(pts[i + 1], pts[i + 2]), tol = 0.003f + r * 5e-4f;
        int end = i;
        sweep = 0;
        for (int k = i; k + 1 < n && std::fabs(sweep) < 2 * PI - 0.01f; k++) {
            if (std::fabs(Vector2Distance(pts[k], c) - r) > tol || std::fabs(Vector2Distance(pts[k + 1], c) - r) > tol) break;
            if (Vector2Distance(pts[k], pts[k + 1]) > step * 1.6f) break;
            const Vector2 a = Vector2Subtract(pts[k], c), b = Vector2Subtract(pts[k + 1], c);
            const float turn = std::atan2(a.x * b.y - a.y * b.x, Vector2DotProduct(a, b));
            if (std::fabs(turn) > 0.4f || (end > i && (turn > 0) != (sweep > 0))) break;
            sweep += turn;
            end = k + 1;
        }
        if (end - i < 5 || std::fabs(sweep) < 0.3f) return i;
        // once more with points far apart: the first ones alone give a rough middle
        Vector2 fine;
        float fr;
        const int third = (end - i) / 3;
        if (!circleThrough(pts[i], pts[i + third], pts[i + 2 * third], fine, fr)) return i;
        for (int k = i; k <= end; k++)
            if (std::fabs(Vector2Distance(pts[k], fine) - fr) > tol) return i;
        c = fine;
        r = fr;
        return end;
    }
    const char* layerName() const {
        static const char* n[9] = {"VISIBLE", "HIDDEN", "CENTER", "DIMENSIONS", "FRAME", "TEXT", "HATCH", "BALLOONS", "SKETCH"};
        return n[std::clamp(m_layer, 0, 8)];
    }
};

}  // namespace

std::string writeDxf(const std::string& path, const Scene& sc) {
    const Layout& l = sc.l;
    DxfPainter p(l.paper.y);
    p.ents.setf(std::ios::fixed);
    p.ents.precision(4);
    paintSheet(p, sc);

    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(4);
    auto gr = [&](int code, const std::string& v) { o << code << "\n" << v << "\n"; };
    gr(0, "SECTION"); gr(2, "HEADER");
    gr(9, "$ACADVER"); gr(1, "AC1009");
    gr(9, "$DWGCODEPAGE"); gr(3, "ANSI_1252");
    gr(9, "$LTSCALE"); gr(40, "1.0");
    gr(9, "$EXTMIN"); gr(10, "0.0"); gr(20, "0.0");
    gr(9, "$EXTMAX"); gr(10, std::to_string(l.paper.x)); gr(20, std::to_string(l.paper.y));
    gr(0, "ENDSEC");
    gr(0, "SECTION"); gr(2, "TABLES");
    gr(0, "TABLE"); gr(2, "LTYPE"); gr(70, "3");
    auto ltype = [&](const char* name, const char* desc, const std::vector<float>& pat) {
        float total = 0;
        for (float x : pat) total += std::fabs(x);
        gr(0, "LTYPE"); gr(2, name); gr(70, "0"); gr(3, desc); gr(72, "65");
        gr(73, std::to_string(pat.size())); gr(40, std::to_string(total));
        for (float x : pat) gr(49, std::to_string(x));
    };
    ltype("CONTINUOUS", "Solid line", {});
    ltype("HIDDEN", "Hidden __ __ __", {3.0f, -1.5f});
    ltype("CENTER", "Center ____ _ ____", {10.0f, -1.5f, 1.2f, -1.5f});
    gr(0, "ENDTAB");
    gr(0, "TABLE"); gr(2, "LAYER"); gr(70, "9");
    auto layer = [&](const char* name, int colour, const char* lt) {
        gr(0, "LAYER"); gr(2, name); gr(70, "0"); gr(62, std::to_string(colour)); gr(6, lt);
    };
    layer("VISIBLE", 7, "CONTINUOUS");
    layer("HIDDEN", 8, "HIDDEN");
    layer("CENTER", 1, "CENTER");
    layer("DIMENSIONS", 3, "CONTINUOUS");
    layer("FRAME", 7, "CONTINUOUS");
    layer("TEXT", 7, "CONTINUOUS");
    layer("HATCH", 9, "CONTINUOUS");
    layer("BALLOONS", 5, "CONTINUOUS");
    layer("SKETCH", 7, "CONTINUOUS");
    gr(0, "ENDTAB");
    gr(0, "ENDSEC");
    gr(0, "SECTION"); gr(2, "ENTITIES");
    o << p.ents.str();
    gr(0, "ENDSEC");
    gr(0, "EOF");

    return writeFile(path, o.str());
}

}  // namespace dwg
