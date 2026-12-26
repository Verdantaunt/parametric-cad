#include "Construct.h"
#include "FaceRefs.h"
#include "SketchSolver.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <unordered_map>

namespace con {

ConGeom::Type typeOf(ConKind k) {
    return k <= ConKind::PointsPlane ? ConGeom::Plane : k <= ConKind::EdgeAxis ? ConGeom::Axis : ConGeom::Point;
}

int slotCount(ConKind k) {
    if (k == ConKind::PointsPlane) return 3;
    return k == ConKind::MidPlane || k == ConKind::PointsAxis ? 2 : 1;
}

int slotFits(ConKind k, int) {
    switch (k) {
    case ConKind::OffsetPlane: case ConKind::MidPlane: return FitPlane;
    case ConKind::AnglePlane: case ConKind::EdgeAxis: return FitLine;
    case ConKind::TangentPlane: case ConKind::CylinderAxis: return FitRound;
    case ConKind::PointsPlane: case ConKind::PointsAxis: case ConKind::VertexPoint: return FitPoint | FitCircle;
    case ConKind::CentrePoint: return FitCircle;
    }
    return 0;
}

const char* baseName(ConKind k) {
    static const char* names[] = {"Plane", "Axis", "Point"};
    return names[typeOf(k)];
}

const char* toolName(ConKind k) {
    static const char* names[] = {"Offset plane", "Plane at angle", "Tangent plane", "Midplane", "Plane through three points",
                                  "Axis through cylinder", "Axis through two points", "Axis through edge", "Point at vertex", "Point at centre of circle"};
    return names[(int)k];
}

bool picksPart(const Feature& f) {
    for (const ConRef& r : f.conRefs)
        if (r.onPart()) return true;
    return false;
}

Vector3 steady(Vector3 d) {
    d = Vector3Normalize(d);
    // the biggest part of it decides; up wins a tie, so a small change can't turn it round
    float x = std::fabs(d.x), y = std::fabs(d.y) + 1e-3f, z = std::fabs(d.z);
    float lead = y >= x && y >= z ? d.y : x >= z ? d.x : -d.z;
    return lead < 0 ? Vector3Negate(d) : d;
}

// ---------------------------------------------------------------------------
// Round faces and round edges, found again in the triangles
// ---------------------------------------------------------------------------
std::vector<std::array<int, 3>> neighbours(const std::vector<Tri>& tris) {
    struct Key {
        float x, y, z;
        bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct Hash {
        size_t operator()(const Key& k) const {
            uint32_t b[3];
            std::memcpy(b, &k, sizeof b);
            return (b[0] * 73856093u) ^ (b[1] * 19349663u) ^ (size_t)(b[2] * 83492791u);
        }
    };
    std::unordered_map<Key, uint32_t, Hash> ids;
    std::unordered_map<uint64_t, std::pair<int, int>> open;  // side -> triangle and which of its sides
    ids.reserve(tris.size());
    open.reserve(tris.size() * 2);
    std::vector<std::array<int, 3>> next(tris.size(), {-1, -1, -1});
    for (size_t t = 0; t < tris.size(); t++) {
        uint32_t v[3];
        for (int k = 0; k < 3; k++) v[k] = ids.insert({Key{tris[t][k].x + 0.0f, tris[t][k].y + 0.0f, tris[t][k].z + 0.0f}, (uint32_t)ids.size()}).first->second;
        for (int k = 0; k < 3; k++) {
            uint32_t a = v[k], b = v[(k + 1) % 3];
            uint64_t key = ((uint64_t)std::min(a, b) << 32) | std::max(a, b);
            auto [it, fresh] = open.insert({key, {(int)t, k}});
            if (fresh) continue;
            next[t][k] = it->second.first;
            next[it->second.first][it->second.second] = (int)t;
        }
    }
    return next;
}

namespace {

Vector3 cross(const Tri& t) { return Vector3CrossProduct(Vector3Subtract(t[1], t[0]), Vector3Subtract(t[2], t[0])); }

void frameOf(Vector3 n, Vector3& u, Vector3& v) {
    u = Vector3Normalize(Vector3CrossProduct(std::fabs(n.y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0}, n));
    v = Vector3CrossProduct(n, u);
}

// Solves the 3 x 3 equations m x = r. False when they don't have one answer.
bool solve3(double m[3][3], double r[3], double x[3]) {
    for (int c = 0; c < 3; c++) {
        int p = c;
        for (int k = c + 1; k < 3; k++) if (std::fabs(m[k][c]) > std::fabs(m[p][c])) p = k;
        if (std::fabs(m[p][c]) < 1e-12) return false;
        for (int j = 0; j < 3; j++) std::swap(m[c][j], m[p][j]);
        std::swap(r[c], r[p]);
        for (int k = 0; k < 3; k++) {
            if (k == c) continue;
            double f = m[k][c] / m[c][c];
            for (int j = 0; j < 3; j++) m[k][j] -= f * m[c][j];
            r[k] -= f * r[c];
        }
    }
    for (int c = 0; c < 3; c++) x[c] = r[c] / m[c][c];
    return true;
}

struct Facet {  // one flat strip of a round face, seen along the axis
    Vector2 n;       // the way it faces
    float   offset;  // its line: n . p = offset
    std::vector<Vector2> pts;
    std::vector<int>     tris;
};

// Centre and distance to the strips (negative inside a hole) that fit these best
bool fit(const std::vector<const Facet*>& list, Vector2& c, float& apothem) {
    double m[3][3] = {}, r[3] = {}, x[3];
    for (const Facet* f : list) {
        double row[3] = {f->n.x, f->n.y, 1};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) m[i][j] += row[i] * row[j];
            r[i] += row[i] * f->offset;
        }
    }
    if (!solve3(m, r, x)) return false;
    c = {(float)x[0], (float)x[1]};
    apothem = (float)x[2];
    return true;
}

}  // namespace

