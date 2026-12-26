// Straight flat sides and fewer triangles for a mesh from a file (see MeshRepair.h).
#include "FaceRefs.h"
#include "MeshRepair.h"

#include <manifold/common.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <queue>

namespace {

using manifold::vec3;
using Tri = std::array<uint32_t, 3>;

struct Work {
    std::vector<vec3> P;
    std::vector<Tri>  T;
    double            size = 0;

    explicit Work(const ImportedMesh& m) {
        vec3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
        P.resize(m.verts.size() / 3);
        for (size_t v = 0; v < P.size(); v++) {
            P[v] = {m.verts[3 * v], m.verts[3 * v + 1], m.verts[3 * v + 2]};
            for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], P[v][k]); hi[k] = std::max(hi[k], P[v][k]); }
        }
        T.resize(m.tris.size() / 3);
        for (size_t t = 0; t < T.size(); t++) T[t] = {m.tris[3 * t], m.tris[3 * t + 1], m.tris[3 * t + 2]};
        if (!P.empty()) size = linalg::length(hi - lo);
    }
    vec3 cross(const Tri& t) const { return linalg::cross(P[t[1]] - P[t[0]], P[t[2]] - P[t[0]]); }
};

vec3 unit(vec3 v) { const double l = linalg::length(v); return l > 0 ? v / l : vec3(0, 0, 0); }

// A sum of squared distances to planes: x'Ax + 2b'x + c
struct Quadric {
    double a[6] = {0, 0, 0, 0, 0, 0}, b[3] = {0, 0, 0}, c = 0;  // a: xx xy xz yy yz zz
    double planes = 0;
    void plane(vec3 n, double d) {  // n.x + d = 0
        a[0] += n.x * n.x; a[1] += n.x * n.y; a[2] += n.x * n.z; a[3] += n.y * n.y; a[4] += n.y * n.z; a[5] += n.z * n.z;
        for (int k = 0; k < 3; k++) b[k] += n[k] * d;
        c += d * d;
        planes++;
    }
    void add(const Quadric& q) {
        for (int k = 0; k < 6; k++) a[k] += q.a[k];
        for (int k = 0; k < 3; k++) b[k] += q.b[k];
        c += q.c;
        planes += q.planes;
    }
    double at(vec3 p) const {
        return std::max(0.0, a[0] * p.x * p.x + a[3] * p.y * p.y + a[5] * p.z * p.z + 2 * (a[1] * p.x * p.y + a[2] * p.x * p.z + a[4] * p.y * p.z) +
                                 2 * (b[0] * p.x + b[1] * p.y + b[2] * p.z) + c);
    }
    // The place nearest to all of them that is also not far from `from` (in a flat part any place would do)
    vec3 best(vec3 from) const {
        const double hold = 1e-3 * (a[0] + a[3] + a[5]) + 1e-12;
        const double m[6] = {a[0] + hold, a[1], a[2], a[3] + hold, a[4], a[5] + hold};
        const double r[3] = {hold * from.x - b[0], hold * from.y - b[1], hold * from.z - b[2]};
        const double c0 = m[3] * m[5] - m[4] * m[4], c1 = m[2] * m[4] - m[1] * m[5], c2 = m[1] * m[4] - m[2] * m[3];
        const double det = m[0] * c0 + m[1] * c1 + m[2] * c2;
        if (std::fabs(det) < 1e-300) return from;
        return {(c0 * r[0] + c1 * r[1] + c2 * r[2]) / det, (c1 * r[0] + (m[0] * m[5] - m[2] * m[2]) * r[1] + (m[1] * m[2] - m[0] * m[4]) * r[2]) / det,
                (c2 * r[0] + (m[1] * m[2] - m[0] * m[4]) * r[1] + (m[0] * m[3] - m[1] * m[1]) * r[2]) / det};
    }
};

}  // namespace

