// Checks for holes placed from edges, drill points, moves around a pivot, copies of several bodies and shapes that
// grow from their middle. The answers are worked out by hand.
#include "Check.h"
#include "Parameters.h"
#include "Expr.h"
#include "Modeler.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

bool is(double a, double b, double by = 2e-3) { return std::fabs(a - b) < by; }

BuildResult build(Document& doc, BuildMemory* memory = nullptr) {
    applyParameters(doc);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc, memory);
    rememberPicks(doc, r);
    return r;
}

double volume(const BuildResult& r, int body = 0) {
    double v = 0;
    for (const BodyStats& b : bodyStats(r)) if (!body || b.body == body) v += b.volume;
    return v;
}

Vector3 middle(const BuildResult& r, int body) {
    for (const BodyStats& b : bodyStats(r)) if (b.body == body) return Vector3Scale(Vector3Add(b.lo, b.hi), 0.5f);
    return {1e9f, 1e9f, 1e9f};
}

std::string problems(const BuildResult& r) {
    std::string out;
    for (const std::string& e : r.errors) if (!e.empty()) out += (out.empty() ? "" : "; ") + e;
    return out;
}

// A block w x d x h with its corner at `at` (its near side along +z is at -at.y), as body `body`.
int block(Document& doc, Vector2 at, float w, float d, float h, int body = 1) {
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch" + std::to_string(sk.id); sk.plane = topPlane(); sk.planeName = "Top";
    Shape s;
    s.id = sk.nextShapeId++; s.type = ShapeType::Rect; s.pos = at; s.w = w; s.h = d;
    sk.shapes = {s};
    doc.features.push_back(sk);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Block" + std::to_string(e.id); e.sketchId = sk.id; e.shapeId = 1; e.distance = h; e.body = body;
    doc.features.push_back(e);
    return e.id;
}

// The edges of the part with both ends where `on` says
template <class On> std::vector<EdgeRef> edgesOf(const BuildResult& r, On on) {
    std::vector<EdgeRef> out;
    for (size_t k = 0; k < r.edges.size(); k++)
        if (on(r.edges[k].first) && on(r.edges[k].second))
            out.push_back({r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]});
    return out;
}

// A hole on top of the first block (the end of `onId`), measured from these edges
Feature& drill(Document& doc, int onId, float height, std::vector<EdgeRef> edges, float off1, float off2) {
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "HoleSketch"; sk.plane = planeFromFace({0, height, 0}, {0, 1, 0}); sk.planeName = "Face";
    sk.attachFeature = onId; sk.hidden = true;
    Shape c;
    c.id = sk.nextShapeId++; c.type = ShapeType::Circle; c.pos = {0, 0}; c.diameter = 6;
    sk.shapes = {c};
    doc.features.push_back(sk);
    Feature h;
    h.id = doc.nextId++; h.type = FeatureType::Hole; h.name = "Hole1"; h.sketchId = sk.id; h.shapeId = 1; h.cut = true;
    h.edges = std::move(edges); h.holeOff1 = off1; h.holeOff2 = off2;
    doc.features.push_back(h);
    return doc.features.back();
}

Vector3 holeMiddle(const Document& doc, const BuildResult& r, int id) {
    auto at = r.holeAt.find(id);
    const Feature* h = doc.find(id);
    return at == r.holeAt.end() ? Vector3{1e9f, 0, 0} : doc.find(h->sketchId)->plane.to3D(at->second[0]);
}

// What a new extrude meets decides whether it becomes a body of its own, joins or cuts
void meeting() {
    Document doc;
    block(doc, {0, 0}, 20, 20, 10);           // 1
    block(doc, {30, 0}, 10, 10, 10, 2);       // stands free
    block(doc, {20, 0}, 5, 20, 10, 3);        // touches 1 along a side
    block(doc, {5, 5}, 5, 5, 10, 4);          // inside 1
    block(doc, {-5, 0}, 10, 20, 10, 5);       // half inside 1
    const BuildResult r = build(doc);
    const Meeting free = meets(r, 2, {}), side = meets(r, 3, {}), in = meets(r, 4, {}), half = meets(r, 5, {}), skipped = meets(r, 4, {1, 5});
    report(!free.body && side.body == 1 && side.shared == 0 && in.body == 1 && is(in.shared, 250) && is(in.own, 250) && half.body == 1 && is(half.shared, 1000) && is(half.own, 2000) && !skipped.body,
           "meeting", "free " + std::to_string(free.body) + ", beside " + std::to_string(side.body) + ", inside shares " + std::to_string(in.shared) + ", half inside shares " + std::to_string(half.shared));
}

