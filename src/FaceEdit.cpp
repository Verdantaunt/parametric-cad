#include "FaceEdit.h"
#include "FaceRefs.h"

#include <manifold/cross_section.h>
#include <manifold/polygon.h>

#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

using manifold::Manifold;
using manifold::vec3;

namespace faces {

static double len(vec3 v) { return linalg::length(v); }
static vec3   unit(vec3 v) { double l = len(v); return l > 1e-14 ? v / l : vec3(0, 0, 0); }

Mesh meshOf(const Manifold& solid, const std::vector<int>& face) {
    Mesh m;
    const manifold::MeshGL64 g = solid.GetMeshGL64();
    const size_t corners = g.NumVert(), count = g.NumTri();
    // one number per corner: the mesh has more than one where the marks of two features meet
    std::vector<uint64_t> same(corners);
    std::iota(same.begin(), same.end(), 0);
    for (size_t k = 0; k < g.mergeFromVert.size(); k++) same[g.mergeFromVert[k]] = g.mergeToVert[k];
    for (size_t v = 0; v < corners; v++) while (same[v] != same[same[v]]) same[v] = same[same[v]];
    for (size_t v = 0; v < corners; v++) m.verts.push_back({g.vertProperties[v * g.numProp], g.vertProperties[v * g.numProp + 1], g.vertProperties[v * g.numProp + 2]});
    m.face = face;
    m.face.resize(count, -1);
    std::map<std::pair<int, int>, std::pair<int, int>> sides;  // from corner to corner -> triangle and side
    for (size_t t = 0; t < count; t++) {
        std::array<int, 3> c;
        for (int k = 0; k < 3; k++) c[k] = (int)same[g.triVerts[3 * t + k]];
        m.tris.push_back(c);
        const vec3 x = linalg::cross(m.verts[c[1]] - m.verts[c[0]], m.verts[c[2]] - m.verts[c[0]]);
        m.areas.push_back(len(x) / 2);
        m.normals.push_back(m.areas.back() > 1e-10 ? unit(x) : vec3(0, 0, 0));
        m.beside.push_back({-1, -1, -1});
        for (int k = 0; k < 3; k++) sides[{c[k], c[(k + 1) % 3]}] = {(int)t, k};
    }
    for (const auto& [ends, at] : sides)
        if (auto o = sides.find({ends.second, ends.first}); o != sides.end()) m.beside[at.first][at.second] = o->second.first;
    return m;
}

int films(const Manifold& solid) {
    const Mesh m = meshOf(solid, {});
    const auto v3 = [](vec3 v) { return Vector3{(float)v.x, (float)v.y, (float)v.z}; };
    std::vector<Vector3> normals;
    std::vector<float> areas(m.areas.begin(), m.areas.end());
    for (vec3 n : m.normals) normals.push_back(v3(n));
    const std::vector<int> speaks = refs::speakers(m.beside, normals, areas, [&](int t, int k) { return v3(m.verts[m.tris[t][k]]); });
    int count = 0;
    for (size_t t = 0; t < m.tris.size(); t++)
        for (int k = 0; k < 3; k++) {
            const int a = speaks[t], o = m.beside[t][k], b = o > (int)t ? speaks[o] : -1;
            if (a >= 0 && b >= 0 && linalg::dot(m.normals[a], m.normals[b]) < -0.995 && len(m.verts[m.tris[t][(k + 1) % 3]] - m.verts[m.tris[t][k]]) > 0.1) count++;
        }
    return count;
}

Manifold Change::on(const Manifold& part) const {
    Manifold out = part;
    if (!cut.IsEmpty()) out = out - cut;
    if (!add.IsEmpty()) out = out + add;
    return out;
}

// ---------------------------------------------------------------------------
// Moving faces
// ---------------------------------------------------------------------------

// The directions of a small symmetric matrix (columns of `v`) and how much it has in each (Jacobi).
static void directions(double a[3][3], double value[3], vec3 v[3]) {
    double q[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int round = 0; round < 30; round++) {
        if (std::fabs(a[0][1]) + std::fabs(a[0][2]) + std::fabs(a[1][2]) < 1e-15) break;
        for (int i = 0; i < 2; i++)
            for (int j = i + 1; j < 3; j++) {
                if (std::fabs(a[i][j]) < 1e-18) continue;
                const double t0 = (a[j][j] - a[i][i]) / (2 * a[i][j]);
                const double t = (t0 >= 0 ? 1 : -1) / (std::fabs(t0) + std::sqrt(t0 * t0 + 1)), c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; k++) { const double x = a[k][i], y = a[k][j]; a[k][i] = c * x - s * y; a[k][j] = s * x + c * y; }
                for (int k = 0; k < 3; k++) { const double x = a[i][k], y = a[j][k]; a[i][k] = c * x - s * y; a[j][k] = s * x + c * y; }
                for (int k = 0; k < 3; k++) { const double x = q[k][i], y = q[k][j]; q[k][i] = c * x - s * y; q[k][j] = s * x + c * y; }
            }
    }
    for (int k = 0; k < 3; k++) { value[k] = a[k][k]; v[k] = {q[0][k], q[1][k], q[2][k]}; }
}

struct Pull { vec3 n; double by; };  // go this far along n

// Where a corner goes: as far as every moved face says. What that leaves open is used to stay in the faces beside them,
// or to go this far `out` of them.
// aside: known to go this way already within the one plane that moves it.
// each: how far out of each of them, instead of `out`.
static vec3 slide(const std::vector<Pull>& moved, const std::vector<vec3>& still, double out = 0, vec3 aside = vec3(0, 0, 0), const std::vector<double>* each = nullptr) {
    auto solve = [](const std::vector<Pull>& rows, double least, std::vector<vec3>* open) {
        double a[3][3] = {}, value[3];
        vec3 b(0, 0, 0), v[3], sum(0, 0, 0);
        for (const Pull& p : rows) {
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) a[i][j] += p.n[i] * p.n[j];
            b += p.n * p.by;
        }
        directions(a, value, v);
        const double top = std::max({value[0], value[1], value[2]});
        for (int k = 0; k < 3; k++) {
            if (value[k] > std::max(least, 0.004 * top)) sum += v[k] * (linalg::dot(v[k], b) / value[k]);
            else if (open) open->push_back(v[k]);
        }
        return sum;
    };
    // Between two faces beside it (the edge between two flats of a hole's wall): along that edge, exactly. Solved like
    // the rest, two flats that nearly lie in line would count as one, and the corner would end beside the wall.
    if (moved.empty()) return vec3(0, 0, 0);  // (nothing but crumbs there)
    if (out == 0 && !each && std::all_of(moved.begin(), moved.end(), [&](const Pull& p) { return linalg::dot(p.n, moved[0].n) > 1 - 1e-6 && std::fabs(p.by - moved[0].by) < 1e-3; })) {
        std::vector<vec3> sides;
        for (vec3 n : still)
            if (std::none_of(sides.begin(), sides.end(), [&](vec3 o) { return linalg::dot(o, n) > 1 - 1e-5; })) sides.push_back(n);
        if (sides.size() == 2) {
            const vec3 along = linalg::cross(sides[0], sides[1]);
            const double l = len(along), off = l > 1e-3 ? linalg::dot(along / l, moved[0].n) : 0;
            // (Two pieces of a twisted wall, like that of a loft, meet along a line that can run far off to the side: straight up
            // between them then.)
            const vec3 mean = unit(sides[0] + sides[1]);
            const vec3 up = moved[0].n - mean * linalg::dot(moved[0].n, mean);
            const bool aslant = l < 0.2 && std::fabs(linalg::dot(along / l, unit(up))) < 0.9;
            if (std::fabs(off) > 0.25 && !aslant) return along / l * (moved[0].by / off);
        }
    }
    std::vector<vec3> open;
    const vec3 first = solve(moved, 1e-9, &open) + aside;
    if (open.empty() || still.empty()) return first;
    std::vector<Pull> rest;
    for (size_t s = 0; s < still.size(); s++) {
        const vec3 n = still[s];
        vec3 in(0, 0, 0);
        for (vec3 o : open) in += o * linalg::dot(o, n);
        // A face that nearly goes the same way (a rounding running into it) would send the corner far off
        if (len(in) > 0.25) rest.push_back({in, (each ? (*each)[s] : out) - linalg::dot(n, first)});
    }
    return rest.empty() ? first : first + solve(rest, 0.02, nullptr);
}

// The layer between some triangles and where their corners go. outwards: the corners go out of the part.
static Manifold layer(const std::vector<vec3>& verts, const std::vector<std::array<int, 3>>& tris, const std::vector<vec3>& by, bool outwards) {
    manifold::MeshGL64 g;
    g.numProp = 3;
    std::map<int, uint64_t> low, high;
    auto put = [&](vec3 p) {
        g.vertProperties.insert(g.vertProperties.end(), {p.x, p.y, p.z});
        return (uint64_t)(g.vertProperties.size() / 3 - 1);
    };
    for (const auto& t : tris)
        for (int v : t) {
            if (low.count(v)) continue;
            low[v] = put(verts[v]);
            high[v] = len(by[v]) > 1e-9 ? put(verts[v] + by[v]) : low[v];
        }
    auto add = [&](uint64_t a, uint64_t b, uint64_t c) {
        if (a == b || b == c || a == c) return;
        if (!outwards) std::swap(b, c);
        g.triVerts.insert(g.triVerts.end(), {a, b, c});
    };
    std::set<std::pair<int, int>> sides;
    for (const auto& t : tris) for (int k = 0; k < 3; k++) sides.insert({t[k], t[(k + 1) % 3]});
    for (const auto& t : tris) {
        if (high[t[0]] == low[t[0]] && high[t[1]] == low[t[1]] && high[t[2]] == low[t[2]]) continue;
        add(high[t[0]], high[t[1]], high[t[2]]);
        add(low[t[0]], low[t[2]], low[t[1]]);
        for (int k = 0; k < 3; k++) {
            const int a = t[k], b = t[(k + 1) % 3];
            if (sides.count({b, a})) continue;
            add(low[a], low[b], high[b]);
            add(low[a], high[b], high[a]);
        }
    }
    return g.triVerts.empty() ? Manifold() : Manifold(g);
}

// Narrower than a few micrometres: left over from a cut. Its normal is mostly rounding noise, and it may even be a bit of
// the next face.
static bool narrow(const Mesh& m, int t) {
    double longest = 0;
    for (int k = 0; k < 3; k++) longest = std::max(longest, len(m.verts[m.tris[t][(k + 1) % 3]] - m.verts[m.tris[t][k]]));
    return 2 * m.areas[t] < 0.004 * longest;
}

