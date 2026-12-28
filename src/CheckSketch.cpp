// Self-checks for working on single lines in a sketch: take out, loosen, break, mirror, move and copy.

#include "Check.h"
#include "Geometry.h"
#include "SketchEdit.h"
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
