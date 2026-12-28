// Drawings of several kinds of parts: turned, bent from sheet, with many holes, threaded. How the views lie on the paper, the sizes
// that come by themselves, and what happens to those placed by hand when the part changes.

#include "Check.h"
#include "CheckMaker.h"
#include "Bores.h"
#include "Demos.h"
#include "Drawing.h"
#include "DrawTurned.h"

#include <filesystem>
#include <fstream>
#include <iterator>

namespace {

int revolve(Maker& m, std::vector<Vector2> outline, int axis) {
    Feature f;
    f.plane = frontPlane(); f.planeName = "Front"; f.hidden = true;
    Shape s;
    s.id = f.nextShapeId++; s.type = ShapeType::Polyline; s.closed = true;
    s.bulges.assign(outline.size(), 0.0f);
    s.pts = std::move(outline);
    f.shapes.push_back(s);
    Feature r;
    r.sketchId = m.add(f, FeatureType::Sketch); r.shapeId = 1; r.axis = axis; r.angle = 360; r.body = 1;
    return m.add(r, FeatureType::Revolve);
}

// A shaft along X: 30 x 40, a collar, `mid` long with a cross hole, a groove, and M20 at the end
Document shaft(float mid, float collar) {
    Maker m;
    revolve(m, {{0, 0}, {0, 14}, {1, 15}, {40, 15}, {40, collar / 2}, {55, collar / 2}, {55, 12.5f}, {55 + mid, 12.5f}, {55 + mid, 8.5f}, {58 + mid, 8.5f}, {58 + mid, 10}, {87 + mid, 10}, {88 + mid, 9}, {88 + mid, 0}}, 0);
    Feature t;
    t.sketchId = m.sketch(88 + mid, {{0, 0, 20, 0}}, rightPlane()); t.shapeId = 1; t.distance = 28; t.pitch = 2.5f; t.threadRight = true;
    m.add(t, FeatureType::Thread);
    Feature h;
    h.sketchId = m.sketch(12.5f, {{55 + mid / 2, 0, 5, 0}}); h.shapeId = 1; h.body = 1; h.holeDia = 5; h.holeThrough = true;
    m.add(h, FeatureType::Hole);
    return m.doc;
}

// A plate w x 50 x 40 with a blind hole from the front, a slot in the top, and perhaps one hole more
Document block(float w, bool more) {
    Maker m;
    m.box(w, 50, 40);
    Feature h;
    h.sketchId = m.sketch(25, {{-20, 20, 8, 0}}, frontPlane()); h.shapeId = 1; h.body = 1; h.holeDia = 8; h.holeThrough = false; h.distance = 20; h.holeTip = 118;
    m.add(h, FeatureType::Hole);
    m.extrude(m.sketch(40, {{0, 0, 30, 20}}), -12, true);
    if (more) {
        h.sketchId = m.sketch(40, {{-30, 15, 5, 0}}); h.holeDia = 5; h.holeThrough = true;
        m.add(h, FeatureType::Hole);
    }
    return m.doc;
}

struct Drawn {
    Document doc;
    dwg::Model m;
    dwg::Scene scene;
    explicit Drawn(Document d) : doc(std::move(d)) { again(); }
    void again() {
        updateAttachedPlanes(doc);
        const BuildResult real = buildModel(doc), b = hasThreads(doc) && doc.drawing.threads == 0 ? buildPlainThreads(doc, real) : real;
        m.flats.clear();
        dwg::readFlats(m, doc, b, doc.drawing);
        dwg::refresh(m, b, {}, doc.drawing, true);
        lay();
    }
    void lay() { scene = dwg::makeScene(doc, m, "check"); }
    std::string says(const std::string& key) const {
        for (int i = 0; i < scene.autoCount; i++) if (scene.dims[i].key == key) return dwg::dimText(scene.dims[i], scene.l.units);
        return "";
    }
    std::string all() const {
        std::string out;
        for (const DrawingDim& d : scene.dims) out += d.key + "=" + dwg::dimText(d, scene.l.units) + "; ";
        return out;
    }
};

// Views, tables and the title block, and no two of them on top of each other. "" = fine
std::string crowded(const dwg::Scene& s) {
    std::vector<std::pair<std::string, Rectangle>> all = {{"title", s.l.titleBlock}};
    for (int v = 0; v < (int)s.l.shown.size(); v++) if (s.l.has(v)) all.push_back({"view " + std::to_string(v), s.l.box[v]});
    if (s.holeTable.rows) all.push_back({"holes", s.holeTable.box});
    if (s.bendTable.rows) all.push_back({"bends", s.bendTable.box});
    if (s.l.partsCount) all.push_back({"parts", s.l.parts});
    const Rectangle f = s.l.frame;
    for (size_t i = 0; i < all.size(); i++) {
        const Rectangle r = all[i].second;
        if (r.x < f.x - 0.01f || r.y < f.y - 0.01f || r.x + r.width > f.x + f.width + 0.01f || r.y + r.height > f.y + f.height + 0.01f) return all[i].first + " outside the frame";
        for (size_t k = i + 1; k < all.size(); k++) {
            const Rectangle c = GetCollisionRec(r, all[k].second);
            if (c.width > 0.01f && c.height > 0.01f) return all[i].first + " on " + all[k].first;
        }
    }
    return "";
}

}  // namespace

