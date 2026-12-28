// More drawing tools in a sketch: slots, the midpoint line, a circle that touches lines, points, Break, and Move/Copy.
// What a click does with them is here, and so is what they show while the mouse moves.

#include "App.h"
#include "Parameters.h"
#include "SketchEdit.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {
float crossOf(Vector2 a, Vector2 b) { return a.x * b.y - a.y * b.x; }

const Shape* shapeOf(const Feature& sk, int id) {
    for (const Shape& s : sk.shapes)
        if (s.id == id) return &s;
    return nullptr;
}

SketchRule ruleOf(RuleType t, std::vector<SketchRef> refs, float value = 0) {
    SketchRule r;
    r.type = t;
    r.refs = std::move(refs);
    r.value = value;
    return r;
}

const SketchRef kSide{kNewShape, RefKind::Line, 0}, kRound{kNewShape, RefKind::Circle, 0};
}  // namespace

bool App::slotTool() const {
    return m_tool == SketchTool::Slot || m_tool == SketchTool::SlotOverall || m_tool == SketchTool::SlotCentre || m_tool == SketchTool::SlotArc;
}

// One point is down and the next one makes a line with it: that lines up like any other line.
bool App::aimsLikeLine() const { return m_started && m_c3Pts.empty() && (m_tool == SketchTool::MidLine || (slotTool() && m_tool != SketchTool::SlotArc)); }

// The shape as it is now, with the mouse where it is. half: only its first line is there (a slot without its width yet).
bool App::drawnNow(Shape& s, bool& half) const {
    half = false;
    s = Shape{};
    bool hasA, hasB;
    const float a = std::fabs(typed(0, hasA)), b = std::fabs(typed(1, hasB));
    const float step = gridStep();
    if (m_tool == SketchTool::TanCircle) return tangentCircle(s);
    if (!m_started) return false;
    if (m_tool == SketchTool::Offset) {
        const Feature* sk = m_doc.find(m_sketchId);
        const float by = offsetBy();
        SketchRule r;
        if (!sk || std::fabs(by) < 1e-4f) return false;
        if (!m_offset.closed && (m_offsetWall || m_offset.outline)) {
            s.type = ShapeType::Offset;
            s.sourceShape = m_offset.shape;
            s.w = std::fabs(by) * (hasA ? 1 : 2);
            return true;
        }
        return makeOffset(*sk, m_offset, by, s, r) || outlineOffset(*sk, m_offset, by, s);
    }
    if (m_tool == SketchTool::Polygon) {
        const int n = std::clamp(hasB && b >= 3 ? (int)std::lround(b) : (int)std::lround(m_polySides), 3, 64);
        const Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        float size = hasA ? a : 2 * Vector2Length(d);
        if (size < 1e-4f) return false;
        s.type = ShapeType::Polygon;
        s.pos = m_start;
        s.sides = n;
        s.diameter = m_polyFlats ? size / std::cos(PI / n) : size;
        if (Vector2Length(d) > 1e-4f) s.rotation = std::atan2(d.y, d.x) * RAD2DEG - 90.0f + (m_polyFlats ? 180.0f / n : 0);
        return true;
    }
    const Vector2 second = m_c3Pts.empty() ? m_mouse2D : m_c3Pts[0];
    Vector2 way = Vector2Subtract(second, m_start);
    if (Vector2Length(way) < 1e-4f) { if (!hasA) return false; way = {1, 0}; }
    way = Vector2Normalize(way);
    if (m_tool == SketchTool::MidLine) {
        const float l = hasA ? a / 2 : Vector2Distance(second, m_start);
        if (l < 1e-4f) return false;
        s.pts = {Vector2Subtract(m_start, Vector2Scale(way, l)), Vector2Add(m_start, Vector2Scale(way, l))};
        return true;
    }
    if (m_tool == SketchTool::SlotArc) {
        half = m_c3Pts.size() < 2;
        const float bulge = m_c3Pts.empty() ? 0 : threePointBulge(m_start, m_c3Pts[0], half ? m_mouse2D : m_c3Pts[1]);
        Vector2 c;
        float r;
        s.pts = {m_start, second};
        s.bulges = {bulge};
        if (half) return true;
        if (std::fabs(bulge) < 1e-4f || !circleThrough3(m_start, m_c3Pts[0], m_c3Pts[1], c, r)) return false;
        float w = hasB ? b : 2 * std::fabs(Vector2Distance(m_mouse2D, c) - r);
        if (!hasB && step > 0 && !m_snapped) w = std::max(step, std::round(w / step) * step);
        if (w < 1e-3f || w / 2 > r - 1e-3f) return false;
        auto out = [&](Vector2 p, float by) { return Vector2Add(c, Vector2Scale(Vector2Subtract(p, c), (r + by) / r)); };
        const float cap = bulge > 0 ? 1.0f : -1.0f;
        s.pts = {out(m_start, w / 2), out(second, w / 2), out(second, -w / 2), out(m_start, -w / 2)};
        s.bulges = {bulge, cap, -bulge, cap};
        s.closed = true;
        return true;
    }
    if (!slotTool()) return false;  // rectangles, circles... are drawn elsewhere
    // straight slots
    half = m_c3Pts.empty() && !hasB;
    float l = hasA ? a : Vector2Distance(second, m_start) * (m_tool == SketchTool::SlotCentre ? 2 : 1);
    float w = hasB ? b : 2 * std::fabs(crossOf(way, Vector2Subtract(m_mouse2D, m_start)));
    if (!hasB && step > 0 && !m_snapped) w = std::max(step, std::round(w / step) * step);
    if (half) w = 0;
    Vector2 from = m_tool == SketchTool::SlotCentre ? Vector2Subtract(m_start, Vector2Scale(way, l / 2)) : m_start;
    if (m_tool == SketchTool::SlotOverall) {
        if (w > l - 1e-3f) { if (hasB) return false; w = l * 0.98f; }
        from = Vector2Add(from, Vector2Scale(way, w / 2));
        l -= w;
    }
    s.type = ShapeType::Slot;
    s.pos = from;
    s.pos2 = Vector2Add(from, Vector2Scale(way, l));
    s.diameter = w;
    return l > 1e-4f && (half || w > 1e-3f);
}

