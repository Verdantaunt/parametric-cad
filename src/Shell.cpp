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

struct Piece {  // a flat, convex bit of surface
    std::vector<vec3> at;     // its corners
    vec3              n;      // the way it looks
    bool              sharp;  // nothing carries on smoothly from it
    std::vector<double> bend; // for each corner: how far the surface turns inwards there, in radians (0 = it doesn't)
};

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
std::vector<vec3> outline(std::vector<vec3> points, vec3 n, double& size) {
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
    std::vector<vec3> out;
    for (size_t i = 0; i < h.size(); i++) {
        const P &a = h[i], &b = h[(i + 1) % h.size()];
        size += (a.u * b.v - a.v * b.u) / 2;
        out.push_back(a.at);
    }
    return out;
}

// For each corner: the faces round it, if the surface bends inwards at one or more of the edges that meet there (the bottom of a groove,
// the foot of a post). Nothing for the other corners.
std::vector<std::vector<int>> hollows(const Surface& s) {
    std::vector<char> in(s.verts.size(), 0);
    for (size_t t = 0; t < s.tris.size(); t++)
        for (int k = 0; k < 3; k++) {
            const int o = s.next[t][k], a = s.tris[t][k], b = s.tris[t][(k + 1) % 3];
            const vec3 along = s.verts[b] - s.verts[a];
            if (o < 0 || linalg::dot(linalg::cross(s.normals[t], s.normals[o]), along) < -1e-4 * linalg::length(along)) in[a] = in[b] = 1;
        }
    std::vector<std::vector<int>> out(s.verts.size());
    for (size_t t = 0; t < s.tris.size(); t++)
        for (int v : s.tris[t]) if (in[v]) out[v].push_back((int)t);
    return out;
}

// The surface as flat pieces: whole faces where they are convex, single triangles elsewhere.
std::vector<Piece> piecesOf(const Surface& s, const std::vector<bool>& wanted) {
    std::vector<Piece> out;
    std::vector<bool> done(s.tris.size());
    const std::vector<std::vector<int>> hollow = hollows(s);
    auto bend = [&](int v, vec3 n) {
        double least = 1;
        for (int o : hollow[v]) least = std::min(least, linalg::dot(n, s.normals[o]));
        return std::acos(std::clamp(least, -1.0, 1.0));
    };
    for (size_t t = 0; t < s.tris.size(); t++) {
        if (done[t] || !wanted[t]) continue;
        std::vector<int> face{(int)t};
        done[t] = true;
        for (size_t i = 0; i < face.size(); i++)
            for (int o : s.next[face[i]])
                if (o >= 0 && !done[o] && wanted[o] && linalg::dot(s.normals[o], s.normals[t]) > 1 - 1e-10) { done[o] = true; face.push_back(o); }
        bool sharp = true;
        for (int f : face)
            for (int o : s.next[f])
                if (const double same = o < 0 ? 0 : linalg::dot(s.normals[o], s.normals[t]); same > 0.9 && same <= 1 - 1e-6) sharp = false;  // (less than that is only rounded numbers)
        auto alone = [&](int f) { out.push_back({{s.verts[s.tris[f][0]], s.verts[s.tris[f][1]], s.verts[s.tris[f][2]]}, s.normals[f], sharp, {bend(s.tris[f][0], s.normals[f]), bend(s.tris[f][1], s.normals[f]), bend(s.tris[f][2], s.normals[f])}}); };
        if (face.size() == 1) { alone((int)t); continue; }
        std::vector<vec3> points;
        double sum = 0, around = 0, most = 0;
        for (int f : face) {
            sum += area(s, f);
            for (int v : s.tris[f]) { points.push_back(s.verts[v]); most = std::max(most, bend(v, s.normals[t])); }
        }
        // (an edge of the outline can be several edges in a row, and the corners between those aren't in it)
        std::vector<vec3> whole = outline(points, s.normals[t], around);
        if (whole.size() >= 3 && around - sum < 1e-6 * around) out.push_back({whole, s.normals[t], sharp, std::vector<double>(whole.size(), most)});
        else for (int f : face) alone(f);
    }
    return out;
}

