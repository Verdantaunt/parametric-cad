// The hollow for the Shell tool (see Shell.h).
//
// Everything within a wall's thickness of the surface is the surface swept with a ball: one rounded
// piece per triangle, all added together. Manifold can do this itself (MinkowskiDifference), but one
// triangle at a time on one processor core, which takes minutes on a detailed part. Here a flat face
// without holes or notches is one piece, and the pieces are added together on all cores.

#include "Shell.h"

#include <manifold/cross_section.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <thread>

using manifold::Manifold;
using manifold::OpType;
using manifold::vec3;

namespace {

using Piece = std::vector<vec3>;  // the corners of a flat, convex bit of surface

struct Surface {
    std::vector<vec3>               verts, normals;  // one normal per triangle
    std::vector<std::array<int, 3>> tris;
    std::vector<std::array<int, 3>> next;  // the triangle on the other side of each edge
};

Surface surfaceOf(const Manifold& m) {
    Surface s;
    manifold::MeshGL64 mesh = m.GetMeshGL64();
    std::vector<int> same(mesh.NumVert());
    for (size_t i = 0; i < same.size(); i++) {
        same[i] = (int)i;
        s.verts.push_back(mesh.GetVertPos(i));
    }
    for (size_t i = 0; i < mesh.mergeFromVert.size(); i++) same[mesh.mergeFromVert[i]] = (int)mesh.mergeToVert[i];
    std::map<std::pair<int, int>, int> edges;
    for (size_t t = 0; t < mesh.NumTri(); t++) {
        auto v = mesh.GetTriVerts(t);
        std::array<int, 3> c = {same[v[0]], same[v[1]], same[v[2]]};
        s.tris.push_back(c);
        vec3 n = linalg::cross(s.verts[c[1]] - s.verts[c[0]], s.verts[c[2]] - s.verts[c[0]]);
        double len = linalg::length(n);
        s.normals.push_back(len > 0 ? n / len : vec3(0, 0, 0));
        for (int k = 0; k < 3; k++) edges[{c[k], c[(k + 1) % 3]}] = (int)t;
    }
    s.next.assign(s.tris.size(), {-1, -1, -1});
    for (size_t t = 0; t < s.tris.size(); t++)
        for (int k = 0; k < 3; k++)
            if (auto it = edges.find({s.tris[t][(k + 1) % 3], s.tris[t][k]}); it != edges.end()) s.next[t][k] = it->second;
    return s;
}

double area(const Surface& s, int t) {
    const auto& c = s.tris[t];
    return linalg::length(linalg::cross(s.verts[c[1]] - s.verts[c[0]], s.verts[c[2]] - s.verts[c[0]])) / 2;
}

// The corners of the outline round `points`, which lie in the plane with normal n.
Piece outline(std::vector<vec3> points, vec3 n, double& size) {
    vec3 x = std::fabs(n.x) < 0.9 ? vec3(1, 0, 0) : vec3(0, 1, 0);
    x = linalg::normalize(linalg::cross(x, n));
    vec3 y = linalg::cross(n, x);
    struct P { double u, v; vec3 at; };
    std::vector<P> p;
    for (vec3 q : points) p.push_back({linalg::dot(q, x), linalg::dot(q, y), q});
    std::sort(p.begin(), p.end(), [](const P& a, const P& b) { return a.u != b.u ? a.u < b.u : a.v < b.v; });
    std::vector<P> h;
    auto turn = [](const P& a, const P& b, const P& c) { return (b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u); };
    for (int pass = 0; pass < 2; pass++) {
        size_t start = h.size();
        for (const P& q : p) {
            while (h.size() >= start + 2 && turn(h[h.size() - 2], h.back(), q) <= 0) h.pop_back();
            h.push_back(q);
        }
        h.pop_back();
        std::reverse(p.begin(), p.end());
    }
    size = 0;
    Piece out;
    for (size_t i = 0; i < h.size(); i++) {
        const P &a = h[i], &b = h[(i + 1) % h.size()];
        size += (a.u * b.v - a.v * b.u) / 2;
        out.push_back(a.at);
    }
    return out;
}

// The surface as flat pieces: whole faces where they are convex, single triangles elsewhere.
std::vector<Piece> piecesOf(const Surface& s, const std::vector<bool>& wanted) {
    std::vector<Piece> out;
    std::vector<bool> done(s.tris.size());
    for (size_t t = 0; t < s.tris.size(); t++) {
        if (done[t] || !wanted[t]) continue;
        std::vector<int> face{(int)t};
        done[t] = true;
        for (size_t i = 0; i < face.size(); i++)
            for (int o : s.next[face[i]])
                if (o >= 0 && !done[o] && wanted[o] && linalg::dot(s.normals[o], s.normals[t]) > 1 - 1e-10) { done[o] = true; face.push_back(o); }
        auto alone = [&](int f) { out.push_back({s.verts[s.tris[f][0]], s.verts[s.tris[f][1]], s.verts[s.tris[f][2]]}); };
        if (face.size() == 1) { alone((int)t); continue; }
        std::vector<vec3> points;
        double sum = 0, around = 0;
        for (int f : face) {
            sum += area(s, f);
            for (int v : s.tris[f]) points.push_back(s.verts[v]);
        }
        Piece whole = outline(points, s.normals[t], around);
        if (whole.size() >= 3 && around - sum < 1e-6 * around) out.push_back(whole);
        else for (int f : face) alone(f);
    }
    return out;
}

// All pieces, each swept with the convex shape `with` (its corners), added together.
Manifold sweepAll(std::vector<Piece> pieces, const std::vector<vec3>& with, const TimeLimit& limit) {
    if (pieces.empty()) return {};
    // neighbours together, so that each group is a compact lump
    vec3 lo = pieces[0][0], hi = lo;
    for (const Piece& p : pieces) for (vec3 v : p) { lo = linalg::min(lo, v); hi = linalg::max(hi, v); }
    double size = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-9});
    std::vector<std::pair<unsigned, int>> order;
    for (size_t i = 0; i < pieces.size(); i++) {
        vec3 c(0, 0, 0);
        for (vec3 v : pieces[i]) c += v / (double)pieces[i].size();
        unsigned code = 0;
        for (int bit = 9; bit >= 0; bit--)
            for (double d : {c.x - lo.x, c.y - lo.y, c.z - lo.z}) code = code << 1 | (((unsigned)(d / size * 1023) >> bit) & 1);
        order.push_back({code, (int)i});
    }
    std::sort(order.begin(), order.end());

    const size_t kGroup = 48;
    std::vector<Manifold> parts((pieces.size() + kGroup - 1) / kGroup);
    auto everywhere = [](size_t n, auto&& job) {
        size_t workers = std::min<size_t>({n, std::max(1u, std::thread::hardware_concurrency()), 16});
        std::atomic<size_t> at{0};
        auto work = [&] { for (size_t i; (i = at++) < n;) job(i); };
        std::vector<std::thread> threads;
        for (size_t i = 1; i < workers; i++) threads.emplace_back(work);
        work();
        for (std::thread& t : threads) t.join();
    };
    everywhere(parts.size(), [&](size_t g) {
        if (limit.over()) return;
        std::vector<Manifold> hulls;
        for (size_t i = g * kGroup; i < std::min(pieces.size(), (g + 1) * kGroup); i++) {
            std::vector<vec3> points;
            for (vec3 v : pieces[order[i].second]) for (vec3 w : with) points.push_back(v + w);
            hulls.push_back(Manifold::Hull(points));
        }
        parts[g] = limit.settle(Manifold::BatchBoolean(hulls, OpType::Add));  // do the work now, on this core
    });
    while (parts.size() > 1) {
        std::vector<Manifold> next((parts.size() + 1) / 2);
        everywhere(next.size(), [&](size_t i) {
            next[i] = limit.settle(2 * i + 1 < parts.size() ? parts[2 * i] + parts[2 * i + 1] : parts[2 * i]);
        });
        parts = std::move(next);
    }
    return parts[0];
}

}  // namespace

