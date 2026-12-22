// Sketch rules (constraints) and driving dimensions between shapes: the tools that make them, their marks in
// the sketch, the list in the panel, and dragging that follows them. The maths is in SketchSolver.cpp.

#include "App.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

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

const char* kindName(int k) {
    static const char* names[] = {"Dimension", "Coincident", "Tangent", "Parallel", "Perpendicular", "Horizontal / vertical",
                                  "Equal", "Concentric", "Midpoint", "Symmetric", "Fix"};
    return k >= 0 && k < RkCount ? names[k] : "Rule";
}

}  // namespace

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
            if (circleLike(R[0])) return set(RuleType::Diameter, {R[0]}) ? 2 : -1;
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
        if (n < 3) return pointLike(R[n - 1]) && (n == 1 || !(R[0] == R[1])) ? 0 : -1;
        return n == 3 && set(RuleType::Symmetric, {R[0], R[1], R[2]}) ? 1 : -1;
    case RkFix:
        return n == 1 && set(RuleType::Fix, {R[0]}) ? 1 : -1;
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
        if (o.type == ShapeType::Polyline ? true : false) {}
        if (o.id == r.shape) { s = &o; break; }
    }
    if (!s) return "?";
    for (const Shape& o : sk.shapes) {
        if (o.type == s->type) nth++;
        if (o.id == s->id) break;
    }
    std::string name = std::string(s->type == ShapeType::Polyline ? "Line" : shapeTypeName(s->type)) + " " + std::to_string(nth);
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

void App::startRuleTool(int kind) {
    setSketchTool(SketchTool::Rule);
    m_ruleKind = std::clamp(kind, 0, (int)RkCount - 1);
    m_rulePicks.clear();
    m_selRule = -1;
}

const char* App::ruleHint() const {
    static std::string h;
    size_t n = m_rulePicks.size();
    switch (m_ruleKind) {
    case RkDimension:
        h = n == 0 ? "Dimension: click a line (length), a circle or arc (diameter), or two things (distance; two lines: angle)."
                   : "Click the second thing, or click empty space (Enter) to keep the length / diameter.";
        break;
    case RkCoincident: h = n == 0 ? "Coincident: click a point, then the point, line or circle it should sit on." : "Now click where the point goes: a point, a line or a circle."; break;
    case RkTangent: h = n == 0 ? "Tangent: click a line or circle, then a circle or arc it should touch smoothly." : "Now click the circle or arc (or line) to touch."; break;
    case RkParallel: h = n == 0 ? "Parallel: click two lines (an axis works too)." : "Now click the other line."; break;
    case RkPerpendicular: h = n == 0 ? "Perpendicular: click two lines (an axis works too)." : "Now click the other line."; break;
    case RkHorizVert: h = n == 0 ? "Horizontal / vertical: click a line, or two points to line them up." : "Now click the other point."; break;
    case RkEqual: h = n == 0 ? "Equal: click two lines (same length) or two circles (same size)." : "Now click the other one."; break;
    case RkConcentric: h = n == 0 ? "Concentric: click two circles or arcs to give them the same centre." : "Now click the other circle."; break;
    case RkMidpoint: h = n == 0 ? "Midpoint: click a point and the line whose middle it sits on." : "Now click the line (or the point)."; break;
    case RkSymmetric: h = n == 0 ? "Symmetric: click two points, then the line they mirror across." : n == 1 ? "Now click the other point." : "Now click the mirror line (or an axis)."; break;
    case RkFix: h = "Fix: click a point to hold it where it is."; break;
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
    if (mouseInViewport())
        for (const auto& [i, r] : m_ruleRects)
            if (CheckCollisionPointRec(mouse, r)) m_hoverRule = i;
    if (m_tool != SketchTool::Rule || !mouseInViewport()) return;
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk->plane.to3D(p), cam); };
    float bestPt = 10.0f, best = 8.0f;
    SketchRef found{};
    bool havePt = false, have = false;
    std::vector<SketchEntity> ents = sketchEntities(*sk);
    ents.push_back({{0, RefKind::Origin, 0}, {0, 0}, {0, 0}, 0});
    for (const SketchEntity& e : ents) {
        if (e.ref.kind == RefKind::Point || e.ref.kind == RefKind::Origin) {
            float d = Vector2Distance(scr(e.a), mouse);
            if (d < bestPt) { bestPt = d; found = e.ref; havePt = true; }
        }
    }
    if (!havePt) {
        for (const SketchEntity& e : ents) {
            float d = 1e9f;
            if (e.ref.kind == RefKind::Line) {
                Vector2 sa = scr(e.a), sb = scr(e.b), ab = Vector2Subtract(sb, sa);
                float t = Clamp(Vector2DotProduct(Vector2Subtract(mouse, sa), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-6f), 0, 1);
                d = Vector2Distance(mouse, Vector2Add(sa, Vector2Scale(ab, t)));
            } else if (e.ref.kind == RefKind::Circle && m_mouseOnPlane) {
                Vector2 dir = Vector2Subtract(m_mouseRaw2D, e.a);
                if (Vector2Length(dir) < 1e-6f) continue;
                Vector2 on = Vector2Add(e.a, Vector2Scale(Vector2Normalize(dir), e.r));
                d = Vector2Distance(scr(on), mouse);
            }
            if (d < best) { best = d; found = e.ref; have = true; }
        }
        if (!have && m_mouseOnPlane) {  // the axes, if nothing else is near
            float px = pixelSize();
            if (std::fabs(m_mouseRaw2D.y) < 6 * px) { found = {0, RefKind::AxisX, 0}; have = true; }
            else if (std::fabs(m_mouseRaw2D.x) < 6 * px) { found = {0, RefKind::AxisY, 0}; have = true; }
        }
    }
    if (havePt || have) {
        m_ruleHover = found;
        m_ruleHoverOk = true;
    }
}