// Lengths typed with another unit than mm
void units() {
    auto value = [](const char* text) { double v = 0; std::string e; return evalExpr(text, {}, v, e) ? v : -1; };
    NameLookup names = [](const std::string& n, double& v) { if (n != "m" && n != "wide") return false; v = 7; return true; };
    double own = 0, both = 0;
    std::string e;
    evalExpr("m + 1", names, own, e);
    evalExpr("wide * 2 + 1 cm", names, both, e);
    report(is(value("2 cm"), 20) && is(value("1,5cm"), 15) && is(value("0.1 m"), 100) && is(value("1 in"), 25.4) && is(value("3/4\""), 19.05) && is(value("3/4 in"), 19.05) && is(value("3/4"), 0.75) && is(value("2 cm + 5 mm"), 25) &&
               value("2 cmm") == -1 && value("2 foo") == -1 && is(value("10mm"), 10) && is(own, 8) && is(both, 24),
           "units", "2 cm = " + std::to_string(value("2 cm")) + ", 3/4\" = " + std::to_string(value("3/4\"")));
}

const double kRound = 64 / (2 * PI) * std::sin(2 * PI / 64);  // a 64-sided circle's area, as a part of a real one

void holes() {
    Document doc;
    int plate = block(doc, {-30, -20}, 60, 40, 10);
    BuildResult r = build(doc);
    auto right = edgesOf(r, [](Vector3 p) { return is(p.x, 30) && is(p.y, 10); });
    auto near = edgesOf(r, [](Vector3 p) { return is(p.z, 20) && is(p.y, 10); });
    if (right.size() != 1 || near.size() != 1) { report(false, "hole-from-edges", "could not find the edges"); return; }
    int id = drill(doc, plate, 10, {right[0], near[0]}, 18, 14).id;
    auto memory = makeBuildMemory();
    r = build(doc, memory.get());
    Vector3 a = holeMiddle(doc, r, id);
    double left = volume(r);
    // the plate gets longer and thicker: the hole keeps its distance from the edges it is measured from
    Document back;
    std::string err;
    bool opened = loadDocument(saveDocument(doc), back, err);
    back.features[0].shapes[0].w = 80;
    back.features[1].distance = 16;
    r = build(back, memory.get());
    Vector3 b = holeMiddle(back, r, id), c = holeMiddle(back, build(back, memory.get()), id);
    const Shape& circle = back.find(back.find(id)->sketchId)->shapes[0];
    double fresh = volume(buildModel(back)), quick = volume(r);
    const double bore = PI * 9 * kRound;
    bool ok = opened && problems(r).empty() && is(a.x, 12) && is(a.z, 6) && is(left, 24000 - bore * 10, 1) && is(b.x, 32) && is(b.z, 6) && is(b.y, 16) &&
              Vector3Distance(b, c) < 1e-3f && is(quick, 80 * 40 * 16 - bore * 16, 2) && is(fresh, quick, 1e-2) && is(circle.pos.x, back.features[2].plane.to2D(b).x);
    report(ok, "hole-from-edges", "at " + std::to_string(a.x) + ", " + std::to_string(a.z) + " then " + std::to_string(b.x) + ", " + std::to_string(b.z) + " (want 12, 6 then 32, 6) " + problems(r));

    // one edge: only the distance from that one is set
    Document one = doc;
    one.find(id)->edges.resize(1);
    one.features[2].shapes[0].pos = {0, 5};
    r = build(one);
    a = holeMiddle(one, r, id);
    report(problems(r).empty() && is(a.x, 12) && is(a.z, -5), "hole-from-one-edge", std::to_string(a.x) + ", " + std::to_string(a.z) + " (want 12, -5)");

    // two edges that never meet, and an edge that went away
    Document bad = doc;
    auto left2 = edgesOf(build(one), [](Vector3 p) { return is(p.x, -30) && is(p.y, 10); });
    bad.find(id)->edges = {right[0], left2.at(0)};
    std::string same = problems(build(bad));
    bad = doc;
    int cutter = block(bad, {10, -40}, 60, 80, 30);
    std::rotate(bad.features.begin() + 2, bad.features.end() - 2, bad.features.end());
    bad.find(cutter)->cut = true;
    BuildResult rl = build(bad);
    std::string gone = problems(rl);
    report(same.find("same way") != std::string::npos && gone.find("is gone") != std::string::npos && rl.lostEdges.count(id), "hole-edge-problems", same + " / " + gone);

    // the foot of a wall: into the face is away from the wall
    Document step = doc;
    step.features.resize(2);
    block(step, {-30, -20}, 10, 40, 30);
    r = build(step);
    auto foot = edgesOf(r, [](Vector3 p) { return is(p.x, -20) && is(p.y, 10); });
    auto nearer = edgesOf(r, [](Vector3 p) { return is(p.z, 20) && is(p.y, 10); });
    if (foot.empty() || nearer.empty()) { report(false, "hole-from-wall", "could not find the edges"); return; }
    int h2 = drill(step, plate, 10, {foot[0], nearer[0]}, 7, 9).id;
    r = build(step);
    a = holeMiddle(step, r, h2);
    report(problems(r).empty() && foot[0].concave && is(a.x, -13) && is(a.z, 11), "hole-from-wall", std::to_string(a.x) + ", " + std::to_string(a.z) + " (want -13, 11)");

    // drill point and countersink angle
    Document tip = doc;
    Feature& t = *tip.find(id);
    t.holeThrough = false; t.distance = 5; t.holeTip = 118;
    double cone = PI * 9 * kRound * (3 / std::tan(59 * DEG2RAD)) / 3;
    double got = 24000 - volume(build(tip)), want = bore * 5 + cone;
    t.holeTip = 0; t.holeType = 2; t.holeD2 = 12; t.holeSink = 120;
    double deep = 3 / std::tan(60 * DEG2RAD);  // from 12 down to 6 wide
    double gotSink = 24000 - volume(build(tip)), wantSink = bore * (5 - deep) + PI * kRound * deep * (36 + 18 + 9) / 3;
    Document again;
    bool kept = loadDocument(saveDocument(tip), again, err) && is(24000 - volume(build(again)), gotSink, 1e-2);
    report(is(got, want, 0.2) && is(gotSink, wantSink, 0.2) && kept, "hole-drill-point",
           std::to_string(got) + " and " + std::to_string(gotSink) + " mm3 (want " + std::to_string(want) + " and " + std::to_string(wantSink) + ")");
}

