// Saving STEP files.
//
// 1. Triangles in one plane become a facet.
// 2. Rows of narrow facets that fit a cylinder or a cone become that surface; rows of cones that fit a ball or a ring
//    become that; and rows along some other smooth line become a swept curve. What fits nothing stays flat.
// 3. Every corner is moved onto the exact surfaces that meet there (the triangles cut straight across the curves).
// 4. The edges between the surfaces are worked out: lines, circles, ellipses or smooth curves.
// When a round surface doesn't fit its corners after all, it is taken apart into its facets again. The finished body
// is read back and its volume compared, and a body that doesn't add up is written with flat pieces only.

#include "StepFile.h"
#include "StepMath.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <unordered_map>

namespace step {
namespace {

constexpr double kBend = 16.6 * kPi / 180;  // facets of a round surface turn less than this (22 or more around)
constexpr double kFlat = 0.01 * kPi / 180;  // and more than this
constexpr double kOff  = 6e-4;              // mm: a corner may miss its surfaces by this much at most

struct Surf {
    enum Kind { Plane, Cyl, Cone, Ball, Ring, Sweep, Free } kind = Plane;
    V3     o{0, 0, 0}, a{0, 0, 1};  // Plane: point, normal. Cone: tip, axis. Sweep: axis = the way it is pulled
    double r = 0, r2 = 0;           // Cone: r = half angle
    bool   out = true;              // the material is on the inside of the natural normal
    Spline s;                       // Sweep: the line, in the plane through o
    std::shared_ptr<FreeIn> free;   // Free: a free shape from an opened file
    mutable V2   last{0, 0};        // where on it the last point was: a good place to start looking for the next
    mutable bool found = false;

    // The nearest point on the surface, and the surface's own normal there.
    V3 foot(V3 p, V3& n) const {
        V3 d = p - o;
        double h = dot(d, a);
        V3 radial = d - a * h;
        double rho = length(radial);
        V3 u = rho > 1e-9 ? radial / rho : across(a);
        switch (kind) {
        case Plane: n = a; return p - a * h;
        case Cyl: n = u; return p + u * (r - rho);
        case Cone: {
            double c = std::cos(r), s1 = std::sin(r);
            n = u * c - a * s1;
            return p - n * (rho * c - h * s1);
        }
        case Ball: n = length(d) > 1e-9 ? unit(d) : a; return o + n * r;
        case Ring: {
            V3 c = o + u * r, e = p - c;
            n = length(e) > 1e-9 ? unit(e) : u;
            return c + n * r2;
        }
        case Sweep: {
            V3 q = d - a * h, slope;
            V3 f = s.at(s.nearest(q), &slope);
            n = unit(cross(slope, a));
            // past an end the line goes straight on
            f += unit(slope) * dot(q - f, unit(slope));
            return o + f + a * h;
        }
        case Free: {
            last = free->find(p, found ? &last : nullptr);
            found = true;
            V3 du, dv, f = free->at(last, &du, &dv);
            n = cross(du, dv);
            n = length(n) > 1e-12 ? unit(n) : a;
            return f;
        }
        }
        return p;
    }
    double off(V3 p) const { V3 n, f = foot(p, n); return dot(p - f, n); }  // > 0: on the side of the natural normal
    bool   round() const { return kind != Plane; }
};

// Values that are a hair away from a tidy number are that number (the triangles are stored with 7 digits).
double tidy(double v, double tol) {
    double k = std::round(v * 1000) / 1000;
    return std::fabs(v - k) <= tol ? k : v;
}
V3 tidyDir(V3 d) {
    for (int k = 0; k < 3; k++)
        if (std::fabs(d[k]) < 4e-6) d[k] = 0;
    return unit(d);
}

// The direction the vectors v spread least in (smallest eigenvector of their products), by turning (Jacobi).
struct Spread {
    double m[3][3] = {};
    void add(V3 v, double w) { for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) m[i][j] += w * v[i] * v[j]; }
    V3 least() const {
        double a[3][3], e[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        std::copy(&m[0][0], &m[0][0] + 9, &a[0][0]);
        for (int turn = 0; turn < 60; turn++) {
            int p = 0, q = 1;
            if (std::fabs(a[0][2]) > std::fabs(a[p][q])) { p = 0; q = 2; }
            if (std::fabs(a[1][2]) > std::fabs(a[p][q])) { p = 1; q = 2; }
            if (std::fabs(a[p][q]) < 1e-300) break;
            double th = 0.5 * std::atan2(2 * a[p][q], a[q][q] - a[p][p]), c = std::cos(th), s = std::sin(th);
            for (int k = 0; k < 3; k++) { double x = a[k][p], y = a[k][q]; a[k][p] = c * x - s * y; a[k][q] = s * x + c * y; }
            for (int k = 0; k < 3; k++) { double x = a[p][k], y = a[q][k]; a[p][k] = c * x - s * y; a[q][k] = s * x + c * y; }
            for (int k = 0; k < 3; k++) { double x = e[k][p], y = e[k][q]; e[k][p] = c * x - s * y; e[k][q] = s * x + c * y; }
        }
        int k = a[0][0] <= a[1][1] && a[0][0] <= a[2][2] ? 0 : a[1][1] <= a[2][2] ? 1 : 2;
        return unit({e[0][k], e[1][k], e[2][k]});
    }
};

// Circle through 2D points, least squares. False when they lie in a line.
bool fitCircle(const std::vector<V2>& p, V2& c, double& r) {
    if (p.size() < 3) return false;
    V2 mid(0.0);
    for (V2 q : p) mid += q;
    mid /= (double)p.size();
    double xx = 0, xy = 0, yy = 0, xz = 0, yz = 0, zz = 0;
    for (V2 q : p) {
        q -= mid;
        double z = dot(q, q);
        xx += q.x * q.x; xy += q.x * q.y; yy += q.y * q.y; xz += q.x * z; yz += q.y * z; zz += z;
    }
    double det = xx * yy - xy * xy;
    if (det <= 1e-12 * (xx + yy) * (xx + yy)) return false;
    V2 k((xz * yy - yz * xy) / det / 2, (yz * xx - xz * xy) / det / 2);
    r = std::sqrt(dot(k, k) + zz / p.size());
    c = mid + k;
    return true;
}

struct Facet {
    V3               n;
    double           d = 0, area = 0;
    std::vector<int> tris, verts;
    std::map<int, std::vector<std::pair<int, int>>> next;  // facets beside it, with the triangle edges they share
};

struct Curve {
    enum Kind { Line, Circle, Ellipse, Free } kind = Line;
    V3     o, a, x;  // centre, normal, the direction the angle is counted from
    double r = 0, r2 = 0;
    Spline s;
};

// One closed lump of triangles (or the wall of a hollow inside it).
class Shell {
public:
    std::vector<V3>                 P;     // corners
    std::vector<std::array<int, 3>> T;
    std::vector<int>                hint;  // surface given with the triangle, or -1
    std::vector<Surface>            given;
    bool                            flatOnly = false;
    std::vector<char>               avoid;   // triangles whose round version went wrong: 1 = they have to stay flat, 2 = on a cylinder that is cut in two halves

    bool build();
    bool dissolve(int face, V3 at);  // give up the round faces beside this place on a face

    struct Edge { int a, b; Curve c; };             // from corner a to corner b, along the curve
    struct Loop { std::vector<std::pair<int, bool>> edges; };
    struct Face { int surf; std::vector<Loop> loops; std::vector<int> tris; };
    std::vector<Surf>  surfs;
    std::vector<Face>  faces;
    std::vector<Edge>  edges;
    std::vector<V3>    Q;  // corners, on the exact surfaces
    std::vector<bool>  noRound;  // triangles whose round surface didn't work out

private:
    std::vector<std::array<int, 3>> twin;  // 3 * triangle + side across each side
    std::vector<V3>    N;
    std::vector<double> A;
    std::vector<int>   triSurf, triFace, triFacet;
    std::vector<Facet> facets;
    std::vector<int>   facetSurf;

    bool   pair();
    void   makeFacets();
    void   findRound();
    void   findSweeps();
    void   joinSame();
    bool   flood(Surf& s, const std::vector<int>& seed, std::vector<int>& in);
    // The best cylinder or cone through a facet and two beside it: only kept when it has more strips than best has
    void   tryCylinder(int f, Surf& best, std::vector<int>& strips);
    void   tryCone(int f, Surf& best, std::vector<int>& strips);
    bool   flatCone(int f, int before, int after, Surf& s, std::vector<int>& strips);
    void   findRings();
    bool   place(std::vector<char>& bad);
    bool   outline();
    bool   edgeCurve(const Surf& s, const Surf& t, const std::vector<int>& path, Curve& c);
    V3     onto(V3 p, const std::vector<int>& on) const;
    void   claim(const Surf& s, const std::vector<int>& in);
    double bend(int f, int g) const { return std::acos(std::clamp(dot(facets[f].n, facets[g].n), -1.0, 1.0)); }
    // accurate for small angles too
    double turn(V3 a, V3 b) const { return std::atan2(length(cross(a, b)), dot(a, b)); }
};

bool Shell::pair() {
    std::unordered_map<uint64_t, int> open;
    twin.assign(T.size(), {-1, -1, -1});
    for (int t = 0; t < (int)T.size(); t++)
        for (int k = 0; k < 3; k++) {
            uint64_t a = T[t][k], b = T[t][(k + 1) % 3];
            auto it = open.find(b << 32 | a);
            if (it == open.end()) {
                if (!open.emplace(a << 32 | b, 3 * t + k).second) return false;
                continue;
            }
            twin[t][k] = it->second;
            twin[it->second / 3][it->second % 3] = 3 * t + k;
            open.erase(it);
        }
    return open.empty();
}

void Shell::makeFacets() {
    facets.clear();
    triFacet.assign(T.size(), -1);
    double span = 0;
    for (V3 p : P) span = std::max({span, std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)});
    const double tol = std::max(1.5e-5, 4e-7 * span);
    std::vector<int> order;
    for (int t = 0; t < (int)T.size(); t++)
        if (triSurf[t] < 0) order.push_back(t);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return A[a] != A[b] ? A[a] > A[b] : a < b; });
    auto thin = [&](int t) {  // its direction is only rounding noise
        double l = 0;
        for (int k = 0; k < 3; k++) l = std::max(l, length(P[T[t][k]] - P[T[t][(k + 1) % 3]]));
        return 2 * A[t] < 1e-4 * l;
    };
    for (int seed : order) {
        if (triFacet[seed] >= 0) continue;
        int id = (int)facets.size();
        Facet f;
        f.n = N[seed];
        f.d = dot(f.n, P[T[seed][0]]);
        std::vector<int> todo = {seed};
        triFacet[seed] = id;
        while (!todo.empty()) {
            int t = todo.back();
            todo.pop_back();
            f.tris.push_back(t);
            f.area += A[t];
            for (int k = 0; k < 3; k++) {
                int o = twin[t][k] / 3;
                if (triSurf[o] >= 0 || triFacet[o] >= 0) continue;
                if (dot(N[o], f.n) < 0.9999 && !thin(o)) continue;
                bool in = true;
                for (int v : T[o]) in = in && std::fabs(dot(f.n, P[v]) - f.d) < tol;
                if (!in) continue;
                triFacet[o] = id;
                todo.push_back(o);
            }
        }
        for (int t : f.tris) f.verts.insert(f.verts.end(), T[t].begin(), T[t].end());
        std::sort(f.verts.begin(), f.verts.end());
        f.verts.erase(std::unique(f.verts.begin(), f.verts.end()), f.verts.end());
        if (f.verts.size() > 3) {  // the plane through all its corners
            V3 mid(0.0);
            for (int v : f.verts) mid += P[v];
            mid /= (double)f.verts.size();
            Spread s;
            for (int v : f.verts) s.add(P[v] - mid, 1);
            V3 n = s.least();
            if (dot(n, f.n) < 0) n = -n;
            if (dot(n, f.n) > 0.99999) { f.n = n; f.d = dot(n, mid); }
        }
        V3 n = tidyDir(f.n);
        double worst = 0, sum = 0;
        for (int v : f.verts) sum += dot(n, P[v]);
        double d = tidy(sum / f.verts.size(), tol);
        for (int v : f.verts) worst = std::max(worst, std::fabs(dot(n, P[v]) - d));
        if (worst < 2 * tol) { f.n = n; f.d = d; }
        facets.push_back(std::move(f));
    }
    for (int t = 0; t < (int)T.size(); t++)
        for (int k = 0; k < 3; k++) {
            int o = twin[t][k] / 3;
            if (triFacet[t] < 0 || triFacet[o] < 0 || triFacet[t] == triFacet[o]) continue;
            facets[triFacet[t]].next[triFacet[o]].push_back({T[t][k], T[t][(k + 1) % 3]});
        }
    facetSurf.assign(facets.size(), -1);
}

