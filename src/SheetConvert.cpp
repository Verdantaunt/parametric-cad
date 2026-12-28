// A solid that is as thick as a sheet all over (a shelled box, a bracket from another program) as a sheet that can be laid
// out flat: finds its flat faces, which of them hang together at a corner, and how far each bend sticks into them. The
// result is a net of flat faces and bends, which SheetMetal.cpp folds and unfolds like a sheet it made itself.

#include "SheetMetal.h"

#include "FaceEdit.h"

#include "raymath.h"

#include <manifold/cross_section.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

using manifold::CrossSection;
using manifold::Manifold;
using manifold::Polygons;
using manifold::SimplePolygon;
using manifold::vec2;
using manifold::vec3;
using manifold::la::cross;
using manifold::la::dot;
using manifold::la::length;

namespace sheet {

namespace {

vec3 unit(vec3 v) { const double l = length(v); return l > 0 ? v / l : v; }

using Seg = std::pair<vec3, vec3>;

// All the parts of the solid that lie in one plane and face the same way
struct Side {
    vec3             n;
    double           d = 0;  // dot(n, p) of its points
    std::vector<int> tris;
};

// A flat piece of sheet: between two sides that face away from each other. Seen from its first side, in (u, v).
struct Panel {
    int          side[2] = {-1, -1};
    vec3         n, u, v;
    CrossSection area;  // where both sides are
    // once it has a place in the flat pattern: how to get there from the solid
    bool   placed = false;
    int    level = 0, up = 0;  // up: which of its sides is the upper one
    vec3   rx, ry;
    vec2   c{0, 0};
    CrossSection flat;
    int    region = -1;
    vec2 local(vec3 p) const { return {dot(p, u), dot(p, v)}; }
    vec2 at(vec3 p) const { return {dot(rx, p) + c.x, dot(ry, p) + c.y}; }
    vec2 way(vec3 w) const { return {dot(rx, w), dot(ry, w)}; }
};

// Two sides that meet, at a sharp edge or in a round one
struct Contact {
    bool             round = false;
    int              curve = -1;  // that round face
    std::vector<Seg> on[2];       // the edge as it is on either panel (sharp: the same one)
    bool any() const { return !on[0].empty() && !on[1].empty(); }
};

// Two panels with a corner between them
struct Join {
    int     a = 0, b = 0;    // panels
    int     flip = 0;        // side k of a goes on in side k ^ flip of b
    Contact side[2];         // by the side of a
    vec3    axis, da, db;    // along the corner, out of a, into b
    double  from = 0, to = 0;  // along the axis
    double  theta = 0, r = 0, inner = 0, outer = 0;  // the turn, the inside radius, and the radii that were there (0 = sharp)
    int     in = 0;          // the side of a that is on the inside of the turn
    vec3    ta, tb;          // where the bend starts on a, and ends on b (points on the inside)
    vec3    corner;          // where the insides meet
    bool    hem = false, ripped = false, rejected = false, bent = false;
    double  span() const { return to - from; }
};

double distanceTo(const Polygons& area, vec2 p) {
    double best = 1e30;
    bool in = false;
    for (const SimplePolygon& poly : area)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
            const vec2 a = poly[j], b = poly[i], ab = b - a;
            if ((b.y > p.y) != (a.y > p.y) && p.x < (a.x - b.x) * (p.y - b.y) / (a.y - b.y) + b.x) in = !in;
            const double l = dot(ab, ab), s = l > 0 ? std::clamp(dot(p - a, ab) / l, 0.0, 1.0) : 0;
            best = std::min(best, length(p - (a + ab * s)));
        }
    return in ? 0 : best;
}

CrossSection quad(vec2 a, vec2 b, vec2 c, vec2 d) {
    SimplePolygon p = {a, b, c, d};
    double area = 0;
    for (size_t i = 0; i < 4; i++) area += p[i].x * p[(i + 1) % 4].y - p[(i + 1) % 4].x * p[i].y;
    if (area < 0) std::reverse(p.begin(), p.end());
    return CrossSection(Polygons{p}, CrossSection::FillRule::Positive);
}

CrossSection fused(const CrossSection& c) {
    return c.Offset(0.003, CrossSection::JoinType::Miter).Offset(-0.003, CrossSection::JoinType::Miter);
}

// Where along `axis` (measured from the origin of the flat pattern) this area lies between s0 and s1 of the line through o
std::vector<std::pair<double, double>> spans(const CrossSection& area, vec2 o, vec2 axis, vec2 d, double s0, double s1) {
    std::vector<std::pair<double, double>> out;
    const double big = 1e5;
    for (const CrossSection& piece : (area ^ quad(o - axis * big + d * s0, o + axis * big + d * s0, o + axis * big + d * s1, o - axis * big + d * s1)).Decompose()) {
        if (piece.Area() < 1e-7) continue;
        double lo = 1e30, hi = -1e30;
        for (const SimplePolygon& p : piece.ToPolygons()) for (vec2 q : p) { const double u = dot(q - o, axis); lo = std::min(lo, u); hi = std::max(hi, u); }
        out.push_back({lo, hi});
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool solve(vec3 n1, double d1, vec3 n2, double d2, vec3 n3, double d3, vec3& p) {
    const double det = dot(n1, cross(n2, n3));
    if (std::fabs(det) < 1e-6) return false;
    p = (cross(n2, n3) * d1 + cross(n3, n1) * d2 + cross(n1, n2) * d3) / det;
    return true;
}

Vector3 v3(vec3 p) { return {(float)p.x, (float)p.y, (float)p.z}; }

}  // namespace

std::shared_ptr<const Net> convert(const Manifold& solid, const std::vector<int>& whole, const ConvertWay& way, std::string& error) {
    const faces::Mesh m = faces::meshOf(solid, whole);
    auto net = std::make_shared<Net>();
    auto fail = [&](const std::string& why) { error = why; return std::shared_ptr<const Net>(); };

    // ---- the flat sides of the solid ----
    int count = 0;
    for (int f : m.face) count = std::max(count, f + 1);
    std::vector<vec3> sum(count, vec3(0.0, 0.0, 0.0));
    std::vector<double> area(count, 0);
    for (size_t t = 0; t < m.tris.size(); t++)
        if (m.face[t] >= 0) { sum[m.face[t]] += m.normals[t] * m.areas[t]; area[m.face[t]] += m.areas[t]; }
    std::vector<char> flat(count, 1);
    for (size_t t = 0; t < m.tris.size(); t++)
        if (const int f = m.face[t]; f >= 0 && m.areas[t] > 1e-3 && dot(m.normals[t], unit(sum[f])) < 0.99995) flat[f] = 0;
    std::vector<Side> sides;
    std::vector<int> sideOf(count, -1);
    for (int f = 0; f < count; f++) {
        if (!flat[f] || area[f] < 1e-4) continue;
        const vec3 n = unit(sum[f]);
        double d = 0, w = 0;
        for (size_t t = 0; t < m.tris.size(); t++)
            if (m.face[t] == f) { d += dot(n, m.verts[m.tris[t][0]]) * m.areas[t]; w += m.areas[t]; }
        d /= w;
        for (size_t s = 0; s < sides.size() && sideOf[f] < 0; s++)
            if (dot(sides[s].n, n) > 0.99999 && std::fabs(sides[s].d - d) < 5e-3) sideOf[f] = (int)s;
        if (sideOf[f] < 0) { sideOf[f] = (int)sides.size(); sides.push_back({n, d, {}}); }
    }
    for (size_t t = 0; t < m.tris.size(); t++)
        if (m.face[t] >= 0 && sideOf[m.face[t]] >= 0) sides[sideOf[m.face[t]]].tris.push_back((int)t);
    // One side as an area, seen along n: across is u, up is v
    auto areaOf = [&](const Side& s, vec3 u, vec3 v) {
        Polygons all;
        for (int t : s.tris) {
            SimplePolygon p;
            for (int k : m.tris[t]) p.push_back({dot(m.verts[k], u), dot(m.verts[k], v)});
            const double twice = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
            if (std::fabs(twice) < 1e-9) continue;
            if (twice < 0) std::swap(p[1], p[2]);
            all.push_back(p);
        }
        return all.empty() ? CrossSection() : fused(CrossSection(all, CrossSection::FillRule::NonZero));
    };
    auto acrossOf = [&](vec3 n) { return unit(cross(std::fabs(n.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0), n)); };

    // ---- the picked one, and how thick the sheet is there ----
    int base = -1;
    double near = 1e30;
    for (size_t t = 0; t < m.tris.size(); t++) {
        const int s = m.face[t] < 0 ? -1 : sideOf[m.face[t]];
        if (s < 0 || dot(sides[s].n, way.normal) < 0.999 || std::fabs(dot(sides[s].n, way.at) - sides[s].d) > 0.05) continue;
        const vec3 mid = (m.verts[m.tris[t][0]] + m.verts[m.tris[t][1]] + m.verts[m.tris[t][2]]) / 3.0;
        if (const double d = length(mid - way.at); d < near) { near = d; base = s; }
    }
    if (base < 0) return fail("Click a flat face of the solid: that one stays where it is");
    double t = 1e30;
    {
        const vec3 u = acrossOf(sides[base].n), v = cross(sides[base].n, u);
        const CrossSection mine = areaOf(sides[base], u, v);
        for (const Side& s : sides) {
            const double thick = s.d + sides[base].d;
            if (dot(s.n, sides[base].n) > -0.99999 || thick < 0.01 || thick >= t) continue;
            if ((mine ^ areaOf(s, u, v)).Area() > 0.25 * mine.Area()) t = thick;
        }
        if (t > 1e29) return fail("There is no other side behind this face, so it isn't a sheet there. Shell the solid first (Shell), or click another face");
        if (t * t > mine.Area()) return fail("This face is no wider than the part is thick there. Click one of the big flat faces");
    }
    const double like = std::max(0.01, t * 0.005);
    net->t = (float)(std::round(t * 1e4) / 1e4);
    if (std::fabs(net->t - t) < 1e-3) t = net->t;

    // ---- all pieces that are this thick ----
    std::vector<Panel> panels;
    std::vector<std::vector<int>> onSide(sides.size());
    for (size_t i = 0; i < sides.size(); i++)
        for (size_t j = i + 1; j < sides.size(); j++) {
            if (dot(sides[i].n, sides[j].n) > -0.99999 || std::fabs(sides[i].d + sides[j].d - t) > like) continue;
            const vec3 u = acrossOf(sides[i].n), v = cross(sides[i].n, u);
            for (const CrossSection& piece : (areaOf(sides[i], u, v) ^ areaOf(sides[j], u, v)).Decompose()) {
                if (piece.Area() < 0.05 * t * t) continue;
                Panel p;
                p.side[0] = (int)i; p.side[1] = (int)j; p.n = sides[i].n; p.u = u; p.v = v; p.area = piece;
                onSide[i].push_back((int)panels.size());
                onSide[j].push_back((int)panels.size());
                panels.push_back(p);
            }
        }
    std::vector<Polygons> outline;
    for (const Panel& p : panels) outline.push_back(p.area.ToPolygons());
    int root = -1;
    near = 1e30;
    for (int p : onSide[base])
        if (const double d = distanceTo(outline[p], panels[p].local(way.at)); d < near) { near = d; root = p; }
    if (root < 0) return fail("This face isn't a sheet of one thickness");

    // ---- where they meet ----
    std::map<std::pair<int, int>, std::vector<Seg>> sharp, smooth;  // (side, side) and (round face, side)
    for (size_t t1 = 0; t1 < m.tris.size(); t1++)
        for (int k = 0; k < 3; k++) {
            const int t2 = m.beside[t1][k];
            if (t2 <= (int)t1 || m.face[t1] < 0 || m.face[t2] < 0) continue;
            const int f1 = m.face[t1], f2 = m.face[t2], s1 = sideOf[f1], s2 = sideOf[f2];
            const Seg e = {m.verts[m.tris[t1][k]], m.verts[m.tris[t1][(k + 1) % 3]]};
            if (s1 >= 0 && s2 >= 0) {
                if (s1 != s2 && std::fabs(dot(sides[s1].n, sides[s2].n)) < 0.9999) sharp[{std::min(s1, s2), std::max(s1, s2)}].push_back(e);
            } else if (s1 >= 0 || s2 >= 0) {
                const int s = std::max(s1, s2), c = s1 >= 0 ? f2 : f1;
                if (!flat[c] && dot(m.normals[s1 >= 0 ? t2 : t1], sides[s].n) > 0.88) smooth[{c, s}].push_back(e);
            }
        }
    std::map<int, std::vector<int>> roundOn;  // side -> the round faces that run into it
    for (const auto& [key, list] : smooth) roundOn[key.second].push_back(key.first);
    // The pieces of an edge that are at this panel, and not at another one on the same side
    auto at = [&](const std::vector<Seg>& list, int panel, int side) {
        std::vector<Seg> out;
        for (const Seg& e : list) {
            const vec3 mid = (e.first + e.second) * 0.5;
            const double d = distanceTo(outline[panel], panels[panel].local(mid));
            bool best = d < 6 * t;
            for (int other : onSide[side]) if (other != panel && best) best = distanceTo(outline[other], panels[other].local(mid)) >= d;
            if (best && d > 1e-3) {  // beside it, not further along the same line
                const Panel& p = panels[panel];
                const vec2 o = p.local(mid), x = p.local(unit(e.second - e.first)), y = {-x.y * 6 * t, x.x * 6 * t}, w = x * std::min(0.1, length(e.second - e.first) / 4);
                best = (p.area ^ quad(o - w - y, o + w - y, o + w + y, o - w + y)).Area() > 1e-6;
            }
            if (best) out.push_back(e);
        }
        return out;
    };
    auto contact = [&](int a, int sa, int b, int sb) {
        Contact c;
        if (auto s = sharp.find({std::min(sa, sb), std::max(sa, sb)}); s != sharp.end()) {
            c.on[0] = at(at(s->second, a, sa), b, sb);
            c.on[1] = c.on[0];
            if (c.any()) return c;
        }
        for (int curve : roundOn[sa]) {
            auto other = smooth.find({curve, sb});
            if (other == smooth.end()) continue;
            c.round = true; c.curve = curve;
            c.on[0] = at(smooth.at({curve, sa}), a, sa);
            c.on[1] = at(other->second, b, sb);
            if (c.any()) return c;
        }
        return Contact{};
    };
    auto range = [](const std::vector<Seg>& list, vec3 axis) {
        std::pair<double, double> r{1e30, -1e30};
        for (const Seg& e : list) for (vec3 p : {e.first, e.second}) { r.first = std::min(r.first, dot(p, axis)); r.second = std::max(r.second, dot(p, axis)); }
        return r;
    };
    std::vector<Join> joins;
    for (int a = 0; a < (int)panels.size(); a++)
        for (int b = a + 1; b < (int)panels.size(); b++)
            for (int flip = 0; flip < 2; flip++) {
                const Panel &A = panels[a], &B = panels[b];
                Join j;
                j.a = a; j.b = b; j.flip = flip;
                bool both = true;
                for (int k = 0; k < 2 && both; k++) { j.side[k] = contact(a, A.side[k], b, B.side[k ^ flip]); both = j.side[k].any(); }
                if (!both) continue;
                double most = 0;
                for (const Seg& e : j.side[0].on[0]) if (const double l = length(e.second - e.first); l > most) { most = l; j.axis = unit(e.second - e.first); }
                if (std::fabs(dot(j.axis, A.n)) > 1e-3 || std::fabs(dot(j.axis, B.n)) > 1e-3) continue;
                j.from = -1e30; j.to = 1e30;
                for (const Contact& c : j.side) for (const auto& on : c.on) { const auto r = range(on, j.axis); j.from = std::max(j.from, r.first); j.to = std::min(j.to, r.second); }
                if (j.span() < 0.01) continue;
                // which way out of a panel over that edge: where there is less of it
                auto outOf = [&](const Panel& p, const std::vector<Seg>& on) {
                    vec3 d = unit(cross(j.axis, p.n));
                    const vec3 mid = (on[0].first + on[0].second) * 0.5;
                    const vec2 o = p.local(mid - j.axis * dot(mid, j.axis)), x = p.local(j.axis), y = p.local(d);
                    const double w = 6 * t;
                    auto part = [&](double s) { return (p.area ^ quad(o + x * j.from, o + x * j.to, o + x * j.to + y * s, o + x * j.from + y * s)).Area(); };
                    return part(w) > part(-w) ? d * -1.0 : d;
                };
                j.da = outOf(A, j.side[0].on[0]);
                j.db = outOf(B, j.side[0].on[1]) * -1.0;
                const double up = dot(j.db, A.n), on = dot(j.db, j.da);
                j.theta = std::atan2(std::fabs(up), on);
                if (j.theta < 0.03) continue;
                j.hem = j.theta > 170 * PI / 180;
                j.in = (j.hem ? dot(j.side[0].on[1][0].first - j.side[0].on[0][0].first, A.n) : up) > 0 ? 0 : 1;
                // the side it goes on in must be the right one
                const vec3 turned = A.n * std::cos(j.theta) - j.da * (std::sin(j.theta) * (j.in == 0 ? 1 : -1));
                if (dot(turned, sides[B.side[flip]].n) < 0.99) continue;
                const double mid = (j.from + j.to) / 2, tn = std::tan(j.theta / 2);
                double* radius[2] = {&j.inner, &j.outer};
                vec3 meet[2];
                bool fine = true;
                for (int k = 0; k < 2; k++) {
                    const int side = k ? 1 - j.in : j.in;
                    const Side &sa = sides[A.side[side]], &sb = sides[B.side[side ^ flip]];
                    const Contact& c = j.side[side];
                    if (j.hem) {
                        if (!c.round) { fine = false; break; }
                        *radius[k] = std::fabs(dot(c.on[1][0].first - c.on[0][0].first, A.n)) / 2;
                    } else {
                        if (!solve(sa.n, sa.d, sb.n, sb.d, j.axis, mid, meet[k])) { fine = false; break; }
                        *radius[k] = c.round ? std::fabs(dot(c.on[0][0].first - meet[k], j.da)) / tn : 0;
                    }
                }
                if (!fine) continue;
                j.r = j.inner > 1e-3 ? j.inner : j.outer - t > 0.01 ? j.outer - t : way.R;
                if (std::fabs(j.r - way.R) < 2e-3) j.r = way.R;
                if (j.hem) {
                    const Contact& c = j.side[j.in];
                    auto onAxis = [&](vec3 p) { return p + j.axis * (mid - dot(p, j.axis)); };
                    j.ta = onAxis(c.on[0][0].first); j.tb = onAxis(c.on[1][0].first);
                    j.corner = j.ta;
                } else {
                    j.corner = meet[0];
                    j.ta = meet[0] - j.da * (j.r * tn);
                    j.tb = meet[0] + j.db * (j.r * tn);
                }
                for (const Seg& rip : way.rips) {
                    const vec3 p = (rip.first + rip.second) * 0.5, d = unit(rip.second - rip.first);
                    if (std::fabs(dot(d, j.axis)) < 0.999) continue;
                    for (const Contact& c : j.side)
                        for (const auto& on : c.on)
                            for (const Seg& e : on) {
                                const vec3 q = p - e.first, along = unit(e.second - e.first);
                                const double s = dot(q, along);
                                if (length(q - along * s) < 0.05 && s > -0.05 && s < length(e.second - e.first) + 0.05) j.ripped = true;
                            }
                }
                joins.push_back(j);
            }

    // ---- laid out flat, from the picked face on ----
    Panel& first = panels[root];
    first.placed = true;
    first.up = first.side[1] == base;
    const vec3 up = sides[base].n;
    {
        vec3 u = first.u;  // along its longest side
        double most = 0;
        for (const SimplePolygon& p : outline[root])
            for (size_t k = 0; k < p.size(); k++)
                if (const vec2 e = p[(k + 1) % p.size()] - p[k]; length(e) > most + 1e-3) { most = length(e); u = unit(first.u * e.x + first.v * e.y); }
        double lead = 0;  // pointing the way of the axis it is nearest to
        for (int k = 0; k < 3; k++) if (std::fabs(u[k]) > std::fabs(lead) + 1e-6) lead = u[k];
        if (lead < 0) u = u * -1.0;
        const vec3 v = cross(up, u), origin = up * sides[base].d;
        first.rx = u; first.ry = v; first.c = {-dot(u, origin), -dot(v, origin)};
        net->plane.origin = v3(origin); net->plane.u = v3(u); net->plane.v = v3(v); net->plane.n = v3(up);
    }
    auto toFlat = [&](const Panel& p) {
        const vec2 x = p.way(p.u), y = p.way(p.v), o = p.at(p.n * sides[p.side[0]].d);
        return p.area.Transform(manifold::mat2x3(x, y, o));
    };
    first.flat = toFlat(first);
    net->base = first.flat.Area();
    struct Fold { int join, parent, child; vec2 o, a, d; double W; bool down; };
    std::vector<Fold> folds;
    // The end of the join that is on this panel: where the bend starts there, and which way is out over it
    auto endOn = [&](const Join& j, int panel, vec3& at0, vec3& out) { at0 = panel == j.a ? j.ta : j.tb; out = panel == j.a ? j.da : j.db * -1.0; };
    auto beyond = [&](const Join& j, const Panel& p, vec3 from, vec3 out, double start, double depth) {  // from the bend on
        const vec2 o = p.at(from), x = p.way(j.axis), y = p.way(out);
        const double h = j.span() / 2;
        return quad(o - x * h + y * start, o + x * h + y * start, o + x * h + y * depth, o - x * h + y * depth);
    };
    const double reach = 3 * t;
    while (true) {
        int best = -1;
        auto before = [&](const Join& x, const Join& y) {  // the nearest to the picked face first, then the longest corner
            const int lx = std::min(panels[x.a].placed ? panels[x.a].level : 1 << 20, panels[x.b].placed ? panels[x.b].level : 1 << 20);
            const int ly = std::min(panels[y.a].placed ? panels[y.a].level : 1 << 20, panels[y.b].placed ? panels[y.b].level : 1 << 20);
            return lx != ly ? lx < ly : x.span() > y.span() + 1e-3;
        };
        for (int k = 0; k < (int)joins.size(); k++) {
            const Join& j = joins[k];
            if (j.ripped || j.rejected || panels[j.a].placed == panels[j.b].placed) continue;
            if (best < 0 || before(j, joins[best])) best = k;
        }
        if (best < 0) break;
        Join& j = joins[best];
        const bool fromA = panels[j.a].placed;
        const int parent = fromA ? j.a : j.b, child = fromA ? j.b : j.a;
        Panel &P = panels[parent], &Q = panels[child];
        vec3 tp, dp, tq, dq;
        endOn(j, parent, tp, dp);
        endOn(j, child, tq, dq);
        const double W = j.theta * (j.r + way.k * t);
        const vec2 dF = P.way(dp), aF = P.way(j.axis), o = P.at(tp);
        Panel next = Q;
        next.rx = j.axis * aF.x - dq * dF.x;
        next.ry = j.axis * aF.y - dq * dF.y;
        const vec2 goal = o + dF * W;
        next.c = {goal.x - dot(next.rx, tq), goal.y - dot(next.ry, tq)};
        next.up = P.up ^ j.flip;
        next.level = P.level + 1;
        next.placed = true;
        const double back = j.r * std::tan(j.theta / 2);
        const double deep = j.hem ? 0.05 : (j.side[0].round && j.side[1].round ? 0.05 : back + reach);
        next.flat = toFlat(next) - beyond(j, next, tq, dq, 0, deep);
        const CrossSection parentNow = P.flat - beyond(j, P, tp, dp, 0, deep);
        // on top of something that is there already?
        CrossSection there = parentNow;
        for (int k = 0; k < (int)panels.size(); k++) if (k != parent && panels[k].placed) there = there + panels[k].flat;
        const double half = j.span() / 2;
        const CrossSection bend = quad(o - aF * half + dF * 0.02, o + aF * half + dF * 0.02, o + aF * half + dF * W, o - aF * half + dF * W);
        const bool tooSmall = next.flat.Area() < 0.02 * Q.area.Area() || parentNow.Area() < 0.02 * P.flat.Area();
        if (tooSmall || (next.flat ^ there).Area() > 0.02 + 1e-4 * next.flat.Area() || (bend ^ (there - parentNow)).Area() > 0.5 * W * j.span()) {
            j.rejected = true;
            (tooSmall ? net->small : net->overlaps)++;
            continue;
        }
        P.flat = parentNow;
        Q = next;
        j.bent = true;
        const int inside = fromA ? j.in : j.in ^ j.flip;  // the side of the parent that is on the inside of the turn
        // (along a so that the way out over the bend is on its right, as for the flanges)
        folds.push_back({best, parent, child, o, {-dF.y, dF.x}, dF, W, inside != P.up});
    }

    // ---- the corners that stay open, and slots beside bends that stop along an edge ----
    for (const Join& j : joins) {
        const bool a = panels[j.a].placed, b = panels[j.b].placed;
        if (j.bent || !a || !b || j.hem || (j.side[0].round && j.side[1].round)) continue;
        const double c = std::max(0.05, way.gap) / (2 * std::max(0.25, std::cos(j.theta / 2)));
        for (int p : {j.a, j.b}) {
            vec3 from, out;
            endOn(j, p, from, out);
            const double back = j.r * std::tan(j.theta / 2);  // (from the inside of the corner)
            panels[p].flat = panels[p].flat - beyond(j, panels[p], from, out, back - c, back + reach);
        }
    }
    if (way.reliefKind)
        for (const Fold& f : folds) {
            const Join& j = joins[f.join];
            if (j.side[0].round && j.side[1].round) continue;
            const double w = std::max(0.05, way.reliefWidth), depth = std::max(0.0, way.reliefDepth), half = j.span() / 2;
            for (int p : {f.parent, f.child}) {
                Panel& P = panels[p];
                vec3 from, out;
                endOn(j, p, from, out);
                const vec2 o = P.at(from), y = P.way(out);
                for (double end : {-1.0, 1.0}) {
                    const vec2 x = P.way(j.axis) * end, e = o + x * half;
                    if ((P.flat ^ quad(e + x * 0.01, e + x * std::min(w, 0.5), e + x * std::min(w, 0.5) + y * 0.2, e + x * 0.01 + y * 0.2)).Area() < 0.01 * std::min(w, 0.5)) continue;
                    const double square = way.reliefKind == 2 ? std::max(0.0, depth - w / 2) : depth;
                    CrossSection slot = quad(e + y * (reach * 4), e + x * w + y * (reach * 4), e + x * w - y * square, e - y * square);
                    if (way.reliefKind == 2) { const vec2 mid = e + x * (w / 2) - y * square; slot = slot + CrossSection::Circle(w / 2, 32).Translate(mid); }
                    P.flat = P.flat - slot;
                }
            }
        }

    // ---- the bends themselves ----
    std::map<int, double> bentArea;  // by join
    for (Fold& f : folds) {
        const Join& j = joins[f.join];
        Net::Bend b;
        b.o = f.o; b.a = f.a; b.d = f.d; b.W = f.W; b.theta = j.theta; b.R = j.r; b.down = f.down; b.parent = f.parent; b.child = f.child;
        CrossSection strip;
        if (j.side[0].round && j.side[1].round) {  // it is there: laid out flat with all that is cut in it, on both sides
            vec3 tp, dp;
            endOn(j, f.parent, tp, dp);
            const Panel& P = panels[f.parent];
            const int inside = f.parent == j.a ? j.in : j.in ^ j.flip;
            const vec3 toward = sides[P.side[inside]].n, middle = tp + toward * j.r;
            for (int k = 0; k < 2; k++) {
                Polygons all;
                for (size_t t1 = 0; t1 < m.tris.size(); t1++) {
                    if (m.face[t1] != j.side[k].curve) continue;
                    SimplePolygon p;
                    for (const int c : m.tris[t1]) {
                        const vec3 q = m.verts[c] - middle;
                        double phi = std::atan2(dot(q, dp), -dot(q, toward));
                        if (phi < (j.theta - 2 * PI) / 2) phi += 2 * PI;
                        const double s = std::clamp(phi / j.theta, 0.0, 1.0) * f.W;
                        const vec2 x = P.way(j.axis);
                        p.push_back(f.o + x * (dot(m.verts[c], j.axis) - (j.from + j.to) / 2) + f.d * s);
                    }
                    const double twice = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
                    if (std::fabs(twice) < 1e-9) continue;
                    if (twice < 0) std::swap(p[1], p[2]);
                    all.push_back(p);
                }
                const CrossSection one = fused(CrossSection(all, CrossSection::FillRule::NonZero));
                strip = k ? strip ^ one : one;
            }
        } else {  // as wide as both faces are where it starts and ends
            const auto s0 = spans(panels[f.parent].flat, f.o, f.a, f.d, -0.02, -0.001), s1 = spans(panels[f.child].flat, f.o, f.a, f.d, f.W + 0.001, f.W + 0.02);
            const double half = j.span() / 2;
            for (const auto& [a0, a1] : s0)
                for (const auto& [b0, b1] : s1) {
                    const double lo = std::max({a0, b0, -half}), hi = std::min({a1, b1, half});
                    if (hi - lo > 0.01) strip = strip + quad(f.o + f.a * lo, f.o + f.a * hi, f.o + f.a * hi + f.d * f.W, f.o + f.a * lo + f.d * f.W);
                }
        }
        if (strip.Area() < 1e-4) return fail("A bend has nowhere to be: make the bend radius smaller");
        // the faces reach right up to it
        for (const auto& [lo, hi] : spans(strip, f.o, f.a, f.d, 0, 0.01)) panels[f.parent].flat = panels[f.parent].flat + quad(f.o + f.a * lo, f.o + f.a * hi, f.o + f.a * hi - f.d * 0.03, f.o + f.a * lo - f.d * 0.03);
        for (const auto& [lo, hi] : spans(strip, f.o, f.a, f.d, f.W - 0.01, f.W)) {
            const vec2 e = f.o + f.d * f.W;
            panels[f.child].flat = panels[f.child].flat + quad(e + f.a * lo, e + f.a * hi, e + f.a * hi + f.d * 0.03, e + f.a * lo + f.d * 0.03);
        }
        b.strip = strip.ToPolygons();
        bentArea[f.join] = strip.Area();
        net->bends.push_back(b);
    }

    // ---- what came of it ----
    std::vector<CrossSection> all;
    double each = 0;
    for (const Panel& p : panels) if (p.placed) { all.push_back(p.flat); each += p.flat.Area(); }
    for (const Net::Bend& b : net->bends) { all.push_back(CrossSection(b.strip, CrossSection::FillRule::Positive)); each += all.back().Area(); }
    if (each - CrossSection::BatchBoolean(all, manifold::OpType::Add).Area() > 0.05 + 2e-4 * each) return fail("Laid out flat it would lie on top of itself. Click a corner to rip it open, or click another face to start from");
    std::vector<int> order = {root};
    for (const Fold& f : folds) order.push_back(f.child);
    for (size_t k = 0; k < order.size(); k++) { panels[order[k]].region = (int)k; net->faces.push_back(panels[order[k]].flat.ToPolygons()); }
    for (Net::Bend& b : net->bends) { b.parent = panels[b.parent].region; b.child = panels[b.child].region; }
    double had = 0;
    for (const Panel& p : panels) if (p.placed) had += p.area.Area() * t;
    for (int k = 0; k < (int)joins.size(); k++) {
        const Join& j = joins[k];
        if (!panels[j.a].placed || !panels[j.b].placed) continue;
        const bool round = j.side[0].round && j.side[1].round;
        if (round && bentArea.count(k)) had += bentArea[k] * t * (j.r + t / 2) / (j.r + way.k * t);
        else had += j.inner > 1e-3 || j.outer > 1e-3 ? j.theta * (j.r + t / 2) * t * j.span() : t * t * std::tan(j.theta / 2) * j.span();
        const Contact& c = j.side[1 - j.in];
        const bool corner = !j.side[0].round && !j.side[1].round;
        vec3 mid = (c.on[0][0].first + c.on[0][0].second) * 0.5;
        mid = mid - j.axis * dot(mid, j.axis);
        if (corner) net->corners.push_back({v3(mid + j.axis * j.from), v3(mid + j.axis * j.to), j.bent, j.ripped, v3(sides[panels[j.a].side[1 - j.in]].n), v3(sides[panels[j.b].side[(1 - j.in) ^ j.flip]].n)});
    }
    net->lost = solid.Volume() - had;
    net->volume = solid.Volume();
    return net;
}

}  // namespace sheet
