#pragma once
// Vector and curve helpers shared by StepWrite.cpp and StepRead.cpp.

#include "StepFile.h"

#include <manifold/linalg.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace step {

using linalg::cross;
using linalg::dot;
using linalg::length;
using V3 = linalg::vec<double, 3>;
using V2 = linalg::vec<double, 2>;
constexpr double kPi = 3.14159265358979323846;

inline V3 unit(V3 v) {
    double l = linalg::length(v);
    return l > 1e-300 ? v / l : v;
}
// Any direction square to n.
inline V3 across(V3 n) {
    V3 k = std::fabs(n.x) < 0.6 ? V3(1, 0, 0) : std::fabs(n.y) < 0.6 ? V3(0, 1, 0) : V3(0, 0, 1);
    return unit(k - n * linalg::dot(k, n));
}

// A smooth curve through points: a cubic between each two, with matching slope and bend where they meet.
struct Spline {
    std::vector<double> t;     // the parameter at each point
    std::vector<V3>     p, m;  // the points, and the slopes there

    // Slopes at the two ends are used when given (zero = work them out from the nearest points).
    void through(const std::vector<V3>& points, V3 startDir = V3(0.0), V3 endDir = V3(0.0)) {
        std::vector<double> at(points.size(), 0);
        for (size_t i = 1; i < points.size(); i++) at[i] = at[i - 1] + std::max(1e-9, linalg::length(points[i] - points[i - 1]));
        through(points, at, startDir, endDir);
    }
    // The same with the parameter at each point given
    void through(const std::vector<V3>& points, const std::vector<double>& at, V3 startDir = V3(0.0), V3 endDir = V3(0.0)) {
        p = points;
        t = at;
        size_t n = p.size();
        m.assign(n, V3(0.0));
        if (n == 2) { m[0] = m[1] = (p[1] - p[0]) / (t[1] - t[0]); return; }
        auto endSlope = [&](size_t a, size_t b, size_t c) {  // of the parabola through three points, at the first
            double h1 = t[b] - t[a], h2 = t[c] - t[a];
            V3 d1 = (p[b] - p[a]) / h1, d2 = (p[c] - p[a]) / h2;
            return d1 + (d1 - d2) * (h1 / (h2 - h1));
        };
        m[0] = linalg::length(startDir) > 0 ? unit(startDir) : endSlope(0, 1, 2);
        m[n - 1] = linalg::length(endDir) > 0 ? unit(endDir) : endSlope(n - 1, n - 2, n - 3);
        std::vector<double> c(n, 0);
        for (size_t i = 1; i + 1 < n; i++) {  // equal bend at each inner point: one sweep down, one back up
            double h0 = t[i] - t[i - 1], h1 = t[i + 1] - t[i];
            V3 rhs = ((p[i] - p[i - 1]) * (h1 / h0) + (p[i + 1] - p[i]) * (h0 / h1)) * 3.0;
            double low = h1, diag = 2 * (h0 + h1), up = h0;
            if (i == 1) rhs -= m[0] * low;
            else { diag -= low * c[i - 1]; rhs -= m[i - 1] * low; }
            if (i + 2 == n) { rhs -= m[n - 1] * up; up = 0; }
            c[i] = up / diag;
            m[i] = rhs / diag;
        }
        for (size_t i = n - 2; i-- > 1;) m[i] -= m[i + 1] * c[i];
    }
    size_t piece(double u) const {
        size_t k = std::upper_bound(t.begin(), t.end(), u) - t.begin();
        return std::clamp<size_t>(k, 1, t.size() - 1) - 1;
    }
    // The cubic of one piece as a + b s + c s^2 + d s^3, with s counted from the start of the piece.
    void cubic(size_t k, V3& a, V3& b, V3& c, V3& d) const {
        double h = t[k + 1] - t[k];
        V3 e = (p[k + 1] - p[k]) / h;
        a = p[k];
        b = m[k];
        c = (e * 3.0 - m[k] * 2.0 - m[k + 1]) / h;
        d = (m[k] + m[k + 1] - e * 2.0) / (h * h);
    }
    V3 at(double u, V3* slope = nullptr, V3* bend = nullptr) const {
        size_t k = piece(u);
        V3 a, b, c, d;
        cubic(k, a, b, c, d);
        double s = u - t[k];
        if (slope) *slope = b + c * (2 * s) + d * (3 * s * s);
        if (bend) *bend = c * 2.0 + d * (6 * s);
        return a + b * s + c * (s * s) + d * (s * s * s);
    }
    // The parameter of the point on the curve nearest to q.
    double nearest(V3 q) const {
        size_t best = 0;
        double bestD = 1e300;
        for (size_t i = 0; i < p.size(); i++)
            if (double d = linalg::length2(p[i] - q); d < bestD) { bestD = d; best = i; }
        double u = t[best];
        for (int i = 0; i < 12; i++) {
            V3 s, b;
            V3 r = at(u, &s, &b) - q;
            double g = linalg::dot(r, s), h = linalg::dot(s, s) + linalg::dot(r, b);
            if (h < 1e-12) h = std::max(1e-12, linalg::dot(s, s));
            double next = std::clamp(u - g / h, t.front(), t.back());
            if (std::fabs(next - u) < 1e-13 * (1 + t.back())) break;
            u = next;
        }
        return u;
    }
    // Control points of the same curve as a cubic B-spline (knots: t, with the ends four times).
    std::vector<V3> poles() const {
        size_t n = p.size();
        auto knot = [&](long i) { return t[std::clamp<long>(i - 3, 0, (long)n - 1)]; };
        std::vector<V3> out;
        for (long i = 0; i < (long)n + 2; i++) {
            double k1 = knot(i + 1), k2 = knot(i + 2), k3 = knot(i + 3);
            size_t k = std::clamp<long>(i - 1, 0, (long)n - 2);  // a piece this control point belongs to
            V3 a, b, c, d;
            cubic(k, a, b, c, d);
            double x = k1 - t[k], y = k2 - t[k], z = k3 - t[k];
            out.push_back(a + b * ((x + y + z) / 3) + c * ((x * y + y * z + z * x) / 3) + d * (x * y * z));
        }
        return out;
    }
};

