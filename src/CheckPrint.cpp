// Checks for what is there to make parts print well: roofs for holes, nut pockets, pegs across a cut, room between parts,
// and the print check. The answers are worked out by hand.
#include "Check.h"
#include "Parameters.h"
#include "Printing.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

bool is(double a, double b, double by) { return std::fabs(a - b) < by; }
std::string num(double v) { return TextFormat("%.3f", v); }

struct Model {
    Document    doc;
    BuildResult r;

    Feature& add(FeatureType t, const std::string& name) {
        Feature f;
        f.id = doc.nextId++; f.type = t; f.name = name;
        doc.features.push_back(f);
        return doc.features.back();
    }
    // A shape on a plane, pulled out along its normal
    int solid(SketchPlane plane, Shape s, float from, float height, int body = 1) {
        Feature& sk = add(FeatureType::Sketch, "Sketch" + std::to_string(doc.nextId));
        plane.origin = Vector3Add(plane.origin, Vector3Scale(plane.n, from));
        sk.plane = plane; sk.planeName = "Plane";
        s.id = sk.nextShapeId++;
        sk.shapes = {s};
        const int id = sk.id;
        Feature& e = add(FeatureType::Extrude, "Extrude" + std::to_string(doc.nextId));
        e.sketchId = id; e.shapeId = 1; e.distance = height; e.body = body;
        return e.id;
    }
    int block(Vector2 at, float w, float d, float from, float height, int body = 1) {
        Shape s;
        s.type = ShapeType::Rect; s.pos = at; s.w = w; s.h = d;
        return solid(topPlane(), s, from, height, body);
    }
    int rod(Vector2 at, float d, float from, float height, int body = 1) {
        Shape s;
        s.type = ShapeType::Circle; s.pos = at; s.diameter = d;
        return solid(topPlane(), s, from, height, body);
    }
    // A hole into the face that looks along n, at `at`
    Feature& hole(Vector3 at, Vector3 n, float d) {
        Feature& sk = add(FeatureType::Sketch, "HoleSketch");
        sk.plane = planeFromFace(at, n); sk.planeName = "Plane"; sk.hidden = true;
        Shape c;
        c.id = sk.nextShapeId++; c.type = ShapeType::Circle; c.diameter = d;
        const Vector3 off = Vector3Subtract(at, sk.plane.origin);
        c.pos = {Vector3DotProduct(off, sk.plane.u), Vector3DotProduct(off, sk.plane.v)};
        sk.shapes = {c};
        const int id = sk.id;
        Feature& h = add(FeatureType::Hole, "Hole1");
        h.sketchId = id; h.shapeId = 1; h.cut = true;
        return h;
    }
    void build() {
        applyParameters(doc);
        updateAttachedPlanes(doc);
        r = buildModel(doc);
        rememberPicks(doc, r);
    }
    BodyStats body(int id) const {
        for (const BodyStats& b : bodyStats(r)) if (b.body == id) return b;
        return {};
    }
    std::string problems() const {
        std::string out;
        for (const std::string& e : r.errors) if (!e.empty()) out += (out.empty() ? "" : "; ") + e;
        return out;
    }
    std::vector<print::Issue> look(print::Rules rules = {}) const { return print::check(doc, r, rules); }
};

int count(const std::vector<print::Issue>& list, print::Trouble k) { return (int)std::count_if(list.begin(), list.end(), [&](const print::Issue& i) { return i.kind == k; }); }
std::string said(const std::vector<print::Issue>& list) {
    std::string out;
    for (const print::Issue& i : list) out += (out.empty() ? "" : " | ") + i.what + (i.fix == print::Fix::None ? "" : " [fix " + std::to_string((int)i.fix) + "]");
    return out.empty() ? "nothing" : out;
}

const float kSegArea = 64 / 2.0f * std::sin(2 * PI / 64);  // a circle of 64 corners with radius 1

