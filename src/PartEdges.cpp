// See PartEdges.h.

#include "PartEdges.h"
#include "Construct.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace {

const float kSame = 2e-3f;  // mm: the same place

bool same(Vector3 a, Vector3 b) { return Vector3Distance(a, b) < kSame; }

float toLine(Vector3 p, Vector3 a, Vector3 dir) {
    Vector3 d = Vector3Subtract(p, a);
    return Vector3Length(Vector3Subtract(d, Vector3Scale(dir, Vector3DotProduct(d, dir))));
}

bool sameFaces(const EdgeRef& a, const EdgeRef& b) {
    auto is = [](Vector3 p, Vector3 q) { return Vector3DotProduct(p, q) > 0.9999f; };
    return (is(a.n1, b.n1) && is(a.n2, b.n2)) || (is(a.n1, b.n2) && is(a.n2, b.n1));
}

// How far from its circle a corner of a curve can lie. The inside of a shelled part is not exact: it is made with a ball of
// flat pieces.
float roundTo(float radius) { return Clamp(0.03f * radius, 0.01f, 0.03f); }

// How far round the arc p lies from its start, in radians; -1 when it isn't on it.
float along(const PartEdge& e, Vector3 p) {
    Vector3 d = Vector3Subtract(p, e.centre), s = Vector3Subtract(e.from, e.centre);
    if (std::fabs(Vector3Length(d) - e.radius) > roundTo(e.radius) || std::fabs(Vector3DotProduct(d, e.n)) > 0.01f) return -1;
    if (same(p, e.from)) return 0;
    if (same(p, e.to)) return e.turn;
    float a = std::atan2(Vector3DotProduct(Vector3CrossProduct(s, d), e.n), Vector3DotProduct(s, d));
    if (a < 0) a += 2 * PI;
    return a <= e.turn ? a : -1;
}

// The circle that lies closest to these points of a plane.
bool circleThrough(const std::vector<Vector2>& pts, Vector2& centre, float& radius) {
    if (pts.size() < 3) return false;
    double mx = 0, my = 0;
    for (Vector2 p : pts) { mx += p.x / (double)pts.size(); my += p.y / (double)pts.size(); }
    double xx = 0, xy = 0, yy = 0, xz = 0, yz = 0, zz = 0;
    for (Vector2 p : pts) {
        double x = p.x - mx, y = p.y - my, z = x * x + y * y;
        xx += x * x; xy += x * y; yy += y * y; xz += x * z; yz += y * z; zz += z;
    }
    double det = xx * yy - xy * xy;
    if (det < 1e-9 * (xx + yy) * (xx + yy)) return false;  // in line
    double cx = (xz * yy - yz * xy) / (2 * det), cy = (yz * xx - xz * xy) / (2 * det);
    centre = {(float)(mx + cx), (float)(my + cy)};
    radius = (float)std::sqrt(cx * cx + cy * cy + zz / (double)pts.size());
    return true;
}

bool onCurve(const PartEdge& e, Vector3 p) {
    return e.arc ? along(e, p) >= 0 : e.round && std::fabs(Vector3Distance(p, e.centre) - e.radius) < roundTo(e.radius);
}

enum class Curve { None, Arc, Circle };

