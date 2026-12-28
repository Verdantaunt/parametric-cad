#include "SheetMetal.h"

#include "raymath.h"

#include <manifold/cross_section.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <sstream>

using manifold::CrossSection;
using manifold::Manifold;
using manifold::Polygons;
using manifold::SimplePolygon;
using manifold::vec3;

namespace sheet {

namespace {

struct D2 {
    double x = 0, y = 0;
};
D2     operator+(D2 a, D2 b) { return {a.x + b.x, a.y + b.y}; }
D2     operator-(D2 a, D2 b) { return {a.x - b.x, a.y - b.y}; }
D2     operator*(D2 a, double s) { return {a.x * s, a.y * s}; }
double dot(D2 a, D2 b) { return a.x * b.x + a.y * b.y; }
double len(D2 a) { return std::sqrt(dot(a, a)); }
D2     unit(D2 a) {
    double l = len(a);
    return l > 0 ? a * (1 / l) : D2{1, 0};
}
D2 d2(Vector2 v) { return {v.x, v.y}; }

// A rigid placement: p -> m * p + c (3x3 matrix in rows, then the shift)
struct Aff {
    double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    double c[3] = {0, 0, 0};
    vec3 operator()(vec3 p) const {
        return {m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + c[0], m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + c[1],
                m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + c[2]};
    }
};
Aff compose(const Aff& A, const Aff& B) {  // A after B
    Aff r;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) r.m[i][j] = A.m[i][0] * B.m[0][j] + A.m[i][1] * B.m[1][j] + A.m[i][2] * B.m[2][j];
        r.c[i] = A.m[i][0] * B.c[0] + A.m[i][1] * B.c[1] + A.m[i][2] * B.c[2] + A.c[i];
    }
    return r;
}

CrossSection quad(D2 p0, D2 p1, D2 p2, D2 p3) {
    SimplePolygon sp = {{p0.x, p0.y}, {p1.x, p1.y}, {p2.x, p2.y}, {p3.x, p3.y}};
    double area = 0;
    for (size_t i = 0; i < 4; i++) area += sp[i].x * sp[(i + 1) % 4].y - sp[(i + 1) % 4].x * sp[i].y;
    if (area < 0) std::reverse(sp.begin(), sp.end());
    return CrossSection(Polygons{sp}, CrossSection::FillRule::Positive);
}

const double kBig = 1e5;  // "endless" for half planes; parts are far smaller

// Everything between s0 and s1 from the line through o along a (s measured along d)
CrossSection band(D2 o, D2 a, D2 d, double s0, double s1) {
    return quad(o + a * -kBig + d * s0, o + a * kBig + d * s0, o + a * kBig + d * s1, o + a * -kBig + d * s1);
}

bool inside(const CrossSection& cs, D2 p) {
    bool in = false;
    for (const SimplePolygon& poly : cs.ToPolygons())
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
            const auto &pi = poly[i], &pj = poly[j];
            if ((pi.y > p.y) != (pj.y > p.y) && p.x < (pj.x - pi.x) * (p.y - pi.y) / (pj.y - pi.y) + pi.x) in = !in;
        }
    return in;
}

bool touches(const CrossSection& a, const CrossSection& b) {
    if (a.IsEmpty() || b.IsEmpty()) return false;
    return (a ^ b.Offset(0.01, CrossSection::JoinType::Miter)).Area() > 1e-6;
}

}  // namespace

struct Layout::Impl {
    struct Region {
        CrossSection area;
        CrossSection whole;  // the area before flanges cut it back and slots were cut in it (to find what is where)
        int          parentBend = -1;
        Aff          M;  // flat-pattern point (x, y, z up through the sheet) -> folded, in the plate's frame
        bool         placed = false;
    };
    struct Bend {
        D2           o, a, d;  // the zone starts on the line through o along a and runs W along d (into the moving side)
        double       W = 0, theta = 0, R = 0;  // flat width, angle (radians), inside radius
        bool         down = false;
        int          parent = 0, child = 0;
        CrossSection strip;
        int          featureId = 0;
    };
    double              t = 1.5, R = 1.5, k = 0.44;
    std::vector<Region> regions;
    std::vector<Bend>   bends;
    CrossSection        flat;
    // What later steps cut out of the sheet (readCuts): right through, on the flat pattern, and the rest (countersinks, pockets)
    // as solids per face, x and y on the flat pattern and z up through the sheet.
    // And what was added in line with a face, right through as well: `grown`, by face.
    bool                               hasCuts = false;
    CrossSection                       through;
    std::vector<CrossSection>          grown;
    std::vector<std::vector<Manifold>> partial;

    // A point of bend b's zone (strip) or beyond it (child side), into the frame of the face it bends from.
    CrossSection areaOf(size_t face) const { return hasCuts && face < grown.size() && !grown[face].IsEmpty() ? regions[face].area + grown[face] : regions[face].area; }
    CrossSection flatNow() const {
        std::vector<CrossSection> all = {flat};
        if (hasCuts) for (const CrossSection& g : grown) if (!g.IsEmpty()) all.push_back(g);
        const CrossSection sum = all.size() == 1 ? flat : CrossSection::BatchBoolean(all, manifold::OpType::Add);
        return hasCuts ? sum - through : sum;
    }
    vec3 fold(const Bend& b, vec3 p, bool strip) const {
        D2     q = D2{p.x, p.y} - b.o;
        double s = dot(q, b.d), u = dot(q, b.a), z = p.z;
        const double R = b.R;
        double X, Z;
        if (strip) {
            double phi = b.W > 0 ? std::clamp(s, 0.0, b.W) / b.W * b.theta : b.theta;
            if (!b.down) { double r = R + t - z; X = r * std::sin(phi); Z = t + R - r * std::cos(phi); }
            else         { double r = R + z;     X = r * std::sin(phi); Z = -R + r * std::cos(phi); }
        } else {
            double e = s - b.W, th = b.theta;
            if (!b.down) { double r = R + t - z; X = r * std::sin(th) + e * std::cos(th); Z = t + R - r * std::cos(th) + e * std::sin(th); }
            else         { double r = R + z;     X = r * std::sin(th) + e * std::cos(th); Z = -R + r * std::cos(th) - e * std::sin(th); }
        }
        D2 f = b.o + b.d * X + b.a * u;
        return {f.x, f.y, Z};
    }
    // A point of one piece of a bent strip (from `from` to `to` of it, 0..1). The pieces are flat, so everything on one is
    // folded along a straight line between where its two ends go.
    vec3 foldPiece(const Bend& b, vec3 p, double from, double to) const {
        const D2 q = D2{p.x, p.y} - b.o, side = b.o + b.a * dot(q, b.a);
        double x = std::clamp((dot(q, b.d) / b.W - from) / (to - from), 0.0, 1.0);
        x = x < 1e-5 ? 0 : x > 1 - 1e-5 ? 1 : x;  // on the line where two pieces meet
        const D2 e0 = side + b.d * (from * b.W), e1 = side + b.d * (to * b.W);
        const vec3 p0 = fold(b, {e0.x, e0.y, p.z}, true), p1 = fold(b, {e1.x, e1.y, p.z}, true);
        return p0 * (1 - x) + p1 * x;
    }
    // The other way: from the frame of the face it bends from, back onto the flat pattern.
    vec3 unfoldPiece(const Bend& b, vec3 p, double from, double to) const {
        const D2     q = D2{p.x, p.y} - b.o;
        const double X = dot(q, b.d), u = dot(q, b.a), c = b.down ? p.z + b.R : t + b.R - p.z;
        const double a0 = from * b.theta, a1 = to * b.theta;
        double phi = std::atan2(X, c);
        while (phi < (a0 + a1) / 2 - PI) phi += 2 * PI;
        phi = std::clamp(phi, a0, a1);
        const double s0 = std::sin(phi - a0), s1 = std::sin(a1 - phi), x = s0 + s1 > 1e-12 ? s0 / (s0 + s1) : 0;
        const double shrunk = std::hypot((1 - x) * std::sin(a0) + x * std::sin(a1), (1 - x) * std::cos(a0) + x * std::cos(a1));
        const double r = std::hypot(X, c) / shrunk, z = b.down ? r - b.R : t + b.R - r;
        const D2 f = b.o + b.d * ((from + (to - from) * x) * b.W) + b.a * u;
        return {f.x, f.y, z};
    }
    Aff childPlacement(const Bend& b) const {
        vec3 o = fold(b, {0, 0, 0}, false), ex = fold(b, {1, 0, 0}, false), ey = fold(b, {0, 1, 0}, false), ez = fold(b, {0, 0, 1}, false);
        Aff r;
        vec3 cols[3] = {ex - o, ey - o, ez - o};
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) r.m[i][j] = cols[j][i];
        r.c[0] = o.x; r.c[1] = o.y; r.c[2] = o.z;
        return r;
    }
    int regionAt(D2 p) const {
        for (size_t i = 0; i < regions.size(); i++)
            if (inside(regions[i].whole, p)) return (int)i;
        return -1;
    }
};

float bendAllowance(float angleDeg, float R, float k, float t) { return angleDeg * PI / 180.0f * (R + k * t); }

