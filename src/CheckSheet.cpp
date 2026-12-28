// Checks for sheet metal (SheetMetal.cpp): where flanges stand, corners, slots, hems, bent profiles, and holes made on the bent
// part that have to be in the right place in the flat pattern. With K-factor 0.5 bending keeps the volume, so the folded part
// must weigh what its flat pattern does.
#include "Check.h"
#include "Components.h"
#include "Drawing.h"
#include "Demos.h"
#include "DxfIO.h"
#include "Modeler.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <tuple>

namespace {

int s_failures = 0;

struct Sheet {
    Document doc;
    int      sketch = 0, sheet = 0;

    int add(Feature f, FeatureType t) {
        f.id = doc.nextId++; f.type = t; f.name = doc.newName(t);
        doc.features.push_back(f);
        return f.id;
    }
    Feature& at(int id) { return *doc.find(id); }
    // A plate w by h from the origin, 2 thick, bent with radius 2
    Sheet(float w, float h, bool fitted = true) {
        Feature sk;
        sk.plane = topPlane(); sk.planeName = "Top"; sk.hidden = true;
        sk.shapes = {makeRect(1, {0, 0}, w, h)};
        sk.nextShapeId = 2;
        sketch = add(sk, FeatureType::Sketch);
        sheetOf(1, fitted);
    }
    explicit Sheet(std::vector<Vector2> pts, bool closed = true, bool fitted = true, float width = 0) {
        Feature sk;
        sk.plane = topPlane(); sk.planeName = "Top"; sk.hidden = true;
        Shape s;
        s.id = 1; s.pts = std::move(pts); s.closed = closed;
        sk.shapes = {s};
        sk.nextShapeId = 2;
        sketch = add(sk, FeatureType::Sketch);
        sheetOf(1, fitted);
        at(sheet).contour = !closed;
        at(sheet).distance = width;
    }
    void sheetOf(int shape, bool fitted) {
        Feature f;
        f.sketchId = sketch; f.shapeId = shape;
        f.sheetThickness = 2; f.bendRadius = 2; f.kFactor = 0.5f;
        if (fitted) { f.cornerGap = 0.4f; f.reliefKind = 1; f.reliefWidth = 2; f.reliefDepth = 1; }
        sheet = add(f, FeatureType::SheetMetal);
    }
    // The edge whose middle in the flat pattern is nearest to p
    Feature::SheetEdge near(Vector2 p) {
        sheet::Layout L;
        std::string err;
        Feature::SheetEdge best{0, -1, 0};
        float bd = 1e9f;
        if (!sheet::layout(doc, sheet, L, err)) return best;
        for (const sheet::Edge& e : L.edges)
            if (float d = Vector2Distance(Vector2Scale(Vector2Add(e.a, e.b), 0.5f), p); d < bd) { bd = d; best.owner = e.owner; best.seg = e.seg; }
        return best;
    }
    int flange(std::vector<Vector2> on, float height, int pos = 1, int from = 1, float angle = 90, bool down = false) {
        Feature f;
        f.sourceId = sheet; f.distance = height; f.angle = angle; f.bendPos = pos; f.heightFrom = from; f.holeFlip = down;
        for (size_t k = 0; k < on.size(); k++) {
            Feature::SheetEdge e = near(on[k]);
            e.key = (int)k;
            if (k == 0) { f.edgeOwner = e.owner; f.edgeSeg = e.seg; } else f.moreEdges.push_back(e);
        }
        return add(f, FeatureType::Flange);
    }
    // A hole of this diameter right through everything at x, y of a plane
    int hole(SketchPlane plane, float x, float y, float d) {
        Feature sk;
        sk.plane = plane; sk.planeName = "Top"; sk.hidden = true;
        sk.shapes = {makeCircle(1, {x, y}, d)};
        sk.nextShapeId = 2;
        Feature f;
        f.sketchId = add(sk, FeatureType::Sketch); f.shapeId = 1;
        f.distance = 500; f.symmetric = true; f.cut = true; f.body = 0;
        return add(f, FeatureType::Extrude);
    }
};

int openEdges(const BuildResult& r) {
    std::map<std::tuple<float, float, float, float, float, float>, int> sides;
    for (const Triangle3& t : r.tris)
        for (auto [a, b] : {std::pair{t.a, t.b}, std::pair{t.b, t.c}, std::pair{t.c, t.a}}) {
            sides[{a.x, a.y, a.z, b.x, b.y, b.z}]++;
            sides[{b.x, b.y, b.z, a.x, a.y, a.z}]--;
        }
    int n = 0;
    for (auto& [e, k] : sides) n += k != 0;
    return n;
}

// Builds it, folded and as a flat pattern, and compares: the size of the bent part (w, d, h; 0 = any), the volumes, and
// the area of the flat pattern (0 = any). bodies: in how many loose pieces it is (they must hang together).
void sheetCheck(const char* name, Sheet& s, Vector3 size, double area, const std::string& wantError = "", double loose = 0.004) {
    std::string why;
    const BuildResult r = buildModel(s.doc);
    std::string error;
    for (const std::string& e : r.errors) if (!e.empty() && error.empty()) error = e;
    if (!wantError.empty()) {
        const bool ok = error.find(wantError) != std::string::npos;
        std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name, ok ? ("says: " + error).c_str() : ("wrong answer: " + error).c_str());
        s_failures += !ok;
        return;
    }
    char buf[300];
    double v = 0;
    for (const BodyStats& b : bodyStats(r)) v += b.volume;
    const Vector3 is = Vector3Subtract(r.boundsMax, r.boundsMin);
    sheet::Layout L;
    std::string err, note;
    if (!flatPattern(s.doc, r, s.sheet, L, err, note)) error += err;
    const float t = s.at(s.sheet).sheetThickness;
    if (!error.empty()) why = error;
    else if (!note.empty()) why = note;
    else if (openEdges(r)) why = "not closed";
    else if ((size.x && std::fabs(is.x - size.x) > 0.02f) || (size.y && std::fabs(is.y - size.y) > 0.02f) || (size.z && std::fabs(is.z - size.z) > 0.02f)) why = "wrong size";
    else if (std::fabs(v - L.flatArea * t) > v * loose) why = "the flat pattern doesn't weigh the same";
    else if (area && std::fabs(L.flatArea - area) > area * 1e-3) why = "wrong area";
    else {  // shown flat it is that flat pattern
        s.at(s.sheet).flatView = true;
        const BuildResult f = buildModel(s.doc);
        double fv = 0;
        for (const BodyStats& b : bodyStats(f)) fv += b.volume;
        if (openEdges(f) || std::fabs(fv - L.flatArea * t) > fv * 1e-3 || std::fabs(std::min({f.boundsMax.x - f.boundsMin.x, f.boundsMax.y - f.boundsMin.y, f.boundsMax.z - f.boundsMin.z}) - t) > 0.01f) why = "wrong when shown flat";
        s.at(s.sheet).flatView = false;
    }
    std::snprintf(buf, sizeof buf, "%.2f x %.2f x %.2f, %.1f mm3, flat %.1f mm2 (%.2f x %.2f), %zu bends%s%s", is.x, is.z, is.y, v, L.flatArea, L.flatW, L.flatH, L.bendLines.size(), why.empty() ? "" : " - ", why.c_str());
    std::printf("%s %-24s %s\n", why.empty() ? "ok  " : "FAIL", name, buf);
    s_failures += !why.empty();
}

