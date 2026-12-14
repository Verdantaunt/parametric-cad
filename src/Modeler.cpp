#include "Modeler.h"
#include "raymath.h"

#include <manifold/cross_section.h>
#include <manifold/manifold.h>

#include <cmath>
#include <algorithm>
#include <map>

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

static Manifold makeSolid(const Feature& f, const Feature& sketch, std::string& error) {
    Polygon2 outer;
    std::vector<Polygon2> holes;
    if (!regionFor(sketch, f.shapeId, outer, holes)) {
        error = "The shape it uses is gone or not closed";
        return Manifold();
    }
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
        if (fancy) {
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
            double depth = f.shellOpenEnd ? total - t + 1.0 : total - 2 * t;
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
                float pre = t * std::tan(f.taper * DEG2RAD);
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
                cavity = Manifold::BatchBoolean(pieces, manifold::OpType::Add).Translate({0, 0, t});
            } else {
                cavity = Manifold::Extrude(inner.ToPolygons(), depth).Translate({0, 0, t});
            }
            m = m - cavity;
        }
        if (f.symmetric) m = m.Translate({0, 0, -h});
        else if (f.distance < 0) m = m.Mirror({0, 0, 1});
        return m.Transform(frame(p.u, p.v, p.n, p.origin));
    }

    // Revolve. Manifold spins the 2D shape around its Y axis (x = radius), and Y becomes Z.
    float angle = Clamp(f.angle, -360.0f, 360.0f);
    if (std::fabs(angle) < 0.01f) { error = "Angle is zero"; return Manifold(); }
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
    Vector3 radial = swap ? p.v : p.u;
    Vector3 axial  = swap ? p.u : p.v;
    if (mirror) radial = Vector3Negate(radial);
    Vector3 third = Vector3CrossProduct(axial, radial);
    if (angle < 0) third = Vector3Negate(third);
    return m.Transform(frame(radial, third, axial, p.origin));
}

static void finish(const Manifold& part, BuildResult& r) {
    manifold::MeshGL mesh = part.GetMeshGL();
    size_t nTri = mesh.triVerts.size() / 3;
    if (nTri == 0) return;
    r.empty = false;
    auto vert = [&](uint32_t i) {
        return Vector3{mesh.vertProperties[i * mesh.numProp], mesh.vertProperties[i * mesh.numProp + 1],
                       mesh.vertProperties[i * mesh.numProp + 2]};
    };
    std::vector<Vector3> normals(nTri);
    std::map<std::pair<uint32_t, uint32_t>, std::vector<size_t>> edgeTris;
    for (size_t t = 0; t < nTri; t++) {
        uint32_t ia = mesh.triVerts[3 * t], ib = mesh.triVerts[3 * t + 1], ic = mesh.triVerts[3 * t + 2];
        Vector3 a = vert(ia), b = vert(ib), c = vert(ic);
        Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)));
        normals[t] = n;
        r.tris.push_back({a, b, c, n});
        uint32_t ids[3] = {ia, ib, ic};
        for (int k = 0; k < 3; k++) {
            uint32_t x = ids[k], y = ids[(k + 1) % 3];
            edgeTris[{std::min(x, y), std::max(x, y)}].push_back(t);
        }
    }
    // Sharp edges: where the two neighbouring triangles bend by more than ~25 degrees.
    std::vector<int> sharpCount(mesh.vertProperties.size() / mesh.numProp, 0);
    for (const auto& [edge, tris] : edgeTris) {
        bool sharp = tris.size() != 2 || Vector3DotProduct(normals[tris[0]], normals[tris[1]]) < 0.9f;
        if (!sharp) continue;
        r.edges.push_back({vert(edge.first), vert(edge.second)});
        sharpCount[edge.first]++;
        sharpCount[edge.second]++;
    }
    // Corner points for snapping: vertices where sharp edges meet at an angle.
    for (size_t i = 0; i < sharpCount.size(); i++)
        if (sharpCount[i] >= 2) r.vertices.push_back(vert((uint32_t)i));

    manifold::Box box = part.BoundingBox();
    r.boundsMin = {(float)box.min.x, (float)box.min.y, (float)box.min.z};
    r.boundsMax = {(float)box.max.x, (float)box.max.y, (float)box.max.z};
}

struct FeatureSolid {
    Manifold solid;
    bool     cut = false;
};

// Copies of another feature's material: in a row, around an axis, or mirrored.
static Manifold makeCopies(const Feature& f, const Manifold& src, std::string& error) {
    if (f.type == FeatureType::Mirror) {
        Vector3 n = f.direction == 0 ? Vector3{0, 1, 0} : f.direction == 1 ? Vector3{0, 0, 1} : Vector3{1, 0, 0};
        return src + src.Mirror(v3(n));
    }
    int count = std::max(1, std::min(f.count, 200));
    if (count < 2) { error = "Count must be at least 2"; return Manifold(); }
    std::vector<Manifold> parts = {src};
    Vector3 axis = userAxis(f.direction);
    for (int i = 1; i < count; i++) {
        if (!f.circular) {
            parts.push_back(src.Translate(v3(Vector3Scale(axis, f.spacing * i))));
        } else {
            bool full = std::fabs(std::fabs(f.angle) - 360.0f) < 0.01f;
            double deg = f.angle * i / (full ? count : (count - 1));
            parts.push_back(src.Rotate(axis.x * deg, axis.y * deg, axis.z * deg));
        }
    }
    return Manifold::BatchBoolean(parts, manifold::OpType::Add);
}

BuildResult buildModel(const Document& doc) {
    BuildResult r;
    r.errors.resize(doc.features.size());
    Manifold part;
    std::map<int, FeatureSolid> solids;
    for (size_t i = 0; i < doc.features.size(); i++) {
        const Feature& f = doc.features[i];
        if (f.type == FeatureType::Sketch) continue;
        if (f.type == FeatureType::Pattern || f.type == FeatureType::Mirror) {
            auto it = solids.find(f.sourceId);
            if (it == solids.end()) { r.errors[i] = "The feature it copies is missing or broken"; continue; }
            std::string error;
            Manifold copies = makeCopies(f, it->second.solid, error);
            if (!error.empty()) { r.errors[i] = error; continue; }
            solids[f.id] = {copies, it->second.cut};
            if (it->second.cut) part = part - copies;
            else part = part + copies;
            continue;
        }
        int si = doc.indexOf(f.sketchId);
        if (si < 0 || si >= (int)i || doc.features[si].type != FeatureType::Sketch) {
            r.errors[i] = "Its sketch is missing";
            continue;
        }
        std::string error;
        Manifold solid = makeSolid(f, doc.features[si], error);
        if (!error.empty()) { r.errors[i] = error; continue; }
        if (solid.Status() != Manifold::Error::NoError || solid.IsEmpty()) {
            r.errors[i] = "Could not make a solid from this shape";
            continue;
        }
        solids[f.id] = {solid, f.cut};
        if (f.cut) {
            if (part.IsEmpty()) { r.errors[i] = "Nothing to cut yet"; continue; }
            part = part - solid;
        } else {
            part = part + solid;
        }
    }
    finish(part, r);
    return r;
}