int lastSheet(const Document& doc, int before) {
    int n = before < 0 ? (int)doc.features.size() : std::min(before, (int)doc.features.size());
    int id = -1;
    for (int i = 0; i < n; i++)
        if (doc.features[i].type == FeatureType::SheetMetal && !doc.features[i].suppressed) id = doc.features[i].id;
    return id;
}

// Joins what is so close that only rounding keeps it apart
static CrossSection closed(const CrossSection& c) {
    return c.Offset(0.003, CrossSection::JoinType::Miter).Offset(-0.003, CrossSection::JoinType::Miter);
}

// Pieces a bend of this angle is made of
static int stepsOf(double theta) { return std::max(2, (int)std::ceil(theta * 180 / PI / 7.5 - 1e-6)); }

// Without the points that lie on a straight line between their neighbours
static SimplePolygon tidy(const SimplePolygon& in) {
    SimplePolygon out;
    for (const auto& v : in) if (out.empty() || std::hypot(v.x - out.back().x, v.y - out.back().y) > 1e-4) out.push_back(v);
    while (out.size() > 1 && std::hypot(out.front().x - out.back().x, out.front().y - out.back().y) < 1e-4) out.pop_back();
    for (bool more = true; more && out.size() > 3;) {
        more = false;
        SimplePolygon keep;
        const size_t n = out.size();
        for (size_t i = 0; i < n; i++) {
            const auto &a = keep.empty() ? out[(i + n - 1) % n] : keep.back(), &b = out[i], &c = out[(i + 1) % n];
            const double l = std::hypot(c.x - a.x, c.y - a.y);
            const bool on = l > 1e-9 && std::fabs((c.x - a.x) * (b.y - a.y) - (c.y - a.y) * (b.x - a.x)) / l < 1e-4 && (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y) > 0;
            if (on && !more) { more = true; continue; }
            keep.push_back(b);
        }
        out = keep;
    }
    return out;
}

static void outlineOf(const CrossSection& flat, Layout& L) {
    L.flatLoops.clear();
    L.flatW = L.flatH = 0;
    L.flatArea = flat.Area();
    double lo[2] = {1e30, 1e30}, hi[2] = {-1e30, -1e30};
    for (const SimplePolygon& loop : flat.ToPolygons()) {
        Polygon2 p;
        for (auto& v : tidy(loop)) {
            p.push_back({(float)v.x, (float)v.y});
            lo[0] = std::min(lo[0], v.x); hi[0] = std::max(hi[0], v.x);
            lo[1] = std::min(lo[1], v.y); hi[1] = std::max(hi[1], v.y);
        }
        if (p.size() > 2) L.flatLoops.push_back(p);
    }
    if (!L.flatLoops.empty()) { L.flatW = (float)(hi[0] - lo[0]); L.flatH = (float)(hi[1] - lo[1]); }
}

namespace {
// Where an edge ends: the edge it meets there, and what a flange on it has to know to be fitted to a flange on that one.
struct Corner {
    int    owner = -1, seg = 0;
    double turn = 0;        // how much the outline turns there (radians, positive = an outside corner)
    double length = 1e9;    // how long that edge is
    double base = 0;        // how far in from the corner of the plate this edge has begun already
    double h = 0, phi = 0;  // folded, seen along the edge: how far inside the plate's edge it is, and which way it goes (0 = straight out)
    double flat = 0;        // how far out from the plate's edge it is in the flat pattern
    bool   bend = false;    // there is a bend there, no edge
};
}  // namespace

std::vector<Feature::SheetEdge> sheetEdges(const Feature& g) {
    std::vector<Feature::SheetEdge> all;
    if (g.edgeSeg >= 0) all.push_back({g.edgeOwner, g.edgeSeg, g.edgeKey, g.edgeOf, g.edgeA, g.edgeB});
    all.insert(all.end(), g.moreEdges.begin(), g.moreEdges.end());
    return all;
}

void setSheetEdges(Feature& g, const std::vector<Feature::SheetEdge>& all) {
    const Feature::SheetEdge first = all.empty() ? Feature::SheetEdge{0, -1, 0} : all[0];
    g.edgeOwner = first.owner; g.edgeSeg = first.seg; g.edgeKey = first.key; g.edgeOf = first.of; g.edgeA = first.a; g.edgeB = first.b;
    g.moreEdges.assign(all.begin() + (all.empty() ? 0 : 1), all.end());
}

// The line a flange follows (nullptr: it has a height and an angle, or the line is gone)
static const Shape* profileOf(const Document& doc, const Feature& g) {
    if (const Feature* sk = g.sketchId < 0 ? nullptr : doc.find(g.sketchId); sk && sk->type == FeatureType::Sketch)
        for (const Shape& s : sk->shapes) if (s.id == g.shapeId) return &s;
    return nullptr;
}
static std::vector<D2> cornersOf(const Shape& line) {
    std::vector<D2> p;
    for (Vector2 v : line.pts) if (p.empty() || len(d2(v) - p.back()) > 1e-3) p.push_back(d2(v));
    return p;
}
static int profileSides(const Document& doc, const Feature& g) {
    const Shape* line = profileOf(doc, g);
    return line ? (int)cornersOf(*line).size() - 1 : 0;
}

// The line of a flange as seen along the edge `e`: x out from the edge, y up through the sheet, from its middle.
static std::string profileAt(const Document& doc, const Feature& g, const Layout& L, const std::function<Aff(int)>& placeOf, const Edge& e, std::vector<D2>& out) {
    const Shape* line = profileOf(doc, g);
    if (!line) return "The line it follows is gone. Delete this and make it again";
    if (shapeClosed(*line) || line->type != ShapeType::Polyline) return "It needs an open line to follow";
    for (float bulge : line->bulges) if (std::fabs(bulge) > 1e-5f) return "The profile must have straight sides only: its corners become the bends";
    const std::vector<D2> p = cornersOf(*line);
    if (p.size() < 2) return "The profile is too short";
    const SketchPlane& on = doc.find(g.sketchId)->plane;
    const D2 a = d2(e.a), b = d2(e.b), dir = unit(b - a), way = {dir.y, -dir.x}, mid = (a + b) * 0.5;
    const int face = L.impl->regionAt(mid + way * -1e-3);
    if (face < 0) return "This edge runs across a bend: pick an edge of one flat face";
    const Aff M = placeOf(face);
    const double half = L.t / 2.0;
    auto world = [&](vec3 q) {
        q = M(q);
        const double z = q.z - (L.below ? L.t : 0);
        const SketchPlane& pl = L.plane;
        return vec3{pl.origin.x + pl.u.x * q.x + pl.v.x * q.y + pl.n.x * z, pl.origin.y + pl.u.y * q.x + pl.v.y * q.y + pl.n.y * z, pl.origin.z + pl.u.z * q.x + pl.v.z * q.y + pl.n.z * z};
    };
    const vec3 o = world({mid.x, mid.y, half}), x = world({mid.x + way.x, mid.y + way.y, half}) - o, y = world({mid.x, mid.y, half + 1}) - o, along = manifold::la::cross(x, y);
    if (std::fabs(manifold::la::dot(along, vec3(on.n.x, on.n.y, on.n.z))) < 0.98) return "Draw the profile on a plane that stands square to the edge";
    for (D2 q : p) {
        const Vector3 w = on.to3D({(float)q.x, (float)q.y});
        const vec3 r = vec3(w.x, w.y, w.z) - o;
        out.push_back({manifold::la::dot(r, x), manifold::la::dot(r, y)});
    }
    if (len(out.back()) < len(out.front())) std::reverse(out.begin(), out.end());  // it begins at the end that is nearest to the edge
    return "";
}