void App::drawNewShape(const Feature& sk) const {
    auto line = [&](Vector2 a, Vector2 b, Color c) { DrawLine3D(sk.plane.to3D(a, 0.05f), sk.plane.to3D(b, 0.05f), c); };
    Shape s;
    bool half;
    if (!drawnNow(s, half)) return;
    if (s.type == ShapeType::Slot) line(s.pos, s.pos2, half ? col::highlight : Fade(col::highlight, 0.4f));
    if (half && s.type == ShapeType::Slot) return;
    if (s.type == ShapeType::Offset) {
        for (const Polygon2& l : shapeLoops(s, sk.shapes))
            for (size_t i = 0; i < l.size(); i++) line(l[i], l[(i + 1) % l.size()], col::highlight);
        return;
    }
    const Polygon2 o = s.type == ShapeType::Polyline ? expandBulges(s.pts, s.bulges, s.closed) : shapeOutline(s);
    for (size_t i = 0; i + (shapeClosed(s) ? 0 : 1) < o.size(); i++) line(o[i], o[(i + 1) % o.size()], col::highlight);
    if (m_tool == SketchTool::MidLine) DrawSphere(sk.plane.to3D(m_start, 0.05f), pixelSize() * 3, col::highlight);
}

// A click (or Enter) while one of these tools draws.
void App::commitNewShape(bool fromEnter) {
    if (m_tool == SketchTool::Point) {
        if (fromEnter) return;
        keepHit();
        Shape s;
        s.pts = {m_mouse2D};
        addDrawn(s);
        return;
    }
    if (m_tool == SketchTool::TanCircle) { tangentClick(fromEnter); return; }
    if (m_tool == SketchTool::Offset) {
        if (m_started) commitOffset();
        else if (!fromEnter && m_offset) startOffset(m_offset.shape);
        else if (!fromEnter) message("Click a line or a shape to go beside");
        return;
    }
    if (!m_started) {
        if (fromEnter) return;
        m_start = m_mouse2D;
        m_started = true;
        m_c3Pts.clear();
        keepHit();
        return;
    }
    bool hasA, hasB, half;
    const float a = std::fabs(typed(0, hasA)), b = std::fabs(typed(1, hasB));
    Shape s;
    if (!drawnNow(s, half)) return;
    const bool placed = !hasA && m_aim.hit.kind != SnapHit::None;
    const bool first = m_c3Pts.empty();
    if (first && (slotTool() || m_tool == SketchTool::MidLine)) {
        if (m_tool != SketchTool::SlotArc) m_newRules.insert(m_newRules.end(), m_aim.rules.begin(), m_aim.rules.end());
        if (placed && m_tool != SketchTool::SlotOverall) keepHit();
    }
    if (half) {  // where its middle runs is settled: now how wide
        if (fromEnter && !hasA) return;
        if (m_tool == SketchTool::SlotArc) {
            if (!first && std::fabs(s.bulges[0]) < 1e-4f) return;
            m_c3Pts.push_back(m_mouse2D);
            if (first) return;
        } else {
            const Vector2 way = Vector2Normalize(Vector2Subtract(s.pos2, s.pos));
            const float l = Vector2Distance(s.pos, s.pos2);
            m_c3Pts.push_back(Vector2Add(m_start, Vector2Scale(way, m_tool == SketchTool::SlotCentre ? l / 2 : l)));
        }
        m_activeField = 1;
        return;
    }
    auto add = [&](RuleType t, std::vector<SketchRef> refs, float value = 0) { m_newRules.push_back(ruleOf(t, std::move(refs), value)); if (value > 0) keepFormula(m_newRules.back()); };
    const std::optional<SketchRef> on = !m_snapHits.empty() && m_snapHits[0].hasRef && Vector2Distance(m_snapHits[0].pos, m_start) < 1e-4f ? std::optional(m_snapHits[0].ref) : std::nullopt;
    const bool onPoint = on && (on->kind == RefKind::Point || on->kind == RefKind::Origin);
    switch (m_tool) {
    case SketchTool::Polygon:
        if (hasB) m_polySides = (float)s.sides;
        if (hasA && !m_polyFlats) add(RuleType::Diameter, {kRound}, a);
        if (hasA && m_polyFlats && s.sides % 2 == 0) add(RuleType::Distance, {kSide, {kNewShape, RefKind::Line, s.sides / 2}}, a);
        break;
    case SketchTool::MidLine:
        if (onPoint) add(RuleType::Midpoint, {*on, kSide});
        if (hasA) add(RuleType::Distance, {kSide}, a);
        break;
    case SketchTool::SlotArc: {
        const SketchRef outer{kNewShape, RefKind::Circle, 0}, cap{kNewShape, RefKind::Circle, 1}, inner{kNewShape, RefKind::Circle, 2}, cap2{kNewShape, RefKind::Circle, 3};
        add(RuleType::Concentric, {outer, inner});
        add(RuleType::Tangent, {outer, cap});
        add(RuleType::Tangent, {cap, inner});
        add(RuleType::Tangent, {inner, cap2});
        add(RuleType::Tangent, {cap2, outer});
        add(RuleType::Equal, {cap, cap2});
        if (hasB) add(RuleType::Diameter, {cap}, b);
        m_snapHits.clear();  // (its corners aren't where the clicks were)
        break;
    }
    default:
        if (m_tool == SketchTool::SlotCentre && onPoint) add(RuleType::Midpoint, {*on, kSide});
        if (m_tool == SketchTool::SlotOverall) m_snapHits.clear();
        if (hasA) add(RuleType::Distance, {kSide}, Vector2Distance(s.pos, s.pos2));
        if (hasB) add(RuleType::Diameter, {kRound}, b);
        break;
    }
    m_started = false;
    m_c3Pts.clear();
    m_fields[0].clear();
    m_fields[1].clear();
    m_activeField = 0;
    addDrawn(s);
}