// The planes a corner has to keep to, from the triangles around it.
struct Around { std::vector<Pull> moved; std::vector<vec3> still; };

static void addPull(std::vector<Pull>& list, Pull p) {
    for (const Pull& o : list) if (linalg::dot(o.n, p.n) > 1 - 1e-9 && std::fabs(o.by - p.by) < 1e-7) return;
    list.push_back(p);
}

// How much of these triangles turns over when their corners move like this (0 to 1)
static double folds(const std::vector<vec3>& verts, const std::vector<std::array<int, 3>>& tris, const std::vector<vec3>& by) {
    double all = 0, over = 0;
    for (const auto& t : tris) {
        const vec3 a = verts[t[0]], b = verts[t[1]], c = verts[t[2]];
        const vec3 was = linalg::cross(b - a, c - a), is = linalg::cross(b + by[t[1]] - a - by[t[0]], c + by[t[2]] - a - by[t[0]]);
        const double longest = std::max({len(b - a), len(c - b), len(a - c)});
        all += len(was);
        if (len(was) > 1e-7 && len(was) > 0.004 * longest && linalg::dot(was, is) <= 0) over += len(was);
    }
    return all > 0 ? over / all : 0;
}
constexpr double kFewFolds = 0.04;

// The same layer, but the triangles that turn over piece by piece (`apart`: all of them). Where a curved face ends at another one, its last narrow pieces
// can disappear when it moves. In one mesh they would lie there turned over.
static Manifold layerOfPieces(const std::vector<vec3>& verts, const std::vector<std::array<int, 3>>& tris, const std::vector<vec3>& by, bool outwards, bool apart) {
    std::vector<std::array<int, 3>> good, turned;
    for (const auto& t : tris) {
        const vec3 a = verts[t[0]], b = verts[t[1]], c = verts[t[2]];
        const vec3 was = linalg::cross(b - a, c - a), is = linalg::cross(b + by[t[1]] - a - by[t[0]], c + by[t[2]] - a - by[t[0]]);
        (len(was) > 1e-9 && linalg::dot(was, is) <= 0 ? turned : good).push_back(t);  // (without area: only there to hold the others together)
    }
    if (getenv("DBGP")) { printf("turned %zu of %zu\n", turned.size(), tris.size()); for (size_t i = 0; i < turned.size() && i < 8; i++) { auto& t = turned[i]; for (int v : t) printf("   (%.3f %.3f %.3f)+(%.3f %.3f %.3f)", verts[v].x,verts[v].y,verts[v].z,by[v].x,by[v].y,by[v].z); printf("\n"); } }
    std::set<std::pair<int, int>> sides;
    for (const auto& t : tris) for (int k = 0; k < 3; k++) sides.insert({t[k], t[(k + 1) % 3]});
    std::vector<Manifold> list;
    const Manifold most = apart ? Manifold() : layer(verts, good, by, outwards);
    if (most.Status() == Manifold::Error::NoError && !most.IsEmpty()) list.push_back(most);
    else turned = tris;
    for (const auto& t : turned) {
        std::vector<vec3> corners;
        for (int v : t) { corners.push_back(verts[v]); corners.push_back(verts[v] + by[v]); }
        // A bit into the triangles beside it: two pieces with exactly the same wall leave a film there.
        const vec3 up = unit(linalg::cross(verts[t[1]] - verts[t[0]], verts[t[2]] - verts[t[0]]));
        for (int k = 0; k < 3; k++) {
            const int a = t[k], b = t[(k + 1) % 3];
            if (apart || !sides.count({b, a})) continue;
            const vec3 along = unit(verts[b] - verts[a]), out = linalg::cross(along, up) * 2e-3;
            const double in = std::min(0.25 * len(verts[b] - verts[a]), 2e-3);
            for (const auto& [v, way] : {std::pair{a, in}, std::pair{b, -in}}) { corners.push_back(verts[v] + out + along * way); corners.push_back(verts[v] + by[v] + out + along * way); }
        }
        Manifold one = Manifold::Hull(corners);
        if (one.Status() == Manifold::Error::NoError && one.Volume() > 1e-9) list.push_back(one);
    }
    return Manifold::BatchBoolean(list, manifold::OpType::Add);
}

// The same layer on one flat face, from its rims: what is inside the outer one, less what is inside each hole. The rim of a
// countersunk hole grows when the face is pulled out, and can run into another rim or past the side of the part. Each rim
// by itself is still in order then. Empty when it isn't like that.
static Manifold layerOfRims(const std::vector<vec3>& verts, const std::vector<std::array<int, 3>>& tris, const std::vector<vec3>& by) {
    vec3 n(0, 0, 0), origin(0, 0, 0);
    double most = 0;
    for (const auto& t : tris) {
        const vec3 up = linalg::cross(verts[t[1]] - verts[t[0]], verts[t[2]] - verts[t[0]]);
        if (len(up) > most) { most = len(up); n = unit(up); origin = verts[t[0]]; }
    }
    std::set<std::pair<int, int>> sides;
    double level = 0, other = 0;
    for (const auto& t : tris) {
        // (long narrow ones that run away along the wall beside it, and are counted as this face)
        bool flat = true;
        for (int v : t) flat = flat && std::fabs(linalg::dot(verts[v] - origin, n)) < 0.01;
        const vec3 up = linalg::cross(verts[t[1]] - verts[t[0]], verts[t[2]] - verts[t[0]]);
        (flat ? level : other) += len(up);
        for (int k = 0; k < 3 && flat; k++) sides.insert({t[k], t[(k + 1) % 3]});
    }
    std::map<int, int> next;
    for (const auto& [a, b] : sides) {
        if (sides.count({b, a})) continue;
        if (!next.insert({a, b}).second) return Manifold();  // (two rims that touch)
    }
    if (next.empty() || other > 0.005 * level) return Manifold();
    const vec3 x = unit(linalg::cross(std::fabs(n.x) < 0.7 ? vec3(1, 0, 0) : vec3(0, 1, 0), n)), y = linalg::cross(n, x);
    const auto flat = [&](vec3 p) { return manifold::vec2(linalg::dot(p - origin, x), linalg::dot(p - origin, y)); };
    const double up = linalg::dot(by[next.begin()->first], n);
    std::vector<Manifold> outer, holes;
    while (!next.empty()) {
        // A corner of the moved rim, and which corners of the old one end up there: a narrow wall can close to a point on the way
        struct Corner { manifold::vec2 to; int first, last; };
        std::vector<int> rim;
        std::vector<Corner> moved;
        manifold::SimplePolygon low, high;
        for (int v = next.begin()->first; next.count(v);) {
            moved.push_back({flat(verts[v] + by[v]), (int)rim.size(), (int)rim.size()});
            if (std::fabs(linalg::dot(by[v], n) - up) > 1e-4) return Manifold();
            rim.push_back(v);
            low.push_back(flat(verts[v]));
            const int to = next[v];
            next.erase(v);
            v = to;
        }
        const auto areaOf = [](const manifold::SimplePolygon& p) {
            double area = 0;
            for (size_t k = 0; k < p.size(); k++) area += linalg::cross(p[k], p[(k + 1) % p.size()]) / 2;
            return area;
        };
        const double area = areaOf(low);
        if (rim.size() < 3 || std::fabs(area) < 1e-6) continue;
        const auto wall = [&](size_t k) { return low[moved[(k + 1) % moved.size()].first] - low[moved[k].last]; };  // the one after corner k
        for (size_t k = 0; k < moved.size();) {
            const size_t count = moved.size(), after = (k + 1) % count;
            const manifold::vec2 is = wall(k);
            if (linalg::dot(moved[after].to - moved[k].to, is) > 0) { k++; continue; }
            if (count < 4 || linalg::length(is) > 1.5) return Manifold();
            // both ends go to where the walls on either side of it meet
            const manifold::vec2 a = wall((k + count - 1) % count), b = wall(after);
            const double c = linalg::cross(a, b);
            manifold::vec2 to = (moved[k].to + moved[after].to) / 2.0;
            if (std::fabs(c) > 1e-3 * linalg::length(a) * linalg::length(b)) {
                const manifold::vec2 meet = moved[k].to + a * (linalg::cross(moved[after].to - moved[k].to, b) / c);
                if (linalg::length(meet - to) < 1.5 + std::fabs(up)) to = meet;
            }
            moved[k].to = to;
            moved[k].last = moved[after].last;
            if (after == 0) { moved[0] = {to, moved[k].first, moved[0].last}; moved.pop_back(); }
            else moved.erase(moved.begin() + after);
            k = 0;
        }
        for (const Corner& c : moved) high.push_back(c.to);
        const double top = areaOf(high);
        const manifold::CrossSection check({high}, manifold::CrossSection::FillRule::NonZero);
        if (top * area <= 0 || std::fabs(check.Area() - std::fabs(top)) > 1e-4 * std::fabs(top)) return Manifold();
        const bool hole = area < 0;

        // One solid from the old rim to the moved one. A hole goes a hair further at both ends, along the same walls.
        const double lower = hole ? -1e-3 : 0, upper = hole ? 1 + 1e-3 : 1;
        manifold::MeshGL64 mesh;
        mesh.numProp = 3;
        std::vector<uint64_t> end(rim.size());  // old corner -> its moved one
        for (size_t k = 0; k < moved.size(); k++)
            for (size_t r = (size_t)moved[k].first;; r = (r + 1) % rim.size()) { end[r] = rim.size() + k; if ((int)r == moved[k].last) break; }
        const auto put = [&](size_t r, double way) {
            const manifold::vec2 from = low[r], to = high[end[r] - rim.size()], at = from + (to - from) * way;
            const vec3 q = verts[rim[r]] + x * (at.x - from.x) + y * (at.y - from.y) + n * (up * way);
            mesh.vertProperties.insert(mesh.vertProperties.end(), {q.x, q.y, q.z});
        };
        for (size_t r = 0; r < rim.size(); r++) put(r, lower);
        for (const Corner& c : moved) put((size_t)c.first, upper);
        const auto tri = [&](uint64_t a, uint64_t b, uint64_t c) {
            if (hole) std::swap(b, c);
            mesh.triVerts.insert(mesh.triVerts.end(), {a, b, c});
        };
        for (size_t r = 0; r < rim.size(); r++) {
            const size_t s = (r + 1) % rim.size();
            tri(r, s, end[s]);
            if (end[r] != end[s]) tri(r, end[s], end[r]);
        }
        const auto cap = [&](manifold::SimplePolygon loop, uint64_t first, bool over) {  // (Triangulate wants them counter-clockwise)
            const size_t count = loop.size();
            if (hole) std::reverse(loop.begin(), loop.end());
            for (const auto& t : manifold::Triangulate({loop})) {
                uint64_t c[3];
                for (int k = 0; k < 3; k++) c[k] = first + (hole ? count - 1 - t[k] : t[k]);
                if (!over) std::swap(c[1], c[2]);
                mesh.triVerts.insert(mesh.triVerts.end(), {c[0], c[1], c[2]});
            }
        };
        cap(low, 0, false);
        cap(high, rim.size(), true);
        const Manifold made(mesh);
        if (made.Status() != Manifold::Error::NoError || made.Volume() <= 0) return Manifold();
        (hole ? holes : outer).push_back(made);
    }
    return Manifold::BatchBoolean(outer, manifold::OpType::Add) - Manifold::BatchBoolean(holes, manifold::OpType::Add);
}