void Shell::claim(const Surf& s, const std::vector<int>& in) {
    int id = (int)surfs.size();
    surfs.push_back(s);
    for (int f : in) {
        facetSurf[f] = id;
        for (int t : facets[f].tris) triSurf[t] = id;
    }
}

// Grow from the seed facets to every facet beside them that is a flat strip of the same surface: it meets its
// neighbour right on the surface, and none of its corners sticks out.
bool Shell::flood(Surf& s, const std::vector<int>& seed, std::vector<int>& in) {
    in.clear();
    double size = s.kind == Surf::Cone ? 0 : s.kind == Surf::Ring ? s.r2 : s.r;
    // Around the axis, all strips are about as wide as the first three are turned. A much wider one is a real flat
    // side that happens to touch, or almost flat sides that look like a piece of an enormous cylinder.
    auto spot = [&](V3 p) { V3 x = across(s.a), y = cross(s.a, x); return std::atan2(dot(p, y), dot(p, x)); };
    double step = 0;
    for (size_t k = 1; k < seed.size(); k++) step += std::fabs(std::remainder(spot(facets[seed[k]].n) - spot(facets[seed[0]].n), 2 * kPi)) / (seed.size() - 1);
    std::set<int> seen;
    std::vector<int> todo = seed;
    bool full = true;  // the first three have to be whole strips: a wide side between two slivers is no cylinder
    auto strip = [&](int g) {
        const Facet& f = facets[g];
        if (facetSurf[g] >= 0 || noRound[f.tris[0]]) return false;
        V3 mid(0.0), n;
        double lo = 0, hi = 0, from = spot(s.out ? f.n : -f.n);
        for (int v : f.verts) {
            double h = dot(P[v] - s.o, s.a), rho = length(P[v] - s.o - s.a * h);
            double R = s.kind == Surf::Cone ? std::max(rho, 1e-3) : size;
            double tol = 6e-5 + 4e-6 * R, sag = R * (1 - std::cos(kBend / 2));
            double off = s.off(P[v]);  // a flat strip lies a little inside the round, in a hole too
            if (off > tol || off < -tol - sag) return false;
            if (rho > 1e-3) { double turned = std::remainder(spot(P[v] - s.o) - from, 2 * kPi); lo = std::min(lo, turned); hi = std::max(hi, turned); }
            mid += P[v];
        }
        if (hi - lo > 1.6 * step || (full && hi - lo < 0.6 * step)) return false;
        s.foot(mid / (double)f.verts.size(), n);
        if (!s.out) n = -n;
        return dot(n, f.n) > std::cos(kBend * 0.75);
    };
    // Strips of a cylinder meet along its axis, those of a cone along a line through its tip. (The small triangles of a
    // thread may bend evenly too, but they meet at a slant.)
    auto rises = [&](const std::vector<std::pair<int, int>>& shared) {
        if (s.kind != Surf::Cyl && s.kind != Surf::Cone) return true;
        for (auto [a, b] : shared) {
            V3 d = P[a] - P[b];
            double l = length(d);
            V3 way = s.kind == Surf::Cyl ? s.a : (length(P[a] - s.o) > length(P[b] - s.o) ? P[a] : P[b]) - s.o;
            if (length(way) > 1e-3 && length(cross(d, unit(way))) > 2e-4 + 0.002 * l) return false;
        }
        return true;
    };
    for (size_t k = 1; k < seed.size(); k++)
        if (auto it = facets[seed[0]].next.find(seed[k]); it != facets[seed[0]].next.end() && !rises(it->second)) return false;
    for (int f : seed) {
        if (!strip(f)) return false;
        seen.insert(f);
    }
    full = false;
    while (!todo.empty()) {
        int f = todo.back();
        todo.pop_back();
        in.push_back(f);
        for (auto& [g, shared] : facets[f].next) {
            if (seen.count(g) || facetSurf[g] >= 0 || bend(f, g) > kBend) continue;
            bool touch = rises(shared);
            for (auto [a, b] : shared)
                for (int v : {a, b}) {
                    double R = s.kind == Surf::Cone ? length(P[v] - s.o) : size;
                    touch = touch && std::fabs(s.off(P[v])) < 6e-5 + 4e-6 * R;
                }
            if (!touch || !strip(g)) continue;
            seen.insert(g);
            todo.push_back(g);
        }
    }
    return true;
}

void Shell::tryCylinder(int fb, Surf& best, std::vector<int>& strips) {
    const Facet& B = facets[fb];
    for (auto& [fa, sa] : B.next) {
        double b1 = turn(facets[fa].n, B.n);
        if (facetSurf[fa] >= 0 || b1 > kBend || b1 < kFlat) continue;
        for (auto& [fc, sc] : B.next) {
            if (fc <= fa || facetSurf[fc] >= 0) continue;
            double b2 = turn(B.n, facets[fc].n);
            if (b2 > kBend || b2 < kFlat || std::fabs(b1 - b2) > 0.04 * (b1 + b2) / 2 + 1e-4) continue;
            V3 d = cross(facets[fa].n, facets[fc].n);
            if (length(d) < 1e-6) continue;
            d = unit(d);
            if (std::fabs(dot(d, B.n)) > 4e-4) continue;
            V3 e = cross(d, B.n);  // along B, from A's side to C's (when it bulges outwards)
            double p = 0, q = 0;
            for (auto [x, y] : sa) p += dot(e, P[x] + P[y]) / 2 / sa.size();
            for (auto [x, y] : sc) q += dot(e, P[x] + P[y]) / 2 / sc.size();
            double w = std::fabs(q - p), half = (b1 + b2) / 4;
            if (w < 1e-4) continue;
            Surf s;
            s.kind = Surf::Cyl;
            s.a = d;
            s.r = w / 2 / std::sin(half);
            s.out = dot(e, facets[fc].n) * (q - p) > 0;
            s.o = B.n * (B.d - (s.out ? 1 : -1) * s.r * std::cos(half)) + e * ((p + q) / 2) + d * dot(d, P[B.verts[0]]);
            std::vector<int> in;
            if (!flood(s, {fb, fa, fc}, in)) continue;
            for (int round = 0; round < 2; round++) {  // sharpen it with everything that was found
                Spread sp;
                std::set<int> have(in.begin(), in.end());
                for (int f : in) sp.add(facets[f].n, std::min(facets[f].area, 10 * B.area));
                V3 axis = sp.least();
                if (dot(axis, s.a) < 0) axis = -axis;
                if (dot(axis, s.a) < 0.9999) axis = s.a;
                axis = tidyDir(axis);
                V3 x = across(axis), y = cross(axis, x);
                std::vector<V2> pts;
                for (int f : in)
                    for (auto& [g, shared] : facets[f].next)
                        if (have.count(g))
                            for (auto [i, j] : shared) for (int v : {i, j}) pts.push_back({dot(x, P[v]), dot(y, P[v])});
                V2 c;
                double r;
                if (!fitCircle(pts, c, r)) break;
                Surf better = s;
                better.a = axis;
                better.r = r;
                better.o = x * c.x + y * c.y + axis * dot(axis, s.o);
                for (int k = 0; k < 3; k++) better.o[k] = tidy(better.o[k], 2e-5 + 4e-7 * r);
                better.r = tidy(r, 2e-5 + 4e-7 * r);
                std::vector<int> more;
                if (!flood(better, {fb, fa, fc}, more) || more.size() < in.size()) break;
                s = better;
                in = more;
            }
            if (in.size() < 3) continue;
            // A few strips that go on smoothly beyond a corner that isn't on the cylinder: a piece of a free curve
            // (the outline of a letter) that is only nearly round. findSweeps takes the whole curve.
            bool part = false;
            if (in.size() < 10) {
                std::set<int> have(in.begin(), in.end());
                for (int f : in)
                    for (auto& [g, shared] : facets[f].next) {
                        if (have.count(g) || facetSurf[g] >= 0 || bend(f, g) > kBend || std::fabs(dot(facets[g].n, s.a)) > 1e-3) continue;
                        for (auto [i, j] : shared) part = part || std::fabs(s.off(P[i])) > 6e-5 + 4e-6 * s.r;
                    }
            }
            if (!part && in.size() > strips.size()) { best = s; strips = in; }
        }
    }
}

// An almost flat cone: the first narrow band of a rounded rim, where it runs into the flat top. Its strips are so nearly
// parallel that their planes don't tell where the tip is, but the flat side it touches gives the axis and its rims the rest.
bool Shell::flatCone(int fb, int fa, int fc, Surf& s, std::vector<int>& in) {
    for (auto& [ft, shared] : facets[fb].next) {
        V3 a = facets[ft].n;
        double k = dot(a, facets[fb].n);
        if (k < 0.97 || k > 0.9999999 || ft == fa || ft == fc) continue;
        std::vector<int> now = {fb, fa, fc};
        bool good = false;
        for (int round = 0; round < 2; round++) {
            // the corners at the lowest and at the highest rim
            double lo = 1e300, hi = -1e300;
            for (int f : now) for (int v : facets[f].verts) { double h = dot(P[v], a); lo = std::min(lo, h); hi = std::max(hi, h); }
            if (hi - lo < 1e-4) break;
            V3 x = across(a), y = cross(a, x);
            std::vector<V2> rim[2];
            std::set<int> seen;
            for (int f : now)
                for (int v : facets[f].verts) {
                    double h = dot(P[v], a);
                    if (!seen.insert(v).second) continue;
                    if (h - lo < 2e-5) rim[0].push_back({dot(P[v], x), dot(P[v], y)});
                    else if (hi - h < 2e-5) rim[1].push_back({dot(P[v], x), dot(P[v], y)});
                }
            V2 c0, c1;
            double r0, r1;
            if (rim[0].size() < 4 || rim[1].size() < 4 || !fitCircle(rim[0], c0, r0) || !fitCircle(rim[1], c1, r1)) break;
            double off = 0.05 + 0.01 * std::max(r0, r1);
            if (length(c0 - c1) > off || std::fabs(r0 - r1) < 1e-3) break;
            V2 c = r0 > r1 ? c0 : c1;
            for (int j = 0; j < 2; j++) {
                double sum = 0;
                for (V2 q : rim[j]) sum += length(q - c) / rim[j].size();
                (j ? r1 : r0) = sum;
            }
            double tip = lo - r0 * (hi - lo) / (r1 - r0);
            s.kind = Surf::Cone;
            s.a = r1 > r0 ? a : -a;
            s.o = x * c.x + y * c.y + a * tip;
            for (int j = 0; j < 3; j++) s.o[j] = tidy(s.o[j], 3e-5);
            s.r = std::atan2(std::fabs(r1 - r0), hi - lo);
            V3 mid(0.0), n;
            for (int v : facets[fb].verts) mid += P[v] / (double)facets[fb].verts.size();
            s.foot(mid, n);
            s.out = dot(n, facets[fb].n) > 0;
            std::vector<int> more;
            if (!flood(s, {fb, fa, fc}, more)) break;
            now = more;
            good = true;
        }
        if (good) { in = now; return in.size() >= 3; }
    }
    return false;
}