bool layout(const Document& doc, int sheetId, Layout& L, std::string& error, int skip, int upTo) {
    L = Layout{};
    L.sheetId = sheetId;
    int si = doc.indexOf(sheetId);
    if (si < 0 || doc.features[si].type != FeatureType::SheetMetal) { error = "The sheet is missing"; return false; }
    const Feature& sf = doc.features[si];
    if (!(sf.sheetThickness > 0)) { error = "The thickness must be more than 0"; return false; }
    if (!(sf.bendRadius >= 0)) { error = "The bend radius can't be less than 0"; return false; }
    if (!(sf.kFactor >= 0 && sf.kFactor <= 1)) { error = "The K-factor must be between 0 and 1"; return false; }
    int ki = doc.indexOf(sf.sketchId);
    if (sf.convert && !sf.net) { error = "Click a flat face of the solid: that one stays where it is"; return false; }
    if (!sf.convert && (ki < 0 || ki >= si || doc.features[ki].type != FeatureType::Sketch)) { error = "Its sketch is missing"; return false; }
    const Feature& sk = sf.convert ? sf : doc.features[ki];

    auto impl = std::make_shared<Layout::Impl>();
    Layout::Impl& I = *impl;
    L.impl = impl;
    L.t = sf.sheetThickness; L.R = sf.bendRadius; L.k = sf.kFactor;
    I.t = L.t; I.R = L.R; I.k = L.k;
    L.plane = sf.convert ? sf.net->plane : sk.plane;
    L.below = sf.convert || sf.holeFlip;
    if (sf.convert) I.t = L.t = sf.net->t;
    const double t = I.t;

    // What the flanges need to know about the edges: which edge meets each end of it, and at what turn.
    std::map<std::pair<int, int>, std::array<std::vector<Corner>, 2>> corners;
    auto addEdge = [&](int owner, int seg, D2 a, D2 b, std::array<std::vector<Corner>, 2> at) {
        L.edges.push_back({owner, seg, {(float)a.x, (float)a.y}, {(float)b.x, (float)b.y}, false});
        corners[{owner, seg}] = std::move(at);
    };
    auto turnOf = [](D2 before, D2 after) { return std::atan2(before.x * after.y - before.y * after.x, dot(before, after)); };
    auto shapeOf = [](const std::vector<D2>& p) {
        SimplePolygon sp;
        for (D2 v : p) sp.push_back({v.x, v.y});
        return sp;
    };

    if (sf.convert) {
        // From a solid: its faces and bends are there. The sides of the faces are edges, except where a bend begins.
        for (const auto& f : sf.net->faces) { const CrossSection c(f, CrossSection::FillRule::Positive); I.regions.push_back({c, c, -1, Aff{}, false}); }
        for (const Net::Bend& b : sf.net->bends) {
            Layout::Impl::Bend bd;
            bd.o = {b.o.x, b.o.y}; bd.a = {b.a.x, b.a.y}; bd.d = {b.d.x, b.d.y};
            bd.W = b.W; bd.theta = b.theta; bd.R = b.R; bd.down = b.down; bd.parent = b.parent; bd.child = b.child; bd.featureId = sf.id;
            bd.strip = CrossSection(b.strip, CrossSection::FillRule::Positive);
            I.regions[b.child].parentBend = (int)I.bends.size();
            I.bends.push_back(bd);
        }
        int seg = 0;
        for (size_t r = 0; r < I.regions.size(); r++)
            for (const SimplePolygon& loop : I.regions[r].area.ToPolygons()) {
                const SimplePolygon p = tidy(loop);
                const int n = (int)p.size(), from = seg;
                double twice = 0;
                for (int i = 0; i < n; i++) twice += p[i].x * p[(i + 1) % n].y - p[(i + 1) % n].x * p[i].y;
                if (n < 3 || twice <= 0) continue;  // (a hole)
                std::vector<char> bent(n, 0);
                auto point = [&](int i) { return D2{p[(i + n) % n].x, p[(i + n) % n].y}; };
                for (int i = 0; i < n; i++)
                    for (const auto& b : I.bends) {
                        if (b.parent != (int)r && b.child != (int)r) continue;
                        const D2 a = point(i), e = point(i + 1), dir = unit(e - a), out = {dir.y, -dir.x};
                        if (len(e - a) > 0.02 && std::fabs(dot(dir, b.a)) > 0.999 && (quad(a, e, e + out * 0.05, a + out * 0.05) ^ b.strip).Area() > 1e-4) bent[i] = 1;
                    }
                for (int i = 0; i < n; i++) {
                    const D2 a = point(i), b = point(i + 1);
                    auto corner = [&](int other, double turn, double length) {
                        Corner c;
                        c.turn = turn; c.length = length;
                        if (bent[(other + n) % n]) c.bend = true;
                        else { c.owner = 0; c.seg = from + (other + n) % n; }
                        return std::vector<Corner>{c};
                    };
                    if (!bent[i]) addEdge(0, from + i, a, b, {corner(i - 1, turnOf(a - point(i - 1), b - a), len(a - point(i - 1))), corner(i + 1, turnOf(b - a, point(i + 2) - b), len(point(i + 2) - b))});
                }
                seg += n;
            }
    } else if (sf.contour) {
        // From an open line: its first side is the plate, the others are bent off that one after another.
        const Shape* line = nullptr;
        for (const Shape& s : sk.shapes) if (s.id == sf.shapeId) line = &s;
        if (!line || shapeClosed(*line) || line->type != ShapeType::Polyline || line->pts.size() < 2) { error = "Pick an open line for the bent profile"; return false; }
        for (float bulge : line->bulges)
            if (std::fabs(bulge) > 1e-5f) { error = "The profile must have straight sides only: its corners become the bends"; return false; }
        if (std::fabs(sf.distance) < 0.05f) { error = "The width must be more than 0"; return false; }
        std::vector<D2> p;
        for (Vector2 v : line->pts) if (p.empty() || len(d2(v) - p.back()) > 1e-3) p.push_back(d2(v));
        if (p.size() < 2) { error = "The profile is too short"; return false; }
        const size_t n = p.size() - 1;
        const D2 dir = unit(p[1] - p[0]);
        auto world = [&](D2 q) { return Vector3Add(Vector3Scale(sk.plane.u, (float)q.x), Vector3Scale(sk.plane.v, (float)q.y)); };
        L.plane.origin = sk.plane.to3D({(float)p[0].x, (float)p[0].y});
        L.plane.u = world(dir);
        L.plane.n = world({-dir.y, dir.x});
        L.plane.v = Vector3Negate(sk.plane.n);
        const double w = sf.distance;
        const double y0 = sf.symmetric ? -std::fabs(w) / 2 : std::min(-w, 0.0), y1 = y0 + std::fabs(w);
        std::vector<double> turn(n + 1, 0), back(n + 1, 0);
        for (size_t i = 1; i < n; i++) {
            turn[i] = turnOf(p[i] - p[i - 1], p[i + 1] - p[i]);
            if (std::fabs(turn[i]) > 175 * PI / 180) { error = "The profile turns back on itself: draw a small gap between the two sides"; return false; }
            // on the line's side of the sheet the bend is wider by the thickness when it goes the other way
            const bool outside = (turn[i] > 0) != L.below;
            back[i] = std::fabs(turn[i]) < 1e-3 ? 0 : (I.R + (outside ? t : 0)) * std::tan(std::fabs(turn[i]) / 2);
        }
        double x = 0;
        int parent = -1;
        for (size_t i = 0; i < n; i++) {
            const double flat = len(p[i + 1] - p[i]) - back[i] - back[i + 1];
            if (flat < 1e-3) {
                char need[120];
                std::snprintf(need, sizeof need, "Side %d of the profile is too short for its bends: it needs more than %.2f mm", (int)i + 1, back[i] + back[i + 1]);
                error = need;
                return false;
            }
            if (i > 0) {
                Layout::Impl::Bend bd;
                bd.theta = std::max(std::fabs(turn[i]), 1e-4); bd.R = I.R; bd.W = bd.theta * (I.R + I.k * t); bd.down = turn[i] < 0;
                bd.o = {x, y0}; bd.a = {0, 1}; bd.d = {1, 0};
                bd.parent = parent; bd.child = (int)I.regions.size(); bd.featureId = sf.id;
                bd.strip = quad({x, y0}, {x + bd.W, y0}, {x + bd.W, y1}, {x, y1});
                x += bd.W;
                I.bends.push_back(bd);
            }
            const CrossSection face = quad({x, y0}, {x + flat, y0}, {x + flat, y1}, {x, y1});
            parent = (int)I.regions.size();
            I.regions.push_back({face, face, (int)I.bends.size() - 1, Aff{}, false});
            const int s0 = 4 * (int)i;
            const D2 c[4] = {{x, y0}, {x + flat, y0}, {x + flat, y1}, {x, y1}};
            const bool ends[4] = {true, i + 1 == n, true, i == 0};  // the other sides go on into a bend
            for (int k = 0; k < 4; k++) {
                if (!ends[k]) continue;
                auto corner = [&](int other) { Corner q; if (ends[other]) { q.owner = 0; q.seg = s0 + other; } q.turn = PI / 2; q.bend = !ends[other]; return std::vector<Corner>{q}; };
                addEdge(0, s0 + k, c[k], c[(k + 1) % 4], {corner((k + 3) % 4), corner((k + 1) % 4)});
            }
            x += flat;
        }
    } else {
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (!regionFor(sk, sf.shapeId, outer, holes) || outer.size() < 3) { error = "Pick a closed shape for the plate"; return false; }
        double area = 0;
        for (size_t i = 0; i < outer.size(); i++) area += (double)outer[i].x * outer[(i + 1) % outer.size()].y - (double)outer[(i + 1) % outer.size()].x * outer[i].y;
        if (area < 0) std::reverse(outer.begin(), outer.end());
        Polygons polys;
        auto add = [&](const Polygon2& p) {
            SimplePolygon sp;
            for (Vector2 v : p) sp.push_back({v.x, v.y});
            polys.push_back(sp);
        };
        add(outer);
        for (const Polygon2& h : holes) add(h);
        CrossSection base(polys, CrossSection::FillRule::EvenOdd);
        if (base.IsEmpty()) { error = "The shape has no area"; return false; }
        const int n = (int)outer.size();
        for (int i = 0; i < n; i++) {
            const D2 before = d2(outer[(i + n - 1) % n]), a = d2(outer[i]), b = d2(outer[(i + 1) % n]), after = d2(outer[(i + 2) % n]);
            Corner c0, c1;
            c0.owner = c1.owner = 0;
            c0.seg = (i + n - 1) % n; c1.seg = (i + 1) % n;
            c0.turn = turnOf(a - before, b - a); c1.turn = turnOf(b - a, after - b);
            c0.length = len(a - before); c1.length = len(after - b);
            addEdge(0, i, a, b, {std::vector<Corner>{c0}, std::vector<Corner>{c1}});
        }
        I.regions.push_back({base, base, -1, Aff{}, false});
    }

    auto flatNow = [&]() {
        std::vector<CrossSection> all;
        for (auto& r : I.regions) all.push_back(r.area);
        for (auto& b : I.bends) all.push_back(b.strip);
        return CrossSection::BatchBoolean(all, manifold::OpType::Add);
    };
    auto nameOf = [&](int featureId) {
        const Feature* f = doc.find(featureId);
        return f ? f->name : std::string("another bend");
    };
    auto counts = [&](size_t gi) {
        const Feature& g = doc.features[gi];
        return !g.suppressed && g.id != skip && g.sourceId == sheetId && (upTo < 0 || doc.indexOf(g.id) < upTo);
    };
    // Which edges get a flange, and does it go on to the end there? Flanges that meet at a corner are fitted to each other.
    struct Mount { int feature = 0, key = 0; bool full[2] = {true, true}; };
    std::map<std::pair<int, int>, Mount> mounted;
    const bool fitted = sf.cornerGap >= 0;
    const int outline = (int)L.edges.size();  // the sides of the plate itself, so far
    // Lines added to the sketch number its sides anew. Then the side is the one that lies where it was.
    auto edgesOf = [&, plate = L.edges](const Feature& g) {
        std::vector<Feature::SheetEdge> all = sheetEdges(g);
        for (Feature::SheetEdge& e : all) {
            if (e.owner != 0 || e.of <= 0 || (e.of == outline && !sf.convert) || e.seg < 0) continue;
            const D2 a = d2(e.a), b = d2(e.b), dir = unit(b - a);
            double best = 0;
            int found = -1;
            for (const Edge& s : plate) {
                const D2 p = d2(s.a), q = d2(s.b), way = unit(q - p);
                if (dot(way, dir) < 0.999 || std::fabs(dot(p - a, {-dir.y, dir.x})) > 0.05) continue;
                const double over = std::min(len(b - a), dot(q - a, dir)) - std::max(0.0, dot(p - a, dir));
                if (over > best + 1e-6) { best = over; found = s.seg; }
            }
            for (const Edge& s : plate) {  // or the one that begins or ends where it did
                if (found >= 0) break;
                const D2 p = d2(s.a), q = d2(s.b);
                if ((len(p - a) < 0.05 || len(q - b) < 0.05) && dot(unit(q - p), dir) > 0.7) found = s.seg;
            }
            if (found >= 0 || e.of != outline) e.seg = found;
        }
        return all;
    };
    auto remember = [&](const Feature& g) {  // where they are now, for next time
        std::vector<Feature::SheetEdge> all = edgesOf(g);
        for (Feature::SheetEdge& e : all) {
            if (e.owner != 0) continue;
            if (e.seg < 0) return;
            for (int k = 0; k < outline; k++)
                if (L.edges[k].seg == e.seg) { e.of = outline; e.a = L.edges[k].a; e.b = L.edges[k].b; }
        }
        L.picks[g.id] = all;
    };
    if (fitted)
        for (size_t gi = si + 1; gi < doc.features.size(); gi++) {
            const Feature& g = doc.features[gi];
            if (g.type != FeatureType::Flange || !counts(gi)) continue;
            for (const Feature::SheetEdge& e : edgesOf(g)) {
                Mount m{g.id, e.key};
                if (g.widthKind == 1) m.full[0] = m.full[1] = false;
                if (g.widthKind == 2) { m.full[0] = g.widthOff1 <= 0; m.full[1] = g.widthOff2 <= 0; }
                mounted.insert({{e.owner, e.seg}, m});
                for (int k = 1; k < profileSides(doc, g); k++)  // the rest of its profile stands on the side before
                    mounted.insert({{g.id, 10 * (e.key + 100 * (k - 1))}, Mount{g.id, e.key + 100 * k}});
            }
        }
    std::vector<std::pair<int, CrossSection>> cornerHoles;  // the face they are in, and the hole
    std::function<Aff(int)> placeOf = [&](int face) {  // where a face is once folded
        const int b = I.regions[face].parentBend;
        return b < 0 ? Aff{} : compose(placeOf(I.bends[b].parent), I.childPlacement(I.bends[b]));
    };
    // One flange, on one edge. Says what is wrong with it, or "".
    // own: the numbers of one side of a profile, instead of those of the flange.
    struct Numbers { double theta = 0, flat = 0, back = 0; bool down = false; };
    auto putFlange = [&](const Feature& g, const Feature::SheetEdge& pick, const Numbers* own = nullptr) -> std::string {
        Edge* e = nullptr;
        for (Edge& c : L.edges)
            if (c.owner == pick.owner && c.seg == pick.seg) e = &c;
        if (!e) return "The edge of the sheet it sat on is gone. Edit it and click an edge again";
        if (e->used) return "There is a flange on this edge already";
        const D2 a = d2(e->a), b = d2(e->b);
        const double length = len(b - a);
        if (length < 1e-3) return "That edge is too short";
        const std::array<std::vector<Corner>, 2> ends = corners[{pick.owner, pick.seg}];

        // the numbers of the bend
        double R = g.ownRadius >= 0 ? g.ownRadius : I.R, theta = g.angle * PI / 180, Lf = g.distance;
        if (g.hem) {
            const double gap = std::max(0.0, (double)g.hemGap);
            R = g.hem == 1 ? 0.05 : gap / 2;
            if (g.hem > 1 && gap < 0.1) return "The hem needs a gap of at least 0.1 mm";
            theta = g.hem == 3 ? 210 * PI / 180 : g.hem == 4 ? 270 * PI / 180 : PI;
            if (g.hem == 3) Lf = std::max(0.0, (R * (1 - std::cos(theta)) - 0.1) / -std::sin(theta));  // until it nearly touches the plate
            else if (g.hem == 4) Lf = 0;
            else Lf = g.distance - (R + t);
        }
        const double bent = theta <= PI / 2 ? std::tan(theta / 2) : 1;  // how far the bend sticks out, per mm of radius
        if (own) { theta = std::max(own->theta, 1e-4); Lf = own->flat; }
        const bool down = own ? own->down : g.holeFlip;
        const int  widthKind = pick.key >= 100 ? 0 : g.widthKind;  // (what stands on another side of the profile is as wide as that)
        if (!g.hem && !own && g.heightFrom) Lf = g.distance - (R + (g.heightFrom == 1 ? t : 0)) * bent;
        if (Lf <= 1e-3 && g.hem != 4) {
            char need[120];
            std::snprintf(need, sizeof need, "Too short for the bend: it needs more than %.2f mm", g.distance - Lf);
            return need;
        }
        const double W = theta * (R + I.k * t), S = own ? own->back : g.bendPos == 1 ? (R + t) * bent : g.bendPos == 2 ? R * bent : 0;
        const D2 dir = unit(b - a), out = {dir.y, -dir.x}, in = out * -1e-3;
        const int parent = I.regionAt((a + b) * 0.5 + in);
        const int r1 = I.regionAt(a + (b - a) * 0.02 + in), r2 = I.regionAt(b - (b - a) * 0.02 + in);
        if (parent < 0 || parent != r1 || parent != r2) return "This edge runs across a bend: pick an edge of one flat face";

        // Along the flange, s from where the bend starts: how far in from the edge's corner it begins (ends[0]) and stops (ends[1]).
        const int kinds = 2;
        struct End { bool mitre = false, slot = false; Corner c; double off = 0, trim = 0, gap = 0; } end[kinds];
        for (int k = 0; k < kinds; k++) {
            End& q = end[k];
            q.off = widthKind == 1 ? (length - g.sheetWidth) / 2 : widthKind == 2 ? (k ? g.widthOff2 : g.widthOff1) : 0;
            if (q.off < -1e-6) return "It is wider than the edge";
            if (q.off > 1e-6) { q.slot = true; q.trim = q.off; continue; }
            q.off = 0;
            for (const Corner& c : ends[k]) {
                auto m = c.owner >= 0 ? mounted.find({c.owner, c.seg}) : mounted.end();
                if (m == mounted.end() || !m->second.full[1 - k] || std::fabs(c.turn) < 0.03 || std::fabs(c.turn) > 2.8) continue;
                q.mitre = true;
                q.c = c;
                q.gap = sf.cornerGap / (2 * std::cos(c.turn / 2));
                q.trim = (c.h + S * std::cos(c.phi)) * std::tan(c.turn / 2) - c.base;
                break;
            }
            if (q.mitre || ends[k].empty()) continue;
            const Corner& c = ends[k].back();  // nothing is on the edge beside it
            if (c.bend) { q.slot = fitted; q.off = q.trim = fitted && sf.reliefKind ? sf.reliefWidth : 0; continue; }
            if (c.turn > 0.03 && c.turn < 3.1 && c.length * std::sin(c.turn) >= S) {
                q.trim = -S / std::tan(c.turn);  // follows the edge beside it: the angle between the two is pi - turn
                q.off = std::max(0.0, q.trim);
            } else {
                q.slot = true;
            }
        }
        const double turnWay = down ? -1 : 1;
        // how far towards the plate's inside a point of the flange is once folded
        auto inward = [&](const Corner& c, double s, double z) {
            const double x = std::clamp(s / W, 0.0, 1.0) * theta, beyond = std::max(0.0, s - W);
            const double start = c.h + S * std::cos(c.phi);
            const double end2 = c.phi + turnWay * theta;
            if (down) return start - std::sin(c.phi) * R + std::sin(c.phi - x) * (R + z) - std::cos(end2) * beyond;
            return start + std::sin(c.phi) * (t + R) - std::sin(c.phi + x) * (R + t - z) - std::cos(end2) * beyond;
        };
        auto pull = [&](int k, double s) {
            const End& q = end[k];
            if (!q.mitre) return q.off;
            const double tn = std::tan(q.c.turn / 2);
            double p = std::max(inward(q.c, s, 0) * tn, inward(q.c, s, t) * tn);
            if (tn < 0) p = std::max(p, (q.c.flat + s - S) * -tn);  // an inside corner: in the flat pattern they would lie on top of each other
            return p + q.gap - q.c.base;
        };
        auto outline = [&](double s0, double s1, int steps) {
            std::vector<D2> p;
            for (int i = 0; i <= steps; i++) { const double s = s0 + (s1 - s0) * i / steps; p.push_back(a + dir * pull(0, s) + out * (s - S)); }
            for (int i = steps; i >= 0; i--) { const double s = s0 + (s1 - s0) * i / steps; p.push_back(b - dir * pull(1, s) + out * (s - S)); }
            return p;
        };
        const bool straight = !end[0].mitre && !end[1].mitre;
        const int steps = straight ? 1 : stepsOf(theta);
        for (int i = 0; i <= 2 * steps; i++) {
            const double s = i <= steps ? W * i / steps : W + Lf * (i - steps) / steps;
            if (length - pull(0, s) - pull(1, s) < 1e-3) return end[0].mitre || end[1].mitre ? "There is no room for it between the flanges beside it: make it shorter" : "Nothing is left of its width";
        }
        auto area = [&](std::vector<D2> p) { std::reverse(p.begin(), p.end()); return CrossSection(Polygons{shapeOf(p)}, CrossSection::FillRule::NonZero); };
        const CrossSection strip = straight ? quad(a + dir * pull(0, 0) + out * -S, b - dir * pull(1, 0) + out * -S, b - dir * pull(1, 0) + out * (W - S), a + dir * pull(0, 0) + out * (W - S))
                                            : area(outline(0, W, steps));
        const CrossSection plate = Lf <= 1e-3 ? CrossSection() : area(outline(W, W + Lf, straight ? 1 : 8));

        // the face it is on is cut back to where the bend starts, with a slot beside a bend that stops along the edge
        Layout::Impl::Region& on = I.regions[parent];
        CrossSection left = on.area;
        // (on the slant from the corner to there, or a splinter of the corner would stay between two flanges)
        auto from = [&](const End& q) { return q.slot ? q.off : q.trim > 0 ? -q.trim / std::max(S, 1e-6) - 0.01 : 0.0; };
        if (S > 1e-6) left = left - quad(a + dir * from(end[0]) + out, b - dir * from(end[1]) + out, b - dir * end[1].trim + out * -S, a + dir * end[0].trim + out * -S);
        if (sf.reliefKind && fitted)
            for (int k = 0; k < 2; k++) {
                if (!end[k].slot) continue;
                const double w = std::max(0.05f, sf.reliefWidth), depth = S + std::max(0.0f, sf.reliefDepth);
                const D2 along = k ? dir : dir * -1.0, at = (k ? b - dir * end[k].off : a + dir * end[k].off);
                const double square = sf.reliefKind == 2 ? std::max(0.0, depth - w / 2) : depth;
                CrossSection slot = quad(at + out, at + along * w + out, at + along * w + out * -square, at + out * -square);
                if (sf.reliefKind == 2) { const D2 m = at + along * (w / 2) + out * -square; slot = slot + CrossSection::Circle(w / 2, 32).Translate({m.x, m.y}); }
                left = left - slot;
            }
        if (left.Area() < 1e-3) return "The sheet is too narrow for a bend there";
        const CrossSection was = on.area;
        on.area = left;
        if (((strip + plate) ^ flatNow()).Area() > 2e-3 + length * 1e-4) {  // (rounding along the edge they share is no overlap)
            on.area = was;
            return "The flange runs into the sheet in the flat pattern: pick an outside edge or make it shorter";
        }
        e->used = true;
        if (sf.cornerKind && sf.cornerSize > 0)
            for (int k = 0; k < 2; k++) {
                if (!end[k].mitre || end[k].c.turn < 0) continue;
                const D2 m = (k ? b - dir * end[k].trim : a + dir * end[k].trim) + out * -S;
                const double r = sf.cornerSize / 2;
                cornerHoles.push_back({parent, sf.cornerKind == 1 ? CrossSection::Circle(r, 32).Translate({m.x, m.y})
                                                                 : quad(m + dir * r + out * r, m - dir * r + out * r, m - dir * r - out * r, m + dir * r - out * r)});
            }
        Layout::Impl::Bend bd;
        bd.o = a + out * -S; bd.a = dir; bd.d = out; bd.W = W; bd.theta = theta; bd.R = R; bd.down = down;
        bd.parent = parent; bd.child = (int)I.regions.size(); bd.strip = strip; bd.featureId = g.id;
        I.bends.push_back(bd);
        I.regions.push_back({plate, plate, (int)I.bends.size() - 1, Aff{}, false});
        if (Lf <= 1e-3) return "";
        // the edges it has itself: the tip, and its two ends
        const D2 p0 = a + dir * pull(0, W) + out * (W - S), p1 = a + dir * pull(0, W + Lf) + out * (W + Lf - S);
        const D2 q0 = b - dir * pull(1, W) + out * (W - S), q1 = b - dir * pull(1, W + Lf) + out * (W + Lf - S);
        const int seg = pick.key * 10;
        auto side = [&](int other, D2 before, D2 after, double length2) {
            Corner c;
            c.owner = g.id; c.seg = seg + other; c.turn = turnOf(before, after); c.length = length2;
            return c;
        };
        std::array<std::vector<Corner>, 2> tip;
        for (int k = 0; k < 2; k++) {
            const End& q = end[k];
            if (q.mitre) {  // the tip of the flange that this one meets
                const Mount& m = mounted.at({q.c.owner, q.c.seg});
                Corner c;
                c.owner = m.feature; c.seg = m.key * 10; c.turn = q.c.turn; c.length = 1e9;
                c.base = q.c.base + pull(k, W + Lf);
                c.h = inward(q.c, W + Lf, 0);
                c.phi = q.c.phi + turnWay * theta;
                c.flat = q.c.flat + W + Lf - S;
                tip[k].push_back(c);
            }
            tip[k].push_back(k ? side(1, q1 - p1, q0 - q1, len(q0 - q1)) : side(2, p1 - p0, q1 - p1, len(p1 - p0)));
        }
        Corner bend;
        bend.bend = true;
        addEdge(g.id, seg, p1, q1, tip);
        if (fitted) {
            addEdge(g.id, seg + 1, q1, q0, {std::vector<Corner>{side(0, q1 - p1, q0 - q1, len(q1 - p1))}, std::vector<Corner>{bend}});
            addEdge(g.id, seg + 2, p0, p1, {std::vector<Corner>{bend}, std::vector<Corner>{side(0, p1 - p0, q1 - p1, len(q1 - p1))}});
        }
        return "";
    };

    for (size_t gi = si + 1; gi < doc.features.size(); gi++) {
        const Feature& g = doc.features[gi];
        if (!counts(gi)) continue;
        if (g.type != FeatureType::Flange && g.type != FeatureType::Bend) continue;
        auto fail = [&](const std::string& why) { L.errors[g.id] = why; };
        if (!g.hem && !(g.type == FeatureType::Flange && g.sketchId >= 0) && !(g.angle > 0 && g.angle <= 180)) { fail("The angle must be more than 0 and at most 180"); continue; }

        if (g.type == FeatureType::Flange) {
            const std::vector<Feature::SheetEdge> picks = edgesOf(g);
            if (picks.empty()) { fail("Click an edge of the sheet for the flange"); continue; }
            remember(g);
            if (g.sketchId >= 0) {  // its sides follow a drawn line
                std::vector<D2> line;  // seen along the edge: how far out from it, and how high above the middle of the sheet
                for (const Feature::SheetEdge& pick : picks) {
                    std::string why;
                    const Edge* e = nullptr;
                    for (const Edge& c : L.edges) if (c.owner == pick.owner && c.seg == pick.seg) e = &c;
                    if (!e) why = "The edge of the sheet it sat on is gone. Edit it and click an edge again";
                    else if (line.empty()) why = profileAt(doc, g, L, placeOf, *e, line);  // (the first one says how it stands; the same on the others)
                    std::vector<Numbers> sides;
                    if (why.empty()) {
                        double before = 0;  // which way the sheet goes
                        const double R = g.ownRadius >= 0 ? g.ownRadius : I.R;
                        const bool top = line[0].y > 0;  // the line is the upper side of the sheet, or the lower one
                        std::vector<double> turn, back;
                        for (size_t k = 0; k + 1 < line.size(); k++) {
                            const D2 d = line[k + 1] - line[k];
                            double way = std::atan2(d.y, d.x) - before;
                            while (way > PI) way -= 2 * PI;
                            while (way < -PI) way += 2 * PI;
                            if (std::fabs(way) > 175 * PI / 180) why = "The profile turns back on itself: draw a small gap between the two sides";
                            before += way;
                            turn.push_back(way);
                            back.push_back(std::fabs(way) < 1e-3 ? 0 : (R + ((way > 0) != top ? t : 0)) * std::tan(std::fabs(way) / 2));
                        }
                        back.push_back(0);
                        for (size_t k = 0; k + 1 < line.size() && why.empty(); k++) {
                            const double flat = len(line[k + 1] - line[k]) - back[k] - back[k + 1];
                            if (flat < 1e-3) {
                                char need[120];
                                std::snprintf(need, sizeof need, "Side %d of the profile is too short for its bends: it needs more than %.2f mm", (int)k + 1, back[k] + back[k + 1]);
                                why = need;
                            }
                            sides.push_back({std::fabs(turn[k]), flat, k ? 0 : back[0], turn[k] < 0});
                        }
                    }
                    for (size_t k = 0; k < sides.size() && why.empty(); k++)
                        why = putFlange(g, k ? Feature::SheetEdge{g.id, 10 * (pick.key + 100 * ((int)k - 1)), pick.key + 100 * (int)k} : pick, &sides[k]);
                    if (!why.empty() && !L.errors.count(g.id)) fail(picks.size() > 1 ? "On one of its edges: " + why : why);
                }
                continue;
            }
            if (!(g.distance > 0)) { fail("The length must be more than 0"); continue; }
            for (const Feature::SheetEdge& pick : picks)
                if (std::string why = putFlange(g, pick); !why.empty()) {
                    // (it is there to be found by those that look for it, so what was fitted to it stays so)
                    if (!L.errors.count(g.id)) fail(picks.size() > 1 ? "On one of its edges: " + why : why);
                }
            continue;
        }
        const double theta = g.angle * PI / 180.0, R = g.ownRadius >= 0 ? g.ownRadius : I.R;
        const double W = theta * (R + I.k * t);

        // Bend along a sketch line
        int li = doc.indexOf(g.sketchId);
        const Shape* line = nullptr;
        if (li >= 0 && doc.features[li].type == FeatureType::Sketch)
            for (const Shape& s : doc.features[li].shapes)
                if (s.id == g.shapeId) line = &s;
        if (!line || shapeClosed(*line) || line->type != ShapeType::Polyline || line->pts.size() < 2) { fail("Pick a straight sketch line to bend along"); continue; }
        const Feature& lsk = doc.features[li];
        Vector3 w0 = lsk.plane.to3D(line->pts.front()), w1 = lsk.plane.to3D(line->pts.back());
        Vector3 wd = Vector3Subtract(w1, w0);
        if (Vector3Length(wd) < 1e-3f) { fail("The bend line is too short"); continue; }
        if (std::fabs(Vector3DotProduct(Vector3Normalize(wd), Vector3Normalize(L.plane.n))) > 0.02f) { fail("The bend line must lie flat on the plate (draw it on the plate's sketch or its top face)"); continue; }
        D2 p0 = d2(L.plane.to2D(w0)), p1 = d2(L.plane.to2D(w1));
        D2 a = unit(p1 - p0), nrm = {-a.y, a.x}, mid = (p0 + p1) * 0.5;
        int X = I.regionAt(mid);
        if (X < 0) {
            // the middle of the line may be off the plate (a long line): try along it
            for (int s = 1; s < 20 && X < 0; s++) X = I.regionAt(p0 + (p1 - p0) * (s / 20.0));
        }
        if (X < 0) { fail("The bend line is not on a flat face of the sheet"); continue; }
        if (g.bendLine) {
            // The line is where the bend starts (or ends), seen from the side that stays: move the middle of the bend off it
            CrossSection& on = I.regions[X].area;
            double onNeg = (on ^ band(mid, a, nrm, -kBig, 0)).Area(), onPos = (on ^ band(mid, a, nrm, 0, kBig)).Area();
            bool toPos = onPos <= onNeg;
            if (I.regions[X].parentBend >= 0) toPos = touches(on ^ band(mid, a, nrm, -kBig, 0), I.bends[I.regions[X].parentBend].strip);
            else if (g.symmetric) toPos = !toPos;
            mid = mid + nrm * ((toPos ? 1 : -1) * (g.bendLine == 1 ? 1 : -1) * W / 2);
        }
        CrossSection& xa = I.regions[X].area;
        CrossSection neg = xa ^ band(mid, a, nrm, -kBig, -W / 2), pos = xa ^ band(mid, a, nrm, W / 2, kBig);
        CrossSection zone = xa ^ band(mid, a, nrm, -W / 2, W / 2);
        if (neg.Area() < 1e-6 || pos.Area() < 1e-6) { fail("The bend line must go across the face, with sheet on both sides"); continue; }
        // which side moves
        bool movePos;
        int pb = I.regions[X].parentBend;
        if (pb >= 0) {
            bool tn = touches(neg, I.bends[pb].strip), tp = touches(pos, I.bends[pb].strip);
            if (tn == tp) { fail("This bend runs into " + nameOf(I.bends[pb].featureId)); continue; }
            movePos = tn;  // the side joined to the bend before stays put
        } else {
            // the lighter side moves: its own area plus everything already bent off it
            std::function<double(int)> hanging = [&](int bi) {
                double w = I.bends[bi].strip.Area() + I.regions[I.bends[bi].child].area.Area();
                for (size_t j = 0; j < I.bends.size(); j++)
                    if (I.bends[j].parent == I.bends[bi].child) w += hanging((int)j);
                return w;
            };
            double wn = neg.Area(), wp = pos.Area();
            for (size_t j = 0; j < I.bends.size(); j++) {
                if (I.bends[j].parent != X) continue;
                if (touches(neg, I.bends[j].strip)) wn += hanging((int)j);
                else if (touches(pos, I.bends[j].strip)) wp += hanging((int)j);
            }
            movePos = wp <= wn;
        }
        if (g.symmetric && pb < 0) movePos = !movePos;
        const CrossSection& stay = movePos ? neg : pos;
        const CrossSection& move = movePos ? pos : neg;
        // other bends and flanges on this face go with the piece they are on
        std::vector<int> moving;
        std::string clash;
        for (size_t j = 0; j < I.bends.size(); j++) {
            if (I.bends[j].parent != X) continue;
            if (touches(zone, I.bends[j].strip)) { clash = nameOf(I.bends[j].featureId); break; }
            bool ts = touches(stay, I.bends[j].strip), tm = touches(move, I.bends[j].strip);
            if (ts && tm) { clash = nameOf(I.bends[j].featureId); break; }
            if (tm) moving.push_back((int)j);
        }
        if (!clash.empty()) { fail("This bend runs into " + clash); continue; }
        Layout::Impl::Bend bd;
        bd.d = movePos ? nrm : nrm * -1.0;
        bd.a = a;
        bd.o = mid - bd.d * (W / 2);
        bd.W = W; bd.theta = theta; bd.R = R; bd.down = g.holeFlip;
        bd.parent = X; bd.child = (int)I.regions.size(); bd.strip = zone; bd.featureId = g.id;
        CrossSection stayCopy = stay, moveCopy = move;
        const CrossSection wholeX = I.regions[X].whole;
        I.regions[X].area = stayCopy;
        I.regions[X].whole = wholeX ^ (movePos ? band(mid, a, nrm, -kBig, -W / 2) : band(mid, a, nrm, W / 2, kBig));
        for (int j : moving) I.bends[j].parent = bd.child;
        I.bends.push_back(bd);
        I.regions.push_back({moveCopy, wholeX ^ (movePos ? band(mid, a, nrm, W / 2, kBig) : band(mid, a, nrm, -kBig, -W / 2)), (int)I.bends.size() - 1, Aff{}, false});
    }

    for (const auto& [face, hole] : cornerHoles) {  // out of the face, and of the bends that start at it
        I.regions[face].area = I.regions[face].area - hole;
        for (auto& b : I.bends) if (b.parent == face) b.strip = b.strip - hole;
    }

    // Fold: place every face from the plate outwards
    I.regions[0].placed = true;
    for (bool more = true; more;) {
        more = false;
        for (const auto& b : I.bends) {
            auto& p = I.regions[b.parent];
            auto& c = I.regions[b.child];
            if (p.placed && !c.placed) {
                c.M = compose(p.M, I.childPlacement(b));
                c.placed = true;
                more = true;
            }
        }
    }

    I.flat = I.bends.empty() ? I.regions[0].area : closed(flatNow());  // (without the seams between the faces and the bends)
    outlineOf(I.flat, L);
    for (const auto& b : I.bends) {
        double umin = 1e30, umax = -1e30;
        for (const SimplePolygon& sp : b.strip.ToPolygons())
            for (auto& v : sp) {
                double u = dot(D2{v.x, v.y} - b.o, b.a);
                umin = std::min(umin, u); umax = std::max(umax, u);
            }
        if (umin > umax) continue;
        D2 c = b.o + b.d * (b.W / 2);
        D2 pa = c + b.a * umin, pb = c + b.a * umax;
        L.bendLines.push_back({{(float)pa.x, (float)pa.y}, {(float)pb.x, (float)pb.y}, (float)(b.theta * 180 / PI), b.down, (float)b.R, b.featureId});
    }
    return true;
}

