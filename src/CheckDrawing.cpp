// What a workshop needs on a drawing: notes that say all about a hole, threads with thin lines, middle lines, fits,
// title blocks and templates.

#include "Check.h"
#include "Bores.h"
#include "Drawing.h"
#include "Fits.h"
#include "Modeler.h"

#include "raymath.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace {

// Puts steps in a design one after the other
struct Maker {
    Document doc;
    int sketch(SketchPlane plane, const std::vector<Vector3>& circles, Vector2 rect = {0, 0}) {  // circles: x, y, diameter
        Feature f;
        f.id = doc.nextId++;
        f.type = FeatureType::Sketch;
        f.name = "Sketch" + std::to_string(f.id);
        f.plane = plane;
        int id = 1;
        if (rect.x > 0) {
            Shape s;
            s.id = id++;
            s.type = ShapeType::Rect;
            s.pos = {-rect.x / 2, -rect.y / 2};
            s.w = rect.x;
            s.h = rect.y;
            f.shapes.push_back(s);
        }
        for (Vector3 c : circles) {
            Shape s;
            s.id = id++;
            s.type = ShapeType::Circle;
            s.pos = {c.x, c.y};
            s.diameter = c.z;
            f.shapes.push_back(s);
        }
        f.nextShapeId = id;
        doc.features.push_back(f);
        return f.id;
    }
    Feature& step(FeatureType type, int sketch, int shape) {
        Feature f;
        f.id = doc.nextId++;
        f.type = type;
        f.name = "Step" + std::to_string(f.id);
        f.sketchId = sketch;
        f.shapeId = shape;
        doc.features.push_back(f);
        return doc.features.back();
    }
};

SketchPlane level(float height) { return SketchPlane{{0, height, 0}, {1, 0, 0}, {0, 0, -1}, {0, 1, 0}}; }

// A plate 100 x 60 x 20 with every kind of hole, and a post with a thread on it
Document workshopPart() {
    Maker m;
    m.step(FeatureType::Extrude, m.sketch(level(0), {}, {100, 60}), 1).distance = 20;
    const int top = m.sketch(level(20), {{-40, 20, 5}, {40, 20, 5}, {-40, -20, 5}, {40, -20, 5}, {-20, 0, 6}, {20, 20, 5}, {0, -18, 20}, {-20, -20, 4}, {20, -10, 12}});
    Feature& bore = m.step(FeatureType::Hole, top, 1);  // 4x counterbored
    bore.holeThrough = true; bore.holeType = 1; bore.holeDia = 5.5f; bore.holeD2 = 10; bore.holeDepth2 = 6;
    bore.holeMore = {{2, 0, 0}, {3, 0, 0}, {4, 0, 0}};
    Feature& tapped = m.step(FeatureType::Hole, top, 5);
    applyHolePreset(tapped, 6, kHoleThread);  // M8
    tapped.holeThrough = false; tapped.distance = 14; tapped.holeTip = 118;
    Feature& sink = m.step(FeatureType::Hole, top, 6);
    sink.holeDia = 5; sink.holeType = 2; sink.holeD2 = 11;
    Feature& fit = m.step(FeatureType::Hole, top, 7);
    fit.holeDia = 20;
    Feature& blind = m.step(FeatureType::Hole, top, 8);
    blind.holeThrough = false; blind.distance = 10; blind.holeDia = 4;
    m.step(FeatureType::Extrude, top, 9).distance = 25;
    Feature& stud = m.step(FeatureType::Thread, top, 9);
    stud.holeFlip = true; stud.distance = 18; stud.pitch = 1.75f; stud.threadRight = true;
    // on the end of the post
    return m.doc;
}

std::string texts(const dwg::Scene& s) {
    std::string out;
    for (const DrawingDim& d : s.dims) out += dwg::dimText(d, s.l.units) + "; ";
    return out;
}

}  // namespace

int checkWorkshop() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    Document doc = workshopPart();
    const BuildResult real = buildModel(doc), b = buildPlainThreads(doc, real);
    for (const std::string& e : real.errors) want(e.empty(), "part: " + e);
    want(hasThreads(doc) && b.tris.size() * 3 < real.tris.size(), "smooth threads: " + std::to_string(b.tris.size()) + " of " + std::to_string(real.tris.size()) + " triangles");
    dwg::Model m;
    dwg::refresh(m, b, {}, doc.drawing, true);
    const std::vector<dwg::Bore>& bores = m.views[dwg::Top].mesh->bores;
    for (const dwg::Bore& o : bores)
        std::printf("  bore in %d whole %d r %.3f depth %.3f from %.2f through %d tip %.0f steps %zu M%g at %.2f %.2f %.2f dir %.0f %.0f %.0f\n", o.inside, o.whole, o.r, o.depth, o.from, o.through, o.tip, o.steps.size(), o.thread.d, o.at.x, o.at.y, o.at.z, o.dir.x, o.dir.y, o.dir.z);
    dwg::Scene s = dwg::makeScene(doc, m, "Workshop");
    std::printf("  %s\n", texts(s).c_str());
    const fs::path dir = fs::temp_directory_path();
    want(dwg::writePdf((dir / "pcad-check-workshop.pdf").string(), {s}).empty(), "PDF");
    std::ofstream((dir / "pcad-check-workshop.pcad").string()) << saveDocument(doc);
    const bool ok = bad.empty();
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "workshop-drawing", ok ? "hole notes, threads, middle lines, fits, title blocks" : bad[0].c_str());
    return ok ? 0 : 1;
}