void Shell::tryCone(int fb, Surf& best, std::vector<int>& strips) {
    const Facet& B = facets[fb];
    for (auto& [fa, sa] : B.next) {
        double b1 = turn(facets[fa].n, B.n);
        if (facetSurf[fa] >= 0 || b1 > kBend || b1 < kFlat) continue;
        for (auto& [fc, sc] : B.next) {
            if (fc <= fa || facetSurf[fc] >= 0) continue;
            double b2 = turn(B.n, facets[fc].n);
            if (b2 > kBend || b2 < kFlat || std::fabs(b1 - b2) > 0.04 * (b1 + b2) / 2 + 1e-4) continue;
            Surf shallow;
            std::vector<int> wide;
            if (flatCone(fb, fa, fc, shallow, wide)) {
                if (wide.size() > strips.size()) { best = shallow; strips = wide; }
                continue;
            }
            std::vector<int> in = {fb, fa, fc};
            Surf s;
            s.kind = Surf::Cone;
            bool good = false;
            for (int round = 0; round < 3; round++) {
                V3 mean(0.0);
                double weight = 0;
                auto w = [&](int f) { return std::min(facets[f].area, 10 * B.area); };
                for (int f : in) { mean += facets[f].n * w(f); weight += w(f); }
                mean /= weight;
                V3 axis;
                if (in.size() == 3) axis = unit(cross(B.n - facets[fa].n, facets[fc].n - B.n));
                else {
                    Spread sp;
                    for (int f : in) sp.add(facets[f].n - mean, w(f));
                    axis = sp.least();
                }
                double k = dot(axis, mean);
                if (std::fabs(k) < 1e-3 || std::fabs(k) > 0.99995) break;
                axis = tidyDir(axis);
                // the tip is where all the planes meet
                linalg::mat<double, 3, 3> M(0.0);
                V3 rhs(0.0);
                for (int f : in) {
                    V3 n = facets[f].n;
                    M += linalg::outerprod(n, n) * w(f);
                    rhs += n * (facets[f].d * w(f));
                }
                if (std::fabs(linalg::determinant(M)) < 1e-14 * weight * weight * weight) break;
                V3 tip = linalg::mul(linalg::inverse(M), rhs);
                std::set<int> have(in.begin(), in.end());
                double sum = 0, count = 0;
                if (dot(P[B.verts[0]] - tip, axis) < 0) axis = -axis;
                for (int f : in)
                    for (auto& [g, shared] : facets[f].next)
                        if (have.count(g))
                            for (auto [i, j] : shared)
                                for (int v : {i, j}) {
                                    double h = dot(P[v] - tip, axis), l = length(P[v] - tip);
                                    if (l < 1e-3) continue;
                                    sum += std::atan2(length(P[v] - tip - axis * h), h) * l;
                                    count += l;
                                }
                if (count <= 0) break;
                Surf better = s;
                better.o = tip;
                better.a = axis;
                better.r = sum / count;
                double deg = better.r * 180 / kPi;
                if (std::fabs(deg - std::round(deg * 100) / 100) < 1e-4) better.r = std::round(deg * 100) / 100 * kPi / 180;
                for (int j = 0; j < 3; j++) better.o[j] = tidy(tip[j], 3e-5);
                V3 mid(0.0), nn;
                for (int v : B.verts) mid += P[v] / (double)B.verts.size();
                better.foot(mid, nn);
                better.out = dot(nn, B.n) > 0;
                std::vector<int> more;
                if (better.r < 1e-3 || better.r > 1.569 || !flood(better, {fb, fa, fc}, more) || more.size() < in.size()) break;
                s = better;
                in = more;
                good = true;
            }
            if (good && in.size() >= 3 && in.size() > strips.size()) { best = s; strips = in; }
        }
    }
}

// Bands of cones round one axis that together make a ball or a ring (a turned arc, a rounded edge of a round part).
void Shell::findRings() {
    struct Band { int surf; V2 n; double d; std::vector<int> tris; std::set<int> next; };  // its line in (distance from axis, height)
    // the pieces: connected triangles on one surface, or one flat facet
    std::vector<int> piece(T.size(), -1);
    std::vector<int> pieceSurf, pieceFacet;
    std::vector<std::vector<int>> pieceTris;
    for (int t = 0; t < (int)T.size(); t++) {
        if (piece[t] >= 0) continue;
        int id = (int)pieceSurf.size();
        pieceSurf.push_back(triSurf[t]);
        pieceFacet.push_back(triSurf[t] < 0 ? triFacet[t] : -1);
        pieceTris.emplace_back();
        std::vector<int> todo = {t};
        piece[t] = id;
        while (!todo.empty()) {
            int u = todo.back();
            todo.pop_back();
            pieceTris[id].push_back(u);
            for (int k = 0; k < 3; k++) {
                int o = twin[u][k] / 3;
                if (piece[o] >= 0 || triSurf[o] != triSurf[t] || (triSurf[t] < 0 && triFacet[o] != triFacet[t])) continue;
                piece[o] = id;
                todo.push_back(o);
            }
        }
    }
    int count = (int)pieceSurf.size();
    std::vector<std::set<int>> next(count);
    for (int t = 0; t < (int)T.size(); t++)
        for (int k = 0; k < 3; k++)
            if (int o = piece[twin[t][k] / 3]; o != piece[t]) next[piece[t]].insert(o);
    std::vector<char> used(count, 0);

    auto banded = [&](int p) {
        return !used[p] && pieceSurf[p] >= 0 && (surfs[pieceSurf[p]].kind == Surf::Cone || surfs[pieceSurf[p]].kind == Surf::Cyl) && !noRound[pieceTris[p][0]];
    };
    // The line of a piece in the half plane beside the axis (o, a): its normal and distance.
    auto line = [&](int p, V3 o, V3 a, V2& n, double& d) {
        if (pieceSurf[p] < 0) {
            const Facet& f = facets[pieceFacet[p]];
            double k = dot(f.n, a);
            if (std::fabs(k) < 0.9999999 || noRound[f.tris[0]]) return false;
            n = {0, k > 0 ? 1.0 : -1.0};
            d = (f.d - dot(f.n, o)) ;
            return true;
        }
        const Surf& s = surfs[pieceSurf[p]];
        if (s.kind != Surf::Cone && s.kind != Surf::Cyl) return false;
        double k = dot(s.a, a);
        if (std::fabs(k) < 0.9999999) return false;
        V3 off = s.o - o;
        double h = dot(off, a);
        if (length(off - a * h) > 1e-4 + 2e-6 * std::fabs(h)) return false;
        double sign = s.out ? 1 : -1;
        if (s.kind == Surf::Cyl) { n = {sign, 0}; d = sign * s.r; return true; }
        double up = k > 0 ? 1 : -1;
        n = V2(std::cos(s.r), -up * std::sin(s.r)) * sign;
        d = n.y * h;
        return true;
    };
    auto meet = [](V2 n1, double d1, V2 n2, double d2) {
        double det = n1.x * n2.y - n1.y * n2.x;
        return V2((d1 * n2.y - d2 * n1.y) / det, (n1.x * d2 - n2.x * d1) / det);
    };
    auto turn2 = [](V2 a, V2 b) { return std::atan2(a.x * b.y - a.y * b.x, a.x * b.x + a.y * b.y); };

    for (int b = 0; b < count; b++) {
        if (!banded(b)) continue;
        V3 a = surfs[pieceSurf[b]].a, o = surfs[pieceSurf[b]].o;
        V2 nb;
        double db;
        line(b, o, a, nb, db);
        bool done = false;
        for (int x : next[b]) {
            V2 nx;
            double dx;
            if (done || !banded(x) || !line(x, o, a, nx, dx)) continue;
            double t1 = turn2(nx, nb);
            if (std::fabs(t1) > kBend || std::fabs(t1) < kFlat) continue;
            for (int y : next[b]) {
                V2 ny;
                double dy;
                if (done || y == x || !(banded(y) || (pieceSurf[y] < 0 && !used[y])) || !line(y, o, a, ny, dy)) continue;
                double t2 = turn2(nb, ny);
                if (t1 * t2 <= 0 || std::fabs(t2) > kBend || std::fabs(t1 - t2) > 0.04 * std::fabs(t1) + 2e-4) continue;
                V2 p = meet(nx, dx, nb, db), q = meet(nb, db, ny, dy);
                double w = length(p - q), half = std::fabs(t1 + t2) / 4;
                if (w < 1e-4) continue;
                auto wide = [&](int z, V2 n) {  // how wide a band is, across the axis
                    double lo = 1e300, hi = -1e300;
                    for (int t : pieceTris[z]) for (int v : T[t]) {
                        double h = dot(P[v] - o, a), at = length(P[v] - o - a * h) * -n.y + h * n.x;
                        lo = std::min(lo, at); hi = std::max(hi, at);
                    }
                    return hi - lo;
                };
                if (wide(x, nx) < 0.6 * w || wide(y, ny) < 0.6 * w || wide(x, nx) > 1.6 * w || (banded(y) && wide(y, ny) > 1.6 * w)) continue;
                double r = w / 2 / std::sin(half);
                bool out = dot(q - p, ny - nx) > 0;
                V2 c = (p + q) / 2.0 - nb * ((out ? 1 : -1) * r * std::cos(half));
                std::vector<int> in;
                Surf s;
                for (int round = 0; round < 2; round++) {
                    s.out = out;
                    s.a = tidyDir(a);
                    double tol = 1e-4 + 6e-6 * (r + std::fabs(c.x));
                    if (std::fabs(c.x) < 3 * tol) { s.kind = Surf::Ball; s.o = o + a * c.y; s.r = tidy(r, 5e-5); }
                    else { s.kind = Surf::Ring; s.o = o + a * c.y; s.r = tidy(c.x, 5e-5); s.r2 = tidy(r, 5e-5); }
                    if (s.kind == Surf::Ring && s.r <= s.r2 * 1.0001) { in.clear(); break; }  // crosses itself at the axis
                    for (int k = 0; k < 3; k++) s.o[k] = tidy(s.o[k], 3e-5);
                    double sag = (std::fabs(c.x) + r) * (1 - std::cos(kBend / 2)) * 2;
                    auto fits = [&](int z) {
                        for (int t : pieceTris[z])
                            for (int v : T[t]) {
                                if (std::fabs(s.off(P[v])) > sag + tol) return false;
                            }
                        return true;
                    };
                    auto ringOn = [&](V2 z) { return std::fabs(length(z - V2(s.kind == Surf::Ball ? 0 : s.r, dot(s.o - o, a))) - r) < tol * 2; };
                    in.clear();
                    std::set<int> seen = {b};
                    std::vector<int> todo = {b};
                    std::vector<V2> rings;
                    while (!todo.empty()) {
                        int f = todo.back();
                        todo.pop_back();
                        if (!fits(f)) { if (f == b) break; continue; }
                        in.push_back(f);
                        V2 nf, ng;
                        double df, dg;
                        line(f, o, a, nf, df);
                        for (int g : next[f]) {
                            if (seen.count(g) || !(banded(g) || (pieceSurf[g] < 0 && !used[g])) || !line(g, o, a, ng, dg)) continue;
                            double tt = std::fabs(turn2(nf, ng));
                            if (tt > kBend || tt < kFlat) continue;
                            V2 z = meet(nf, df, ng, dg);
                            if (!ringOn(z) || (banded(g) && wide(g, ng) > 1.6 * w)) continue;
                            if (pieceSurf[g] < 0) {  // a flat band has to be as wide as the others are
                                double lo = 1e300, hi = 0;
                                for (int t : pieceTris[g]) for (int v : T[t]) {
                                    double rho = length(P[v] - o - a * dot(P[v] - o, a));
                                    lo = std::min(lo, rho); hi = std::max(hi, rho);
                                }
                                double wide = std::fabs(hi - lo);
                                if (s.kind == Surf::Ball && lo < 0.5 * hi) wide = 2 * hi;
                                if (std::fabs(wide - w) > 0.1 * w) continue;
                            }
                            rings.push_back(z);
                            seen.insert(g);
                            todo.push_back(g);
                        }
                    }
                    if (in.size() < 3) { in.clear(); break; }
                    V2 c2;
                    double r2;
                    if (round || !fitCircle(rings, c2, r2) || std::fabs(r2 - r) > 0.02 * r) break;
                    c = c2;
                    r = r2;
                }
                if (in.size() < 3) continue;
                int id = (int)surfs.size();
                surfs.push_back(s);
                for (int f : in) {
                    used[f] = 1;
                    for (int t : pieceTris[f]) { triSurf[t] = id; if (triFacet[t] >= 0) facetSurf[triFacet[t]] = id; }
                }
                done = true;
            }
        }
    }
}

