#include "SolidTools.h"

#include "Construct.h"
#include "raymath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

using manifold::CrossSection;
using manifold::Manifold;
using manifold::vec2;
using manifold::vec3;

namespace solids {

static constexpr double kPi = 3.14159265358979323846;

static vec3    toV(Vector3 v) { return {v.x, v.y, v.z}; }
static Vector3 toR(vec3 v) { return {(float)v.x, (float)v.y, (float)v.z}; }
static double  len(vec3 v) { return linalg::length(v); }

static manifold::mat3x4 onPlane(const SketchPlane& p) { return manifold::mat3x4(toV(p.u), toV(p.v), toV(p.n), toV(p.origin)); }

static bool bad(const Manifold& m) { return m.Status() != Manifold::Error::NoError || m.IsEmpty(); }

// ---------------------------------------------------------------------------
// Emboss
// ---------------------------------------------------------------------------
// The cylinder that all of these triangles are on
struct Cylinder {
    vec3   centre{0, 0, 0}, axis{0, 1, 0};
    double radius = 0, least = 0;  // least: the middle of a flat strip is this far from the axis
    double low = 0, high = 0;      // where it starts and ends along the axis, from the centre
    bool   hollow = false;
};

static bool cylinderOf(const faces::Mesh& m, const std::vector<char>& picked, Cylinder& out) {
    std::vector<con::Tri> tris;
    int seed = -1;
    double most = 0;
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t]) continue;
        if (m.areas[t] > most) { most = m.areas[t]; seed = (int)tris.size(); }
        tris.push_back({toR(m.verts[m.tris[t][0]]), toR(m.verts[m.tris[t][1]]), toR(m.verts[m.tris[t][2]])});
    }
    con::Round r;
    if (seed < 0 || !con::roundAt(tris, con::neighbours(tris), seed, r) || r.radius < 1e-3f) return false;
    out.centre = toV(r.centre);
    out.axis   = toV(r.dir);
    double facing = 0;
    bool first = true;
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t]) continue;
        for (int k = 0; k < 3; k++) {
            const vec3 a = m.verts[m.tris[t][k]] - out.centre, b = m.verts[m.tris[t][(k + 1) % 3]] - out.centre;
            const double up = linalg::dot(a, out.axis), mid = linalg::dot((a + b) / 2.0, out.axis);
            const double far = len(a - out.axis * up), near = len((a + b) / 2.0 - out.axis * mid);
            out.radius = first ? far : std::max(out.radius, far);
            out.least  = first ? near : std::min({out.least, near, far});
            out.low    = first ? up : std::min(out.low, up);
            out.high   = first ? up : std::max(out.high, up);
            first = false;
        }
        const vec3 mid = (m.verts[m.tris[t][0]] + m.verts[m.tris[t][1]] + m.verts[m.tris[t][2]]) / 3.0 - out.centre;
        facing += m.areas[t] * linalg::dot(m.normals[t], mid - out.axis * linalg::dot(mid, out.axis));
    }
    out.hollow = facing < 0;
    // a cone or a rounding that a strip of it looks like: not all of its corners are this far from the axis
    return out.least > out.radius * 0.95;
}

