// What a workshop needs on a drawing: notes that say all about a hole, threads with thin lines, middle lines, fits,
// title blocks and templates.

#include "Check.h"
#include "Bores.h"
#include "Drawing.h"
#include "DrawTemplates.h"
#include "Fits.h"
#include "Modeler.h"

#include "raymath.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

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

std::string readAll(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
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
    const dwg::ViewGeom &top = m.views[dwg::Top], &front = m.views[dwg::Front];
    want(top.mesh->bores.size() == 10, std::to_string(top.mesh->bores.size()) + " holes and shafts found, not 10");

    // Automatic notes say all about the holes
    dwg::Scene s = dwg::makeScene(doc, m, "Workshop");
    const std::string all = texts(s);
    for (const char* note : {"4\xC3\x97 \xC3\x98" "5.5 THRU, counterbore \xC3\x98" "10 depth 6; ", "; M8 depth 14; ", "; \xC3\x98" "20 THRU; ", "\xC3\x98" "5 THRU, countersink \xC3\x98" "11 \xC3\x97 90\xC2\xB0; ", "; \xC3\x98" "4 depth 10; ", "; M12; "})
        want(all.find(note) != std::string::npos, std::string("no note \"") + note + "\" in: " + all);
    want(top.thin.size() == 1 && front.thin.size() >= 2, "thin lines of the threads: " + std::to_string(top.thin.size()) + " and " + std::to_string(front.thin.size()));
    want(front.axisLines.size() == 5, std::to_string(front.axisLines.size()) + " middle lines from the front");
    {  // the notes keep out of each other's way
        const dwg::Measure wide = [](const std::string& t, float h) { return t.size() * h * 0.5f; };
        std::vector<Rectangle> boxes;
        for (const DrawingDim& d : s.dims)
            for (const dwg::SheetText& t : dwg::dimShape(d, s.l, wide).texts) if (t.angle == 0) boxes.push_back({t.at.x - (t.align == 1 ? t.w / 2 : t.align == 2 ? t.w : 0), t.at.y - t.h * 0.8f, t.w, t.h * 0.8f});
        int over = 0;
        for (size_t i = 0; i < boxes.size(); i++) for (size_t j = 0; j < i; j++) over += CheckCollisionRecs(boxes[i], boxes[j]);
        want(!over, std::to_string(over) + " notes lie over each other");
    }

    {  // threads that were made by clicking a rod and a hole
        Maker c;
        c.step(FeatureType::Extrude, c.sketch(level(0), {}, {60, 40}), 1).distance = 20;
        const int on = c.sketch(level(20), {{-15, 0, 12}, {15, 0, 6.8f}});
        c.step(FeatureType::Extrude, on, 1).distance = 25;
        Feature& bore = c.step(FeatureType::Hole, on, 2);
        bore.holeThrough = true; bore.holeDia = 6.8f;
        for (int k : {1, 2}) {
            Feature& t = c.step(FeatureType::Thread, on, k);
            t.threadOnFace = t.threadFull = t.threadRight = true;
            t.threadInside = t.cut = k == 2; t.holeFlip = k == 1; t.body = 1; t.pitch = k == 1 ? 1.75f : 1.25f;
        }
        const BuildResult turns = buildModel(c.doc), smooth = buildPlainThreads(c.doc, turns);
        for (const std::string& e : turns.errors) want(e.empty(), "clicked threads: " + e);
        dwg::Model cm;
        dwg::refresh(cm, smooth, {}, c.doc.drawing, true);
        std::string found;
        for (const dwg::Bore& h : cm.views[dwg::Top].mesh->bores) if (h.threaded()) found += (h.inside ? " hole M" : " rod M") + std::to_string((int)h.thread.d) + (h.through ? " through" : "");
        want(smooth.tris.size() * 3 < turns.tris.size() && found.find("hole M8 through") != std::string::npos && found.find("rod M12") != std::string::npos, "clicked threads:" + found + ", " + std::to_string(smooth.tris.size()) + " of " + std::to_string(turns.tris.size()) + " triangles");
    }

    // A note put on by hand takes the place of the automatic one, counts the holes, and follows the part
    const size_t before = s.dims.size();
    DrawingDim note;
    note.view = dwg::Top;
    note.kind = 3;
    note.hole = 1;
    for (const dwg::Circle& c : top.circles) if (std::fabs(c.r - 5) < 0.01f) { note.a = c.c; note.b = {c.r, 12}; }
    doc.drawing.dims.push_back(note);
    s = dwg::makeScene(doc, m, "");
    want(s.dims.size() == before && dwg::dimText(s.dims.back()).rfind("4\xC3\x97 \xC3\x98" "5.5 THRU", 0) == 0 && !s.loose.back(), "hole note by hand: " + dwg::dimText(s.dims.back()));
    dwg::remember(doc.drawing, m);
    Document deeper = doc;
    for (Feature& f : deeper.features) if (f.type == FeatureType::Hole && f.holeType == 1) f.holeDepth2 = 8;
    dwg::Model m2;
    dwg::refresh(m2, buildPlainThreads(deeper, buildModel(deeper)), {}, deeper.drawing, true);
    want(dwg::dimText(dwg::makeScene(deeper, m2, "").dims.back()).find("\xC3\x98" "10 depth 8") != std::string::npos, "the note follows the part");

    // Fits: values from the table of ISO 286-2
    struct { const char* cls; float size, lo, up; } table[] = {{"H7", 20, 0, .021f}, {"H8", 50, 0, .039f}, {"g6", 20, -.020f, -.007f}, {"f7", 40, -.050f, -.025f}, {"k6", 25, .002f, .015f}, {"p6", 30, .022f, .035f}, {"N7", 20, -.028f, -.007f}, {"P7", 25, -.035f, -.014f}, {"JS7", 10, -.0075f, .0075f}, {"h9", 8, -.036f, 0}};
    for (const auto& t : table) {
        float lo = 9, up = 9;
        want(fits::limits(t.cls, t.size, lo, up) && std::fabs(lo - t.lo) < 2e-5f && std::fabs(up - t.up) < 2e-5f, std::string(t.cls) + " on " + std::to_string(t.size) + ": " + std::to_string(lo) + " / " + std::to_string(up));
    }
    float lo, up;
    want(!fits::limits("Q7", 20, lo, up) && !fits::limits("H", 20, lo, up) && !fits::limits("H7", 900, lo, up) && !fits::known("6H") && fits::known("H7/g6") && !fits::known("g6/H7"), "what is no class");
    DrawingDim d;
    d.kind = 3;
    d.b = {10, 8};
    d.fit = "H7";
    d.tol = 5;
    want(dwg::dimText(d) == "\xC3\x98" "20 H7 +0.021 / 0", "fit with deviations: " + dwg::dimText(d));
    d.tol = 6;
    want(dwg::dimText(d) == "\xC3\x98" "20 H7 20.021 / 20", "fit with limits: " + dwg::dimText(d));
    d.fit = "what";
    want(dwg::dimText(d) == "\xC3\x98" "20 what", "a class nobody knows: " + dwg::dimText(d));

    // Hole table
    DrawingSheet& sh = doc.drawing;
    sh.holeView = dwg::Top;
    s = dwg::makeScene(doc, m, "");
    want(s.holeCells.size() == 9 && s.holeCells[0].size() == 4 && s.holes[0].what == "\xC3\x98" "4 " SIGN_DEPTH "10", "hole table: " + std::to_string(s.holeCells.size()) + " lines, " + s.holes[0].what);
    sh.holeGroup = true;
    s = dwg::makeScene(doc, m, "");
    bool four = false;
    for (const auto& row : s.holeCells) four |= row.size() == 3 && row[1] == "4" && row[2].find("5.5 THRU") != std::string::npos;
    want(s.holeCells.size() == 6 && four, "hole table by kind: " + std::to_string(s.holeCells.size()) + " lines");
    const fs::path dir = fs::temp_directory_path();
    want(dwg::writeCsv((dir / "pcad-check-workshop.csv").string(), s).empty() && readAll(dir / "pcad-check-workshop.csv").find("counterbore") != std::string::npos, "hole table as CSV");

    // Signs: a weld on every side and of every kind, and a frame with two lines
    for (int k = 0; k < 6; k++) {
        DrawingSymbol y;
        y.kind = 3;
        y.view = dwg::Front;
        y.at = {-50.0f + 8 * k, 0};
        y.pos = {k % 2 ? 6.0f : -6.0f, -14.0f - 9 * k};
        y.type = k;
        y.text = k == 0 ? "a4" : "";
        y.side = k % 3;
        y.around = k == 0;
        y.site = k == 1;
        if (k == 2) y.datums = "111";
        sh.symbols.push_back(y);
        want(!dwg::symbolShape(y, s.l, [](const std::string& t, float h) { return t.size() * h * 0.5f; }).lines.empty(), "weld sign");
    }
    DrawingSymbol frame;
    frame.kind = 1;
    frame.view = dwg::Front;
    frame.at = {50, 20};
    frame.pos = {20, -20};
    frame.type = 9;
    frame.text = "0.2";
    frame.datums = "A B C";
    frame.dia = frame.around = frame.two = frame.dia2 = true;
    frame.type2 = 9;
    frame.text2 = "0.05";
    frame.datums2 = "A";
    sh.symbols.push_back(frame);

    // The big title block: what is in it, the weight, a template
    sh.titleStyle = 1;
    sh.material = "Aluminium 6082";
    sh.company = "Verksted AS";
    sh.checkedBy = "Kari";
    sh.surface = "Ra 3.2";
    sh.generalTol = 2;
    sh.fields = {{"Heat treatment", "None"}, {"Order", "1007"}, {"Colour", ""}, {"Customer", "Fjord"}, {"Sixth", "6"}};
    s = dwg::makeScene(doc, m, "Workshop");
    want(std::fabs(s.l.titleBlock.height - 66) < 0.01f && s.l.titleBlock.y + 66 <= s.l.paper.y, "size of the big title block");
    const std::string weight = dwg::weightText(sh, s.items, m.bodies);
    want(weight.size() > 2 && weight.substr(weight.size() - 2) == " g" && std::fabs(std::stof(weight) - 303) < 3, "weight: " + weight + ", should be 303 g");  // worked out by hand: 112.2 cm3
    sh.material = "Unobtainium";
    want(dwg::weightText(sh, s.items, m.bodies).empty(), "the weight of a material nobody knows");
    sh.material = "Aluminium 6082";
    const std::string pdf = (dir / "pcad-check-workshop.pdf").string();
    want(dwg::writePdf(pdf, {dwg::makeScene(doc, m, "Workshop")}).empty(), "PDF");
    const std::string page = readAll(pdf);
    for (const char* word : {"Verksted AS", "Heat treatment", "1007", "ISO 2768-m", "Ra 3.2", "Fjord", "111"}) want(page.find(word) != std::string::npos, std::string("not in the PDF: ") + word);

    dwg::Templates t;
    t.start = "Shop";
    t.all["Shop"] = sheetLook(sh);
    const std::string kept = (dir / "pcad-check-templates.json").string();
    want(dwg::writeTemplates(kept, t), "saving templates");
    const dwg::Templates back = dwg::readTemplates(kept);
    DrawingSheet fresh;
    fresh.title = "Mine";
    fresh.fields = {{"Order", "2000"}};
    want(back.start == "Shop" && back.all.count("Shop") && applyLook(fresh, back.all.at("Shop")), "reading templates");
    want(fresh.titleStyle == 1 && fresh.company == "Verksted AS" && fresh.title == "Mine" && fresh.material.empty() && fresh.dims.empty() && fresh.symbols.empty() && fresh.holeView < 0 && fresh.fields.size() == 5 && fresh.fields[1].second == "2000",
         "what a template changes");
    want(!applyLook(fresh, "{}") && !applyLook(fresh, "nonsense") && fresh.title == "Mine", "a template that is none");
    std::ofstream(kept) << "{ broken";
    want(dwg::readTemplates(kept).all.empty(), "a broken file with templates");

    // Saved and opened again it is the same; a drawing from before all this looks like it did
    std::string file = saveDocument(doc), error;
    Document again;
    want(loadDocument(file, again, error) && saveDocument(again) == file && again.drawing.symbols.back().text2 == "0.05" && again.drawing.dims.back().hole == 1, "saved and opened: " + error);
    std::ofstream((dir / "pcad-check-workshop.pcad").string()) << file;
    for (const char* key : {"\"holeNotes\": true,", "\"axes\": true,", "\"threads\": 0,"})
        if (const size_t at = file.find(key); at != std::string::npos) file.erase(at, std::string(key).size());
        else want(false, std::string("not in the file: ") + key);
    want(loadDocument(file, again, error), "an older file: " + error);
    want(!again.drawing.holeNotes && !again.drawing.axes && again.drawing.threads == 1, "an older drawing keeps its look");
    again.drawing.dims.clear();
    again.drawing.symbols.clear();
    again.drawing.holeGroup = false;
    dwg::Model old;
    dwg::refresh(old, real, {}, again.drawing, true);
    const dwg::Scene was = dwg::makeScene(again, old, "");
    want(texts(was).find("THRU") == std::string::npos && texts(was).find("depth") == std::string::npos && was.holeCells[0].back() == "\xC3\x98", "old notes: " + texts(was));
    for (const char* f : {"pcad-check-workshop.csv", "pcad-check-templates.json"}) fs::remove(dir / f);
    const bool ok = bad.empty();
    for (size_t i = 1; i < bad.size(); i++) std::printf("     %s\n", bad[i].c_str());
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "workshop-drawing", ok ? "hole notes, threads, middle lines, fits, title blocks" : bad[0].c_str());
    return ok ? 0 : 1;
}
