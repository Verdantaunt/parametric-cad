// Picking single lines and points in a sketch, and what is done with them: Fusion lets go of one side of a rectangle
// without taking the rest along. The shapes themselves are cut up in SketchLines.cpp.

#include "App.h"
#include "Parameters.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {
const Shape* shapeOf(const Feature& sk, int id) {
    for (const Shape& s : sk.shapes)
        if (s.id == id) return &s;
    return nullptr;
}
}  // namespace

void App::clearPicked() {
    m_selectedShape = -1;
    m_selShapes.clear();
    m_selParts.clear();
}

// A click on something in the sketch with Select. add: Shift or Ctrl is down.
void App::pickPart(const SketchPart& part, bool add) {
    const bool single = part.what == SketchPart::Edge || part.what == SketchPart::Point;
    auto partsOf = [&](int id) { return std::count_if(m_selParts.begin(), m_selParts.end(), [&](const SketchRef& r) { return r.shape == id; }); };
    auto dropParts = [&](int id) { m_selParts.erase(std::remove_if(m_selParts.begin(), m_selParts.end(), [&](const SketchRef& r) { return r.shape == id; }), m_selParts.end()); };
    m_pickLater = false;
    if (!add) {
        if (m_selShapes.count(part.shape) && m_selShapes.size() > 1) {  // one of several: a drag takes them all, a click picks this one
            m_selectedShape = part.shape;
            m_pickLater = true;
            return;
        }
        clearPicked();
        m_selectedShape = part.shape;
        if (single) m_selParts.push_back(part.ref);
        return;
    }
    if (m_selShapes.empty() && m_selectedShape >= 0) m_selShapes.insert(m_selectedShape);
    const bool in = m_selShapes.count(part.shape) > 0;
    const auto had = std::find(m_selParts.begin(), m_selParts.end(), part.ref);
    if (!single || (in && !partsOf(part.shape))) {
        dropParts(part.shape);
        if (in) m_selShapes.erase(part.shape);
        else m_selShapes.insert(part.shape);
    } else if (had != m_selParts.end()) {
        m_selParts.erase(had);
        if (!partsOf(part.shape)) m_selShapes.erase(part.shape);
    } else {
        m_selParts.push_back(part.ref);
        m_selShapes.insert(part.shape);
    }
    m_selectedShape = m_selShapes.empty() ? -1 : m_selShapes.count(part.shape) ? part.shape : *m_selShapes.begin();
}

// The lines that are picked of a shape that has more than those. Empty: the whole shape (or nothing) is picked.
std::set<int> App::pickedLines(int id) const {
    std::set<int> out;
    const Feature* sk = m_doc.find(m_sketchId);
    const Shape* s = sk ? shapeOf(*sk, id) : nullptr;
    if (!s || !manyLines(*s) || !pickedShapes().count(id)) return out;
    for (const SketchRef& r : m_selParts)
        if (r.shape == id && (r.kind == RefKind::Line || (r.kind == RefKind::Circle && s->type == ShapeType::Polyline))) out.insert(r.index);
    return out;
}

// Only a corner or an end of it is picked, not the shape.
bool App::onlyPoints(int id) const {
    const Feature* sk = m_doc.find(m_sketchId);
    const Shape* s = sk ? shapeOf(*sk, id) : nullptr;
    if (!s || (!manyLines(*s) && s->pts.size() < 2)) return false;
    bool point = false;
    for (const SketchRef& r : m_selParts)
        if (r.shape == id) { if (r.kind != RefKind::Point) return false; point = true; }
    return point;
}

std::vector<CopyOf> App::pickedToCopy() const {
    std::vector<CopyOf> out;
    for (int id : pickedShapes()) out.push_back({id, pickedLines(id)});
    return out;
}