// The number boxes beside it
void App::newShapeSizes(const std::function<void(int, Vector2, float, const char*, const char*)>& box) const {
    Shape s;
    bool half, has;
    if (!drawnNow(s, half)) return;
    const Camera cam = m_orbit.camera();
    const Feature* sk = m_doc.find(m_sketchId);
    auto screen = [&](Vector2 p) { return ui::toScreen(sk->plane.to3D(p, 0.05f), cam); };
    if (m_tool == SketchTool::Offset) {
        const Vector2 m = GetMousePosition();
        const bool wall = s.type == ShapeType::Offset && !m_offset.closed;
        box(0, {m.x, m.y - 34}, wall ? s.w : std::fabs(offsetBy()), "mm", wall ? "Wall" : "Offset");
        return;
    }
    if (m_tool == SketchTool::Polygon) {
        const Vector2 c = screen(s.pos);
        const float size = typed(0, has);
        box(0, {c.x - 46, c.y - 26}, has ? std::fabs(size) : m_polyFlats ? s.diameter * std::cos(PI / s.sides) : s.diameter, "mm", m_polyFlats ? "Across flats" : "Diameter");
        box(1, {c.x + 46, c.y - 26}, (float)s.sides, "", "Sides");
    } else if (m_tool == SketchTool::TanCircle) {
        const Vector2 c = screen(s.pos);
        if (m_tanLines.size() == 2) box(0, {c.x, c.y - 26}, s.diameter, "mm", "Diameter");
    } else if (m_tool == SketchTool::MidLine) {
        const Vector2 p = screen(s.pts[1]), q = screen(s.pts[0]), n = Vector2Normalize({q.y - p.y, p.x - q.x});
        box(0, Vector2Add(Vector2Lerp(p, q, 0.5f), Vector2Scale(n, n.y > 0 ? 30.0f : -30.0f)), Vector2Distance(s.pts[0], s.pts[1]), "mm", "");
    } else if (m_tool == SketchTool::SlotArc) {
        if (half) return;
        const Vector2 p = screen(m_c3Pts[1]);
        const float w = typed(1, has);
        box(1, {p.x, p.y - 34}, has ? std::fabs(w) : Vector2Distance(s.pts[0], s.pts[3]), "mm", "Width");
    } else {
        const Vector2 c = screen(Vector2Lerp(s.pos, s.pos2, 0.5f));
        const float l = Vector2Distance(s.pos, s.pos2) + (m_tool == SketchTool::SlotOverall ? s.diameter : 0);
        box(0, {c.x - (half ? 0 : 46), c.y - 34}, l, "mm", m_tool == SketchTool::SlotOverall ? "Whole length" : "Length");
        if (!half) box(1, {c.x + 46, c.y - 34}, s.diameter, "mm", "Width");
    }
}

// ---------------------------------------------------------------------------
// Offset: lines at a distance beside others
// ---------------------------------------------------------------------------
void App::offsetHover(const Feature& sk) {
    if (m_started) return;
    m_offset = OffsetPlan{};
    if (m_mouseOnPlane && mouseInViewport())
        if (const SketchPart p = pickSketchPart(sk); p.shape >= 0) m_offset = planOffset(sk, p.shape);
}

void App::startOffset(int shape) {
    const Feature* sk = currentSketch();
    if (!sk || !(m_offset = planOffset(*sk, shape))) return;
    m_started = true;
    m_fields[0].clear();
    m_activeField = 0;
}