// The whole curve that `picked` is a piece of, when that is one arc from a corner or a straight side to the next, or a circle.
// It looks at all its corners together, so it finds one that isn't exact too.
Curve arcAlong(const std::vector<std::pair<Vector3, Vector3>>& pieces, std::pair<Vector3, Vector3> picked, Vector3 n, PartEdge& out) {
    SketchPlane flat;
    flat.origin = picked.first;
    flat.n = n;
    flat.u = Vector3Normalize(Vector3Subtract(picked.second, picked.first));
    flat.v = Vector3CrossProduct(n, flat.u);
    std::vector<Vector3> ends[2] = {{picked.first}, {picked.second}};  // from the picked piece out, both ways
    std::vector<Vector2> pts = {flat.to2D(picked.first), flat.to2D(picked.second)};
    std::vector<char> used(pieces.size(), 0);
    bool done[2] = {false, false};
    Vector2 centre{0, 0};
    float radius = 0;
    auto fits = [&](const std::vector<Vector2>& p) {
        if (!circleThrough(p, centre, radius)) return false;
        for (Vector2 q : p)
            if (std::fabs(Vector2Distance(q, centre) - radius) > roundTo(radius)) return false;
        return true;
    };
    auto circle = [&] {
        if (radius < 0.05f) return Curve::None;
        float least = radius, most = radius;
        for (Vector2 q : pts) { least = std::min(least, Vector2Distance(q, centre)); most = std::max(most, Vector2Distance(q, centre)); }
        out.round = true;
        out.n = n;
        out.centre = flat.to3D(centre);
        out.radius = most - least < 0.01f ? most : radius;  // (corners halfway along a flat piece lie a little inside)
        return Curve::Circle;
    };
    auto smallGap = [&] { return std::min(0.2f, 0.06f * radius); };
    while (!done[0] || !done[1]) {
        // the shortest one first: by the time a straight side comes up, the circle is known
        int next = -1, way = 0;
        Vector3 to{0, 0, 0};
        float shortest = 1e30f;
        for (int side = 0; side < 2; side++) {
            if (done[side]) continue;
            bool more = false;
            Vector3 at = ends[side].back(), before = ends[side].size() > 1 ? ends[side][ends[side].size() - 2] : ends[1 - side][0];
            Vector3 dir = Vector3Normalize(Vector3Subtract(at, before));
            for (size_t k = 0; k < pieces.size(); k++) {
                if (used[k]) continue;
                Vector3 far;
                if (same(pieces[k].first, at)) far = pieces[k].second;
                else if (same(pieces[k].second, at)) far = pieces[k].first;
                else continue;
                float len = Vector3Distance(at, far);
                if (same(far, at) || same(far, before) || std::fabs(Vector3DotProduct(Vector3Subtract(far, at), n)) > 0.01f) continue;
                if (Vector3DotProduct(dir, Vector3Scale(Vector3Subtract(far, at), 1 / len)) < 0.87f) continue;
                more = true;
                if (len < shortest) { shortest = len; next = (int)k; way = side; to = far; }
            }
            if (!more && pts.size() >= 6) {
                // a tiny piece can be missing where something else touches the curve: go on after it
                float best = smallGap();
                for (size_t k = 0; k < pieces.size(); k++)
                    for (int turned = 0; turned < 2 && !used[k]; turned++) {
                        const Vector3 near = turned ? pieces[k].second : pieces[k].first, far = turned ? pieces[k].first : pieces[k].second;
                        const float gap = Vector3Distance(at, near);
                        if (gap >= best || Vector3DotProduct(dir, Vector3Normalize(Vector3Subtract(far, near))) < 0.8f || std::fabs(Vector3DotProduct(Vector3Subtract(far, at), n)) > 0.01f) continue;
                        if (std::fabs(Vector2Distance(flat.to2D(near), centre) - radius) > 0.01f || std::fabs(Vector2Distance(flat.to2D(far), centre) - radius) > 0.01f) continue;
                        best = gap;
                        more = true;
                        shortest = Vector3Distance(near, far); next = (int)k; way = side; to = far;
                    }
            }
            if (!more) done[side] = true;
        }
        if (next < 0) break;
        std::vector<Vector2> grown = pts;
        grown.push_back(flat.to2D(to));
        const Vector2 c = centre;
        const float r = radius;
        const bool known = pts.size() >= 4;
        if (known && shortest > 0.6f * r) { done[way] = true; continue; }  // a straight side
        if (!fits(grown)) {
            if (known) return Curve::None;  // it bends another way there: not one arc
            centre = c; radius = r;
            if (pts.size() == 2) { done[way] = true; continue; }
            return Curve::None;
        }
        if (same(to, ends[1 - way].back())) return pts.size() < 8 ? Curve::None : circle();  // all the way round
        used[next] = 1;
        ends[way].push_back(to);
        pts = grown;
    }
    if (pts.size() < 4 || !fits(pts) || radius < 0.05f) return Curve::None;
    if (pts.size() >= 12 && Vector3Distance(ends[0].back(), ends[1].back()) < smallGap()) return circle();
    out.arc = true;
    out.n = n;
    out.from = ends[0].back();
    out.to = ends[1].back();
    Vector2 a = flat.to2D(out.from), b = flat.to2D(out.to);
    Vector2 da = Vector2Subtract(flat.to2D(picked.first), centre), db = Vector2Subtract(flat.to2D(picked.second), centre);
    if (da.x * db.y - da.y * db.x < 0) { std::swap(out.from, out.to); std::swap(a, b); }
    da = Vector2Subtract(a, centre); db = Vector2Subtract(b, centre);
    out.turn = std::atan2(da.x * db.y - da.y * db.x, da.x * db.x + da.y * db.y);
    if (out.turn < 0) out.turn += 2 * PI;
    float worst = 0;
    for (Vector2 q : pts) worst = std::max(worst, std::fabs(Vector2Distance(q, centre) - radius));
    out.pieces = worst < 0.002f ? (int)pts.size() - 1 : 0;
    const float step = 2 * radius * std::sin(out.turn / (2 * (float)(pts.size() - 1)));
    for (const auto& side : ends)
        for (size_t k = 1; k < side.size(); k++)
            if (std::fabs(Vector3Distance(side[k - 1], side[k]) - step) > 0.002f) out.pieces = 0;
    // Cut off by something halfway along a flat piece at one or both ends: those two corners lie a little inside the circle,
    // all the others are right on it.
    std::vector<Vector2> line;
    for (size_t k = ends[0].size(); k-- > 0;) line.push_back(flat.to2D(ends[0][k]));
    for (Vector3 q : ends[1]) line.push_back(flat.to2D(q));
    bool cut = false;
    if (worst > 0.0005f && line.size() >= 5) {
        const std::vector<Vector2> inner(line.begin() + 1, line.end() - 1);
        Vector2 c;
        float r = 0;
        if (circleThrough(inner, c, r) && r > 0.05f) {
            const float side = Vector2Distance(inner[0], inner[1]);
            cut = true;
            for (size_t k = 0; k < inner.size(); k++)
                cut = cut && std::fabs(Vector2Distance(inner[k], c) - r) < 0.0015f && (k == 0 || std::fabs(Vector2Distance(inner[k - 1], inner[k]) - side) < 0.002f);
            const Vector2 u = Vector2Subtract(inner[0], c), v = Vector2Subtract(inner[1], c);
            const float step2 = std::atan2(u.x * v.y - u.y * v.x, u.x * v.x + u.y * v.y);
            auto onNext = [&](Vector2 from, Vector2 end, float by) {  // is it on the flat piece that would come next?
                const Vector2 next = Vector2Add(c, Vector2Rotate(Vector2Subtract(from, c), by)), d = Vector2Subtract(next, from), e = Vector2Subtract(end, from);
                return std::fabs(d.x * e.y - d.y * e.x) < 0.0025f * side && Vector2DotProduct(d, e) > 0 && Vector2Length(e) < side + 0.002f;
            };
            cut = cut && onNext(inner.front(), line.front(), -step2) && onNext(inner.back(), line.back(), step2);
            if (cut) { centre = c; radius = r; }
        }
    }
    // The end of a thread: the arc runs on into a curve that slowly leaves it. Only what is right on one circle counts,
    // or its middle would be a little beside the middle of the screw.
    bool core = false;
    for (size_t off = 1; off <= 4 && !cut && !core && worst > 0.002f && line.size() >= off + 6; off++)
        for (size_t left = 0; left <= off && !core; left++) {
            const std::vector<Vector2> inner(line.begin() + left, line.end() - (off - left));
            Vector2 c;
            float r = 0;
            if (!circleThrough(inner, c, r) || r < 0.05f) continue;
            core = true;
            for (Vector2 q : inner) core = core && std::fabs(Vector2Distance(q, c) - r) < 0.0005f;
            if (left > 0) core = core && std::fabs(Vector2Distance(line[left - 1], c) - r) > 0.002f;
            if (left < off) core = core && std::fabs(Vector2Distance(line[line.size() - (off - left)], c) - r) > 0.002f;
            if (!core) continue;
            const bool turned = Vector2Distance(line.front(), a) > Vector2Distance(line.back(), a);
            a = turned ? inner.back() : inner.front();
            b = turned ? inner.front() : inner.back();
            out.from = flat.to3D(a);
            out.to = flat.to3D(b);
            centre = c;
            radius = r;
        }
    if (cut || core) {
        const Vector2 u = Vector2Subtract(a, centre), v = Vector2Subtract(b, centre);
        out.turn = std::atan2(u.x * v.y - u.y * v.x, u.x * v.x + u.y * v.y);
        if (out.turn < 0) out.turn += 2 * PI;
    } else if (worst > 0.002f && Vector2Distance(a, b) > 0.05f) {  // not exact: its ends are, and nearly always a whole number of degrees
        float whole = std::round(out.turn * RAD2DEG) * DEG2RAD;
        if (whole > 0 && std::fabs(whole - out.turn) < 0.006f) out.turn = whole;
        Vector2 half = Vector2Scale(Vector2Subtract(b, a), 0.5f);
        radius = Vector2Length(half) / std::sin(out.turn / 2);
        float in = 1 / std::tan(out.turn / 2);
        centre = Vector2Add(Vector2Add(a, half), {-half.y * in, half.x * in});
    }
    out.centre = flat.to3D(centre);
    out.radius = radius;
    return out.turn > 0.01f ? Curve::Arc : Curve::None;
}

}  // namespace

