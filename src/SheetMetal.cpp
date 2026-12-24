#include "SheetMetal.h"

#include "raymath.h"

#include <manifold/cross_section.h>

#include <algorithm>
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
        int          parentBend = -1;
        Aff          M;  // flat-pattern point (x, y, z up through the sheet) -> folded, in the plate's frame
        bool         placed = false;
    };
    struct Bend {
        D2           o, a, d;  // the zone starts on the line through o along a and runs W along d (into the moving side)
        double       W = 0, theta = 0;  // flat width, angle (radians)
        bool         down = false;
        int          parent = 0, child = 0;
        CrossSection strip;
        int          featureId = 0;
    };
    double              t = 1.5, R = 1.5, k = 0.44;
    std::vector<Region> regions;
    std::vector<Bend>   bends;
    CrossSection        flat;

    // A point of bend b's zone (strip) or beyond it (child side), into the frame of the face it bends from.
    vec3 fold(const Bend& b, vec3 p, bool strip) const {
        D2     q = D2{p.x, p.y} - b.o;
        double s = dot(q, b.d), u = dot(q, b.a), z = p.z;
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
            if (inside(regions[i].area, p)) return (int)i;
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

bool layout(const Document& doc, int sheetId, Layout& L, std::string& error, int skip) {
    L = Layout{};
    L.sheetId = sheetId;
    int si = doc.indexOf(sheetId);
    if (si < 0 || doc.features[si].type != FeatureType::SheetMetal) { error = "The sheet is missing"; return false; }
    const Feature& sf = doc.features[si];
    if (!(sf.sheetThickness > 0)) { error = "The thickness must be more than 0"; return false; }
    if (!(sf.bendRadius >= 0)) { error = "The bend radius can't be less than 0"; return false; }
    if (!(sf.kFactor >= 0 && sf.kFactor <= 1)) { error = "The K-factor must be between 0 and 1"; return false; }
    int ki = doc.indexOf(sf.sketchId);
    if (ki < 0 || ki >= si || doc.features[ki].type != FeatureType::Sketch) { error = "Its sketch is missing"; return false; }
    const Feature& sk = doc.features[ki];
    Polygon2 outer;
    std::vector<Polygon2> holes;
    if (!regionFor(sk, sf.shapeId, outer, holes) || outer.size() < 3) { error = "Pick a closed shape for the plate"; return false; }

    auto impl = std::make_shared<Layout::Impl>();
    Layout::Impl& I = *impl;
    L.impl = impl;
    L.t = sf.sheetThickness; L.R = sf.bendRadius; L.k = sf.kFactor;
    I.t = L.t; I.R = L.R; I.k = L.k;
    L.plane = sk.plane;
    L.below = sf.holeFlip;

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
    for (size_t i = 0; i < outer.size(); i++) L.edges.push_back({0, (int)i, outer[i], outer[(i + 1) % outer.size()], false});
    I.regions.push_back({base, -1, Aff{}, false});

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

    for (size_t gi = si + 1; gi < doc.features.size(); gi++) {
        const Feature& g = doc.features[gi];
        if (g.suppressed || g.id == skip || g.sourceId != sheetId) continue;
        if (g.type != FeatureType::Flange && g.type != FeatureType::Bend) continue;
        auto fail = [&](const std::string& why) { L.errors[g.id] = why; };
        if (!(g.angle > 0 && g.angle <= 180)) { fail("The angle must be more than 0 and at most 180"); continue; }
        double W = bendAllowance(g.angle, L.R, L.k, L.t);
        double theta = g.angle * PI / 180.0;

        if (g.type == FeatureType::Flange) {
            if (g.edgeSeg < 0) { fail("Click an edge of the sheet for the flange"); continue; }
            if (!(g.distance > 0)) { fail("The length must be more than 0"); continue; }
            Edge* e = nullptr;
            for (Edge& c : L.edges)
                if (c.owner == g.edgeOwner && c.seg == g.edgeSeg) e = &c;
            if (!e) { fail("The edge of the sheet it sat on is gone. Edit it and click an edge again"); continue; }
            if (e->used) { fail("There is a flange on this edge already"); continue; }
            D2 a = d2(e->a), b = d2(e->b);
            if (len(b - a) < 1e-3) { fail("That edge is too short"); continue; }
            D2 dir = unit(b - a), out = {dir.y, -dir.x};
            D2 in = out * -1e-3;
            int r0 = I.regionAt((a + b) * 0.5 + in), r1 = I.regionAt(a + (b - a) * 0.02 + in), r2 = I.regionAt(b - (b - a) * 0.02 + in);
            if (r0 < 0 || r0 != r1 || r0 != r2) { fail("This edge runs across a bend: pick an edge of one flat face"); continue; }
            double Lf = g.distance;
            CrossSection strip = quad(a, b, b + out * W, a + out * W);
            CrossSection plate = quad(a + out * W, b + out * W, b + out * (W + Lf), a + out * (W + Lf));
            if (((strip + plate) ^ flatNow()).Area() > 1e-4) { fail("The flange runs into the sheet in the flat pattern: pick an outside edge or make it shorter"); continue; }
            e->used = true;
            Layout::Impl::Bend bd;
            bd.o = a; bd.a = dir; bd.d = out; bd.W = W; bd.theta = theta; bd.down = g.holeFlip;
            bd.parent = r0; bd.child = (int)I.regions.size(); bd.strip = strip; bd.featureId = g.id;
            I.bends.push_back(bd);
            I.regions.push_back({plate, (int)I.bends.size() - 1, Aff{}, false});
            Vector2 ta = {(float)(a + out * (W + Lf)).x, (float)(a + out * (W + Lf)).y};
            Vector2 tb = {(float)(b + out * (W + Lf)).x, (float)(b + out * (W + Lf)).y};
            L.edges.push_back({g.id, 0, ta, tb, false});
            continue;
        }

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
        bd.W = W; bd.theta = theta; bd.down = g.holeFlip;
        bd.parent = X; bd.child = (int)I.regions.size(); bd.strip = zone; bd.featureId = g.id;
        CrossSection stayCopy = stay, moveCopy = move;
        I.regions[X].area = stayCopy;
        for (int j : moving) I.bends[j].parent = bd.child;
        I.bends.push_back(bd);
        I.regions.push_back({moveCopy, (int)I.bends.size() - 1, Aff{}, false});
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

    I.flat = flatNow();
    L.flatArea = I.flat.Area();
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const SimplePolygon& sp : I.flat.ToPolygons()) {
        Polygon2 p;
        for (auto& v : sp) {
            p.push_back({(float)v.x, (float)v.y});
            lo[0] = std::min(lo[0], (float)v.x); hi[0] = std::max(hi[0], (float)v.x);
            lo[1] = std::min(lo[1], (float)v.y); hi[1] = std::max(hi[1], (float)v.y);
        }
        L.flatLoops.push_back(p);
    }
    if (!L.flatLoops.empty()) { L.flatW = hi[0] - lo[0]; L.flatH = hi[1] - lo[1]; }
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
        L.bendLines.push_back({{(float)pa.x, (float)pa.y}, {(float)pb.x, (float)pb.y}, (float)(b.theta * 180 / PI), b.down, L.R, b.featureId});
    }
    return true;
}