bool roundAt(const std::vector<Tri>& tris, const std::vector<std::array<int, 3>>& next, int seed, Round& out) {
    if (seed < 0 || seed >= (int)tris.size()) return false;
    const Vector3 n0 = Vector3Normalize(cross(tris[seed]));
    if (Vector3Length(n0) < 0.5f) return false;
    const float d0 = Vector3DotProduct(tris[seed][0], n0);
    auto normal = [&](int t) { return Vector3Normalize(cross(tris[t])); };
    auto sliver = [&](int t) { return Vector3Length(cross(tris[t])) < 2e-5f; };  // its normal says nothing
    auto inPlane = [&](int t, Vector3 n, float d) {
        for (const Vector3& p : tris[t]) if (std::fabs(Vector3DotProduct(p, n) - d) > 1e-3f) return false;
        return sliver(t) || Vector3DotProduct(normal(t), n) > 0.99999f;
    };
    // the strips beside the one that was picked give the ways the axis can go
    std::vector<Vector3> axes;
    {
        std::set<int> seen = {seed};
        std::vector<int> todo = {seed};
        while (!todo.empty()) {
            int t = todo.back();
            todo.pop_back();
            for (int o : next[t]) {
                if (o < 0 || !seen.insert(o).second) continue;
                if (inPlane(o, n0, d0)) { todo.push_back(o); continue; }
                if (sliver(o)) continue;
                Vector3 n = normal(o);
                if (Vector3DotProduct(n, n0) < 0.75f) continue;
                Vector3 a = steady(Vector3CrossProduct(n0, n));
                bool known = false;
                for (const Vector3& b : axes) known = known || Vector3DotProduct(a, b) > 0.9999f;
                if (!known) axes.push_back(a);
            }
        }
    }
    for (Vector3 axis : axes) {
        for (Vector3 w : {Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}})
            if (std::fabs(Vector3DotProduct(axis, w)) > 0.999999f) axis = steady(w);
        Vector3 u, v;
        frameOf(axis, u, v);
        auto flat = [&](Vector3 p) { return Vector2{Vector3DotProduct(p, u), Vector3DotProduct(p, v)}; };
        // strip by strip outwards, as long as they stand along the axis and turn gently
        std::vector<Facet> facets;
        std::vector<int> stripOf(0);
        std::unordered_map<int, int> strip;  // triangle -> its strip
        std::vector<int> starts = {seed};
        for (size_t s = 0; s < starts.size() && facets.size() < 400; s++) {
            if (strip.count(starts[s])) continue;
            Vector3 n = normal(starts[s]);
            float d = Vector3DotProduct(tris[starts[s]][0], n);
            Facet f;
            f.n = Vector2Normalize(flat(n));
            f.offset = d;
            int id = (int)facets.size();
            std::vector<int> todo = {starts[s]};
            strip[starts[s]] = id;
            while (!todo.empty()) {
                int t = todo.back();
                todo.pop_back();
                f.tris.push_back(t);
                for (const Vector3& p : tris[t]) f.pts.push_back(flat(p));
                for (int o : next[t]) {
                    if (o < 0 || strip.count(o)) continue;
                    if (inPlane(o, n, d)) { strip[o] = id; todo.push_back(o); continue; }
                    if (sliver(o)) continue;
                    Vector3 m = normal(o);
                    if (std::fabs(Vector3DotProduct(m, axis)) < 2e-3f && Vector3DotProduct(m, n) > 0.75f) starts.push_back(o);
                }
            }
            facets.push_back(std::move(f));
        }
        // three strips give a cylinder; keep the one that most others are on (a flat side that runs into a rounding isn't)
        auto on = [&](const Facet& f, Vector2 c, float a, float r) {
            float tol = 0.003f * r + 0.002f;
            if (std::fabs(f.offset - Vector2DotProduct(f.n, c) - a) > tol) return false;
            for (Vector2 p : f.pts) if (Vector2Distance(p, c) > r + tol) return false;
            return true;
        };
        std::vector<const Facet*> best;
        const size_t near = std::min<size_t>(facets.size(), 9);
        for (size_t i = 1; i < near; i++)
            for (size_t j = i + 1; j < near; j++) {
                const Facet *f[3] = {&facets[0], &facets[i], &facets[j]};
                float c01 = Vector2DotProduct(f[0]->n, f[1]->n), c02 = Vector2DotProduct(f[0]->n, f[2]->n), c12 = Vector2DotProduct(f[1]->n, f[2]->n);
                float step = std::max({c01, c02, c12});  // the smallest turn between two of them
                if (step > 0.99999f) continue;
                Vector2 c;
                float a;
                if (!fit({f[0], f[1], f[2]}, c, a) || std::fabs(a) < 1e-3f || std::fabs(a) > 1e5f) continue;
                float r = std::fabs(a) / std::cos(std::acos(std::min(step, 1.0f)) / 2);
                std::vector<const Facet*> list;
                for (const Facet& g : facets) if (on(g, c, a, r)) list.push_back(&g);
                if (list.size() > best.size() && list[0] == &facets[0]) best = list;
            }
        if (best.size() < 3) continue;
        Vector2 c;
        float a;
        if (!fit(best, c, a)) continue;
        // A flat side between two rounded corners touches a circle together with the first strip on either side. Those are far too
        // narrow for a circle that size: one beside the picked strip must be as wide as it should be.
        float rim = 0;
        for (const Facet* f : best) for (Vector2 p : f->pts) rim = std::max(rim, Vector2Distance(p, c));
        const float full = 2 * std::sqrt(std::max(0.0f, rim * rim - a * a));
        bool even = false;
        for (const Facet* f : best) {
            float from = 1e30f, to = -1e30f;
            for (Vector2 p : f->pts) { float w = p.y * f->n.x - p.x * f->n.y; from = std::min(from, w); to = std::max(to, w); }
            even = even || (f != &facets[0] && to - from > 0.8f * full);
        }
        if (!even) continue;
        // the corners of the strips are on the real cylinder
        double sum = 0;
        size_t count = 0;
        float lo = 1e30f, hi = -1e30f;
        for (const Facet* f : best) {
            float far = 0;
            for (Vector2 p : f->pts) far = std::max(far, Vector2Distance(p, c));
            sum += far;
            count++;
            for (int t : f->tris)
                for (const Vector3& p : tris[t]) { float h = Vector3DotProduct(p, axis); lo = std::min(lo, h); hi = std::max(hi, h); }
        }
        out.dir    = axis;
        out.radius = (float)(sum / (double)count);
        out.half   = (hi - lo) / 2;
        out.centre = Vector3Add(Vector3Add(Vector3Scale(u, c.x), Vector3Scale(v, c.y)), Vector3Scale(axis, (lo + hi) / 2));
        return true;
    }
    return false;
}