void moves() {
    Document doc;
    block(doc, {20, -10}, 30, 20, 10);       // middle 35, 5, 0
    block(doc, {60, -10}, 10, 20, 40, 2);    // middle 65, 20, 0
    Feature m;
    m.id = doc.nextId++; m.type = FeatureType::Move; m.name = "Move1"; m.angle = 0; m.turn = {0, 90, 0}; m.pivotKind = 1; m.move = {0, 3, 0};
    doc.features.push_back(m);
    BuildResult r = build(doc);
    Vector3 a = middle(r, 1);
    Vector3 lo{}, hi{};
    for (const BodyStats& b : bodyStats(r)) if (b.body == 1) { lo = b.lo; hi = b.hi; }
    bool own = is(a.x, 35) && is(a.y, 8) && is(a.z, 0) && is(hi.x - lo.x, 20) && is(hi.z - lo.z, 30) && is(r.movePivot[m.id].x, 35);
    // around a point: a quarter turn about up through the origin of the block's corner takes +x to -z
    Feature* mv = doc.find(m.id);
    mv->pivotKind = 2; mv->pivot = {20, 0, 0}; mv->move = {0, 0, 0};
    a = middle(build(doc), 1);
    bool point = is(a.x, 20) && is(a.z, -15);
    // both together, as copies: the originals stay
    mv->turn = {0, 0, 0}; mv->move = {0, 0, 100}; mv->moveBodies = {1, 2}; mv->copyBodies = {3, 4};
    Document back;
    std::string err;
    bool opened = loadDocument(saveDocument(doc), back, err);
    r = build(back);
    Vector3 c3 = middle(r, 3), c4 = middle(r, 4);
    bool copies = opened && r.bodyIds.size() == 4 && is(c3.x, 35) && is(c3.z, 100) && is(c4.x, 65) && is(c4.z, 100) && is(middle(r, 1).z, 0) && back.maxBody(-1) == 4 && is(volume(r), 2 * (6000 + 8000), 0.1);
    report(own && point && copies, "move-pivot-and-copies", std::string(own ? "" : "around itself is wrong, ") + (point ? "" : "around a point is wrong, ") + (copies ? "two copies" : "copies are wrong"));
}

void centred() {
    Document doc;
    block(doc, {-10, -10}, 20, 20, 5);
    doc.features[0].shapes[0].centred = true;
    doc.features[0].shapes[0].exprs["w"] = "len";
    doc.params.push_back({"len", "50", 0, ""});
    Document back;
    std::string err;
    bool opened = loadDocument(saveDocument(doc), back, err);
    BuildResult r = build(back);
    bool ok = opened && is(r.boundsMin.x, -25) && is(r.boundsMax.x, 25);
    back.params[0].expr = "30";
    r = build(back);
    build(back);
    ok = ok && is(r.boundsMin.x, -15) && is(r.boundsMax.x, 15) && is(middle(r, 1).z, 0);
    report(ok, "box-grows-from-middle", "from " + std::to_string(r.boundsMin.x) + " to " + std::to_string(r.boundsMax.x) + " (want -15 to 15)");
}

