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

static Vector3 to3D(Vector2 p, float y) { return {p.x, y, p.y}; }

// Add a triangle, flipping it if needed so it faces the `normal` direction.
static void addTri(std::vector<Triangle3>& out, Vector3 a, Vector3 b, Vector3 c, Vector3 normal) {
    Vector3 n = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
    if (Vector3DotProduct(n, normal) < 0) std::swap(b, c);
    out.push_back({a, b, c, normal});
}

static void addWalls(std::vector<Triangle3>& out, Polygon2 loop, bool isHole, float y0, float y1) {
    loop = cleaned(loop);
    if (loop.size() < 3) return;
    float area = signedArea(loop);
    if ((area < 0) != isHole) std::reverse(loop.begin(), loop.end());  // outer CCW, holes CW
    for (size_t i = 0; i < loop.size(); i++) {
        Vector2 a = loop[i], b = loop[(i + 1) % loop.size()];
        Vector2 d = Vector2Subtract(b, a);
        Vector3 normal = Vector3Normalize({d.y, 0.0f, -d.x});  // points away from the material
        Vector3 a0 = to3D(a, y0), b0 = to3D(b, y0), a1 = to3D(a, y1), b1 = to3D(b, y1);
        addTri(out, a0, b0, b1, normal);
        addTri(out, a0, b1, a1, normal);
    }
}

std::vector<Triangle3> extrude(const Polygon2& outer, const std::vector<Polygon2>& holes, float height) {
    std::vector<Triangle3> out;
    if (std::fabs(height) < 1e-4f) return out;
    float y0 = std::min(0.0f, height), y1 = std::max(0.0f, height);

    std::vector<Vector2> caps = triangulate(outer, holes);
    for (size_t i = 0; i + 2 < caps.size(); i += 3) {
        addTri(out, to3D(caps[i], y1), to3D(caps[i + 1], y1), to3D(caps[i + 2], y1), {0, 1, 0});
        addTri(out, to3D(caps[i], y0), to3D(caps[i + 1], y0), to3D(caps[i + 2], y0), {0, -1, 0});
    }
    addWalls(out, outer, false, y0, y1);
    for (const Polygon2& h : holes) addWalls(out, h, true, y0, y1);
    return out;
}

std::vector<std::pair<Vector3, Vector3>> extrudeEdges(const Polygon2& outer,
                                                       const std::vector<Polygon2>& holes, float height) {
    std::vector<std::pair<Vector3, Vector3>> edges;
    float y0 = std::min(0.0f, height), y1 = std::max(0.0f, height);
    auto addLoop = [&](Polygon2 loop) {
        loop = cleaned(loop);
        size_t n = loop.size();
        for (size_t i = 0; i < n; i++) {
            Vector2 prev = loop[(i + n - 1) % n], a = loop[i], b = loop[(i + 1) % n];
            edges.push_back({to3D(a, y0), to3D(b, y0)});
            edges.push_back({to3D(a, y1), to3D(b, y1)});
            // Vertical edge only at sharp corners (so circles don't look like barrels).
            Vector2 d1 = Vector2Normalize(Vector2Subtract(a, prev));
            Vector2 d2 = Vector2Normalize(Vector2Subtract(b, a));
            if (Vector2DotProduct(d1, d2) < 0.94f) edges.push_back({to3D(a, y0), to3D(a, y1)});
        }
    };
    addLoop(outer);
    for (const Polygon2& h : holes) addLoop(h);
    return edges;
}
