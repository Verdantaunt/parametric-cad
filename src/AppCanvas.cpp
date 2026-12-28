// What is shown and typed in the 3D view itself: the drag arrow with its number, the sizes beside the line or
// shape being drawn, the faces a feature made, and what is selected.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

using namespace ui;

// ---------------------------------------------------------------------------
// The arrow of the open dialog, and its number
// ---------------------------------------------------------------------------
float& App::arrowValue(Feature& f, const char*& key) {
    if (f.type == FeatureType::EdgeFillet) { key = "edgeSize"; return f.edgeSize; }
    key = "distance";
    return f.distance;
}

bool App::dragArrow(Vector2& tip, Vector2& handle, Vector2& dir, float& pxPerMm) const {
    if (m_mode != Mode::EditFeature) return false;
    const Feature* f = m_doc.find(m_featureId);
    if (!f || toolKind(*f) != ToolKind::None) return false;  // (those have arrows of their own)
    Camera cam = m_orbit.camera();
    if (f->type == FeatureType::EdgeFillet) {  // from the middle of the edge picked last, towards where the rounding goes
        if (f->edges.empty()) return false;
        const EdgeRef& e = f->edges.back();
        Vector3 n = Vector3Add(e.n1, e.n2);
        if (Vector3Length(n) < 1e-3f) return false;
        n = Vector3Scale(Vector3Normalize(n), e.concave ? 1.0f : -1.0f);
        Vector3 mid = Vector3Scale(Vector3Add(e.a, e.b), 0.5f);
        Vector2 a = ui::toScreen(mid, cam), v = Vector2Subtract(ui::toScreen(Vector3Add(mid, n), cam), a);
        float whole = 1.0f / pixelSize();  // pixels per mm when the arrow lies flat on the screen
        pxPerMm = Vector2Length(v);
        if (pxPerMm < whole * 0.25f) {  // it points almost at the viewer: drag sideways instead
            dir = {1, 0};
            pxPerMm = whole;
        } else {
            dir = Vector2Scale(v, 1.0f / pxPerMm);
        }
        tip = a;
        handle = Vector2Add(a, Vector2Scale(dir, 34 + std::max(0.0f, f->edgeSize) * pxPerMm));
        return true;
    }
    Vector3 a, b;
    float side = 1;
    if ((f->type == FeatureType::PressPull || f->type == FeatureType::Thicken) && !f->edges.empty()) {  // from the picked face
        Vector3 n = Vector3Normalize(f->edges[0].n1);
        a = Vector3Add(f->edges[0].a, Vector3Scale(n, f->distance));
        b = Vector3Add(a, n);
        side = f->distance >= 0 ? 1.0f : -1.0f;
    } else if (f->type == FeatureType::Emboss && !f->edges.empty() && f->sketchId >= 0) {
        const Vector3 n = Vector3Scale(Vector3Normalize(f->edges[0].n1), f->cut ? -1.0f : 1.0f);
        a = Vector3Add(f->edges[0].a, Vector3Scale(n, f->distance));
        b = Vector3Add(a, n);
    } else if (f->type == FeatureType::Construct && f->conKind == ConKind::OffsetPlane) {  // from the middle of the plane
        const ConGeom* g = conGeom(f->id);
        Vector3 c[4];
        if (!g || !conPlaneRect(*g, c)) return false;
        a = Vector3Scale(Vector3Add(c[0], c[2]), 0.5f);
        b = Vector3Add(a, g->plane.n);
        side = f->distance >= 0 ? 1.0f : -1.0f;
    } else if (f->type == FeatureType::Extrude && !f->extent) {
        const Feature* sk = m_doc.find(f->sketchId);
        if (!sk) return false;
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (!featureRegion(*sk, *f, outer, holes) || outer.empty()) return false;
        Vector2 c{};
        for (Vector2 q : outer) c = Vector2Add(c, q);
        c = Vector2Scale(c, 1.0f / outer.size());
        float d = f->symmetric ? std::fabs(f->distance) : f->distance;
        float grow = f->symmetric && f->distance < 0 ? -1.0f : 1.0f;
        a = sk->plane.to3D(c, f->startOffset + d);
        b = sk->plane.to3D(c, f->startOffset + d + grow);
        side = d >= 0 ? 1.0f : -1.0f;  // the arrow points the way the extrude grows (towards the far end)
    } else if (Vector3 out; f->type == FeatureType::Flange && flangeArrow(*f, a, out)) {
        b = Vector3Add(a, out);
    } else {
        return false;
    }
    tip = ui::toScreen(a, cam);
    Vector2 v = Vector2Subtract(ui::toScreen(b, cam), tip);
    pxPerMm = Vector2Length(v);
    if (pxPerMm < 0.05f) return false;  // looking straight down the arrow
    dir = Vector2Scale(v, 1.0f / pxPerMm);
    handle = Vector2Add(tip, Vector2Scale(dir, 56 * side));
    return true;
}