int checkDrawn() {
    s_failures = 0;
    const std::string dia = "\xC3\x98";
    {   // A turned part: every diameter and length on the view from the side, and none of them twice
        Drawn a(shaft(35, 40));
        const dwg::Turned t = dwg::findTurned(a.doc.drawing, a.m.views);
        std::string bad;
        auto want = [&](bool ok, const std::string& what) { if (!ok && bad.empty()) bad = what; };
        want(t.ok() && t.view == dwg::Front && t.level && t.cuts.size() == 6, "steps: " + std::to_string(t.cuts.size()));
        want(a.says("Front height") == dia + "40" && a.says("Front width") == "123", "overall: " + a.all());
        want(a.says("Front step 1 dia") == dia + "30" && a.says("Front step 3 dia") == dia + "25" && a.says("Front step 4 dia") == dia + "17" && a.says("Front step 5 dia") == "M20", "diameters: " + a.all());
        want(a.says("Front step 1 length") == "(40)" && a.says("Front step 2 length") == "15" && a.says("Front step 5 length") == "30", "lengths: " + a.all());
        want(a.says("Top height").empty() && a.all().find("Side dia") == std::string::npos, "said twice: " + a.all());
        want(a.says("Top dia 500") == dia + "5 THRU", "the cross hole: " + a.all());
        // longer in the middle and with a thicker collar: the same sizes, new numbers
        DrawingDim by;
        by.view = dwg::Front; by.kind = 0; by.a = {0, -14}; by.b = {90, -12.5f};
        a.doc.drawing.dims = {by};
        dwg::remember(a.doc.drawing, a.m);
        const DrawingSheet sheet = a.doc.drawing;
        Document longer = shaft(50, 46);
        longer.drawing = sheet;
        Drawn b(longer);
        want(b.says("Front height") == dia + "46" && b.says("Front step 3 length") == "(50)" && b.says("Front step 1 length") == "40" && b.says("Front width") == "138", "after a change: " + b.all());
        want(dwg::dimText(b.scene.dims.back(), b.scene.l.units) == "105" && !b.scene.loose.back(), "a size by hand after a change: " + dwg::dimText(b.scene.dims.back(), b.scene.l.units));
        // changed by hand: it keeps its sign
        DrawingDim e;
        e.key = "Front step 1 dia"; e.prefix = "2x ";
        b.doc.drawing.autoEdits = {e};
        b.lay();
        want(b.says(e.key) == "2x " + dia + "30", "with text before it: " + b.says(e.key));
        b.doc.drawing.turned = false;
        b.lay();
        want(b.says("Front height") == "46" && b.says("Front step 1 dia").empty(), "switched off: " + b.all());
        report(bad.empty(), "drawn-turned", bad.empty() ? "diameters and lengths of a shaft, also after a change" : bad);
    }
    {   // Not turned: a round top on a square foot
        Maker m;
        m.box(40, 40, 10);
        m.extrude(m.sketch(10, {{0, 0, 40, 0}}), 20);
        Drawn a(m.doc);
        report(!dwg::findTurned(a.doc.drawing, a.m.views).ok() && a.says("Front width") == "40", "drawn-not-turned", a.all());
    }
    {   // The views fill the paper, and nothing lies on anything else
        std::string bad;
        std::vector<Document> parts = {shaft(35, 40), block(80, false), block(400, true), shaft(700, 60)};
        for (int d : {1, 7, 12, 18, 26, 33, 37}) parts.push_back(makeDemo(d));
        int k = 0;
        for (Document& d : parts) {
            for (int way = 0; way < 5; way++) {
                d.drawing = DrawingSheet{};
                d.drawing.projection = way == 1;
                d.drawing.portrait = way == 2;
                d.drawing.partsList = d.drawing.autoBalloons = way == 3;
                if (way == 4) { d.drawing.holeView = dwg::Top; d.drawing.titleStyle = 1; }
                Drawn a(d);
                const std::string why = crowded(a.scene);
                if (!why.empty() && bad.empty()) bad = "part " + std::to_string(k) + ", way " + std::to_string(way) + ": " + why;
                for (int v = 0; v < 4; v++) if (!a.scene.l.has(v) && bad.empty()) bad = "part " + std::to_string(k) + ", way " + std::to_string(way) + ": view " + std::to_string(v) + " is gone";
            }
            k++;
        }
        DrawingSheet old;  // a drawing from before stays where it was
        old.fill = false;
        Drawn a(block(80, false));
        const float now = a.scene.l.scale, was = dwg::layoutSheet(old, a.m.views).scale;
        if (bad.empty() && !(now >= was)) bad = "smaller than before";
        report(bad.empty(), "drawn-layout", bad.empty() ? std::to_string(parts.size() * 5) + " sheets with room for everything" : bad);
    }
    {   // More holes than the sheet is tall: the table goes on beside itself, and the file has them all
        Maker m;
        m.box(300, 200, 10);
        std::vector<Maker::Drawn> dots;
        for (int i = 0; i < 170; i++) dots.push_back({-140.0f + (i % 17) * 17, -80.0f + (i / 17) * 17, 4, 0});
        Feature h;
        h.sketchId = m.sketch(10, dots); h.shapeId = 1; h.body = 1; h.holeDia = 4; h.holeThrough = true;
        for (int i = 2; i <= 170; i++) h.holeMore.push_back({i, 0, 0});
        m.add(h, FeatureType::Hole);
        m.doc.drawing.holeView = dwg::Top;
        Drawn a(m.doc);
        const dwg::Table& t = a.scene.holeTable;
        std::string bad;
        const Rectangle last = t.row(t.rows - 1), f = a.scene.l.frame;
        if (t.blocks() < 2 || last.y + last.height > f.y + f.height + 0.01f || last.x + last.width > f.x + f.width + 0.01f) bad = std::to_string(t.rows) + " rows in " + std::to_string(t.blocks()) + " blocks";
        if (a.scene.holes.size() != 170 || (t.rows < 170 && a.scene.holeCells.back().back() != "more")) bad += " holes missing without a word";
        const std::filesystem::path csv = std::filesystem::temp_directory_path() / "pcad-check-drawn.csv";
        dwg::writeCsv(csv.string(), a.scene);
        std::ifstream in(csv, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        in.close();
        std::filesystem::remove(csv);
        if (std::count(text.begin(), text.end(), '\n') != 171) bad += " the CSV has " + std::to_string(std::count(text.begin(), text.end(), '\n')) + " lines";
        if (a.all().find("170") != std::string::npos) bad += " a note beside the table";
        report(bad.empty(), "drawn-hole-table", bad.empty() ? "170 holes in " + std::to_string(t.blocks()) + " blocks" : bad);
    }
    {   // A hole from the side, and sizes by hand when the part gets wider and gets one hole more
        Document d = block(80, false);
        Drawn a(d);
        std::string bad;
        const dwg::ViewGeom& top = a.m.views[dwg::Top];
        Vector2 mouth{};
        const int bore = dwg::boreBeside(top, {-20, -15}, 1, mouth);
        if (bore < 0) bad = "no hole from the side";
        else {
            DrawingDim n;
            n.view = dwg::Top; n.kind = 8; n.hole = 1; n.a = mouth; n.b = {top.mesh->bores[bore].r, 10};
            DrawingDim w;
            w.view = dwg::Top; w.kind = 0; w.a = {-15, -10}; w.b = {15, -10};
            DrawingDim s = w;
            s.a = {-40, -25};
            a.doc.drawing.dims = {n, w, s};
            a.lay();
            auto hand = [](const Drawn& x, int i) { return dwg::dimText(x.scene.dims[x.scene.autoCount + i], x.scene.l.units) + (x.scene.loose[x.scene.autoCount + i] ? " (loose)" : ""); };
            if (hand(a, 0) != dia + "8 depth 20") bad = "says: " + hand(a, 0);
            dwg::remember(a.doc.drawing, a.m);
            Document wider = block(100, true);
            wider.drawing = a.doc.drawing;
            Drawn b(wider);
            if (hand(b, 0) != dia + "8 depth 20" || hand(b, 1) != "30" || hand(b, 2) != "65") bad += " after a change: " + hand(b, 0) + ", " + hand(b, 1) + ", " + hand(b, 2);
            Document back;
            std::string err;
            if (!loadDocument(saveDocument(wider), back, err) || saveDocument(back) != saveDocument(wider) || back.drawing.dims[0].kind != 8) bad += " from a file " + err;
        }
        if (!dwg::acrossRound(a.m.views[dwg::Top], {-24, -10}, {-16, -10}) || dwg::acrossRound(a.m.views[dwg::Top], {-15, -10}, {15, -10})) bad += " what is a diameter";
        report(bad.empty(), "drawn-from-the-side", bad.empty() ? "a note on a hole from the side, sizes that follow" : bad);
    }
    {   // Bent from sheet: the flat pattern has its size, its holes and a table of the bends
        Document d = makeDemo(37);
        std::string bad;
        int sheet = 0;
        for (Feature& f : d.features) if (f.type == FeatureType::SheetMetal) { sheet = f.id; f.flatView = false; }
        DrawingView v;
        v.kind = 2; v.parent = -1; v.sheet = sheet; v.pos = {150, 80};
        for (bool& off : d.drawing.off) off = true;
        d.drawing.iso = false;
        d.drawing.views = {v};
        d.drawing.bendView = dwg::FirstExtra;
        Drawn a(d);
        const auto& g = a.m.views[dwg::FirstExtra];
        if (g.bends.empty() || a.scene.bendTable.rows != (int)g.bends.size() || a.scene.bendCells.size() != g.bends.size() + 1) bad = std::to_string(g.bends.size()) + " bends, " + std::to_string(a.scene.bendTable.rows) + " rows";
        else if (a.scene.bendCells[1][0] != "1" || a.scene.bendCells[1][2] != "90\xC2\xB0") bad = "says " + a.scene.bendCells[1][0] + " " + a.scene.bendCells[1][2];
        int sizes = 0;
        for (int i = 0; i < a.scene.autoCount; i++) sizes += a.scene.dims[i].view == dwg::FirstExtra && a.scene.dims[i].kind < 2;
        if (sizes != 2) bad += " its size: " + a.all();
        if (a.all().find("THRU") == std::string::npos) bad += " its holes: " + a.all();
        DrawingSheet gone = d.drawing;
        dwg::removeView(gone, dwg::FirstExtra);
        if (gone.bendView != -1) bad += " a table without its view";
        report(bad.empty(), "drawn-bend-table", bad.empty() ? std::to_string(a.scene.bendTable.rows) + " bends numbered, with the size of the blank" : bad);
    }
    {   // How long a weld is, and what an older file says about all this
        Document d = block(80, false);
        DrawingSymbol y;
        y.kind = 3; y.view = dwg::Front; y.at = {-40, 0}; y.pos = {-20, 15}; y.text = "a4"; y.run = "3x50 (100)"; y.side = 2; y.run2 = "120";
        d.drawing.symbols = {y};
        std::string bad, file = saveDocument(d), err;
        Document back;
        if (!loadDocument(file, back, err) || saveDocument(back) != file || back.drawing.symbols[0].run != "3x50 (100)" || back.drawing.symbols[0].run2 != "120" || back.drawing.symbols[0].site) bad = "from a file " + err;
        for (const char* key : {"\"turned\": true", "\"fill\": true"})
            if (const size_t at = file.find(key); at != std::string::npos) file.replace(at, std::string(key).size(), "\"none\": true");
            else bad += std::string(" not in the file: ") + key;
        if (!loadDocument(file, back, err) || back.drawing.turned || back.drawing.fill) bad += " an older drawing changes its look " + err;
        report(bad.empty(), "drawn-files", bad.empty() ? "length of a weld, and older drawings as they were" : bad);
    }
    return s_failures;
}