void App::deleteSelectedShape() {
    Feature* sk = currentSketch();
    if (!sk) return;
    const std::set<int> gone = pickedShapes();
    if (gone.empty()) {
        message(m_tool == SketchTool::Select ? "Nothing is selected. Click a line or a dimension, then press Del."
                                             : "Nothing is selected. Press Esc to put the tool away, click a line or a dimension, then press Del.");
        return;
    }
    std::map<int, std::set<int>> lines;
    std::set<int> whole;
    std::map<int, int> knots;  // a point of a spline
    int corners = 0, count = 0;
    for (int id : gone) {
        const Shape* s = shapeOf(*sk, id);
        if (!s) continue;
        if (onlyPoints(id)) {
            const auto r = std::find_if(m_selParts.begin(), m_selParts.end(), [&](const SketchRef& p) { return p.shape == id; });
            if (s->spline && (int)s->pts.size() > (s->closed ? 3 : 2)) knots[id] = r->index;
            else corners++;
        } else if (std::set<int> some = pickedLines(id); !some.empty()) {
            count += (int)some.size();
            lines[id] = some;
        } else {
            whole.insert(id);
            count++;
        }
    }
    if (lines.empty() && whole.empty() && knots.empty()) {
        if (corners) message("A corner goes away with its lines. Click a line to delete that one, or double-click for all of them.");
        return;
    }
    beginChange();
    sk = currentSketch();
    for (const auto& [id, some] : lines) takeOut(*sk, id, some, false);
    for (const auto& [id, at] : knots) {
        const Feature before = *sk;
        for (Shape& s : sk->shapes)
            if (s.id == id) { s.pts.erase(s.pts.begin() + at); s.exprs.clear(); s.numberNames.clear(); }
        carryRules(before, *sk, id, {id});
    }
    sk->shapes.erase(std::remove_if(sk->shapes.begin(), sk->shapes.end(), [&](const Shape& s) { return whole.count(s.id) > 0; }), sk->shapes.end());
    for (int id : whole) dropRulesFor(*sk, id);  // constraints on them go too
    sk->dims.erase(std::remove_if(sk->dims.begin(), sk->dims.end(), [&](const SketchDim& d) { return whole.count(d.shapeA) || whole.count(d.shapeB); }), sk->dims.end());
    m_selRule = -1;
    if (count > 1) message("Deleted " + std::to_string(count) + (lines.empty() ? " shapes" : " lines"));
    clearPicked();
    m_dirty = true;
    dropGoneNumbers(m_undo.back(), m_doc);
    rebuild();
}

void App::toggleConstruction() {
    Feature* sk = currentSketch();
    if (!sk) return;
    const std::set<int> which = pickedShapes();
    if (which.empty()) {  // nothing picked: for what is drawn from now on
        m_newConstruction = !m_newConstruction;
        message(m_newConstruction ? "Drawing construction lines now: helpers, never part of the solid. X again for normal lines" : "Drawing normal lines again");
        return;
    }
    beginChange();
    sk = currentSketch();
    bool normal = false;  // one that isn't: then all of them become helpers
    for (const Shape& s : sk->shapes) normal = normal || (which.count(s.id) && !s.construction);
    std::set<int> change;
    std::vector<int> apart;
    for (int id : which) {
        const std::set<int> some = pickedLines(id);
        if (some.empty()) { change.insert(id); continue; }
        for (int k : takeOut(*sk, id, some, true)) { change.insert(k); apart.push_back(k); }
    }
    for (Shape& s : sk->shapes)
        if (change.count(s.id)) s.construction = normal;
    if (!apart.empty()) {
        clearPicked();
        m_selShapes = change;
        m_selectedShape = apart[0];
        if (change.size() == 1) m_selShapes.clear();
    }
    m_dirty = true;
    message(normal ? "Construction: a helper, never part of the solid" : change.size() > 1 ? "Normal lines again" : "Normal line again");
    dropGoneNumbers(m_undo.back(), m_doc);
    rebuild();
}

// What is picked, for a constraint: in the order it was clicked. False when something in it can't be meant.
bool App::pickedRefs(std::vector<SketchRef>& out) const {
    out = m_selParts;
    const Feature* sk = m_doc.find(m_sketchId);
    if (!sk) return false;
    for (int id : pickedShapes()) {
        if (std::any_of(m_selParts.begin(), m_selParts.end(), [&](const SketchRef& r) { return r.shape == id; })) continue;
        const Shape* s = shapeOf(*sk, id);
        if (!s) continue;
        if (s->type == ShapeType::Circle) out.push_back({id, RefKind::Circle, 0});
        else if (s->type == ShapeType::Polyline && s->pts.size() == 1) out.push_back({id, RefKind::Point, 0});
        else if (s->type == ShapeType::Polyline && s->pts.size() == 2 && !s->closed) out.push_back({id, s->bulges.size() && std::fabs(s->bulges[0]) > 1e-5f ? RefKind::Circle : RefKind::Line, 0});
        else return false;
    }
    return !out.empty();
}