namespace {
struct World {
    SketchPlane plane;
    bool below = false;
    double t = 0;
};
// To steps of a millionth of a mm. Pieces of a sheet that meet come out at the very same corners then, and grow together.
vec3 snapped(vec3 p) {
    const double grid = 1048576;
    return {std::round(p.x * grid) / grid, std::round(p.y * grid) / grid, std::round(p.z * grid) / grid};
}
vec3 toWorld(const World& L, vec3 p) {
    const SketchPlane& pl = L.plane;
    double z = p.z - (L.below ? L.t : 0);
    return {pl.origin.x + pl.u.x * p.x + pl.v.x * p.y + pl.n.x * z, pl.origin.y + pl.u.y * p.x + pl.v.y * p.y + pl.n.y * z,
            pl.origin.z + pl.u.z * p.x + pl.v.z * p.y + pl.n.z * z};
}
}  // namespace

// One piece of bend b (from `from` to `to` of it, 0..1), folded, in the frame of the face it bends from
static Manifold bentPiece(const Layout::Impl& I, const Layout::Impl::Bend& b, const CrossSection& strip, double from, double to) {
    CrossSection sub = strip ^ band(b.o, b.a, b.d, b.W * from, b.W * to);
    if (sub.IsEmpty()) return Manifold();
    return Manifold::Extrude(sub.ToPolygons(), I.t).Warp([&I, &b, from, to](vec3& v) { v = I.foldPiece(b, v, from, to); });
}