// What the dialogs lean on: angles added about world axes, the basic shapes found again and resized, a hole's own sketch.
void dialogs() {
    bool turns = true;
    for (int axis = 0; axis < 3; axis++) {
        const Vector3 was = {25, -70, 130}, v = {1, 2, 3};
        const Vector3 more = {axis == 0 ? 40.0f : 0, axis == 1 ? 40.0f : 0, axis == 2 ? 40.0f : 0};
        const Vector3 want = turnedBy(turnedBy(v, was), more), got = turnedBy(v, turnMore(was, axis, 40));
        turns = turns && Vector3Distance(want, got) < 1e-3f;
    }
    // straight up is where X and Z angles become the same thing
    turns = turns && Vector3Distance(turnedBy(turnedBy({1, 2, 3}, {10, 90, 0}), {30, 0, 0}), turnedBy({1, 2, 3}, turnMore({10, 90, 0}, 0, 30))) < 1e-2f;
    report(turns, "tool-turns", turns ? "a turn on top of a turn" : "angles do not add up");

    std::string wrong;
    for (int kind : {0, 1, 2, 3, 8}) {
        Document doc;
        const int id = addPrimitiveFeatures(doc, kind, 1);
        Document back;
        std::string err;
        if (!loadDocument(saveDocument(doc), back, err)) { wrong += " file"; continue; }
        Shape* s = primitiveShape(back, *back.find(id));
        if (!s) { wrong += " shape" + std::to_string(kind); continue; }
        const double before = volume(build(back));
        const float bottom = build(back).boundsMin.y;
        if (kind == 2) sizeSphere(*s, s->diameter * 2);
        else if (s->type == ShapeType::Circle) { const float d = s->diameter; s->diameter *= 1.5f; sizeChanged(*s, s->w, s->h, d); }
        else { const float w = s->w, h = s->h; s->w *= 1.5f; sizeChanged(*s, w, h, s->diameter); }
        BuildResult r = build(back);
        if (volume(r) <= before * 1.2) wrong += " size" + std::to_string(kind);
        if (!is(r.boundsMin.y, bottom, 0.02)) wrong += " lifted" + std::to_string(kind);
        if (kind == 0 && !is(r.boundsMin.x, -r.boundsMax.x)) wrong += " middle";
    }
    report(wrong.empty(), "tool-basic-shapes", wrong.empty() ? "five shapes found again and resized" : "wrong:" + wrong);

    Document doc;
    block(doc, {0, 0}, 40, 40, 10);
    const int box = doc.features.back().id;
    Feature sk;
    sk.type = FeatureType::Sketch;
    sk.id = doc.nextId++;
    sk.hidden = true;
    Shape c;
    c.id = doc.nextId++;
    c.type = ShapeType::Circle;
    c.diameter = 6;
    sk.shapes.push_back(c);
    doc.features.push_back(sk);
    Feature h;
    h.type = FeatureType::Hole;
    h.id = doc.nextId++;
    h.sketchId = sk.id;
    h.shapeId = c.id;
    h.holePlaced = true;
    doc.features.push_back(h);
    Document back;
    std::string err;
    bool own = loadDocument(saveDocument(doc), back, err) && back.find(h.id)->holePlaced && ownSketch(back, *back.find(h.id)) == sk.id && ownSketch(back, *back.find(box)) == -1;
    Feature second = h;  // two holes on the same sketch: it stays
    second.id = back.nextId++;
    back.features.push_back(second);
    own = own && ownSketch(back, *back.find(h.id)) == -1;
    report(own, "tool-hole-sketch", own ? "goes with its hole only" : "wrong sketch would go");
}

// Which way a thread round the y axis at (x, z) winds: 1 right (like a normal screw), -1 left, 0 not a thread.
// Going round once along the crest of a right-hand thread climbs one pitch along +y.
double winding(const BuildResult& r, Vector2 xz, double crest, double pitch, double lo, double hi) {
    double sum[2][2] = {}, n = 0;
    for (const Triangle3& t : r.tris)
        for (Vector3 p : {t.a, t.b, t.c}) {
            const double z = p.z - xz.y, x = p.x - xz.x;
            if (std::fabs(std::hypot(x, z) - crest) > 2e-3 || p.y < lo || p.y > hi) continue;
            const double turn = std::atan2(x, z), up = 2 * PI * p.y / pitch;
            for (int k : {0, 1}) { sum[k][0] += std::cos(up - (k ? -turn : turn)); sum[k][1] += std::sin(up - (k ? -turn : turn)); }
            n++;
        }
    if (n < 100) return 0;
    const double right = std::hypot(sum[0][0], sum[0][1]) / n, left = std::hypot(sum[1][0], sum[1][1]) / n;
    return right > 0.8 && left < 0.3 ? 1 : left > 0.8 && right < 0.3 ? -1 : 0;
}