// The roof of a hole on its side: how much more is cut away than for a round one, and is it on top?
void roofs() {
    for (int roof : {0, 1, 2}) {
        for (bool flip : {false, true}) {
            Model m;
            m.block({-20, -10}, 40, 20, 0, 40);
            Feature& h = m.hole({0, 20, 10}, {0, 0, flip ? -1.0f : 1.0f}, 10);  // along world z, from one side or the other way out
            if (flip) { h.holeFlip = true; }
            h.holeRoof = roof;
            m.build();
            const BodyStats b = m.body(1);
            const double gone = 40 * 20 * 40 - b.volume;
            // three quarters of the circle and the square corner over the last quarter
            const double teardrop = (0.75 * kSegArea + 1) * 25 * 20, cut = teardrop - std::pow(5 * std::sqrt(2.0) - 5, 2) * 20;
            const double want = roof == 0 ? kSegArea * 25 * 20 : roof == 1 ? teardrop : cut;
            const double tip = 20 * 40 * 20.0 * 40;  // moment of the whole block about the ground
            const double low = (tip - b.centre.y * b.volume) / gone;  // height of the middle of what is gone
            report(is(gone, want, 2) && is(low, roof == 0 ? 20 : roof == 1 ? 20.351 : 20.064, 0.01) && m.problems().empty(), std::string("print-roof-") + std::to_string(roof) + (flip ? "-flipped" : ""),
                   "cut away " + num(gone) + ", should be " + num(want) + ", its middle at " + num(low) + " " + m.problems());
        }
    }
    Model m;
    m.block({-20, -10}, 40, 20, 0, 40);
    m.hole({0, 40, 0}, {0, 1, 0}, 10).holeRoof = 1;
    m.build();
    report(is(40 * 20 * 40 - m.body(1).volume, kSegArea * 25 * 40, 1) && m.problems().find("left round") != std::string::npos, "print-roof-upright", m.problems());
}

void nuts() {
    Model m;
    m.block({-20, -20}, 40, 40, 0, 20);
    Feature& h = m.hole({0, 20, 0}, {0, 1, 0}, 3.4f);
    applyHolePreset(h, 2, 0);
    applyHoleHead(h, 3);
    h.holeThrough = true;
    const float flats = h.holeD2, deep = h.holeDepth2;
    m.build();
    const double hex = std::sqrt(3.0) / 2 * flats * flats, bore = kSegArea * 1.7 * 1.7;
    const double gone = 40 * 40 * 20 - m.body(1).volume;
    report(flats > 5.5f && flats < 6 && is(gone, hex * deep + bore * (20 - deep), 0.2) && m.problems().empty(), "print-nut", "M3: " + num(flats) + " across, " + num(deep) + " deep, cut away " + num(gone) + " " + m.problems());
    // opening downwards, with a layer to print on
    Model d;
    d.block({-20, -20}, 40, 40, 0, 20);
    Feature& u = d.hole({0, 0, 0}, {0, -1, 0}, 3.4f);
    applyHolePreset(u, 2, 0);
    applyHoleHead(u, 3);
    u.holeThrough = true;
    const int id = u.id;
    d.build();
    const std::vector<print::Issue> before = d.look();
    d.doc.find(id)->holeSkin = 0.2f;
    d.build();
    const std::vector<print::Issue> after = d.look();
    const double less = 40 * 40 * 20 - d.body(1).volume;
    report(before.size() == 1 && before[0].fix == print::Fix::Skin && after.empty() && is(less, hex * deep + bore * (20 - deep - 0.2), 0.2), "print-skin", said(before) + ", then " + said(after) + ", cut away " + num(less));
    // on its side: a flat side of the pocket is on top, a short bridge between two steep ones
    Model s;
    s.block({-20, -10}, 40, 20, 0, 40);
    Feature& w = s.hole({0, 20, 10}, {0, 0, 1}, 3.4f);
    applyHolePreset(w, 2, 0);
    applyHoleHead(w, 3);
    w.holeRoof = 1;
    s.build();
    float top = -1e9f;
    for (Vector3 v : s.r.vertices) if (std::fabs(v.x) < 8 && v.y < 35 && v.y > 5) top = std::max(top, v.y);
    report(is(top, 20 + flats / 2, 0.01) && s.look().empty(), "print-nut-side", "its top at " + num(top) + ", " + said(s.look()) + " " + s.problems());
}