float App::offsetBy() const {
    const Feature* sk = m_doc.find(m_sketchId);
    if (!sk || !m_offset) return 0;
    bool has;
    const float a = typed(0, has), to = offsetTo(*sk, m_offset, m_mouseRaw2D), side = to < 0 ? -1.0f : 1.0f;
    if (has) return a * side;
    const float step = gridStep();
    return step > 0 ? side * std::max(step, std::round(std::fabs(to) / step) * step) : to;
}

void App::commitOffset() {
    const Feature* sk = currentSketch();
    Shape s;
    bool half, has;
    typed(0, has);
    if (!sk || !drawnNow(s, half)) { message("It can't go that far to this side: a part of it would be gone"); return; }
    const bool outline = s.type == ShapeType::Offset, wall = outline && !m_offset.closed;
    if (wall && m_offset.from.size() > (size_t)std::max(1, segmentCount(*shapeOf(*sk, m_offset.shape)))) { message("A wall goes round one shape at a time. Extrude the lines as a thin wall instead: Extrude, then Thin."); return; }
    m_snapHits.clear();
    m_newRules.clear();
    if (!outline) {
        SketchRule r;
        makeOffset(*sk, m_offset, offsetBy(), s, r);
        r.value = std::fabs(r.value);
        if (has) keepFormula(r);
        m_newRules.push_back(r);
    }
    const int from = m_offset.shape;
    s.construction = !outline && shapeOf(*sk, from)->construction;
    m_started = false;
    m_fields[0].clear();
    m_offset = OffsetPlan{};
    const int id = addDrawn(s);
    if (wall)  // the line itself only guides the wall now
        for (Shape& o : currentSketch()->shapes)
            if (o.id == from) o.construction = true;
    if (wall) rebuild();
    setSketchTool(SketchTool::Select);
    m_selectedShape = id;
    if (outline && !wall) message("This far in some of the lines are gone, so it is one outline that follows the shape. Its lines can't be picked one by one.");
}

// ---------------------------------------------------------------------------
// A circle that touches two or three lines
// ---------------------------------------------------------------------------
bool App::tangentCircle(Shape& s) const {
    const Feature* sk = m_doc.find(m_sketchId);
    if (!sk || m_tanLines.size() < 2) return false;
    const Feature all = withPart(*sk, m_mouseRaw2D);
    struct L { Vector2 a, u, n; };
    std::vector<L> lines;
    Vector2 mid{};
    std::vector<SketchRef> refs = m_tanLines;
    std::vector<Vector2> at = m_tanAt;
    if (refs.size() == 2 && m_tanHoverOk && std::find(refs.begin(), refs.end(), m_tanHover) == refs.end()) { refs.push_back(m_tanHover); at.push_back(m_mouseRaw2D); }
    for (size_t k = 0; k < refs.size(); k++) {
        Vector2 a, b;
        if (!refLine(refs[k].shape >= kPartShape ? all : *sk, refs[k], a, b)) return false;
        const Vector2 u = Vector2Normalize(Vector2Subtract(b, a));
        lines.push_back({a, u, {-u.y, u.x}});
        mid = Vector2Add(mid, Vector2Scale(at[k], 1.0f / refs.size()));
    }
    s.type = ShapeType::Circle;
    auto side = [&](const L& l, Vector2 p) { return Vector2DotProduct(l.n, Vector2Subtract(p, l.a)) < 0 ? -1.0f : 1.0f; };
    if (lines.size() == 3) {
        // middle c and radius r with n . c - side * r = n . a for each
        double m[3][4];
        for (int i = 0; i < 3; i++) { m[i][0] = lines[i].n.x; m[i][1] = lines[i].n.y; m[i][2] = -side(lines[i], mid); m[i][3] = Vector2DotProduct(lines[i].n, lines[i].a); }
        auto det = [&](int p, int q, int r) {
            return m[0][p] * (m[1][q] * m[2][r] - m[1][r] * m[2][q]) - m[0][q] * (m[1][p] * m[2][r] - m[1][r] * m[2][p]) + m[0][r] * (m[1][p] * m[2][q] - m[1][q] * m[2][p]);
        };
        const double d = det(0, 1, 2);
        if (std::fabs(d) < 1e-6) return false;
        s.pos = {(float)(det(3, 1, 2) / d), (float)(det(0, 3, 2) / d)};
        s.diameter = (float)(2 * det(0, 1, 3) / d);
        return s.diameter > 1e-3f && s.diameter < 1e5f;
    }
    const L &p = lines[0], &q = lines[1];
    bool has;
    const float size = std::fabs(typed(0, has)), k = crossOf(p.u, q.u);
    if (std::fabs(k) < 1e-4f) {  // between two parallel lines: they decide the size
        const float gap = Vector2DotProduct(p.n, Vector2Subtract(q.a, p.a));
        const float on = Vector2DotProduct(p.n, Vector2Subtract(m_mouseRaw2D, p.a));
        s.pos = Vector2Add(m_mouseRaw2D, Vector2Scale(p.n, gap / 2 - on));
        s.diameter = std::fabs(gap);
        return s.diameter > 1e-3f;
    }
    const Vector2 x = Vector2Add(p.a, Vector2Scale(p.u, crossOf(Vector2Subtract(q.a, p.a), q.u) / k));
    const Vector2 way = Vector2Normalize(Vector2Add(Vector2Scale(p.n, side(p, m_mouseRaw2D)), Vector2Scale(q.n, side(q, m_mouseRaw2D))));
    const float perMm = std::fabs(Vector2DotProduct(p.n, way));  // radius for each mm away from the corner
    float r = has ? size / 2 : Vector2DotProduct(Vector2Subtract(m_mouseRaw2D, x), way) * perMm;
    if (const float step = gridStep(); !has && step > 0) r = std::max(step, std::round(2 * r / step) * step) / 2;
    if (r < 1e-3f || perMm < 1e-4f) return false;
    s.pos = Vector2Add(x, Vector2Scale(way, r / perMm));
    s.diameter = 2 * r;
    return true;
}