// Threads and several holes in one step
void threads() {
    Document doc;
    const int plate = block(doc, {-30, -20}, 60, 40, 16);
    BuildResult r = build(doc);
    auto right = edgesOf(r, [](Vector3 p) { return is(p.x, 30) && is(p.y, 16); });
    auto near = edgesOf(r, [](Vector3 p) { return is(p.z, 20) && is(p.y, 16); });
    if (right.size() != 1 || near.size() != 1) { report(false, "hole-several", "could not find the edges"); return; }
    const int id = drill(doc, plate, 16, {right[0], near[0]}, 10, 10).id;
    Feature* h = doc.find(id);
    h->holePlaced = true;
    Feature* sk = doc.find(h->sketchId);
    for (Vector2 off : {Vector2{50, 10}, Vector2{10, 30}, Vector2{50, 30}}) {
        Shape c = sk->shapes[0];
        c.id = sk->nextShapeId++;
        sk->shapes.push_back(c);
        h->holeMore.push_back({c.id, off.x, off.y});
    }
    h->exprs[holeOffKey(*h, 3, 1)] = "far";
    doc.params.push_back({"far", "30", 0, ""});

    // four holes in the corners: they follow the edges, one by a formula, and survive saving
    auto memory = makeBuildMemory();
    Document back;
    std::string err;
    bool opened = loadDocument(saveDocument(doc), back, err) && back.find(id)->holeMore.size() == 3 && sameDocument(doc, back);
    r = build(back, memory.get());
    const double bore = PI * 9 * kRound;
    const double four = 60 * 40 * 16 - volume(r);
    back.features[0].shapes[0].w = 80;
    back.params[0].expr = "25";
    r = build(back, memory.get());
    auto spots = r.holeAt.find(id);
    const SketchPlane& on = back.find(back.find(id)->sketchId)->plane;
    bool moved = problems(r).empty() && spots != r.holeAt.end() && spots->second.size() == 4;
    if (moved) {
        const Vector2 want[4] = {{40, 10}, {0, 10}, {40, -10}, {0, -5}};
        for (int k = 0; k < 4; k++) { const Vector3 p = on.to3D(spots->second[k]); moved = moved && is(p.x, want[k].x) && is(p.z, want[k].y); }
    }
    const bool same = is(volume(r), volume(buildModel(back)), 1e-2);
    report(opened && is(four, 4 * bore * 16, 1) && moved && same, "hole-several", std::to_string(four) + " mm3 for four (want " + std::to_string(4 * bore * 16) + ")" + (moved ? "" : ", they did not follow the edges") + problems(r) + err);

    // taking the first one away: the next takes its place, with its formula and distances, and the circle goes too
    Document less = doc;
    removeHole(less, *less.find(id), 3);
    less.find(id)->exprs[holeOffKey(*less.find(id), 1, 0)] = "far * 2 - 10";
    removeHole(less, *less.find(id), 0);
    r = build(less);
    const Feature& l = *less.find(id);
    report(problems(r).empty() && holeCount(l) == 2 && l.exprs.size() == 1 && l.exprs.count("holeOff1") && is(l.holeOff1, 50) && less.find(l.sketchId)->shapes.size() == 2 && is(60 * 40 * 16 - volume(r), 2 * bore * 16, 1),
           "hole-take-one-away", std::to_string(holeCount(l)) + " left, the first " + std::to_string(l.holeOff1) + " from its edge (want 2, 50)");

    // an M6 thread to a depth: the hole's volume by hand, and it winds like a real screw's
    auto threadVolume = [&](double r1, double pitch, double length) {  // crest 1/8, root 1/4, the rest between them
        const double r0 = r1 - threadDepth(pitch);
        return PI * kRound * length * (r1 * r1 / 8 + r0 * r0 / 4 + 5.0 / 8 * (r1 * r1 + r1 * r0 + r0 * r0) / 3);
    };
    Document one = doc;
    Feature* t = one.find(id);
    t->holeMore.clear();
    t->exprs.clear();
    applyHolePreset(*t, 5, kHoleThread);
    t->holeThrough = false; t->distance = 12; t->holeTip = 0;
    r = build(one);
    const double crest = 3 + t->clearance, root = crest - threadDepth(1);
    double got = 60 * 40 * 16 - volume(r), want = threadVolume(crest, 1, 12);
    const double turns = winding(r, {20, 10}, crest, 1, 6, 14.5);
    bool ok = problems(r).empty() && is(t->pitch, 1) && is(t->clearance, 0.2) && got > want && got < want + PI * (crest * crest - root * root) && turns == 1;
    report(ok, "hole-thread", std::to_string(got) + " mm3 (a little over " + std::to_string(want) + "), winds " + (turns == 1 ? "right" : turns == -1 ? "LEFT" : "no way"));

    // right through, in all four at once, from a sketch that faces the other way too
    Document deep = doc;
    t = deep.find(id);
    applyHolePreset(*t, 6, kHoleThread);
    t->holeThrough = true;
    r = build(deep);
    const double c8 = 4 + t->clearance;
    got = 60 * 40 * 16 - volume(r);
    want = 4 * threadVolume(c8, 1.25, 16);
    bool all = problems(r).empty() && got > want && got < want * 1.05;
    for (Vector2 p : {Vector2{20, 10}, Vector2{-20, 10}, Vector2{20, -10}, Vector2{-20, -10}}) all = all && winding(r, p, c8, 1.25, 1, 14) == 1;
    Document other;
    block(other, {-30, -20}, 60, 40, 16);
    Feature flat = *doc.find(h->sketchId);
    flat.id = other.nextId++; flat.plane = topPlane(); flat.attachFeature = -1; flat.planeName = "Top"; flat.shapes.resize(1);
    other.features.push_back(flat);
    Feature up = *t;
    up.id = other.nextId++; up.sketchId = flat.id; up.edges.clear(); up.exprs.clear(); up.holeMore.clear(); up.holeFlip = true; up.holePlaced = false;
    other.features.push_back(up);
    r = build(other);
    Vector2 c = flat.shapes[0].pos;
    const Vector3 mid = flat.plane.to3D(c);
    all = all && problems(r).empty() && winding(r, {mid.x, mid.z}, c8, 1.25, 1.5, 14) == 1;
    report(all, "hole-thread-through", std::to_string(got) + " mm3 (a little over " + std::to_string(want) + ") " + problems(r));

    // the Thread tool: winds right into a face and out of it, and a file from before that was so keeps its left one
    std::string hands;
    for (int way = 0; way < 3; way++) {
        Document d;
        block(d, {-30, -20}, 60, 40, 16);
        Feature base = *doc.find(h->sketchId);
        base.id = d.nextId++; base.attachFeature = -1; base.shapes.resize(1); base.shapes[0].pos = {10, 5}; base.shapes[0].exprs.clear();
        if (way == 1) { base.plane = topPlane(); base.planeName = "Top"; }
        d.features.push_back(base);
        Feature nut;
        nut.id = d.nextId++; nut.type = FeatureType::Thread; nut.name = "Thread1"; nut.sketchId = base.id; nut.shapeId = base.shapes[0].id;
        nut.distance = 14; nut.pitch = 1; nut.threadInside = true; nut.cut = true; nut.holeFlip = way == 1;
        d.features.push_back(nut);
        std::string text = saveDocument(d);
        if (way == 2)
            for (std::string now : {"\"threadRight\": true", "\"threadRight\":true"})
                if (size_t k = text.find(now); k != std::string::npos) text.replace(k, now.size(), "\"notKnownThen\": 1");
        Document opened2;
        if (!loadDocument(text, opened2, err)) { hands += " " + err; continue; }
        r = build(opened2);
        const Vector3 m = base.plane.to3D(base.shapes[0].pos);
        const double got2 = winding(r, {m.x, m.z}, 3.2, 1, 3, 13);
        if (!problems(r).empty() || got2 != (way == 2 ? -1 : 1)) hands += " " + std::to_string(way) + ":" + std::to_string(got2) + problems(r);
    }
    report(hands.empty(), "thread-winds-right", hands.empty() ? "into a face and out of it; an old file keeps its own" : "wrong:" + hands);

    // every size, with room for the head of the screw, and what can't be made
    std::string wrong;
    for (int size = 0; size < kScrewCount; size++)
        for (int type = 0; type < 3; type++) {
            Document d = one;
            Feature& f = *d.find(id);
            applyHolePreset(f, size, kHoleThread);
            applyHoleHead(f, type);
            f.holeTip = 118;
            f.distance = 15;
            if (type == 1 && f.holeDepth2 > 12) f.distance = f.holeDepth2 + 2 * f.pitch;
            f.holeOff1 = 20; f.holeOff2 = 20;
            r = build(d);
            if (!problems(r).empty() || volume(r) > 60 * 40 * 16 - 20 || volume(r) < 1000) wrong += std::string(" ") + kScrewNames[size] + "/" + std::to_string(type) + problems(r);
        }
    auto fails = [&](auto change) { Document d = one; change(*d.find(id)); return !problems(build(d)).empty(); };
    if (!fails([](Feature& f) { f.pitch = 5; })) wrong += " pitch";
    if (!fails([](Feature& f) { f.pitch = 0; })) wrong += " pitch 0";
    if (!fails([](Feature& f) { f.clearance = 1; })) wrong += " room";
    if (!fails([](Feature& f) { f.distance = 0.5f; })) wrong += " shallow";
    report(wrong.empty(), "hole-thread-sizes", wrong.empty() ? "M2 to M20, plain, counterbored and countersunk" : "wrong:" + wrong);
}