static Manifold wound(const Cylinder& c, const CrossSection& area, const SketchPlane& plane, vec3 look, double depth, bool sink, std::string& error) {
    // `look` is where the round face looks out in the middle of the drawing. Across the drawing becomes round it.
    vec3 out = look - c.axis * linalg::dot(look, c.axis);
    out /= len(out);
    if (c.hollow) out = -out;  // from the axis towards the place on the wall
    const vec3 across = linalg::cross(c.axis, out), up = linalg::cross(out, across);
    const vec3 u = toV(plane.u), v = toV(plane.v), o = toV(plane.origin) - c.centre;
    const manifold::mat2x3 flat({linalg::dot(u, across), linalg::dot(u, up)}, {linalg::dot(v, across), linalg::dot(v, up)}, {linalg::dot(o, across), linalg::dot(o, up)});
    const CrossSection drawn = area.Transform(flat);
    const manifold::Rect box = drawn.Bounds();
    if (box.max.x - box.min.x > 2 * kPi * c.radius * 0.999) { error = "The drawing is longer than the way round this face (" + std::to_string((int)(2 * kPi * c.radius)) + " mm)"; return Manifold(); }
    const double base = std::max(c.radius - c.least, 0.0) + 0.02;  // down to under the flat strips the face is made of
    const double deep = depth;
    double from, to;  // from the axis
    if (c.hollow) { from = sink ? c.radius - base - 0.03 : c.radius - deep; to = sink ? c.radius + deep : c.radius + 0.02; }
    else          { from = sink ? c.radius - deep : c.radius - base;        to = sink ? c.radius + 0.05 : c.radius + deep; }
    if (from < 0.05) { error = "That is deeper than the middle of this round face"; return Manifold(); }
    // Bent in small steps, so that it stays round: cut into strips first
    const double step = std::min(c.radius * kPi / 60, std::max(0.4, c.radius * kPi / 60));
    Manifold slab = Manifold::Extrude(drawn.ToPolygons(), to - from);
    if (bad(slab)) { error = "There is nothing drawn to put on the face"; return Manifold(); }
    slab = slab.RefineToLength(std::max(step, (box.max.x - box.min.x) / 400)).Warp([&](vec3& p) {
        const double turn = p.x / c.radius, r = from + p.z;
        p = c.centre + up * p.y + (out * std::cos(turn) + across * std::sin(turn)) * r;
    });
    if (bad(slab)) { error = "Could not bend the drawing round this face"; return Manifold(); }
    if (!sink) {  // not past the ends of the face
        const double low = linalg::dot(c.centre, c.axis) + c.low, high = linalg::dot(c.centre, c.axis) + c.high;
        slab = slab.TrimByPlane(c.axis, low).TrimByPlane(-c.axis, -high);
    }
    return slab;
}

Manifold emboss(const faces::Mesh& m, const std::vector<char>& picked, const CrossSection& area, const SketchPlane& plane, Vector3 facing, double depth,
                bool sink, bool straight, std::string& error) {
    if (area.IsEmpty()) { error = "There is nothing drawn to put on the face"; return Manifold(); }
    const vec3 n = toV(plane.n);
    const double side = linalg::dot(toV(facing), n) < 0 ? -1 : 1;
    Cylinder c;
    if (!straight && cylinderOf(m, picked, c) && std::fabs(linalg::dot(c.axis, n)) < 0.01) {
        const Manifold out = wound(c, area, plane, n * side, depth, sink, error);
        if (error.empty() && bad(out)) error = "The drawing lies beside the face. Move it to over the face";
        return out;
    }
    // Straight on: the part of the faces that can be seen from there, as a skin, and of that what the drawing covers
    std::vector<char> seen = picked;
    bool any = false;
    for (size_t t = 0; t < seen.size(); t++) {
        seen[t] = picked[t] && linalg::dot(m.normals[t], n) * side > 0.05;
        any = any || seen[t];
    }
    if (!any) { error = "The face stands square to the sketch, so the drawing can't reach it. Draw on a plane that lies along the face"; return Manifold(); }
    const Manifold skin = sink ? faces::skin(m, seen, 0.02, -depth, error) : faces::skin(m, seen, -0.02, depth, error);
    if (!error.empty()) return Manifold();
    const manifold::Box box = skin.BoundingBox();
    const double reach = len(box.Size()) + len((box.min + box.max) / 2.0 - toV(plane.origin)) + 10;
    const Manifold column = Manifold::Extrude(area.ToPolygons(), 2 * reach).Translate({0, 0, -reach}).Transform(onPlane(plane));
    const Manifold out = skin ^ column;
    if (bad(out)) { error = "The drawing lies beside the face. Move it to over the face"; return Manifold(); }
    return out;
}