// The box with the number, to the right of the arrow and clear of the dialog and the edges of the view.
bool App::arrowBox(Rectangle& r) const {
    Vector2 tip, handle, dir;
    float ppm;
    if (!dragArrow(tip, handle, dir, ppm)) return false;
    r = {handle.x + 30, handle.y - 13, 104, 26};
    float right = (panelVisible() ? m_dialogRect.x : (float)ui::screenW()) - r.width - 10;
    if (r.x > right) r.x = std::max((float)kViewLeft + 10, std::min(right, handle.x - 30 - r.width));
    r.x = std::max(r.x, (float)kPanelLeft + 10);
    if (CheckCollisionRecs(r, cubeRect())) r.x = std::max((float)kPanelLeft + 10, std::min(handle.x - 30, cubeRect().x - 10) - r.width);
    r.y = std::clamp(r.y, (float)kToolbarH + 8, (float)ui::screenH() - kStatusH - r.height - 8);
    return true;
}

void App::valueBox(Rectangle r, const std::string& value, const char* unit, bool focused, bool selected) const {
    m_valueBoxes.push_back(r);
    DrawRectangleRec(r, col::field);
    DrawRectangleLinesEx(r, focused ? 2.0f : 1.0f, focused ? col::accent : col::border);
    float w = textWidth(value, 14), y = r.y + (r.height - 14) / 2 - 1;
    if (focused && selected) DrawRectangleRec({r.x + 6, r.y + 4, w + 4, r.height - 8}, col::fieldSelect);
    text(value, r.x + 8, y, 14, col::text);
    if (focused && !selected && std::fmod(GetTime(), 1.0) < 0.5) DrawRectangleRec({r.x + 10 + (m_focusField >= 0 ? caretX(value, 14) : w), r.y + 5, 1, r.height - 10}, col::text);
    text(unit, r.x + 14 + w, y, 14, col::subtle);
}

