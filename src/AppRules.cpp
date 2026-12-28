// Sketch rules (constraints) and driving dimensions between shapes: the tools that make them, their marks in
// the sketch, the list in the panel, and dragging that follows them. The maths is in SketchSolver.cpp.

#include "App.h"
#include "Parameters.h"
#include "SketchAuto.h"
#include "raymath.h"

#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>

using namespace ui;

namespace {

std::string num(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

bool pointLike(const SketchRef& r) { return r.kind == RefKind::Point || r.kind == RefKind::Origin; }
bool lineLike(const SketchRef& r) { return r.kind == RefKind::Line || r.kind == RefKind::AxisX || r.kind == RefKind::AxisY; }
bool circleLike(const SketchRef& r) { return r.kind == RefKind::Circle; }
bool ruleIsRound(RuleType t) { return t == RuleType::Diameter || t == RuleType::Radius; }

// A shape's own line rules (Shape::cons) are shown and picked among the others under numbers from here up:
// kOwn + place of the shape in the sketch * 1000 + place in its list.
const int kOwn = 1000000;

bool ownRule(const Feature& sk, int index, int& shape, int& con) {
    if (index < kOwn) return false;
    shape = (index - kOwn) / 1000;
    con = (index - kOwn) % 1000;
    return shape < (int)sk.shapes.size() && con < (int)sk.shapes[shape].cons.size();
}

// ...and the same thing written as a sketch rule, for drawing it.
bool asRule(const Shape& s, const SketchConstraint& c, SketchRule& r) {
    int n = segmentCount(s);
    if (c.seg < 0 || c.seg >= n) return false;
    r = SketchRule{};
    r.value = c.value;
    SketchRef me{s.id, RefKind::Line, c.seg}, before{s.id, RefKind::Line, c.seg > 0 ? c.seg - 1 : n - 1}, other{s.id, RefKind::Line, c.seg2};
    auto bent = [&](SketchRef& f) { if (f.index < (int)s.bulges.size() && std::fabs(s.bulges[f.index]) > 1e-5f) f.kind = RefKind::Circle; };
    switch (c.type) {
    case ConstraintType::Length: r.type = RuleType::Distance; r.refs = {me}; break;
    case ConstraintType::Horizontal: r.type = RuleType::Horizontal; r.refs = {me}; break;
    case ConstraintType::Vertical: r.type = RuleType::Vertical; r.refs = {me}; break;
    case ConstraintType::Perpendicular: r.type = RuleType::Perpendicular; r.refs = {before, me}; break;
    case ConstraintType::Equal: r.type = RuleType::Equal; r.refs = {me, other}; break;
    case ConstraintType::Parallel: r.type = RuleType::Parallel; r.refs = {me, other}; break;
    case ConstraintType::Tangent: r.type = RuleType::Tangent; bent(before); bent(me); r.refs = {before, me}; break;
    case ConstraintType::Angle: r.type = RuleType::Angle; r.flag = 2; r.refs = {before, me}; break;  // the inside corner
    }
    if (c.type == ConstraintType::Angle) {
        Feature f;
        f.shapes = {s};
        orientRule(f, r);
    }
    return true;
}

}  // namespace

const ConstraintInfo& constraintInfo(int kind) {
    static const ConstraintInfo all[RkCount] = {
        {140, Icon::Dimension, "Dimension", "", "Dimension  (D)", false},
        {141, Icon::Coincident, "Coincident", "Coincident constraint\nPuts a point on another point, on a line or on a circle,\nand keeps it there.\nClick the point, then what it should sit on.", "Coincident", false},
        {142, Icon::Tangent, "Tangent", "Tangent constraint\nMakes a circle or arc just touch a line or another circle,\nso that one flows into the other without a corner.\nClick the one, then the other.", "Tangent", false},
        {143, Icon::Parallel, "Parallel", "Parallel constraint\nTwo lines point the same way and never meet.\nClick one line, then the other. An axis works too.", "Parallel", false},
        {144, Icon::Perpendicular, "Perpendicular", "Perpendicular constraint\nTwo lines stand at 90\xC2\xB0 to each other.\nClick one line, then the other. An axis works too.", "Perpendicular", false},
        {145, Icon::HorizVert, "Horizontal / vertical", "Horizontal / vertical constraint\nLays a line flat or stands it upright, whichever it is\nclosest to. Or lines two points up with each other.\nClick a line, or two points.", "Horizontal / vertical", false},
        {146, Icon::Equal, "Equal", "Equal constraint\nTwo lines get the same length, or two circles or arcs\nthe same size. Change one, and the other follows.\nClick the one, then the other.", "Equal", false},
        {147, Icon::Concentric, "Concentric", "Concentric constraint\nTwo circles or arcs share the same centre.\nClick the one, then the other.", "Concentric", false},
        {148, Icon::Midpoint, "Midpoint", "Midpoint constraint\nKeeps a point exactly in the middle of a line.\nClick the point, then the line.", "Midpoint", false},
        {149, Icon::Symmetric, "Symmetric", "Symmetric constraint\nTwo points, lines or circles mirror each other across a line:\nmove one, and the other moves the opposite way.\nClick the two, then the line between them.", "Symmetric", true},
        {150, Icon::Fix, "Fix", "Fix constraint\nLocks a point, a line or a circle where it is,\nso that nothing moves it. Click it.", "Fix", true},
        {283, Icon::Collinear, "Collinear", "Collinear constraint\nTwo lines lie on one and the same straight line,\nalso when there is a gap between them.\nClick one line, then the other. An axis works too.", "Collinear", true}};
    return all[std::clamp(kind, 0, (int)RkCount - 1)];
}

static std::vector<SketchRule> fixRules(const Feature& sk, const SketchRef& what);
static std::vector<SketchRule> symmetricRules(const Feature& sk, const std::vector<SketchRef>& refs);

// What the clicks so far make for the rule tool `kind`: -1 can't work, 0 needs more clicks,
// 1 done, 2 done but one more click could make something else (an empty click or Enter finishes it).
static int resolveRule(int kind, const std::vector<SketchRef>& R, const Feature& sk, SketchRule& out) {
    size_t n = R.size();
    out = SketchRule{};
    auto set = [&](RuleType t, std::vector<SketchRef> refs) {
        out.type = t;
        out.refs = refs;
        return ruleAccepts(t, refs);
    };
    switch (kind) {
    case RkDimension:
        if (n == 1) {
            if (R[0].kind == RefKind::Line) return set(RuleType::Distance, {R[0]}) ? 2 : -1;
            if (circleLike(R[0])) {  // a whole circle has a diameter, an arc a radius
                bool arc = false;
                for (const Shape& s : sk.shapes) arc = arc || (s.id == R[0].shape && s.type == ShapeType::Polyline);
                return set(arc ? RuleType::Radius : RuleType::Diameter, {R[0]}) ? 2 : -1;
            }
            return pointLike(R[0]) || lineLike(R[0]) ? 0 : -1;
        }
        if (n == 2) {
            const SketchRef& a = R[0];
            const SketchRef& b = R[1];
            if ((pointLike(a) || circleLike(a)) && (pointLike(b) || circleLike(b))) return set(RuleType::Distance, {a, b}) ? 1 : -1;
            if ((pointLike(a) || circleLike(a)) && lineLike(b)) return set(RuleType::Distance, {a, b}) ? 1 : -1;
            if (lineLike(a) && (pointLike(b) || circleLike(b))) return set(RuleType::Distance, {b, a}) ? 1 : -1;
            if (lineLike(a) && lineLike(b)) {
                Vector2 a0, a1, b0, b1;
                if (!refLine(sk, a, a0, a1) || !refLine(sk, b, b0, b1)) return -1;
                Vector2 u = Vector2Normalize(Vector2Subtract(a1, a0)), v = Vector2Normalize(Vector2Subtract(b1, b0));
                bool parallel = std::fabs(u.x * v.y - u.y * v.x) < 0.02f;
                return set(parallel ? RuleType::Distance : RuleType::Angle, {a, b}) ? 1 : -1;
            }
        }
        return -1;
    case RkCoincident:
        if (n == 1) return pointLike(R[0]) || lineLike(R[0]) || circleLike(R[0]) ? 0 : -1;
        if (n == 2) {
            const SketchRef& a = R[0];
            const SketchRef& b = R[1];
            if (pointLike(a) && pointLike(b)) return set(RuleType::Coincident, {a, b}) ? 1 : -1;
            if (pointLike(a) && lineLike(b)) return set(RuleType::PointOnLine, {a, b}) ? 1 : -1;
            if (lineLike(a) && pointLike(b)) return set(RuleType::PointOnLine, {b, a}) ? 1 : -1;
            if (pointLike(a) && circleLike(b)) return set(RuleType::PointOnCircle, {a, b}) ? 1 : -1;
            if (circleLike(a) && pointLike(b)) return set(RuleType::PointOnCircle, {b, a}) ? 1 : -1;
        }
        return -1;
    case RkTangent:
        if (n == 1) return lineLike(R[0]) || circleLike(R[0]) ? 0 : -1;
        return n == 2 && set(RuleType::Tangent, {R[0], R[1]}) ? 1 : -1;
    case RkParallel:
    case RkPerpendicular:
        if (n == 1) return lineLike(R[0]) ? 0 : -1;
        return n == 2 && set(kind == RkParallel ? RuleType::Parallel : RuleType::Perpendicular, {R[0], R[1]}) ? 1 : -1;
    case RkHorizVert: {
        Vector2 a, b;
        if (n == 1 && R[0].kind == RefKind::Line && refLine(sk, R[0], a, b)) {
            bool flat = std::fabs(b.x - a.x) >= std::fabs(b.y - a.y);
            return set(flat ? RuleType::Horizontal : RuleType::Vertical, {R[0]}) ? 1 : -1;
        }
        if (n == 1) return pointLike(R[0]) ? 0 : -1;
        if (n == 2 && refPoint(sk, R[0], a) && refPoint(sk, R[1], b)) {
            bool flat = std::fabs(b.x - a.x) >= std::fabs(b.y - a.y);
            return set(flat ? RuleType::Horizontal : RuleType::Vertical, {R[0], R[1]}) ? 1 : -1;
        }
        return -1;
    }
    case RkEqual:
        if (n == 1) return R[0].kind == RefKind::Line || circleLike(R[0]) ? 0 : -1;
        return n == 2 && set(RuleType::Equal, {R[0], R[1]}) ? 1 : -1;
    case RkConcentric:
        if (n == 1) return circleLike(R[0]) ? 0 : -1;
        return n == 2 && set(RuleType::Concentric, {R[0], R[1]}) ? 1 : -1;
    case RkMidpoint:
        if (n == 1) return pointLike(R[0]) || lineLike(R[0]) ? 0 : -1;
        if (n == 2 && pointLike(R[0]) && lineLike(R[1])) return set(RuleType::Midpoint, {R[0], R[1]}) ? 1 : -1;
        if (n == 2 && lineLike(R[0]) && pointLike(R[1])) return set(RuleType::Midpoint, {R[1], R[0]}) ? 1 : -1;
        return -1;
    case RkSymmetric:
        if (n < 3) return n == 1 || (!(R[0] == R[1]) && (pointLike(R[0]) ? pointLike(R[1]) : R[0].kind == R[1].kind)) ? 0 : -1;
        out.type = RuleType::Symmetric;
        out.refs = R;
        return symmetricRules(sk, R).empty() ? -1 : 1;
    case RkCollinear:
        if (n == 1) return lineLike(R[0]) ? 0 : -1;
        return n == 2 && set(RuleType::Collinear, {R[0], R[1]}) ? 1 : -1;
    case RkFix:
        out.type = RuleType::Fix;
        out.refs = R;
        return n == 1 && !fixRules(sk, R[0]).empty() ? 1 : -1;
    }
    return -1;
}

// Short words for a ref, for the rule list in the panel.
static std::string refWords(const Feature& sk, const SketchRef& r) {
    switch (r.kind) {
    case RefKind::Origin: return "origin";
    case RefKind::AxisX: return "X axis";
    case RefKind::AxisY: return "Y axis";
    default: break;
    }
    const Shape* s = nullptr;
    int nth = 0;
    for (const Shape& o : sk.shapes) {
        if (o.id == r.shape) { s = &o; break; }
    }
    if (!s) return "?";
    for (const Shape& o : sk.shapes) {
        if (o.type == s->type) nth++;
        if (o.id == s->id) break;
    }
    std::string name = std::string(!s->link.empty() ? "Edge" : s->type == ShapeType::Polyline ? "Line" : shapeTypeName(s->type)) + " " + std::to_string(nth);
    if (r.kind == RefKind::Point) {
        if (s->type == ShapeType::Circle || s->type == ShapeType::Ellipse || s->type == ShapeType::Gear || (s->type == ShapeType::Polygon && r.index == (int)shapeKeyPoints(*s).size() - 1) ||
            (s->type == ShapeType::Rect && r.index == 4))
            return name + " centre";
        if (s->type == ShapeType::Polyline && s->pts.size() == 2) return name + (r.index == 0 ? " start" : " end");
        return name + " point " + std::to_string(r.index + 1);
    }
    if (r.kind == RefKind::Line) return s->type == ShapeType::Polyline && s->pts.size() == 2 ? name : name + " side " + std::to_string(r.index + 1);
    if (r.kind == RefKind::Circle) return s->type == ShapeType::Polyline ? name + " arc" : s->type == ShapeType::Slot ? name + " end " + std::to_string(r.index + 1) : name;
    return name;
}

// Fix: a point stays where it is, a line at both ends, a circle at its centre and in its size.
static std::vector<SketchRule> fixRules(const Feature& sk, const SketchRef& what) {
    std::vector<SketchRule> out;
    auto hold = [&](SketchRef p) {
        SketchRule r;
        r.type = RuleType::Fix;
        r.refs = {p};
        if (p.kind == RefKind::Point && refPoint(sk, p, r.at)) out.push_back(r);
    };
    const Shape* s = nullptr;
    for (const Shape& o : sk.shapes)
        if (o.id == what.shape) s = &o;
    if (what.kind == RefKind::Point) hold(what);
    if (!s) return out;
    const int corners = s->type == ShapeType::Polyline ? (int)s->pts.size() : s->type == ShapeType::Rect ? 4 : (int)shapeKeyPoints(*s).size() - 1;
    if ((what.kind == RefKind::Line && lineCount(*s) > 0) || (what.kind == RefKind::Circle && s->type == ShapeType::Polyline)) {
        hold({what.shape, RefKind::Point, what.index});
        hold({what.shape, RefKind::Point, (what.index + 1) % std::max(corners, 1)});
    } else if (what.kind == RefKind::Circle && s->type == ShapeType::Circle) {
        hold({what.shape, RefKind::Point, 0});
    }
    if (what.kind == RefKind::Circle && (s->type == ShapeType::Polyline || s->type == ShapeType::Circle)) {
        SketchRule r;
        r.type = s->type == ShapeType::Circle ? RuleType::Diameter : RuleType::Radius;
        r.refs = {what};
        r.value = ruleShown(sk, r);
        out.push_back(r);
    }
    return out;
}

// Symmetric: two points, two lines (their ends) or two circles (middle and size) on either side of the line refs[2].
static std::vector<SketchRule> symmetricRules(const Feature& sk, const std::vector<SketchRef>& refs) {
    std::vector<SketchRule> out;
    if (refs.size() != 3 || refs[0] == refs[1] || !lineLike(refs[2])) return out;
    auto twins = [&](SketchRef a, SketchRef b) {
        SketchRule r;
        r.type = RuleType::Symmetric;
        r.refs = {a, b, refs[2]};
        out.push_back(r);
    };
    if (pointLike(refs[0]) && pointLike(refs[1])) { twins(refs[0], refs[1]); return out; }
    auto shape = [&](const SketchRef& r) {
        for (const Shape& s : sk.shapes)
            if (s.id == r.shape) return &s;
        return (const Shape*)nullptr;
    };
    const Shape *s = shape(refs[0]), *o = shape(refs[1]);
    if (!s || !o || refs[0].kind != refs[1].kind) return out;
    const bool round = circleLike(refs[0]), arcs = s->type == ShapeType::Polyline && o->type == ShapeType::Polyline;
    if (!round || arcs) {
        if (!lineCount(*s) || !lineCount(*o)) return out;
        auto ends = [&](const Shape& q, int i) {
            const int n = q.type == ShapeType::Polyline ? (int)q.pts.size() : (int)shapeKeyPoints(q).size() - 1;
            return std::pair<SketchRef, SketchRef>{{q.id, RefKind::Point, i}, {q.id, RefKind::Point, (i + 1) % n}};
        };
        auto [a, b] = ends(*s, refs[0].index);
        auto [c, d] = ends(*o, refs[1].index);
        Vector2 pa, pb, pc, pd, m, n;
        if (!refPoint(sk, a, pa) || !refPoint(sk, b, pb) || !refPoint(sk, c, pc) || !refPoint(sk, d, pd) || !refLine(sk, refs[2], m, n)) return out;
        const Vector2 u = Vector2Normalize(Vector2Subtract(n, m));
        auto across = [&](Vector2 p) { const Vector2 v = Vector2Subtract(p, m); return Vector2Add(m, Vector2Subtract(Vector2Scale(u, 2 * Vector2DotProduct(v, u)), v)); };
        if (Vector2Distance(across(pa), pd) + Vector2Distance(across(pb), pc) < Vector2Distance(across(pa), pc) + Vector2Distance(across(pb), pd)) std::swap(c, d);
        twins(a, c);
        twins(b, d);
    } else if (s->type == ShapeType::Circle && o->type == ShapeType::Circle) {
        twins({s->id, RefKind::Point, 0}, {o->id, RefKind::Point, 0});
    } else {
        return out;
    }
    if (round) {
        SketchRule r;
        r.type = RuleType::Equal;
        r.refs = {refs[0], refs[1]};
        out.push_back(r);
    }
    return out;
}

void App::startRuleTool(int kind) {
    // picked first, tool second: lines, circles and points that are selected are what the constraint is for
    std::vector<SketchRef> given;
    const bool all = m_mode == Mode::Sketch && m_tool == SketchTool::Select && pickedRefs(given);
    setSketchTool(SketchTool::Rule);
    m_ruleKind = std::clamp(kind, 0, (int)RkCount - 1);
    m_rulePicks.clear();
    m_selRule = -1;
    if (!all) return;
    if (m_ruleKind == RkDimension) {  // the next click says where its number goes
        SketchRule r;
        if (given.size() <= 2 && resolveRule(m_ruleKind, given, *currentSketch(), r) >= 0) m_rulePicks = given;
        return;
    }
    if (const std::vector<SketchRule> rules = rulesFor(m_ruleKind, given); !rules.empty()) applyRules(rules);
    else if (SketchRule r; given.size() < 3 && resolveRule(m_ruleKind, given, *currentSketch(), r) == 0) m_rulePicks = given;  // a part of what it needs
}

// Several things were picked first. Equal, Parallel and the like: every one with the first. Horizontal / vertical and Fix: each on its own.
std::vector<SketchRule> App::rulesFor(int kind, std::vector<SketchRef> refs) const {
    std::vector<SketchRule> out;
    const Feature* sk = m_doc.find(m_sketchId);
    if (!sk || refs.empty()) return out;
    auto add = [&](const std::vector<SketchRef>& some) {
        SketchRule r;
        if (resolveRule(kind, some, *sk, r) != 1) return false;
        out.push_back(r);
        return true;
    };
    const bool points = std::all_of(refs.begin(), refs.end(), pointLike);
    switch (kind) {
    case RkHorizVert:
        if (!points) {
            for (const SketchRef& r : refs)
                if (!add({r})) return {};
            return out;
        }
        break;  // points: in line with the first
    case RkFix:
        for (const SketchRef& r : refs) {
            const std::vector<SketchRule> some = fixRules(*sk, r);
            out.insert(out.end(), some.begin(), some.end());
        }
        return out;
    case RkSymmetric: {
        if (refs.size() != 3) return {};
        // the mirror line is the one that is not like the others (or the last)
        for (size_t k = 0; k < 2; k++)
            if (lineLike(refs[k]) && !lineLike(refs[2])) std::swap(refs[k], refs[2]);
        return symmetricRules(*sk, refs);
    }
    case RkCoincident: case RkMidpoint: case RkTangent: case RkPerpendicular:
        if (refs.size() != 2) return {};
        break;
    default: break;
    }
    if (refs.size() < 2) return {};
    for (size_t k = 1; k < refs.size(); k++)
        if (!add({refs[0], refs[k]})) return {};
    return out;
}

const char* App::ruleHint() const {
    static std::string h;
    size_t n = m_rulePicks.size();
    switch (m_ruleKind) {
    case RkDimension:
        h = n == 0 ? "Dimension: click a line (length), a circle or arc (its size), or two things (distance; two lines: angle)."
            : n == 1 ? "Move to where the number should be and click, or click a second thing to measure to."
                     : "Move to where the number should be and click: above, beside or straight across.";
        break;
    case RkCoincident: h = n == 0 ? "Coincident: click a point, then the point, line or circle it should sit on." : "Now click where the point goes: a point, a line or a circle."; break;
    case RkTangent: h = n == 0 ? "Tangent: click a line or circle, then a circle or arc it should touch smoothly." : "Now click the circle or arc (or line) to touch."; break;
    case RkParallel: h = n == 0 ? "Parallel: click two lines (an axis works too)." : "Now click the other line."; break;
    case RkPerpendicular: h = n == 0 ? "Perpendicular: click two lines (an axis works too)." : "Now click the other line."; break;
    case RkHorizVert: h = n == 0 ? "Horizontal / vertical: click a line, or two points to line them up." : "Now click the other point."; break;
    case RkEqual: h = n == 0 ? "Equal: click two lines (same length) or two circles (same size)." : "Now click the other one."; break;
    case RkConcentric: h = n == 0 ? "Concentric: click two circles or arcs to give them the same centre." : "Now click the other circle."; break;
    case RkMidpoint: h = n == 0 ? "Midpoint: click a point and the line whose middle it sits on." : "Now click the line (or the point)."; break;
    case RkSymmetric: h = n == 0 ? "Symmetric: click two points, lines or circles, then the line they mirror across." : n == 1 ? "Now click the other one." : "Now click the mirror line (or an axis)."; break;
    case RkCollinear: h = n == 0 ? "Collinear: click two lines that should lie on one line (an axis works too)." : "Now click the other line."; break;
    case RkFix: h = "Fix: click a point, a line or a circle to hold it where it is."; break;
    default: h = "";
    }
    return h.c_str();
}

void App::updateRuleHover() {
    m_ruleHoverOk = false;
    m_hoverRule = -1;
    if (m_mode != Mode::Sketch) return;
    Feature* sk = currentSketch();
    if (!sk) return;
    Vector2 mouse = GetMousePosition();
    bool idle = m_tool == SketchTool::Select || (m_tool == SketchTool::Rule && m_rulePicks.empty());  // else the click is for the tool
    if (mouseInViewport() && idle && !m_dragging)
        for (const auto& [i, r] : m_ruleRects)
            if (CheckCollisionPointRec(mouse, r)) m_hoverRule = i;
    if (m_tool != SketchTool::Rule || !mouseInViewport()) return;
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk->plane.to3D(p), cam); };
    float bestPt = 10.0f;
    SketchRef found{};
    bool havePt = false, have = false, held = false;
    if (m_hoverRule >= 0 || m_labelDrag >= 0) return;
    const Feature all = withPart(*sk, m_mouseRaw2D);
    std::vector<SketchEntity> ents = sketchEntities(all);
    ents.push_back({{0, RefKind::Origin, 0}, {0, 0}, {0, 0}, 0});
    std::set<int> part;  // what lies on the part's edges: something drawn in the same place wins over it
    for (const Shape& s : all.shapes)
        if (!s.link.empty()) part.insert(s.id);
    for (const SketchEntity& e : ents) {
        if (e.ref.kind == RefKind::Point || e.ref.kind == RefKind::Origin) {
            float d = Vector2Distance(scr(e.a), mouse);
            const bool on = part.count(e.ref.shape) > 0;
            if (!havePt ? d < bestPt : d < bestPt + (on == held ? 0 : on ? -0.2f : 0.2f)) { bestPt = d; held = on; found = e.ref; havePt = true; }
        }
    }
    if (!havePt) {
        SketchEntity e;
        Vector2 on;
        auto unseen = [this](const Shape& s) { return s.construction && !m_showConstruction; };
        if (m_mouseOnPlane && nearestPart(all, ents, m_mouseRaw2D, pixelSize() * 8, e, on, unseen)) { found = e.ref; have = true; }
        if (!have && m_mouseOnPlane) {  // the axes, if nothing else is near
            float px = pixelSize();
            if (std::fabs(m_mouseRaw2D.y) < 6 * px) { found = {0, RefKind::AxisX, 0}; have = true; }
            else if (std::fabs(m_mouseRaw2D.x) < 6 * px) { found = {0, RefKind::AxisY, 0}; have = true; }
        }
    }
    // Placing the number of a line across an axis: the angle to an axis the line is square to says nothing, so it isn't meant
    if (have && (found.kind == RefKind::AxisX || found.kind == RefKind::AxisY) && m_ruleKind == RkDimension && m_rulePicks.size() == 1)
        if (Vector2 a, b; refLine(*sk, m_rulePicks[0], a, b)) {
            const Vector2 d = Vector2Normalize(Vector2Subtract(b, a));
            if (std::fabs(found.kind == RefKind::AxisX ? d.x : d.y) < 0.01f) have = false;
        }
    if (havePt || have) {
        m_ruleHover = found;
        m_ruleHoverOk = true;
    }
}