// What is left of the narrow facets: rows with one direction in common are a curved line pulled straight.
void Shell::findSweeps() {
    const int count = (int)facets.size();
    std::vector<char> tried(count, 0);
    for (int seed = 0; seed < count; seed++) {
        if (tried[seed] || facetSurf[seed] >= 0 || noRound[facets[seed].tris[0]]) continue;
        tried[seed] = 1;
        for (auto& [g0, shared0] : facets[seed].next) {
            double b0 = bend(seed, g0);
            if (facetSurf[g0] >= 0 || b0 > kBend || b0 < kFlat) continue;
            V3 d = cross(facets[seed].n, facets[g0].n);
            if (length(d) < 1e-5) continue;
            d = unit(d);
            // the facets reached from here without leaving that direction, one entry for each plane
            std::vector<std::vector<int>> rows = {{seed}};
            std::map<int, int> rowOf = {{seed, 0}};
            std::vector<int> todo = {seed};
            std::vector<std::set<int>> beside(1);
            while (!todo.empty() && rows.size() < 20000) {
                int f = todo.back();
                todo.pop_back();
                for (auto& [g, shared] : facets[f].next) {
                    double bb = bend(f, g);
                    if (facetSurf[g] >= 0 || noRound[facets[g].tris[0]] || bb > kBend || std::fabs(dot(facets[g].n, d)) > 6e-4) continue;
                    // they have to meet along the direction, not somewhere at an end
                    bool along = false;
                    for (auto [i, j] : shared) along = along || std::fabs(dot(unit(P[i] - P[j]), d)) > 0.999;
                    if (!along) continue;
                    if (!rowOf.count(g)) {
                        int row = -1;
                        for (size_t k = 0; k < rows.size() && row < 0; k++) {
                            const Facet& h = facets[rows[k][0]];
                            if (dot(h.n, facets[g].n) > 0.9999999 && std::fabs(h.d - facets[g].d) < 5e-5) row = (int)k;
                        }
                        if (row < 0) { row = (int)rows.size(); rows.emplace_back(); beside.emplace_back(); }
                        rows[row].push_back(g);
                        rowOf[g] = row;
                        todo.push_back(g);
                    }
                    int x = rowOf[f], y = rowOf[g];
                    if (x != y) { beside[x].insert(y); beside[y].insert(x); }
                }
            }
            if (rows.size() < 5) continue;
            for (auto& [f, row] : rowOf) tried[f] = 1;
            bool chain = true;
            int first = -1;
            for (size_t k = 0; k < rows.size(); k++) {
                chain = chain && beside[k].size() <= 2;
                if (beside[k].size() == 1) first = (int)k;
            }
            if (!chain) break;
            bool closed = first < 0;
            if (closed) first = 0;
            std::vector<int> line = {first};
            std::set<int> seen = {first};
            for (bool more = true; more;) {
                more = false;
                for (int k : beside[line.back()])
                    if (seen.insert(k).second) { line.push_back(k); more = true; break; }
            }
            if (line.size() != rows.size()) break;
            V3 x = across(d), y = cross(d, x);
            auto flat = [&](V3 p) { return V2(dot(x, p), dot(y, p)); };
            auto facet = [&](size_t k) -> const Facet& { return facets[rows[line[k % line.size()]][0]]; };
            auto corner = [&](size_t k) {  // where rows k and k + 1 meet
                const Facet &f = facet(k), &g = facet(k + 1);
                V2 n1 = flat(f.n), n2 = flat(g.n);
                double det = n1.x * n2.y - n1.y * n2.x;
                if (std::fabs(det) > 1e-3) return V2((f.d * n2.y - g.d * n1.y) / det, (n1.x * g.d - n2.x * f.d) / det);
                for (int i : rows[line[k % line.size()]])  // nearly in line: use a corner they share
                    for (int j : rows[line[(k + 1) % line.size()]])
                        if (auto it = facets[i].next.find(j); it != facets[i].next.end()) return flat(P[it->second[0].first]);
                return V2(0.0);
            };
            auto end = [&](size_t k, V2 from) {  // the far end of a row
                V2 best = from;
                for (int f : rows[line[k]])
                    for (int v : facets[f].verts)
                        if (V2 q = flat(P[v]); length(q - from) > length(best - from)) best = q;
                return best;
            };
            size_t n = line.size();
            std::vector<V2> pts;  // pts[k], pts[k + 1] = the ends of row k
            if (closed) for (size_t k = 0; k <= n; k++) pts.push_back(corner(k + n - 1));
            else {
                for (size_t k = 0; k + 1 < n; k++) pts.push_back(corner(k));
                pts.insert(pts.begin(), end(0, pts[0]));
                pts.push_back(end(n - 1, pts.back()));
            }
            auto wide = [&](size_t k) { return length(pts[k + 1] - pts[k]); };
            // split where a wide flat side or a sudden change begins
            size_t from = 0;
            while (from < n) {
                size_t to = from + 1;
                while (to < n && wide(to) < 3.5 * wide(to - 1) && wide(to - 1) < 3.5 * wide(to) && !(closed && to - from >= (n + 1) / 2)) to++;
                if (to - from >= 4) {
                    Surf s;
                    s.kind = Surf::Sweep;
                    s.a = tidyDir(d);
                    std::vector<V3> p;
                    for (size_t k = from; k <= to; k++) p.push_back(x * pts[k].x + y * pts[k].y);
                    s.s.through(p);
                    double bulge = 0;  // a curve that swings far off its own points is not what was meant
                    for (size_t k = 0; k + 1 < p.size(); k++) {
                        V3 m = s.s.at((s.s.t[k] + s.s.t[k + 1]) / 2);
                        bulge = std::max(bulge, length(m - (p[k] + p[k + 1]) / 2.0) / length(p[k + 1] - p[k]));
                    }
                    V3 nn;
                    const Facet& f = facet(from);
                    s.foot(P[f.verts[0]], nn);
                    s.out = dot(nn, f.n) > 0;
                    std::vector<int> in;
                    for (size_t k = from; k < to; k++) in.insert(in.end(), rows[line[k]].begin(), rows[line[k]].end());
                    if (bulge < 0.06) claim(s, in);
                }
                from = to;
            }
            break;
        }
    }
}

// Two finds of the same surface are one surface.
void Shell::joinSame() {
    std::vector<int> as(surfs.size());
    std::iota(as.begin(), as.end(), 0);
    for (size_t i = 0; i < surfs.size(); i++)
        for (size_t j = 0; j < i; j++) {
            const Surf &a = surfs[i], &b = surfs[j];
            if (as[j] != (int)j || a.kind != b.kind || a.out != b.out || a.kind == Surf::Plane || a.kind == Surf::Sweep || a.kind == Surf::Free) continue;
            V3 off = a.o - b.o;
            bool same = std::fabs(a.r - b.r) < 1e-4 && std::fabs(a.r2 - b.r2) < 1e-4;
            if (a.kind != Surf::Ball) same = same && std::fabs(dot(a.a, b.a)) > 1 - 1e-10 && (a.kind != Surf::Cone || dot(a.a, b.a) > 0);
            if (a.kind == Surf::Cyl) off -= b.a * dot(off, b.a);
            if (same && length(off) < 2e-4) { as[i] = (int)j; break; }
        }
    for (int& s : triSurf) if (s >= 0) s = as[s];
}

// The nearest place that lies on all of these surfaces. Where they only just touch (a flat side running into a
// rounding) the place along them is left alone.
V3 Shell::onto(V3 p, const std::vector<int>& on) const {
    if (on.size() == 1) { V3 n; return surfs[on[0]].foot(p, n); }
    // Free shapes that touch along their rims are almost parallel there, and planes along them would cross far away: start on the rim
    int free = 0;
    for (int s : on) free += surfs[s].kind == Surf::Free;
    for (int k = 0; free > 1 && k < 3; k++)
        for (int s : on) if (V3 n; surfs[s].kind == Surf::Free) p = surfs[s].foot(p, n);
    double before = 1e300;
    for (int step = 0; step < 60; step++) {
        linalg::mat<double, 3, 3> M(0.0);
        V3 rhs(0.0);
        double worst = 0;
        bool rim = false;
        for (int s : on) {
            V3 n, f = surfs[s].foot(p, n);
            double off = dot(p - f, n);
            worst = std::max(worst, std::fabs(off));
            M += linalg::outerprod(n, n);
            rhs -= n * off;
            // Beside the rim of a free shape: back to the rim. Two that touch along theirs meet only there.
            V3 beside = p - f - n * off;
            if (double far = length(beside); surfs[s].kind == Surf::Free && far > 1e-9) {
                M += linalg::outerprod(beside, beside) / (far * far);
                rhs -= beside;
                worst = std::max(worst, far);
                rim = true;
            }
        }
        if (worst < 1e-10 || (rim && step > 3 && worst > 0.5 * before)) break;  // (two rims a hair apart: don't slide along looking for a better place)
        before = worst;
        for (int k = 0; k < 3; k++) M[k][k] += 1e-4;
        V3 move = linalg::mul(linalg::inverse(M), rhs);
        p += move;
        if (length(move) < 1e-11) break;
    }
    return p;
}

bool Shell::place(std::vector<char>& bad) {
    std::vector<std::vector<int>> on(P.size());
    for (size_t t = 0; t < T.size(); t++)
        for (int v : T[t])
            if (std::find(on[v].begin(), on[v].end(), triSurf[t]) == on[v].end()) on[v].push_back(triSurf[t]);
    Q = P;
    bool ok = true;
    for (size_t v = 0; v < P.size(); v++) {
        bool round = false;
        for (int s : on[v]) round = round || surfs[s].round();
        if (on[v].size() == 1 && !round) continue;
        // A pulled curve goes right through the corners it was made from, and ends there: a corner that lies on
        // everything already stays, or it would slide along to where two almost parallel surfaces really cross.
        bool pulled = false;
        double off = 0;
        for (int s : on[v]) { pulled = pulled || surfs[s].kind == Surf::Sweep; off = std::max(off, std::fabs(surfs[s].off(P[v]))); }
        if (pulled && off < 1.5e-4) continue;
        V3 q = onto(P[v], on[v]);
        double worst = 0, moved = length(q - P[v]), may = 1e-3;
        for (int s : on[v]) {
            worst = std::max(worst, std::fabs(surfs[s].off(q)));
            const Surf& f = surfs[s];
            // how far a flat strip lies inside the round surface, and more where it is met at a slant
            if (f.kind == Surf::Free) may = std::max({may, 0.2, f.r});
            else if (f.round()) may = std::max(may, 0.2 * (f.kind == Surf::Cone ? length(P[v] - f.o) * std::sin(f.r) : f.kind == Surf::Ring ? f.r + f.r2 : f.kind == Surf::Sweep ? f.s.t.back() : f.r));
        }
        if (!round) {  // flat pieces only: corners stay (planes from the triangles meet there already)
            if (worst < 1e-5 && moved < 1e-4) Q[v] = q;
            continue;
        }
        if (worst > kOff || moved > may) {
            for (int s : on[v]) if (surfs[s].round()) { bad[s] = 1; ok = false; }
            continue;
        }
        Q[v] = q;
    }
    return ok;
}