void App::drawArrow() {
    const Feature* f = m_doc.find(m_featureId);
    Vector2 tip, handle, dir;
    float ppm;
    if (!f || !dragArrow(tip, handle, dir, ppm)) return;
    const char* key = "";
    float value = arrowValue(*m_doc.find(m_featureId), key);
    Camera cam = m_orbit.camera();
    if (f->type != FeatureType::EdgeFillet) {
        // a dimension line from where it starts to where it ends
        float d = f->symmetric ? std::fabs(value) : value;
        Vector2 from = Vector2Subtract(tip, Vector2Scale(dir, d * ppm));
        if (isFaceFeature(f->type)) from = ui::toScreen(f->edges[0].a, cam);
        if (Vector2Distance(from, tip) > 4 && f->type != FeatureType::Flange) {
            Vector2 n = {-dir.y, dir.x};
            DrawLineEx(from, tip, 1.0f, col::text);
            for (Vector2 p : {from, tip}) DrawLineEx(Vector2Subtract(p, Vector2Scale(n, 5)), Vector2Add(p, Vector2Scale(n, 5)), 1.0f, col::text);
        }
    }
    bool hot = m_arrowDrag || Vector2Distance(GetMousePosition(), handle) < 16;
    Color c = hot ? col::highlight : col::accent;
    Vector2 u = Vector2Normalize(Vector2Subtract(handle, tip)), n = {-u.y, u.x};
    Vector2 back = Vector2Subtract(handle, Vector2Scale(u, 13));
    if (f->type == FeatureType::EdgeFillet) DrawLineEx(tip, back, 1.0f, col::text);  // from the edge
    DrawLineEx(f->type == FeatureType::EdgeFillet ? Vector2Subtract(handle, Vector2Scale(u, 28)) : tip, back, hot ? 4.0f : 3.0f, c);
    DrawTriangle(handle, Vector2Add(back, Vector2Scale(n, 7)), Vector2Subtract(back, Vector2Scale(n, 7)), c);
    DrawTriangle(handle, Vector2Subtract(back, Vector2Scale(n, 7)), Vector2Add(back, Vector2Scale(n, 7)), c);

    Rectangle box;
    if (!arrowBox(box)) return;
    bool focused = m_focusField == 1;  // field 1 is this number in the dialog too: what is typed shows in both
    std::string shown = focused ? m_fieldBuf : fmt(value);
    box.width = std::max(box.width, textWidth(shown, 14) + 46);
    const bool unit = std::none_of(shown.begin(), shown.end(), [](unsigned char c) { return std::isalpha(c) || c == '"'; });  // ("2 cm" says it itself)
    valueBox(box, shown, unit ? "mm" : "", focused, m_fieldFresh);
}