bool circleOf(const std::vector<std::pair<Vector3, Vector3>>& pieces, std::pair<Vector3, Vector3> picked, Circle& out) {
    auto same = [](Vector3 p, Vector3 q) { return Vector3Distance(p, q) < 1e-3f; };
    auto [a, b] = picked;
    std::vector<Vector3> best;
    Vector3 bestN{0, 1, 0};
    for (const auto& [p, q] : pieces)
        for (int side = 0; side < 2; side++) {  // a piece that carries on from one of the ends: three points of the circle
            Vector3 near = side ? q : p, far = side ? p : q;
            if (!(same(near, a) && !same(far, b)) && !(same(near, b) && !same(far, a))) continue;
            Vector3 ab = Vector3Subtract(b, a), ac = Vector3Subtract(far, a), n = Vector3CrossProduct(ab, ac);
            float nn = Vector3DotProduct(n, n);
            if (nn < 1e-6f * Vector3DotProduct(ab, ab) * Vector3DotProduct(ac, ac)) continue;  // straight on
            Vector3 centre = Vector3Add(a, Vector3Scale(Vector3Add(Vector3Scale(Vector3CrossProduct(n, ab), Vector3DotProduct(ac, ac)),
                                                                   Vector3Scale(Vector3CrossProduct(ac, n), Vector3DotProduct(ab, ab))), 0.5f / nn));
            float r = Vector3Distance(centre, a);
            n = Vector3Normalize(n);
            std::vector<Vector3> on;
            for (const auto& [p2, q2] : pieces)
                for (Vector3 w : {p2, q2}) {
                    Vector3 d = Vector3Subtract(w, centre);
                    if (std::fabs(Vector3Length(d) - r) > 0.01f * r + 0.002f || std::fabs(Vector3DotProduct(d, n)) > 0.01f * r + 0.002f) continue;
                    bool known = false;
                    for (const Vector3& k : on) known = known || same(k, w);
                    if (!known) on.push_back(w);
                }
            if (on.size() > best.size()) { best = on; bestN = n; }
        }
    if (best.size() < 4) return false;
    // all its points together give the centre best
    auto fit = [&](const std::vector<Vector3>& pts, Circle& c) {
        Vector3 u, v, mid{0, 0, 0};
        for (const Vector3& p : pts) mid = Vector3Add(mid, Vector3Scale(p, 1.0f / (float)pts.size()));
        frameOf(bestN, u, v);
        double m[3][3] = {}, rhs[3] = {}, x[3];
        for (const Vector3& p : pts) {
            Vector3 d = Vector3Subtract(p, mid);
            double px = Vector3DotProduct(d, u), py = Vector3DotProduct(d, v), row[3] = {px, py, 1}, z = px * px + py * py;
            for (int i = 0; i < 3; i++) {
                for (int j = 0; j < 3; j++) m[i][j] += row[i] * row[j];
                rhs[i] += row[i] * z;
            }
        }
        if (!solve3(m, rhs, x)) return false;
        double cx = x[0] / 2, cy = x[1] / 2;
        c.centre = Vector3Add(mid, Vector3Add(Vector3Scale(u, (float)cx), Vector3Scale(v, (float)cy)));
        c.normal = steady(bestN);
        c.radius = (float)std::sqrt(std::max(0.0, x[2] + cx * cx + cy * cy));
        return true;
    };
    if (!fit(best, out)) return false;
    // At the end of a thread the arc runs on into a curve that slowly leaves it: without those points the rest is right on one circle.
    std::vector<Vector3> left = best;
    for (Circle c = out; left.size() >= 6 && left.size() * 5 >= best.size() * 3;) {
        size_t worst = 0;
        float most = 0;
        for (size_t k = 0; k < left.size(); k++)
            if (const float d = std::fabs(Vector3Distance(left[k], c.centre) - c.radius); d > most) { most = d; worst = k; }
        if (most < 0.001f) { out = c; break; }
        left.erase(left.begin() + worst);
        if (!fit(left, c)) break;
    }
    return true;
}