// The number of a dimension gets the keyboard (its box is in the view and in the panel).
void App::focusRule(int index) {
    Feature* sk = currentSketch();
    int shape, con;
    if (!sk) return;
    float* value = nullptr;
    int field = -1;
    if (index >= 0 && index < (int)sk->rules.size()) {
        if (!ruleHasValue(sk->rules[index].type) || sk->rules[index].driven) return;
        value = &sk->rules[index].value;
        field = 900 + index;
    } else if (ownRule(*sk, index, shape, con)) {
        const SketchConstraint& c = sk->shapes[shape].cons[con];
        if (c.type != ConstraintType::Length || c.seg >= 12) return;
        m_selectedShape = sk->shapes[shape].id;
        value = &sk->shapes[shape].cons[con].value;
        field = 600 + c.seg;
    } else {
        return;
    }
    m_focusField = field;
    std::string key;
    auto* slot = exprSlot(m_doc, value, key);
    m_fieldBuf = slot && slot->count(key) ? (*slot)[key] : num(*value);
    m_fieldFresh = true;
    m_focusFrame = m_frame;
    m_fieldUndoTaken = false;
}

bool App::ruleMarkClick() {
    if (m_mode != Mode::Sketch || m_hoverRule < 0) return false;
    Feature* sk = currentSketch();
    if (!sk) return false;
    int shape, con;
    bool own = ownRule(*sk, m_hoverRule, shape, con);
    if (!own && m_hoverRule >= (int)sk->rules.size()) return false;
    m_selRule = m_hoverRule;
    clearPicked();
    m_labelDrag = -1;
    if (own) {
        focusRule(m_selRule);
        m_selectedShape = sk->shapes[shape].id;
    } else if (ruleHasValue(sk->rules[m_selRule].type)) {  // a dimension: a drag moves the number, a click edits it
        m_labelDrag = m_selRule;
        m_labelMoved = false;
        m_labelMouse = GetMousePosition();
    }
    return true;
}

