#include "Geometry.h"
#include "raymath.h"
#include <algorithm>
#include <cmath>
#include <limits>

static float cross2(Vector2 o, Vector2 a, Vector2 b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

static bool samePoint(Vector2 a, Vector2 b) {
    return std::fabs(a.x - b.x) < 1e-5f && std::fabs(a.y - b.y) < 1e-5f;
}

// Remove repeated points (including a last point equal to the first).
static Polygon2 cleaned(const Polygon2& poly) {
    Polygon2 out;
    for (const Vector2& p : poly)
        if (out.empty() || !samePoint(out.back(), p)) out.push_back(p);
    while (out.size() > 1 && samePoint(out.front(), out.back())) out.pop_back();
    return out;
}

float signedArea(const Polygon2& poly) {
    float area = 0.0f;
    for (size_t i = 0; i < poly.size(); i++) {
        const Vector2& a = poly[i];
        const Vector2& b = poly[(i + 1) % poly.size()];
        area += a.x * b.y - b.x * a.y;
    }
    return area * 0.5f;
}

bool pointInPolygon(Vector2 p, const Polygon2& poly) {
    bool inside = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const Vector2& a = poly[i];
        const Vector2& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) &&
            p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
            inside = !inside;
    }
    return inside;
}

bool polygonInsidePolygon(const Polygon2& inner, const Polygon2& outer) {
    if (inner.empty()) return false;
    for (const Vector2& p : inner)
        if (!pointInPolygon(p, outer)) return false;
    return std::fabs(signedArea(inner)) < std::fabs(signedArea(outer));
}

static bool pointInTriangle(Vector2 p, Vector2 a, Vector2 b, Vector2 c) {
    float d1 = cross2(a, b, p), d2 = cross2(b, c, p), d3 = cross2(c, a, p);
    bool hasNeg = d1 < 0 || d2 < 0 || d3 < 0;
    bool hasPos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(hasNeg && hasPos);
}

// Connect a hole to the outer polygon with a thin "bridge" so it becomes one polygon.
static void mergeHole(Polygon2& outer, const Polygon2& hole) {
    size_t m = 0;
    for (size_t i = 1; i < hole.size(); i++)
        if (hole[i].x > hole[m].x) m = i;
    Vector2 M = hole[m];

    // Shoot a ray to the right from M and find the closest outer edge it hits.
    float bestX = std::numeric_limits<float>::max();
    int   pIndex = -1;
    for (size_t i = 0; i < outer.size(); i++) {
        Vector2 a = outer[i], b = outer[(i + 1) % outer.size()];
        if ((a.y <= M.y && b.y >= M.y) || (b.y <= M.y && a.y >= M.y)) {
            if (a.y == b.y) continue;
            float x = a.x + (M.y - a.y) * (b.x - a.x) / (b.y - a.y);
            if (x >= M.x && x < bestX) {
                bestX  = x;
                pIndex = (a.x > b.x) ? (int)i : (int)((i + 1) % outer.size());
            }
        }
    }
    if (pIndex < 0) return;  // hole isn't really inside; ignore it

    // If another vertex sits inside the triangle M-I-P, bridge to the one closest in angle instead.
    Vector2 I = {bestX, M.y};
    Vector2 P = outer[pIndex];
    float bestAngle = std::numeric_limits<float>::max();
    float bestDist  = std::numeric_limits<float>::max();
    int   chosen    = pIndex;
    for (size_t i = 0; i < outer.size(); i++) {
        Vector2 v = outer[i];
        if ((int)i == pIndex || samePoint(v, P)) continue;
        if (v.x < M.x || !pointInTriangle(v, M, I, P)) continue;
        float angle = std::fabs(std::atan2(v.y - M.y, v.x - M.x));
        float dist  = Vector2Distance(v, M);
        if (angle < bestAngle || (angle == bestAngle && dist < bestDist)) {
            bestAngle = angle;
            bestDist  = dist;
            chosen    = (int)i;
        }
    }

    Polygon2 merged(outer.begin(), outer.begin() + chosen + 1);
    for (size_t k = 0; k <= hole.size(); k++) merged.push_back(hole[(m + k) % hole.size()]);
    merged.push_back(outer[chosen]);
    merged.insert(merged.end(), outer.begin() + chosen + 1, outer.end());
    outer = merged;
}

