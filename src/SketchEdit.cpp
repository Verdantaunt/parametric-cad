#include "SketchEdit.h"
#include "Geometry.h"
#include "raymath.h"
#include <manifold/cross_section.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <unordered_map>

namespace {

float cross(Vector2 a, Vector2 b) { return a.x * b.y - a.y * b.x; }

// Where segment p0-p1 crosses q0-q1: fractions t (along p) and u (along q). Touching ends count.
bool segCross(Vector2 p0, Vector2 p1, Vector2 q0, Vector2 q1, float& t, float& u) {
    Vector2 r = Vector2Subtract(p1, p0), s = Vector2Subtract(q1, q0);
    float d = cross(r, s);
    float scale = Vector2Length(r) * Vector2Length(s);
    if (std::fabs(d) < 1e-7f * scale || scale < 1e-12f) return false;  // parallel
    Vector2 qp = Vector2Subtract(q0, p0);
    t = cross(qp, s) / d;
    u = cross(qp, r) / d;
    const float e = 1e-4f;
    if (t < -e || t > 1 + e || u < -e || u > 1 + e) return false;
    t = std::clamp(t, 0.0f, 1.0f);
    u = std::clamp(u, 0.0f, 1.0f);
    return true;
}

// --- Regions -------------------------------------------------------------------------------------

struct RegionCache {
    std::string               key;
    std::vector<SketchRegion> regions;
};
std::unordered_map<int, RegionCache> g_regionCache;

struct Curve {
    Polygon2 pts;  // closed loops repeat their first point at the end
    int      owner;
    bool     open;
};

std::vector<Curve> regionCurves(const Feature& sk) {
    std::vector<Curve> out;
    for (const Shape& s : sk.shapes) {
        if (s.construction || isMultiLoop(s)) continue;
        Polygon2 o = shapeOutline(s);
        if (o.size() < 2) continue;
        bool closed = shapeClosed(s);
        if (closed) o.push_back(o[0]);
        out.push_back({o, s.id, !closed});
    }
    // A circle is many short sides here, and a line that ends on the real circle (a tangent) stops just outside the
    // nearest side: let it end on that side, or the area between them is not closed. Only as far as the side is flat.
    for (Curve& c : out) {
        if (!c.open) continue;
        for (Vector2* end : {&c.pts.front(), &c.pts.back()}) {
            float   nearest = 1e30f;
            Vector2 to = *end;
            for (const Curve& o : out) {
                if (&o == &c) continue;
                const int n = (int)o.pts.size() - 1;
                for (int k = 0; k < n; k++) {
                    const Vector2 a = o.pts[k], b = o.pts[k + 1], ab = Vector2Subtract(b, a);
                    const float   l2 = Vector2DotProduct(ab, ab);
                    if (l2 < 1e-10f) continue;
                    const float t = Vector2DotProduct(Vector2Subtract(*end, a), ab) / l2;
                    if (t < 0 || t > 1) continue;
                    const Vector2 on = Vector2Add(a, Vector2Scale(ab, t));
                    const float   d = Vector2Distance(*end, on);
                    if (d >= nearest || d < 1e-4f) { if (d < nearest) { nearest = d; to = *end; } continue; }
                    // how much the outline bends at the ends of this side: a corner is no part of a curve
                    float bend = 0;
                    for (int way = 0; way < 2; way++) {
                        const int q = way ? k + 1 : k - 1;
                        if (o.open && (q < 0 || q >= n)) continue;
                        const Vector2 w = Vector2Subtract(o.pts[(q + n) % n + 1], o.pts[(q + n) % n]);
                        const float   turn = std::fabs(std::atan2(cross(ab, w), Vector2DotProduct(ab, w)));
                        if (turn < 0.35f) bend = std::max(bend, turn);
                    }
                    if (d > std::sqrt(l2) / 2 * std::tan(bend / 4) * 1.05f + 1e-3f) continue;
                    nearest = d;
                    to = on;
                }
            }
            *end = to;
        }
    }
    return out;
}

// Do two closed outlines divide each other: they cross, or one lies in the other and shares a piece of its side?
// One clear inside the other, side by side, or touching in a single point is not that: each is an area of its own (or a hole).
bool divide(const Curve& a, const Curve& b, float tol) {
    struct Side { bool in = false, out = false, along = false; };
    auto look = [&](const Curve& x, const Curve& y) {
        const Polygon2 ring(y.pts.begin(), y.pts.end() - 1);
        Side r;
        for (size_t i = 0; i + 1 < x.pts.size() && !(r.in && r.out && r.along); i++) {
            const Vector2 p = x.pts[i], q = x.pts[i + 1];
            std::vector<float> cuts = {0, 1};
            for (size_t k = 0; k + 1 < y.pts.size(); k++) {
                float t, u;
                if (segCross(p, q, y.pts[k], y.pts[k + 1], t, u)) cuts.push_back(t);
                const Vector2 d = Vector2Subtract(q, p);  // a corner of y on this side of x
                t = Vector2DotProduct(Vector2Subtract(y.pts[k], p), d) / std::max(Vector2DotProduct(d, d), 1e-12f);
                if (t > 0 && t < 1 && Vector2Distance(y.pts[k], Vector2Lerp(p, q, t)) < tol) cuts.push_back(t);
            }
            std::sort(cuts.begin(), cuts.end());
            const float length = Vector2Distance(p, q);
            for (size_t c = 0; c + 1 < cuts.size(); c++) {
                if ((cuts[c + 1] - cuts[c]) * length < 2 * tol && cuts.size() > 2) continue;
                const Vector2 m = Vector2Lerp(p, q, (cuts[c] + cuts[c + 1]) / 2);
                float off = 1e30f;
                for (size_t k = 0; k + 1 < y.pts.size(); k++) {
                    const Vector2 d = Vector2Subtract(y.pts[k + 1], y.pts[k]);
                    const float t = Clamp(Vector2DotProduct(Vector2Subtract(m, y.pts[k]), d) / std::max(Vector2DotProduct(d, d), 1e-12f), 0, 1);
                    off = std::min(off, Vector2Distance(m, Vector2Add(y.pts[k], Vector2Scale(d, t))));
                }
                if (off < tol / 2) r.along = true;
                else if (off > tol) (pointInPolygon(m, ring) ? r.in : r.out) = true;
            }
        }
        return r;
    };
    const Side x = look(a, b);
    if (x.in && x.out) return true;
    if (x.along && x.in) return true;
    const Side y = look(b, a);
    return y.in && (y.out || y.along);
}

std::vector<SketchRegion> computeRegions(const std::vector<Curve>& curves) {
    std::vector<SketchRegion> result;
    const float tol = 0.02f;
    bool anyOpen = false;
    for (const Curve& c : curves) anyOpen |= c.open;
    // closed shapes that divide each other, like in Fusion: two circles that overlap are three areas
    std::vector<std::pair<Vector2, Vector2>> box;
    for (const Curve& c : curves) {
        Vector2 lo = c.pts[0], hi = c.pts[0];
        for (Vector2 p : c.pts) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); }
        box.push_back({lo, hi});
    }
    std::set<std::pair<int, int>> divided;
    std::vector<char> parted(curves.size(), 0);
    for (size_t i = 0; i < curves.size(); i++)
        for (size_t j = i + 1; j < curves.size(); j++) {
            if (curves[i].open || curves[j].open) continue;
            if (box[i].first.x > box[j].second.x || box[j].first.x > box[i].second.x || box[i].first.y > box[j].second.y || box[j].first.y > box[i].second.y) continue;
            if (!divide(curves[i], curves[j], tol)) continue;
            divided.insert({(int)i, (int)j});
            parted[i] = parted[j] = 1;
        }
    if (!anyOpen && divided.empty()) return result;

    struct Seg { Vector2 a, b; int curve; int index; std::vector<float> cuts; };
    std::vector<Seg> segs;
    for (size_t c = 0; c < curves.size(); c++)
        for (size_t k = 0; k + 1 < curves[c].pts.size(); k++)
            if (Vector2Distance(curves[c].pts[k], curves[c].pts[k + 1]) > 1e-6f)
                segs.push_back({curves[c].pts[k], curves[c].pts[k + 1], (int)c, (int)k, {0.0f, 1.0f}});
    // only segments near an open curve can make a region, and closed shapes that divide each other: skip the other pairs
    for (size_t i = 0; i < segs.size(); i++) {
        Vector2 lo = Vector2Min(segs[i].a, segs[i].b), hi = Vector2Max(segs[i].a, segs[i].b);
        for (size_t j = i + 1; j < segs.size(); j++) {
            const Seg& o = segs[j];
            if (o.curve == segs[i].curve && std::abs(o.index - segs[i].index) <= 1) continue;
            if (!curves[segs[i].curve].open && !curves[o.curve].open &&
                !divided.count({std::min(segs[i].curve, o.curve), std::max(segs[i].curve, o.curve)})) continue;
            Vector2 lo2 = Vector2Min(o.a, o.b), hi2 = Vector2Max(o.a, o.b);
            if (lo2.x > hi.x + 1e-3f || hi2.x < lo.x - 1e-3f || lo2.y > hi.y + 1e-3f || hi2.y < lo.y - 1e-3f) continue;
            float t, u;
            if (segCross(segs[i].a, segs[i].b, o.a, o.b, t, u)) {
                segs[i].cuts.push_back(t);
                segs[j].cuts.push_back(u);
            }
        }
    }
    // the loose ends of open curves that stop on another curve (a T, or a trimmed end): split that curve there
    for (const Curve& cv : curves) {
        if (!cv.open) continue;
        for (Vector2 end : {cv.pts.front(), cv.pts.back()})
            for (Seg& sg : segs) {
                Vector2 ab = Vector2Subtract(sg.b, sg.a);
                float t = Clamp(Vector2DotProduct(Vector2Subtract(end, sg.a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
                if (Vector2Distance(end, Vector2Add(sg.a, Vector2Scale(ab, t))) < tol) sg.cuts.push_back(t);
            }
    }
    for (auto [i, k] : divided)  // and corners that lie on the side of the other shape
        for (int way = 0; way < 2; way++, std::swap(i, k))
            for (Vector2 corner : curves[i].pts)
                for (Seg& sg : segs) {
                    if (sg.curve != k) continue;
                    const Vector2 ab = Vector2Subtract(sg.b, sg.a);
                    const float t = Clamp(Vector2DotProduct(Vector2Subtract(corner, sg.a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
                    if (Vector2Distance(corner, Vector2Add(sg.a, Vector2Scale(ab, t))) < tol) sg.cuts.push_back(t);
                }
    // nodes: points closer than tol are one node
    std::vector<Vector2> nodes;
    std::map<std::pair<long, long>, std::vector<int>> grid;
    auto node = [&](Vector2 p) {
        long gx = std::lround(p.x / tol / 4), gy = std::lround(p.y / tol / 4);
        for (long dx = -1; dx <= 1; dx++)
            for (long dy = -1; dy <= 1; dy++) {
                auto it = grid.find({gx + dx, gy + dy});
                if (it == grid.end()) continue;
                for (int n : it->second)
                    if (Vector2Distance(nodes[n], p) < tol) return n;
            }
        nodes.push_back(p);
        grid[{gx, gy}].push_back((int)nodes.size() - 1);
        return (int)nodes.size() - 1;
    };
    struct Edge { int a, b, owner; bool alive = true; };
    std::vector<Edge> edges;
    std::set<std::pair<int, int>> seen;
    // The corners of the shapes first, to the last decimal, then where something ends on a closed shape: an area must fit
    // its neighbour without a film in between, also in the solids that are made of them.
    auto along = [](const Seg& s, float t) { return t <= 0 ? s.a : t >= 1 ? s.b : Vector2Lerp(s.a, s.b, t); };
    for (int turn = 0; turn < 3; turn++)
        for (const Seg& s : segs) {
            if (curves[s.curve].open != (turn == 2)) continue;
            if (turn != 1) { node(s.a); node(s.b); }
            else for (float t : s.cuts) node(along(s, t));
        }
    for (Seg& s : segs) {
        std::sort(s.cuts.begin(), s.cuts.end());
        int prev = -1;
        for (float t : s.cuts) {
            int n = node(along(s, t));
            if (prev >= 0 && prev != n && seen.insert({std::min(prev, n), std::max(prev, n)}).second)
                edges.push_back({prev, n, curves[s.curve].owner});
            prev = n;
        }
    }
    // drop loose ends again and again until every node has two or more edges
    std::vector<int> degree(nodes.size(), 0);
    for (const Edge& e : edges) { degree[e.a]++; degree[e.b]++; }
    for (bool changed = true; changed;) {
        changed = false;
        for (Edge& e : edges)
            if (e.alive && (degree[e.a] < 2 || degree[e.b] < 2)) {
                e.alive = false;
                degree[e.a]--; degree[e.b]--;
                changed = true;
            }
    }
    // around each node, its edges sorted by angle
    std::vector<std::vector<std::pair<float, int>>> around(nodes.size());  // (angle, edge)
    for (size_t k = 0; k < edges.size(); k++) {
        if (!edges[k].alive) continue;
        Vector2 a = nodes[edges[k].a], b = nodes[edges[k].b];
        around[edges[k].a].push_back({std::atan2(b.y - a.y, b.x - a.x), (int)k});
        around[edges[k].b].push_back({std::atan2(a.y - b.y, a.x - b.x), (int)k});
    }
    for (auto& v : around) std::sort(v.begin(), v.end());
    std::vector<char> used(edges.size() * 2, 0);  // half edge 2k: a->b, 2k+1: b->a
    std::map<std::string, int> rankOf;
    for (size_t h0 = 0; h0 < used.size(); h0++) {
        if (used[h0] || !edges[h0 / 2].alive) continue;
        Polygon2 loop;
        std::set<int> owners;
        size_t h = h0;
        bool ok = true;
        for (size_t steps = 0; !used[h]; steps++) {
            if (steps > edges.size() * 2) { ok = false; break; }
            used[h] = 1;
            const Edge& e = edges[h / 2];
            int from = h % 2 ? e.b : e.a, to = h % 2 ? e.a : e.b;
            loop.push_back(nodes[from]);
            owners.insert(e.owner);
            // at `to`, turn onto the edge just clockwise from the one we came in on: the area stays on the left
            const auto& list = around[to];
            size_t pos = 0;
            for (size_t q = 0; q < list.size(); q++)
                if (list[q].second == (int)(h / 2)) pos = q;
            int next = list[(pos + list.size() - 1) % list.size()].second;
            h = (size_t)next * 2 + (edges[next].a == to ? 0 : 1);
        }
        if (!ok || h != h0 || loop.size() < 3) continue;
        // remove there-and-back spikes (a line that only joins two loops)
        for (bool again = true; again && loop.size() >= 3;) {
            again = false;
            for (size_t i = 0; i < loop.size() && loop.size() >= 3; i++) {
                size_t n = loop.size();
                if (Vector2Distance(loop[(i + n - 1) % n], loop[(i + 1) % n]) < tol) {
                    size_t j = (i + 1) % n;
                    loop.erase(loop.begin() + std::max(i, j));
                    loop.erase(loop.begin() + std::min(i, j));
                    again = true;
                    break;
                }
            }
        }
        if (loop.size() < 3 || signedArea(loop) < 1e-4f) continue;  // the outside, or nothing
        bool open = false, openOnly = true;
        for (const Curve& c : curves)
            if (owners.count(c.owner)) { open |= c.open; openOnly &= c.open; }
        if (!open) {
            // Closed shapes only. An area that is just one of them is a profile already; what they divide each other into is new.
            bool part = false;
            for (size_t c = 0; c < curves.size(); c++) part = part || (parted[c] && owners.count(curves[c].owner));
            if (!part) continue;
            const float area = signedArea(loop);
            Vector2 lo = loop[0], hi = loop[0];
            for (Vector2 p : loop) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); }
            for (size_t c = 0; c < curves.size() && part; c++)
                if (!curves[c].open && Vector2Distance(lo, box[c].first) < 2 * tol && Vector2Distance(hi, box[c].second) < 2 * tol &&
                    std::fabs(std::fabs(signedArea(Polygon2(curves[c].pts.begin(), curves[c].pts.end() - 1))) - area) < 1e-3f * area + 1e-3f) part = false;
            if (!part) continue;
            openOnly = false;
        }
        // drop points in the middle of straight runs
        for (size_t i = 0; loop.size() > 3 && i < loop.size();) {
            Vector2 a = loop[(i + loop.size() - 1) % loop.size()], b = loop[i], c = loop[(i + 1) % loop.size()];
            Vector2 u = Vector2Subtract(b, a), v = Vector2Subtract(c, b);
            if (std::fabs(cross(u, v)) < 1e-5f * Vector2Length(u) * Vector2Length(v) + 1e-12f && Vector2DotProduct(u, v) > 0) loop.erase(loop.begin() + i);
            else i++;
        }
        SketchRegion r;
        r.shape.type   = ShapeType::Polyline;
        r.shape.closed = true;
        r.shape.pts    = loop;
        r.openOnly     = openOnly;
        r.owners.assign(owners.begin(), owners.end());
        // an id from the shapes around it, so the same region keeps its id while sizes change
        std::string sig;
        for (int o : owners) sig += std::to_string(o) + ",";
        unsigned h32 = 2166136261u;
        for (char ch : sig) h32 = (h32 ^ (unsigned char)ch) * 16777619u;
        int rank = rankOf[sig]++;
        r.shape.id = kRegionIdBase + (int)(h32 % 89989u) * 10 + std::min(rank, 9);
        result.push_back(r);
    }
    // the same shapes can bound several regions: number them left to right, so the ids don't depend on search order
    std::map<int, std::vector<size_t>> byBase;
    for (size_t i = 0; i < result.size(); i++) byBase[(result[i].shape.id - kRegionIdBase) / 10].push_back(i);
    for (auto& [base, list] : byBase) {
        if (list.size() < 2) continue;
        auto centre = [&](size_t i) {
            Vector2 c{0, 0};
            for (Vector2 p : result[i].shape.pts) c = Vector2Add(c, p);
            return Vector2Scale(c, 1.0f / result[i].shape.pts.size());
        };
        std::sort(list.begin(), list.end(), [&](size_t a, size_t b) {
            Vector2 ca = centre(a), cb = centre(b);
            return std::fabs(ca.x - cb.x) > 1e-3f ? ca.x < cb.x : ca.y < cb.y;
        });
        for (size_t k = 0; k < list.size(); k++) result[list[k]].shape.id = kRegionIdBase + base * 10 + (int)std::min<size_t>(k, 9);
    }
    return result;
}

}  // namespace

const std::vector<SketchRegion>& sketchRegions(const Feature& sketch) {
    std::vector<Curve> curves = regionCurves(sketch);
    std::string key;
    for (const Curve& c : curves) {
        key.append((const char*)&c.owner, sizeof c.owner);
        key.push_back(c.open ? 'o' : 'c');
        key.append((const char*)c.pts.data(), c.pts.size() * sizeof(Vector2));
    }
    RegionCache& cache = g_regionCache[sketch.id];
    if (cache.key != key || (key.empty() && !cache.regions.empty())) {
        cache.key     = key;
        cache.regions = computeRegions(curves);
    }
    return cache.regions;
}

const SketchRegion* findRegion(const Feature& sketch, int id) {
    if (id < kRegionIdBase) return nullptr;
    for (const SketchRegion& r : sketchRegions(sketch))
        if (r.shape.id == id) return &r;
    return nullptr;
}

// --- Trim ----------------------------------------------------------------------------------------

namespace {

// A shape as a chain of straight and arc segments.
struct Chain {
    Polygon2           pts;
    std::vector<float> bulges;
    bool               closed = false;
    bool               cornersCut = true;  // its corners are ends of separate lines (not points on a smooth curve)
    int segs() const { return closed ? (int)pts.size() : (int)pts.size() - 1; }
    Vector2 a(int i) const { return pts[i % pts.size()]; }
    Vector2 b(int i) const { return pts[(i + 1) % pts.size()]; }
    float bulge(int i) const { int k = i % segs(); return k < (int)bulges.size() ? bulges[k] : 0.0f; }
};

bool toChain(const Shape& s, Chain& c) {
    c = Chain{};
    switch (s.type) {
    case ShapeType::Text:
    case ShapeType::Offset:
        return false;
    case ShapeType::Circle: {
        float r = s.diameter / 2;
        if (r <= 0) return false;
        c.pts = {{s.pos.x + r, s.pos.y}, {s.pos.x - r, s.pos.y}};
        c.bulges = {1.0f, 1.0f};
        c.closed = true;
        c.cornersCut = false;
        return true;
    }
    case ShapeType::Polyline:
        if (!s.spline && !(shapeClosed(s) && s.radius > 0)) {
            c.pts = s.pts;
            c.closed = shapeClosed(s);
            c.bulges = s.bulges;
            c.bulges.resize(std::max(0, c.segs()), 0.0f);
            return c.pts.size() >= 2;
        }
        break;
    case ShapeType::Rect:
    case ShapeType::Polygon:
    case ShapeType::Ellipse:
    case ShapeType::Gear:
        if (s.radius <= 0 || s.type == ShapeType::Ellipse || s.type == ShapeType::Gear) {
            c.pts = shapeOutline(s);
            c.closed = true;
            c.bulges.assign(c.pts.size(), 0.0f);
            return c.pts.size() >= 3;
        }
        break;
    default:
        break;
    }
    // anything else (splines, slots, rounded corners): its outline as many short straight pieces
    c.pts = shapeOutline(s);
    c.closed = shapeClosed(s);
    c.cornersCut = false;
    c.bulges.assign(c.pts.size(), 0.0f);
    return c.pts.size() >= 2;
}

void arcCentre(Vector2 a, Vector2 b, float bulge, Vector2& centre, float& sweep) {
    sweep = 4.0f * std::atan(bulge);
    Vector2 ch = Vector2Subtract(b, a);
    float len = Vector2Length(ch);
    Vector2 left = {-ch.y / len, ch.x / len};
    float d = (len / 2) / std::tan(sweep / 2);
    centre = Vector2Add(Vector2Scale(Vector2Add(a, b), 0.5f), Vector2Scale(left, d));
}

Vector2 segPoint(const Chain& c, int i, float f) {
    Vector2 a = c.a(i), b = c.b(i);
    float bu = c.bulge(i);
    if (std::fabs(bu) < 1e-5f || Vector2Distance(a, b) < 1e-6f) return Vector2Lerp(a, b, f);
    if (f >= 1) return b;
    Vector2 centre;
    float sweep;
    arcCentre(a, b, bu, centre, sweep);
    return Vector2Add(centre, Vector2Rotate(Vector2Subtract(a, centre), sweep * f));
}

float subBulge(const Chain& c, int i, float f0, float f1) {
    float bu = c.bulge(i);
    if (std::fabs(bu) < 1e-5f) return 0.0f;
    return std::tan(std::atan(bu) * (f1 - f0));  // sweep / 4, scaled
}

// A segment as short straight pieces of equal angle (one piece for a line).
Polygon2 segTess(const Chain& c, int i) {
    Polygon2 out{c.a(i)};
    Polygon2 rest = arcPoints(c.a(i), c.b(i), c.bulge(i));
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

Vector2 chainPoint(const Chain& c, float s) {
    int n = c.segs();
    int i = std::clamp((int)std::floor(s + 1e-6f), 0, c.closed ? 2 * n : n - 1);
    float f = std::clamp(s - i, 0.0f, 1.0f);
    return segPoint(c, i % n, f);
}

// The part of the chain from s0 to s1 (s1 may run past the end of a closed chain) as an open polyline.
Shape extract(const Chain& c, float s0, float s1) {
    Shape out;
    out.type = ShapeType::Polyline;
    out.closed = false;
    int n = c.segs();
    out.pts.push_back(chainPoint(c, s0));
    float s = s0;
    while (s < s1 - 1e-5f) {
        int i = (int)std::floor(s + 1e-5f);
        float end = std::min((float)(i + 1), s1);
        out.bulges.push_back(subBulge(c, i % n, s - i, end - i));
        Vector2 p = end >= i + 1 ? c.b(i % n) : segPoint(c, i % n, end - i);
        out.pts.push_back(p);
        s = end;
    }
    return out;
}

float polyLength(const Polygon2& p) {
    float l = 0;
    for (size_t i = 0; i + 1 < p.size(); i++) l += Vector2Distance(p[i], p[i + 1]);
    return l;
}

}  // namespace

int trimPick(const Feature& sketch, Vector2 p, float tol) {
    int best = -1;
    float bestD = tol;
    for (const Shape& s : sketch.shapes) {
        if (s.type == ShapeType::Text || s.type == ShapeType::Offset) continue;
        Polygon2 o = shapeOutline(s);
        if (shapeClosed(s) && !o.empty()) o.push_back(o[0]);
        for (size_t k = 0; k + 1 < o.size(); k++) {
            Vector2 a = o[k], ab = Vector2Subtract(o[k + 1], a);
            float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
            float d = Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t)));
            if (d < bestD) { bestD = d; best = s.id; }
        }
    }
    return best;
}