void pegs() {
    for (int kind : {1, 2, 3})
        for (int axis : {0, 1, 2}) {
            Model m;
            m.block({-30, -20}, 60, 40, 0, 50);
            Feature& f = m.add(FeatureType::Split, "Split1");
            f.moveAxis = axis; f.distance = axis == 1 ? 25 : 0; f.sourceId = 2;
            f.pegKind = kind; f.pegCount = 2; f.pegBody = 3; f.pegD = 6; f.pegDeep = 8; f.clearance = 0.2f;
            m.build();
            const double seg = 48 / 2.0 * std::sin(2 * PI / 48), drill = 2 * seg * 3.2 * 3.2 * 8.5;
            const double cone = 0.6 / 3 * (9 + 3 * 2.4 + 2.4 * 2.4), peg = 2 * seg * (9 * 7.4 + cone);
            const double a = m.body(1).volume, b = m.body(2).volume, c = m.body(3).volume;
            const bool right = is(a, 60000 - drill, 1) && is(b, kind == 2 ? 60000 + peg : 60000 - drill, 1) && (kind == 1 ? c > 1.85 * peg && c < 2 * peg : c == 0);
            const bool free = findOverlaps(m.r).empty();
            report(right && free && m.problems().empty(), "print-pegs-" + std::to_string(kind) + "-" + "xyz"[swapUpAxis(axis)], num(a) + ", " + num(b) + ", pegs " + num(c) + (free ? "" : ", they overlap") + " " + m.problems());
        }
    {  // a tube has room in its wall only for thin ones, and it says so
        Model m;
        m.rod({0, 0}, 40, 0, 50);
        Feature& h = m.hole({0, 50, 0}, {0, 1, 0}, 30);
        h.holeThrough = true;
        Feature& f = m.add(FeatureType::Split, "Split1");
        f.distance = 25; f.sourceId = 2; f.pegKind = 1; f.pegBody = 3; f.pegD = 6;
        m.build();
        const std::string wide = m.problems();
        Feature& s = m.doc.features.back();
        s.pegD = 2; s.pegCount = 3;
        m.build();
        report(wide.find("Pegs of 2 mm fit") != std::string::npos && m.problems().empty() && m.body(3).volume > 0, "print-pegs-tube", wide + ", then: " + (m.problems().empty() ? "fine" : m.problems()));
    }
    {  // more than fit: as many as there is room for, and the same again from the cache
        Model m;
        m.block({-10, -10}, 20, 20, 0, 50);
        Feature& f = m.add(FeatureType::Split, "Split1");
        f.distance = 25; f.sourceId = 2; f.pegKind = 3; f.pegCount = 12; f.pegD = 5;
        const auto memory = makeBuildMemory();
        BuildResult one = buildModel(m.doc, memory.get());
        m.doc.features.back().name = "Other";
        BuildResult two = buildModel(m.doc, memory.get());
        report(one.errors.back().rfind("Only 4 pegs", 0) == 0 && one.errors.back() == two.errors.back() && one.bodyIds.size() == 2, "print-pegs-many", one.errors.back() + ", again: " + two.errors.back());
    }
    {  // a second cut doesn't put its half into the body that the first one made
        Model m;
        m.block({-30, -20}, 60, 40, 0, 50);
        Feature& f = m.add(FeatureType::Split, "Split1");
        f.distance = 25; f.sourceId = 2; f.pegKind = 1; f.pegBody = 3;
        report(m.doc.maxBody() == 3, "print-next-body", "the next body is " + std::to_string(m.doc.maxBody() + 1));
        const Document back = [&] { Document d; std::string e; loadDocument(saveDocument(m.doc), d, e); return d; }();
        const Feature& g = back.features.back();
        report(saveDocument(back) == saveDocument(m.doc) && g.pegKind == 1 && g.pegBody == 3, "print-saved", "pegs " + std::to_string(g.pegKind) + ", body " + std::to_string(g.pegBody));
    }
}