std::vector<Vector2> triangulate(const Polygon2& outerIn, const std::vector<Polygon2>& holesIn) {
    std::vector<Vector2> result;
    Polygon2 poly = cleaned(outerIn);
    if (poly.size() < 3) return result;
    if (signedArea(poly) < 0) std::reverse(poly.begin(), poly.end());

    // Holes must go clockwise; merge the right-most ones first.
    std::vector<Polygon2> holes;
    for (const Polygon2& h : holesIn) {
        Polygon2 c = cleaned(h);
        if (c.size() < 3) continue;
        if (signedArea(c) > 0) std::reverse(c.begin(), c.end());
        holes.push_back(c);
    }
    auto maxX = [](const Polygon2& p) {
        float m = p[0].x;
        for (auto& v : p) m = std::max(m, v.x);
        return m;
    };
    std::sort(holes.begin(), holes.end(),
              [&](const Polygon2& a, const Polygon2& b) { return maxX(a) > maxX(b); });
    for (const Polygon2& h : holes) mergeHole(poly, h);

    // Ear clipping: repeatedly cut off a convex corner that has no other point inside it.
    std::vector<int> idx(poly.size());
    for (size_t i = 0; i < idx.size(); i++) idx[i] = (int)i;

    while (idx.size() > 3) {
        bool clipped = false;
        size_t n = idx.size();
        for (size_t i = 0; i < n && !clipped; i++) {
            Vector2 a = poly[idx[(i + n - 1) % n]], b = poly[idx[i]], c = poly[idx[(i + 1) % n]];
            if (cross2(a, b, c) <= 1e-7f) continue;  // not convex
            bool isEar = true;
            for (size_t j = 0; j < n && isEar; j++) {
                Vector2 p = poly[idx[j]];
                if (samePoint(p, a) || samePoint(p, b) || samePoint(p, c)) continue;
                if (pointInTriangle(p, a, b, c)) isEar = false;
            }
            if (isEar) {
                result.push_back(a); result.push_back(b); result.push_back(c);
                idx.erase(idx.begin() + i);
                clipped = true;
            }
        }
        if (!clipped) {
            // Stuck: drop a straight-line (collinear) point, or force a cut.
            bool removed = false;
            for (size_t i = 0; i < n && !removed; i++) {
                Vector2 a = poly[idx[(i + n - 1) % n]], b = poly[idx[i]], c = poly[idx[(i + 1) % n]];
                if (std::fabs(cross2(a, b, c)) <= 1e-7f) { idx.erase(idx.begin() + i); removed = true; }
            }
            if (!removed) {
                result.push_back(poly[idx[n - 1]]); result.push_back(poly[idx[0]]); result.push_back(poly[idx[1]]);
                idx.erase(idx.begin());
            }
        }
    }
    if (idx.size() == 3 && std::fabs(cross2(poly[idx[0]], poly[idx[1]], poly[idx[2]])) > 1e-7f) {
        result.push_back(poly[idx[0]]); result.push_back(poly[idx[1]]); result.push_back(poly[idx[2]]);
    }
    return result;
}