// ---------------------------------------------------------------------------
// Sketch: the sizes of what is being drawn, beside it. Typing goes into the blue one, Tab goes to the other.
// ---------------------------------------------------------------------------
void App::drawSketchSizes() {
    const Feature* sk = currentSketch();
    if (!sk || !m_mouseOnPlane) return;
    bool hasA, hasB;
    float a = typed(0, hasA), b = typed(1, hasB);
    Camera cam = m_orbit.camera();
    auto screen = [&](Vector2 p) { return ui::toScreen(sk->plane.to3D(p, 0.05f), cam); };
    auto box = [&](int field, Vector2 at, float live, const char* unit, const char* name) {
        bool on = field == m_activeField;
        std::string v = !m_fields[field].empty() ? m_fields[field] : fmt(live);
        if (std::any_of(v.begin(), v.end(), [](unsigned char c) { return std::isalpha(c) || c == '"'; })) unit = "";  // ("2 cm" says it itself)
        float w = textWidth(v, 14) + textWidth(unit, 14) + 24;
        w = std::max(w, 76.0f);
        Rectangle r = {at.x - w / 2, at.y - 13, w, 26};
        float right = panelVisible() ? m_dialogRect.x : (float)ui::screenW();
        r.x = std::clamp(r.x, (float)kViewLeft + 6, right - w - 6);
        r.y = std::clamp(r.y, (float)kToolbarH + 6, (float)ui::screenH() - kStatusH - 32);
        valueBox(r, v, unit, on, m_fields[field].empty());
        if (name[0]) text(name, r.x + 2, r.y - 15, 11, col::subtle);
    };
    Vector2 d = Vector2Subtract(m_mouse2D, m_start);
    float sx = d.x < 0 ? -1.0f : 1.0f, sy = d.y < 0 ? -1.0f : 1.0f;
    if (m_tool == SketchTool::Line && !m_linePts.empty()) {
        Vector2 from = m_linePts.back(), to = sketchPoint(), v = Vector2Subtract(to, from);
        float len = Vector2Length(v);
        if (len < 1e-4f) return;
        Vector2 s0 = screen(from), s1 = screen(to), u = Vector2Subtract(s1, s0);
        float px = Vector2Length(u);
        if (px < 1) return;
        u = Vector2Scale(u, 1.0f / px);
        Vector2 n = {-u.y, u.x};
        float turn = std::fabs(std::atan2(v.y, v.x)) * RAD2DEG;
        // the angle, from flat round to the line
        float r = std::min(len, 90 * pixelSize());
        Vector2 last{};
        for (int i = 0; i <= 24; i++) {
            float t = turn * DEG2RAD * i / 24;
            Vector2 p = screen(Vector2Add(from, {r * std::cos(t), (v.y < 0 ? -r : r) * std::sin(t)}));
            if (i) DrawLineEx(last, p, 1.0f, col::subtle);
            last = p;
        }
        DrawLineEx(s0, screen(Vector2Add(from, {r, 0})), 1.0f, Fade(col::subtle, 0.6f));
        // the length goes on the side of the line away from the angle
        Vector2 flat = Vector2Subtract(screen(Vector2Add(from, {r, 0})), s0);
        if (Vector2DotProduct(n, flat) > 0) n = Vector2Negate(n);
        if (std::fabs(v.y) < 1e-4f) n = {0, 1};
        float half = 24 + 26 * std::fabs(n.x);
        box(0, Vector2Add(Vector2Lerp(s0, s1, 0.5f), Vector2Scale(n, half)), len, "mm", "");
        float mid = turn * DEG2RAD / 2, rr = r + 46 * pixelSize();
        Vector2 at = screen(Vector2Add(from, {rr * std::cos(mid), (v.y < 0 ? -rr : rr) * std::sin(mid)}));
        if (turn < 12) at = Vector2Add(s0, {58, v.y < 0 ? 34.0f : -34.0f});  // too narrow to sit inside
        box(1, at, turn, "\xC2\xB0", "");
    } else if ((m_tool == SketchTool::Rect || m_tool == SketchTool::RectCenter) && m_started) {
        bool centre = m_tool == SketchTool::RectCenter;
        float w = hasA ? std::fabs(a) : (centre ? 2 : 1) * std::fabs(d.x);
        float h = hasB ? std::fabs(b) : centre ? (hasA ? w : 2 * std::fabs(d.y)) : std::fabs(d.y);
        Vector2 mid = centre ? m_start : Vector2{m_start.x + sx * w / 2, m_start.y + sy * h / 2};
        Vector2 c = screen(mid), below = screen({mid.x, mid.y - sy * h / 2}), beside = screen({mid.x + sx * w / 2, mid.y});
        auto out = [&](Vector2 p, float by) { Vector2 v = Vector2Subtract(p, c); float l = Vector2Length(v); return l < 1 ? Vector2Add(p, {0, by}) : Vector2Add(p, Vector2Scale(v, by / l)); };
        box(0, out(below, 24), w, "mm", "");
        box(1, out(beside, 52), h, "mm", "");
    } else if (m_tool == SketchTool::Circle && m_started) {
        float dia = hasA ? std::fabs(a) : 2 * Vector2Length(d);
        Vector2 u = Vector2Length(d) > 1e-4f ? Vector2Normalize(d) : Vector2{1, 0};
        DrawLineEx(screen(Vector2Subtract(m_start, Vector2Scale(u, dia / 2))), screen(Vector2Add(m_start, Vector2Scale(u, dia / 2))), 1.0f, col::subtle);
        Vector2 c = screen(m_start);
        box(0, {c.x, c.y - 26}, dia, "mm", "Diameter");
    } else if (m_tool == SketchTool::Circle2 && m_started) {
        Vector2 c = screen(Vector2Add(m_start, Vector2Scale(d, 0.5f)));
        box(0, {c.x, c.y - 26}, hasA ? std::fabs(a) : Vector2Length(d), "mm", "Diameter");
    } else if (slotTool() || m_tool == SketchTool::Polygon || m_tool == SketchTool::MidLine || m_tool == SketchTool::TanCircle || m_tool == SketchTool::Offset) {
        newShapeSizes(box);
    } else if (m_tool == SketchTool::Ellipse && m_started) {
        Vector2 far = m_c3Pts.empty() ? m_mouse2D : m_c3Pts[0];
        Vector2 axis = Vector2Distance(m_start, far) > 1e-4f ? Vector2Normalize(Vector2Subtract(far, m_start)) : Vector2{1, 0};
        float w = hasA ? std::fabs(a) : 2 * Vector2Distance(m_start, far);
        float h = hasB ? std::fabs(b) : m_c3Pts.empty() ? w / 2 : 2 * std::fabs(Vector2DotProduct(d, {-axis.y, axis.x}));
        Vector2 c = screen(m_start);
        box(0, {c.x - 46, c.y - 34}, w, "mm", "Width");
        box(1, {c.x + 46, c.y - 34}, h, "mm", "Height");
    }
}

