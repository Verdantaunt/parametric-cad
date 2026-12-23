// Checks for holes placed from edges, drill points, moves around a pivot, copies of several bodies and shapes that
// grow from their middle. The answers are worked out by hand.
#include "Check.h"
#include "Modeler.h"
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
    return at == r.holeAt.end() ? Vector3{1e9f, 0, 0} : doc.find(h->sketchId)->plane.to3D(at->second);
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

}  // namespace

int checkTools() {
    s_failures = 0;
    holes();
    moves();
    centred();
    dialogs();
    return s_failures;
}