void App::updateLabelDrag() {
    if (m_labelDrag < 0) return;
    Feature* sk = currentSketch();
    if (!sk || m_labelDrag >= (int)sk->rules.size()) { m_labelDrag = -1; return; }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        int i = m_labelDrag;
        m_labelDrag = -1;
        if (!m_labelMoved) focusRule(i);
        return;
    }
    if (!m_mouseOnPlane || (!m_labelMoved && Vector2Distance(GetMousePosition(), m_labelMouse) < 4)) return;
    DimensionPicture was = pictureOf(*sk, sk->rules[m_labelDrag], 26 * pixelSize());
    if (!was.ok) return;
    if (!m_labelMoved) { beginChange(); m_labelMoved = true; sk = currentSketch(); }
    SketchRule& r = sk->rules[m_labelDrag];
    Vector2 off = Vector2Subtract(m_mouseRaw2D, was.anchor);
    if (r.type == RuleType::Angle) {  // it stays the angle it is: only out and in, and into the corner opposite
        Vector2 at = r.labelOffset;
        r.labelOffset = off;
        DimensionPicture now = pictureOf(*sk, r, 26 * pixelSize());
        float mid = now.from + now.sweep / 2, turn = std::remainder(std::atan2(off.y, off.x) - mid, 2 * PI);
        if (std::fabs(turn) > std::fabs(now.sweep) / 2) r.labelOffset = at.x != 0 || at.y != 0 ? Vector2Scale(Vector2Normalize(at), std::max(1e-3f, Vector2Length(off))) : at;
    } else {
        r.labelOffset = off;
    }
    m_dirty = true;
}

