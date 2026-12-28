// Self-checks for working on single lines in a sketch: take out, loosen, break, mirror, move and copy.

#include "Check.h"
#include "Geometry.h"
#include "Modeler.h"
#include "SketchAuto.h"
#include "SketchEdit.h"
#include "SketchFollow.h"
#include "SketchLines.h"
#include "SketchSnap.h"
#include "SketchSolver.h"
#include "raymath.h"

#include <cmath>
#include <cstdio>

namespace {
const Shape* shapeOf(const Feature& sk, int id) {
    for (const Shape& s : sk.shapes)
        if (s.id == id) return &s;
    return nullptr;
}
bool near2(Vector2 a, Vector2 b, float tol = 1e-2f) { return Vector2Distance(a, b) < tol; }
int count(const Feature& sk, RuleType t) {
    int n = 0;
    for (const SketchRule& r : sk.rules) n += r.type == t;
    return n;
}
bool allHold(const Feature& sk) {
    for (const SketchRule& r : sk.rules)
        if (!r.driven && !ruleHolds(sk, r)) return false;
    return true;
}
SketchRule rule(RuleType t, std::vector<SketchRef> refs, float v = 0) {
    SketchRule r;
    r.type = t;
    r.refs = std::move(refs);
    r.value = v;
    return r;
}
Feature withRect() {  // 40 x 20, both typed
    Feature sk;
    sk.type = FeatureType::Sketch;
    sk.plane = topPlane();
    Shape s;
    s.id = 1;
    s.type = ShapeType::Rect;
    s.pos = {0, 0};
    s.w = 40;
    s.h = 20;
    sk.shapes = {s};
    sk.nextShapeId = 2;
    addSketchRule(sk, rule(RuleType::Distance, {{1, RefKind::Line, 0}}, 40));
    addSketchRule(sk, rule(RuleType::Distance, {{1, RefKind::Line, 1}}, 20));
    return sk;
}
}  // namespace