void room() {
    Model m;
    m.block({-20, -20}, 40, 40, 0, 20);
    m.block({-5, -5}, 10, 10, 10, 30, 2);   // a square post, 10 mm into it
    m.build();
    const std::vector<print::Issue> before = m.look();
    Feature& f = m.add(FeatureType::FitGap, "FitGap1");
    f.body = 1; f.sourceId = 2; f.clearance = 0.3f;
    m.build();
    const double full = 32000, square = 10.6 * 10.6 * 10.3, a = m.body(1).volume, b = m.body(2).volume;
    const std::vector<Gap> gaps = findGaps(m.r);
    // (the corners of the pocket are a little rounder than square)
    report(full - a < square && full - a > square - 4 && is(b, 3000, 0.01) && gaps.size() == 1 && is(gaps[0].gap, 0.3, 0.012) && m.problems().empty(), "print-room",
           "cut away " + num(full - a) + ", gap " + (gaps.empty() ? "none" : num(gaps[0].gap)) + " " + m.problems());
    report(count(before, print::Trouble::TightFit) == 1 && before[0].body == 1 && before[0].other == 2 && count(m.look(), print::Trouble::TightFit) == 0, "print-tight", said(before) + ", then " + said(m.look()));
    // a lid that only lies on top is no tight fit
    Model lid;
    lid.block({-20, -20}, 40, 40, 0, 20);
    lid.block({-20, -20}, 40, 40, 20, 3, 2);
    lid.build();
    report(lid.look().empty(), "print-lid", said(lid.look()));
    // so far away that there is nothing to do
    Feature& g = lid.add(FeatureType::FitGap, "FitGap1");
    g.body = 1; g.sourceId = 2; g.clearance = 0.2f;
    lid.doc.features[2].plane.origin.y = 25;
    lid.build();
    report(is(lid.body(1).volume, 32000, 0.01) && lid.problems().find("further apart") != std::string::npos, "print-room-far", lid.problems());
}