Manifold solid(const Layout& L, bool flat) {
    if (!L.impl) return Manifold();
    const Layout::Impl& I = *L.impl;
    const World w{L.plane, L.below, L.t};
    auto cutBy = [&](size_t r, const Manifold& m) { return I.hasCuts && !I.partial[r].empty() ? m - Manifold::BatchBoolean(I.partial[r], manifold::OpType::Add) : m; };
    if (flat) {
        const CrossSection area = I.flatNow();
        if (area.IsEmpty()) return Manifold();
        Manifold m = Manifold::Extrude(area.ToPolygons(), L.t);
        for (size_t r = 0; r < I.regions.size(); r++) m = cutBy(r, m);
        return m.Warp([w](vec3& v) { v = toWorld(w, v); });
    }
    std::vector<Manifold> pieces;
    for (size_t k = 0; k < I.regions.size(); k++) {
        const auto& r = I.regions[k];
        if (r.area.IsEmpty() || !r.placed) continue;
        const Aff M = r.M;
        const CrossSection area = I.hasCuts ? I.areaOf(k) - I.through : r.area;
        if (area.IsEmpty()) continue;
        pieces.push_back(cutBy(k, Manifold::Extrude(area.ToPolygons(), L.t)).Warp([w, M](vec3& v) { v = snapped(toWorld(w, M(v))); }));
    }
    for (const auto& b : I.bends) {
        const auto& parent = I.regions[b.parent];
        if (!parent.placed || b.strip.IsEmpty() || b.W <= 0) continue;
        const CrossSection strip = I.hasCuts ? b.strip - I.through : b.strip;
        const Aff M = parent.M;
        const int n = stepsOf(b.theta);
        for (int j = 0; j < n; j++) {
            Manifold piece = bentPiece(I, b, strip, (double)j / n, (double)(j + 1) / n);
            if (!piece.IsEmpty()) pieces.push_back(piece.Warp([w, M](vec3& v) { v = snapped(toWorld(w, M(v))); }));
        }
    }
    if (pieces.empty()) return Manifold();
    return Manifold::BatchBoolean(pieces, manifold::OpType::Add).AsOriginal();  // one thing: no lines where the pieces of a bend meet
}