// ---------------------------------------------------------------------------
// Pointing at something in the timeline or the browser shows it in the view
// ---------------------------------------------------------------------------
// The faces made by the feature under the mouse in the timeline, or by the one that is picked.
void App::drawFeatureFaces() const {
    int id = m_stripHover;
    if (id < 0 && m_mode == Mode::Model && m_selBodies.empty()) id = m_selectedFeature;
    if (id < 0 || m_xray || m_stressOpen || m_thin || m_overhang) return;
    const Feature* f = m_doc.find(id);
    if (!f || f->type == FeatureType::Sketch || f->type == FeatureType::Construct) return;
    Vector4 pl = sectionPlane();
    Color c = Fade(Color{40, 120, 235, 255}, id == m_stripHover ? 0.62f : 0.45f);
    size_t drawn = 0;
    rlDrawRenderBatchActive();
    for (size_t b = 0; b < m_build.bodyIds.size(); b++) {
        int body = m_build.bodyIds[b];
        if (m_hiddenBodies.count(body)) continue;
        Matrix mm = motionMatrix(body);
        for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second && k < m_build.triFeature.size(); k++) {
            if (m_build.triFeature[k] != id) continue;
            const Triangle3& t = m_build.tris[k];
            Vector3 p[3] = {Vector3Transform(t.a, mm), Vector3Transform(t.b, mm), Vector3Transform(t.c, mm)};
            for (Vector3& q : p) q = m_orbit.nearer(q, 0.0012f);  // a hair in front of the part, behind its edges
            if (sectionOn()) {
                bool cut = false;
                for (Vector3 q : p) cut = cut || q.x * pl.x + q.y * pl.y + q.z * pl.z > pl.w;
                if (cut) continue;
            }
            DrawTriangle3D(p[0], p[1], p[2], c);
            if (++drawn > 200000) break;  // an imported scan: enough to see which one it is
        }
    }
    rlDrawRenderBatchActive();
}