bool Shell::edgeCurve(const Surf& s, const Surf& t, const std::vector<int>& path, Curve& c) {
    std::vector<int> on = {0, 1};
    // the points along it: the corners and what lies halfway, moved onto both surfaces
    Shell two;
    two.surfs = {s, t};
    std::vector<V3> p;
    bool touch = true;  // one surface runs smoothly into the other: only the corners say where, not the surfaces
    for (size_t k = 0; k + 1 < path.size(); k++) {
        V3 n1, n2;
        s.foot(Q[path[k]], n1);
        t.foot(Q[path[k]], n2);
        touch = touch && length(cross(n1, n2)) < 0.05;
    }
    for (size_t k = 0; k < path.size(); k++) {
        if (k && !touch) p.push_back(two.onto((Q[path[k - 1]] + Q[path[k]]) / 2.0, on));
        p.push_back(touch || k == 0 || k + 1 == path.size() ? Q[path[k]] : two.onto(Q[path[k]], on));
    }
    bool closed = path.front() == path.back();
    double size = 0;
    for (V3 q : p) size = std::max(size, length(q - p[0]));
    const double tol = 1.5e-4 + 1e-6 * size;
    auto turned = [](const Surf& f) { return f.kind == Surf::Cyl || f.kind == Surf::Cone || f.kind == Surf::Ring || f.kind == Surf::Ball; };
    bool arc = false;  // a flat face square to the axis of a round one can only meet it in a circle
    for (const Surf* f : {&s, &t}) {
        const Surf* g = f == &s ? &t : &s;
        arc = arc || (turned(*f) && (g->kind == Surf::Plane || g->kind != Surf::Ball) && std::fabs(dot(f->a, g->a)) > 0.9999999 && std::fabs(dot(p.back() - p[0], f->a)) < tol &&
                      !(f->kind == Surf::Cyl && g->kind == Surf::Cyl) && g->kind != Surf::Sweep && g->kind != Surf::Free);
    }
    if (!closed && !arc) {
        V3 d = unit(p.back() - p[0]);
        double worst = 0;
        for (V3 q : p) worst = std::max(worst, length(q - p[0] - d * dot(q - p[0], d)));
        if (worst < tol || size < 1e-3) { c.kind = Curve::Line; c.o = p[0]; c.a = d; return true; }
    }
    auto circle = [&](V3 o, V3 a) {
        double r = 0;
        for (V3 q : p) {
            if (std::fabs(dot(q - o, a)) > tol) return false;
            r += length(q - o) / p.size();
        }
        for (V3 q : p) if (std::fabs(length(q - o) - r) > tol) return false;
        for (const Surf* f : {&s, &t}) if (f->kind == Surf::Cyl && std::fabs(f->r - r) < tol) r = f->r;
        c.kind = Curve::Circle;
        c.o = o;
        c.r = tidy(r, 2e-5);
        c.x = unit(p[0] - o - a * dot(p[0] - o, a));
        c.a = dot(cross(c.x, p[1] - o), a) > 0 ? a : -a;
        return true;
    };
    for (const Surf* f : {&s, &t}) {
        const Surf* g = f == &s ? &t : &s;
        if (f->kind == Surf::Plane && g->kind == Surf::Ball && circle(g->o - f->a * dot(g->o - f->o, f->a), f->a)) return true;
        if (f->kind == Surf::Cyl || f->kind == Surf::Cone || f->kind == Surf::Ring || f->kind == Surf::Ball) {
            V3 a = f->kind == Surf::Ball ? (g->kind == Surf::Ball ? unit(g->o - f->o) : g->a) : f->a;
            if (length(a) > 0.5 && circle(f->o + a * dot(p[0] - f->o, a), a)) return true;
        }
    }
    {  // any circle through them
        size_t n = p.size(), i = closed ? (n - 1) / 3 : (n - 1) / 2, j = closed ? 2 * (n - 1) / 3 : n - 1;
        V3 a = cross(p[i] - p[0], p[j] - p[0]);
        if (length(a) > 1e-9) {
            a = unit(a);
            for (const Surf* f : {&s, &t}) if (f->kind == Surf::Plane && std::fabs(dot(a, f->a)) > 0.999) a = f->a;
            V3 x = across(a), y = cross(a, x);
            std::vector<V2> q;
            for (V3 u : p) q.push_back({dot(u - p[0], x), dot(u - p[0], y)});
            V2 o;
            double r;
            if (fitCircle(q, o, r) && r < 1e5 && circle(p[0] + x * o.x + y * o.y, a)) return true;
        }
    }
    for (const Surf* f : {&s, &t}) {
        const Surf* g = f == &s ? &t : &s;
        double k = std::fabs(dot(f->a, g->a));
        if (f->kind != Surf::Plane || g->kind != Surf::Cyl || k < 0.02) continue;
        c.kind = Curve::Ellipse;
        c.o = g->o + g->a * (dot(f->o - g->o, f->a) / dot(g->a, f->a));
        c.a = f->a;
        c.x = unit(g->a - f->a * dot(g->a, f->a));
        c.r = g->r / k;
        c.r2 = g->r;
        auto angle = [&](V3 q) { V3 y = cross(c.a, c.x); return std::atan2(dot(q - c.o, y) / c.r2, dot(q - c.o, c.x) / c.r); };
        double step = std::remainder(angle(p[1]) - angle(p[0]), 2 * kPi);
        if (step < 0) c.a = -c.a;
        return true;
    }
    // Some other curve: a smooth line through the points, with more of them until it stays on both surfaces
    c.kind = Curve::Free;
    auto slope = [&](V3 q, V3 towards) {
        auto look = [&](V3 at) {
            V3 n1, n2;
            s.foot(at, n1);
            t.foot(at, n2);
            V3 d = cross(n1, n2);
            if (length(d) < 0.05) return V3(0.0);
            return dot(d, towards) < 0 ? unit(-d) : unit(d);
        };
        V3 a = look(q), b = look(q + towards * 0.02);  // at a corner of a free shape the first may be the other side's
        return length(a - b) < 0.05 || length(b) < 0.5 ? a : b;
    };
    for (int round = 0; round < 5; round++) {
        std::vector<V3> clean;
        for (V3 q : p) if (clean.empty() || length(q - clean.back()) > 1e-6) clean.push_back(q);
        if (clean.size() < 2) return false;
        if (!closed && clean.size() == 2) { c.kind = Curve::Line; c.o = clean[0]; c.a = unit(clean[1] - clean[0]); return true; }
        p = clean;
        V3 a = slope(p[0], p[1] - p[0]), b = slope(p.back(), p[p.size() - 2] - p.back()) * -1.0;
        c.s.through(p, a, b);
        double worst = 0;
        std::vector<V3> more = {p[0]};
        for (size_t k = 0; k + 1 < p.size(); k++) {
            V3 q = c.s.at((c.s.t[k] + c.s.t[k + 1]) / 2), z = two.onto(q, on);
            worst = std::max(worst, length(q - z));
            more.push_back(z);
            more.push_back(p[k + 1]);
        }
        if (touch || worst < 5e-5 || more.size() > 2500) break;
        p = more;
    }
    return true;
}

bool Shell::outline() {
    faces.clear();
    edges.clear();
    triFace.assign(T.size(), -1);
    for (int t = 0; t < (int)T.size(); t++) {
        if (triFace[t] >= 0) continue;
        int id = (int)faces.size();
        faces.push_back({triSurf[t], {}, {}});
        std::vector<int> todo = {t};
        triFace[t] = id;
        while (!todo.empty()) {
            int u = todo.back();
            todo.pop_back();
            faces[id].tris.push_back(u);
            for (int k = 0; k < 3; k++) {
                int o = twin[u][k] / 3;
                if (triFace[o] >= 0 || triSurf[o] != triSurf[t]) continue;
                triFace[o] = id;
                todo.push_back(o);
            }
        }
    }
    auto from = [&](int h) { return T[h / 3][h % 3]; };
    auto to = [&](int h) { return T[h / 3][(h % 3 + 1) % 3]; };
    auto across2 = [&](int h) { return twin[h / 3][h % 3]; };
    auto border = [&](int h) { return triFace[h / 3] != triFace[across2(h) / 3]; };
    // a corner where an edge has to end: anything but two border edges between the same two faces
    std::vector<int> count(P.size(), 0);
    std::vector<std::pair<int, int>> sides(P.size(), {-1, -1});
    std::vector<char> node(P.size(), 0);
    for (int h = 0; h < 3 * (int)T.size(); h++) {
        if (!border(h) || h > across2(h)) continue;
        std::pair<int, int> f = std::minmax(triFace[h / 3], triFace[across2(h) / 3]);
        for (int v : {from(h), to(h)}) {
            if (count[v]++ == 0) sides[v] = f;
            else if (sides[v] != f) node[v] = 1;
        }
    }
    for (size_t v = 0; v < P.size(); v++) if (count[v] && count[v] != 2) node[v] = 1;
    {   // and where the line has a corner: no smooth curve goes through that
        std::vector<int> into(P.size(), -1), away(P.size(), -1);
        for (int h = 0; h < 3 * (int)T.size(); h++) {
            if (!border(h)) continue;
            if (triFace[h / 3] < triFace[across2(h) / 3]) { away[from(h)] = to(h); into[to(h)] = from(h); }
        }
        for (size_t v = 0; v < P.size(); v++)
            if (count[v] == 2 && !node[v] && into[v] >= 0 && away[v] >= 0) {
                V3 a = Q[v] - Q[into[v]], b = Q[away[v]] - Q[v];
                if (length(a) > 1e-3 && length(b) > 1e-3 && turn(a, b) > 25 * kPi / 180) node[v] = 1;
            }
    }

    // A free shape that comes round to itself is cut open where it does, as every program expects: put corners there.
    std::vector<char> onSeam(P.size(), 0);
    for (int h = 0; h < 3 * (int)T.size(); h++) {
        const Surf& s = surfs[triSurf[h / 3]];
        if (!border(h) || s.kind != Surf::Free) continue;
        for (int k = 0; k < 2; k++) {
            if (s.free->period[k] <= 0) continue;
            V2 uv = s.free->find(Q[from(h)], nullptr);
            double d = std::fabs(std::remainder(uv[k] - s.free->lo[k], s.free->period[k]));  // to the cut, either way round
            if (d < 1e-5 * s.free->period[k]) { node[from(h)] = 1; onSeam[from(h)] |= (char)(1 << k); }
        }
    }
    std::vector<int> edgeOf(3 * T.size(), -1);
    std::vector<char> seen(3 * T.size(), 0);
    for (int h0 = 0; h0 < 3 * (int)T.size(); h0++) {
        if (seen[h0] || !border(h0)) continue;
        std::vector<int> ring;
        for (int h = h0; !seen[h];) {
            seen[h] = 1;
            ring.push_back(h);
            int g = h / 3 * 3 + (h % 3 + 1) % 3;
            while (!border(g)) { g = across2(g); g = g / 3 * 3 + (g % 3 + 1) % 3; }
            h = g;
        }
        // start at an end of an edge; a ring without any starts at its lowest corner (the same seen from both sides)
        size_t start = 0;
        bool any = false;
        for (size_t k = 0; k < ring.size() && !any; k++) if (node[from(ring[k])]) { start = k; any = true; }
        if (!any) for (size_t k = 0; k < ring.size(); k++) if (from(ring[k]) < from(ring[start])) start = k;
        std::rotate(ring.begin(), ring.begin() + start, ring.end());
        Loop loop;
        for (size_t k = 0; k < ring.size();) {
            size_t e = k + 1;
            while (e < ring.size() && !node[from(ring[e])]) e++;
            int other = across2(ring[k]);
            if (edgeOf[other] >= 0) loop.edges.push_back({edgeOf[other], false});
            else {
                Edge edge;
                std::vector<int> path;
                for (size_t j = k; j < e; j++) path.push_back(from(ring[j]));
                path.push_back(to(ring[e - 1]));
                edge.a = path.front();
                edge.b = path.back();
                if (!edgeCurve(surfs[triSurf[ring[k] / 3]], surfs[triSurf[other / 3]], path, edge.c)) return false;
                for (size_t j = k; j < e; j++) edgeOf[ring[j]] = (int)edges.size();
                loop.edges.push_back({(int)edges.size(), true});
                edges.push_back(edge);
            }
            k = e;
        }
        faces[triFace[h0 / 3]].loops.push_back(loop);
    }
    for (Face& f : faces) {
        const Surf& s = surfs[f.surf];
        if (s.kind != Surf::Free || f.loops.size() < 2) continue;
        for (int k = 0; k < 2; k++) {
            if (s.free->period[k] <= 0) continue;
            struct End { size_t loop, at; int v; };
            std::vector<End> ends;  // the first corner on the cut in each rim
            for (size_t l = 0; l < f.loops.size(); l++)
                for (size_t e = 0; e < f.loops[l].edges.size(); e++) {
                    auto [id, fwd] = f.loops[l].edges[e];
                    int v = fwd ? edges[id].a : edges[id].b;
                    if (onSeam[v] & (1 << k)) { ends.push_back({l, e, v}); break; }
                }
            if (ends.size() != 2) continue;
            V2 a = s.free->find(Q[ends[0].v], nullptr), b = s.free->find(Q[ends[1].v], nullptr);
            a[k] = b[k] = s.free->lo[k];
            std::vector<V3> p;
            for (int i = 0; i <= 64; i++) p.push_back(i == 0 ? Q[ends[0].v] : i == 64 ? Q[ends[1].v] : s.free->at(a + (b - a) * (i / 64.0)));
            Edge cut;
            cut.a = ends[0].v;
            cut.b = ends[1].v;
            cut.c.kind = Curve::Free;
            cut.c.s.through(p);
            double bent = 0;
            for (V3 q : p) bent = std::max(bent, length(cross(q - p[0], unit(p.back() - p[0]))));
            if (bent < 1e-5) cut.c.kind = Curve::Line;
            int id = (int)edges.size();
            edges.push_back(cut);
            auto &A = f.loops[ends[0].loop].edges, &B = f.loops[ends[1].loop].edges;
            std::rotate(A.begin(), A.begin() + ends[0].at, A.end());
            std::rotate(B.begin(), B.begin() + ends[1].at, B.end());
            A.push_back({id, true});
            A.insert(A.end(), B.begin(), B.end());
            A.push_back({id, false});
            f.loops.erase(f.loops.begin() + ends[1].loop);
            break;
        }
    }
    return true;
}