// ---------------------------------------------------------------------------
// Web
// ---------------------------------------------------------------------------
Manifold web(const Manifold& part, const std::vector<WebLine>& lines, const SketchPlane& plane, bool flip, std::string& error) {
    const manifold::Box box = part.BoundingBox();
    const double reach = len(box.Size()) + len((box.min + box.max) / 2.0 - toV(plane.origin)) + 20;
    const vec3 n = toV(plane.n);
    // The free space under a wall, down to where it meets the part. Not `closed`: somewhere it never does.
    auto under = [&](const CrossSection& wall, const CrossSection& start, double way, bool& closed) {
        closed = false;
        Manifold slab = Manifold::Extrude(wall.ToPolygons(), reach);
        Manifold top  = Manifold::Extrude(start.ToPolygons(), 0.02);
        if (way < 0) { slab = slab.Mirror({0, 0, 1}); top = top.Mirror({0, 0, 1}); }
        slab = slab.Transform(onPlane(plane));
        top  = top.Transform(onPlane(plane));
        std::vector<Manifold> free;
        bool open = false;
        for (const Manifold& lump : (slab - part).Decompose()) {
            if ((lump ^ top).Volume() < 1e-7) continue;
            double far = 0;
            const manifold::MeshGL64 mesh = lump.GetMeshGL64();
            for (size_t v = 0; v < mesh.vertProperties.size(); v += mesh.numProp)
                far = std::max(far, way * linalg::dot(vec3(mesh.vertProperties[v], mesh.vertProperties[v + 1], mesh.vertProperties[v + 2]) - toV(plane.origin), n));
            open = open || far > reach - 1e-3;
            free.push_back(lump);
        }
        closed = !open && !free.empty();
        return Manifold::BatchBoolean(free, manifold::OpType::Add);
    };
    auto towards = [&](double way, bool& all) {
        std::vector<Manifold> walls;
        all = true;
        for (const WebLine& l : lines) {
            bool closed = false;
            Manifold w = under(l.longer, l.drawn, way, closed);  // on to the walls beside it, when it runs into them
            if (!closed) w = under(l.drawn, l.drawn, way, closed);
            all = all && closed;
            if (closed) walls.push_back(w);
        }
        return Manifold::BatchBoolean(walls, manifold::OpType::Add);
    };
    const double middle = linalg::dot((box.min + box.max) / 2.0 - toV(plane.origin), n);
    double way = middle < 0 ? -1 : 1;
    if (flip) way = -way;
    bool all = false;
    Manifold out = towards(way, all);
    if (!all && !flip) {  // the other way then, if that works for every line
        bool other = false;
        const Manifold turned = towards(-way, other);
        if (other) return turned;
    }
    if (!all) {
        error = lines.size() == 1 ? "The web runs out into the open: there is nothing under a part of the line. Draw it where the part is under all of it, or flip it"
                                  : "One of the webs runs out into the open: there is nothing under a part of its line. Draw it where the part is under all of it, or flip it";
        return Manifold();
    }
    if (bad(out)) error = "There is no room for a web there";
    return out;
}

// ---------------------------------------------------------------------------
// Splitting along a drawing
// ---------------------------------------------------------------------------
CrossSection sideOf(const Polygon2& line, double reach) {
    std::vector<vec2> pts;
    for (Vector2 p : line)
        if (pts.empty() || linalg::length(vec2(p.x, p.y) - pts.back()) > 1e-6) pts.push_back({p.x, p.y});
    if (pts.size() < 2) return CrossSection();
    vec2 mid(0, 0);
    for (vec2 p : pts) mid += p / (double)pts.size();
    for (vec2 p : pts) reach = std::max(reach, 2 * linalg::length(p - mid));
    auto onto = [&](vec2 from, vec2 dir) {  // where a line from here leaves the circle
        dir /= linalg::length(dir);
        const vec2 d = from - mid;
        const double b = linalg::dot(d, dir), c = linalg::dot(d, d) - reach * reach;
        return from + dir * (-b + std::sqrt(std::max(0.0, b * b - c)));
    };
    const vec2 start = onto(pts.front(), pts.front() - pts[1]), end = onto(pts.back(), pts.back() - pts[pts.size() - 2]);
    pts.insert(pts.begin(), start);
    pts.push_back(end);
    const double a = std::atan2(end.y - mid.y, end.x - mid.x);
    double b = std::atan2(start.y - mid.y, start.x - mid.x);
    while (b <= a) b += 2 * kPi;
    // Round the outside of everything, well past the circle's own edge between the points
    const int steps = std::max(8, (int)std::ceil((b - a) / (kPi / 24)));
    for (int k = 1; k < steps; k++) {
        const double at = a + (b - a) * k / steps;
        pts.push_back(mid + vec2(std::cos(at), std::sin(at)) * reach);
    }
    return CrossSection(manifold::SimplePolygon(pts.begin(), pts.end()), CrossSection::FillRule::Positive);
}