// A dimension was typed in and the keyboard has left it: a value the sketch can't have is taken back.
void App::updateRuleEdit() {
    Feature* sk = m_mode == Mode::Sketch ? currentSketch() : nullptr;
    int now = sk && m_focusField >= 900 && m_focusField < 900 + (int)sk->rules.size() ? m_focusField - 900 : -1;
    if (now == m_editRule) return;
    if (sk && m_editRule >= 0 && m_editRule < (int)sk->rules.size()) {
        SketchRule& r = sk->rules[m_editRule];
        if (r.type == m_editRuleWas.type && r.refs == m_editRuleWas.refs && (r.value != m_editRuleWas.value || r.exprs != m_editRuleWas.exprs)) {
            Feature test = *sk;
            bool zero = r.value <= 0 && r.type != RuleType::Angle && m_editRuleWas.value > 0;
            if (zero || !solveSketchRules(test)) {
                std::string tried = num(r.value);
                r.value = m_editRuleWas.value;
                r.exprs = m_editRuleWas.exprs;
                if (m_editShapesWas.size() == sk->shapes.size()) sk->shapes = m_editShapesWas;
                if (m_firstSize == m_editRule) scaleToFirst(*sk, m_editRuleWas.value);
                rebuild();
                message(tried + " doesn't work together with the other constraints and dimensions, so it is " + num(m_editRuleWas.value) + " again");
                sk = currentSketch();
            }
        }
    }
    if (now != m_firstSize) m_firstSize = -1;
    m_editRule = now;
    if (now >= 0) {
        m_editRuleWas = sk->rules[now];
        m_editShapesWas = sk->shapes;
    }
}

void App::deleteRule(int index) {
    Feature* sk = currentSketch();
    int shape, con;
    if (!sk || index < 0) return;
    if (ownRule(*sk, index, shape, con)) {
        beginChange();
        Shape& s = currentSketch()->shapes[shape];
        if (s.cons[con].type == ConstraintType::Length) s.exprs.erase("len" + std::to_string(s.cons[con].seg));
        if (s.cons[con].type == ConstraintType::Angle) s.exprs.erase("ang" + std::to_string(s.cons[con].seg));
        s.cons.erase(s.cons.begin() + con);
    } else {
        if (index >= (int)sk->rules.size()) return;
        beginChange();
        sk = currentSketch();
        sk->rules.erase(sk->rules.begin() + index);
    }
    dropGoneNumbers(m_undo.back(), m_doc);
    m_selRule = m_hoverRule = m_labelDrag = m_editRule = -1;
    m_focusField = -1;
    m_dirty = true;
    rebuild();
}

void App::ruleClick(bool fromEnter) {
    Feature* sk = currentSketch();
    if (!sk) return;
    if (!fromEnter && m_ruleHoverOk && m_ruleHover.shape >= kPartShape && m_ruleHover.shape < kPartShape + (int)m_partEdges.size()) {
        beginChange();  // an edge of the part: from now on it is in the sketch
        sk = currentSketch();
        tie(*sk, m_ruleHover);
        m_dirty = true;
    }
    SketchRule r;
    if (m_ruleKind == RkDimension) {
        // Fusion's way: what to measure (one or two things), then where the number goes
        int before = m_rulePicks.empty() ? 0 : resolveRule(m_ruleKind, m_rulePicks, *sk, r);
        bool again = false;
        for (const SketchRef& p : m_rulePicks) again = again || p == m_ruleHover;
        if (!fromEnter && m_ruleHoverOk && !again && m_rulePicks.size() < 2) {
            std::vector<SketchRef> more = m_rulePicks;
            more.push_back(m_ruleHover);
            SketchRule both;
            if (resolveRule(m_ruleKind, more, *sk, both) >= 0) { m_rulePicks = more; return; }
            if (before <= 0) { m_rulePicks.clear(); message("Can't measure that. " + std::string(ruleHint())); return; }
        }
        if (before > 0) { placeRule(r, m_mouseRaw2D, !fromEnter); return; }
        if (fromEnter) return;
        if (!m_rulePicks.empty()) { m_rulePicks.clear(); message("Picks cleared. " + std::string(ruleHint())); }
        else message(ruleHint());
        return;
    }
    if (fromEnter || !m_ruleHoverOk) {
        if (fromEnter) return;
        if (!m_rulePicks.empty()) { m_rulePicks.clear(); message("Picks cleared. " + std::string(ruleHint())); }
        else message(ruleHint());
        return;
    }
    for (const SketchRef& p : m_rulePicks)
        if (p == m_ruleHover) return;  // the same thing twice: ignore
    m_rulePicks.push_back(m_ruleHover);
    int st = resolveRule(m_ruleKind, m_rulePicks, *sk, r);
    if (st < 0) {
        m_rulePicks.clear();
        message(std::string(constraintInfo(m_ruleKind).name) + " doesn't work on that. " + ruleHint());
        return;
    }
    if (st != 1) return;  // more clicks to come
    const std::vector<SketchRef> picks = std::exchange(m_rulePicks, {});
    if (m_ruleKind == RkFix) applyRules(fixRules(*sk, picks[0]));
    else if (m_ruleKind == RkSymmetric) applyRules(symmetricRules(*sk, picks));
    else applyRule(r);
}