bool Shell::build() {
    if (!pair()) return false;
    N.resize(T.size());
    A.resize(T.size());
    for (size_t t = 0; t < T.size(); t++) {
        V3 c = cross(P[T[t][1]] - P[T[t][0]], P[T[t][2]] - P[T[t][0]]);
        A[t] = length(c) / 2;
        N[t] = unit(c);
    }
    noRound.assign(T.size(), flatOnly);
    for (size_t t = 0; t < avoid.size(); t++) if (avoid[t] == 1) noRound[t] = true;
    for (int round = 0; round < 12; round++) {
        surfs.clear();
        triSurf.assign(T.size(), -1);
        // surfaces that came with the triangles (an opened STEP file)
        std::map<std::pair<int, bool>, int> known;
        std::map<int, std::shared_ptr<FreeIn>> shapes;
        for (size_t t = 0; t < T.size(); t++) {
            if (noRound[t] || hint.empty() || hint[t] < 0) continue;
            const Surface& g = given[hint[t]];
            if (g.type <= Surface::Plane) continue;
            Surf s;
            s.kind = g.type == Surface::Cylinder ? Surf::Cyl : g.type == Surface::Cone ? Surf::Cone : g.type == Surface::Sphere ? Surf::Ball : Surf::Ring;
            s.o = {g.at[0], g.at[1], g.at[2]};
            s.a = {g.axis[0], g.axis[1], g.axis[2]};
            s.r = g.r;
            s.r2 = g.r2;
            if (g.type == Surface::Free) {
                auto [f, first] = shapes.insert({hint[t], nullptr});
                if (first) { f->second = std::make_shared<FreeIn>(); if (!f->second->unpack(g.shape)) f->second = nullptr; }
                if (!f->second) continue;
                s.kind = Surf::Free;
                s.free = f->second;
            }
            V3 n;
            s.foot((P[T[t][0]] + P[T[t][1]] + P[T[t][2]]) / 3.0, n);
            double side = dot(n, N[t]);
            if (std::fabs(side) < 0.5) continue;  // a sliver, or not on it after all
            s.out = side > 0;
            auto [it, fresh] = known.insert({{hint[t], s.out}, (int)surfs.size()});
            if (fresh) surfs.push_back(s);
            triSurf[t] = it->second;
        }
        // a sliver doesn't know which way it faces: it goes with a triangle beside it on the same surface
        for (bool more = !known.empty(); more;) {
            more = false;
            for (size_t t = 0; t < T.size(); t++) {
                if (triSurf[t] >= 0 || noRound[t] || hint[t] < 0) continue;
                for (int k = 0; k < 3 && triSurf[t] < 0; k++) {
                    int o = twin[t][k] / 3;
                    if (triSurf[o] >= 0 && hint[o] == hint[t]) { triSurf[t] = triSurf[o]; more = true; }
                }
            }
        }
        for (size_t t = 0; !known.empty() && t < T.size(); t++) {  // a stray one that faces the other way than all round it
            int a = twin[t][0] / 3, b = twin[t][1] / 3, c = twin[t][2] / 3;
            if (triSurf[t] < 0 || triSurf[a] < 0 || triSurf[a] == triSurf[t] || hint[a] != hint[t]) continue;
            int same = (triSurf[b] == triSurf[a]) + (triSurf[c] == triSurf[a]);
            if (same == 2 || (same == 1 && triSurf[b] != triSurf[t] && triSurf[c] != triSurf[t])) triSurf[t] = triSurf[a];
        }
        makeFacets();
        if (!flatOnly && facets.size() < 150000) {
            for (int f = 0; f < (int)facets.size(); f++) {
                if (facetSurf[f] >= 0 || noRound[facets[f].tris[0]]) continue;
                Surf best;
                std::vector<int> strips;
                // The rounded rim of a disc is little cylinders one way and long cones the other: the longer row is meant
                int beside = 0;  // a strip has one like it on each side (more when it is cut up), not a whole ring of them
                for (auto& [g, shared] : facets[f].next) beside += facetSurf[g] < 0 && bend(f, g) < kBend;
                if (beside > 12) continue;
                tryCylinder(f, best, strips);
                tryCone(f, best, strips);
                if (!strips.empty()) claim(best, strips);
            }
            findRings();
            findSweeps();
            joinSame();
            std::map<int, int> other;  // the second half of a cylinder
            for (size_t t = 0; t < avoid.size(); t++) {
                if (avoid[t] != 2 || triSurf[t] < 0 || surfs[triSurf[t]].kind != Surf::Cyl) continue;
                const V3 a = surfs[triSurf[t]].a;
                if (dot(N[t], cross(a, across(a))) >= 0) continue;
                auto [it, fresh] = other.insert({triSurf[t], (int)surfs.size()});
                if (fresh) surfs.push_back(Surf(surfs[triSurf[t]]));
                triSurf[t] = it->second;
            }
        }
        for (size_t f = 0; f < facets.size(); f++) {
            if (facetSurf[f] >= 0) continue;
            Surf s;
            s.a = facets[f].n;
            s.o = s.a * facets[f].d;
            for (int t : facets[f].tris) triSurf[t] = (int)surfs.size();
            surfs.push_back(s);
        }
        std::vector<char> bad(surfs.size(), 0);
        if (place(bad)) {
            if (!outline()) return false;
            bool whole = false;  // a free shape that closes on itself has no edge to write it with
            for (Face& f : faces) if (f.loops.empty() && surfs[f.surf].kind != Surf::Ball && surfs[f.surf].kind != Surf::Ring) { bad[f.surf] = 1; whole = true; }
            if (!whole) return true;
        }
        for (size_t t = 0; t < T.size(); t++) if (bad[triSurf[t]]) noRound[t] = true;
    }
    if (flatOnly) return outline();
    return false;
}

bool Shell::dissolve(int face, V3 at) {
    avoid.resize(T.size(), 0);
    // how close the edges of the face come to the place, by the face on the other side
    std::map<int, double> near;
    double best = 1e300;
    auto add = [&](int f, double d) { auto [it, fresh] = near.insert({f, d}); if (!fresh) it->second = std::min(it->second, d); };
    for (int t : faces[face].tris)
        for (int k = 0; k < 3; k++) {
            int o = triFace[twin[t][k] / 3];
            if (o == face) continue;
            V3 a = Q[T[t][k]], b = Q[T[t][(k + 1) % 3]], d = b - a;
            double l2 = dot(d, d), s = l2 > 0 ? std::clamp(dot(at - a, d) / l2, 0.0, 1.0) : 0;
            double off = length(at - a - d * s);
            add(o, off);
            best = std::min(best, off);
        }
    std::vector<int> give;
    if (surfs[faces[face].surf].round()) give.push_back(face);
    for (int round = 0; round < 2 && give.empty(); round++)  // nothing round close by: then all round it
        for (auto [f, off] : near) if (surfs[faces[f].surf].round() && (round || off < 2 * best + 0.1)) give.push_back(f);
    bool any = false;
    for (int f : give) {
        // What is left of a rod between the turns of a thread winds round and round: programs lose their way on it, but not on
        // half turns of it
        bool winds = false, whole = true;
        for (auto& l : faces[f].loops) for (auto [e, fwd] : l.edges) winds = winds || edges[e].c.kind == Curve::Free;
        for (int t : faces[f].tris) whole = whole && !avoid[t];
        const char how = surfs[faces[f].surf].kind == Surf::Cyl && winds && whole ? 2 : 1;
        for (int t : faces[f].tris) { any = any || avoid[t] != how; avoid[t] = how; }
    }
    return any;
}

// ---------------------------------------------------------------------------------------------------
// The text of the file
// ---------------------------------------------------------------------------------------------------
class Text {
public:
    std::string out;
    int         last = 0;

    int add(const std::string& s) {
        out += "#" + std::to_string(++last) + "=" + s + ";\n";
        return last;
    }
    static std::string num(double v) {
        if (std::fabs(v) < 1e-12) return "0.";
        char b[40];
        std::snprintf(b, sizeof b, "%.12G", v);
        std::string s = b;
        for (char& c : s) if (c == ',') c = '.';  // a system that writes decimals with a comma
        size_t e = s.find('E');
        if (s.find('.') == std::string::npos) s.insert(e == std::string::npos ? s.size() : e, ".");
        return s;
    }
    static std::string ref(int id) { return "#" + std::to_string(id); }
    static std::string refs(const std::vector<int>& ids) {
        std::string s = "(";
        for (size_t k = 0; k < ids.size(); k++) s += (k ? "," : "") + ref(ids[k]);
        return s + ")";
    }
    static std::string text(const std::string& u) {  // UTF-8 to the way STEP spells letters outside ASCII
        std::string s = "'";
        for (size_t i = 0; i < u.size();) {
            unsigned char c = u[i];
            uint32_t code = c;
            size_t n = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : c >> 3 == 30 ? 4 : 1;
            if (n > 1 && i + n <= u.size()) {
                code = c & (0xff >> (n + 1));
                for (size_t k = 1; k < n; k++) code = code << 6 | (u[i + k] & 0x3f);
            } else if (n > 1) n = 1;
            i += n;
            char b[24];
            if (code == '\'') s += "''";
            else if (code == '\\') s += "\\\\";
            else if (code >= 32 && code < 127) s += (char)code;
            else if (code < 32) s += ' ';
            else {
                std::snprintf(b, sizeof b, code > 0xffff ? "\\X4\\%08X\\X0\\" : "\\X2\\%04X\\X0\\", (unsigned)code);
                s += b;
            }
        }
        return s + "'";
    }
    int point(V3 p) { return add("CARTESIAN_POINT('',(" + num(p.x) + "," + num(p.y) + "," + num(p.z) + "))"); }
    int direction(V3 p) { return add("DIRECTION('',(" + num(p.x) + "," + num(p.y) + "," + num(p.z) + "))"); }
    int axes(V3 o, V3 z, V3 x) {
        int p = point(o), a = direction(z), b = direction(unit(x - z * dot(x, z)));
        return add("AXIS2_PLACEMENT_3D(''," + ref(p) + "," + ref(a) + "," + ref(b) + ")");
    }
    int spline(const Spline& s, V3 shift, bool closed) {
        std::vector<int> poles;
        for (V3 p : s.poles()) poles.push_back(point(p + shift));
        std::string mult, knots;
        for (size_t k = 0; k < s.t.size(); k++) {
            bool end = k == 0 || k + 1 == s.t.size();
            mult += (k ? "," : "") + std::string(end ? "4" : "1");
            knots += (k ? "," : "") + num(s.t[k]);
        }
        return add("B_SPLINE_CURVE_WITH_KNOTS('',3," + refs(poles) + ",.UNSPECIFIED.," + (closed ? ".T." : ".F.") + ",.F.,(" + mult + "),(" + knots +
                   "),.UNSPECIFIED.)");
    }
    int surface(const Surf& s, V3 inside) {  // inside: a corner of the face, to put a cone's circle somewhere useful
        switch (s.kind) {
        case Surf::Plane: return add("PLANE(''," + ref(axes(s.o, s.a, across(s.a))) + ")");
        case Surf::Cyl: return add("CYLINDRICAL_SURFACE(''," + ref(axes(s.o, s.a, across(s.a))) + "," + num(s.r) + ")");
        case Surf::Cone: {
            double h = std::max(1e-3, dot(inside - s.o, s.a));
            return add("CONICAL_SURFACE(''," + ref(axes(s.o + s.a * h, s.a, across(s.a))) + "," + num(h * std::tan(s.r)) + "," + num(s.r) + ")");
        }
        case Surf::Ball: return add("SPHERICAL_SURFACE(''," + ref(axes(s.o, s.a, across(s.a))) + "," + num(s.r) + ")");
        case Surf::Ring: return add("TOROIDAL_SURFACE(''," + ref(axes(s.o, s.a, across(s.a))) + "," + num(s.r) + "," + num(s.r2) + ")");
        case Surf::Sweep: {
            int line = spline(s.s, s.o + s.a * dot(inside - s.o, s.a), false), d = direction(s.a), v = add("VECTOR(''," + ref(d) + ",1.)");
            return add("SURFACE_OF_LINEAR_EXTRUSION(''," + ref(line) + "," + ref(v) + ")");
        }
        case Surf::Free: {
            const FreeIn& f = *s.free;
            std::string net = "(", weights = "(";
            size_t rows = f.p.size() / f.nvp;
            for (size_t i = 0; i < rows; i++) {
                std::vector<int> row;
                std::string w = "(";
                for (int j = 0; j < f.nvp; j++) {
                    row.push_back(point(f.p[i * f.nvp + j]));
                    if (!f.w.empty()) w += (j ? "," : "") + num(f.w[i * f.nvp + j]);
                }
                net += (i ? "," : "") + refs(row);
                weights += (i ? "," : "") + w + ")";
            }
            std::string mult, at;
            for (const Knots* k : {&f.ku, &f.kv}) {
                std::string m = "(", v = "(";
                for (size_t i = 0, j; i < k->k.size(); i = j) {
                    for (j = i + 1; j < k->k.size() && k->k[j] == k->k[i]; j++) {}
                    m += (i ? "," : "") + std::to_string(j - i);
                    v += (i ? "," : "") + num(k->k[i]);
                }
                mult += m + "),";
                at += v + "),";
            }
            std::string base = std::to_string(f.ku.deg) + "," + std::to_string(f.kv.deg) + "," + net + "),.UNSPECIFIED.,.F.,.F.,.F.", kn = mult + at + ".UNSPECIFIED.";
            if (f.w.empty()) return add("B_SPLINE_SURFACE_WITH_KNOTS(''," + base + "," + kn + ")");
            return add("(BOUNDED_SURFACE()B_SPLINE_SURFACE(" + base + ")B_SPLINE_SURFACE_WITH_KNOTS(" + kn + ")GEOMETRIC_REPRESENTATION_ITEM()RATIONAL_B_SPLINE_SURFACE(" + weights +
                       "))REPRESENTATION_ITEM('')SURFACE())");
        }
        }
        return 0;
    }
    int curve(const Curve& c, V3 a, V3 b, bool closed) {
        switch (c.kind) {
        case Curve::Line: {
            int p = point(a), d = direction(unit(b - a)), v = add("VECTOR(''," + ref(d) + ",1.)");
            return add("LINE(''," + ref(p) + "," + ref(v) + ")");
        }
        case Curve::Circle: return add("CIRCLE(''," + ref(axes(c.o, c.a, c.x)) + "," + num(c.r) + ")");
        case Curve::Ellipse: return add("ELLIPSE(''," + ref(axes(c.o, c.a, c.x)) + "," + num(c.r) + "," + num(c.r2) + ")");
        case Curve::Free: return spline(c.s, V3(0.0), closed);
        }
        return 0;
    }
};