void say(bool ok, const char* name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name, what.c_str());
    s_failures += !ok;
}

// A flange that follows a line, drawn on the front or the right plane
int contour(Sheet& s, std::vector<Vector2> line, SketchPlane plane, std::vector<Vector2> on) {
    Feature sk;
    sk.plane = plane; sk.planeName = "Front"; sk.hidden = true;
    Shape l;
    l.id = 1; l.pts = std::move(line);
    sk.shapes = {l}; sk.nextShapeId = 2;
    const int id = s.add(sk, FeatureType::Sketch), f = s.flange(on, 20);
    s.at(f).sketchId = id; s.at(f).shapeId = 1;
    return f;
}

void checkContourFlange(float W) {
    // The plate is 60 x 40 on the ground (its y goes away from the front), 2 thick. On the right plane u goes along that, so the
    // profile is drawn where it will be.
    const SketchPlane right = rightPlane();
    auto at = [&](float y, float z) { return right.to2D(topPlane().to3D({0, y}, z)); };  // y on the plate, z up from the ground
    {   // one side straight up from the lower corner: like a flange of 20 from the outer face
        Sheet s(60, 40);
        const int f = contour(s, {at(0, 0), at(0, 20)}, right, {{30, 0}});
        sheetCheck("contour-one-side", s, {60, 20, 40}, 60 * (40 - 4 + W + 16));
        // up, out and up again: a step
        s.at(s.at(f).sketchId).shapes[0].pts = {at(0, 0), at(0, 20), at(-15, 20), at(-15, 35)};
        sheetCheck("contour-step", s, {60, 35, 55}, 60 * (40 - 4 + W + (20 - 4 - 2) + W + (15 - 2 - 4) + W + (15 - 4)));
        std::reverse(s.at(s.at(f).sketchId).shapes[0].pts.begin(), s.at(s.at(f).sketchId).shapes[0].pts.end());
        sheetCheck("contour-other-way", s, {60, 35, 55}, 0);
        s.at(f).widthKind = 1; s.at(f).sheetWidth = 20;
        sheetCheck("contour-part-width", s, {60, 35, 55}, 0);
        // a flange on the end of it
        s.at(f).widthKind = 0;
        s.flange({{30, -100}}, 10);  // the side the wall is bent to: it lies in over the plate
        sheetCheck("contour-and-flange", s, {60, 35, 55}, 0);
    }
    {   // straight on first, from the top of the sheet: the line is the upper side there
        Sheet s(60, 40);
        contour(s, {at(0, 2), at(-10, 2), at(-10, 20)}, right, {{30, 0}});
        sheetCheck("contour-straight-on", s, {60, 20, 52}, 60 * (40 + 10 - 2 + W + 18 - 2));
    }
    {   // on all four edges: the walls and their lips are fitted to each other
        Sheet s(60, 40);
        const int f = contour(s, {at(0, 0), at(0, 20), at(8, 20)}, right, {{30, 0}, {60, 20}, {30, 40}, {0, 20}});
        sheetCheck("contour-tray", s, {60, 20, 40}, 0);
        std::string err;
        Document again;
        const bool loaded = loadDocument(saveDocument(s.doc), again, err);
        say(loaded && saveDocument(again) == saveDocument(s.doc), "contour-save", "the same after saving and opening");
        s.at(s.at(f).sketchId).plane = topPlane();
        sheetCheck("contour-wrong-plane", s, {}, 0, "square to the edge");
        s.at(s.at(f).sketchId).plane = right;
        s.at(s.at(f).sketchId).shapes[0].pts = {at(0, 0), at(0, 3), at(8, 3)};
        sheetCheck("contour-too-short", s, {}, 0, "too short for its bends");
    }
}