// The user's Z is up, while designs are built and saved with Y up. The same place, whichever way it is said.
void upright() {
    std::string wrong;
    const Vector3 w = {1, 2, 3}, u = toUser(w);
    if (u.x != 1 || u.y != -3 || u.z != 2 || Vector3Distance(fromUser(u), w) > 0) wrong += " turning a point";
    for (int k = 0; k < 3; k++) {
        const Vector3 along = toUser(userAxis(k));
        if ((k == 0 ? along.x : k == 1 ? along.y : along.z) != 1 || Vector3Length(along) != 1) wrong += " axis " + std::to_string(k);
    }
    for (const char* e : {"w", "-w", "w * 2 + 1", "-(w + 1)", "-(w) + (3)", "(w)", "-(-w)", "2 cm * w"}) {
        double a = 0, b = 0, c = 0;
        std::string err;
        const NameLookup names = [](const std::string& n, double& v) { v = 7; return n == "w"; };
        const std::string turned = flippedFormula(e);
        if (!evalExpr(e, names, a, err) || !evalExpr(turned, names, b, err) || a != -b) wrong += std::string(" ") + e + " -> " + turned;
        if (!evalExpr(flippedFormula(turned), names, c, err) || a != c) wrong += std::string(" ") + e + " back";
    }
    if (flippedFormula("-(w / 2)") != "w / 2" || flippedFormula("w / 2") != "-(w / 2)" || !flippedFormula("").empty()) wrong += " formula text";
    if (std::signbit(flipped(0.0f))) wrong += " -0";

    // Move: the box of Y belongs to world Z with the other sign, the box of Z to world Y
    Document doc;
    block(doc, {0, 0}, 20, 10, 30);
    Feature m;
    m.id = doc.nextId++; m.type = FeatureType::Move; m.name = "Move1"; m.move = fromUser({1, 40, 5});
    doc.features.push_back(m);
    BuildResult r = build(doc);
    Vector3 lo = toUser(r.boundsMin), hi = toUser(r.boundsMax);  // (Y ends the other way round)
    if (!is(lo.x, 1) || !is(hi.x, 21) || !is(hi.y, 40) || !is(lo.y, 50) || !is(lo.z, 5) || !is(hi.z, 35)) wrong += " moved to the wrong place";
    Feature& moved = doc.features.back();
    if (!shownFlipped(doc, &moved.move.z) || !shownFlipped(doc, &moved.turn.z) || shownFlipped(doc, &moved.move.y) || shownFlipped(doc, &moved.move.x)) wrong += " signs in Move";
    // turned about the user's Y by +90: Z goes to X, as with a right hand
    const Vector3 up = toUser(turnedBy(fromUser({0, 0, 1}), fromUser({0, 90, 0})));
    if (!is(up.x, 1) || !is(up.y, 0) || !is(up.z, 0)) wrong += " turned the wrong way";

    // Split: another axis keeps the number that is shown, and the half on its plus side
    Document cut;
    block(cut, {0, 0}, 20, 20, 20);
    Feature s;
    s.id = cut.nextId++; s.type = FeatureType::Split; s.name = "Split1"; s.moveAxis = 1; s.distance = 5; s.combineOp = 1; s.exprs["distance"] = "at";
    cut.params.push_back({"at", "5"});
    cut.features.push_back(s);
    for (int axis : {2, 1, 0, 1, 2}) {
        Feature& f = cut.features.back();
        setUserAxis(f, axis);
        const std::string e = shownFlipped(f, "distance") ? flippedFormula(f.exprs["distance"]) : f.exprs["distance"];
        r = build(cut);
        lo = toUser(r.boundsMin); hi = toUser(r.boundsMax);
        const float from = axis == 0 ? lo.x : axis == 1 ? hi.y : lo.z, to = axis == 0 ? hi.x : axis == 1 ? lo.y : hi.z;
        if (e != "at" || !is(from, 5) || !is(to, 20) || !is(volume(r), 20 * 20 * 15)) wrong += " split across " + std::string(1, "XYZ"[axis]);
    }
    report(wrong.empty(), "z-up", wrong.empty() ? "numbers, formulas, turns and cuts read with Z up" : "wrong:" + wrong);
}

}  // namespace

