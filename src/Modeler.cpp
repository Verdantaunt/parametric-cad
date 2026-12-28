#include "Modeler.h"
#include "BuildCache.h"
#include "Shell.h"
#include "Printing.h"
#include "TimeLimit.h"
#include "FaceEdit.h"
#include "SolidTools.h"
#include "FaceRefs.h"
#include "Library.h"
#include "MeshImport.h"
#include "MeshRepair.h"
#include "Motion.h"
#include "SheetMetal.h"
#include "Skin.h"
#include "PartEdges.h"
#include "SketchEdit.h"
#include "SketchFollow.h"
#include "SketchSolver.h"
#include "raymath.h"

#include <manifold/cross_section.h>
#include <manifold/manifold.h>
#include <manifold/polygon.h>

#include <cmath>
#include <algorithm>
#include <array>
#include <functional>
#include <new>
#include <stdexcept>
#include <cstdio>
#include <climits>
#include <cstring>
#include <thread>
#include <numeric>
#include <tuple>
#include <map>
#include <mutex>
#include <set>

using manifold::CrossSection;
using manifold::Manifold;
using manifold::mat3x4;
using manifold::Polygons;
using manifold::SimplePolygon;
using manifold::vec3;

static Polygons toPolygons(const Polygon2& outer, const std::vector<Polygon2>& holes, bool swapXY, bool mirrorX) {
    Polygons polys;
    auto add = [&](const Polygon2& p) {
        SimplePolygon sp;
        for (Vector2 v : p) {
            double x = swapXY ? v.y : v.x, y = swapXY ? v.x : v.y;
            if (mirrorX) x = -x;
            sp.push_back({x, y});
        }
        polys.push_back(sp);
    };
    add(outer);
    for (const Polygon2& h : holes) add(h);
    // EvenOdd: anything inside an odd number of loops is material, so holes just work.
    return CrossSection(polys, CrossSection::FillRule::EvenOdd).ToPolygons();
}

static vec3 v3(Vector3 v) { return {v.x, v.y, v.z}; }

static mat3x4 frame(Vector3 x, Vector3 y, Vector3 z, Vector3 o) {
    return mat3x4(v3(x), v3(y), v3(z), v3(o));
}

// ---------------------------------------------------------------------------
// Lofted extrude: the profile shrinks/grows with height (taper, rounded or chamfered edges).
// Built as rings of the outline at many heights, joined into a closed mesh.
// ---------------------------------------------------------------------------
static Polygon2 orient(Polygon2 p, bool ccw) {
    if ((signedArea(p) > 0) != ccw) std::reverse(p.begin(), p.end());
    return p;
}

// Move every edge of the loop d to its left (outer loops are CCW, holes CW, so this shrinks material).
static Polygon2 offsetLoop(const Polygon2& loop, float d) {
    size_t n = loop.size();
    Polygon2 out(n);
    for (size_t i = 0; i < n; i++) {
        Vector2 prev = loop[(i + n - 1) % n], cur = loop[i], next = loop[(i + 1) % n];
        Vector2 e1 = Vector2Normalize(Vector2Subtract(cur, prev)), e2 = Vector2Normalize(Vector2Subtract(next, cur));
        Vector2 n1 = {-e1.y, e1.x}, n2 = {-e2.y, e2.x};
        Vector2 m = Vector2Add(n1, n2);
        float ml = Vector2Length(m);
        if (ml < 1e-6f) { out[i] = Vector2Add(cur, Vector2Scale(n1, d)); continue; }
        m = Vector2Scale(m, 1.0f / ml);
        float k = Vector2DotProduct(m, n1);
        float len = d / std::max(k, 0.25f);  // limit spikes at very sharp corners
        out[i] = Vector2Add(cur, Vector2Scale(m, len));
    }
    return out;
}

static float edgeInset(int type, float size, float t) {
    // t = distance from that end (0 at the very edge). Returns how far the outline is pulled in.
    if (type == 0 || size <= 0 || t >= size) return 0.0f;
    float u = size - t;  // 0..size, growing toward the edge
    if (type == 2) return u;                                     // chamfer: 45 degrees
    return size - std::sqrt(std::max(0.0f, size * size - u * u)); // round
}

static Manifold loftExtrude(const Polygon2& outerIn, const std::vector<Polygon2>& holesIn, float zLo, float zHi,
                            const Feature& f, std::string& error) {
    Polygon2 outer = orient(outerIn, true);
    std::vector<Polygon2> holes;
    for (const Polygon2& h : holesIn) holes.push_back(orient(h, false));
    float H = zHi - zLo;
    float startSize = f.startEdge ? std::min(f.startSize, H / 2) : 0.0f;
    float endSize   = f.endEdge ? std::min(f.endSize, H / 2) : 0.0f;

    // Heights to sample
    std::vector<float> zs;
    const int steps = 12;
    zs.push_back(zLo);
    if (startSize > 0) for (int i = 1; i <= steps; i++) zs.push_back(zLo + startSize * i / steps);
    float midLo = zLo + startSize, midHi = zHi - endSize;
    int midSteps = f.taper != 0.0f ? 4 : 1;
    for (int i = 1; i <= midSteps; i++) {
        float z = midLo + (midHi - midLo) * i / midSteps;
        if (z > zs.back() + 1e-4f) zs.push_back(z);
    }
    if (endSize > 0) for (int i = 1; i <= steps; i++) zs.push_back(midHi + endSize * i / steps);
    if (zs.back() < zHi - 1e-4f) zs.push_back(zHi);

    float tanT = std::tan(f.taper * DEG2RAD);
    auto insetAt = [&](float z) {
        return (z - zLo) * tanT + edgeInset(f.startEdge, startSize, z - zLo) + edgeInset(f.endEdge, endSize, zHi - z);
    };

    std::vector<Polygon2> loops = {outer};
    loops.insert(loops.end(), holes.begin(), holes.end());

    manifold::MeshGL mesh;
    mesh.numProp = 3;
    auto addVert = [&](Vector2 p, float z) {
        mesh.vertProperties.push_back(p.x);
        mesh.vertProperties.push_back(p.y);
        mesh.vertProperties.push_back(z);
        return (uint32_t)(mesh.vertProperties.size() / 3 - 1);
    };
    // ringStart[level][loop] = index of the first vertex
    std::vector<std::vector<uint32_t>> ringStart(zs.size(), std::vector<uint32_t>(loops.size()));
    std::vector<std::vector<Polygon2>> rings(zs.size());
    for (size_t k = 0; k < zs.size(); k++) {
        float d = insetAt(zs[k]);
        for (size_t l = 0; l < loops.size(); l++) {
            Polygon2 ring = std::fabs(d) < 1e-6f ? loops[l] : offsetLoop(loops[l], d);
            ringStart[k][l] = (uint32_t)(mesh.vertProperties.size() / 3);
            for (Vector2 p : ring) addVert(p, zs[k]);
            rings[k].push_back(ring);
        }
    }
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c) {
        mesh.triVerts.push_back(a); mesh.triVerts.push_back(b); mesh.triVerts.push_back(c);
    };
    // Walls
    for (size_t k = 0; k + 1 < zs.size(); k++)
        for (size_t l = 0; l < loops.size(); l++) {
            uint32_t n = (uint32_t)loops[l].size(), a0 = ringStart[k][l], b0 = ringStart[k + 1][l];
            for (uint32_t i = 0; i < n; i++) {
                uint32_t j = (i + 1) % n;
                // outward-facing for CCW outer (and CW holes): (a_i, a_j, b_j), (a_i, b_j, b_i)
                tri(a0 + i, a0 + j, b0 + j);
                tri(a0 + i, b0 + j, b0 + i);
            }
        }
    // Caps: triangulate in 2D, then find each corner's vertex index.
    auto cap = [&](size_t k, bool top) {
        std::vector<Polygon2> hs(rings[k].begin() + 1, rings[k].end());
        std::vector<Vector2> t = triangulate(rings[k][0], hs);
        auto indexOf = [&](Vector2 p) -> int64_t {
            for (size_t l = 0; l < loops.size(); l++)
                for (size_t i = 0; i < rings[k][l].size(); i++)
                    if (rings[k][l][i].x == p.x && rings[k][l][i].y == p.y) return ringStart[k][l] + (uint32_t)i;
            return -1;
        };
        for (size_t i = 0; i + 2 < t.size(); i += 3) {
            int64_t a = indexOf(t[i]), b = indexOf(t[i + 1]), c = indexOf(t[i + 2]);
            if (a < 0 || b < 0 || c < 0) continue;
            // triangulate() gives CCW triangles (seen from +z): right for the top, flipped for the bottom
            if (top) tri((uint32_t)a, (uint32_t)b, (uint32_t)c);
            else tri((uint32_t)a, (uint32_t)c, (uint32_t)b);
        }
    };
    cap(0, false);
    cap(zs.size() - 1, true);

    mesh.Merge();
    Manifold m(mesh);
    if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) {
        error = "Edges/taper too big for this shape (try a smaller size)";
        return Manifold();
    }
    if (m.Volume() < 0) m = m.Mirror({0, 0, 1}).Mirror({0, 0, 1});
    return m;
}


// ---------------------------------------------------------------------------
// Loft: a skin between two closed shapes on different planes.
// ---------------------------------------------------------------------------
// Outlines are drawn with short straight pieces where they are round. This tells the round pieces from the real straight
// ones, and knows the curve they stand in for (for Skin.h).
struct RoundLine {
    std::vector<Vector3> p, along;  // the corners, and which way the curve runs there (only where it is round)
    std::vector<char>    corner;    // a real corner, or an end
    std::vector<char>    round;     // by piece: from each corner to the next
    bool                 closed;

    static constexpr float kTurn = 16.6f * DEG2RAD;  // as in StepWrite.cpp: a round line turns less than this at each corner
    RoundLine(std::vector<Vector3> points, bool loop) : p(std::move(points)), closed(loop) {
        const size_t n = p.size(), pieces = loop ? n : n - 1;
        along.assign(n, Vector3{});
        corner.assign(n, 1);
        round.assign(pieces, 0);
        std::vector<Vector3> d(pieces);
        std::vector<float> len(pieces);
        for (size_t i = 0; i < pieces; i++) {
            d[i] = Vector3Subtract(p[(i + 1) % n], p[i]);
            len[i] = Vector3Length(d[i]);
            d[i] = Vector3Scale(d[i], 1 / std::max(len[i], 1e-9f));
        }
        std::vector<char> bends(n, 0);
        std::vector<float> turn(n, -1);  // (-1: an end)
        for (size_t i = loop ? 0 : 1; i < pieces; i++) {
            const size_t b = (i + pieces - 1) % pieces;
            turn[i] = std::atan2(Vector3Length(Vector3CrossProduct(d[b], d[i])), Vector3DotProduct(d[b], d[i]));
        }
        for (size_t i = loop ? 0 : 1; i < pieces; i++) {
            const size_t b = (i + pieces - 1) % pieces;
            float one = turn[b], two = turn[(i + 1) % n];
            if (one < 0) one = two;
            if (two < 0) two = one;
            // Where something straight runs smoothly into an arc, it turns half as much as at the next corners. More is a small corner.
            const float most = std::max(one, two), may = std::min(one, two) < 1e-3f ? 0.8f * most : 1.6f * most;
            corner[i] = turn[i] > kTurn || turn[i] > std::max(may, 5e-3f);
            bends[i] = !corner[i] && turn[i] > 1e-3f;
            // the way of the circle through the three corners
            along[i] = Vector3Normalize(Vector3Add(Vector3Scale(d[b], len[i]), Vector3Scale(d[i], len[b])));
        }
        // A piece is round when the line bends at one of its ends and goes on with a piece about as long. (An arc's first piece
        // after a small corner bends at its other end.)
        auto like = [&](size_t i, size_t o) { return len[i] < 2.2f * len[o]; };
        for (size_t i = 0; i < pieces; i++) {
            const size_t e = (i + 1) % n;
            round[i] = (bends[i] && like(i, (i + pieces - 1) % pieces)) || (bends[e] && like(i, e));
        }
        // Where a straight piece runs into a round one, the curve starts out along the straight piece
        for (size_t i = loop ? 0 : 1; i < pieces; i++) {
            const size_t b = (i + pieces - 1) % pieces;
            if (!corner[i] && round[b] != round[i]) along[i] = round[b] ? d[i] : d[b];
        }
    }
    // Does a smooth surface along the line have to end here? At a corner, and where something straight runs into something round.
    bool ends(size_t i) const {
        const size_t pieces = round.size(), b = (i + pieces - 1) % pieces;
        return corner[i] || i >= pieces || round[b] != round[i];
    }
    // Where the curve is, a part t of the way along a piece
    Vector3 at(size_t i, float t) const {
        const Vector3 a = p[i], b = p[(i + 1) % p.size()], d = Vector3Subtract(b, a);
        const Vector3 on = Vector3Lerp(a, b, t);
        if (!round[i]) return on;
        const size_t e = (i + 1) % p.size();
        // a piece with a corner at one end is the start of an arc: it leaves that end the way it doesn't come in at the other
        auto mirrored = [&](Vector3 v) { const Vector3 u = Vector3Normalize(d); return Vector3Subtract(Vector3Scale(u, 2 * Vector3DotProduct(u, v)), v); };
        const Vector3 from = corner[i] ? mirrored(along[e]) : along[i], to = corner[e] ? mirrored(along[i]) : along[e];
        const float l = Vector3Length(d), u = 1 - t;
        return Vector3Add(on, Vector3Add(Vector3Scale(Vector3Subtract(Vector3Scale(from, l), d), t * u * u), Vector3Scale(Vector3Subtract(d, Vector3Scale(to, l)), t * t * u)));
    }
};

// `points` spread evenly along the loop, with one right on every corner. curve: the same on the curve that the loop's short
// pieces stand in for, and corners: the ones on (or, with too many, beside) a real corner.
static Polygon2 resample(const Polygon2& loop, int n, Polygon2& curve, std::vector<char>& corners) {
    size_t m = loop.size();
    std::vector<float> acc(m + 1, 0.0f);
    for (size_t i = 0; i < m; i++) acc[i + 1] = acc[i] + Vector2Distance(loop[i], loop[(i + 1) % m]);
    float total = acc[m];
    std::vector<Vector3> flat;
    for (Vector2 q : loop) flat.push_back({q.x, q.y, 0});
    const RoundLine line(flat, true);
    curve.clear();
    corners.assign(n, 0);
    std::vector<std::pair<int, float>> fixed;  // point, and how far along the loop its corner is
    for (size_t i = 0; i < m; i++) {
        if (!line.corner[i]) continue;
        const float at = acc[i] / total * n;
        const int near = std::max((int)std::lround(at), fixed.empty() ? 0 : fixed.back().first + 1);
        if (near < n && std::fabs(near - at) < 1.5f) { corners[near] = 1; fixed.push_back({near, acc[i]}); continue; }
        corners[(int)std::floor(at + 1e-3f) % n] = corners[(int)std::ceil(at - 1e-3f) % n] = 1;
    }
    std::vector<float> stand(n);
    for (int k = 0; k < n; k++) stand[k] = total * k / n;
    for (size_t i = 0; i < fixed.size(); i++) {  // evenly from corner to corner
        const auto [from, a] = fixed[i];
        const int   to = i + 1 < fixed.size() ? fixed[i + 1].first : fixed[0].first + n;
        const float b = i + 1 < fixed.size() ? fixed[i + 1].second : fixed[0].second + total;
        for (int k = from; k < to; k++) { const float d = a + (b - a) * (k - from) / (to - from); stand[k % n] = d >= total ? d - total : d; }
    }
    Polygon2 out;
    size_t seg = 0;
    for (int k = 0; k < n; k++) {
        const float d = stand[k];
        if (d < acc[seg]) seg = 0;
        while (seg + 1 < m && acc[seg + 1] <= d) seg++;
        float len = acc[seg + 1] - acc[seg];
        float t = len > 1e-9f ? (d - acc[seg]) / len : 0.0f;
        out.push_back(Vector2Lerp(loop[seg], loop[(seg + 1) % m], t));
        const Vector3 q = line.at(seg, t);
        curve.push_back({q.x, q.y});
    }
    return out;
}

static Vector3 newellNormal(const std::vector<Vector3>& r) {
    Vector3 n{};
    for (size_t i = 0; i < r.size(); i++) {
        Vector3 a = r[i], b = r[(i + 1) % r.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// The triangles that fill a ring of points (by number), with the outline running the way the ring does.
static std::vector<std::array<uint32_t, 3>> ringTriangles(const Polygon2& ring) {
    const uint32_t n = (uint32_t)ring.size();
    const bool left = signedArea(ring) > 0;
    std::vector<std::array<uint32_t, 3>> out;
    std::map<std::pair<float, float>, uint32_t> number;
    for (uint32_t i = 0; i < n; i++) number.insert({{ring[i].x, ring[i].y}, i});
    const std::vector<Vector2> t = triangulate(ring, {});
    for (size_t i = 0; i + 2 < t.size(); i += 3) {
        uint32_t c[3] = {0, 0, 0};
        for (int k = 0; k < 3; k++) if (auto it = number.find({t[i + k].x, t[i + k].y}); it != number.end()) c[k] = it->second;
        const auto [x, y, z] = c;
        const bool turnsLeft = signedArea({t[i], t[i + 1], t[i + 2]}) > 0;
        if (turnsLeft == left) out.push_back({x, y, z});
        else out.push_back({x, z, y});
    }
    // Points in a row along a straight side can leave a gap or a triangle that is turned over. Then the other way, which can't.
    std::set<std::pair<uint32_t, uint32_t>> open;
    bool whole = out.size() == n - 2;
    for (auto& c : out)
        for (int k = 0; k < 3; k++) {
            const uint32_t a = c[k], b = c[(k + 1) % 3];
            if (!open.erase({b, a})) whole = open.insert({a, b}).second && whole;
        }
    for (auto [a, b] : open) whole = whole && b == (a + 1) % n;
    if (whole) return out;
    out.clear();
    SimplePolygon p;
    for (Vector2 q : ring) p.push_back({q.x, q.y});
    if (!left) std::reverse(p.begin(), p.end());
    for (const manifold::ivec3& c : manifold::Triangulate({p})) {
        if (left) out.push_back({(uint32_t)c[0], (uint32_t)c[1], (uint32_t)c[2]});
        else out.push_back({n - 1 - (uint32_t)c[0], n - 1 - (uint32_t)c[2], n - 1 - (uint32_t)c[1]});
    }
    return out;
}

// How a loft gets from its first shape to its last.
struct LoftWay {
    std::vector<std::vector<Vector3>> rails;   // lines from one shape to another: the skin goes through them
    std::vector<Vector3>              centre;  // or one line that the middle of it follows
    bool  closed = false;                      // on from the last shape to the first
    bool  square[2] = {false, false};          // leaves the first shape, and comes in at the last, square to it (a point: rounded off)
    float pull[2] = {1, 1};                    // how far it keeps to that
};

// A line in space, with a frame that goes along it without turning about it.
struct LoftLine {
    RoundLine            line;
    std::vector<Vector3> along, u;  // at each corner of the line
    explicit LoftLine(const std::vector<Vector3>& p) : line(p, false) {
        const size_t n = p.size();
        for (size_t i = 0; i < n; i++) {
            const bool ends = i == 0 || i + 1 == n;
            // (at an end, the way it leaves is the mirror image of the way it comes in at the next corner)
            Vector3 d = line.along[i];
            if (ends) {
                const size_t piece = i ? n - 2 : 0, other = i ? n - 2 : 1;
                const Vector3 chord = Vector3Normalize(Vector3Subtract(p[piece + 1], p[piece]));
                d = chord;
                if (line.round[piece] && !line.corner[other]) d = Vector3Subtract(Vector3Scale(chord, 2 * Vector3DotProduct(chord, line.along[other])), line.along[other]);
            }
            along.push_back(Vector3Normalize(d));
        }
        u.push_back(Vector3Normalize(Vector3Perpendicular(along[0])));
        for (size_t i = 1; i < n; i++) u.push_back(carried(u[i - 1], p[i - 1], p[i], along[i - 1], along[i]));
    }
    // Two mirrors (double reflection) take a direction from one place on the line to the next
    static Vector3 carried(Vector3 r, Vector3 from, Vector3 to, Vector3 t0, Vector3 t1) {
        auto mirror = [](Vector3 v, Vector3 m) { const float c = Vector3DotProduct(m, m); return c < 1e-14f ? v : Vector3Subtract(v, Vector3Scale(m, 2 * Vector3DotProduct(m, v) / c)); };
        const Vector3 v1 = Vector3Subtract(to, from), r1 = mirror(r, v1), tl = mirror(t0, v1);
        const Vector3 out = mirror(r1, Vector3Subtract(t1, tl));
        return Vector3Normalize(Vector3Subtract(out, Vector3Scale(t1, Vector3DotProduct(out, t1))));
    }
    bool cornered() const {
        for (size_t i = 1; i + 1 < line.p.size(); i++) if (line.corner[i]) return true;
        return false;
    }
    struct Frame { Vector3 o, t, u, v; };
    // `s`: the number of a corner, and how far on to the next one
    Frame at(float s) const {
        const size_t i = std::min((size_t)std::max(s, 0.0f), line.p.size() - 2);
        const float f = std::clamp(s - i, 0.0f, 1.0f);
        Frame q;
        q.o = line.at(i, f);
        q.t = line.round[i] ? Vector3Normalize(Vector3Lerp(along[i], along[i + 1], f)) : Vector3Normalize(Vector3Subtract(line.p[i + 1], line.p[i]));
        q.u = Vector3Lerp(u[i], u[i + 1], f);
        q.u = Vector3Normalize(Vector3Subtract(q.u, Vector3Scale(q.t, Vector3DotProduct(q.u, q.t))));
        q.v = Vector3CrossProduct(q.t, q.u);
        return q;
    }
    // Where it goes through a plane, nearest to `to`. Less than 0: nowhere.
    float through(const SketchPlane& plane, Vector3 to) const {
        float best = 1e30f, out = -1;
        const size_t n = line.p.size();
        for (size_t i = 0; i + 1 < n; i++) {
            const float a = Vector3DotProduct(Vector3Subtract(line.p[i], plane.origin), plane.n), b = Vector3DotProduct(Vector3Subtract(line.p[i + 1], plane.origin), plane.n);
            auto take = [&](float f) { if (const float d = Vector3Distance(line.at(i, f), to); d < best) { best = d; out = i + f; } };
            if (i == 0 && std::fabs(a) < 0.05f) take(0);  // (it may end a hair short of the shape)
            if (i + 2 == n && std::fabs(b) < 0.05f) take(1);
            if ((a > 0) == (b > 0) || a == b) continue;
            // on the curve, not on the piece that stands in for it
            float lo = 0, hi = 1;
            for (int k = 0; k < 24; k++) {
                const float m = (lo + hi) / 2, d = Vector3DotProduct(Vector3Subtract(line.at(i, m), plane.origin), plane.n);
                ((d > 0) == (a > 0) ? lo : hi) = m;
            }
            take((lo + hi) / 2);
        }
        return out;
    }
};

// The triangles that fill the end of a loft with holes. rings: the outline and the holes, that all go the same way round.
// The answer numbers the points of the first ring, then of the second one, and so on. It runs the way the rings do.
static std::vector<std::array<uint32_t, 3>> capTriangles(const std::vector<Polygon2>& rings) {
    if (rings.size() == 1) return ringTriangles(rings[0]);
    const bool left = signedArea(rings[0]) > 0;
    manifold::Polygons in;
    std::vector<uint32_t> number;
    for (size_t l = 0; l < rings.size(); l++) {
        SimplePolygon p;
        const uint32_t n = (uint32_t)rings[l].size(), first = (uint32_t)l * n;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t at = l ? n - 1 - i : i;  // (a hole runs the other way)
            const Vector2 q = rings[l][at];
            p.push_back({left ? q.x : -q.x, q.y});  // (seen from behind when they run to the right)
            number.push_back(first + at);
        }
        in.push_back(p);
    }
    std::vector<std::array<uint32_t, 3>> out;
    for (const manifold::ivec3& c : manifold::Triangulate(in)) out.push_back({number[c[0]], number[c[1]], number[c[2]]});
    return out;
}

// Is this a point in the sketch? A loft can start or end in one.
static const Shape* pointShape(const Feature* sketch, int id) {
    if (sketch) for (const Shape& s : sketch->shapes) if (s.id == id && s.type == ShapeType::Polyline && !s.closed && s.pts.size() == 1) return &s;
    return nullptr;
}

// How many holes a loft gets, and why not when its shapes don't have the same number. (Files from before v1.30 have none.)
static int loftHoles(const Feature& f, const std::vector<std::pair<const Feature*, int>>& secs, std::string& why) {
    if (!f.loftHoles) return 0;
    int n = -1;
    bool point = false, uneven = false;
    for (auto& [sk, shape] : secs) {
        if (pointShape(sk, shape)) { point = true; continue; }
        Polygon2 o;
        std::vector<Polygon2> hs;
        if (!sk || !regionFor(*sk, shape, o, hs)) return 0;
        uneven = uneven || (n >= 0 && n != (int)hs.size());
        n = std::max(n, (int)hs.size());
    }
    if (n <= 0) return 0;
    if (point) why = "The holes in its shapes are left out: a loft that ends in a point can't have any";
    else if (uneven) why = "The holes in its shapes are left out: every shape needs the same number of holes";
    return why.empty() ? n : 0;
}

// Loft through two or more shapes, in order. With more than two the skin bends smoothly through the
// middle ones (Catmull-Rom between matching points). holes: that many holes in every shape go right through it too.
static Manifold makeLoft(const std::vector<std::pair<const Feature*, int>>& secs, int holes, const LoftWay& way, std::string& error, Skins* skins) {
    const int    N = 192;
    const size_t K = secs.size(), spans = way.closed ? K : K - 1, loops = 1 + holes;
    const auto&  rails = way.rails;
    const bool   lined = !way.centre.empty();
    std::vector<char> tip(K, 0);
    // By loop (the outline, then the holes) and shape
    struct Loop {
        std::vector<Polygon2>             flat;             // on the sketch
        std::vector<std::vector<Vector3>> R, smooth;        // in space, and on the curves that the outlines stand in for
        std::vector<Vector3>              c;                // the middle
        std::vector<std::vector<char>>    corners;
        std::vector<int>                  cut;              // where its skin is cut into patches
        std::vector<Vector3>              start, end;       // how the skin leaves the first shape and comes in at the last
        explicit Loop(size_t K) : flat(K), R(K), smooth(K), c(K, Vector3{}), corners(K) {}
    };
    std::vector<Loop> all(loops, Loop(K));
    auto put = [&](Loop& loop, size_t k, const Polygon2& outline) {
        Polygon2 curve;
        loop.flat[k] = resample(orient(outline, true), N, curve, loop.corners[k]);
        for (Vector2 q : curve) loop.smooth[k].push_back(secs[k].first->plane.to3D(q));
        for (Vector2 q : loop.flat[k]) {
            loop.R[k].push_back(secs[k].first->plane.to3D(q));
            loop.c[k] = Vector3Add(loop.c[k], loop.R[k].back());
        }
        loop.c[k] = Vector3Scale(loop.c[k], 1.0f / N);
    };
    for (size_t k = 0; k < K; k++) {
        Polygon2 o;
        std::vector<Polygon2> hs;
        if (const Shape* p = pointShape(secs[k].first, secs[k].second)) {
            if ((k && k + 1 < K) || way.closed) { error = "Only the first or the last of its shapes can be a point"; return Manifold(); }
            tip[k] = 1;
            all[0].c[k] = secs[k].first->plane.to3D(p->pts[0]);
            all[0].R[k] = all[0].smooth[k] = std::vector<Vector3>(N, all[0].c[k]);
            all[0].flat[k] = Polygon2(N, p->pts[0]);
            all[0].corners[k] = std::vector<char>(N, 0);
        } else if (!secs[k].first || !regionFor(*secs[k].first, secs[k].second, o, hs)) {
            error = !secs[k].first ? std::string("One of the sketches it goes through is gone. Edit this and pick the shapes again")
                                   : "Its shape in " + secs[k].first->name + " is gone, or isn't closed any more. Edit this and click another";
            return Manifold();
        } else {
            put(all[0], k, o);
            // Each hole goes to the one that lies most like it in the next shape
            std::vector<Polygon2> left(hs.begin(), hs.begin() + std::min<size_t>(holes, hs.size()));
            for (int h = 0; h < holes; h++) {
                size_t best = 0;
                float nearest = 1e30f;
                for (size_t j = 0; k && j < left.size(); j++) {
                    Vector3 mid{};
                    for (Vector2 q : left[j]) mid = Vector3Add(mid, Vector3Scale(secs[k].first->plane.to3D(q), 1.0f / left[j].size()));
                    const float d = Vector3Distance(Vector3Subtract(mid, all[0].c[k]), Vector3Subtract(all[h + 1].c[k - 1], all[0].c[k - 1]));
                    if (d < nearest) { nearest = d; best = j; }
                }
                put(all[h + 1], k, left[best]);
                left.erase(left.begin() + best);
            }
        }
        if (k > 0 && secs[k].first->id == secs[k - 1].first->id) { error = "Pick each shape from a different sketch"; return Manifold(); }
    }
    if (tip[0] && tip[K - 1] && K == 2) { error = "One of the two has to be a shape, not a point"; return Manifold(); }
    if (way.closed && K < 3) { error = "A closed loft needs at least three shapes"; return Manifold(); }
    const std::vector<Vector3> c = all[0].c;
    for (size_t k = 0; k < spans; k++) {
        const Vector3 d = Vector3Subtract(c[(k + 1) % K], c[k]);
        if (Vector3Length(d) < 1e-3f || (!lined && std::fabs(Vector3DotProduct(Vector3Normalize(d), secs[k + 1 < K && tip[k] ? k + 1 : k].first->plane.n)) < 0.02f)) {
            error = "The shapes need some distance between them (put them on different planes)";
            return Manifold();
        }
    }
    // With a line in the middle everything is worked out as seen from that line, going along it.
    std::unique_ptr<LoftLine> middle;
    std::vector<float> stop(K, 0);
    std::vector<LoftLine::Frame> frames(K);
    if (lined) {
        middle = std::make_unique<LoftLine>(way.centre);
        if (middle->cornered()) { error = "The centre line has a sharp corner. Round it in its sketch (Fillet)"; return Manifold(); }
        for (size_t k = 0; k < K; k++) {
            stop[k] = middle->through(secs[k].first->plane, c[k]);
            if (stop[k] < 0) { error = "The centre line doesn't reach the plane of " + secs[k].first->name + ". It has to go from the first shape to the last"; return Manifold(); }
            frames[k] = middle->at(stop[k]);
            for (Loop& l : all)
                for (auto* ring : {&l.R[k], &l.smooth[k]})
                    for (Vector3& p : *ring) {
                        const Vector3 d = Vector3Subtract(p, frames[k].o);
                        p = {Vector3DotProduct(d, frames[k].u), Vector3DotProduct(d, frames[k].v), Vector3DotProduct(d, frames[k].t)};
                    }
        }
        for (size_t k = 1; k < K; k++)
            if ((stop[k] - stop[k - 1]) * (stop[K - 1] - stop[0]) <= 0) { error = "The centre line has to go through the shapes in their order"; return Manifold(); }
        for (Loop& l : all)
            for (size_t k = 0; k < K; k++) {
                l.c[k] = {};
                for (Vector3 p : l.R[k]) l.c[k] = Vector3Add(l.c[k], Vector3Scale(p, 1.0f / N));
            }
    }
    auto dirAt = [&](size_t k) -> Vector3 {
        if (lined) return {0, 0, stop[K - 1] > stop[0] ? 1.0f : -1.0f};
        if (way.closed) return Vector3Subtract(c[(k + 1) % K], c[(k + K - 1) % K]);
        return k + 1 < K ? Vector3Subtract(c[k + 1], c[k]) : Vector3Subtract(c[k], c[k - 1]);
    };
    // Every ring turns the same way around the direction of travel, and each starts where the one
    // before it starts, so the skin doesn't twist.
    for (Loop& l : all)
        for (size_t k = 0; k < K; k++) {
            if (tip[k]) continue;
            if (Vector3DotProduct(newellNormal(l.R[k]), dirAt(k)) < 0) {
                std::reverse(l.R[k].begin(), l.R[k].end());
                std::reverse(l.flat[k].begin(), l.flat[k].end());
                std::reverse(l.smooth[k].begin(), l.smooth[k].end());
                std::reverse(l.corners[k].begin(), l.corners[k].end());
            }
            if (k == 0 || tip[k - 1]) continue;
            int shift = 0;
            float best = 1e30f;
            for (int sh = 0; sh < N; sh++) {
                float sum = 0;
                for (int i = 0; i < N; i += 4)
                    sum += Vector3DistanceSqr(Vector3Subtract(l.R[k - 1][i], l.c[k - 1]), Vector3Subtract(l.R[k][(i + sh) % N], l.c[k]));
                if (sum < best) { best = sum; shift = sh; }
            }
            std::rotate(l.R[k].begin(), l.R[k].begin() + shift, l.R[k].end());
            std::rotate(l.flat[k].begin(), l.flat[k].begin() + shift, l.flat[k].end());
            std::rotate(l.smooth[k].begin(), l.smooth[k].begin() + shift, l.smooth[k].end());
            std::rotate(l.corners[k].begin(), l.corners[k].begin() + shift, l.corners[k].end());
        }
    for (Loop& l : all) {
        std::vector<char> cuts(N, 0);
        for (auto& one : l.corners) for (int i = 0; i < N; i++) cuts[i] |= one[i];
        l.cut = ringCuts(cuts);
    }
    // The ways it leaves the first shape and comes in at the last. Seen from a line in the middle square to the shape is along the
    // line, so nothing changes there.
    const bool square[2] = {way.square[0] && !way.closed, way.square[1] && !way.closed};
    auto leaves = [&](const Loop& l, const std::vector<std::vector<Vector3>>& R, int side, int i) -> Vector3 {
        const size_t k = side ? K - 1 : 0, next = side ? K - 2 : 1;
        if (tip[k]) {  // rounded off: out to the sides, as a quarter of a circle starts
            Vector3 out = Vector3Subtract(R[next][i], l.c[next]);
            if (!lined) { const Vector3 n = Vector3Normalize(newellNormal(R[next])); out = Vector3Subtract(out, Vector3Scale(n, Vector3DotProduct(n, out))); }
            return Vector3Scale(out, 1.6569f * way.pull[side] * (side ? -1 : 1));
        }
        if (lined) return {};
        Vector3 n = secs[k].first->plane.n;
        if (Vector3DotProduct(n, dirAt(k)) < 0) n = Vector3Negate(n);
        return Vector3Scale(n, way.pull[side] * std::fabs(Vector3DotProduct(n, Vector3Subtract(c[k], c[next]))));
    };
    // Rings in between keep the triangles small, so the skin shades smoothly.
    const bool plain = rails.empty() && !lined && !square[0] && !square[1] && !way.closed;
    const int levels = way.closed ? 24 : !plain ? 40 : K > 2 ? 16 : 12;
    // Where each rail meets the shapes: the number of the point there on the ring (less than 0: it doesn't come there)
    const std::vector<std::vector<Vector3>>& outer = all[0].R;
    std::vector<std::vector<float>> meets(rails.size(), std::vector<float>(K, -1));
    for (size_t q = 0; q < rails.size(); q++) {
        int touched = 0;
        float nearest = 1e30f;
        for (size_t k = 0; k < K; k++) {
            float best = 1e30f;
            for (size_t p = 0; p + 1 < rails[q].size(); p++)
                for (int i = 0; i < N; i++) {
                    const Vector3 a = rails[q][p], ab = Vector3Subtract(rails[q][p + 1], a);
                    const float t = Clamp(Vector3DotProduct(Vector3Subtract(outer[k][i], a), ab) / std::max(Vector3DotProduct(ab, ab), 1e-12f), 0, 1);
                    const float d = Vector3Distance(outer[k][i], Vector3Add(a, Vector3Scale(ab, t)));
                    if (d < best) { best = d; meets[q][k] = (float)i; }
                }
            // (the ring has a point every so often: as near as half of that is on it)
            float step = 0;
            for (int i = 0; i < N; i++) step = std::max(step, Vector3Distance(outer[k][i], outer[k][(i + 1) % N]));
            if (best > 0.55f * step + 0.05f) { nearest = std::min(nearest, best); meets[q][k] = -1; }
            else touched++;
        }
        if (touched < 2) {
            char far[32];
            std::snprintf(far, sizeof far, "%.2f", nearest);
            error = (rails.size() > 1 ? "Rail " + std::to_string(q + 1) : std::string("The rail")) + " has to start on the edge of one shape and end on the edge of another. It is " + far + " mm off";
            return Manifold();
        }
        // In a point it is on all of the ring: the place it has in the shape beside it
        for (size_t k : {(size_t)0, K - 1}) if (tip[k] && meets[q][k] >= 0) meets[q][k] = meets[q][k ? k - 1 : 1];
    }
    // Moves a ring between shapes k and k + 1 (t of the way) onto the rails
    auto onRails = [&](std::vector<Vector3>& ring, size_t k, float t, const std::vector<std::vector<Vector3>>& rails) {
        Vector3 mid{0, 0, 0};
        for (const Vector3& p : ring) mid = Vector3Add(mid, Vector3Scale(p, 1.0f / N));
        const size_t next = (k + 1) % K;
        Vector3 na = secs[tip[k] ? next : k].first->plane.n, nb = secs[tip[next] ? k : next].first->plane.n;
        if (Vector3DotProduct(na, dirAt(k)) < 0) na = Vector3Negate(na);
        if (Vector3DotProduct(nb, dirAt(k)) < 0) nb = Vector3Negate(nb);
        const Vector3 n = Vector3Normalize(Vector3Lerp(na, nb, t));
        std::vector<std::pair<float, Vector3>> pulls;  // place on the ring, and how far it has to go
        for (size_t q = 0; q < rails.size(); q++) {
            float a = meets[q][k], b = meets[q][next];
            if (a < 0 || b < 0) continue;
            if (b - a > N / 2) b -= N;
            if (a - b > N / 2) b += N;
            float at = std::fmod(a + (b - a) * t + N, (float)N);
            const Vector3 is = Vector3Lerp(ring[(int)at % N], ring[((int)at + 1) % N], at - std::floor(at));
            float best = 1e30f;
            Vector3 to = is;
            for (size_t p = 0; p + 1 < rails[q].size(); p++) {
                const float da = Vector3DotProduct(Vector3Subtract(rails[q][p], mid), n), db = Vector3DotProduct(Vector3Subtract(rails[q][p + 1], mid), n);
                if ((da > 0) == (db > 0) && da != 0) continue;
                const Vector3 x = std::fabs(da - db) < 1e-9f ? rails[q][p] : Vector3Lerp(rails[q][p], rails[q][p + 1], da / (da - db));
                if (const float d = Vector3Distance(x, is); d < best) { best = d; to = x; }
            }
            pulls.push_back({at, Vector3Subtract(to, is)});
        }
        if (pulls.empty()) return;
        std::sort(pulls.begin(), pulls.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        const size_t P = pulls.size();
        for (int i = 0; i < N; i++) {
            if (P == 1) {  // all of it goes along, less and less towards the far side
                float d = std::fabs(i - pulls[0].first);
                d = std::min(d, N - d);
                ring[i] = Vector3Add(ring[i], Vector3Scale(pulls[0].second, 0.5f + 0.5f * std::cos(2 * PI * d / N)));
                continue;
            }
            size_t next = 0;
            while (next < P && pulls[next].first <= i) next++;
            const auto &a = pulls[(next + P - 1) % P], &b = pulls[next % P];
            float gap = b.first - a.first, past = i - a.first;
            if (gap <= 0) gap += N;
            if (past < 0) past += N;
            const float w = 0.5f - 0.5f * std::cos(PI * std::clamp(past / gap, 0.0f, 1.0f));
            ring[i] = Vector3Add(ring[i], Vector3Lerp(a.second, b.second, w));
        }
    };
    // from p1 to p2, leaving along m1 and coming in along m2
    auto bent = [](Vector3 p1, Vector3 p2, Vector3 m1, Vector3 m2, float t) {
        const float t2 = t * t, t3 = t2 * t;
        Vector3 r{};
        auto add = [&](Vector3 v, float w) { r = Vector3Add(r, Vector3Scale(v, w)); };
        add(p1, 2 * t3 - 3 * t2 + 1);
        add(m1, t3 - 2 * t2 + t);
        add(p2, -2 * t3 + 3 * t2);
        add(m2, t3 - t2);
        return r;
    };
    auto cr = [](Vector3 p0, Vector3 p1, Vector3 p2, Vector3 p3, float t) {
        float t2 = t * t, t3 = t2 * t;
        Vector3 r{};
        auto add = [&](Vector3 v, float w) { r = Vector3Add(r, Vector3Scale(v, w)); };
        add(p0, -0.5f * t3 + t2 - 0.5f * t);
        add(p1, 1.5f * t3 - 2.5f * t2 + 1);
        add(p2, -1.5f * t3 + 2 * t2 + 0.5f * t);
        add(p3, 0.5f * t3 - 0.5f * t2);
        return r;
    };
    // The ring at step l of the way from shape k to the next, before the rails
    auto between = [&](const Loop& loop, const std::vector<std::vector<Vector3>>& R, size_t k, int l) {
        const float t = (float)l / levels;
        const size_t next = (k + 1) % K;
        const bool first = !way.closed && k == 0, last = !way.closed && k + 2 == K;
        std::vector<Vector3> ring(N);
        for (int i = 0; i < N; i++) {
            const Vector3 p1 = R[k][i], p2 = R[next][i], d = Vector3Subtract(p2, p1);
            if (l == 0) { ring[i] = p1; continue; }
            if ((first && square[0]) || (last && square[1])) {
                Vector3 m1 = first ? square[0] ? leaves(loop, R, 0, i) : d : Vector3Scale(Vector3Subtract(p2, R[k - 1][i]), 0.5f);
                Vector3 m2 = last ? square[1] ? leaves(loop, R, 1, i) : d : Vector3Scale(Vector3Subtract(R[k + 2][i], p1), 0.5f);
                // an end that is free doesn't bend there
                if (first && !square[0]) m1 = Vector3Scale(Vector3Subtract(Vector3Scale(d, 3), m2), 0.5f);
                if (last && !square[1]) m2 = Vector3Scale(Vector3Subtract(Vector3Scale(d, 3), m1), 0.5f);
                ring[i] = bent(p1, p2, m1, m2, t);
                continue;
            }
            if (K == 2) { ring[i] = Vector3Lerp(p1, p2, t); continue; }
            const Vector3 p0 = !first ? R[(k + K - 1) % K][i] : Vector3Subtract(Vector3Scale(p1, 2), p2);
            const Vector3 p3 = !last ? R[(k + 2) % K][i] : Vector3Subtract(Vector3Scale(p2, 2), p1);
            ring[i] = cr(p0, p1, p2, p3, t);
        }
        return ring;
    };
    auto placed = [&](std::vector<Vector3> ring, size_t k, int l) {  // off the line in the middle, back into space
        if (!lined) return ring;
        const LoftLine::Frame f = l ? middle->at(stop[k] + (stop[k + 1] - stop[k]) * l / levels) : frames[k];
        for (Vector3& p : ring) p = Vector3Add(f.o, Vector3Add(Vector3Scale(f.u, p.x), Vector3Add(Vector3Scale(f.v, p.y), Vector3Scale(f.t, p.z))));
        return ring;
    };
    auto ringAt = [&](size_t q, bool curves, const std::vector<std::vector<Vector3>>& rails, size_t k, int l) {
        const Loop& loop = all[q];
        std::vector<Vector3> ring = between(loop, curves ? loop.smooth : loop.R, k, l);
        if (l && !rails.empty()) {
            if (q == 0) onRails(ring, k, (float)l / levels, rails);
            else {  // a hole goes along with the outside, as a whole
                const std::vector<Vector3> was = between(all[0], curves ? all[0].smooth : all[0].R, k, l);
                std::vector<Vector3> is = was;
                onRails(is, k, (float)l / levels, rails);
                Vector3 off{};
                for (int i = 0; i < N; i++) off = Vector3Add(off, Vector3Scale(Vector3Subtract(is[i], was[i]), 1.0f / N));
                for (Vector3& p : ring) p = Vector3Add(p, off);
            }
        }
        return placed(std::move(ring), k, l);
    };
    auto lastRing = [&](size_t q, bool curves) { return way.closed ? ringAt(q, curves, rails, 0, 0) : placed(curves ? all[q].smooth[K - 1] : all[q].R[K - 1], K - 1, 0); };

    auto skin = std::make_shared<Skin>();
    // Between two circles in line it is a cone, and saving sees that
    auto isCone = [&](const Loop& l) {
        if (K != 2 || !plain || tip[0] || tip[1]) return false;
        bool cone = std::fabs(Vector3DotProduct(secs[0].first->plane.n, secs[1].first->plane.n)) > 0.999999f;
        const Vector3 axis = Vector3Normalize(Vector3Subtract(l.c[1], l.c[0]));
        for (size_t k = 0; k < K && cone; k++) {
            const float r = Vector3Distance(l.smooth[k][0], l.c[k]);
            cone = Vector3Length(Vector3CrossProduct(axis, secs[k].first->plane.n)) < 1e-4f;
            for (Vector3 q : l.smooth[k]) cone = cone && std::fabs(Vector3Distance(q, l.c[k]) - r) < 1e-3f;
        }
        return cone;
    };
    manifold::MeshGL mesh;
    mesh.numProp = 3;
    auto tri = [&](uint32_t x, uint32_t y, uint32_t z) {
        if (x == y || y == z || z == x) return;
        mesh.triVerts.push_back(x); mesh.triVerts.push_back(y); mesh.triVerts.push_back(z);
    };
    // Rails and a line in the middle are drawn with short pieces too: the curves they stand in for
    std::vector<std::vector<Vector3>> curves;
    bool even = !tip[0] && !tip[K - 1];
    for (const auto& rail : rails) {
        const RoundLine line(rail, false);
        curves.push_back({rail[0]});
        for (size_t i = 0; i + 1 < rail.size(); i++) {
            even = even && (i == 0 || !line.corner[i]);
            for (int j = 1; j <= 8; j++) curves.back().push_back(line.at(i, j / 8.0f));
        }
    }
    const uint32_t rings = (uint32_t)spans * levels;
    std::vector<std::vector<uint32_t>> ends[2];  // by loop: the points of its first ring, and of its last
    for (size_t q = 0; q < loops; q++) {
        const Loop& loop = all[q];
        const std::vector<int>& cut = loop.cut;
        const uint32_t patch0 = (uint32_t)skin->patches.size(), wide = (uint32_t)cut.size() - 1;
        std::vector<uint32_t> patchAt(N);
        for (uint32_t g = 0; g < wide; g++) for (int i = cut[g]; i < cut[g + 1]; i++) patchAt[i % N] = g;
        if (tip[0] || tip[K - 1]) skin->patches.resize(patch0 + (plain ? 1 : spans) * wide);  // (a cone, a pyramid, or flat pieces)
        else if (plain) {
            const bool cone = isCone(loop);
            for (uint32_t g = 0; g < wide; g++) {
                SkinPatch patch;
                patch.way = cone ? SkinPatch::Known : K == 2 ? SkinPatch::Ruled : SkinPatch::Flowing;
                patch.rows = (int)K;
                patch.cols = cut[g + 1] - cut[g] + 1;
                patch.band[0] = (int)q;
                patch.band[1] = (int)(patch0 + g);
                for (auto& ring : loop.smooth)
                    for (int i = cut[g]; i <= cut[g + 1]; i++) patch.at.push_back({ring[i % N].x, ring[i % N].y, ring[i % N].z});
                skin->patches.push_back(patch);
            }
        } else if (even) {
            // There is no short way to write this surface down: it goes through all the rings. (A rail with a corner in it: left as
            // flat pieces.)
            std::vector<std::vector<Vector3>> net;
            std::vector<int> joints = {0};
            for (size_t k = 0; k < spans; k++) {
                for (int l = 0; l < levels; l++) net.push_back(ringAt(q, true, curves, k, l));
                joints.push_back((int)net.size());
            }
            net.push_back(lastRing(q, true));
            addNet(*skin, joints, cut, [&](int row, int col) { const Vector3 p = net[row][col % N]; return manifold::vec3(p.x, p.y, p.z); });
        } else
            skin->patches.resize(patch0 + spans * wide);
        // The points, ring after ring. A point at the end is only there once, and a closed loft ends in the ring it began with.
        std::vector<std::vector<uint32_t>> at;
        for (uint32_t row = 0; row <= rings; row++) {
            if (row == rings && way.closed) { at.push_back(at[0]); break; }
            const std::vector<Vector3> ring = row == rings ? lastRing(q, false) : ringAt(q, false, rails, row / levels, row % levels);
            const bool one = (row == 0 && tip[0]) || (row == rings && tip[K - 1]);
            at.push_back({});
            for (int i = 0; i < N; i++) {
                if (!one || i == 0) mesh.vertProperties.insert(mesh.vertProperties.end(), {ring[i].x, ring[i].y, ring[i].z});
                at.back().push_back((uint32_t)(mesh.vertProperties.size() / 3 - 1));
            }
        }
        for (uint32_t row = 0; row < rings; row++)
            for (int i = 0; i < N; i++) {
                const uint32_t a = at[row][i], b = at[row][(i + 1) % N], c = at[row + 1][(i + 1) % N], d = at[row + 1][i];
                if (q == 0) { tri(a, b, c); tri(a, c, d); }
                else        { tri(a, c, b); tri(a, d, c); }  // (the inside of a hole)
                mesh.faceID.resize(mesh.triVerts.size() / 3, patch0 + patchAt[i] + (plain ? 0 : row / levels * wide));
            }
        ends[0].push_back(at.front());
        ends[1].push_back(at.back());
    }
    // The ends, each facing out of the part.
    for (int side = 0; side < 2 && !way.closed; side++) {
        const size_t k = side ? K - 1 : 0;
        if (tip[k]) continue;
        std::vector<Polygon2> flat;
        for (const Loop& l : all) flat.push_back(l.flat[k]);
        auto number = [&](uint32_t i) { return ends[side][i / N][i % N]; };
        for (auto [x, y, z] : capTriangles(flat)) {
            if (side) tri(number(x), number(y), number(z));
            else tri(number(x), number(z), number(y));
        }
        mesh.faceID.resize(mesh.triVerts.size() / 3, (uint32_t)skin->patches.size() + side);
    }
    wear(mesh, skin, skins);
    Manifold m(mesh);
    if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) {
        error = "Could not loft between these shapes";
        return Manifold();
    }
    if (m.Volume() < 0) { error = "Could not loft between these shapes"; return Manifold(); }
    // A hole that comes out through the side, or into another one: seen in the rings on the way
    for (uint32_t row = levels / 4; holes && row < rings; row += levels / 4) {
        std::vector<Polygon2> flat(loops);
        Vector3 o{}, n{}, u{};
        for (size_t q = 0; q < loops && error.empty(); q++) {
            const std::vector<Vector3> ring = ringAt(q, false, rails, row / levels, row % levels);
            if (q == 0) { o = ring[0]; n = Vector3Normalize(newellNormal(ring)); u = Vector3Normalize(Vector3Perpendicular(n)); }
            const Vector3 v = Vector3CrossProduct(n, u);
            for (Vector3 p : ring) { const Vector3 d = Vector3Subtract(p, o); flat[q].push_back({Vector3DotProduct(d, u), Vector3DotProduct(d, v)}); }
            for (size_t j = 0; j < q; j++)
                for (int i = 0; i < N; i += 2)
                    if (pointInPolygon(flat[q][i], flat[j]) != (j == 0) || (j && pointInPolygon(flat[j][i], flat[q]))) error = "On its way a hole runs into the outside or into another hole";
        }
    }
    return error.empty() ? m : Manifold();
}

// ---------------------------------------------------------------------------
// Hole: a drilled hole at a sketch circle, optionally with a counterbore or countersink.
// ---------------------------------------------------------------------------
// The line of an edge on the plane of a hole: a point on it, and the way into the face.
bool holeEdge(const EdgeRef& e, const SketchPlane& p, Vector2& on, Vector2& in) {
    on = p.to2D(e.a);
    Vector2 d = Vector2Subtract(p.to2D(e.b), on);
    if (Vector2Length(d) < 0.02f * Vector3Distance(e.a, e.b) || Vector2Length(d) < 1e-6f) return false;  // it stands straight up
    d = Vector2Normalize(d);
    // The face beside the hole's own one tells which side the material is on: it looks away from it, or (at the
    // foot of a wall) along the free part of the face.
    const bool first = Vector3DotProduct(e.n1, p.n) >= Vector3DotProduct(e.n2, p.n);
    Vector3 beside = first ? e.n2 : e.n1;
    Vector2 out = {Vector3DotProduct(beside, p.u), Vector3DotProduct(beside, p.v)};
    in = {-d.y, d.x};
    if ((Vector2DotProduct(in, out) > 0) != e.concave) in = Vector2Negate(in);
    return true;
}

// Where the middle of a hole goes: `at`, moved so it lies off1 / off2 from the edges (one or two of them), into the face.
static bool holeFromEdges(const std::vector<EdgeRef>& edges, const float off[2], const SketchPlane& p, Vector2& at, std::string& error) {
    struct Line { Vector2 on, in; } lines[2];
    const size_t count = std::min<size_t>(edges.size(), 2);
    for (size_t k = 0; k < count; k++)
        if (!holeEdge(edges[k], p, lines[k].on, lines[k].in)) { error = "Edge " + std::to_string(k + 1) + " stands straight up from the face: pick one that runs along it"; return false; }
    auto miss = [&](int k) { return off[k] - Vector2DotProduct(Vector2Subtract(at, lines[k].on), lines[k].in); };
    if (count == 1) at = Vector2Add(at, Vector2Scale(lines[0].in, miss(0)));
    if (count == 2) {
        Vector2 a = lines[0].in, b = lines[1].in;
        float det = a.x * b.y - a.y * b.x, ma = miss(0), mb = miss(1);
        if (std::fabs(det) < 0.01f) { error = "The two edges run the same way: pick one that crosses the other"; return false; }
        at = Vector2Add(at, {(ma * b.y - mb * a.y) / det, (a.x * mb - b.x * ma) / det});
    }
    return true;
}

// A bolt that turns right as it goes along +z, from z = 0 to `length`: a thread, or what one is cut out of a hole with. Only
// the corners of the profile are points. seg: points in a turn (a multiple of 4).
static Manifold threadCutter(double rMajor, double rMinor, double pitch, double length, int seg, Skins* skins) {
    const int turns = (int)std::ceil(length / pitch) + 3;
    // Rows wind round the axis, four for each turn: root, crest, crest, root. The last point of a row meets the
    // first one of the row a turn higher up. The first and the last turn are plain, and are cut off afterwards.
    const double along[4] = {-3.0 / 8, -1.0 / 16, 1.0 / 16, 3.0 / 8};
    const int rows = 4 * turns;
    manifold::MeshGL mesh;
    mesh.numProp = 3;
    auto point = [&](double x, double y, double z) {
        mesh.vertProperties.insert(mesh.vertProperties.end(), {(float)x, (float)y, (float)z});
        return (uint32_t)(mesh.vertProperties.size() / 3 - 1);
    };
    std::vector<std::vector<uint32_t>> at(seg + 1);
    for (int i = 0; i < seg; i++)
        for (int k = 0; k < (i ? rows : rows + 4); k++) {
            const int t = k / 4, j = k % 4;
            const double r = (j == 1 || j == 2) && t >= 1 && t < turns ? rMajor : rMinor, a = 2 * PI * i / seg;
            at[i].push_back(point(r * std::cos(a), r * std::sin(a), pitch * (t + along[j] + (double)i / seg - 2)));
        }
    at[seg].assign(at[0].begin() + 4, at[0].end());
    const uint32_t low = point(0, 0, -3 * pitch), high = point(0, 0, pitch * turns);
    // The smooth surfaces: each side of the profile, half a turn long
    auto skin = std::make_shared<Skin>();
    std::vector<int> sides;
    for (int k = 0; k < rows; k++) sides.push_back(k);
    const uint32_t patch = addNet(*skin, {0, seg / 2, seg}, sides, [&](int i, int k) {
        const int t = k / 4, j = k % 4;
        const double r = (j == 1 || j == 2) && t >= 1 && t < turns ? rMajor : rMinor, a = 2 * PI * i / seg;
        return manifold::vec3(r * std::cos(a), r * std::sin(a), pitch * (t + along[j] + (double)i / seg - 2));
    }), flat = (uint32_t)skin->patches.size();
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t face) { mesh.triVerts.insert(mesh.triVerts.end(), {a, b, c}); mesh.faceID.push_back(face); };
    for (int i = 0; i < seg; i++) {
        for (int k = 0; k + 1 < rows; k++) {
            const uint32_t face = patch + (i < seg / 2 ? 0 : rows - 1) + k;
            tri(at[i][k], at[i + 1][k], at[i + 1][k + 1], face);
            tri(at[i][k], at[i + 1][k + 1], at[i][k + 1], face);
        }
        tri(low, at[i + 1][0], at[i][0], flat);
        tri(high, at[i][rows - 1], at[i + 1][rows - 1], flat + 1);
    }
    for (int k = 0; k < 4; k++) {  // the step where a turn ends
        tri(low, at[0][k], at[0][k + 1], flat + 2);
        tri(high, at[0][rows + k], at[0][rows + k - 1], flat + 3);
    }
    wear(mesh, skin, skins);
    return Manifold(mesh).TrimByPlane({0, 0, 1}, 0).TrimByPlane({0, 0, -1}, -length);
}

// One hole, drilled along +z from the face at z = 0. reach: how far a through hole has to go at most.
// up: where up is, seen along the hole (nothing: the hole itself goes up or down).
static Manifold drillShape(const Feature& f, double diameter, double reach, manifold::vec2 up, std::string& error, Skins* skins) {
    double r = diameter / 2;
    if (r <= 0.01) { error = "The circle is too small"; return Manifold(); }
    double depth = f.holeThrough ? 20000.0 : std::fabs(f.distance);
    if (depth < 1e-3) { error = "Depth is zero"; return Manifold(); }
    const int seg = 64;
    const double lift = 0.05;  // start just above the face so it cuts cleanly
    const bool thread = holeThreaded(f);
    const bool sideways = linalg::length(up) > 0.5;
    const int roof = sideways ? f.holeRoof : 0;
    if (linalg::length(up) > 1e-6) up = linalg::normalize(up);
    Manifold m;
    double bore = r, start = 0;  // the hole inside the thread, and where the thread starts
    if (thread) {
        const double pitch = f.pitch, room = f.clearance, deep = threadDepth(pitch);
        if (pitch < 0.2) { error = "Pitch must be at least 0.2 mm"; return Manifold(); }
        if (deep > r * 0.8) { error = "The pitch is too big for this screw"; return Manifold(); }
        if (room < 0 || room > deep * 0.8) { error = "The room must be from 0 to " + std::string(TextFormat("%.2f", deep * 0.8)) + " mm, or the screw falls through"; return Manifold(); }
        if (!f.threadPlain) r += room;
        bore = r - deep;
        if (f.holeThrough) depth = std::max(reach, 0.0) + 1;
        if (f.holeType == 1 || f.holeType == 3) start = std::max(0.0, (double)f.holeDepth2);
        if (depth - start < pitch) { error = "The hole is too shallow for a thread: make it deeper"; return Manifold(); }
        if ((depth - start) / pitch > 500) { error = "That is over 500 turns of thread: use a depth, or a bigger pitch"; return Manifold(); }
        // 45 degrees at the mouth: the screw finds its way in, and the first turn has no thin edge that prints badly
        const double lead = deep + 0.05 * pitch;
        if (f.threadPlain) m = Manifold::Cylinder(depth - start + lift, bore, bore, seg).Translate({0, 0, start - lift});
        else m = threadCutter(r, bore, pitch, depth - start + lift, seg, skins).Translate({0, 0, start - lift}) +
            Manifold::Cylinder(lead + lift, bore + lead + lift, bore, seg).Translate({0, 0, start - lift});
    } else {
        // Built along +z (the drilling direction), from z = -lift.
        m = print::bore(r, depth + lift, roof, up, seg).Translate({0, 0, -lift});
    }
    if (!f.holeThrough && f.holeTip > 0) {  // the cone the drill's point leaves
        if (f.holeTip < 10 || f.holeTip > 179) { error = "The drill point must be between 10 and 179 degrees"; return Manifold(); }
        double h = bore / std::tan(f.holeTip * DEG2RAD / 2);
        m = m + Manifold::Cylinder(h, bore, 0, seg).Translate({0, 0, depth});
    }
    double r2 = std::max((double)f.holeD2 / 2, r);
    if ((f.holeType == 1 || f.holeType == 3) && f.holeDepth2 > 0) {
        double d2 = std::min((double)f.holeDepth2, depth);
        if (f.holeSkin > 0 && d2 + f.holeSkin < depth) m = m.TrimByPlane({0, 0, 1}, d2 + f.holeSkin);
        m = m + (f.holeType == 3 ? print::nutPocket(2 * r2, d2 + lift, sideways ? up : manifold::vec2(1, 0)) : print::bore(r2, d2 + lift, roof, up, seg)).Translate({0, 0, -lift});
    } else if (f.holeType == 2 && r2 > r) {
        if (f.holeSink < 10 || f.holeSink > 170) { error = "The countersink must be between 10 and 170 degrees"; return Manifold(); }
        double slope = std::tan(f.holeSink * DEG2RAD / 2);
        double h = (r2 - bore) / slope;
        m = m + Manifold::Cylinder(h + lift, r2 + lift * slope, bore, seg).Translate({0, 0, -lift});
    }
    return m;
}

// All the holes of a Hole step. placed: where their middles are, when they are measured from edges.
static Manifold makeHole(const Feature& f, const Feature& sk, const std::vector<Vector2>* placed, double reach, std::string& error, Skins* skins) {
    std::map<float, Manifold> sizes;  // circles of one size share the same shape
    std::vector<Manifold> all;
    for (int k = 0; k < holeCount(f); k++) {
        const Shape* c = nullptr;
        for (const Shape& s : sk.shapes)
            if (s.id == holeShape(f, k)) c = &s;
        if (!c) { error = holeCount(f) > 1 ? "The circle of hole " + std::to_string(k + 1) + " is gone from " + sk.name : "Its circle is gone from " + sk.name + ". Edit this and click another"; return Manifold(); }
        if (c->type != ShapeType::Circle) { error = "A hole needs a circle"; return Manifold(); }
        const float dia = f.holeDia > 0 ? f.holeDia : c->diameter;
        auto it = sizes.find(dia);
        if (it == sizes.end()) it = sizes.emplace(dia, drillShape(f, dia, reach, {sk.plane.u.y, sk.plane.v.y * (holeThreaded(f) && !f.holeFlip ? -1 : 1)}, error, skins)).first;
        if (!error.empty()) return Manifold();
        Vector2 at = placed && k < (int)placed->size() ? (*placed)[k] : c->pos;
        // Drill against the sketch normal (into the face it sits on), unless flipped. A thread is turned over instead
        // of mirrored, or it would wind the wrong way.
        if (!holeThreaded(f) || f.holeFlip) {
            Manifold m = it->second.Translate({at.x, at.y, 0});
            all.push_back(f.holeFlip ? m : m.Mirror({0, 0, 1}));
        } else
            all.push_back(it->second.Rotate(180, 0, 0).Translate({at.x, at.y, 0}));
    }
    const SketchPlane& p = sk.plane;
    Manifold m = all.size() == 1 ? all[0] : Manifold::BatchBoolean(all, manifold::OpType::Add);
    return m.Transform(frame(p.u, p.v, p.n, p.origin));
}

// ---------------------------------------------------------------------------
// Thread: a metric (60 degree) screw thread. In files from before this was made with threadCutter it is a ring-by-ring mesh
// around the z axis, that goes along its crests in small steps.
// ---------------------------------------------------------------------------
static Manifold oldThreadRod(double rMajor, double pitch, double length) {
    const int seg = 64;                                    // points per turn
    const double depth = 0.5413 * pitch;                   // 5/8 of the sharp-V height: 60 degree flanks
    const double rMinor = rMajor - depth;
    int rings = std::max(2, (int)std::ceil(length / (pitch / 16)) + 1);
    // Profile across one pitch: flat crest (1/8 P), flank, flat root (1/4 P), flank.
    auto radius = [&](double u) {
        double w = std::min(u, 1.0 - u);                    // distance from the crest's middle, in pitches
        if (w <= 1.0 / 16) return rMajor;
        if (w >= 3.0 / 8) return rMinor;
        return rMajor - depth * (w - 1.0 / 16) / (5.0 / 16);
    };
    manifold::MeshGL mesh;
    mesh.numProp = 3;
    for (int k = 0; k < rings; k++) {
        double z = length * k / (rings - 1);
        for (int i = 0; i < seg; i++) {
            double th = 2 * PI * i / seg;
            double u = z / pitch - (double)i / seg;           // right-hand: the crest climbs as we go round
            u -= std::floor(u);
            double r = radius(u);
            mesh.vertProperties.insert(mesh.vertProperties.end(), {(float)(r * std::cos(th)), (float)(r * std::sin(th)), (float)z});
        }
    }
    uint32_t bottom = (uint32_t)(mesh.vertProperties.size() / 3);
    mesh.vertProperties.insert(mesh.vertProperties.end(), {0.0f, 0.0f, 0.0f});
    uint32_t top = bottom + 1;
    mesh.vertProperties.insert(mesh.vertProperties.end(), {0.0f, 0.0f, (float)length});
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c) { mesh.triVerts.insert(mesh.triVerts.end(), {a, b, c}); };
    for (int k = 0; k + 1 < rings; k++)
        for (int i = 0; i < seg; i++) {
            uint32_t a = k * seg + i, b = k * seg + (i + 1) % seg, c = (k + 1) * seg + (i + 1) % seg, d = (k + 1) * seg + i;
            tri(a, b, c);
            tri(a, c, d);
        }
    for (int i = 0; i < seg; i++) {
        tri(bottom, (i + 1) % seg, i);
        uint32_t base = (rings - 1) * seg;
        tri(top, base + i, base + (i + 1) % seg);
    }
    return Manifold(mesh);
}

// How far the round face with this radius goes along `dir` from `at`, a point on its axis. 0 when there is none.
static float roundLength(const Manifold& part, Vector3 at, Vector3 dir, float radius) {
    const manifold::MeshGL mesh = part.GetMeshGL();
    std::vector<std::pair<float, float>> spans;
    const float near = std::max(0.01f, radius * 1e-3f);
    for (size_t t = 0; t + 2 < mesh.triVerts.size(); t += 3) {
        float lo = 1e30f, hi = -1e30f;
        bool on = true;
        for (int k = 0; k < 3 && on; k++) {
            const float* v = &mesh.vertProperties[mesh.triVerts[t + k] * mesh.numProp];
            const Vector3 d = Vector3Subtract({v[0], v[1], v[2]}, at);
            const float along = Vector3DotProduct(d, dir);
            on = std::fabs(Vector3Distance(d, Vector3Scale(dir, along)) - radius) < near;
            lo = std::min(lo, along); hi = std::max(hi, along);
        }
        if (on && hi - lo > 1e-3f && hi > 0) spans.push_back({lo, hi});
    }
    std::sort(spans.begin(), spans.end());
    float far = 0;
    for (auto [lo, hi] : spans)
        if (lo < far + 0.05f) far = std::max(far, hi);
    return far;
}

static Manifold makeThread(const Feature& f, const Feature& sk, Manifold& clearOut, std::string& error, Skins* skins) {
    const Shape* c = nullptr;
    for (const Shape& s : sk.shapes)
        if (s.id == f.shapeId) c = &s;
    if (!c) { error = "Its circle is gone from " + sk.name + ". Edit this and click another"; return Manifold(); }
    if (c->type != ShapeType::Circle) { error = "A thread needs a circle"; return Manifold(); }
    double r = c->diameter / 2, len = std::fabs(f.distance), pitch = f.pitch;
    if (f.threadOnFace && f.threadInside) r += pitch / 2;  // (an 8.5 mm hole is what you drill for M10 x 1.5)
    if (r < 0.5) { error = "The circle is too small for a thread"; return Manifold(); }
    if (pitch < 0.2) { error = "Pitch must be at least 0.2 mm"; return Manifold(); }
    if (pitch * 0.55 > r * 0.8) { error = "The pitch is too big for this diameter"; return Manifold(); }
    if (len < pitch) { error = "Make the thread at least one pitch long"; return Manifold(); }
    Manifold rod;
    auto threadRod = [&](double rMajor, double p, double length) {
        return f.threadExact ? threadCutter(rMajor, rMajor - 0.5413 * p, p, length, 96, skins) : oldThreadRod(rMajor, p, length);  // (5/8 of the sharp-V height: 60 degree flanks. As many points round as a circle has, so the crests lie right on the rod)
    };
    if (f.threadPlain) {
        const double lift = f.threadInside ? 0.05 : 0, wide = !f.threadInside ? r : f.threadOnFace ? (r - pitch / 2) * 1.0006 + 0.005 : r - threadDepth(pitch);  // (on a clicked hole: that hole, a hair wider)
        rod = Manifold::Cylinder(len + 2 * lift, wide, wide, 96).Translate({0, 0, -lift});
        if (!f.threadInside) clearOut = Manifold::Cylinder(len, r + 0.01, r + 0.01, 96);
    } else if (f.threadInside) {
        // a cutter shaped like a bolt, a bit larger so the printed nut fits
        rod = threadRod(r + std::max(0.0f, f.clearance), pitch, len + 0.1).Translate({0, 0, -0.05});
    } else {
        rod = threadRod(r, pitch, len);
        clearOut = Manifold::Cylinder(len, r + 0.01, r + 0.01, 96);  // the plain rod it replaces
    }
    auto place = [&](Manifold m) {
        // Into the face: turned over. Older files have it mirrored, which makes it wind left, and keep that.
        if (!f.holeFlip) m = f.threadRight ? m.Rotate(180, 0, 0) : m.Mirror({0, 0, 1});
        m = m.Translate({c->pos.x, c->pos.y, 0});
        const SketchPlane& p = sk.plane;
        return m.Transform(frame(p.u, p.v, p.n, p.origin));
    };
    if (!clearOut.IsEmpty()) clearOut = place(clearOut);
    return place(rod);
}

// Rib: a wall of thickness `distance` (centred on the sketch plane) that fills the space between an
// open line in the sketch and the part, like the web in the corner of an L bracket. The line is swept
// away from itself (towards the part, or the other way with holeFlip) and clipped to the part's hull.
static Manifold makeRib(const Feature& f, const Feature& sk, const Manifold& part, std::string& error) {
    const Shape* line = nullptr;
    for (const Shape& s : sk.shapes)
        if (s.id == f.shapeId) line = &s;
    if (!line) { error = "Its line is gone from " + sk.name + ". Edit this and click another"; return Manifold(); }
    if (shapeClosed(*line)) { error = "A rib needs an open line (not a closed shape)"; return Manifold(); }
    if (part.IsEmpty()) { error = "Make the part first, then add a rib to it"; return Manifold(); }
    if (f.distance < 0.1f) { error = "The rib must be at least 0.1 mm thick"; return Manifold(); }
    Polygon2 pts = shapeOutline(*line);
    if (pts.size() < 2 || Vector2Distance(pts.front(), pts.back()) < 1e-3f) { error = "The line is too short"; return Manifold(); }
    // Try both sides of the line. The rib belongs on the side where the part closes the space in (a corner):
    // from the line it runs into the part everywhere, not out into the open. Flip swaps.
    auto box = part.BoundingBox();
    Vector2 chord = Vector2Subtract(pts.back(), pts.front());
    Vector2 nrm = Vector2Normalize({-chord.y, chord.x});
    float far = 2 * (float)std::sqrt(std::pow(box.max.x - box.min.x, 2) + std::pow(box.max.y - box.min.y, 2) + std::pow(box.max.z - box.min.z, 2)) + 10;
    double t = f.distance;
    const SketchPlane& p = sk.plane;
    Manifold hull = part.Hull();
    auto slab = [&](Vector2 dir, float reach) {
        Polygon2 poly = pts;
        for (auto it = pts.rbegin(); it != pts.rend(); ++it) poly.push_back(Vector2Add(*it, Vector2Scale(dir, reach)));
        if (signedArea(poly) < 0) std::reverse(poly.begin(), poly.end());
        manifold::SimplePolygon sp;
        for (Vector2 q : poly) sp.push_back({q.x, q.y});
        manifold::CrossSection cs(manifold::Polygons{sp}, manifold::CrossSection::FillRule::Positive);
        if (cs.IsEmpty()) return Manifold();
        return Manifold::Extrude(cs.ToPolygons(), t).Translate({0, 0, -t / 2}).Transform(frame(p.u, p.v, p.n, p.origin));
    };
    auto open = [&](Vector2 dir) {  // how much of what starts at the line ends up outside the part's hull
        const Manifold start = slab(dir, 0.05f);
        double out = 0;
        for (const Manifold& piece : (slab(dir, far) - part).Decompose())
            if ((piece ^ start).Volume() > 1e-6) out += (piece - hull).Volume();
        return out > 0.01;
    };
    const Vector2 back = Vector2Negate(nrm);
    Manifold a = slab(nrm, far) ^ hull, b = slab(back, far) ^ hull;
    double va = a.IsEmpty() ? 0 : (a - part).Volume(), vb = b.IsEmpty() ? 0 : (b - part).Volume();
    bool pickA = va > 1e-6 && (vb <= 1e-6 || va <= vb);
    if (va > 1e-6 && vb > 1e-6)
        if (const bool oa = open(nrm), ob = open(back); oa != ob) pickA = ob;
    if (f.holeFlip) pickA = !pickA;
    Manifold rib = pickA ? a : b;
    if (rib.IsEmpty() || (pickA ? va : vb) <= 1e-6) { error = "The rib doesn't reach the part: draw the line inside the part's outline, or flip it"; return Manifold(); }
    return rib;
}

// Coil: a round or square wire wound around the axis of a sketch circle, rising one pitch per turn.
static Manifold makeCoil(const Feature& f, const Feature& sk, std::string& error, Skins* skins) {
    const Shape* c = nullptr;
    for (const Shape& s : sk.shapes)
        if (s.id == f.shapeId) c = &s;
    if (!c) { error = "Its circle is gone from " + sk.name + ". Edit this and click another"; return Manifold(); }
    if (c->type != ShapeType::Circle) { error = "A coil needs a circle"; return Manifold(); }
    double R = c->diameter / 2, w = f.coilWire, pitch = f.pitch, turns = f.coilTurns;
    if (w < 0.1) { error = "The wire must be at least 0.1 mm thick"; return Manifold(); }
    if (R - w / 2 < 0.05) { error = "The wire is too thick for this circle"; return Manifold(); }
    if (pitch <= w * (f.coilSquare ? 1.0 : 1.0) + 0.05) { error = "The pitch must be bigger than the wire, or the turns run into each other"; return Manifold(); }
    if (turns < 0.1 || turns > 200) { error = "Turns must be between 0.1 and 200"; return Manifold(); }
    // the wire's cross-section in (out from the axis, up the axis)
    std::vector<std::pair<double, double>> prof;
    if (f.coilSquare) prof = {{-w / 2, -w / 2}, {w / 2, -w / 2}, {w / 2, w / 2}, {-w / 2, w / 2}};
    else
        for (int k = 0; k < 24; k++) prof.push_back({w / 2 * std::cos(k * 2 * PI / 24), w / 2 * std::sin(k * 2 * PI / 24)});
    size_t m = prof.size();
    int steps = std::max(8, (int)std::ceil(turns * 72));
    manifold::MeshGL mesh;
    mesh.numProp = 3;
    for (int i = 0; i <= steps; i++) {
        double a = turns * 2 * PI * i / steps, z0 = pitch * turns * i / steps + w / 2;  // starts sitting on the sketch
        for (auto [r, z] : prof) {
            double rr = R + r;
            mesh.vertProperties.push_back((float)(rr * std::cos(a)));
            mesh.vertProperties.push_back((float)(rr * std::sin(a)));
            mesh.vertProperties.push_back((float)(z0 + z));
        }
    }
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c2) { mesh.triVerts.insert(mesh.triVerts.end(), {a, b, c2}); };
    // Smooth surfaces: half a turn long, and each side of a square wire or half of a round one wide
    auto skin = std::make_shared<Skin>();
    std::vector<int> ends = {0}, sides;
    const int half = std::max(2, (int)(steps / turns / 2));
    for (int i = half; i + half / 4 < steps; i += half) ends.push_back(i);
    ends.push_back(steps);
    for (size_t k = 0; k <= m; k += f.coilSquare ? 1 : m / 2) sides.push_back((int)k);
    addNet(*skin, ends, sides, [&](int i, int k) {
        const double a = turns * 2 * PI * i / steps, rr = R + prof[k % m].first;
        return manifold::vec3(rr * std::cos(a), rr * std::sin(a), pitch * turns * i / steps + w / 2 + prof[k % m].second);
    });
    for (int i = 0, along = 0; i < steps; i++)
        for (size_t k = 0; k < m; k++) {
            if (i >= ends[along + 1]) along++;
            mesh.faceID.insert(mesh.faceID.end(), 2, (uint32_t)(along * (sides.size() - 1) + k * (sides.size() - 1) / m));
            uint32_t a = i * m + k, b = i * m + (k + 1) % m, a2 = a + m, b2 = b + m;
            tri(a, b, b2);
            tri(a, b2, a2);
        }
    for (size_t k = 1; k + 1 < m; k++) {  // end caps (the section is convex)
        tri(0, k + 1, k);
        uint32_t e = steps * m;
        tri(e, e + k, e + k + 1);
        mesh.faceID.insert(mesh.faceID.end(), {(uint32_t)skin->patches.size(), (uint32_t)skin->patches.size() + 1});
    }
    // wind the triangles so they face out
    double vol = 0;
    auto V = [&](uint32_t i) { return Vector3{mesh.vertProperties[3 * i], mesh.vertProperties[3 * i + 1], mesh.vertProperties[3 * i + 2]}; };
    for (size_t t = 0; t < mesh.triVerts.size(); t += 3)
        vol += Vector3DotProduct(V(mesh.triVerts[t]), Vector3CrossProduct(V(mesh.triVerts[t + 1]), V(mesh.triVerts[t + 2])));
    if (vol < 0)
        for (size_t t = 0; t < mesh.triVerts.size(); t += 3) std::swap(mesh.triVerts[t + 1], mesh.triVerts[t + 2]);
    wear(mesh, skin, skins);
    Manifold coil(mesh);
    if (coil.Status() != Manifold::Error::NoError) { error = "Could not make the coil"; return Manifold(); }
    coil = coil.Translate({c->pos.x, c->pos.y, 0});
    if (f.holeFlip) coil = coil.Mirror({0, 0, 1});
    const SketchPlane& p = sk.plane;
    return coil.Transform(frame(p.u, p.v, p.n, p.origin));
}

// ---------------------------------------------------------------------------
// Sweep: slide a closed shape along a path (a line, arcs, or any outline).
// ---------------------------------------------------------------------------
// pipeR > 0: sweep a circle of that radius instead of the shape (a pipe), with the path's ends pushed
// out by extendEnds (so a hollow pipe's bore cuts cleanly through its end faces).
static Manifold makeSweep(const Feature& f, const Feature& skP, const Feature& skPath, std::string& error, Skins* skins, float pipeR = 0, float extendEnds = 0) {
    Polygon2 prof;
    std::vector<Polygon2> holes;
    if (pipeR <= 0 && !regionFor(skP, f.shapeId, prof, holes)) { error = "Its shape in " + skP.name + " is gone, or isn't closed any more. Edit this and click another"; return Manifold(); }
    const Shape* pathShape = nullptr;
    for (const Shape& s : skPath.shapes)
        if (s.id == f.shapeId2) pathShape = &s;
    if (!pathShape) { error = "Its path is gone from " + skPath.name + ". Edit this and click another"; return Manifold(); }
    bool closedPath = shapeClosed(*pathShape);
    Polygon2 path2 = shapeOutline(*pathShape);
    // Path points in 3D, without repeats
    std::vector<Vector3> P;
    for (Vector2 q : path2) {
        Vector3 v = skPath.plane.to3D(q);
        if (P.empty() || Vector3Distance(P.back(), v) > 1e-4f) P.push_back(v);
    }
    if (closedPath && P.size() > 2 && Vector3Distance(P.front(), P.back()) < 1e-4f) P.pop_back();
    if (P.size() < 2) { error = "The path is too short"; return Manifold(); }
    const RoundLine way(P, closedPath);
    std::vector<int> wayAt;  // which corner of it each point of the path is, or -1: a point in between
    for (size_t i = 0; i < P.size(); i++) wayAt.push_back((int)i);
    bool twisted = std::fabs(f.twist) > 0.01f;
    bool scaled = std::fabs(f.endScale - 100.0f) > 0.01f && f.endScale > 0;
    if ((twisted || scaled) && closedPath) {
        error = "Twist and end size need a path with two ends";
        return Manifold();
    }
    if (twisted) {
        // enough steps along the path for the turn to look smooth (about 3 degrees a step)
        float len = 0;
        for (size_t i = 0; i + 1 < P.size(); i++) len += Vector3Distance(P[i], P[i + 1]);
        int steps = std::max(8, (int)std::ceil(std::fabs(f.twist) / 3.0f));
        float maxStep = len / steps;
        std::vector<Vector3> fine;
        wayAt.clear();
        for (size_t i = 0; i + 1 < P.size(); i++) {
            int k = std::max(1, (int)std::ceil(Vector3Distance(P[i], P[i + 1]) / maxStep));
            for (int j = 0; j < k; j++) {
                fine.push_back(Vector3Lerp(P[i], P[i + 1], (float)j / k));
                wayAt.push_back(j ? -1 : (int)i);
            }
        }
        fine.push_back(P.back());
        wayAt.push_back((int)way.p.size() - 1);
        P = fine;
    }
    if (extendEnds > 0 && !closedPath) {
        Vector3 d0 = Vector3Normalize(Vector3Subtract(P[1], P[0])), d1 = Vector3Normalize(Vector3Subtract(P[P.size() - 1], P[P.size() - 2]));
        P[0] = Vector3Subtract(P[0], Vector3Scale(d0, extendEnds));
        P.back() = Vector3Add(P.back(), Vector3Scale(d1, extendEnds));
    }
    // distance along the path at each point, 0..1
    std::vector<float> along(P.size(), 0.0f);
    for (size_t i = 1; i < P.size(); i++) along[i] = along[i - 1] + Vector3Distance(P[i - 1], P[i]);
    if (along.back() > 0) for (float& a : along) a /= along.back();
    size_t n = P.size();
    // Segment directions
    std::vector<Vector3> seg;
    size_t nseg = closedPath ? n : n - 1;
    for (size_t i = 0; i < nseg; i++) seg.push_back(Vector3Normalize(Vector3Subtract(P[(i + 1) % n], P[i])));
    // Tangent at each point: average of the segments meeting there
    std::vector<Vector3> T(n);
    for (size_t i = 0; i < n; i++) {
        bool hasPrev = closedPath || i > 0, hasNext = closedPath || i + 1 < n;
        Vector3 a = hasPrev ? seg[(i + nseg - 1) % nseg] : seg[i];
        Vector3 b = hasNext ? seg[i % nseg] : a;
        Vector3 t = Vector3Add(a, b);
        T[i] = Vector3Length(t) < 1e-6f ? b : Vector3Normalize(t);
    }
    // The shape is placed relative to the path start: its plane should cross the path there.
    Vector3 start = P[0];
    Vector3 N0 = Vector3Subtract(skP.plane.u, Vector3Scale(T[0], Vector3DotProduct(skP.plane.u, T[0])));
    if (Vector3Length(N0) < 1e-3f) {
        N0 = Vector3Subtract(skP.plane.v, Vector3Scale(T[0], Vector3DotProduct(skP.plane.v, T[0])));
    }
    N0 = Vector3Normalize(N0);
    if (pipeR <= 0 && std::fabs(Vector3DotProduct(skP.plane.n, T[0])) < 0.2f) {
        error = "Draw the shape on a plane that crosses the start of the path";
        return Manifold();
    }
    if (pipeR > 0) {  // any direction square to the path will do for a circle
        Vector3 ref = std::fabs(T[0].y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0};
        N0 = Vector3Normalize(Vector3CrossProduct(ref, T[0]));
    }
    Vector3 B0 = Vector3CrossProduct(T[0], N0);
    // Shape coordinates in that start frame
    Polygon2 local;
    if (pipeR > 0) {
        int segs = std::clamp((int)std::ceil(2 * PI * pipeR / 0.8f), 24, 96);
        for (int i = 0; i < segs; i++) local.push_back({pipeR * std::cos(2 * PI * i / segs), pipeR * std::sin(2 * PI * i / segs)});
    }
    for (Vector2 q : pipeR > 0 ? Polygon2{} : orient(prof, true)) {
        Vector3 d = Vector3Subtract(skP.plane.to3D(q), start);
        local.push_back({Vector3DotProduct(d, N0), Vector3DotProduct(d, B0)});
    }
    if (signedArea(local) < 0) {  // keep the rings turning the same way as the path
        std::reverse(local.begin(), local.end());
    }
    std::vector<Vector3> outline;
    for (Vector2 q : local) outline.push_back({q.x, q.y, 0});
    const RoundLine edge(outline, true);
    std::vector<int> edgeAt;  // as wayAt
    Polygon2 onCurve = local;  // `local` on the curves that its short pieces stand in for
    for (size_t i = 0; i < local.size(); i++) edgeAt.push_back((int)i);
    if (twisted) {
        // a twisted wall is curved: split long edges so the curve has points to follow
        Polygon2 fine;
        edgeAt.clear();
        onCurve.clear();
        for (size_t i = 0; i < local.size(); i++) {
            Vector2 a = local[i], b = local[(i + 1) % local.size()];
            int k = std::min(40, std::max(1, (int)std::ceil(std::hypot(b.x - a.x, b.y - a.y) / 1.0f)));
            for (int j = 0; j < k; j++) {
                fine.push_back({a.x + (b.x - a.x) * j / k, a.y + (b.y - a.y) * j / k});
                const Vector3 q = edge.at(i, (float)j / k);
                onCurve.push_back({q.x, q.y});
                edgeAt.push_back(j ? -1 : (int)i);
            }
        }
        local = fine;
    }
    size_t m = local.size();
    // Carry the frame along the path without twisting (rotate it from one tangent to the next).
    std::vector<Vector3> N(n), Bv(n);
    N[0] = N0;
    for (size_t i = 1; i < n; i++) {
        Vector3 axis = Vector3CrossProduct(T[i - 1], T[i]);
        float s = Vector3Length(axis), c = Vector3DotProduct(T[i - 1], T[i]);
        Vector3 nn = N[i - 1];
        if (s > 1e-6f) nn = Vector3RotateByAxisAngle(nn, Vector3Scale(axis, 1.0f / s), std::atan2(s, c));
        nn = Vector3Normalize(Vector3Subtract(nn, Vector3Scale(T[i], Vector3DotProduct(nn, T[i]))));
        N[i] = nn;
    }
    for (size_t i = 0; i < n; i++) Bv[i] = Vector3CrossProduct(T[i], N[i]);
    manifold::MeshGL mesh;
    mesh.numProp = 3;
    for (size_t i = 0; i < n; i++) {
        // At a corner, stretch the shape across the bend so the walls stay their thickness.
        Vector3 segOut = seg[std::min(i, nseg - 1)];
        float k = std::max(0.3f, Vector3DotProduct(T[i], segOut));
        Vector3 bend = Vector3Subtract(segOut, Vector3Scale(T[i], Vector3DotProduct(segOut, T[i])));
        bool bent = Vector3Length(bend) > 1e-5f;
        if (bent) bend = Vector3Normalize(bend);
        float ang = f.twist * DEG2RAD * along[i];
        float sc = scaled ? 1.0f + (f.endScale / 100.0f - 1.0f) * along[i] : 1.0f;
        float ca = std::cos(ang) * sc, sa = std::sin(ang) * sc;
        for (Vector2 q0 : local) {
            Vector2 q = {q0.x * ca - q0.y * sa, q0.x * sa + q0.y * ca};
            Vector3 off = Vector3Add(Vector3Scale(N[i], q.x), Vector3Scale(Bv[i], q.y));
            if (bent) off = Vector3Add(off, Vector3Scale(bend, Vector3DotProduct(off, bend) * (1.0f / k - 1.0f)));
            Vector3 v = Vector3Add(P[i], off);
            mesh.vertProperties.push_back(v.x);
            mesh.vertProperties.push_back(v.y);
            mesh.vertProperties.push_back(v.z);
        }
    }
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c) {
        mesh.triVerts.push_back(a); mesh.triVerts.push_back(b); mesh.triVerts.push_back(c);
    };
    size_t rings = closedPath ? n : n - 1;

    // The smooth surfaces: patches between the corners of the shape one way, and those of the path the other way.
    auto skin = std::make_shared<Skin>();
    // Is it a straight line or part of a circle? Then saving finds the surface out from the triangles.
    auto plain = [](const std::vector<Vector3>& p) {
        const Vector3 a = p.front(), b = Vector3Subtract(p[p.size() / 2], a), c = Vector3Subtract(p.back(), a), x = Vector3CrossProduct(b, c);
        const float xx = Vector3LengthSqr(x);
        if (p.size() < 3 || Vector3Length(x) < 1e-5f * Vector3Length(b) * Vector3Length(c)) {
            for (Vector3 q : p) if (Vector3Length(Vector3CrossProduct(Vector3Subtract(q, a), Vector3Normalize(c))) > 1e-3f) return false;
            return true;
        }
        const Vector3 mid = Vector3Scale(Vector3Add(Vector3Scale(Vector3CrossProduct(x, b), Vector3LengthSqr(c)), Vector3Scale(Vector3CrossProduct(c, x), Vector3LengthSqr(b))), 0.5f / xx);
        const float r = Vector3Length(mid);
        for (Vector3 q : p) if (std::fabs(Vector3Length(Vector3Subtract(Vector3Subtract(q, a), mid)) - r) > 1e-3f + 1e-5f * r || std::fabs(Vector3DotProduct(Vector3Subtract(q, a), Vector3Normalize(x))) > 1e-3f) return false;
        return true;
    };
    std::vector<char> cutEdge(m, 0), cutWay(n, 0);
    for (size_t i = 0; i < m; i++) cutEdge[i] = edgeAt[i] >= 0 && edge.ends(edgeAt[i]);
    float turned = 0;  // a patch goes round half a turn at most
    for (size_t i = 0; i < n; i++) {
        cutWay[i] = wayAt[i] >= 0 && way.ends(wayAt[i]);
        if (i) turned += Vector3Angle(T[i - 1], T[i]) + std::fabs(f.twist) * DEG2RAD * (along[i] - along[i - 1]);
        if (turned > PI && wayAt[i] >= 0) cutWay[i] = 1;
        if (cutWay[i]) turned = 0;
    }
    const std::vector<int> aroundCuts = ringCuts(cutEdge);
    std::vector<int> alongCuts;
    if (closedPath) alongCuts = ringCuts(cutWay);
    else for (size_t i = 0; i < n; i++) if (cutWay[i] || i == 0 || i + 1 == n) alongCuts.push_back((int)i);
    // The shape at a point of the path, on the smooth surface.
    auto ringAt = [&](size_t i, std::vector<manifold::vec3>& out, int from, int to) {
        const int w = wayAt[i];
        const bool own = w < 0 || way.corner[w];  // where the path has a corner, the ring is as it was made (and in a straight piece there is no other)
        const Vector3 t = own ? T[i] : way.along[w];
        Vector3 across = Vector3Subtract(N[i], Vector3Scale(t, Vector3DotProduct(N[i], t)));
        across = Vector3Normalize(across);
        const Vector3 up = Vector3CrossProduct(t, across);
        const float ang = f.twist * DEG2RAD * along[i], sc = scaled ? 1.0f + (f.endScale / 100.0f - 1.0f) * along[i] : 1.0f;
        const float ca = std::cos(ang) * sc, sa = std::sin(ang) * sc;
        Vector3 segOut = seg[std::min(i, nseg - 1)];
        const float k = std::max(0.3f, Vector3DotProduct(T[i], segOut));
        Vector3 bend = Vector3Subtract(segOut, Vector3Scale(T[i], Vector3DotProduct(segOut, T[i])));
        const bool bent = own && Vector3Length(bend) > 1e-5f;
        if (bent) bend = Vector3Normalize(bend);
        for (int c = from; c <= to; c++) {
            const Vector2 q0 = onCurve[c % m], q = {q0.x * ca - q0.y * sa, q0.x * sa + q0.y * ca};
            Vector3 off = Vector3Add(Vector3Scale(across, q.x), Vector3Scale(up, q.y));
            if (bent) off = Vector3Add(off, Vector3Scale(bend, Vector3DotProduct(off, bend) * (1.0f / k - 1.0f)));
            const Vector3 v = Vector3Add(P[i], off);
            out.push_back({v.x, v.y, v.z});
        }
    };
    const size_t wide = aroundCuts.size() - 1;
    std::vector<uint32_t> patchAround(m), patchAlong(n);
    for (size_t g = 0; g < wide; g++) for (int i = aroundCuts[g]; i < aroundCuts[g + 1]; i++) patchAround[i % m] = (uint32_t)g;
    for (size_t g = 0; g + 1 < alongCuts.size(); g++) {
        std::vector<Vector3> line;
        std::vector<size_t> rows;
        std::vector<double> v;
        double far = 0;
        for (int i = alongCuts[g]; i <= alongCuts[g + 1]; i++) {
            if (i < alongCuts[g + 1]) patchAlong[i % n] = (uint32_t)g;
            if (i > alongCuts[g]) far += Vector3Distance(P[i % n], P[(i - 1) % n]);
            // points in between are only on the path where that is straight
            if (wayAt[i % n] < 0) {
                int w = i % (int)n;
                while (wayAt[w] < 0) w--;
                if (way.round[wayAt[w]]) continue;
            }
            line.push_back(P[i % n]);
            rows.push_back(i % n);
            v.push_back(far);
        }
        const bool simple = !twisted && !scaled && plain(line);
        const bool straight = simple && (line.size() < 3 || Vector3Length(Vector3CrossProduct(Vector3Subtract(line[1], line[0]), Vector3Subtract(line.back(), line[0]))) < 1e-5f * Vector3DistanceSqr(line[0], line.back()));
        for (size_t h = 0; h < wide; h++) {
            SkinPatch patch;
            std::vector<Vector3> shape;
            double wideFar = 0;
            for (int c = aroundCuts[h]; c <= aroundCuts[h + 1]; c++) {
                const Vector2 q = onCurve[c % m];
                if (!shape.empty()) wideFar += Vector2Distance(q, {shape.back().x, shape.back().y});
                shape.push_back({q.x, q.y, 0});
                patch.u.push_back(wideFar);
            }
            if (straight || (simple && plain(shape))) { skin->patches.push_back({}); continue; }
            patch.way = SkinPatch::Fitted;
            patch.band[0] = (int)g;
            patch.band[1] = (int)h;
            patch.cols = (int)shape.size();
            patch.v = v;
            for (size_t i : rows) ringAt(i, patch.at, aroundCuts[h], aroundCuts[h + 1]);
            patch.rows = (int)patch.v.size();
            skin->patches.push_back(patch);
        }
    }
    for (size_t k = 0; k < rings; k++) {
        uint32_t a0 = (uint32_t)(k * m), b0 = (uint32_t)(((k + 1) % n) * m);
        for (uint32_t i = 0; i < (uint32_t)m; i++) {
            uint32_t j = (i + 1) % m;
            tri(a0 + i, a0 + j, b0 + j);
            tri(a0 + i, b0 + j, b0 + i);
            mesh.faceID.insert(mesh.faceID.end(), 2, patchAlong[k] * (uint32_t)wide + patchAround[i]);
        }
    }
    if (!closedPath) {
        const uint32_t last = (uint32_t)((n - 1) * m);
        for (auto [x, y, z] : ringTriangles(local)) {
            tri(x, z, y);                       // start cap faces back
            tri(last + x, last + y, last + z);  // end cap faces forward
            mesh.faceID.insert(mesh.faceID.end(), {(uint32_t)skin->patches.size(), (uint32_t)skin->patches.size() + 1});
        }
    }
    wear(mesh, skin, skins);
    Manifold result(mesh);
    if (result.Status() != Manifold::Error::NoError || result.IsEmpty()) {
        error = "Could not sweep along this path (sharp corners? try arcs)";
        return Manifold();
    }
    if (result.Volume() < 0) {
        // the rings ran the other way round: flip every triangle
        for (size_t i = 0; i < mesh.triVerts.size(); i += 3) std::swap(mesh.triVerts[i + 1], mesh.triVerts[i + 2]);
        result = Manifold(mesh);
    }
    if (!holes.empty()) error.clear();
    return result;
}

// ---------------------------------------------------------------------------
// Edge fillet / chamfer: cut a rounded (or bevelled) strip off a straight outside edge.
// ---------------------------------------------------------------------------
// How much the two faces beside an edge bend, seen in the plane square to the edge: 1 / radius, + towards the normal (as edgeProfile
// has it, so turned round at an inside edge). Both 0 and not `curved`: flat faces.
constexpr int kBendSteps = 3;  // corners along a bent face, between the edge and where the rounding ends
struct Bends {
    bool  curved = false;
    float k1 = 0, k2 = 0;
};
static Manifold edgeCutter(const EdgeRef& e, float size, bool chamfer, std::string& error, bool flip, const Bends& bends);
// other: for a bevel, how far it goes on the face with n2 (less than 0: as far as on the first)
static bool edgeProfile(Vector3 n1, Vector3 n2, float size, bool chamfer, bool flip, Polygon2& poly, Vector3& x, Vector3& y, std::string& error, const Bends& bends, float other = -1);

// The part's triangles close to an edge, to see how its faces bend away from it
struct FacesNear {
    std::vector<std::array<Vector3, 4>> tris;  // corners and normal

    FacesNear(const Manifold& part, const std::vector<EdgeRef>& chain, float reach) {
        Vector3 lo = chain[0].a, hi = lo;
        for (const EdgeRef& e : chain) for (Vector3 v : {e.a, e.b}) { lo = Vector3Min(lo, v); hi = Vector3Max(hi, v); }
        lo = Vector3SubtractValue(lo, reach); hi = Vector3AddValue(hi, reach);
        const manifold::MeshGL m = part.GetMeshGL();
        for (size_t t = 0; t + 2 < m.triVerts.size(); t += 3) {
            Vector3 v[3];
            for (int k = 0; k < 3; k++) { const float* p = &m.vertProperties[m.triVerts[t + k] * m.numProp]; v[k] = {p[0], p[1], p[2]}; }
            const Vector3 l = Vector3Min(v[0], Vector3Min(v[1], v[2])), h = Vector3Max(v[0], Vector3Max(v[1], v[2]));
            if (l.x > hi.x || l.y > hi.y || l.z > hi.z || h.x < lo.x || h.y < lo.y || h.z < lo.z) continue;
            const Vector3 n = Vector3CrossProduct(Vector3Subtract(v[1], v[0]), Vector3Subtract(v[2], v[0]));
            if (Vector3Length(n) > 1e-9f) tris.push_back({v[0], v[1], v[2], Vector3Normalize(n)});
        }
    }
    // The face with normal `n` at `at`, looked at `s` mm away along `f`: how it bends on the way there (+ towards n).
    float bend(Vector3 at, Vector3 n, Vector3 f, float s) const {
        const Vector3 o = Vector3Add(at, Vector3Scale(f, s));
        float best = s * 0.8f, sign = 0;
        for (const auto& t : tris) {
            const float turn = Vector3DotProduct(t[3], n);
            if (turn < 0.5f) continue;
            const float h = Vector3DotProduct(Vector3Subtract(t[0], o), t[3]) / turn;  // where the line o + h n meets its plane
            if (std::fabs(h) >= best) continue;
            const Vector3 p = Vector3Add(o, Vector3Scale(n, h));
            bool in = true;
            for (int k = 0; k < 3 && in; k++) in = Vector3DotProduct(Vector3CrossProduct(Vector3Subtract(t[(k + 1) % 3], t[k]), Vector3Subtract(p, t[k])), t[3]) > -1e-6f;
            // an even bend that comes this far has turned this much: anything else is another face
            if (!in || std::fabs(std::asin(std::clamp(-Vector3DotProduct(t[3], f), -1.0f, 1.0f)) - 2 * std::atan(h / s)) > 0.2f) continue;
            best = std::fabs(h);
            sign = h < 0 ? -1.0f : 1.0f;
        }
        const float h = sign * best;
        return sign == 0 || best < 0.004f + s * 0.002f ? 0 : 2 * h / (s * s + h * h);
    }
    Bends at(Vector3 p, Vector3 n1, Vector3 n2, Vector3 along, float size, bool chamfer) const {
        n1 = Vector3Normalize(n1); n2 = Vector3Normalize(n2);
        const float c12 = Vector3DotProduct(n1, n2);
        if (std::fabs(c12) > 0.995f) return {};
        // into each face, square to the edge and away from the other face's outside
        Vector3 f1 = Vector3Normalize(Vector3CrossProduct(along, n1)), f2 = Vector3Normalize(Vector3CrossProduct(along, n2));
        // (an inside corner is one where the faces run towards each other's outside)
        const float in = concave ? 1.0f : -1.0f;
        if (Vector3DotProduct(f1, n2) * in < 0) f1 = Vector3Negate(f1);
        if (Vector3DotProduct(f2, n1) * in < 0) f2 = Vector3Negate(f2);
        const float reach = std::max(0.05f, chamfer ? size : size * std::sqrt((1 - c12) / (1 + c12)));  // as far as the rounding goes on a flat face
        Bends b;
        b.k1 = bend(p, n1, f1, reach);
        b.k2 = bend(p, n2, f2, reach);
        b.curved = b.k1 != 0 || b.k2 != 0;
        if (concave) { b.k1 = -b.k1; b.k2 = -b.k2; }
        return b;
    }
    bool concave = false;
};

// The piece for one rounded edge: material to cut away at an outside edge, or to add at an inside
// edge. An inside corner is an outside corner of the empty space, so it uses the same shape with the
// face normals turned around.
// A fillet or chamfer along a smooth chain of edge pieces (a curved edge): the profile is placed at
// every corner of the chain, square to the chain there, and the sections are joined into one solid.
// `closed`: the chain goes all the way round. Pieces must run a -> b in order, normals paired alike.
// The faces beside it may be round themselves (a handle on a mug): `part` tells how they bend.
// size2 (less than 0: none): the radius at the end of the chain, or for a bevel how far it goes on the faces with n2.
static Manifold edgeSweep(const std::vector<EdgeRef>& chain, bool closed, float size, bool chamfer, const Manifold& part, std::string& error, float size2 = -1) {
    const float start = size;
    if (size2 >= 0) size = std::max(size, size2);
    size_t n = chain.size();
    bool flip = chain[0].concave;
    std::vector<Vector3> pts;  // the chain's corners
    for (const EdgeRef& e : chain) pts.push_back(e.a);
    if (!closed) pts.push_back(chain.back().b);
    size_t S = pts.size();
    std::vector<std::vector<Vector3>> sections(S);
    size_t K = 0;
    Polygon2 firstEnd, lastEnd;
    std::vector<float> sizes(S, start);  // at each corner
    if (size2 >= 0 && !chamfer) {
        float whole = 0, so = 0;
        for (size_t i = 1; i < S; i++) whole += Vector3Distance(pts[i - 1], pts[i]);
        for (size_t i = 1; i < S; i++) { so += Vector3Distance(pts[i - 1], pts[i]); sizes[i] = Lerp(start, size2, so / std::max(whole, 1e-6f)); }
    }
    std::vector<Bends> bends(S);
    FacesNear faces(part, chain, size * 2.5f);
    faces.concave = flip;
    bool curved = false;
    auto around = [&](size_t i, const EdgeRef*& p, const EdgeRef*& q) {  // the pieces on either side of a corner
        p = &chain[closed ? (i + n - 1) % n : (i == 0 ? 0 : i - 1)];
        q = &chain[closed ? i % n : std::min(i, n - 1)];
    };
    for (size_t i = 0; i < S; i++) {
        const EdgeRef *p, *q;
        around(i, p, q);
        const Vector3 along = Vector3Normalize(Vector3Add(Vector3Normalize(Vector3Subtract(p->b, p->a)), Vector3Normalize(Vector3Subtract(q->b, q->a))));
        bends[i] = faces.at(pts[i], Vector3Add(p->n1, q->n1), Vector3Add(p->n2, q->n2), along, size2 >= 0 && !chamfer ? sizes[i] : size, chamfer);
        curved = curved || bends[i].curved;
    }
    for (Bends& b : bends) b.curved = curved;  // (all sections have the same number of corners)
    for (size_t i = 0; i < S; i++) {
        // the pieces on either side of this corner
        size_t before = closed ? (i + n - 1) % n : (i == 0 ? 0 : i - 1);
        size_t after = closed ? i % n : std::min(i, n - 1);
        const EdgeRef& p = chain[before];
        const EdgeRef& q = chain[after];
        Vector3 n1 = Vector3Normalize(Vector3Add(p.n1, q.n1)), n2 = Vector3Normalize(Vector3Add(p.n2, q.n2));
        Polygon2 poly;
        Vector3 x, y;
        if (!edgeProfile(n1, n2, sizes[i], chamfer, flip, poly, x, y, error, bends[i], chamfer ? size2 : -1)) return Manifold();
        Vector3 at = pts[i];
        if (!closed && (i == 0 || i == S - 1) && !flip) {  // free ends of a cutter reach a hair past the end
            Vector3 d = Vector3Normalize(Vector3Subtract(chain[after].b, chain[after].a));
            at = Vector3Add(at, Vector3Scale(d, i == 0 ? -0.02f : 0.02f));
        }
        for (Vector2 v : poly) sections[i].push_back(Vector3Add(at, Vector3Add(Vector3Scale(x, v.x), Vector3Scale(y, v.y))));
        if (i == 0) firstEnd = poly;
        if (i == S - 1) lastEnd = poly;
        if (i == 0) K = poly.size();
        else if (poly.size() != K) { error = "The edge changes too much along its length"; return Manifold(); }
    }
    // Around a tight corner the sections come together, and as far in as the corner is round they meet in one point. Further than that
    // (or that far, with rounded numbers) they would pass each other, and the piece would lie folded there. What passes stays together.
    for (size_t k = 0; k < K; k++) {
        struct Group { size_t first, count; Vector3 at; };
        std::vector<Group> groups;
        for (size_t s = 0; s < S; s++) groups.push_back({s, 1, sections[s][k]});
        for (size_t g = 0; groups.size() > 2 && g + (closed ? 0 : 1) < groups.size();) {
            const size_t next = (g + 1) % groups.size();
            const Group &p = groups[g], &q = groups[next];
            const size_t last = (p.first + p.count - 1) % S;
            if (Vector3DotProduct(Vector3Subtract(q.at, p.at), Vector3Subtract(pts[q.first], pts[last])) >= 0) { g++; continue; }
            const float share = (float)q.count / (p.count + q.count);
            groups[g] = {p.first, p.count + q.count, Vector3Lerp(p.at, q.at, share)};
            groups.erase(groups.begin() + next);
            g = g > 1 ? std::min(g, groups.size()) - 1 : 0;
        }
        if (groups.size() <= 2 && S > 2 && closed) {  // (all the way round a small circle: a point in the middle)
            Vector3 middle{0, 0, 0};
            for (size_t s = 0; s < S; s++) middle = Vector3Add(middle, Vector3Scale(sections[s][k], 1.0f / S));
            for (size_t s = 0; s < S; s++) sections[s][k] = middle;
        } else if (groups.size() < S)
            for (const Group& g : groups) if (g.count > 1) for (size_t n = 0; n < g.count; n++) sections[(g.first + n) % S][k] = g.at;
    }
    manifold::MeshGL mg;
    mg.numProp = 3;
    for (const auto& sec : sections)
        for (Vector3 v : sec) mg.vertProperties.insert(mg.vertProperties.end(), {v.x, v.y, v.z});
    auto id = [&](size_t s, size_t k) { return (uint32_t)(s * K + k); };
    size_t rings = closed ? S : S - 1;
    for (size_t s = 0; s < rings; s++) {
        size_t s2 = (s + 1) % S;
        for (size_t k = 0; k < K; k++) {
            size_t k2 = (k + 1) % K;
            mg.triVerts.insert(mg.triVerts.end(), {id(s, k), id(s2, k), id(s2, k2)});
            mg.triVerts.insert(mg.triVerts.end(), {id(s, k), id(s2, k2), id(s, k2)});
        }
    }
    if (!closed && curved) {
        for (bool last : {false, true}) {
            const Polygon2& end = last ? lastEnd : firstEnd;
            const bool turned = signedArea(end) < 0;
            SimplePolygon loop;
            for (Vector2 v : end) loop.push_back({v.x, v.y});
            if (turned) std::reverse(loop.begin(), loop.end());
            for (auto t : manifold::Triangulate({loop})) {
                if (turned) for (int c = 0; c < 3; c++) t[c] = (int)K - 1 - t[c];
                if (turned != last) std::swap(t[1], t[2]);
                for (int c = 0; c < 3; c++) mg.triVerts.push_back(id(last ? S - 1 : 0, (size_t)t[c]));
            }
        }
    } else if (!closed) {  // end caps: fans from the corner point (index 1), which sees the whole profile
        for (size_t k = 0; k < K; k++) {
            size_t k2 = (k + 1) % K;
            if (k == 1 || k2 == 1) continue;
            mg.triVerts.insert(mg.triVerts.end(), {id(0, 1), id(0, k), id(0, k2)});
            mg.triVerts.insert(mg.triVerts.end(), {id(S - 1, 1), id(S - 1, k2), id(S - 1, k)});
        }
    }
    Manifold m(mg);
    if (m.Status() == Manifold::Error::NoError && m.Volume() < 0) {  // sections ran the other way round
        for (size_t k = 0; k + 2 < mg.triVerts.size(); k += 3) std::swap(mg.triVerts[k + 1], mg.triVerts[k + 2]);
        m = Manifold(mg);
    }
    if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) {
        error = "The radius is too big for how tightly this edge curves";
        return Manifold();
    }
    return m;
}

// Sort picked edge pieces into chains: pieces that meet end to end and carry on smoothly
// (a curved edge) go into one chain, in order, each running a -> b, with their face normals
// paired the same way. A lone straight edge is a chain of one.
static std::vector<std::pair<std::vector<EdgeRef>, bool>> edgeChains(std::vector<EdgeRef> edges) {
    // Where two round faces cross there can be crumbs between the pieces, too short to have a direction: their ends become one point
    for (size_t k = 0; k < edges.size(); k++) {
        const Vector3 a = edges[k].a, b = edges[k].b;
        if (edges.size() < 4 || Vector3Distance(a, b) > 0.02f) continue;
        const Vector3 mid = Vector3Lerp(a, b, 0.5f);
        for (EdgeRef& e : edges)
            for (Vector3* v : {&e.a, &e.b})
                if (Vector3Distance(*v, a) < 1e-4f || Vector3Distance(*v, b) < 1e-4f) *v = mid;
    }
    if (edges.size() >= 4) edges.erase(std::remove_if(edges.begin(), edges.end(), [](const EdgeRef& e) { return Vector3Distance(e.a, e.b) < 1e-4f; }), edges.end());
    std::vector<std::pair<std::vector<EdgeRef>, bool>> out;
    std::vector<bool> used(edges.size(), false);
    auto near = [](Vector3 u, Vector3 v) { return Vector3Distance(u, v) < 1e-3f; };
    auto dirOf = [](const EdgeRef& e) { return Vector3Normalize(Vector3Subtract(e.b, e.a)); };
    // the unused piece that carries on from `end` going along `dir`, turned to run away from `end`
    auto follow = [&](Vector3 end, Vector3 dir, EdgeRef& next) {
        for (size_t k = 0; k < edges.size(); k++) {
            if (used[k]) continue;
            EdgeRef e = edges[k];
            if (near(e.b, end)) std::swap(e.a, e.b);
            else if (!near(e.a, end)) continue;
            if (Vector3DotProduct(dirOf(e), dir) < 0.82f) continue;
            used[k] = true;
            next = e;
            return true;
        }
        return false;
    };
    for (size_t s = 0; s < edges.size(); s++) {
        if (used[s]) continue;
        used[s] = true;
        std::vector<EdgeRef> chain = {edges[s]};
        EdgeRef next;
        while (follow(chain.back().b, dirOf(chain.back()), next)) chain.push_back(next);
        while (true) {  // and backwards from the first piece
            EdgeRef back = chain.front();
            std::swap(back.a, back.b);
            if (!follow(back.b, dirOf(back), next)) break;
            std::swap(next.a, next.b);
            chain.insert(chain.begin(), next);
        }
        // pair the normals the same way all along (n1 = the face on the same side)
        for (size_t i = 1; i < chain.size(); i++) {
            const EdgeRef& p = chain[i - 1];
            EdgeRef& q = chain[i];
            if (Vector3DotProduct(q.n1, p.n1) + Vector3DotProduct(q.n2, p.n2) < Vector3DotProduct(q.n1, p.n2) + Vector3DotProduct(q.n2, p.n1))
                std::swap(q.n1, q.n2);
        }
        bool closed = chain.size() > 2 && near(chain.back().b, chain.front().a);
        out.push_back({chain, closed});
    }
    return out;
}

// With two sizes it matters which face or end comes first. The same way for all of the chains, however they were picked: the face
// that most of them share (the top, for the edges round it) is n1, and they run up, or else along X or Z.
static void sortSides(std::vector<std::pair<std::vector<EdgeRef>, bool>>& chains, bool faces, bool swap) {
    auto turnRound = [](std::vector<EdgeRef>& chain) {
        std::reverse(chain.begin(), chain.end());
        for (EdgeRef& e : chain) std::swap(e.a, e.b);
    };
    auto first = [](Vector3 d) { return std::fabs(d.y) > 1e-3f ? d.y > 0 : std::fabs(d.x) > 1e-3f ? d.x > 0 : d.z > 0; };
    if (!faces) {
        for (auto& [chain, closed] : chains)
            if (first(Vector3Subtract(chain.back().b, chain.front().a)) == swap) turnRound(chain);
        return;
    }
    auto side = [](const std::vector<EdgeRef>& chain, bool second) {  // how it looks on the whole; short when it turns a lot
        Vector3 sum{0, 0, 0};
        for (const EdgeRef& e : chain) sum = Vector3Add(sum, second ? e.n2 : e.n1);
        return Vector3Scale(sum, 1.0f / chain.size());
    };
    std::vector<std::array<Vector3, 2>> looks;
    for (const auto& [chain, closed] : chains) looks.push_back({side(chain, false), side(chain, true)});
    for (size_t k = 0; k < chains.size(); k++) {
        float shared[2] = {0, 0};
        for (int s = 0; s < 2; s++)
            for (size_t o = 0; o < chains.size(); o++)
                for (int t = 0; t < 2; t++) shared[s] += o != k && Vector3DotProduct(looks[k][s], looks[o][t]) > 0.99f;
        bool turn = shared[1] > shared[0];
        if (shared[0] == shared[1]) {
            const float even = Vector3Length(looks[k][1]) - Vector3Length(looks[k][0]);  // a flat face before a round one
            const Vector3 a = looks[k][0], b = looks[k][1];
            turn = std::fabs(even) > 0.01f ? even > 0 : std::fabs(std::fabs(a.y) - std::fabs(b.y)) > 0.01f ? std::fabs(b.y) > std::fabs(a.y) : std::fabs(b.x) > std::fabs(a.x) + 0.01f;
        }
        if (turn != swap) for (EdgeRef& e : chains[k].first) std::swap(e.n1, e.n2);
    }
}

int edgeCount(const std::vector<EdgeRef>& edges) { return (int)edgeChains(edges).size(); }

static Manifold edgePiece(const EdgeRef& e, float size, bool chamfer, const Manifold& part, std::string& error) {
    FacesNear faces(part, {e}, size * 2.5f);
    faces.concave = e.concave;
    const Vector3 along = Vector3Normalize(Vector3Subtract(e.b, e.a));
    return edgeCutter(e, size, chamfer, error, e.concave, faces.at(Vector3Lerp(e.a, e.b, 0.5f), e.n1, e.n2, along, size, chamfer));
}

// The cross-section of the material a fillet or chamfer takes off (or adds, flip) at an edge
// between faces with outward normals n1 and n2. `poly` is in the frame x, y (both square to the edge).
static bool edgeProfile(Vector3 n1, Vector3 n2, float size, bool chamfer, bool flip, Polygon2& poly, Vector3& x, Vector3& y, std::string& error, const Bends& bends, float other) {
    if (other < 0) other = size;
    n1 = Vector3Normalize(n1); n2 = Vector3Normalize(n2);
    if (flip) { n1 = Vector3Negate(n1); n2 = Vector3Negate(n2); }
    float c12 = Vector3DotProduct(n1, n2);
    if (c12 > 0.995f || c12 < -0.995f) { error = "An edge is flat (no corner to round)"; return false; }
    // Local frame: x = n1, y = n2 made square to n1
    x = n1;
    y = Vector3Normalize(Vector3Subtract(n2, Vector3Scale(n1, c12)));
    // In this frame face 1 lies along -y from the edge (x = 0), face 2 along the direction f2.
    Vector2 N1 = {1, 0}, N2 = {c12, std::sqrt(std::max(0.0f, 1 - c12 * c12))};
    Vector2 F1 = {0, -1};                       // into face 1, away from the edge
    Vector2 F2 = {N2.y, -N2.x};                 // into face 2 (square to its normal)
    if (F2.x * N1.x + F2.y * N1.y > 0) F2 = {-F2.x, -F2.y};
    // Outside edge? Then face 2 runs away from face 1's outside.
    if (Vector2DotProduct(F2, N1) > 1e-3f || Vector2DotProduct(F1, N2) > 1e-3f) {
        error = "Only outside edges can be rounded for now";
        return false;
    }
    const float eps = 0.02f;
    poly.clear();
    if (bends.curved) {
        // Each face as an arc from the edge: `s` along it, and how far it has come away from its flat
        auto on = [&](Vector2 F, Vector2 N, float k, float s, Vector2& normal) {
            if (std::fabs(k) < 1e-6f) { normal = N; return Vector2Scale(F, s); }
            const float a = s * k;
            normal = Vector2Subtract(Vector2Scale(N, std::cos(a)), Vector2Scale(F, std::sin(a)));
            return Vector2Add(Vector2Scale(F, std::sin(a) / k), Vector2Scale(N, (1 - std::cos(a)) / k));
        };
        // How deep a point lies under a face, and how far along the face it is
        auto depth = [&](Vector2 c, Vector2 F, Vector2 N, float k, float& s) {
            if (std::fabs(k) < 1e-6f) { s = Vector2DotProduct(c, F); return -Vector2DotProduct(c, N); }
            const Vector2 o = Vector2Scale(N, 1 / k), d = Vector2Subtract(c, o);
            const float sign = k > 0 ? 1.0f : -1.0f;
            s = std::atan2(sign * Vector2DotProduct(d, F), -sign * Vector2DotProduct(d, N)) / k;
            return (Vector2Length(d) - 1 / std::fabs(k)) * sign;
        };
        float s1 = size, s2 = chamfer ? other : size;
        Vector2 c = Vector2Scale(Vector2Add(N1, N2), -size / (1 + c12));  // as for flat faces; then moved until it touches both
        if (!chamfer) {
            float d1 = 0, d2 = 0;
            for (int step = 0; step < 30; step++) {
                d1 = depth(c, F1, N1, bends.k1, s1);
                d2 = depth(c, F2, N2, bends.k2, s2);
                if (std::fabs(d1 - size) + std::fabs(d2 - size) < 1e-5f * size) break;
                Vector2 g1, g2;
                on(F1, N1, bends.k1, s1, g1);  // (going against a face's normal takes it deeper)
                on(F2, N2, bends.k2, s2, g2);
                const float det = g1.x * g2.y - g1.y * g2.x, a = d1 - size, b = d2 - size;
                if (std::fabs(det) < 1e-3f) break;
                c = Vector2Add(c, {(a * g2.y - b * g1.y) / det, (g1.x * b - g2.x * a) / det});
            }
            if (!(std::fabs(d1 - size) + std::fabs(d2 - size) < 1e-2f * size) || s1 <= 0 || s2 <= 0 || std::fabs(s1 * bends.k1) > 1.5f || std::fabs(s2 * bends.k2) > 1.5f) {
                error = "The radius is too big for how the faces beside this edge bend";
                return false;
            }
        }
        Vector2 m1, m2, n;
        const Vector2 t1 = on(F1, N1, bends.k1, s1, m1), t2 = on(F2, N2, bends.k2, s2, m2);
        // The part's round faces are really many flat ones, so they lie a little to either side of the arcs here: the piece reaches
        // well past them, and leaves each face on a gentle slope, so that no step (and no line) shows where it ends.
        const float past = std::clamp(size * 0.1f, 0.02f, 0.2f), lip = past / 3;
        auto slope = [&](Vector2 t, Vector2 m, Vector2 f) {
            const Vector2 along = Vector2DotProduct({m.y, -m.x}, f) > 0 ? Vector2{m.y, -m.x} : Vector2{-m.y, m.x};
            return Vector2Add(t, Vector2Add(Vector2Scale(along, lip * 3), Vector2Scale(m, lip)));
        };
        if (chamfer) poly.push_back(t1);
        poly.push_back(slope(t1, m1, F1));
        for (int k = kBendSteps; k >= 0; k--) {
            const Vector2 p = on(F1, N1, bends.k1, s1 * (k + 1) / (kBendSteps + 1), n);
            poly.push_back(Vector2Add(p, Vector2Scale(n, past)));
        }
        poly.push_back(Vector2Scale(Vector2Add(N1, N2), past * 1.5f));
        for (int k = 0; k <= kBendSteps; k++) {
            const Vector2 p = on(F2, N2, bends.k2, s2 * (k + 1) / (kBendSteps + 1), n);
            poly.push_back(Vector2Add(p, Vector2Scale(n, past)));
        }
        poly.push_back(slope(t2, m2, F2));
        if (chamfer) { poly.push_back(t2); return true; }
        const float a1 = std::atan2(m1.y, m1.x), a2 = std::atan2(m2.y, m2.x);
        float sweep = a1 - a2;
        while (sweep > PI) sweep -= 2 * PI;
        while (sweep < -PI) sweep += 2 * PI;
        for (int k = 0; k <= 24; k++) {
            const float a = a2 + sweep * k / 24;
            poly.push_back({c.x + size * std::cos(a), c.y + size * std::sin(a)});
        }
        return true;
    }
    if (chamfer) {
        Vector2 t1 = Vector2Scale(F1, size), t2 = Vector2Scale(F2, other);
        poly = {t1, Vector2Add(t1, Vector2Scale(N1, eps)), Vector2Scale(Vector2Add(N1, N2), eps * 2),
                Vector2Add(t2, Vector2Scale(N2, eps)), t2};
    } else {
        // circle centre: inside, at distance `size` from both faces
        Vector2 c = Vector2Scale(Vector2Add(N1, N2), -size / (1 + c12));
        Vector2 t1 = Vector2Add(c, Vector2Scale(N1, size)), t2 = Vector2Add(c, Vector2Scale(N2, size));
        poly.push_back(Vector2Add(t1, Vector2Scale(N1, eps)));
        poly.push_back(Vector2Scale(Vector2Add(N1, N2), eps * 2));
        poly.push_back(Vector2Add(t2, Vector2Scale(N2, eps)));
        // arc back from t2 to t1 around c, bulging toward the edge
        float a1 = std::atan2(N1.y, N1.x), a2 = std::atan2(N2.y, N2.x);
        float sweep = a1 - a2;
        while (sweep > PI) sweep -= 2 * PI;
        while (sweep < -PI) sweep += 2 * PI;
        const int steps = 24;
        for (int k = 0; k <= steps; k++) {
            float a = a2 + sweep * k / steps;
            poly.push_back({c.x + size * std::cos(a), c.y + size * std::sin(a)});
        }
    }
    return true;
}

// Where two inside edges end at an outside corner (the foot of a square post on a plate), both roundings run on past it until they meet
// in a mitre. Each by itself would stop there with a cut-off end. These are the pieces that go into those corners.
static std::vector<Manifold> mitres(const std::vector<std::pair<std::vector<EdgeRef>, bool>>& chains, float size, bool chamfer, const Manifold& part) {
    struct End { size_t chain; Vector3 at, on; const EdgeRef* e; };  // on: the way it would run on
    std::vector<End> ends;
    for (size_t c = 0; c < chains.size(); c++) {
        const auto& [chain, closed] = chains[c];
        if (closed) continue;
        const EdgeRef &first = chain.front(), &last = chain.back();
        ends.push_back({c, first.a, Vector3Normalize(Vector3Subtract(first.a, first.b)), &first});
        ends.push_back({c, last.b, Vector3Normalize(Vector3Subtract(last.b, last.a)), &last});
    }
    std::vector<Manifold> out;
    for (size_t i = 0; i < ends.size(); i++)
        for (size_t k = i + 1; k < ends.size(); k++) {
            const End &p = ends[i], &q = ends[k];
            if (!p.e->concave || !q.e->concave || p.chain == q.chain || Vector3Distance(p.at, q.at) > 1e-3f) continue;
            // (an outside edge that is rounded in the same step and ends there takes the corner away)
            if (std::any_of(ends.begin(), ends.end(), [&](const End& o) { return !o.e->concave && Vector3Distance(o.at, p.at) < 1e-3f; })) continue;
            const Vector3 pn[2] = {Vector3Normalize(p.e->n1), Vector3Normalize(p.e->n2)}, qn[2] = {Vector3Normalize(q.e->n1), Vector3Normalize(q.e->n2)};
            for (int a = 0; a < 2; a++)
                for (int b = 0; b < 2; b++) {
                    // one flat face under both of them, and each runs on out of the other's wall
                    if (Vector3DotProduct(pn[a], qn[b]) < 0.9999f || Vector3DotProduct(p.on, qn[1 - b]) < 0.05f || Vector3DotProduct(q.on, pn[1 - a]) < 0.05f) continue;
                    std::string cant;
                    Manifold both[2];
                    for (int s = 0; s < 2; s++) {
                        const End& o = s ? q : p;
                        EdgeRef more = *o.e;
                        more.a = Vector3Subtract(o.at, Vector3Scale(o.on, 0.02f));
                        more.b = Vector3Add(o.at, Vector3Scale(o.on, 8 * size));
                        both[s] = edgeCutter(more, size, chamfer, cant, true, {});
                    }
                    if (!cant.empty()) continue;
                    const Manifold corner = both[0] ^ both[1];
                    if (corner.IsEmpty()) continue;
                    // there has to be a floor under all of it
                    const manifold::vec3 up(pn[a].x, pn[a].y, pn[a].z);
                    const Manifold foot = corner.TrimByPlane(-up, -linalg::dot(up, manifold::vec3(p.at.x, p.at.y, p.at.z)));
                    if ((foot - part).Volume() < 0.02 * foot.Volume()) out.push_back(corner);
                }
        }
    return out;
}

// What a fillet or chamfer takes off at these edges, and what it adds at inside ones. Nothing when something is wrong.
// `size2` (when it is 0 or more) is the radius at the other end of an edge, or the bevel's distance on its other side.
static std::vector<Manifold> edgeRoundings(const std::vector<EdgeRef>& edges, float size, bool chamfer, const Manifold& part, std::string& error, float size2, bool swap) {
    const bool two = size2 >= 0;
    std::vector<Manifold> cutters, fillers;
    auto chains = edgeChains(edges);
    if (two) sortSides(chains, chamfer, swap);
    for (const auto& [chain, closed] : chains) {
      if (two && !chamfer && closed) { error = "An edge that goes all the way round has no ends, so it can't have a radius for each. Use one radius there"; break; }
      bool concave = chain[0].concave;
      for (const EdgeRef& e : chain)
          if (e.concave != concave) { error = "A curved edge can't be inside and outside at once"; break; }
      if (!error.empty()) break;
      Manifold c = chain.size() == 1 && !two ? edgePiece(chain[0], size, chamfer, part, error)
                                             : edgeSweep(chain, closed, size, chamfer, part, error, size2);
      if (!error.empty()) break;
      (concave ? fillers : cutters).push_back(c);
    }
    if (!error.empty()) return {};
    if (!two) for (const Manifold& corner : mitres(chains, size, chamfer, part)) fillers.push_back(corner);
    return {Manifold::BatchBoolean(cutters, manifold::OpType::Add), Manifold::BatchBoolean(fillers, manifold::OpType::Add)};
}

static Manifold edgeCutter(const EdgeRef& e, float size, bool chamfer, std::string& error, bool flip, const Bends& bends) {
    Vector3 d = Vector3Subtract(e.b, e.a);
    float len = Vector3Length(d);
    if (len < 1e-4f) { error = "An edge is too short"; return Manifold(); }
    Polygon2 poly;
    Vector3 x, y;
    if (!edgeProfile(e.n1, e.n2, size, chamfer, flip, poly, x, y, error, bends)) return Manifold();
    if (signedArea(poly) < 0) std::reverse(poly.begin(), poly.end());
    Polygons ps;
    SimplePolygon sp;
    for (Vector2 p : poly) sp.push_back({p.x, p.y});
    ps.push_back(sp);
    const float ext = flip ? 0.0f : 0.02f;  // pieces that add material must not stick out past the ends
    Manifold m = Manifold::Extrude(ps, len + 2 * ext).Translate({0, 0, -ext});
    // Local z runs from a to b (a mirrored frame is fine: Manifold keeps the solid the right way out).
    return m.Transform(frame(x, y, Vector3Normalize(d), e.a));
}

static Manifold solidFrom(const Feature& f, const Feature& sketch, Polygon2 outer, std::vector<Polygon2> holes, std::string& error, Skins* skins);

// The areas of a feature, put together where they touch: areas side by side become one piece without a seam.
static bool featureAreas(const Feature& f, const Feature& sketch, CrossSection& all) {
    std::vector<int> ids = f.moreShapes;
    ids.insert(ids.begin(), f.shapeId);
    std::vector<CrossSection> areas;
    for (int id : ids) {
        Feature one = f;
        one.shapeId = id;
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (!featureRegion(sketch, one, outer, holes)) return false;
        areas.push_back(CrossSection(toPolygons(outer, holes, false, false)));
    }
    if (f.thin > 0 && ids.size() > 1) {  // walls that meet end to end get the same round corner as inside one line
        std::vector<Vector2> ends;
        for (int id : ids)
            for (const Shape& s : sketch.shapes)
                if (s.id == id && isOpenCurve(sketch, id)) { ends.push_back(s.pts.front()); ends.push_back(s.pts.back()); }
        for (size_t i = 0; i < ends.size(); i++)
            for (size_t k = 0; k < i; k++)
                if (Vector2Distance(ends[i], ends[k]) < 2e-3f) { areas.push_back(CrossSection::Circle(f.thin / 2, 48).Translate({ends[i].x, ends[i].y})); break; }
    }
    all = areas.size() == 1 ? areas[0] : CrossSection::BatchBoolean(areas, manifold::OpType::Add);
    return true;
}

float featureArea(const Feature& f, const Feature& sketch) {
    CrossSection all;
    return featureAreas(f, sketch, all) ? (float)all.Area() : 0.0f;
}

static bool areaOf(const Feature& f, const Feature& sketch, int id, CrossSection& out, bool filled = false) {
    Feature one = f;
    one.shapeId = id;
    Polygon2 outer;
    std::vector<Polygon2> holes;
    if (!featureRegion(sketch, one, outer, holes)) return false;
    if (filled) holes.clear();
    out = CrossSection(toPolygons(outer, holes, false, false));
    return true;
}

bool keepAreas(Feature& f, const Feature& before, const Feature& now, std::vector<int>& kept) {
    if (f.type == FeatureType::Extrude && f.thin > 0 && f.sketchId == now.id && before.id == now.id) {  // walls along lines: a line that was deleted goes
        const size_t had = f.moreShapes.size();
        auto gone = [&](int id) { return std::none_of(now.shapes.begin(), now.shapes.end(), [&](const Shape& s) { return s.id == id; }); };
        f.moreShapes.erase(std::remove_if(f.moreShapes.begin(), f.moreShapes.end(), gone), f.moreShapes.end());
        return f.moreShapes.size() != had;
    }
    if ((f.type != FeatureType::Extrude && f.type != FeatureType::Revolve) || f.thin > 0 || f.sketchId != now.id || before.id != now.id) return false;
    const std::vector<int> wasMore = f.moreShapes;
    const int wasMain = f.shapeId;
    auto shape = [](const Feature& sk, int id) {
        for (const Shape& s : sk.shapes)
            if (s.id == id) return &s;
        return (const Shape*)nullptr;
    };
    CrossSection old;
    if (!featureAreas(f, before, old)) return false;
    std::vector<int> all;  // everything that can be extruded now
    for (const Shape& s : now.shapes)
        if (isProfile(s)) all.push_back(s.id);
    std::vector<SketchRegion> wasRegions = sketchRegions(before), regions = sketchRegions(now);
    auto regionIn = [](const std::vector<SketchRegion>& list, int id) {
        return std::any_of(list.begin(), list.end(), [&](const SketchRegion& r) { return r.shape.id == id; });
    };
    for (const SketchRegion& r : regions) all.push_back(r.shape.id);
    auto share = [](const CrossSection& part, const CrossSection& of) {  // how much of `part` lies in `of`
        const double a = part.Area();
        return a > 1e-6 ? (part ^ of).Area() / a : 0.0;
    };

    // an area between lines that was split or got another border is now the areas that lie in its place
    std::vector<int> ids{f.shapeId};
    ids.insert(ids.end(), f.moreShapes.begin(), f.moreShapes.end());
    CrossSection whole, one;  // the picked shapes that are closed on their own: an area in one of those is in already
    for (int id : ids)
        if (id < kRegionIdBase && shape(now, id) && areaOf(f, now, id, one)) whole = whole + one;
    std::vector<int> next;
    for (size_t k = 0; k < ids.size(); k++) {
        const int id = ids[k];
        if (id < kRegionIdBase) {
            if (k == 0 || shape(now, id)) next.push_back(id);  // (an extra shape that was deleted goes out of the extrude too)
            continue;
        }
        if (regionIn(regions, id)) { next.push_back(id); continue; }
        CrossSection was, here;
        bool found = false;
        std::vector<int> bounds;  // the shapes around it
        for (const SketchRegion& r : wasRegions)
            if (r.shape.id == id) bounds = r.owners;
        auto holds = [](const std::vector<int>& a, const std::vector<int>& b) { return std::includes(a.begin(), a.end(), b.begin(), b.end()); };
        if (areaOf(f, before, id, was) && !was.IsEmpty())
            for (const SketchRegion& r : regions) {
                if (regionIn(wasRegions, r.shape.id) || !areaOf(f, now, r.shape.id, here) || here.IsEmpty() || share(here, whole) > 0.9) continue;
                const double fresh = share(here, was), covered = share(was, here);
                if (fresh > 0.9 || (covered > 0.9 && share(here, old) > 0.9) ||
                    // it was split, or two became one, and the sizes changed in the same go: told by the lines around it
                    ((holds(bounds, r.owners) || holds(r.owners, bounds)) && std::max(fresh, covered) > 0.5)) { next.push_back(r.shape.id); found = true; }
            }
        if (!found) next.push_back(id);  // gone: the step says so, instead of leaving a piece out without a word. It may come back with the next number
    }
    auto within = [&](const Feature& sk, int id, const std::vector<int>& others) {  // inside the outline of one of the others
        CrossSection mine, other;
        if (!areaOf(f, sk, id, mine, true)) return false;
        return std::any_of(others.begin(), others.end(), [&](int o) { return o != id && areaOf(f, sk, o, other, true) && share(mine, other) > 0.999; });
    };
    for (size_t k = next.size(); k-- > 1;)  // it only filled a place in the middle, and was moved out of there
        if (shape(before, next[k]) && shape(now, next[k]) && within(before, next[k], ids) && !within(now, next[k], next)) next.erase(next.begin() + k);
    std::vector<int> once;
    for (int id : next)
        if (std::find(once.begin(), once.end(), id) == once.end()) once.push_back(id);
    f.shapeId = once[0];
    f.moreShapes.assign(once.begin() + 1, once.end());

    // what lies in the middle of it now, and wasn't a hole before
    CrossSection area;
    if (featureAreas(f, now, area)) {
        const CrossSection lost = old - area;
        if (lost.Area() > 1e-4) {
            std::vector<std::pair<const Shape*, double>> holes;  // the holes it had: another one just like it is meant as a hole as well
            CrossSection a, filled;
            for (const Shape& s : before.shapes)
                if (isProfile(s) && areaOf(f, before, s.id, a, true) && share(a, old) < 0.1) holes.push_back({&s, a.Area()});
            for (int id : all) {
                if (std::find(once.begin(), once.end(), id) != once.end() || !areaOf(f, now, id, a)) continue;
                if (share(a, lost) < 0.9) continue;
                if (const Shape* s = shape(now, id)) {
                    if (shape(before, id)) {  // it was there: only if it was moved in from outside
                        if (!areaOf(f, before, id, filled, true) || within(before, id, ids)) continue;
                    } else if (areaOf(f, now, id, filled, true) && std::any_of(holes.begin(), holes.end(), [&](const auto& h) {
                                   return h.first->type == s->type && std::fabs(h.second - filled.Area()) < 1e-3 * h.second; })) {
                        continue;
                    }
                } else if (regionIn(wasRegions, id)) {
                    continue;
                }
                f.moreShapes.push_back(id);
                kept.push_back(id);
            }
        }
    }
    return f.moreShapes != wasMore || f.shapeId != wasMain;
}

// Why nothing can be made from shape `id` of a sketch.
static std::string noShape(const Feature& sketch, int id, const std::string& what) {
    for (const Shape& s : sketch.shapes)
        if (s.id == id) return what + " in " + sketch.name + " isn't closed any more. Close it, or edit this and click another";
    return what + " is gone from " + sketch.name + ". Edit this and click another";
}

// How many ridges go round a grip pattern this deep
static int gripTeeth(double r, double deep) { return std::max(6, (int)std::lround(2 * PI * r / std::max(1.2, 4 * std::min(deep, r * 0.3)))); }

static Manifold makeSolid(const Feature& f, const Feature& sketch, std::string& error, Skins* skins) {
    if (f.moreShapes.empty()) {
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (featureRegion(sketch, f, outer, holes)) return solidFrom(f, sketch, outer, holes, error, skins);
        error = noShape(sketch, f.shapeId, "The area it was made from");
        return Manifold();
    }
    CrossSection all;
    if (!featureAreas(f, sketch, all)) {
        error = "One of the areas it was made from in " + sketch.name + " is gone, or isn't closed any more. Edit this and click the areas again";
        return Manifold();
    }
    std::vector<Manifold> pieces;
    for (const CrossSection& piece : all.Decompose()) {
        Polygon2 outer;
        std::vector<Polygon2> holes;
        for (const SimplePolygon& loop : piece.ToPolygons()) {
            Polygon2 q;
            for (auto v : loop) q.push_back({(float)v.x, (float)v.y});
            if (signedArea(q) > 0) outer = q; else holes.push_back(q);
        }
        if (outer.size() < 3) continue;
        pieces.push_back(solidFrom(f, sketch, outer, holes, error, skins));
        if (!error.empty()) return Manifold();
    }
    return Manifold::BatchBoolean(pieces, manifold::OpType::Add);
}

// Manifold::Extrude, with the smooth surfaces. smooth: where the points of the loops are on the curves they stand in for;
// cuts: which of them are corners.
static Manifold twistedExtrude(const Polygons& loops, const Polygons& smooth, const std::vector<std::vector<char>>& cuts, double height, int divs, double degrees, double top, Skins* skins) {
    const int layers = divs + 1;
    auto placed = [&](manifold::vec2 q, int layer) {
        const double part = layer / (double)layers, angle = part * degrees, c = manifold::cosd(angle), s = manifold::sind(angle), size = 1 + (top - 1) * part;
        return manifold::vec3(size * (c * q.x - s * q.y), size * (s * q.x + c * q.y), height * part);
    };
    std::vector<int> high = {0};
    const int half = std::max(1, (int)(180 / (std::fabs(degrees) / layers)));  // a patch goes round half a turn at most
    for (int k = half; k < layers; k += half) high.push_back(k);
    high.push_back(layers);
    std::vector<uint32_t> bandOf(layers);
    for (size_t g = 0; g + 1 < high.size(); g++) for (int k = high[g]; k < high[g + 1]; k++) bandOf[k] = (uint32_t)g;

    manifold::MeshGL64 mesh;
    mesh.numProp = 3;
    size_t round = 0;
    for (const auto& loop : loops) round += loop.size();
    for (int k = 0; k <= layers; k++)
        for (const auto& loop : loops)
            for (manifold::vec2 q : loop) { const manifold::vec3 p = placed(q, k); mesh.vertProperties.insert(mesh.vertProperties.end(), {p.x, p.y, p.z}); }
    auto tri = [&](uint64_t a, uint64_t b, uint64_t c, uint64_t face) { mesh.triVerts.insert(mesh.triVerts.end(), {a, b, c}); mesh.faceID.push_back(face); };
    auto skin = std::make_shared<Skin>();
    size_t start = 0;
    for (size_t l = 0; l < loops.size(); l++) {
        const int n = (int)loops[l].size();
        const std::vector<int> around = ringCuts(cuts[l]);
        const uint32_t first = addNet(*skin, high, around, [&](int row, int col) { return placed(smooth[l][col % n], row); });
        std::vector<uint32_t> patchOf(n);
        for (size_t h = 0; h + 1 < around.size(); h++) for (int i = around[h]; i < around[h + 1]; i++) patchOf[i % n] = (uint32_t)h;
        for (int k = 1; k <= layers; k++)
            for (int i = 0; i < n; i++) {
                const uint64_t here = start + round * k + i, last = start + round * k + (i + n - 1) % n;
                const uint64_t face = first + bandOf[k - 1] * (around.size() - 1) + patchOf[(i + n - 1) % n];
                tri(here, last, here - round, face);
                tri(last, last - round, here - round, face);
            }
        start += n;
    }
    for (const manifold::ivec3& t : manifold::Triangulate(loops)) {
        tri(t[0], t[2], t[1], skin->patches.size());
        tri(t[0] + round * layers, t[1] + round * layers, t[2] + round * layers, skin->patches.size() + 1);
    }
    wear(mesh, skin, skins);
    return Manifold(mesh);
}

static Manifold solidFrom(const Feature& f, const Feature& sketch, Polygon2 outer, std::vector<Polygon2> holes, std::string& error, Skins* skins) {
    const SketchPlane& p = sketch.plane;

    if (f.type == FeatureType::Extrude) {
        if (std::fabs(f.distance) < 1e-4f) { error = "Distance is zero"; return Manifold(); }
        double h = std::fabs(f.distance);
        bool fancy = f.taper != 0.0f || f.endEdge != 0 || f.startEdge != 0;
        bool multi = false;
        for (const Shape& s : sketch.shapes)
            if (s.id == f.shapeId && isMultiLoop(s)) multi = true;
        if (fancy && (multi || holes.size() > 0)) {
            // The lofted extrude needs one clean outline with simple holes.
            for (const Polygon2& hh : holes)
                if (!polygonInsidePolygon(hh, outer)) multi = true;
            if (multi) { error = "Taper/rounded edges don't work on text or offsets yet"; return Manifold(); }
        }
        Manifold m;
        bool twisted = std::fabs(f.twist) > 1e-3f || std::fabs(f.endScale - 100.0f) > 1e-3f;
        if (twisted && fancy) { error = "Twist and end size can't be mixed with taper or rounded edges"; return Manifold(); }
        double endS = std::max(0.0f, f.endScale) / 100.0;
        // Twist and end size work around the middle of the shape's bounding box.
        Vector2 mid{0, 0};
        if (twisted) {
            Vector2 lo = outer[0], hi = outer[0];
            for (Vector2 q : outer) { lo = Vector2Min(lo, q); hi = Vector2Max(hi, q); }
            mid = Vector2Scale(Vector2Add(lo, hi), 0.5f);
        }
        // polys scaled by `pre` around the middle, then extruded with a turn and an end scale
        auto twistExtrude = [&](const Polygons& polys, double height, double degrees, double pre = 1.0, double top = 1.0) {
            // Long straight sides are cut into short pieces first: a turned side is a curved surface, and
            // wide flat triangles across it would fold into visible creases.
            Polygons moved, smooth;  // smooth: on the curves that the short pieces stand in for
            std::vector<std::vector<char>> cuts;
            for (const auto& sp : polys) {
                manifold::SimplePolygon out, curve;
                std::vector<char> cut;
                std::vector<Vector3> corners;
                for (manifold::vec2 q : sp) corners.push_back({(float)q.x, (float)q.y, 0});
                const RoundLine line(corners, true);
                for (size_t i = 0; i < sp.size(); i++) {
                    manifold::vec2 a = sp[i], b = sp[(i + 1) % sp.size()];
                    int pieces = std::fabs(degrees) > 1e-3 ? std::clamp((int)std::ceil(std::hypot(b.x - a.x, b.y - a.y) / 1.0), 1, 200) : 1;
                    for (int k = 0; k < pieces; k++) {
                        out.push_back(a + (b - a) * (double(k) / pieces));
                        const Vector3 q = line.at(i, (float)k / pieces);
                        curve.push_back({q.x, q.y});
                        cut.push_back(k == 0 && line.ends(i));
                    }
                }
                moved.push_back(out);
                smooth.push_back(curve);
                cuts.push_back(cut);
            }
            for (Polygons* all : {&moved, &smooth})
                for (auto& sp : *all)
                    for (auto& v : sp) { v.x = (v.x - mid.x) * pre; v.y = (v.y - mid.y) * pre; }
            int divs = std::max(1, (int)std::ceil(std::fabs(degrees) / 3.0));
            if (std::fabs(degrees) > 1e-3 && top > 0) return twistedExtrude(moved, smooth, cuts, height, divs, degrees, top, skins).Translate({mid.x, mid.y, 0});
            return Manifold::Extrude(moved, height, divs, degrees, manifold::vec2(top, top)).Translate({mid.x, mid.y, 0});
        };
        double total0 = f.symmetric ? 2 * h : h;
        if (twisted) {
            m = twistExtrude(toPolygons(outer, holes, false, false), total0, f.twist, 1.0, endS);
        } else if (fancy) {
            // Built along +z from 0 (sketch) to the far end; flipped afterwards for negative distances.
            m = loftExtrude(outer, holes, 0.0f, (float)(f.symmetric ? 2 * h : h), f, error);
            if (!error.empty()) return Manifold();
        } else {
            m = Manifold::Extrude(toPolygons(outer, holes, false, false), f.symmetric ? 2 * h : h);
        }
        if (f.shell) {
            float t = std::max(0.05f, f.wall);
            CrossSection inner = CrossSection(toPolygons(outer, holes, false, false), CrossSection::FillRule::EvenOdd)
                                     .Offset(-t, CrossSection::JoinType::Miter);
            if (inner.IsEmpty()) { error = "Wall is too thick for this shape"; return Manifold(); }
            double total = f.symmetric ? 2 * h : h;
            // the cavity runs from z0 (above the bottom wall, or below the start when that end is open)
            double z0 = f.shellOpenStart ? -1.0 : t;
            double depth = (f.shellOpenEnd ? total + 1.0 : total - t) - z0;
            if (depth <= 0) { error = "Wall is too thick for this height"; return Manifold(); }
            Manifold cavity;
            if (f.taper != 0.0f) {
                // Taper the inside too, so the wall stays even. Split the offset outline into outers + holes.
                Polygons polys = inner.ToPolygons();
                std::vector<Polygon2> outers, innerHoles;
                for (const auto& sp : polys) {
                    Polygon2 p;
                    for (auto v : sp) p.push_back({(float)v.x, (float)v.y});
                    (signedArea(p) > 0 ? outers : innerHoles).push_back(p);
                }
                Feature tf;
                tf.taper = f.taper;
                // The cavity starts t higher, so its outline must already be pulled in by that much taper.
                float pre = (float)z0 * std::tan(f.taper * DEG2RAD);
                std::vector<Manifold> pieces;
                for (const Polygon2& o : outers) {
                    std::vector<Polygon2> hs;
                    for (const Polygon2& hh : innerHoles)
                        if (polygonInsidePolygon(hh, o)) hs.push_back(hh);
                    Polygon2 oo = offsetLoop(orient(o, true), pre);
                    std::vector<Polygon2> hh2;
                    for (const Polygon2& hh : hs) hh2.push_back(offsetLoop(orient(hh, false), pre));
                    std::string e2;
                    Manifold piece = loftExtrude(oo, hh2, 0.0f, (float)depth, tf, e2);
                    if (e2.empty()) pieces.push_back(piece);
                }
                cavity = Manifold::BatchBoolean(pieces, manifold::OpType::Add).Translate({0, 0, z0});
            } else if (twisted) {
                // the same turn and growth per mm as the outside, starting where the bottom wall ends
                double rate = f.twist / total;
                double s0 = 1 + (endS - 1) * z0 / total, s1 = 1 + (endS - 1) * (z0 + depth) / total;
                if (s0 < 1e-3 || s1 < 1e-3) { error = "The end is too small to hollow out"; return Manifold(); }
                Manifold c = twistExtrude(inner.ToPolygons(), depth, rate * depth, s0, s1 / s0).Translate({-mid.x, -mid.y, 0});
                cavity = c.Rotate(0, 0, rate * z0).Translate({mid.x, mid.y, z0});
            } else {
                cavity = Manifold::Extrude(inner.ToPolygons(), depth).Translate({0, 0, z0});
            }
            m = m - cavity;
        }
        if (f.knurl > 1e-3f && !f.threadPlain) {
            // Grip pattern: keep only what lies inside a cylinder whose side has the pattern cut into it.
            Vector2 c = {0, 0};
            for (Vector2 q : outer) c = Vector2Add(c, q);
            c = Vector2Scale(c, 1.0f / std::max<size_t>(1, outer.size()));
            float rMin = 1e9f, rMax = 0;
            for (Vector2 q : outer) { float r = Vector2Distance(q, c); rMin = std::min(rMin, r); rMax = std::max(rMax, r); }
            if (outer.size() < 8 || rMax - rMin > 0.03f * rMax) { error = "The grip pattern needs a round shape"; return Manifold(); }
            double R = rMax, depth = std::min<double>(f.knurl, R * 0.3);
            double total = f.symmetric ? 2 * h : h;
            int teeth = gripTeeth(R, f.knurl);
            double pitch = 2 * PI * R / teeth;
            // a square grid, one step = pitch / 4 both ways, lined up with z = 0, so every crease of the
            // pattern runs along grid lines or quad diagonals
            int nA = teeth * 4;
            double step = pitch / 4;
            int z0i = -(int)std::ceil(1.0 / step), z1i = (int)std::ceil((total + 1.0) / step);
            int nZ = z1i - z0i;
            bool straight = f.knurlStraight;
            auto tri = [](double x) { x -= std::floor(x); return std::fabs(2 * x - 1); };
            auto grooveAt = [&](double sArc, double z) {
                return straight ? tri(sArc / pitch) : std::max(tri((sArc + z) / pitch), tri((sArc - z) / pitch));
            };
            std::vector<double> gv;
            const double zLow = z0i * step, zHigh = z1i * step;
            manifold::MeshGL km;
            km.numProp = 3;
            // The smooth surfaces: the slopes between a groove and the ridge beside it. With crossing grooves that is a side of
            // a diamond, and which one it is comes from where it lies in both rows of grooves (counted in half pitches).
            auto skin = std::make_shared<Skin>();
            std::map<std::array<int, 3>, uint32_t> slopes;
            auto slopeAt = [&](double sArc, double z) {
                const double p = (straight ? sArc : sArc + z) / pitch, q = (straight ? 0 : sArc - z) / pitch;
                const bool first = straight || tri(p) >= tri(q);
                const int along = (int)std::floor((first ? p : q) * 2), across = straight ? 0 : (int)std::floor(first ? q : p);
                auto [it, fresh] = slopes.insert({{first, along, across}, 0});
                if (fresh)
                    it->second = addNet(*skin, {0, 4}, {0, 4}, [&](int row, int col) {
                        const double u = (along + row / 4.0) / 2, v = across + col / 4.0, a = first ? u : v, b = first ? v : u;
                        const double s = straight ? u * pitch : (a + b) / 2 * pitch, h = straight ? zLow + (zHigh - zLow) * col / 4 : (a - b) / 2 * pitch;
                        const double r = R - depth * tri(u), angle = s / R;
                        return manifold::vec3(c.x + r * std::cos(angle), c.y + r * std::sin(angle), h);
                    });
                return it->second;
            };
            for (int iz = 0; iz <= nZ; iz++) {
                double z = (z0i + iz) * step;
                for (int ia = 0; ia < nA; ia++) {
                    double a = 2 * PI * ia / nA;
                    double g = grooveAt(ia * step, z);
                    gv.push_back(g);
                    double r = R - depth * g;
                    km.vertProperties.push_back((float)(c.x + r * std::cos(a)));
                    km.vertProperties.push_back((float)(c.y + r * std::sin(a)));
                    km.vertProperties.push_back((float)z);
                }
            }
            double zTop = z1i * step, zBot = z0i * step;
            uint32_t bottomC = (uint32_t)((nZ + 1) * nA), topC = bottomC + 1;
            km.vertProperties.insert(km.vertProperties.end(), {c.x, c.y, (float)zBot, c.x, c.y, (float)zTop});
            auto t3 = [&](uint32_t a, uint32_t b, uint32_t d) { km.triVerts.insert(km.triVerts.end(), {a, b, d}); };
            auto slope = [&](double ia, double iz) { km.faceID.push_back(slopeAt(ia * step, (z0i + iz) * step)); };
            for (int iz = 0; iz < nZ; iz++)
                for (int ia = 0; ia < nA; ia++) {
                    uint32_t a0 = iz * nA + ia, a1 = iz * nA + (ia + 1) % nA, b0 = a0 + nA, b1 = a1 + nA;
                    // split along the diagonal the pattern folds on (the one that gets the middle right)
                    double mid = grooveAt((ia + 0.5) * step, (z0i + iz + 0.5) * step);
                    if (std::fabs((gv[a0] + gv[b1]) / 2 - mid) <= std::fabs((gv[a1] + gv[b0]) / 2 - mid)) { t3(a0, a1, b1); slope(ia + 2 / 3.0, iz + 1 / 3.0); t3(a0, b1, b0); slope(ia + 1 / 3.0, iz + 2 / 3.0); }
                    else { t3(a0, a1, b0); slope(ia + 1 / 3.0, iz + 1 / 3.0); t3(a1, b1, b0); slope(ia + 2 / 3.0, iz + 2 / 3.0); }
                }
            for (int ia = 0; ia < nA; ia++) {
                t3(bottomC, (ia + 1) % nA, ia);
                t3(topC, nZ * nA + ia, nZ * nA + (ia + 1) % nA);
                km.faceID.insert(km.faceID.end(), {(uint32_t)skin->patches.size(), (uint32_t)skin->patches.size() + 1});
            }
            wear(km, skin, skins);
            Manifold grip(km);
            if (grip.Status() != Manifold::Error::NoError) { error = "Could not make the grip pattern"; return Manifold(); }
            m = m ^ grip;
        }
        if (f.symmetric) m = m.Translate({0, 0, -h});
        else if (f.distance < 0) m = m.Mirror({0, 0, 1});
        if (f.wrapRadius > 1e-3f) {
            // Bend it round a cylinder that touches the sketch plane along the sketch's Y (or X) axis
            // and lies behind it: distance across becomes distance round, height above the plane
            // becomes height above the cylinder. Long triangles are split first so they can bend.
            double R = f.wrapRadius;
            bool alongX = f.wrapAxis == 1;
            manifold::Box bb = m.BoundingBox();
            double across = alongX ? std::max(std::fabs(bb.min.y), std::fabs(bb.max.y)) : std::max(std::fabs(bb.min.x), std::fabs(bb.max.x));
            if (across > PI * R) { error = "Too wide to wrap: it would go more than once round the cylinder"; return Manifold(); }
            if (bb.min.z < -R + 1e-3) { error = "Deeper than the cylinder's radius"; return Manifold(); }
            m = m.RefineToLength(std::max(0.3, R * 0.05)).Warp([R, alongX](manifold::vec3& v) {
                double s = alongX ? v.y : v.x;
                double r = R + v.z, a = s / R;
                double out = r * std::sin(a);
                v.z = r * std::cos(a) - R;
                if (alongX) v.y = out; else v.x = out;
            });
            if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) { error = "Could not wrap this shape"; return Manifold(); }
        }
        return m.Transform(frame(p.u, p.v, p.n, p.origin));
    }

    // Revolve. Manifold spins the 2D shape around its Y axis (x = radius), and Y becomes Z.
    float angle = Clamp(f.angle, -360.0f, 360.0f);
    if (std::fabs(angle) < 0.01f) { error = "Angle is zero"; return Manifold(); }
    // Around a line drawn in the sketch: move everything so the line becomes the Y axis.
    SketchPlane pl = p;
    if (f.axis >= 2) {
        Vector2 a, d;
        if (f.axis == 3) {  // a construction axis
            d = {Vector3DotProduct(f.con.n, p.u), Vector3DotProduct(f.con.n, p.v)};
            if (std::fabs(Vector3DotProduct(f.con.n, p.n)) > 1e-3f || std::fabs(Vector3DotProduct(Vector3Subtract(f.con.origin, p.origin), p.n)) > 2e-3f) {
                error = "The axis doesn't lie in the plane of the sketch";
                return Manifold();
            }
            a = p.to2D(f.con.origin);
        } else {
            const Shape* line = nullptr;
            for (const Shape& s : sketch.shapes)
                if (s.id == f.shapeId2 && s.type == ShapeType::Polyline && s.pts.size() >= 2) line = &s;
            if (!line) { error = "Pick the line to spin around"; return Manifold(); }
            a = line->pts[0];
            d = Vector2Subtract(line->pts[1], line->pts[0]);
        }
        if (Vector2Length(d) < 1e-6f) { error = "The axis line has no length"; return Manifold(); }
        d = Vector2Normalize(d);
        Vector2 perp = {d.y, -d.x};
        auto toLocal = [&](Polygon2& poly) {
            for (Vector2& q : poly) {
                Vector2 r = Vector2Subtract(q, a);
                q = {Vector2DotProduct(r, perp), Vector2DotProduct(r, d)};
            }
        };
        toLocal(outer);
        for (Polygon2& h : holes) toLocal(h);
        pl.u = Vector3Add(Vector3Scale(p.u, perp.x), Vector3Scale(p.v, perp.y));
        pl.v = Vector3Add(Vector3Scale(p.u, d.x), Vector3Scale(p.v, d.y));
        pl.origin = Vector3Add(p.origin, Vector3Add(Vector3Scale(p.u, a.x), Vector3Scale(p.v, a.y)));
    }
    bool swap = (f.axis == 0);  // around the sketch X axis: radius is the sketch Y
    float minR = 1e30f, maxR = -1e30f;
    for (Vector2 v : outer) {
        float r = swap ? v.y : v.x;
        minR = std::min(minR, r);
        maxR = std::max(maxR, r);
    }
    if (minR < -1e-4f && maxR > 1e-4f) { error = "The shape crosses the axis"; return Manifold(); }
    bool mirror = maxR <= 1e-4f;
    Manifold m = Manifold::Revolve(toPolygons(outer, holes, swap, mirror), 96, std::fabs(angle));
    // Map revolve space (x, y, z) back onto the sketch plane.
    Vector3 radial = swap ? pl.v : pl.u;
    Vector3 axial  = swap ? pl.u : pl.v;
    if (mirror) radial = Vector3Negate(radial);
    Vector3 third = Vector3CrossProduct(axial, radial);
    if (angle < 0) third = Vector3Negate(third);
    return m.Transform(frame(radial, third, axial, pl.origin));
}

// What there is of one body in a BuildResult (its triangles, edges and corners), put behind what is there already.
static void addShown(const BuildResult& one, BuildResult& r) {
    if (one.empty) return;
    const size_t from = r.tris.size();
    auto join = [](auto& to, const auto& more) { to.insert(to.end(), more.begin(), more.end()); };
    join(r.tris, one.tris);
    join(r.triFeature, one.triFeature);
    join(r.bodyIds, one.bodyIds);
    for (auto [a, b] : one.bodyTris) r.bodyTris.push_back({from + a, from + b});
    join(r.edges, one.edges);
    join(r.edgeNormals, one.edgeNormals);
    join(r.edgeConvex, one.edgeConvex);
    join(r.edgeBody, one.edgeBody);
    join(r.vertices, one.vertices);
    join(r.vertexBody, one.vertexBody);
    r.boundsMin = r.empty ? one.boundsMin : Vector3Min(r.boundsMin, one.boundsMin);
    r.boundsMax = r.empty ? one.boundsMax : Vector3Max(r.boundsMax, one.boundsMax);
    r.empty = false;
}

static void finish(const Manifold& part, BuildResult& r, int bodyId, const refs::Tracker& track) {
    manifold::MeshGL mesh = part.GetMeshGL();
    size_t nTri = mesh.triVerts.size() / 3;
    if (nTri == 0) return;
    std::vector<int> owners = track.owners(bodyId, mesh);
    r.triFeature.insert(r.triFeature.end(), owners.begin(), owners.end());
    bool first = r.empty;
    r.empty = false;
    r.bodyIds.push_back(bodyId);
    r.bodyTris.push_back({r.tris.size(), r.tris.size() + nTri});
    auto vert = [&](uint32_t i) {
        return Vector3{mesh.vertProperties[i * mesh.numProp], mesh.vertProperties[i * mesh.numProp + 1],
                       mesh.vertProperties[i * mesh.numProp + 2]};
    };
    const size_t from = r.tris.size();
    auto middle = [&](int t) { const Triangle3& q = r.tris[from + t]; return Vector3Scale(Vector3Add(Vector3Add(q.a, q.b), q.c), 1.0f / 3); };
    std::vector<Vector3> normals(nTri);
    std::vector<float> areas(nTri);
    r.tris.reserve(r.tris.size() + nTri);
    for (size_t t = 0; t < nTri; t++) {
        uint32_t ia = mesh.triVerts[3 * t], ib = mesh.triVerts[3 * t + 1], ic = mesh.triVerts[3 * t + 2];
        Vector3 a = vert(ia), b = vert(ib), c = vert(ic);
        Vector3 cr = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        Vector3 n = Vector3Normalize(cr);
        normals[t] = n;
        areas[t] = Vector3Length(cr) / 2;
        r.tris.push_back({a, b, c, n});
    }
    // Sharp edges: where the two neighbouring triangles bend by more than ~25 degrees.
    std::vector<int> sharpCount(mesh.vertProperties.size() / mesh.numProp, 0);
    const std::vector<refs::EdgeUse> edgeUse = refs::edgeUses(mesh.triVerts, sharpCount.size());
    const std::vector<std::array<int, 3>> beside = refs::besides(edgeUse, nTri);
    const std::vector<int> speaks = refs::speakers(beside, normals, areas, [&](int t, int k) { return vert(mesh.triVerts[3 * t + k]); });
    const std::vector<int> split = track.splits(bodyId, mesh);  // where Split face drew a line, with nothing sharp about it
    for (size_t at = 0, end; at < edgeUse.size(); at = end) {
        for (end = at + 1; end < edgeUse.size() && edgeUse[end].low == edgeUse[at].low && edgeUse[end].high == edgeUse[at].high; end++) {}
        const std::pair<uint32_t, uint32_t> edge = {edgeUse[at].low, edgeUse[at].high};
        const struct { size_t n; uint32_t t[2]; size_t size() const { return n; } size_t operator[](int k) const { return t[k]; } }
            tris = {end - at, {edgeUse[at].side / 3, edgeUse[end - 1].side / 3}};
        const int s0 = speaks[tris[0]], s1 = speaks[tris[1]];
        bool sharp = tris.size() != 2 || (s0 >= 0 && s1 >= 0 && Vector3DotProduct(normals[s0], normals[s1]) < 0.9f);
        if (!sharp && !split.empty() && s0 >= 0 && s1 >= 0) sharp = split[tris[0]] != split[tris[1]];
        if (!sharp) continue;
        r.edges.push_back({vert(edge.first), vert(edge.second)});
        bool convex = false;
        if (tris.size() == 2) {
            r.edgeNormals.push_back({normals[s0], normals[s1]});
            // outside corner: the second triangle's far corner sits below the first triangle's plane
            size_t t1 = tris[1];
            if (s1 != (int)t1) convex = Vector3DotProduct(normals[s0], middle(s1)) < Vector3DotProduct(normals[s0], vert(edge.first));  // (roughly: a sliver's far corner is next to the edge)
            else
            for (int k = 0; k < 3; k++) {
                uint32_t v = mesh.triVerts[3 * t1 + k];
                if (v == edge.first || v == edge.second) continue;
                convex = Vector3DotProduct(normals[s0], Vector3Subtract(vert(v), vert(edge.first))) < 0;
            }
        } else {
            r.edgeNormals.push_back({Vector3{0, 0, 0}, Vector3{0, 0, 0}});
        }
        r.edgeConvex.push_back(convex);
        r.edgeBody.push_back(bodyId);
        sharpCount[edge.first]++;
        sharpCount[edge.second]++;
    }
    // Corner points for snapping: vertices where sharp edges meet at an angle.
    for (size_t i = 0; i < sharpCount.size(); i++)
        if (sharpCount[i] >= 2) {
            r.vertices.push_back(vert((uint32_t)i));
            r.vertexBody.push_back(bodyId);
        }

    manifold::Box box = part.BoundingBox();
    Vector3 lo = {(float)box.min.x, (float)box.min.y, (float)box.min.z};
    Vector3 hi = {(float)box.max.x, (float)box.max.y, (float)box.max.z};
    r.boundsMin = first ? lo : Vector3Min(r.boundsMin, lo);
    r.boundsMax = first ? hi : Vector3Max(r.boundsMax, hi);
}

struct FeatureSolid {
    BodySolid solid;
    bool      cut = false;
};

// Copies of another feature's material: in a row, around an axis, or mirrored.
static void axisRotation(Vector3 k, double deg, double R[3][3]);

// Copies spread along a 3D polyline: same arc-length steps from the start to the end (a closed curve
// shares them around). With pathTurn, each copy turns about `n` as the curve turns.
static Manifold copiesAlongPath(const Feature& f, const Manifold& src, const std::vector<Vector3>& path, bool closed, Vector3 n, std::string& error, const TimeLimit& limit) {
    int count = std::max(1, std::min(f.count, 200));
    if (count < 2) { error = "Count must be at least 2"; return Manifold(); }
    std::vector<Vector3> pts = path;
    if (closed && !pts.empty()) pts.push_back(pts[0]);
    std::vector<double> acc = {0};
    for (size_t i = 1; i < pts.size(); i++) acc.push_back(acc.back() + Vector3Distance(pts[i - 1], pts[i]));
    double L = acc.empty() ? 0 : acc.back();
    if (pts.size() < 2 || L < 1e-6) { error = "The path is too short"; return Manifold(); }
    auto at = [&](double s, Vector3& p, Vector3& t) {
        size_t k = 1;
        while (k + 1 < pts.size() && acc[k] < s) k++;
        double seg = acc[k] - acc[k - 1];
        double u = seg > 1e-9 ? (s - acc[k - 1]) / seg : 0;
        p = Vector3Lerp(pts[k - 1], pts[k], (float)std::clamp(u, 0.0, 1.0));
        t = Vector3Normalize(Vector3Subtract(pts[k], pts[k - 1]));
    };
    Vector3 p0, t0;
    at(0, p0, t0);
    std::vector<Manifold> parts = {src};
    for (int i = 1; i < count; i++) {
        double s = L * i / (closed ? count : count - 1);
        Vector3 p, t;
        at(std::min(s, L), p, t);
        Manifold m = src.Translate(v3(Vector3Negate(p0)));
        if (f.pathTurn) {
            double ang = std::atan2(Vector3DotProduct(Vector3CrossProduct(t0, t), n), Vector3DotProduct(t0, t)) * 180 / PI;
            double R[3][3];
            axisRotation(n, ang, R);
            mat3x4 T(manifold::vec3(R[0][0], R[1][0], R[2][0]), manifold::vec3(R[0][1], R[1][1], R[2][1]), manifold::vec3(R[0][2], R[1][2], R[2][2]), manifold::vec3(0, 0, 0));
            m = m.Transform(T);
        }
        parts.push_back(m.Translate(v3(p)));
    }
    return limit.settle(Manifold::BatchBoolean(parts, manifold::OpType::Add));
}

// `count` copies of src, number i put in its place by place(src, i). Groups of copies are added together and the group is
// copied again: 8 rounds of work for 200 copies instead of 199. (place must be the same step for every number.)
static Manifold copyRow(const Manifold& src, int count, const std::function<Manifold(const Manifold&, int)>& place, const TimeLimit& limit) {
    std::vector<Manifold> out;
    Manifold group = src;
    int done = 0;
    for (int size = 1; size <= count; size *= 2) {
        if (count & size) { out.push_back(place(group, done)); done += size; }
        if (size * 2 <= count) group = limit.settle(Manifold::BatchBoolean({group, place(group, size)}, manifold::OpType::Add));
    }
    return limit.settle(Manifold::BatchBoolean(out, manifold::OpType::Add));
}

static manifold::mat3x4 turnAbout(Vector3 p, Vector3 u, double deg);

static Manifold makeCopies(const Feature& f, const Manifold& src, std::string& error, const TimeLimit& limit) {
    if (f.type == FeatureType::Mirror) {
        if (f.conId >= 0 || f.mirrorAt) {
            vec3 o = v3(f.con.origin);
            return limit.settle(src + src.Translate(-o).Mirror(v3(f.con.n)).Translate(o));
        }
        Vector3 n = f.direction == 0 ? Vector3{0, 1, 0} : f.direction == 1 ? Vector3{0, 0, 1} : Vector3{1, 0, 0};
        return limit.settle(src + src.Mirror(v3(n)));
    }
    int count = std::max(1, std::min(f.count, 200));
    int rows = f.circular ? 1 : std::max(1, std::min(f.count2, 200));
    if (count < 2 && rows < 2) { error = "Count must be at least 2"; return Manifold(); }
    if (count * rows > 2000) { error = "Too many copies (at most 2000)"; return Manifold(); }
    const bool placed = f.conId >= 0 || f.mirrorAt == 2;
    Vector3 axis = placed ? f.con.n : userAxis(f.direction);
    if (f.circular) {
        bool full = std::fabs(std::fabs(f.angle) - 360.0f) < 0.01f;
        double deg = f.angle / (double)(full ? count : (count - 1));
        if (placed) return copyRow(src, count, [&](const Manifold& m, int i) { return m.Transform(turnAbout(f.con.origin, axis, deg * i)); }, limit);
        return copyRow(src, count, [&](const Manifold& m, int i) { return m.Rotate(axis.x * deg * i, axis.y * deg * i, axis.z * deg * i); }, limit);
    }
    auto along = [](Vector3 dir, float step) {
        return [dir, step](const Manifold& m, int i) { return m.Translate(v3(Vector3Scale(dir, step * i))); };
    };
    Manifold row = copyRow(src, count, along(axis, f.spacing), limit);
    return rows > 1 ? copyRow(row, rows, along(f.conId2 >= 0 ? f.con2.n : userAxis(f.direction2), f.spacing2), limit) : row;  // a grid: the row, copied
}

// Rotation by `deg` degrees about unit axis `k` (Rodrigues), as rows.
static void axisRotation(Vector3 k, double deg, double R[3][3]) {
    double a = deg * PI / 180, c = std::cos(a), s = std::sin(a), t = 1 - c;
    double x = k.x, y = k.y, z = k.z;
    double M[3][3] = {{t * x * x + c, t * x * y - s * z, t * x * z + s * y},
                      {t * x * y + s * z, t * y * y + c, t * y * z - s * x},
                      {t * x * z - s * y, t * y * z + s * x, t * z * z + c}};
    for (int r = 0; r < 3; r++)
        for (int q = 0; q < 3; q++) R[r][q] = M[r][q];
}

// Joint: turn face 1's normal to point against face 2's, spin about it, then slide face 1's centre
// onto face 2's centre (plus the gap).
// --- Finding a flat face again after the part changed -------------------------------------------
// Joints remember the faces they were made on by a point (the face centre) and the face's normal.
// When an earlier feature changes size, the face moves. refindFace looks through the flat faces of
// the solid that point the same way and picks the one the old centre still lies over (the nearest
// such plane), or else the one whose centre is closest. Its current centre is returned in `p`.
static bool refindFace(const Manifold& solid, Vector3& p, Vector3 n, float* offsetOut = nullptr, float* scoreOut = nullptr,
                       std::vector<std::array<Vector3, 3>>* trisOut = nullptr) {
    manifold::MeshGL mesh = solid.GetMeshGL();
    size_t nTri = mesh.triVerts.size() / 3;
    auto vert = [&](uint32_t i) {
        return Vector3{mesh.vertProperties[i * mesh.numProp], mesh.vertProperties[i * mesh.numProp + 1],
                       mesh.vertProperties[i * mesh.numProp + 2]};
    };
    n = Vector3Normalize(n);
    // triangles facing the same way, grouped into faces by shared corners on one plane
    std::vector<size_t> facing;
    for (size_t t = 0; t < nTri; t++) {
        Vector3 a = vert(mesh.triVerts[3 * t]), b = vert(mesh.triVerts[3 * t + 1]), c = vert(mesh.triVerts[3 * t + 2]);
        Vector3 tn = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        if (Vector3Length(tn) < 1e-12f) continue;
        if (Vector3DotProduct(Vector3Normalize(tn), n) > 0.999f) facing.push_back(t);
    }
    if (facing.empty()) return false;
    std::vector<int> group(facing.size(), -1);
    std::map<uint32_t, std::vector<size_t>> byVert;  // vertex -> indices into `facing`
    for (size_t k = 0; k < facing.size(); k++)
        for (int j = 0; j < 3; j++) byVert[mesh.triVerts[3 * facing[k] + j]].push_back(k);
    struct Face { Vector3 sum{0, 0, 0}; float area = 0, offset = 0; bool over = false; };
    std::vector<Face> faces;
    for (size_t s = 0; s < facing.size(); s++) {
        if (group[s] >= 0) continue;
        int g = (int)faces.size();
        faces.push_back({});
        float off = Vector3DotProduct(vert(mesh.triVerts[3 * facing[s]]), n);
        faces[g].offset = off;
        std::vector<size_t> todo = {s};
        group[s] = g;
        while (!todo.empty()) {
            size_t k = todo.back();
            todo.pop_back();
            size_t t = facing[k];
            Vector3 a = vert(mesh.triVerts[3 * t]), b = vert(mesh.triVerts[3 * t + 1]), c = vert(mesh.triVerts[3 * t + 2]);
            float area = 0.5f * Vector3Length(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)));
            faces[g].sum = Vector3Add(faces[g].sum, Vector3Scale(Vector3Add(Vector3Add(a, b), c), area / 3));
            faces[g].area += area;
            // does the remembered point, moved straight onto this plane, land inside the triangle?
            Vector3 q = Vector3Subtract(p, Vector3Scale(n, Vector3DotProduct(Vector3Subtract(p, a), n)));
            auto side = [&](Vector3 u, Vector3 v) {
                return Vector3DotProduct(Vector3CrossProduct(Vector3Subtract(v, u), Vector3Subtract(q, u)), n);
            };
            float eps = -1e-4f * std::max(1.0f, area);
            if (side(a, b) >= eps && side(b, c) >= eps && side(c, a) >= eps) faces[g].over = true;
            for (int j = 0; j < 3; j++)
                for (size_t o : byVert[mesh.triVerts[3 * t + j]])
                    if (group[o] < 0 && std::fabs(Vector3DotProduct(vert(mesh.triVerts[3 * facing[o]]), n) - off) < 1e-3f) {
                        group[o] = g;
                        todo.push_back(o);
                    }
        }
    }
    int best = -1;
    float bestScore = 0;
    for (size_t g = 0; g < faces.size(); g++) {
        if (faces[g].area <= 0) continue;
        Vector3 c = Vector3Scale(faces[g].sum, 1 / faces[g].area);
        // a face the point lies over always beats one it doesn't
        float score = faces[g].over ? std::fabs(Vector3DotProduct(p, n) - faces[g].offset) : 1e6f + Vector3Distance(p, c);
        // the very face it was (a ring, like the rim of an open box, has its centre in the hole)
        if (Vector3Distance(p, c) < 1e-3f) score = -1;
        if (best < 0 || score < bestScore) { best = (int)g; bestScore = score; }
    }
    if (best < 0) return false;
    p = Vector3Scale(faces[best].sum, 1 / faces[best].area);
    if (offsetOut) *offsetOut = faces[best].offset;
    if (scoreOut) *scoreOut = bestScore;
    if (trisOut) {
        trisOut->clear();
        for (size_t k = 0; k < facing.size(); k++)
            if (group[k] == best) {
                size_t t = facing[k];
                trisOut->push_back({vert(mesh.triVerts[3 * t]), vert(mesh.triVerts[3 * t + 1]), vert(mesh.triVerts[3 * t + 2])});
            }
    }
    return true;
}

void jointFrame(const Feature& f, Vector3& n, Vector3& x, Vector3& y) {
    n = Vector3Normalize(f.edges[1].n1);
    if (Vector3Length(f.frameX) > 0.5f) {  // carried along with the parts
        x = f.frameX;
        y = Vector3CrossProduct(n, x);
        return;
    }
    jointAxes(n, x, y);
    if (f.axesTurn) {
        x = Vector3RotateByAxisAngle(x, n, f.axesTurn * DEG2RAD);
        y = Vector3RotateByAxisAngle(y, n, f.axesTurn * DEG2RAD);
    }
}

static manifold::mat3x4 jointTransform(const Feature& f) {
    Vector3 p1 = f.edges[0].a, n1 = Vector3Normalize(f.edges[0].n1);
    Vector3 p2 = f.edges[1].a, n2 = Vector3Normalize(f.edges[1].n1);
    Vector3 want = f.jointFlip ? n2 : Vector3Negate(n2);
    double R1[3][3];
    Vector3 axis = Vector3CrossProduct(n1, want);
    float dot = Vector3DotProduct(n1, want);
    if (Vector3Length(axis) < 1e-6f) {
        if (dot > 0) axisRotation({1, 0, 0}, 0, R1);
        else {  // opposite: turn half a turn about any axis square to n1
            Vector3 any = std::fabs(n1.x) < 0.9f ? Vector3{1, 0, 0} : Vector3{0, 1, 0};
            axisRotation(Vector3Normalize(Vector3CrossProduct(n1, any)), 180, R1);
        }
    } else {
        axisRotation(Vector3Normalize(axis), std::acos(std::clamp(dot, -1.0f, 1.0f)) * 180 / PI, R1);
    }
    double R2[3][3], R[3][3];
    axisRotation(n2, f.angle, R2);
    if (f.motion == 7 && (f.tiltX || f.tiltY)) {  // a ball joint leans over too, about the directions of the second face
        Vector3 n, x, y;
        jointFrame(f, n, x, y);
        const std::pair<Vector3, float> leans[2] = {{x, f.tiltX}, {y, f.tiltY}};
        for (auto [axis2, deg] : leans) {
            double T[3][3], was[3][3];
            axisRotation(axis2, deg, T);
            std::copy(&R2[0][0], &R2[0][0] + 9, &was[0][0]);
            for (int r = 0; r < 3; r++)
                for (int q = 0; q < 3; q++) R2[r][q] = T[r][0] * was[0][q] + T[r][1] * was[1][q] + T[r][2] * was[2][q];
        }
    }
    for (int r = 0; r < 3; r++)
        for (int q = 0; q < 3; q++) R[r][q] = R2[r][0] * R1[0][q] + R2[r][1] * R1[1][q] + R2[r][2] * R1[2][q];
    double rp[3] = {R[0][0] * p1.x + R[0][1] * p1.y + R[0][2] * p1.z, R[1][0] * p1.x + R[1][1] * p1.y + R[1][2] * p1.z,
                    R[2][0] * p1.x + R[2][1] * p1.y + R[2][2] * p1.z};
    Vector3 goal = Vector3Add(p2, Vector3Scale(n2, f.distance));
    manifold::mat3x4 m;
    for (int q = 0; q < 3; q++)
        for (int r = 0; r < 3; r++) m[q][r] = R[r][q];  // la::mat is column-major: m[column][row]
    m[3][0] = goal.x - rp[0];
    m[3][1] = goal.y - rp[1];
    m[3][2] = goal.z - rp[2];
    return m;
}

// The same transform as raylib's type
static Matrix rayMatrix(const manifold::mat3x4& t) {
    return {(float)t[0][0], (float)t[1][0], (float)t[2][0], (float)t[3][0],
            (float)t[0][1], (float)t[1][1], (float)t[2][1], (float)t[3][1],
            (float)t[0][2], (float)t[1][2], (float)t[2][2], (float)t[3][2],
            0, 0, 0, 1};
}

static manifold::mat3x4 fromRay(const Matrix& m) {
    manifold::mat3x4 t;
    t[0] = {m.m0, m.m1, m.m2};
    t[1] = {m.m4, m.m5, m.m6};
    t[2] = {m.m8, m.m9, m.m10};
    t[3] = {m.m12, m.m13, m.m14};
    return t;
}

Matrix jointPlacing(const Feature& joint) { return joint.edges.size() < 2 ? MatrixIdentity() : rayMatrix(jointTransform(joint)); }

void jointAxes(Vector3 normal, Vector3& x, Vector3& y) {
    SketchPlane p = planeFromFace({0, 0, 0}, Vector3Normalize(normal));
    x = p.u;
    y = p.v;
}

std::vector<FacePoint> facePoints(const std::vector<std::array<Vector3, 3>>& face, Vector3 normal) {
    // The outline: sides that only one triangle has, put in a row
    // Corners closer than this are one corner. (Rounding them to a grid is not enough: two that are next to nothing apart can
    // round to different places, and then the outline of a hole falls to pieces.)
    const float same = 5e-4f;
    std::map<std::array<long, 3>, std::vector<int>> cells;
    std::vector<Vector3> corners;
    const float wide = 100 * same;  // (so that there is seldom more than one cell to look in)
    auto key = [&](Vector3 p) {
        auto cell = [&](float v) { return (long)std::floor(v / wide); };
        const std::array<long, 3> c = {cell(p.x), cell(p.y), cell(p.z)};
        for (long x = cell(p.x - same); x <= cell(p.x + same); x++)
            for (long y = cell(p.y - same); y <= cell(p.y + same); y++)
                for (long z = cell(p.z - same); z <= cell(p.z + same); z++)
                    if (auto there = cells.find({x, y, z}); there != cells.end())
                        for (int k : there->second) if (Vector3Distance(corners[k], p) < same) return k;
        cells[c].push_back((int)corners.size());
        corners.push_back(p);
        return (int)corners.size() - 1;
    };
    std::map<std::pair<int, int>, std::pair<Vector3, Vector3>> sides;
    for (const auto& t : face) {
        const int c[3] = {key(t[0]), key(t[1]), key(t[2])};
        if (c[0] == c[1] || c[1] == c[2] || c[2] == c[0]) continue;  // nothing is left of it: the ones beside it meet
        for (int k = 0; k < 3; k++) {
            const int a = c[k], b = c[(k + 1) % 3];
            if (auto back = sides.find({b, a}); back != sides.end()) sides.erase(back);
            else sides[{a, b}] = {t[k], t[(k + 1) % 3]};
        }
    }
    std::vector<FacePoint> out;
    while (!sides.empty()) {
        std::vector<Vector3> loop;
        const int start = sides.begin()->first.first;
        int at = start;
        do {
            auto it = sides.lower_bound({at, -1});
            if (it == sides.end() || it->first.first != at) break;
            loop.push_back(it->second.first);
            at = it->first.second;
            sides.erase(it);
        } while (at != start);
        // corners between sides that go the same way are no corners
        std::vector<Vector3> pts;
        for (size_t k = 0; k < loop.size(); k++) {
            Vector3 a = Vector3Subtract(loop[k], pts.empty() ? loop[(k + loop.size() - 1) % loop.size()] : pts.back()), b = Vector3Subtract(loop[(k + 1) % loop.size()], loop[k]);
            if (Vector3DotProduct(Vector3Normalize(a), Vector3Normalize(b)) < 0.99999f) pts.push_back(loop[k]);
        }
        const size_t n = pts.size();
        if (n < 3) continue;
        Vector3 mid{0, 0, 0};
        for (Vector3 p : pts) mid = Vector3Add(mid, Vector3Scale(p, 1.0f / n));
        float lo = 1e30f, hi = 0;
        for (Vector3 p : pts) { float d = Vector3Distance(p, mid); lo = std::min(lo, d); hi = std::max(hi, d); }
        if (n >= 10 && hi - lo < 0.01f * hi + 1e-3f) {  // round
            out.push_back({1, mid, hi});
            continue;
        }
        for (size_t k = 0; k < n; k++) {
            Vector3 before = pts[(k + n - 1) % n], p = pts[k], next = pts[(k + 1) % n], after = pts[(k + 2) % n];
            auto bend = [](Vector3 a, Vector3 b, Vector3 c) {  // degrees turned at b
                return std::acos(std::clamp(Vector3DotProduct(Vector3Normalize(Vector3Subtract(b, a)), Vector3Normalize(Vector3Subtract(c, b))), -1.0f, 1.0f)) * RAD2DEG;
            };
            bool sharp = bend(before, p, next) > 25;
            if (sharp) out.push_back({2, p, 0});
            // a straight side: not one of the short pieces of a rounded corner
            float len = Vector3Distance(p, next);
            if (sharp || bend(p, next, after) > 25 || (len > 2 * Vector3Distance(before, p) && len > 2 * Vector3Distance(next, after)))
                out.push_back({3, Vector3Scale(Vector3Add(p, next), 0.5f), 0});
        }
    }
    (void)normal;
    return out;
}

// A turn of `deg` degrees about the line through p along unit u, for Manifold.
static manifold::mat3x4 turnAbout(Vector3 p, Vector3 u, double deg) {
    double R[3][3];
    axisRotation(u, deg, R);
    manifold::mat3x4 m;
    for (int c = 0; c < 3; c++) m[c] = {R[0][c], R[1][c], R[2][c]};
    m[3] = {p.x - (R[0][0] * p.x + R[0][1] * p.y + R[0][2] * p.z), p.y - (R[1][0] * p.x + R[1][1] * p.y + R[1][2] * p.z),
            p.z - (R[2][0] * p.x + R[2][1] * p.y + R[2][2] * p.z)};
    return m;
}

Feature placedJoint(const Feature& j, const BuildResult& r) {
    Feature g = j;
    if (auto it = r.jointFaces.find(j.id); it != r.jointFaces.end() && g.edges.size() >= 2) {
        g.edges[0].a = it->second.first;
        g.edges[1].a = it->second.second;
        if (auto now = r.picks.find(j.id); now != r.picks.end() && now->second.size() >= 2)  // (a part under it may have been turned)
            for (int side = 0; side < 2; side++) g.edges[side].n1 = now->second[side].n1;
    }
    if (auto it = r.jointHinges.find(j.id); it != r.jointHinges.end()) {
        g.hingeA = it->second.flip ? it->second.b : it->second.a;
        g.hingeB = it->second.flip ? it->second.a : it->second.b;
    }
    if (auto it = r.jointCarried.find(j.id); it != r.jointCarried.end()) {  // the two went somewhere else together
        const Matrix& m = it->second;
        auto turn = [&](Vector3 v) { return Vector3Subtract(Vector3Transform(v, m), Vector3Transform({0, 0, 0}, m)); };
        if (g.edges.size() >= 2) {
            Vector3 n, x, y;
            jointFrame(g, n, x, y);
            g.frameX = Vector3Normalize(turn(x));
        }
        for (EdgeRef& e : g.edges) { e.a = Vector3Transform(e.a, m); e.n1 = turn(e.n1); }
        g.hingeA = Vector3Transform(g.hingeA, m);
        g.hingeB = Vector3Transform(g.hingeB, m);
    }
    return g;
}

Matrix jointMotion(const Feature& j, float value, float second, float third) {
    if (j.edges.size() < 2 || !j.motion) return MatrixIdentity();
    if (j.motion == 3) {  // swing about the hinge line
        Vector3 u = Vector3Subtract(j.hingeB, j.hingeA);
        if (Vector3Length(u) < 1e-6f) return MatrixIdentity();
        Vector3 p = j.hingeA;
        return MatrixMultiply(MatrixMultiply(MatrixTranslate(-p.x, -p.y, -p.z), MatrixRotate(Vector3Normalize(u), (value - j.hingeAngle) * DEG2RAD)),
                              MatrixTranslate(p.x, p.y, p.z));
    }
    Vector3 n, x, y;
    jointFrame(j, n, x, y);
    if (j.motion == 2) return MatrixTranslate(n.x * (value - j.distance), n.y * (value - j.distance), n.z * (value - j.distance));
    Vector3 pivot = Vector3Add(j.edges[1].a, Vector3Scale(n, j.distance)), to = pivot;
    auto along = [&](Vector3 way, float by) { to = Vector3Add(to, Vector3Scale(way, by)); };
    Matrix turn;
    if (j.motion == 7) {  // back upright, then leaned over the new way
        turn = MatrixMultiply(MatrixRotate(y, -j.tiltY * DEG2RAD), MatrixRotate(x, -j.tiltX * DEG2RAD));
        turn = MatrixMultiply(turn, MatrixRotate(n, (value - j.angle) * DEG2RAD));
        turn = MatrixMultiply(turn, MatrixMultiply(MatrixRotate(x, second * DEG2RAD), MatrixRotate(y, third * DEG2RAD)));
    } else {
        turn = MatrixRotate(n, (value - j.angle) * DEG2RAD);
        if (j.motion == 4) along(n, second - j.distance);
        if (j.motion == 5 || j.motion == 6) along(x, second - j.offX);
        if (j.motion == 6) along(y, third - j.offY);
    }
    return MatrixMultiply(MatrixMultiply(MatrixTranslate(-pivot.x, -pivot.y, -pivot.z), turn), MatrixTranslate(to.x, to.y, to.z));
}

void rememberPicks(Document& doc, const BuildResult& r) {
    for (auto& [id, plane] : r.sketchPlanes)
        if (Feature* s = doc.find(id)) s->plane = plane;
    for (auto& [id, drawn] : r.sketches)
        if (Feature* s = doc.find(id)) { s->shapes = drawn.shapes; s->rules = drawn.rules; }
    for (auto& [id, picks] : r.picks)
        if (Feature* f = doc.find(id)) f->edges = picks;
    for (auto& [id, round] : r.holeRound)
        if (Feature* f = doc.find(id)) f->holeRound = round;
    for (auto& [id, edges] : r.sheetEdges)
        if (Feature* f = doc.find(id)) sheet::setSheetEdges(*f, edges);
    for (auto& [id, net] : r.nets)
        if (Feature* f = doc.find(id)) { f->net = net; f->sheetThickness = net->t; }
    for (auto& [id, span] : r.spans)
        if (Feature* f = doc.find(id)) { f->spanSet = true; f->spanStart = span.first; f->spanEnd = span.second; }
    for (auto& [id, at] : r.holeAt) {  // the circles of holes that are placed from edges
        const Feature* f = doc.find(id);
        Feature* sk = f ? doc.find(f->sketchId) : nullptr;
        if (!sk) continue;
        for (Shape& s : sk->shapes)
            for (int k = 0; k < holeCount(*f) && k < (int)at.size(); k++)
                if (s.id == holeShape(*f, k) && !s.exprs.count("x") && !s.exprs.count("y")) s.pos = at[k];
    }
    for (int k = 0; k < 2; k++)
        for (auto& [id, off] : r.snapNow[k])
            if (Feature* f = doc.find(id)) f->snaps[k].off = off;
    for (auto& [key, v] : r.loopRest)
        if (Feature* j = doc.find(dofJoint(key))) setRest(*j, dofWay(key), v);
    if (r.lookFaces.size() == doc.render.faces.size() + doc.render.decals.size())
        for (size_t k = 0; k < r.lookFaces.size(); k++)
            (k < doc.render.faces.size() ? doc.render.faces[k].face : doc.render.decals[k - doc.render.faces.size()].face) = r.lookFaces[k].pick;
    // Joints follow their faces, and so do their hinge lines: the next change starts from where they are now.
    for (auto& [id, h] : r.jointHinges)
        if (Feature* j = doc.find(id); j && j->motion == 3) { j->hingeA = h.a; j->hingeB = h.b; }
}

static Manifold below(const Manifold& body, const SketchPlane& p);  // what lies under a sketch plane

static BuildResult buildSafely(const Document& doc, BuildMemory* memory, bool faces);

FaceNeighbours smoothNeighbours(const BuildResult& r) {
    FaceNeighbours out;
    if (r.triFace.size() != r.tris.size()) return out;
    // (a sliver's own normal says nothing, so it is left out)
    auto sliver = [](const Triangle3& t) { return Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) < 1e-4f; };
    std::map<int, Vector3> way;
    std::set<int> curved;
    using Corner = std::array<float, 3>;
    std::map<std::pair<Corner, Corner>, int> sides;
    std::map<std::pair<int, int>, std::pair<float, float>> border;  // how long two faces meet smoothly, and in all
    for (size_t k = 0; k < r.tris.size(); k++) {
        const Triangle3& t = r.tris[k];
        if (sliver(t)) continue;
        auto [first, added] = way.insert({r.triFace[k], t.normal});
        if (!added && Vector3DotProduct(first->second, t.normal) < 0.9999f) curved.insert(r.triFace[k]);
        const Vector3 at[3] = {t.a, t.b, t.c};
        for (int e = 0; e < 3; e++) {
            const Vector3 a = at[e], b = at[(e + 1) % 3];
            const Corner from{a.x, a.y, a.z}, to{b.x, b.y, b.z};
            auto other = sides.find({to, from});
            if (other == sides.end()) { sides[{from, to}] = (int)k; continue; }
            const int f1 = r.triFace[k], f2 = r.triFace[other->second];
            if (f1 == f2) continue;
            auto& [smooth, all] = border[{std::min(f1, f2), std::max(f1, f2)}];
            const float len = Vector3Distance(a, b);
            all += len;
            if (Vector3DotProduct(t.normal, r.tris[other->second].normal) > 0.906f) smooth += len;  // 25 degrees
        }
    }
    for (const auto& [pair, length] : border) {
        if (length.first < 0.5f * length.second || length.second < 1e-3f || (!curved.count(pair.first) && !curved.count(pair.second))) continue;
        out[pair.first].push_back(pair.second);
        out[pair.second].push_back(pair.first);
    }
    return out;
}

BuildResult buildModelBefore(const Document& doc, int beforeId, BuildMemory* memory) {
    Document d = doc;
    int idx = d.indexOf(beforeId);
    if (idx >= 0) d.features.resize(idx);
    return buildSafely(d, memory, true);
}

thread_local int g_previewShell = -1;
static thread_local int g_step = 0;  // the step being built (as many as there are steps = after the last one)

// The hollow to cut out of `part` for a shell. Shrinking a whole part takes seconds on bigger parts, so the last few results are kept and reused while the part
// in front of the shell stays the same.
static Manifold shellCutter(const Manifold& part, float wall, const std::vector<EdgeRef>& faces, int segs, bool toEnd, bool& stopped, std::string& error) {
    struct Entry {
        std::vector<double> key;
        Manifold            cut;
    };
    static std::vector<Entry> cache;
    static std::mutex guard;  // (a picture of another design can be made while this one is worked out)
    manifold::Box bb = part.BoundingBox();
    std::vector<double> key = partKey(part);
    key.insert(key.end(), {wall, (double)segs});
    for (const EdgeRef& e : faces)
        for (double v : {e.a.x, e.a.y, e.a.z, e.n1.x, e.n1.y, e.n1.z}) key.push_back(v);
    {
        std::lock_guard<std::mutex> hold(guard);
        for (const Entry& c : cache)
            if (c.key == key) return c.cut;
    }

    if (std::min({bb.max.x - bb.min.x, bb.max.y - bb.min.y, bb.max.z - bb.min.z}) <= 2.0 * wall) { error = "The wall is too thick for this part"; return {}; }
    const std::string slow = "This part is too detailed to hollow out: stopped after " + std::to_string((int)g_stepSeconds) + " s. Move the shell to before the small details, or right-click this step in the timeline and let it run to the end";
    stopped = !toEnd && ranOutOfTime(key);
    if (stopped) { error = slow; return {}; }
    TimeLimit limit(toEnd ? 0 : g_stepSeconds);
    std::vector<std::pair<manifold::vec3, manifold::vec3>> open;
    for (const EdgeRef& face : faces) {  // for shells, edges hold open faces: a = point, n1 = normal
        if (Vector3Length(face.n1) < 0.5f) continue;
        const Vector3 n = Vector3Normalize(face.n1);
        open.push_back({{face.a.x, face.a.y, face.a.z}, {n.x, n.y, n.z}});
    }
    const OpenFaces past = open.empty() ? OpenFaces() : openFaces(part, open, wall);
    // The inside is the part shrunk by the wall thickness.
    auto inside = [&](float thick) {
        Manifold in;
        if (past.lids.IsEmpty() || past.beside) in = shrinkPart(part, thick, segs, limit);
        if (!past.lids.IsEmpty() && !limit.over()) {
            const Manifold through = shrinkPart(part + past.lids, thick, segs, limit);
            in = past.beside ? limit.settle(in + (through ^ past.zone)) : through;
        }
        return in;
    };
    // Where the part is exactly two walls thick (a box of 2 mm that gets walls of 1 mm) nothing is left between them but crumbs and films.
    auto tidied = [&](const Manifold& in) {
        std::vector<Manifold> pieces = in.Decompose();
        const size_t all = pieces.size();
        pieces.erase(std::remove_if(pieces.begin(), pieces.end(), [](const Manifold& m) { return 2 * m.Volume() < 0.02 * m.SurfaceArea(); }), pieces.end());
        return pieces.size() == all ? in : Manifold::Compose(pieces);
    };
    Manifold cut = inside(wall);
    const bool late = limit.over();  // (what comes after this only makes it neater: no error when there is no time for that)
    if (!late && !cut.IsEmpty()) {
        cut = tidied(cut);
        const int before = faces::films(part);
        if (const int left = faces::films(part - cut); left > before) {  // (a hair more wall, and the two sides pass each other)
            const Manifold thicker = tidied(inside(wall + 0.006f));
            if (!limit.over() && !thicker.IsEmpty() && faces::films(part - thicker) < left) cut = thicker;
        }
    }
    if (!late && cut.IsEmpty()) { error = "The wall is too thick for this part"; return {}; }
    if (late) { rememberSlow(key); stopped = true; error = slow; return {}; }
    std::lock_guard<std::mutex> hold(guard);
    cache.push_back({key, cut});
    if (cache.size() > 6) cache.erase(cache.begin());
    return cut;
}

std::vector<Triangle3> layoutForPrint(const BuildResult& r, float gap, float bedWidth) {
    std::vector<Triangle3> out;
    float x = 0, z = 0, rowDepth = 0;
    size_t rowStart = 0;
    std::vector<float> rowWidths;
    std::vector<std::pair<size_t, size_t>> rows;
    for (size_t i = 0; i < r.bodyTris.size(); i++) {
        auto [a, b] = r.bodyTris[i];
        if (b <= a) continue;
        Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
        for (size_t t = a; t < b; t++)
            for (Vector3 v : {r.tris[t].a, r.tris[t].b, r.tris[t].c}) { lo = Vector3Min(lo, v); hi = Vector3Max(hi, v); }
        float w = hi.x - lo.x, d = hi.z - lo.z;
        if (x > 0 && x + w > bedWidth) {  // next row
            rows.push_back({rowStart, out.size()});
            rowWidths.push_back(x - gap);
            z += rowDepth + gap;
            x = 0;
            rowDepth = 0;
            rowStart = out.size();
        }
        Vector3 shift = {x - lo.x, -lo.y, z - lo.z};
        for (size_t t = a; t < b; t++) {
            Triangle3 tr = r.tris[t];
            tr.a = Vector3Add(tr.a, shift); tr.b = Vector3Add(tr.b, shift); tr.c = Vector3Add(tr.c, shift);
            out.push_back(tr);
        }
        x += w + gap;
        rowDepth = std::max(rowDepth, d);
    }
    rows.push_back({rowStart, out.size()});
    rowWidths.push_back(std::max(0.0f, x - gap));
    // centre the whole plate on the origin, rows centred under each other
    float depth = z + rowDepth;
    for (size_t k = 0; k < rows.size(); k++) {
        Vector3 c = {-rowWidths[k] / 2, 0, -depth / 2};
        for (size_t t = rows[k].first; t < rows[k].second; t++) {
            out[t].a = Vector3Add(out[t].a, c); out[t].b = Vector3Add(out[t].b, c); out[t].c = Vector3Add(out[t].c, c);
        }
    }
    return out;
}

std::vector<BodyStats> bodyStats(const BuildResult& r) {
    std::vector<BodyStats> out;
    for (size_t b = 0; b < r.bodyIds.size(); b++) {
        BodyStats s;
        s.body = r.bodyIds[b];
        s.lo = {1e30f, 1e30f, 1e30f};
        s.hi = {-1e30f, -1e30f, -1e30f};
        // Measured from a corner of the body itself, with all decimals: from the middle of the world, a small part that stands far
        // away is a small difference between big numbers.
        const auto [first, end] = r.bodyTris[b];
        const vec3 from = first < end ? v3(r.tris[first].a) : vec3(0, 0, 0);
        vec3 centre(0, 0, 0);
        for (size_t k = first; k < end; k++) {
            const Triangle3& t = r.tris[k];
            const vec3 a = v3(t.a) - from, b = v3(t.b) - from, c = v3(t.c) - from;
            const double v = linalg::dot(a, linalg::cross(b, c)) / 6;
            s.volume += v;
            centre += (a + b + c) * (v / 4);  // the tetrahedron with that corner
            s.area += 0.5 * linalg::length(linalg::cross(b - a, c - a));
            for (Vector3 q : {t.a, t.b, t.c}) { s.lo = Vector3Min(s.lo, q); s.hi = Vector3Max(s.hi, q); }
        }
        if (std::fabs(s.volume) > 1e-9) {
            centre = centre / s.volume + from;
            s.centre = {(float)centre.x, (float)centre.y, (float)centre.z};
        }
        out.push_back(s);
    }
    return out;
}

bool isOverhang(const Triangle3& t, float angle, float bedY) {
    float limit = -std::sin(std::clamp(angle, 0.0f, 89.0f) * DEG2RAD) - 1e-4f;  // (a face at just that angle is fine, however its numbers were rounded)
    if (t.normal.y >= limit) return false;
    float bed = bedY + 0.01f;
    return !(t.a.y < bed && t.b.y < bed && t.c.y < bed);
}

Vector3 bestWayDown(const BuildResult& r, int body, float angle, double& supportNow, double& supportBest) {
    std::vector<const Triangle3*> tris;
    for (size_t i = 0; i < r.bodyIds.size(); i++)
        if (r.bodyIds[i] == body || (body <= 0 && i == 0))
            for (size_t t = r.bodyTris[i].first; t < r.bodyTris[i].second; t++) tris.push_back(&r.tris[t]);
    supportNow = supportBest = 0;
    if (tris.empty()) return {0, -1, 0};
    // candidate directions: the six sides, plus every flat face bigger than 2% of the surface
    std::map<std::tuple<int, int, int>, std::pair<Vector3, double>> faces;
    double total = 0;
    for (const Triangle3* t : tris) {
        double a = 0.5 * Vector3Length(Vector3CrossProduct(Vector3Subtract(t->b, t->a), Vector3Subtract(t->c, t->a)));
        total += a;
        auto key = std::make_tuple((int)std::lround(t->normal.x * 50), (int)std::lround(t->normal.y * 50), (int)std::lround(t->normal.z * 50));
        auto& e = faces[key];
        e.first = Vector3Add(e.first, Vector3Scale(t->normal, (float)a));
        e.second += a;
    }
    std::vector<Vector3> dirs = {{0, -1, 0}, {0, 1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
    for (auto& [k, e] : faces)
        if (e.second > 0.02 * total && Vector3Length(e.first) > 1e-6f) dirs.push_back(Vector3Normalize(e.first));
    float limit = -std::sin(std::clamp(angle, 0.0f, 89.0f) * DEG2RAD);
    auto score = [&](Vector3 down, double& support) {
        Quaternion q = QuaternionFromVector3ToVector3(down, {0, -1, 0});
        float bed = 1e30f;
        for (const Triangle3* t : tris)
            for (Vector3 v : {t->a, t->b, t->c}) bed = std::min(bed, Vector3RotateByQuaternion(v, q).y);
        double sup = 0, contact = 0;
        for (const Triangle3* t : tris) {
            Vector3 n = Vector3RotateByQuaternion(t->normal, q);
            if (n.y >= limit) continue;
            double a = 0.5 * Vector3Length(Vector3CrossProduct(Vector3Subtract(t->b, t->a), Vector3Subtract(t->c, t->a)));
            bool onBed = true;
            for (Vector3 v : {t->a, t->b, t->c}) onBed = onBed && Vector3RotateByQuaternion(v, q).y < bed + 0.01f;
            if (onBed) contact += a; else sup += a;
        }
        support = sup;
        return sup - 0.5 * contact;
    };
    double best = 1e300;
    Vector3 bestDir = {0, -1, 0};
    for (size_t i = 0; i < dirs.size(); i++) {
        double sup;
        double sc = score(dirs[i], sup);
        if (i == 0) supportNow = sup;
        if (sc < best - 1e-6) { best = sc; bestDir = dirs[i]; supportBest = sup; }
    }
    return bestDir;
}

double overhangArea(const BuildResult& r, float angle) {
    double area = 0;
    for (const Triangle3& t : r.tris)
        if (isOverhang(t, angle, r.boundsMin.y))
            area += 0.5 * Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
    return area;
}

struct BodySolids {
    std::map<int, Manifold> bodies;
};

// The number for "not on a known surface" in a mesh from a STEP file (Manifold keeps these as int: no 0xffffffff).
static constexpr uint32_t kNoSurface = 0x7fffffffu;

static Manifold placed(const Manifold& m, const Matrix& t) {
    mat3x4 x;
    x[0] = {t.m0, t.m1, t.m2};
    x[1] = {t.m4, t.m5, t.m6};
    x[2] = {t.m8, t.m9, t.m10};
    x[3] = {t.m12, t.m13, t.m14};
    return m.Transform(x);
}

// Can what these two boxes hold share more than a film? A lump is never thicker than twice its volume over its surface says
// (see sharedVolume), so parts that only lie against each other are told apart here, without laying them over each other.
static bool deepEnough(const manifold::Box& a, const manifold::Box& b) {
    for (int k = 0; k < 3; k++) if (std::min(a.max[k], b.max[k]) - std::max(a.min[k], b.min[k]) < 5e-4) return false;
    return true;
}

// Could what is in box `a`, moved by `t`, run into what is in box `b`? Quick, and never no when it does.
static bool mayMeet(const manifold::Box& a, const Matrix& t, const manifold::Box& b) {
    manifold::Box now;
    for (int k = 0; k < 8; k++) {
        const double x = k & 1 ? a.max.x : a.min.x, y = k & 2 ? a.max.y : a.min.y, z = k & 4 ? a.max.z : a.min.z;
        now.Union(vec3(t.m0 * x + t.m4 * y + t.m8 * z + t.m12, t.m1 * x + t.m5 * y + t.m9 * z + t.m13, t.m2 * x + t.m6 * y + t.m10 * z + t.m14));
    }
    return deepEnough(now, b);
}

// The first of count steps for which hit(step) is true, or count. Tries a few at a time side by side.
static int firstHit(int count, const std::function<bool(int)>& hit) {
    const int at_once = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    for (int from = 0; from < count; from += at_once) {
        const int n = std::min(at_once, count - from);
        std::vector<char> hits(n, 0);
        sideBySide(n, [&](size_t k) { hits[k] = hit(from + (int)k); });
        for (int k = 0; k < n; k++) if (hits[k]) return from + k;
    }
    return count;
}

static std::vector<Triangle3> trianglesOf(const Manifold& m) {
    std::vector<Triangle3> out;
    manifold::MeshGL mesh = m.GetMeshGL();
    for (size_t t = 0; t + 2 < mesh.triVerts.size(); t += 3) {
        Vector3 p[3];
        for (int k = 0; k < 3; k++) {
            uint32_t i = mesh.triVerts[t + k];
            p[k] = {mesh.vertProperties[i * mesh.numProp], mesh.vertProperties[i * mesh.numProp + 1], mesh.vertProperties[i * mesh.numProp + 2]};
        }
        out.push_back({p[0], p[1], p[2], Vector3Normalize(Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0])))});
    }
    return out;
}

// Volumes this small count as touching, not overlapping (faces placed exactly on each other).
static constexpr double kTouch = 1e-3;

// How much space `both` (what two bodies share) takes up. 0 when they only touch: big faces on each other share a film
// that is no thicker than the rounding of the numbers, however much volume that adds up to.
static double sharedVolume(const Manifold& both) {
    auto real = [](const Manifold& m) {
        const double v = m.Volume();
        return v > kTouch && 2 * v / std::max(1e-9, m.SurfaceArea()) > 1e-3 ? v : 0.0;
    };
    if (both.IsEmpty() || both.Volume() <= kTouch) return 0;
    if (const double v = real(both); v > 0) return v;
    double sum = 0;  // most of it is film: is there a real lump somewhere else?
    for (const Manifold& piece : both.Decompose()) sum += real(piece);
    return sum;
}

std::vector<Overlap> findOverlaps(const BuildResult& r) {
    std::vector<Overlap> out;
    if (!r.solids) return out;
    struct Pair { int a, b; const Manifold *one, *other; };
    std::vector<Pair> near;
    std::vector<std::pair<int, const Manifold*>> all;
    std::vector<manifold::Box> box;
    for (const auto& [id, solid] : r.solids->bodies) if (!solid.IsEmpty()) { all.push_back({id, &solid}); box.push_back(solid.BoundingBox()); }
    for (size_t i = 0; i < all.size(); i++)
        for (size_t j = i + 1; j < all.size(); j++)
            if (deepEnough(box[i], box[j])) near.push_back({all[i].first, all[j].first, all[i].second, all[j].second});
    std::vector<std::unique_ptr<Overlap>> found(near.size());
    sideBySide(near.size(), [&](size_t k) {
        const Manifold both = *near[k].one ^ *near[k].other;
        const double v = sharedVolume(both);
        if (v <= 0) return;
        // Where the two also just touch, the lump has a film thinner than anything. It is not shown: what is left when the
        // lump is laid over itself, moved a hair.
        const Manifold lump = both ^ both.Translate({0.0021, 0.0033, 0.0017});
        found[k] = std::make_unique<Overlap>(Overlap{near[k].a, near[k].b, v, trianglesOf(sharedVolume(lump) > 0 ? lump : both)});
    });
    for (auto& o : found) if (o) out.push_back(std::move(*o));
    return out;
}

Meeting meets(const BuildResult& r, int tool, const std::set<int>& skip) {
    Meeting out;
    if (!r.solids) return out;
    const auto& b = r.solids->bodies;
    auto self = b.find(tool);
    if (self == b.end() || self->second.IsEmpty()) return out;
    out.own = self->second.Volume();
    for (const auto& [id, solid] : b) {
        if (id == tool || skip.count(id) || solid.IsEmpty() || !self->second.BoundingBox().DoesOverlap(solid.BoundingBox())) continue;
        const double v = sharedVolume(self->second ^ solid);
        if (v > out.shared) { out.shared = v; out.body = id; }
        else if (!out.body && self->second.MinGap(solid, 0.01) < 0.005) out.body = id;
    }
    return out;
}

std::vector<int> bodiesHit(const BuildResult& r, const std::vector<int>& movers, Matrix by) {
    std::vector<int> out;
    if (!r.solids) return out;
    std::vector<Manifold> moved;
    for (int m : movers)
        if (auto it = r.solids->bodies.find(m); it != r.solids->bodies.end()) moved.push_back(placed(it->second, by));
    for (const auto& [id, solid] : r.solids->bodies) {
        if (std::find(movers.begin(), movers.end(), id) != movers.end()) continue;
        for (const Manifold& m : moved)
            if (deepEnough(m.BoundingBox(), solid.BoundingBox()) && sharedVolume(m ^ solid) > 0) { out.push_back(id); break; }
    }
    return out;
}

std::vector<int> bodiesHit(const BuildResult& r, const std::map<int, Matrix>& movers) {
    std::vector<int> out;
    if (!r.solids) return out;
    std::vector<std::pair<const Manifold*, const Matrix*>> moving;
    std::vector<manifold::Box> box;
    for (const auto& [id, by] : movers)
        if (auto it = r.solids->bodies.find(id); it != r.solids->bodies.end() && !it->second.IsEmpty()) { moving.push_back({&it->second, &by}); box.push_back(it->second.BoundingBox()); }
    struct Pair { size_t mover; int id; const Manifold* solid; };
    std::vector<Pair> near;
    for (const auto& [id, solid] : r.solids->bodies) {
        if (movers.count(id) || solid.IsEmpty()) continue;
        const manifold::Box there = solid.BoundingBox();
        for (size_t k = 0; k < moving.size(); k++) if (mayMeet(box[k], *moving[k].second, there)) near.push_back({k, id, &solid});
    }
    std::vector<char> hit(near.size(), 0);
    sideBySide(near.size(), [&](size_t k) { hit[k] = sharedVolume(placed(*moving[near[k].mover].first, *moving[near[k].mover].second) ^ *near[k].solid) > 0; });
    for (size_t k = 0; k < near.size(); k++) if (hit[k] && (out.empty() || out.back() != near[k].id)) out.push_back(near[k].id);
    return out;
}

std::vector<MotionHit> findMotionHits(const Document& doc, const BuildResult& r, int steps) {
    const StillAssembly still(doc, r);
    std::vector<MotionHit> out;
    if (!r.solids) return out;
    const auto& bodies = r.solids->bodies;
    std::map<int, const Feature*> lastJoint;  // the joint that places each body last
    const LoopModel loops = prepareLoops(doc, r);
    for (const Feature& f : doc.features)
        if (f.type == FeatureType::Joint && f.edges.size() >= 2)
            if (const Feature* j = placingJoint(doc, r, std::max(1, f.body))) lastJoint[std::max(1, j->body)] = j;  // (not one that is switched off)
    for (auto& [body, jp] : lastJoint) {
        const Feature& j = *jp;
        if (!j.motion) continue;
        auto self = bodies.find(body);
        if (self == bodies.end() || self->second.IsEmpty()) continue;
        std::vector<int> carried = carriedBodies(doc, r, body);  // these swing along, so they can't be hit
        Manifold whole = self->second;  // with the rest of its component
        for (int b : doc.together(body))
            if (auto m = bodies.find(b); b != body && m != bodies.end()) whole = whole + m->second;
        if (whole.IsEmpty()) continue;
        const manifold::Box box = whole.BoundingBox();
        std::vector<std::pair<int, const Manifold*>> others;
        for (auto& [other, solid] : bodies)
            if (other != body && !solid.IsEmpty() && std::find(carried.begin(), carried.end(), other) == carried.end()) others.push_back({other, &solid});
        for (int way = 0; way < dofCount(j); way++) {
            const int key = dofKey(j.id, way);
            if (dofFollows(doc, j, way) || loops.follows(key)) continue;
            float lo, hi;
            dofLimits(j, way, lo, hi);
            if (lo <= -kEndless) { lo = dofRest(j, way); hi = lo + 360; }
            else if (way == 0) { lo = j.motionMin; hi = j.motionMax; }
            const bool ring = loops.has(key);
            std::vector<MotionHit> found(steps + 1);
            auto hitAt = [&](int s, const JointValues& values) {
                const StillAssembly here(doc, r);  // (this runs on several threads)
                const std::map<int, Matrix> all = ring ? bodyMotions(doc, r, values) : std::map<int, Matrix>{{body, bodyMotion(doc, r, body, values)}};
                for (const auto& [other, solid] : others) {
                    const Matrix by = ring ? MatrixMultiply(all.at(body), MatrixInvert(all.at(other))) : all.at(body);  // (seen from the other one)
                    if (!mayMeet(box, by, solid->BoundingBox())) continue;
                    const double vol = sharedVolume(placed(whole, by) ^ *solid);
                    if (vol > 0) { found[s].jointId = j.id; found[s].otherBody = other; found[s].way = way; found[s].value = values.at(key); found[s].volume = vol; return true; }
                }
                return false;
            };
            auto at = [&](int s) { return lo + (hi - lo) * s / (float)steps; };
            int s = 0;
            if (ring) {  // (each place starts from the one before it, so one at a time)
                JointValues values;
                for (; s <= steps; s++) {
                    values[key] = at(s);
                    if (solveLoops(doc, loops, values, {key}) > kLoopClosed) { s = steps + 1; break; }  // it can't get there
                    if (hitAt(s, values)) break;
                }
            } else s = firstHit(steps + 1, [&](int k) { return hitAt(k, {{key, at(k)}}); });
            if (s <= steps) out.push_back(found[s]);
        }
    }
    return out;
}

struct StillAssembly::Map {
    const Document*               doc = nullptr;
    const BuildResult*            r = nullptr;
    std::map<int, int>            unit;     // body -> the first body of what it moves with (itself when it isn't in here)
    std::map<int, const Feature*> placing;  // that body -> the joint that puts it in place last
    std::map<int, std::vector<int>> onto;   // that body -> those whose joint sits on it, and the bodies that move with it
    int unitOf(int body) const { auto it = unit.find(body); return it == unit.end() ? body : it->second; }
};
static thread_local const StillAssembly::Map* s_still = nullptr;

StillAssembly::StillAssembly(const Document& doc, const BuildResult& r) : m_before(s_still) {
    if (s_still && s_still->doc == &doc && s_still->r == &r) return;
    m_map = std::make_unique<Map>();
    Map& m = *m_map;
    m.doc = &doc;
    m.r = &r;
    auto put = [&](int body) {
        if (m.unit.count(body)) return;
        const std::vector<int> all = doc.together(body);
        for (int b : all) m.unit[b] = body;
        m.unit[body] = body;
    };
    if (!doc.components.empty() || !doc.rigidGroups.empty()) {
        for (const Component& c : doc.components) for (int b : c.bodies) put(b);
        for (const RigidGroup& g : doc.rigidGroups) for (int b : g.bodies) put(b);
    }
    std::map<int, size_t> at;
    for (size_t i = 0; i < doc.features.size(); i++) {
        const Feature& f = doc.features[i];
        if (f.type != FeatureType::Joint || f.suppressed || f.closes || f.edges.size() < 2) continue;
        const int a = m.unitOf(std::max(1, f.body));
        if (a == m.unitOf(f.sourceId)) continue;
        m.placing[a] = &f;
        at[a] = i;
    }
    for (auto& [a, i] : at)
        if (i >= r.errors.size() || !r.errors[i].empty()) m.placing.erase(a);
    for (int b : r.bodyIds) {
        const int own = m.unitOf(b);
        if (b != own) m.onto[own].push_back(b);
        auto j = m.placing.find(own);
        if (j != m.placing.end()) if (const int on = m.unitOf(j->second->sourceId); on != own) m.onto[on].push_back(b);
    }
    s_still = &m;
}

StillAssembly::~StillAssembly() { s_still = m_before; }

const Feature* placingJoint(const Document& doc, const BuildResult& r, int body, int end, int stage) {
    if (s_still && s_still->doc == &doc && s_still->r == &r && end >= (int)doc.features.size() && stage >= (int)doc.features.size()) {
        auto it = s_still->placing.find(s_still->unitOf(body));
        return it == s_still->placing.end() ? nullptr : it->second;
    }
    const Feature* j = nullptr;
    int at = -1;
    const int last = std::min(end, (int)doc.features.size());
    std::vector<int> unit;
    for (int i = 0; i < last; i++) {
        const Feature& f = doc.features[i];
        if (f.type != FeatureType::Joint || f.suppressed || f.closes || f.edges.size() < 2) continue;
        if (unit.empty()) unit = doc.together(body, stage);
        auto in = [&](int b) { return std::find(unit.begin(), unit.end(), b) != unit.end(); };
        if (in(std::max(1, f.body)) && !in(f.sourceId)) { j = &f; at = i; }
    }
    if (!j || at >= (int)r.errors.size() || !r.errors[at].empty()) return nullptr;
    return j;
}

std::vector<int> carriedBodies(const Document& doc, const BuildResult& r, int body) {
    const StillAssembly still(doc, r);
    std::vector<int> out;
    std::vector<int> todo = {body};
    std::set<int> seen = {body};
    while (!todo.empty()) {
        const int parent = todo.back();
        todo.pop_back();
        auto on = s_still->onto.find(s_still->unitOf(parent));
        if (on == s_still->onto.end()) continue;
        for (int b : on->second)
            if (seen.insert(b).second) { out.push_back(b); todo.push_back(b); }
        const int first = on->first;  // (it is left out of its own list)
        if (seen.count(first) == 0 && std::find(r.bodyIds.begin(), r.bodyIds.end(), first) != r.bodyIds.end()) { seen.insert(first); out.push_back(first); todo.push_back(first); }
    }
    return out;
}

bool freeRange(const Document& doc, const BuildResult& r, const Feature& joint, float& lo, float& hi, int steps, int way) {
    const StillAssembly still(doc, r);
    dofLimits(joint, way, lo, hi);
    const int key = dofKey(joint.id, way);
    const bool endless = lo <= -kEndless;
    if (endless) { lo = dofRest(joint, way) - 360; hi = lo + 720; steps = std::max(steps, 72); }
    const LoopModel loops = prepareLoops(doc, r);
    const bool ring = loops.has(key);
    if (!r.solids || !joint.motion) return false;
    const auto& bodies = r.solids->bodies;
    int body = std::max(1, joint.body);
    std::vector<int> carried = carriedBodies(doc, r, body);
    carried.push_back(body);
    // bodies driven by this joint through a motion link (a meshing gear) move along too
    for (int b : r.bodyIds) {
        if (std::find(carried.begin(), carried.end(), b) != carried.end()) continue;
        bool driven = false;
        int hops = 0;  // (joints in a ring have no end)
        for (const Feature* j = placingJoint(doc, r, b); j && !driven && hops++ < kLongestChain; j = j->sourceId >= 1 && j->sourceId != b ? placingJoint(doc, r, j->sourceId) : nullptr) {
            const Feature* k = j;
            for (int depth = 0; depth < kLongestChain && k && !driven; depth++) {
                if (k->id == joint.id) driven = true;
                k = k->linkJoint >= 0 ? doc.find(k->linkJoint) : nullptr;
            }
            if (j->sourceId == b) break;
        }
        if (!driven && ring) {  // ... and so does everything in the same ring
            const std::vector<int> keys = keysOf(doc, r, b);
            driven = std::any_of(keys.begin(), keys.end(), [&](int k) { return loops.has(k); });
        }
        if (driven) carried.push_back(b);
    }
    struct Part { int id; const Manifold* solid; manifold::Box box; };
    std::vector<Part> movers, rest;
    for (auto& [id, solid] : bodies)
        if (!solid.IsEmpty()) (std::find(carried.begin(), carried.end(), id) != carried.end() ? movers : rest).push_back({id, &solid, solid.BoundingBox()});
    auto unlimited = [&]() { if (endless) { lo = -kEndless; hi = kEndless; } };
    if (!ring && (movers.empty() || rest.empty())) { unlimited(); return true; }
    // Two that are in each other already (a shaft pressed into its bearing) say nothing about how far it can go.
    std::vector<std::pair<const Part*, const Part*>> pairs;
    for (const Part& m : movers) for (const Part& o : rest) pairs.push_back({&m, &o});
    if (ring)  // parts of a loop go different ways, so they can run into each other too
        for (size_t a = 0; a < movers.size(); a++) for (size_t b = a + 1; b < movers.size(); b++) if (!doc.sameUnit(movers[a].id, movers[b].id)) pairs.push_back({&movers[a], &movers[b]});
    std::vector<char> stuck(pairs.size(), 0);
    sideBySide(pairs.size(), [&](size_t k) { stuck[k] = deepEnough(pairs[k].first->box, pairs[k].second->box) && sharedVolume(*pairs[k].first->solid ^ *pairs[k].second->solid) > 0; });
    bool clear = true;
    for (size_t k = pairs.size(); k-- > 0;) if (stuck[k]) { pairs.erase(pairs.begin() + k); clear = false; }
    const size_t standing = std::partition_point(pairs.begin(), pairs.end(), [&](const auto& p) { return p.second >= rest.data() && p.second < rest.data() + rest.size(); }) - pairs.begin();  // up to here the other one stays where it is
    float start = std::clamp(dofRest(joint, way), lo, hi);
    JointValues last;
    auto hits = [&](float v) {
        const StillAssembly here(doc, r);  // (this runs on several threads)
        JointValues values = last;
        values[key] = v;
        if (ring) {
            if (solveLoops(doc, loops, values, {key}) > kLoopClosed) return true;  // it can't get there
            last = values;
        }
        const std::map<int, Matrix> ways = bodyMotions(doc, r, values);
        std::vector<size_t> near;
        for (size_t k = 0; k < pairs.size(); k++) {
            const auto [m, o] = pairs[k];
            const Matrix by = k < standing ? ways.at(m->id) : MatrixMultiply(ways.at(m->id), MatrixInvert(ways.at(o->id)));  // (seen from the other one)
            if (mayMeet(m->box, by, o->box)) near.push_back(k);
        }
        auto meet = [&](size_t n) {
            const auto [m, o] = pairs[near[n]];
            const Matrix by = near[n] < standing ? ways.at(m->id) : MatrixMultiply(ways.at(m->id), MatrixInvert(ways.at(o->id)));
            return sharedVolume(placed(*m->solid, by) ^ *o->solid) > 0;
        };
        if (ring) return firstHit((int)near.size(), [&](int n) { return meet(n); }) < (int)near.size();
        for (size_t n = 0; n < near.size(); n++) if (meet(n)) return true;  // (several of these run at a time already)
        return false;
    };
    // walk out from where it rests to each end; at the first hit, narrow down where contact starts
    bool stopped = false;
    for (int side = 0; side < 2; side++) {
        float end = side ? hi : lo;
                last.clear();
        auto at = [&](int s) { return start + (end - start) * s / (float)steps; };
        int s = 1;
        if (ring) while (s <= steps && !hits(at(s))) s++;  // (each place starts from the one before it, so one at a time)
        else s += firstHit(steps, [&](int k) { return hits(at(k + 1)); });
        if (s > steps) {
            if (endless) break;  // all the way round, so the other way too
            continue;
        }
        stopped = true;
        float a = at(s - 1), b = at(s);
        for (int k = 0; k < 10; k++) {
            float m = (a + b) / 2;
            (hits(m) ? b : a) = m;
        }
        (side ? hi : lo) = a;
    }
    if (!stopped) unlimited();
    return clear;
}

// ---------------------------------------------------------------------------
// Building again after a change. Most changes are to one feature near the end of the timeline, so a build
// keeps the bodies as they were at a few places, and the next one starts at the last of those places
// before the first feature that is different.
// ---------------------------------------------------------------------------
struct BuildStage {  // everything the features before one place in the timeline have made
    // Cuts made in a body so far, kept apart from the solid they are cut from. Material added somewhere else
    // on the body joins that solid, so bosses and holes that take turns still make one union and one cut.
    struct Cuts { Manifold solid, tools; std::vector<manifold::Box> boxes; };
    std::map<int, Cuts>     cuts;
    std::map<int, SolidPlan> plans;  // the same as `cuts`, step by step, also for a body that nothing was cut from
    std::map<int, BodySolid> bodies;  // body number -> its solid
    std::map<int, int> jointParent;  // body -> the body it is jointed onto (it rides along when that one moves)
    refs::Tracker::State makers;     // which feature made which face
    std::map<int, Matrix> jointCarried;  // joints whose two sides moved on together later (see BuildResult)
    struct Swing { int joint, body; manifold::mat3x4 by; };
    std::vector<Swing> swings;  // opened hinges, done at the end
    std::map<int, BuildResult::SheetPlace> sheets;
    std::set<int> made;              // bodies known to have material without working them out (see buildSteps)
    // A body whose last step rounded edges, and what it was before that: a face pulled out now is pulled out there, and rounded
    // again. `after`: the body that came out of it, to see that nothing else was done to it since.
    struct Rounded {
        std::shared_ptr<SolidMark> after;
        BodySolid                  sharp;
        std::shared_ptr<const refs::Tracker::State> makers;
        int                        step = -1;
        std::vector<EdgeRef>       edges;
    };
    std::map<int, Rounded> rounded;
};
// Everything about a feature that can change the part: how it is saved, without its name. (Anything that
// isn't saved can't matter: the design has to be the same part when it is opened again.)
struct FeatureKey {
    std::string                   text;
    Shared<std::string>           picture;  // the big things apart: they are shared, so quick to compare
    Shared<std::vector<float>>    verts;
    Shared<std::vector<uint32_t>> tris, faces;
    Shared<std::vector<double>>   surfaces;
    bool operator==(const FeatureKey& o) const {
        return text == o.text && picture == o.picture && verts == o.verts && tris == o.tris && faces == o.faces && surfaces == o.surfaces;
    }
    FeatureKey() = default;
    explicit FeatureKey(const Feature& f) : picture(f.canvasData), verts(f.meshVerts), tris(f.meshTris), faces(f.meshFaces), surfaces(f.meshSurfaces) {
        Document d;
        d.features.push_back(f);
        Feature& g = d.features[0];
        g.name.clear();
        g.hidden = false;
        if (!g.canvasData.empty()) g.canvasData = std::string("picture");
        g.meshVerts.clear();
        g.meshTris.clear();
        g.meshFaces.clear();
        g.meshSurfaces.clear();
        // (where an edge of a sheet was only counts when its outline changed, and then its sketch did)
        g.edgeA = g.edgeB = {0, 0};
        for (Feature::SheetEdge& e : g.moreEdges) e.a = e.b = {0, 0};
        text = saveDocument(d);
    }
};
// The keys of these steps, several at a time: in a long timeline this is most of the work of a small change.
static void keysFor(std::vector<FeatureKey>& keys, const Document& doc, const std::function<bool(size_t)>& which) {
    std::vector<size_t> list;
    for (size_t k = 0; k < keys.size(); k++) if (which(k)) list.push_back(k);
    const size_t each = 24;  // (below that, starting a thread takes longer)
    sideBySide((list.size() + each - 1) / each, [&](size_t part) {
        for (size_t n = part * each; n < std::min(list.size(), (part + 1) * each); n++) keys[list[n]] = FeatureKey(doc.features[list[n]]);
    });
}

// The picks of faces with a look of their own (RENDER), in the order BuildResult::lookFaces has them.
static std::vector<EdgeRef*> lookPicks(Document& doc) {
    std::vector<EdgeRef*> out;
    for (RenderFace& f : doc.render.faces) out.push_back(&f.face);
    for (RenderDecal& d : doc.render.decals) out.push_back(&d.face);
    return out;
}

void FirmPicks::beforeBuild(Document& doc, bool goesOn) {
    if (!goesOn) { m_kept.clear(); m_looks.clear(); }
    const std::vector<EdgeRef*> looks = lookPicks(doc);
    bool same = looks.size() == m_looks.size();
    for (size_t k = 0; same && k < looks.size(); k++) same = Vector3Equals(looks[k]->a, m_looksBecame[k].a) && Vector3Equals(looks[k]->n1, m_looksBecame[k].n1);
    if (same) for (size_t k = 0; k < looks.size(); k++) *looks[k] = m_looks[k];
    else m_looks.clear();
    for (auto it = m_kept.begin(); it != m_kept.end();) {
        Feature* f = doc.find(it->first);
        if (!f || FeatureKey(*f).text != it->second.became) { it = m_kept.erase(it); continue; }  // changed by hand meanwhile
        const Feature& was = it->second.was;
        f->plane = was.plane; f->shapes = was.shapes; f->rules = was.rules;
        f->edges = was.edges; f->holeRound = was.holeRound;
        f->spanSet = was.spanSet; f->spanStart = was.spanStart; f->spanEnd = was.spanEnd;
        for (int k = 0; k < 2; k++) f->snaps[k].off = was.snaps[k].off;
        f->hingeA = was.hingeA; f->hingeB = was.hingeB;
        ++it;
    }
}

void FirmPicks::remember(Document& doc, const BuildResult& r) {
    std::set<int> ids;  // what rememberPicks may change
    auto add = [&](const auto& list) { for (const auto& entry : list) ids.insert(entry.first); };
    add(r.sketchPlanes); add(r.sketches); add(r.picks); add(r.holeRound); add(r.spans); add(r.snapNow[0]); add(r.snapNow[1]); add(r.jointHinges);
    for (const auto& [id, at] : r.holeAt) if (const Feature* h = doc.find(id)) ids.insert(h->sketchId);
    for (int id : ids)
        if (const Feature* f = doc.find(id); f && !m_kept.count(id)) m_kept[id].was = *f;
    const std::vector<EdgeRef*> looks = lookPicks(doc);
    if (m_looks.empty()) for (const EdgeRef* e : looks) m_looks.push_back(*e);
    rememberPicks(doc, r);
    m_looksBecame.clear();
    for (const EdgeRef* e : looks) m_looksBecame.push_back(*e);
    for (auto& [id, kept] : m_kept)
        if (const Feature* f = doc.find(id)) kept.became = FeatureKey(*f).text;
}

struct BuildMemory {
    struct Run {
        std::vector<FeatureKey>              keys;  // what each feature was
        std::map<std::string, std::string>   fonts;
        int                                  previewShell = -1;
        std::vector<std::vector<int>>        units;  // the bodies of each component
        std::map<size_t, BuildStage>         stages;  // by the number of features done
        std::map<int, FeatureSolid>          solids;
        BuildResult                          result;  // only the parts a feature writes: errors, sketch planes, joints
    };
    std::vector<Run> runs;  // the newest last
    BuildCache             cache;  // solids that are the same as in an earlier build
    std::vector<BodySolid> whole;  // the bodies of the last build that went on to the end of the timeline: while a step in the middle is
                                   // changed, only the part up to there is built, and what comes after it is needed again when that is done
    std::map<std::string, std::string> fonts;  // what the cached texts were made with
};
std::shared_ptr<BuildMemory> makeBuildMemory() { return std::make_shared<BuildMemory>(); }
std::shared_ptr<BuildMemory> copyBuildMemory(const BuildMemory& m) { return std::make_shared<BuildMemory>(m); }

// Is this face (number `face` in `whole`) more than the flat piece `flat` of it?
static bool faceBends(const Manifold& body, const std::vector<int>& whole, int face, const refs::FaceHit& flat) {
    const manifold::MeshGL mesh = body.GetMeshGL();
    for (size_t t = 0; t < whole.size(); t++)
        if (whole[t] == face)
            for (size_t k = 0; k < 3; k++) {
                const float* q = &mesh.vertProperties[mesh.triVerts[3 * t + k] * mesh.numProp];
                if (std::fabs(Vector3DotProduct({q[0], q[1], q[2]}, flat.normal) - flat.offset) > 2e-3f) return true;
            }
    return false;
}

// Lets an extrude start a hair behind its sketch. On a face that leans, the sketch is off by the last decimal: a hole then
// starts just inside the part and leaves a film over itself, and a boss hovers over the part without being joined to it.
static void behind(Feature& f, Feature& sketch) {
    const float hair = f.distance < 0 ? -1e-4f : 1e-4f;
    sketch.plane.origin = Vector3Subtract(sketch.plane.origin, Vector3Scale(sketch.plane.n, hair));
    f.distance += hair;
}
static Manifold gripped(const Feature& f, const Feature& sketch, std::string& error, Skins* skins) {
    Feature g = f, sk = sketch;
    behind(g, sk);
    return makeSolid(g, sk, error, skins);
}

// Is a number in this step so large that nothing useful can come of it? A part the size of a country has corners the
// solid modeller can't tell apart, and it can crash on them. 1e7 mm is 10 km.
static bool farTooLarge(const Feature& f) {
    auto bad = [](float v) { return !(std::fabs(v) < 1e7f); };  // (also "not a number")
    auto bad2 = [&](Vector2 v) { return bad(v.x) || bad(v.y); };
    auto bad3 = [&](Vector3 v) { return bad(v.x) || bad(v.y) || bad(v.z); };
    if (f.type == FeatureType::Sketch) {
        if (bad(f.planeOffset) || bad3(f.plane.origin)) return true;
        for (const Shape& s : f.shapes) {
            if (bad2(s.pos) || bad2(s.pos2) || bad(s.w) || bad(s.h) || bad(s.diameter) || bad(s.radius)) return true;
            if (std::any_of(s.pts.begin(), s.pts.end(), bad2)) return true;
        }
        return false;
    }
    for (float v : {f.distance, f.distance2, f.startOffset, f.endScale, f.twist, f.pipeD, f.wrapRadius, f.wall, f.thin, f.holeD2, f.holeDepth2, f.holeDia, f.holeOff1, f.holeOff2,
                    f.edgeSize, f.endSize, f.startSize, f.pitch, f.coilTurns, f.coilWire, f.scale, f.hingeAngle, f.offX, f.offY, f.angle, f.spacing, f.spacing2, f.sheetThickness, f.bendRadius,
                    f.edgeSize2, f.sheetWidth, f.widthOff1, f.widthOff2, f.ownRadius, f.hemGap, f.cornerGap, f.reliefWidth, f.reliefDepth, f.cornerSize, f.pegD, f.pegDeep, f.clearance})
        if (bad(v)) return true;
    return bad3(f.move) || bad3(f.turn) || bad3(f.pivot);
}

static BuildResult buildSteps(const Document& original, BuildMemory* memory, bool careful, bool faces) {
    Document doc = original;  // a copy: sketches on faces are moved along with their faces below
    const size_t count = doc.features.size();
    BuildResult r;
    r.errors.resize(count);
    BuildStage stage;
    refs::Tracker track(doc);  // which feature made which face
    std::map<int, FeatureSolid> solids;
    // The construction planes and axes a feature uses, put where they are. Says what is wrong if one can't be used.
    auto placeCon = [&](size_t i) -> std::string {
        Feature& f = doc.features[i];
        for (int k = 0; k < 2; k++) {
            int id = k ? f.conId2 : f.conId;
            if (id < 0) continue;
            const bool plane = f.type == FeatureType::Sketch || f.type == FeatureType::Mirror || f.type == FeatureType::Split || f.type == FeatureType::SplitFace || f.type == FeatureType::ReplaceFace;
            const std::string what = plane ? "plane" : "axis";
            auto it = r.construct.find(id);
            const int at = doc.indexOf(id);
            if (at < 0) return "The " + what + " it uses is deleted";
            const Feature& c = doc.features[at];
            if (c.suppressed) return c.name + " is switched off";
            if (at > (int)i) return c.name + " comes later in the timeline";
            if (it == r.construct.end()) return c.name + " has an error";
            if (it->second.type != (plane ? ConGeom::Plane : ConGeom::Axis)) return c.name + " isn't " + (plane ? "a plane" : "an axis");
            (k ? f.con2 : f.con) = it->second.plane;
        }
        return "";
    };
    size_t start = 0, change = 0;  // the first feature to build, and the first one that is different
    BuildMemory::Run run;
    if (memory) {
        run.fonts = doc.fonts;
        run.previewShell = g_previewShell;
        auto held = [&](const std::vector<int>& b, int after, const std::vector<std::pair<int, float>>& then) {
            run.units.push_back(b);
            if (!after) return;
            run.units.push_back({0, doc.heldFrom(after)});
            for (auto [key, v] : then) { run.units.back().push_back(key); run.units.back().push_back((int)std::lround(v * 1000)); }
        };
        for (const Component& c : doc.components) held(doc.inside(c), c.after, c.then);
        for (const RigidGroup& g : doc.rigidGroups) if (!g.off) { run.units.push_back({-1}); held(g.bodies, g.after, g.then); }
        run.keys.resize(count);
        keysFor(run.keys, doc, [](size_t) { return true; });
        // Features that look at later ones: a sheet folds with the flanges and bends after it, and a pattern may
        // follow a sketch further on. From there on, everything counts as changed.
        size_t limit = count;
        for (size_t i = 0; i < count && limit == count; i++) {
            const Feature& f = doc.features[i];
            if (f.type == FeatureType::SheetMetal || (f.type == FeatureType::Pattern && f.alongPath && doc.indexOf(f.sketchId2) > (int)i)) limit = i;
        }
        const BuildMemory::Run* from = nullptr;
        for (const BuildMemory::Run& old : memory->runs) {
            if (old.fonts != run.fonts || old.previewShell != run.previewShell || old.units != run.units) continue;
            size_t same = 0;
            while (same < limit && same < old.keys.size() && old.keys[same] == run.keys[same]) same++;
            if (same > change || !from) { change = same; from = &old; }
        }
        if (from) {
            auto at = from->stages.upper_bound(change);
            if (at != from->stages.begin()) {
                --at;
                start = at->first;
                stage = at->second;
                track.restore(stage.makers);
                for (auto it = from->stages.begin(); it != std::next(at); ++it) run.stages.insert(*it);
                const BuildResult& was = from->result;
                for (size_t i = 0; i < start; i++) {
                    int id = doc.features[i].id;
                    r.errors[i] = was.errors[i];
                    if (auto s = was.warned.find(id); s != was.warned.end()) r.warned.insert(*s);
                    if (auto s = from->solids.find(id); s != from->solids.end()) solids.insert(*s);
                    if (auto s = was.sketchPlanes.find(id); s != was.sketchPlanes.end()) { r.sketchPlanes.insert(*s); doc.features[i].plane = s->second; }
                    if (auto s = was.sketches.find(id); s != was.sketches.end()) { r.sketches.insert(*s); doc.features[i].shapes = s->second.shapes; doc.features[i].rules = s->second.rules; }
                    if (was.grip.count(id)) { r.grip.insert(id); doc.features[i].grip = true; }
                    if (auto s = was.jointFaces.find(id); s != was.jointFaces.end()) r.jointFaces.insert(*s);
                    for (int k = 0; k < 2; k++)
                        if (auto s = was.snapNow[k].find(id); s != was.snapNow[k].end()) r.snapNow[k].insert(*s);
                    if (auto s = was.jointHinges.find(id); s != was.jointHinges.end()) r.jointHinges.insert(*s);
                    for (auto& [mark, feature] : was.importMarks) if (feature == id) r.importMarks[mark] = feature;
                    for (auto& [mark, skin] : was.skins) if (skin.first == id) r.skins[mark] = skin;
                    if (auto s = was.picks.find(id); s != was.picks.end()) r.picks.insert(*s);
                    if (auto s = was.foundEdges.find(id); s != was.foundEdges.end()) r.foundEdges.insert(*s);
                    if (auto s = was.construct.find(id); s != was.construct.end()) r.construct.insert(*s);
                    if (!doc.features[i].suppressed) placeCon(i);
                    if (auto s = was.movePivot.find(id); s != was.movePivot.end()) r.movePivot.insert(*s);
                    if (auto s = was.holeAt.find(id); s != was.holeAt.end()) r.holeAt.insert(*s);
                    if (auto s = was.holeRound.find(id); s != was.holeRound.end()) r.holeRound.insert(*s);
                    if (was.timedOut.count(id)) r.timedOut.insert(id);
                    if (auto s = was.spans.find(id); s != was.spans.end()) {
                        r.spans.insert(*s);
                        doc.features[i].spanSet = true; doc.features[i].spanStart = s->second.first; doc.features[i].spanEnd = s->second.second;
                    }
                    if (auto s = was.lostEdges.find(id); s != was.lostEdges.end()) r.lostEdges.insert(*s);
                }
            }
        }
    }
    std::map<int, BodySolid>& bodies = stage.bodies;
    BuildCache mine;
    BuildCache& cache = memory ? memory->cache : mine;
    cache.nextBuild();
    if (memory && memory->fonts != doc.fonts) { cache.clear(); memory->fonts = doc.fonts; }
    // Everything about step k that can decide what it makes, with where it is by now
    auto stepKey = [&](size_t k) {
        const Feature& f = doc.features[k];
        std::string text = memory && !r.sketches.count(f.id) ? run.keys[k].text : FeatureKey(f).text;
        SolidKey key("");
        for (const SketchPlane* p : {&f.plane, &f.con, &f.con2})
            for (Vector3 v : {p->origin, p->u, p->v, p->n}) key.add(v3(v));
        key.add(f.grip).add(f.spanSet).add(f.spanStart).add(f.spanEnd);
        for (const Shape& sh : f.shapes)
            for (int n : sh.arcPieces) key.add(n);
        return text + key.text();
    };
    auto addEdge = [](SolidKey& key, const EdgeRef& e) {
        for (Vector3 v : {e.a, e.b, e.n1, e.n2}) key.add(v3(v));
        key.add(e.concave).add(e.alone);
    };
    std::map<int, int>& jointParent = stage.jointParent;
    auto& swings = stage.swings;
    // Asking a solid whether it is empty makes Manifold work it out there and then. Left alone, it collects
    // cuts in a row and does them in one go, which is many times faster on a part with lots of holes. So a
    // body that was given material counts as not empty; if it did get cut away completely, buildModel
    // starts over and is careful.
    std::set<int>& made = stage.made;
    auto blank = [&](int id) {
        if (!careful && made.count(id)) return false;
        auto it = bodies.find(id);
        return it == bodies.end() || it->second.empty();
    };
    auto& cuts = stage.cuts;
    auto& plans = stage.plans;
    auto settled = [&] { cuts.clear(); plans.clear(); };  // the bodies are worked out now: carry on from there
    // (`by` is the step that does it: a face of the body knows whose it is)
    auto cutBody = [&](int id, const BodySolid& m, int by) {
        BuildStage::Cuts& c = cuts[id];
        BodySolid& b = bodies[id];
        if (c.boxes.empty()) c.solid = b;
        c.tools = c.tools + m.m;
        c.boxes.push_back(m.m.BoundingBox());
        SolidPlan& plan = plans.insert({id, {b, {}, {}, {}}}).first->second;
        plan.cuts.push_back(m);
        b = cache.make(SolidKey("cut").add(b).add(m).add(by), c.solid - c.tools, {&b, &m}, &plan);
    };
    auto addTo = [&](int id, const BodySolid& tool, int by) {
        const Manifold& m = tool;
        BodySolid& b = bodies[id];
        const SolidKey key = SolidKey("add").add(id).add(b).add(tool).add(by);
        made.insert(id);
        auto c = cuts.find(id);
        if (c != cuts.end()) {
            manifold::Box box = m.BoundingBox();
            bool clear = true;
            for (const manifold::Box& b : c->second.boxes) clear = clear && !b.DoesOverlap(box);
            if (clear) {
                c->second.solid = c->second.solid + m;
                SolidPlan& plan = plans.at(id);
                plan.adds.push_back(tool);
                b = cache.make(key, c->second.solid - c->second.tools, {&b, &tool}, &plan);
                return;
            }
            cuts.erase(c);
            plans.erase(id);
        }
        SolidPlan& plan = plans.insert({id, {b, {}, {}, {}}}).first->second;
        plan.adds.push_back(tool);
        b = cache.make(key, b.m + m, {&b, &tool}, &plan);
    };
    // Cut material out of the feature's body, or out of every body (body 0).
    auto cutFrom = [&](const Feature& f, const BodySolid& m) {
        if (f.body == 0) {
            for (auto& [id, b] : bodies)
                if (!blank(id)) { cutBody(id, m, f.id); track.add(id, f.id, m); }
        } else {
            cutBody(f.body, m, f.id);
            track.add(f.body, f.id, m);
        }
    };
    auto settleBodies = [&] {
        std::vector<BodySolid*> all;
        for (auto& [id, b] : bodies) all.push_back(&b);
        settleAll(all);
    };
    auto allBodies = [&](int except = -1) {
        refs::Tracker::Bodies list;
        settleBodies();
        for (auto& [id, b] : bodies)
            if (id != except && !b.empty()) list.push_back({id, &b.m});
        settled();
        return list;
    };
    // The step was built with what it had left: yellow in the timeline, not red.
    auto warn = [&](size_t i, const std::string& text) { r.errors[i] = text; r.warned[doc.features[i].id] = text; };
    // Why body `id` (0 = any at all) has nothing in it for step i to work on. `yet`: what to say when nothing was made so far.
    auto noBody = [&](size_t i, int id, const std::string& yet) {
        const std::string name = id ? doc.bodyName(id) : "The part";
        bool others = false;
        for (size_t k = 0; k < i; k++) {
            const Feature& m = doc.features[k];
            bool makes = false;
            switch (m.type) {
            case FeatureType::Extrude: case FeatureType::Revolve: case FeatureType::Loft: case FeatureType::Sweep: case FeatureType::Coil:
            case FeatureType::Rib: case FeatureType::SheetMetal: case FeatureType::Thicken: case FeatureType::Bounding: makes = !m.cut && (!id || std::max(1, m.body) == id); break;
            case FeatureType::Import:
                makes = !m.cut && (!id || std::max(1, m.body) == id);
                if (!m.parts.empty()) makes = !id || std::any_of(m.parts.begin(), m.parts.end(), [&](const LinkPart& p) { return p.body == id; });
                break;
            case FeatureType::Split: makes = id && m.combineOp == 0 && (m.sourceId == id || (m.pegKind == 1 && m.pegBody == id)); break;
            case FeatureType::Move: makes = id && (m.copyBody == id || std::find(m.copyBodies.begin(), m.copyBodies.end(), id) != m.copyBodies.end()); break;
            default: break;
            }
            if (!makes) continue;
            if (m.suppressed) return name + " isn't there: " + m.name + ", which makes it, is switched off. Switch that on again (right-click it in the timeline)";
            if (!r.errors[k].empty() && !r.warning(k, m.id)) return name + " isn't there, because " + m.name + " has a problem. Fix that first";
            others = true;
        }
        for (size_t k = 0; id && k < i; k++) {
            const Feature& m = doc.features[k];
            if (!m.suppressed && m.type == FeatureType::Remove && std::find(m.moveBodies.begin(), m.moveBodies.end(), id) != m.moveBodies.end())
                return name + " was deleted by " + m.name + ". Edit this and pick another body, or delete " + m.name;
            if (!m.suppressed && m.type == FeatureType::Combine && m.sourceId == id && !m.keepTool)
                return name + " was used up by " + m.name + ". Edit this and pick another body, or keep the tool body in " + m.name;
        }
        for (const auto& [k, b] : bodies) others = others || (k != id && !blank(k));
        return others ? name + " isn't there any more. Edit this and pick another body" : yet;
    };
    // Why step i can't use sketch `id`.
    auto noSketch = [&](size_t i, int id, const std::string& what) {
        const int at = doc.indexOf(id);
        if (at > (int)i) return doc.features[at].name + ", " + what + ", comes after it in the timeline. Move that to before this";
        return "The sketch " + what + " was deleted. Ctrl+Z brings it back; otherwise delete this too";
    };
    // How far from this plane something has to go to be past the body for certain
    auto reachFrom = [](const Manifold& body, const SketchPlane& p) {
        const manifold::Box box = body.BoundingBox();
        return linalg::length(box.Size()) + linalg::length((box.min + box.max) / 2.0 - vec3(v3(p.origin))) + 10;
    };
    // Split body and Split face along what is drawn: one side of an open line, or what is in the closed areas. sk: that sketch.
    auto drawnSide = [&](size_t i, int& sk, std::string& error) {
        const Feature& f = doc.features[i];
        if (f.sketchId < 0) { error = "Click the line or the shape to split along"; return CrossSection(); }
        sk = doc.indexOf(f.sketchId);
        if (sk < 0 || sk >= (int)i || doc.features[sk].type != FeatureType::Sketch) { error = noSketch(i, f.sketchId, "it splits along"); return CrossSection(); }
        const Feature& drawn = doc.features[sk];
        if (isOpenCurve(drawn, f.shapeId)) {
            for (const Shape& s : drawn.shapes)
                if (s.id == f.shapeId) return solids::sideOf(shapeOutline(s), 2 * reachFrom(bodies[std::max(1, f.body)].m, drawn.plane));
        }
        CrossSection area;
        Feature g = f;
        g.thin = 0;
        if (!featureAreas(g, drawn, area)) error = noShape(drawn, f.shapeId, "What it splits along");
        return area;
    };
    // The picked faces of a feature (from the `first` one on) on a body, sorted out on its triangles. Keeps the picks and says
    // what is gone. False when there is nothing left to work on.
    auto pickedFaces = [&](size_t i, int body, size_t first, faces::Mesh& mesh, std::vector<char>& picked) {
        const Feature& f = doc.features[i];
        bodies[body].settle();
        const Manifold& on = bodies[body];
        const refs::Tracker::Bodies mine = {{body, &on}};
        const std::vector<int> whole = track.wholeFaces(body, on);
        mesh = faces::meshOf(on, whole);
        picked.assign(mesh.tris.size(), 0);
        std::vector<EdgeRef> stored(f.edges.begin(), f.edges.begin() + std::min(first, f.edges.size())), lost;
        std::set<int> take;
        for (size_t k = first; k < f.edges.size(); k++) {
            EdgeRef e = f.edges[k];
            refs::FaceHit hit;
            if (e.names.empty()) track.nameFace(e, e.a, e.n1, mine, false);
            if (track.findFace(e, mine, hit)) {
                const auto& t = hit.tris[0];  // a point that is on the face for certain (the middle of a ring isn't)
                e.a = e.b = Vector3Scale(Vector3Add(Vector3Add(t[0], t[1]), t[2]), 1.0f / 3);
                e.n1 = hit.normal;
                take.insert(whole[hit.tri]);
            } else {
                lost.push_back(e);
            }
            stored.push_back(e);
        }
        r.picks[f.id] = stored;
        if (!lost.empty()) {
            r.lostEdges[f.id] = lost;
            const std::string text = std::to_string(lost.size()) + (lost.size() == 1 ? " face is gone (" : " faces are gone (") + track.reason(lost[0]) + "). Edit this and click the face again";
            if (take.empty()) r.errors[i] = text;
            else warn(i, text);
        }
        for (size_t t = 0; t < whole.size() && t < picked.size(); t++) picked[t] = take.count(whole[t]) > 0;
        return !take.empty();
    };
    // The part after a change to its faces. When that leaves a film somewhere (thin lines across the part), the change is made
    // again so that it goes a bit further past the faces beside it.
    auto cleanest = [](const Manifold& part, faces::Change& c, const std::function<bool(faces::Fit fit, faces::Change& next)>& make) {
        Manifold best = c.on(part);
        if (best.IsEmpty() || best.Volume() < 1e-6 * part.Volume()) return Manifold();  // (nothing but a film left)
        int least = faces::films(best);
        if (least) least -= std::min(least, faces::films(part));
        // (further than a rounded number needs: the walls of a loft or a sweep are not quite where their planes say. The part
        // must stay the same size then: what is further past those faces is inside it, or in the air.)
        const double size = best.Volume();
        for (const faces::Fit fit : {faces::Fit(1e-3), faces::Fit(1e-3, true), faces::Fit(1e-3, false, true), faces::Fit(4e-3), faces::Fit(0.02), faces::Fit(0.08), faces::Fit(0.3)}) {
            faces::Change next;
            if (!least) break;
            if (!make(fit, next)) continue;
            const Manifold after = next.on(part);
            if ((fit.hair > 0.01 || fit.sink) && std::fabs(after.Volume() - size) > 1e-3 * std::fabs(size - part.Volume()) + 1e-4) continue;
            if (const int left = faces::films(after); left < least) { least = left; best = after; c = next; }
        }
        // A wall that bends on its way up, like the corner of a loft, can still stand a hundredth of a millimetre clear of what
        // was added beside it. Such a crack is filled.
        if (least && !c.add.IsEmpty()) {
            std::vector<Manifold> cracks;
            const Manifold room = c.add.Hull();
            for (const Manifold& gap : (room - best).Decompose()) {
                if (gap.Volume() <= 0 || 2 * gap.Volume() > 0.05 * gap.SurfaceArea() || gap.Volume() > 0.02 * c.add.Volume()) continue;
                // (a bit into both sides of it, or the filling itself leaves a film there)
                const manifold::MeshGL64 g = gap.GetMeshGL64();
                const auto corner = [&](size_t k) { const double* p = &g.vertProperties[g.triVerts[k] * g.numProp]; return manifold::vec3(p[0], p[1], p[2]); };
                manifold::vec3 across(0, 0, 0);
                for (size_t t = 0; t < g.NumTri(); t++)
                    if (const manifold::vec3 n = linalg::cross(corner(3 * t + 1) - corner(3 * t), corner(3 * t + 2) - corner(3 * t)); linalg::length(n) > linalg::length(across)) across = n;
                if (linalg::length(across) < 1e-9) continue;
                across = across / linalg::length(across) * 0.03;
                cracks.push_back((gap.Translate(across) + gap.Translate(-across)).Hull() ^ room);
            }
            if (!cracks.empty()) {
                cracks.push_back(c.add);
                const Manifold more = Manifold::BatchBoolean(cracks, manifold::OpType::Add), after = part + more;
                if (faces::films(after) < least && after.Volume() - best.Volume() < 0.02 * c.add.Volume()) { best = after; c.add = more; }
            }
        }
        return best;
    };
    // A face pushed in exactly as far as the other side of a wall leaves thin lines there, and roundings on both sides of that wall
    // run out into next to nothing beside it. Then it goes a little further: as little as does the job.
    auto wellThrough = [](const Manifold& part, const Manifold& after, faces::Change& c, const faces::Mesh& mesh, const std::vector<char>& picked, double distance,
                          const std::function<bool(double by, double hair, faces::Change& next)>& make) {
        Manifold best = after;
        if (after.IsEmpty() || !faces::through(mesh, picked, distance)) return best;
        const int before = faces::films(part);
        int least = faces::films(best);
        for (const double more : {0.003, 0.02, 0.06, 0.12}) for (const double hair : {faces::kHair, 0.02, 0.08}) {
            faces::Change next;
            if (least <= before) break;
            if (!make(distance - more, hair, next)) continue;
            const Manifold thinner = next.on(part);
            if (const int left = faces::films(thinner); !thinner.IsEmpty() && left < least) { least = left; best = thinner; c = next; }
        }
        return best;
    };
    // What a step makes of these faces is still the same faces: moved out by `by`, or leaning up to `lean` degrees more.
    auto standsFor = [](const std::vector<EdgeRef>& picks, size_t from, float by, float lean) {
        std::vector<refs::Stand> out;
        for (size_t k = from; k < picks.size(); k++)
            if (!picks[k].names.empty() && refs::precise(picks[k].names[0].first))
                out.push_back({picks[k].names[0].first, v3(picks[k].n1), Vector3DotProduct(picks[k].a, picks[k].n1) + by, lean});
        return out;
    };
    // Press pull right after a rounding that is beside the face: the face moves as if the edges were still sharp, and they are rounded
    // after that. The result is the part as it would be if it had been that size when it was rounded. False: not here, or not possible.
    auto pullUnderRounding = [&](size_t i, int body, const faces::Mesh& mesh, const std::vector<char>& picked) {
        const Feature& f = doc.features[i];
        const auto last = stage.rounded.find(body);
        if (last == stage.rounded.end() || last->second.after != bodies[body].mark) return false;
        const BuildStage::Rounded was = last->second;
        const Feature* rounding = doc.find(was.step);
        if (!rounding) return false;
        const std::vector<int> owner = track.owners(body, bodies[body].m.GetMeshGL());
        bool beside = false;
        for (size_t t = 0; t < picked.size() && !beside; t++)
            for (int o : mesh.beside[t]) beside = beside || (picked[t] && o >= 0 && !picked[o] && o < (int)owner.size() && owner[o] == was.step);
        if (!beside) return false;

        const refs::Tracker::State now = track.state();
        track.restore(*was.makers);
        const auto pulled = [&] {
            BodySolid sharp = was.sharp;
            sharp.settle();
            const refs::Tracker::Bodies mine = {{body, &sharp.m}};
            const std::vector<int> whole = track.wholeFaces(body, sharp);
            const faces::Mesh all = faces::meshOf(sharp, whole);
            std::set<int> take;
            for (const EdgeRef& e : r.picks[f.id]) {
                refs::FaceHit hit;
                if (e.names.empty() || !track.findFace(e, mine, hit)) return false;
                take.insert(whole[hit.tri]);
            }
            std::vector<char> on(all.tris.size());
            for (size_t t = 0; t < on.size() && t < whole.size(); t++) on[t] = take.count(whole[t]) > 0;
            faces::Change c;
            std::string error;
            auto move = [&](faces::Fit fit, faces::Change& next) {
                std::string bad;
                if (fit.hair == faces::kHair && faces::slice(sharp, all, on, f.distance, next)) return true;
                if (faces::carry(all, on, std::vector<char>(on.size()), f.distance, fit, next)) return true;
                next = faces::offset(all, on, f.distance, fit, bad);
                return bad.empty();
            };
            if (!move(faces::kHair, c)) return false;
            BodySolid next = cleanest(sharp, c, move);
            if (next.empty()) return false;
            const std::vector<refs::Stand> moved = standsFor(r.picks[f.id], 0, f.distance, 0);
            track.add(body, f.id, c.add, moved);
            track.add(body, f.id, c.cut, moved);
            const auto makers = std::make_shared<const refs::Tracker::State>(track.state());
            const Vector3 way = r.picks[f.id][0].n1;
            // (the rounded floor of a pocket: `carry` takes that along without a hair of a step in the walls)
            for (const EdgeRef& e : was.edges) if (e.concave && std::max(Vector3DotProduct(e.n1, way), Vector3DotProduct(e.n2, way)) > 0.999f) return false;
            const refs::EdgeResult edges = track.followEdges(was.edges, way, f.distance, body, next);
            if (!edges.lost.empty() || edges.found.empty()) return false;
            const float size = std::max(0.01f, rounding->edgeSize), size2 = rounding->edgeTwo ? std::max(0.01f, rounding->edgeSize2) : -1;
            if (std::max(size, size2) > track.roomFor(edges.found, rounding->edgeChamfer, body, next) * 1.0005f + 1e-3f) return false;
            const std::vector<Manifold> pieces = edgeRoundings(edges.found, size, rounding->edgeChamfer, next, error, size2, rounding->holeFlip);
            if (!error.empty()) return false;
            Manifold out = next;
            if (!pieces[1].IsEmpty()) { out = out + pieces[1]; track.add(body, was.step, pieces[1]); }
            if (!pieces[0].IsEmpty()) { out = out - pieces[0]; track.add(body, was.step, pieces[0]); }
            if (out.IsEmpty()) return false;
            bodies[body] = out;
            made.erase(body);
            stage.rounded[body] = {bodies[body].mark, next, makers, was.step, edges.found};
            return true;
        }();
        if (!pulled) track.restore(now);
        else r.jointFaces[f.id] = {r.picks[f.id][0].a, r.picks[f.id][0].a};
        return pulled;
    };
    // Where an extrude starts and ends, when that is more than a distance from its sketch. Trims it afterwards if it ends at
    // a face that leans or curves.
    struct Reach { bool set = false, trim = false, curved = false; float start = 0, end = 0; Vector3 at{0, 0, 0}, n{0, 0, 0}; int body = 0; };
    auto reachOf = [&](size_t i, const SketchPlane& p, std::string& error) {
        const Feature& f = doc.features[i];
        Reach out;
        if (!f.extent && !f.twoSides && f.startOffset == 0) return out;
        out.set = true;
        const float way = f.distance < 0 ? -1.0f : 1.0f;
        out.start = out.end = f.startOffset;
        double lo = 1e30, hi = -1e30;  // how far the part goes along the sketch's normal
        const refs::Tracker::Bodies all = f.extent ? allBodies() : refs::Tracker::Bodies{};
        for (auto& [id, b] : all) {
            if (f.extent == 1 && f.body != 0 && id != std::max(1, f.body)) continue;
            const manifold::Box box = b->BoundingBox();
            double a = -Vector3DotProduct(p.origin, p.n), c = a;
            const float n[3] = {p.n.x, p.n.y, p.n.z};
            for (int k = 0; k < 3; k++) { a += std::min(n[k] * box.min[k], n[k] * box.max[k]); c += std::max(n[k] * box.min[k], n[k] * box.max[k]); }
            lo = std::min(lo, a);
            hi = std::max(hi, c);
        }
        const float past = f.cut ? 1.0f : 0.0f;  // a cut goes on a little, to be sure that it is through
        if (f.extent == 0) {
            out.end += f.distance;
            if (f.symmetric) out.start -= f.distance;
            else if (f.twoSides) out.start -= way * f.distance2;
        } else if (f.extent == 1) {
            if (lo > hi) { error = "There is no part to go through yet"; return out; }
            const float up = (float)hi + past, down = (float)lo - past;
            out.end = way > 0 ? up : down;
            if (f.twoSides || f.symmetric) out.start = way > 0 ? std::min(down, out.start) : std::max(up, out.start);
            if ((out.end - f.startOffset) * way < 1e-3f + past) { error = "Nothing of the part lies that way. Flip the direction"; return out; }
        } else {
            if (f.edges.empty()) { error = "Click the face where it should end"; return out; }
            EdgeRef e = f.edges[0];
            refs::FaceHit hit;
            if (e.names.empty()) track.nameFace(e, e.a, e.n1, all, false);
            if (!track.findFace(e, all, hit)) {
                const std::string text = "The face where it ends is gone (" + track.reason(e) + "). ";
                r.lostEdges[f.id] = {e};
                out.end = Vector3DotProduct(Vector3Subtract(e.a, p.origin), p.n);
                if (std::fabs(Vector3DotProduct(e.n1, p.n)) < 0.99999f || std::fabs(out.end - out.start) < 1e-3f) { error = text + "Edit it and click another"; return out; }
                warn(i, text + "It ends where the face last was: edit it and click another");
                if (f.twoSides) out.start -= (out.end > out.start ? 1.0f : -1.0f) * f.distance2;
                return out;
            }
            e.a = e.b = hit.centre;
            e.n1 = hit.normal;
            r.picks[f.id] = {e};
            out.n = hit.normal;
            out.at = Vector3Scale(hit.normal, hit.offset);
            out.body = hit.body;
            for (auto& [id, b] : all) {
                if (id != hit.body) continue;
                const std::vector<int> whole = track.wholeFaces(id, *b);
                out.curved = faceBends(*b, whole, whole[hit.tri], hit);
            }
            if (!out.curved && std::fabs(Vector3DotProduct(hit.normal, p.n)) > 0.99999f) {
                out.end = Vector3DotProduct(Vector3Subtract(hit.centre, p.origin), p.n);
                if (std::fabs(out.end - out.start) < 1e-3f) { error = "It starts on that face already. Click another"; return out; }
            } else {
                if (f.taper != 0 || f.twist != 0 || f.endScale != 100 || f.endEdge || f.shell || f.wrapRadius > 0) {
                    error = "Taper, twist, end size, end edges and hollow need a flat face that lies like the sketch";
                    return out;
                }
                if (out.curved && f.cut) { error = "A cut can only go to a flat face"; return out; }
                if (!out.curved && std::fabs(Vector3DotProduct(hit.normal, p.n)) < 0.02f) { error = "That face runs along the extrude, so it never gets there. Click another"; return out; }
                // which way the face is: seen from the start of the sketch's drawing
                Vector3 from = Vector3Add(p.origin, Vector3Scale(p.n, f.startOffset));
                Polygon2 outer;
                std::vector<Polygon2> holes;
                if (const Feature* sk = doc.find(f.sketchId); sk && featureRegion(*sk, f, outer, holes) && !outer.empty()) {
                    Vector2 mid{0, 0};
                    for (Vector2 q : outer) mid = Vector2Add(mid, Vector2Scale(q, 1.0f / outer.size()));
                    from = p.to3D(mid, f.startOffset);
                }
                const float side = out.curved ? Vector3DotProduct(Vector3Subtract(hit.centre, from), p.n)
                                              : Vector3DotProduct(Vector3Subtract(out.at, from), hit.normal) * Vector3DotProduct(hit.normal, p.n);
                const float far = 2 * (float)std::max(std::fabs(hi - out.start), std::fabs(lo - out.start)) + 10;
                out.end = out.start + (side < 0 ? -far : far);
                out.trim = true;
            }
            if (f.twoSides) out.start -= (out.end > out.start ? 1.0f : -1.0f) * f.distance2;
        }
        return out;
    };
    // The middle of what is drawn in a sketch, on the face it lies on.
    auto middleOf = [](const Feature& sk) {
        const Vector3 back = Vector3Scale(sk.plane.n, -sk.planeOffset);
        Vector2 lo = {1e30f, 1e30f}, hi = {-1e30f, -1e30f};
        for (const Shape& s : sk.shapes)
            for (Vector2 p : shapeOutline(s)) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); }
        return Vector3Add(lo.x <= hi.x ? sk.plane.to3D(Vector2Scale(Vector2Add(lo, hi), 0.5f)) : sk.plane.origin, back);
    };
    auto anyBody = [&]() {
        for (auto& [id, b] : bodies)
            if (!blank(id)) return true;
        return false;
    };
    // These bodies all move by m, after some of them were joined to each other: the joints between them, and the
    // hinges to be opened at the end, go along.
    auto carryJoints = [&](size_t before, const std::set<int>& moving, const mat3x4& m) {
        std::set<int> all;
        for (int b : moving)
            for (int k : doc.together(b, (int)before)) all.insert(k);
        Matrix rm = rayMatrix(m);
        for (size_t k = 0; k < before; k++) {
            const Feature& j = doc.features[k];
            if (j.type != FeatureType::Joint || !r.jointFaces.count(j.id) || !all.count(std::max(1, j.body)) || !all.count(j.sourceId)) continue;
            auto was = stage.jointCarried.find(j.id);
            stage.jointCarried[j.id] = was == stage.jointCarried.end() ? rm : MatrixMultiply(was->second, rm);
        }
        for (auto& [joint, b, swing] : swings)
            if (auto p = jointParent.find(b); all.count(b) && p != jointParent.end() && all.count(p->second)) swing = refs::compose(refs::compose(m, swing), refs::inverse(m));
    };
    // The shapes of sketch `i` that are tied to edges of the part go to where those are now, and take along what is tied to them.
    auto followEdges = [&](size_t i) {
        Feature& sk = doc.features[i];
        bool any = false, moved = false;
        for (const Shape& s : sk.shapes) any = any || !s.link.empty();
        if (!any) return;
        const refs::Tracker::Bodies bodiesNow = allBodies();
        // What is tied to where the sketch plane cuts through the part is looked for on the part cut off there.
        std::map<int, Manifold> halves;
        refs::Tracker::Bodies cutOff;
        auto sliced = [&]() -> const refs::Tracker::Bodies& {
            if (cutOff.empty())
                for (const auto& [id, solid] : bodiesNow) {
                    const int to = -1000 - id;
                    Manifold half = below(*solid, sk.plane);
                    if (half.IsEmpty()) continue;
                    track.slice(id, to, half);
                    cutOff.push_back({to, &(halves[to] = half)});
                }
            return cutOff;
        };
        std::vector<EdgeRef> lost;
        int lines = 0;  // of other sketches that are gone
        auto to = [&](Vector2& p, Vector2 q) { moved = moved || Vector2Distance(p, q) > 1e-5f; p = q; };
        for (Shape& s : sk.shapes) {
            if (s.link.empty()) continue;
            if (const int source = s.link[0].sketch; source >= 0) {  // a line of an earlier sketch
                const int at = doc.indexOf(source);
                if (at < 0 || at >= (int)i || !followSketch(doc.features[at], sk, s, moved)) lines++;
                continue;
            }
            const refs::Tracker::Bodies& among = s.section ? sliced() : bodiesNow;
            std::vector<EdgeRef> now(s.link.size());
            std::vector<std::pair<Vector3, Vector3>> curve;
            std::vector<PartEdge> arcs(s.link.size());  // the round sides of an outline
            const bool outline = s.type == ShapeType::Polyline && s.closed;
            bool found = true;
            for (size_t k = 0; k < s.link.size() && found; k++) {
                found = track.findEdge(s.link[k], among, now[k], curve);
                if (!found) { lost.push_back(s.link[k]); continue; }
                s.link[k].a = now[k].a; s.link[k].b = now[k].b; s.link[k].n1 = now[k].n1; s.link[k].n2 = now[k].n2;
                if (outline && k < s.bulges.size() && std::fabs(s.bulges[k]) > 1e-5f) {
                    found = arcOf(curve, {now[k].a, now[k].b}, sk.plane.n, arcs[k]);
                    if (!found) lost.push_back(s.link[k]);
                }
            }
            if (!found) continue;
            if (s.type == ShapeType::Circle) {
                struct { Vector3 centre; float radius; } c{};
                if (!circleIn(curve, {now[0].a, now[0].b}, sk.plane.n, c.centre, c.radius)) { lost.push_back(s.link[0]); continue; }
                to(s.pos, sk.plane.to2D(c.centre));
                moved = moved || std::fabs(s.diameter - 2 * c.radius) > 1e-5f;
                s.diameter = 2 * c.radius;
            } else if (s.type == ShapeType::Polyline && !s.closed && s.pts.size() == 2) {
                PartEdge arc;
                if (s.bulges.size() && std::fabs(s.bulges[0]) > 1e-5f) {
                    if (!arcOf(curve, {now[0].a, now[0].b}, sk.plane.n, arc)) { lost.push_back(s.link[0]); continue; }
                    to(s.pts[0], sk.plane.to2D(arc.from));
                    to(s.pts[1], sk.plane.to2D(arc.to));
                    const float bulge = std::tan(arc.turn / 4);
                    moved = moved || std::fabs(bulge - s.bulges[0]) > 1e-6f;
                    s.bulges[0] = bulge;
                    s.arcPieces = {arc.pieces};
                    continue;
                }
                to(s.pts[0], sk.plane.to2D(now[0].a));
                to(s.pts[1], sk.plane.to2D(now[0].b));
            } else if (s.type == ShapeType::Polyline && s.closed && s.pts.size() == now.size()) {
                for (size_t k = 0; k < now.size(); k++) {  // each corner is where two sides meet
                    const size_t was = (k + now.size() - 1) % now.size();
                    if (arcs[k].arc || arcs[was].arc) {  // an arc says where its own ends are
                        const bool mine = arcs[k].arc;
                        const PartEdge& c = arcs[mine ? k : was];
                        const bool with = s.bulges[mine ? k : was] > 0;
                        to(s.pts[k], sk.plane.to2D(mine == with ? c.from : c.to));
                        continue;
                    }
                    const EdgeRef &e = now[k], &o = now[was];
                    Vector2 a = sk.plane.to2D(e.a), d = Vector2Subtract(sk.plane.to2D(e.b), a), b = sk.plane.to2D(o.a), c = Vector2Subtract(sk.plane.to2D(o.b), b);
                    float cross = d.x * c.y - d.y * c.x;
                    if (std::fabs(cross) < 1e-5f * Vector2Length(d) * Vector2Length(c)) continue;
                    float t = ((b.x - a.x) * c.y - (b.y - a.y) * c.x) / cross;
                    to(s.pts[k], Vector2Add(a, Vector2Scale(d, t)));
                }
                s.arcPieces.assign(now.size(), 0);
                for (size_t k = 0; k < now.size(); k++)
                    if (arcs[k].arc) {
                        s.arcPieces[k] = arcs[k].pieces;
                        const float bulge = std::tan(arcs[k].turn / 4) * (s.bulges[k] > 0 ? 1 : -1);
                        moved = moved || std::fabs(bulge - s.bulges[k]) > 1e-6f;
                        s.bulges[k] = bulge;
                    }
            }
        }
        for (const auto& [id, half] : halves) track.drop(id);
        bool holds = true;
        if (moved) {
            if (!sk.dims.empty()) applySketchDims(sk);
            holds = solveSketchRules(sk);
            measureDriven(sk);
        }
        r.sketches[sk.id] = {sk.shapes, sk.rules};
        if (!lost.empty()) {
            if (r.errors[i].empty()) warn(i, "An edge of the part it was drawn on is gone (" + track.reason(lost[0]) + "). What was tied to it stays where it was");
            r.lostEdges[sk.id] = lost;
        } else if (lines && r.errors[i].empty()) {
            warn(i, std::string(lines > 1 ? "Lines" : "A line") + " of an earlier sketch that this one follows " + (lines > 1 ? "are" : "is") + " gone. What was tied to it stays where it was");
        } else if (!holds && r.errors[i].empty()) {
            warn(i, "The part changed so much that the constraints in this sketch can't all be met");
        }
    };
    // A sheet is made with all its flanges and hems at once, so one that is folded later in the timeline takes away the edge
    // that an earlier step was measured from. Where that edge was on the sheet as it is at step i:
    auto beforeBends = [&](size_t i, const EdgeRef& pick) {
        refs::EdgeResult hit;
        for (const auto& [id, place] : stage.sheets) {
            sheet::Layout L;
            std::string err;
            if (!sheet::layout(doc, id, L, err, -1, (int)i)) continue;
            const Manifold m = sheet::solid(L, place.flat);
            if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) continue;
            refs::Tracker then(doc);
            then.add(place.body, id, m);
            then.move(place.body, place.pose);
            hit = then.findEdges({pick}, place.body, m.Transform(place.pose));
            if (!hit.found.empty()) break;
        }
        return hit;
    };
    auto moveSheet = [&](int body, const mat3x4& m) {  // everything that has to know that a body went somewhere else
        track.move(body, m);
        for (auto& [id, place] : stage.sheets) if (place.body == body) place.pose = refs::compose(m, place.pose);
    };
    auto moveBy = [&](const BodySolid& b, const mat3x4& m) { return cache.make(SolidKey("move").add(b).add(m), b.m.Transform(m), {&b}); };
    auto keepStage = [&](size_t done) {
        stage.makers = track.state();
        run.stages[done] = stage;
        stage.makers = {};
    };
    const size_t apart = std::max<size_t>(1, (count + 7) / 8);
    // A component or rigid group that was made after step i: from here on its bodies keep the places they had to each other
    // then, also when a joint that put one of them there was changed since.
    auto holdTogether = [&](size_t i) {
        auto hold = [&](const std::vector<int>& members, const std::vector<std::pair<int, float>>& then) {
            const int end = (int)i + 1, before = (int)i;
            r.jointCarried = stage.jointCarried;
            Matrix lead = MatrixIdentity();
            int leader = -1;
            for (int k = 0; k < end; k++) {  // the last joint to something outside decides where all of it is
                const Feature& j = doc.features[k];
                if (j.type != FeatureType::Joint || j.suppressed || j.closes || !r.errors[k].empty()) continue;
                if (std::find(members.begin(), members.end(), std::max(1, j.body)) != members.end() && !doc.sameUnit(j.body, j.sourceId, end)) leader = std::max(1, j.body);
            }
            if (leader >= 0) lead = MatrixInvert(poseThen(doc, r, leader, then, end, before));
            std::vector<std::pair<std::set<int>, mat3x4>> moves;
            std::set<int> done;
            for (int b : members) {
                if (done.count(b) || b == leader) continue;
                const Matrix by = MatrixMultiply(poseThen(doc, r, b, then, end, before), lead);
                std::set<int> riders;
                for (int k : doc.together(b, before)) { riders.insert(k); done.insert(k); }
                float off = 0;
                const float16 now = MatrixToFloatV(by), still = MatrixToFloatV(MatrixIdentity());
                for (int k = 0; k < 16; k++) off = std::max(off, std::fabs(now.v[k] - still.v[k]));
                if (off < 2e-5f || riders.count(leader)) continue;
                for (bool more = true; more;) {  // what sits on it, and isn't in the group itself
                    more = false;
                    for (auto& [child, parent] : jointParent)
                        if (riders.count(parent) && !riders.count(child) && std::find(members.begin(), members.end(), child) == members.end())
                            for (int k : doc.together(child, before)) more = riders.insert(k).second || more;
                }
                moves.push_back({riders, fromRay(by)});
            }
            if (!moves.empty()) settled();
            for (auto& [riders, by] : moves) {
                carryJoints(i + 1, riders, by);
                for (int b : riders)
                    if (auto at = bodies.find(b); at != bodies.end()) { at->second = moveBy(at->second, by); moveSheet(b, by); }
            }
        };
        for (const Component& c : doc.components) if (c.after && doc.heldFrom(c.after) == (int)i + 1) hold(doc.inside(c), c.then);
        for (const RigidGroup& g : doc.rigidGroups) if (g.after && !g.off && doc.heldFrom(g.after) == (int)i + 1) hold(g.bodies, g.then);
    };
    for (size_t i = start; i < count; i++) {
        if (i > start) holdTogether(i - 1);
        if (memory && (i == change || i % apart == 0 || i + 3 > count) && !run.stages.count(i)) keepStage(i);
        if (memory && i == change && i > 0) {  // most likely changed again soon: have the bodies before it ready
            settleBodies();
            // From here on it is this body and what comes after it. But with very many steps after it, putting them all together
            // with the plain body at the start again is quicker: this one has thousands of thin triangles by now.
            if (count - i < 120 || (count - i) * 4 < count) settled();
            keepStage(i);
        }
        g_step = (int)i;
        const Feature& f = doc.features[i];
        if (f.suppressed) continue;  // switched off in the timeline
        if (farTooLarge(f)) { r.errors[i] = "A number here is far too large (more than 10 km). Make it smaller"; continue; }
        if (const Feature* on = f.type != FeatureType::Sketch && f.sketchId >= 0 ? doc.find(f.sketchId) : nullptr; on && farTooLarge(*on)) { r.errors[i] = "Its sketch, " + on->name + ", has a number that is far too large"; continue; }
        switch (f.type) {
        case FeatureType::Sketch: case FeatureType::Extrude: case FeatureType::Revolve: case FeatureType::Loft: case FeatureType::Sweep:
        case FeatureType::Hole: case FeatureType::Coil: case FeatureType::Rib: case FeatureType::Import: case FeatureType::Construct: break;
        case FeatureType::Pattern: case FeatureType::Mirror: if (f.sourceId != 0) break; [[fallthrough]];
        default: settled();  // it works on the body itself, or moves it
        }
        if (f.type == FeatureType::Construct) {
            refs::Tracker::Bodies on;
            if (con::picksPart(f)) on = allBodies();
            ConGeom g;
            std::vector<EdgeRef> picks, lost;
            if (con::resolve(doc, f, r.construct, track, on, g, picks, lost, r.errors[i])) {
                r.construct[f.id] = g;
                if (con::picksPart(f)) r.picks[f.id] = picks;
            } else if (!lost.empty()) {
                r.lostEdges[f.id] = lost;
            }
            continue;
        }
        const std::string noCon = placeCon(i);
        if (!noCon.empty() && f.type != FeatureType::Sketch) { r.errors[i] = noCon; continue; }
        if (f.type == FeatureType::Sketch) {
            auto place = [&] {  // where it lies
                if (f.conId >= 0) {  // on a construction plane
                    if (!noCon.empty()) { warn(i, noCon + ". The sketch stays where it was"); return; }
                    Feature& sk = doc.features[i];
                    SketchPlane p = sk.con;
                    if (f.planeName == kRoundPlane) p = con::againstRound(r.construct[f.conId].centre, p.n, r.construct[f.conId].around);
                    tiltPlane(p, sk.planeTilt);
                    p.origin = Vector3Add(p.origin, Vector3Scale(p.n, sk.planeOffset));
                    float off = Vector3Distance(p.origin, sk.plane.origin) + 100 * (Vector3Distance(p.u, sk.plane.u) + Vector3Distance(p.n, sk.plane.n));
                    if (off > 1e-5f) { sk.plane = p; r.sketchPlanes[sk.id] = p; }
                    return;
                }
                // A sketch on a flat face that isn't an extrude end follows that face when it moves
                // (for example a side face of a box that got wider): slide the sketch along its normal.
                if (f.planeName != "Face" || f.planeTilt != 0) return;  // a tilted sketch no longer lies on its face
                Feature& sk = doc.features[i];
                auto settle = [&](const refs::FaceHit& face) {  // the sketch lies as well on its face as decimals can say: is that exact?
                    const manifold::vec3 n = v3(sk.plane.n);
                    const double at = linalg::dot(manifold::vec3(v3(sk.plane.origin)), n) - sk.planeOffset;
                    double off = 0;
                    if (sk.planeOffset == 0 && bodies.count(face.body)) {  // (the part's own corners: a face's have been rounded off already)
                        const manifold::MeshGL64 mesh = bodies[face.body].m.GetMeshGL64();
                        for (size_t v = 0; v + 2 < mesh.vertProperties.size(); v += mesh.numProp) {
                            const double d = std::fabs(mesh.vertProperties[v] * n.x + mesh.vertProperties[v + 1] * n.y + mesh.vertProperties[v + 2] * n.z - at);
                            if (d < 1e-4) off = std::max(off, d);
                        }
                    }
                    sk.grip = off > 1e-9;
                    if (sk.grip) r.grip.insert(sk.id);
                };
                if (f.attachFeature >= 0) {  // on the end of an extrude, which may itself have moved in this build
                    const Feature* on = doc.find(f.attachFeature);
                    if (on && !on->suppressed && !on->extent) {
                        const Vector3 was = sk.plane.origin;
                        attachPlane(doc, sk);
                        // a step after that extrude can have moved the end on (Press pull, Move...): the face itself knows
                        refs::FaceHit hit;
                        EdgeRef pick = sk.edges.empty() ? EdgeRef{sk.plane.origin, sk.plane.origin, sk.plane.n, {}, false} : sk.edges[0];
                        if (pick.names.empty()) track.nameFace(pick, sk.edges.empty() ? middleOf(sk) : pick.a, sk.plane.n, allBodies(), sk.edges.empty());
                        if (!pick.names.empty() && pick.names[0].first.feature != on->id && (sk.edges.empty() || sk.edges[0].names.empty())) pick.names.clear();
                        if (!pick.names.empty() && refs::precise(pick.names[0].first) && track.findFace(pick, allBodies(), hit) && Vector3DotProduct(hit.normal, sk.plane.n) > 0.99999f) {
                            sk.plane.origin = Vector3Add(sk.plane.origin, Vector3Scale(sk.plane.n, hit.offset + sk.planeOffset - Vector3DotProduct(sk.plane.origin, sk.plane.n)));
                            pick.a = pick.b = hit.centre;
                            pick.n1 = hit.normal;
                            r.picks[sk.id] = {pick};
                            settle(hit);
                        }
                        if (Vector3Distance(was, sk.plane.origin) > 1e-6f) r.sketchPlanes[sk.id] = sk.plane;
                        return;
                    }
                }
                Vector3 n = Vector3Normalize(sk.plane.n);
                Vector3 onFace = Vector3Subtract(sk.plane.origin, Vector3Scale(n, sk.planeOffset));
                auto moved = [&] { r.sketchPlanes[sk.id] = sk.plane; };
                EdgeRef pick = sk.edges.empty() ? EdgeRef{onFace, onFace, n, {}, false} : sk.edges[0];
                refs::FaceHit hit;
                if (!pick.names.empty()) {
                    if (!track.findFace(pick, allBodies(), hit)) {
                        warn(i, "The face it was drawn on is gone (" + track.reason(pick) + "). It stays where it was: right-click it and pick a new face");
                        r.lostEdges[sk.id] = {pick};
                        return;
                    }
                    if (Vector3DotProduct(hit.normal, n) > 0.99999f) {
                        float shift = hit.offset - Vector3DotProduct(onFace, n);
                        if (std::fabs(shift) >= 1e-5f) { sk.plane.origin = Vector3Add(sk.plane.origin, Vector3Scale(n, shift)); moved(); }
                    } else if (const std::vector<int> whole = track.wholeFaces(hit.body, bodies[hit.body]); faceBends(bodies[hit.body], whole, whole[hit.tri], hit)) {
                        // (the flat side of a turned part became a cone: which of its little sides it is on would be chance)
                        warn(i, "The face it was drawn on isn't flat any more. It stays where it was: right-click it and pick a new face");
                        r.lostEdges[sk.id] = {pick};
                        return;
                    } else {  // the face leans another way now: turn the sketch along with it
                        Quaternion q = QuaternionFromVector3ToVector3(n, hit.normal);
                        Vector3 origin = Vector3Add(hit.centre, Vector3RotateByQuaternion(Vector3Subtract(onFace, pick.a), q));
                        sk.plane.n = hit.normal;
                        sk.plane.u = Vector3Normalize(Vector3RotateByQuaternion(sk.plane.u, q));
                        sk.plane.v = Vector3CrossProduct(sk.plane.n, sk.plane.u);
                        origin = Vector3Add(origin, Vector3Scale(hit.normal, hit.offset - Vector3DotProduct(origin, hit.normal)));
                        sk.plane.origin = Vector3Add(origin, Vector3Scale(hit.normal, sk.planeOffset));
                        moved();
                    }
                    pick.a = pick.b = hit.centre;
                    pick.n1 = hit.normal;
                    r.picks[sk.id] = {pick};
                    settle(hit);
                    return;
                }
                // Not named yet: just drawn, or from an older file. It lies on its face now, or that face moved a little.
                const Vector3 over = sk.edges.empty() ? middleOf(sk) : pick.a;  // where on the plane the drawing is
                float bestScore = 0, bestOffset = 0;
                bool found = false;
                if (!track.nameFace(pick, over, n, allBodies(), true)) {
                    for (auto& [id, body] : bodies) {
                        if (body.empty()) continue;
                        Vector3 q = onFace;
                        float off = 0, score = 0;
                        if (refindFace(body, q, n, &off, &score) && (!found || score < bestScore)) {
                            found = true; bestScore = score; bestOffset = off;
                        }
                    }
                    if (!found || bestScore >= 1e6f) {  // the face isn't under the sketch any more: leave it
                        if (f.attachFeature >= 0) warn(i, "The face it was drawn on is gone. It stays where it was: right-click it and pick a new face");
                        return;
                    }
                    float shift = bestOffset - Vector3DotProduct(onFace, n);
                    sk.plane.origin = Vector3Add(sk.plane.origin, Vector3Scale(n, shift));
                    moved();
                    Vector3 there = Vector3Add(onFace, Vector3Scale(n, shift));
                    if (!track.nameFace(pick, there, n, allBodies(), true)) return;
                }
                if (track.findFace(pick, allBodies(), hit)) {
                    pick.a = pick.b = hit.centre;
                    pick.n1 = hit.normal;
                    r.picks[sk.id] = {pick};
                    settle(hit);
                }
            };
            place();
            followEdges(i);  // and the shapes in it that are tied to the part
            continue;
        }
        if (f.type == FeatureType::Combine) {
            auto t = bodies.find(std::max(1, f.body));
            auto s = bodies.find(f.sourceId);
            if (t == bodies.end() || t->second.empty()) { r.errors[i] = noBody(i, std::max(1, f.body), "The body it changes isn't there"); continue; }
            if (s == bodies.end() || s->second.empty()) { r.errors[i] = noBody(i, f.sourceId, "The tool body isn't there"); continue; }
            if (t == s) { r.errors[i] = "Pick two different bodies"; continue; }
            const BodySolid on = t->second, tool = s->second;
            made.erase(t->first);
            const SolidKey key = SolidKey("combine").add(on).add(tool).add(f.combineOp).add(f.id);
            if (f.combineOp == 3) {  // shrink-wrap round both
                const std::vector<BodySolid> wrap = cache.tools(key, 1, {&on, &tool}, [&] { return std::vector<Manifold>{Manifold::Hull({on.m, tool.m})}; });
                t->second = wrap[0];
            } else {
                t->second = cache.make(key, f.combineOp == 1 ? on.m - tool.m : f.combineOp == 2 ? on.m ^ tool.m : on.m + tool.m, {&on, &tool});
            }
            if (f.combineOp == 3) { track.drop(t->first); track.add(t->first, f.id, t->second); }
            else track.copyTo(s->first, t->first, refs::transformOf([](const Manifold& m) { return m; }));
            if (t->second.empty()) r.errors[i] = "Nothing is left of the target body";
            if (!f.keepTool) { made.erase(s->first); track.drop(s->first); bodies.erase(s); }
            continue;
        }
        if (f.type == FeatureType::FitGap) {
            const int on = std::max(1, f.body);
            auto t = bodies.find(on), s = bodies.find(f.sourceId);
            if (t == bodies.end() || t->second.empty()) { r.errors[i] = noBody(i, on, "The body that gets the room isn't there"); continue; }
            if (s == bodies.end() || s->second.empty()) { r.errors[i] = noBody(i, f.sourceId, "The part that goes in isn't there"); continue; }
            if (t == s) { r.errors[i] = "Pick two different bodies"; continue; }
            if (f.clearance < 0.01f || f.clearance > 5) { r.errors[i] = "The room must be from 0.01 to 5 mm"; continue; }
            const BodySolid from = t->second, in = s->second;
            std::string error;
            const std::vector<BodySolid> grown = cache.tools(SolidKey("room").add(from).add(in).add(f.clearance).add(f.runToEnd), 1, {&from, &in}, [&]() -> std::vector<Manifold> {
                std::vector<double> key = partKey(in.m);
                key.insert(key.end(), {(double)f.clearance, from.m.Volume(), -1});
                const bool slow = !f.runToEnd && ranOutOfTime(key);
                TimeLimit limit(f.runToEnd ? 0 : g_stepSeconds);
                Manifold m = slow ? Manifold() : print::grown(in.m, from.m.BoundingBox(), f.clearance, limit);
                if (!slow && !limit.over()) return {m};
                if (!slow) rememberSlow(key);
                r.timedOut.insert(f.id);
                error = "The part that goes in is too detailed: stopped after " + std::to_string((int)g_stepSeconds) + " s. Right-click this step in the timeline to let it run to the end";
                return {};
            });
            if (!error.empty()) { r.errors[i] = error; continue; }
            BodySolid& to = t->second;
            made.erase(on);
            to = cache.make(SolidKey("fit").add(from).add(grown[0]).add(f.id), from.m - grown[0].m, {&from, &grown[0]});
            track.add(on, f.id, grown[0]);
            if (to.empty()) { r.errors[i] = "Nothing is left of " + doc.bodyName(on); continue; }
            if (from.m.Volume() - to.m.Volume() < 1e-6 * from.m.Volume()) warn(i, "They are further apart than that already, so nothing was taken away");
            continue;
        }
        if (f.type == FeatureType::Remove) {
            bool any = false;
            for (int k : f.moveBodies) {
                auto b = bodies.find(k);
                if (b == bodies.end()) continue;
                any = any || !b->second.empty();
                made.erase(k);
                track.drop(k);
                jointParent.erase(k);
                bodies.erase(b);
            }
            if (!any) warn(i, "What it deletes is gone already. This step can be deleted");
            continue;
        }
        if (f.type == FeatureType::Joint) {
            if (f.edges.size() < 2) { r.errors[i] = "Click a face of the body to move, then the face it goes onto"; continue; }
            auto b = bodies.find(std::max(1, f.body));
            if (b == bodies.end() || b->second.empty()) { r.errors[i] = noBody(i, std::max(1, f.body), "The body to move isn't there"); continue; }
            if (doc.sameComponent(b->first, f.sourceId) && doc.sameUnit(b->first, f.sourceId, (int)i)) { r.errors[i] = "Both faces are on the same component"; continue; }
            // Find both faces again where they are now (earlier features may have resized the bodies).
            Feature g = f;
            // By name when the faces have one; otherwise by where they were (older files), and then they get a name.
            std::vector<EdgeRef> kept = {f.edges[0], f.edges[1]};
            auto target = bodies.find(f.sourceId);
            bool known = target != bodies.end() && target != b && !target->second.empty();
            int gone = -1;
            Vector3 hold[2];  // where it takes hold: the middle of the face, or a hole or corner of it
            bool held = true;  // is there a last known place for what is gone?
            for (int side = 0; side < 2 && held; side++) {
                refs::Tracker::Bodies among;
                if (side == 0) among = {{b->first, &b->second.m}};
                else if (known) among = {{target->first, &target->second.m}};
                else among = allBodies(b->first);  // older files don't say which body the second face is on: try them all
                EdgeRef& e = g.edges[side];
                refs::FaceHit hit;
                if (!e.names.empty()) {
                    if (!track.findFace(e, among, hit)) {
                        gone = side;
                        held = !among.empty() && (side == 0 || known);
                        if (!held) break;
                        kept[side] = e;  // where it last was
                        hold[side] = f.snaps[side].kind ? Vector3Add(e.a, f.snaps[side].off) : e.a;
                        continue;
                    }
                    e.a = hit.centre;
                    e.n1 = hit.normal;
                } else {
                    bool found = false;
                    Vector3 at = e.a;
                    for (auto& [id, body] : among) {
                        Vector3 q = e.a;
                        if (refindFace(*body, q, e.n1) && (!found || Vector3Distance(q, e.a) < Vector3Distance(at, e.a))) { at = q; found = true; }
                    }
                    if (!found) { gone = side; held = false; break; }
                    e.a = at;
                    track.nameFace(e, at, e.n1, among, false);
                }
                kept[side] = e;
                hold[side] = e.a;
                if (const JointSnap& s = f.snaps[side]; s.kind) {
                    Vector3 was = Vector3Normalize(f.edges[side].n1);
                    Quaternion q = Vector3DotProduct(was, e.n1) > 0.99999f ? QuaternionIdentity() : QuaternionFromVector3ToVector3(was, e.n1);
                    Vector3 want = Vector3Add(e.a, Vector3RotateByQuaternion(s.off, q));
                    if (hit.tris.empty()) track.findFace(e, among, hit);
                    float best = 1e30f;
                    for (const FacePoint& p : facePoints(hit.tris, e.n1))
                        if (float d = Vector3Distance(p.at, want); p.kind == s.kind && d < best) { best = d; hold[side] = p.at; }
                    r.snapNow[side][f.id] = Vector3Subtract(hold[side], e.a);
                }
            }
            if (gone >= 0) {
                const std::string text = std::string(gone ? "The face it sits on" : "The face of the body it moves") + " is gone (" + track.reason(g.edges[gone]) + "). ";
                r.lostEdges[f.id] = {g.edges[gone]};
                if (!held) { r.errors[i] = text + "Edit the joint and click the faces again"; continue; }
                warn(i, text + "It holds where the face last was: edit the joint and click the faces again");
            }
            r.picks[f.id] = kept;
            for (int side = 0; side < 2; side++) g.edges[side].a = hold[side];
            if (f.offX || f.offY) {
                Vector3 n, x, y;
                jointFrame(g, n, x, y);
                g.edges[1].a = Vector3Add(g.edges[1].a, Vector3Add(Vector3Scale(x, f.offX), Vector3Scale(y, f.offY)));
            }
            int targetBody = target != bodies.end() && target != b ? target->first : -1;
            // the face it sits on may have moved (or lean another way): the hinge line goes with it
            Vector3 n0 = Vector3Normalize(f.edges[1].n1), n1 = Vector3Normalize(g.edges[1].n1);
            Quaternion lean = Vector3DotProduct(n0, n1) > 0.99999f ? QuaternionIdentity() : QuaternionFromVector3ToVector3(n0, n1);
            auto along = [&](Vector3 p) { return Vector3Add(kept[1].a, Vector3RotateByQuaternion(Vector3Subtract(p, f.edges[1].a), lean)); };
            Vector3 ha = along(f.hingeA), hb = along(f.hingeB);
            bool hinge = f.motion == 3 && Vector3Distance(ha, hb) > 1e-4f;
            if (f.closes) {  // the other joints bring the two faces together (closeLoops)
                if (targetBody < 0) { r.errors[i] = noBody(i, f.sourceId, "The body it sits on isn't there"); continue; }
                r.jointFaces[f.id] = {g.edges[0].a, g.edges[1].a};
                if (hinge) r.jointHinges[f.id] = {ha, hb, false};
                continue;
            }
            // Between two parts of a rigid group it only says where this one was put: the rest of the group stays.
            const bool within = doc.sameUnit(b->first, f.sourceId, (int)i);
            auto unit = [&](int body) { return within ? doc.mates(body, (int)i) : doc.together(body, (int)i); };
            // the rest of its component, and what is jointed onto any of it, ride along (an assembly moves as a whole)
            std::set<int> riders;
            for (int k : unit(b->first)) riders.insert(k);
            for (bool more = true; more;) {
                more = false;
                for (auto& [child, parent] : jointParent)
                    if (riders.count(parent) && !riders.count(child))
                        for (int k : unit(child)) more = riders.insert(k).second || more;
            }
            if (targetBody >= 0 && riders.count(targetBody)) {
                r.errors[i] = "That would join the body onto itself (it is carried by the body it sits on)";
                continue;
            }
            r.jointFaces[f.id] = {g.edges[0].a, g.edges[1].a};
            manifold::mat3x4 m = jointTransform(g);
            if (f.asBuilt) {  // stays where it was modelled
                m = manifold::mat3x4();
                for (int q = 0; q < 3; q++)
                    for (int rr = 0; rr < 3; rr++) m[q][rr] = q == rr ? 1 : 0;
                m[3] = {0, 0, 0};
                Matrix along = MatrixIdentity();  // what it sits on was turned since: it goes along
                if (!f.ringAt.empty() && targetBody >= 0) {
                    r.jointCarried = stage.jointCarried;
                    along = MatrixInvert(poseThen(doc, r, targetBody, f.ringAt, (int)i, (int)i));
                    m = fromRay(along);
                }
                if (f.posed && f.motion && f.motion != 3) {  // ... and from there to where its values say
                    Feature was = g;
                    was.edges[1].a = hold[1];
                    was.offX = was.offY = was.tiltX = was.tiltY = was.distance = was.angle = 0;
                    dofRest(was, 0) = f.builtAt;
                    m = fromRay(MatrixMultiply(along, jointMotion(was, dofRest(f, 0), dofCount(f) > 1 ? dofRest(f, 1) : 0, dofCount(f) > 2 ? dofRest(f, 2) : 0)));
                }
            }
            BodySolid placedBody = moveBy(b->second, m);
            if (hinge) {
                placedBody.settle();
                // open the way that lifts the body off the face: turning a little about a->b must move
                // the body's middle along the face normal
                manifold::Box box = placedBody.m.BoundingBox();
                Vector3 mid = {(float)(box.min.x + box.max.x) / 2, (float)(box.min.y + box.max.y) / 2, (float)(box.min.z + box.max.z) / 2};
                Vector3 u = Vector3Normalize(Vector3Subtract(hb, ha));
                bool flip = Vector3DotProduct(Vector3CrossProduct(u, Vector3Subtract(mid, ha)), g.edges[1].n1) < 0;
                r.jointHinges[f.id] = {ha, hb, flip};
                // Opened hinges are swung at the very end, so later joints and features work on the
                // closed assembly (a knob jointed onto a lid stays put on the lid however far it opens).
                if (std::fabs(f.hingeAngle) > 1e-6f) swings.push_back({f.id, b->first, turnAbout(flip ? hb : ha, flip ? Vector3Negate(u) : u, f.hingeAngle)});
            }
            carryJoints(i, riders, m);
            b->second = placedBody;
            moveSheet(b->first, m);
            for (int rider : riders) {
                auto rb = bodies.find(rider);
                if (rb == bodies.end() || rider == b->first) continue;
                rb->second = moveBy(rb->second, m);
                moveSheet(rider, m);
            }
            for (int k : unit(b->first)) jointParent.erase(k);
            if (targetBody >= 0) jointParent[b->first] = targetBody;
            continue;
        }
        const int partId = std::max(1, f.body);
        BodySolid& part = bodies[partId];
        if (f.type == FeatureType::Import) {
            ImportedMesh made;  // a lithophane is made from its picture every time, and so is a mesh with fewer triangles
            const bool fewer = f.canvasData.empty() && f.meshReduce > 0 && f.meshSurfaces.empty() && f.parts.empty();
            const std::vector<float>& verts = f.canvasData.empty() && !fewer ? f.meshVerts.get() : made.verts;
            const std::vector<uint32_t>& triIdx = f.canvasData.empty() && !fewer ? f.meshTris.get() : made.tris;
            if (f.canvasData.empty() && f.meshTris.empty()) { r.errors[i] = "The mesh is empty"; continue; }
            float s = f.scale > 0 && f.canvasData.empty() ? f.scale : 1;
            const double turn = std::fmod(f.angle, 360.0);
            const bool marked = !f.meshSurfaces.empty() && f.canvasData.empty() && f.meshFaces.size() == triIdx.size() / 3;
            // The triangles from `first` to `end` as a solid in its place, or an empty one with the reason in the errors
            auto solidOf = [&](size_t first, size_t end) {
                manifold::MeshGL mg;
                mg.numProp = 3;
                uint32_t lo = UINT32_MAX, hi = 0;  // only the corners these use
                for (size_t k = first; k < end; k++) { lo = std::min(lo, triIdx[k]); hi = std::max(hi, triIdx[k]); }
                for (size_t k = 3 * (size_t)lo; k + 2 < verts.size() && k <= 3 * (size_t)hi; k += 3) {  // files are Z-up, our world is Y-up
                    mg.vertProperties.push_back(verts[k] * s);
                    mg.vertProperties.push_back(verts[k + 2] * s);
                    mg.vertProperties.push_back(-verts[k + 1] * s);
                }
                for (size_t k = first; k < end; k++) mg.triVerts.push_back(triIdx[k] - lo);
                if (marked) {
                    // Remember which surface each triangle is on through everything that is done to the body (stepBodies).
                    for (size_t k = first / 3; k < end / 3; k++) mg.faceID.push_back(std::min(f.meshFaces.get()[k], kNoSurface));
                    mg.runOriginalID = {Manifold::ReserveIDs(1)};
                    mg.runIndex = {0, (uint32_t)(end - first)};
                }
                Manifold m(mg);
                if (m.Status() != Manifold::Error::NoError) {
                    mg.Merge();  // corners that are only nearly the same
                    m = Manifold(mg);
                }
                if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) {
                    r.errors[i] = "The mesh is not a closed solid (it has holes or loose edges), so it can't become a body. Import the file again: this program now repairs such files when it opens them.";
                    return Manifold();
                }
                if (m.Volume() < 0) {  // triangles wound inside out: turn them round
                    for (size_t k = 0; k + 2 < mg.triVerts.size(); k += 3) std::swap(mg.triVerts[k + 1], mg.triVerts[k + 2]);
                    m = Manifold(mg);
                }
                if (f.meshPlace && f.parts.empty()) {
                    auto box = m.BoundingBox();
                    m = m.Translate({-(box.min.x + box.max.x) / 2, -box.min.y, -(box.min.z + box.max.z) / 2});
                }
                if (std::fabs(turn) > 1e-9) m = m.Rotate(f.moveAxis == 0 ? turn : 0, f.moveAxis == 1 ? turn : 0, f.moveAxis == 2 ? turn : 0);
                if (f.move.x || f.move.y || f.move.z) m = m.Translate({f.move.x, f.move.y, f.move.z});
                return m;
            };
            // The same, or the one that is there from an earlier build
            const std::shared_ptr<const FeatureKey> data = std::make_shared<FeatureKey>(f);  // (holds on to the mesh, so that where it is in memory says which one it is)
            auto opened = [&](size_t first, size_t end) mutable {
                SolidKey key("import");
                key.add(data->text).add(first).add(end);
                for (const void* at : {(const void*)&data->picture.get(), (const void*)&data->verts.get(), (const void*)&data->tris.get(), (const void*)&data->faces.get()}) key.add((uintptr_t)at);
                const std::vector<BodySolid> m = cache.tools(key, 1, {}, [&] {
                    if (!f.canvasData.empty()) {
                        if (!lithophaneMesh(fromBase64(f.canvasData), f.canvasExt, f.canvasWidth, f.thin, f.distance, f.holeFlip, made, r.errors[i])) return std::vector<Manifold>{};
                        end = triIdx.size();
                    } else if (fewer) {
                        made.verts = f.meshVerts.get();
                        made.tris = f.meshTris.get();
                        reduceMesh(made, f.meshReduce / s);
                        end = triIdx.size();
                    }
                    Manifold solid = solidOf(first, end);
                    return solid.IsEmpty() ? std::vector<Manifold>{} : std::vector<Manifold>{solid};
                }, data);
                if (m.empty()) return BodySolid();
                if (marked) for (uint32_t mark : m[0].m.GetMeshGL().runOriginalID) r.importMarks[mark] = f.id;
                return m[0];
            };
            if (!f.parts.empty() && !f.cut) {  // a component: its bodies stay apart
                Manifold all;
                for (const LinkPart& p : f.parts) {
                    if (p.end > triIdx.size() || p.first >= p.end) continue;
                    const BodySolid m = opened(p.first, p.end);
                    if (m.m.IsEmpty()) continue;
                    addTo(p.body, m, f.id);
                    track.add(p.body, f.id, m);
                    all = all + m.m;
                }
                solids[f.id] = {BodySolid(all), false};
                continue;
            }
            const BodySolid m = opened(0, triIdx.size());
            if (m.m.IsEmpty()) continue;
            solids[f.id] = {m, f.cut};
            if (f.cut) {
                if (f.body == 0 ? !anyBody() : blank(partId)) { r.errors[i] = noBody(i, f.body, "Nothing to cut yet"); continue; }
                cutFrom(f, m);
            } else {
                addTo(partId, m, f.id);
                track.add(partId, f.id, m);
            }
            continue;
        }
        if (f.type == FeatureType::Pattern || f.type == FeatureType::Mirror) {
            auto copiesOf = [&](const Manifold& src, std::string& error, const TimeLimit& limit) {
                if (f.type != FeatureType::Pattern || !f.alongPath) return makeCopies(f, src, error, limit);
                const Feature* sk = doc.find(f.sketchId2);
                const Shape* sh = nullptr;
                if (sk)
                    for (const Shape& s : sk->shapes)
                        if (s.id == f.shapeId2) sh = &s;
                if (!sh) { error = "Pick a sketch line for the path"; return Manifold(); }
                std::vector<Vector3> path;
                for (Vector2 q : shapeOutline(*sh)) path.push_back(sk->plane.to3D(q));
                return copiesAlongPath(f, src, path, shapeClosed(*sh), sk->plane.n, error, limit);
            };
            auto copyAll = [&](const Manifold& src, std::string& error) {
                std::vector<double> key = partKey(src);
                for (float v : {(float)f.type, (float)f.count, (float)f.count2, f.spacing, f.spacing2, f.angle, (float)f.direction, (float)f.direction2, (float)f.circular, (float)f.alongPath, (float)f.pathTurn}) key.push_back(v);
                if (f.conId >= 0 || f.mirrorAt) for (float v : {f.con.origin.x, f.con.origin.y, f.con.origin.z, f.con.n.x, f.con.n.y, f.con.n.z}) key.push_back(v);
                if (f.conId2 >= 0) for (float v : {f.con2.n.x, f.con2.n.y, f.con2.n.z}) key.push_back(v);
                const std::string slow = "Too much detail to copy " + std::string(f.type == FeatureType::Mirror ? "like this" : "this many times") + ": stopped after " + std::to_string((int)g_stepSeconds) +
                                         " s. " + (f.type == FeatureType::Mirror ? "Mirror" : "Use fewer copies, copy") + " before the small details, or right-click this step in the timeline and let it run to the end";
                if (!f.runToEnd && ranOutOfTime(key)) { error = slow; r.timedOut.insert(f.id); return Manifold(); }
                TimeLimit limit(f.runToEnd ? 0 : g_stepSeconds);
                Manifold all = copiesOf(src, error, limit);
                if (error.empty() && limit.over()) { rememberSlow(key); error = slow; r.timedOut.insert(f.id); }
                return all;
            };
            auto makeAll = [&](BodySolid& src, std::string& error) {
                src.settle();
                SolidKey key("copies");
                key.add(src).add(stepKey(i));
                const int along = f.type == FeatureType::Pattern && f.alongPath ? doc.indexOf(f.sketchId2) : -1;
                if (along >= 0) key.add(stepKey(along));
                const std::vector<BodySolid> all = cache.tools(key, 1, {&src}, [&] {
                    Manifold m = copyAll(src, error);
                    return error.empty() ? std::vector<Manifold>{m} : std::vector<Manifold>{};
                });
                return all.empty() ? BodySolid() : all[0];
            };
            if (f.type == FeatureType::Mirror && f.mirrorAt && f.conId < 0) {  // find the plane, and put it where a construction plane would be
                SketchPlane& plane = doc.features[i].con;
                if (f.mirrorAt == 1) {
                    if (blank(partId)) { r.errors[i] = noBody(i, partId, "The body to find the middle of isn't there"); continue; }
                    part.settle();
                    const manifold::Box box = part.m.BoundingBox();
                    plane.origin = {(float)(box.min.x + box.max.x) / 2, (float)(box.min.y + box.max.y) / 2, (float)(box.min.z + box.max.z) / 2};
                    plane.n = f.direction == 0 ? Vector3{0, 1, 0} : f.direction == 1 ? Vector3{0, 0, 1} : Vector3{1, 0, 0};
                } else {
                    if (f.edges.empty()) { r.errors[i] = "Click the flat face to mirror across"; continue; }
                    const refs::Tracker::Bodies all = allBodies();
                    EdgeRef e = f.edges[0];
                    refs::FaceHit hit;
                    if (e.names.empty()) track.nameFace(e, e.a, e.n1, all, false);
                    if (!track.findFace(e, all, hit)) {
                        warn(i, "The face it mirrors across is gone (" + track.reason(e) + "). It mirrors where the face last was: edit it and click another");
                        r.lostEdges[f.id] = {e};
                    } else {
                        e.a = e.b = hit.centre;
                        e.n1 = hit.normal;
                    }
                    plane.origin = e.a;
                    plane.n = e.n1;
                    r.picks[f.id] = {e};
                }
            }
            if (f.type == FeatureType::Pattern && f.mirrorAt == 2 && f.conId < 0 && !f.alongPath) {  // the line along an edge, or through the middle of a round one
                if (f.edges.empty()) { r.errors[i] = f.circular ? "Click the round edge or face to go around" : "Click the edge to go along"; continue; }
                EdgeRef pick = f.edges[0], is;
                std::vector<std::pair<Vector3, Vector3>> curve;
                if (!track.findEdge(pick, allBodies(), is, curve)) {
                    r.errors[i] = "The edge it follows is gone (" + track.reason(pick) + "). Edit it and click another";
                    r.lostEdges[f.id] = {pick};
                    continue;
                }
                r.picks[f.id] = {pick};
                r.foundEdges[f.id] = {is};
                SketchPlane& line = doc.features[i].con;
                con::Circle round;
                if (con::circleOf(curve, {is.a, is.b}, round)) {
                    circleIn(curve, {is.a, is.b}, round.normal, round.centre, round.radius);  // (closer, when only a part of it is there)
                    line.origin = round.centre;
                    line.n = con::steady(round.normal);
                }
                else { line.origin = is.a; line.n = con::steady(Vector3Normalize(Vector3Subtract(is.b, is.a))); }
            }
            if (f.sourceId == 0) {  // copy the whole part built so far
                if (blank(partId)) { r.errors[i] = noBody(i, partId, "Nothing to copy yet"); continue; }
                std::string error;
                const BodySolid copies = makeAll(part, error);
                if (!error.empty()) { r.errors[i] = error; continue; }
                part = cache.make(SolidKey("becomes").add(part).add(copies).add(f.id), copies, {&part, &copies});  // (the part itself is the first of them)
                track.add(std::max(1, f.body), f.id, copies);
                solids[f.id] = {copies, false};
                continue;
            }
            auto it = solids.find(f.sourceId);
            if (it == solids.end()) { 
                const int at = doc.indexOf(f.sourceId);
                const std::string name = at < 0 ? "" : doc.features[at].name;
                r.errors[i] = at < 0 ? "The step it copies was deleted. Edit this and pick another"
                            : at > (int)i ? name + ", which it copies, comes after it in the timeline. Move that to before this"
                            : doc.features[at].suppressed ? name + ", which it copies, is switched off"
                            : !r.errors[at].empty() ? name + ", which it copies, has a problem. Fix that first"
                                                    : name + " made nothing that can be copied. Edit this and pick another step";
                continue;
            }
            std::string error;
            const BodySolid copies = makeAll(it->second.solid, error);
            if (!error.empty()) { r.errors[i] = error; continue; }
            solids[f.id] = {copies, it->second.cut};
            if (it->second.cut) {
                const BodySolid& src = it->second.solid;
                bool lands = f.type != FeatureType::Pattern || copies.m.NumTri() > 20000;  // (then it takes too long to look)
                if (!lands) {
                    const std::vector<BodySolid> added = cache.tools(SolidKey("added copies").add(copies).add(src), 1, {&copies, &src}, [&] { return std::vector<Manifold>{copies.m - src.m}; });
                    for (const Manifold& copy : added[0].m.Decompose())
                        for (const auto& [id, b] : bodies) lands = lands || (!b.m.IsEmpty() && b.m.BoundingBox().DoesOverlap(copy.BoundingBox()));
                }
                cutFrom(f, copies);
                if (!lands && r.errors[i].empty()) warn(i, f.circular || f.alongPath ? "The copies land outside the part" : "The copies land outside the part. Try Flip direction, or another spacing");
            }
            else { addTo(partId, copies, f.id); track.add(partId, f.id, copies); }
            continue;
        }
        if (f.type == FeatureType::Split) {
            if (part.empty()) { r.errors[i] = noBody(i, partId, "Nothing to split yet"); continue; }
            BodySolid cutter;  // splitBy 2: what is on one side of the drawing
            if (f.splitBy == 2) {
                std::string error;
                int sk = -1;
                const CrossSection side = drawnSide(i, sk, error);
                if (!error.empty()) { r.errors[i] = error; continue; }
                cutter = cache.tools(SolidKey("side").add(stepKey(i)).add(stepKey(sk)).add(part), 1, {&part}, [&] {
                    const double reach = reachFrom(part, doc.features[sk].plane);
                    const SketchPlane& p = doc.features[sk].plane;
                    return std::vector<Manifold>{Manifold::Extrude(side.ToPolygons(), 2 * reach).Translate({0, 0, -reach}).Transform(frame(p.u, p.v, p.n, p.origin))};
                })[0];
            }
            int ax = std::clamp(f.moveAxis, 0, 2);
            double sgn = f.holeFlip ? -1 : 1;
            vec3 n = {ax == 0 ? sgn : 0, ax == 1 ? sgn : 0, ax == 2 ? sgn : 0};
            double at = sgn * f.distance;
            if (f.conId >= 0) {
                n = v3(Vector3Scale(f.con.n, (float)sgn));
                at = linalg::dot(n, v3(f.con.origin)) + sgn * f.distance;
            } else if (f.splitBy == 1) {
                if (f.edges.empty()) { r.errors[i] = "Click the flat face to split along"; continue; }
                EdgeRef e = f.edges[0];
                refs::FaceHit hit;
                const refs::Tracker::Bodies all = allBodies();
                if (e.names.empty()) track.nameFace(e, e.a, e.n1, all, false);
                if (!track.findFace(e, all, hit)) {
                    warn(i, "The face it splits along is gone (" + track.reason(e) + "). It splits where the face last was: edit it and click another");
                    r.lostEdges[f.id] = {e};
                } else {
                    e.a = e.b = hit.centre;
                    e.n1 = hit.normal;
                }
                r.picks[f.id] = {e};
                n = v3(Vector3Scale(e.n1, (float)sgn));
                at = linalg::dot(n, v3(e.a)) + sgn * f.distance;
            }
            const std::vector<BodySolid> halves = cache.tools(SolidKey("split").add(part).add(n).add(at).add(f.id).add(f.splitBy).add(cutter), 2, {&part, &cutter}, [&] {
                if (f.splitBy == 2) {
                    auto [in, out] = part.m.Split(cutter.m);
                    return f.holeFlip ? std::vector<Manifold>{out, in} : std::vector<Manifold>{in, out};
                }
                auto [above, under] = part.m.SplitByPlane(n, at);
                return std::vector<Manifold>{above, under};
            });
            const BodySolid &keep = halves[0], &other = halves[1];
            const double film = 1e-6 * part.m.Volume();  // along a face of the body itself: what is on the other side is rounding, not a half
            if (keep.m.IsEmpty() || other.m.IsEmpty() || keep.m.Volume() < film || other.m.Volume() < film) { r.errors[i] = f.splitBy == 2 ? "The drawing doesn't go through the body, seen square to the sketch" : "The cut plane misses the body: change the position"; continue; }
            std::vector<BodySolid> pegged;  // pegs across the cut: both halves with their holes, and the loose pegs
            if (f.pegKind && f.combineOp == 0 && f.splitBy != 2) {  // (pegs need a flat cut)
                print::PegSizes size{f.pegKind, f.pegCount, f.pegD, f.pegDeep, f.clearance};
                std::string problem;
                int placed = -1;
                const SolidKey key = SolidKey("pegs").add(keep).add(other).add(n).add(at).add(size.kind).add(size.count).add(size.d).add(size.deep).add(size.room).add(f.id);
                pegged = cache.tools(key, 3, {&keep, &other}, [&] {
                    const print::Pegged p = print::pegs(keep.m, other.m, n, at, size);
                    problem = p.error;
                    placed = p.placed;
                    // (an error, or fewer pegs than asked for, has to be said every time: nothing is kept then)
                    return problem.empty() && placed == size.count ? std::vector<Manifold>{p.keep, p.other, p.pegs} : std::vector<Manifold>{};
                });
                if (!problem.empty()) { r.errors[i] = problem; continue; }
                if (pegged.size() < 3) {  // the same with the number that does fit
                    size.count = placed;
                    pegged = cache.tools(SolidKey("fewer").add(key.text()), 3, {&keep, &other}, [&] {
                        const print::Pegged p = print::pegs(keep.m, other.m, n, at, size);
                        return std::vector<Manifold>{p.keep, p.other, p.pegs};
                    });
                    warn(i, "Only " + std::to_string(placed) + (placed == 1 ? " peg fits" : " pegs fit") + " here. Thinner pegs leave room for more");
                }
            }
            part = pegged.empty() ? keep : pegged[0];
            made.erase(partId);
            track.add(partId, f.id, part);  // the fresh cut face (the rest is known already)
            if (f.combineOp == 0) {
                if (f.sourceId < 1 || f.sourceId == std::max(1, f.body)) { r.errors[i] = "Pick a body for the other half"; continue; }
                const BodySolid& cut = pegged.empty() ? other : pegged[1];
                BodySolid& to = bodies[f.sourceId];
                to = cache.make(SolidKey("half").add(f.sourceId).add(to).add(cut).add(f.id), to.m + cut.m, {&to, &cut});
                track.copyTo(std::max(1, f.body), f.sourceId, refs::transformOf([](const Manifold& m) { return m; }));
                if (!pegged.empty()) track.add(f.sourceId, f.id, to);
                if (!pegged.empty() && f.pegKind == 1 && f.pegBody > 0 && f.pegBody != partId && f.pegBody != f.sourceId) {
                    BodySolid& loose = bodies[f.pegBody];
                    loose = cache.make(SolidKey("half").add(f.pegBody).add(loose).add(pegged[2]).add(f.id), loose.m + pegged[2].m, {&loose, &pegged[2]});
                    track.add(f.pegBody, f.id, loose);
                }
            }
            continue;
        }
        if (f.type == FeatureType::Emboss) {
            if (blank(partId)) { r.errors[i] = noBody(i, partId, "Make the part first, then put a drawing on it"); continue; }
            if (f.sketchId < 0) { r.errors[i] = "Click what is drawn: text or a closed shape in a sketch"; continue; }
            const int si = doc.indexOf(f.sketchId);
            if (si < 0 || si >= (int)i || doc.features[si].type != FeatureType::Sketch) { r.errors[i] = noSketch(i, f.sketchId, "with the drawing"); continue; }
            if (f.edges.empty()) { r.errors[i] = "Click the face it goes on"; continue; }
            if (f.distance < 1e-3f) { r.errors[i] = std::string("The ") + (f.cut ? "depth" : "height") + " must be more than 0"; continue; }
            CrossSection area;
            Feature drawn = f;
            drawn.thin = 0;
            if (!featureAreas(drawn, doc.features[si], area)) { r.errors[i] = noShape(doc.features[si], f.shapeId, "What was drawn"); continue; }
            faces::Mesh mesh;
            std::vector<char> picked;
            if (!pickedFaces(i, partId, 0, mesh, picked)) continue;
            const Vector3 facing = r.picks[f.id][0].n1;
            SolidKey key("emboss");
            key.add(stepKey(i)).add(stepKey(si)).add(part).add(v3(facing));
            for (char p : picked) key.add(p);
            std::string error;
            const std::vector<BodySolid> made1 = cache.tools(key, 1, {&part}, [&]() -> std::vector<Manifold> {
                const Manifold m = solids::emboss(mesh, picked, area, doc.features[si].plane, facing, f.distance, f.cut, f.straight, error);
                return error.empty() ? std::vector<Manifold>{m} : std::vector<Manifold>{};
            });
            if (!error.empty()) { r.errors[i] = error; continue; }
            solids[f.id] = {made1[0], f.cut};
            if (f.cut) { cutBody(partId, made1[0], f.id); track.add(partId, f.id, made1[0]); settled(); }
            else { addTo(partId, made1[0], f.id); track.add(partId, f.id, made1[0]); settled(); }
            continue;
        }
        if (f.type == FeatureType::SplitFace) {
            if (blank(partId)) { r.errors[i] = noBody(i, partId, "The body it works on isn't there"); continue; }
            if (f.edges.empty()) { r.errors[i] = "Click the faces to split"; continue; }
            std::string error;
            CrossSection side;
            SketchPlane look;
            if (f.conId < 0 && f.splitBy == 2) {
                int sk = -1;
                side = drawnSide(i, sk, error);
                if (!error.empty()) { r.errors[i] = error; continue; }
                look = doc.features[sk].plane;
            } else {  // a plane: a straight line, seen along the plane from beside the face
                Vector3 n = f.con.n, at = Vector3Add(f.con.origin, Vector3Scale(n, f.distance));
                if (f.conId < 0) {
                    n = f.moveAxis == 0 ? Vector3{1, 0, 0} : f.moveAxis == 1 ? Vector3{0, 1, 0} : Vector3{0, 0, 1};
                    at = Vector3Scale(n, f.distance);
                }
                look.origin = at;
                look.u = Vector3Normalize(Vector3CrossProduct(std::fabs(n.y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0}, n));
                look.v = n;
                look.n = Vector3CrossProduct(look.u, look.v);
                side = solids::sideOf({{-1, 0}, {1, 0}}, 2 * reachFrom(part, look));
            }
            faces::Mesh mesh;
            std::vector<char> picked;
            if (!pickedFaces(i, partId, 0, mesh, picked)) continue;
            SolidKey key("split face");
            key.add(stepKey(i)).add(part);
            if (const int sk = doc.indexOf(f.sketchId); f.splitBy == 2 && sk >= 0) key.add(stepKey(sk));
            for (char p : picked) key.add(p);
            uint32_t mark = 0;
            const std::vector<BodySolid> now = cache.tools(key, 1, {&part}, [&]() -> std::vector<Manifold> {
                mark = Manifold::ReserveIDs(1);
                const Manifold m = solids::splitFaces(part, mesh, picked, side, look, mark, error);
                return error.empty() ? std::vector<Manifold>{m} : std::vector<Manifold>{};
            });
            if (!error.empty()) { r.errors[i] = error; continue; }
            part = now[0];
            made.erase(partId);
            track.add(partId, f.id, part);  // (the rest of it is known already)
            continue;
        }
        if (f.type == FeatureType::ReplaceFace) {
            if (blank(partId)) { r.errors[i] = noBody(i, partId, "The body it works on isn't there"); continue; }
            const size_t first = firstFace(f);
            if (f.edges.size() <= first) { r.errors[i] = "Click the faces to move"; continue; }
            if (first && Vector3Length(f.edges[0].n1) < 0.5f) { r.errors[i] = "Now click the flat face or the plane they should go to"; continue; }
            Vector3 n = f.con.n, at = f.con.origin;
            EdgeRef target;
            if (first) {
                target = f.edges[0];
                refs::FaceHit hit;
                const refs::Tracker::Bodies all = allBodies();
                if (target.names.empty()) track.nameFace(target, target.a, target.n1, all, false);
                if (!track.findFace(target, all, hit)) {
                    r.errors[i] = "The face they go to is gone (" + track.reason(target) + "). Edit this and click another";
                    r.lostEdges[f.id] = {target};
                    continue;
                }
                target.a = target.b = at = hit.centre;
                target.n1 = n = hit.normal;
            }
            faces::Mesh mesh;
            std::vector<char> picked;
            const bool any = pickedFaces(i, partId, first, mesh, picked);
            if (first) r.picks[f.id][0] = target;
            if (!any) continue;
            std::string error;
            faces::Change c = faces::replace(mesh, picked, v3(n), Vector3DotProduct(at, n) + f.distance, faces::kHair, error);
            if (!error.empty()) { r.errors[i] = error; continue; }
            const Manifold after = cleanest(part, c, [&](faces::Fit fit, faces::Change& next) {
                if (fit.apart || fit.sink) return false;
                const double hair = fit.hair;
                std::string bad;
                next = faces::replace(mesh, picked, v3(n), Vector3DotProduct(at, n) + f.distance, hair, bad);
                return bad.empty();
            });
            if (after.IsEmpty()) { r.errors[i] = "Nothing would be left of the body"; continue; }
            part = after;
            made.erase(partId);
            std::vector<refs::Stand> there;  // what goes there is still the same face
            const double off = Vector3DotProduct(at, n) + f.distance;
            for (size_t k = first; k < r.picks[f.id].size(); k++)
                if (const EdgeRef& e = r.picks[f.id][k]; !e.names.empty() && refs::precise(e.names[0].first)) {
                    const double way = Vector3DotProduct(e.n1, n) < 0 ? -1 : 1;
                    there.push_back({e.names[0].first, vec3(v3(n)) * way, off * way});
                }
            track.add(partId, f.id, c.add, there);
            track.add(partId, f.id, c.cut, there);
            continue;
        }
        if (f.type == FeatureType::Bounding) {
            std::vector<const Manifold*> of;
            std::vector<const BodySolid*> from;
            SolidKey key("bounding");
            key.add(f.combineOp).add(f.moveAxis).add(f.distance).add(f.id);
            settleBodies();
            for (auto& [id, b] : bodies)
                if ((f.sourceId <= 0 ? id != partId : id == f.sourceId) && !b.empty()) { of.push_back(&b.m); from.push_back(&b); key.add(b); }
            if (of.empty()) { r.errors[i] = noBody(i, std::max(0, f.sourceId), "There is nothing to go round yet"); continue; }
            std::string error;
            std::vector<solids::Lid> lids;
            if (f.combineOp == 2) {
                std::vector<EdgeRef> stored = f.edges, lost;
                refs::Tracker::Bodies mine;
                for (auto& [id, b] : bodies) if (id != partId && !b.empty()) mine.push_back({id, &b.m});
                for (EdgeRef& e : stored) {
                    refs::FaceHit hit;
                    if (e.names.empty()) track.nameFace(e, e.a, e.n1, mine, false);
                    if (!track.findFace(e, mine, hit)) { lost.push_back(e); continue; }
                    const auto& on = hit.tris[0];  // a point that is on the face for certain (the middle of a ring isn't)
                    e.a = e.b = Vector3Scale(Vector3Add(Vector3Add(on[0], on[1]), on[2]), 1.0f / 3);
                    e.n1 = hit.normal;
                    lids.push_back({v3(hit.normal), (double)hit.offset + f.distance});
                }
                r.picks[f.id] = stored;
                if (f.conId >= 0) {
                    const vec3 n = v3(Vector3Normalize(f.con.n));
                    lids.push_back({n, manifold::la::dot(n, vec3(v3(f.con.origin))) + f.distance});
                }
                if (!lost.empty()) {
                    r.lostEdges[f.id] = lost;
                    const std::string text = "The face for a lid is gone (" + track.reason(lost[0]) + "). Edit this and click another";
                    if (lids.empty()) { r.errors[i] = text; continue; }
                    warn(i, text);
                }
                for (const solids::Lid& l : lids) key.add(l.n.x).add(l.n.y).add(l.n.z).add(l.d);
            }
            const std::vector<BodySolid> box = cache.tools(key, 1, from, [&]() -> std::vector<Manifold> {
                const Manifold m = f.combineOp == 2 ? solids::inside(of, lids, error) : solids::bounding(of, f.combineOp == 1, std::clamp(f.moveAxis, 0, 2), f.distance, error);
                return error.empty() ? std::vector<Manifold>{m} : std::vector<Manifold>{};
            });
            if (!error.empty()) { r.errors[i] = error; continue; }
            solids[f.id] = {box[0], false};
            addTo(partId, box[0], f.id);
            track.add(partId, f.id, box[0]);
            settled();
            continue;
        }
        if (f.type == FeatureType::Web) {
            if (blank(partId)) { r.errors[i] = noBody(i, partId, "Make the part first, then stiffen it with a web"); continue; }
            const int si = doc.indexOf(f.sketchId);
            if (si < 0 || si >= (int)i || doc.features[si].type != FeatureType::Sketch) { r.errors[i] = noSketch(i, f.sketchId, "with its lines"); continue; }
            if (f.distance < 0.1f) { r.errors[i] = "The web must be at least 0.1 mm thick"; continue; }
            const Feature& sk = doc.features[si];
            std::vector<int> ids = f.moreShapes;
            ids.insert(ids.begin(), f.shapeId);
            std::string error;
            part.settle();
            const std::vector<BodySolid> walls = cache.tools(SolidKey("web").add(stepKey(i)).add(stepKey(si)).add(part), 1, {&part}, [&]() -> std::vector<Manifold> {
                std::vector<solids::WebLine> lines;
                const double reach = reachFrom(part, sk.plane);
                for (int id : ids) {
                    const Shape* line = nullptr;
                    for (const Shape& s : sk.shapes) if (s.id == id && !shapeClosed(s)) line = &s;
                    Polygon2 pts = line ? shapeOutline(*line) : Polygon2{}, outer;
                    std::vector<Polygon2> holes;
                    if (pts.size() < 2 || !thinRegion(sk, id, f.distance, outer, holes)) { error = "One of its lines is gone from " + sk.name + ". Edit this and click the lines again"; return {}; }
                    solids::WebLine l;
                    l.drawn = CrossSection(toPolygons(outer, holes, false, false));
                    l.longer = l.drawn;
                    for (bool end : {false, true}) {
                        const Vector2 at = end ? pts.back() : pts.front(), before = end ? pts[pts.size() - 2] : pts[1];
                        const Vector2 d = Vector2Normalize(Vector2Subtract(at, before)), w = Vector2Scale({-d.y, d.x}, f.distance / 2), far = Vector2Add(at, Vector2Scale(d, (float)reach));
                        const Vector2 back = Vector2Subtract(at, Vector2Scale(d, 1e-3f));
                        SimplePolygon arm;
                        for (Vector2 q : {Vector2Subtract(back, w), Vector2Subtract(far, w), Vector2Add(far, w), Vector2Add(back, w)}) arm.push_back({q.x, q.y});
                        l.longer = l.longer + CrossSection(arm, CrossSection::FillRule::NonZero);
                    }
                    lines.push_back(l);
                }
                const Manifold m = solids::web(part, lines, sk.plane, f.holeFlip, error);
                return error.empty() ? std::vector<Manifold>{m} : std::vector<Manifold>{};
            });
            if (!error.empty()) { r.errors[i] = error; continue; }
            solids[f.id] = {walls[0], false};
            addTo(partId, walls[0], f.id);
            track.add(partId, f.id, walls[0]);
            settled();
            continue;
        }
        if (f.type == FeatureType::DeleteFace || f.type == FeatureType::Draft || f.type == FeatureType::Thicken) {
            const bool thicken = f.type == FeatureType::Thicken;
            const int from = thicken ? std::max(1, f.sourceId) : partId;
            if (blank(from)) { r.errors[i] = noBody(i, from, "The body it works on isn't there"); continue; }
            const size_t first = f.type == FeatureType::Draft ? 1 : 0;
            if (f.edges.size() <= first) {
                r.errors[i] = f.type != FeatureType::Draft ? "Click one or more faces" : f.edges.empty() ? "Click the flat face that stays as it is" : "Now click the faces that should lean";
                continue;
            }
            bodies[from].settle();
            const BodySolid on = bodies[from];
            refs::FaceHit stay;
            EdgeRef fixed;
            if (first) {
                const refs::Tracker::Bodies mine = {{from, &on.m}};
                fixed = f.edges[0];
                if (fixed.names.empty()) track.nameFace(fixed, fixed.a, fixed.n1, mine, false);
                if (!track.findFace(fixed, mine, stay)) {
                    r.errors[i] = "The face that stays is gone (" + track.reason(fixed) + "). Edit this and start over";
                    r.lostEdges[f.id] = {fixed};
                    continue;
                }
                fixed.a = fixed.b = stay.centre;
                fixed.n1 = stay.normal;
            }
            faces::Mesh mesh;
            std::vector<char> picked;
            const bool any = pickedFaces(i, from, first, mesh, picked);
            if (first) r.picks[f.id][0] = fixed;
            if (!any) continue;
            std::string error;
            if (thicken) {
                if (std::fabs(f.distance) < 1e-4f) { r.errors[i] = "The thickness can't be 0"; continue; }
                const BodySolid plate = faces::thicken(mesh, picked, f.distance, error);
                if (!error.empty()) { r.errors[i] = error; continue; }
                solids[f.id] = {plate, f.cut};
                if (f.cut) {
                    if (f.body == 0 ? !anyBody() : blank(partId)) { r.errors[i] = noBody(i, f.body, "Nothing to cut yet"); continue; }
                    cutFrom(f, plate);
                } else {
                    addTo(partId, plate, f.id);
                    track.add(partId, f.id, plate);
                }
                continue;
            }
            // Draft: narrower away from the face that stays, so towards the side of it where the leaning faces are
            double side = 0;
            if (first)
                for (size_t t = 0; t < mesh.tris.size(); t++)
                    if (picked[t]) side += mesh.areas[t] * linalg::dot((mesh.verts[mesh.tris[t][0]] + mesh.verts[mesh.tris[t][1]] + mesh.verts[mesh.tris[t][2]]) / 3.0 - manifold::vec3(v3(stay.centre)), manifold::vec3(v3(stay.normal)));
            const Vector3 pull = side > 0 ? stay.normal : Vector3Negate(stay.normal);
            faces::Change c = first ? faces::draft(mesh, picked, v3(stay.centre), v3(pull), f.angle, faces::kHair, error)
                                    : faces::remove(on, mesh, picked, error);
            if (!error.empty()) { r.errors[i] = error; continue; }
            const Manifold after = !first ? c.on(on) : cleanest(on, c, [&](faces::Fit fit, faces::Change& next) {
                if (fit.apart || fit.sink) return false;
                const double hair = fit.hair;
                std::string bad;
                next = faces::draft(mesh, picked, v3(stay.centre), v3(pull), f.angle, hair, bad);
                return bad.empty();
            });
            if (after.IsEmpty()) { r.errors[i] = "Nothing would be left of the body"; continue; }
            part = after;
            made.erase(partId);
            const std::vector<refs::Stand> leaning = first ? standsFor(r.picks[f.id], first, 0, std::fabs(f.angle)) : std::vector<refs::Stand>{};
            track.add(partId, f.id, c.add, leaning);
            track.add(partId, f.id, c.cut, leaning);
            continue;
        }
        if (f.type == FeatureType::PressPull) {
            // Several faces, or a curved one: move them as they are (FaceEdit.cpp).
            if (!part.empty() && !f.edges.empty()) {
                bool several = f.edges.size() > 1, carried = false;
                if (several && f.pullRound) carried = true;
                if (!several) {
                    const refs::Tracker::Bodies mine = {{partId, &part.m}};
                    EdgeRef e = f.edges[0];
                    refs::FaceHit hit;
                    if (e.names.empty()) track.nameFace(e, e.a, e.n1, mine, false);
                    if (track.findFace(e, mine, hit)) {
                        const std::vector<int> whole = track.wholeFaces(partId, part);
                        several = (size_t)std::count(whole.begin(), whole.end(), whole[hit.tri]) > hit.tris.size() && faceBends(part, whole, whole[hit.tri], hit);
                        carried = f.pullRound && !several;
                        std::string thread;
                        if (several && !e.names.empty())
                            if (const Feature* by = doc.find(e.names[0].first.source); by && (by->type == FeatureType::Thread || holeThreaded(*by))) thread = by->name;
                        if (!thread.empty()) { r.errors[i] = "That is a thread, made by " + thread + ". Change the size there instead"; r.picks[f.id] = {e}; continue; }
                    }
                }
                if (carried && std::fabs(f.distance) > 1e-6f) {  // the roundings beside flat faces go with them
                    faces::Mesh mesh;
                    std::vector<char> picked;
                    faces::Change c;
                    if (!pickedFaces(i, partId, 0, mesh, picked)) continue;
                    if (pullUnderRounding(i, partId, mesh, picked)) continue;
                    std::vector<char> bevel(mesh.tris.size());
                    const std::vector<int> owner = track.owners(partId, part.m.GetMeshGL());
                    bool bevels = false;  // (a layer pulled out earlier has the bevels that came along then)
                    for (size_t k = 0; k < i; k++) bevels = bevels || (doc.features[k].type == FeatureType::EdgeFillet && doc.features[k].edgeChamfer);
                    for (size_t t = 0; bevels && t < bevel.size() && t < owner.size(); t++)
                        if (const Feature* by = doc.find(owner[t]); by) bevel[t] = by->type == FeatureType::EdgeFillet ? by->edgeChamfer : by->type == FeatureType::PressPull && by->pullRound;
                    if (faces::slice(part, mesh, picked, f.distance, c) || faces::carry(mesh, picked, bevel, f.distance, faces::kHair, c)) {
                        Manifold after = cleanest(part, c, [&](faces::Fit fit, faces::Change& next) { return faces::carry(mesh, picked, bevel, f.distance, fit, next); });
                        after = wellThrough(part, after, c, mesh, picked, f.distance, [&](double by, double hair, faces::Change& next) { return faces::carry(mesh, picked, bevel, by, hair, next); });
                        if (after.IsEmpty()) { r.errors[i] = "Pushed right through the body: nothing is left"; continue; }
                        r.jointFaces[f.id] = {r.picks[f.id][0].a, r.picks[f.id][0].a};
                        const std::vector<refs::Stand> moved = standsFor(r.picks[f.id], 0, f.distance, 0);
                        part = after;
                        made.erase(partId);
                        track.add(partId, f.id, c.add, moved);
                        track.add(partId, f.id, c.cut, moved);
                        continue;
                    }
                }
                // One flat face: what is beside it is carried on until it meets the face again, or, in files from before
                // v1.29, the face grows straight out (the same thing when all of that is square to it).
                bool single = false;
                if (!several && std::fabs(f.distance) > 1e-6f) {
                    faces::Mesh mesh;
                    std::vector<char> picked;
                    if (!pickedFaces(i, partId, 0, mesh, picked)) continue;
                    single = several = f.pullRound || faces::upright(mesh, picked);
                }
                if (several) {
                    faces::Mesh mesh;
                    std::vector<char> picked;
                    if (!pickedFaces(i, partId, 0, mesh, picked) || std::fabs(f.distance) < 1e-6f) continue;
                    r.jointFaces[f.id] = {r.picks[f.id][0].a, r.picks[f.id][0].a};  // follow the face as earlier features change
                    std::string error;
                    faces::Change c;
                    const bool straight = faces::slice(part, mesh, picked, f.distance, c);
                    if (!straight) c = faces::offset(mesh, picked, f.distance, faces::kHair, error);
                    if (!error.empty() && !single) { r.errors[i] = error; continue; }
                    Manifold after = !error.empty() ? Manifold() : cleanest(part, c, [&](faces::Fit fit, faces::Change& next) {
                        std::string bad;
                        next = faces::offset(mesh, picked, f.distance, fit, bad);
                        return bad.empty();
                    });
                    after = wellThrough(part, after, c, mesh, picked, f.distance, [&](double by, double hair, faces::Change& next) {
                        std::string bad;
                        next = faces::offset(mesh, picked, by, hair, bad);
                        return bad.empty();
                    });
                    if (error.empty() && after.IsEmpty()) { r.errors[i] = "Pushed right through the body: nothing is left"; continue; }
                    if (error.empty()) {
                        part = after;
                        made.erase(partId);
                        const std::vector<refs::Stand> moved = standsFor(r.picks[f.id], 0, f.distance, 0);
                        track.add(partId, f.id, c.add, moved);
                        track.add(partId, f.id, c.cut, moved);
                        continue;
                    }
                }
            }
            // Push or pull one flat face: grow a prism out of it (adds) or sink one into it (cuts).
            if (part.empty()) { r.errors[i] = noBody(i, partId, "Nothing to push or pull yet"); continue; }
            if (f.edges.empty()) { r.errors[i] = "Click a flat face to push or pull"; continue; }
            EdgeRef pick = f.edges[0];
            Vector3 p = pick.a, n = Vector3Normalize(pick.n1);
            std::vector<std::array<Vector3, 3>> tris;
            float off = 0;
            refs::Tracker::Bodies mine = {{std::max(1, f.body), &part.m}};
            // one side of a split face: refindFace only sees that it is all in one plane
            if (pick.names.empty() && std::any_of(doc.features.begin(), doc.features.begin() + i, [](const Feature& o) { return o.type == FeatureType::SplitFace; }))
                track.nameFace(pick, p, n, mine, false);
            if (!pick.names.empty()) {
                refs::FaceHit hit;
                if (!track.findFace(pick, mine, hit)) {
                    r.errors[i] = "The face is gone (" + track.reason(pick) + "): edit this and click a face again";
                    r.lostEdges[f.id] = {pick};
                    continue;
                }
                p = hit.centre; n = hit.normal; off = hit.offset; tris = hit.tris;
            } else {
                if (!refindFace(part, p, n, &off, nullptr, &tris) || tris.empty()) { r.errors[i] = "The face is gone: pick it again"; r.lostEdges[f.id] = {pick}; continue; }
                track.nameFace(pick, p, n, mine, false);
            }
            pick.a = p;
            pick.n1 = n;
            r.picks[f.id] = {pick};
            if (std::fabs(f.distance) < 1e-6f) continue;
            r.jointFaces[f.id] = {p, p};  // follow the face as earlier features change
            // a frame on the face: u, v across it, n out of it
            Vector3 u = std::fabs(n.y) < 0.9f ? Vector3Normalize(Vector3CrossProduct({0, 1, 0}, n)) : Vector3Normalize(Vector3CrossProduct({1, 0, 0}, n));
            Vector3 v = Vector3CrossProduct(n, u);
            Vector3 o = Vector3Scale(n, off);
            manifold::Polygons polys;
            for (const auto& t : tris) {
                manifold::SimplePolygon sp;
                for (const Vector3& q : t) {
                    Vector3 d = Vector3Subtract(q, o);
                    sp.push_back({Vector3DotProduct(d, u), Vector3DotProduct(d, v)});
                }
                double area = (sp[1].x - sp[0].x) * (sp[2].y - sp[0].y) - (sp[2].x - sp[0].x) * (sp[1].y - sp[0].y);
                if (std::fabs(area) < 1e-12) continue;
                if (area < 0) std::swap(sp[1], sp[2]);
                polys.push_back(sp);
            }
            manifold::CrossSection face(polys, manifold::CrossSection::FillRule::Positive);
            face = face.Simplify(1e-5);
            if (face.IsEmpty()) { r.errors[i] = "The face is too small"; continue; }
            float d = f.distance;
            float eps = 0.01f;
            // pulling: from the face outwards; pushing: from just above the face down into the part
            float z0 = d > 0 ? -eps : d, z1 = d > 0 ? d : eps;
            Manifold prism = Manifold::Extrude(face.ToPolygons(), z1 - z0).Translate({0, 0, z0});
            manifold::mat3x4 m({u.x, u.y, u.z}, {v.x, v.y, v.z}, {n.x, n.y, n.z}, {o.x, o.y, o.z});
            prism = prism.Transform(m);
            part = d > 0 ? part.m + prism : part.m - prism;
            made.erase(partId);
            std::vector<refs::Stand> top;  // the face where it is now is still the same face
            if (!pick.names.empty() && refs::precise(pick.names[0].first)) top.push_back({pick.names[0].first, v3(n), off + d});
            track.add(partId, f.id, prism, top);
            if (part.empty()) r.errors[i] = "Pushed right through the body: nothing is left";
            continue;
        }
        if (f.type == FeatureType::LayFlat) {
            // Turn the body so the picked face points straight down, then stand it on the bed where it was.
            if (part.empty()) { r.errors[i] = noBody(i, partId, "Nothing to lay flat yet"); continue; }
            if (f.edges.empty()) { r.errors[i] = "Click the face that should lie on the bed"; continue; }
            auto box0 = part.m.BoundingBox();
            EdgeRef pick = f.edges[0];
            refs::Tracker::Bodies mine = {{std::max(1, f.body), &part.m}};
            refs::FaceHit hit;
            if (pick.names.empty()) track.nameFace(pick, pick.a, pick.n1, mine, false);
            else if (track.findFace(pick, mine, hit)) { pick.a = hit.centre; pick.n1 = hit.normal; }
            else {
                warn(i, "The face is gone (" + track.reason(pick) + "). It is turned as it was: edit this and click a face again");
                r.lostEdges[f.id] = {pick};
            }
            r.picks[f.id] = {pick};
            Feature g;
            g.edges = {{{0, 0, 0}, {}, pick.n1, {}, false}, {{0, 0, 0}, {}, {0, 1, 0}, {}, false}};  // face onto the ground
            g.distance = 0;
            g.angle = f.angle;
            mat3x4 turned = jointTransform(g);
            const Manifold lying = part.m.Transform(turned);
            auto box = lying.BoundingBox();
            vec3 shift = {(box0.min.x + box0.max.x) / 2 - (box.min.x + box.max.x) / 2, -box.min.y,
                          (box0.min.z + box0.max.z) / 2 - (box.min.z + box.max.z) / 2};
            part = lying.Translate(shift);
            moveSheet(std::max(1, f.body), refs::transformOf([&](const Manifold& m) { return m.Transform(turned).Translate(shift); }));
            continue;
        }
        if (f.type == FeatureType::Scale) {
            if (part.empty()) { r.errors[i] = noBody(i, partId, "Nothing to scale yet"); continue; }
            if (!(f.scale > 0)) { r.errors[i] = "The scale must be more than 0"; continue; }
            auto box = part.m.BoundingBox();  // grow from the middle of its bottom, so it stays on the ground
            vec3 c = {(box.min.x + box.max.x) / 2, box.min.y, (box.min.z + box.max.z) / 2};
            auto grow = [&](const Manifold& m) { return m.Translate(-c).Scale({f.scale, f.scale, f.scale}).Translate(c); };
            part = cache.make(SolidKey("grow").add(part).add(f.scale), grow(part), {&part});
            track.move(std::max(1, f.body), refs::transformOf(grow));
            for (auto it = stage.sheets.begin(); it != stage.sheets.end();) it = it->second.body == std::max(1, f.body) ? stage.sheets.erase(it) : std::next(it);  // no sheet of that thickness any more
            continue;
        }
        if (f.type == FeatureType::Move) {
            double a = std::fmod(f.angle, 360.0);
            vec3 pivot = f.pivotKind == 2 ? vec3(f.pivot.x, f.pivot.y, f.pivot.z) : vec3(0, 0, 0);
            if (f.pivotKind == 1) {
                manifold::Box box;
                for (int b : f.moveBodies.empty() ? std::vector<int>{partId} : f.moveBodies)
                    if (!blank(b)) { bodies[b].settle(); box = box.Union(bodies[b].m.BoundingBox()); }
                if (box.IsFinite()) pivot = box.Center();
                r.movePivot[f.id] = {(float)pivot.x, (float)pivot.y, (float)pivot.z};
            }
            auto shifting = [&](const BodySolid& b, auto by) {
                SolidKey key("shift");
                key.add(b).add(a).add(f.moveAxis).add(pivot);
                for (Vector3 v : {f.turn, f.move}) key.add(v3(v));
                return cache.make(key, by(b.m), {&b});
            };
            auto shifted = [&](Manifold m) {
                if (std::fabs(a) > 1e-9) m = m.Rotate(f.moveAxis == 0 ? a : 0, f.moveAxis == 1 ? a : 0, f.moveAxis == 2 ? a : 0);
                if (f.turn.x || f.turn.y || f.turn.z) m = m.Translate(-pivot).Rotate(f.turn.x, f.turn.y, f.turn.z).Translate(pivot);
                return m.Translate({f.move.x, f.move.y, f.move.z});
            };
            if (!f.moveBodies.empty()) {  // several together
                std::set<int> moving;
                for (int b : f.moveBodies)
                    if (!blank(b)) moving.insert(b);
                if (moving.empty()) { r.errors[i] = "The bodies it moves are gone"; continue; }
                mat3x4 by = refs::transformOf(shifted);
                if (!f.copyBodies.empty()) {
                    for (size_t k = 0; k < f.moveBodies.size() && k < f.copyBodies.size(); k++) {
                        int from = f.moveBodies[k], to = f.copyBodies[k];
                        if (!moving.count(from) || to == from) continue;
                        addTo(to, shifting(bodies[from], shifted), f.id);
                        track.copyTo(from, to, by);
                    }
                    continue;
                }
                carryJoints(i, moving, by);
                for (int b : moving) {
                    bodies[b] = shifting(bodies[b], shifted);
                    moveSheet(b, by);
                }
                continue;
            }
            if (blank(partId)) { r.errors[i] = noBody(i, partId, "Nothing to move yet"); continue; }
            const BodySolid moved = shifting(part, shifted);
            if (f.copyBody > 0 && f.copyBody != std::max(1, f.body)) {
                BodySolid& into = bodies[f.copyBody];  // (adding to the map keeps `part` valid)
                into = cache.make(SolidKey("copy").add(f.copyBody).add(into).add(moved).add(f.id), into.m + moved.m, {&into, &moved});
                track.copyTo(std::max(1, f.body), f.copyBody, refs::transformOf(shifted));
            } else {
                part = moved;
                moveSheet(std::max(1, f.body), refs::transformOf(shifted));
            }
            continue;
        }
        if (f.type == FeatureType::BodyShell) {
            if (part.empty()) { r.errors[i] = noBody(i, partId, "Nothing to hollow out yet"); continue; }
            float wall = std::max(0.05f, f.wall);
            int segs = f.id == g_previewShell ? 8 : 16;  // rougher (faster) while its dialog is open
            std::string error;
            std::vector<EdgeRef> open, stored, lost;
            refs::Tracker::Bodies mine = {{std::max(1, f.body), &part.m}};
            for (EdgeRef e : f.edges) {
                refs::FaceHit hit;
                if (e.names.empty()) track.nameFace(e, e.a, e.n1, mine, false);
                else if (track.findFace(e, mine, hit)) { e.a = hit.tris[0][0]; e.b = e.a; e.n1 = hit.normal; }
                else { stored.push_back(e); lost.push_back(e); continue; }
                stored.push_back(e);
                open.push_back(e);
            }
            r.picks[f.id] = stored;
            r.foundEdges[f.id] = open;
            bool stopped = false;
            SolidKey key("shell");
            key.add(part).add(wall).add(segs);
            for (const EdgeRef& e : open) addEdge(key, e);
            const std::vector<BodySolid> hollow = cache.tools(key, 1, {&part}, [&] {
                Manifold m = shellCutter(part, wall, open, segs, f.runToEnd, stopped, error);
                return error.empty() ? std::vector<Manifold>{m} : std::vector<Manifold>{};
            });
            if (stopped) r.timedOut.insert(f.id);
            if (!error.empty()) { r.errors[i] = error; continue; }
            const BodySolid& cut = hollow[0];
            solids[f.id] = {cut, true};
            part = cache.make(SolidKey("hollow").add(part).add(cut).add(f.id), part.m - cut.m, {&part, &cut});
            track.add(std::max(1, f.body), f.id, cut);
            if (!lost.empty()) {
                r.lostEdges[f.id] = lost;
                warn(i, std::to_string(lost.size()) + (lost.size() == 1 ? " open face is gone (" : " open faces are gone (") + track.reason(lost[0]) + "). Edit the shell and click the face again");
            }
            continue;
        }
        if (f.type == FeatureType::EdgeFillet) {
            if (blank(partId)) { r.errors[i] = noBody(i, partId, "Nothing to round yet"); continue; }
            if (f.edges.empty()) { r.errors[i] = "Pick one or more edges"; continue; }
            part.settle();
            std::string error;
            const float size = std::max(0.01f, f.edgeSize), size2 = f.edgeTwo ? std::max(0.01f, f.edgeSize2) : -1;
            refs::EdgeResult now = track.findEdges(f.edges, std::max(1, f.body), part);
            r.picks[f.id] = now.stored;
            r.foundEdges[f.id] = now.found;
            now.lost.erase(std::remove_if(now.lost.begin(), now.lost.end(), [](const EdgeRef& e) { return Vector3Distance(e.a, e.b) < 0.01f; }), now.lost.end());  // crumbs: see edgeChains
            if (!now.lost.empty()) {
                r.lostEdges[f.id] = now.lost;
                int n = edgeCount(now.lost);
                r.errors[i] = (now.found.empty() ? (n == 1 ? std::string("Its edge is gone (") : std::string("Its edges are gone ("))
                                                 : std::to_string(n) + (n == 1 ? " of its edges is gone (" : " of its edges are gone (")) +
                              track.reason(now.lost[0]) + "). Edit it and click the edge again";
                if (now.found.empty()) continue;
                warn(i, r.errors[i]);
            }
            bool anyCut = false, anyFill = false;
            for (const EdgeRef& e : now.found) (e.concave ? anyFill : anyCut) = true;
            SolidKey key("round");
            key.add(part).add(size).add(size2).add(f.edgeTwo && f.holeFlip).add(f.edgeChamfer);  // (the part too: on round faces the rounding follows the faces beside the edge)
            for (const EdgeRef& e : now.found) addEdge(key, e);
            const std::vector<BodySolid> pieces = cache.tools(key, 2, {&part}, [&]() -> std::vector<Manifold> {
              return edgeRoundings(now.found, size, f.edgeChamfer, part, error, size2, f.holeFlip);
            });
            if (!error.empty()) { r.errors[i] = error; continue; }
            if (const float room = track.roomFor(now.found, f.edgeChamfer, partId, part); std::max(size, size2) > room * 1.0005f + 1e-3f && r.errors[i].empty()) {
                char most[32];
                std::snprintf(most, sizeof most, "%.2f", std::floor(room * 100) / 100);
                warn(i, std::string(f.edgeChamfer ? "The bevel" : "The radius") + " is too big for the faces beside these edges, so the part may come out wrong. There is room for " + most + " mm");
            }
            const BodySolid &cut = pieces[0], &fill = pieces[1];
            solids[f.id] = {cut, true};
            const BodySolid sharp = part;
            const auto makers = std::make_shared<const refs::Tracker::State>(track.state());
            if (anyFill) { part = cache.make(SolidKey("filled").add(part).add(fill).add(f.id), part.m + fill.m, {&part, &fill}); track.add(std::max(1, f.body), f.id, fill); }
            if (anyCut) { part = cache.make(SolidKey("rounded").add(part).add(cut).add(f.id), part.m - cut.m, {&part, &cut}); track.add(std::max(1, f.body), f.id, cut); }
            if (now.lost.empty() && r.errors[i].empty()) stage.rounded[partId] = {part.mark, sharp, makers, f.id, now.found};
            continue;
        }
        if (f.type == FeatureType::Flange || f.type == FeatureType::Bend) {
            // built together with its sheet (below), which also reports what is wrong with it
            int sx = doc.indexOf(f.sourceId);
            if (sx < 0 || sx > (int)i || doc.features[sx].type != FeatureType::SheetMetal) r.errors[i] = "The sheet it is on was deleted, or comes after it in the timeline";
            else if (doc.features[sx].suppressed) r.errors[i] = doc.features[sx].name + ", the sheet it is on, is switched off";
            continue;
        }
        if (f.type == FeatureType::Unfold || f.type == FeatureType::Refold) {
            const bool flat = f.type == FeatureType::Unfold;
            const int sx = doc.indexOf(f.sourceId);
            const auto place = stage.sheets.find(f.sourceId);
            if (sx < 0 || sx > (int)i || doc.features[sx].type != FeatureType::SheetMetal) { r.errors[i] = "The sheet it is for was deleted, or comes after it in the timeline"; continue; }
            if (place == stage.sheets.end() || blank(place->second.body)) { r.errors[i] = doc.features[sx].name + ", the sheet it is for, isn't there"; continue; }
            if (place->second.flat == flat) { r.errors[i] = doc.features[sx].name + (flat ? " lies flat already" : " is folded already. Unfold it first"); continue; }
            BodySolid& body = bodies[place->second.body];
            body.settle();
            sheet::Layout L;
            std::string err;
            if (!sheet::layout(doc, f.sourceId, L, err)) { r.errors[i] = err; continue; }
            const bool all = sheet::readCuts(L, body.m.Transform(refs::inverse(place->second.pose)), !flat);
            const Manifold m = sheet::solid(L, flat).Transform(place->second.pose);
            if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) { r.errors[i] = flat ? "Could not unfold the sheet" : "Could not fold the sheet"; continue; }
            place->second.flat = flat;
            const BodySolid now = m;
            body = now;
            made.insert(place->second.body);
            track.drop(place->second.body);
            track.add(place->second.body, f.id, now);
            solids[f.id] = {now, false};
            if (!all) warn(i, "What was added to the sheet can't be " + std::string(flat ? "unfolded" : "folded") + ", so it is left out. Do this step before adding to it");
            continue;
        }
        if (f.type == FeatureType::SheetMetal) {
            std::string err;
            if (f.convert) {
                Feature& to = doc.features[i];
                to.net = nullptr;
                if (blank(partId)) { r.errors[i] = noBody(i, partId, "The body it works on isn't there"); continue; }
                if (f.edges.empty()) { r.errors[i] = "Click a flat face of the solid: that one stays where it is"; continue; }
                part.settle();
                const refs::Tracker::Bodies mine = {{partId, &part.m}};
                std::vector<EdgeRef> stored = {f.edges[0]}, lost;
                EdgeRef& face = stored[0];
                refs::FaceHit hit;
                if (face.names.empty()) track.nameFace(face, face.a, face.n1, mine, false);
                if (!track.findFace(face, mine, hit)) {
                    r.errors[i] = "The face that stays is gone (" + track.reason(face) + "). Edit this and click another";
                    r.lostEdges[f.id] = {face};
                    continue;
                }
                sheet::ConvertWay way;
                const bool there = std::any_of(hit.tris.begin(), hit.tris.end(), [&](const std::array<Vector3, 3>& on) {  // where it was clicked, if that is still on it
                    for (int k = 0; k < 3; k++)
                        if (Vector3DotProduct(Vector3CrossProduct(Vector3Subtract(on[(k + 1) % 3], on[k]), Vector3Subtract(face.a, on[k])), hit.normal) < -1e-3f) return false;
                    return std::fabs(Vector3DotProduct(Vector3Subtract(face.a, on[0]), hit.normal)) < 0.01f;
                });
                if (!there) face.a = Vector3Scale(Vector3Add(Vector3Add(hit.tris[0][0], hit.tris[0][1]), hit.tris[0][2]), 1.0f / 3);
                face.b = face.a;
                way.at = v3(face.a);
                way.normal = v3(hit.normal);
                face.n1 = hit.normal;
                if (f.edges.size() > 1) {
                    const refs::EdgeResult open = track.findEdges(std::vector<EdgeRef>(f.edges.begin() + 1, f.edges.end()), partId, part.m);
                    for (const EdgeRef& e : open.found) way.rips.push_back({v3(e.a), v3(e.b)});
                    stored.insert(stored.end(), open.stored.begin(), open.stored.end());
                    lost = open.lost;
                }
                way.R = f.bendRadius; way.k = f.kFactor; way.gap = std::max(0.0f, f.cornerGap);
                way.reliefKind = f.reliefKind; way.reliefWidth = f.reliefWidth; way.reliefDepth = f.reliefDepth;
                r.picks[f.id] = stored;
                const std::shared_ptr<const sheet::Net> net = sheet::convert(part.m, track.wholeFaces(partId, part.m), way, err);
                if (!net) { r.errors[i] = err; continue; }
                to.net = r.nets[f.id] = net;
                to.sheetThickness = net->t;
                if (!lost.empty()) { r.lostEdges[f.id] = lost; warn(i, "A corner to rip is gone (" + track.reason(lost[0]) + ")"); }
                else if (net->faces.size() < 2 && net->lost > 0.01 * net->volume) warn(i, "Only this face became sheet: nothing beside it is as thick as it is");
                else if (net->lost > 0.01 * net->volume) {
                    const char* why = net->overlaps ? "it would lie on top of something else in the flat pattern. Click another corner to rip it open" : net->small ? "it is too small for the bend radius" : "it isn't as thick as the rest, or there is no bend to it";
                    warn(i, "Part of the solid is not in the sheet (" + std::to_string(std::max(1, (int)std::lround(100 * net->lost / net->volume))) + " %): " + why);
                }
            }
            sheet::Layout L;
            if (!sheet::layout(doc, f.id, L, err)) { r.errors[i] = err; continue; }
            for (auto& [id, e] : L.errors)
                if (int k = doc.indexOf(id); k >= 0) r.errors[k] = e;
            r.sheetEdges.insert(L.picks.begin(), L.picks.end());
            Manifold m = sheet::solid(L, f.sheetFlat);
            stage.sheets[f.id] = {partId, f.sheetFlat, mat3x4(manifold::la::identity)};
            if (m.Status() != Manifold::Error::NoError || m.IsEmpty()) { r.errors[i] = "Could not make the sheet"; continue; }
            const BodySolid plate = m;
            solids[f.id] = {plate, false};
            if (f.convert) {  // in the place of what it was made from
                part = plate;
                made.insert(partId);
                track.drop(partId);
            } else {
                addTo(partId, plate, f.id);
            }
            track.add(partId, f.id, plate);
            continue;
        }
        int si = doc.indexOf(f.sketchId);
        if (si < 0 || si >= (int)i || doc.features[si].type != FeatureType::Sketch) {
            r.errors[i] = noSketch(i, f.sketchId, "it was made from");
            continue;
        }
        std::string error;
        BodySolid solid;
        auto keepSkins = [&](const BodySolid& of) {
            if (of.mark->skins) for (auto& [mark, skin] : *of.mark->skins) r.skins[mark] = {f.id, skin};
        };
        // Makes the solid with `work`, unless it is there from an earlier build. `more`: what else it depends on besides this step and its sketch.
        Skins skins;  // of what `work` made
        auto solidBy = [&](const SolidKey& more, const std::vector<const BodySolid*>& from, const std::function<Manifold()>& work) {
            Manifold failed;
            const std::vector<BodySolid> one = cache.tools(SolidKey("step").add(stepKey(i)).add(stepKey(si)).add(more.text()), 1, from, [&]() -> std::vector<Manifold> {
                Manifold m = work();
                if (error.empty() && m.Status() == Manifold::Error::NoError && !m.IsEmpty()) return {m};
                failed = m;
                return {};
            });
            solid = one.empty() ? BodySolid(failed) : one[0];
            if (!skins.empty()) solid.mark->skins = std::make_shared<const Skins>(std::move(skins));
            keepSkins(solid);
        };
        if (f.type == FeatureType::Loft || f.type == FeatureType::Sweep) {
            int si2 = doc.indexOf(f.sketchId2);
            if (si2 < 0 || si2 >= (int)i || doc.features[si2].type != FeatureType::Sketch) {
                r.errors[i] = noSketch(i, f.sketchId2, f.type == FeatureType::Loft ? "it goes to" : "with its path");
                continue;
            }
            if (f.type == FeatureType::Loft) {
                std::vector<std::pair<const Feature*, int>> secs = {{&doc.features[si], f.shapeId}, {&doc.features[si2], f.shapeId2}};
                for (auto [sk, sh] : f.loftMore) {
                    int sx = doc.indexOf(sk);
                    secs.push_back({sx >= 0 && sx < (int)i && doc.features[sx].type == FeatureType::Sketch ? &doc.features[sx] : nullptr, sh});
                }
                SolidKey more("loft");
                for (auto& [sk, sh] : secs) more.add(sk ? stepKey(sk - doc.features.data()) : std::string()).add(sh);
                LoftWay way;
                way.closed = f.loftClosed;
                way.square[0] = f.loftStart != 0; way.square[1] = f.loftEnd != 0;
                way.pull[0] = f.loftPull1; way.pull[1] = f.loftPull2;
                for (auto [sk, sh] : f.loftRails) {
                    const int sx = doc.indexOf(sk);
                    const Shape* line = nullptr;
                    if (sx >= 0 && sx < (int)i) for (const Shape& s : doc.features[sx].shapes) if (s.id == sh) line = &s;
                    if (!line) { error = std::string(f.loftCentre ? "Its centre line is gone. Edit this and pick another" : "One of its rails is gone. Edit this and pick the rails again"); break; }
                    std::vector<Vector3> pts;
                    for (Vector2 p : shapeOutline(*line)) pts.push_back(doc.features[sx].plane.to3D(p));
                    if (f.loftCentre && shapeClosed(*line)) { error = "The centre line has to be open"; break; }
                    if (f.loftCentre) way.centre = pts;
                    else way.rails.push_back(pts);
                    more.add(stepKey(sx)).add(sh);
                }
                if (way.closed && !f.loftRails.empty()) error = "A closed loft can't follow rails or a centre line";
                if (!error.empty()) { r.errors[i] = error; continue; }
                std::string noHoles;
                const int holes = loftHoles(f, secs, noHoles);
                if (!noHoles.empty()) warn(i, noHoles);
                solidBy(more, {}, [&] { return makeLoft(secs, holes, way, error, &skins); });
            } else if (f.pipeD > 0) {
                solidBy(SolidKey("pipe").add(stepKey(si2)), {}, [&] {
                    float R = f.pipeD / 2;
                    Manifold pipe = makeSweep(f, doc.features[si], doc.features[si2], error, &skins, R);
                    if (error.empty() && f.pipeWall > 0) {
                        if (f.pipeWall >= R) error = "The wall is as thick as the pipe";
                        else {
                            Manifold bore = makeSweep(f, doc.features[si], doc.features[si2], error, &skins, R - f.pipeWall, 0.5f);
                            if (error.empty()) pipe = pipe - bore;
                        }
                    }
                    return pipe;
                });
            } else {
                solidBy(SolidKey("sweep").add(stepKey(si2)), {}, [&] { return makeSweep(f, doc.features[si], doc.features[si2], error, &skins); });
            }
        } else {
            if (f.type == FeatureType::Thread) {
                Feature now = f;
                if (f.threadFull && !blank(partId))
                    for (const Shape& c : doc.features[si].shapes)
                        if (c.id == f.shapeId && c.type == ShapeType::Circle) {
                            const SketchPlane& p = doc.features[si].plane;
                            now.distance = roundLength(part.m, p.to3D(c.pos), f.holeFlip ? p.n : Vector3Negate(p.n), c.diameter / 2);
                            if (now.distance <= 0) error = "The round face it was on is gone. Edit this and turn off Full length, or delete it";
                        }
                if (!error.empty()) { r.errors[i] = error; continue; }
                const bool groove = f.threadOnFace && !f.threadInside;
                const std::vector<BodySolid> both = cache.tools(SolidKey("thread").add(stepKey(i)).add(stepKey(si)).add(now.distance), 2, {}, [&]() -> std::vector<Manifold> {
                    // On a rod that was clicked only the groove is cut, so that a tube stays open and a flat side stays flat. The
                    // tops of the thread are a hair outside it: they are the rod's own surface, with no slivers where the two
                    // are divided differently.
                    Feature round = doc.features[si];
                    if (groove) for (Shape& c : round.shapes) if (c.id == f.shapeId) c.diameter = c.diameter * 1.0025f + 0.01f;
                    Manifold clear, m = makeThread(now, round, clear, error, &skins);
                    if (!error.empty()) return {};
                    if (groove && f.threadPlain) return {m, clear};
                    if (groove) return {m, clear - m};
                    return {m, clear};
                });
                if (!both.empty()) solid = both[0];
                if (!skins.empty() && !both.empty()) solid.mark->skins = std::make_shared<const Skins>(std::move(skins));
                keepSkins(solid);
                if (error.empty() && !f.threadInside) {
                    const BodySolid& clear = both[1];
                    if (blank(partId)) { r.errors[i] = noBody(i, partId, "Make the rod first (extrude the circle), then thread it"); continue; }
                    if (groove && f.threadPlain) {  // the rod stays as it is, but it is this step's now
                        const BodySolid skin = cache.make(SolidKey("skin").add(part).add(clear).add(f.id), (part.m ^ clear.m).AsOriginal(), {&part, &clear});
                        part = cache.make(SolidKey("threaded").add(part).add(clear).add(skin).add(f.id), part.m - clear.m + skin.m, {&part, &clear, &skin});
                        track.add(std::max(1, f.body), f.id, clear);
                        track.add(std::max(1, f.body), f.id, skin);
                        solids[f.id] = {skin, false};
                        continue;
                    }
                    if (groove) {
                        part = cache.make(SolidKey("grooved").add(part).add(clear).add(f.id), part.m - clear.m, {&part, &clear});
                        track.add(std::max(1, f.body), f.id, clear);
                        solids[f.id] = {clear, true};
                        continue;
                    }
                    part = cache.make(SolidKey("threaded").add(part).add(clear).add(solid).add(f.id), part.m - clear.m + solid.m, {&part, &clear, &solid});
                    track.add(std::max(1, f.body), f.id, clear);
                    track.add(std::max(1, f.body), f.id, solid);
                    solids[f.id] = {solid, false};
                    continue;
                }
            } else if (f.type == FeatureType::Rib) {
                part.settle();
                solidBy(SolidKey("rib").add(part), {&part}, [&] { return makeRib(f, doc.features[si], part, error); });
            } else {
                std::vector<Vector2> at;
                const bool placed = f.type == FeatureType::Hole && (!f.edges.empty() || !f.holeRound.empty());
                if (placed) {
                    std::vector<EdgeRef> stored, now, lost;
                    bool measured = false;  // is any hole measured from the edges?
                    for (int k = 0; k < holeCount(f); k++) measured = measured || !f.holeRound.count(holeShape(f, k));
                    for (size_t k = 0; measured && k < f.edges.size() && k < 2; k++) {
                        refs::EdgeResult hit;
                        for (auto& [id, b] : bodies) {  // a hole through every body: any of them can have the edge
                            if ((f.body != 0 && id != partId) || blank(id)) continue;
                            hit = track.findEdges({f.edges[k]}, id, b);
                            if (!hit.found.empty()) break;
                        }
                        if (hit.found.empty()) hit = beforeBends(i, f.edges[k]);
                        stored.push_back(hit.found.empty() || hit.stored.empty() ? f.edges[k] : hit.stored[0]);
                        if (hit.found.empty()) lost.push_back(f.edges[k]);
                        else now.push_back(hit.found[0]);
                    }
                    if (measured) r.picks[f.id] = stored;
                    r.foundEdges[f.id] = now;
                    if (!lost.empty()) {
                        r.lostEdges[f.id] = lost;
                        warn(i, "An edge it is measured from is gone (" + track.reason(lost[0]) + "). It stays where it was: edit it and pick another edge");
                    }
                    for (int k = 0; k < holeCount(f) && error.empty(); k++) {
                        const float off[2] = {k ? f.holeMore[k - 1].off1 : f.holeOff1, k ? f.holeMore[k - 1].off2 : f.holeOff2};
                        Vector2 spot{};
                        for (const Shape& s : doc.features[si].shapes) if (s.id == holeShape(f, k)) spot = s.pos;
                        if (auto on = f.holeRound.find(holeShape(f, k)); on != f.holeRound.end()) {
                            refs::Tracker::Bodies all;
                            for (auto& [id, b] : bodies) if (!blank(id)) { b.settle(); all.push_back({id, &b.m}); }  // (a lid's hole can be over a post of the box)
                            EdgeRef pick = on->second, is;
                            std::vector<std::pair<Vector3, Vector3>> curve;
                            Vector3 centre;
                            float radius;
                            if (!track.findEdge(pick, all, is, curve) || !circleIn(curve, {is.a, is.b}, doc.features[si].plane.n, centre, radius)) {
                                r.lostEdges[f.id].push_back(pick);
                                warn(i, "The round edge it is in the middle of is gone (" + track.reason(pick) + "). It stays where it was: edit it and place it again");
                                at.push_back(spot);
                                continue;
                            }
                            r.holeRound[f.id][on->first] = pick;
                            at.push_back(doc.features[si].plane.to2D(centre));
                            continue;
                        }
                        if (!f.edges.empty() && lost.empty()) holeFromEdges(now, off, doc.features[si].plane, spot, error);
                        at.push_back(spot);
                    }
                    if (!error.empty()) { r.errors[i] = error; continue; }
                    r.holeAt[f.id] = at;
                }
                double reach = 0;  // a thread right through is made as long as the part is deep there
                if (holeThreaded(f) && f.holeThrough) {
                    const SketchPlane& p = doc.features[si].plane;
                    const Vector3 dir = f.holeFlip ? p.n : Vector3Negate(p.n);
                    for (auto& [id, b] : bodies) {
                        if ((f.body != 0 && id != partId) || blank(id)) continue;
                        b.settle();
                        const manifold::Box box = b.m.BoundingBox();
                        const auto far = [](double n, double lo, double hi) { return n > 0 ? n * hi : n * lo; };
                        reach = std::max(reach, far(dir.x, box.min.x, box.max.x) + far(dir.y, box.min.y, box.max.y) + far(dir.z, box.min.z, box.max.z) - Vector3DotProduct(p.origin, dir));
                    }
                }
                Reach far;
                if (f.type == FeatureType::Extrude) {
                    far = reachOf(i, doc.features[si].plane, error);
                    if (!error.empty()) { r.errors[i] = error; continue; }
                }
                if (far.set) {  // made from where it starts, as if the sketch lay there
                    Feature g = f, sk = doc.features[si];
                    const Vector3 n = sk.plane.n;
                    sk.plane.origin = Vector3Add(sk.plane.origin, Vector3Scale(n, far.start));
                    g.distance = far.end - far.start;
                    g.symmetric = false;
                    if (sk.grip && f.startOffset == 0 && !f.twoSides) behind(g, sk);
                    SolidKey more("reach");
                    more.add(far.start).add(far.end).add(far.trim).add(far.curved).add(v3(far.at)).add(v3(far.n));
                    std::vector<const BodySolid*> from;
                    if (far.trim && far.curved) { from = {&bodies[far.body]}; more.add(*from[0]); }
                    solidBy(more, from, [&] {
                    Manifold solid = makeSolid(g, sk, error, &skins);
                    if (error.empty() && far.trim) {
                        const manifold::Box whole = solid.BoundingBox();
                        const Vector3 up = Vector3Scale(n, g.distance < 0 ? -1.0f : 1.0f);
                        if (!far.curved) {
                            const Vector3 keep = Vector3DotProduct(far.n, up) > 0 ? Vector3Negate(far.n) : far.n;
                            solid = solid.TrimByPlane(v3(keep), Vector3DotProduct(keep, far.at));
                        } else {
                            std::vector<Manifold> near;
                            const double from = Vector3DotProduct(sk.plane.origin, up);
                            for (const Manifold& lump : (solid - bodies[far.body].m).Decompose()) {  // up to the body, not what comes out behind it
                                double low = 1e300;
                                const manifold::MeshGL64 mesh = lump.GetMeshGL64();
                                for (size_t v = 0; v < mesh.vertProperties.size(); v += mesh.numProp)
                                    low = std::min(low, mesh.vertProperties[v] * up.x + mesh.vertProperties[v + 1] * up.y + mesh.vertProperties[v + 2] * up.z);
                                if (low < from + 1e-3) near.push_back(lump);
                            }
                            solid = Manifold::BatchBoolean(near, manifold::OpType::Add);
                        }
                        const manifold::Box now = solid.BoundingBox();
                        double top = -1e300, end = -1e300;
                        for (int k = 0; k < 8; k++) {
                            auto corner = [&](const manifold::Box& b) { return (k & 1 ? b.max.x : b.min.x) * up.x + (k & 2 ? b.max.y : b.min.y) * up.y + (k & 4 ? b.max.z : b.min.z) * up.z; };
                            top = std::max(top, corner(now));
                            end = std::max(end, corner(whole));
                        }
                        if (solid.IsEmpty() || top > end - 1e-3) error = "That face doesn't stop all of the shape. Click a bigger one, or a flat one";
                    }
                    return solid;
                    });
                    Feature& mine = doc.features[i];
                    mine.spanSet = true; mine.spanStart = far.start; mine.spanEnd = far.end;
                    r.spans[f.id] = {far.start, far.end};
                } else {
                    SolidKey more("solid");
                    more.add(placed).add(reach);
                    for (Vector2 q : at) more.add(q.x).add(q.y);
                    solidBy(more, {}, [&] {
                        return f.type == FeatureType::Hole ? makeHole(f, doc.features[si], placed ? &at : nullptr, reach, error, &skins)
                      : f.type == FeatureType::Coil ? makeCoil(f, doc.features[si], error, &skins)
                      : f.type == FeatureType::Extrude && doc.features[si].grip && !f.symmetric ? gripped(f, doc.features[si], error, &skins)
                                                    : makeSolid(f, doc.features[si], error, &skins);
                    });
                }
            }
        }
        if (!error.empty()) { r.errors[i] = error; continue; }
        if (solid.m.Status() != Manifold::Error::NoError || solid.m.IsEmpty()) {
            r.errors[i] = "Could not make a solid from this shape";
            continue;
        }
        bool cut = f.cut || f.type == FeatureType::Hole || f.type == FeatureType::Thread;
        solids[f.id] = {solid, cut};
        if (cut) {
            if (f.body == 0 ? !anyBody() : blank(partId)) { r.errors[i] = noBody(i, f.body, "Nothing to cut yet"); continue; }
            cutFrom(f, solid);
            if (f.type == FeatureType::Hole && f.holeRoof && !holeThreaded(f) && si >= 0 && std::fabs(doc.features[si].plane.n.y) > 0.8661f)
                warn(i, "This hole goes up and down, so it prints well as it is: it is left round");
            if (f.type == FeatureType::Hole && f.holeType && r.errors[i].empty()) {
                float dia = f.holeDia;
                if (si >= 0 && dia <= 0) for (const Shape& c : doc.features[si].shapes) if (c.id == f.shapeId) dia = c.diameter;
                if (f.holeD2 <= dia) warn(i, f.holeType == 1 ? "The counterbore is not wider than the hole, so it does nothing" : f.holeType == 3 ? "The nut is not wider than the hole, so it has nothing to rest on" : "The countersink is not wider than the hole, so it does nothing");
            }
        } else {
            addTo(partId, solid, f.id);
            track.add(partId, f.id, solid);
        }
    }
    if (start < count) holdTogether(count - 1);
    g_step = (int)count;
    if (memory) {
        keepStage(count);
        // The program now puts what was found out about picked faces into the document (rememberPicks). That
        // doesn't change the part, so remember the features the way they will be.
        Document after = original;
        rememberPicks(after, r);
        std::set<int> told;
        auto tell = [&](const auto& list) { for (const auto& entry : list) told.insert(entry.first); };
        tell(r.sketchPlanes); tell(r.sketches); tell(r.picks); tell(r.holeRound); tell(r.jointHinges);
        for (auto& [id, at] : r.holeAt) if (const Feature* h = after.find(id)) told.insert(h->sketchId);
        keysFor(run.keys, after, [&](size_t k) { return told.count(after.features[k].id) > 0; });
        run.solids = solids;
        run.result = r;
        // A shorter version of a design that is remembered (the part before the feature being edited) adds nothing.
        auto starts = [](const BuildMemory::Run& a, const BuildMemory::Run& b) {  // does a start with b, stages included?
            return a.previewShell == b.previewShell && a.fonts == b.fonts && a.units == b.units && a.keys.size() >= b.keys.size() &&
                   std::equal(b.keys.begin(), b.keys.end(), a.keys.begin()) && a.stages.count(b.keys.size());
        };
        std::vector<BuildMemory::Run>& runs = memory->runs;
        bool known = false;
        for (const BuildMemory::Run& old : runs) known = known || starts(old, run);
        if (!known) {
            // it takes the place of the run it carried on from; otherwise the oldest of three goes
            size_t best = 0, at = runs.size();
            for (size_t k = 0; k < runs.size(); k++) {
                size_t same = 0;
                while (same < runs[k].keys.size() && same < run.keys.size() && runs[k].keys[same] == run.keys[same]) same++;
                if (same > best) { best = same; at = k; }
            }
            if (at == runs.size() && runs.size() >= 3) at = 0;
            if (at < runs.size()) runs.erase(runs.begin() + at);
            runs.push_back(std::move(run));
        }
    }
    // Open the hinges: the last joint first (a hinged part on a hinged lid swings on the closed lid,
    // then the lid swings and takes it along).
    for (auto it = swings.rbegin(); it != swings.rend(); ++it) {
        if (const Feature* j = doc.find(it->joint); j && doc.sameUnit(it->body, j->sourceId)) continue;  // held still by a rigid group
        std::vector<int> moving = doc.together(it->body);
        for (size_t k = 0; k < moving.size() && k < 64; k++)
            for (auto& [child, parent] : jointParent)
                if (parent == moving[k])
                    for (int c : doc.together(child))
                        if (std::find(moving.begin(), moving.end(), c) == moving.end()) moving.push_back(c);
        const manifold::mat3x4& t = it->by;
        Matrix sm = rayMatrix(t);
        for (int b : moving) {
            auto bb = bodies.find(b);
            if (bb == bodies.end()) continue;
            bb->second = moveBy(bb->second, t);
            moveSheet(b, t);
            auto pose = r.bodyPose.find(b);
            r.bodyPose[b] = MatrixMultiply(pose != r.bodyPose.end() ? pose->second : MatrixIdentity(), sm);
        }
    }
    r.jointCarried = stage.jointCarried;
    for (const Feature& f : doc.features) {  // sheets that are shown flat
        auto place = stage.sheets.find(f.id);
        if (f.type != FeatureType::SheetMetal || !f.flatView || f.suppressed || place == stage.sheets.end() || place->second.flat || blank(place->second.body)) continue;
        BodySolid& body = bodies[place->second.body];
        body.settle();
        sheet::Layout L;
        std::string err;
        if (!sheet::layout(doc, f.id, L, err)) continue;
        sheet::readCuts(L, body.m.Transform(refs::inverse(place->second.pose)), false);
        const BodySolid flat = sheet::solid(L, true).Transform(place->second.pose);
        if (flat.m.IsEmpty()) continue;
        body = flat;
        place->second.flat = true;
        track.drop(place->second.body);
        track.add(place->second.body, f.id, flat);
    }
    r.sheets = stage.sheets;
    for (const Feature& f : doc.features) {  // where the inserted designs ended up
        if (f.type != FeatureType::Import || f.parts.empty() || f.suppressed) continue;
        manifold::mat3x4 went;
        if (!track.poseOf(f.parts[0].body, f.id, went)) continue;
        const float turn = std::fmod(f.angle, 360.0f) * DEG2RAD, s = f.scale > 0 ? f.scale : 1;
        const Matrix spun = f.moveAxis == 0 ? MatrixRotateX(turn) : f.moveAxis == 1 ? MatrixRotateY(turn) : MatrixRotateZ(turn);
        r.partPose[f.id] = MatrixMultiply(MatrixMultiply(MatrixMultiply(MatrixScale(s, s, s), spun), MatrixTranslate(f.move.x, f.move.y, f.move.z)), rayMatrix(went));
    }
    settleBodies();
    std::vector<std::pair<int, BodySolid*>> fresh;  // bodies that weren't shown before
    for (auto& [id, b] : bodies)
        if (!b.mark->shown && !b.m.IsEmpty())  // (a mark is for one body only: its number is in the keys)
            fresh.push_back({id, &b});
    sideBySide(fresh.size(), [&](size_t k) {
        auto one = std::make_shared<BuildResult>();
        finish(fresh[k].second->m, *one, fresh[k].first, track);
        fresh[k].second->mark->shown = one;
    });
    if (faces) {
        fresh.clear();
        for (auto& [id, b] : bodies)
            if (!b.mark->faces && !b.m.IsEmpty()) fresh.push_back({id, &b});
        sideBySide(fresh.size(), [&](size_t k) { fresh[k].second->mark->faces = std::make_shared<std::vector<int>>(track.facesApart(fresh[k].first, fresh[k].second->m)); });
    }
    size_t tris = 0;
    int faceCount = 0;
    for (auto& [id, b] : bodies) tris += b.mark->shown ? b.mark->shown->tris.size() : 0;
    r.tris.reserve(tris);
    for (auto& [id, b] : bodies) {
        const size_t before = r.tris.size();
        if (b.mark->shown) addShown(*b.mark->shown, r);
        if (!faces || r.tris.size() == before) continue;
        const int next = faceCount;
        for (int k : *b.mark->faces) { r.triFace.push_back(k + next); faceCount = std::max(faceCount, k + next + 1); }
    }
    r.lookFaces.clear();
    auto lookFace = [&](const EdgeRef& pick, int body) {
        BuildResult::LookFace l;
        l.pick = pick;
        if (auto b = bodies.find(body); b != bodies.end() && !b->second.m.IsEmpty()) {
            const refs::Tracker::Bodies mine = {{body, &b->second.m}};
            refs::FaceHit hit;
            if (l.pick.names.empty()) track.nameFace(l.pick, pick.a, pick.n1, mine, false);
            if (track.findFace(l.pick, mine, hit)) {
                l.middle = l.on = hit.centre;
                l.normal = hit.normal;
                l.found = true;
                float most = 0;  // (the middle of a ring isn't on it: the middle of its biggest triangle is)
                for (const auto& t : hit.tris)
                    if (const float a = Vector3Length(Vector3CrossProduct(Vector3Subtract(t[1], t[0]), Vector3Subtract(t[2], t[0]))); a > most) {
                        most = a;
                        l.on = Vector3Scale(Vector3Add(Vector3Add(t[0], t[1]), t[2]), 1.0f / 3);
                    }
            }
        }
        r.lookFaces.push_back(l);
    };
    for (const RenderFace& f : doc.render.faces) lookFace(f.face, f.body);
    for (const RenderDecal& d : doc.render.decals) lookFace(d.face, d.body);
    auto kept = std::make_shared<BodySolids>();
    for (auto& [id, b] : bodies)
        if (!b.empty()) kept->bodies[id] = b;
    r.solids = kept;
    if (memory) {
        if (count && !doc.features[count - 1].suppressed) {
            memory->whole.clear();
            for (auto& [id, b] : bodies) memory->whole.push_back(b);
        }
        cache.tidy();
    }
    if (!careful)
        for (int id : made)
            if (!kept->bodies.count(id)) return buildSteps(original, nullptr, true, faces);  // cut away completely somewhere: say where
    return r;
}

bool flatPattern(const Document& doc, const BuildResult& r, int sheetId, sheet::Layout& out, std::string& error, std::string& note) {
    note.clear();
    if (!sheet::layout(doc, sheetId, out, error)) return false;
    auto place = r.sheets.find(sheetId);
    if (place == r.sheets.end() || !r.solids) { note = "Its body was scaled or is gone, so holes made later are not in it"; return true; }
    auto body = r.solids->bodies.find(place->second.body);
    if (body == r.solids->bodies.end()) { note = "Its body is gone, so holes made later are not in it"; return true; }
    const Manifold& solid = body->second;
    if (!sheet::readCuts(out, solid.Transform(refs::inverse(place->second.pose)), place->second.flat)) note = "What was added to the sheet is not in it";
    return true;
}

// A step can be more than the libraries below can take: numbers that are far too large, or not enough memory for all its
// copies. Then it gets an error like any other step that can't be made, and the part is built without it.
static BuildResult buildSafely(const Document& doc, BuildMemory* memory, bool faces) {
    std::string why;
    // The step that failed when only the first `count` are there (-1 = none, `count` = found out after the last one)
    auto attempt = [&](const Document& d, BuildMemory* mem, BuildResult& r) {
        g_step = 0;
        try {
            r = buildSteps(d, mem, false, faces);
            return -1;
        } catch (const std::bad_alloc&) {
            why = "There isn't enough memory for this step. Try fewer copies or less detail";
        } catch (const std::exception& e) {
            std::fprintf(stderr, "step %d: %s\n", g_step + 1, e.what());
            why = "This step can't be worked out. Its numbers may be far too large";
        }
        return g_step;
    };
    BuildResult r;
    int at = attempt(doc, memory, r);
    if (at < 0) return r;
    std::map<int, std::string> failed;
    Document rest = doc;
    const int count = (int)doc.features.size();
    while (at >= 0) {
        if (at >= count) {  // much is worked out later than its step: find the shortest part that goes wrong
            int good = 0, bad = count;
            while (bad - good > 1) {
                const int n = (good + bad) / 2;
                Document some = rest;
                some.features.resize(n);
                const int k = attempt(some, nullptr, r);
                if (k < 0) good = n;
                else bad = n;
            }
            at = bad - 1;
        }
        if (at < 0 || rest.features[at].suppressed) throw std::runtime_error("the part can't be built");
        rest.features[at].suppressed = true;
        failed[at] = why;
        r = BuildResult{};
        at = attempt(rest, memory, r);
    }
    for (const auto& [i, text] : failed) r.errors[i] = text;
    return r;
}

static bool gripped(const Feature& f) { return f.type == FeatureType::Extrude && f.knurl > 1e-3f; }

static std::map<int, ThreadInfo> threadsOf(const Document& doc) {
    std::map<int, ThreadInfo> out;
    for (const Feature& f : doc.features) {
        if (f.suppressed) continue;
        ThreadInfo t;
        if (holeThreaded(f) || f.type == FeatureType::Thread) {
            t.pitch = f.pitch;
            t.inside = f.type == FeatureType::Hole || f.threadInside;
            t.d = f.type == FeatureType::Hole ? f.holeDia : 0;
            if (const Feature* sketch = t.d > 0 ? nullptr : doc.find(f.sketchId))
                for (const Shape& s : sketch->shapes) if (s.id == f.shapeId) t.d = s.diameter;
            if (f.type == FeatureType::Thread && f.threadOnFace) {  // (its circle is the hole: 6.8 mm for M8)
                if (f.threadInside) t.d += f.pitch;
                if (std::fabs(t.d - std::round(t.d)) < 0.16f) t.d = std::round(t.d);
            }
            if (t.d <= 0) continue;
        } else if (f.type == FeatureType::Hole && f.holeKind == 3 && f.holeScrew >= 0 && f.holeScrew < kScrewCount) {
            t.note = std::string("INSERT ") + kScrewNames[f.holeScrew];
        } else if (gripped(f)) {
            t.inside = false;
            t.note = "KNURLED";
            for (const Shape& s : doc.find(f.sketchId) ? doc.find(f.sketchId)->shapes : std::vector<Shape>{}) if (s.id == f.shapeId) t.knurl = 2 * PI * s.diameter / 2 / gripTeeth(s.diameter / 2, f.knurl);
            t.straight = f.knurlStraight;
        } else continue;
        out[f.id] = t;
    }
    return out;
}

BuildResult buildModel(const Document& doc, BuildMemory* memory) {
    BuildResult r = buildSafely(doc, memory, false);
    r.threads = threadsOf(doc);
    if (std::none_of(doc.features.begin(), doc.features.end(), [](const Feature& f) { return f.type == FeatureType::Joint && f.closes && !f.suppressed; })) return r;
    // Joints in a ring: when the last one doesn't meet, the others are set so that it does, and it is built again.
    Document now = doc;
    rememberPicks(now, r);
    JointValues change;
    std::vector<int> open;
    if (closeLoops(now, r, change, open)) {
        for (auto [key, v] : change)
            if (Feature* j = now.find(dofJoint(key))) setRest(*j, dofWay(key), v);
        r = buildSafely(now, memory, false);
        r.threads = threadsOf(doc);
        r.loopRest = change;
    }
    for (int id : open) {
        const int i = doc.indexOf(id);
        if (i < 0 || i >= (int)r.errors.size() || !r.errors[i].empty()) continue;
        r.warned[id] = r.errors[i] = "The loop can't close: with these sizes the two faces never meet, however the other joints stand";
    }
    return r;
}

bool hasThreads(const Document& doc) {
    return std::any_of(doc.features.begin(), doc.features.end(), [](const Feature& f) { return !f.suppressed && (holeThreaded(f) || f.type == FeatureType::Thread || gripped(f)); });
}

BuildResult buildPlainThreads(const Document& doc, const BuildResult& real, BuildMemory* memory) {
    if (!hasThreads(doc)) return real;
    Document plain = doc;
    for (Feature& f : plain.features) f.threadPlain = holeThreaded(f) || f.type == FeatureType::Thread || gripped(f);
    const int preview = g_previewShell;
    g_previewShell = -1;
    BuildResult r = buildModel(plain, memory);
    g_previewShell = preview;
    if (r.bodyIds != real.bodyIds || r.errors.size() != real.errors.size()) return real;  // something is made from the turns themselves
    // A pick on an edge of the turns is gone here, and what hung on it stays where it was: fine, as long as the part is as big
    const float slack = std::max(0.05f, Vector3Distance(real.boundsMin, real.boundsMax) * 5e-3f);
    for (size_t i = 0; i < r.errors.size(); i++)
        if (r.errors[i] != real.errors[i] && !r.warning(i, doc.features[i].id)) return real;
    if (Vector3Distance(r.boundsMin, real.boundsMin) > slack || Vector3Distance(r.boundsMax, real.boundsMax) > slack) return real;
    return r;
}

Feature stepFeature(const step::Solid& s, const std::string& file) {
    Feature f;
    f.type = FeatureType::Import;
    std::vector<uint32_t> faces;
    for (int k : s.triSurface) faces.push_back(k < 0 ? Feature::kNoFace : (uint32_t)k);
    f.meshVerts    = std::vector<float>(s.verts.begin(), s.verts.end());
    f.meshTris     = s.tris;
    f.meshFaces    = std::move(faces);
    f.meshSurfaces = step::packSurfaces(s.surfaces);
    f.meshFile     = file;
    f.meshPlace    = false;  // parts of an assembly keep their places
    return f;
}

bool meshFeature(MeshBody part, const std::string& file, Feature& f) {
    RepairReport repair;
    if (!repairMesh(part.mesh, repair)) return false;
    f = {};
    f.type = FeatureType::Import;
    f.meshFile = file;
    f.meshFixed = repair.text();
    // Most files are in mm. A part smaller than 3 mm across was most likely saved in inches or metres.
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t k = 0; k < part.mesh.verts.size(); k++) {
        lo[k % 3] = std::min(lo[k % 3], part.mesh.verts[k]);
        hi[k % 3] = std::max(hi[k % 3], part.mesh.verts[k]);
    }
    const float span = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    if (isMeshName(file) && lib::lower(file.substr(file.size() - 4)) != ".3mf") f.scale = span > 0 && span < 0.5f ? 1000.0f : span > 0 && span < 3 ? 25.4f : 1.0f;  // (3MF says its unit)
    straightenMesh(part.mesh, f.scale);
    f.meshVerts = std::move(part.mesh.verts);
    f.meshTris  = std::move(part.mesh.tris);
    return true;
}

std::vector<step::Solid> stepBodies(const Document& doc, const BuildResult& r, const std::set<int>& which) {
    std::vector<step::Solid> out;
    if (!r.solids) return out;
    std::map<int64_t, std::vector<step::Surface>> given;  // the surfaces that came with each opened file, and those of each skin
    for (auto& [id, body] : r.solids->bodies) {
        if (!which.empty() && !which.count(id)) continue;
        step::Solid s;
        s.name  = doc.bodyName(id);
        s.color = doc.bodyColor(id);
        manifold::MeshGL64 mesh = body.GetMeshGL64();
        // one number per corner: the mesh has more than one where different features meet
        const size_t corners = mesh.NumVert();
        std::vector<uint64_t> same(corners);
        std::iota(same.begin(), same.end(), 0);
        for (size_t k = 0; k < mesh.mergeFromVert.size(); k++) same[mesh.mergeFromVert[k]] = mesh.mergeToVert[k];
        for (size_t v = 0; v < corners; v++) while (same[v] != same[same[v]]) same[v] = same[same[v]];
        std::vector<uint32_t> number(corners, 0);
        for (size_t v = 0; v < corners; v++) {
            if (same[v] != v) continue;
            number[v] = (uint32_t)(s.verts.size() / 3);
            const double* p = &mesh.vertProperties[v * mesh.numProp];
            s.verts.insert(s.verts.end(), {p[0], -p[2], p[1]});  // our world is Y-up, files are Z-up
        }
        for (uint64_t v : mesh.triVerts) s.tris.push_back(number[same[v]]);
        s.triSurface.assign(s.tris.size() / 3, -1);
        for (size_t run = 0; run < mesh.runOriginalID.size() && run + 1 < mesh.runIndex.size(); run++) {
            if (mesh.faceID.size() != s.triSurface.size()) continue;
            auto mark = r.importMarks.find(mesh.runOriginalID[run]);
            auto worn = r.skins.find(mesh.runOriginalID[run]);
            const Feature* f = mark == r.importMarks.end() ? nullptr : doc.find(mark->second);
            const Skin* skin = worn == r.skins.end() ? nullptr : worn->second.second.get();
            if (!skin && (!f || f->meshSurfaces.empty())) continue;
            auto [known, fresh] = given.insert({skin ? -(int64_t)mesh.runOriginalID[run] : f->id, {}});
            if (fresh) known->second = skin ? skin->surfaces() : step::unpackSurfaces(f->meshSurfaces);
            const std::vector<step::Surface>& from = known->second;
            // from the file it came from (Z-up, before scaling), or the mesh it was made as (Y-up), through all its moves to the file being written
            const double* t = mesh.runTransform.size() >= 12 * (run + 1) ? &mesh.runTransform[12 * run] : nullptr;
            const double size = !skin && f->scale > 0 ? f->scale : 1;
            auto turn = [&](const double q[3], double to[3], bool shift) {
                double p[3] = {q[0], skin ? q[1] : q[2], skin ? q[2] : -q[1]}, m[3];
                for (double& x : p) x *= shift ? size : 1;
                if (t) for (int k = 0; k < 3; k++) m[k] = t[k] * p[0] + t[3 + k] * p[1] + t[6 + k] * p[2] + (shift ? t[9 + k] : 0);
                else for (int k = 0; k < 3; k++) m[k] = p[k];
                to[0] = m[0]; to[1] = -m[2]; to[2] = m[1];
            };
            std::map<uint64_t, int> moved;
            for (size_t tri = mesh.runIndex[run] / 3; tri < mesh.runIndex[run + 1] / 3; tri++) {
                uint64_t face = mesh.faceID[tri];
                if (face >= from.size() || (skin && from[face].type == step::Surface::Other)) continue;
                auto [at, first] = moved.insert({face, (int)s.surfaces.size()});
                if (first) {
                    step::Surface g = from[face];
                    turn(from[face].at, g.at, true);
                    turn(from[face].axis, g.axis, false);
                    double grown = std::sqrt(g.axis[0] * g.axis[0] + g.axis[1] * g.axis[1] + g.axis[2] * g.axis[2]);
                    if (grown > 1e-12) for (double& x : g.axis) x /= grown;
                    if (g.type != step::Surface::Cone) g.r *= size * grown;
                    g.r2 *= size * grown;
                    step::moveShape(g, [&](double* q) { double p[3] = {q[0], q[1], q[2]}; turn(p, q, true); });
                    s.surfaces.push_back(g);
                }
                s.triSurface[tri] = at->second;
            }
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<Polygon2> sectionLoops(const BuildResult& r, int axis, float offset) {
    std::vector<Polygon2> out;
    if (!r.solids) return out;
    SketchPlane p = axis == 0 ? rightPlane() : axis == 1 ? topPlane() : frontPlane();
    // turn the part so the plane's u, v, n become x, y, z, then slice at z = offset
    mat3x4 m(manifold::vec3(p.u.x, p.v.x, p.n.x), manifold::vec3(p.u.y, p.v.y, p.n.y), manifold::vec3(p.u.z, p.v.z, p.n.z), manifold::vec3(0, 0, 0));
    std::vector<manifold::CrossSection> parts;
    for (const auto& [id, b] : r.solids->bodies) {
        if (b.IsEmpty()) continue;
        manifold::Polygons polys = b.Transform(m).Slice(offset);
        if (!polys.empty()) parts.push_back(manifold::CrossSection(polys, manifold::CrossSection::FillRule::Positive));
    }
    if (parts.empty()) return out;
    manifold::CrossSection all = manifold::CrossSection::BatchBoolean(parts, manifold::OpType::Add);
    for (const auto& sp : all.ToPolygons()) {
        Polygon2 q;
        for (auto v : sp) q.push_back({(float)v.x, (float)v.y});
        if (q.size() >= 3) out.push_back(q);
    }
    return out;
}

CutFace cutFace(const BuildResult& r, int body, Vector3 n, float at) {
    CutFace out;
    if (!r.solids) return out;
    const auto it = r.solids->bodies.find(body);
    if (it == r.solids->bodies.end() || it->second.IsEmpty()) return out;
    const Vector3 u = Vector3Normalize(Vector3Perpendicular(n)), v = Vector3CrossProduct(n, u);
    const mat3x4 m(manifold::vec3(u.x, v.x, n.x), manifold::vec3(u.y, v.y, n.y), manifold::vec3(u.z, v.z, n.z), manifold::vec3(0, 0, 0));
    const manifold::Polygons polys = it->second.Transform(m).Slice(at);
    std::vector<Vector3> corners;
    for (const auto& loop : polys) {
        const size_t first = corners.size();
        for (auto p : loop) corners.push_back(Vector3Add(Vector3Scale(n, at), Vector3Add(Vector3Scale(u, (float)p.x), Vector3Scale(v, (float)p.y))));
        for (size_t k = 0; k < loop.size(); k++) out.lines.push_back({corners[first + k], corners[first + (k + 1) % loop.size()]});
    }
    for (auto t : manifold::Triangulate(polys))
        for (int k : {0, 1, 2, 0, 2, 1}) out.tris.push_back(corners[t[k]]);
    return out;
}

SectionCut sectionCut(const BuildResult& r, const std::set<int>& skip, Vector3 point, Vector3 u, Vector3 v, Vector3 dir) {
    SectionCut out;
    if (!r.solids) return out;
    // u, v and "towards the viewer" become x, y, z; the cut is then at one height
    mat3x4 m(manifold::vec3(u.x, v.x, -dir.x), manifold::vec3(u.y, v.y, -dir.y), manifold::vec3(u.z, v.z, -dir.z), manifold::vec3(0, 0, 0));
    double at = Vector3DotProduct(dir, point);
    for (const auto& [id, b] : r.solids->bodies) {
        if (b.IsEmpty() || skip.count(id)) continue;
        std::vector<Triangle3> t = trianglesOf(b.TrimByPlane(manifold::vec3(dir.x, dir.y, dir.z), at));
        out.triBody.insert(out.triBody.end(), t.size(), id);
        out.tris.insert(out.tris.end(), t.begin(), t.end());
        manifold::Polygons polys = b.Transform(m).Slice(-at);
        std::vector<Polygon2> loops;
        for (const auto& sp : manifold::CrossSection(polys, manifold::CrossSection::FillRule::Positive).ToPolygons()) {
            Polygon2 q;
            for (auto p : sp) q.push_back({(float)p.x, (float)p.y});
            if (q.size() >= 3) loops.push_back(q);
        }
        if (!loops.empty()) out.faces.push_back({id, loops});
    }
    return out;
}

static Manifold below(const Manifold& body, const SketchPlane& p) {
    return body.TrimByPlane(manifold::vec3(-p.n.x, -p.n.y, -p.n.z), -Vector3DotProduct(p.n, p.origin));
}

BuildResult halfModel(const BuildResult& r, const SketchPlane& plane, const std::set<int>& skip) {
    BuildResult out;
    if (!r.solids) return out;
    const Document none;
    const refs::Tracker track(none);
    for (const auto& [id, b] : r.solids->bodies) {
        if (b.IsEmpty() || skip.count(id) || b.NumTri() > 300000) continue;
        // What only stands on the plane leaves shavings under it, from rounding: they are not a cut through the part
        std::vector<Manifold> pieces;
        for (const Manifold& piece : below(b, plane).Decompose()) {
            double deep = 0;
            const manifold::MeshGL m = piece.GetMeshGL();
            for (size_t v = 0; v < m.NumVert(); v++)
                deep = std::max(deep, (double)Vector3DotProduct(Vector3Subtract(plane.origin, {m.vertProperties[v * m.numProp], m.vertProperties[v * m.numProp + 1], m.vertProperties[v * m.numProp + 2]}), plane.n));
            if (deep > 0.01) pieces.push_back(piece);
        }
        if (!pieces.empty()) finish(Manifold::Compose(pieces), out, id, track);
    }
    return out;
}

std::vector<Gap> findGaps(const BuildResult& r, double searchLength) {
    std::vector<Gap> out;
    if (!r.solids) return out;
    std::vector<std::pair<int, const Manifold*>> list;
    for (const auto& [id, b] : r.solids->bodies)
        if (!b.IsEmpty()) list.push_back({id, &b});
    for (size_t i = 0; i < list.size(); i++)
        for (size_t j = i + 1; j < list.size(); j++) {
            if (!(*list[i].second ^ *list[j].second).IsEmpty()) continue;  // they overlap: that is interference, not a gap
            double g = list[i].second->MinGap(*list[j].second, searchLength);
            if (g > 1e-6 && g < searchLength) out.push_back({list[i].first, list[j].first, g});
        }
    return out;
}

// ---------------------------------------------------------------------------------------------------
// Wall thickness: a ray from each triangle's middle goes inwards; the first surface it meets within
// maxDist is the far side of the wall. Triangles are put in a grid so each ray only tests its neighbours.
std::vector<float> wallThickness(const BuildResult& r, float maxDist, std::vector<int>* across) {
    size_t n = r.tris.size();
    std::vector<float> out(n, maxDist);
    if (across) across->assign(n, -1);
    if (n == 0 || maxDist <= 0) return out;
    Vector3 lo = r.boundsMin, hi = r.boundsMax;
    float diag = Vector3Distance(lo, hi);
    float cell = std::max({maxDist, diag / 96.0f, 1e-3f});
    int nx = std::max(1, (int)std::ceil((hi.x - lo.x) / cell) + 1), ny = std::max(1, (int)std::ceil((hi.y - lo.y) / cell) + 1),
        nz = std::max(1, (int)std::ceil((hi.z - lo.z) / cell) + 1);
    auto idx = [&](int x, int y, int z) { return ((size_t)z * ny + y) * nx + x; };
    auto cellOf = [&](float v, float l, int count) { return std::clamp((int)std::floor((v - l) / cell), 0, count - 1); };
    std::vector<std::vector<int>> grid((size_t)nx * ny * nz);
    for (size_t t = 0; t < n; t++) {
        const Triangle3& tr = r.tris[t];
        Vector3 a = Vector3Min(tr.a, Vector3Min(tr.b, tr.c)), b = Vector3Max(tr.a, Vector3Max(tr.b, tr.c));
        for (int z = cellOf(a.z, lo.z, nz); z <= cellOf(b.z, lo.z, nz); z++)
            for (int y = cellOf(a.y, lo.y, ny); y <= cellOf(b.y, lo.y, ny); y++)
                for (int x = cellOf(a.x, lo.x, nx); x <= cellOf(b.x, lo.x, nx); x++) grid[idx(x, y, z)].push_back((int)t);
    }
    std::vector<size_t> stamp(n, (size_t)-1);
    for (size_t t = 0; t < n; t++) {
        const Triangle3& tr = r.tris[t];
        Vector3 c = Vector3Scale(Vector3Add(tr.a, Vector3Add(tr.b, tr.c)), 1.0f / 3);
        Vector3 d = Vector3Negate(tr.normal);
        Vector3 end = Vector3Add(c, Vector3Scale(d, maxDist));
        Vector3 a = Vector3Min(c, end), b = Vector3Max(c, end);
        float best = maxDist;
        for (int z = cellOf(a.z, lo.z, nz); z <= cellOf(b.z, lo.z, nz); z++)
            for (int y = cellOf(a.y, lo.y, ny); y <= cellOf(b.y, lo.y, ny); y++)
                for (int x = cellOf(a.x, lo.x, nx); x <= cellOf(b.x, lo.x, nx); x++)
                    for (int o : grid[idx(x, y, z)]) {
                        if ((size_t)o == t || stamp[o] == t) continue;
                        stamp[o] = t;
                        const Triangle3& q = r.tris[o];
                        // the far side of the wall faces away from us (its outside points the way the ray goes)
                        if (Vector3DotProduct(q.normal, d) <= 0) continue;
                        // Moller-Trumbore
                        Vector3 e1 = Vector3Subtract(q.b, q.a), e2 = Vector3Subtract(q.c, q.a);
                        Vector3 pv = Vector3CrossProduct(d, e2);
                        float det = Vector3DotProduct(e1, pv);
                        if (std::fabs(det) < 1e-12f) continue;
                        float inv = 1.0f / det;
                        Vector3 tv = Vector3Subtract(c, q.a);
                        float u = Vector3DotProduct(tv, pv) * inv;
                        if (u < -1e-5f || u > 1 + 1e-5f) continue;
                        Vector3 qv = Vector3CrossProduct(tv, e1);
                        float v = Vector3DotProduct(d, qv) * inv;
                        if (v < -1e-5f || u + v > 1 + 1e-5f) continue;
                        float dist = Vector3DotProduct(e2, qv) * inv;
                        if (dist > 1e-4f && dist < best) { best = dist; if (across) (*across)[t] = o; }
                    }
        out[t] = best;
    }
    return out;
}