Manifold splitFaces(const Manifold& part, const faces::Mesh& m, const std::vector<char>& picked, const CrossSection& area, const SketchPlane& plane, uint32_t mark,
                    std::string& error) {
    std::vector<vec3> verts = m.verts;
    std::vector<std::array<int, 3>> tris = m.tris;
    std::vector<int> from(tris.size());  // the triangle each of them was a part of
    std::iota(from.begin(), from.end(), 0);
    const vec3 o = toV(plane.origin), u = toV(plane.u), v = toV(plane.v);
    std::vector<vec2> flat;
    for (vec3 p : verts) flat.push_back({linalg::dot(p - o, u), linalg::dot(p - o, v)});
    const manifold::Polygons loops = area.ToPolygons();
    const double kOn = 1e-6;  // mm: on the line
    // Along one stretch of the drawing after the other, right across every triangle that the stretch touches
    for (const manifold::SimplePolygon& loop : loops)
        for (size_t s = 0; s < loop.size(); s++) {
            const vec2 a = loop[s], b = loop[(s + 1) % loop.size()], ab = b - a;
            const double l = linalg::length(ab);
            if (l < 1e-9) continue;
            const vec2 dir = ab / l, out(dir.y, -dir.x);
            auto side = [&](int p) { const double d = linalg::dot(flat[p] - a, out); return std::fabs(d) < kOn ? 0.0 : d; };
            std::map<std::pair<int, int>, int> halfway;  // sides that are cut -> the new corner on them
            for (size_t t = 0; t < tris.size(); t++) {
                if (!picked[from[t]]) continue;
                const double d[3] = {side(tris[t][0]), side(tris[t][1]), side(tris[t][2])};
                if (std::max({d[0], d[1], d[2]}) <= 0 || std::min({d[0], d[1], d[2]}) >= 0) continue;
                // where the line goes through the triangle, along the stretch
                double lo = 1e300, hi = -1e300;
                for (int k = 0; k < 3; k++) {
                    const int e = (k + 1) % 3;
                    auto at = [&](vec2 p) { const double x = linalg::dot(p - a, dir); lo = std::min(lo, x); hi = std::max(hi, x); };
                    if (d[k] == 0) at(flat[tris[t][k]]);
                    if (d[k] * d[e] < 0) at(flat[tris[t][k]] + (flat[tris[t][e]] - flat[tris[t][k]]) * (d[k] / (d[k] - d[e])));
                }
                if (std::min(hi, l) - std::max(lo, 0.0) < (hi - lo < kOn ? -kOn : kOn)) continue;
                for (int k = 0; k < 3; k++) {
                    int p = tris[t][k], q = tris[t][(k + 1) % 3];
                    if (d[k] * d[(k + 1) % 3] >= 0) continue;
                    if (p > q) std::swap(p, q);
                    auto [it, fresh] = halfway.insert({{p, q}, (int)verts.size()});
                    if (!fresh) continue;
                    const double dp = side(p), dq = side(q), at = dp / (dp - dq);
                    verts.push_back(verts[p] + (verts[q] - verts[p]) * at);
                    flat.push_back(flat[p] + (flat[q] - flat[p]) * at);
                }
            }
            if (halfway.empty()) continue;
            const size_t before = tris.size();
            for (size_t t = 0; t < before; t++) {
                const std::array<int, 3> c = tris[t];
                int mid[3], cuts = 0;
                for (int k = 0; k < 3; k++) {
                    auto it = halfway.find(std::minmax(c[k], c[(k + 1) % 3]));
                    mid[k] = it == halfway.end() ? -1 : it->second;
                    cuts += mid[k] >= 0;
                }
                if (!cuts) continue;
                auto put = [&](std::array<int, 3> n) { tris.push_back(n); from.push_back(from[t]); };
                if (cuts == 1) {
                    for (int k = 0; k < 3; k++)
                        if (mid[k] >= 0) { tris[t] = {c[k], mid[k], c[(k + 2) % 3]}; put({mid[k], c[(k + 1) % 3], c[(k + 2) % 3]}); break; }
                } else if (cuts == 2) {
                    for (int k = 0; k < 3; k++)
                        if (mid[k] < 0) {  // the corner across from the whole side is cut off
                            const int p = c[(k + 2) % 3], after = mid[(k + 2) % 3], ahead = mid[(k + 1) % 3];
                            tris[t] = {p, after, ahead};
                            put({after, c[k], c[(k + 1) % 3]});
                            put({after, c[(k + 1) % 3], ahead});
                            break;
                        }
                } else {
                    tris[t] = {mid[0], mid[1], mid[2]};
                    for (int k = 0; k < 3; k++) put({c[k], mid[k], mid[(k + 2) % 3]});
                }
            }
        }
    // Inside or outside, by how often a line from it crosses the drawing
    auto inside = [&](vec2 p) {
        int turns = 0;
        for (const manifold::SimplePolygon& loop : loops)
            for (size_t k = 0; k < loop.size(); k++) {
                const vec2 a = loop[k], b = loop[(k + 1) % loop.size()];
                if ((a.y > p.y) == (b.y > p.y)) continue;
                if (p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) turns += b.y > a.y ? 1 : -1;
            }
        return turns != 0;
    };
    std::vector<char> in(tris.size(), 0);
    double areaIn = 0, areaOut = 0;
    for (size_t t = 0; t < tris.size(); t++) {
        if (!picked[from[t]]) continue;
        in[t] = inside((flat[tris[t][0]] + flat[tris[t][1]] + flat[tris[t][2]]) / 3.0);
        const double size = len(linalg::cross(verts[tris[t][1]] - verts[tris[t][0]], verts[tris[t][2]] - verts[tris[t][0]])) / 2;
        (in[t] ? areaIn : areaOut) += size;
    }
    if (areaIn < 1e-4 || areaOut < 1e-4) { error = "The drawing doesn't cross the face, seen square to the sketch"; return Manifold(); }
    // The same mesh, with one more mark in it
    const manifold::MeshGL64 g = part.GetMeshGL64();
    manifold::MeshGL64 made;
    made.numProp = 3;
    made.tolerance = g.tolerance;
    for (vec3 p : verts) made.vertProperties.insert(made.vertProperties.end(), {p.x, p.y, p.z});
    std::vector<size_t> runOf(m.tris.size(), 0);
    for (size_t k = 0; k + 1 < g.runIndex.size(); k++)
        for (size_t t = g.runIndex[k] / 3; t < g.runIndex[k + 1] / 3; t++) runOf[t] = k;
    std::vector<std::vector<int>> runs(g.runOriginalID.size() + 1);
    for (size_t t = 0; t < tris.size(); t++) runs[in[t] ? runs.size() - 1 : runOf[from[t]]].push_back((int)t);
    for (size_t k = 0; k < runs.size(); k++) {
        if (runs[k].empty()) continue;
        const bool own = k + 1 == runs.size();
        made.runIndex.push_back(made.triVerts.size());
        made.runOriginalID.push_back(own ? mark : g.runOriginalID[k]);
        for (int i = 0; i < 12; i++) made.runTransform.push_back(own || g.runTransform.size() < 12 * (k + 1) ? (i % 4 == 0 && i < 9 ? 1.0 : 0.0) : g.runTransform[12 * k + i]);
        for (int t : runs[k])
            for (int c : tris[t]) made.triVerts.push_back(c);
    }
    made.runIndex.push_back(made.triVerts.size());
    const Manifold out(made);
    if (bad(out)) { error = "Could not split the face along this drawing"; return Manifold(); }
    return out;
}