// A layer to cut away ends exactly where the part does. Rounded numbers can then leave a film, as thin as nothing but
// with edges that show. So its corners go a hair further, out into the air: `verts` off the old face, and both ends of
// the layer out of the faces beside it.
static void clear(const Mesh& m, const std::vector<char>& picked, const std::map<int, Around>& around, std::vector<vec3>& verts, std::vector<vec3>& by, double hair) {
    std::map<int, vec3> off;
    for (size_t t = 0; t < m.tris.size(); t++)
        if (picked[t] && m.areas[t] > 1e-9) for (int v : m.tris[t]) off[v] += m.normals[t];
    for (const auto& [v, a] : around) {
        if (len(by[v]) < 1e-9) continue;
        std::vector<Pull> stay = a.moved;
        for (Pull& p : stay) p.by = 0;
        const vec3 aside = a.still.empty() ? vec3(0, 0, 0) : slide(stay, a.still, hair), up = unit(off[v]) * hair;
        verts[v] += aside + up;
        by[v] -= up;
    }
}

// The other way round for a layer that is added: it starts a little below the old face, inside the part.
static void sink(const Mesh& m, const std::vector<char>& picked, const std::map<int, Around>& around, std::vector<vec3>& verts, std::vector<vec3>& by) {
    std::map<int, vec3> off;
    for (size_t t = 0; t < m.tris.size(); t++)
        if (picked[t] && m.areas[t] > 1e-9) for (int v : m.tris[t]) off[v] += m.normals[t];
    for (const auto& [v, a] : around) {
        const double far = len(by[v]);
        if (far < 1e-9) continue;
        // (along the way it goes, so it stays in the faces beside it)
        const vec3 down = by[v] * (0.005 / std::max(0.2 * far, linalg::dot(by[v], unit(off[v]))));
        verts[v] -= down;
        by[v] += down;
    }
}

// Booleans can leave two corners at one place, with a crumb between them. What touches one of them touches the other too.
static std::vector<std::vector<int>> atOnePlace(const Mesh& m) {
    std::vector<std::vector<int>> out(m.verts.size());
    for (size_t v = 0; v < out.size(); v++) out[v] = {(int)v};
    for (const std::array<int, 3>& t : m.tris)
        for (int k = 0; k < 3; k++) {
            const int a = t[k], b = t[(k + 1) % 3];
            if (a == b || len(m.verts[a] - m.verts[b]) > 1e-5) continue;
            if (std::find(out[a].begin(), out[a].end(), b) == out[a].end()) out[a].push_back(b);
            if (std::find(out[b].begin(), out[b].end(), a) == out[b].end()) out[b].push_back(a);
        }
    return out;
}

// A layer that is added between walls (the floor of a pocket) ends exactly at those walls, with the same kind of film
// between them. So there it goes a hair into them.
static void press(const Mesh& m, const std::vector<char>& picked, const std::vector<char>& thin, const std::map<int, Around>& around, std::vector<vec3>& verts, const std::vector<vec3>& by, double hair) {
    struct Wall { vec3 n; double low = 0, high = 0; };
    std::map<int, std::vector<Wall>> walls;
    const std::vector<std::vector<int>> here = atOnePlace(m);
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (picked[t] || thin[t]) continue;
        for (int c : m.tris[t]) for (int v : here[c]) {
            const auto a = around.find(v);
            if (a == around.end() || a->second.moved.empty() || len(by[v]) < 1e-9) continue;
            std::vector<Wall>& of = walls[v];
            auto w = std::find_if(of.begin(), of.end(), [&](const Wall& o) { return linalg::dot(o.n, m.normals[t]) > 1 - 1e-5; });
            if (w == of.end()) w = of.insert(of.end(), Wall{m.normals[t]});
            for (int o : m.tris[t])
                for (const Pull& p : a->second.moved) {
                    const double up = linalg::dot(m.verts[o] - m.verts[v], p.n);
                    w->low = std::min(w->low, up);
                    w->high = std::max(w->high, up);
                }
        }
    }
    for (const auto& [v, of] : walls) {
        std::vector<vec3> still;
        std::vector<double> into;
        bool any = false;
        for (const Wall& w : of) {
            const bool rises = w.high > 1e-3 && w.low > -1e-4;  // (the side of a step goes up and down there: stay in line with it)
            still.push_back(w.n);
            into.push_back(rises ? -hair : 0);
            any = any || rises;
        }
        if (!any) continue;
        std::vector<Pull> stay = around.at(v).moved;
        for (Pull& p : stay) p.by = 0;
        if (const vec3 go = slide(stay, still, 0, vec3(0, 0, 0), &into); len(go) < 10 * hair) verts[v] += go;
    }
}

// A curved face is made of flat pieces, and each of them gets narrower or wider when the face moves. The corners between two
// pieces know where they go. This is where the others go: those that lie in one piece only, where a cut runs across it. Sent
// straight out, one close to the edge of its piece would end up past that edge.
static std::map<int, vec3> asideOf(const Mesh& m, const std::vector<char>& picked, const std::vector<char>& thin, const std::map<int, Around>& around, double distance) {
    std::vector<int> piece(m.tris.size(), -1), order;
    for (size_t t = 0; t < m.tris.size(); t++) if (picked[t] && !thin[t]) order.push_back((int)t);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return m.areas[a] != m.areas[b] ? m.areas[a] > m.areas[b] : a < b; });
    std::vector<vec3> normals;
    for (int s : order) {
        if (piece[s] >= 0) continue;
        const int id = (int)normals.size();
        normals.push_back(m.normals[s]);
        piece[s] = id;
        std::vector<int> todo = {s};
        while (!todo.empty()) {
            const int t = todo.back();
            todo.pop_back();
            for (int o : m.beside[t])
                if (o >= 0 && picked[o] && !thin[o] && piece[o] < 0 && linalg::dot(m.normals[o], normals[id]) > 1 - 1e-6) { piece[o] = id; todo.push_back(o); }
        }
    }
    std::map<int, std::set<int>> on;  // corner -> the pieces it is on
    for (int t : order) for (int v : m.tris[t]) on[v].insert(piece[t]);
    std::vector<std::vector<int>> known(normals.size()), open(normals.size());
    for (const auto& [v, pieces] : on)
        for (int k : pieces) (pieces.size() > 1 ? known : open)[k].push_back(v);
    std::map<int, vec3> out;
    for (size_t k = 0; k < normals.size(); k++) {
        if (known[k].empty() || open[k].empty()) continue;
        // the way they go changes evenly across the piece
        std::vector<vec3> way;
        vec3 at(0, 0, 0), mean(0, 0, 0);
        for (int v : known[k]) {
            way.push_back(slide(around.at(v).moved, {}) - normals[k] * distance);
            at += m.verts[v];
            mean += way.back();
        }
        const double count = (double)way.size();
        at /= count;
        mean /= count;
        double spread[3][3] = {}, value[3];
        vec3 turn[3], along[3];
        for (int v : known[k]) {
            const vec3 d = m.verts[v] - at;
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) spread[i][j] += d[i] * d[j] / count;
        }
        directions(spread, value, turn);
        for (int i = 0; i < 3; i++) {
            along[i] = vec3(0, 0, 0);
            if (value[i] < 1e-6) continue;  // (all of them on one line: nothing known about the other way)
            for (size_t j = 0; j < way.size(); j++) along[i] += (way[j] - mean) * (linalg::dot(m.verts[known[k][j]] - at, turn[i]) / (count * value[i]));
        }
        for (int v : open[k]) {
            vec3 go = mean;
            for (int i = 0; i < 3; i++) go += along[i] * linalg::dot(m.verts[v] - at, turn[i]);
            out[v] = go - normals[k] * linalg::dot(go, normals[k]);
        }
    }
    return out;
}

static const char* kTooFar = "Too far: the face would fold over itself there. Use a smaller number";

static Manifold offsetLayer(const Mesh& m, const std::vector<char>& picked, double distance, bool square, Fit fit, std::string& error) {
    const double hair = fit.hair;
    std::map<int, Around> around;
    std::vector<std::array<int, 3>> tris;
    std::vector<char> thin(m.tris.size());
    for (size_t t = 0; t < m.tris.size(); t++) thin[t] = narrow(m, (int)t);
    for (size_t t = 0; t < m.tris.size(); t++)
        if (picked[t]) {
            tris.push_back(m.tris[t]);
            for (int v : m.tris[t]) {
                Around& a = around[v];
                if (!thin[t]) addPull(a.moved, {m.normals[t], distance});
            }
        }
    for (size_t t = 0; t < m.tris.size(); t++)  // corners with nothing but crumbs around them
        if (picked[t] && thin[t] && m.areas[t] > 1e-9)
            for (int v : m.tris[t]) if (Around& a = around[v]; a.moved.empty()) a.moved.push_back({m.normals[t], distance});
    if (!square)
        for (size_t t = 0; t < m.tris.size(); t++)
            if (!picked[t] && !thin[t])
                for (int v : m.tris[t])
                    if (auto a = around.find(v); a != around.end()) a->second.still.push_back(m.normals[t]);
    std::vector<vec3> by(m.verts.size(), vec3(0, 0, 0));
    const std::map<int, vec3> aside = asideOf(m, picked, thin, around, distance);
    for (const auto& [v, a] : around) {
        const auto known = aside.find(v);
        by[v] = slide(a.moved, a.still, 0, known == aside.end() ? vec3(0, 0, 0) : known->second);
    }
    const double over = folds(m.verts, tris, by);
    if (over > 0 && distance > 0 && !square) {
        std::vector<vec3> into = m.verts;
        press(m, picked, thin, around, into, by, hair);
        if (const Manifold rims = layerOfRims(into, tris, by); !rims.IsEmpty()) return rims;
    }
    if (over > kFewFolds) { error = kTooFar; return Manifold(); }
    std::vector<vec3> verts = m.verts;
    if (distance < 0 && !square) {
        // Around a flat face that stands out there is only air, so the layer can go well past the faces beside it: the
        // twisted wall of a loft isn't exactly where its corners say. Elsewhere, or if it curves, it has to be exact.
        const vec3 n = tris.empty() ? vec3(0, 0, 0) : around.at(tris[0][0]).moved.empty() ? vec3(0, 0, 0) : around.at(tris[0][0]).moved[0].n;
        bool out = true;
        for (const auto& [v, a] : around)
            for (const Pull& p : a.moved) out = out && linalg::dot(p.n, n) > 1 - 1e-6;
        for (size_t t = 0; out && t < m.tris.size(); t++) {
            if (picked[t] || thin[t]) continue;
            for (int v : m.tris[t])
                if (around.count(v))
                    for (int o : m.tris[t]) out = out && linalg::dot(m.verts[o] - m.verts[v], n) < 1e-3;
        }
        clear(m, picked, around, verts, by, out ? 0.02 : hair);
    }
    if (distance > 0 && !square) press(m, picked, thin, around, verts, by, hair);
    if (distance > 0 && fit.sink) sink(m, picked, around, verts, by);
    // (piece by piece takes a time that grows with the square of their number)
    Manifold out = over > 0 && tris.size() < 1500 ? layerOfPieces(verts, tris, by, distance > 0, fit.apart) : layer(verts, tris, by, distance > 0);
    if (out.Status() != Manifold::Error::NoError || out.IsEmpty()) { error = "Can't move this face like that"; return Manifold(); }
    return out;
}