Polygon2 roundCorners(const Polygon2& polyIn, float r) {
    Polygon2 poly = cleaned(polyIn);
    size_t n = poly.size();
    if (r <= 1e-4f || n < 3) return poly;
    Polygon2 out;
    for (size_t i = 0; i < n; i++) {
        Vector2 prev = poly[(i + n - 1) % n], cur = poly[i], next = poly[(i + 1) % n];
        float len1 = Vector2Distance(prev, cur), len2 = Vector2Distance(next, cur);
        Vector2 d1 = Vector2Normalize(Vector2Subtract(prev, cur));
        Vector2 d2 = Vector2Normalize(Vector2Subtract(next, cur));
        float theta = std::acos(Clamp(Vector2DotProduct(d1, d2), -1.0f, 1.0f));
        if (theta > PI - 0.01f || theta < 0.01f) { out.push_back(cur); continue; }
        float t = r / std::tan(theta / 2);
        float maxT = 0.5f * std::min(len1, len2);
        if (t > maxT) t = maxT;
        float rr = t * std::tan(theta / 2);
        Vector2 p1 = Vector2Add(cur, Vector2Scale(d1, t));
        Vector2 p2 = Vector2Add(cur, Vector2Scale(d2, t));
        Vector2 bis = Vector2Normalize(Vector2Add(d1, d2));
        Vector2 c = Vector2Add(cur, Vector2Scale(bis, rr / std::sin(theta / 2)));
        float a1 = std::atan2(p1.y - c.y, p1.x - c.x), a2 = std::atan2(p2.y - c.y, p2.x - c.x);
        float delta = a2 - a1;
        while (delta > PI) delta -= 2 * PI;
        while (delta < -PI) delta += 2 * PI;
        int segs = std::max(2, (int)std::ceil(std::fabs(delta) / (PI / 2) * 10));
        for (int k = 0; k <= segs; k++) {
            float a = a1 + delta * k / segs;
            out.push_back({c.x + rr * std::cos(a), c.y + rr * std::sin(a)});
        }
    }
    return cleaned(out);
}