bool App::ruleMarkClick() {
    if (m_mode != Mode::Sketch || m_hoverRule < 0) return false;
    Feature* sk = currentSketch();
    if (!sk || m_hoverRule >= (int)sk->rules.size()) return false;
    m_selRule = m_hoverRule;
    m_selectedShape = -1;
    m_selShapes.clear();
    if (ruleHasValue(sk->rules[m_selRule].type)) {  // a dimension: type the new value right away
        m_focusField = 900 + m_selRule;
        std::string key;
        auto* slot = exprSlot(m_doc, &sk->rules[m_selRule].value, key);
        m_fieldBuf = slot && slot->count(key) ? (*slot)[key] : num(sk->rules[m_selRule].value);
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        m_fieldUndoTaken = false;
    }
    return true;
}

void App::deleteRule(int index) {
    Feature* sk = currentSketch();
    if (!sk || index < 0 || index >= (int)sk->rules.size()) return;
    beginChange();
    sk = currentSketch();
    sk->rules.erase(sk->rules.begin() + index);
    m_selRule = -1;
    m_focusField = -1;
    m_dirty = true;
    rebuild();
}

void App::ruleClick(bool fromEnter) {
    Feature* sk = currentSketch();
    if (!sk) return;
    SketchRule r;
    if (fromEnter || !m_ruleHoverOk) {
        // an empty click (or Enter) finishes a rule that is already complete, like a line's length
        if (!m_rulePicks.empty() && resolveRule(m_ruleKind, m_rulePicks, *sk, r) == 2) {
        } else {
            if (!fromEnter) {
                if (!m_rulePicks.empty()) { m_rulePicks.clear(); message("Picks cleared. " + std::string(ruleHint())); }
                else message(ruleHint());
            }
            return;
        }
    } else {
        for (const SketchRef& p : m_rulePicks)
            if (p == m_ruleHover) return;  // the same thing twice: ignore
        m_rulePicks.push_back(m_ruleHover);
        int st = resolveRule(m_ruleKind, m_rulePicks, *sk, r);
        if (st < 0) {
            m_rulePicks.clear();
            message(std::string(kindName(m_ruleKind)) + " doesn't work on that. " + ruleHint());
            return;
        }
        if (st != 1) return;  // more clicks to come
    }
    m_rulePicks.clear();
    // values and which way round, from the sketch as it is now
    if (ruleHasValue(r.type)) {
        float m = ruleMeasure(*sk, r);
        r.flag = m < 0 ? -1 : 1;
        r.value = std::round(std::fabs(m) * 100) / 100;
        if (r.type == RuleType::Distance && r.value < 0.01f) { message("Those two are in the same place: no distance to keep"); return; }
    }
    if (r.type == RuleType::Tangent) {
        Vector2 a, b, c, c2;
        float rad, rad2;
        const SketchRef& l = lineLike(r.refs[0]) ? r.refs[0] : r.refs[1];
        const SketchRef& ci = lineLike(r.refs[0]) ? r.refs[1] : r.refs[0];
        if (lineLike(l) && lineLike(r.refs[0]) != lineLike(r.refs[1]) && refLine(*sk, l, a, b) && refCircle(*sk, ci, c, rad)) {
            Vector2 u = Vector2Subtract(b, a), w = Vector2Subtract(c, a);
            r.flag = u.x * w.y - u.y * w.x < 0 ? -1 : 1;
        } else if (refCircle(*sk, r.refs[0], c, rad) && refCircle(*sk, r.refs[1], c2, rad2)) {
            r.flag = Vector2Distance(c, c2) < std::max(rad, rad2) ? 1 : 0;  // one inside the other
        }
    }
    if (r.type == RuleType::Fix && !refPoint(*sk, r.refs[0], r.at)) return;
    // try it first: a rule that can't hold together with the others is not added
    Feature test = *sk;
    test.rules.push_back(r);
    if (!solveSketchRules(test)) {
        message("That rule fights the rules already there (too many rules). Delete one first, or pick something else.");
        return;
    }
    beginChange();
    sk = currentSketch();
    sk->rules.push_back(r);
    m_dirty = true;
    rebuild();
    int idx = (int)sk->rules.size() - 1;
    if (ruleHasValue(r.type)) {  // type the exact value right away
        m_selRule = idx;
        m_focusField = 900 + idx;
        m_fieldBuf = num(r.value);
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        m_fieldUndoTaken = true;
    }
    message(std::string(r.type == RuleType::Distance && r.refs.size() == 1 ? "Length" : ruleName(r.type)) + " added");
}