// ---------------------------------------------------------------------------
// Fill inside
// ---------------------------------------------------------------------------
Manifold inside(const std::vector<const Manifold*>& of, const std::vector<Lid>& lids, std::string& error) {
    std::vector<Manifold> all;
    manifold::Box box;
    for (const Manifold* m : of) { all.push_back(*m); box = box.Union(m->BoundingBox()); }
    const Manifold walls = Manifold::BatchBoolean(all, manifold::OpType::Add);
    if (walls.IsEmpty()) { error = "There is nothing to fill yet"; return Manifold(); }
    const double room = 5;  // so much air round it: what gets there isn't closed in
    const vec3 lo = box.min - vec3(room), hi = box.max + vec3(room);
    std::vector<Manifold> cells = {Manifold::Cube(hi - lo).Translate(lo) - walls};
    for (const Lid& lid : lids) {
        std::vector<Manifold> next;
        for (const Manifold& c : cells) {  // (a hair below the rim, or the two sides would touch over the top of the wall)
            const auto [above, under] = c.SplitByPlane(lid.n, lid.d - 2e-4);
            for (const Manifold& half : {above, under}) if (!half.IsEmpty()) next.push_back(half);
        }
        cells = std::move(next);
    }
    std::vector<Manifold> closed;
    for (const Manifold& c : cells)
        for (const Manifold& piece : c.Decompose()) {
            const manifold::Box b = piece.BoundingBox();
            bool open = false;
            for (int k = 0; k < 3; k++) open = open || b.min[k] < lo[k] + room / 2 || b.max[k] > hi[k] - room / 2;
            if (!open && piece.Volume() > 1e-3) closed.push_back(piece);  // (less than 0: the outside of something that floats in there)
        }
    if (closed.empty()) {
        error = lids.empty() ? "Nothing in it is closed off. Click the flat rim that a lid would lie on" : "It isn't closed: there is still a way out below that lid. Click the rim of the other openings too";
        return Manifold();
    }
    const Manifold full = Manifold::BatchBoolean(closed, manifold::OpType::Add) - walls;
    if (bad(full)) { error = "Could not fill it"; return Manifold(); }
    return full.AsOriginal();
}