TrimResult trimAt(const Feature& sketch, int shapeId, Vector2 p) {
    TrimResult res;
    const Shape* target = nullptr;
    for (const Shape& s : sketch.shapes)
        if (s.id == shapeId) target = &s;
    Chain c;
    if (!target || !toChain(*target, c)) return res;
    int n = c.segs();
    if (n < 1) return res;

    // every other curve in the sketch, as polylines
    std::vector<Polygon2> others;
    for (const Shape& s : sketch.shapes) {
        if (s.id == shapeId) continue;
        bool closed = shapeClosed(s);
        for (Polygon2 l : shapeLoops(s, sketch.shapes)) {
            if (closed && !l.empty()) l.push_back(l[0]);
            others.push_back(l);
        }
    }
    std::vector<Polygon2> tess(n);
    for (int i = 0; i < n; i++) tess[i] = segTess(c, i);

    struct Cut { float s; Vector2 p; };  // where on the chain, and the exact point (on the other curve)
    std::vector<Cut> cuts;
    if (c.cornersCut)
        for (int i = 0; i <= n; i++) cuts.push_back({(float)i, c.pts[i % c.pts.size()]});
    auto addCuts = [&](int i, const Polygon2& other) {
        const Polygon2& t = tess[i];
        int m = (int)t.size() - 1;
        for (int k = 0; k < m; k++)
            for (size_t q = 0; q + 1 < other.size(); q++) {
                float tt, uu;
                if (segCross(t[k], t[k + 1], other[q], other[q + 1], tt, uu)) cuts.push_back({i + (k + tt) / m, Vector2Lerp(other[q], other[q + 1], uu)});
            }
    };
    // ends of open curves that stop on this shape (within a hair, as arcs are drawn with short pieces)
    std::vector<Vector2> ends;
    for (const Shape& s : sketch.shapes) {
        if (s.id == shapeId || shapeClosed(s) || isMultiLoop(s)) continue;
        Polygon2 o = shapeOutline(s);
        if (o.size() >= 2) { ends.push_back(o.front()); ends.push_back(o.back()); }
    }
    for (int i = 0; i < n; i++) {
        const Polygon2& t = tess[i];
        int m = (int)t.size() - 1;
        for (Vector2 end : ends)
            for (int k = 0; k < m; k++) {
                Vector2 ab = Vector2Subtract(t[k + 1], t[k]);
                float u = Clamp(Vector2DotProduct(Vector2Subtract(end, t[k]), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
                if (Vector2Distance(end, Vector2Add(t[k], Vector2Scale(ab, u))) < 0.02f) cuts.push_back({i + (k + u) / m, end});
            }
    }
    for (int i = 0; i < n; i++) {
        for (const Polygon2& o : others) addCuts(i, o);
        for (int j = 0; j < n; j++) {  // the shape crossing itself
            int d = std::abs(i - j);
            if (c.closed) d = std::min(d, n - d);
            if (d > 1) addCuts(i, tess[j]);
        }
    }
    // where on the chain was clicked
    float sc = 0, best = 1e30f;
    for (int i = 0; i < n; i++) {
        const Polygon2& t = tess[i];
        int m = (int)t.size() - 1;
        for (int k = 0; k < m; k++) {
            Vector2 ab = Vector2Subtract(t[k + 1], t[k]);
            float u = Clamp(Vector2DotProduct(Vector2Subtract(p, t[k]), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
            float d = Vector2Distance(p, Vector2Add(t[k], Vector2Scale(ab, u)));
            if (d < best) { best = d; sc = i + (k + u) / m; }
        }
    }
    for (Cut& x : cuts) if (c.closed) x.s = std::fmod(x.s + n, (float)n);
    std::sort(cuts.begin(), cuts.end(), [](const Cut& a, const Cut& b) { return a.s < b.s; });
    std::vector<float> uniq;
    std::vector<Cut> exact;
    for (const Cut& x : cuts)
        if (uniq.empty() || x.s - uniq.back() > 1e-3f) { uniq.push_back(x.s); exact.push_back(x); }
    if (c.closed && uniq.size() > 1 && uniq.back() > n - 1e-3f && uniq.front() < 1e-3f) { uniq.pop_back(); exact.pop_back(); }
    // pieces start and end exactly where the other curve is, so ends meet and close outlines
    auto snapEnds = [&](Shape& piece, float s0, float s1) {
        for (const Cut& x : exact) {
            auto near = [&](float s) { float d = std::fabs(s - x.s); if (c.closed) d = std::min(d, std::fabs(d - n)); return d < 1e-3f; };
            if (near(s0)) piece.pts.front() = x.p;
            if (near(s1)) piece.pts.back() = x.p;
        }
    };

    const float e = 1e-4f;
    if (!c.closed) {
        float lo = 0, hi = (float)n;
        for (float x : uniq) {
            if (x < sc - e) lo = std::max(lo, x);
            if (x > sc + e) hi = std::min(hi, x);
        }
        if (lo > e) { res.keep.push_back(extract(c, 0, lo)); snapEnds(res.keep.back(), 0, lo); }
        if (hi < n - e) { res.keep.push_back(extract(c, hi, (float)n)); snapEnds(res.keep.back(), hi, (float)n); }
        Shape gone = extract(c, lo, hi);
        res.removed = expandBulges(gone.pts, gone.bulges, false);
    } else {
        if (uniq.size() < 2) {
            Polygon2 all = shapeOutline(*target);
            if (!all.empty()) all.push_back(all[0]);
            res.removed = all;  // no crossings (or just one): the whole shape goes
        } else {
            float lo = -1e30f, hi = 1e30f;
            for (float x : uniq) {
                if (x < sc - e) lo = std::max(lo, x);
                if (x > sc + e) hi = std::min(hi, x);
            }
            if (lo < -1e29f) lo = uniq.back() - n;
            if (hi > 1e29f) hi = uniq.front() + n;
            if (lo < 0) { lo += n; hi += n; }
            res.keep.push_back(extract(c, hi, lo + n));
            snapEnds(res.keep.back(), std::fmod(hi, (float)n), std::fmod(lo + n, (float)n));
            Shape gone = extract(c, lo, hi);
            res.removed = expandBulges(gone.pts, gone.bulges, false);
        }
    }
    // drop crumbs, give the pieces the shape's look
    std::vector<Shape> kept;
    for (Shape& s : res.keep) {
        if (s.pts.size() < 2 || polyLength(expandBulges(s.pts, s.bulges, false)) < 1e-3f) continue;
        bool arcs = false;
        for (float b : s.bulges) arcs |= std::fabs(b) > 1e-5f;
        if (!arcs) s.bulges.clear();
        s.construction = target->construction;
        kept.push_back(s);
    }
    res.keep = kept;
    if (!res.keep.empty()) res.keep[0].id = shapeId;
    res.ok = true;
    return res;
}

// --- Extend and snapping -------------------------------------------------------------------------

namespace {
std::vector<Polygon2> curvesOf(const Feature& sketch, int skip) {
    std::vector<Polygon2> out;
    for (const Shape& s : sketch.shapes) {
        if (s.id == skip) continue;
        bool closed = shapeClosed(s);
        for (Polygon2 l : shapeLoops(s, sketch.shapes)) {
            if (closed && !l.empty()) l.push_back(l[0]);
            if (l.size() >= 2) out.push_back(l);
        }
    }
    return out;
}
}  // namespace

bool extendAt(const Feature& sketch, Vector2 p, float tol, Shape& out, Vector2& from, Vector2& to) {
    const Shape* best = nullptr;
    bool atEnd = false;
    float bestD = tol;
    for (const Shape& s : sketch.shapes) {
        if (s.type != ShapeType::Polyline || s.spline || shapeClosed(s) || s.pts.size() < 2) continue;
        for (int e = 0; e < 2; e++) {
            size_t i = e ? s.pts.size() - 1 : 0;
            size_t seg = e ? s.pts.size() - 2 : 0;
            if (seg < s.bulges.size() && std::fabs(s.bulges[seg]) > 1e-5f) continue;  // an arc end
            float d = Vector2Distance(p, s.pts[i]);
            if (d < bestD) { bestD = d; best = &s; atEnd = e == 1; }
        }
    }
    if (!best) return false;
    size_t n = best->pts.size();
    Vector2 end = atEnd ? best->pts[n - 1] : best->pts[0], prev = atEnd ? best->pts[n - 2] : best->pts[1];
    Vector2 dir = Vector2Subtract(end, prev);
    if (Vector2Length(dir) < 1e-6f) return false;
    dir = Vector2Normalize(dir);
    std::vector<Polygon2> curves = curvesOf(sketch, best->id);
    // its own other segments count too
    Polygon2 own = expandBulges(best->pts, best->bulges, false);
    if (own.size() > 2) {
        if (atEnd) own.erase(own.end() - 2, own.end());
        else own.erase(own.begin(), own.begin() + 2);
        if (own.size() >= 2) curves.push_back(own);
    }
    float hit = 1e30f;
    for (const Polygon2& c : curves)
        for (size_t k = 0; k + 1 < c.size(); k++) {
            Vector2 a = c[k], b = c[k + 1], s = Vector2Subtract(b, a);
            float den = cross(dir, s);
            if (std::fabs(den) < 1e-9f) continue;
            Vector2 ap = Vector2Subtract(a, end);
            float t = cross(ap, s) / den, u = cross(ap, dir) / den;
            if (t > 1e-3f && u >= -1e-5f && u <= 1 + 1e-5f && t < hit) hit = t;
        }
    if (hit > 1e29f) return false;
    out = *best;
    from = end;
    to = Vector2Add(end, Vector2Scale(dir, hit));
    (atEnd ? out.pts[n - 1] : out.pts[0]) = to;
    out.cons.clear();
    return true;
}

const std::vector<Vector2>& sketchCrossings(const Feature& sketch) {
    static std::unordered_map<int, std::pair<std::string, std::vector<Vector2>>> cache;
    std::vector<Polygon2> curves = curvesOf(sketch, -1);
    std::string key;
    size_t total = 0;
    for (const Polygon2& c : curves) {
        key.append((const char*)c.data(), c.size() * sizeof(Vector2));
        key.push_back('|');
        total += c.size();
    }
    auto& entry = cache[sketch.id];
    if (entry.first == key) return entry.second;
    entry.first = key;
    entry.second.clear();
    if (total > 4000) return entry.second;  // too big to search every time
    for (size_t i = 0; i < curves.size(); i++)
        for (size_t j = i + 1; j < curves.size(); j++)
            for (size_t a = 0; a + 1 < curves[i].size(); a++)
                for (size_t b = 0; b + 1 < curves[j].size(); b++) {
                    float t, u;
                    if (segCross(curves[i][a], curves[i][a + 1], curves[j][b], curves[j][b + 1], t, u) && t > 1e-3f && t < 1 - 1e-3f && u > 1e-3f && u < 1 - 1e-3f)
                        entry.second.push_back(Vector2Lerp(curves[i][a], curves[i][a + 1], t));
                }
    return entry.second;
}

bool nearestOnCurve(const Feature& sketch, Vector2 p, float tol, Vector2& out) {
    float best = tol;
    bool found = false;
    for (const Polygon2& c : curvesOf(sketch, -1))
        for (size_t k = 0; k + 1 < c.size(); k++) {
            Vector2 a = c[k], ab = Vector2Subtract(c[k + 1], a);
            float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
            Vector2 q = Vector2Add(a, Vector2Scale(ab, t));
            float d = Vector2Distance(p, q);
            if (d < best) { best = d; out = q; found = true; }
        }
    return found;
}

// --- Honeycomb -----------------------------------------------------------------------------------

static std::vector<Shape> voronoiCells(const Polygon2& outer, const std::vector<Polygon2>& holes, float cell, float wall,
                                       float margin, int seed, std::string& error);

std::vector<Shape> honeycomb(const Feature& sketch, int shapeId, float cell, float wall, float margin, std::string& error,
                             int style, int seed) {
    std::vector<Shape> out;
    Polygon2 outer;
    std::vector<Polygon2> holes;
    if (!regionFor(sketch, shapeId, outer, holes)) { error = "Select a closed shape to fill"; return out; }
    if (cell < 1) { error = "Make the cells at least 1 mm"; return out; }
    if (wall < 0.2f || wall > cell * 0.8f) { error = "The wall must be between 0.2 mm and most of the cell size"; return out; }
    if (style == 1) return voronoiCells(outer, holes, cell, wall, margin, seed, error);
    float flat = cell - wall;           // across the flats of one hexagon
    float R = flat / std::sqrt(3.0f);   // centre to corner
    float lo_x = 1e30f, lo_y = 1e30f, hi_x = -1e30f, hi_y = -1e30f;
    for (Vector2 p : outer) { lo_x = std::min(lo_x, p.x); hi_x = std::max(hi_x, p.x); lo_y = std::min(lo_y, p.y); hi_y = std::max(hi_y, p.y); }
    Vector2 mid = {(lo_x + hi_x) / 2, (lo_y + hi_y) / 2};
    float dy = cell * std::sqrt(3.0f) / 2;
    int nx = (int)std::ceil((hi_x - lo_x) / cell / 2) + 2, ny = (int)std::ceil((hi_y - lo_y) / dy / 2) + 2;
    if ((size_t)nx * ny > 40000) { error = "That would be too many cells: make them bigger"; return out; }
    auto distToLoop = [](Vector2 p, const Polygon2& l) {
        float best = 1e30f;
        for (size_t k = 0; k < l.size(); k++) {
            Vector2 a = l[k], ab = Vector2Subtract(l[(k + 1) % l.size()], a);
            float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
            best = std::min(best, Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t))));
        }
        return best;
    };
    // try a few ways of laying the grid over the shape (symmetric ones first), keep the one that fits most cells
    std::vector<Shape> best;
    for (int variant = 0; variant < 4; variant++) {
    out.clear();
    float yOff = (variant & 1) ? dy / 2 : 0;
    bool symmetric = variant < 2;
    for (int j = -ny; j <= ny; j++)
        for (int i = -nx; i <= nx; i++) {
            float xs = symmetric ? ((j & 1) ? cell / 4 : -cell / 4) : ((j & 1) ? cell / 2 : 0);
            Vector2 c = {mid.x + i * cell + xs, mid.y + j * dy + yOff};
            if (c.x < lo_x - cell || c.x > hi_x + cell || c.y < lo_y - cell || c.y > hi_y + cell) continue;
            Polygon2 hex;
            for (int k = 0; k < 6; k++) hex.push_back({c.x + R * std::cos(PI / 2 + k * PI / 3), c.y + R * std::sin(PI / 2 + k * PI / 3)});
            bool ok = true;
            for (Vector2 p : hex)
                if (!pointInPolygon(p, outer) || distToLoop(p, outer) < margin) { ok = false; break; }
            for (size_t h = 0; ok && h < holes.size(); h++) {
                for (Vector2 p : hex)
                    if (pointInPolygon(p, holes[h]) || distToLoop(p, holes[h]) < margin) { ok = false; break; }
                for (size_t k = 0; ok && k < holes[h].size(); k++)  // a small hole inside the hexagon
                    if (pointInPolygon(holes[h][k], hex) || distToLoop(holes[h][k], hex) < margin) ok = false;
            }
            for (size_t k = 0; ok && k < outer.size(); k++)  // a spike of the outline poking into it
                if (pointInPolygon(outer[k], hex)) ok = false;
            if (!ok) continue;
            Shape s;
            s.type = ShapeType::Polygon;
            s.pos = c;
            s.diameter = 2 * R;
            s.sides = 6;
            out.push_back(s);
        }
    if (out.size() > best.size()) best = out;
    }
    if (best.empty()) error = "No cells fit: make them smaller or the margin narrower";
    return best;
}

std::vector<Shape> gearShapes(Vector2 c, int teeth, float module, float bore, float backlash) {
    std::vector<Shape> out;
    int z = std::clamp(teeth, 6, 200);
    double m = std::max(0.1f, module);
    double alpha = 20.0 * PI / 180;
    double r = m * z / 2, ra = r + m, rf = std::max(r - 1.25 * m, 0.1 * r), rb = r * std::cos(alpha);
    double inv = std::tan(alpha) - alpha;
    double half = PI / (2 * z) + inv - std::max(0.0f, backlash) / 4 / r;  // half the tooth's angle at the base circle, thinned for play
    double tmax = std::sqrt(std::max(0.0, (ra / rb) * (ra / rb) - 1));
    double r0 = std::max(rf, rb);       // the involute starts at the base circle
    double t0 = r0 > rb ? std::sqrt((r0 / rb) * (r0 / rb) - 1) : 0;
    auto polar = [&](double rad, double ang) { return Vector2{c.x + (float)(rad * std::cos(ang)), c.y + (float)(rad * std::sin(ang))}; };
    auto theta = [&](double t) { return std::atan2(std::sin(t) - t * std::cos(t), std::cos(t) + t * std::sin(t)); };
    const int nf = 8;
    Shape g;
    g.type = ShapeType::Polyline;
    g.closed = true;
    for (int k = 0; k < z; k++) {
        double phi = 2 * PI * k / z;
        g.pts.push_back(polar(rf, phi - half));                      // root, then up one side
        for (int i = 0; i <= nf; i++) {
            double t = t0 + (tmax - t0) * i / nf;
            g.pts.push_back(polar(rb * std::sqrt(1 + t * t), phi - half + theta(t)));
        }
        double tipA = phi - half + theta(tmax), tipB = phi + half - theta(tmax);
        for (int i = 1; i < 3; i++) g.pts.push_back(polar(ra, tipA + (tipB - tipA) * i / 3));
        for (int i = nf; i >= 0; i--) {                               // and down the other
            double t = t0 + (tmax - t0) * i / nf;
            g.pts.push_back(polar(rb * std::sqrt(1 + t * t), phi + half - theta(t)));
        }
        g.pts.push_back(polar(rf, phi + half));
        double next = 2 * PI * (k + 1) / z - half;                    // along the root to the next tooth
        for (int i = 1; i < 3; i++) g.pts.push_back(polar(rf, phi + half + (next - phi - half) * i / 3));
    }
    // drop points that landed on top of each other (root and involute start when rf >= rb)
    Polygon2 clean;
    for (Vector2 p : g.pts)
        if (clean.empty() || Vector2Distance(clean.back(), p) > 1e-4f) clean.push_back(p);
    if (clean.size() > 2 && Vector2Distance(clean.front(), clean.back()) < 1e-4f) clean.pop_back();
    g.pts = clean;
    g.bulges.assign(g.pts.size(), 0.0f);
    out.push_back(g);
    if (bore > 0 && bore < 2 * rf) {
        Shape h;
        h.type = ShapeType::Circle;
        h.pos = c;
        h.diameter = bore;
        out.push_back(h);
    }
    return out;
}

// Voronoi fill: points on a jittered grid inside the shape; each point's cell is everything closer to
// it than to any other point, pulled in by half the wall on every side and clipped to the shape (less
// the margin). Looks organic, prints like honeycomb.
static std::vector<Shape> voronoiCells(const Polygon2& outer, const std::vector<Polygon2>& holes, float cell, float wall,
                                       float margin, int seed, std::string& error) {
    std::vector<Shape> out;
    manifold::Polygons region;
    auto add = [&](const Polygon2& l) {
        manifold::SimplePolygon sp;
        for (Vector2 p : l) sp.push_back({p.x, p.y});
        region.push_back(sp);
    };
    add(outer);
    for (const Polygon2& h : holes) add(h);
    manifold::CrossSection area = manifold::CrossSection(region, manifold::CrossSection::FillRule::EvenOdd)
                                      .Offset(-margin, manifold::CrossSection::JoinType::Round, 2.0, 32);
    if (area.IsEmpty()) { error = "No room inside: make the margin narrower"; return out; }
    manifold::Rect box = area.Bounds();
    int nx = (int)std::ceil((box.max.x - box.min.x) / cell) + 1, ny = (int)std::ceil((box.max.y - box.min.y) / cell) + 1;
    if ((size_t)nx * ny > 6000) { error = "That would be too many cells: make them bigger"; return out; }
    // a small, repeatable random number source
    uint32_t state = 0x9E3779B9u ^ (uint32_t)(seed * 2654435761u);
    auto rnd = [&]() {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        return (state & 0xFFFFFF) / float(0x1000000);
    };
    std::vector<Vector2> pts;
    manifold::CrossSection grown = area.Offset(cell * 0.5, manifold::CrossSection::JoinType::Round, 2.0, 16);
    std::vector<Polygon2> grownLoops;
    for (const auto& sp : grown.ToPolygons()) {
        Polygon2 l;
        for (auto v : sp) l.push_back({(float)v.x, (float)v.y});
        grownLoops.push_back(l);
    }
    auto insideGrown = [&](Vector2 p) {
        int crossings = 0;
        for (const Polygon2& l : grownLoops) crossings += pointInPolygon(p, l) ? 1 : 0;
        return crossings % 2 == 1;
    };
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            Vector2 p = {(float)box.min.x + (i + 0.5f + (rnd() - 0.5f) * 0.8f) * cell,
                         (float)box.min.y + (j + 0.5f + (rnd() - 0.5f) * 0.8f) * cell};
            if (insideGrown(p)) pts.push_back(p);  // points just outside still shape the cells along the edge
        }
    float big = (float)std::max(box.max.x - box.min.x, box.max.y - box.min.y) + 4 * cell;
    float minArea = cell * cell * 0.08f;  // slivers along the edge only weaken it
    for (size_t a = 0; a < pts.size(); a++) {
        Vector2 p = pts[a];
        Polygon2 poly = {{p.x - big, p.y - big}, {p.x + big, p.y - big}, {p.x + big, p.y + big}, {p.x - big, p.y + big}};
        for (size_t b = 0; b < pts.size() && poly.size() >= 3; b++) {
            if (a == b || Vector2Distance(p, pts[b]) > 3.5f * cell) continue;
            Vector2 nrm = Vector2Normalize(Vector2Subtract(pts[b], p));
            Vector2 m = Vector2Subtract(Vector2Scale(Vector2Add(p, pts[b]), 0.5f), Vector2Scale(nrm, wall / 2));
            // keep the side towards p: (x - m) . n <= 0
            Polygon2 clipped;
            for (size_t k = 0; k < poly.size(); k++) {
                Vector2 s = poly[k], e = poly[(k + 1) % poly.size()];
                float ds = Vector2DotProduct(Vector2Subtract(s, m), nrm), de = Vector2DotProduct(Vector2Subtract(e, m), nrm);
                if (ds <= 0) clipped.push_back(s);
                if ((ds < 0) != (de < 0) && std::fabs(ds - de) > 1e-9f)
                    clipped.push_back(Vector2Lerp(s, e, ds / (ds - de)));
            }
            poly = clipped;
        }
        if (poly.size() < 3) continue;
        manifold::SimplePolygon sp;
        for (Vector2 q : poly) sp.push_back({q.x, q.y});
        manifold::CrossSection c = manifold::CrossSection(manifold::Polygons{sp}) ^ area;
        // round the corners a little: printed corners are round anyway, and it looks less spiky
        float r = std::min(wall * 0.5f, cell * 0.1f);
        c = c.Offset(-r, manifold::CrossSection::JoinType::Round, 2.0, 16).Offset(r, manifold::CrossSection::JoinType::Round, 2.0, 16);
        for (const auto& piece : c.ToPolygons()) {
            Shape s;
            s.type = ShapeType::Polyline;
            s.closed = true;
            for (auto v : piece) s.pts.push_back({(float)v.x, (float)v.y});
            if (s.pts.size() < 3 || std::fabs(signedArea(s.pts)) < minArea) continue;
            s.bulges.assign(s.pts.size(), 0.0f);
            out.push_back(s);
        }
    }
    if (out.empty()) error = "No cells fit: make them smaller or the margin narrower";
    return out;
}