bool straightenMesh(ImportedMesh& mesh, double mm) {
    Work m(mesh);
    if (m.T.empty()) return false;
    const double near = std::clamp(2e-5 * m.size, 1e-4 / mm, 4e-3 / mm);
    const size_t count = m.T.size();
    const std::vector<std::array<int, 3>> beside = refs::besides(refs::edgeUses(mesh.tris, m.P.size()), count);
    std::vector<vec3> normal(count);
    std::vector<double> area(count);
    for (size_t t = 0; t < count; t++) { const vec3 c = m.cross(m.T[t]); area[t] = linalg::length(c) / 2; normal[t] = unit(c); }
    std::vector<int> order(count);
    for (size_t t = 0; t < count; t++) order[t] = (int)t;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return area[a] != area[b] ? area[a] > area[b] : a < b; });

    struct Plane { vec3 n; double d; };
    std::vector<Plane> planes;
    std::vector<std::vector<int>> on(m.P.size());  // the planes each corner is on
    std::vector<int> face(count, -1);
    for (int s : order) {
        if (face[s] >= 0 || area[s] < near * near) continue;
        const int id = (int)planes.size();
        std::vector<int> in = {s};
        std::vector<int> mine = {s};
        face[s] = id;
        vec3 n = normal[s];
        const vec3 at = m.P[m.T[s][0]];
        vec3 sum = normal[s] * area[s];
        for (size_t k = 0; k < in.size(); k++)
            for (int o : beside[in[k]]) {
                if (o < 0 || face[o] >= 0) continue;
                bool flat = true;  // a thin triangle points anywhere: then only its corners count
                double longest = 0;
                for (int c = 0; c < 3; c++) {
                    flat = flat && std::fabs(linalg::dot(m.P[m.T[o][c]] - at, n)) < 2 * near;
                    longest = std::max(longest, linalg::length(m.P[m.T[o][c]] - m.P[m.T[o][(c + 1) % 3]]));
                }
                if (!flat) continue;
                const double thick = longest > 0 ? 2 * area[o] / longest : 0;
                if (thick > 8 * near && linalg::dot(normal[o], n) < std::max(0.9999, 1 - 8 * near * near / (thick * thick))) continue;
                face[o] = id;
                in.push_back(o);
                sum += normal[o] * area[o];
                n = unit(sum);
            }
        planes.push_back({n, 0});
        if (in.size() < 2) continue;  // one triangle is always flat: it follows its corners
        std::vector<uint32_t> corners;
        for (int t : in) corners.insert(corners.end(), m.T[t].begin(), m.T[t].end());
        std::sort(corners.begin(), corners.end());
        corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
        // The plane through the middle of the corners that leans as they do, or right along an axis when that fits too
        vec3 mid{0, 0, 0};
        for (uint32_t v : corners) mid += m.P[v] / (double)corners.size();
        auto worst = [&](vec3 way, double& d) {
            double lo = 1e30, hi = -1e30;
            for (uint32_t v : corners) { const double x = linalg::dot(m.P[v] - mid, way); lo = std::min(lo, x); hi = std::max(hi, x); }
            d = -(linalg::dot(mid, way) + (lo + hi) / 2);
            return (hi - lo) / 2;
        };
        {   // least squares: turn n by the lean that is left, twice
            for (int round = 0; round < 2; round++) {
                const vec3 x = unit(linalg::cross(std::fabs(n.x) < 0.7 ? vec3(1, 0, 0) : vec3(0, 1, 0), n)), y = linalg::cross(n, x);
                double xx = 0, xy = 0, yy = 0, xz = 0, yz = 0;
                for (uint32_t v : corners) {
                    const vec3 q = m.P[v] - mid;
                    const double a = linalg::dot(q, x), b = linalg::dot(q, y), c = linalg::dot(q, n);
                    xx += a * a; xy += a * b; yy += b * b; xz += a * c; yz += b * c;
                }
                const double det = xx * yy - xy * xy;
                if (det < 1e-9 * (xx + yy) * (xx + yy)) break;  // all in a row
                n = unit(n - x * ((xz * yy - yz * xy) / det) - y * ((yz * xx - xz * xy) / det));
            }
        }
        double d = 0;
        double off = worst(n, d);
        for (int k = 0; k < 3; k++) {
            if (std::fabs(n[k]) < 0.99995) continue;
            vec3 axis{0, 0, 0};
            axis[k] = n[k] < 0 ? -1 : 1;
            double there = 0;
            const double o = worst(axis, there);
            if (o > std::max(near / 2, 1.5 * off)) continue;
            n = axis;
            off = o;
            const double round = std::round(there * mm * 1000) / 1000 / mm;  // 7.99996 is 8
            d = std::fabs(round - there) < near / 4 ? round : there;
        }
        if (off > 2 * near) continue;
        planes.back() = {n, d};
        for (uint32_t v : corners) on[v].push_back(id);
    }

    // Every corner to the nearest place that is on all its planes
    std::vector<vec3> to = m.P;
    bool any = false;
    for (size_t v = 0; v < to.size(); v++) {
        if (on[v].empty()) continue;
        double off = 0;
        for (int p : on[v]) off = std::max(off, std::fabs(linalg::dot(planes[p].n, m.P[v]) + planes[p].d));
        if (off < 1e-9) continue;
        vec3 x = m.P[v];
        // one plane after the other, and only as far as it is a new direction (planes that lean a hair can't be trusted for where they meet)
        std::vector<vec3> done;
        std::vector<int> by = on[v];
        std::sort(by.begin(), by.end());  // (the plane found first has the biggest triangle)
        for (int p : by) {
            vec3 way = planes[p].n;
            for (vec3 q : done) way = way - q * linalg::dot(way, q);
            const double l = linalg::length(way);
            if (l < 0.03 || done.size() == 3) continue;
            way = way / l;
            x = x - way * ((linalg::dot(planes[p].n, x) + planes[p].d) / l);
            done.push_back(way);
        }
        if (linalg::length(x - m.P[v]) > 6 * near) continue;
        to[v] = x;
        any = true;
    }
    if (!any) return false;
    // A triangle that would be turned over keeps its corners where they were
    for (bool again = true; again;) {
        again = false;
        for (size_t t = 0; t < count; t++) {
            if (area[t] < near * near) continue;
            const Tri& c = m.T[t];
            if (linalg::dot(linalg::cross(to[c[1]] - to[c[0]], to[c[2]] - to[c[0]]), normal[t]) > 0) continue;
            for (uint32_t v : c) if (linalg::length(to[v] - m.P[v]) > 0) { to[v] = m.P[v]; again = true; }
        }
    }
    bool moved = false;
    for (size_t v = 0; v < to.size(); v++)
        for (int k = 0; k < 3; k++) {
            const float x = (float)to[v][k];
            moved = moved || x != mesh.verts[3 * v + k];
            mesh.verts[3 * v + k] = x;
        }
    return moved;
}

