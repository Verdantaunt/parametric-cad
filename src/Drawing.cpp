#include "Drawing.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace dwg {

const float kScales[] = {10, 5, 2, 1, 0.5f, 0.2f, 0.1f, 0.05f, 0.02f, 0.01f};
const int   kScaleCount = sizeof(kScales) / sizeof(kScales[0]);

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
    static const char* n[3] = {"A4", "A3", "A2"};
    return n[std::clamp(paper, 0, 2)];
}

Vector2 paperSize(int paper) {
    static const Vector2 s[3] = {{297, 210}, {420, 297}, {594, 420}};
    return s[std::clamp(paper, 0, 2)];
}

void viewAxes(int view, Vector3& u, Vector3& v, Vector3& dir) {
    // The same directions as the 3D view's Front / Top / Right buttons (Y is up).
    switch (view) {
    case Front: u = {1, 0, 0};  v = {0, 1, 0};  dir = {0, 0, -1}; return;
    case Top:   u = {1, 0, 0};  v = {0, 0, -1}; dir = {0, -1, 0}; return;
    case Side:  u = {0, 0, -1}; v = {0, 1, 0};  dir = {-1, 0, 0}; return;
    default: {
        // True isometric, seen from the front right, above
        float yaw = 45 * DEG2RAD, pitch = std::asin(1 / std::sqrt(3.0f));
        Vector3 pos = {std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
        dir = Vector3Negate(pos);
        u = Vector3Normalize(Vector3CrossProduct(dir, {0, 1, 0}));
        v = Vector3CrossProduct(u, dir);
        return;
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

    // Is something nearer than `depth` at point p?
    bool covered(Vector2 p, float depth, float eps) const {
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

// Join segments that share ends into polylines.
std::vector<std::vector<Vector2>> chain(const std::vector<std::pair<Vector2, Vector2>>& segs, float tol) {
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
        if (d.x < -1e-7f || (std::fabs(d.x) <= 1e-7f && d.y < 0)) d = Vector2Negate(d);  // one way along each line
        float ang = std::atan2(d.y, d.x);
        float off = d.x * a.y - d.y * a.x;  // distance of the line from the origin
        auto key = std::make_pair((int64_t)std::llround(ang / 2e-4f), (int64_t)std::llround(off / tol));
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

}  // namespace

ViewGeom projectView(const std::vector<Triangle3>& tris, int view) {
    ViewGeom g;
    if (tris.empty()) return g;
    Vector3 u, v, dir;
    viewAxes(view, u, v, dir);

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
        for (int k = 0; k < 3; k++) {
            int a = c[k], b = c[(k + 1) % 3];
            if (a == b) continue;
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
    struct Edge3 { Vector3 a, b; };
    std::vector<Edge3> shown;
    const float creaseCos = std::cos(25 * DEG2RAD);
    for (const auto& [key, e] : edges) {
        bool show = false;
        if (e.count != 2) show = true;
        else {
            int t0 = e.t[0], t1 = e.t[1];
            Vector3 n0 = normals[t0], n1 = normals[t1];
            if (Vector3LengthSqr(n0) < 0.5f || Vector3LengthSqr(n1) < 0.5f) show = false;
            else if (Vector3DotProduct(n0, n1) < creaseCos) show = true;
            else if ((facing[t0] < 0) != (facing[t1] < 0)) show = true;  // outline of a curved face
        }
        if (show) shown.push_back({verts[e.a], verts[e.b]});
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
    float diag = std::max(Vector2Distance(lo, hi), 1e-3f);
    float step = diag / 400;
    float tiny = diag * 1e-5f;

    // Split every edge into pieces you see and pieces behind the part.
    std::vector<std::pair<Vector2, Vector2>> vis, hid;
    struct Proj { Vector2 a, b; float visibleFrac; };
    std::vector<Proj> projected;
    for (const Edge3& e : shown) {
        Vector2 a{Vector3DotProduct(e.a, u), Vector3DotProduct(e.a, v)};
        Vector2 b{Vector3DotProduct(e.b, u), Vector3DotProduct(e.b, v)};
        float len = Vector2Distance(a, b);
        if (len < tiny) continue;  // seen end-on
        float da = Vector3DotProduct(e.a, dir), db = Vector3DotProduct(e.b, dir);
        int n = std::clamp((int)std::ceil(len / step), 1, 64);
        int seen = 0;
        int runStart = 0;
        bool runVis = true;
        for (int k = 0; k <= n; k++) {
            bool vk = true;
            if (k < n) {
                float t = (k + 0.5f) / n;
                vk = !occ.covered(Vector2Lerp(a, b, t), da + (db - da) * t, eps);
                if (vk) seen++;
            }
            if (k == 0) { runVis = vk; continue; }
            if (k == n || vk != runVis) {
                Vector2 p0 = Vector2Lerp(a, b, (float)runStart / n), p1 = Vector2Lerp(a, b, (float)k / n);
                (runVis ? vis : hid).push_back({p0, p1});
                runStart = k;
                runVis = vk;
            }
        }
        projected.push_back({a, b, (float)seen / n});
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

    float joinTol = std::max(diag * 1e-5f, 1e-4f);
    g.visible = chain(mergeCollinear(vis, joinTol * 10), joinTol);
    g.hidden = chain(mergeCollinear(hid, joinTol * 10), joinTol);

    // Circles: closed loops of edges whose points are all the same distance from their middle.
    {
        auto key = [&](Vector2 p) { return std::make_pair((int64_t)std::llround(p.x / joinTol), (int64_t)std::llround(p.y / joinTol)); };
        // edges that land on top of each other (a hole's top and bottom rim seen from above) count once
        std::vector<std::pair<Vector2, Vector2>> all;
        {
            std::set<std::pair<std::pair<int64_t, int64_t>, std::pair<int64_t, int64_t>>> seenSeg;
            for (const Proj& p : projected) {
                auto ka = key(p.a), kb = key(p.b);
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
        for (const auto& loop : chain(simple, joinTol)) {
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
                if (std::fabs(Vector2Distance(c, loop[i]) - r) > r * 0.02f + 1e-3f) round = false;
            if (!round) continue;
            // seen or hidden: test points around it
            Circle ci{c, r, false};
            float seen = 0;
            for (int i = 0; i < n; i++) {
                auto ka = key(loop[i]), kb = key(loop[i + 1]);
                auto it = fracOf.find({std::min(ka, kb), std::max(ka, kb)});
                if (it != fracOf.end()) seen += it->second;
            }
            ci.hidden = seen * 2 < n;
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
                add(l.front());
                add(l.back());
                for (size_t i = 1; i + 1 < l.size(); i++) {
                    Vector2 d0 = Vector2Normalize(Vector2Subtract(l[i], l[i - 1])), d1 = Vector2Normalize(Vector2Subtract(l[i + 1], l[i]));
                    if (Vector2DotProduct(d0, d1) < 0.9f) add(l[i]);  // a corner, not a point along a curve
                }
            }
        for (const Circle& c : g.circles) add(c.c);
        for (const auto& [k, p] : pts) g.points.push_back(p);
    }
    return g;
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
Layout layoutSheet(const DrawingSheet& sheet, const ViewGeom g[4]) {
    Layout l;
    l.paper = paperSize(sheet.paper);
    l.frame = {20, 10, l.paper.x - 30, l.paper.y - 20};
    l.titleBlock = {l.frame.x + l.frame.width - 180, l.frame.y + l.frame.height - 32, 180, 32};
    for (int i = 0; i < 4; i++) l.shown[i] = !g[i].empty && (i != Iso || sheet.iso);
    if (!l.shown[Front]) return l;

    auto sz = [&](int i) { return l.shown[i] ? Vector2Subtract(g[i].hi, g[i].lo) : Vector2{0, 0}; };
    Vector2 f = sz(Front), t = sz(Top), s = sz(Side), iso = sz(Iso);
    const float gap = 22;  // room for dimensions between views
    Rectangle area = {l.frame.x + 6, l.frame.y + 6, l.frame.width - 12, l.frame.height - 12 - l.titleBlock.height};
    auto pickScale = [&](float fit) {
        for (int i = 0; i < kScaleCount; i++)
            if (kScales[i] <= fit) return kScales[i];
        return kScales[kScaleCount - 1];
    };
    // The flat views decide the scale; the isometric view gets the corner that is left (smaller if it must).
    float colFT = std::max(f.x, t.x), rowFS = std::max(f.y, s.y);
    float fitW = (area.width - 3 * gap) / std::max(colFT + s.x, 1e-3f);
    float fitH = (area.height - 3 * gap) / std::max(rowFS + t.y, 1e-3f);
    float scale = pickScale(std::max(std::min(fitW, fitH), 1e-4f));
    if (sheet.scaleIndex >= 0 && sheet.scaleIndex < kScaleCount) scale = kScales[sheet.scaleIndex];
    l.scale = scale;
    float isoScale = scale;
    if (l.shown[Iso]) {
        float cellW = area.width - 3 * gap - colFT * scale, cellH = area.height - 3 * gap - rowFS * scale;
        float fitIso = std::min(cellW / std::max(iso.x, 1e-3f), cellH / std::max(iso.y, 1e-3f));
        if (fitIso < scale) isoScale = pickScale(std::max(fitIso, 1e-4f));
    }
    l.isoScale = isoScale;

    // Columns and rows: first angle puts the top view below the front and the side (seen from the right)
    // on the left; third angle puts the top view above and the side view on the right.
    bool first = sheet.projection == 0;
    float wFT = colFT * scale, wSI = std::max(s.x * scale, iso.x * isoScale);
    float hFS = rowFS * scale, hTI = std::max(t.y * scale, iso.y * isoScale);
    float totalW = wFT + wSI + gap, totalH = hFS + hTI + gap;
    float x0 = area.x + (area.width - totalW) / 2, y0 = area.y + (area.height - totalH) / 2;
    float colFTx = first ? x0 + wSI + gap + wFT / 2 : x0 + wFT / 2;
    float colSIx = first ? x0 + wSI / 2 : x0 + wFT + gap + wSI / 2;
    float rowFSy = first ? y0 + hFS / 2 : y0 + hTI + gap + hFS / 2;
    float rowTIy = first ? y0 + hFS + gap + hTI / 2 : y0 + hTI / 2;
    Vector2 m0 = sheet.move[0];
    l.centre[Front] = {colFTx + m0.x, rowFSy + m0.y};
    l.centre[Top]   = {colFTx + m0.x, rowTIy + m0.y + sheet.move[1].y};
    l.centre[Side]  = {colSIx + m0.x + sheet.move[2].x, rowFSy + m0.y};
    l.centre[Iso]   = {colSIx + sheet.move[3].x, rowTIy + sheet.move[3].y};
    for (int i = 0; i < 4; i++) {
        l.mid[i] = Vector2Scale(Vector2Add(g[i].lo, g[i].hi), 0.5f);
        Vector2 d = Vector2Scale(sz(i), l.viewScale(i));
        l.box[i] = {l.centre[i].x - d.x / 2, l.centre[i].y - d.y / 2, d.x, d.y};
    }
    return l;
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

std::string dimText(const DrawingDim& d) {
    float value;
    if (d.kind == 3) return d.prefix + "\xC3\x98" + fmtMm(d.b.x * 2) + d.suffix;  // Ø
    if (d.kind == 0) value = std::fabs(d.b.x - d.a.x);
    else if (d.kind == 1) value = std::fabs(d.b.y - d.a.y);
    else value = Vector2Distance(d.a, d.b);
    return d.prefix + fmtMm(value) + d.suffix;
}

std::vector<DrawingDim> autoDimensions(const DrawingSheet& sheet, const ViewGeom g[4]) {
    std::vector<DrawingDim> out;
    bool first = sheet.projection == 0;
    auto linear = [&](int view, int kind, Vector2 a, Vector2 b, float offset) {
        DrawingDim d;
        d.view = view;
        d.kind = kind;
        d.a = a;
        d.b = b;
        d.offset = offset;
        if (std::fabs(kind == 0 ? b.x - a.x : b.y - a.y) > 1e-3f) out.push_back(d);
    };
    // Vertical sizes go on the outside: right in first angle (the side view is on the left), left in third angle.
    auto vertical = [&](int view) {
        const ViewGeom& v = g[view];
        if (first) linear(view, 1, {v.hi.x, v.lo.y}, {v.hi.x, v.hi.y}, -10);
        else linear(view, 1, {v.lo.x, v.lo.y}, {v.lo.x, v.hi.y}, 10);
    };
    if (!g[Front].empty) {
        const ViewGeom& v = g[Front];
        linear(Front, 0, {v.lo.x, v.lo.y}, {v.hi.x, v.lo.y}, 10);  // width, under the front view
        vertical(Front);                                             // height
    }
    if (!g[Top].empty) vertical(Top);  // depth
    // Hole and boss diameters: one per size and view, "3x" when there are more of the same
    for (int view = 0; view < 3; view++) {
        std::vector<std::pair<Circle, int>> sizes;
        for (const Circle& c : g[view].circles) {
            if (c.hidden) continue;
            bool found = false;
            for (auto& [s, n] : sizes)
                if (std::fabs(s.r - c.r) < 0.005f) { n++; found = true; }
            if (!found) sizes.push_back({c, 1});
        }
        // Leaders point away from the middle of the view and end outside it.
        Vector2 mid = Vector2Scale(Vector2Add(g[view].lo, g[view].hi), 0.5f);
        Vector2 half = Vector2Scale(Vector2Subtract(g[view].hi, g[view].lo), 0.5f);
        std::vector<float> used;
        for (auto& [c, n] : sizes) {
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
            out.push_back(d);
        }
    }
    return out;
}

DimShape dimShape(const DrawingDim& d, const Layout& l, float textW) {
    DimShape s;
    s.text = dimText(d);
    const float arrowL = 3, arrowW = 0.6f, textGap = 1.0f;
    auto arrow = [&](Vector2 tip, Vector2 dirIn) {  // dirIn: from the tip back along the line
        Vector2 n = {-dirIn.y, dirIn.x};
        Vector2 back = Vector2Add(tip, Vector2Scale(dirIn, arrowL));
        s.arrows.push_back({tip, Vector2Add(back, Vector2Scale(n, arrowW)), Vector2Subtract(back, Vector2Scale(n, arrowW))});
    };
    if (d.kind == 3) {
        Vector2 c = l.toSheet(d.view, d.a);
        float r = d.b.x * l.scale, len = std::max(d.b.y, 3.0f);
        float a = d.offset * DEG2RAD;
        Vector2 dir = {std::cos(a), std::sin(a)};
        if (d.b.y < 0) {
            // out of the view's box, then 5 mm more
            Rectangle b = l.box[d.view];
            float tx = dir.x > 1e-4f ? (b.x + b.width - c.x) / dir.x : dir.x < -1e-4f ? (b.x - c.x) / dir.x : 1e9f;
            float ty = dir.y > 1e-4f ? (b.y + b.height - c.y) / dir.y : dir.y < -1e-4f ? (b.y - c.y) / dir.y : 1e9f;
            // past the overall size dimensions when it leaves on their side (left / right, under the front view)
            bool dimSide = tx < ty || (d.view == Front && dir.y > 0);
            len = std::max(std::min(tx, ty) - r, 0.0f) + (dimSide ? 17.0f : 5.0f);
        }
        Vector2 onCircle = Vector2Add(c, Vector2Scale(dir, r));
        Vector2 knee = Vector2Add(c, Vector2Scale(dir, r + len));
        float side = dir.x >= 0 ? 1.0f : -1.0f;
        Vector2 end = {knee.x + side * (textW + 2), knee.y};
        s.lines.push_back({onCircle, knee});
        s.lines.push_back({knee, end});
        arrow(onCircle, dir);
        s.textAt = {side > 0 ? knee.x + 1 : end.x + 1, knee.y - textGap};
        s.textAlign = 0;
        s.textAngle = 0;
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
    s.textAt = Vector2Add(mid, Vector2Scale(up, textGap));
    s.textAngle = ang;
    s.textAlign = 1;
    return s;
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
    const float* pat = style == 1 ? hidden : centre;
    int np = style == 1 ? 2 : 4;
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
            if (left <= 1e-6f) { k = (k + 1) % np; left = pat[k]; }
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

void paintSheet(Painter& p, const DrawingSheet& sheet, const Layout& l, const ViewGeom g[4], const std::vector<DrawingDim>& dims,
                const std::string& fileTitle, const Highlight& hl) {
    // Frame and centring marks
    p.layer(4);
    Rectangle fr = l.frame;
    p.polyline({{fr.x, fr.y}, {fr.x + fr.width, fr.y}, {fr.x + fr.width, fr.y + fr.height}, {fr.x, fr.y + fr.height}, {fr.x, fr.y}}, 0.7f, 0, kInk);
    float cx = l.paper.x / 2, cy = l.paper.y / 2;
    p.polyline({{cx, 0}, {cx, fr.y + 5}}, 0.7f, 0, kInk);
    bool underTitle = cx > l.titleBlock.x;  // the title block covers the bottom middle: stop at the frame
    p.polyline({{cx, l.paper.y}, {cx, fr.y + fr.height - (underTitle ? 0 : 5)}}, 0.7f, 0, kInk);
    p.polyline({{5, cy}, {fr.x + 5, cy}}, 0.7f, 0, kInk);
    p.polyline({{l.paper.x, cy}, {fr.x + fr.width - 5, cy}}, 0.7f, 0, kInk);

    // Views
    for (int i = 0; i < 4; i++) {
        if (!l.shown[i]) continue;
        Color c = hl.hoverView == i ? hl.hover : kInk;
        auto sheetLine = [&](const std::vector<Vector2>& line) {
            std::vector<Vector2> s;
            s.reserve(line.size());
            for (Vector2 q : line) s.push_back(l.toSheet(i, q));
            return s;
        };
        if (sheet.hidden && i != Iso) {
            p.layer(1);
            for (const auto& line : g[i].hidden) p.polyline(sheetLine(line), kThin, 1, c);
        }
        p.layer(0);
        for (const auto& line : g[i].visible) p.polyline(sheetLine(line), kThick, 0, c);
        if (sheet.centreLines && i != Iso) {
            p.layer(2);
            for (const Circle& ci : g[i].circles) {
                if (ci.hidden && !sheet.hidden) continue;
                Vector2 m = l.toSheet(i, ci.c);
                float r = ci.r * l.scale + 2.5f;
                if (ci.r * l.scale < 0.75f) continue;  // too small for a cross
                p.polyline({{m.x - r, m.y}, {m.x + r, m.y}}, 0.18f, 2, c);
                p.polyline({{m.x, m.y - r}, {m.x, m.y + r}}, 0.18f, 2, c);
            }
        }
        if (i == Iso) {
            p.layer(5);
            p.text(l.isoScale != l.scale ? "ISOMETRIC  " + scaleText(l.isoScale) : std::string("ISOMETRIC"), {l.box[i].x + l.box[i].width / 2, l.box[i].y + l.box[i].height + 6}, 2.5f, 0, 1, kInk);
        }
    }

    // Dimensions
    p.layer(3);
    for (int k = 0; k < (int)dims.size(); k++) {
        const DrawingDim& d = dims[k];
        if (d.view < 0 || d.view > 2 || !l.shown[d.view]) continue;
        Color c = k == hl.selectedDim ? hl.select : k == hl.hoverDim ? hl.hover : kInk;
        const float th = 3.5f;
        DimShape s = dimShape(d, l, p.textWidth(dimText(d), th));
        for (const auto& [a, b] : s.lines) p.polyline({a, b}, kThin, 0, c);
        for (const auto& ar : s.arrows) p.fill(ar, c);
        p.text(s.text, s.textAt, th, s.textAngle, s.textAlign, c);
    }

    // Title block (after ISO 7200): 180 x 32 mm in the bottom right corner
    p.layer(4);
    Rectangle tb = l.titleBlock;
    auto box = [&](float x, float y, float w, float h) {
        p.polyline({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x, y}}, x == tb.x && y == tb.y && w == tb.width ? 0.7f : kThin, 0, kInk);
    };
    box(tb.x, tb.y, tb.width, tb.height);
    p.layer(5);
    auto cell = [&](float x, float y, float w, float h, const char* label, const std::string& value, float vh) {
        p.layer(4);
        box(x, y, w, h);
        p.layer(5);
        p.text(label, {x + 1.2f, y + 2.6f}, 1.8f, 0, 0, Color{90, 90, 90, 255});
        if (!value.empty()) p.text(value, {x + 1.5f, y + h - 1.6f}, vh, 0, 0, kInk);
    };
    float x = tb.x, y = tb.y;
    std::string title = sheet.title.empty() ? fileTitle : sheet.title;
    std::string date = sheet.date;
    if (date.empty()) {
        std::time_t now = std::time(nullptr);
        char buf[16];
        std::strftime(buf, sizeof buf, "%Y-%m-%d", std::localtime(&now));
        date = buf;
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
    cell(x + 65, y + 23, 25, 9, "Sheet", "1 / 1", 3);
    cell(x + 90, y + 23, 90, 9, "Units: mm", "", 3);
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
        if (style == 1) out << "[" << pt(3) << " " << pt(1.5f) << "] 0 d ";
        else if (style == 2) out << "[" << pt(10) << " " << pt(1.5f) << " " << pt(1.2f) << " " << pt(1.5f) << "] 0 d ";
        else out << "[] 0 d ";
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

private:
    float m_h;
    static float pt(float mm) { return mm * 72.0f / 25.4f; }
    float X(float x) const { return pt(x); }
    float Y(float y) const { return pt(m_h - y); }
    void colour(Color c, bool fillC) {
        out << c.r / 255.0f << " " << c.g / 255.0f << " " << c.b / 255.0f << (fillC ? " rg " : " RG ");
    }
};

}  // namespace

std::string writePdf(const std::string& path, const DrawingSheet& sheet, const Layout& l, const ViewGeom g[4],
                     const std::vector<DrawingDim>& dims, const std::string& fileTitle) {
    PdfPainter p(l.paper.y);
    p.out.setf(std::ios::fixed);
    p.out.precision(3);
    p.out << "1 J 1 j\n";
    paintSheet(p, sheet, l, g, dims, fileTitle);
    std::string content = p.out.str();

    std::ostringstream pdf;
    pdf.setf(std::ios::fixed);
    pdf.precision(2);
    std::vector<size_t> offs;
    pdf << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    auto obj = [&](const std::string& body) {
        offs.push_back((size_t)pdf.tellp());
        pdf << offs.size() << " 0 obj\n" << body << "\nendobj\n";
    };
    float W = l.paper.x * 72 / 25.4f, H = l.paper.y * 72 / 25.4f;
    std::ostringstream page;
    page.setf(std::ios::fixed);
    page.precision(2);
    page << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << W << " " << H << "] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>";
    std::string title = toLatin1(sheet.title.empty() ? fileTitle : sheet.title), esc;
    for (char ch : title) {
        if (ch == '(' || ch == ')' || ch == '\\') esc.push_back('\\');
        esc.push_back(ch);
    }
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    obj("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    obj(page.str());
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    obj("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
    obj("<< /Title (" + esc + ") /Producer (ParametricCAD) >>");
    size_t xref = (size_t)pdf.tellp();
    pdf << "xref\n0 " << offs.size() + 1 << "\n0000000000 65535 f \n";
    for (size_t o : offs) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", o);
        pdf << buf;
    }
    pdf << "trailer\n<< /Size " << offs.size() + 1 << " /Root 1 0 R /Info 6 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";

    std::ofstream f(path, std::ios::binary);
    if (!f) return "Could not write " + path;
    std::string data = pdf.str();
    f.write(data.data(), (std::streamsize)data.size());
    return f ? "" : "Could not write " + path;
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

    void polyline(const std::vector<Vector2>& pts, float, int style, Color) override {
        // the line type comes from the layer, so hidden / centre lines stay real dashed lines in CAD
        const char* lay = style == 1 ? "HIDDEN" : style == 2 ? "CENTER" : layerName();
        for (size_t i = 0; i + 1 < pts.size(); i++) {
            g(0, "LINE"); g(8, lay);
            g(10, pts[i].x); g(20, m_h - pts[i].y); g(30, 0.0f);
            g(11, pts[i + 1].x); g(21, m_h - pts[i + 1].y); g(31, 0.0f);
        }
    }
    void fill(const std::vector<Vector2>& pts, Color) override {
        if (pts.size() < 3) return;
        g(0, "SOLID"); g(8, layerName());
        Vector2 q[4] = {pts[0], pts[1], pts[2], pts.size() > 3 ? pts[3] : pts[2]};
        for (int k = 0; k < 4; k++) { g(10 + k, q[k].x); g(20 + k, m_h - q[k].y); g(30 + k, 0.0f); }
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
    const char* layerName() const {
        static const char* n[6] = {"VISIBLE", "HIDDEN", "CENTER", "DIMENSIONS", "FRAME", "TEXT"};
        return n[std::clamp(m_layer, 0, 5)];
    }
};

}  // namespace

std::string writeDxf(const std::string& path, const DrawingSheet& sheet, const Layout& l, const ViewGeom g[4],
                     const std::vector<DrawingDim>& dims, const std::string& fileTitle) {
    DxfPainter p(l.paper.y);
    p.ents.setf(std::ios::fixed);
    p.ents.precision(4);
    paintSheet(p, sheet, l, g, dims, fileTitle);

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
    gr(0, "TABLE"); gr(2, "LAYER"); gr(70, "6");
    auto layer = [&](const char* name, int colour, const char* lt) {
        gr(0, "LAYER"); gr(2, name); gr(70, "0"); gr(62, std::to_string(colour)); gr(6, lt);
    };
    layer("VISIBLE", 7, "CONTINUOUS");
    layer("HIDDEN", 8, "HIDDEN");
    layer("CENTER", 1, "CENTER");
    layer("DIMENSIONS", 3, "CONTINUOUS");
    layer("FRAME", 7, "CONTINUOUS");
    layer("TEXT", 7, "CONTINUOUS");
    gr(0, "ENDTAB");
    gr(0, "ENDSEC");
    gr(0, "SECTION"); gr(2, "ENTITIES");
    o << p.ents.str();
    gr(0, "ENDSEC");
    gr(0, "EOF");

    std::ofstream f(path, std::ios::binary);
    if (!f) return "Could not write " + path;
    std::string data = o.str();
    f.write(data.data(), (std::streamsize)data.size());
    return f ? "" : "Could not write " + path;
}

}  // namespace dwg