// Things that change after a flange was put on an edge
void checkSheetChanges(float W) {
    {   // a corner more in the outline: the flanges stay on their sides
        Sheet s(std::vector<Vector2>{{0, 0}, {60, 0}, {60, 40}, {0, 40}});
        s.flange({{30, 40}, {0, 20}}, 20);
        rememberPicks(s.doc, buildModel(s.doc));
        const BuildResult before = buildModel(s.doc);
        s.at(s.sketch).shapes[0].pts = {{0, 0}, {50, 0}, {60, 10}, {60, 40}, {0, 40}};
        const BuildResult r = buildModel(s.doc);
        double was = 0, is = 0;
        for (const BodyStats& b : bodyStats(before)) was += b.volume;
        for (const BodyStats& b : bodyStats(r)) is += b.volume;
        say(std::fabs(was - is - 100) < 0.01, "sheet-corner-added", std::to_string(was - is) + " mm3 less (want 100)");
        rememberPicks(s.doc, r);
        s.at(s.sketch).shapes[0].pts = {{0, 0}, {60, 0}, {60, 40}, {30, 40}, {0, 40}};  // one in the middle of a side: the longest piece, or the first
        std::string err;
        Document again;
        loadDocument(saveDocument(s.doc), again, err);
        int bad = 0;
        for (const std::string& e : buildModel(again).errors) bad += !e.empty();
        say(!bad, "sheet-corner-moved", std::to_string(bad) + " errors (want 0)");
        s.at(s.sketch).shapes[0].pts = {{0, 0}, {60, 0}, {30, 40}};
        const auto errors = buildModel(s.doc).errors;
        say(errors.back().find("gone") != std::string::npos, "sheet-side-gone", errors.back());
    }
    {   // a tab on the front of the plate, made with Extrude: in the flat pattern too, with the hole in it
        Sheet s(60, 40);
        s.flange({{30, 40}}, 20);
        Feature sk;
        sk.plane = topPlane(); sk.planeName = "Top"; sk.hidden = true;
        sk.shapes = {makeRect(1, {20, -15}, 20, 15)}; sk.nextShapeId = 2;
        Feature f;
        f.sketchId = s.add(sk, FeatureType::Sketch); f.shapeId = 1; f.distance = 2;
        const int tab = s.add(f, FeatureType::Extrude);
        const double plate = 60 * (40 - 4 + W + 16);
        sheetCheck("sheet-tab", s, {60, 20, 55}, plate + 300);
        s.hole(topPlane(), 30, -8, 6);
        sheetCheck("sheet-tab-hole", s, {60, 20, 55}, plate + 300 - PI * 9);
        Feature u;
        u.sourceId = s.sheet;
        s.add(u, FeatureType::Unfold);
        s.add(u, FeatureType::Refold);
        sheetCheck("sheet-tab-refold", s, {60, 20, 55}, plate + 300 - PI * 9);
        s.doc.features.resize(s.doc.features.size() - 4);
        s.at(tab).distance = 5;  // thicker than the sheet: no part of a flat pattern
        sheet::Layout L;
        std::string err, note;
        flatPattern(s.doc, buildModel(s.doc), s.sheet, L, err, note);
        say(!note.empty() && std::fabs(L.flatArea - plate) < 1, "sheet-boss", note);
    }
    {   // the same on a wall
        Sheet s(60, 40);
        s.flange({{30, 0}}, 20);
        SketchPlane wall = frontPlane();
        const Vector3 on = topPlane().to3D({0, 0}, 0);
        wall.origin = Vector3Add(wall.origin, Vector3Scale(wall.n, Vector3DotProduct(Vector3Subtract(on, wall.origin), wall.n)));
        Feature sk;
        sk.plane = wall; sk.planeName = "Front"; sk.hidden = true;
        const Vector2 a = wall.to2D(topPlane().to3D({10, 0}, 20)), b = wall.to2D(topPlane().to3D({25, 0}, 30));
        sk.shapes = {makeRect(1, {std::min(a.x, b.x), std::min(a.y, b.y)}, 15, 10)}; sk.nextShapeId = 2;
        Feature f;
        f.sketchId = s.add(sk, FeatureType::Sketch); f.shapeId = 1;
        f.distance = Vector3DotProduct(topPlane().v, wall.n) > 0 ? 2.0f : -2.0f;
        s.add(f, FeatureType::Extrude);
        sheetCheck("sheet-tab-on-wall", s, {60, 30, 40}, 60 * (40 - 4 + W + 16) + 150);
    }
}

// A solid made into a sheet
struct Solid : Sheet {
    Solid() : Sheet(1, 1) { doc.features.clear(); doc.nextId = 1; sketch = sheet = 0; }
    int block(Vector2 at0, float w, float h, float from, float to, bool cut = false) {
        Feature sk;
        sk.plane = topPlane(); sk.plane.origin = topPlane().to3D({0, 0}, from); sk.planeName = "Top"; sk.hidden = true;
        sk.shapes = {makeRect(1, at0, w, h)}; sk.nextShapeId = 2;
        Feature f;
        f.sketchId = add(sk, FeatureType::Sketch); f.shapeId = 1; f.distance = to - from; f.cut = cut;
        return add(f, FeatureType::Extrude);
    }
    static EdgeRef ref(Vector3 at0, Vector3 n) { return {at0, at0, n, {0, 0, 0}, false}; }
    int convert(EdgeRef face) {
        Feature f;
        f.convert = true; f.edges = {face};
        f.bendRadius = 2; f.kFactor = 0.5f; f.cornerGap = 0.4f; f.reliefKind = 1; f.reliefWidth = 2; f.reliefDepth = 1;
        return sheet = add(f, FeatureType::SheetMetal);
    }
    // builds it, and keeps what the build found out, as the program does
    BuildResult built() { BuildResult r = buildModel(doc); rememberPicks(doc, r); return r; }
};