// Several at once, for lines picked before the constraint. Those that are so already are left out.
void App::applyRules(std::vector<SketchRule> rules) {
    Feature* sk = currentSketch();
    if (!sk || rules.empty()) return;
    if (rules.size() == 1) { applyRule(rules[0]); return; }
    Feature test = *sk;
    int added = 0, fights = 0;
    for (const SketchRule& r : rules) {
        const RuleFit fit = addSketchRule(test, r);
        added += fit == RuleFit::Good;
        fights += fit == RuleFit::Conflict;
    }
    if (!added) {
        message(fights ? "That constraint fights the ones already there. Delete one first, or pick something else." : "It is already so because of the other constraints: nothing added");
        return;
    }
    beginChange();
    sk = currentSketch();
    sk->rules = test.rules;
    sk->shapes = test.shapes;
    m_dirty = true;
    m_selRule = -1;
    rebuild();
    message(std::string(constraintInfo(m_ruleKind).name) + " added" + (fights ? ". One of them fights the constraints already there and was left out" : ""));
}

// The first digit of a dimension that isn't put down yet.
bool App::typeDimension() {
    int digit = -1;
    for (int k = 0; k < 10; k++)
        if (IsKeyPressed(KEY_ZERO + k) || IsKeyPressed(KEY_KP_0 + k)) digit = k;
    Feature* sk = currentSketch();
    if (digit < 0 || !sk || m_ruleKind != RkDimension) return false;
    SketchRule r;
    if (resolveRule(m_ruleKind, m_rulePicks, *sk, r) <= 0) return true;  // (one point: there is nothing to give a size yet)
    placeRule(r, m_mouseRaw2D, m_mouseOnPlane);
    if (m_focusField < 0) return true;
    m_fieldBuf = std::string(1, (char)('0' + digit));
    m_fieldFresh = false;
    return true;
}

// A dimension at the mouse: measured, put in, and ready for the exact number.
void App::placeRule(SketchRule r, Vector2 mouse, bool atMouse) {
    m_rulePicks.clear();
    Feature* sk = currentSketch();
    if (atMouse) placeDimension(*sk, r, mouse);
    r.value = std::round(ruleShown(*sk, r) * 100) / 100;
    if (r.type != RuleType::Angle && r.value < 0.01f) { message("Those two are in the same place: no distance to keep"); return; }
    applyRule(r);
}

void App::applyRule(SketchRule r) {
    Feature* sk = currentSketch();
    if (!sk) return;
    bool sized = ruleHasValue(r.type);
    if (r.type == RuleType::Fix && !refPoint(*sk, r.refs[0], r.at)) return;
    // try it first: a rule that can't hold together with the others is not added
    Feature test = *sk;
    RuleFit fit = addSketchRule(test, r);
    if (fit != RuleFit::Good && !sized) {
        message(fit == RuleFit::Conflict ? "That constraint fights the ones already there. Delete one first, or pick something else."
                                         : std::string(ruleName(r.type)) + " is already so because of the other constraints: nothing added");
        return;
    }
    beginChange();
    sk = currentSketch();
    const bool first = fit == RuleFit::Good && sized && r.type != RuleType::Angle && canScaleSketch(*sk) && firstSizeFits();
    if (fit == RuleFit::Good) {
        sk->rules = test.rules;
        sk->shapes = test.shapes;
    } else {
        r.driven = true;  // like Fusion: it shows what it measures, and doesn't steer
        r.value = ruleShown(*sk, r);
        sk->rules.push_back(r);
    }
    m_dirty = true;
    rebuild();
    int idx = (int)sk->rules.size() - 1;
    m_selRule = sized ? idx : -1;
    if (r.driven) {
        message("The other constraints decide this already, so it only shows the measure (in brackets)");
        return;
    }
    if (sized) {  // type the exact value right away
        focusRule(idx);
        m_fieldUndoTaken = true;
        if (first) { startFirstSize(idx); return; }
    }
    message(std::string(r.type == RuleType::Distance && r.refs.size() == 1 ? "Length" : ruleName(r.type)) + " added");
}

// The dimension that decides a size of this shape (so the panel edits that, not the size it would be put back to).
float* App::sizeRule(Shape& s, RuleType t, SketchRef ref) {
    Feature* sk = currentSketch();
    ref.shape = s.id;
    if (sk)
        for (SketchRule& r : sk->rules)
            if (!r.driven && r.type == t && r.refs.size() == 1 && r.refs[0].shape == ref.shape && r.refs[0].kind == ref.kind &&
                (r.refs[0].index == ref.index || (s.type == ShapeType::Rect && ref.kind == RefKind::Line && r.refs[0].index == ref.index + 2)))  // the side across
                return &r.value;
    return nullptr;
}

// Is this point the middle of a circle that has an edge to measure to?
bool App::roundAt(const Feature& sk, const SketchRef& r) {
    for (const Shape& s : sk.shapes)
        if (s.id == r.shape) return r.kind == RefKind::Point && (s.type == ShapeType::Circle || s.type == ShapeType::Slot) && r.index < 2;
    return false;
}

// Right click on a dimension or a rule's mark
void App::ruleMenuPick(int id) {
    Feature* sk = currentSketch();
    if (!sk || m_selRule < 0) return;
    if (id == 5063) { deleteRule(m_selRule); return; }
    if (id == 5060) { focusRule(m_selRule); return; }
    if (m_selRule >= (int)sk->rules.size()) return;
    Feature test = *sk;
    SketchRule r = test.rules[m_selRule];
    if (id == 5061) {
        r.driven = !r.driven;
        if (!r.driven) {  // back to steering, if there is room for it
            test.rules.erase(test.rules.begin() + m_selRule);
            r.value = std::round(r.value * 100) / 100;
            if (addSketchRule(test, r) != RuleFit::Good) { message("The other constraints decide this already. Delete one of them first."); return; }
        } else {
            r.exprs.clear();
        }
    } else if (id >= 10610 && id <= 10613) {
        if (id == 10613) r.across = !r.across;
        else for (size_t k = 0; k < r.refs.size() && k < 2; k++) r.rim[k] = circleLike(r.refs[k]) || (pointLike(r.refs[k]) && roundAt(*sk, r.refs[k])) ? 10611 - id : 0;
        if (id != 10613)
            for (SketchRef& f : r.refs)  // the middle of a circle becomes the circle
                if (pointLike(f) && roundAt(*sk, f)) f = {f.shape, RefKind::Circle, f.index};
        r.value = std::round(ruleShown(*sk, r) * 100) / 100;
        r.exprs.clear();
        r.labelOffset = {0, 0};
        if (r.value < 0.01f) { message("There is no distance between them to measure"); return; }
        if (r.refs.size() == 2 && r.refs[0].kind == RefKind::Line && r.refs[1].kind == RefKind::Line) r.across = !r.across && id == 10613;
    } else if (id == 5062) {
        bool toRadius = r.type == RuleType::Diameter;
        r.type = toRadius ? RuleType::Radius : RuleType::Diameter;
        r.value = toRadius ? r.value / 2 : r.value * 2;
        for (auto& [k, e] : r.exprs) e = toRadius ? "(" + e + ") / 2" : "(" + e + ") * 2";
    }
    beginChange();
    sk = currentSketch();
    sk->rules[m_selRule] = r;
    m_dirty = true;
    rebuild();
}