void App::tangentClick(bool fromEnter) {
    if (!fromEnter && m_tanHoverOk && m_tanLines.size() < 3 && std::find(m_tanLines.begin(), m_tanLines.end(), m_tanHover) == m_tanLines.end()) {
        m_tanLines.push_back(m_tanHover);
        m_tanAt.push_back(m_mouseRaw2D);
        m_started = m_tanLines.size() >= 2;  // (its size can be typed)
        if (m_tanLines.size() < 3) return;
    }
    Shape s;
    if (m_tanLines.size() < 2) { if (!fromEnter) message("Click a straight line that the circle should touch"); return; }
    if (!tangentCircle(s)) {
        if (m_tanLines.size() == 3) { m_tanLines.pop_back(); m_tanAt.pop_back(); message("No circle touches those three lines"); }
        return;
    }
    bool has;
    const float size = std::fabs(typed(0, has));
    m_snapHits.clear();
    m_newRules.clear();
    for (const SketchRef& l : m_tanLines) m_newRules.push_back(ruleOf(RuleType::Tangent, {l, kRound}));
    if (has && m_tanLines.size() == 2) { m_newRules.push_back(ruleOf(RuleType::Diameter, {kRound}, size)); keepFormula(m_newRules.back()); }
    m_tanLines.clear();
    m_tanAt.clear();
    m_started = false;
    m_fields[0].clear();
    addDrawn(s);
}

// ---------------------------------------------------------------------------
// What is under the mouse for the tools that work on lines
// ---------------------------------------------------------------------------
void App::lineToolHover(const Feature& sk) {
    m_tanHoverOk = false;
    m_breakShape = -1;
    if (m_tool == SketchTool::Offset) { offsetHover(sk); return; }
    if (!m_mouseOnPlane) return;
    const float px = pixelSize();
    SketchEntity e;
    Vector2 on;
    if (m_tool == SketchTool::TanCircle) {
        const Feature all = withPart(sk, m_mouseRaw2D);
        std::vector<SketchEntity> lines;
        for (const SketchEntity& x : sketchEntities(all))
            if (x.ref.kind == RefKind::Line) lines.push_back(x);
        if (nearestPart(all, lines, m_mouseRaw2D, px * 8, e, on)) { m_tanHover = e.ref; m_tanHoverOk = true; }
    } else if (m_tool == SketchTool::Break) {
        std::vector<SketchEntity> lines;
        for (const SketchEntity& x : sketchEntities(sk)) {
            const Shape* s = shapeOf(sk, x.ref.shape);
            if (s && lineCount(*s) > 0 && (x.ref.kind == RefKind::Line || (x.ref.kind == RefKind::Circle && s->type == ShapeType::Polyline))) lines.push_back(x);
        }
        if (!nearestPart(sk, lines, m_mouseRaw2D, px * 8, e, on)) return;
        m_breakShape = e.ref.shape;
        m_breakLine = e.ref.index;
        m_breakAt = on;
        float best = px * 14;  // where something crosses it, when that is close
        for (Vector2 c : sketchCrossings(sk)) {
            SketchEntity x;
            Vector2 y;
            if (Vector2Distance(c, on) < best && nearestPart(sk, {e}, c, 2e-2f, x, y)) { best = Vector2Distance(c, on); m_breakAt = c; }
        }
    }
}