// ---------------------------------------------------------------------------
// Arcs (bulge segments)
// ---------------------------------------------------------------------------
static Vector2 rotate2(Vector2 v, float ang) {
    float c = std::cos(ang), s = std::sin(ang);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

Polygon2 arcPoints(Vector2 a, Vector2 b, float bulge, int pieces) {
    if (std::fabs(bulge) < 1e-5f) return {b};
    float sweep = 4.0f * std::atan(bulge);
    Vector2 c = {b.x - a.x, b.y - a.y};
    float len = std::sqrt(c.x * c.x + c.y * c.y);
    if (len < 1e-6f) return {b};
    Vector2 mid = {(a.x + b.x) / 2, (a.y + b.y) / 2};
    Vector2 left = {-c.y / len, c.x / len};
    float d = (len / 2) / std::tan(sweep / 2);
    Vector2 center = {mid.x + left.x * d, mid.y + left.y * d};
    int n = pieces > 0 ? pieces : std::max(2, (int)std::ceil(std::fabs(sweep) / (2 * PI) * 72));
    Polygon2 out;
    Vector2 r0 = {a.x - center.x, a.y - center.y};
    for (int k = 1; k < n; k++) {
        Vector2 r = rotate2(r0, sweep * k / n);
        out.push_back({center.x + r.x, center.y + r.y});
    }
    out.push_back(b);
    return out;
}

Polygon2 expandBulges(const Polygon2& pts, const std::vector<float>& bulges, bool closed, const std::vector<int>& pieces) {
    if (pts.empty()) return pts;
    bool any = false;
    for (float b : bulges) if (std::fabs(b) > 1e-5f) any = true;
    if (!any) return pts;
    Polygon2 out{pts[0]};
    size_t segs = closed ? pts.size() : pts.size() - 1;
    for (size_t i = 0; i < segs; i++) {
        float b = i < bulges.size() ? bulges[i] : 0.0f;
        Polygon2 seg = arcPoints(pts[i], pts[(i + 1) % pts.size()], b, i < pieces.size() ? pieces[i] : 0);
        out.insert(out.end(), seg.begin(), seg.end());
    }
    if (closed) out.pop_back();  // the last point is the first again
    return out;
}

Vector2 arcEndTangent(Vector2 a, Vector2 b, float bulge) {
    Vector2 c = {b.x - a.x, b.y - a.y};
    float len = std::sqrt(c.x * c.x + c.y * c.y);
    if (len < 1e-6f) return {1, 0};
    c = {c.x / len, c.y / len};
    return rotate2(c, 2.0f * std::atan(bulge));  // chord turned by half the sweep
}

float tangentBulge(Vector2 t, Vector2 a, Vector2 b) {
    Vector2 c = {b.x - a.x, b.y - a.y};
    float phi = std::atan2(t.x * c.y - t.y * c.x, t.x * c.x + t.y * c.y);  // angle from tangent to chord
    phi = std::max(-PI * 0.97f, std::min(PI * 0.97f, phi));
    return std::tan(phi / 2);
}

float threePointBulge(Vector2 a, Vector2 b, Vector2 m) {
    Vector2 ma = {a.x - m.x, a.y - m.y}, mb = {b.x - m.x, b.y - m.y};
    float cross = (b.x - a.x) * (m.y - a.y) - (b.y - a.y) * (m.x - a.x);
    if (std::fabs(cross) < 1e-6f) return 0.0f;
    float inscribed = std::fabs(std::atan2(ma.x * mb.y - ma.y * mb.x, ma.x * mb.x + ma.y * mb.y));
    float sweep = 2 * PI - 2 * inscribed;
    sweep = std::min(sweep, 2 * PI * 0.97f);
    float bulge = std::tan(sweep / 4);
    return cross < 0 ? bulge : -bulge;  // a point to the right of the chord means counter-clockwise
}

Polygon2 splinePoints(const Polygon2& pts, bool closed) {
    size_t n = pts.size();
    if (n < 3) return pts;
    auto at = [&](long i) {
        if (closed) return pts[((i % (long)n) + n) % n];
        if (i < 0) return Vector2Add(pts[0], Vector2Subtract(pts[0], pts[1]));                  // mirror past the ends
        if (i >= (long)n) return Vector2Add(pts[n - 1], Vector2Subtract(pts[n - 1], pts[n - 2]));
        return pts[i];
    };
    const int steps = 16;
    Polygon2 out;
    long segs = closed ? (long)n : (long)n - 1;
    for (long i = 0; i < segs; i++) {
        Vector2 p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
        // centripetal parameterisation: no loops or cusps on uneven spacing
        auto knot = [](Vector2 a, Vector2 b) { return std::max(1e-4f, std::sqrt(Vector2Distance(a, b))); };
        float t0 = 0, t1 = t0 + knot(p0, p1), t2 = t1 + knot(p1, p2), t3 = t2 + knot(p2, p3);
        for (int k = 0; k < steps; k++) {
            float t = t1 + (t2 - t1) * k / steps;
            auto lerp = [](Vector2 a, Vector2 b, float ta, float tb, float t) {
                return Vector2Add(Vector2Scale(a, (tb - t) / (tb - ta)), Vector2Scale(b, (t - ta) / (tb - ta)));
            };
            Vector2 a1 = lerp(p0, p1, t0, t1, t), a2 = lerp(p1, p2, t1, t2, t), a3 = lerp(p2, p3, t2, t3, t);
            Vector2 b1 = lerp(a1, a2, t0, t2, t), b2 = lerp(a2, a3, t1, t3, t);
            out.push_back(lerp(b1, b2, t1, t2, t));
        }
    }
    if (!closed) out.push_back(pts[n - 1]);
    return out;
}

bool circleThrough3(Vector2 a, Vector2 b, Vector2 c, Vector2& centre, float& radius) {
    float d = 2 * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
    float span = std::max({std::fabs(b.x - a.x), std::fabs(b.y - a.y), std::fabs(c.x - a.x), std::fabs(c.y - a.y), 1e-6f});
    if (std::fabs(d) < 1e-6f * span * span) return false;
    float a2 = a.x * a.x + a.y * a.y, b2 = b.x * b.x + b.y * b.y, c2 = c.x * c.x + c.y * c.y;
    centre = {(a2 * (b.y - c.y) + b2 * (c.y - a.y) + c2 * (a.y - b.y)) / d,
              (a2 * (c.x - b.x) + b2 * (a.x - c.x) + c2 * (b.x - a.x)) / d};
    radius = std::sqrt((a.x - centre.x) * (a.x - centre.x) + (a.y - centre.y) * (a.y - centre.y));
    return true;
}