const SketchFreedom& App::freedom(const Feature& sk) const {
    // a cheap fingerprint of everything the answer depends on
    size_t h = shapesPrint(sk) + sk.rules.size() * 7 + sk.dims.size() * 3;
    auto mix = [&](float v) { h ^= std::hash<float>{}(v) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    for (const Shape& s : sk.shapes) {
        mix((float)s.cons.size()); mix((float)s.exprs.size());
    }
    for (const SketchRule& r : sk.rules) {
        mix((float)r.type); mix(r.driven ? 3.0f : 0.0f); mix((float)r.flag); mix((float)(r.rim[0] * 3 + r.rim[1] + (r.across ? 10 : 0)));
        for (const SketchRef& f : r.refs) { mix((float)f.shape); mix((float)f.kind); mix((float)f.index); }
    }
    if (h != m_freedomKey || m_freedomSketch != sk.id) {
        m_freedom = sketchFreedom(sk);
        m_freedomKey = h;
        m_freedomSketch = sk.id;
    }
    return m_freedom;
}

// Marks next to the geometry for every rule (H, //, T...), dimension numbers, and what the rule tool has picked.
void App::drawRuleOverlay(const Feature& sk) const {
    m_ruleRects.clear();
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p), cam); };
    std::vector<SketchEntity> ents = sketchEntities(m_ruleHoverOk && m_ruleHover.shape >= kPartShape ? withPart(sk, m_mouseRaw2D) : sk);
    // every rule: the sketch's, then the shapes' own
    std::vector<std::pair<int, SketchRule>> all;
    for (size_t i = 0; i < sk.rules.size(); i++) all.push_back({(int)i, sk.rules[i]});
    for (size_t k = 0; k < sk.shapes.size() && all.size() < 2000; k++)
        for (size_t c = 0; c < sk.shapes[k].cons.size() && c < 1000; c++)
            if (SketchRule r; asRule(sk.shapes[k], sk.shapes[k].cons[c], r)) all.push_back({kOwn + (int)k * 1000 + (int)c, r});
    // only the shapes a rule is about: everything asked of the solver then stays quick in a big sketch
    auto about = [&](const SketchRule& r) {
        Feature f;
        std::vector<SketchRef> refs = r.refs;
        if (ruleIsRound(r.type))  // the other circles too: numbers round one middle keep out of each other's way
            for (const SketchRule& o : sk.rules)
                if (ruleIsRound(o.type)) { f.rules.push_back(o); refs.insert(refs.end(), o.refs.begin(), o.refs.end()); }
        for (const Shape& s : sk.shapes)
            for (const SketchRef& ref : refs)
                if (ref.shape == s.id && s.id > 0) { f.shapes.push_back(s); break; }
        return f;
    };
    auto find = [&](const SketchRef& r, SketchEntity& out) {
        if (r.kind == RefKind::Origin) { out = {r, {0, 0}, {0, 0}, 0}; return true; }
        if (r.kind == RefKind::AxisX) { out = {r, {0, 0}, {pixelSize() * 80, 0}, 0}; return true; }
        if (r.kind == RefKind::AxisY) { out = {r, {0, 0}, {0, pixelSize() * 80}, 0}; return true; }
        for (const SketchEntity& e : ents)
            if (e.ref == r) { out = e; return true; }
        return false;
    };
    // highlight geometry (hovered / picked / belonging to the selected rule)
    auto mark = [&](const SketchRef& r, Color c, float w) {
        SketchEntity e;
        if (!find(r, e)) return;
        if (e.ref.kind == RefKind::Point || e.ref.kind == RefKind::Origin) DrawCircleV(scr(e.a), w + 2.5f, c);
        else if (e.ref.kind == RefKind::Circle) {
            for (const Shape& s : sk.shapes)  // an arc: only what is drawn of it
                if (s.id == e.ref.shape && s.type == ShapeType::Polyline && e.ref.index < (int)s.bulges.size() && e.ref.index < (int)s.pts.size()) {
                    const Vector2 from = s.pts[e.ref.index], to = s.pts[(e.ref.index + 1) % s.pts.size()];
                    Vector2 last = scr(from);
                    Polygon2 arc = arcPoints(from, to, s.bulges[e.ref.index]);
                    arc.push_back(to);
                    for (Vector2 p : arc) { DrawLineEx(last, scr(p), w, c); last = scr(p); }
                    return;
                }
            Vector2 last{};
            for (int k = 0; k <= 64; k++) {
                float t = k * 2 * PI / 64;
                Vector2 p = scr({e.a.x + e.r * std::cos(t), e.a.y + e.r * std::sin(t)});
                if (k) DrawLineEx(last, p, w, c);
                last = p;
            }
        } else if (e.ref.kind == RefKind::AxisX || e.ref.kind == RefKind::AxisY) {
            Vector2 d = e.ref.kind == RefKind::AxisX ? Vector2{1, 0} : Vector2{0, 1};
            float big = pixelSize() * 4000;
            DrawLineEx(scr(Vector2Scale(d, -big)), scr(Vector2Scale(d, big)), w, c);
        } else {
            DrawLineEx(scr(e.a), scr(e.b), w, c);
        }
    };
    Color pick = col::accent, hov = col::highlight;
    if (m_tool == SketchTool::Rule) {
        for (const SketchRef& r : m_rulePicks) mark(r, pick, 3.0f);
        if (m_ruleHoverOk) mark(m_ruleHover, hov, 3.0f);
    }
    int focus = m_selRule >= 0 ? m_selRule : m_hoverRule;
    for (const auto& [i, rule] : all)
        if (i == focus)
            for (const SketchRef& r : rule.refs) mark(r, hov, 3.0f);

    // A dimension: its lines, arrows and number. Returns the box around the number.
    auto dimension = [&](const Feature& f, const SketchRule& r, Color c, bool lit, bool preview) {
        Rectangle box{};
        DimensionPicture d = pictureOf(f, r, 26 * pixelSize());
        if (!d.ok) return box;
        auto arrow = [&](Vector2 tip, Vector2 u) {  // u: the way it points (screen)
            Vector2 back = Vector2Subtract(tip, Vector2Scale(u, 9)), n = {-u.y * 3, u.x * 3};
            DrawTriangle(tip, Vector2Add(back, n), Vector2Subtract(back, n), c);
            DrawTriangle(tip, Vector2Subtract(back, n), Vector2Add(back, n), c);
        };
        for (const auto& [a, b] : d.thin) DrawLineEx(scr(a), scr(b), 1, Fade(c, 0.6f));
        const float w = lit ? 2.0f : 1.2f;
        Vector2 at = scr(d.label), a = scr(d.a), b = scr(d.b);
        if (d.arc) {
            const int n = 32;
            Vector2 p[n + 1];
            for (int k = 0; k <= n; k++) {
                float t = d.from + d.sweep * k / n;
                p[k] = scr({d.centre.x + d.radius * std::cos(t), d.centre.y + d.radius * std::sin(t)});
                if (k) DrawLineEx(p[k - 1], p[k], w, c);
            }
            if (Vector2Distance(p[0], p[n]) > 24) { arrow(p[0], Vector2Normalize(Vector2Subtract(p[0], p[2]))); arrow(p[n], Vector2Normalize(Vector2Subtract(p[n], p[n - 2]))); }
        } else {
            DrawLineEx(a, b, w, c);
            float len = Vector2Distance(a, b);
            if (len > 1e-3f) {
                Vector2 u = Vector2Scale(Vector2Subtract(b, a), 1 / len);
                bool room = len > 24;
                if (d.arrowA) arrow(a, room ? Vector2Negate(u) : u);
                arrow(b, room ? u : Vector2Negate(u));
                // the number pulled out past the ends: the line follows it
                float t = Vector2DotProduct(Vector2Subtract(at, a), u);
                if (!ruleIsRound(r.type)) {
                    if (t < 0) DrawLineEx(a, at, w, c);
                    if (t > len) DrawLineEx(b, at, w, c);
                }
            }
        }
        std::string label = num(preview ? ruleShown(f, r) : r.value);
        if (r.type == RuleType::Angle) label += "\xC2\xB0";
        if (r.type == RuleType::Diameter || r.across) label = "\xC3\x98" + label;
        if (r.type == RuleType::Radius) label = "R" + label;
        if (r.driven) label = "(" + label + ")";
        if (!r.exprs.empty()) label = "fx: " + label;
        float tw = textWidth(label, 14, Weight::Bold) + 10;
        box = {at.x - tw / 2, at.y - 9, tw, 18};
        DrawRectangleRec(box, col::bgBottom);
        if (lit) DrawRectangleLinesEx(box, 1, c);
        textCentered(label, box, 14, c, Weight::Bold);
        return box;
    };

    // where a rule's mark goes: next to its first thing; marks at the same place line up side by side
    auto centreOf = [&](const SketchEntity& e) {
        if (e.ref.kind == RefKind::Line || e.ref.kind == RefKind::AxisX || e.ref.kind == RefKind::AxisY) return scr(Vector2Scale(Vector2Add(e.a, e.b), 0.5f));
        if (e.ref.kind == RefKind::Circle) {
            for (const Shape& s : sk.shapes)  // an arc: the middle of what is drawn
                if (s.id == e.ref.shape && s.type == ShapeType::Polyline && e.ref.index < (int)s.bulges.size()) {
                    Polygon2 arc = arcPoints(s.pts[e.ref.index], s.pts[(e.ref.index + 1) % s.pts.size()], s.bulges[e.ref.index]);
                    if (!arc.empty()) return scr(arc[(arc.size() - 1) / 2]);
                }
            return scr({e.a.x + e.r * 0.7071f, e.a.y + e.r * 0.7071f});
        }
        return scr(e.a);
    };
    std::map<std::pair<int, int>, int> stack;
    std::vector<std::pair<int, SketchRule>> dims;
    for (const auto& [i, r] : all) {
        if (r.refs.empty()) continue;
        bool isDim = ruleHasValue(r.type);
        if (!(isDim ? m_showDims : m_showRules) && i != m_selRule) continue;  // switched off in the sketch palette
        if (isDim) { dims.push_back({i, r}); continue; }  // on top of the marks
        const bool lit = i == focus;
        if (r.type == RuleType::Coincident || r.type == RuleType::PointOnLine || r.type == RuleType::PointOnCircle) {
            // a small ring where they meet (listed in the panel, not clickable: the point drags)
            SketchEntity e;
            if (!find(r.refs[0], e)) continue;
            Vector2 p = scr(e.a);
            DrawRing(p, lit ? 4.5f : 3.5f, lit ? 7.0f : 5.0f, 0, 360, 20, lit ? hov : col::constraint);
            continue;
        }
        for (size_t j = 0; j < r.refs.size(); j++) {  // on each of its things, so you can see what goes with what
            SketchEntity e;
            if ((r.type == RuleType::Symmetric && j == 2) || !find(r.refs[j], e) || e.ref.kind == RefKind::AxisX || e.ref.kind == RefKind::AxisY) continue;
            Vector2 base = centreOf(e);
            if (e.ref.kind == RefKind::Line) {
                Vector2 v = Vector2Subtract(scr(e.b), scr(e.a));
                float l = Vector2Length(v);
                if (l < 14) continue;  // no room beside it
                float out = e.ref.shape == m_selectedShape ? 25.0f : 13.0f;  // the picked shape has its line numbers in the middle
                base = Vector2Add(base, {v.y / l * out, -v.x / l * out});
            } else {
                base = Vector2Add(base, {11, -13});
            }
            int k = stack[{(int)std::round(base.x / 12), (int)std::round(base.y / 12)}]++;
            Rectangle box = {std::round(base.x - 8 + k * 18), std::round(base.y - 8), 16, 16};  // whole pixels: thin lines stay sharp
            DrawRectangleRec(box, lit ? Fade(col::highlight, 0.35f) : Fade(col::panel, 0.85f));
            if (lit) DrawRectangleLinesEx(box, 1, hov);
            ruleMark(r.type, {box.x + 2, box.y + 2, 12, 12}, lit ? hov : col::constraint);
            m_ruleRects.push_back({i, box});
        }
    }
    for (const auto& [i, r] : dims) {
        Rectangle box = dimension(about(r), r, i == focus ? hov : r.driven ? Fade(col::dimension, 0.65f) : col::dimension, i == focus, false);
        if (box.width > 0) m_ruleRects.push_back({i, box});
    }
    // the one being typed in: a box where its number is
    int own = -1, con = -1;
    for (const auto& [i, r] : dims) {
        bool typing = i < kOwn ? m_focusField == 900 + i
                               : ownRule(sk, i, own, con) && sk.shapes[own].id == m_selectedShape && sk.shapes[own].cons[con].type == ConstraintType::Length && m_focusField == 600 + sk.shapes[own].cons[con].seg;
        if (!typing) continue;
        for (const auto& [k, at] : m_ruleRects) {
            if (k != i) continue;
            float w = std::max(92.0f, textWidth(m_fieldBuf, 14) + 46);
            valueBox({at.x + at.width / 2 - w / 2, at.y + at.height / 2 - 13, w, 26}, m_fieldBuf, r.type == RuleType::Angle ? "\xC2\xB0" : "mm", true, m_fieldFresh);
        }
    }
    // the dimension being placed follows the mouse
    if (m_tool == SketchTool::Rule && m_ruleKind == RkDimension && !m_rulePicks.empty() && m_mouseOnPlane && mouseInViewport()) {
        std::vector<SketchRef> picks = m_rulePicks;
        bool more = m_ruleHoverOk && picks.size() < 2 && !(picks[0] == m_ruleHover);
        SketchRule r;
        if (more) {
            picks.push_back(m_ruleHover);
            if (resolveRule(m_ruleKind, picks, sk, r) < 0) picks.pop_back();
        }
        if (resolveRule(m_ruleKind, picks, sk, r) > 0) {
            Feature f = about(r);
            placeDimension(f, r, m_mouseRaw2D);
            dimension(f, r, Fade(col::dimension, 0.85f), false, true);
        }
    }
}