bool arcOf(const std::vector<std::pair<Vector3, Vector3>>& all, std::pair<Vector3, Vector3> picked, Vector3 n, PartEdge& out) {
    PartEdge whole = out;
    if (const Curve c = arcAlong(all, picked, n, whole); c != Curve::None) {
        if (c == Curve::Arc) out = whole;
        return c == Curve::Arc;
    }
    // without the straight sides it runs into: with one of those, a very big circle would fit as well
    std::vector<std::pair<Vector3, Vector3>> pieces;
    for (const auto& [a, b] : all)
        if (Vector3Distance(a, b) < 3 * Vector3Distance(picked.first, picked.second)) pieces.push_back({a, b});
    con::Circle c;
    if (!con::circleOf(pieces, picked, c) || c.radius < 0.05f || std::fabs(Vector3DotProduct(c.normal, n)) < 0.999f) return false;
    // its pieces: both ends on the circle, and short (a flat side can go from one end of the arc to the other)
    std::vector<std::pair<Vector3, Vector3>> on;
    for (auto [a, b] : pieces) {
        Vector3 da = Vector3Subtract(a, c.centre), db = Vector3Subtract(b, c.centre);
        if (std::fabs(Vector3Length(da) - c.radius) > 0.01f || std::fabs(Vector3Length(db) - c.radius) > 0.01f) continue;
        float side = Vector3DotProduct(Vector3CrossProduct(da, db), n);
        if (Vector3DotProduct(da, db) < 0.8f * c.radius * c.radius) continue;
        if (side < 0) std::swap(a, b);
        on.push_back({a, b});
    }
    // from the picked piece as far as they go, both ways
    Vector3 da = Vector3Subtract(picked.first, c.centre), db = Vector3Subtract(picked.second, c.centre);
    if (Vector3DotProduct(Vector3CrossProduct(da, db), n) < 0) std::swap(picked.first, picked.second);
    out.from = picked.first;
    out.to = picked.second;
    for (size_t k = 0; k <= on.size(); k++) {
        bool grew = false;
        for (const auto& [a, b] : on) {
            if (same(a, out.to) && !same(b, out.to)) { out.to = b; grew = true; if (same(out.to, out.from)) return false; }
            if (same(b, out.from) && !same(a, out.from)) { out.from = a; grew = true; if (same(out.to, out.from)) return false; }
        }
        if (!grew) break;
    }
    out.arc = true;
    out.centre = c.centre;
    out.radius = c.radius;
    out.n = n;
    Vector3 s = Vector3Subtract(out.from, c.centre), e = Vector3Subtract(out.to, c.centre);
    out.turn = std::atan2(Vector3DotProduct(Vector3CrossProduct(s, e), n), Vector3DotProduct(s, e));
    if (out.turn < 0) out.turn += 2 * PI;
    return out.turn > 0.01f;
}