Change offset(const Mesh& m, const std::vector<char>& picked, double distance, Fit fit, std::string& error) {
    Change c;
    (distance > 0 ? c.add : c.cut) = offsetLayer(m, picked, distance, false, fit, error);
    return c;
}

bool through(const Mesh& m, const std::vector<char>& picked, double distance) {
    if (distance >= 0) return false;
    std::map<std::array<long, 4>, std::pair<double, int>> flats;  // the flat ones, by which way they look and how high they are
    double all = 0;
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t] || m.areas[t] < 1e-3) continue;
        const vec3 n = m.normals[t];
        auto& [area, one] = flats[{std::lround(n.x * 1e3), std::lround(n.y * 1e3), std::lround(n.z * 1e3), std::lround(linalg::dot(m.verts[m.tris[t][0]], n) * 100)}];
        area += m.areas[t];
        one = (int)t;
        all += m.areas[t];
    }
    for (const auto& [key, flat] : flats) {
        if (flat.first < 0.1 * all) continue;
        const vec3 n = m.normals[flat.second];
        const double to = linalg::dot(m.verts[m.tris[flat.second][0]], n) + distance;
        for (size_t t = 0; t < m.tris.size(); t++) {
            if (picked[t] || m.areas[t] < 1e-3 || linalg::dot(m.normals[t], n) > -0.999) continue;
            if (std::fabs(linalg::dot(m.verts[m.tris[t][0]], n) - to) < 2e-3) return true;
        }
    }
    return false;
}

bool slice(const Manifold& part, const Mesh& m, const std::vector<char>& picked, double distance, Change& out) {
    if (distance >= 0) return false;
    int top = -1;
    for (size_t t = 0; t < m.tris.size(); t++) if (picked[t] && (top < 0 || m.areas[t] > m.areas[top])) top = (int)t;
    if (top < 0 || m.areas[top] < 1e-6) return false;
    const vec3 n = m.normals[top];
    const auto high = [&](int v) { return linalg::dot(m.verts[v], n); };
    const auto middle = [&](size_t t) { return (high(m.tris[t][0]) + high(m.tris[t][1]) + high(m.tris[t][2])) / 3; };
    const double at = high(m.tris[top][0]);
    double cut = at + distance;
    std::vector<vec3> on;
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (picked[t] && m.areas[t] > 1e-3 && (linalg::dot(m.normals[t], n) < 1 - 1e-6 || std::fabs(middle(t) - at) > 1e-3)) return false;
        if (picked[t] && m.areas[t] > 1e-3) on.push_back((m.verts[m.tris[t][0]] + m.verts[m.tris[t][1]] + m.verts[m.tris[t][2]]) / 3.0);
        // exactly as far as the other side of a wall: a hair further, or a film as thin as nothing is left there
        if (!picked[t] && m.areas[t] > 1e-3 && linalg::dot(m.normals[t], n) < -0.999 && std::fabs(middle(t) - (at + distance)) < 2e-3) cut = std::min(cut, middle(t) - 1e-3);
    }
    if (on.empty()) return false;
    // turned so that the face looks up
    const vec3 x = unit(linalg::cross(std::fabs(n.x) < 0.7 ? vec3(1, 0, 0) : vec3(0, 1, 0), n)), y = linalg::cross(n, x);
    const manifold::mat3x4 turn({x.x, y.x, n.x}, {x.y, y.y, n.y}, {x.z, y.z, n.z}, {0, 0, 0}), back(x, y, n, {0, 0, 0});
    const Manifold above = part.Transform(turn).TrimByPlane({0, 0, 1}, cut);
    std::vector<manifold::Box> go, stay;
    for (const Manifold& piece : above.Decompose()) {
        const manifold::Box b = piece.BoundingBox();
        bool mine = false;
        for (const vec3& p : on) {
            const vec3 q = turn * linalg::vec<double, 4>(p, 1);
            mine = mine || (b.max.z > at - 1e-3 && q.x > b.min.x - 1e-3 && q.x < b.max.x + 1e-3 && q.y > b.min.y - 1e-3 && q.y < b.max.y + 1e-3);
        }
        if (mine && b.max.z > at + 1e-3) return false;  // (something stands higher than the face)
        (mine ? go : stay).push_back(b);
    }
    if (go.empty()) return false;
    const auto grown = [](const manifold::Box& b) { return manifold::Box(b.min - vec3(0.01, 0.01, 0), b.max + vec3(0.01, 0.01, 0.01)); };
    for (const auto& g : go) for (const auto& s : stay) if (grown(g).DoesOverlap(s)) return false;
    // nothing else that looks up may be in there: the bottom of a pocket stays where it is
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (picked[t] || m.areas[t] < 1e-3 || linalg::dot(m.normals[t], n) < 0.9 || middle(t) < cut + 1e-3) continue;
        const vec3 q = turn * linalg::vec<double, 4>((m.verts[m.tris[t][0]] + m.verts[m.tris[t][1]] + m.verts[m.tris[t][2]]) / 3.0, 1);
        for (const auto& g : go) if (grown(g).Contains(q)) return false;
    }
    std::vector<Manifold> boxes;
    for (const auto& g : go) {
        const manifold::Box b = grown(g);
        boxes.push_back(Manifold::Cube({b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - cut}).Translate({b.min.x, b.min.y, cut}));
    }
    out = {};
    out.cut = Manifold::BatchBoolean(boxes, manifold::OpType::Add).Transform(back);
    return true;
}

bool upright(const Mesh& m, const std::vector<char>& picked) {
    vec3 n(0, 0, 0);
    double most = 0;
    std::vector<char> border(m.verts.size());
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t]) continue;
        if (m.areas[t] > most) { most = m.areas[t]; n = m.normals[t]; }
        for (int v : m.tris[t]) border[v] = 1;
    }
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (narrow(m, (int)t) || (!picked[t] && !border[m.tris[t][0]] && !border[m.tris[t][1]] && !border[m.tris[t][2]])) continue;
        const double way = linalg::dot(m.normals[t], n);
        if (picked[t] ? way < 1 - 1e-6 : std::fabs(way) > 1e-4) return false;
    }
    return most > 0;
}

