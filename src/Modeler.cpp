#include "Modeler.h"
#include "raymath.h"

#include <manifold/cross_section.h>
#include <manifold/manifold.h>

#include <cmath>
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
        Manifold m = Manifold::Extrude(toPolygons(outer, holes, false, false), f.symmetric ? 2 * h : h);
        if (f.symmetric) m = m.Translate({0, 0, -h});
        else if (f.distance < 0) m = m.Translate({0, 0, -h});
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