// The picked lines and points light up. (A whole shape is drawn in that colour by drawSketch.)
void App::drawPickedParts(const Feature& sk) const {
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p, 0.05f), cam); };
    for (const SketchRef& r : m_selParts) {
        Vector2 a, b;
        float rad;
        const Shape* s = shapeOf(sk, r.shape);
        if (!s) continue;
        if (r.kind == RefKind::Point && refPoint(sk, r, a)) {
            DrawCircleV(scr(a), 5, col::highlight);
        } else if (r.kind == RefKind::Line && refLine(sk, r, a, b)) {
            DrawLineEx(scr(a), scr(b), 2.5f, col::highlight);
        } else if (refCircle(sk, r, a, rad) && s->type == ShapeType::Polyline) {
            const int n = (int)s->pts.size();
            Vector2 last = s->pts[r.index];
            for (Vector2 q : arcPoints(last, s->pts[(r.index + 1) % n], s->bulges[r.index])) { DrawLineEx(scr(last), scr(q), 2.5f, col::highlight); last = q; }
        }
    }
}

// Bottom right: one or two picked things are measured, as in Fusion.
std::string App::pickedPartsInfo(const Feature& sk) const {
    if (m_selParts.empty() || m_selParts.size() > 2) return "";
    for (int id : pickedShapes())
        if (std::none_of(m_selParts.begin(), m_selParts.end(), [&](const SketchRef& r) { return r.shape == id; })) return "";
    const SketchRef &r = m_selParts[0], &q = m_selParts.back();
    Vector2 a, b, c, d;
    float rad;
    if (m_selParts.size() == 1) {
        const Shape* s = shapeOf(sk, r.shape);
        if (!s) return "";
        if (r.kind == RefKind::Point && refPoint(sk, r, a)) return "Point  |  X " + fmt(a.x) + "  Y " + fmt(a.y);
        if (r.kind == RefKind::Line && refLine(sk, r, a, b)) return "Line  |  Length " + fmt(Vector2Distance(a, b)) + " mm";
        if (s->type == ShapeType::Polyline && refCircle(sk, r, a, rad)) return "Arc  |  Radius " + fmt(rad) + " mm  |  Length " + fmt(rad * 4 * std::fabs(std::atan(s->bulges[r.index]))) + " mm";
        return "";
    }
    const bool line1 = refLine(sk, r, a, b), line2 = refLine(sk, q, c, d);
    if (line1 && line2) {
        const Vector2 u = Vector2Normalize(Vector2Subtract(b, a)), v = Vector2Normalize(Vector2Subtract(d, c));
        const float cross = u.x * v.y - u.y * v.x;
        if (std::fabs(cross) > 1e-3f) return "2 lines  |  Angle " + fmt(std::atan2(std::fabs(cross), std::fabs(Vector2DotProduct(u, v))) * RAD2DEG) + "\xC2\xB0";
        const Vector2 w = Vector2Subtract(c, a);
        return "2 lines  |  Distance " + fmt(std::fabs(u.x * w.y - u.y * w.x)) + " mm";
    }
    if (line1 != line2) {
        Vector2 p;
        if (!refPoint(sk, line1 ? q : r, p)) return "";
        if (line2) { a = c; b = d; }
        const Vector2 u = Vector2Normalize(Vector2Subtract(b, a)), w = Vector2Subtract(p, a);
        return "Point and line  |  Distance " + fmt(std::fabs(u.x * w.y - u.y * w.x)) + " mm";
    }
    if (refPoint(sk, r, a) && refPoint(sk, q, b))
        return "2 points  |  Distance " + fmt(Vector2Distance(a, b)) + " mm  |  X " + fmt(std::fabs(b.x - a.x)) + "  Y " + fmt(std::fabs(b.y - a.y));
    return "";
}
