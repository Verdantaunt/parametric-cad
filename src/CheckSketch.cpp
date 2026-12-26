// Self-checks for working on single lines in a sketch: take out, loosen, break, mirror, move and copy.

#include "Check.h"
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