// ---------------------------------------------------------------------------
// Bounding solid
// ---------------------------------------------------------------------------
Manifold bounding(const std::vector<const Manifold*>& of, bool cylinder, int axis, double gap, std::string& error) {
    std::vector<vec3> pts;
    for (const Manifold* m : of) {
        const manifold::MeshGL64 g = m->Hull().GetMeshGL64();
        for (size_t v = 0; v + 2 < g.vertProperties.size(); v += g.numProp) pts.push_back({g.vertProperties[v], g.vertProperties[v + 1], g.vertProperties[v + 2]});
    }
    if (pts.empty()) { error = "There is nothing to go round yet"; return Manifold(); }
    vec3 lo = pts[0], hi = pts[0];
    for (vec3 p : pts) { lo = linalg::min(lo, p); hi = linalg::max(hi, p); }
    if (!cylinder) {
        lo -= vec3(gap); hi += vec3(gap);
        if (hi.x - lo.x < 1e-3 || hi.y - lo.y < 1e-3 || hi.z - lo.z < 1e-3) { error = "With an offset this far below 0 nothing is left of it"; return Manifold(); }
        return Manifold::Cube(hi - lo).Translate(lo);
    }
    const int a = (axis + 1) % 3, b = (axis + 2) % 3;
    // The smallest circle round the points, seen along the axis (Welzl, one point after the other)
    std::vector<vec2> flat;
    for (vec3 p : pts) flat.push_back({p[a], p[b]});
    for (size_t k = 1; k < flat.size(); k++) std::swap(flat[k], flat[(k * 7919u) % (k + 1)]);  // (in no particular order, or it is slow)
    vec2 c = flat[0];
    double r = 0;
    auto off = [&](vec2 p) { return linalg::length(p - c) > r * (1 + 1e-12) + 1e-9; };
    auto two = [&](vec2 p, vec2 q) { c = (p + q) / 2.0; r = linalg::length(p - q) / 2; };
    for (size_t i = 1; i < flat.size(); i++) {
        if (!off(flat[i])) continue;
        c = flat[i]; r = 0;
        for (size_t j = 0; j < i; j++) {
            if (!off(flat[j])) continue;
            two(flat[i], flat[j]);
            for (size_t k = 0; k < j; k++) {
                if (!off(flat[k])) continue;
                const vec2 p = flat[j] - flat[i], q = flat[k] - flat[i];
                const double d = 2 * (p.x * q.y - p.y * q.x);
                if (std::fabs(d) < 1e-12) { if (linalg::length(q) > linalg::length(p)) two(flat[i], flat[k]); continue; }
                const double pp = linalg::dot(p, p), qq = linalg::dot(q, q);
                c = flat[i] + vec2(q.y * pp - p.y * qq, p.x * qq - q.x * pp) / d;
                r = linalg::length(c - flat[i]);
            }
        }
    }
    const int pieces = 96;
    r = r / std::cos(kPi / pieces) + gap;  // (its flat sides go round the points too)
    const double tall = hi[axis] - lo[axis] + 2 * gap;
    if (r < 1e-3 || tall < 1e-3) { error = "With an offset this far below 0 nothing is left of it"; return Manifold(); }
    vec3 at(0, 0, 0), ax(0, 0, 0), bx(0, 0, 0), up(0, 0, 0);
    at[a] = c.x; at[b] = c.y; at[axis] = lo[axis] - gap;
    ax[a] = 1; bx[b] = 1; up[axis] = 1;
    return Manifold::Cylinder(tall, r, r, pieces).Transform(manifold::mat3x4(ax, bx, up, at));
}

}  // namespace solids