// The corners of what a piece takes away on the inside of the part: what it is on the outside doesn't matter there. Of the ball at each corner
// that only takes the bit straight under the piece, and as much more as the surface turns inwards there. Round everything else, the pieces
// beside it are nearer. That leaves a slab with a few sides instead of a ball's worth of little flats, for most pieces.
// step: how far apart the corners of the ball are (radians)
std::vector<vec3> inwards(const Piece& piece, const std::vector<vec3>& ball, double wall, double step) {
    const double out = 0.5 * wall, wider = 0.02 * wall;
    std::vector<vec3> points;
    const size_t n = piece.at.size();
    for (size_t k = 0; k < n; k++) {
        vec3 v = piece.at[k];
        if (piece.bend[k] == 0) {
            // A little past its own edges, so that it reaches into the pieces beside it and through the sides of the part
            const vec3 before = v - piece.at[(k + n - 1) % n], after = v - piece.at[(k + 1) % n];
            const double a = linalg::length(before), b = linalg::length(after);
            const vec3 way = (a > 0 ? before / a : vec3(0, 0, 0)) + (b > 0 ? after / b : vec3(0, 0, 0));
            const double l = linalg::length(way);  // twice the cosine of half the corner
            if (l > 1e-9) v += way * (wider * std::min(3.0, 1 / std::max(std::sqrt(std::max(0.0, 1 - l * l / 4)), 1e-3)) / l);
        }
        points.push_back(v + piece.n * out);
        if (piece.sharp) points.push_back(v - piece.n * wall);
        if (piece.sharp && piece.bend[k] == 0) continue;
        const double reach = std::cos(std::min(3.1, piece.bend[k] + step)) * wall;
        for (vec3 w : ball) if (-linalg::dot(w, piece.n) >= reach) points.push_back(v + w);
    }
    return points;
}

// All pieces, each swept with the convex shape `with` (its corners), a sharp-edged one also `straight` out on both sides, added together.
// step: more than 0 when only what that takes away on the inside of the part is wanted (see `inwards`).
Manifold sweepAll(std::vector<Piece> pieces, const std::vector<vec3>& with, double straight, double step, const TimeLimit& limit) {
    if (pieces.empty()) return {};
    // neighbours together, so that each group is a compact lump
    vec3 lo = pieces[0].at[0], hi = lo;
    for (const Piece& p : pieces) for (vec3 v : p.at) { lo = linalg::min(lo, v); hi = linalg::max(hi, v); }
    double size = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-9});
    std::vector<std::pair<unsigned, int>> order;
    for (size_t i = 0; i < pieces.size(); i++) {
        vec3 c(0, 0, 0);
        for (vec3 v : pieces[i].at) c += v / (double)pieces[i].at.size();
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
            const Piece& piece = pieces[order[i].second];
            if (step > 0) { hulls.push_back(Manifold::Hull(inwards(piece, with, straight, step))); continue; }
            for (vec3 v : piece.at) for (vec3 w : with) points.push_back(v + w);
            // The ball has corners: a flat face that looks between them would come out up to 4 % too thin without this. (Not on a round
            // face: there it would leave a step between each little flat and the next.)
            if (piece.sharp) for (vec3 v : piece.at) for (double side : {-straight, straight}) points.push_back(v + piece.n * side);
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
    Manifold skin = sweepAll(piecesOf(s, std::vector<bool>(s.tris.size(), true)), with, wall, 7.0 / segs, limit);
    return limit.settle(part - skin);
}

Manifold growPart(const Manifold& part, double room, int segs, const TimeLimit& limit) {
    const Surface s = surfaceOf(part);
    const manifold::MeshGL64 ball = Manifold::Sphere(room, segs).GetMeshGL64();
    std::vector<vec3> with;
    for (size_t i = 0; i < ball.NumVert(); i++) with.push_back(ball.GetVertPos(i));
    return limit.settle(part + sweepAll(piecesOf(s, std::vector<bool>(s.tris.size(), true)), with, room, 0, limit));
}