void App::drawLineTools(const Feature& sk) const {
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p, 0.05f), cam); };
    for (const Shape& s : sk.shapes)  // a point on its own is a small cross
        if (s.type == ShapeType::Polyline && s.pts.size() == 1 && (!s.construction || m_showConstruction)) {
            const Vector2 p = scr(s.pts[0]);
            const Color c = pickedShapes().count(s.id) ? col::highlight : col::text;
            DrawLineEx({p.x - 6, p.y}, {p.x + 6, p.y}, 1.5f, c);
            DrawLineEx({p.x, p.y - 6}, {p.x, p.y + 6}, 1.5f, c);
        }
    if (m_tool == SketchTool::Pattern && m_spCircular) {
        const Vector2 p = scr(m_spCentre);
        DrawCircleLines((int)p.x, (int)p.y, 6, col::highlight);
        DrawCircleV(p, 2, col::highlight);
    }
    if (m_tool == SketchTool::TanCircle) {
        const Feature all = withPart(sk, m_mouseRaw2D);
        std::vector<SketchRef> refs = m_tanLines;
        if (m_tanHoverOk) refs.push_back(m_tanHover);
        for (const SketchRef& r : refs)
            if (Vector2 a, b; refLine(r.shape >= kPartShape ? all : sk, r, a, b)) DrawLineEx(scr(a), scr(b), 3, col::highlight);
    }
    if (m_tool == SketchTool::Offset && m_offset) {
        std::set<int> all{m_offset.shape};
        for (const SketchRef& r : m_offset.from) all.insert(r.shape);
        for (const Shape& s : sk.shapes)
            if (all.count(s.id))
                for (const Polygon2& l : shapeLoops(s, sk.shapes))
                    for (size_t i = 0; i + (shapeClosed(s) ? 0 : 1) < l.size(); i++) DrawLineEx(scr(l[i]), scr(l[(i + 1) % l.size()]), 3, m_started ? col::accent : col::highlight);
    }
    if (m_tool == SketchTool::Break && m_breakShape >= 0) {
        const Vector2 p = scr(m_breakAt);
        DrawLineEx({p.x - 6, p.y - 6}, {p.x + 6, p.y + 6}, 2, col::highlight);
        DrawLineEx({p.x - 6, p.y + 6}, {p.x + 6, p.y - 6}, 2, col::highlight);
    }
    if (m_tool == SketchTool::Fillet && m_filletOver >= 0 && m_cornerShape < 0)
        if (Vector2 a, b; refLine(sk, {m_filletOver, RefKind::Line, 0}, a, b)) DrawLineEx(scr(a), scr(b), 3, col::highlight);
    if (m_tool == SketchTool::Fillet && m_filletFirst >= 0)
        if (Vector2 a, b; refLine(sk, {m_filletFirst, RefKind::Line, 0}, a, b)) DrawLineEx(scr(a), scr(b), 3, col::accent);
}

void App::breakClick() {
    Feature* sk = currentSketch();
    if (!sk) return;
    if (m_breakShape < 0) { message("Click a line or an arc where it should be broken in two"); return; }
    Feature test = *sk;
    if (const std::string why = breakLine(test, m_breakShape, m_breakLine, m_breakAt); !why.empty()) { message(why); return; }
    beginChange();
    *currentSketch() = test;
    m_breakShape = -1;
    m_dirty = true;
    dropGoneNumbers(m_undo.back(), m_doc);
    rebuild();
    message("Broken in two there: each piece can be picked, moved and deleted on its own");
}

// The Trim tool with the button held down cuts away every piece the mouse runs over.
void App::updateTrimHold() {
    if (!m_trimHold) return;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) || m_mode != Mode::Sketch || m_tool != SketchTool::Trim) { m_trimHold = false; return; }
    const Vector2 mouse = GetMousePosition(), from = m_trimFrom;
    if (!mouseInViewport() || !m_mouseOnPlane || Vector2Distance(mouse, from) < 4) return;
    // a quick mouse jumps over lines between two frames: look all along its way
    const Vector2 now = m_mouseRaw2D;
    const float px = pixelSize();
    const int steps = std::clamp((int)(Vector2Distance(mouse, from) / 3), 1, 400);
    const Vector2 was = m_trimWas;
    for (int k = 1; k <= steps && m_trimHold; k++) {
        m_mouseRaw2D = Vector2Lerp(was, now, (float)k / steps);
        const Feature* sk = currentSketch();
        m_trimShape = sk ? trimPick(*sk, m_mouseRaw2D, px * 2) : -1;
        if (m_trimShape >= 0) sketchCommit(false);
    }
    m_mouseRaw2D = now;
    m_trimWas = now;
    m_trimFrom = mouse;
    m_trimShape = -1;
}

// ---------------------------------------------------------------------------
// Move / Copy
// ---------------------------------------------------------------------------
void App::startSketchMove() {
    const std::set<int> which = pickedShapes();
    if (which.empty()) { waitForShape(SketchWait::Move); return; }
    const Feature* sk = currentSketch();
    for (int id : which)
        if (const Shape* s = shapeOf(*sk, id); s && !s->link.empty()) { message("That lies on the part and moves with it. Break its link first."); return; }
    setSketchTool(SketchTool::Move);
    m_mvShapes = which;
    m_mvX = m_mvY = m_mvTurn = 0;
    m_mvSize = 100;
    m_mvFrom = false;
    Vector2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    for (const Shape& s : sk->shapes) {
        if (!which.count(s.id)) continue;
        for (const Polygon2& l : shapeLoops(s, sk->shapes))
            for (Vector2 p : l) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); }
        for (Vector2 p : shapeKeyPoints(s)) { lo = Vector2Min(lo, p); hi = Vector2Max(hi, p); }
    }
    m_mvPivot = Vector2Scale(Vector2Add(lo, hi), 0.5f);
    m_focusField = 9210;  // the X distance can be typed right away
    m_fieldBuf = "0";
    m_fieldFresh = true;
    m_focusFrame = m_frame;
    m_fieldUndoTaken = true;
}

