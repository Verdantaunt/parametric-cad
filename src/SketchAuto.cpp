#include "SketchAuto.h"
#include "SketchSnap.h"
#include "SketchSolver.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <set>

bool canScaleSketch(const Feature& sk) {
    if (!sk.dims.empty() || !sk.canvasData.empty()) return false;
    for (const Shape& s : sk.shapes) {
        if (!s.link.empty() || !s.exprs.empty()) return false;
        if (s.type == ShapeType::Offset || s.type == ShapeType::Gear || s.type == ShapeType::Text) return false;  // sizes somebody typed
        for (const SketchConstraint& c : s.cons)
            if (c.type == ConstraintType::Length) return false;
    }
    for (const SketchRule& r : sk.rules)
        if (!r.driven && (r.type == RuleType::Fix || (ruleHasValue(r.type) && r.type != RuleType::Angle))) return false;
    return true;
}

bool scaleSketch(Feature& sk, float k) {
    if (!canScaleSketch(sk) || k < 1e-4f || k > 1e4f) return false;
    std::vector<Shape> all;
    std::string error;
    for (const Shape& s : sk.shapes) {
        all.push_back(scaleShape(s, {0, 0}, k, error));
        if (!error.empty()) return false;
    }
    sk.shapes = all;
    for (SketchRule& r : sk.rules) r.labelOffset = Vector2Scale(r.labelOffset, k);
    measureDriven(sk);
    return true;
}

namespace {
struct Lines {
    SketchRef ref;
    Vector2   a, b, u;
    float     len;
};
SketchRule rule(RuleType t, std::vector<SketchRef> refs) {
    SketchRule r;
    r.type = t;
    r.refs = std::move(refs);
    return r;
}
float cross(Vector2 a, Vector2 b) { return a.x * b.y - a.y * b.x; }
}  // namespace