OpenFaces openFaces(const Manifold& part, const std::vector<std::pair<vec3, vec3>>& faces, double wall) {
    OpenFaces out;
    const Surface s = surfaceOf(part);
    // 1. The triangles of each face: flat, connected, and the bit closest to the point it was picked at
    std::vector<int> owner(s.tris.size(), -1);
    std::vector<std::vector<int>> tris(faces.size());
    for (size_t f = 0; f < faces.size(); f++) {
        const auto [at, n] = faces[f];
        auto on = [&](int t) {
            if (linalg::dot(s.normals[t], n) < 0.9999 && area(s, t) > 1e-3) return false;
            for (int v : s.tris[t]) if (std::fabs(linalg::dot(s.verts[v] - at, n)) > 0.01) return false;
            return true;
        };
        double best = 1e30;
        std::vector<bool> seen(s.tris.size());
        for (size_t t = 0; t < s.tris.size(); t++) {
            if (seen[t] || !on((int)t)) continue;
            std::vector<int> face{(int)t};
            seen[t] = true;
            double away = 1e30;
            for (size_t i = 0; i < face.size(); i++) {
                const auto& c = s.tris[face[i]];
                bool in = linalg::dot(s.normals[face[i]], n) > 0.9;
                for (int k = 0; k < 3; k++) {
                    const vec3 a = s.verts[c[k]], e = s.verts[c[(k + 1) % 3]] - a, d = at - a;
                    in = in && linalg::dot(linalg::cross(e, d), n) > -1e-6;
                    away = std::min(away, linalg::length(d - e * std::clamp(linalg::dot(d, e) / std::max(linalg::dot(e, e), 1e-12), 0.0, 1.0)));
                    const int o = s.next[face[i]][k];
                    if (o >= 0 && !seen[o] && on(o)) { seen[o] = true; face.push_back(o); }
                }
                if (in) away = 0;
            }
            if (away < best) { best = away; tris[f] = face; }
        }
        for (int t : tris[f]) owner[t] = (int)f;
    }
    // 2. A lid on each face that carries on the way the sides beside it were going
    std::vector<Manifold> lids, zones;
    const double high = wall * 1.5;
    for (size_t f = 0; f < faces.size(); f++) {
        if (tris[f].empty()) continue;
        const vec3 n = linalg::normalize(faces[f].second);
        struct Side { vec3 out; double slope; };
        std::map<int, std::vector<Side>> sides;  // the edges round the face that meet at a corner
        for (int t : tris[f])
            for (int k = 0; k < 3; k++) {
                const int o = s.next[t][k];
                if (o >= 0 && owner[o] == (int)f) continue;
                const int a = s.tris[t][k], b = s.tris[t][(k + 1) % 3];
                if (linalg::length(s.verts[b] - s.verts[a]) < 1e-6) continue;
                const vec3 outward = linalg::normalize(linalg::cross(s.verts[b] - s.verts[a], n));
                double slope = 0;  // how far the side has moved outwards, a mm further up
                if (o >= 0 && area(s, o) > 1e-6) {
                    const double across = linalg::dot(s.normals[o], outward), up = linalg::dot(s.normals[o], n);
                    const bool opens = owner[o] >= 0;  // the face beside it is open too: together they take the edge between them
                    if (across > 0.2) slope = ((opens ? 1 : 0) - up) / across;
                    for (int v : s.tris[o]) if (linalg::dot(s.verts[v] - s.verts[a], n) > 0.01) out.beside = true;  // something stands on the edge of the face
                }
                slope = std::clamp(slope, -1.5, 3.0);
                sides[a].push_back({outward, slope});
                sides[b].push_back({outward, slope});
            }
        auto lid = [&](double low, double top, bool leaning) {
            manifold::MeshGL64 mesh;
            mesh.numProp = 3;
            std::map<int, uint64_t> number;
            auto corner = [&](int v) {
                auto [it, isNew] = number.try_emplace(v, mesh.vertProperties.size() / 3);
                if (!isNew) return it->second;
                vec3 move(0, 0, 0);
                if (auto at = sides.find(v); leaning && at != sides.end()) {
                    const Side &p = at->second.front(), &q = at->second.back();
                    const double c = linalg::dot(p.out, q.out), det = 1 - c * c;
                    if (at->second.size() == 2 && det > 0.03) move = p.out * ((p.slope - c * q.slope) / det) + q.out * ((q.slope - c * p.slope) / det);
                    else if (at->second.size() == 2 && c > 0) move = linalg::normalize(p.out + q.out) * ((p.slope + q.slope) / 2);
                    if (const double far = linalg::length(move); far > 4) move = move * (4 / far);
                }
                for (int up = 0; up < 2; up++) {
                    const vec3 p = s.verts[v] + n * (up ? top : low) + (up ? move * top : vec3(0, 0, 0));
                    for (int k = 0; k < 3; k++) mesh.vertProperties.push_back(p[k]);
                }
                return it->second;  // the one after it is the same corner, on top
            };
            for (int t : tris[f]) {
                uint64_t v[3];
                for (int k = 0; k < 3; k++) v[k] = corner(s.tris[t][k]);
                for (uint64_t w : {v[0] + 1, v[1] + 1, v[2] + 1, v[0], v[2], v[1]}) mesh.triVerts.push_back(w);
                for (int k = 0; k < 3; k++) {
                    const int o = s.next[t][k];
                    if (o >= 0 && owner[o] == (int)f) continue;
                    const uint64_t p = v[k], q = v[(k + 1) % 3];
                    for (uint64_t w : {p, q, q + 1, p, q + 1, p + 1}) mesh.triVerts.push_back(w);
                }
            }
            if (leaning)  // a small opening may have closed up before it got that high
                for (int t : tris[f]) {
                    vec3 p[3];
                    for (int k = 0; k < 3; k++) { const uint64_t w = corner(s.tris[t][k]) + 1; p[k] = {mesh.vertProperties[3 * w], mesh.vertProperties[3 * w + 1], mesh.vertProperties[3 * w + 2]}; }
                    if (linalg::dot(linalg::cross(p[1] - p[0], p[2] - p[0]), n) < 0) return Manifold();
                }
            return Manifold(mesh);
        };
        Manifold made = lid(0, high, true);
        if (made.Status() != Manifold::Error::NoError || made.IsEmpty()) made = lid(0, high, false);
        if (made.Status() != Manifold::Error::NoError || made.IsEmpty()) continue;
        lids.push_back(made);
        zones.push_back(lid(-wall * 1.01, high, false));
        zones.push_back(made);
    }
    if (lids.empty()) return out;
    out.lids = Manifold::BatchBoolean(lids, OpType::Add);
    out.zone = Manifold::BatchBoolean(zones, OpType::Add);
    return out;
}