bool carry(const Mesh& m, const std::vector<char>& picked, const std::vector<char>& bevel, double distance, Fit fit, Change& out) {
    const double hair = fit.hair;
    std::vector<char> thin(m.tris.size());
    for (size_t t = 0; t < m.tris.size(); t++) thin[t] = narrow(m, (int)t);
    struct Flat { vec3 n; double area = 0; std::vector<int> tris; };
    std::map<int, Flat> flats;
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t]) continue;
        Flat& f = flats[m.face[t]];
        if (m.areas[t] > f.area && !thin[t]) { f.area = m.areas[t]; f.n = m.normals[t]; }
        f.tris.push_back((int)t);
    }
    std::vector<char> goes = picked;            // everything that moves
    std::map<int, std::vector<Pull>> pulls;     // corner -> how far, along each picked face's normal
    std::set<int> round;                        // corners of the roundings
    for (const auto& [face, f] : flats) {
        for (int t : f.tris) if (!thin[t] && m.areas[t] > 1e-3 && linalg::dot(m.normals[t], f.n) < 0.9999) return false;  // a curved one
        // the roundings it runs into, and how far the walls behind those lean
        std::set<int> beside, slopes;
        for (int t : f.tris)
            for (int o : m.beside[t]) {
                if (o < 0 || picked[o] || thin[o] || thin[t]) continue;
                const double way = linalg::dot(m.normals[o], f.n);
                if (bevel[o] && way > 0.1 && way < 0.995) slopes.insert(m.face[o]);
                else if (way > 0.97) beside.insert(m.face[o]);
            }
        double lean = 0;
        std::set<int> curved;
        for (size_t t = 0; t < m.tris.size(); t++) {
            if (thin[t] || !beside.count(m.face[t])) continue;
            if (linalg::dot(m.normals[t], f.n) < 0.96) curved.insert(m.face[t]);
        }
        if (curved.size() != beside.size()) return false;  // (it bends into another flat face: no rounding)
        beside.insert(slopes.begin(), slopes.end());
        for (size_t t = 0; t < m.tris.size(); t++) {
            if (thin[t] || !beside.count(m.face[t])) continue;
            for (int o : m.beside[t])
                if (o >= 0 && !thin[o] && !beside.count(m.face[o]) && linalg::dot(m.normals[o], m.normals[t]) > 0.97)
                    if (const double up = linalg::dot(m.normals[o], f.n); std::fabs(up) < 0.5) lean = std::max(lean, up);
        }
        // the part of them that looks the same way as the face: not the upright corners of a box that is rounded all over
        std::vector<int> patch = f.tris;
        std::set<int> in(patch.begin(), patch.end());
        for (size_t k = 0; k < patch.size(); k++)
            for (int o : m.beside[patch[k]]) {
                if (o < 0 || in.count(o) || picked[o] || !beside.count(m.face[o])) continue;
                if (!thin[o] && linalg::dot(m.normals[o], f.n) < lean + 0.002) continue;
                in.insert(o);
                patch.push_back(o);
            }
        // crumbs of another face in the middle of it go along: the layer would get a wall as thin as nothing around them
        double all = 0;
        for (int t : patch) all += m.areas[t];
        std::vector<char> seen(m.tris.size());
        for (size_t s = 0; s < patch.size(); s++)
            for (int start : m.beside[patch[s]]) {
                if (start < 0 || seen[start] || in.count(start)) continue;
                std::vector<int> crumb = {start};
                seen[start] = 1;
                double area = m.areas[start];
                bool fits = true;
                for (size_t k = 0; k < crumb.size() && fits; k++) {
                    if (picked[crumb[k]] || (!thin[crumb[k]] && linalg::dot(m.normals[crumb[k]], f.n) < lean + 0.002)) fits = false;
                    for (int o : m.beside[crumb[k]]) {
                        if (o < 0 || in.count(o) || std::find(crumb.begin(), crumb.end(), o) != crumb.end()) continue;
                        if (seen[o]) { fits = false; continue; }  // (part of something that is no crumb)
                        seen[o] = 1;
                        crumb.push_back(o);
                        if ((area += m.areas[o]) > 0.01 * all) fits = false;
                    }
                }
                if (!fits) continue;
                in.insert(crumb.begin(), crumb.end());
                patch.insert(patch.end(), crumb.begin(), crumb.end());
            }
        for (int t : patch) {
            for (int v : m.tris[t]) {
                std::vector<Pull>& p = pulls[v];
                if (p.empty() || std::none_of(p.begin(), p.end(), [&, n = f.n](const Pull& q) { return linalg::dot(q.n, n) > 1 - 1e-9; })) p.push_back({f.n, distance});
                if (!picked[t]) round.insert(v);
            }
            goes[t] = 1;
        }
    }
    if (round.empty()) return false;
    // At the border they stay in the faces that don't move, which may lean. What is further in goes the same way as the
    // nearest place on the border, so a rounding keeps its shape.
    std::map<int, Around> around;
    for (const auto& [v, p] : pulls) around[v].moved = p;
    std::set<int> held;
    const std::vector<std::vector<int>> here = atOnePlace(m);
    // A face of next to nothing beside them, where two roundings end at each other, doesn't hold anything back.
    // (Pushed in, it has to: the layer that is cut away ends there.)
    std::map<int, double> size;
    double most = 0;
    for (size_t t = 0; t < m.tris.size(); t++) size[m.face[t]] += m.areas[t];
    for (const auto& [face, f] : flats) most = std::max(most, size[face]);
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (goes[t] || thin[t] || (distance > 0 && size[m.face[t]] < std::min(0.05, 1e-3 * most))) continue;
        for (int c : m.tris[t]) for (int v : here[c]) {
            auto a = around.find(v);
            if (a == around.end()) continue;
            if (std::any_of(a->second.moved.begin(), a->second.moved.end(), [&](const Pull& p) { return std::fabs(linalg::dot(p.n, m.normals[t])) > 0.5; })) continue;
            a->second.still.push_back(m.normals[t]);
            held.insert(v);
        }
    }
    std::vector<vec3> by(m.verts.size(), vec3(0, 0, 0));
    for (int v : held) by[v] = slide(around[v].moved, around[v].still);
    struct Held { vec3 at, by; size_t pulls; };
    std::vector<Held> ends;
    for (int h : held) if (round.count(h)) ends.push_back({m.verts[h], by[h], pulls[h].size()});
    for (const auto& [v, p] : pulls) {
        if (held.count(v)) continue;
        const vec3 straight = slide(p, {});
        by[v] = straight;
        if (!round.count(v)) continue;
        // (the nearest ones count for nearly all, but without a jump halfway between two of them)
        double sum = 0;
        vec3 way(0, 0, 0);
        for (const Held& h : ends) {
            if (h.pulls != p.size()) continue;
            vec3 d = h.at - m.verts[v];
            for (const Pull& q : p) d -= q.n * linalg::dot(d, q.n);
            const double near = 1 / (linalg::dot(d, d) + 1e-6), much = near * near * near * near;
            sum += much;
            way += h.by * much;
        }
        if (sum > 0) by[v] = way / sum;
    }
    std::vector<std::array<int, 3>> tris;
    for (size_t t = 0; t < m.tris.size(); t++) if (goes[t]) tris.push_back(m.tris[t]);
    // Narrow triangles at the border can turn over when their corners slide along slightly different faces. Those corners go
    // straight, if that is about the same place.
    for (int again = 0; again < 4; again++) {
        bool any = false;
        for (const auto& t : tris) {
            if (folds(m.verts, {t}, by) == 0) continue;
            for (int v : t) {
                const vec3 straight = slide(pulls[v], {});
                if (len(by[v] - straight) < 1e-9 || len(by[v] - straight) > 0.05 * std::fabs(distance)) continue;
                by[v] = straight;
                any = true;
            }
        }
        if (!any) break;
    }
    const double over = folds(m.verts, tris, by);
    if (over > 0 && distance > 0) {
        std::vector<vec3> into = m.verts;
        press(m, goes, thin, around, into, by, hair);
        if (const Manifold rims = layerOfRims(into, tris, by); !rims.IsEmpty()) { out.add = rims; return true; }
    }
    if (over > kFewFolds) return false;
    const bool pieces = over > 0 && tris.size() < 1500;  // (the time it takes grows with the square of that)
    // What is still turned over goes along as it is, all its corners by the same amount.
    bool flat = pieces;
    for (int again = 0; again < 60 && !flat; again++) {
        flat = true;
        for (const auto& t : tris) {
            if (folds(m.verts, {t}, by) == 0) continue;
            flat = false;
            by[t[0]] = by[t[1]] = by[t[2]] = (by[t[0]] + by[t[1]] + by[t[2]]) / 3.0;
        }
    }
    if (!flat) return false;
    std::vector<vec3> verts = m.verts;
    if (distance < 0) clear(m, goes, around, verts, by, hair);
    if (distance > 0) press(m, goes, thin, around, verts, by, hair);
    if (distance > 0 && fit.sink) sink(m, goes, around, verts, by);
    const Manifold made = pieces ? layerOfPieces(verts, tris, by, distance > 0, fit.apart) : layer(verts, tris, by, distance > 0);
    if (made.Status() != Manifold::Error::NoError || made.IsEmpty()) return false;
    (distance > 0 ? out.add : out.cut) = made;
    return true;
}

Manifold thicken(const Mesh& m, const std::vector<char>& picked, double thickness, std::string& error) {
    return offsetLayer(m, picked, thickness, true, kHair, error);
}

// The corners go `by` far: out of the part on one side of a line over the faces, and into it on the other. `height` is 0 on
// that line. outside: where it is more than 0, they go out. Makes two layers, split where they meet.
static Change bothSides(const Mesh& m, const std::vector<char>& picked, const std::map<int, Around>& around, const std::function<double(int)>& heightOf,
                        std::vector<vec3> by, bool outside, const char* cant, double hair, std::string& error) {
    Change out;
    std::vector<vec3> verts = m.verts;
    const int old = (int)verts.size();
    auto height = [&](int v) { return v < old ? heightOf(v) : 0.0; };
    std::map<std::pair<int, int>, int> halfway;
    auto crossing = [&](int a, int b) {
        if (a > b) std::swap(a, b);
        auto [it, fresh] = halfway.insert({{a, b}, (int)verts.size()});
        if (fresh) {
            const double ha = height(a), hb = height(b);
            verts.push_back(verts[a] + (verts[b] - verts[a]) * (ha / (ha - hb)));
            by.push_back(vec3(0, 0, 0));
        }
        return it->second;
    };
    std::vector<std::array<int, 3>> half[2];
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t]) continue;
        for (int s = 0; s < 2; s++) {
            std::vector<int> loop;
            bool any = false;
            for (int k = 0; k < 3; k++) {
                const int a = m.tris[t][k], b = m.tris[t][(k + 1) % 3];
                const double ha = s ? -height(a) : height(a), hb = s ? -height(b) : height(b);
                if (ha >= 0) loop.push_back(a);
                any = any || ha > 0;
                if (ha * hb < 0) loop.push_back(crossing(a, b));
            }
            if (any) for (size_t k = 1; k + 1 < loop.size(); k++) half[s].push_back({loop[0], loop[k], loop[k + 1]});
        }
    }
    std::vector<char> thin(m.tris.size());
    for (size_t t = 0; t < thin.size(); t++) thin[t] = narrow(m, (int)t);
    for (int s = 0; s < 2; s++) {
        if (half[s].empty()) continue;
        if (folds(verts, half[s], by) > 0) { error = kTooFar; return Change(); }
        const bool outwards = outside != (s == 1);
        std::vector<vec3> from = verts, to = by;
        if (!outwards) clear(m, picked, around, from, to, hair);
        else if (hair > kHair) press(m, picked, thin, around, from, to, hair);  // (only when it leaves something as it is)
        const Manifold l = layer(from, half[s], to, outwards);
        if (l.Status() != Manifold::Error::NoError) { error = cant; return Change(); }
        (outwards ? out.add : out.cut) = l;
    }
    return out;
}

Change draft(const Mesh& m, const std::vector<char>& picked, vec3 at, vec3 pull, double degrees, double hair, std::string& error) {
    Change out;
    pull = unit(pull);
    const double angle = degrees * 3.14159265358979323846 / 180, height0 = linalg::dot(at, pull);
    // Each triangle's plane turns about the line where it crosses the fixed plane.
    struct Plane { vec3 n; double d; };
    std::vector<Plane> leaned(m.tris.size());
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t] || m.areas[t] <= 1e-9) continue;
        const vec3 n = m.normals[t];
        const double up = linalg::dot(n, pull);
        const vec3 side = n - pull * up;
        if (len(side) < 0.05) { error = "That face lies flat on the pull direction, so it can't lean. Pick faces that stand up from the fixed one"; return out; }
        // the point of the plane at the height of the fixed plane
        const vec3 p = m.verts[m.tris[t][0]];
        const vec3 h = unit(side);
        const vec3 on = p + pull * (height0 - linalg::dot(p, pull)) + h * (up * (linalg::dot(p, pull) - height0) / linalg::dot(n, h));
        const double now = std::atan2(up, len(side)) + angle;
        if (std::fabs(now) > 1.5) { error = "The angle is too big for this face"; return out; }
        const vec3 to = h * std::cos(now) + pull * std::sin(now);
        leaned[t] = {to, linalg::dot(to, on)};
    }
    std::vector<vec3> by(m.verts.size(), vec3(0, 0, 0));
    std::map<int, Around> around;
    for (size_t t = 0; t < m.tris.size(); t++)
        if (picked[t] && m.areas[t] > 1e-9)
            for (int v : m.tris[t]) addPull(around[v].moved, {leaned[t].n, leaned[t].d - linalg::dot(leaned[t].n, m.verts[v])});
    for (size_t t = 0; t < m.tris.size(); t++)
        if (!picked[t] && m.areas[t] > 1e-9)
            for (int v : m.tris[t])
                if (auto a = around.find(v); a != around.end()) a->second.still.push_back(m.normals[t]);
    auto height = [&](int v) { double h = linalg::dot(m.verts[v], pull) - height0; return std::fabs(h) < 1e-6 ? 0.0 : h; };
    for (const auto& [v, a] : around) if (height(v) != 0) by[v] = slide(a.moved, a.still);
    return bothSides(m, picked, around, height, by, degrees < 0, "Can't lean this face over like that", hair, error);
}