int checkSketchLines() {
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    {
        Feature f = withRect();
        want(loosen(f, 1) && shapeOf(f, 1)->type == ShapeType::Polyline, "a rectangle becomes lines");
        want(count(f, RuleType::Horizontal) == 2 && count(f, RuleType::Vertical) == 2 && count(f, RuleType::Distance) == 2, "its sides stay flat and upright, its sizes stay");
        want(allHold(f), "all of that is true");
    }
    {
        Feature f = withRect();
        takeOut(f, 1, {2}, false);
        const Shape* s = shapeOf(f, 1);
        want(s && !s->closed && segmentCount(*s) == 3, "one side gone, three left");
        want(count(f, RuleType::Horizontal) == 1 && count(f, RuleType::Vertical) == 2 && allHold(f), "the three left stay flat and upright");
        takeOut(f, 1, {0, 1, 2}, false);
        want(f.shapes.empty() && f.rules.empty(), "all of them gone, and their constraints too");
    }
    {
        Feature f = withRect();
        const std::vector<int> made = takeOut(f, 1, {0}, true);
        want(made.size() == 1 && f.shapes.size() == 2 && count(f, RuleType::Coincident) >= 2, "a side on its own is still joined at both ends");
    }
    {
        Feature f = withRect();
        want(breakLine(f, 1, 0, {15, 0.4f}).empty() && segmentCount(*shapeOf(f, 1)) == 5, "a side broken in two");
        bool there = false;
        for (Vector2 p : shapeOf(f, 1)->pts) there = there || near2(p, {15, 0});
        want(there && allHold(f), "right on the line");
        want(!breakLine(f, 1, 0, {0, 0}).empty(), "not in a corner");
    }
    {
        Feature f = withRect();
        f.rules.clear();
        std::string err;
        const std::vector<int> made = mirrorTied(f, {{1, {}}}, {0, RefKind::AxisY, 0}, err);
        want(err.empty() && made.size() == 1 && allHold(f), "mirrored");
        solveSketchRules(f, {{{1, RefKind::Point, 2}, {60, 20}}, {{1, RefKind::Point, 0}, {0, 0}, true}});
        const Shape *a = shapeOf(f, 1), *b = made.empty() ? nullptr : shapeOf(f, made[0]);
        want(a && b && a->w > 50 && std::fabs(a->w - std::fabs(b->w)) < 0.05f, "pull one, and the mirrored one follows");
    }
    {
        // A bearing block: a plate, a round boss above it, and a tangent from the plate up to the boss on either side
        Feature f = withRect();
        f.rules.clear();
        Shape& plate = f.shapes[0];
        plate.pos = {-55, 0}; plate.w = 110; plate.h = 14;
        Shape boss, side;
        boss.id = 2; boss.type = ShapeType::Circle; boss.pos = {0, 44}; boss.diameter = 60;
        side.id = 3; side.type = ShapeType::Polyline; side.pts = {{-40, 14}, {-28.8f, 52.4f}};
        f.shapes.push_back(boss); f.shapes.push_back(side);
        f.nextShapeId = 4;
        want(addSketchRule(f, rule(RuleType::PointOnLine, {{3, RefKind::Point, 0}, {1, RefKind::Line, 2}})) == RuleFit::Good, "foot on the plate");
        want(addSketchRule(f, rule(RuleType::PointOnCircle, {{3, RefKind::Point, 1}, {2, RefKind::Circle, 0}})) == RuleFit::Good, "end on the boss");
        want(addSketchRule(f, rule(RuleType::Tangent, {{3, RefKind::Line, 0}, {2, RefKind::Circle, 0}})) == RuleFit::Good, "tangent");
        std::string err;
        const std::vector<int> made = mirrorTied(f, {{3, {}}}, {0, RefKind::AxisY, 0}, err);
        want(made.size() == 1 && count(f, RuleType::PointOnCircle) == 2 && allHold(f), "the mirrored tangent ends on the boss too");
        auto between = [&] {
            float a = 0;
            for (const SketchRegion& r : sketchRegions(f)) a = std::max(a, std::fabs(signedArea(r.shape.pts)));
            return a;
        };
        want(between() > 300, "the area between two tangents, the boss and the plate is closed");
        SketchRule high = rule(RuleType::Distance, {{2, RefKind::Point, 0}, {0, RefKind::Origin, 0}});
        placeDimension(f, high, {-60, 25});
        want(high.type == RuleType::VDistance, "a dimension between points right above each other is upright");
        high.value = 45;
        want(addSketchRule(f, high) == RuleFit::Good && std::fabs(shapeOf(f, 2)->pos.x) < 1e-3f, "higher boss: it stays in the middle");
        SketchRule wide = rule(RuleType::Distance, {{3, RefKind::Point, 0}, {made.empty() ? 0 : made[0], RefKind::Point, 0}});
        placeDimension(f, wide, {0, 30});
        wide.value = 83;
        want(addSketchRule(f, wide) == RuleFit::Good && std::fabs(shapeOf(f, 2)->pos.x) < 1e-3f && allHold(f), "wider foot: the boss stays in the middle");
        want(between() > 300, "still closed");
        for (float d : {70.0f, 52.0f}) {  // the end is off the circle for a moment: it has to be put right in one go
            f.shapes[1].diameter = d;
            solveSketchRules(f);
            const Vector2 one = shapeOf(f, 3)->pts[1];
            solveSketchRules(f);
            want(Vector2Distance(one, shapeOf(f, 3)->pts[1]) < 1e-3f && allHold(f), "another size of the boss: solved again, nothing moves");
        }
    }
    {
        Feature f = withRect();
        Shape c = *shapeOf(f, 1);
        translateShape(c, {100, 0});
        const std::vector<int> made = addCopies(f, {c}, f.rules);
        want(made.size() == 1 && count(f, RuleType::Distance) == 4 && allHold(f), "a copy keeps its dimensions");
    }
    {
        Feature f = withRect();
        addSketchRule(f, rule(RuleType::Coincident, {{1, RefKind::Point, 0}, {0, RefKind::Origin, 0}}));
        const size_t before = f.rules.size();
        std::string err;
        Shape c = scaleShape(*shapeOf(f, 1), {0, 0}, 2, err);
        translateShape(c, {10, 0});
        want(replaceMoved(f, {c}, 2) == (int)before - 2 && count(f, RuleType::Distance) == 2 && allHold(f), "moved and twice as big: dimensions follow, what held it at the origin goes");
    }
    std::printf("%s %-24s%s\n", bad.empty() ? "ok  " : "FAIL", "sketch-lines", bad.empty() ? " single sides, break, mirror, copies, move and scale" : "");
    for (const std::string& b : bad) std::printf("       - %s\n", b.c_str());
    return bad.empty() ? 0 : 1;
}