bool circleIn(const std::vector<std::pair<Vector3, Vector3>>& pieces, std::pair<Vector3, Vector3> picked, Vector3 n, Vector3& centre, float& radius) {
    PartEdge e;
    if (arcAlong(pieces, picked, n, e) != Curve::None) { centre = e.centre; radius = e.radius; return true; }
    con::Circle c;
    if (!con::circleOf(pieces, picked, c)) return false;
    centre = c.centre;
    radius = c.radius;
    return true;
}

std::vector<PartEdge> edgesIn(const BuildResult& r, const SketchPlane& plane, const std::set<int>& skip) {
    std::vector<PartEdge> out;
    std::map<int, std::vector<EdgeRef>> bodies;
    auto on = [&](Vector3 p) { return std::fabs(Vector3DotProduct(Vector3Subtract(p, plane.origin), plane.n)) < 0.01f; };
    for (size_t i = 0; i < r.edges.size(); i++) {
        auto [a, b] = r.edges[i];
        if (!on(a) || !on(b) || same(a, b) || skip.count(r.edgeBody[i])) continue;
        EdgeRef e;
        e.a = a; e.b = b;
        e.n1 = r.edgeNormals[i].first; e.n2 = r.edgeNormals[i].second;
        e.concave = !r.edgeConvex[i];
        bodies[r.edgeBody[i]].push_back(e);
    }
    for (auto& [body, list] : bodies) {
        if (list.size() > 3000) continue;  // an imported mesh: nothing to hold on to
        // pieces in line with each other, between the same faces, are one edge
        std::vector<char> used(list.size(), 0);
        for (size_t i = 0; i < list.size(); i++) {
            if (used[i]) continue;
            EdgeRef& e = list[i];
            Vector3 dir = Vector3Normalize(Vector3Subtract(e.b, e.a));
            for (bool grew = true; grew;) {
                grew = false;
                for (size_t j = 0; j < list.size(); j++) {
                    if (j == i || used[j] || !sameFaces(e, list[j]) || toLine(list[j].a, e.a, dir) > kSame || toLine(list[j].b, e.a, dir) > kSame) continue;
                    Vector3 a = list[j].a, b = list[j].b;
                    if (Vector3DotProduct(Vector3Subtract(b, a), dir) < 0) std::swap(a, b);
                    if (same(a, e.b)) e.b = b;
                    else if (same(b, e.a)) e.a = a;
                    else continue;
                    used[j] = 1;
                    grew = true;
                }
            }
        }
        std::vector<EdgeRef> whole;
        for (size_t i = 0; i < list.size(); i++)
            if (!used[i]) whole.push_back(list[i]);
        // the pieces of a curve: they meet at a small angle
        std::vector<char> curved(whole.size(), 0);
        for (size_t i = 0; i < whole.size(); i++)
            for (size_t j = i + 1; j < whole.size(); j++) {
                Vector3 p = Vector3Subtract(whole[i].b, whole[i].a), q = Vector3Subtract(whole[j].b, whole[j].a);
                bool ahead = same(whole[i].b, whole[j].a) || same(whole[i].a, whole[j].b), across = same(whole[i].a, whole[j].a) || same(whole[i].b, whole[j].b);
                if (!ahead && !across) continue;
                float c = Vector3DotProduct(Vector3Normalize(p), Vector3Normalize(q)) * (ahead ? 1 : -1);
                // (a long line that runs into a rounding stays a line)
                float lp = Vector3Length(p), lq = Vector3Length(q);
                if (c > 0.87f) { if (lp < 3 * lq) curved[i] = 1; if (lq < 3 * lp) curved[j] = 1; }
            }
        std::vector<std::pair<Vector3, Vector3>> pieces, any;
        for (const EdgeRef& e : whole) any.push_back({e.a, e.b});
        for (size_t i = 0; i < whole.size(); i++)
            if (curved[i]) pieces.push_back({whole[i].a, whole[i].b});
        auto addCurve = [&](size_t i, bool rest) {
            if (!curved[i]) return;
            con::Circle c;
            bool known = false;
            for (const PartEdge& o : out)
                known = known || (onCurve(o, whole[i].a) && onCurve(o, whole[i].b));
            if (known) return;
            PartEdge e{whole[i]};
            if (arcAlong(any, {whole[i].a, whole[i].b}, plane.n, e) != Curve::None) { out.push_back(e); return; }
            if (!rest) return;
            if (!con::circleOf(pieces, {whole[i].a, whole[i].b}, c) || c.radius < 0.05f) return;
            float round = 0;  // is it there all the way round?
            for (const auto& [a, b] : pieces)
                if (std::fabs(Vector3Distance(a, c.centre) - c.radius) < roundTo(c.radius) && std::fabs(Vector3Distance(b, c.centre) - c.radius) < roundTo(c.radius))
                    round += 2 * std::asin(std::min(1.0f, Vector3Distance(a, b) / (2 * c.radius)));
            if (std::fabs(round - 2 * PI) > 0.02f) {
                if (arcOf(pieces, {whole[i].a, whole[i].b}, plane.n, e)) out.push_back(e);
                return;
            }
            e.round = true;
            e.centre = c.centre;
            e.radius = c.radius;
            out.push_back(e);
        };
        for (size_t i = 0; i < whole.size() * 2; i++) {  // whole curves first, then what is left of them
            const bool rest = i >= whole.size();
            addCurve(i % whole.size(), rest);
        }
        const size_t bends = out.size();
        for (size_t i = 0; i < whole.size(); i++) {
            if (curved[i]) continue;
            bool known = false;  // a longer piece of an arc
            for (size_t k = 0; k < bends; k++) known = known || (onCurve(out[k], whole[i].a) && onCurve(out[k], whole[i].b) && Vector3Distance(whole[i].a, whole[i].b) < 0.6f * out[k].radius);
            if (!known) out.push_back({whole[i]});
        }
    }
    return out;
}