double shellVolume(const std::vector<V3>& P, const std::vector<std::array<int, 3>>& T) {
    double v = 0;
    for (auto& t : T) v += dot(P[t[0]] - P[T[0][0]], cross(P[t[1]] - P[T[0][0]], P[t[2]] - P[T[0][0]])) / 6;
    return v;
}

int writeShell(Text& w, const Shell& s, WriteReport& rep, std::vector<int>& allFaces) {
    std::map<int, int> vertex;
    auto corner = [&](int v) {
        int& id = vertex[v];
        if (!id) id = w.add("VERTEX_POINT(''," + Text::ref(w.point(s.Q[v])) + ")");
        return id;
    };
    std::vector<int> edgeId;
    for (const Shell::Edge& e : s.edges) {
        int a = corner(e.a), b = corner(e.b), c = w.curve(e.c, s.Q[e.a], s.Q[e.b], e.a == e.b);
        edgeId.push_back(w.add("EDGE_CURVE(''," + Text::ref(a) + "," + Text::ref(b) + "," + Text::ref(c) + ",.T.)"));
    }
    std::vector<int> faceIds;
    auto face = [&](const std::vector<int>& bounds, int surf, bool out) {
        faceIds.push_back(w.add("ADVANCED_FACE(''," + Text::refs(bounds) + "," + Text::ref(surf) + "," + (out ? ".T.)" : ".F.)")));
    };
    for (const Shell::Face& f : s.faces) {
        const Surf& on = s.surfs[f.surf];
        if (on.kind == Surf::Plane) rep.planes++;
        else if (on.kind == Surf::Sweep || on.kind == Surf::Free) rep.curved++;
        else rep.round++;
        V3 some = s.Q[s.T[f.tris[0]][0]];
        double far = 0;
        for (int t : f.tris) for (int v : s.T[t]) if (double h = std::fabs(dot(s.Q[v] - on.o, on.a)); h > far) { far = h; some = s.Q[v]; }
        if (f.loops.empty()) {
            // a whole ball or ring has no edges: cut it in two halves, which every program understands
            V3 x = across(on.a);
            int surf = w.surface(on, some);
            auto ring = [&](double r) {
                int v = w.add("VERTEX_POINT(''," + Text::ref(w.point(on.o + x * r)) + ")");
                int c = w.add("CIRCLE(''," + Text::ref(w.axes(on.o, on.a, x)) + "," + Text::num(r) + ")");
                return w.add("EDGE_CURVE(''," + Text::ref(v) + "," + Text::ref(v) + "," + Text::ref(c) + ",.T.)");
            };
            auto bound = [&](int e, bool forward) {
                int o = w.add("ORIENTED_EDGE('',*,*," + Text::ref(e) + (forward ? ",.T.)" : ",.F.)"));
                return w.add("FACE_BOUND(''," + Text::ref(w.add("EDGE_LOOP('',(" + Text::ref(o) + "))")) + ",.T.)");
            };
            int outer = ring(on.kind == Surf::Ball ? on.r : on.r + on.r2), inner = on.kind == Surf::Ring ? ring(on.r - on.r2) : 0;
            for (bool top : {true, false}) {
                std::vector<int> b = {bound(outer, top == on.out)};
                if (inner) b.push_back(bound(inner, top != on.out));
                face(b, surf, on.out);
            }
            rep.round++;
            continue;
        }
        size_t outer = 0;
        if (on.kind == Surf::Plane && f.loops.size() > 1) {  // the outer loop is the longest way round
            double best = -1;
            for (size_t k = 0; k < f.loops.size(); k++) {
                V3 lo(1e300), hi(-1e300);
                for (auto [e, fwd] : f.loops[k].edges) {
                    const Shell::Edge& ed = s.edges[e];
                    for (int j = 0; j <= 8; j++) {
                        V3 q = ed.c.kind == Curve::Circle ? ed.c.o + (ed.c.x * std::cos(j * kPi / 4) + cross(ed.c.a, ed.c.x) * std::sin(j * kPi / 4)) * ed.c.r
                               : ed.c.kind == Curve::Free ? ed.c.s.at(ed.c.s.t.back() * j / 8) : j % 2 ? s.Q[ed.a] : s.Q[ed.b];
                        if (ed.c.kind == Curve::Circle && ed.a != ed.b) q = j % 2 ? s.Q[ed.a] : s.Q[ed.b];
                        if (ed.c.kind == Curve::Ellipse) q = ed.c.o + (ed.c.x * ed.c.r * std::cos(j * kPi / 4) + cross(ed.c.a, ed.c.x) * ed.c.r2 * std::sin(j * kPi / 4));
                        lo = linalg::min(lo, q);
                        hi = linalg::max(hi, q);
                    }
                }
                if (double d = length(hi - lo); d > best) { best = d; outer = k; }
            }
        }
        std::vector<int> bounds;
        for (size_t k = 0; k < f.loops.size(); k++) {
            size_t j = k == 0 ? outer : k <= outer ? k - 1 : k;
            std::vector<int> oe;
            for (auto [e, fwd] : f.loops[j].edges) oe.push_back(w.add("ORIENTED_EDGE('',*,*," + Text::ref(edgeId[e]) + (fwd ? ",.T.)" : ",.F.)")));
            int l = w.add("EDGE_LOOP(''," + Text::refs(oe) + ")");
            bounds.push_back(w.add((k == 0 && on.kind == Surf::Plane ? "FACE_OUTER_BOUND(''," : "FACE_BOUND(''," ) + Text::ref(l) + ",.T.)"));
        }
        if (on.kind == Surf::Cone) {  // a pointed cone names its tip
            bool tip = false;
            for (int t : f.tris) for (int v : s.T[t]) tip = tip || length(s.Q[v] - on.o) < 1e-3;
            bool onEdge = false;
            for (auto& l : f.loops) for (auto [e, fwd] : l.edges) onEdge = onEdge || length(s.Q[s.edges[e].a] - on.o) < 1e-3 || length(s.Q[s.edges[e].b] - on.o) < 1e-3;
            if (tip && !onEdge) {
                int v = w.add("VERTEX_POINT(''," + Text::ref(w.point(on.o)) + ")");
                bounds.push_back(w.add("FACE_BOUND(''," + Text::ref(w.add("VERTEX_LOOP(''," + Text::ref(v) + ")")) + ",.T.)"));
            }
        }
        face(bounds, w.surface(on, some), on.out);
    }
    allFaces.insert(allFaces.end(), faceIds.begin(), faceIds.end());
    return w.add("CLOSED_SHELL(''," + Text::refs(faceIds) + ")");
}

struct Units { int context, product; };

Units heading(Text& w, const std::string& name) {
    int app = w.add("APPLICATION_CONTEXT('core data for automotive mechanical design processes')");
    w.add("APPLICATION_PROTOCOL_DEFINITION('international standard','automotive_design',2000," + Text::ref(app) + ")");
    int pc = w.add("PRODUCT_CONTEXT(''," + Text::ref(app) + ",'mechanical')");
    int p = w.add("PRODUCT(" + Text::text(name) + "," + Text::text(name) + ",'',(" + Text::ref(pc) + "))");
    w.add("PRODUCT_RELATED_PRODUCT_CATEGORY('part',$,(" + Text::ref(p) + "))");
    int f = w.add("PRODUCT_DEFINITION_FORMATION('',''," + Text::ref(p) + ")");
    int dc = w.add("PRODUCT_DEFINITION_CONTEXT('part definition'," + Text::ref(app) + ",'design')");
    int d = w.add("PRODUCT_DEFINITION('design',''," + Text::ref(f) + "," + Text::ref(dc) + ")");
    int shape = w.add("PRODUCT_DEFINITION_SHAPE('',''," + Text::ref(d) + ")");
    int mm = w.add("(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.))");
    int rad = w.add("(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.))");
    int sr = w.add("(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT())");
    int u = w.add("UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.E-04)," + Text::ref(mm) + ",'distance_accuracy_value','')");
    int c = w.add("(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((" + Text::ref(u) + "))GLOBAL_UNIT_ASSIGNED_CONTEXT((" +
                  Text::ref(mm) + "," + Text::ref(rad) + "," + Text::ref(sr) + "))REPRESENTATION_CONTEXT('',''))");
    return {c, shape};
}

std::string wrap(const std::string& name, const std::string& data) {
    return "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION((''),'2;1');\nFILE_NAME(" + Text::text(name) +
           ",'',(''),(''),'ParametricCAD','ParametricCAD','');\nFILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'));\nENDSEC;\nDATA;\n" + data +
           "ENDSEC;\nEND-ISO-10303-21;\n";
}

struct Coloured {
    int              solid;
    Color            colour;
    std::vector<int> faces;
};

void finish(Text& w, const Units& u, const std::string& name, std::vector<int> items, const std::vector<Coloured>& colours) {
    items.insert(items.begin(), w.axes({0, 0, 0}, {0, 0, 1}, {1, 0, 0}));
    int rep = w.add("ADVANCED_BREP_SHAPE_REPRESENTATION(" + Text::text(name) + "," + Text::refs(items) + "," + Text::ref(u.context) + ")");
    w.add("SHAPE_DEFINITION_REPRESENTATION(" + Text::ref(u.product) + "," + Text::ref(rep) + ")");
    // The colour goes on the body and on each of its faces, and has a name: programs differ in where they look for it.
    std::vector<int> styled;
    std::map<std::string, int> styles;
    for (const Coloured& body : colours) {
        const Color c = body.colour;
        if (!c.a) continue;
        char code[24];
        std::snprintf(code, sizeof code, "Colour %02X%02X%02X", c.r, c.g, c.b);
        int& style = styles[code];
        if (!style) {
            const std::string name = Text::text(code);
            int rgb = w.add("COLOUR_RGB(" + name + "," + Text::num(c.r / 255.0) + "," + Text::num(c.g / 255.0) + "," + Text::num(c.b / 255.0) + ")");
            int a = w.add("FILL_AREA_STYLE_COLOUR(" + name + "," + Text::ref(rgb) + ")"), b = w.add("FILL_AREA_STYLE(" + name + ",(" + Text::ref(a) + "))");
            int d = w.add("SURFACE_STYLE_FILL_AREA(" + Text::ref(b) + ")"), e = w.add("SURFACE_SIDE_STYLE('',(" + Text::ref(d) + "))");
            int f = w.add("SURFACE_STYLE_USAGE(.BOTH.," + Text::ref(e) + ")");
            style = w.add("PRESENTATION_STYLE_ASSIGNMENT((" + Text::ref(f) + "))");
        }
        styled.push_back(w.add("STYLED_ITEM('',(" + Text::ref(style) + ")," + Text::ref(body.solid) + ")"));
        for (int face : body.faces) styled.push_back(w.add("STYLED_ITEM('',(" + Text::ref(style) + ")," + Text::ref(face) + ")"));
    }
    if (!styled.empty())
        w.add("MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION(''," + Text::refs(styled) + "," + Text::ref(u.context) + ")");
}