std::vector<Shape> App::movedShapes(std::string& error) const {
    std::vector<Shape> out;
    const Feature* sk = m_doc.find(m_sketchId);
    Vector2 by{m_mvX, m_mvY};
    if (m_mvFrom) by = Vector2Subtract(m_mouse2D, m_mvAt);
    for (const Shape& s : sk->shapes) {
        if (!m_mvShapes.count(s.id)) continue;
        Shape m = s;
        if (std::fabs(m_mvSize - 100) > 1e-4f) m = scaleShape(m, m_mvPivot, m_mvSize / 100, error);
        if (error.empty() && std::fabs(m_mvTurn) > 1e-4f) m = rotateShape(m, m_mvPivot, m_mvTurn, error);
        if (!error.empty()) return {};
        if (Vector2Length(by) > 0) translateShape(m, by);
        out.push_back(m);
    }
    return out;
}

void App::moveClick() {
    if (!m_mvFrom) { m_mvFrom = true; m_mvAt = m_mouse2D; return; }
    m_mvX = m_mouse2D.x - m_mvAt.x;
    m_mvY = m_mouse2D.y - m_mvAt.y;
    m_mvFrom = false;
}

void App::applySketchMove() {
    Feature* sk = currentSketch();
    if (!sk) return;
    if (m_mvFrom) moveClick();
    std::string error;
    const std::vector<Shape> now = movedShapes(error);
    if (!error.empty()) { message(error); return; }
    const bool still = std::fabs(m_mvX) < 1e-5f && std::fabs(m_mvY) < 1e-5f && std::fabs(m_mvTurn) < 1e-4f && std::fabs(m_mvSize - 100) < 1e-4f;
    if (still) { message("Type how far to move it, or click a point on it and then where that should go"); return; }
    Feature test = *sk;
    int lost = 0;
    std::vector<int> made;
    if (m_mvCopy) made = addCopies(test, now, sk->rules, m_mvSize / 100);
    else lost = replaceMoved(test, now, m_mvSize / 100);
    const std::set<int> which = m_mvShapes;
    setSketchTool(SketchTool::Select);
    beginChange();
    *currentSketch() = test;
    clearPicked();
    if (m_mvCopy) m_selShapes.insert(made.begin(), made.end());
    else m_selShapes = which;
    m_selectedShape = m_selShapes.empty() ? -1 : *m_selShapes.begin();
    if (m_selShapes.size() == 1) m_selShapes.clear();
    m_dirty = true;
    dropGoneNumbers(m_undo.back(), m_doc);
    rebuild();
    message(m_mvCopy ? "Copied" : lost ? "Moved. " + std::to_string(lost) + (lost == 1 ? " constraint that held it in place is gone" : " constraints that held it in place are gone") : "Moved");
}

void App::drawSketchMove(const Feature& sk) const {
    std::string error;
    for (const Shape& m : movedShapes(error))
        for (const Polygon2& o : shapeLoops(m, sk.shapes))
            for (size_t i = 0; i + (shapeClosed(m) ? 0 : 1) < o.size(); i++)
                DrawLine3D(sk.plane.to3D(o[i], 0.05f), sk.plane.to3D(o[(i + 1) % o.size()], 0.05f), col::highlight);
    DrawSphere(sk.plane.to3D(m_mvPivot, 0.05f), pixelSize() * 3, col::accent);
}

// ---------------------------------------------------------------------------
// Fillet: a corner, or two separate lines that don't meet
// ---------------------------------------------------------------------------
namespace {
// Both lines run to where they would cross. at: where each was clicked, that side of the crossing stays.
std::string runTogether(Feature& sk, int one, Vector2 atOne, int two, Vector2 atTwo, Vector2& corner) {
    Vector2 a, b, c, d;
    if (!refLine(sk, {one, RefKind::Line, 0}, a, b) || !refLine(sk, {two, RefKind::Line, 0}, c, d)) return "Click two straight lines";
    const Vector2 u = Vector2Subtract(b, a), v = Vector2Subtract(d, c);
    const float k = crossOf(u, v);
    if (std::fabs(k) < 1e-5f * Vector2Length(u) * Vector2Length(v)) return "Those lines are parallel: they never meet in a corner";
    corner = Vector2Add(a, Vector2Scale(u, crossOf(Vector2Subtract(c, a), v) / k));
    const Feature before = sk;
    for (const auto& [id, at] : {std::pair<int, Vector2>{one, atOne}, {two, atTwo}})
        for (Shape& s : sk.shapes) {
            if (s.id != id) continue;
            const Vector2 way = Vector2Subtract(at, corner);
            const float p = Vector2DotProduct(Vector2Subtract(s.pts[0], corner), way), q = Vector2DotProduct(Vector2Subtract(s.pts[1], corner), way);
            if (std::max(p, q) <= 0) return "Click the lines on the side that should stay";
            s.pts[p > q ? 1 : 0] = corner;
        }
    carryRules(before, sk, one, {one});
    carryRules(before, sk, two, {two});
    return "";
}

int cornerNear(const Shape& s, Vector2 p) {
    int best = -1;
    for (int i = 0; i < (int)s.pts.size(); i++)
        if (best < 0 || Vector2Distance(s.pts[i], p) < Vector2Distance(s.pts[best], p)) best = i;
    return best;
}
}  // namespace