AutoResult autoConstrain(Feature& sk, float away) {
    AutoResult out;
    std::vector<Lines> lines;
    std::vector<SketchEntity> circles, points;
    std::set<int> held;  // on the part: nothing to add there
    for (const Shape& s : sk.shapes)
        if (!s.link.empty()) held.insert(s.id);
    Vector2 lo{1e9f, 1e9f}, hi{-1e9f, -1e9f};
    auto grow = [&](Vector2 p) { lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)}; };
    for (const SketchEntity& e : sketchEntities(sk)) {
        if (e.ref.kind == RefKind::Point) { points.push_back(e); grow(e.a); }
        else if (e.ref.kind == RefKind::Circle) circles.push_back(e);
        else if (float l = Vector2Distance(e.a, e.b); l > 1e-4f) lines.push_back({e.ref, e.a, e.b, Vector2Scale(Vector2Subtract(e.b, e.a), 1 / l), l});
    }
    if (points.empty()) return out;
    const float size = std::max(Vector2Distance(lo, hi), 1e-3f), near = size * 2e-3f, exact = std::min(1e-3f, near);
    const SketchRef origin{0, RefKind::Origin, 0}, axisX{0, RefKind::AxisX, 0}, axisY{0, RefKind::AxisY, 0};
    std::vector<SketchRule> offers;
    auto offer = [&](SketchRule r, float within) {
        orientRule(sk, r);
        if (ruleError(sk, r) <= within) offers.push_back(r);
    };
    const bool few = points.size() <= 150;

    // ---- what is so already, or was clearly meant to be ----
    for (size_t i = 0; i < points.size(); i++) {
        const SketchEntity& p = points[i];
        if (Vector2Length(p.a) < near) offers.push_back(rule(RuleType::Coincident, {p.ref, origin}));
        for (size_t j = i + 1; few && j < points.size(); j++)
            if (points[j].ref.shape != p.ref.shape && Vector2Distance(p.a, points[j].a) < near) offers.push_back(rule(RuleType::Coincident, {p.ref, points[j].ref}));
    }
    const float slant = std::sin(1.0f * DEG2RAD);
    auto flat = [&](const Lines& l) { return std::fabs(l.u.y) < slant; };
    auto upright = [&](const Lines& l) { return std::fabs(l.u.x) < slant; };
    for (const Lines& l : lines) {
        if (flat(l)) offers.push_back(rule(RuleType::Horizontal, {l.ref}));
        if (upright(l)) offers.push_back(rule(RuleType::Vertical, {l.ref}));
    }
    for (const SketchEntity& c : circles) {
        for (const Lines& l : lines)
            if (std::min(std::fabs(Vector2Distance(l.a, c.a) - c.r), std::fabs(Vector2Distance(l.b, c.a) - c.r)) < near) offer(rule(RuleType::Tangent, {l.ref, c.ref}), std::min(near, c.r * 0.02f));
        for (const SketchEntity& o : circles) {
            if (&o <= &c) continue;
            if (Vector2Distance(o.a, c.a) < near) offers.push_back(rule(RuleType::Concentric, {o.ref, c.ref}));
            if (std::fabs(o.r - c.r) < exact) offers.push_back(rule(RuleType::Equal, {o.ref, c.ref}));
        }
    }
    if (few && lines.size() <= 80)
        for (const SketchEntity& p : points)
            for (const Lines& l : lines) {
                if (p.ref.shape == l.ref.shape || std::min(Vector2Distance(p.a, l.a), Vector2Distance(p.a, l.b)) < near) continue;
                const float t = Vector2DotProduct(Vector2Subtract(p.a, l.a), l.u);
                if (Vector2Distance(p.a, Vector2Lerp(l.a, l.b, 0.5f)) < exact) offers.push_back(rule(RuleType::Midpoint, {p.ref, l.ref}));
                else if (t > 0 && t < l.len && std::fabs(cross(l.u, Vector2Subtract(p.a, l.a))) < exact) offers.push_back(rule(RuleType::PointOnLine, {p.ref, l.ref}));
            }
    // the same on both sides of an axis
    if (few)
        for (const SketchRef& axis : {axisY, axisX}) {
            const bool x = axis.kind == RefKind::AxisY;
            for (const SketchEntity& p : points)
                for (const SketchEntity& q : points)
                    if ((x ? p.a.x : p.a.y) > near && std::fabs(x ? p.a.x + q.a.x : p.a.y + q.a.y) < exact && std::fabs(x ? p.a.y - q.a.y : p.a.x - q.a.x) < exact)
                        offers.push_back(rule(RuleType::Symmetric, {p.ref, q.ref, axis}));
        }
    if (lines.size() <= 80)
        for (int square : {1, 0})
            for (size_t i = 0; i < lines.size(); i++)
                for (size_t j = i + 1; j < lines.size(); j++) {
                    const Lines &a = lines[i], &b = lines[j];
                    if (flat(a) || flat(b) || upright(a) || upright(b)) continue;
                    if (std::fabs(square ? Vector2DotProduct(a.u, b.u) : cross(a.u, b.u)) < slant / 2) offers.push_back(rule(square ? RuleType::Perpendicular : RuleType::Parallel, {a.ref, b.ref}));
                }

    // ---- sizes ----
    std::vector<size_t> sized;  // which offers are dimensions
    auto dimension = [&](SketchRule r, Vector2 label = {0, 0}) {
        orientRule(sk, r);
        r.value = std::round(ruleShown(sk, r) * 100) / 100;
        if (r.value < 0.01f) return;
        r.labelOffset = label;
        sized.push_back(offers.size());
        offers.push_back(r);
    };
    for (const SketchEntity& c : circles) {
        const Shape* s = nullptr;
        for (const Shape& o : sk.shapes)
            if (o.id == c.ref.shape) s = &o;
        if (s && s->type != ShapeType::Gear) dimension(rule(s->type == ShapeType::Polyline ? RuleType::Radius : RuleType::Diameter, {c.ref}));
    }
    for (const Shape& s : sk.shapes) {
        if (s.type == ShapeType::Polygon) {
            dimension(rule(RuleType::Diameter, {{s.id, RefKind::Circle, 0}}));
            dimension(rule(RuleType::Angle, {{0, RefKind::AxisX, 0}, {s.id, RefKind::Line, 0}}));
        }
        if (s.type == ShapeType::Ellipse) {
            dimension(rule(RuleType::Distance, {{s.id, RefKind::Line, 0}}));
            dimension(rule(RuleType::Distance, {{s.id, RefKind::Line, 1}}));
            offer(rule(RuleType::Horizontal, {{s.id, RefKind::Line, 0}}), s.w * slant);
            dimension(rule(RuleType::Angle, {{0, RefKind::AxisX, 0}, {s.id, RefKind::Line, 0}}));
        }
    }
    std::stable_sort(lines.begin(), lines.end(), [](const Lines& a, const Lines& b) { return a.len > b.len + 1e-3f; });
    // rounded corners: from side to side, not the piece of the side that is left between them
    auto bent = [&](const Lines& l) {
        for (const SketchEntity& c : circles)
            if (c.ref.shape == l.ref.shape && std::min(std::fabs(Vector2Distance(l.a, c.a) - c.r), std::fabs(Vector2Distance(l.b, c.a) - c.r)) < near) return true;
        return false;
    };
    if (lines.size() <= 80) {
        std::vector<std::pair<float, SketchRule>> across;
        for (size_t i = 0; i < lines.size(); i++)
            for (size_t j = i + 1; j < lines.size(); j++)
                if (lines[i].ref.shape == lines[j].ref.shape && std::fabs(cross(lines[i].u, lines[j].u)) < 1e-3f && bent(lines[i]) && bent(lines[j]))
                    if (const float d = std::fabs(cross(lines[i].u, Vector2Subtract(lines[j].a, lines[i].a))); d > near) across.push_back({d, rule(RuleType::Distance, {lines[i].ref, lines[j].ref})});
        std::stable_sort(across.begin(), across.end(), [](const auto& a, const auto& b) { return a.first > b.first + 1e-3f; });
        for (auto& [d, r] : across) {
            // the number outside the shape
            const DimensionPicture pic = pictureOf(sk, r, away);
            const bool up = std::fabs(pic.b.x - pic.a.x) > std::fabs(pic.b.y - pic.a.y);
            dimension(r, up ? Vector2{0, lo.y - away - pic.anchor.y} : Vector2{lo.x - away - pic.anchor.x, 0});
        }
    }
    for (const Lines& l : lines) dimension(rule(RuleType::Distance, {l.ref}));
    // slanted lines: the angle to one it meets
    if (lines.size() <= 80)
        for (const Lines& l : lines)
            for (const Lines& o : lines)
                if (&o != &l && !(flat(l) || upright(l)) && std::fabs(cross(l.u, o.u)) > slant &&
                    std::min({Vector2Distance(l.a, o.a), Vector2Distance(l.a, o.b), Vector2Distance(l.b, o.a), Vector2Distance(l.b, o.b)}) < near) {
                    SketchRule r = rule(RuleType::Angle, {o.ref, l.ref});
                    // the corner between them, not the angle beside it
                    const bool tail = std::min(Vector2Distance(l.a, o.a), Vector2Distance(l.b, o.b)) < near;
                    r.flag = tail ? 1 : 2;
                    dimension(r);
                }

    // ---- places: everything from the lower left corner, and that from the origin ----
    std::set<int> smooth;
    for (const Shape& s : sk.shapes)
        if (s.spline) smooth.insert(s.id);
    const SketchEntity* corner = nullptr;
    for (const SketchEntity& p : points)
        if (!smooth.count(p.ref.shape) && std::any_of(lines.begin(), lines.end(), [&](const Lines& l) { return Vector2Distance(l.a, p.a) < 1e-4f || Vector2Distance(l.b, p.a) < 1e-4f; }))
            if (!corner || p.a.x + p.a.y < corner->a.x + corner->a.y - 1e-3f) corner = &p;
    std::vector<const SketchEntity*> places;
    for (const SketchEntity& p : points)
        if (!smooth.count(p.ref.shape) && &p != corner) places.push_back(&p);
    // middles of round things first: that is what a hole is placed by
    std::stable_partition(places.begin(), places.end(), [&](const SketchEntity* p) {
        return std::any_of(circles.begin(), circles.end(), [&](const SketchEntity& c) { return Vector2Distance(c.a, p->a) < 1e-4f; });
    });
    auto place = [&](const SketchEntity& p, const SketchRef& from, Vector2 at) {
        const Vector2 d = Vector2Subtract(p.a, at), mid = Vector2Scale(Vector2Add(p.a, at), 0.5f);
        for (bool x : {true, false}) {
            if (std::fabs(x ? d.x : d.y) < near) offers.push_back(rule(x ? RuleType::Vertical : RuleType::Horizontal, {p.ref, from}));
            else dimension(rule(x ? RuleType::HDistance : RuleType::VDistance, {from, p.ref}), x ? Vector2{0, lo.y - away - mid.y} : Vector2{lo.x - away - mid.x, 0});
        }
    };
    // what is level with something else already
    if (few)
        for (const SketchEntity* p : places) {
            if (std::fabs(p->a.x) < exact) offers.push_back(rule(RuleType::Vertical, {p->ref, origin}));
            if (std::fabs(p->a.y) < exact) offers.push_back(rule(RuleType::Horizontal, {p->ref, origin}));
        }
    if (corner && few)
        for (size_t i = 0; i < places.size(); i++)
            for (size_t j = 0; j < i; j++) {
                if (std::fabs(places[i]->a.x - places[j]->a.x) < exact) offers.push_back(rule(RuleType::Vertical, {places[i]->ref, places[j]->ref}));
                if (std::fabs(places[i]->a.y - places[j]->a.y) < exact) offers.push_back(rule(RuleType::Horizontal, {places[i]->ref, places[j]->ref}));
            }
    if (corner)
        for (const SketchEntity* p : places) place(*p, corner->ref, corner->a);
    if (corner) place(*corner, origin, {0, 0});
    for (const SketchEntity* p : places) place(*p, origin, {0, 0});

    const std::vector<char> use = rulesThatHelp(sk, offers, out.left);
    // dimensions on the same side: each a step further out, the shortest nearest
    std::vector<size_t> below, beside;
    for (size_t i : sized)
        if (use[i] && (offers[i].labelOffset.x != 0 || offers[i].labelOffset.y != 0)) (offers[i].labelOffset.x == 0 ? below : beside).push_back(i);
    for (std::vector<size_t>* side : {&below, &beside}) {
        std::stable_sort(side->begin(), side->end(), [&](size_t a, size_t b) { return offers[a].value < offers[b].value; });
        for (size_t k = 0; k < side->size(); k++) (side == &below ? offers[(*side)[k]].labelOffset.y : offers[(*side)[k]].labelOffset.x) -= (float)k * away * 0.9f;
    }
    Feature test = sk;
    for (size_t i = 0; i < offers.size(); i++)
        if (use[i]) test.rules.push_back(offers[i]);
    auto count = [&](const SketchRule& r) { (ruleHasValue(r.type) ? out.dimensions : out.constraints)++; };
    if (solveSketchRules(test)) {
        for (size_t i = 0; i < offers.size(); i++)
            if (use[i]) count(offers[i]);
        sk = std::move(test);
        return out;
    }
    for (size_t i = 0; i < offers.size(); i++)  // together they don't go: those that do, one by one
        if (use[i] && addSketchRule(sk, offers[i]) == RuleFit::Good) count(offers[i]);
    if (const SketchFreedom f = sketchFreedom(sk); f.valid) out.left = f.dof;
    return out;
}