// Corners closer together than this, and triangles thinner, only make trouble: join them. (The mesh stays closed: an
// edge is pulled together when the only triangles that touch both its ends are the two beside it.)
void joinClose(std::vector<V3>& P, std::vector<std::array<int, 3>>& T, std::vector<int>& hint, double near) {
    for (int round = 0; round < 20; round++) {
        std::vector<std::vector<int>> use(P.size());
        for (int t = 0; t < (int)T.size(); t++) for (int v : T[t]) use[v].push_back(t);
        std::vector<char> gone(T.size(), 0), fresh(P.size(), 0);
        bool any = false;
        for (int t = 0; t < (int)T.size(); t++)
            for (int k = 0; k < 3 && !gone[t]; k++) {
                int a = T[t][k], b = T[t][(k + 1) % 3];
                if (fresh[a] || fresh[b] || length(P[a] - P[b]) > near) continue;
                std::set<int> na, both;
                for (int u : use[a]) for (int v : T[u]) na.insert(v);
                for (int u : use[b]) for (int v : T[u]) if (v != a && v != b && na.count(v)) both.insert(v);
                if (both.size() != 2) continue;
                // keep the corner that more surfaces meet at (its place matters more)
                if (use[b].size() > use[a].size()) std::swap(a, b);
                for (int u : use[b]) {
                    bool dead = false;
                    for (int v : T[u]) dead = dead || v == a;
                    if (dead) gone[u] = 1;
                    else for (int& v : T[u]) if (v == b) v = a;
                }
                for (int v : na) fresh[v] = 1;
                for (int u : use[b]) for (int v : T[u]) fresh[v] = 1;
                fresh[a] = fresh[b] = 1;
                any = true;
            }
        if (!any) return;
        size_t n = 0;
        for (size_t t = 0; t < T.size(); t++)
            if (!gone[t]) { T[n] = T[t]; if (!hint.empty()) hint[n] = hint[t]; n++; }
        T.resize(n);
        if (!hint.empty()) hint.resize(n);
    }
}

}  // namespace

double volume(const Solid& s) {
    double v = 0;
    auto p = [&](uint32_t i) { return V3(s.verts[3 * i], s.verts[3 * i + 1], s.verts[3 * i + 2]); };
    if (s.tris.empty()) return 0;
    V3 o = p(s.tris[0]);
    for (size_t t = 0; t + 2 < s.tris.size(); t += 3) v += dot(p(s.tris[t]) - o, cross(p(s.tris[t + 1]) - o, p(s.tris[t + 2]) - o)) / 6;
    return v;
}

std::string write(const std::vector<Solid>& bodies, const std::string& name, WriteReport& report, std::string& error) {
    report = {};
    Text w;
    Units units = heading(w, name);
    std::vector<int> items;
    std::vector<Coloured> colours;
    for (const Solid& body : bodies) {
        // the separate lumps: outer walls first, then the hollows inside them
        size_t nv = body.verts.size() / 3, nt = body.tris.size() / 3;
        std::vector<V3> P(nv);
        for (size_t i = 0; i < nv; i++) P[i] = {body.verts[3 * i], body.verts[3 * i + 1], body.verts[3 * i + 2]};
        std::vector<std::array<int, 3>> T(nt);
        for (size_t t = 0; t < nt; t++) T[t] = {(int)body.tris[3 * t], (int)body.tris[3 * t + 1], (int)body.tris[3 * t + 2]};
        std::vector<int> hint = body.triSurface;
        joinClose(P, T, hint, 2e-4);
        nt = T.size();
        std::vector<int> up(nv);
        std::iota(up.begin(), up.end(), 0);
        std::function<int(int)> top = [&](int v) { while (up[v] != v) v = up[v] = up[up[v]]; return v; };
        for (auto& t : T) { up[top(t[1])] = top(t[0]); up[top(t[2])] = top(t[0]); }
        std::map<int, std::vector<int>> lumps;
        for (size_t t = 0; t < nt; t++) lumps[top(T[t][0])].push_back((int)t);
        struct Lump { Shell s; double vol; V3 lo, hi; std::vector<int> holes; };
        std::vector<Lump> list;
        for (auto& [root, tris] : lumps) {
            Lump l;
            std::map<int, int> number;
            for (int t : tris) {
                std::array<int, 3> n;
                for (int k = 0; k < 3; k++) {
                    auto [it, fresh] = number.insert({T[t][k], (int)l.s.P.size()});
                    if (fresh) l.s.P.push_back(P[T[t][k]]);
                    n[k] = it->second;
                }
                l.s.T.push_back(n);
                if (!hint.empty()) l.s.hint.push_back(hint[t]);
            }
            l.s.given = body.surfaces;
            l.vol = shellVolume(l.s.P, l.s.T);
            l.lo = V3(1e300);
            l.hi = V3(-1e300);
            for (V3 p : l.s.P) { l.lo = linalg::min(l.lo, p); l.hi = linalg::max(l.hi, p); }
            if (std::fabs(l.vol) > 1e-6) list.push_back(std::move(l));
        }
        for (size_t h = 0; h < list.size(); h++) {
            if (list[h].vol > 0) continue;
            int best = -1;
            V3 p = list[h].s.P[0];
            for (size_t o = 0; o < list.size(); o++) {
                if (list[o].vol <= 0 || (best >= 0 && list[o].vol > list[best].vol)) continue;
                if (p.x < list[o].lo.x || p.y < list[o].lo.y || p.z < list[o].lo.z || p.x > list[o].hi.x || p.y > list[o].hi.y || p.z > list[o].hi.z) continue;
                double turns = 0;  // how much of the view from p the lump covers: all of it when p is inside
                for (auto& t : list[o].s.T) {
                    V3 a = list[o].s.P[t[0]] - p, b = list[o].s.P[t[1]] - p, c = list[o].s.P[t[2]] - p;
                    double la = length(a), lb = length(b), lc = length(c);
                    turns += std::atan2(dot(a, cross(b, c)), la * lb * lc + dot(a, b) * lc + dot(b, c) * la + dot(c, a) * lb);
                }
                if (turns > kPi) best = (int)o;
            }
            if (best >= 0) list[best].holes.push_back((int)h);
        }
        bool rough = false;
        for (Lump& l : list) {
            if (l.vol <= 0) continue;
            double want = l.vol;
            for (int h : l.holes) want += list[h].vol;
            // Round first. It is read back, and where that shows a face that went wrong, the round pieces there are given
            // up and it is tried again. If that doesn't help either, the whole body is written flat.
            constexpr int kLast = 12;
            for (int attempt = 0; attempt <= kLast; attempt++) {
                std::vector<Shell*> shells = {&l.s};
                for (int h : l.holes) shells.push_back(&list[h].s);
                bool ok = true;
                for (Shell* s : shells) { s->flatOnly = attempt == kLast; ok = ok && s->build(); }
                if (!ok && attempt < kLast) { attempt = kLast - 1; continue; }
                if (!ok) { error = "The body \"" + body.name + "\" is not a closed solid"; return ""; }
                size_t count = 0;
                bool rounds = false;
                for (Shell* s : shells) { count += s->faces.size(); for (auto& f : s->faces) rounds = rounds || s->surfs[f.surf].round(); }
                if (report.planes + report.round + report.curved + count > (size_t)kMaxFaces) {
                    if (attempt == kLast || !rounds) {
                        error = "\"" + body.name + "\" is made of too many small flat pieces for a STEP file (over " + std::to_string(kMaxFaces) +
                                "). Save it as STL or 3MF instead.";
                        return "";
                    }
                }
                std::vector<int> faceIds;
                auto put = [&](Text& to, WriteReport& rep) {
                    std::vector<int> ids;
                    faceIds.clear();
                    for (Shell* s : shells) ids.push_back(writeShell(to, *s, rep, faceIds));
                    if (ids.size() == 1) return to.add("MANIFOLD_SOLID_BREP(" + Text::text(body.name) + "," + Text::ref(ids[0]) + ")");
                    std::vector<int> voids;
                    for (size_t k = 1; k < ids.size(); k++) voids.push_back(to.add("ORIENTED_CLOSED_SHELL('',*," + Text::ref(ids[k]) + ",.T.)"));
                    return to.add("BREP_WITH_VOIDS(" + Text::text(body.name) + "," + Text::ref(ids[0]) + "," + Text::refs(voids) + ")");
                };
                if (rounds && attempt < kLast) {  // read it back: is it still the same size?
                    Text probe;
                    WriteReport none;
                    Units u = heading(probe, "check");
                    finish(probe, u, "check", {put(probe, none)}, {});
                    std::vector<Solid> back;
                    ReadReport rr;
                    std::string why;
                    double got = 0;
                    if (read(wrap("check", probe.out), back, rr, why, true)) for (const Solid& s : back) got += volume(s);
                    double area = 0;
                    for (Shell* s : shells) for (auto& t : s->T) area += length(cross(s->P[t[1]] - s->P[t[0]], s->P[t[2]] - s->P[t[0]])) / 2;
                    // round surfaces hold a little more (or, in holes, less) than the flat strips did
                    if (std::fabs(got - want) > 0.012 * want + 0.004 * area) {
                        bool less = false;
                        for (const ReadReport::BadFace& b : rr.badFaces) {
                            size_t n = b.number;
                            for (Shell* s : shells) {
                                if (n < s->faces.size()) { less = s->dissolve((int)n, {b.at[0], b.at[1], b.at[2]}) || less; break; }
                                n -= s->faces.size();
                            }
                        }
                        if (!less) attempt = kLast - 1;
                        continue;
                    }
                }
                rough = rough || attempt == kLast;
                items.push_back(put(w, report));
                colours.push_back({items.back(), body.color, faceIds});
                report.solids++;
                for (Shell* s : shells) {  // flat pieces that bend only a little into the next one stand in for a curve
                    std::set<int> bent;
                    std::map<int, std::vector<int>> facesOf;
                    for (size_t f = 0; f < s->faces.size(); f++)
                        if (s->surfs[s->faces[f].surf].kind == Surf::Plane)
                            for (auto& lp : s->faces[f].loops) for (auto [e, fwd] : lp.edges) facesOf[e].push_back((int)f);
                    for (auto& [e, fs] : facesOf)
                        if (fs.size() == 2) {
                            double c = dot(s->surfs[s->faces[fs[0]].surf].a, s->surfs[s->faces[fs[1]].surf].a);
                            if (c > std::cos(kBend) && c < 0.9999999) bent.insert(fs.begin(), fs.end());
                        }
                    report.facets += (int)bent.size();
                }
                break;
            }
        }
        if (rough) report.roughBodies++;
    }
    if (items.empty()) { error = "There is nothing solid to save"; return ""; }
    finish(w, units, name, items, colours);
    return wrap(name, w.out);
}

std::vector<double> packSurfaces(const std::vector<Surface>& s) {
    std::vector<double> v;
    for (const Surface& f : s) {
        v.insert(v.end(), {(double)f.type, f.at[0], f.at[1], f.at[2], f.axis[0], f.axis[1], f.axis[2], f.r, f.r2, (double)f.shape.size()});
        v.insert(v.end(), f.shape.begin(), f.shape.end());
    }
    return v;
}

std::vector<Surface> unpackSurfaces(const std::vector<double>& v) {
    std::vector<Surface> s;
    for (size_t i = 0; i + 10 <= v.size();) {
        const double* p = &v[i];
        Surface f;
        f.type = p[0] >= 0 && p[0] <= Surface::Free ? (int)p[0] : 0;
        for (int j = 0; j < 3; j++) { f.at[j] = p[1 + j]; f.axis[j] = p[4 + j]; }
        f.r = p[7];
        f.r2 = p[8];
        size_t n = p[9] > 0 && p[9] < 1e9 ? (size_t)p[9] : 0;
        i += 10;
        if (i + n > v.size()) break;  // damaged
        f.shape.assign(v.begin() + i, v.begin() + i + n);
        i += n;
        s.push_back(std::move(f));
    }
    return s;
}

bool isStepName(const std::string& path) {
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    return e == "step" || e == "stp" || e == "p21";
}

}  // namespace step