// ---------------------------------------------------------------------------------------------------
// Surfaces with flat coordinates (u, v)
// ---------------------------------------------------------------------------------------------------
constexpr int kMaxDegree = 28;
struct Knots {  // of a B-spline
    int                 deg = 3;
    std::vector<double> k;
    double lo() const { return k[deg]; }
    double hi() const { return k[k.size() - 1 - deg]; }
    int span(double u) const {
        int n = (int)k.size() - deg - 2;  // last control point
        if (u >= k[n + 1]) { int s = n; while (s > deg && k[s] >= k[n + 1]) s--; return s; }
        int s = (int)(std::upper_bound(k.begin() + deg, k.begin() + n + 1, u) - k.begin()) - 1;
        return std::clamp(s, deg, n);
    }
    // the weights of control points span-deg..span at u, and how fast they change
    void basis(int s, double u, double* N, double* D) const {
        double left[kMaxDegree + 2], right[kMaxDegree + 2], low[kMaxDegree + 2] = {1};
        N[0] = 1;
        for (int j = 1; j <= deg; j++) {
            if (j == deg) std::copy(N, N + deg, low);
            left[j] = u - k[s + 1 - j];
            right[j] = k[s + j] - u;
            double saved = 0;
            for (int r = 0; r < j; r++) {
                double w = right[r + 1] + left[j - r], t = w != 0 ? N[r] / w : 0;
                N[r] = saved + right[r + 1] * t;
                saved = left[j - r] * t;
            }
            N[j] = saved;
        }
        for (int r = 0; r <= deg; r++) {
            double a = 0, b = 0;
            if (r > 0) { double w = k[s + r] - k[s + r - deg]; if (w != 0) a = low[r - 1] / w; }
            if (r < deg) { double w = k[s + r + 1] - k[s + r + 1 - deg]; if (w != 0) b = low[r] / w; }
            D[r] = deg * (a - b);
        }
    }
};

struct SurfaceIn {
    double period[2] = {0, 0};
    double lo[2] = {0, 0}, hi[2] = {0, 0};
    bool   limited = false;   // only lo..hi exists
    bool   flat = false;
    Surface kind;             // for keeping with the triangles
    virtual ~SurfaceIn() = default;
    virtual V3   at(V2 uv, V3* du = nullptr, V3* dv = nullptr) const = 0;
    virtual V2   find(V3 p, const V2* guess) const = 0;
    // The rows where the surface shrinks to a point: v = value, for every u (balls, cones); below: it is the low end.
    struct Pole { int side; double value; V3 p; bool below; };  // side: which of u, v is constant
    std::vector<Pole> poles;
};
using SurfaceP = std::shared_ptr<SurfaceIn>;