// A hidden body under the mouse in the browser: see-through, on top of everything.
void App::drawBodyGhost() const {
    for (size_t i = 0; i < m_parts.size() && i < m_build.bodyIds.size(); i++) {
        int id = m_build.bodyIds[i];
        if (!inBrowser(id) || !m_hiddenBodies.count(id) || !m_parts[i].loaded) continue;
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        Model m = m_parts[i].model;
        m.transform = motionMatrix(id);
        DrawModel(m, {0, 0, 0}, 1.0f, Fade(Color{225, 230, 238, 255}, 0.42f));
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
}

void App::toggleShown() {
    if (!m_selBodies.empty()) {
        bool shown = false;
        for (int b : m_selBodies) shown = shown || !m_hiddenBodies.count(b);
        for (int b : m_selBodies) {
            if (shown) m_hiddenBodies.insert(b);
            else m_hiddenBodies.erase(b);
        }
        if (shown) message((m_selBodies.size() == 1 ? m_doc.bodyName(*m_selBodies.begin()) : std::to_string(m_selBodies.size()) + " bodies") + " hidden. V shows it again");
        return;
    }
    Feature* f = m_doc.find(m_selectedFeature);
    if (!f || (f->type != FeatureType::Sketch && f->type != FeatureType::Construct)) return;
    f->hidden = !f->hidden;
    m_dirty = true;
    updateTitle();
}

// ---------------------------------------------------------------------------
// Bottom right of the view: what is selected, and its size
// ---------------------------------------------------------------------------
std::string App::selectionInfo() const {
    if (m_mode == Mode::Sketch) {
        const Feature* sk = m_doc.find(m_sketchId);
        if (!sk) return "";
        if (const std::string parts = pickedPartsInfo(*sk); !parts.empty()) return parts;
        if (m_selShapes.size() > 1) return std::to_string(m_selShapes.size()) + " shapes";
        for (const Shape& s : sk->shapes) {
            if (s.id != m_selectedShape) continue;
            std::string out = shapeTypeName(s.type);
            if (s.type == ShapeType::Polyline && !s.spline) {
                double len = 0;
                Polygon2 o = shapeOutline(s);
                bool closed = shapeClosed(s);
                for (size_t i = 0; i + (closed ? 0 : 1) < o.size(); i++) len += Vector2Distance(o[i], o[(i + 1) % o.size()]);
                out = (closed ? "Closed line" : "Line") + std::string("  |  Length ") + fmt((float)len) + " mm";
            } else if (s.type == ShapeType::Rect) {
                out += "  |  " + fmt(std::fabs(s.w)) + " x " + fmt(std::fabs(s.h)) + " mm";
            } else if (s.type == ShapeType::Circle || s.type == ShapeType::Polygon) {
                out += "  |  Diameter " + fmt(s.diameter) + " mm";
            }
            if (isProfile(s) && !isMultiLoop(s)) out += "  |  Area " + fmt(std::fabs(signedArea(shapeOutline(s)))) + " mm\xC2\xB2";
            return out;
        }
        return "";
    }
    if (m_mode == Mode::EditFeature) {
        const Feature* f = m_doc.find(m_featureId);
        if (!f) return "";
        if (f->type == FeatureType::EdgeFillet) {
            double len = 0;
            for (const EdgeRef& e : f->edges) len += Vector3Distance(e.a, e.b);
            int n = edgeCount(f->edges);
            return n ? std::to_string(n) + (n == 1 ? " edge" : " edges") + "  |  Length " + fmt((float)len) + " mm" : "";
        }
        const Feature* sk = m_doc.find(f->sketchId);
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (!sk || !featureRegion(*sk, *f, outer, holes) || outer.empty()) return "";
        const float area = featureArea(*f, *sk);
        const size_t n = 1 + f->moreShapes.size();
        return std::to_string(n) + (n == 1 ? " profile" : " profiles") + "  |  Area " + fmt(area) + " mm\xC2\xB2";
    }
    if (m_mode != Mode::Model) return "";
    if (!m_picks.empty()) return picksInfo();
    if (!m_selBodies.empty()) {
        double volume = 0;
        for (const BodyStats& s : stats())
            if (m_selBodies.count(s.body)) volume += s.volume;
        const Component* whole = m_doc.component(selectedComponent());
        std::string what = whole ? whole->name : m_selBodies.size() == 1 ? m_doc.bodyName(*m_selBodies.begin()) : std::to_string(m_selBodies.size()) + " bodies";
        return what + "  |  Volume " + fmt((float)(volume / 1000)) + " cm\xC2\xB3";
    }
    const Feature* f = m_doc.find(m_selectedFeature);
    if (const std::vector<int> areas = pickedAreas(); !areas.empty()) {
        Feature all;
        all.shapeId = areas[0];
        all.moreShapes.assign(areas.begin() + 1, areas.end());
        return std::to_string(areas.size()) + (areas.size() == 1 ? " profile" : " profiles") + "  |  Area " + fmt(featureArea(all, *f)) + " mm\xC2\xB2";
    }
    return f ? f->name : "";
}

void App::drawSelectionInfo() const {
    std::string s = selectionInfo();
    if (s.empty()) return;
    float y = (float)ui::screenH() - kStatusH - 24;
    const bool under = panelVisible() && m_dialogRect.y + m_dialogRect.height > y;  // a tall dialog stands there: beside it
    const float x = (under ? m_dialogRect.x : ui::screenW()) - textWidth(s, 13) - 14;
    if (x < m_navRect.x + m_navRect.width + 8) y = m_navRect.y - 22;  // no room beside the view toolbar
    text(s, x, y, 13, col::text);
}

// ---------------------------------------------------------------------------
// The sketch: points, numbers along the axes, and sizes as green dimension lines
// ---------------------------------------------------------------------------
void App::drawSketchMarks(const Feature& sk) const {
    Camera cam = m_orbit.camera();
    auto at = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p, 0.05f), cam); };
    if (m_showGrid) {
        float step = 1000;
        for (float s : {1.0f, 2.0f, 5.0f, 10.0f, 25.0f, 50.0f, 100.0f, 250.0f, 500.0f})
            if (s / pixelSize() > 55) { step = s; break; }
        for (int axis = 0; axis < 2; axis++)
            for (int side : {-1, 1}) {
                Vector2 last = at({0, 0});
                for (int i = 1; i * step <= 200; i++) {  // as far as the grid goes
                    const float v = side * i * step;
                    const Vector2 p = at(axis ? Vector2{0, v} : Vector2{v, 0});
                    if (Vector2Distance(p, last) < 34) continue;  // far away the numbers would stand on each other
                    last = p;
                    if (axis) text(fmt(v), p.x + 4, p.y - 14, 11, theme.dark ? Color{140, 205, 130, 255} : Color{50, 130, 60, 255});
                    else text(fmt(v), p.x + 3, p.y + 3, 11, theme.dark ? Color{235, 140, 130, 255} : Color{190, 70, 60, 255});
                }
            }
    }
    if (!m_showPoints) return;
    size_t drawn = 0;
    for (const Shape& s : sk.shapes) {
        if (s.type == ShapeType::Text) continue;
        for (Vector2 p : shapeKeyPoints(s)) {
            if (++drawn > 3000) return;  // an imported drawing
            Vector2 q = at(p);
            DrawCircleV(q, 3.0f, col::bgBottom);
            DrawCircleV(q, 2.2f, col::sketch);
        }
    }
}

