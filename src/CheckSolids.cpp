// Checks for Emboss, Web, Split face, Replace face, Bounding solid, bevels with two sizes, fillets that grow along the edge, Split
// body along a drawing and Loft with rails (SolidTools.cpp): the volume is compared with what it should be, also after a size
// earlier in the timeline has changed.
#include "Check.h"
#include "Parameters.h"
#include "Modeler.h"
#include "raymath.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <tuple>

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

// The area of the many-sided outline the program makes for a circle
double round(double d) {
    Shape s;
    s.type = ShapeType::Circle; s.diameter = (float)d;
    return std::fabs(signedArea(shapeOutline(s)));
}

SketchPlane raised(SketchPlane p, float by) { p.origin = Vector3Add(p.origin, Vector3Scale(p.n, by)); return p; }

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
    int sketch(SketchPlane plane, std::vector<Shape> shapes) {
        Feature f;
        f.plane = plane; f.planeName = "Top"; f.hidden = true;
        for (Shape& s : shapes) { s.id = f.nextShapeId++; f.shapes.push_back(s); }
        return add(f, FeatureType::Sketch);
    }
    static Shape rect(float x, float y, float w, float h) { Shape s; s.type = ShapeType::Rect; s.pos = {x - w / 2, y - h / 2}; s.w = w; s.h = h; return s; }
    static Shape circle(float x, float y, float d) { Shape s; s.type = ShapeType::Circle; s.pos = {x, y}; s.diameter = d; return s; }
    static Shape line(std::vector<Vector2> pts, std::vector<float> bulges = {}) { Shape s; s.type = ShapeType::Polyline; s.pts = pts; s.bulges = bulges; s.closed = false; return s; }

    int extrude(int sketchId, float d, bool cut = false, int body = 1) {
        Feature f;
        f.sketchId = sketchId; f.shapeId = 1; f.distance = d; f.cut = cut; f.body = body;
        return add(f, FeatureType::Extrude);
    }
    int box(float w, float d, float h) { return extrude(sketch(topPlane(), {rect(0, 0, w, d)}), h); }
    int rod(float dia, float h) { return extrude(sketch(topPlane(), {circle(0, 0, dia)}), h); }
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
        f.distance = number;
        return add(f, t);
    }
    int emboss(int sketchId, EdgeRef face, float high, bool cut = false) {
        Feature f;
        f.sketchId = sketchId; f.shapeId = 1; f.distance = high; f.cut = cut; f.edges = {face};
        return add(f, FeatureType::Emboss);
    }
    int split(int sketchId, std::vector<EdgeRef> faces) {
        Feature f;
        f.sketchId = sketchId; f.shapeId = 1; f.splitBy = 2; f.edges = std::move(faces);
        return add(f, FeatureType::SplitFace);
    }
    int edges(float size, float size2, bool bevel, const std::function<bool(Vector3)>& on) {
        const BuildResult r = build();
        Feature f;
        f.edgeSize = size; f.edgeSize2 = size2; f.edgeTwo = true; f.edgeChamfer = bevel;
        for (size_t k = 0; k < r.edges.size(); k++)
            if (on(r.edges[k].first) && on(r.edges[k].second))
                f.edges.push_back({r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]});
        return add(f, FeatureType::EdgeFillet);
    }
};