void reduceMesh(ImportedMesh& mesh, double far) {
    if (far <= 0 || mesh.tris.size() < 36) return;
    Work m(mesh);
    const size_t corners = m.P.size(), count = m.T.size();
    std::vector<Quadric> q(corners);
    std::vector<std::vector<uint32_t>> at(corners);  // the triangles at each corner
    std::vector<char> gone(count, 0), dead(corners, 0);
    for (size_t t = 0; t < count; t++) {
        const vec3 n = unit(m.cross(m.T[t]));
        const double d = -linalg::dot(n, m.P[m.T[t][0]]);
        for (uint32_t v : m.T[t]) { at[v].push_back((uint32_t)t); q[v].plane(n, d); }
    }
    struct Step { double cost; uint32_t a, b, when; };
    auto later = [](const Step& x, const Step& y) { return x.cost != y.cost ? x.cost > y.cost : x.a != y.a ? x.a > y.a : x.b > y.b; };
    std::vector<uint32_t> when(corners, 0);
    std::priority_queue<Step, std::vector<Step>, decltype(later)> todo(later);
    // far / 2 off on average and never far from any of them: one bump in a big flat side doesn't disappear in the average
    const double most = far * far / 4, limit = 9 * far * far;
    auto place = [&](uint32_t a, uint32_t b, double& cost) {
        Quadric s = q[a];
        s.add(q[b]);
        const vec3 mid = (m.P[a] + m.P[b]) / 2.0;
        vec3 best = s.best(mid);
        const double l = linalg::length(m.P[b] - m.P[a]);
        cost = linalg::length(best - mid) > 2 * l ? 1e300 : s.at(best);
        for (vec3 p : {m.P[a], m.P[b], mid}) if (const double c = s.at(p); c < cost) { cost = c; best = p; }
        if (cost < limit) cost /= s.planes;
        else cost = 1e300;
        cost += 1e-9 * l * l;  // short ones first where it is all the same
        return best;
    };
    auto ask = [&](uint32_t a, uint32_t b) {
        if (a > b) std::swap(a, b);
        double cost;
        place(a, b, cost);
        if (cost <= most) todo.push({cost, a, b, when[a] + when[b]});
    };
    for (size_t t = 0; t < count; t++) for (int k = 0; k < 3; k++) if (const uint32_t a = m.T[t][k], b = m.T[t][(k + 1) % 3]; a < b) ask(a, b);
    std::vector<uint32_t> mark(corners, 0);
    uint32_t stamp = 0;
    while (!todo.empty()) {
        const Step s = todo.top();
        todo.pop();
        if (dead[s.a] || dead[s.b] || s.when != when[s.a] + when[s.b]) continue;
        // Only the two triangles beside the edge may have both ends, and only their tips may be neighbours of both: else the surface would pinch
        stamp++;
        for (uint32_t t : at[s.a]) for (uint32_t v : m.T[t]) mark[v] = stamp;
        int shared = 0, both = 0;
        stamp++;
        for (uint32_t t : at[s.b]) {
            bool two = false;
            for (uint32_t v : m.T[t]) { two = two || v == s.a; if (v != s.a && v != s.b && mark[v] == stamp - 1) { shared++; mark[v] = stamp; } }
            both += two;
        }
        if (both != 2 || shared != 2) continue;
        double cost;
        const vec3 p = place(s.a, s.b, cost);
        bool good = true;
        for (uint32_t end : {s.a, s.b}) {
            const uint32_t other = end == s.a ? s.b : s.a;
            for (uint32_t t : at[end]) {
                const Tri& c = m.T[t];
                if (c[0] == other || c[1] == other || c[2] == other) continue;
                const vec3 before = m.cross(c);
                const vec3 x[3] = {c[0] == end ? p : m.P[c[0]], c[1] == end ? p : m.P[c[1]], c[2] == end ? p : m.P[c[2]]};
                const vec3 after = linalg::cross(x[1] - x[0], x[2] - x[0]);
                const double l = linalg::length(after);
                double longest = 0;
                for (int k = 0; k < 3; k++) longest = std::max(longest, linalg::length(x[k] - x[(k + 1) % 3]));
                if (l <= 1e-3 * longest * longest && l < linalg::length(before)) good = false;  // a needle
                if (linalg::dot(before, after) <= 0.2 * linalg::length(before) * l) good = false;  // it would fold over
                if (!good) break;
            }
            if (!good) break;
        }
        if (!good) continue;
        m.P[s.a] = p;
        q[s.a].add(q[s.b]);
        dead[s.b] = 1;
        std::vector<uint32_t> keep;
        for (uint32_t t : at[s.a]) if (const Tri& c = m.T[t]; c[0] == s.b || c[1] == s.b || c[2] == s.b) gone[t] = 1; else keep.push_back(t);
        for (uint32_t t : at[s.b]) {
            if (gone[t]) continue;
            for (uint32_t& v : m.T[t]) if (v == s.b) v = s.a;
            keep.push_back(t);
        }
        for (uint32_t t : at[s.b]) if (gone[t]) for (uint32_t v : m.T[t]) if (v != s.a && v != s.b) at[v].erase(std::remove(at[v].begin(), at[v].end(), t), at[v].end());
        at[s.a] = std::move(keep);
        at[s.b].clear();
        when[s.a]++;
        stamp++;
        for (uint32_t t : at[s.a]) for (uint32_t v : m.T[t]) if (v != s.a && mark[v] != stamp) { mark[v] = stamp; ask(s.a, v); }
        if (stamp > 0xfffffff0u) { std::fill(mark.begin(), mark.end(), 0); stamp = 0; }
    }
    ImportedMesh out;
    std::vector<uint32_t> number(corners, UINT32_MAX);
    for (size_t t = 0; t < count; t++) {
        if (gone[t]) continue;
        for (uint32_t v : m.T[t]) {
            if (number[v] == UINT32_MAX) {
                number[v] = (uint32_t)(out.verts.size() / 3);
                out.verts.insert(out.verts.end(), {(float)m.P[v].x, (float)m.P[v].y, (float)m.P[v].z});
            }
            out.tris.push_back(number[v]);
        }
    }
    if (out.tris.size() >= 12) mesh = std::move(out);
}