void App::drawSizeLine(const SketchPlane& p, Vector2 a, Vector2 b, Vector2 out, const std::string& label) const {
    Camera cam = m_orbit.camera();
    auto at = [&](Vector2 q) { return ui::toScreen(p.to3D(q, 0.05f), cam); };
    const Color c = col::dimension;
    Vector2 off = Vector2Scale(out, 26 * pixelSize()), end = Vector2Scale(out, 32 * pixelSize());
    Vector2 pa = at(Vector2Add(a, off)), pb = at(Vector2Add(b, off));
    if (Vector2Length(out) > 0) {
        DrawLineEx(at(a), at(Vector2Add(a, end)), 1, Fade(c, 0.6f));
        DrawLineEx(at(b), at(Vector2Add(b, end)), 1, Fade(c, 0.6f));
    }
    DrawLineEx(pa, pb, 1.2f, c);
    float len = Vector2Distance(pa, pb);
    if (len > 24) {
        Vector2 u = Vector2Scale(Vector2Subtract(pb, pa), 1.0f / len), n = {-u.y, u.x};
        for (int k = 0; k < 2; k++) {
            Vector2 tip = k ? pb : pa, back = Vector2Add(tip, Vector2Scale(u, k ? -9.0f : 9.0f));
            Vector2 l = Vector2Add(back, Vector2Scale(n, 3)), r = Vector2Subtract(back, Vector2Scale(n, 3));
            DrawTriangle(tip, l, r, c);
            DrawTriangle(tip, r, l, c);
        }
    }
    Vector2 mid = Vector2Lerp(pa, pb, 0.5f);
    float w = textWidth(label, 14, Weight::Bold);
    DrawRectangleRec({mid.x - w / 2 - 4, mid.y - 9, w + 8, 18}, col::bgBottom);
    text(label, mid.x - w / 2, mid.y - 8, 14, c, Weight::Bold);
}