void checkConvert(float W) {
    const Vector3 up = topPlane().n, down = Vector3Negate(up), x = topPlane().u, y = topPlane().v;
    auto at = [&](float a, float b, float h) { return topPlane().to3D({a, b}, h); };
    const double c = 0.4 / std::sqrt(2.0);
    {   // a box with sharp corners, open at the top, walls 2 thick
        Solid s;
        const int outside = s.block({0, 0}, 60, 40, 0, 30);
        s.block({2, 2}, 56, 36, 2, 40, true);
        s.convert(Solid::ref(at(30, 20, 0), down));
        BuildResult r = s.built();
        const double box = 52 * 32 + 2 * (52 + 32) * W + 2 * 26 * (56 + 36 - 4 * c);
        sheetCheck("convert-box", s, {60, 30, 40}, box);
        const auto net = s.at(s.sheet).net;
        const int bent = net ? (int)std::count_if(net->corners.begin(), net->corners.end(), [](const sheet::Net::Corner& k) { return k.bent; }) : 0;
        say(net && net->corners.size() == 8 && bent == 4 && std::fabs(net->lost - 32) < 1, "convert-corners", net ? std::to_string(net->corners.size()) + " corners, " + std::to_string(bent) + " bent, " + std::to_string(net->lost) + " mm3 not in it" : "nothing");
        // from the inside of the bottom: the same
        s.at(s.sheet).edges[0] = Solid::ref(at(30, 20, 2), up);
        s.built();
        sheetCheck("convert-from-inside", s, {60, 30, 40}, box);
        // from a wall: the others hang on that one
        s.at(s.sheet).edges[0] = Solid::ref(at(30, 0, 15), Vector3Negate(y));
        s.built();
        sheetCheck("convert-from-wall", s, {60, 30, 40}, 0);
        // one corner of the bottom ripped: that wall hangs on the one beside it
        s.at(s.sheet).edges[0] = Solid::ref(at(30, 20, 0), down);
        s.built();
        s.at(s.sheet).edges.push_back({at(0, 0, 0), at(60, 0, 0), down, Vector3Negate(y), false});
        r = s.built();
        const auto open = s.at(s.sheet).net;
        const bool ripped = open && std::count_if(open->corners.begin(), open->corners.end(), [](const sheet::Net::Corner& k) { return k.ripped; }) == 1;
        sheetCheck("convert-rip", s, {60, 30, 40}, 0);
        say(ripped && open->bends.size() == 4 && r.lostEdges.empty(), "convert-rip-kept", open ? std::to_string(open->bends.size()) + " bends (want 4)" : r.errors.back());
        // the solid gets bigger: the picks follow
        Feature& was = s.at(s.at(outside).sketchId);
        was.shapes[0] = makeRect(1, {0, -10}, 60, 50);
        s.at(s.doc.features[2].id).shapes[0] = makeRect(1, {2, -8}, 56, 46);
        s.built();
        sheetCheck("convert-bigger", s, {60, 30, 50}, 0);
        Document again;
        std::string err;
        loadDocument(saveDocument(s.doc), again, err);
        const BuildResult b = buildModel(again), now = buildModel(s.doc);
        double v[2] = {0, 0};
        for (const BodyStats& k : bodyStats(b)) v[0] += k.volume;
        for (const BodyStats& k : bodyStats(now)) v[1] += k.volume;
        say(std::fabs(v[0] - v[1]) < 0.1 && v[0] > 100, "convert-save", std::to_string(v[0]) + " mm3 (want " + std::to_string(v[1]) + ")");
        // all round the bottom ripped: only that is left
        s.at(s.sheet).edges.resize(1);
        for (auto [a, e, n] : {std::tuple{at(0, -10, 0), at(60, -10, 0), Vector3Negate(y)}, std::tuple{at(60, -10, 0), at(60, 40, 0), x}, std::tuple{at(0, 40, 0), at(60, 40, 0), y}, std::tuple{at(0, -10, 0), at(0, 40, 0), Vector3Negate(x)}}) s.at(s.sheet).edges.push_back({a, e, down, n, false});
        const auto errors = s.built().errors;
        say(errors.back().find("not in the sheet") != std::string::npos || errors.back().find("Only this face") != std::string::npos, "convert-all-ripped", errors.back());
    }
    {   // with a hole in the bottom, one in a wall and one over a corner, then a flange and a hole after it
        Solid s;
        s.block({0, 0}, 60, 40, 0, 30);
        s.block({2, 2}, 56, 36, 2, 40, true);
        s.hole(topPlane(), 30, 20, 10);
        s.hole(rightPlane(), rightPlane().to2D(at(0, 20, 15)).x, rightPlane().to2D(at(0, 20, 15)).y, 8);
        s.block({20, -5}, 12, 12, -5, 7, true);
        s.convert(Solid::ref(at(10, 10, 0), down));
        s.built();
        sheetCheck("convert-holes", s, {60, 30, 40}, 52 * 32 + 2 * (52 + 32) * W + 2 * 26 * (56 + 36 - 4 * c) - PI * 25 - 2 * PI * 16 - 12 * 3 - 12 * W - 12 * 3);
        const auto net = s.at(s.sheet).net;
        // a lip on the top of the wall at the back, and a hole through it
        sheet::Layout L;
        std::string err;
        sheet::layout(s.doc, s.sheet, L, err);
        Feature f;
        f.sourceId = s.sheet; f.distance = 10; f.angle = 90; f.bendPos = 1; f.heightFrom = 1; f.edgeSeg = -1;
        for (const sheet::Edge& e : L.edges) {
            Vector3 a, b;
            if (!sheet::edgeInWorld(L, e, a, b)) continue;
            const Vector3 mid = Vector3Scale(Vector3Add(a, b), 0.5f);
            if (Vector3Distance(mid, at(30, 39, 30)) < 0.6f) { f.edgeOwner = e.owner; f.edgeSeg = e.seg; }
        }
        s.add(f, FeatureType::Flange);
        s.built();
        sheetCheck("convert-flange", s, {60, 30, 0}, 0);
        s.hole(topPlane(), 8, 34, 4);
        sheetCheck("convert-flange-hole", s, {60, 30, 0}, 0);
        say(net && std::fabs(net->lost) < 0.01 * net->volume, "convert-holes-all", net ? std::to_string(net->lost) + " mm3 not in it" : "nothing");
    }
    // what was a sheet comes out as that sheet, with its bends as they are, and its corners, slots and holes
    auto same = [&](const char* name, Sheet& s, Vector3 size, EdgeRef face, double loose = 1e-3) {
        const BuildResult r = buildModel(s.doc);
        sheet::Layout L;
        std::string err, note;
        flatPattern(s.doc, r, s.sheet, L, err, note);
        const double area = L.flatArea;
        const size_t bends = L.bendLines.size();
        Feature f;
        f.convert = true; f.edges = {face};
        f.bendRadius = 5; f.kFactor = 0.5f; f.cornerGap = 0.4f; f.reliefKind = 1; f.reliefWidth = 2; f.reliefDepth = 1;
        s.sheet = s.add(f, FeatureType::SheetMetal);
        const BuildResult now = buildModel(s.doc);
        rememberPicks(s.doc, now);
        sheetCheck(name, s, size, 0);
        flatPattern(s.doc, now, s.sheet, L, err, note);
        say(std::fabs(L.flatArea - area) < area * loose && L.bendLines.size() == bends, (std::string(name) + "-flat").c_str(), std::to_string(L.flatArea) + " mm2, " + std::to_string(L.bendLines.size()) + " bends (want " + std::to_string(area) + ", " + std::to_string(bends) + ")");
    };
    {
        Sheet s(60, 40);
        const int f = s.flange({{30, 0}, {60, 20}, {30, 40}, {0, 20}}, 20);
        same("convert-tray", s, {60, 20, 40}, Solid::ref(at(30, 20, 2), up));
        s.doc.features.pop_back(); s.sheet = s.doc.features[1].id;
        s.at(f).angle = 60;
        same("convert-tray-60", s, {}, Solid::ref(at(30, 20, 0), down));
        s.doc.features.pop_back(); s.sheet = s.doc.features[1].id;
        s.at(f).angle = 120; s.at(f).distance = 14;
        same("convert-tray-120", s, {}, Solid::ref(at(30, 20, 0), down));
    }
    {   // an outward step with a hole over a bend
        Sheet s(60, 40);
        const int f = s.flange({{30, 0}}, 20);
        s.at(f).widthKind = 1; s.at(f).sheetWidth = 30;
        s.flange({{30, 40}}, 15, 1, 1, 90, true);
        s.hole(topPlane(), 30, 5.5f, 5);
        s.hole(topPlane(), 20, 20, 9);
        same("convert-step", s, {60, 0, 40}, Solid::ref(at(50, 20, 2), up), 3e-3);
    }
    {   // an open hem
        Sheet s(60, 40);
        const int f = s.flange({{30, 0}}, 12);
        s.at(f).hem = 2; s.at(f).hemGap = 2;
        same("convert-hem", s, {}, Solid::ref(at(30, 30, 0), down));
    }
    {   // what can't be one
        Solid s;
        s.block({0, 0}, 60, 40, 0, 30);
        s.convert(Solid::ref(at(30, 0, 15), Vector3Negate(y)));
        s.at(s.doc.features[1].id).distance = 1;
        s.at(s.sheet).edges[0] = Solid::ref(at(30, 0, 0.5f), Vector3Negate(y));
        sheetCheck("convert-edge-of-plate", s, {}, 0, "no wider than");
        Solid t;  // a plate with a wall in the middle of it, and one at its side
        t.block({0, 0}, 60, 40, 0, 2);
        t.block({30, 0}, 2, 40, 2, 20);
        t.block({58, 0}, 2, 40, 2, 20);
        t.convert(Solid::ref(at(45, 20, 2), up));
        const auto errors = t.built().errors;
        const auto net = t.at(t.sheet).net;
        t.at(t.sheet).edges[0] = Solid::ref(at(45, 20, 0), down);  // (from below both halves are one face: the one that was clicked counts)
        t.built();
        const auto below = t.at(t.sheet).net;
        say(below && below->bends.size() == 1, "convert-half-clicked", below ? std::to_string(below->bends.size()) + " bends (want 1)" : "nothing");
        say(errors.back().find("not in the sheet") != std::string::npos && net && net->bends.size() == 1, "convert-wall-in-middle", errors.back());
    }
}

}  // namespace