Manifold shrinkPart(const Manifold& part, double wall, int segs, const TimeLimit& limit) {
    // Detail far smaller than the wall can't be seen on the inside: leave out as much of it as it takes.
    Manifold rough = part;
    for (double off = 0.004; rough.NumTri() > 2000 && off < 0.06; off *= 2) rough = part.Simplify(wall * off);
    Surface s = surfaceOf(rough);
    manifold::MeshGL64 ball = Manifold::Sphere(wall, segs).GetMeshGL64();
    std::vector<vec3> with;
    for (size_t i = 0; i < ball.NumVert(); i++) with.push_back(ball.GetVertPos(i));
    Manifold skin = sweepAll(piecesOf(s, std::vector<bool>(s.tris.size(), true)), with, limit);
    return limit.settle(part - skin);
}

Manifold sweepOut(const Manifold& inner, vec3 n, double reach, double thick, const TimeLimit& limit) {
    // Only the sides that look the way we go: the rest ends up inside. Slivers thinner than `thick` don't matter.
    Surface s = surfaceOf(inner.Simplify(thick / 2));
    vec3 x = std::fabs(n.x) < 0.9 ? vec3(1, 0, 0) : vec3(0, 1, 0);
    x = linalg::normalize(linalg::cross(x, n));
    vec3 y = linalg::cross(n, x);
    std::vector<bool> wanted(s.tris.size());
    for (size_t t = 0; t < wanted.size(); t++) wanted[t] = linalg::dot(s.normals[t], n) > 1e-6;

    // Each connected bit of surface is pushed out as one solid: itself, itself moved, and a wall round it.
    std::vector<Manifold> all{inner};
    std::vector<bool> done(s.tris.size()), rest(s.tris.size());
    for (size_t t = 0; t < s.tris.size(); t++) {
        if (done[t] || !wanted[t]) continue;
        std::vector<int> bit{(int)t};
        done[t] = true;
        for (size_t i = 0; i < bit.size(); i++)
            for (int o : s.next[bit[i]])
                if (o >= 0 && !done[o] && wanted[o]) { done[o] = true; bit.push_back(o); }
        manifold::MeshGL64 mesh;
        mesh.numProp = 3;
        std::map<int, uint64_t> number;
        auto corner = [&](int v) {
            auto [it, isNew] = number.try_emplace(v, mesh.vertProperties.size() / 3);
            if (isNew)
                for (double along : {-thick, reach}) {
                    vec3 p = s.verts[v] + n * along;
                    for (int k = 0; k < 3; k++) mesh.vertProperties.push_back(p[k]);
                }
            return it->second;  // the one after it is the same corner, moved
        };
        double flat = 0;
        manifold::Polygons shadow;
        for (int f : bit) {
            uint64_t a = corner(s.tris[f][0]), b = corner(s.tris[f][1]), c = corner(s.tris[f][2]);
            for (uint64_t v : {a + 1, b + 1, c + 1, a, c, b}) mesh.triVerts.push_back(v);
            uint64_t v[3] = {a, b, c};
            for (int k = 0; k < 3; k++) {
                int o = s.next[f][k];
                if (o >= 0 && wanted[o]) continue;
                uint64_t p = v[k], q = v[(k + 1) % 3];
                for (uint64_t w : {p, q, q + 1, p, q + 1, p + 1}) mesh.triVerts.push_back(w);
            }
            flat += area(s, f) * linalg::dot(s.normals[f], n);
            manifold::SimplePolygon tri;
            for (int w : s.tris[f]) tri.push_back({linalg::dot(s.verts[w], x), linalg::dot(s.verts[w], y)});
            shadow.push_back(tri);
        }
        Manifold solid(mesh);
        // a surface that passes over itself (a screw thread) can't be done in one go
        double seen = manifold::CrossSection(shadow, manifold::CrossSection::FillRule::Positive).Area();
        if (solid.Status() == Manifold::Error::NoError && std::fabs(seen - flat) < 1e-3 * flat + 1e-6) all.push_back(solid);
        else for (int f : bit) rest[f] = true;
    }
    std::vector<vec3> rod;
    for (double along : {0.0, reach})
        for (vec3 side : {x, y, -x, -y}) rod.push_back(n * along + side * thick);
    if (std::vector<Piece> pieces = piecesOf(s, rest); !pieces.empty()) all.push_back(sweepAll(pieces, rod, limit));
    return limit.settle(Manifold::BatchBoolean(all, OpType::Add));
}