Change replace(const Mesh& m, const std::vector<char>& picked, vec3 n, double d, double hair, std::string& error) {
    double facing = 0;
    for (size_t t = 0; t < m.tris.size(); t++) if (picked[t]) facing += m.areas[t] * linalg::dot(m.normals[t], n);
    if (facing < 0) { n = -n; d = -d; }
    auto height = [&](int v) { const double h = d - linalg::dot(n, m.verts[v]); return std::fabs(h) < 1e-6 ? 0.0 : h; };
    std::map<int, Around> around;
    for (size_t t = 0; t < m.tris.size(); t++) {
        if (!picked[t] || m.areas[t] <= 1e-9) continue;
        if (linalg::dot(m.normals[t], n) < 0.02) { error = "That face stands square to the new one, or looks the other way, so it can't become it. Pick faces that look about the same way"; return {}; }
        for (int v : m.tris[t]) addPull(around[v].moved, {n, height(v)});
    }
    for (size_t t = 0; t < m.tris.size(); t++)
        if (!picked[t] && m.areas[t] > 1e-9)
            for (int v : m.tris[t])
                if (auto a = around.find(v); a != around.end()) a->second.still.push_back(m.normals[t]);
    std::vector<vec3> by(m.verts.size(), vec3(0, 0, 0));
    bool any = false;
    for (const auto& [v, a] : around)
        if (height(v) != 0) { by[v] = slide(a.moved, a.still); any = true; }
    if (!any) { error = "It lies there already"; return {}; }
    return bothSides(m, picked, around, height, by, true, "The faces around it never meet the new one", hair, error);
}

Manifold skin(const Mesh& m, const std::vector<char>& picked, double from, double to, std::string& error) {
    std::map<int, std::vector<Pull>> moved;
    std::vector<std::array<int, 3>> tris;
    for (size_t t = 0; t < m.tris.size(); t++)
        if (picked[t]) {
            tris.push_back(m.tris[t]);
            for (int v : m.tris[t]) if (auto& list = moved[v]; m.areas[t] > 1e-9) addPull(list, {m.normals[t], 1});
        }
    std::vector<vec3> verts = m.verts, by(m.verts.size(), vec3(0, 0, 0));
    for (const auto& [v, list] : moved) {
        const vec3 out = slide(list, {});
        verts[v] += out * from;
        by[v] = out * (to - from);
    }
    if (folds(m.verts, tris, by) > 0) { error = kTooFar; return Manifold(); }
    Manifold out = layer(verts, tris, by, to > from);
    if (out.Status() != Manifold::Error::NoError || out.IsEmpty()) { error = "Can't work on this face like that"; return Manifold(); }
    return out;
}

// ---------------------------------------------------------------------------
// Taking faces away
// ---------------------------------------------------------------------------

// Is a point inside a solid? Counts how often a ray from it goes through the skin.
class Inside {
public:
    explicit Inside(const Manifold& m) : m_mesh(m.GetMeshGL64()) {}
    bool operator()(vec3 p) const {
        const vec3 d = unit(vec3(0.5257311, 0.8017837, 0.2839371));  // (along no face of an ordinary part)
        bool in = false;
        for (size_t t = 0; t < m_mesh.NumTri(); t++) {
            const vec3 a = at(m_mesh.triVerts[3 * t]), e1 = at(m_mesh.triVerts[3 * t + 1]) - a, e2 = at(m_mesh.triVerts[3 * t + 2]) - a;
            const vec3 q = linalg::cross(d, e2);
            const double det = linalg::dot(e1, q);
            if (std::fabs(det) < 1e-14) continue;
            const vec3 s = p - a, r = linalg::cross(s, e1);
            const double u = linalg::dot(s, q) / det, v = linalg::dot(d, r) / det;
            if (u >= 0 && v >= 0 && u + v <= 1 && linalg::dot(e2, r) / det > 0) in = !in;
        }
        return in;
    }
private:
    vec3 at(uint64_t v) const { const double* p = &m_mesh.vertProperties[v * m_mesh.numProp]; return {p[0], p[1], p[2]}; }
    manifold::MeshGL64 m_mesh;
};

struct Sample { vec3 out, in; };  // just outside and just inside a triangle

static std::vector<Sample> samples(const Mesh& m, std::vector<int> tris, size_t most, double away) {
    std::sort(tris.begin(), tris.end(), [&](int a, int b) { return m.areas[a] != m.areas[b] ? m.areas[a] > m.areas[b] : a < b; });
    std::vector<Sample> list;
    for (int t : tris) {
        if (list.size() >= most || m.areas[t] < 1e-7) break;
        const vec3 mid = (m.verts[m.tris[t][0]] + m.verts[m.tris[t][1]] + m.verts[m.tris[t][2]]) / 3.0;
        const vec3 step = m.normals[t] * std::min(away, 0.02 * std::sqrt(m.areas[t]));
        list.push_back({mid + step, mid - step});
    }
    return list;
}

// One face around the ones that go, carried on past its ends: everything on the inside of it.
struct Carried {
    int              face = -1;
    std::vector<int> tris;     // the triangles of it that touch
    bool             hollow = false;  // curves inwards, like the wall of a hole
    Manifold         side[3];  // as it is, a hair smaller and a hair bigger
};
constexpr double kFill = 1e-4;  // mm

// Two sides of nothing inside the body: what is left when a fill only touches the part. There more than two triangles meet
// at an edge.
static bool hasFilm(const Manifold& m) {
    const manifold::MeshGL mesh = m.GetMeshGL();
    std::map<std::array<float, 3>, uint32_t> ids;
    std::vector<uint32_t> at(mesh.vertProperties.size() / mesh.numProp);
    for (size_t v = 0; v < at.size(); v++) {
        const float* p = &mesh.vertProperties[v * mesh.numProp];
        at[v] = ids.insert({{p[0], p[1], p[2]}, (uint32_t)ids.size()}).first->second;
    }
    std::vector<uint64_t> edges;
    edges.reserve(mesh.triVerts.size());
    for (size_t t = 0; t + 2 < mesh.triVerts.size(); t += 3)
        for (int k = 0; k < 3; k++) {
            const uint32_t a = at[mesh.triVerts[t + k]], b = at[mesh.triVerts[t + (k + 1) % 3]];
            if (a != b) edges.push_back((uint64_t)std::min(a, b) << 32 | std::max(a, b));
        }
    std::sort(edges.begin(), edges.end());
    int doubled = 0;
    for (size_t k = 2; k < edges.size(); k++) doubled += edges[k] == edges[k - 2] && (k < 3 || edges[k] != edges[k - 3]);
    return doubled > 2;
}

// A solid that reaches further to all sides, a third of this at least: it, and it again a step towards each corner of a tetrahedron
static Manifold grownBy(const Manifold& m, double reach) {
    std::vector<Manifold> all = {m};
    for (const vec3 way : {vec3(1, 1, 1), vec3(1, -1, -1), vec3(-1, 1, -1), vec3(-1, -1, 1)}) all.push_back(m.Translate(way * (reach / std::sqrt(3.0))));
    return Manifold::BatchBoolean(all, manifold::OpType::Add);
}

static const char* kNo = "The faces around it don't meet when it is taken away. Click the faces beside it too, or fewer";

// A face at an end of what goes, and the plane it starts at: the point is on the side of `n` where the faces go.
// (No `n`: too small to stop anything.)
struct Side { int face; vec3 n; double at; };

// Which faces only touch the end of a long thin one that goes: they meet it along a short line that lies in a plane.
static std::vector<Side> endsOf(const Mesh& m, const std::vector<char>& picked, const std::vector<int>& gone) {
    struct Border { double length = 0; std::vector<int> corners; std::map<int, int> uses; };
    std::map<int, Border> borders;
    vec3 middle(0, 0, 0);
    double size = 0;
    for (int t : gone) {
        middle += (m.verts[m.tris[t][0]] + m.verts[m.tris[t][1]] + m.verts[m.tris[t][2]]) / 3.0 * m.areas[t];
        size += m.areas[t];
        for (int k = 0; k < 3; k++) {
            const int o = m.beside[t][k], a = m.tris[t][k], b = m.tris[t][(k + 1) % 3];
            if (o < 0 || picked[o]) continue;
            Border& to = borders[m.face[o]];
            to.length += len(m.verts[b] - m.verts[a]);
            for (int v : {a, b}) if (!to.uses[v]++) to.corners.push_back(v);
        }
    }
    if (size < 1e-9) return {};
    middle /= size;
    std::vector<double> lengths;
    for (const auto& [face, b] : borders) lengths.push_back(b.length);
    std::sort(lengths.rbegin(), lengths.rend());
    if (lengths.size() < 3) return {};
    std::vector<Side> out;
    for (const auto& [face, b] : borders) {
        if (b.length >= lengths[1] || b.length > 0.8 * lengths[0]) continue;  // (one of its two long sides)
        if (std::count_if(b.uses.begin(), b.uses.end(), [](const auto& u) { return u.second == 1; }) != 2) continue;  // (one line, not a ring)
        // the plane through its two ends and the corner furthest from the line between them
        std::vector<int> tips;
        for (const auto& [v, n] : b.uses) if (n == 1) tips.push_back(v);
        const vec3 from = m.verts[tips[0]], along = unit(m.verts[tips[1]] - from);
        vec3 aside(0, 0, 0);
        for (int v : b.corners) {
            const vec3 d = m.verts[v] - from, off = d - along * linalg::dot(d, along);
            if (len(off) > len(aside)) aside = off;
        }
        // (a line that hardly bends: straight across, towards what goes)
        const vec3 towards = middle - from;
        vec3 n = unit(len(aside) > 0.02 * b.length ? linalg::cross(along, aside) : towards - along * linalg::dot(towards, along));
        if (b.length < 0.1 * lengths[0]) n = vec3(0, 0, 0);  // a crumb at a corner stops nothing
        else if (len(n) < 0.5) continue;
        if (linalg::dot(n, middle - from) < 0) n = -n;
        double low = 1e300, high = -1e300;
        for (int v : b.corners) { const double d = linalg::dot(n, m.verts[v]); low = std::min(low, d); high = std::max(high, d); }
        if (high - low > 0.1 * b.length) continue;
        out.push_back({face, n, low - 2 * kFill});
    }
    return out;
}