// Straight up from the axis; for an upright one, along X.
static Vector3 tangentZero(Vector3 dir) {
    Vector3 up = {0, 1, 0};
    Vector3 z = Vector3Subtract(up, Vector3Scale(dir, Vector3DotProduct(up, dir)));
    if (Vector3Length(z) < 0.05f) z = Vector3Subtract({1, 0, 0}, Vector3Scale(dir, dir.x));
    return Vector3Normalize(z);
}

SketchPlane againstRound(Vector3 touch, Vector3 n, Vector3 axis) {
    SketchPlane p;
    p.origin = touch;
    p.n = Vector3Normalize(n);
    p.u = Vector3Normalize(Vector3Subtract(axis, Vector3Scale(p.n, Vector3DotProduct(axis, p.n))));
    p.v = Vector3CrossProduct(p.n, p.u);
    return p;
}

float tangentAngle(const Round& r, Vector3 point) {
    Vector3 d = Vector3Subtract(point, r.centre), z = tangentZero(r.dir), side = Vector3CrossProduct(r.dir, z);
    return std::atan2(Vector3DotProduct(d, side), Vector3DotProduct(d, z)) * RAD2DEG;
}

// ---------------------------------------------------------------------------
// From what was picked to where the plane, axis or point is
// ---------------------------------------------------------------------------
namespace {

struct Found {  // what one selection turned out to be
    int         fits = 0;
    SketchPlane plane;
    Vector3     a{0, 0, 0}, b{0, 0, 0};  // a line
    Vector3     point{0, 0, 0};
    Round       round;
    bool        sized = false;
    Vector3     centre{0, 0, 0};
    float       halfU = 0, halfV = 0;
};

// The size of a set of points, seen on the plane
void sizeOn(const SketchPlane& p, const std::vector<Vector3>& pts, Vector3& centre, float& halfU, float& halfV) {
    Vector2 lo = {1e30f, 1e30f}, hi = {-1e30f, -1e30f};
    for (const Vector3& q : pts) { lo = Vector2Min(lo, p.to2D(q)); hi = Vector2Max(hi, p.to2D(q)); }
    if (lo.x > hi.x) return;
    centre = p.to3D(Vector2Scale(Vector2Add(lo, hi), 0.5f));
    halfU = (hi.x - lo.x) / 2;
    halfV = (hi.y - lo.y) / 2;
}

const char* wanted(int fits) {
    return fits & FitPlane ? "a flat face or a plane" : fits & FitRound ? "a round face" : fits & FitLine ? "a straight edge, a line or an axis"
         : fits & FitPoint ? "a corner or a point" : "a round edge";
}

}  // namespace

