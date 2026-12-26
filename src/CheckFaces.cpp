// Checks for the tools that work on picked faces (FaceEdit.cpp), and for how far an extrude goes: the volume is
// compared with what it should be, also after a size earlier in the timeline has changed.
#include "Check.h"
#include "Demos.h"
#include "Drawing.h"
#include "MeshImport.h"
#include "Modeler.h"
#include "StlExport.h"
#include "raymath.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

double volume(const BuildResult& r, int body = 0) {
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

bool is(float a, float b) { return std::fabs(a - b) < 2e-3f; }

// How closed the surface is: edges that don't have two sides
int openEdges(const Document& doc) {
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

void expect(const std::string& name, Maker& m, double want, double slack = 1e-3, int body = 0) {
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

void refuses(const std::string& name, Maker& m, int id, const std::string& part) {
    const BuildResult r = m.build();
    const std::string said = r.errors[m.doc.indexOf(id)];
    report(said.find(part) != std::string::npos, name, said.empty() ? "no message" : said);
}

const Vector3 kUp{0, 1, 0}, kDown{0, -1, 0}, kX{1, 0, 0};

// The area of the many-sided outline the program makes for a circle
double round(double d) {
    Shape s;
    s.type = ShapeType::Circle; s.diameter = (float)d;
    return std::fabs(signedArea(shapeOutline(s)));
}

// Parts from a file have no hole or fillet steps: their faces are only known by their shape.
void checkImported() {
    Maker drawn;
    drawn.box(40, 30, 10);
    drawn.fillet(3, [](Vector3 p) { return is(p.x, 20) && is(p.y, 10); });
    drawn.extrude(drawn.sketch(10, {{-5, 0, 8, 0}}), -20, true);
    const BuildResult r = drawn.build();
    const double full = 12000;
    for (const bool stp : {false, true}) {
        const std::string kind = stp ? "step" : "stl";
        Maker m;
        Feature f;
        std::string err;
        bool ok = false;
        if (stp) {
            std::vector<step::Solid> back;
            step::WriteReport wr;
            step::ReadReport rr;
            ok = step::read(step::write(stepBodies(drawn.doc, r), "check", wr, err), back, rr, err) && back.size() == 1;
            if (ok) f = stepFeature(back[0], "check.step");
        } else {
            const std::string path = "check-faces.stl";
            ImportedMesh mesh;
            ok = writeStl(path, r.tris) && readMeshFile(path, mesh, err);
            std::remove(path.c_str());
            f.meshVerts = mesh.verts; f.meshTris = mesh.tris; f.meshFile = "check.stl"; f.meshPlace = false;
        }
        if (!ok) { report(false, "faces-from-" + kind, err); continue; }
        m.add(f, FeatureType::Import);
        const EdgeRef hole = m.face({-1, 5, 0}, {-1, 0, 0}), rounding = m.face({19.1f, 9.1f, 0}, Vector3Normalize({1, 1, 0}));
        m.onFaces(FeatureType::PressPull, {hole}, -1);
        expect("pull-hole-" + kind, m, full - (36 - std::fabs(round(6) * 1)) / 4 * 30 - round(10) * 10);
        m.doc.features.pop_back();
        m.onFaces(FeatureType::DeleteFace, {hole, rounding});
        expect("delete-from-" + kind, m, full);
    }
}

void checkDelete() {
    {
        Maker m;
        const int s = m.sketch(0, {{0, 0, 40, 30}});
        m.extrude(s, 10);
        m.extrude(m.sketch(10, {{5, 3, 8, 0}}), -20, true);
        m.onFaces(FeatureType::DeleteFace, {m.face({9, 5, -3}, {-1, 0, 0})});
        expect("delete-hole", m, 40 * 30 * 10);
        m.at(s).shapes[0].w = 60;
        expect("delete-hole-resized", m, 60 * 30 * 10);
    }
    {
        Maker m;  // a stepped hole that stops halfway: both walls picked, the floor and the step go too
        m.box(40, 30, 10);
        m.extrude(m.sketch(10, {{0, 0, 12, 0}}), -4, true);
        m.extrude(m.sketch(10, {{0, 0, 6, 0}}), -8, true);
        const int id = m.onFaces(FeatureType::DeleteFace, {m.face({3, 4, 0}, {-1, 0, 0})});
        expect("delete-inner-hole", m, 12000 - round(12) * 4);
        m.at(id).edges = {m.at(id).edges[0], EdgeRef{}};
        const Document keep = m.doc;
        m.doc.features.pop_back();
        const EdgeRef outer = m.face({6, 8, 0}, {-1, 0, 0}), inner = m.face({3, 4, 0}, {-1, 0, 0});
        m.onFaces(FeatureType::DeleteFace, {outer, inner});
        expect("delete-stepped-hole", m, 12000);
    }
    {
        Maker m;
        const int s = m.sketch(0, {{0, 0, 40, 30}});
        m.extrude(s, 10);
        m.extrude(m.sketch(10, {{0, 0, 10, 8}}), 6);
        m.onFaces(FeatureType::DeleteFace, {m.face({5, 13, 0}, kX), m.face({-5, 13, 0}, {-1, 0, 0}), m.face({0, 13, 4}, {0, 0, 1}), m.face({0, 13, -4}, {0, 0, -1}), m.face({0, 16, 0}, kUp)});
        expect("delete-boss", m, 12000);
    }
    {
        Maker m;  // one rounded edge of a box, with sharp ends
        const int s = m.sketch(0, {{0, 0, 40, 30}});
        m.extrude(s, 10);
        m.fillet(3, [](Vector3 p) { return is(p.x, 20) && is(p.y, 10); });
        m.onFaces(FeatureType::DeleteFace, {m.face({19.1f, 9.1f, 0}, Vector3Normalize({1, 1, 0}))});
        expect("delete-fillet", m, 12000);
        m.at(s).shapes[0].h = 50;
        expect("delete-fillet-resized", m, 20000);
    }
    {
        Maker m;  // the same on a part with more going on: sharp again, and nothing else changed
        m.doc = makeDemo(6);
        const double was = volume(m.build());
        m.onFaces(FeatureType::DeleteFace, {m.face({0, 9, 29}, Vector3Normalize({0, 1, 1}))});
        const double corner = (4 * 9 - std::fabs(round(6))) / 4 * 60;
        expect("delete-fillet-demo", m, was + corner);
        // and the counterbored hole in the same go: its two walls and the step between them
        m.doc.features.pop_back();
        const EdgeRef fillet = m.face({0, 9, 29}, Vector3Normalize({0, 1, 1}));
        const EdgeRef wide = m.face({23.5f, 8, -18}, {-1, 0, 0}), step = m.face({22, 6, -18}, kUp), narrow = m.face({21, 3, -18}, {-1, 0, 0});
        m.onFaces(FeatureType::DeleteFace, {wide, step, narrow, fillet});
        expect("delete-fillet-and-hole", m, was + corner + round(11) * 4 + round(6) * 6);
        m.doc.features.pop_back();
        m.onFaces(FeatureType::DeleteFace, {wide, step, fillet});
        const BuildResult r = m.build();
        float top = 0;
        for (const Triangle3& t : r.tris) if (Vector3DotProduct(t.normal, kUp) > 0.9f) for (Vector3 v : {t.a, t.b, t.c}) if (v.z > 25) top = std::max(top, v.y);
        int seams = 0;  // the new corner runs on from the old faces without a line
        for (auto [a, b] : r.edges) if (std::fabs(a.z - 28.4f) < 1.5f && std::fabs(b.z - 28.4f) < 1.5f) seams++;
        report(seams == 0, "delete-fillet-seams", std::to_string(seams) + " lines left where the rounding was");
        report(is(top, 10), "delete-fillet-with-step", std::to_string(top) + " mm high at the edge (want 10)");
    }
    {
        Maker m;  // all four edges of the top
        m.box(40, 30, 10);
        m.fillet(2, [](Vector3 p) { return is(p.y, 10); });
        std::vector<EdgeRef> all;
        const float k = 0.6f;
        all.push_back(m.face({20 - k, 10 - k, 0}, Vector3Normalize({1, 1, 0})));
        all.push_back(m.face({-20 + k, 10 - k, 0}, Vector3Normalize({-1, 1, 0})));
        all.push_back(m.face({0, 10 - k, 15 - k}, Vector3Normalize({0, 1, 1})));
        all.push_back(m.face({0, 10 - k, -15 + k}, Vector3Normalize({0, 1, -1})));
        m.onFaces(FeatureType::DeleteFace, all);
        expect("delete-fillet-loop", m, 12000);
    }
    {
        Maker m;  // a flat face that runs smoothly into a rounding can't go on its own: it says so, and the part stays as it is
        m.box(40, 30, 10);
        m.extrude(m.sketch(10, {{-15, 0, 10, 30}}), 20);
        m.fillet(4, [](Vector3 p) { return is(p.x, -10) && is(p.y, 10); });
        const double was = volume(m.build());
        m.onFaces(FeatureType::DeleteFace, {m.face({5, 10, 0}, kUp)});
        const BuildResult r = m.build();
        report(!r.errors.back().empty() && std::fabs(volume(r) - was) < was * 1e-6, "delete-beside-fillet", r.errors.back());
    }
    {
        Maker m;  // the rounding in the inside corner of an L
        m.box(40, 30, 10);
        m.extrude(m.sketch(10, {{-15, 0, 10, 30}}), 20);
        m.fillet(4, [](Vector3 p) { return is(p.x, -10) && is(p.y, 10); });
        m.onFaces(FeatureType::DeleteFace, {m.face({-8.8f, 11.2f, 0}, Vector3Normalize({1, 1, 0}))});
        expect("delete-inside-fillet", m, 12000 + 6000);
    }
    {
        Maker m;  // a hole through the wall of a tube: the faces around it are both curved
        Feature tube;
        const int s = m.sketch(0, {{0, 0, 40, 0}, {0, 0, 30, 0}});
        m.extrude(s, 30);
        SketchPlane side = rightPlane();
        const double want = volume(m.build());
        m.extrude(m.sketch(0, {{0, 15, 8, 0}}, side), 40, true);
        m.onFaces(FeatureType::DeleteFace, {m.face({17, 15, 4}, {0, 0, -1})});
        expect("delete-hole-in-tube", m, want);
    }
    {
        Maker m;
        m.box(40, 30, 10);
        refuses("delete-no-way", m, m.onFaces(FeatureType::DeleteFace, {m.face({0, 10, 0}, kUp)}), "don't meet");
    }
}

void checkOffset() {
    {
        Maker m;
        const int s = m.sketch(0, {{0, 0, 40, 30}});
        m.extrude(s, 10);
        const int hole = m.sketch(10, {{5, 3, 8, 0}});
        m.extrude(hole, -20, true);
        const int id = m.onFaces(FeatureType::PressPull, {m.face({9, 5, -3}, {-1, 0, 0})}, -1);
        expect("pull-hole-bigger", m, 12000 - round(10) * 10, 2e-4);
        m.at(id).distance = 1.5f;
        expect("pull-hole-smaller", m, 12000 - round(5) * 10, 2e-4);
        m.at(hole).shapes[0].diameter = 12;
        expect("pull-hole-resized", m, 12000 - round(9) * 10, 2e-4);
        m.at(id).distance = 7;
        refuses("pull-hole-too-far", m, id, "fold");
    }
    {
        Maker m;  // two sides that meet, in one go: the corner between them is filled
        m.box(40, 30, 10);
        m.onFaces(FeatureType::PressPull, {m.face({20, 5, 0}, kX), m.face({0, 5, 15}, {0, 0, 1})}, 2);
        expect("pull-two-faces", m, 42 * 32 * 10);
    }
    {
        Maker m;  // opposite sides pushed in
        m.box(40, 30, 10);
        m.onFaces(FeatureType::PressPull, {m.face({20, 5, 0}, kX), m.face({-20, 5, 0}, {-1, 0, 0})}, -2);
        expect("push-opposite-faces", m, 36 * 30 * 10);
    }
}

void checkDraft() {
    const double t = std::tan(5 * DEG2RAD);
    auto frustum = [](double w, double d, double h, double k) {  // sides leaning in by k per mm
        const double a = w * d, b = (w - 2 * k * h) * (d - 2 * k * h), mid = (w - k * h) * (d - k * h);
        return h * (a + 4 * mid + b) / 6;
    };
    {
        Maker m;
        const int s = m.sketch(0, {{0, 0, 40, 30}});
        m.extrude(s, 10);
        const int id = m.onFaces(FeatureType::Draft, {m.face({0, 0, 0}, kDown), m.face({20, 5, 0}, kX), m.face({-20, 5, 0}, {-1, 0, 0}), m.face({0, 5, 15}, {0, 0, 1}), m.face({0, 5, -15}, {0, 0, -1})}, 5);
        expect("draft-box", m, frustum(40, 30, 10, t));
        m.at(id).angle = -5;
        expect("draft-outwards", m, frustum(40, 30, 10, -t));
        m.at(s).shapes[0].w = 50;
        expect("draft-resized", m, frustum(50, 30, 10, -t));
    }
    {
        Maker m;  // the wall of a hole, from the top down
        m.box(40, 30, 10);
        m.extrude(m.sketch(10, {{0, 0, 10, 0}}), -20, true);
        m.onFaces(FeatureType::Draft, {m.face({15, 10, 10}, kUp), m.face({5, 5, 0}, {-1, 0, 0})}, 5);
        const double k = round(10) / 100, d2 = 10 + 2 * 10 * t, cone = k * 10 * (100 + 10 * d2 + d2 * d2) / 3;
        expect("draft-hole", m, 12000 - cone, 3e-4);
    }
    {
        Maker m;  // the face that stays is halfway up: the side leans both ways from there
        m.box(40, 30, 10);
        m.extrude(m.sketch(5, {{-15, 0, 10, 30}}), 5, true);
        m.onFaces(FeatureType::Draft, {m.face({-15, 5, 0}, kUp), m.face({20, 5, 0}, kX)}, 5);
        expect("draft-both-ways", m, 12000 - 10 * 30 * 5);
        const BuildResult r = m.build();
        report(std::fabs(r.boundsMax.x - (20 + 5 * t)) < 1e-3, "draft-hinge", std::to_string(r.boundsMax.x) + " mm at the widest");
    }
    {
        // the top stays, so its edges do too when the draft goes: the fillet there must see the sides standing straight again
        auto rounded = [](bool draft) {
            Maker m;
            m.box(40, 30, 10);
            if (draft) m.onFaces(FeatureType::Draft, {m.face({0, 10, 0}, kUp), m.face({20, 5, 0}, kX), m.face({-20, 5, 0}, {-1, 0, 0}), m.face({0, 5, 15}, {0, 0, 1}), m.face({0, 5, -15}, {0, 0, -1})}, 4);
            m.fillet(3, [](Vector3 p) { return is(p.y, 10); });
            m.build();
            return m;
        };
        Maker m = rounded(true), straight = rounded(false);
        for (Feature& f : m.doc.features) if (f.type == FeatureType::Draft) f.suppressed = true;
        expect("draft-gone-under-fillet", m, volume(straight.build()), 1e-6);
    }
    {
        Maker m;
        m.box(40, 30, 10);
        refuses("draft-flat-face", m, m.onFaces(FeatureType::Draft, {m.face({0, 0, 0}, kDown), m.face({0, 10, 0}, kUp)}, 5), "flat on");
    }
}

void checkThicken() {
    {
        Maker m;
        m.box(40, 30, 10);
        const int id = m.onFaces(FeatureType::Thicken, {m.face({0, 10, 0}, kUp)}, 2);
        expect("thicken-flat", m, 40 * 30 * 2, 1e-3, 2);
        m.at(id).body = 1;
        expect("thicken-join", m, 12000 + 2400);
    }
    {
        Maker m;  // a sleeve round a rod
        const int s = m.sketch(0, {{0, 0, 20, 0}});
        m.extrude(s, 30);
        m.onFaces(FeatureType::Thicken, {m.face({10, 15, 0}, kX)}, 2);
        expect("thicken-round", m, (round(24) - round(20)) * 30, 2e-3, 2);
        m.at(s).shapes[0].diameter = 30;
        expect("thicken-resized", m, (round(34) - round(30)) * 30, 2e-3, 2);
    }
}

void checkExtent() {
    {
        Maker m;
        const int s = m.sketch(0, {{0, 0, 40, 30}});
        const int box = m.extrude(s, 10);
        const int cut = m.extrude(m.sketch(10, {{5, 3, 8, 6}}), -1, true);
        m.at(cut).extent = 1;
        expect("extrude-all", m, 12000 - 480);
        m.at(box).distance = -25;  // the other way, and deeper
        expect("extrude-all-resized", m, 40 * 30 * 25 - 48 * 25);
        m.at(cut).distance = 1;
        refuses("extrude-all-wrong-way", m, cut, "Flip");
        m.at(cut).symmetric = true;
        m.doc.find(m.at(cut).sketchId)->plane.origin = {0, -8, 0};
        expect("extrude-all-both-ways", m, 40 * 30 * 25 - 48 * 25);
    }
    {
        Maker m;  // from a sketch 30 up, down to the top of a box
        m.box(40, 30, 10);
        const int id = m.extrude(m.sketch(30, {{0, 0, 10, 10}}), 5);
        m.at(id).extent = 2;
        m.at(id).edges = {m.face({0, 10, 0}, kUp)};
        expect("extrude-to-face", m, 12000 + 2000);
        m.doc.features[1].distance = 15;
        expect("extrude-to-resized", m, 18000 + 1500);
        m.at(id).startOffset = 2;
        expect("extrude-to-from-offset", m, 18000 + 1700);
    }
    {
        Maker m;  // to a face that leans
        const int wedge = m.box(40, 30, 10);
        const int lean = m.onFaces(FeatureType::Draft, {m.face({20, 5, 0}, kX), m.face({0, 10, 0}, kUp)}, 10);
        const int id = m.extrude(m.sketch(30, {{0, 0, 10, 10}}), 5);
        m.at(id).extent = 2;
        m.at(id).edges = {m.face({0, 6, 0}, kUp)};
        const double t = std::tan(10 * DEG2RAD);
        expect("extrude-to-leaning", m, 40 * 30 * 10 - 40 * 40 * t / 2 * 30 + 100 * (20 + 20 * t), 3e-3);
        (void)wedge; (void)lean;
    }
    {
        Maker m;  // down onto a rod that lies on its side
        const SketchPlane end = rightPlane();
        m.extrude(m.sketch(-30, {{0, 0, 20, 0}}, end), 60);
        const int id = m.extrude(m.sketch(30, {{0, 0, 10, 10}}), 5);
        m.at(id).extent = 2;
        m.at(id).edges = {m.face({0, 10, 0}, kUp)};
        const double r = 10, under = 5 * std::sqrt(r * r - 25) + r * r * std::asin(0.5);  // half the area under the arc, both sides
        expect("extrude-to-curved", m, round(20) * 60 + 10 * (300 - under), 2e-3);
    }
    {
        Maker m;
        const int id = m.extrude(m.sketch(0, {{0, 0, 10, 10}}), 5);
        m.at(id).twoSides = true;
        m.at(id).distance2 = 3;
        expect("extrude-two-sides", m, 800);
        const BuildResult r = m.build();
        report(is(r.boundsMin.y, -3) && is(r.boundsMax.y, 5), "extrude-two-sides-place", std::to_string(r.boundsMin.y) + " to " + std::to_string(r.boundsMax.y));
        m.at(id).twoSides = false;
        m.at(id).startOffset = 7;
        const BuildResult o = m.build();
        report(is(o.boundsMin.y, 7) && is(o.boundsMax.y, 12), "extrude-start-offset", std::to_string(o.boundsMin.y) + " to " + std::to_string(o.boundsMax.y));
    }
}

// The edges of the part all of whose points are right
std::vector<EdgeRef> edgesWhere(const BuildResult& r, const std::function<bool(Vector3)>& on) {
    std::vector<EdgeRef> out;
    for (size_t k = 0; k < r.edges.size(); k++)
        if (on(r.edges[k].first) && on(r.edges[k].second))
            out.push_back({r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]});
    return out;
}

// What went wrong when a bracket, a box with a lid and a knob were built by hand with the mouse
void checkByHand() {
    const double quarter = 1 - PI / 4;
    {   // rounding an edge that is only a part of a circle: it always failed
        Maker m;
        m.extrude(m.sketch(0, {{0, 0, 40, 40}}), 10);
        const int bite = m.sketch(0, {{0, 20, 24, 0}});  // half a circle out of one side
        m.extrude(bite, 10, true);
        const double before = volume(m.build());
        auto rim = [](Vector3 p) { return is(p.y, 10) && std::fabs(std::hypot(p.x, p.z + 20) - 12) < 0.05f && p.z > -20.01f; };
        m.fillet(1, rim);
        const double along = PI * (12 + 0.22);  // where the middle of what goes away runs
        expect("round-part-of-circle", m, before - quarter * along, 2e-4);
        m.doc.features.back().edgeChamfer = true;
        expect("bevel-part-of-circle", m, before - 0.5 * PI * (12 + 1.0 / 3), 2e-4);
        m.doc.features.back().edgeChamfer = false;

        // all round the top, then the flat top is a face of its own: pulling it takes nothing else along
        Maker k;
        k.extrude(k.sketch(0, {{0, 0, 40, 0}}), 10);
        k.extrude(k.sketch(0, {{0, 20, 16, 0}}), 10, true);
        k.fillet(1.5f, [](Vector3 p) { return is(p.y, 10); });
        const BuildResult r = k.build();
        const double was = volume(r);
        double top = 0;
        for (const Triangle3& t : r.tris)
            if (t.normal.y > 0.99999f && t.a.y > 9.99f) top += 0.5 * Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
        k.onFaces(FeatureType::PressPull, {k.face({0, 10, 5}, kUp)}, 3);
        expect("flat-beside-rounding", k, was + 3 * top, 2e-3);
    }
    {   // mirror across the middle of the body, and across one of its faces
        Maker m;
        const int base = m.sketch(0, {{0, 0, 40, 30}});
        m.extrude(base, 10);
        const int boss = m.extrude(m.sketch(10, {{12, 0, 6, 6}}), 5);
        Feature f;
        f.sourceId = boss; f.mirrorAt = 1; f.direction = 2;
        m.add(f, FeatureType::Mirror);
        expect("mirror-middle", m, 12000 + 2 * 180);
        BuildResult r = m.build();
        float low = 0;
        for (const Triangle3& t : r.tris) if (is(t.a.y, 15)) low = std::min(low, t.a.x);
        report(is(low, -15), "mirror-middle-place", std::to_string(low) + " (want -15)");
        m.at(base).shapes[0].w = 60;  // to the right: the middle moves to 10
        r = m.build();
        low = 100;
        for (const Triangle3& t : r.tris) if (is(t.a.y, 15)) low = std::min(low, t.a.x);
        report(is(low, 5), "mirror-middle-moves", std::to_string(low) + " (want 5)");

        Maker a;
        const int s = a.sketch(0, {{0, 0, 40, 30}});
        a.extrude(s, 10);
        Feature g;
        g.sourceId = 0; g.mirrorAt = 2; g.edges = {a.face({20, 5, 0}, kX)};
        a.add(g, FeatureType::Mirror);
        expect("mirror-face", a, 24000);
        a.at(s).shapes[0].w = 50;
        expect("mirror-face-moves", a, 30000);
    }
    {   // a hole in the middle of a post, which is then moved
        Maker m;
        m.extrude(m.sketch(0, {{0, 0, 60, 60}}), 5);
        const int post = m.sketch(5, {{12, 6, 14, 0}});
        m.extrude(post, 10);
        auto rim = edgesWhere(m.build(), [](Vector3 p) { return is(p.y, 15); });
        const int at = m.sketch(15, {{0, 0, 6, 0}});  // drawn in the wrong place: the round edge says where it goes
        Feature f;
        f.sketchId = at; f.shapeId = 1; f.cut = true; f.holeDia = 6;
        if (!rim.empty()) f.holeRound[1] = rim[0];
        m.add(f, FeatureType::Hole);
        const double want = 60 * 60 * 5 + (round(14) - round(6)) * 10 - round(6) * 5;
        expect("hole-in-post", m, want);
        m.at(post).shapes[0].pos = {-10, -14};
        expect("hole-in-post-moves", m, want);
    }
    {   // four holes in the middle of four posts, while the width is typed: 110 is 1 and 11 on the way, where the posts are one lump
        Maker m;
        m.doc.params.push_back({"w", "80", 0, ""});
        const int base = m.sketch(0, {{0, 0, 80, 60}}), posts = m.sketch(5, {{34, 24, 8, 0}, {-34, 24, 8, 0}, {-34, -24, 8, 0}, {34, -24, 8, 0}});
        m.at(base).shapes[0].exprs["w"] = "w";
        m.at(base).shapes[0].exprs["x"] = "-w/2";
        for (int k : {0, 3}) m.at(posts).shapes[k].exprs["x"] = "w/2-6";
        for (int k : {1, 2}) m.at(posts).shapes[k].exprs["x"] = "6-w/2";
        m.extrude(base, 5);
        m.at(m.extrude(posts, 10)).moreShapes = {2, 3, 4};
        const BuildResult before = m.build();
        const int at = m.sketch(15, {{34, 24, 3, 0}, {-34, 24, 3, 0}, {-34, -24, 3, 0}, {34, -24, 3, 0}});
        Feature f;
        f.sketchId = at; f.shapeId = 1; f.cut = true; f.holeDia = 3;
        for (int k = 0; k < 4; k++) {
            const Vector2 c = m.at(at).shapes[k].pos;
            auto rim = edgesWhere(before, [&](Vector3 p) { return is(p.y, 15) && p.x * c.x > 0 && p.z * c.y < 0; });
            if (!rim.empty()) f.holeRound[k + 1] = rim[0];
            if (k) f.holeMore.push_back({k + 1, 10, 10});
        }
        const int hole = m.add(f, FeatureType::Hole);
        m.build();
        FirmPicks firm;
        std::string line;
        bool ok = m.at(hole).holeRound.size() == 4;
        for (const char* typed : {"1", "11", "110", "5", "50"}) {
            firm.beforeBuild(m.doc, typed[0] != '1' || typed[1]);
            m.doc.params[0].expr = typed;
            applyParameters(m.doc);
            updateAttachedPlanes(m.doc);
            firm.remember(m.doc, buildModel(m.doc, m.memory.get()));
            const float want = (float)std::atof(typed) / 2 - 6;
            if (want < 10) continue;
            for (int k = 0; k < 4; k++) {
                const Vector2 p = m.at(at).shapes[k].pos;
                ok = ok && is(p.x, k == 0 || k == 3 ? want : -want) && is(p.y, k < 2 ? 24.0f : -24.0f);
                line += std::to_string((int)std::lround(p.x)) + "," + std::to_string((int)std::lround(p.y)) + " ";
            }
        }
        report(ok, "holes-while-typing", line);
    }
    {   // round a round edge that isn't at the origin, and along a straight one
        Maker m;
        const int disc = m.sketch(0, {{30, 10, 40, 0}});
        m.extrude(disc, 6);
        auto rim = edgesWhere(m.build(), [](Vector3 p) { return is(p.y, 6); });
        const int cut = m.extrude(m.sketch(0, {{45, 10, 4, 0}}), 6, true);
        Feature f;
        f.sourceId = cut; f.circular = true; f.count = 6; f.angle = 360; f.mirrorAt = 2;
        if (!rim.empty()) f.edges = {rim[0]};
        m.add(f, FeatureType::Pattern);
        const double want = 6 * (round(40) - 6 * round(4));
        expect("pattern-round-edge", m, want);

        Maker b;
        b.extrude(b.sketch(0, {{0, 0, 80, 20}}), 6);
        auto side = edgesWhere(b.build(), [](Vector3 p) { return is(p.y, 6) && is(p.z, 10); });
        const int hole = b.extrude(b.sketch(0, {{0, 0, 5, 0}}), 6, true);
        Feature g;
        g.sourceId = hole; g.count = 2; g.spacing = 25; g.mirrorAt = 2;
        if (!side.empty()) g.edges = {side[0]};
        b.add(g, FeatureType::Pattern);
        expect("pattern-straight-edge", b, 6 * (1600 - 2 * round(5)));
    }
    {   // an outline round an outline
        Maker m;
        const int sk = m.sketch(0, {{0, 0, 40, 20}});
        for (int from : {1, 2}) {
            Shape o;
            o.id = m.at(sk).nextShapeId++; o.type = ShapeType::Offset; o.sourceShape = from; o.w = -2;
            m.at(sk).shapes.push_back(o);
        }
        Feature f;
        f.sketchId = sk; f.shapeId = 3; f.distance = 5; f.body = 1;
        m.add(f, FeatureType::Extrude);
        expect("offset-of-offset", m, 32 * 12 * 5);
    }
    {   // hidden bodies are remembered in the file, and hiding one is not a change to the design
        Maker m;
        m.box(10, 10, 10);
        Document hid = m.doc, back;
        hid.hiddenBodies = {1};
        std::string err;
        const bool ok = loadDocument(saveDocument(hid), back, err) && back.hiddenBodies == hid.hiddenBodies && sameDocument(m.doc, hid);
        report(ok, "hidden-bodies-saved", ok ? "kept in the file" : "lost " + err);
    }
    {   // big faces on each other share a film from rounding: that is no collision, a tenth of a mm is
        auto shared = [](float high) {
            Maker m;
            m.box(200, 200, 10);
            m.extrude(m.sketch(high, {{0, 0, 200, 200}}), 10, false, 2);
            return findOverlaps(m.build());
        };
        const auto touch = shared(9.99999f), into = shared(9.9f);
        report(touch.empty() && into.size() == 1, "touching-is-fine", std::to_string(touch.size()) + " and " + std::to_string(into.size()) + " (want 0 and 1)");
    }
    {   // a thin triangle that stands up between two flat ones is no line in a drawing
        auto mesh = std::make_shared<dwg::Mesh>();
        const Vector3 a{0, 0, -10}, b{0, 0, 10}, c{0, 0.003f, 0}, l{-10, 0, 0}, r{10, 0, 0};
        auto put = [&](Vector3 p, Vector3 q, Vector3 o) {
            mesh->tris.push_back({p, q, o, Vector3Normalize(Vector3CrossProduct(Vector3Subtract(q, p), Vector3Subtract(o, p)))});
            mesh->body.push_back(1);
        };
        put(a, l, b);
        put(a, b, c);
        put(a, c, r);
        put(c, b, r);
        dwg::Axes top{{1, 0, 0}, {0, 0, -1}, {0, -1, 0}};
        const dwg::ViewGeom g = dwg::projectMesh(mesh, top);
        int inside = 0;
        for (const auto* lines : {&g.visible, &g.hidden})
            for (const auto& line : *lines)
                for (size_t k = 0; k + 1 < line.size(); k++)
                    if (std::fabs(line[k].x) < 0.1f && std::fabs(line[k + 1].x) < 0.1f) inside++;
        report(!g.empty && inside == 0, "drawing-slivers", std::to_string(inside) + " stray lines");
    }
}

// A plate with four copied holes under another plate: every hole keeps its centre mark, small dashed circles stay round, and
// one line is drawn once. A cut face knows its body, and copies that miss the part say so.
void checkViews() {
    Maker m;
    m.box(90, 90, 4);
    const int hole = m.extrude(m.sketch(0, {{-29, -29, 4.5f, 0}}), 4, true);
    Feature f;
    f.sourceId = hole; f.count = 2; f.spacing = 58; f.direction = 0; f.count2 = 2; f.spacing2 = 58; f.direction2 = 1;
    const int copies = m.add(f, FeatureType::Pattern);
    m.extrude(m.sketch(20, {{0, 0, 90, 90}}), 5, false, 2);
    BuildResult r = m.build();
    dwg::Model view;
    dwg::buildViews(view, r, {}, false);
    int marks = 0;
    for (const dwg::Circle& c : view.views[dwg::Top].circles) marks += c.hidden && std::fabs(c.r - 2.25f) < 0.02f;
    int n = 0;
    std::vector<Vector2> ring;
    for (int i = 0; i <= 64; i++) ring.push_back({1.1f * std::cos(i * PI / 32), 1.1f * std::sin(i * PI / 32)});
    ring.back() = ring.front();
    Vector2 end{1e9f, 0};
    dwg::dashes(ring, 1, [&](Vector2 a, Vector2 b) { n += Vector2Distance(end, a) > 1e-4f; end = b; });
    report(marks == 4 && n >= 5 && n <= 7, "drawing-hidden-holes", std::to_string(marks) + " of 4 holes, " + std::to_string(n) + " dashes round a small one");

    double cut[2] = {0, 0};
    for (int b = 0; b < 2; b++) {
        const std::vector<Vector3> t = cutFace(r, b + 1, {1, 0, 0}, 0).tris;
        for (size_t k = 0; k + 2 < t.size(); k += 3)  // every triangle is there from both sides
            cut[b] += Vector3Length(Vector3CrossProduct(Vector3Subtract(t[k + 1], t[k]), Vector3Subtract(t[k + 2], t[k]))) / 4;
    }
    report(std::fabs(cut[0] - 360) < 0.1 && std::fabs(cut[1] - 450) < 0.1, "section-cut-faces", std::to_string(cut[0]) + " and " + std::to_string(cut[1]) + " mm2 (want 360 and 450)");

    const bool quiet = !r.warned.count(copies);
    m.at(copies).spacing = m.at(copies).spacing2 = -58;
    r = m.build();
    report(quiet && r.warned.count(copies), "pattern-misses", quiet ? "copies outside the part are told" : "a warning for copies that land");
}

// Deleting the cone of a countersunk hole leaves a plain hole, with nothing inside the plate where the cone was
void checkCone() {
    Maker m;
    m.box(90, 90, 8);
    Feature f;
    f.sketchId = m.sketch(8, {{0, 0, 36, 0}}); f.shapeId = 1; f.holeType = 2; f.holeD2 = 46; f.body = 1;
    const int hole = m.add(f, FeatureType::Hole);
    const float c = std::sqrt(0.5f);
    m.onFaces(FeatureType::DeleteFace, {m.face({20.5f, 5.5f, 0}, {-c, c, 0})});
    BuildResult r = m.build();
    int stray = 0;  // lines anywhere but at the two rims and round the plate
    for (const auto& [a, b] : r.edges)
        for (Vector3 p : {a, b}) stray += std::hypot(p.x, p.z) < 40 && (std::fabs(std::hypot(p.x, p.z) - 18) > 0.05f || (p.y > 0.01f && p.y < 7.99f));
    const double want = 90 * 90 * 8 - 32 * 18 * 18 * std::sin(2 * PI / 64) * 8, got = volume(r);
    report(r.errors.back().empty() && stray == 0 && std::fabs(got - want) < 2, "delete-cone", std::to_string(stray) + " stray lines, " + std::to_string(got) + " mm3 (want " + std::to_string(want) + ")");
    m.at(hole).holeD2 = 30;
    r = m.build();
    report(r.warned.count(hole), "countersink-too-small", "told that it does nothing");
}

// Which faces a tangent chain takes: the walls and the roundings between them, not the top.
void checkChain() {
    Maker m;
    const int sk = m.sketch(0, {{0, 0, 40, 30}, {0, 0, 10, 0}});
    m.extrude(sk, 5);
    auto chains = [&] {
        const BuildResult r = buildModelBefore(m.doc, -1);
        std::string text;
        const std::set<int> faces(r.triFace.begin(), r.triFace.end());
        const FaceNeighbours next = smoothNeighbours(r);
        for (const auto& [face, beside] : next) text += std::to_string(beside.size());
        return std::to_string(faces.size()) + " faces, beside: " + text;
    };
    const std::string sharp = chains();
    m.at(sk).shapes[0].radius = 5;
    const std::string rounded = chains();
    report(sharp == "7 faces, beside: " && rounded == "11 faces, beside: 22222222", "tangent-chain", sharp + "; " + rounded);
}

// Shell with open faces: on a part that narrows towards the opening, with two of them side by side, and beside a tower.
void checkShell() {
    auto opened = [](Maker& m, std::vector<EdgeRef> faces, float wall) {
        Feature f;
        f.wall = wall; f.edges = std::move(faces);
        m.add(f, FeatureType::BodyShell);
    };
    {
        Maker m;  // 60 x 60 at the bottom, narrowing to a point 150 higher, cut off at 50 like a duct
        const float lean = std::atan(30.0f / 150) * RAD2DEG;
        m.at(m.box(60, 60, 50)).taper = lean;
        auto block = [](double low, double high, double in) {  // of that pyramid, with its sides moved in
            auto part = [&](double y) { const double w = 60 - 2 * in - y * 0.4; return -w * w * w / 1.2; };
            return part(high) - part(low);
        };
        const double outside = block(0, 50, 0), in = 2 / std::cos(lean * DEG2RAD);
        Maker both = m;
        both.memory = makeBuildMemory();
        opened(m, {m.face({0, 50, 0}, kUp)}, 2);
        expect("shell-narrow", m, outside - block(2, 50, in), 2e-3);
        opened(both, {both.face({0, 50, 0}, kUp), both.face({0, 0, 0}, kDown)}, 2);
        expect("shell-duct", both, outside - block(0, 50, in), 2e-3);
    }
    {
        Maker m;  // top and front open: nothing may be left standing where the two meet
        m.box(40, 30, 20);
        opened(m, {m.face({0, 20, 0}, kUp), m.face({0, 10, 15}, {0, 0, 1})}, 2);
        expect("shell-corner", m, 40 * 30 * 20 - 36 * 28 * 18);
    }
    {
        Maker m;  // a low half that is open, beside a tower that keeps all its walls
        m.box(40, 30, 10);
        m.extrude(m.sketch(0, {{10, 0, 20, 30}}), 30);
        opened(m, {m.face({-10, 10, 0}, kUp)}, 2);
        const double round = 4 - PI;  // (the hollow turns the corner under the foot of the tower)
        expect("shell-ledge", m, (40 * 10 + 20 * 20) * 30 - 26 * (36 * 6 + 16 * 20 + round + 18 * 2), 2e-3);
    }
}

// Round faces that meet: a peg out of the side of a drum, rounded where it leaves it, and a hole into the side of the drum.
void checkRound() {
    auto drum = [](float d) {
        Maker m;
        m.extrude(m.sketch(0, {{0, 0, d, 0}}), 60);
        return m;
    };
    {
        Maker m = drum(50);
        const SketchPlane right{{0, 0, 0}, {0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
        m.extrude(m.sketch(0, {{0, 30, 12, 0}}, right), 45);
        const double sharp = volume(m.build());
        const int f = m.fillet(3, [](Vector3 v) { return v.x > 20 && v.x < 30 && v.y > 20 && v.y < 40; });
        // The bit between the rounding and the two faces, taken round the peg: the drum falls away from it at the sides, so there is less there
        double want = 0;
        for (int k = 0; k < 90; k++) {
            const double between = PI / 2 + std::asin(6 * std::sin((k + 0.5) * PI / 180) / 25);
            want += 2 * PI * 6.6 / 90 * 9 * (1 / std::tan(between / 2) - (PI - between) / 2);
        }
        const BuildResult r = m.build();
        const double got = volume(r) - sharp;
        int stray = 0;
        for (auto [a, b] : r.edges) if (a.x > 20 && a.x < 40 && a.y > 15 && a.y < 45) stray++;
        report(r.errors[m.doc.indexOf(f)].empty() && std::fabs(got - want) < 0.12 * want && stray == 0 && openEdges(m.doc) == 0, "fillet-round-faces",
               std::to_string(got) + " mm3 more (about " + std::to_string(want) + "), " + std::to_string(stray) + " stray lines " + r.errors[m.doc.indexOf(f)]);
    }
    {
        Maker m = drum(50);  // the hole lies on a hidden plane of its own, turned 90 degrees
        Feature lean;
        lean.conKind = ConKind::TangentPlane; lean.hidden = true; lean.angle = 90;
        ConRef ref;
        ref.kind = ConRef::Round; ref.body = 1;
        lean.conRefs = {ref};
        const EdgeRef side = m.face({25, 30, 0}, kX);
        lean.edges = {side};
        const int plane = m.add(lean, FeatureType::Construct);
        const int sk = m.sketch(0, {{0, 0, 6, 0}});
        m.at(sk).planeName = kRoundPlane; m.at(sk).conId = plane;
        Feature hole;
        hole.sketchId = sk; hole.shapeId = 1; hole.cut = true; hole.holeDia = 6; hole.distance = 10; hole.holePlaced = true; hole.body = 1;
        hole.holeThrough = false;
        const int id = m.add(hole, FeatureType::Hole);
        auto depth = [&](float radius) {  // what the hole took, and how far out its plane lies
            m.at(id).suppressed = true;
            const double full = volume(m.build());
            m.at(id).suppressed = false;
            const BuildResult r = m.build();
            const double took = full - volume(r);
            const SketchPlane& p = m.at(sk).plane;
            return r.errors[m.doc.indexOf(id)].empty() && took > 265 && took < 284 && std::fabs(std::hypot(p.origin.x, p.origin.z) - radius) < 0.05f;
        };
        const bool first = depth(25);
        m.doc.features[0].shapes[0].diameter = 70;
        const bool wider = depth(35);
        deleteStep(m.doc, id);
        report(first && wider && !m.doc.find(sk) && !m.doc.find(plane), "hole-in-round-face", std::string(first ? "" : "wrong place ") + (wider ? "" : "doesn't follow ") + (m.doc.find(sk) || m.doc.find(plane) ? "left something behind" : ""));
    }
}

}  // namespace

int checkFaces() {
    s_failures = 0;
    checkDelete();
    checkImported();
    checkOffset();
    checkDraft();
    checkThicken();
    checkExtent();
    checkByHand();
    checkChain();
    checkViews();
    checkCone();
    checkShell();
    checkRound();
    return s_failures;
}
