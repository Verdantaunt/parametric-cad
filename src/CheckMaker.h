#pragma once
// For the self-check: a small part put together step by step, and what is measured on it. (Each file that uses it counts its
// own failures.)
#include "Parameters.h"
#include "Document.h"
#include "Modeler.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

[[maybe_unused]] double volume(const BuildResult& r, int body = 0) {
    double v = 0;
    for (const BodyStats& b : bodyStats(r)) if (!body || b.body == body) v += b.volume;
    return v;
}

struct Maker {
    Document doc;
    std::shared_ptr<BuildMemory> memory = makeBuildMemory();

    BuildResult build() {
        applyParameters(doc);
        updateAttachedPlanes(doc);
        BuildResult r = buildModel(doc, memory.get());
        rememberPicks(doc, r);
        return r;
    }
    Feature& at(int id) { return *doc.find(id); }
    int add(Feature f, FeatureType t) {
        f.id = doc.nextId++; f.type = t; f.name = doc.newName(t);
        doc.features.push_back(f);
        return f.id;
    }
    // A sketch on the plane this high, with rectangles (w, h) and circles (h = 0: diameter w) by their middle
    struct Drawn { float x, y, w, h; };
    int sketch(float high, std::vector<Drawn> list, SketchPlane plane = topPlane()) {
        Feature f;
        f.plane = plane; f.planeName = "Top"; f.hidden = true;
        f.plane.origin = Vector3Add(f.plane.origin, Vector3Scale(f.plane.n, high));
        f.planeOffset = high;
        for (Drawn d : list) {
            Shape s;
            s.id = f.nextShapeId++;
            if (d.h == 0) { s.type = ShapeType::Circle; s.pos = {d.x, d.y}; s.diameter = d.w; }
            else { s.type = ShapeType::Rect; s.pos = {d.x - d.w / 2, d.y - d.h / 2}; s.w = d.w; s.h = d.h; }
            f.shapes.push_back(s);
        }
        return add(f, FeatureType::Sketch);
    }
    int extrude(int sketchId, float d, bool cut = false, int body = 1) {
        Feature f;
        f.sketchId = sketchId; f.shapeId = 1; f.distance = d; f.cut = cut; f.body = body;
        return add(f, FeatureType::Extrude);
    }
    // Pick the face nearest to a point that faces about this way.
    EdgeRef face(Vector3 p, Vector3 n) {
        const BuildResult r = build();
        float best = 1e30f;
        EdgeRef e;
        for (const Triangle3& t : r.tris) {
            if (Vector3DotProduct(t.normal, n) < 0.9f) continue;
            const Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3);
            const float d = Vector3Distance(mid, p);
            if (d < best) { best = d; e.a = e.b = mid; e.n1 = t.normal; }
        }
        return e;
    }
    int onFaces(FeatureType t, std::vector<EdgeRef> faces, float number = 0) {
        Feature f;
        f.edges = std::move(faces);
        f.distance = f.angle = number;
        if (t == FeatureType::Thicken) { f.sourceId = 1; f.body = 2; }
        return add(f, t);
    }
    int fillet(float size, const std::function<bool(Vector3)>& on) {
        const BuildResult r = build();
        Feature f;
        f.edgeSize = size;
        for (size_t k = 0; k < r.edges.size(); k++)
            if (on(r.edges[k].first) && on(r.edges[k].second))
                f.edges.push_back({r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]});
        return add(f, FeatureType::EdgeFillet);
    }
    int box(float w, float d, float h) { return extrude(sketch(0, {{0, 0, w, d}}), h); }
};

[[maybe_unused]] bool is(float a, float b) { return std::fabs(a - b) < 2e-3f; }

// How closed the surface is: edges that don't have two sides
[[maybe_unused]] int openEdges(const Document& doc) {
    const BuildResult r = buildModel(doc);
    std::map<std::tuple<float, float, float, float, float, float>, int> sides;
    for (const Triangle3& t : r.tris)
        for (auto [a, b] : {std::pair{t.a, t.b}, std::pair{t.b, t.c}, std::pair{t.c, t.a}}) {
            sides[{a.x, a.y, a.z, b.x, b.y, b.z}]++;
            sides[{b.x, b.y, b.z, a.x, a.y, a.z}]--;
        }
    int open = 0;
    for (const auto& [side, n] : sides) if (n) open++;
    return open / 2;
}

[[maybe_unused]] void expect(const std::string& name, Maker& m, double want, double slack = 1e-3, int body = 0) {
    const BuildResult r = m.build();
    std::string bad;
    for (size_t i = 0; i < r.errors.size(); i++) if (!r.errors[i].empty()) bad += " " + m.doc.features[i].name + ": " + r.errors[i];
    const double got = volume(r, body), again = volume(m.build(), body);
    // the same from a file, without anything remembered
    Document back;
    std::string err;
    double opened = -1;
    if (loadDocument(saveDocument(m.doc), back, err)) { updateAttachedPlanes(back); opened = volume(buildModel(back), body); }
    const int open = openEdges(m.doc);
    const double near = std::max(1e-2, 5e-6 * want);  // rounding grows with the size of the part
    char buf[160];
    std::snprintf(buf, sizeof buf, "%.2f mm3 (want %.2f, from a file %.2f, %d open edges)", got, want, opened, open);
    report(bad.empty() && open == 0 && std::fabs(got - want) <= slack * std::max(1.0, want) && std::fabs(again - got) < near && std::fabs(opened - got) < near, name, buf + bad);
}

[[maybe_unused]] void refuses(const std::string& name, Maker& m, int id, const std::string& part) {
    const BuildResult r = m.build();
    const std::string said = r.errors[m.doc.indexOf(id)];
    report(said.find(part) != std::string::npos, name, said.empty() ? "no message" : said);
}

[[maybe_unused]] const Vector3 kUp{0, 1, 0}, kDown{0, -1, 0}, kX{1, 0, 0};

// The area of the many-sided outline the program makes for a circle
[[maybe_unused]] double round(double d) {
    Shape s;
    s.type = ShapeType::Circle; s.diameter = (float)d;
    return std::fabs(signedArea(shapeOutline(s)));
}

}  // namespace