const SketchFreedom& App::freedom(const Feature& sk) const {
    // a cheap fingerprint of everything the answer depends on
    size_t h = sk.shapes.size() * 131 + sk.rules.size() * 7 + sk.dims.size() * 3 + (size_t)sk.id * 1000003;
    auto mix = [&](float v) { h ^= std::hash<float>{}(v) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    for (const Shape& s : sk.shapes) {
        mix((float)s.id); mix((float)s.type); mix(s.pos.x); mix(s.pos.y); mix(s.pos2.x); mix(s.pos2.y);
        mix(s.w); mix(s.h); mix(s.diameter); mix(s.rotation); mix((float)s.cons.size()); mix((float)s.exprs.size());
        for (Vector2 p : s.pts) { mix(p.x); mix(p.y); }
        for (float b : s.bulges) mix(b);
    }
    for (const SketchRule& r : sk.rules) {
        mix((float)r.type);
        for (const SketchRef& f : r.refs) { mix((float)f.shape); mix((float)f.kind); mix((float)f.index); }
    }
    if (h != m_freedomKey || m_freedomSketch != sk.id) {
        m_freedom = sketchFreedom(sk);
        m_freedomKey = h;
        m_freedomSketch = sk.id;
    }
    return m_freedom;
}

void App::autoCoincide(Feature& sk, int shapeId) {
    const Shape* s = nullptr;
    for (const Shape& o : sk.shapes)
        if (o.id == shapeId) s = &o;
    if (!s || s->construction) return;
    std::vector<SketchEntity> ents = sketchEntities(sk);
    for (const SketchEntity& mine : ents) {
        if (mine.ref.shape != shapeId || mine.ref.kind != RefKind::Point) continue;
        if (s->type == ShapeType::Rect && mine.ref.index == 4) continue;  // a rectangle's middle
        if (s->type == ShapeType::Polyline && s->pts.size() > 2 && mine.ref.index > 0 && mine.ref.index + 1 < (int)s->pts.size()) continue;
        SketchRef other{};
        bool found = false;
        if (Vector2Length(mine.a) < 1e-4f) { other = {0, RefKind::Origin, 0}; found = true; }
        for (const SketchEntity& e : ents) {
            if (found) break;
            if (e.ref.shape == shapeId || e.ref.kind != RefKind::Point) continue;
            if (Vector2Distance(e.a, mine.a) < 1e-4f) { other = e.ref; found = true; }
        }
        if (found) {
            SketchRule r;
            r.type = RuleType::Coincident;
            r.refs = {mine.ref, other};
            sk.rules.push_back(r);
        }
    }
}

bool App::dragWithRules(Feature& sk, int shapeId, int point, Vector2 target) {
    bool touched = false;
    for (const SketchRule& r : sk.rules)
        for (const SketchRef& f : r.refs)
            touched |= (f.kind == RefKind::Point || f.kind == RefKind::Line || f.kind == RefKind::Circle) && f.shape == shapeId;
    if (!touched) return false;
    solveSketchRules(sk, shapeId, point, target);
    return true;
}

// Marks next to the geometry for every rule (H, //, T...), dimension numbers, and what the rule tool has picked.
void App::drawRuleOverlay(const Feature& sk) const {
    m_ruleRects.clear();
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p), cam); };
    std::vector<SketchEntity> ents = sketchEntities(sk);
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
    if (focus >= 0 && focus < (int)sk.rules.size())
        for (const SketchRef& r : sk.rules[focus].refs) mark(r, hov, 3.0f);

    // where a rule's mark goes: next to its first thing; marks at the same place line up side by side
    std::map<std::pair<int, int>, int> stack;
    for (size_t i = 0; i < sk.rules.size(); i++) {
        const SketchRule& r = sk.rules[i];
        if (r.refs.empty()) continue;
        bool isDim = ruleHasValue(r.type);
        std::string label;
        Vector2 at{};
        SketchEntity e0, e1;
        bool have0 = find(r.refs[0], e0), have1 = r.refs.size() > 1 && find(r.refs[1], e1);
        if (!have0) continue;
        auto centreOf = [&](const SketchEntity& e) {
            if (e.ref.kind == RefKind::Line || e.ref.kind == RefKind::AxisX || e.ref.kind == RefKind::AxisY)
                return scr(Vector2Scale(Vector2Add(e.a, e.b), 0.5f));
            if (e.ref.kind == RefKind::Circle) return scr({e.a.x + e.r * 0.7071f, e.a.y + e.r * 0.7071f});
            return scr(e.a);
        };
        if (isDim) {
            label = num(r.value);
            if (r.type == RuleType::Angle) label += "\xC2\xB0";
            if (r.type == RuleType::Diameter) label = "\xC3\x98" + label;
            if (r.type == RuleType::Radius) label = "R" + label;
            Color dc = (int)i == focus ? hov : col::accent;
            if (r.type == RuleType::Distance && r.refs.size() == 1 && e0.ref.kind == RefKind::Line) {
                // a length: a dimension line beside the line, with end ticks
                Vector2 sa = scr(e0.a), sb = scr(e0.b), d = Vector2Subtract(sb, sa);
                float l = Vector2Length(d);
                Vector2 nrm = l > 1e-3f ? Vector2{-d.y / l * 16, d.x / l * 16} : Vector2{0, -16};
                Vector2 oa = Vector2Add(sa, nrm), ob = Vector2Add(sb, nrm);
                DrawLineEx(sa, Vector2Add(sa, Vector2Scale(nrm, 1.2f)), 1, Fade(dc, 0.7f));
                DrawLineEx(sb, Vector2Add(sb, Vector2Scale(nrm, 1.2f)), 1, Fade(dc, 0.7f));
                DrawLineEx(oa, ob, 1, dc);
                at = Vector2Scale(Vector2Add(oa, ob), 0.5f);
            } else if (r.type == RuleType::Diameter || r.type == RuleType::Radius) {
                Vector2 c = scr(e0.a), edge = centreOf(e0);
                DrawLineEx(c, edge, 1, dc);
                at = Vector2Add(edge, {10, -10});
            } else if (have1) {
                Vector2 a = centreOf(e0), b = centreOf(e1);
                if (pointLike(r.refs[0]) || circleLike(r.refs[0])) a = scr(e0.a);
                if (pointLike(r.refs[1]) || circleLike(r.refs[1])) b = scr(e1.a);
                if (lineLike(r.refs[1]) && (pointLike(r.refs[0]) || circleLike(r.refs[0]))) {
                    // from the point straight across to the line
                    Vector2 la = e1.a, lb = e1.b, ab = Vector2Subtract(lb, la);
                    float t = Vector2DotProduct(Vector2Subtract(e0.a, la), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-9f);
                    b = scr(Vector2Add(la, Vector2Scale(ab, t)));
                }
                float len = Vector2Distance(a, b);
                for (float t = 0; t < len; t += 7)
                    DrawLineEx(Vector2Lerp(a, b, t / len), Vector2Lerp(a, b, std::min(len, t + 4) / len), 1, dc);
                at = Vector2Scale(Vector2Add(a, b), 0.5f);
            } else {
                at = centreOf(e0);
            }
            float tw = textWidth(label, 12, Weight::Bold) + 10;
            Rectangle box = {at.x - tw / 2, at.y - 9, tw, 18};
            DrawRectangleRec(box, (int)i == focus ? Fade(col::highlight, 0.25f) : col::panel);
            DrawRectangleLinesEx(box, 1, dc);
            textCentered(label, box, 12, col::text, Weight::Bold);
            m_ruleRects.push_back({(int)i, box});
            continue;
        }
        if (r.type == RuleType::Coincident || r.type == RuleType::PointOnLine || r.type == RuleType::PointOnCircle) {
            // a small filled dot where they meet (listed in the panel, not clickable: the point drags)
            Vector2 p = scr(e0.a);
            DrawCircleV(p, (int)i == focus ? 4.5f : 3.0f, (int)i == focus ? hov : col::accent);
            continue;
        }
        Vector2 base = centreOf(e0);
        if (e0.ref.kind == RefKind::Point || e0.ref.kind == RefKind::Origin) base = Vector2Add(base, {10, -14});
        else if (e0.ref.kind == RefKind::Line) {
            Vector2 sa = scr(e0.a), sb = scr(e0.b), d = Vector2Subtract(sb, sa);
            float l = Vector2Length(d);
            if (l > 1e-3f) base = Vector2Add(base, {d.y / l * 13, -d.x / l * 13});
        }
        std::pair<int, int> cell = {(int)std::round(base.x / 12), (int)std::round(base.y / 12)};
        int k = stack[cell]++;
        label = ruleGlyph(r.type);
        if (r.type == RuleType::Fix) label = "F";
        float tw = std::max(16.0f, textWidth(label, 11, Weight::Bold) + 6);
        Rectangle box = {base.x - tw / 2 + k * (tw + 2), base.y - 8, tw, 16};
        DrawRectangleRec(box, (int)i == focus ? Fade(col::highlight, 0.35f) : col::panel);
        DrawRectangleLinesEx(box, 1, (int)i == focus ? hov : col::border);
        textCentered(label, box, 11, col::text, Weight::Bold);
        m_ruleRects.push_back({(int)i, box});
        // the other things of a two-part rule get the same mark, so you can see what goes with what
        for (size_t j = 1; j < r.refs.size(); j++) {
            SketchEntity ej;
            if (!find(r.refs[j], ej) || ej.ref.kind == RefKind::AxisX || ej.ref.kind == RefKind::AxisY) continue;
            if (r.type == RuleType::Symmetric && j == 2) continue;
            Vector2 b2 = centreOf(ej);
            if (ej.ref.kind == RefKind::Point || ej.ref.kind == RefKind::Origin) b2 = Vector2Add(b2, {10, -14});
            else if (ej.ref.kind == RefKind::Line) {
                Vector2 sa = scr(ej.a), sb = scr(ej.b), d = Vector2Subtract(sb, sa);
                float l = Vector2Length(d);
                if (l > 1e-3f) b2 = Vector2Add(b2, {d.y / l * 13, -d.x / l * 13});
            }
            std::pair<int, int> c2 = {(int)std::round(b2.x / 12), (int)std::round(b2.y / 12)};
            int k2 = stack[c2]++;
            Rectangle b = {b2.x - tw / 2 + k2 * (tw + 2), b2.y - 8, tw, 16};
            DrawRectangleRec(b, (int)i == focus ? Fade(col::highlight, 0.35f) : col::panel);
            DrawRectangleLinesEx(b, 1, (int)i == focus ? hov : col::border);
            textCentered(label, b, 11, col::text, Weight::Bold);
            m_ruleRects.push_back({(int)i, b});
        }
    }
}