bool readCuts(Layout& L, const Manifold& body, bool bodyFlat) {
    if (!L.impl) return true;
    auto impl = std::make_shared<Layout::Impl>(*L.impl);
    impl->hasCuts = false;
    L.impl = impl;
    Layout::Impl& I = *impl;
    const Manifold sheet = solid(L, bodyFlat);
    // what is gone, and is there more than the sheet had?
    const Manifold gone = sheet - body;
    const Manifold extra = body - sheet;
    bool more = extra.Volume() > 0.5;
    I.partial.assign(I.regions.size(), {});
    I.grown.assign(I.regions.size(), CrossSection());
    I.through = CrossSection();
    I.hasCuts = true;
    const World w{L.plane, L.below, L.t};
    const double t = I.t;
    auto fromWorld = [w](vec3 p) {
        const SketchPlane& pl = w.plane;
        const double x = p.x - pl.origin.x, y = p.y - pl.origin.y, z = p.z - pl.origin.z;
        return vec3{x * pl.u.x + y * pl.u.y + z * pl.u.z, x * pl.v.x + y * pl.v.y + z * pl.v.z, x * pl.n.x + y * pl.n.y + z * pl.n.z + (w.below ? w.t : 0)};
    };
    auto back = [](const Aff& M, vec3 p) {  // the placement the other way (its turn is square)
        const double q[3] = {p.x - M.c[0], p.y - M.c[1], p.z - M.c[2]};
        return vec3{M.m[0][0] * q[0] + M.m[1][0] * q[1] + M.m[2][0] * q[2], M.m[0][1] * q[0] + M.m[1][1] * q[1] + M.m[2][1] * q[2], M.m[0][2] * q[0] + M.m[1][2] * q[1] + M.m[2][2] * q[2]};
    };
    std::vector<CrossSection> through;
    auto keepAt = [&](const Manifold& m, double z) { return CrossSection(m.Slice(z), CrossSection::FillRule::Positive); };
    // The same all the way through the sheet?
    auto even = [&](const Manifold& lump, CrossSection& mid) {
        const CrossSection low = keepAt(lump, t * 0.01), high = keepAt(lump, t * 0.99);
        mid = keepAt(lump, t * 0.5);
        const double most = std::max({low.Area(), mid.Area(), high.Area()});
        return std::fabs(low.Area() - most) < 1e-3 * most + 1e-4 && std::fabs(high.Area() - most) < 1e-3 * most + 1e-4 && std::fabs(mid.Area() - most) < 1e-3 * most + 1e-4 &&
               std::fabs(lump.Volume() - mid.Area() * t) < 2e-3 * most * t + 1e-3;
    };
    if (more) {  // tabs and the like: as thick as the sheet, and in line with one of its faces
        more = false;
        for (const Manifold& lump : extra.Warp([&](vec3& v) { v = fromWorld(v); }).Decompose()) {
            if (lump.Volume() < 0.05) continue;
            bool found = false;
            for (size_t k = 0; k < I.regions.size() && !found; k++) {
                const auto& r = I.regions[k];
                if (r.area.IsEmpty() || !r.placed) continue;
                const Aff M = bodyFlat ? Aff{} : r.M;
                const Manifold here = lump.Warp([&](vec3& v) { v = back(M, v); if (std::fabs(v.z) < 2e-3) v.z = 0; else if (std::fabs(v.z - t) < 2e-3) v.z = t; });
                const manifold::Box box = here.BoundingBox();
                CrossSection mid;
                if (box.min.z != 0 || box.max.z != t || !even(here, mid) || !touches(r.area, mid)) continue;
                bool clash = (mid ^ I.flatNow()).Area() > 1e-2;  // it would lie on another part of the flat sheet
                if (bodyFlat) for (const auto& b : I.bends) clash = clash || touches(b.strip, mid);
                if (clash) break;
                // (over the edge by a hair, so that the two are one)
                I.grown[k] = I.grown[k] + mid.Offset(0.002, CrossSection::JoinType::Miter);
                found = true;
            }
            more = more || !found;
        }
    }
    if (gone.IsEmpty() || gone.Volume() < 1e-3) { outlineOf(I.flatNow(), L); return !more; }
    const Manifold local = gone.Warp([&](vec3& v) { v = fromWorld(v); });
    for (size_t k = 0; k < I.regions.size(); k++) {
        const auto& r = I.regions[k];
        if (r.area.IsEmpty() || (!r.placed && !bodyFlat)) continue;
        const Aff M = bodyFlat ? Aff{} : r.M;
        const Manifold here = Manifold::Extrude(r.area.ToPolygons(), t) ^ local.Warp([&](vec3& v) { v = back(M, v); });
        if (here.IsEmpty()) continue;
        for (const Manifold& lump : here.Decompose()) {
            if (lump.Volume() < 1e-3) continue;
            CrossSection mid;
            if (even(lump, mid)) { through.push_back(mid); continue; }
            // goes on a little above and below the sheet, or a film would stay there
            I.partial[k].push_back(lump.Warp([t](vec3& v) { if (v.z < 1e-3) v.z = -0.01; else if (v.z > t - 1e-3) v.z = t + 0.01; }));
        }
    }
    for (const auto& b : I.bends) {
        if (b.strip.IsEmpty() || b.W <= 0) continue;
        if (bodyFlat) {
            const Manifold here = Manifold::Extrude(b.strip.ToPolygons(), t) ^ local;
            if (!here.IsEmpty()) through.push_back(keepAt(here, t / 2));
            continue;
        }
        const Aff& M = I.regions[b.parent].M;
        const Manifold mine = local.Warp([&](vec3& v) { v = back(M, v); });
        const int n = stepsOf(b.theta);
        for (int j = 0; j < n; j++) {
            const double from = (double)j / n, to = (double)(j + 1) / n;
            const Manifold here = bentPiece(I, b, b.strip, from, to) ^ mine;
            if (here.IsEmpty() || here.Volume() < 1e-5) continue;
            through.push_back(keepAt(here.Warp([&](vec3& v) { v = I.unfoldPiece(b, v, from, to); }), t / 2));
        }
    }
    if (!through.empty()) {
        const CrossSection all = closed(CrossSection::BatchBoolean(through, manifold::OpType::Add));
        Polygons keep;
        for (const SimplePolygon& p : all.ToPolygons()) {
            double area = 0;
            for (size_t i = 0; i < p.size(); i++) area += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
            if (std::fabs(area) > 2e-3) keep.push_back(tidy(p));
        }
        I.through = CrossSection(keep, CrossSection::FillRule::Positive);
    }
    outlineOf(I.flatNow(), L);
    return !more;
}