int checkSketchAuto() {
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    auto line = [](int id, std::vector<Vector2> pts, bool closed) {
        Shape s;
        s.id = id;
        s.pts = std::move(pts);
        s.closed = closed;
        return s;
    };
    auto circle = [](int id, Vector2 c, float d) {
        Shape s;
        s.id = id;
        s.type = ShapeType::Circle;
        s.pos = c;
        s.diameter = d;
        return s;
    };
    auto sketch = [](std::vector<Shape> shapes) {
        Feature f;
        f.type = FeatureType::Sketch;
        f.plane = topPlane();
        f.shapes = std::move(shapes);
        f.nextShapeId = 100;
        return f;
    };
    {
        Feature f = sketch({line(1, {{10, 0}, {100, 0}, {100, 40}, {10, 40}}, true), circle(2, {30, 20}, 12)});
        addSketchRule(f, rule(RuleType::Horizontal, {{1, RefKind::Line, 0}}));
        want(scaleSketch(f, 0.5f) && near2(shapeOf(f, 1)->pts[2], {50, 20}) && near2(shapeOf(f, 2)->pos, {15, 10}) && shapeOf(f, 2)->diameter == 6 && allHold(f), "all of a sketch half as big");
        addSketchRule(f, rule(RuleType::Diameter, {{2, RefKind::Circle, 0}}, 6));
        want(!canScaleSketch(f), "not when something has a size already");
    }
    {   // an L drawn a little askew, with two equal holes and a rounded corner
        Shape l = line(1, {{3, 5}, {83, 5.4f}, {83, 35}, {43, 35}, {43, 65}, {3, 65}}, true);
        std::string err = filletCorner(l, 3, 6);
        Feature f = sketch({l, circle(2, {13, 15}, 6), circle(3, {13, 55}, 6)});
        const float w = l.pts[1].x - l.pts[0].x;
        const AutoResult got = autoConstrain(f, 5);
        want(err.empty() && got.left == 0 && sketchFreedom(f).dof == 0, "an L with holes can't move at all (" + std::to_string(got.left) + " left)");
        want(allHold(f) && solveSketchRules(f), "everything that was added is true");
        want(count(f, RuleType::Tangent) == 2 && count(f, RuleType::Equal) == 1 && count(f, RuleType::Horizontal) >= 3, "tangent, equal and flat were seen");
        want(std::fabs(shapeOf(f, 1)->pts[1].x - shapeOf(f, 1)->pts[0].x - w) < 0.02f, "and it kept its size");
        want(got.dimensions <= 11, "with few dimensions (" + std::to_string(got.dimensions) + ")");
        const AutoResult again = autoConstrain(f, 5);
        want(!again.constraints && !again.dimensions, "the second time there is nothing to add");
    }
    {   // round the origin: symmetric, no dimension to the origin
        Shape r;
        r.id = 1;
        r.type = ShapeType::Rect;
        r.pos = {-20, -10};
        r.w = 40;
        r.h = 20;
        Feature f = sketch({r, circle(2, {-12, 0}, 5), circle(3, {12, 0}, 5)});
        const AutoResult got = autoConstrain(f, 5);
        want(got.left == 0 && count(f, RuleType::Symmetric) == 1 && got.dimensions == 4, "a plate round the origin gets 4 dimensions, not " + std::to_string(got.dimensions));
        for (SketchRule& q : f.rules)
            if (q.type == RuleType::Distance && q.refs[0].shape == 1 && std::fabs(q.value - 40) < 0.01f) q.value = 60;
        want(solveSketchRules(f) && near2(shapeOf(f, 1)->pos, {-30, -10}), "wider, and still in the middle");
    }
    {   // free things: a slanted line has 4
        Feature f = sketch({line(1, {{0, 0}, {30, 10}}, false)});
        addSketchRule(f, rule(RuleType::Distance, {{1, RefKind::Line, 0}}, Vector2Length({30, 10})));
        const int dof = sketchFreedom(f).dof;
        bool all = dof == 3;
        for (int k = 0; k < dof; k++) {
            std::vector<Shape> to;
            all = all && freeMove(f, k, 4, to) && std::fabs(Vector2Distance(to[0].pts[0], to[0].pts[1]) - Vector2Length({30, 10})) < 0.01f && (!near2(to[0].pts[0], {0, 0}) || !near2(to[0].pts[1], {30, 10}));
        }
        std::vector<Shape> none;
        want(all && !freeMove(f, dof, 4, none), "every free way moves it, and keeps its length");
    }
    {   // to the edge of a circle
        Feature f = sketch({circle(1, {0, 0}, 10), circle(2, {30, 0}, 6)});
        addSketchRule(f, rule(RuleType::Fix, {{1, RefKind::Point, 0}}));
        addSketchRule(f, rule(RuleType::Diameter, {{1, RefKind::Circle, 0}}, 10));
        addSketchRule(f, rule(RuleType::Diameter, {{2, RefKind::Circle, 0}}, 6));
        SketchRule gap = rule(RuleType::Distance, {{1, RefKind::Circle, 0}, {2, RefKind::Circle, 0}});
        gap.rim[0] = gap.rim[1] = -1;
        want(std::fabs(ruleShown(f, gap) - 22) < 1e-3f, "from edge to edge it is 22");
        gap.value = 10;
        want(addSketchRule(f, gap) == RuleFit::Good && std::fabs(shapeOf(f, 2)->pos.x - 18) < 0.01f, "10 between them");
        const DimensionPicture pic = pictureOf(f, f.rules.back(), 5);
        want(pic.ok && std::fabs(Vector2Distance(pic.a, pic.b) - 10) < 0.01f, "and it is drawn from edge to edge");
        f.rules.back().rim[0] = f.rules.back().rim[1] = 1;
        f.rules.back().value = 40;
        want(solveSketchRules(f) && std::fabs(Vector2Distance(shapeOf(f, 1)->pos, shapeOf(f, 2)->pos) - 32) < 0.01f, "40 over both");
    }
    {   // the diameter round an axis
        Feature f = sketch({line(1, {{12, 0}, {12, 30}}, false)});
        SketchRule r = rule(RuleType::Distance, {{1, RefKind::Point, 0}, {0, RefKind::AxisY, 0}});
        placeDimension(f, r, {-5, -8});
        r.value = ruleShown(f, r);
        want(r.across && std::fabs(r.value - 24) < 1e-3f, "placed across the axis it is a diameter");
        r.value = 30;
        want(addSketchRule(f, r) == RuleFit::Good && std::fabs(shapeOf(f, 1)->pts[0].x - 15) < 0.01f, "30 across is 15 from the axis");
        placeDimension(f, r, {6, -8});
        want(!r.across, "on this side it is the distance");
    }
    {   // offset: lines, arcs and corners, and what follows
        auto put = [&](Feature& f, int from, float by) {
            Shape s;
            SketchRule r;
            if (!makeOffset(f, planOffset(f, from), by, s, r)) return -1;
            s.id = f.nextShapeId++;
            f.shapes.push_back(s);
            for (SketchRef& q : r.refs) if (q.shape == -1) q.shape = s.id;
            return addSketchRule(f, r) == RuleFit::Good ? s.id : -1;
        };
        Feature f = withRect();
        int id = put(f, 1, -5);  // (it runs left round, so the right is outside)
        want(id > 0 && near2(shapeOf(f, id)->pts[0], {-5, -5}) && near2(shapeOf(f, id)->pts[2], {45, 25}), "5 mm outside a rectangle, with sharp corners");
        for (SketchRule& q : f.rules)
            if (q.type == RuleType::Distance && q.value == 40) q.value = 60;
        want(solveSketchRules(f) && allHold(f) && std::fabs(shapeOf(f, id)->pts[2].x - shapeOf(f, id)->pts[0].x - 70) < 0.01f, "wider, and it is still 5 mm outside");
        want(sketchFreedom(f).dof == 2, "with nothing more to hold it (" + std::to_string(sketchFreedom(f).dof) + ")");
        for (SketchRule& q : f.rules)
            if (q.type == RuleType::Offset) q.value = 2;
        want(solveSketchRules(f) && std::fabs(shapeOf(f, id)->pts[2].x - shapeOf(f, id)->pts[0].x - 64) < 0.01f, "and 2 when that is typed");
        want(put(f, 1, 30) < 0, "not further in than there is room");
        const DimensionPicture pic = pictureOf(f, f.rules.back(), 5);
        want(pic.ok && std::fabs(Vector2Distance(pic.a, pic.b) - 2) < 0.01f, "its dimension goes from the one to the other");

        Shape l = line(1, {{0, 0}, {40, 0}, {40, 30}}, false);
        filletCorner(l, 1, 8);
        Feature g = sketch({l, line(2, {{10, 50}, {40, 30}}, false), circle(3, {100, 0}, 20)});
        want(planOffset(g, 1).from.size() == 4 && planOffset(g, 2).from.size() == 4 && !planOffset(g, 2).closed, "what is joined comes along");
        id = put(g, 1, 3);
        float r = 0;
        Vector2 c;
        want(id > 0 && refCircle(g, {id, RefKind::Circle, 1}, c, r) && std::fabs(r - 5) < 0.01f && allHold(g), "round the inside of a corner R8 is R5");
        want(put(g, 1, 9) < 0, "9 inside a corner of 8 leaves no arc");
        id = put(g, 3, -4);
        want(id > 0 && std::fabs(shapeOf(g, id)->diameter - 28) < 0.01f, "outside a circle");
        solveSketchRules(g, {{{3, RefKind::Point, 0}, {120, 5}}});
        want(near2(shapeOf(g, id)->pos, shapeOf(g, 3)->pos), "that stays round it");
        want(offsetTo(g, planOffset(g, 1), {20, 6}) > 5.9f && offsetTo(g, planOffset(g, 1), {20, -6}) < -5.9f, "the mouse says which side");
    }
    {  // lines of another sketch, that follow it
        Document d;
        Shape plate;
        plate.id = 1; plate.type = ShapeType::Rect; plate.w = 40; plate.h = 20;
        Shape box = line(2, {{0, 30}, {40, 30}, {40, 60}, {0, 60}}, true);
        Feature a = sketch({plate, box, circle(3, {60, 10}, 12)});
        a.id = 1; a.name = "Sketch 1"; a.plane = topPlane();
        Feature b = sketch({});
        b.id = 2; b.name = "Sketch 2"; b.plane = topPlane();
        b.plane.origin = Vector3Add(b.plane.origin, Vector3Scale(b.plane.n, 25));
        b.nextShapeId = 1;
        std::string why;
        auto take = [&](int shape, int side) {
            Shape s;
            if (!takeFromSketch(a, shape, side, b, s, why)) return -1;
            s.id = b.nextShapeId++;
            b.shapes.push_back(s);
            return s.id;
        };
        const int side = take(1, 1), whole = take(2, -1), ring = take(3, 0);
        want(side > 0 && whole > 0 && ring > 0, "taken over: " + why);
        Shape tail = line(b.nextShapeId++, {{40, 20}, {70, 20}}, false);
        b.shapes.push_back(tail);
        want(addSketchRule(b, rule(RuleType::Coincident, {{tail.id, RefKind::Point, 0}, {side, RefKind::Point, 1}})) == RuleFit::Good, "something drawn onto it");
        d.features = {a, b};
                auto now = [&](const BuildResult& r, int id) { static Feature f; f = sketch(r.sketches.count(2) ? r.sketches.at(2).shapes : std::vector<Shape>{}); return shapeOf(f, id) ? *shapeOf(f, id) : Shape{}; };
        const auto memory = makeBuildMemory();
        BuildResult r = buildModel(d, memory.get());
        want(r.errors[1].empty() && near2(now(r, side).pts.at(0), {40, 0}) && near2(now(r, side).pts.at(1), {40, 20}), "it lies where it was");
        d.features[0].shapes[0].w = 50;
        d.features[0].shapes[2].diameter = 16;
        d.features[0].shapes[1].pts[2] = {45, 70};
        r = buildModel(d, memory.get());
        want(near2(now(r, side).pts.at(0), {50, 0}) && near2(now(r, tail.id).pts.at(0), {50, 20}) && now(r, ring).diameter == 16 && near2(now(r, whole).pts.at(2), {45, 70}), "and follows, with what is drawn onto it");
        loosen(d.features[0], 1);
        rememberPicks(d, r);
        d.features[0].shapes[0].radius = 5;  // its corners go: the side is shorter and has another number
        r = buildModel(d, memory.get());
        want(r.errors[1].empty() && std::fabs(now(r, side).pts.at(0).x - 50) < 1e-3f && std::fabs(Vector2Distance(now(r, side).pts.at(0), now(r, side).pts.at(1)) - 10) < 1e-3f, "found again between round corners");
        Document back;
        std::string error;
        want(loadDocument(saveDocument(d), back, error), "opens: " + error);
        want(back.features[1].shapes[0].link.size() == 1 && back.features[1].shapes[0].link[0].sketch == 1 && builtFrom(back.features[1], back.features[0]), "saved, and it stays after the other in the timeline");
        takeOut(b, whole, {0}, false);
        d.features = {a, b};
        r = buildModel(d);
        want(r.errors[1].empty() && r.sketches.at(2).shapes.size() == 6, "one side taken away: the others follow by themselves");
        d.features[0].shapes.erase(d.features[0].shapes.begin() + 2);
        r = buildModel(d);
        want(!r.errors[1].empty() && now(r, ring).diameter == 12, "gone there: it stays, with a warning");
        Feature up = sketch({});
        up.plane = frontPlane();
        Shape s;
        want(!takeFromSketch(a, 3, 0, up, s, why), "a circle seen from the side is nothing");
        up.plane = topPlane();
        up.plane.n = Vector3RotateByAxisAngle(up.plane.n, up.plane.u, PI / 3);
        up.plane.v = Vector3RotateByAxisAngle(up.plane.v, up.plane.u, PI / 3);
        want(takeFromSketch(a, 3, 0, up, s, why) && s.type == ShapeType::Ellipse && std::fabs(s.w - 12) < 1e-3f && std::fabs(s.h - 6) < 1e-3f && std::fabs(std::sin(s.rotation * DEG2RAD)) < 1e-3f, "from an angle it is an ellipse");
    }
    std::printf("%s %-24s%s\n", bad.empty() ? "ok  " : "FAIL", "sketch-auto", bad.empty() ? " scale to the first size, constrain the rest, what can move, edges and diameters, offset, lines of another sketch" : "");
    for (const std::string& b : bad) std::printf("       - %s\n", b.c_str());
    return bad.empty() ? 0 : 1;
}