namespace {
struct World {
    SketchPlane plane;
    bool below = false;
    double t = 0;
};
vec3 toWorld(const World& L, vec3 p) {
    const SketchPlane& pl = L.plane;
    double z = p.z - (L.below ? L.t : 0);
    return {pl.origin.x + pl.u.x * p.x + pl.v.x * p.y + pl.n.x * z, pl.origin.y + pl.u.y * p.x + pl.v.y * p.y + pl.n.y * z,
            pl.origin.z + pl.u.z * p.x + pl.v.z * p.y + pl.n.z * z};
}
}  // namespace

Manifold solid(const Layout& L, bool flat) {
    if (!L.impl) return Manifold();
    const Layout::Impl& I = *L.impl;
    const World w{L.plane, L.below, L.t};
    if (flat) {
        if (I.flat.IsEmpty()) return Manifold();
        return Manifold::Extrude(I.flat.ToPolygons(), L.t).Warp([w](vec3& v) { v = toWorld(w, v); });
    }
    std::vector<Manifold> pieces;
    for (const auto& r : I.regions) {
        if (r.area.IsEmpty() || !r.placed) continue;
        const Aff M = r.M;
        pieces.push_back(Manifold::Extrude(r.area.ToPolygons(), L.t).Warp([w, M](vec3& v) { v = toWorld(w, M(v)); }));
    }
    for (const auto& b : I.bends) {
        const auto& parent = I.regions[b.parent];
        if (!parent.placed || b.strip.IsEmpty() || b.W <= 0) continue;
        int n = std::max(2, (int)std::ceil(b.theta * 180 / PI / 7.5));
        for (int j = 0; j < n; j++) {
            CrossSection sub = b.strip ^ band(b.o, b.a, b.d, b.W * j / n, b.W * (j + 1) / n);
            if (sub.IsEmpty()) continue;
            const Aff M = parent.M;
            auto impl = L.impl;
            const Layout::Impl::Bend bd = b;
            pieces.push_back(Manifold::Extrude(sub.ToPolygons(), L.t).Warp([w, M, impl, bd](vec3& v) { v = toWorld(w, M(impl->fold(bd, v, true))); }));
        }
    }
    if (pieces.empty()) return Manifold();
    return Manifold::BatchBoolean(pieces, manifold::OpType::Add);
}

bool edgeInWorld(const Layout& L, const Edge& e, Vector3& a, Vector3& b) {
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
    return true;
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
    for (const Polygon2& p : L.flatLoops) {
        if (p.size() < 2) continue;
        g(0, "POLYLINE"); g(8, "CUT"); g(66, "1");
        num(10, 0); num(20, 0); num(30, 0);
        g(70, "1");
        for (Vector2 v : p) {
            g(0, "VERTEX"); g(8, "CUT");
            num(10, v.x); num(20, v.y); num(30, 0);
        }
        g(0, "SEQEND"); g(8, "CUT");
    }
    for (const BendLine& b : L.bendLines) {
        g(0, "LINE"); g(8, "BEND");
        num(10, b.a.x); num(20, b.a.y); num(30, 0);
        num(11, b.b.x); num(21, b.b.y); num(31, 0);
        char note[64];
        std::snprintf(note, sizeof note, "%s %g R%g", b.down ? "DOWN" : "UP", std::round(b.angle * 10) / 10, std::round(b.radius * 100) / 100);
        Vector2 m = Vector2Scale(Vector2Add(b.a, b.b), 0.5f);
        Vector2 d = Vector2Normalize(Vector2Subtract(b.b, b.a));
        float ang = std::atan2(d.y, d.x) * RAD2DEG;
        if (ang > 90.5f || ang < -89.5f) ang += 180;  // keep the text readable
        g(0, "TEXT"); g(8, "BEND");
        num(10, m.x + 1.0 * -d.y); num(20, m.y + 1.0 * d.x); num(30, 0);
        num(40, 2.5);
        g(1, note);
        num(50, ang);
    }
    g(0, "ENDSEC");
    g(0, "EOF");
    return o.str();
}

}  // namespace sheet