bool edgeInWorld(const Layout& L, const Edge& e, Vector3& a, Vector3& b, Vector3* out) {
    if (!L.impl) return false;
    const Layout::Impl& I = *L.impl;
    D2 pa = d2(e.a), pb = d2(e.b);
    D2 dir = unit(pb - pa), in = {-dir.y * 1e-3, dir.x * 1e-3};
    int r = I.regionAt((pa + pb) * 0.5 + in);
    if (r < 0 || !I.regions[r].placed) return false;
    const Aff& M = I.regions[r].M;
    const World w{L.plane, L.below, L.t};
    vec3 wa = toWorld(w, M({pa.x, pa.y, L.t / 2})), wb = toWorld(w, M({pb.x, pb.y, L.t / 2}));
    a = {(float)wa.x, (float)wa.y, (float)wa.z};
    b = {(float)wb.x, (float)wb.y, (float)wb.z};
    if (out) {
        const vec3 o = toWorld(w, M({pa.x + dir.y, pa.y - dir.x, L.t / 2})) - wa;
        *out = {(float)o.x, (float)o.y, (float)o.z};
    }
    return true;
}

static bool circleBy(Vector2 a, Vector2 b, Vector2 c, D2& centre, double& r) {
    const double bx = (double)b.x - a.x, by = (double)b.y - a.y, cx = (double)c.x - a.x, cy = (double)c.y - a.y, d = 2 * (bx * cy - by * cx);
    if (std::fabs(d) < 1e-9) return false;
    const double x = (cy * (bx * bx + by * by) - by * (cx * cx + cy * cy)) / d, y = (bx * (cx * cx + cy * cy) - cx * (bx * bx + by * by)) / d;
    centre = {a.x + x, a.y + y};
    r = std::hypot(x, y);
    return r < 1e4;
}

