// Checks that lofts, sweeps, coils, threads and grip patterns are saved as smooth surfaces in STEP files (Skin.h).
// PCAD_STEP_OUT=folder keeps the files, to open them in another program.
#include "Check.h"
#include "Demos.h"
#include "Modeler.h"
#include "StepFile.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace {

// Puts a design together
struct Maker {
    Document doc;

    int sketch(const std::vector<Shape>& shapes, SketchPlane plane, float up = 0) {
        Feature s;
        s.id = doc.nextId++; s.type = FeatureType::Sketch; s.name = "Sketch" + std::to_string(s.id); s.planeName = "Top";
        s.plane = plane;
        s.plane.origin = {plane.n.x * up, plane.n.y * up, plane.n.z * up};
        s.planeOffset = up;
        for (Shape one : shapes) { one.id = s.nextShapeId++; s.shapes.push_back(one); }
        doc.features.push_back(s);
        return s.id;
    }
    Feature& step(FeatureType type, int sketch, int shape = 1) {
        Feature f;
        f.id = doc.nextId++; f.type = type; f.name = "Step" + std::to_string(f.id); f.sketchId = sketch; f.shapeId = shape;
        doc.features.push_back(f);
        return doc.features.back();
    }
};

Shape line(std::vector<Vector2> pts, std::vector<float> bulges = {}, bool spline = false) {
    Shape s;
    s.type = ShapeType::Polyline; s.pts = std::move(pts); s.bulges = std::move(bulges); s.spline = spline;
    return s;
}
Shape sided(int sides, float across) {
    Shape s;
    s.type = ShapeType::Polygon; s.sides = sides; s.diameter = across;
    return s;
}

}  // namespace