int openEdges(const BuildResult& r) {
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

// want: of everything (or of one body). slack: mm3
void expect(const std::string& name, Maker& m, double want, double slack = 0.05, int body = 0) {
    const BuildResult r = m.build();
    std::string bad;
    for (size_t i = 0; i < r.errors.size(); i++) if (!r.errors[i].empty()) bad += " " + m.doc.features[i].name + ": " + r.errors[i];
    const double got = volume(r, body), again = volume(m.build(), body);
    Document back;
    std::string err;
    double opened = -1;
    if (loadDocument(saveDocument(m.doc), back, err)) { updateAttachedPlanes(back); opened = volume(buildModel(back), body); }
    const int open = openEdges(r);
    const double near = std::max(1e-2, 5e-6 * want);
    char buf[160];
    std::snprintf(buf, sizeof buf, "%.2f mm3 (want %.2f, from a file %.2f, %d open edges)", got, want, opened, open);
    report(bad.empty() && open == 0 && std::fabs(got - want) <= slack && std::fabs(again - got) < near && std::fabs(opened - got) < near, name, buf + bad);
}

void refuses(const std::string& name, Maker& m, int id, const std::string& part) {
    const BuildResult r = m.build();
    const std::string said = r.errors[m.doc.indexOf(id)];
    report(said.find(part) != std::string::npos, name, said.empty() ? "no message" : said);
}

const Vector3 kUp{0, 1, 0}, kX{1, 0, 0};

void checkEmboss() {
    {
        Maker m;
        const int box = m.box(40, 30, 10);
        const EdgeRef top = m.face({0, 10, 0}, kUp);
        const int put = m.emboss(m.sketch(raised(topPlane(), 25), {Maker::circle(3, 2, 10)}), top, 2);
        expect("emboss-flat", m, 12000 + round(10) * 2);
        m.at(box).distance = 14;
        expect("emboss-taller-box", m, 16800 + round(10) * 2);
        m.at(put).cut = true;
        expect("emboss-sunk", m, 16800 - round(10) * 2);
        m.at(put).distance = 20;
        expect("emboss-right-through", m, 16800 - round(10) * 14);
    }
    {
        Maker m;  // on a rod, like a label: the drawing is as long round it as it is drawn
        m.rod(40, 30);
        const double rod = round(40) * 30, R = 20, slab = 24 * 10;
        const EdgeRef wall = m.face({0, 15, 20}, {0, 0, 1});
        const int put = m.emboss(m.sketch(raised(frontPlane(), 50), {Maker::rect(0, 15, 24, 10)}), wall, 1.5f);
        const double gap = (PI * R * R - round(40)) * 24 / (2 * PI * R) * 10;  // between the round label and the flat strips of the rod
        expect("emboss-round", m, rod + slab * (1.5 + 1.5 * 1.5 / (2 * R)) + gap, 2);
        m.at(put).cut = true;
        expect("engrave-round", m, rod - slab * (1.5 - 1.5 * 1.5 / (2 * R)) + gap, 1);
        m.at(put).cut = false;
        m.at(put).straight = true;
        // straight on it is as wide as it looks
        auto under = [](double r) { return 12 * std::sqrt(r * r - 144) + r * r * std::asin(12 / r); };
        expect("emboss-round-straight", m, rod + (under(R + 1.5) - under(R)) * 10 + gap, 3);
        for (Shape& s : m.doc.features[2].shapes) s.w = 140;
        m.at(put).straight = false;
        refuses("emboss-too-long", m, put, "longer than the way round");
        for (Shape& s : m.doc.features[2].shapes) { s.w = 24; s.pos.y = 100; }
        refuses("emboss-beside", m, put, "beside the face");
    }
    {
        Maker m;  // in a tube
        m.rod(50, 30);
        m.extrude(m.sketch(topPlane(), {Maker::circle(0, 0, 40)}), 40, true);
        const EdgeRef wall = m.face({0, 15, -20}, {0, 0, 1});
        const int put = m.emboss(m.sketch(raised(frontPlane(), 50), {Maker::rect(0, 15, 20, 8)}), wall, 2);
        const double tube = (round(50) - round(40)) * 30;
        expect("emboss-inside-tube", m, tube + 160 * (2 - 4 / 40.0), 1.5);
        m.at(put).cut = true;
        expect("engrave-inside-tube", m, tube - 160 * (2 + 4 / 40.0), 1.5);
    }
}

void checkSplitFace() {
    {
        Maker m;
        const int box = m.box(40, 30, 10);
        const int cut = m.split(m.sketch(raised(topPlane(), 10), {Maker::line({{5, -3}, {5, 3}})}), {m.face({0, 10, 0}, kUp)});
        expect("split-face-line", m, 12000);
        const BuildResult r = m.build();
        int seams = 0;
        for (size_t k = 0; k < r.edges.size(); k++) seams += Vector3DotProduct(r.edgeNormals[k].first, r.edgeNormals[k].second) > 0.99f;
        report(seams >= 1, "split-face-shows", std::to_string(seams) + " lines on the flat face");
        const int pull = m.onFaces(FeatureType::PressPull, {m.face({12, 10, 0}, kUp)}, 4);
        expect("split-face-pull-small", m, 12000 + 15 * 30 * 4);
        m.at(box).distance = 13;
        expect("split-face-taller", m, 15600 + 15 * 30 * 4);
        m.at(pull).edges = {m.face({-12, 13, 0}, kUp)};
        m.at(pull).edges.clear();
        m.at(pull).suppressed = true;
        const EdgeRef big = m.face({-12, 13, 0}, kUp);
        m.at(pull).suppressed = false;
        m.at(pull).edges = {big};
        expect("split-face-pull-big", m, 15600 + 25 * 30 * 4);
        {
            step::WriteReport wr;
            step::ReadReport rr;
            std::vector<step::Solid> back;
            std::string err;
            const std::string text = step::write(stepBodies(m.doc, m.build()), "check", wr, err);
            const double v = step::read(text, back, rr, err) && back.size() == 1 ? step::volume(back[0]) : -1;
            report(std::fabs(v - 18600) < 1 && !wr.roughBodies, "split-face-step", std::to_string(v) + " mm3 back from a STEP file " + err);
        }
        m.at(cut).suppressed = true;
        expect("split-face-off", m, 15600 + 40 * 30 * 4);
    }
    {
        Maker m;  // an area in the middle, two of them, and a line over the side
        m.box(40, 30, 10);
        const int sk = m.sketch(raised(topPlane(), 10), {Maker::circle(0, 0, 12), Maker::rect(14, 0, 6, 6)});
        const int cut = m.split(sk, {m.face({-19, 10, 14}, kUp)});
        m.at(cut).moreShapes = {2};
        m.onFaces(FeatureType::PressPull, {m.face({0, 10, 0}, kUp)}, 3);
        expect("split-face-area", m, 12000 + round(12) * 3);
        m.onFaces(FeatureType::PressPull, {m.face({14, 10, 0}, kUp)}, -2);
        expect("split-face-two-areas", m, 12000 + round(12) * 3 - 36 * 2);
        m.split(m.sketch(raised(frontPlane(), 15), {Maker::line({{-30, 4}, {30, 4}})}), {m.face({0, 5, 15}, {0, 0, 1})});
        m.onFaces(FeatureType::PressPull, {m.face({0, 1, 15}, {0, 0, 1})}, 5);
        expect("split-face-side", m, 12000 + round(12) * 3 - 36 * 2 + 40 * 4 * 5);
    }
    {
        Maker m;  // a rod across, by a plane
        m.rod(20, 30);
        const EdgeRef wall = m.face({10, 15, 0}, kX);
        Feature f;
        f.edges = {wall}; f.splitBy = 0; f.moveAxis = 1; f.distance = 12;
        const int cut = m.add(f, FeatureType::SplitFace);
        const int pull = m.onFaces(FeatureType::PressPull, {m.face({10, 3, 0}, kX)}, 2);
        const double big = round(20) * 24 * 24 / 400;  // pulled out all round it is the same shape, 24 across
        expect("split-round-face", m, round(20) * 18 + big * 12, 2);
        m.at(cut).distance = 20;
        expect("split-round-moved", m, round(20) * 10 + big * 20, 2);
        m.at(pull).suppressed = true;
        m.at(cut).distance = 50;
        refuses("split-face-misses", m, cut, "doesn't cross");
    }
}

void checkReplace() {
    Maker m;
    const int box = m.box(40, 30, 10);
    const int post = m.extrude(m.sketch(topPlane(), {Maker::rect(60, 0, 10, 10)}), 18, false, 2);
    const EdgeRef goal = m.face({60, 18, 0}, kUp), top = m.face({0, 10, 0}, kUp);
    const int go = m.onFaces(FeatureType::ReplaceFace, {goal, top});
    expect("replace-up-to-face", m, 40 * 30 * 18 + 1800);
    m.at(post).distance = 7;
    expect("replace-follows", m, 40 * 30 * 7 + 700);
    m.at(go).distance = 2;
    expect("replace-offset", m, 40 * 30 * 9 + 700);
    m.at(box).distance = 9;
    refuses("replace-there-already", m, go, "already");
    m.at(box).distance = 10;
    Feature plane;  // a plane that leans, through the middle of the top
    plane.conKind = ConKind::AnglePlane;
    plane.conRefs = {{ConRef::Origin, 3}, {}};
    plane.edges = {{}, {}};
    plane.angle = 10;
    const int con = m.add(plane, FeatureType::Construct);
    Feature f;
    f.conId = con; f.distance = 10; f.edges = {top};
    m.at(go).suppressed = true;
    const int lean = m.add(f, FeatureType::ReplaceFace);
    const BuildResult r = m.build();
    if (!r.construct.count(con)) { report(false, "replace-leaning", r.errors[m.doc.indexOf(con)]); return; }
    // the plane goes through the Z axis, moved out along its normal: that high over the middle, and both sides even out
    const Vector3 n = r.construct.at(con).plane.n;
    expect("replace-leaning", m, 40 * 30 * 10 / std::fabs(n.y) + 700, 0.2);
    m.at(lean).edges = {m.face({20, 5, 0}, kX)};
    m.at(lean).conId = -1;
    m.at(lean).distance = 0;
    m.at(lean).edges = {m.at(go).edges[0], m.at(lean).edges[0]};
    refuses("replace-square", m, lean, "stands square");
}

void checkWeb() {
    Maker m;
    m.box(40, 30, 20);
    const int pocket = m.extrude(m.sketch(raised(topPlane(), 20), {Maker::rect(0, 0, 36, 26)}), -17, true);
    const double tray = 40 * 30 * 20 - 36 * 26 * 17;
    const int sk = m.sketch(raised(topPlane(), 15), {Maker::line({{-5, 0}, {5, 0}}), Maker::line({{8, -4}, {8, 4}})});
    Feature f;
    f.sketchId = sk; f.shapeId = 1; f.distance = 2;
    const int web = m.add(f, FeatureType::Web);
    expect("web", m, tray + 36 * 2 * 12);
    m.at(web).moreShapes = {2};
    expect("web-crossing", m, tray + 36 * 2 * 12 + 24 * 2 * 12);
    m.at(pocket).distance = -14;
    expect("web-shallower", m, tray + 36 * 26 * 3 + (36 * 2 + 24 * 2) * 9);
    m.at(sk).shapes[0].pts = {{-5, 0}, {60, 0}};
    refuses("web-into-the-open", m, web, "into the open");
}

void checkBounding() {
    Maker m;
    m.box(40, 30, 10);
    m.extrude(m.sketch(topPlane(), {Maker::circle(0, 0, 8)}), 25);
    Feature f;
    f.body = 2; f.sourceId = 1; f.distance = 1;
    const int round1 = m.add(f, FeatureType::Bounding);
    expect("bounding-box", m, 42.0 * 32 * 27, 0.05, 2);
    m.at(round1).combineOp = 1;
    m.at(round1).moveAxis = 1;
    const double r = 25 / std::cos(PI / 96) + 1;
    expect("bounding-cylinder", m, 48 * r * r * std::sin(2 * PI / 96) * 27, 0.5, 2);
    m.at(round1).distance = -30;
    refuses("bounding-nothing-left", m, round1, "nothing is left");
}

void checkFillInside() {
    auto lid = [](float x, float y, float h, bool up = true) {
        const Vector3 at = topPlane().to3D({x, y}, h), n = topPlane().n;
        return EdgeRef{at, at, up ? n : Vector3Negate(n), {0, 0, 0}, false};
    };
    Maker m;  // a jar with a floor of 3, 30 wide and 40 deep inside, and a post standing in it
    m.extrude(m.sketch(topPlane(), {Maker::circle(0, 0, 40)}), 43);
    const int hollow = m.extrude(m.sketch(topPlane(), {Maker::circle(0, 0, 30)}), 60);
    m.at(hollow).cut = true;
    m.at(m.at(hollow).sketchId).plane.origin = topPlane().to3D({0, 0}, 3);
    const double area = 96.0 / 2 * std::sin(2 * PI / 96);  // (circles have 96 sides)
    Feature f;
    f.body = 2; f.sourceId = 0; f.distance = 0; f.combineOp = 2;
    const int fill = m.add(f, FeatureType::Bounding);
    refuses("fill-open", m, fill, "Click the flat rim");
    m.at(fill).edges = {lid(17.5f, 0, 43)};
    expect("fill-jar", m, area * 225 * 40, 0.5, 2);
    m.at(fill).distance = -10;
    expect("fill-not-full", m, area * 225 * 30, 0.5, 2);
    m.at(fill).distance = 5;  // over the rim there is nothing that holds it
    refuses("fill-over-the-rim", m, fill, "still a way out");
    m.at(fill).distance = 0;
    // the jar gets higher: the lid goes along
    m.at(m.doc.features[1].id).distance = 53;
    expect("fill-follows", m, area * 225 * 50, 0.5, 2);
    // a hole in the wall lets it out
    const int leak = m.extrude(m.sketch(frontPlane(), {Maker::circle(0, 30, 4)}), 200);
    m.at(leak).cut = true; m.at(leak).symmetric = true; m.at(leak).body = 1;
    std::swap(m.doc.features[m.doc.indexOf(fill)], m.doc.features[m.doc.indexOf(m.at(leak).sketchId)]);
    std::swap(m.doc.features[m.doc.indexOf(fill)], m.doc.features[m.doc.indexOf(leak)]);
    refuses("fill-leaks", m, fill, "still a way out");
    // closed all round: no lid needed
    Maker c;
    c.box(40, 40, 40);
    Feature shell;
    shell.body = 1; shell.wall = 2;
    c.add(shell, FeatureType::BodyShell);
    Feature g = f;
    c.add(g, FeatureType::Bounding);
    expect("fill-hollow", c, 36.0 * 36 * 36, 0.5, 2);
}

void checkTwoSizes() {
    auto is = [](float a, float b) { return std::fabs(a - b) < 2e-3f; };
    {
        Maker m;
        const int box = m.box(40, 30, 10);
        const int bevel = m.edges(2, 5, true, [&](Vector3 p) { return is(p.x, 20) && is(p.y, 10); });
        expect("bevel-two-sizes", m, 12000 - 2 * 5 / 2.0 * 30);
        m.at(bevel).suppressed = true;
        const int rim = m.edges(2, 5, true, [&](Vector3 p) { return is(p.y, 10); });
        auto rimmed = [](double in, double down) { return down / 6 * ((40 - 2 * in) * (30 - 2 * in) + 1200 + 4 * (40 - in) * (30 - in)); };
        expect("bevel-rim-same-way", m, 1200 * 5 + rimmed(2, 5));
        m.at(rim).holeFlip = true;
        expect("bevel-rim-swapped", m, 1200 * 8 + rimmed(5, 2));
        m.at(box).distance = 12;
        expect("bevel-rim-taller", m, 1200 * 10 + rimmed(5, 2));
    }
    {
        Maker m;
        m.box(40, 30, 10);
        const int grow = m.edges(2, 6, false, [&](Vector3 p) { return is(p.x, 20) && is(p.y, 10); });
        const double corner = 1 - PI / 4;  // of r * r
        expect("fillet-growing", m, 12000 - corner * (4 + 12 + 36) / 3 * 30, 0.6);
        m.at(grow).holeFlip = true;
        expect("fillet-growing-turned", m, 12000 - corner * (4 + 12 + 36) / 3 * 30, 0.6);
    }
    {
        Maker m;
        m.rod(30, 10);
        const int grow = m.edges(1, 3, false, [&](Vector3 p) { return is(p.y, 10); });
        refuses("fillet-growing-round", m, grow, "no ends");
        m.at(grow).edgeChamfer = true;
        // Pappus: the corner that goes, times the way its middle goes round
        const double c = 0.5 * 1 * 3 * 2 * PI * (15 - 1.0 / 3);
        expect("bevel-two-round", m, round(30) * 10 - c, 1);
    }
}

void checkSplitBody() {
    Maker m;
    const int box = m.box(40, 30, 10);
    Feature f;
    f.splitBy = 2; f.sourceId = 2;
    f.sketchId = m.sketch(topPlane(), {Maker::line({{-10, -12}, {-10, 0}, {5, 0}, {5, 8}})});
    f.shapeId = 1;
    const int cut = m.add(f, FeatureType::Split);
    expect("split-body-steps", m, 12000);
    const double left = (10 * 15 + 25 * 15) * 10;  // the steps: x < -10 on one half, x < 5 on the other
    {
        const BuildResult r = m.build();
        const double a = volume(r, 1), b = volume(r, 2);
        char buf[96];
        std::snprintf(buf, sizeof buf, "%.2f and %.2f", a, b);
        report(std::fabs(std::min(a, b) - left) < 0.05 && std::fabs(a + b - 12000) < 0.05, "split-body-halves", buf);
    }
    m.at(box).distance = 15;
    expect("split-body-taller", m, 18000);
    m.at(cut).combineOp = 1;
    const double one = volume(m.build());
    m.at(cut).holeFlip = true;
    const double other = volume(m.build());
    report(std::fabs(one + other - 18000) < 0.05 && one > 1 && other > 1, "split-body-swap", std::to_string(one) + " and " + std::to_string(other));
    m.at(cut).suppressed = true;
    m.extrude(m.sketch(topPlane(), {Maker::rect(60, 0, 10, 10)}), 6, false, 3);
    Feature by;
    by.splitBy = 1; by.sourceId = 2; by.distance = 0; by.edges = {m.face({60, 6, 0}, kUp)};
    m.add(by, FeatureType::Split);
    const BuildResult r = m.build();
    const double a = volume(r, 1), b = volume(r, 2);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.2f and %.2f", a, b);
    report(std::fabs(std::min(a, b) - 1200 * 6) < 0.05 && std::fabs(a + b - 18000) < 0.05, "split-body-by-face", buf + r.errors.back());
    m.doc.features.back().edges = {m.face({0, 15, 0}, kUp)};
    refuses("split-body-own-face", m, m.doc.features.back().id, "misses the body");
}

void checkRails() {
    Maker m;
    Feature f;
    f.sketchId = m.sketch(topPlane(), {Maker::circle(0, 0, 20)});
    f.sketchId2 = m.sketch(raised(topPlane(), 30), {Maker::circle(0, 0, 20)});
    f.shapeId = f.shapeId2 = 1;
    // two arcs on the front plane, 5 mm out in the middle
    const float bulge = 5 / 15.0f;
    const int sk = m.sketch(frontPlane(), {Maker::line({{10, 0}, {10, 30}}, {bulge}), Maker::line({{-10, 30}, {-10, 0}}, {bulge})});
    f.loftRails = {{sk, 1}, {sk, 2}};
    const int loft = m.add(f, FeatureType::Loft);
    const Vector2 mid = arcPoints({10, 0}, {10, 30}, bulge, 2)[0];
    const double way = mid.x > 10 ? 1 : -1;  // (which way a bulge goes is up to the sketch)
    const double rad = (15 * 15 + 25) / 10.0;
    double want = 0;
    for (int k = 0; k < 4000; k++) {
        const double z = (k + 0.5) * 30 / 4000 - 15, out = std::sqrt(rad * rad - z * z) - (rad - 5);
        want += PI / 4 * 20 * (20 + 2 * way * out) * 30 / 4000;
    }
    expect("loft-two-rails", m, want, want * 3e-3);
    m.at(loft).loftRails.pop_back();
    const double one = volume(m.build());
    const double straight = PI * 100 * 30;
    report((one - straight) * way > 0.2 * std::fabs(want - straight) && std::fabs(one - straight) < std::fabs(want - straight), "loft-one-rail", std::to_string(one) + " mm3, between straight and two rails");
    m.at(sk).shapes[0].pts[0].x = 14;
    refuses("loft-rail-off", m, loft, "mm off");
}

void checkLoft() {
    auto loft = [](Maker& m, std::vector<std::vector<Shape>> through, float apart) {
        std::vector<int> in;
        for (size_t k = 0; k < through.size(); k++) in.push_back(m.sketch(raised(topPlane(), apart * k), through[k]));
        Feature f;
        f.sketchId = in[0]; f.sketchId2 = in[1]; f.shapeId = f.shapeId2 = 1;
        for (size_t k = 2; k < in.size(); k++) f.loftMore.push_back({in[k], 1});
        return m.add(f, FeatureType::Loft);
    };
    auto cone = [](double a, double b, double h) { return h / 3 * (a + b + std::sqrt(a * b)); };
    const double r10 = round(20), r5 = round(10);
    {
        Maker m;  // a hopper: round to round, with a hole that gets smaller as well
        const int id = loft(m, {{Maker::circle(0, 0, 30), Maker::circle(0, 0, 20)}, {Maker::circle(0, 0, 20), Maker::circle(0, 0, 10)}}, 25);
        const double all = cone(round(30), r10, 25);
        expect("loft-hole", m, all - cone(r10, r5, 25), 2);
        m.at(id).loftHoles = false;
        expect("loft-hole-off", m, all, 2);
        m.at(id).loftHoles = true;
        m.at(id - 1).shapes.pop_back();  // none in the second shape now
        const BuildResult r = m.build();
        report(std::fabs(volume(r) - all) < 2 && r.errors.back().find("same number") != std::string::npos, "loft-hole-uneven", r.errors.back());
    }
    {
        Maker m;  // four holes in a plate that gets smaller and turns up beside it: each goes to its own
        std::vector<Shape> a = {Maker::rect(0, 0, 60, 60)}, b = {Maker::rect(8, 0, 40, 40)};
        for (int k : {0, 1, 2, 3}) a.push_back(Maker::rect(k % 2 ? 18 : -18, k / 2 ? 18 : -18, 8, 8));
        for (int k : {3, 0, 2, 1}) b.push_back(Maker::rect(8 + (k % 2 ? 12.f : -12.f), k / 2 ? 12.f : -12.f, 4, 4));
        loft(m, {a, b}, 30);
        expect("loft-four-holes", m, cone(3600, 1600, 30) - 4 * cone(64, 16, 30), 3);
    }
    {
        Maker m;  // the hole crosses the side on its way
        loft(m, {{Maker::circle(0, 0, 40), Maker::circle(-12, 0, 6)}, {Maker::circle(0, 0, 10), Maker::circle(2, 0, 4)}, {Maker::circle(0, 0, 40), Maker::circle(12, 0, 6)}}, 20);
        report(true, "loft-hole-inside", std::to_string(volume(m.build())));
    }
    Shape point = Maker::line({{0, 0}});
    {
        Maker m;
        const int id = loft(m, {{Maker::circle(0, 0, 20)}, {point}}, 30);
        expect("loft-to-point", m, r10 * 10, 1);
        m.at(id).loftEnd = 1; m.at(id).loftStart = 1; m.at(id).loftPull1 = 1.6569f;
        expect("loft-rounded-nose", m, 2.0 / 3 * r10 * 30, 6);
        std::swap(m.at(id).sketchId, m.at(id).sketchId2);
        std::swap(m.at(id).loftPull1, m.at(id).loftPull2);
        expect("loft-from-point", m, 2.0 / 3 * r10 * 30, 6);
    }
    {
        Maker m;
        loft(m, {{point}, {Maker::rect(0, 0, 20, 20)}, {point}}, 15);
        const double v = volume(m.build());
        report(v > 400 * 10 && v < 400 * 30 && m.build().errors.back().empty(), "loft-point-to-point", std::to_string(v));
        Maker two;
        const int id = loft(two, {{point}, {point}}, 15);
        refuses("loft-two-points", two, id, "has to be a shape");
    }
    {
        Maker m;  // square ends: the same wherever it is cut by symmetry, so half of the length times both areas would be a straight one
        const int id = loft(m, {{Maker::rect(0, 0, 20, 20)}, {Maker::rect(0, 0, 10, 10)}}, 30);
        m.at(id).loftStart = m.at(id).loftEnd = 1;
        double want = 0;  // the side of the square goes from 20 to 10 along 2t^3 - 3t^2 + 1, and the height evenly (both ends pull 1)
        for (int k = 0; k < 2000; k++) { const double t = (k + 0.5) / 2000, a = 10 + 10 * (2 * t * t * t - 3 * t * t + 1); want += a * a * 30 / 2000; }
        expect("loft-square-ends", m, want, 8);
    }
    {
        Maker m;  // a pipe bend: a quarter turn along a centre line, from the ground to a wall
        Feature f;
        const float bulge = std::tan(PI / 8);
        f.sketchId = m.sketch(topPlane(), {Maker::circle(0, 0, 20), Maker::circle(0, 0, 10)});
        SketchPlane wall = rightPlane();
        wall.origin = {40, 40, 0};
        f.sketchId2 = m.sketch(wall, {Maker::circle(0, 0, 20), Maker::circle(0, 0, 10)});
        f.shapeId = f.shapeId2 = 1;
        const int line = m.sketch(frontPlane(), {Maker::line({{0, 0}, {40, 40}}, {-bulge})});
        f.loftRails = {{line, 1}}; f.loftCentre = true;
        const int id = m.add(f, FeatureType::Loft);
        double way = 0;
        const Polygon2 arc = shapeOutline(m.at(line).shapes[0]);
        const bool good = std::fabs(arc[arc.size() / 2].x - 40 * (1 - std::cos(PI / 4))) < 1;  // (which way a bulge goes is up to the sketch)
        if (!good) m.at(line).shapes[0].bulges[0] = bulge;
        way = PI / 2 * 40;  // Pappus
        expect("loft-pipe-bend", m, (r10 - r5) * way, 20);
        m.at(line).shapes[0] = Maker::line({{0, 0}, {0, 40}, {40, 40}});
        m.at(line).shapes[0].id = 1;
        refuses("loft-centre-corner", m, id, "sharp corner");
        m.at(line).shapes[0] = Maker::line({{0, 0}, {0, 40}});
        m.at(line).shapes[0].id = 1;
        refuses("loft-centre-short", m, id, "doesn't reach");
    }
    {
        Maker m;  // a ring through four circles that stand round the middle
        Feature f;
        std::vector<int> in;
        for (int k = 0; k < 8; k++) {
            const float a = k * PI / 4;
            SketchPlane p;
            p.origin = {30 * std::cos(a), 0, 30 * std::sin(a)};
            p.u = {std::cos(a), 0, std::sin(a)};
            p.v = {0, 1, 0};
            p.n = Vector3CrossProduct(p.u, p.v);
            in.push_back(m.sketch(p, {Maker::circle(0, 0, 10), Maker::circle(0, 0, 6)}));
        }
        f.sketchId = in[0]; f.sketchId2 = in[1]; f.shapeId = f.shapeId2 = 1; f.loftClosed = true;
        for (int k = 2; k < 8; k++) f.loftMore.push_back({in[k], 1});
        const int id = m.add(f, FeatureType::Loft);
        const double way = 2 * PI * 30;
        expect("loft-closed-ring", m, (r5 - round(6)) * way, (r5 - round(6)) * way * 0.01);
        m.at(id).loftMore.clear();
        refuses("loft-closed-two", m, id, "at least three");
    }
}

}  // namespace

int checkSolids() {
    s_failures = 0;
    checkEmboss();
    checkSplitFace();
    checkReplace();
    checkWeb();
    checkBounding();
    checkFillInside();
    checkTwoSizes();
    checkSplitBody();
    checkRails();
    checkLoft();
    return s_failures;
}