// The RULES part of the sketch panel: how free the sketch still is, and every rule with its value.
void App::rulePanel(Feature* sk) {
    if (!sk) return;
    if (m_tool == SketchTool::Rule) {
        panelText(ruleHint(), col::text);
        m_panelY += 4;
    }
    const SketchFreedom& fr = freedom(*sk);
    bool any = !sk->rules.empty();
    for (const Shape& s : sk->shapes) any |= !s.cons.empty();
    if (fr.valid && (any || m_tool == SketchTool::Rule)) {
        std::string t = fr.dof == 0 ? "Fully constrained: nothing can move." :
                        std::to_string(fr.dof) + (fr.dof == 1 ? " degree" : " degrees") + " of freedom left (blue shapes can still move).";
        panelText(t.c_str(), fr.dof == 0 ? col::ok : col::subtle);
    }
    if (sk->rules.empty()) {
        if (m_tool == SketchTool::Rule) panelText("No rules yet. Points you snap together while drawing get joined automatically.", col::subtle);
        return;
    }
    panelText("Rules (click a mark in the sketch, Del removes it):", col::subtle);
    int shown = 0;
    for (size_t i = 0; i < sk->rules.size() && shown < 40; i++, shown++) {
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
        if (ruleHasValue(r.type)) {
            // name on the left, value (a number or a formula) on the right, x to delete
            float fieldW = 92;
            std::string shortWords = words.size() > 34 ? words.substr(0, 32) + "..." : words;
            text(shortWords, m_panelX, m_panelY + 5, 12, col::text);
            float tmp = r.value;
            m_fieldTarget = &r.value;
            bool ch = numberField(900 + (int)i, {m_panelX + m_panelW - 26 - fieldW, m_panelY, fieldW, 24}, tmp);
            m_fieldTarget = nullptr;
            if (ch) {
                if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; sk = currentSketch(); }
                SketchRule& rr = sk->rules[i];
                rr.value = std::max(0.0f, tmp);
                if (m_hasPendingExpr) {
                    std::string key;
                    if (auto* slot = exprSlot(m_doc, &rr.value, key)) {
                        if (m_pendingExpr.empty()) slot->erase(key);
                        else (*slot)[key] = m_pendingExpr;
                    }
                    m_hasPendingExpr = false;
                }
                m_dirty = true;
                rebuild();
                if (!m_paramError.empty()) message(m_paramError);
            }
        } else {
            std::string shortWords = words.size() > 46 ? words.substr(0, 44) + "..." : words;
            text(shortWords, m_panelX, m_panelY + 5, 12, col::text);
        }
        if (button(xr, "x", false, true)) { deleteRule((int)i); return; }
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && GetMousePosition().x < xr.x - 100) m_selRule = (int)i;
        m_panelY += 30;
    }
    if (sk->rules.size() > 40) panelText("(more rules not shown)", col::subtle);
    m_panelY += 6;
}