int checkSkin() {
    int failures = 0;
    struct Case {
        const char* name;
        int         faces;  // at most
        std::function<void(Maker&)> make;
    };
    auto extrude = [](Maker& m, Shape s, float high) -> Feature& {
        Feature& f = m.step(FeatureType::Extrude, m.sketch({s}, topPlane()));
        f.distance = high;
        return f;
    };
    auto loft = [](Maker& m, const std::vector<Shape>& through, float apart) -> Feature& {
        std::vector<int> in;
        for (size_t k = 0; k < through.size(); k++) in.push_back(m.sketch({through[k]}, topPlane(), apart * k));
        Feature& f = m.step(FeatureType::Loft, in[0]);
        f.sketchId2 = in[1]; f.shapeId2 = 1;
        for (size_t k = 2; k < in.size(); k++) f.loftMore.push_back({in[k], 1});
        return f;
    };
    auto sweep = [](Maker& m, Shape s, Shape path) -> Feature& {
        const int a = m.sketch({s}, topPlane()), b = m.sketch({path}, frontPlane());
        Feature& f = m.step(FeatureType::Sweep, a);
        f.sketchId2 = b; f.shapeId2 = 1;
        return f;
    };
    auto cut = [](Maker& m, Shape s) {  // right through
        Feature& f = m.step(FeatureType::Extrude, m.sketch({s}, topPlane(), -100));
        f.distance = 300; f.cut = true;
    };
    const Shape square = makeRect(1, {-10, -10}, 20, 20, 0), soft = makeRect(1, {-10, -10}, 20, 20, 3), round = makeCircle(1, {0, 0}, 20);
    // (bend: runs into its arc with a small corner, curve: without one)
    const Shape bend = line({{0, 0}, {0, 30}, {40, 60}}, {0, -0.4f}), curve = line({{0, 0}, {0, 30}, {30, 60}}, {0, -0.41421f}), wave = line({{0, 0}, {3, 25}, {-8, 50}, {10, 80}}, {}, true);
    const std::vector<Case> cases = {
        {"loft round to square", 16, [&](Maker& m) { loft(m, {round, square}, 30); }},
        {"loft round to round", 4, [&](Maker& m) { loft(m, {round, makeCircle(1, {0, 0}, 8)}, 30); }},
        {"loft round, aside", 4, [&](Maker& m) { loft(m, {round, makeCircle(1, {9, 4}, 8)}, 30); }},
        {"loft square to square", 12, [&](Maker& m) { loft(m, {square, makeRect(1, {-5, -5}, 10, 10, 0)}, 30); }},
        {"loft soft, 3 shapes", 20, [&](Maker& m) { loft(m, {soft, makeCircle(1, {4, 0}, 12), makeRect(1, {-9, -6}, 18, 12, 2)}, 20); }},
        {"loft star to round", 60, [&](Maker& m) { Shape s = sided(5, 30); s.starInner = 50; loft(m, {s, round}, 25); }},
        {"loft with a rail", 6, [&](Maker& m) {
            const int rail = m.sketch({line({{10, 0}, {10, 30}}, {-0.4f})}, frontPlane());
            loft(m, {round, round}, 30).loftRails = {{rail, 1}};
        }},
        {"loft with two rails", 20, [&](Maker& m) {
            const int a = m.sketch({line({{10, 0}, {10, 30}}, {-0.3f})}, frontPlane()), b = m.sketch({line({{-10, 0}, {-10, 30}}, {0.2f})}, frontPlane());
            loft(m, {soft, soft}, 30).loftRails = {{a, 1}, {b, 1}};
        }},
        {"loft with a hole", 20, [&](Maker& m) { loft(m, {round, square, round}, 20); cut(m, makeCircle(1, {3, 1}, 6)); }},
        {"loft cut in half", 20, [&](Maker& m) { loft(m, {round, makeCircle(1, {6, 0}, 14), round}, 20); cut(m, makeRect(1, {0.3f, -50}, 50, 100, 0)); }},
        {"sweep twisted", 6, [&](Maker& m) { sweep(m, square, line({{0, 0}, {0, 50}})).twist = 120; }},
        {"sweep twisted far", 40, [&](Maker& m) { sweep(m, square, line({{0, 0}, {0, 90}})).twist = -800; }},
        {"sweep twisted, bent", 28, [&](Maker& m) { Feature& f = sweep(m, soft, bend); f.twist = 90; f.endScale = 60; }},
        {"sweep twisted, curved", 28, [&](Maker& m) { Feature& f = sweep(m, soft, curve); f.twist = 90; f.endScale = 60; }},
        {"sweep narrowing", 12, [&](Maker& m) { sweep(m, soft, line({{0, 0}, {0, 50}})).endScale = 40; }},
        {"sweep round, wavy", 8, [&](Maker& m) { sweep(m, round, wave); }},
        {"sweep square, wavy", 8, [&](Maker& m) { sweep(m, makeRect(1, {-4, -4}, 8, 8, 0), wave); }},
        {"sweep round a corner", 10, [&](Maker& m) { sweep(m, square, line({{0, 0}, {0, 50}, {50, 80}})); }},
        {"pipe, wavy", 12, [&](Maker& m) { Feature& f = sweep(m, round, wave); f.pipeD = 8; f.pipeWall = 1; }},
        {"extrude twisted", 6, [&](Maker& m) { extrude(m, square, 40).twist = 90; }},
        {"extrude twisted, hollow", 30, [&](Maker& m) { Feature& f = extrude(m, sided(6, 40), -60); f.twist = 200; f.endScale = 130; f.shell = true; f.wall = 1.6f; }},
        {"spring", 48, [&](Maker& m) { Feature& f = m.step(FeatureType::Coil, m.sketch({round}, topPlane())); f.coilTurns = 5.3f; f.pitch = 5; f.coilWire = 2; }},
        {"spring, square wire", 60, [&](Maker& m) { Feature& f = m.step(FeatureType::Coil, m.sketch({round}, frontPlane())); f.coilTurns = 5; f.pitch = 4; f.coilWire = 2.5f; f.coilSquare = true; f.holeFlip = true; }},
        {"bolt", 160, [&](Maker& m) {
            Feature& f = extrude(m, makeCircle(1, {0, 0}, 8), 25);
            const int s = f.sketchId;
            Feature& t = m.step(FeatureType::Thread, s); t.distance = 16; t.pitch = 1.25f; t.holeFlip = true;
        }},
        {"threaded hole", 160, [&](Maker& m) {
            extrude(m, makeRect(1, {-10, -10}, 20, 20, 0), 12);
            Feature& t = m.step(FeatureType::Hole, m.sketch({makeCircle(1, {1, 2}, 8)}, topPlane(), 12));
            t.distance = 10; t.pitch = 1.25f; t.holeType = 0; t.holeKind = kHoleThread; t.clearance = 0.2f;
        }},
        {"thread on a round face", 160, [&](Maker& m) {
            extrude(m, makeRect(1, {-12, -12}, 24, 24, 0), 14);
            Feature& hole = m.step(FeatureType::Extrude, m.sketch({makeCircle(1, {1, 2}, 8.5f)}, topPlane(), 14));
            hole.distance = -14.5f; hole.cut = true;
            const int s = hole.sketchId;
            Feature& t = m.step(FeatureType::Thread, s); t.pitch = 1.5f; t.threadInside = t.threadOnFace = t.threadFull = t.cut = true; t.distance = 5;
        }},
        {"thread on a tube", 160, [&](Maker& m) {
            const int s = extrude(m, makeCircle(1, {0, 0}, 20), 14).sketchId;
            cut(m, makeCircle(1, {0, 0}, 12));
            Feature& t = m.step(FeatureType::Thread, s); t.pitch = 1.5f; t.threadOnFace = true; t.distance = 9; t.holeFlip = true;
        }},
        {"grip, crossing", 1500, [&](Maker& m) { extrude(m, makeCircle(1, {0, 0}, 36), 12).knurl = 0.8f; }},
        {"grip, straight", 400, [&](Maker& m) { Feature& f = extrude(m, makeCircle(1, {0, 0}, 36), 12); f.knurl = 0.8f; f.knurlStraight = true; }},
        {"turned and moved", 8, [&](Maker& m) {
            const int body = loft(m, {round, makeCircle(1, {6, 0}, 14), soft}, 20).body;
            Feature& f = m.step(FeatureType::Move, 0, 0); f.body = body; f.moveAxis = 0; f.angle = 35; f.move = {5, 60, -3};
        }},
        {"scaled", 20, [&](Maker& m) { loft(m, {round, makeCircle(1, {6, 0}, 14), soft}, 20); m.step(FeatureType::Scale, 0, 0).scale = 2.5f; }},
    };
    const char* folder = std::getenv("PCAD_STEP_OUT");
    for (const Case& c : cases) {
        Maker m;
        c.make(m);
        updateAttachedPlanes(m.doc);
        const BuildResult r = buildModel(m.doc);
        std::string err;
        for (const std::string& e : r.errors) if (!e.empty()) err = e;
        const auto t0 = std::chrono::steady_clock::now();
        const std::vector<step::Solid> parts = stepBodies(m.doc, r);
        step::WriteReport w;
        step::ReadReport rr;
        std::vector<step::Solid> back;
        const std::string text = parts.empty() ? "" : step::write(parts, c.name, w, err);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const int faces = w.planes + w.round + w.curved;
        double was = 0, is = 0;
        const bool read = !text.empty() && step::read(text, back, rr, err);
        for (const step::Solid& s : parts) was += step::volume(s);
        for (const step::Solid& s : back) is += step::volume(s);
        const bool ok = err.empty() && read && !w.facets && !w.roughBodies && faces <= c.faces && std::fabs(is - was) < 0.006 * was;
        std::printf("%s skin %-24s %d flat, %d round, %d curved, %d small flat pieces, %.0f mm3 (the part: %.0f), %zu kB in %.0f ms %s\n", ok ? "ok  " : "FAIL", c.name, w.planes, w.round, w.curved,
                    w.facets, is, was, text.size() / 1024, ms, err.c_str());
        failures += !ok;
        if (folder && !text.empty()) {
            std::string file = c.name;
            for (char& ch : file) if (ch == ' ' || ch == ',') ch = '-';
            std::ofstream(std::string(folder) + "/" + file + ".step", std::ios::binary) << text;
        }
    }
    {   // a thread in a file from before they were made along their crests stays as it was
        Maker m;
        const int s = extrude(m, makeCircle(1, {0, 0}, 8), 25).sketchId;
        Feature& t = m.step(FeatureType::Thread, s);
        t.distance = 16; t.pitch = 1.25f; t.holeFlip = true;
        std::string text = saveDocument(m.doc), err;
        Document now, old;
        const bool same = loadDocument(text, now, err) && now.features.back().threadExact;
        for (std::string field : {"\"threadExact\": true", "\"threadExact\":true"})
            if (const size_t at = text.find(field); at != std::string::npos) text.replace(at, field.size(), "\"other\":1");
        const bool read = loadDocument(text, old, err) && !old.features.back().threadExact;
        const size_t a = buildModel(now).tris.size(), b = buildModel(old).tris.size();
        const bool ok = same && read && b > 2 * a;
        std::printf("%s skin %-24s %zu triangles, %zu in an older file %s\n", ok ? "ok  " : "FAIL", "thread, old file", a, b, err.c_str());
        failures += !ok;
    }
    return failures;
}