// The mouse rests on a constraint's mark: which one it is, what it holds, and how to get rid of it.
void App::ruleTip() {
    const Feature* sk = m_mode == Mode::Sketch ? currentSketch() : nullptr;
    if (!sk || m_hoverRule < 0 || m_tipId >= 0 || m_labelDrag >= 0 || !mouseInViewport()) return;
    SketchRule r;
    int shape, con;
    if (ownRule(*sk, m_hoverRule, shape, con)) { if (!asRule(sk->shapes[shape], sk->shapes[shape].cons[con], r)) return; }
    else if (m_hoverRule < (int)sk->rules.size()) r = sk->rules[m_hoverRule];
    else return;
    if (ruleHasValue(r.type)) return;  // a dimension says it all by itself
    std::string holds;
    for (size_t j = 0; j < r.refs.size(); j++) holds += (j ? ", " : "") + refWords(*sk, r.refs[j]);
    for (const auto& [i, box] : m_ruleRects)
        if (i == m_hoverRule && CheckCollisionPointRec(GetMousePosition(), box)) {
            setTip(3000 + i % 1000 + (i >= kOwn ? 1000 : 0), box, (std::string(ruleName(r.type)) + " constraint").c_str(), (holds + "\nClick it and press Del to take it away.").c_str());
            return;
        }
}

// The constraints in the sketch panel: how free the sketch still is, and every rule with its value.
void App::rulePanel(Feature* sk) {
    if (!sk) return;
    if (m_tool == SketchTool::Rule) {
        panelText(ruleHint(), col::text);
        m_panelY += 4;
    }
    if (const SketchFreedom& fr = freedom(*sk); fr.valid && !sk->shapes.empty()) {
        std::string t = fr.dof == 0 ? "Fully constrained: nothing can move" :
                        "Under-constrained: " + std::to_string(fr.dof) + (fr.dof == 1 ? " thing" : " things") + " can still change (what is blue)";
        panelText(t.c_str(), fr.dof == 0 ? col::ok : col::subtle);
        if (fr.dof == 0) {
            m_showFree = -1;
        } else {
            if (m_showFree >= fr.dof || m_tool != SketchTool::Select) m_showFree = -1;
            if (m_showFree >= 0) panelText((std::to_string(m_showFree + 1) + " of " + std::to_string(fr.dof) + ": " + freeWords(*sk)).c_str(), col::text);
            const float half = (m_panelW - 6) / 2;
            if (button({m_panelX, m_panelY, half, 26}, m_showFree < 0 ? "Show what can move" : m_showFree + 1 == fr.dof ? "Stop" : "Next", false, true)) {
                if (++m_showFree >= fr.dof) m_showFree = -1;
                m_showFreeFrom = GetTime();
            }
            if (button({m_panelX + half + 6, m_panelY, half, 26}, "Constrain the rest", false, true)) { autoConstrainSketch(); return; }
            m_panelY += 34;
        }
    }
    if (sk->rules.empty()) {
        if (m_tool == SketchTool::Rule) panelText("No constraints yet. Points you snap together while drawing get joined automatically.", col::subtle);
        return;
    }
    panelText("Constraints (click a mark in the sketch, Del removes it):", col::subtle);
    int shown = 0;
    for (size_t i = 0; i < sk->rules.size(); i++, shown++) {
        if (shown >= 40 && m_focusField != 900 + (int)i) continue;  // (the one being typed in needs its box)
        SketchRule& r = sk->rules[i];
        std::string words = ruleName(r.type);
        if (r.type == RuleType::Distance && r.refs.size() == 1) words = "Length";
        words += ": ";
        for (size_t j = 0; j < r.refs.size(); j++) words += (j ? ", " : "") + refWords(*sk, r.refs[j]);
        bool sel = (int)i == m_selRule;
        Rectangle row = {m_panelX - 4, m_panelY - 2, m_panelW + 8, 28};
        if (sel) DrawRectangleRec(row, Fade(col::highlight, 0.18f));
        bool hover = CheckCollisionPointRec(GetMousePosition(), row);
        if (hover && !sel) DrawRectangleRec(row, Fade(col::hover, 0.6f));
        if (hover) m_hoverRule = (int)i;
        Rectangle xr = {m_panelX + m_panelW - 20, m_panelY, 20, 24};
        if (r.driven) {
            std::string v = "(" + num(r.value) + ")";
            text(words.size() > 34 ? words.substr(0, 32) + "..." : words, m_panelX, m_panelY + 5, 12, col::text);
            text(v, m_panelX + m_panelW - 30 - textWidth(v, 13), m_panelY + 5, 13, col::subtle);
        } else if (ruleHasValue(r.type)) {
            // name on the left, value (a number or a formula) on the right, x to delete
            float fieldW = 92;
            const float wide = m_panelW - 26 - fieldW - 6;
            std::string shortWords = words;
            for (const char* drop : {" centre", " distance"})  // what goes without saying makes way for the second thing it measures to
                for (size_t at; textWidth(shortWords, 12) > wide && (at = shortWords.find(drop)) != std::string::npos;) shortWords.erase(at, std::strlen(drop));
            if (textWidth(shortWords, 12) > wide) {
                while (shortWords.size() > 3 && textWidth(shortWords + "...", 12) > wide) shortWords.pop_back();
                shortWords += "...";
            }
            text(shortWords, m_panelX, m_panelY + 5, 12, col::text);
            float tmp = r.value;
            m_fieldTarget = &r.value;
            bool ch = numberField(900 + (int)i, {m_panelX + m_panelW - 26 - fieldW, m_panelY, fieldW, 24}, tmp);
            m_fieldTarget = nullptr;
            if (ch) {
                if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; sk = currentSketch(); }
                // Always from the sketch as it was before the first digit: "2" on the way to "27.9" must not leave its mark.
                if (m_editRule == (int)i && m_editShapesWas.size() == sk->shapes.size()) sk->shapes = m_editShapesWas;
                if (m_firstSize == (int)i) scaleToFirst(*sk, tmp);
                SketchRule& rr = sk->rules[i];
                rr.value = std::max(0.0f, tmp);
                keepTyped(&rr.value);
                m_dirty = true;
                rebuild();
                if (!m_paramError.empty()) message(m_paramError);
            }
        } else {
            std::string shortWords = words.size() > 46 ? words.substr(0, 44) + "..." : words;
            text(shortWords, m_panelX, m_panelY + 5, 12, col::text);
        }
        if (closeButton(xr)) { deleteRule((int)i); return; }
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && GetMousePosition().x < xr.x - 100) m_selRule = (int)i;
        m_panelY += kRowH;
    }
    if (sk->rules.size() > 40) panelText("(more constraints not shown)", col::subtle);
    m_panelY += 6;
}