std::vector<Outline> flatOutlines(const Layout& L) {
    std::vector<Outline> out;
    const double step = 25 * PI / 180;  // a corner that turns more than this is meant as a corner
    for (const Polygon2& in : L.flatLoops) {
        const int n = (int)in.size();
        Outline o;
        // Do the points from i on, `count` pieces of them, lie on one arc?
        auto onArc = [&](const Polygon2& p, int i, int count, D2& c, double& r) {
            auto at = [&](int k) { return p[(i + k) % n]; };
            const int last = count >= n ? count - n / 3 : count;
            if (!circleBy(at(0), at(last / 2), at(last), c, r)) return false;
            double way = 0;
            for (int k = 0; k <= count; k++) {
                const D2 u = d2(at(k)) - c;
                if (std::fabs(len(u) - r) > 2e-3) return false;
                if (k == count) break;
                const D2 v = d2(at(k + 1)) - c;
                const double turn = std::atan2(u.x * v.y - u.y * v.x, dot(u, v));
                if (std::fabs(turn) > step || turn * way < 0) return false;
                way = turn;
            }
            return true;
        };
        D2 c;
        double r = 0;
        if (n >= 15 && onArc(in, 0, n, c, r)) {
            o.circle = true;
            o.centre = {(float)c.x, (float)c.y};
            o.radius = (float)r;
            out.push_back(o);
            continue;
        }
        // begin at the longest side: that is never in the middle of an arc
        int first = 0;
        float longest = -1;
        for (int i = 0; i < n; i++)
            if (float d = Vector2Distance(in[i], in[(i + 1) % n]); d > longest) { longest = d; first = i; }
        Polygon2 p(n);
        for (int i = 0; i < n; i++) p[i] = in[(first + i) % n];
        for (int i = 0; i < n;) {
            int count = 1;
            if (i > 0) {
                int most = 0;
                D2 c2;
                double r2 = 0;
                for (int k = 4; i + k <= n && onArc(p, i, k, c2, r2); k++) { most = k; c = c2; r = r2; }
                if (most) count = most;
            }
            if (count < 4) { o.pts.push_back(p[i]); o.bulges.push_back(0); i++; continue; }
            double total = 0;
            for (int k = 0; k < count; k++) {
                const D2 u = d2(p[i + k]) - c, v = d2(p[(i + k + 1) % n]) - c;
                total += std::atan2(u.x * v.y - u.y * v.x, dot(u, v));
            }
            const int half = std::fabs(total) > 2.8 ? count / 2 : count;  // half a circle and more: in two pieces
            for (int from = 0; from < count; from += half) {
                const int to = std::min(count, from + half + (count - from - half < half / 2 ? count - from - half : 0));
                double turn = 0;
                for (int k = from; k < to; k++) {
                    const D2 u = d2(p[i + k]) - c, v = d2(p[(i + k + 1) % n]) - c;
                    turn += std::atan2(u.x * v.y - u.y * v.x, dot(u, v));
                }
                o.pts.push_back(p[i + from]);
                o.bulges.push_back((float)std::tan(turn / 4));
                if (to == count) break;
            }
            i += count;
        }
        out.push_back(o);
    }
    return out;
}

std::string bendNote(const BendLine& b) {
    char note[64];
    std::snprintf(note, sizeof note, "%s %g R%g", b.down ? "DOWN" : "UP", std::round(b.angle * 10) / 10, std::round(b.radius * 100) / 100);
    return note;
}

std::string flatDxf(const Layout& L) {
    std::ostringstream o;
    auto g = [&](int code, const std::string& v) { o << code << "\n" << v << "\n"; };
    auto num = [&](int code, double v) {
        char buf[48];
        std::snprintf(buf, sizeof buf, "%.6f", v);
        g(code, buf);
    };
    g(0, "SECTION"); g(2, "HEADER");
    g(9, "$ACADVER"); g(1, "AC1009");
    g(9, "$INSUNITS"); g(70, "4");
    g(0, "ENDSEC");
    // layers: CUT (white) for the outline, BEND (red, dashed) for bend lines
    g(0, "SECTION"); g(2, "TABLES");
    g(0, "TABLE"); g(2, "LTYPE"); g(70, "1");
    g(0, "LTYPE"); g(2, "DASHED"); g(70, "0"); g(3, "Dashed __ __ __"); g(72, "65"); g(73, "2"); num(40, 9.0); num(49, 6.0); num(49, -3.0);
    g(0, "ENDTAB");
    g(0, "TABLE"); g(2, "LAYER"); g(70, "2");
    g(0, "LAYER"); g(2, "CUT"); g(70, "0"); g(62, "7"); g(6, "CONTINUOUS");
    g(0, "LAYER"); g(2, "BEND"); g(70, "0"); g(62, "1"); g(6, "DASHED");
    g(0, "ENDTAB");
    g(0, "ENDSEC");
    g(0, "SECTION"); g(2, "ENTITIES");
    for (const Outline& p : flatOutlines(L)) {
        if (p.circle) {
            g(0, "CIRCLE"); g(8, "CUT");
            num(10, p.centre.x); num(20, p.centre.y); num(30, 0); num(40, p.radius);
            continue;
        }
        g(0, "POLYLINE"); g(8, "CUT"); g(66, "1");
        num(10, 0); num(20, 0); num(30, 0);
        g(70, "1");
        for (size_t i = 0; i < p.pts.size(); i++) {
            g(0, "VERTEX"); g(8, "CUT");
            num(10, p.pts[i].x); num(20, p.pts[i].y); num(30, 0);
            if (p.bulges[i] != 0) num(42, p.bulges[i]);
        }
        g(0, "SEQEND"); g(8, "CUT");
    }
    for (const BendLine& b : L.bendLines) {
        g(0, "LINE"); g(8, "BEND");
        num(10, b.a.x); num(20, b.a.y); num(30, 0);
        num(11, b.b.x); num(21, b.b.y); num(31, 0);
        Vector2 m = Vector2Scale(Vector2Add(b.a, b.b), 0.5f);
        Vector2 d = Vector2Normalize(Vector2Subtract(b.b, b.a));
        float ang = std::atan2(d.y, d.x) * RAD2DEG;
        if (ang > 90.5f || ang < -89.5f) ang += 180;  // keep the text readable
        g(0, "TEXT"); g(8, "BEND");
        num(10, m.x + 1.0 * -d.y); num(20, m.y + 1.0 * d.x); num(30, 0);
        num(40, 2.5);
        g(1, bendNote(b));
        num(50, ang);
    }
    g(0, "ENDSEC");
    g(0, "EOF");
    return o.str();
}

}  // namespace sheet