void App::filletClick() {
    Feature* sk = currentSketch();
    if (!sk) return;
    Feature test = *sk;
    int one = m_cornerShape, two = m_cornerShape2;
    Vector2 corner = m_cornerAt;
    if (one < 0) {
        if (m_filletOver < 0) { message("Click a corner, or two lines that don't meet"); return; }
        if (m_filletFirst < 0 || m_filletFirst == m_filletOver) { m_filletFirst = m_filletOver; m_filletAt = m_mouseRaw2D; return; }
        one = m_filletFirst;
        two = m_filletOver;
        if (const std::string why = runTogether(test, one, m_filletAt, two, m_mouseRaw2D, corner); !why.empty()) { message(why); return; }
    }

    // the next corner gets the size that was typed for the last one, and follows it, until another size is set in the panel
    float round;
    Vector2 lastAt{};
    bool follow = false;
    if (m_cornerRule.first == sk->id && m_cornerRule.second < (int)sk->rules.size() && m_cornerSet == m_cornerRadius) {
        const SketchRule& last = sk->rules[m_cornerRule.second];
        if (last.type == RuleType::Radius && !last.refs.empty() && refCircle(*sk, last.refs[0], lastAt, round)) {
            m_cornerRadius = last.value;
            follow = m_cornerChamfer != 1;
        }
    }
    m_cornerRadius = std::max(0.01f, m_cornerRadius);

    loosen(test, one);
    Shape* s = nullptr;
    const Shape* s2 = nullptr;
    for (Shape& o : test.shapes) {
        if (o.id == one) s = &o;
        if (o.id == two) s2 = &o;
    }
    if (!s) return;
    if (!s->link.empty() || (s2 && !s2->link.empty())) { message("That line lies on the part. Break its link first (click it, then Break link)"); return; }
    int vertex = cornerNear(*s, corner);
    const Feature apart = test;
    if (s2) {  // two separate lines meeting: join them into one, then round the corner
        Shape joined;
        vertex = joinLines(*s, vertex == 0 ? 0 : 1, *s2, cornerNear(*s2, corner) == 0 ? 0 : 1, joined);
        if (vertex < 0) { message("Those lines can't be joined"); return; }
        *s = joined;
        test.shapes.erase(std::remove_if(test.shapes.begin(), test.shapes.end(), [&](const Shape& o) { return o.id == two; }), test.shapes.end());
        test.dims.erase(std::remove_if(test.dims.begin(), test.dims.end(), [&](const SketchDim& d) { return d.shapeA == one || d.shapeB == one || d.shapeA == two || d.shapeB == two; }), test.dims.end());
        carryRules(apart, test, one, {one});
        Feature rest = apart;
        rest.rules = test.rules;
        carryRules(rest, test, two, {one});
    }
    keepWidths(test, one, vertex, 26 * pixelSize());
    const Feature before = test;
    for (Shape& o : test.shapes)
        if (o.id == one)
            if (const std::string why = filletCorner(o, vertex, m_cornerRadius, m_cornerChamfer == 1); !why.empty()) { message(why); return; }
    // rules on the lines stay (the corner itself is gone); a round corner stays smooth and gets its radius
    carryRules(before, test, one, {one});

    int typed = -1, last = -1;
    if (m_cornerChamfer != 1) {
        const int segs = segmentCount(*shapeOf(test, one));
        const SketchRef arc{one, RefKind::Circle, vertex};
        if (follow)
            for (int k = 0; k < (int)test.rules.size(); k++)
                if (Vector2 c; test.rules[k].type == RuleType::Radius && !test.rules[k].refs.empty() && refCircle(test, test.rules[k].refs[0], c, round) && Vector2Distance(c, lastAt) < 1e-2f) last = k;
        addSketchRule(test, ruleOf(RuleType::Tangent, {{one, RefKind::Line, (vertex + segs - 1) % segs}, arc}));
        addSketchRule(test, ruleOf(RuleType::Tangent, {{one, RefKind::Line, (vertex + 1) % segs}, arc}));
        if (last >= 0) addSketchRule(test, ruleOf(RuleType::Equal, {test.rules[last].refs[0], arc}));
        else addSketchRule(test, ruleOf(RuleType::Radius, {arc}, m_cornerRadius));
        for (int k = 0; last < 0 && k < (int)test.rules.size(); k++)
            if (test.rules[k].type == RuleType::Radius && !test.rules[k].refs.empty() && test.rules[k].refs[0] == arc) typed = k;
    }
    beginChange();
    sk = currentSketch();
    *sk = test;
    m_cornerRule = typed >= 0 ? std::pair(sk->id, typed) : last >= 0 ? std::pair(sk->id, last) : std::pair(-1, 0);
    m_cornerSet = m_cornerRadius;
    m_cornerShape = m_cornerVertex = m_cornerShape2 = m_cornerVertex2 = m_filletFirst = m_filletOver = -1;
    m_dirty = true;
    dropGoneNumbers(m_undo.back(), m_doc);
    rebuild();
    if (typed >= 0) focusRule(typed);  // the radius can be typed right away
}