// ---------------------------------------------------------------------------
// The first dimension sets the size of the whole sketch
// ---------------------------------------------------------------------------
// Not when there is a part already: then the sketch was drawn to fit it.
bool App::firstSizeFits() const { return m_build.tris.empty() && m_firstScales; }

void App::startFirstSize(int index) {
    Feature* sk = currentSketch();
    if (!sk) return;
    m_firstSize = index;
    m_firstWas = *sk;
    m_firstWas.rules.erase(m_firstWas.rules.begin() + index);
    m_firstTarget = m_orbit.target();
    m_firstDistance = m_orbit.distance();
    message("The first dimension sets the size of the whole sketch. The next ones change only what they measure.");
}

// The view goes along, so the sketch stays where it is on the screen and only the numbers change.
void App::scaleToFirst(Feature& sk, float value) {
    if (m_firstSize < 0 || m_firstSize >= (int)sk.rules.size() || m_firstWas.id != sk.id) return;
    const SketchRule& r = sk.rules[m_firstSize];
    const float was = ruleShown(m_firstWas, r);
    if (value <= 0 || was <= 0) return;
    const float k = value / was;
    Feature big = m_firstWas;
    if (!scaleSketch(big, k)) return;
    sk.shapes = big.shapes;
    for (size_t i = 0, j = 0; i < sk.rules.size(); i++) {
        if ((int)i == m_firstSize) { sk.rules[i].labelOffset = Vector2Scale(m_editRuleWas.labelOffset, k); continue; }
        if (j < big.rules.size()) sk.rules[i] = big.rules[j++];
    }
    const Vector3 o = sk.plane.origin;
    m_orbit.setView(Vector3Add(o, Vector3Scale(Vector3Subtract(m_firstTarget, o), k)), m_orbit.yaw(), m_orbit.pitch(), m_firstDistance * k);
}

// ---------------------------------------------------------------------------
// What can still move
// ---------------------------------------------------------------------------
void App::autoConstrainSketch() {
    Feature* sk = currentSketch();
    if (!sk || sk->shapes.empty()) return;
    m_showFree = -1;
    Feature test = *sk;
    const AutoResult got = autoConstrain(test, 26 * pixelSize());
    if (got.left < 0) { message("This sketch is too big for that. Constrain it bit by bit, or split it in several sketches."); return; }
    if (!got.constraints && !got.dimensions) { message(got.left ? "Found nothing more to hold on to" : "Nothing can move already"); return; }
    beginChange();
    *currentSketch() = test;
    m_dirty = true;
    m_selRule = -1;
    rebuild();
    auto many = [](int n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
    std::string added = got.constraints ? many(got.constraints, "constraint") : "";
    if (got.dimensions) added += (added.empty() ? "" : " and ") + many(got.dimensions, "dimension");
    message("Added " + added + (got.left ? ". " + many(got.left, "thing") + " can still change." : ". Nothing can move now.") + " Ctrl+Z takes them away.");
}

// The thing that is shown moving, there and back, over the sketch as it is.
void App::drawFree(const Feature& sk) const {
    if (m_showFree < 0 || m_tool != SketchTool::Select || m_dragging) return;
    const SketchFreedom& fr = freedom(sk);
    if (!fr.valid || m_showFree >= fr.dof) return;
    const int steps = 12;
    const size_t key = m_freedomKey * 31 + (size_t)m_showFree * 7 + std::hash<float>{}(pixelSize());
    if (key != m_freePosesKey) {
        m_freePosesKey = key;
        m_freePoses.assign(2 * steps + 1, sk.shapes);
        for (int k = -steps; k <= steps; k++)
            if (k) freeMove(sk, m_showFree, 34 * pixelSize() * k / steps, m_freePoses[k + steps]);
    }
    const float t = (float)std::sin((GetTime() - m_showFreeFrom) * 3.2) * steps;
    const std::vector<Shape>& now = m_freePoses[std::clamp((int)std::lround(t) + steps, 0, 2 * steps)];
    const std::vector<Shape>& end = m_freePoses[2 * steps];
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p, 0.05f), cam); };
    for (size_t i = 0; i < now.size() && i < sk.shapes.size(); i++) {
        const Shape &a = sk.shapes[i], &b = end[i];  // only what moves
        bool still = a.pts.size() == b.pts.size() && a.w == b.w && a.h == b.h && a.diameter == b.diameter && a.rotation == b.rotation && a.bulges == b.bulges &&
                     Vector2Distance(a.pos, b.pos) < 1e-4f && Vector2Distance(a.pos2, b.pos2) < 1e-4f;
        for (size_t q = 0; still && q < a.pts.size(); q++) still = Vector2Distance(a.pts[q], b.pts[q]) < 1e-4f;
        if (still) continue;
        for (const Polygon2& l : shapeLoops(now[i], now))
            for (size_t q = 0; q + (shapeClosed(now[i]) ? 0 : 1) < l.size(); q++) DrawLineEx(scr(l[q]), scr(l[(q + 1) % l.size()]), 2, col::highlight);
    }
}

std::string App::freeWords(const Feature& sk) const {
    std::vector<Shape> to;
    const float most = std::max(1e-2f, pixelSize());
    if (!freeMove(sk, m_showFree, most, to)) return "";
    Feature moved = sk;
    moved.shapes = to;
    const std::vector<SketchEntity> a = sketchEntities(sk), b = sketchEntities(moved);
    std::vector<const SketchEntity*> points;
    std::string size;
    bool all = true, same = true;
    Vector2 way{};
    for (size_t i = 0; i < a.size() && i < b.size(); i++) {
        if (a[i].ref.kind == RefKind::Circle && std::fabs(a[i].r - b[i].r) > most * 0.05f && size.empty()) size = refWords(sk, a[i].ref);
        if (a[i].ref.kind != RefKind::Point) continue;
        const Vector2 d = Vector2Subtract(b[i].a, a[i].a);
        if (Vector2Length(d) < most * 0.05f) { all = false; continue; }
        if (points.empty()) way = d;
        same = same && Vector2Distance(d, way) < most * 0.05f;
        points.push_back(&a[i]);
    }
    const std::string where = std::fabs(way.y) < 0.05f * most ? "sideways" : std::fabs(way.x) < 0.05f * most ? "up and down" : "at a slant";
    if (points.empty()) return size.empty() ? "a shape can turn or change size" : "the size of " + size;
    if (all && same) return "everything can slide " + where;
    std::set<int> shapes;
    for (const SketchEntity* p : points) shapes.insert(p->ref.shape);
    if (points.size() == 1) return refWords(sk, points[0]->ref) + " can go " + where;
    if (points.size() == 2 && points[0]->ref.shape == points[1]->ref.shape && same) return "a side of " + refWords(sk, {points[0]->ref.shape, RefKind::Line, 0}).substr(0, refWords(sk, {points[0]->ref.shape, RefKind::Line, 0}).find(" side")) + " can go " + where;
    return refWords(sk, points[0]->ref) + (points.size() > 1 ? " and " + std::to_string(points.size() - 1) + " more" : "") + (same ? " can go " + where : " can move");
}
