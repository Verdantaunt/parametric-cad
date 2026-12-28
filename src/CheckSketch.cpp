// Self-checks for working on single lines in a sketch: take out, loosen, break, mirror, move and copy.

#include "Check.h"
#include "SketchAuto.h"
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
    std::printf("%s %-24s%s\n", bad.empty() ? "ok  " : "FAIL", "sketch-auto", bad.empty() ? " scale to the first size, constrain the rest, what can move, edges and diameters, offset" : "");
    for (const std::string& b : bad) std::printf("       - %s\n", b.c_str());
    return bad.empty() ? 0 : 1;
}