bool resolve(const Document& doc, const Feature& f, const std::map<int, ConGeom>& made, const refs::Tracker& track, const Bodies& bodies,
             ConGeom& out, std::vector<EdgeRef>& picks, std::vector<EdgeRef>& lost, std::string& error) {
    out = ConGeom{};
    out.type = typeOf(f.conKind);
    picks = f.edges;
    const int slots = slotCount(f.conKind);
    picks.resize(std::max<size_t>(picks.size(), f.conRefs.size()));
    std::vector<Found> found(slots);
    const int me = doc.indexOf(f.id);

    for (int k = 0; k < slots; k++) {
        const int want = slotFits(f.conKind, k);
        const ConRef ref = k < (int)f.conRefs.size() ? f.conRefs[k] : ConRef{};
        Found& w = found[k];
        // a sketch or another construction feature it stands on, or why that can't be used
        auto usable = [&](const Feature* g) {
            if (!g) error = "What it was made from is deleted: edit it and pick again";
            else if (g->suppressed) error = g->name + " is switched off";
            else if (doc.indexOf(g->id) > me) error = g->name + " comes later in the timeline";
            return error.empty();
        };
        switch (ref.kind) {
        case ConRef::None: error = std::string("Click ") + wanted(want); return false;
        case ConRef::Origin:
            if (ref.id >= 0 && ref.id <= 2) { w.fits = FitPlane; w.plane = ref.id == 0 ? topPlane() : ref.id == 1 ? frontPlane() : rightPlane(); }
            else if (ref.id <= 5) { w.fits = FitLine; w.b = userAxis(ref.id - 3); }
            else w.fits = FitPoint;
            break;
        case ConRef::Feature: {
            const Feature* g = doc.find(ref.id);
            if (!usable(g)) return false;
            auto it = made.find(ref.id);
            if (it == made.end()) { error = g->name + " has an error"; return false; }
            const ConGeom& c = it->second;
            w.plane = c.plane;
            w.point = w.a = c.plane.origin;
            w.b = Vector3Add(w.a, c.plane.n);
            w.fits = c.type == ConGeom::Plane ? FitPlane : c.type == ConGeom::Axis ? FitLine : FitPoint;
            w.sized = c.sized; w.centre = c.centre; w.halfU = c.halfU; w.halfV = c.halfV;
            break;
        }
        case ConRef::SketchLine: case ConRef::SketchPoint: {
            const Feature* g = doc.find(ref.id);
            if (!usable(g)) return false;
            SketchRef r;
            r.shape = ref.shape; r.index = ref.index;
            Vector2 a, b;
            if (ref.kind == ConRef::SketchLine) {
                r.kind = RefKind::Line;
                if (!refLine(*g, r, a, b)) { error = "The line it was made from is gone from " + g->name; return false; }
                w.fits = FitLine;
                w.a = g->plane.to3D(a); w.b = g->plane.to3D(b);
                w.sized = true; w.centre = Vector3Scale(Vector3Add(w.a, w.b), 0.5f); w.halfU = Vector3Distance(w.a, w.b) / 2;
            } else {
                r.kind = RefKind::Point;
                if (!refPoint(*g, r, a)) { error = "The point it was made from is gone from " + g->name; return false; }
                w.fits = FitPoint | FitCircle;
                w.point = g->plane.to3D(a);
            }
            break;
        }
        default: {  // somewhere on the part
            EdgeRef& pick = picks[k];
            // the body it was on first
            Bodies order;
            for (const auto& b : bodies) if (b.first == ref.body) order.insert(order.begin(), b); else order.push_back(b);
            const bool face = ref.kind == ConRef::Face || ref.kind == ConRef::Round;
            auto gone = [&](const char* what) {
                error = std::string("The ") + what + " it was made from is gone" + (pick.names.empty() ? "" : " (" + track.reason(pick) + ")") + ": edit it and pick again";
                lost.push_back(pick);
                return false;
            };
            if (face) {
                refs::FaceHit hit;
                if (pick.names.empty() && !track.nameFace(pick, pick.a, pick.n1, order, ref.kind == ConRef::Face)) return gone(ref.kind == ConRef::Face ? "face" : "round face");
                if (!track.findFace(pick, order, hit)) return gone(ref.kind == ConRef::Face ? "face" : "round face");
                pick.a = pick.b = hit.centre;
                pick.n1 = hit.normal;
                if (ref.kind == ConRef::Face) {
                    w.fits = FitPlane;
                    w.plane = planeFromFace(hit.centre, hit.normal);
                    std::vector<Vector3> pts;
                    for (const auto& t : hit.tris) pts.insert(pts.end(), t.begin(), t.end());
                    w.sized = true;
                    sizeOn(w.plane, pts, w.centre, w.halfU, w.halfV);
                } else {
                    std::vector<Tri> tris = track.triangles(hit.body, bodies);
                    if (!roundAt(tris, neighbours(tris), hit.tri, w.round)) { error = "The face it was made from isn't round any more: edit it and pick again"; lost.push_back(pick); return false; }
                    w.fits = FitRound;
                }
                break;
            }
            EdgeRef now;
            std::vector<std::pair<Vector3, Vector3>> curve;
            if (!track.findEdge(pick, order, now, curve)) return gone(ref.kind == ConRef::Corner ? "corner" : "edge");
            if (ref.kind == ConRef::Circle) {
                Circle c;
                if (!circleOf(curve, {now.a, now.b}, c)) { error = "The edge it was made from isn't round any more: edit it and pick again"; lost.push_back(pick); return false; }
                w.fits = FitCircle | FitPoint;
                w.point = c.centre;
            } else if (ref.kind == ConRef::Corner) {
                w.fits = FitPoint;
                w.point = now.a;
            } else {
                w.fits = FitLine;
                w.a = now.a; w.b = now.b;
                w.sized = true; w.centre = Vector3Scale(Vector3Add(w.a, w.b), 0.5f); w.halfU = Vector3Distance(w.a, w.b) / 2;
            }
            pick.a = now.a; pick.b = now.b; pick.n1 = now.n1; pick.n2 = now.n2;
        }
        }
        if (!(w.fits & want)) { error = std::string("It needs ") + wanted(want); return false; }
    }

    const Found& w = found[0];
    auto plane = [&](Vector3 point, Vector3 normal) { out.plane = planeFromFace(point, normal); };
    auto axis = [&](Vector3 point, Vector3 dir) {
        out.plane.n = dir;
        frameOf(dir, out.plane.u, out.plane.v);
        out.plane.origin = Vector3Subtract(point, Vector3Scale(dir, Vector3DotProduct(point, dir)));  // the spot nearest the origin
    };
    auto size = [&](Vector3 centre, float u, float v) { out.sized = true; out.centre = centre; out.halfU = u; out.halfV = v; };

    switch (f.conKind) {
    case ConKind::OffsetPlane: {
        Vector3 by = Vector3Scale(w.plane.n, f.distance);
        out.plane = w.plane;
        out.plane.origin = Vector3Add(out.plane.origin, by);
        if (w.sized) size(Vector3Add(w.centre, by), w.halfU, w.halfV);
        break;
    }
    case ConKind::AnglePlane: {
        Vector3 d = steady(Vector3Subtract(w.b, w.a)), up = {0, 1, 0};
        if (Vector3Distance(w.a, w.b) < 1e-5f) { error = "The line has no length"; return false; }
        // 0 degrees: as level as a plane through this line can be (an upright line: facing the front)
        Vector3 zero = Vector3Subtract(up, Vector3Scale(d, Vector3DotProduct(up, d)));
        if (Vector3Length(zero) < 0.05f) zero = Vector3Subtract({0, 0, 1}, Vector3Scale(d, d.z));
        out.plane.u = d;
        out.plane.n = Vector3Normalize(Vector3RotateByAxisAngle(Vector3Normalize(zero), d, f.angle * DEG2RAD));
        out.plane.v = Vector3CrossProduct(out.plane.n, d);
        out.plane.origin = Vector3Subtract(w.a, Vector3Scale(d, Vector3DotProduct(w.a, d)));
        if (w.sized) size(w.centre, w.halfU, w.halfU);
        break;
    }
    case ConKind::TangentPlane: {
        Vector3 n = Vector3Normalize(Vector3RotateByAxisAngle(tangentZero(w.round.dir), w.round.dir, f.angle * DEG2RAD));
        Vector3 touch = Vector3Add(w.round.centre, Vector3Scale(n, w.round.radius));
        plane(touch, n);
        out.around = steady(w.round.dir);
        bool along = std::fabs(Vector3DotProduct(out.plane.u, w.round.dir)) > 0.7f;
        size(touch, along ? w.round.half : w.round.radius, along ? w.round.radius : w.round.half);
        break;
    }
    case ConKind::MidPlane: {
        const Found& o = found[1];
        Vector3 n1 = w.plane.n, n2 = o.plane.n;
        float d1 = Vector3DotProduct(w.plane.origin, n1), d2 = Vector3DotProduct(o.plane.origin, n2), facing = Vector3DotProduct(n1, n2);
        // halfway between them, or through the middle of the angle between them (there are two ways to do that)
        float s = facing > 0.99999f ? 1.0f : facing < -0.99999f ? -1.0f : f.holeFlip ? 1.0f : -1.0f;
        Vector3 n = Vector3Add(n1, Vector3Scale(n2, s));
        float len = Vector3Length(n);
        if (len < 1e-6f) { error = "These two planes have no middle"; return false; }
        n = Vector3Scale(n, 1 / len);
        out.twoWays = std::fabs(facing) <= 0.99999f;
        float at = (d1 + s * d2) / len;
        plane(Vector3Scale(n, at), n);
        if (w.sized && o.sized) {
            Vector3 mid = Vector3Scale(Vector3Add(w.centre, o.centre), 0.5f);
            mid = Vector3Subtract(mid, Vector3Scale(n, Vector3DotProduct(mid, n) - at));
            float a = std::max(w.halfU, o.halfU), b = std::max(w.halfV, o.halfV);
            if (std::fabs(facing) < 0.99999f) a = b = std::max(a, b);
            size(mid, a, b);
        }
        break;
    }
    case ConKind::PointsPlane: {
        Vector3 a = w.point, b = found[1].point, c = found[2].point;
        Vector3 ab = Vector3Subtract(b, a), ac = Vector3Subtract(c, a), n = Vector3CrossProduct(ab, ac);
        if (Vector3Length(n) < 1e-4f * Vector3Length(ab) * Vector3Length(ac) + 1e-9f) { error = "The three points are on one line: pick another point"; return false; }
        plane(a, steady(n));
        Vector3 centre;
        float u = 0, v = 0;
        sizeOn(out.plane, {a, b, c}, centre, u, v);
        size(centre, u, v);
        break;
    }
    case ConKind::CylinderAxis:
        axis(w.round.centre, w.round.dir);
        size(w.round.centre, w.round.half, 0);
        break;
    case ConKind::PointsAxis: {
        Vector3 d = Vector3Subtract(found[1].point, w.point);
        if (Vector3Length(d) < 1e-4f) { error = "The two points are in the same place: pick another point"; return false; }
        axis(w.point, Vector3Normalize(d));
        size(Vector3Scale(Vector3Add(w.point, found[1].point), 0.5f), Vector3Length(d) / 2, 0);
        break;
    }
    case ConKind::EdgeAxis: {
        Vector3 d = Vector3Subtract(w.b, w.a);
        if (Vector3Length(d) < 1e-5f) { error = "The line has no length"; return false; }
        axis(w.a, steady(d));
        if (w.sized) size(w.centre, w.halfU, 0);
        break;
    }
    case ConKind::VertexPoint: case ConKind::CentrePoint:
        out.plane = topPlane();
        out.plane.origin = w.point;
        size(w.point, 0, 0);
        break;
    }
    return true;
}

}  // namespace con