std::vector<PartEdge> sectionEdges(const BuildResult& half, const SketchPlane& plane) {
    std::vector<PartEdge> out = edgesIn(half, plane);
    out.erase(std::remove_if(out.begin(), out.end(), [&](const PartEdge& e) {
        return Vector3DotProduct(e.ref.n1, plane.n) < 0.9999f && Vector3DotProduct(e.ref.n2, plane.n) < 0.9999f;
    }), out.end());
    for (PartEdge& e : out) e.section = true;
    return out;
}

void addSection(std::vector<PartEdge>& edges, const std::vector<PartEdge>& section) {
    const size_t own = edges.size();
    for (const PartEdge& s : section) {
        const Vector3 mid = Vector3Lerp(s.ref.a, s.ref.b, 0.5f);
        bool known = false;
        for (size_t k = 0; k < own && !known; k++) {
            const PartEdge& e = edges[k];
            if (s.round || s.arc) known = (e.round || e.arc) && Vector3Distance(e.centre, s.centre) < 0.01f && std::fabs(e.radius - s.radius) < 0.01f;
            else known = !e.round && !e.arc && Vector3Distance(mid, e.ref.a) + Vector3Distance(mid, e.ref.b) < Vector3Distance(e.ref.a, e.ref.b) + kSame;
        }
        if (!known) edges.push_back(s);
    }
}