// A thread made by clicking a rod or a hole: it is as long and as thick as that is, also after a change.
void threadsOnFaces() {
    Document doc;
    Feature base;
    base.id = doc.nextId++; base.type = FeatureType::Sketch; base.name = "Sketch1"; base.plane = topPlane(); base.planeName = "Top";
    Shape c;
    c.id = base.nextShapeId++; c.type = ShapeType::Circle; c.diameter = 8;
    base.shapes = {c};
    doc.features.push_back(base);
    Feature rod;
    rod.id = doc.nextId++; rod.type = FeatureType::Extrude; rod.name = "Rod"; rod.sketchId = base.id; rod.shapeId = c.id; rod.distance = 40;
    doc.features.push_back(rod);
    Feature t;
    t.id = doc.nextId++; t.type = FeatureType::Thread; t.name = "Thread1"; t.sketchId = base.id; t.shapeId = c.id; t.pitch = 1.25f;
    t.holeFlip = t.threadOnFace = t.threadFull = true;
    t.distance = 1;  // (not looked at)
    doc.features.push_back(t);
    std::string wrong;
    for (float length : {40.0f, 63.0f}) {
        doc.features[1].distance = length;
        Document back, fixed;
        std::string err;
        if (!loadDocument(saveDocument(doc), back, err) || !back.features[2].threadFull || !back.features[2].threadOnFace) wrong += " not saved";
        fixed = doc;
        fixed.features[2].threadFull = false;
        fixed.features[2].distance = length;
        const BuildResult a = build(back), b = build(fixed);
        if (!problems(a).empty() || !is(volume(a), volume(b), 0.05) || volume(a) > PI * 16 * length * 0.95) wrong += " " + std::to_string(length) + ": " + std::to_string(volume(a)) + " mm3, want " + std::to_string(volume(b)) + problems(a);
    }
    // its end is a face of its own, that can be clicked and sketched on
    const BuildResult r = buildModelBefore(doc, -1);
    std::set<int> ends;
    auto sliver = [&](size_t k) { return Vector3Length(Vector3CrossProduct(Vector3Subtract(r.tris[k].b, r.tris[k].a), Vector3Subtract(r.tris[k].c, r.tris[k].a))) < 1e-3f; };  // (its direction says nothing)
    for (size_t k = 0; k < r.tris.size() && k < r.triFace.size(); k++) if (r.tris[k].normal.y < -0.9999f && !sliver(k)) ends.insert(r.triFace[k]);
    bool alone = ends.size() == 1;
    for (size_t k = 0; k < r.tris.size() && alone; k++) alone = !ends.count(r.triFace[k]) || sliver(k) || r.tris[k].normal.y < -0.9999f;
    if (!alone) wrong += " the end of the screw is not a face of its own";
    // on a tube: it stays open
    Document tube = doc;
    tube.features[1].shell = true; tube.features[1].wall = 2; tube.features[1].shellOpenStart = tube.features[1].shellOpenEnd = true;
    const double open = volume(build(tube)), solidRod = volume(r);
    if (std::fabs(solidRod - open - PI * 4 * 63) > 3) wrong += " a tube gets " + std::to_string(open) + " mm3, the rod " + std::to_string(solidRod);
    // no rod: it says so
    Document gone = doc;
    gone.features[0].shapes[0].diameter = 8;
    gone.features[2].holeFlip = false;
    if (problems(build(gone)).empty()) wrong += " no complaint without a round face";
    // in a hole of 6.75 mm: M8, cut outwards from the hole
    Document plate;
    block(plate, {-30, -20}, 60, 40, 16);
    plate.features[0].shapes[0].id = 1;
    Feature hole = base;
    hole.id = plate.nextId++; hole.shapes[0].diameter = 6.75f;
    plate.features.push_back(hole);
    Feature drill = rod;
    drill.id = plate.nextId++; drill.sketchId = hole.id; drill.cut = true; drill.distance = 16;
    plate.features.push_back(drill);
    const double plain = volume(build(plate));
    Feature nut = t;
    nut.id = plate.nextId++; nut.sketchId = hole.id; nut.threadInside = nut.cut = true; nut.body = 1;
    plate.features.push_back(nut);
    const BuildResult n = build(plate);
    const double cut = plain - volume(n), most = PI * (4.2 * 4.2 - 3.375 * 3.375) * 16;
    if (!problems(n).empty() || cut < most * 0.3 || cut > most * 0.8) wrong += " hole: " + std::to_string(cut) + " mm3 cut of at most " + std::to_string(most) + problems(n);
    report(wrong.empty(), "thread-on-face", wrong.empty() ? "a rod and a hole, over the whole length, also when it is changed" : "wrong:" + wrong);
}

int checkTools() {
    s_failures = 0;
    upright();
    meeting();
    units();
    holes();
    threads();
    threadsOnFaces();
    moves();
    centred();
    dialogs();
    return s_failures;
}