int checkSheet() {
    s_failures = 0;
    checkConvert(sheet::bendAllowance(90, 2, 0.5f, 2));
    checkContourFlange(sheet::bendAllowance(90, 2, 0.5f, 2));
    checkSheetChanges(sheet::bendAllowance(90, 2, 0.5f, 2));
    const float W = sheet::bendAllowance(90, 2, 0.5f, 2);
    {   // outside in line with the edge, 20 high from the outer face: the part is as big as the plate and 20 high
        Sheet s(60, 40);
        s.flange({{30, 0}}, 20);
        sheetCheck("sheet-inside", s, {60, 20, 40}, 60 * (40 - 4 + W + 16));
        s.at(s.doc.features.back().id).bendPos = 2;
        sheetCheck("sheet-outside", s, {60, 20, 42}, 60 * (40 - 2 + W + 16));
        s.at(s.doc.features.back().id).bendPos = 0;
        s.at(s.doc.features.back().id).heightFrom = 2;
        sheetCheck("sheet-adjacent", s, {60, 22, 44}, 60 * (40 + W + 18));
    }
    {   // four walls in one go, fitted to each other at the corners
        Sheet s(60, 40);
        const int f = s.flange({{30, 0}, {60, 20}, {30, 40}, {0, 20}}, 20);
        sheetCheck("sheet-tray", s, {60, 20, 40}, 0);
        s.at(s.sheet).cornerKind = 1; s.at(s.sheet).cornerSize = 5;
        sheetCheck("sheet-corner-holes", s, {60, 20, 40}, 0);
        for (int pos : {0, 2}) { s.at(f).bendPos = pos; sheetCheck(pos ? "sheet-tray-outside" : "sheet-tray-adjacent", s, pos ? Vector3{64, 20, 44} : Vector3{68, 20, 48}, 0); }
        s.at(f).bendPos = 1;
        s.at(f).angle = 60;
        sheetCheck("sheet-tray-open", s, {}, 0);
        s.at(f).angle = 120; s.at(f).distance = 14;
        sheetCheck("sheet-tray-leaning-in", s, {}, 0);
        s.at(f).angle = 90; s.at(f).distance = 20;
        // lips inwards on all four, also fitted
        const float tip = -4 + 0 + W + 16;
        s.flange({{30, -tip}, {60 + tip, 20}, {30, 40 + tip}, {-tip, 20}}, 8);
        sheetCheck("sheet-tray-lips", s, {60, 20, 40}, 0);
        s.hole(topPlane(), 30, -20, 6);  // through the front lip and the plate
        sheetCheck("sheet-tray-hole", s, {60, 20, 40}, 0);
    }
    {   // an L-shaped plate: also an inside corner
        Sheet s(std::vector<Vector2>{{0, 0}, {80, 0}, {80, 40}, {40, 40}, {40, 80}, {0, 80}});
        s.flange({{40, 0}, {80, 20}, {60, 40}, {40, 60}, {20, 80}, {0, 40}}, 15);
        sheetCheck("sheet-inside-corner", s, {80, 15, 80}, 0);
    }
    {   // a plate with slanted sides
        Sheet s(std::vector<Vector2>{{0, 0}, {80, 0}, {60, 50}, {20, 50}});
        const int f = s.flange({{40, 0}, {70, 25}, {40, 50}, {10, 25}}, 12);
        sheetCheck("sheet-slanted", s, {}, 0);
        s.at(f).moreEdges.clear();
        sheetCheck("sheet-slanted-one", s, {76.8f, 12, 50}, 0);  // (the tips beside the bend go with it)
    }
    {   // part of an edge, with slots beside the bend
        Sheet s(60, 40);
        const int f = s.flange({{30, 0}}, 20);
        s.at(f).widthKind = 1; s.at(f).sheetWidth = 20;
        sheetCheck("sheet-part-width", s, {60, 20, 40}, 60 * 40 - 20 * 4 + 20 * (W + 16) - 2 * 2 * 5);
        s.at(f).widthKind = 2; s.at(f).widthOff1 = 0; s.at(f).widthOff2 = 15;
        sheetCheck("sheet-off-end", s, {60, 20, 40}, 60 * 40 - 45 * 4 + 45 * (W + 16) - 2 * 5);
        s.at(s.sheet).reliefKind = 2;
        sheetCheck("sheet-round-slot", s, {60, 20, 40}, 0);
        s.at(f).widthKind = 1; s.at(f).sheetWidth = 80;
        sheetCheck("sheet-too-wide", s, {}, 0, "wider than the edge");
        s.at(f).widthKind = 0; s.at(f).distance = 3;
        sheetCheck("sheet-too-short", s, {}, 0, "more than 4.00 mm");
    }
    {   // hems
        const char* names[] = {"sheet-hem-closed", "sheet-hem-open", "sheet-hem-teardrop", "sheet-hem-rolled"};
        for (int kind = 1; kind <= 4; kind++) {
            Sheet s(60, 40);
            const int f = s.flange({{30, 0}}, 12);
            s.at(f).hem = kind; s.at(f).hemGap = kind == 4 ? 6.0f : 3.0f;
            const float gap = kind == 1 ? 0.1f : s.at(f).hemGap;
            sheetCheck(names[kind - 1], s, {60, 4 + gap, 40}, 0, "", kind == 1 ? 0.01 : 0.004);
        }
        Sheet s(60, 40);  // all round
        const int f = s.flange({{30, 0}, {60, 20}, {30, 40}, {0, 20}}, 10);
        s.at(f).hem = 2; s.at(f).hemGap = 2;
        sheetCheck("sheet-hem-round", s, {60, 6, 40}, 0);
    }
    {   // a bent profile from an open line: a hat 100 wide. The line is the outside or the inside of each bend
        Sheet s(std::vector<Vector2>{{0, 0}, {20, 0}, {20, 30}, {60, 30}, {60, 0}, {80, 0}}, false, true, 100);
        sheetCheck("sheet-profile", s, {80, 100, 32}, 100 * (140 - 2 * 2 * (2 + 4) + 4 * W));
        s.at(s.sheet).holeFlip = true;
        sheetCheck("sheet-profile-flip", s, {80, 100, 32}, 100 * (140 - 2 * 2 * (2 + 4) + 4 * W));
        s.at(s.sheet).holeFlip = false;
        s.at(s.sheet).symmetric = true;
        s.flange({{8, 50}}, 15);
        sheetCheck("sheet-profile-flange", s, {80, 100, 32}, 0);
        Sheet u(std::vector<Vector2>{{0, 0}, {20, 0}, {20, 3}, {60, 3}}, false, true, 100);
        sheetCheck("sheet-profile-short", u, {}, 0, "Side 2 of the profile is too short");
    }
    {   // a hole across a bend, made on the bent part: folded and flat must weigh the same, and it must be longer than wide
        Sheet s(60, 40);
        s.flange({{30, 0}}, 20);
        SketchPlane tilt = topPlane();  // straight at the bend, from 45 degrees
        const float c = std::sqrt(0.5f);
        const Vector3 along = tilt.u, n = Vector3Scale(Vector3Add(tilt.n, tilt.v), c);
        tilt.n = n; tilt.v = Vector3CrossProduct(n, along);
        tilt.origin = {0, 0, 0};
        s.hole(tilt, 30, 0, 3);
        const BuildResult r = buildModel(s.doc);
        sheet::Layout L;
        std::string err, note;
        flatPattern(s.doc, r, s.sheet, L, err, note);
        Polygon2 hole;
        for (const Polygon2& p : L.flatLoops) if (signedArea(p) < 0) hole = p;
        float lo = 1e9f, hi = -1e9f, x0 = 1e9f, x1 = -1e9f;
        for (Vector2 p : hole) { lo = std::min(lo, p.y); hi = std::max(hi, p.y); x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); }
        char buf[160];
        std::snprintf(buf, sizeof buf, "%.2f wide, %.2f long, in the middle of the bend: %.2f", x1 - x0, hi - lo, (lo + hi) / 2);
        // 45 degrees through the bend: symmetric about its middle, which is W / 2 out from where it starts (4 in from the edge).
        // On the neutral line (radius 3) a hole 3 wide spans 60 degrees: pi long
        say(!hole.empty() && std::fabs(x1 - x0 - 3) < 0.05f && std::fabs(hi - lo - PI) < 0.03f && std::fabs((lo + hi) / 2 - (4 - W / 2)) < 0.05f, "sheet-hole-in-bend", buf);
        sheetCheck("sheet-hole-in-bend-size", s, {60, 20, 40}, 0, "", 0.01);
    }
    {   // unfold, cut a round hole in the middle of the bend, fold again
        Sheet s(60, 40);
        s.flange({{30, 0}}, 20);
        Feature u;
        u.sourceId = s.sheet;
        s.add(u, FeatureType::Unfold);
        const BuildResult flat = buildModel(s.doc);
        s.hole(topPlane(), 30, 4 - W / 2, 6);
        s.hole(topPlane(), 10, 20, 5);
        const int back = s.add(u, FeatureType::Refold);
        const double area = 60 * (40 - 4 + W + 16) - PI * (9 + 6.25);
        say(std::fabs(flat.boundsMax.y - flat.boundsMin.y - 2) < 1e-3f, "sheet-unfold-step", "flat while it is unfolded");
        sheetCheck("sheet-refold", s, {60, 20, 40}, area);
        sheet::Layout L;
        std::string err, note;
        flatPattern(s.doc, buildModel(s.doc), s.sheet, L, err, note);
        const std::string dxf = sheet::flatDxf(L);
        std::vector<Shape> shapes;
        readDxf(dxf, shapes, err);
        int circles = 0;
        for (const Shape& c : shapes) circles += c.type == ShapeType::Circle && (std::fabs(c.diameter - 6) < 0.01f || std::fabs(c.diameter - 5) < 0.01f);
        say(circles == 2, "sheet-dxf-circles", std::to_string(circles) + " real circles in the DXF (want 2)");
        s.at(back).type = FeatureType::Unfold;
        sheetCheck("sheet-unfold-twice", s, {}, 0, "lies flat already");
        s.at(back).type = FeatureType::Refold;
        Document again;
        const bool loaded = loadDocument(saveDocument(s.doc), again, err);
        say(loaded && saveDocument(again) == saveDocument(s.doc), "sheet-save", "the same after saving and opening");
    }
    {   // moved and turned after bending, then drilled: the hole is still found
        Sheet s(60, 40);
        s.flange({{30, 0}}, 20);
        Feature m;
        m.moveAxis = 1; m.angle = 30; m.move = {15, 7, -3};
        s.add(m, FeatureType::Move);
        const BuildResult moved = buildModel(s.doc);
        const Vector2 middle = topPlane().to2D(Vector3Scale(Vector3Add(moved.boundsMin, moved.boundsMax), 0.5f));
        s.hole(topPlane(), middle.x, middle.y, 4);
        sheet::Layout L;
        std::string err, note;
        flatPattern(s.doc, buildModel(s.doc), s.sheet, L, err, note);
        const double gone = 60 * (40 - 4 + W + 16) - L.flatArea;
        char buf[120];
        std::snprintf(buf, sizeof buf, "%.2f mm2 gone (want %.2f)", gone, PI * 4);
        say(note.empty() && std::fabs(gone - PI * 4) < 0.1, "sheet-moved-hole", buf);
    }
    {   // a rounded corner is an arc in the DXF
        Sheet s(60, 40);
        s.doc.features[0].shapes = {makeRect(1, {0, 0}, 60, 40, 8)};
        sheet::Layout L;
        std::string err;
        sheet::layout(s.doc, s.sheet, L, err);
        const auto o = sheet::flatOutlines(L);
        int arcs = 0;
        if (o.size() == 1) for (float b : o[0].bulges) arcs += std::fabs(b - std::tan(PI / 8)) < 0.01f;
        say(o.size() == 1 && o[0].pts.size() == 8 && arcs == 4, "sheet-dxf-arcs", std::to_string(arcs) + " arcs, " + std::to_string(o.empty() ? 0 : o[0].pts.size()) + " points (want 4, 8)");
        // and the flange between two rounded corners gets slots
        s.flange({{30, 0}}, 20);
        sheetCheck("sheet-round-corners", s, {60, 20, 40}, 0);
    }
    {   // a lip on a flange fits whatever height the flange has (rounding used to look like an overlap)
        Document doc = makeDemo(37);
        int bad = 0;
        for (float h = 20; h < 40; h += 0.37f) {
            for (Feature& f : doc.features) if (f.type == FeatureType::Flange && f.edgeOwner == 0) { f.distance = h; f.exprs.clear(); }
            for (const std::string& e : buildModel(doc).errors) bad += !e.empty();
        }
        say(!bad, "sheet-any-height", std::to_string(bad) + " errors (want 0)");
    }
    {   // nothing of the plate's corner is left between two flanges
        Sheet s(60, 40);
        s.flange({{30, 0}, {60, 20}, {30, 40}, {0, 20}}, 20);
        sheet::Layout L;
        std::string err;
        sheet::layout(s.doc, s.sheet, L, err);
        int left = 0;
        for (Vector2 p : {Vector2{0.15f, 0.15f}, Vector2{59.85f, 0.15f}, Vector2{59.85f, 39.85f}, Vector2{0.15f, 39.85f}})
            for (const Polygon2& loop : L.flatLoops) left += CheckCollisionPointPoly(p, loop.data(), (int)loop.size());
        say(L.bendLines.size() == 4 && L.flatLoops.size() == 1 && !left, "sheet-open-corners", std::to_string(left) + " corners left, " + std::to_string(L.flatLoops.size()) + " outlines (want 0, 1)");
    }
    {   // the flat pattern as a view on a drawing: right size, bend lines on it, kept in the file, and it follows the K factor
        Sheet s(60, 40);
        s.flange({{30, 0}}, 20);
        s.hole(topPlane(), 30, 25, 4);
        DrawingView v;
        v.kind = 2;
        v.parent = -1;
        v.sheet = s.sheet;
        s.doc.drawing.views.push_back(v);
        Document back;
        std::string err;
        const bool kept = loadDocument(saveDocument(s.doc), back, err) && back.drawing.views.size() == 1 && back.drawing.views[0].sheet == s.sheet;
        auto drawn = [&](const Document& doc) { return dwg::workOut(doc, 0, buildModel(doc), {}, "")->model.views.at(dwg::FirstExtra); };
        const dwg::ViewGeom g = drawn(back);
        sheet::Layout L;
        sheet::layout(s.doc, s.sheet, L, err);
        const float w = g.hi.x - g.lo.x, h = g.hi.y - g.lo.y;
        const bool size = std::fabs(w - L.flatW) < 0.01f && std::fabs(h - L.flatH) < 0.01f;
        const bool bends = g.bends.size() == 1 && g.bends[0].note == sheet::bendNote(L.bendLines[0]) && std::fabs(Vector2Distance(g.bends[0].a, g.bends[0].b) - 60) < 0.01f;
        back.find(s.sheet)->kFactor = 0.2f;
        const dwg::ViewGeom other = drawn(back);
        const bool follows = other.hi.y - other.lo.y < h - 0.1f;
        back.drawing.views[0].sheet = 999;  // that step is gone: an empty view, no crash
        const bool gone = drawn(back).empty;
        char buf[160];
        std::snprintf(buf, sizeof buf, "%.2f x %.2f (want %.2f x %.2f), %zu bends, %zu holes, file %d, follows %d, gone %d", w, h, L.flatW, L.flatH, g.bends.size(), dwg::holeRows(g).size(), kept, follows, gone);
        say(kept && size && bends && follows && gone && dwg::holeRows(g).size() == 1, "sheet-on-a-drawing", buf);
    }
    {   // a hole measured from two edges keeps its place when a later hem folds one of them, and when the sizes and the flange change
        Sheet s(80, 50);
        const int wall = s.flange({{40, 50}, {80, 25}}, 40);
        Feature sk;
        sk.plane = topPlane(); sk.plane.origin.y = 2; sk.planeName = "Face"; sk.hidden = true;
        sk.shapes = {makeCircle(1, {20, 20}, 6)};
        sk.nextShapeId = 2;
        Feature f;
        f.sketchId = s.add(sk, FeatureType::Sketch); f.shapeId = 1;
        f.holeDia = 6; f.holeThrough = true; f.holePlaced = true; f.holeOff1 = 20; f.holeOff2 = 15; f.cut = true;
        const Vector3 up = {0, 1, 0};
        EdgeRef left{{0, 2, 0}, {0, 2, -46}, up, {-1, 0, 0}, false}, front{{0, 2, 0}, {76, 2, 0}, up, {0, 0, 1}, false};
        left.alone = front.alone = true;
        f.edges = {left, front};
        const int hole = s.add(f, FeatureType::Hole);
        std::string bad;
        auto look = [&](const char* when) {
            const BuildResult r = buildModel(s.doc);
            for (const auto& [id, picks] : r.picks) if (Feature* g = s.doc.find(id); g && id == hole) g->edges = picks;
            const auto at = r.holeAt.find(hole);
            const int i = s.doc.indexOf(hole);
            if (!r.errors[i].empty() || r.lostEdges.count(hole) || at == r.holeAt.end() || at->second.empty() || Vector2Distance(at->second[0], {20, 15}) > 0.01f) bad += std::string(bad.empty() ? "" : ", ") + when;
        };
        look("first");
        const int hem = s.flange({{40, 0}}, 8);
        s.at(hem).hem = 1;
        look("hem");
        s.at(s.sketch).shapes = {makeRect(1, {0, 0}, 120, 70)};
        look("bigger");
        s.at(wall).distance = 25;
        look("lower wall");
        s.at(wall).suppressed = true;
        look("no wall");
        // the same in a file from before the faces of a sheet had names
        s.at(s.sketch).shapes = {makeRect(1, {0, 0}, 80, 50)};
        s.at(wall).suppressed = false;
        s.at(wall).distance = 40;
        s.at(hem).suppressed = true;
        s.at(hole).edges = {left, front};
        look("again");
        for (EdgeRef& e : s.at(hole).edges) for (auto& [f1, f2] : e.names) f1.role = f2.role = "";
        const std::vector<EdgeRef> old = s.at(hole).edges;
        s.at(hem).suppressed = false;
        look("old file");
        s.at(hole).edges = old;
        s.at(s.sketch).shapes = {makeRect(1, {0, 0}, 120, 70)};
        look("old file, bigger");
        s.at(wall).suppressed = true;
        look("old file, no wall");
        say(bad.empty(), "sheet-hole-then-hem", bad.empty() ? "stays 20, 15 from the edges" : "wrong after: " + bad);
    }
    {   // saved while the flat pattern was on the screen, and inserted in another design: the folded part goes in
        Sheet s(60, 40);
        s.flange({{30, 0}}, 20);
        s.at(s.sheet).flatView = true;
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "pcad-check-flat-bracket.pcad";
        std::ofstream(file, std::ios::binary) << saveDocument(s.doc);
        ComponentData data;
        std::string err;
        const bool in = componentData(file.string(), data, err);
        std::error_code ec;
        std::filesystem::remove(file, ec);
        say(in && std::fabs(data.hi.y - data.lo.y - 20) < 0.01f, "sheet-insert-folded", in ? std::to_string(data.hi.y - data.lo.y) + " high (want 20)" : err);
    }
    return s_failures;
}