// flatEnds: the short faces at the ends of what goes (the next roundings in a ring of them) are not carried on. The part is
// closed with a flat face where they start.
static Change removeOne(const Manifold& part, const Mesh& m, const std::vector<char>& picked, const std::vector<int>& gone, bool flatEnds, std::string& error) {
    std::vector<Carried> around;
    std::map<int, int> number;
    std::set<int> rim;  // corners of what goes
    for (int t : gone)
        for (int k = 0; k < 3; k++) {
            rim.insert(m.tris[t][k]);
            const int o = m.beside[t][k];
            if (o < 0 || picked[o]) continue;
            auto [it, fresh] = number.insert({m.face[o], (int)around.size()});
            if (fresh) { around.push_back({}); around.back().face = m.face[o]; }
            if (m.areas[o] > 1e-9) around[it->second].tris.push_back(o);
        }
    if (around.empty()) { error = "That is the whole body. Click the body and press Del to remove it"; return {}; }
    const manifold::Box box = part.BoundingBox();
    const double room = 0.5 * len(box.Size()) + 1;
    const vec3 lo = box.min - vec3(room), hi = box.max + vec3(room);
    const Manifold everywhere = Manifold::Cube(hi - lo).Translate(lo);
    std::vector<Side> ends;
    if (flatEnds) {
        ends = endsOf(m, picked, gone);
        if (ends.empty()) { error = kNo; return {}; }
        for (const Side& e : ends) around.erase(std::remove_if(around.begin(), around.end(), [&](const Carried& c) { return c.face == e.face; }), around.end());
        if (around.size() < 2) { error = kNo; return {}; }
        number.clear();
        for (size_t k = 0; k < around.size(); k++) number[around[k].face] = (int)k;
    }
    auto between = [&](Manifold solid) {
        for (const Side& e : ends) if (len(e.n) > 0.5) solid = solid.TrimByPlane(e.n, e.at);
        return solid;
    };
    // which way each face curves, and how neighbours meet at the rim: 1 = outside corner, -1 = inside corner
    const int n = (int)around.size();
    // (each edge by its length and how sharp it is, so that crumbs beside a cut don't count)
    std::vector<double> bend(n, 0);
    std::map<std::pair<int, int>, double> meet;
    for (size_t t = 0; t < m.tris.size(); t++) {
        auto a = number.find(m.face[t]);
        if (picked[t] || a == number.end() || m.areas[t] <= 1e-9) continue;
        for (int k = 0; k < 3; k++) {
            const int o = m.beside[t][k];
            if (o < (int)t || picked[o] || m.areas[o] <= 1e-9) continue;
            auto b = number.find(m.face[o]);
            if (b == number.end()) continue;
            const int corner = m.tris[t][k], far = m.tris[t][(k + 1) % 3];
            double rise = -1e300;
            for (int v : m.tris[o]) if (v != corner && v != far) rise = linalg::dot(m.normals[t], m.verts[v] - m.verts[corner]);
            if (std::fabs(linalg::dot(m.normals[t], m.normals[o])) > 1 - 1e-9) continue;
            const double way = (rise < 0 ? 1 : -1) * len(m.verts[far] - m.verts[corner]) * len(linalg::cross(m.normals[t], m.normals[o]));
            if (a == b) bend[a->second] += way;
            else if (rim.count(corner) || rim.count(far)) meet[std::minmax(a->second, b->second)] += way;
        }
    }
    // A flat face that runs smoothly into a rounding: carrying the rounding on across it only leans the face a little
    for (int t : gone) {
        if (m.areas[t] <= 1e-9) continue;
        const bool flat = std::none_of(gone.begin(), gone.end(), [&](int o) { return m.face[o] == m.face[t] && m.areas[o] > 1e-9 && linalg::dot(m.normals[o], m.normals[t]) < 1 - 1e-6; });
        for (int o : m.beside[t])
            if (flat && o >= 0 && !picked[o] && m.areas[o] > 1e-9 && number.count(m.face[o]) && bend[number[m.face[o]]] != 0 && linalg::dot(m.normals[o], m.normals[t]) > 0.97) { error = kNo; return {}; }
    }
    for (int k = 0; k < n; k++) {
        Carried& c = around[k];
        c.hollow = bend[k] < 0;
        // The flat pieces of it that touch, each by its biggest triangle: a sliver's own normal says nothing
        std::vector<int> all;
        for (size_t t = 0; t < m.tris.size(); t++) if (!picked[t] && m.face[t] == c.face && m.areas[t] > 1e-9) all.push_back((int)t);
        std::sort(all.begin(), all.end(), [&](int a, int b) { return m.areas[a] != m.areas[b] ? m.areas[a] > m.areas[b] : a < b; });
        const auto thin = [&](int t) { return narrow(m, t); };
        if (!std::all_of(all.begin(), all.end(), thin)) all.erase(std::remove_if(all.begin(), all.end(), thin), all.end());
        std::set<int> planes;
        for (int t : c.tris)
            for (int o : all) {
                double off = 0;
                for (int v : m.tris[t]) off = std::max(off, std::fabs(linalg::dot(m.normals[o], m.verts[v] - m.verts[m.tris[o][0]])));
                if (off < (m.areas[t] > 1e-3 ? 1e-4 : 1e-3)) { planes.insert(o); break; }  // (the same rule as in refs::Surface)
            }
        for (int size = 0; size < 3; size++) {
            const double grow = size == 0 ? 0 : size == 1 ? -kFill : kFill;
            Manifold keep = everywhere;
            for (int t : planes) {
                const double at = linalg::dot(m.normals[t], m.verts[m.tris[t][0]]) + grow;
                keep = c.hollow ? keep.TrimByPlane(m.normals[t], at) : keep.TrimByPlane(-m.normals[t], -at);
            }
            c.side[size] = c.hollow ? everywhere - keep : keep;
        }
    }
    // (close to the skin: where a small rounding runs into the face beside it, it lies less than a micrometre or two below it)
    const std::vector<Sample> skin = samples(m, gone, 60, 1e-4);
    std::vector<std::vector<Sample>> stay(n);  // each face around must still be there afterwards
    for (int k = 0; k < n; k++) {
        std::vector<int> all;
        for (size_t t = 0; t < m.tris.size(); t++) if (!picked[t] && m.face[t] == around[k].face) all.push_back((int)t);
        stay[k] = samples(m, all, 12, 1e-3);
    }
    // The biggest of all other faces. Some small ones may get lost on the way, but not more than what was picked: one side of a
    // window taken away would else run on through the whole box.
    struct Other { double area; std::vector<Sample> spots; };
    std::vector<Other> others;
    double pickedArea = 0;
    for (int t : gone) pickedArea += m.areas[t];
    {
        std::map<int, std::pair<double, std::vector<int>>> faces;
        for (size_t t = 0; t < m.tris.size(); t++)
            if (!picked[t] && !number.count(m.face[t])) { auto& f = faces[m.face[t]]; f.first += m.areas[t]; f.second.push_back((int)t); }
        std::vector<std::pair<double, int>> order;
        for (const auto& [face, f] : faces) order.push_back({-f.first, face});
        std::sort(order.begin(), order.end());
        if (order.size() > 60) order.resize(60);
        for (const auto& [area, face] : order) others.push_back({-area, samples(m, faces[face].second, 6, 1e-3)});
    }
    // Is this the part, closed again and without the old faces?
    auto works = [&](const Change& c) {
        if (c.add.IsEmpty() && c.cut.IsEmpty()) return false;
        const Manifold after = c.on(part);
        if (after.IsEmpty()) return false;
        const Inside in(after);
        for (const Sample& s : skin) if (in(s.out) != in(s.in)) return false;
        for (const auto& list : stay) {
            bool there = list.empty();
            for (const Sample& s : list) there = there || (!in(s.out) && in(s.in));
            if (!there) return false;
        }
        double lost = 0;
        for (const Other& o : others) {
            if (!o.spots.empty() && std::none_of(o.spots.begin(), o.spots.end(), [&](const Sample& s) { return !in(s.out) && in(s.in); })) lost += o.area;
            if (lost > pickedArea) return false;
        }
        return true;
    };
    // Try one way for the faces around to meet: fill what is missing, or cut what is too much, or both.
    // overlap: let the fill go into the part wherever nothing else is really there, also where the boxes say something may be.
    // reach: more than 0 = this far on all sides of each lump instead of in its whole box, and there a hair clear of the skin
    // of the part, that lies in the same plane. clear: a hair clear of it everywhere.
    auto attemptOnce = [&](const Manifold (&want)[3], Change& c, bool overlap, double reach = 0, bool clear = false) {
        // Which lumps belong to what goes. Two faces in one plane are never exactly in it, so the lumps would hang together by films
        // of no thickness. The hair takes those away, and shows where to look in the real thing.
        // `apart`: the lumps, `real`: the same without the hair, `solid`: all that is there, also where the part is already.
        auto lumps = [&](const Manifold& apart, const Manifold& real, const std::function<Manifold(const Manifold&, int)>& solid, bool outside, Manifold& into) {
            std::vector<std::pair<manifold::Box, Manifold>> mine;
            std::vector<Manifold> others;
            for (const Manifold& lump : apart.Decompose()) {
                if (lump.IsEmpty() || lump.Volume() <= 0) continue;  // (a hollow in another lump comes as one of its own)
                const Inside in(lump);
                bool touches = false;
                for (const Sample& s : skin) if (in(outside ? s.out : s.in)) { touches = true; break; }
                const manifold::Box b = lump.BoundingBox();
                if (touches) for (int k = 0; k < 3; k++) if (b.min[k] < lo[k] + 0.1 * room || b.max[k] > hi[k] - 0.1 * room) return false;  // never closes
                // (it runs thin where a rounding starts, and the hair cuts that off: look a little further)
                if (touches) mine.push_back({{b.min - vec3(0.05), b.max + vec3(0.05)}, lump});
                else others.push_back(lump);
            }
            for (const auto& [b, lump] : mine) {
                const Manifold here = Manifold::Cube(b.Size()).Translate(b.min);
                if (reach > 0) {
                    for (const Manifold& piece : (real ^ here).Decompose())
                        if (!(piece ^ lump).IsEmpty()) into = into + (clear ? Manifold() : piece) + solid(grownBy(clear ? lump : piece, reach), outside ? 1 : 2);
                    continue;
                }
                const bool alone = std::none_of(others.begin(), others.end(), [&, &b = b](const Manifold& o) {
                    const manifold::Box near = {o.BoundingBox().min - vec3(0.05), o.BoundingBox().max + vec3(0.05)};
                    return near.DoesOverlap(b) && !(overlap && (o ^ here).IsEmpty());
                });
                if (alone) { into = into + solid(here, 0); continue; }  // overlapping the part leaves no seam; only touching it leaves a film inside
                // There is more in that box: the hollow of a part with thin walls, a hole close by. That stays as it is.
                Manifold rest;
                for (const Manifold& piece : (real ^ here).Decompose()) {
                    const bool same = !(piece ^ lump).IsEmpty();
                    if (same != overlap) (overlap ? rest : into) = (overlap ? rest : into) + piece;
                }
                if (overlap) into = into + (solid(here, 0) - rest);
            }
            return true;
        };
        Change both;
        const bool fills = lumps(between(want[1] - part), between(want[0] - part), [&](const Manifold& here, int hair) { return between(want[hair] ^ here); }, true, both.add);
        const bool cuts  = lumps(between(part - want[2]), between(part - want[0]), [&](const Manifold& here, int hair) { return between(here - want[hair]); }, false, both.cut);
        if (fills && works(c = Change{both.add, Manifold()})) return true;
        if (cuts && works(c = Change{Manifold(), both.cut})) return true;
        return fills && cuts && !both.add.IsEmpty() && !both.cut.IsEmpty() && works(c = both);
    };
    // How badly the part looks after a change: films, and those folded in two (seen on imported parts, whose walls are not quite
    // where their planes say).
    const int thinBefore = films(part);
    const bool filmBefore = hasFilm(part);
    auto ugly = [&](const Manifold& after) { return std::max(0, films(after) - thinBefore) + (!filmBefore && hasFilm(after) ? 1000 : 0); };
    // The same change as `c`, with less of that.
    auto polish = [&](const Manifold (&want)[3], Change& c) {
        const Manifold first = c.on(part);
        int least = ugly(first);
        const double size = first.Volume(), slack = 0.02 * std::fabs(size - part.Volume()) + 1e-3;
        struct Way { bool overlap; double reach; bool clear; };
        for (const Way w : {Way{true, 0, false}, Way{false, 0.02, false}, Way{false, 0.02, true}, Way{false, 0.1, true}}) {
            if (!least) return;
            Change next;
            if (!attemptOnce(want, next, w.overlap, w.reach, w.clear)) continue;
            const Manifold after = next.on(part);
            if (w.reach > 0 && std::fabs(after.Volume() - size) > slack) continue;
            if (const int left = ugly(after); left < least) { least = left; c = next; }
        }
    };
    // Outside corners: what is inside all of the faces. Inside corners: inside any of them. A mix has a group of
    // one kind among the other; the corners that are still there rule most of those out.
    auto fits = [&](unsigned group, bool all) {
        for (const auto& [pair, way] : meet) {
            const bool both = pair.first < 8 && pair.second < 8 && (group >> pair.first & 1) && (group >> pair.second & 1);  // (only the first 8 are ever in a group)
            if (way != 0 && (way > 0) != (both ? !all : all)) return false;
        }
        return true;
    };
    Change best;
    Manifold bestWant[3];
    double least = 1e300;
    const unsigned whole = 1u << std::min(n, 8);
    int tries = 0;
    for (int size = 0; size <= std::min(n, 8) && least > 1e299; size++) {  // the plainest way first
        if (size == 1) continue;
        for (unsigned group = 0; group < whole; group++) {
            int in = 0;
            for (unsigned g = group; g; g &= g - 1) in++;
            if (in != size) continue;
            for (bool all : {true, false}) {  // the rest: inside all of them, or any
                if (!fits(group, all) || tries++ > 60) continue;
                Manifold want[3];
                for (int hair = 0; hair < 3; hair++) {
                    Manifold lump, rest;
                    bool some = false, others = false;
                    for (int k = 0; k < n; k++) {
                        const bool mine = k < 8 && (group >> k & 1);
                        Manifold& to = mine ? lump : rest;
                        bool& any = mine ? some : others;
                        const bool inAll = mine ? !all : all;
                        to = !any ? around[k].side[hair] : inAll ? to ^ around[k].side[hair] : to + around[k].side[hair];
                        any = true;
                    }
                    want[hair] = !some ? rest : !others ? lump : all ? rest ^ lump : rest + lump;
                }
                Change c;
                if (!attemptOnce(want, c, false)) continue;
                const double v = (c.add - part).Volume() + (c.cut ^ part).Volume();
                if (v < least) { least = v; best = c; std::copy(want, want + 3, bestWant); }
            }
        }
    }
    if (least > 1e299) { error = kNo; return {}; }
    polish(bestWant, best);
    return best;
}