bool tiedShape(const PartEdge& e, const SketchPlane& plane, Shape& out) {
    out = Shape{};
    out.link = {e.ref};
    out.section = e.section;
    out.construction = true;
    if (e.round) {
        Vector3 across = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(e.ref.a, e.centre), Vector3Subtract(e.ref.b, e.centre)));
        if (std::fabs(Vector3DotProduct(across, plane.n)) < 0.999f) return false;
        out.type = ShapeType::Circle;
        out.pos = plane.to2D(e.centre);
        out.diameter = 2 * e.radius;
        return true;
    }
    out.type = ShapeType::Polyline;
    if (e.arc) {
        out.pts = {plane.to2D(e.from), plane.to2D(e.to)};
        out.bulges = {std::tan(e.turn / 4) * (Vector3DotProduct(e.n, plane.n) < 0 ? -1 : 1)};
        out.arcPieces = {e.pieces};
        return Vector2Distance(out.pts[0], out.pts[1]) > 0.01f;
    }
    out.pts = {plane.to2D(e.ref.a), plane.to2D(e.ref.b)};
    return Vector2Distance(out.pts[0], out.pts[1]) > 0.01f;
}

bool tiedOutline(const std::vector<Vector3>& loop, const std::vector<PartEdge>& edges, const SketchPlane& plane, Shape& out) {
    for (const PartEdge& e : edges) {
        if (!e.round) continue;
        bool all = loop.size() >= 8;
        for (Vector3 p : loop) all = all && std::fabs(Vector3Distance(p, e.centre) - e.radius) < roundTo(e.radius);
        if (all && tiedShape(e, plane, out)) { out.construction = false; return true; }
    }
    struct Side { int edge; Vector3 start; float way; };  // way: 1 along the arc, -1 against it, 0 straight
    std::vector<Side> made;  // which edge each stretch of the outline lies on
    bool curved = false;
    for (size_t i = 0; i < loop.size(); i++) {
        Vector3 a = loop[i], b = loop[(i + 1) % loop.size()];
        if (same(a, b)) continue;
        Side found{-1, a, 0};
        for (size_t k = 0; k < edges.size() && found.edge < 0; k++) {
            const PartEdge& e = edges[k];
            if (e.round) continue;
            if (e.arc) {
                float x = along(e, a), y = along(e, b);
                if (x >= 0 && y >= 0 && std::fabs(x - y) < 0.7f) { found.edge = (int)k; found.way = y > x ? 1.0f : -1.0f; curved = true; }
                continue;
            }
            float len = Vector3Distance(e.ref.a, e.ref.b);
            auto on = [&](Vector3 p) { return Vector3Distance(p, e.ref.a) + Vector3Distance(p, e.ref.b) < len + 1e-3f; };
            if (on(a) && on(b)) found.edge = (int)k;
        }
        if (found.edge < 0) return false;
        if (made.empty() || made.back().edge != found.edge) made.push_back(found);
    }
    if (made.size() > 1 && made.front().edge == made.back().edge) {  // the outline began in the middle of this one
        made.front().start = made.back().start;
        made.pop_back();
    }
    if (made.size() < (curved ? 2 : 3) || made.size() > 60) return false;
    out = Shape{};
    out.type = ShapeType::Polyline;
    out.closed = true;
    for (const Side& m : made) {
        const PartEdge& e = edges[m.edge];
        out.link.push_back(e.ref);
        out.section = e.section;
        out.pts.push_back(plane.to2D(m.start));
        if (curved) out.arcPieces.push_back(e.pieces);
        if (curved) out.bulges.push_back(e.arc ? std::tan(e.turn / 4) * m.way * (Vector3DotProduct(e.n, plane.n) < 0 ? -1 : 1) : 0);
    }
    if (curved) return true;
    return std::fabs(signedArea(out.pts)) > 1e-3f;
}

void dropUnusedEdges(Feature& sk) {
    auto needed = [&](int id) {
        for (const SketchRule& r : sk.rules)
            for (const SketchRef& f : r.refs)
                if (f.shape == id) return true;
        for (const SketchDim& d : sk.dims)
            if (d.shapeA == id || d.shapeB == id) return true;
        for (const Shape& s : sk.shapes)
            if (s.sourceShape == id && s.id != id) return true;
        return false;
    };
    sk.shapes.erase(std::remove_if(sk.shapes.begin(), sk.shapes.end(), [&](const Shape& s) { return s.borrowed && !needed(s.id); }), sk.shapes.end());
}
