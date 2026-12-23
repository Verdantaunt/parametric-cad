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

}  // namespace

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
        std::vector<std::pair<Vector3, Vector3>> pieces;
        for (size_t i = 0; i < whole.size(); i++)
            if (curved[i]) pieces.push_back({whole[i].a, whole[i].b});
        for (size_t i = 0; i < whole.size(); i++) {
            if (!curved[i]) { out.push_back({whole[i]}); continue; }
            con::Circle c;
            bool known = false;
            for (const PartEdge& o : out)
                known = known || (o.round && std::fabs(Vector3Distance(whole[i].a, o.centre) - o.radius) < 0.01f && std::fabs(Vector3Distance(whole[i].b, o.centre) - o.radius) < 0.01f);
            if (known || !con::circleOf(pieces, {whole[i].a, whole[i].b}, c) || c.radius < 0.05f) continue;
            float round = 0;  // is it there all the way round?
            for (const auto& [a, b] : pieces)
                if (std::fabs(Vector3Distance(a, c.centre) - c.radius) < 0.01f && std::fabs(Vector3Distance(b, c.centre) - c.radius) < 0.01f)
                    round += 2 * std::asin(std::min(1.0f, Vector3Distance(a, b) / (2 * c.radius)));
            if (std::fabs(round - 2 * PI) > 0.02f) continue;
            PartEdge e{whole[i]};
            e.round = true;
            e.centre = c.centre;
            e.radius = c.radius;
            out.push_back(e);
        }
    }
    return out;
}

bool tiedShape(const PartEdge& e, const SketchPlane& plane, Shape& out) {
    out = Shape{};
    out.link = {e.ref};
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
    out.pts = {plane.to2D(e.ref.a), plane.to2D(e.ref.b)};
    return Vector2Distance(out.pts[0], out.pts[1]) > 0.01f;
}

bool tiedOutline(const std::vector<Vector3>& loop, const std::vector<PartEdge>& edges, const SketchPlane& plane, Shape& out) {
    for (const PartEdge& e : edges) {
        if (!e.round) continue;
        bool all = loop.size() >= 8;
        for (Vector3 p : loop) all = all && std::fabs(Vector3Distance(p, e.centre) - e.radius) < 0.01f;
        if (all && tiedShape(e, plane, out)) { out.construction = false; return true; }
    }
    std::vector<int> made;  // which edge each stretch of the outline lies on
    for (size_t i = 0; i < loop.size(); i++) {
        Vector3 a = loop[i], b = loop[(i + 1) % loop.size()];
        if (same(a, b)) continue;
        int found = -1;
        for (size_t k = 0; k < edges.size() && found < 0; k++) {
            if (edges[k].round) continue;
            const EdgeRef& e = edges[k].ref;
            float len = Vector3Distance(e.a, e.b);
            auto on = [&](Vector3 p) { return Vector3Distance(p, e.a) + Vector3Distance(p, e.b) < len + 1e-3f; };
            if (on(a) && on(b)) found = (int)k;
        }
        if (found < 0) return false;
        if (made.empty() || made.back() != found) made.push_back(found);
    }
    if (made.size() > 1 && made.front() == made.back()) made.pop_back();
    if (made.size() < 3 || made.size() > 60) return false;
    out = Shape{};
    out.type = ShapeType::Polyline;
    out.closed = true;
    for (int k : made) out.link.push_back(edges[k].ref);
    // corner i is where edge i begins: the end it shares with the edge before
    for (size_t i = 0; i < made.size(); i++) {
        const EdgeRef &e = edges[made[i]].ref, &was = edges[made[(i + made.size() - 1) % made.size()]].ref;
        bool atA = std::min(Vector3Distance(e.a, was.a), Vector3Distance(e.a, was.b)) < std::min(Vector3Distance(e.b, was.a), Vector3Distance(e.b, was.b));
        out.pts.push_back(plane.to2D(atA ? e.a : e.b));
    }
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