// Surfaces that can only be searched: free shapes, and shapes a fixed distance from another.
struct SearchedIn : SurfaceIn {
    int nu = 24, nv = 24;
    V2 find(V3 p, const V2* guess) const override {
        auto wrap = [&](V2 q) {
            for (int k = 0; k < 2; k++) if (period[k] <= 0 && limited) q[k] = std::clamp(q[k], lo[k], hi[k]);
            return q;
        };
        bool done = false;  // the point found is square below p, not just where the search got stuck (at a crease)
        auto settle = [&](V2 q, double& off) {
            double damp = 1e-9;
            V3 a, b, r = at(q, &a, &b) - p;
            off = length(r);
            for (int i = 0; i < 40; i++) {
                double aa = dot(a, a), bb = dot(b, b), ab = dot(a, b), ga = dot(a, r), gb = dot(b, r);
                double A = aa * (1 + damp) + 1e-300, B = bb * (1 + damp) + 1e-300, det = A * B - ab * ab;
                if (det <= 0) break;
                V2 step((B * ga - ab * gb) / det, (A * gb - ab * ga) / det), next = wrap(q - step);
                // held back at a rim: then the best place along that rim
                if (limited && period[0] <= 0 && next.x != q.x - step.x) next = wrap(V2(next.x, q.y - (gb + ab * (next.x - q.x)) / B));
                else if (limited && period[1] <= 0 && next.y != q.y - step.y) next = wrap(V2(q.x - (ga + ab * (next.y - q.y)) / A, next.y));
                V3 a2, b2, r2 = at(next, &a2, &b2) - p;
                if (length(r2) > off + 1e-15) { damp = std::max(damp * 20, 1e-4); if (damp > 1e8) break; continue; }
                double moved = length(at(next) - at(q));
                q = next; a = a2; b = b2; r = r2; off = length(r2);
                damp *= 0.2;
                if (moved < 1e-10) break;
            }
            auto along = [&](V3 d) { return std::fabs(dot(d, r)) <= (1e-6 + 1e-3 * off) * length(d); };
            done = off < 2e-3 || (along(a) && along(b));
            return q;
        };
        double off = 1e300;
        V2 best(0.0);
        if (guess) { best = settle(*guess, off); if (off < 2e-3) return best; }
        bool sure = guess && done;
        if (seeds.empty())
            for (int i = 0; i <= nu; i++) for (int j = 0; j <= nv; j++) {
                V2 q(lo[0] + (hi[0] - lo[0]) * i / nu, lo[1] + (hi[1] - lo[1]) * j / nv);
                seeds.push_back({q, at(q)});
            }
        std::vector<std::pair<double, size_t>> near;
        for (size_t i = 0; i < seeds.size(); i++) near.push_back({linalg::length2(seeds[i].second - p), i});
        size_t keep = std::min<size_t>(6, near.size());
        std::partial_sort(near.begin(), near.begin() + keep, near.end());
        for (size_t i = 0; i < keep && !(sure && off <= 0.03); i++) {
            double o2;
            V2 q = settle(seeds[near[i].second].first, o2);
            if (o2 < off) { off = o2; best = q; sure = done; }
        }
        return best;
    }
protected:
    mutable std::vector<std::pair<V2, V3>> seeds;
};
struct FreeIn : SearchedIn {
    Knots ku, kv;
    int   nvp = 0;               // control points along v
    std::vector<V3>     p;       // [u][v]
    std::vector<double> w;
    V3 at(V2 q, V3* du = nullptr, V3* dv = nullptr) const override {
        for (int k = 0; k < 2; k++) {
            if (period[k] > 0 && (q[k] < lo[k] || q[k] > hi[k])) q[k] = lo[k] + std::fmod(std::fmod(q[k] - lo[k], period[k]) + period[k], period[k]);
            q[k] = std::clamp(q[k], lo[k], hi[k]);
        }
        int su = ku.span(q.x), sv = kv.span(q.y);
        double N[kMaxDegree + 2], D[kMaxDegree + 2], M[kMaxDegree + 2], E[kMaxDegree + 2];
        ku.basis(su, q.x, N, D);
        kv.basis(sv, q.y, M, E);
        V3 s(0.0), a(0.0), b(0.0);
        double ws = 0, wa = 0, wb = 0;
        for (int i = 0; i <= ku.deg; i++) {
            V3 r(0.0), t(0.0);
            double wr = 0, wt = 0;
            size_t row = (size_t)(su - ku.deg + i) * nvp + (sv - kv.deg);
            for (int j = 0; j <= kv.deg; j++) {
                double ww = w.empty() ? 1 : w[row + j];
                r += p[row + j] * (M[j] * ww); t += p[row + j] * (E[j] * ww);
                wr += M[j] * ww; wt += E[j] * ww;
            }
            s += r * N[i]; a += r * D[i]; b += t * N[i];
            ws += wr * N[i]; wa += wr * D[i]; wb += wt * N[i];
        }
        s /= ws;
        if (du) *du = (a - s * wa) / ws;
        if (dv) *dv = (b - s * wb) / ws;
        return s;
    }
    // Call when the control points are in place: how far it runs, and does it come round to itself or shrink to a point?
    void ready() {
        limited = true;
        lo[0] = ku.lo(); hi[0] = ku.hi();
        lo[1] = kv.lo(); hi[1] = kv.hi();
        nu = std::clamp((int)(p.size() / nvp) * 3, 12, 60);
        nv = std::clamp(nvp * 3, 12, 60);
        // does it come round to itself, or shrink to a point along a side?
        for (int k = 0; k < 2; k++) {
            double gap = 0;
            for (int i = 0; i <= 12; i++) {
                double q = lo[1 - k] + (hi[1 - k] - lo[1 - k]) * i / 12;
                V2 x(0.0), y(0.0);
                x[k] = lo[k]; y[k] = hi[k];
                x[1 - k] = y[1 - k] = q;
                gap = std::max(gap, length(at(x) - at(y)));
            }
            if (gap < 1e-5) period[k] = hi[k] - lo[k];
        }
        for (int k = 0; k < 2; k++)
            for (bool low : {true, false}) {
                double wide = 0;
                V2 q(0.0);
                q[k] = low ? lo[k] : hi[k];
                q[1 - k] = lo[1 - k];
                V3 first = at(q);
                for (int i = 1; i <= 8; i++) { q[1 - k] = lo[1 - k] + (hi[1 - k] - lo[1 - k]) * i / 8; wide = std::max(wide, length(at(q) - first)); }
                if (wide < 1e-5) { poles.push_back({k, low ? lo[k] : hi[k], first, low}); period[k] = 0; }
            }
    }
    // As plain numbers: degrees, counts, weights or not, knots, control points, weights.
    std::vector<double> pack() const {
        std::vector<double> d = {(double)ku.deg, (double)kv.deg, (double)(p.size() / nvp), (double)nvp, w.empty() ? 0.0 : 1.0};
        d.insert(d.end(), ku.k.begin(), ku.k.end());
        d.insert(d.end(), kv.k.begin(), kv.k.end());
        for (V3 q : p) d.insert(d.end(), {q.x, q.y, q.z});
        d.insert(d.end(), w.begin(), w.end());
        return d;
    }
    bool unpack(const std::vector<double>& d) {
        if (d.size() < 5) return false;
        for (int k = 0; k < 5; k++) if (!(d[k] >= 0 && d[k] < 1e5)) return false;
        ku.deg = (int)d[0]; kv.deg = (int)d[1];
        size_t n = (size_t)d[2], m = (size_t)d[3], a = n + ku.deg + 1, b = m + kv.deg + 1, i = 5;
        if (ku.deg < 1 || kv.deg < 1 || ku.deg > kMaxDegree || kv.deg > kMaxDegree || n < (size_t)ku.deg + 1 || m < (size_t)kv.deg + 1 || d.size() != 5 + a + b + n * m * (d[4] ? 4 : 3)) return false;
        nvp = (int)m;
        ku.k.assign(d.begin() + i, d.begin() + i + a); i += a;
        kv.k.assign(d.begin() + i, d.begin() + i + b); i += b;
        for (size_t k = 0; k < n * m; k++, i += 3) p.push_back({d[i], d[i + 1], d[i + 2]});
        w.assign(d.begin() + i, d.end());
        if (!(ku.hi() > ku.lo()) || !(kv.hi() > kv.lo())) return false;
        ready();
        return true;
    }
};

}  // namespace step