// The whole opening (a window in a wall, a pocket) that these triangles are a side of: on from face to face over inside corners,
// and into the roundings in those corners. Not out over the rim.
static std::vector<int> openingOf(const Mesh& m, const std::vector<int>& from) {
    const int faces = 1 + *std::max_element(m.face.begin(), m.face.end());
    // how each pair of neighbours meets, and which way each face curves: less than 0 = inwards
    std::map<std::pair<int, int>, double> meet;
    std::vector<double> bend(faces, 0), length(faces, 0);
    for (size_t t = 0; t < m.tris.size(); t++)
        for (int k = 0; k < 3; k++) {
            const int o = m.beside[t][k];
            if (o < (int)t || narrow(m, (int)t) || narrow(m, o) || m.face[t] < 0 || m.face[o] < 0) continue;
            const int corner = m.tris[t][k], far = m.tris[t][(k + 1) % 3];
            double rise = 0;
            for (int v : m.tris[o]) if (v != corner && v != far) rise = linalg::dot(m.normals[t], m.verts[v] - m.verts[corner]);
            const double along = len(m.verts[far] - m.verts[corner]), sharp = len(linalg::cross(m.normals[t], m.normals[o]));
            const double way = (rise < 0 ? 1 : -1) * along * (sharp < 1e-6 ? 0 : sharp);
            if (m.face[t] == m.face[o]) { bend[m.face[t]] += way; length[m.face[t]] += along; }
            else meet[std::minmax(m.face[t], m.face[o])] += sharp < 0.2 ? 0 : way;  // (0: one runs smoothly into the other)
        }
    std::set<int> in;
    std::vector<int> todo;
    for (int t : from) if (in.insert(m.face[t]).second) todo.push_back(m.face[t]);
    while (!todo.empty()) {
        const int f = todo.back();
        todo.pop_back();
        for (const auto& [pair, way] : meet) {
            if (pair.first != f && pair.second != f) continue;
            const int o = pair.first == f ? pair.second : pair.first;
            const bool inside = way < -1e-6 || (std::fabs(way) <= 1e-6 && (bend[o] < -1e-6 || (bend[f] < -1e-6 && bend[o] < 1e-6)));
            if (inside && in.insert(o).second) todo.push_back(o);
        }
    }
    std::vector<int> out;
    for (size_t t = 0; t < m.tris.size(); t++) if (in.count(m.face[t])) out.push_back((int)t);
    return out;
}

Change remove(const Manifold& part, const Mesh& m, std::vector<char> picked, std::string& error) {
    Change all;
    const std::vector<char> asked = picked;
    // Two sides of one opening that don't touch: what is between them never meets, so the whole opening closes. False when that
    // isn't what was picked, or when it would fill most of the part (the hollow of a box is no opening).
    auto closeOpening = [&](const std::vector<int>& side, std::vector<char>& seen) {
        const std::vector<int> opening = openingOf(m, side);
        const std::set<int> mine(side.begin(), side.end());
        if (std::none_of(opening.begin(), opening.end(), [&](int t) { return asked[t] && !mine.count(t); })) return false;
        std::vector<char> with = asked;
        for (int t : opening) with[t] = 1;
        std::string bad;
        const Change c = removeOne(part, m, with, opening, false, bad);
        if (!bad.empty() || c.add.IsEmpty() || !c.cut.IsEmpty() || (c.add - part).Volume() > 0.25 * part.Volume()) return false;
        for (int t : opening) seen[t] = 1;
        all.add = all.add + c.add;
        return true;
    };
    std::vector<char> seen(m.tris.size(), 0);
    for (size_t s = 0; s < m.tris.size(); s++) {  // faces that hang together are taken in one go
        if (!picked[s] || seen[s]) continue;
        std::vector<int> gone = {(int)s};
        seen[s] = 1;
        for (size_t k = 0; k < gone.size(); k++)
            for (int o : m.beside[gone[k]]) if (o >= 0 && picked[o] && !seen[o]) { seen[o] = 1; gone.push_back(o); }
        Change c = removeOne(part, m, picked, gone, false, error);
        const std::vector<char> pickedAlone = picked;
        const std::vector<int> alone = gone;
        while (!error.empty()) {
            // A face that only touches faces that go, like the bottom of a hole, may have to go with them.
            std::map<int, bool> island;
            std::vector<char> going(m.tris.size(), 0);
            for (int t : gone) going[t] = 1;
            for (int t : gone) for (int o : m.beside[t]) if (o >= 0 && !picked[o]) island[m.face[o]] = true;
            for (size_t t = 0; t < m.tris.size(); t++)
                if (auto i = island.find(m.face[t]); i != island.end())
                    for (int o : m.beside[t]) if (o >= 0 && !going[o] && !picked[o] && m.face[o] != m.face[t]) i->second = false;
            const size_t before = gone.size();
            for (size_t t = 0; t < m.tris.size(); t++)
                if (auto i = island.find(m.face[t]); !going[t] && i != island.end() && i->second) { gone.push_back((int)t); picked[t] = seen[t] = 1; }
            if (gone.size() == before) {
                std::string again;
                c = removeOne(part, m, pickedAlone, alone, true, again);
                if (!again.empty() && !closeOpening(alone, seen)) return {};
                if (!again.empty()) c = {};
                error.clear();
                picked = pickedAlone;
                break;
            }
            for (size_t k = 0; k < gone.size(); k++)  // and picked faces on the other side of it
                for (int o : m.beside[gone[k]]) if (o >= 0 && picked[o] && !going[o]) {
                    going[o] = seen[o] = 1;
                    if (std::find(gone.begin(), gone.end(), o) == gone.end()) gone.push_back(o);
                }
            std::string again;
            c = removeOne(part, m, picked, gone, false, again);
            error = again;
        }
        all.add = all.add + c.add;
        all.cut = all.cut + c.cut;
    }
    return all;
}

}  // namespace faces