void overhangs() {
    using print::Fix;
    using print::Trouble;
    auto one = [](const std::vector<print::Issue>& list, Trouble k, Fix f) { return list.size() == 1 && list[0].kind == k && list[0].fix == f; };
    {
        Model m;
        m.block({-20, -20}, 40, 40, 0, 20);
        m.build();
        report(m.look().empty(), "check-block", said(m.look()));
    }
    {  // a big hole on its side sags, a small one doesn't, and a teardrop is fine
        Model m;
        m.block({-20, -10}, 40, 20, 0, 40);
        const int id = m.hole({0, 20, 10}, {0, 0, 1}, 16).id;
        m.build();
        const std::vector<print::Issue> big = m.look();
        m.doc.find(id)->holeRoof = 1;
        m.build();
        const std::vector<print::Issue> drop = m.look();
        m.doc.find(id)->holeRoof = 2;
        m.build();
        const std::vector<print::Issue> flat = m.look();
        m.doc.find(id)->holeRoof = 0;
        m.doc.find(id)->holeDia = 5;
        m.build();
        report(one(big, Trouble::Overhang, Fix::Teardrop) && is(big[0].at.y, 28, 0.5) && drop.empty() && flat.empty() && m.look().empty(), "check-side-hole", said(big) + ", teardrop: " + said(drop) + ", flat: " + said(flat) + ", 5 mm: " + said(m.look()));
    }
    {  // a gate: 8 mm wide can be bridged, 40 mm can't
        for (float w : {8.0f, 40.0f}) {
            Model m;
            m.block({-w / 2 - 10, -10}, 10, 20, 0, 20);
            m.block({w / 2, -10}, 10, 20, 0, 20);
            m.block({-w / 2 - 10, -10}, w + 20, 20, 20, 5);
            m.build();
            const std::vector<print::Issue> l = m.look();
            // (upside down it needs nothing)
            report(w < 10 ? l.empty() : one(l, Trouble::Overhang, Fix::TurnIt) && l[0].what.find("bridge of 40 mm") != std::string::npos && is(l[0].at.x, 0, 1.6), "check-bridge-" + std::to_string((int)w), said(l));
        }
    }
    {  // a shelf in the middle of a post: no way to turn it, so a bevel under it
        Model m;
        m.block({-10, -10}, 20, 20, 0, 60);
        m.block({10, -10}, 12, 20, 30, 6);
        m.block({-22, -10}, 12, 20, 30, 6);
        m.block({-10, 10}, 20, 12, 30, 6);
        m.block({-10, -22}, 20, 12, 30, 6);
        m.build();
        const std::vector<print::Issue> l = m.look();
        bool edges = !l.empty();
        for (const print::Issue& i : l) {
            edges = edges && !i.hold.empty();
            for (const auto& [a, b] : i.hold) edges = edges && is(a.y, 30, 1e-3) && is(b.y, 30, 1e-3);
        }
        report(l.size() == 4 && l[0].fix == Fix::Chamfer && edges && l[0].what.find("12 mm") != std::string::npos, "check-shelf", said(l));
    }
    {  // something that starts in the air
        Model m;
        m.block({-10, -10}, 20, 20, 0, 60);
        m.block({10, -10}, 40, 20, 50, 10);
        m.block({40, -10}, 10, 20, 30, 20);
        m.build();
        const std::vector<print::Issue> l = m.look();
        report(std::any_of(l.begin(), l.end(), [](const print::Issue& i) { return i.what.find("Starts in the air, 30 mm") == 0; }), "check-in-the-air", said(l));
    }
    {  // the edge on the bed: rounded is bad, bevelled is fine
        Model m;
        const int id = m.block({-20, -20}, 40, 40, 0, 20);
        m.doc.find(id)->startEdge = 1; m.doc.find(id)->startSize = 5;
        m.build();
        const std::vector<print::Issue> round = m.look();
        m.doc.find(id)->startEdge = 2;
        m.build();
        report(one(round, Trouble::Overhang, Fix::Bevel) && m.look().empty(), "check-bed-edge", said(round) + ", then " + said(m.look()));
    }
    {  // a thin wall, and a thin blade that is only a wedge
        Model m;
        m.block({-20, -20}, 40, 40, 0, 5);
        m.block({-20, 0}, 40, 0.5f, 5, 20);
        m.build();
        const std::vector<print::Issue> l = m.look();
        m.doc.features[2].shapes[0].h = 0.8f;
        m.build();
        report(one(l, Trouble::ThinWall, Fix::Edit) && l[0].feature == m.doc.features[3].id && l[0].what.find("0.5 mm") != std::string::npos && m.look().empty(), "check-thin", said(l) + ", 0.8 mm: " + said(m.look()));
    }
    {  // too big, but not when it lies down
        Model m;
        m.block({-150, -50}, 300, 100, 0, 20);
        m.build();
        const std::vector<print::Issue> l = m.look();
        Model t;
        t.block({-50, -10}, 100, 20, 0, 240);
        t.build();
        print::Rules rules;
        rules.bedX = 250; rules.bedZ = 200;
        const std::vector<print::Issue> up = t.look(rules);
        report(one(l, Trouble::TooBig, Fix::CutInTwo) && !up.empty() && up[0].kind == Trouble::TooBig && up[0].fix == Fix::None && up[0].advice.find("laid down") != std::string::npos, "check-too-big", said(l) + "; " + said(up));
    }
    {  // a tall post falls over and lies better on its side. A round one needs support there, so it gets a brim.
        Model m, pin;
        m.block({0, 0}, 5, 5, 0, 80);
        m.build();
        pin.rod({0, 0}, 5, 0, 80);
        pin.build();
        report(one(m.look(), Trouble::SmallFoot, Fix::TurnIt) && one(pin.look(), Trouble::SmallFoot, Fix::None), "check-foot", said(m.look()) + ", round: " + said(pin.look()));
    }
    {  // two parts, each on its own bed: the one higher up isn't in the air
        Model m;
        m.block({-20, -20}, 40, 40, 0, 20);
        m.block({-20, -20}, 40, 40, 20, 10, 2);
        m.build();
        report(m.look().empty() && m.look().size() == print::check(m.doc, m.r, {}, {1}).size(), "check-own-bed", said(m.look()));
    }
}

}  // namespace

int checkPrint() {
    s_failures = 0;
    roofs();
    nuts();
    pegs();
    room();
    overhangs();
    return s_failures;
}
