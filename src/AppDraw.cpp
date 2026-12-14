// Drawing: the 3D view, the toolbar, the timeline, the properties panel and small widgets.

#include "App.h"

#include "raymath.h"
#include "rlgl.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

static const Color kBackground = {236, 239, 243, 255};
static const Color kPanelBg    = {250, 251, 253, 255};
static const Color kBorder     = {200, 205, 215, 255};
static const Color kText       = {40, 45, 60, 255};
static const Color kSubtle     = {110, 115, 130, 255};
static const Color kAccent     = {60, 110, 200, 255};
static const Color kSketch     = {30, 70, 160, 255};
static const Color kOpenLine   = {120, 120, 130, 255};
static const Color kHighlight  = {235, 120, 20, 255};
static const Color kPartColor  = {150, 175, 205, 255};
static const Color kEdgeColor  = {40, 45, 60, 255};
static const Color kError      = {200, 50, 50, 255};

static std::string fmt(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------
bool App::button(Rectangle r, const char* label, bool active, bool enabled) {
    Vector2 m = GetMousePosition();
    bool hover = enabled && CheckCollisionPointRec(m, r);
    Color bg = active ? kAccent : hover ? Color{225, 232, 245, 255} : Color{240, 243, 248, 255};
    if (!enabled) bg = {245, 246, 248, 255};
    DrawRectangleRounded(r, 0.25f, 6, bg);
    int tw = MeasureText(label, 18);
    Color tc = active ? WHITE : enabled ? kText : Color{180, 183, 190, 255};
    DrawText(label, (int)(r.x + (r.width - tw) / 2), (int)(r.y + (r.height - 18) / 2), 18, tc);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        m_mouseUsed = true;
        return true;
    }
    return false;
}

bool App::numberField(int id, Rectangle r, float& value) {
    Vector2 m = GetMousePosition();
    bool hover = CheckCollisionPointRec(m, r);
    bool changed = false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (hover) {
            if (m_focusField != id) {
                m_focusField = id;
                m_fieldBuf   = fmt(value);
                m_fieldFresh = true;
                if (m_mode != Mode::EditFeature) m_fieldUndoTaken = false;
            }
            m_mouseUsed = true;
        } else if (m_focusField == id && m_frame != m_focusFrame) {
            m_focusField = -1;
        }
    }
    bool focused = m_focusField == id;
    if (focused) {
        for (int ch : m_chars) {
            bool ok = (ch >= '0' && ch <= '9') || ch == '.' || ch == ',' || ch == '-';
            if (!ok) continue;
            if (m_fieldFresh) { m_fieldBuf.clear(); m_fieldFresh = false; }
            if (ch == ',') ch = '.';
            if (ch == '.' && m_fieldBuf.find('.') != std::string::npos) continue;
            if (ch == '-' && !m_fieldBuf.empty()) continue;
            m_fieldBuf += (char)ch;
        }
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE))) {
            if (m_fieldFresh) { m_fieldBuf.clear(); m_fieldFresh = false; }
            else if (!m_fieldBuf.empty()) m_fieldBuf.pop_back();
        }
        if (!m_fieldBuf.empty() && m_fieldBuf != "-" && m_fieldBuf != ".") {
            float v = (float)std::atof(m_fieldBuf.c_str());
            if (v != value) { value = v; changed = true; }
        }
        if (IsKeyPressed(KEY_TAB)) m_focusField = -1;
    }
    DrawRectangleRec(r, WHITE);
    DrawRectangleLinesEx(r, focused ? 2.0f : 1.0f, focused ? kAccent : (hover ? kSubtle : kBorder));
    std::string text = focused ? m_fieldBuf : fmt(value);
    if (focused && m_fieldFresh) {
        int tw = MeasureText(text.c_str(), 18);
        DrawRectangle((int)r.x + 5, (int)r.y + 4, tw + 4, (int)r.height - 8, {200, 215, 240, 255});
    }
    DrawText(text.c_str(), (int)r.x + 7, (int)(r.y + (r.height - 18) / 2), 18, BLACK);
    if (focused && !m_fieldFresh && std::fmod(GetTime(), 1.0) < 0.5) {
        int tw = MeasureText(text.c_str(), 18);
        DrawLine((int)r.x + 9 + tw, (int)r.y + 5, (int)r.x + 9 + tw, (int)(r.y + r.height - 5), BLACK);
    }
    return changed;
}

void App::beginPanel(float x, float y, float w, const char* title) {
    m_panelX = x + 14;
    m_panelW = w - 28;
    m_panelY = y + 12;
    DrawText(title, (int)m_panelX, (int)m_panelY, 22, kText);
    m_panelY += 36;
}

bool App::panelNumber(int id, const char* label, float& value) {
    DrawText(label, (int)m_panelX, (int)m_panelY + 6, 18, kSubtle);
    float tmp = value;
    bool changed = numberField(id, {m_panelX + m_panelW - 120, m_panelY, 120, 30}, tmp);
    m_panelY += 38;
    if (changed) {
        if (!m_fieldUndoTaken) {
            beginChange();
            m_fieldUndoTaken = true;
        }
        m_dirty = true;
        value = tmp;  // still valid: beginChange copies the document, it doesn't move it
        rebuild();
    }
    return changed;
}

bool App::panelToggle(const char* label, const char* a, const char* b, int& value) {
    DrawText(label, (int)m_panelX, (int)m_panelY + 6, 18, kSubtle);
    float bw = 80;
    bool changed = false;
    if (button({m_panelX + m_panelW - 2 * bw - 4, m_panelY, bw, 30}, a, value == 0) && value != 0) { value = 0; changed = true; }
    if (button({m_panelX + m_panelW - bw, m_panelY, bw, 30}, b, value == 1) && value != 1) { value = 1; changed = true; }
    m_panelY += 38;
    if (changed) {
        m_dirty = true;
        rebuild();
    }
    return changed;
}

bool App::panelChoice(const char* label, const std::vector<const char*>& options, int& value) {
    DrawText(label, (int)m_panelX, (int)m_panelY + 6, 18, kSubtle);
    float total = 170, gap = 4;
    float bw = (total - gap * (options.size() - 1)) / options.size();
    float x = m_panelX + m_panelW - total;
    bool changed = false;
    for (size_t i = 0; i < options.size(); i++) {
        if (button({x, m_panelY, bw, 30}, options[i], value == (int)i) && value != (int)i) { value = (int)i; changed = true; }
        x += bw + gap;
    }
    m_panelY += 38;
    if (changed) {
        m_dirty = true;
        rebuild();
    }
    return changed;
}

bool App::panelButton(const char* label) {
    bool r = button({m_panelX, m_panelY, m_panelW, 32}, label);
    m_panelY += 40;
    return r;
}

void App::panelText(const char* text, Color c) {
    // Simple word wrap
    std::string line, word, all = text;
    all += ' ';
    for (char ch : all) {
        if (ch == ' ' || ch == '\n') {
            std::string test = line.empty() ? word : line + " " + word;
            if (MeasureText(test.c_str(), 16) > m_panelW && !line.empty()) {
                DrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
                m_panelY += 21;
                line = word;
            } else {
                line = test;
            }
            word.clear();
            if (ch == '\n') {
                DrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
                m_panelY += 21;
                line.clear();
            }
        } else {
            word += ch;
        }
    }
    if (!line.empty()) {
        DrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
        m_panelY += 21;
    }
    m_panelY += 6;
}

// ---------------------------------------------------------------------------
// 3D drawing
// ---------------------------------------------------------------------------
void App::drawGrid(const SketchPlane& p, float extent, bool sketchGrid) const {
    float step = pixelSize() > 0.6f ? 50.0f : 10.0f;
    float major = step * 5;
    for (float i = -extent; i <= extent + 0.01f; i += step) {
        bool isMajor = std::fabs(std::fmod(std::fabs(i), major)) < 0.01f;
        Color c = isMajor ? Color{185, 190, 200, 255} : Color{215, 219, 226, 255};
        if (std::fabs(i) < 0.01f) continue;
        DrawLine3D(p.to3D({i, -extent}), p.to3D({i, extent}), c);
        DrawLine3D(p.to3D({-extent, i}), p.to3D({extent, i}), c);
    }
    if (sketchGrid) {
        DrawLine3D(p.to3D({-extent, 0}, 0.02f), p.to3D({extent, 0}, 0.02f), {220, 120, 120, 255});
        DrawLine3D(p.to3D({0, -extent}, 0.02f), p.to3D({0, extent}, 0.02f), {120, 180, 120, 255});
    } else {
        DrawLine3D({0, 0.01f, 0}, {80, 0.01f, 0}, RED);
        DrawLine3D({0, 0.01f, 0}, {0, 0.01f, 80}, BLUE);
        DrawLine3D({0, 0, 0}, {0, 80, 0}, GREEN);
    }
}

void App::drawRegionFill(const Feature& sketch, int shapeId, Color c) const {
    Polygon2 outer;
    std::vector<Polygon2> holes;
    if (!regionFor(sketch, shapeId, outer, holes)) return;
    std::vector<Vector2> tris = triangulate(outer, holes);
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    for (size_t i = 0; i + 2 < tris.size(); i += 3)
        DrawTriangle3D(sketch.plane.to3D(tris[i], 0.06f), sketch.plane.to3D(tris[i + 1], 0.06f),
                       sketch.plane.to3D(tris[i + 2], 0.06f), c);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}

void App::drawSketch(const Feature& sk, bool active) const {
    Vector3 cam = m_orbit.camera().position;
    auto nudge = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(Vector3Subtract(cam, p), 0.001f)); };
    for (const Shape& s : sk.shapes) {
        bool sel = active && (s.id == m_selectedShape || s.id == m_hoverShape);
        Color c = sel ? kHighlight : shapeClosed(s) ? kSketch : kOpenLine;
        if (!active && m_mode == Mode::Sketch) c = Fade(c, 0.35f);
        Polygon2 o = shapeOutline(s);
        size_t n = o.size();
        for (size_t i = 0; i + 1 < n; i++) DrawLine3D(nudge(sk.plane.to3D(o[i], 0.05f)), nudge(sk.plane.to3D(o[i + 1], 0.05f)), c);
        if (shapeClosed(s) && n > 2) DrawLine3D(nudge(sk.plane.to3D(o[n - 1], 0.05f)), nudge(sk.plane.to3D(o[0], 0.05f)), c);
    }
    if (active && m_selectedShape >= 0) {
        for (const Shape& s : sk.shapes)
            if (s.id == m_selectedShape && shapeClosed(s)) drawRegionFill(sk, s.id, {235, 120, 20, 50});
    }
}

void App::drawPart() const {
    if (!m_part.loaded) return;
    Color c = kPartColor;
    if (m_mode == Mode::Sketch) c = {195, 205, 220, 255};
    DrawModel(m_part.model, {0, 0, 0}, 1.0f, c);
    Vector3 cam = m_orbit.camera().position;
    auto nudge = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(Vector3Subtract(cam, p), 0.002f)); };
    for (const auto& e : m_build.edges) DrawLine3D(nudge(e.first), nudge(e.second), kEdgeColor);
}

void App::drawOriginPlanes() const {
    SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
    Color colors[3] = {{90, 140, 220, 255}, {90, 190, 120, 255}, {220, 110, 110, 255}};
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    for (int i = 0; i < 3; i++) {
        Color fill = Fade(colors[i], m_hoverPlane == i ? 0.45f : 0.15f);
        Vector3 a = planes[i].to3D({-50, -50}), b = planes[i].to3D({50, -50});
        Vector3 c = planes[i].to3D({50, 50}), d = planes[i].to3D({-50, 50});
        DrawTriangle3D(a, b, c, fill);
        DrawTriangle3D(a, c, d, fill);
        DrawLine3D(a, b, colors[i]); DrawLine3D(b, c, colors[i]);
        DrawLine3D(c, d, colors[i]); DrawLine3D(d, a, colors[i]);
    }
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}

void App::drawLabel(Vector3 at, const std::string& text) const {
    Vector2 s = GetWorldToScreen(at, m_orbit.camera());
    int w = MeasureText(text.c_str(), 18);
    DrawRectangle((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, {255, 255, 255, 225});
    DrawRectangleLines((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, {150, 160, 175, 255});
    DrawText(text.c_str(), (int)s.x - w / 2, (int)s.y - 9, 18, DARKGRAY);
}

void App::drawInProgress() {
    const Feature* sk = currentSketch();
    if (!sk || !m_mouseOnPlane) return;
    const SketchPlane& p = sk->plane;
    Vector2 cur = sketchPoint();
    bool hasA, hasB;
    float a = typed(0, hasA), b = typed(1, hasB);
    if (m_tool == SketchTool::Line && !m_linePts.empty()) {
        for (size_t i = 0; i + 1 < m_linePts.size(); i++) DrawLine3D(p.to3D(m_linePts[i], 0.05f), p.to3D(m_linePts[i + 1], 0.05f), kHighlight);
        DrawLine3D(p.to3D(m_linePts.back(), 0.05f), p.to3D(cur, 0.05f), kHighlight);
    }
    if (m_tool == SketchTool::Rect && m_started) {
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        float w = hasA ? std::copysign(std::fabs(a), d.x == 0 ? 1.0f : d.x) : d.x;
        float h = hasB ? std::copysign(std::fabs(b), d.y == 0 ? 1.0f : d.y) : d.y;
        Vector2 q[4] = {m_start, {m_start.x + w, m_start.y}, {m_start.x + w, m_start.y + h}, {m_start.x, m_start.y + h}};
        for (int i = 0; i < 4; i++) DrawLine3D(p.to3D(q[i], 0.05f), p.to3D(q[(i + 1) % 4], 0.05f), kHighlight);
    }
    if ((m_tool == SketchTool::Slot || m_tool == SketchTool::Polygon) && m_started) {
        Shape s;
        Vector2 d = Vector2Subtract(m_mouse2D, m_start);
        if (m_tool == SketchTool::Slot) {
            float len = hasA ? std::fabs(a) : Vector2Length(d);
            Vector2 dir = Vector2Length(d) > 1e-4f ? Vector2Normalize(d) : Vector2{1, 0};
            s.type = ShapeType::Slot;
            s.pos = m_start;
            s.pos2 = Vector2Add(m_start, Vector2Scale(dir, len));
            s.diameter = hasB ? std::fabs(b) : std::max(len * 0.3f, 2.0f);
        } else {
            s.type = ShapeType::Polygon;
            s.pos = m_start;
            s.diameter = hasA ? std::fabs(a) : 2 * Vector2Length(d);
            if (!hasA && Vector2Length(d) > 1e-4f) s.rotation = std::atan2(d.y, d.x) * RAD2DEG - 90.0f;
        }
        Polygon2 o = shapeOutline(s);
        for (size_t i = 0; i < o.size(); i++) DrawLine3D(p.to3D(o[i], 0.05f), p.to3D(o[(i + 1) % o.size()], 0.05f), kHighlight);
    }
    if (m_tool == SketchTool::Circle && m_started) {
        float r = hasA ? std::fabs(a) / 2 : Vector2Distance(m_start, m_mouse2D);
        for (int i = 0; i < 96; i++) {
            float a0 = i * 2 * PI / 96, a1 = (i + 1) * 2 * PI / 96;
            DrawLine3D(p.to3D({m_start.x + r * std::cos(a0), m_start.y + r * std::sin(a0)}, 0.05f),
                       p.to3D({m_start.x + r * std::cos(a1), m_start.y + r * std::sin(a1)}, 0.05f), kHighlight);
        }
    }
}

void App::drawMeasure() {
    float rad = pixelSize() * 4;
    for (Vector3 p : m_measurePts) DrawSphere(p, rad, kHighlight);
    if (m_measureHoverValid) DrawSphereWires(m_measureHover, rad * 1.4f, 6, 6, kHighlight);
    if (m_measurePts.size() == 1 && m_measureHoverValid) DrawLine3D(m_measurePts[0], m_measureHover, Fade(kHighlight, 0.6f));
    if (m_measurePts.size() == 2) DrawLine3D(m_measurePts[0], m_measurePts[1], kHighlight);
}

// ---------------------------------------------------------------------------
// 2D UI
// ---------------------------------------------------------------------------
void App::drawToolbar() {
    int W = GetScreenWidth();
    DrawRectangle(0, 0, W, kToolbarH, kPanelBg);
    DrawLine(0, kToolbarH, W, kToolbarH, kBorder);
    float x = 10;
    auto btn = [&](const char* label, bool active, bool enabled = true) {
        float w = (float)MeasureText(label, 18) + 24;
        bool r = button({x, 8, w, 36}, label, active, enabled);
        x += w + 6;
        return r;
    };
    auto sep = [&]() {
        DrawLine((int)x + 3, 12, (int)x + 3, 40, kBorder);
        x += 14;
    };

    if (btn("New", false)) newDocument();
    if (btn("Open", false)) openDocument();
    if (btn("Save", false)) saveDocument(false);
    if (btn("Export STL", false)) exportStl();
    sep();
    if (btn("Undo", false, !m_undo.empty())) undo();
    if (btn("Redo", false, !m_redo.empty())) redo();
    sep();
    if (m_mode == Mode::Sketch) {
        if (btn("Line", m_tool == SketchTool::Line)) setSketchTool(SketchTool::Line);
        if (btn("Rectangle", m_tool == SketchTool::Rect)) setSketchTool(SketchTool::Rect);
        if (btn("Circle", m_tool == SketchTool::Circle)) setSketchTool(SketchTool::Circle);
        if (btn("Slot", m_tool == SketchTool::Slot)) setSketchTool(SketchTool::Slot);
        if (btn("Polygon", m_tool == SketchTool::Polygon)) setSketchTool(SketchTool::Polygon);
        if (btn("Select", m_tool == SketchTool::Select)) setSketchTool(SketchTool::Select);
        sep();
        if (btn("Finish Sketch", true)) finishSketch();
        if (btn("Extrude", false)) startFeature(FeatureType::Extrude);
        if (btn("Revolve", false)) startFeature(FeatureType::Revolve);
    } else {
        if (btn("Sketch", m_mode == Mode::PickPlane)) startSketch();
        bool extr = (m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Extrude);
        bool rev  = (m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Revolve);
        if (btn("Extrude", extr)) startFeature(FeatureType::Extrude);
        if (btn("Revolve", rev)) startFeature(FeatureType::Revolve);
        bool copyOk = m_selectedFeature >= 0 && m_doc.find(m_selectedFeature) &&
                      m_doc.find(m_selectedFeature)->type != FeatureType::Sketch;
        if (btn("Pattern", false, copyOk || m_mode == Mode::EditFeature)) startCopy(FeatureType::Pattern);
        if (btn("Mirror", false, copyOk || m_mode == Mode::EditFeature)) startCopy(FeatureType::Mirror);
        if (btn("Measure", m_mode == Mode::Measure)) { enterModel(); m_mode = Mode::Measure; }
    }
    sep();
    if (btn("Fit view", false)) fitView();

    // Shortcut hint for hovered buttons is in the status bar; keep the toolbar clean.
}

void App::drawTimeline() {
    int H = GetScreenHeight();
    DrawRectangle(0, kToolbarH + 1, kTimelineW, H - kToolbarH - kStatusH - 1, kPanelBg);
    DrawLine(kTimelineW, kToolbarH, kTimelineW, H - kStatusH, kBorder);
    DrawText("Timeline", 14, kToolbarH + 12, 22, kText);

    Vector2 m = GetMousePosition();
    float y = kToolbarH + 46;
    if (m_doc.features.empty()) {
        DrawText("Empty. Press Sketch", 14, (int)y, 16, kSubtle);
        DrawText("(or K) to start.", 14, (int)y + 20, 16, kSubtle);
    }
    for (size_t i = 0; i < m_doc.features.size(); i++) {
        const Feature& f = m_doc.features[i];
        Rectangle row = {6, y, (float)kTimelineW - 12, 30};
        bool hover = CheckCollisionPointRec(m, row);
        bool sel   = f.id == m_selectedFeature || f.id == m_featureId || f.id == m_sketchId;
        if (sel) DrawRectangleRounded(row, 0.2f, 6, {215, 228, 248, 255});
        else if (hover) DrawRectangleRounded(row, 0.2f, 6, {232, 237, 245, 255});

        const char* tags[] = {"SK", "EX", "RV", "PT", "MI"};
        Color tagColors[] = {kSketch, {40, 140, 90, 255}, {150, 80, 170, 255}, {190, 120, 30, 255}, {30, 140, 160, 255}};
        const char* tag = tags[(int)f.type];
        Color tagC = tagColors[(int)f.type];
        if (!f.cut || f.type == FeatureType::Sketch) DrawRectangleRounded({12, y + 5, 30, 20}, 0.3f, 4, Fade(tagC, 0.15f));
        else DrawRectangleRounded({12, y + 5, 30, 20}, 0.3f, 4, Fade(kError, 0.15f));
        DrawText(tag, 17, (int)y + 8, 14, f.cut ? kError : tagC);

        bool hasError = i < m_build.errors.size() && !m_build.errors[i].empty();
        std::string label = f.name;
        if (f.type == FeatureType::Extrude) label += "  " + fmt(f.distance);
        if (f.type == FeatureType::Revolve) label += "  " + fmt(f.angle) + " deg";
        if (f.type == FeatureType::Pattern) label += "  x" + std::to_string(f.count);
        DrawText(label.c_str(), 50, (int)y + 7, 17, hasError ? kError : (f.hidden && f.type == FeatureType::Sketch ? kSubtle : kText));

        // Show/hide for sketches
        if (f.type == FeatureType::Sketch) {
            Rectangle eye = {row.x + row.width - 30, y + 5, 24, 20};
            bool eh = CheckCollisionPointRec(m, eye);
            DrawRectangleRounded(eye, 0.3f, 4, eh ? Color{220, 225, 235, 255} : BLANK);
            DrawText(f.hidden ? "-" : "o", (int)eye.x + 8, (int)y + 6, 18, kSubtle);
            if (eh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                m_doc.features[i].hidden = !f.hidden;
                m_dirty = true;
                updateTitle();
                m_mouseUsed = true;
                y += 34;
                continue;
            }
        }
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            double now = GetTime();
            bool dbl = (now - m_lastClickTime < 0.4 && m_lastClickFeature == f.id);
            m_lastClickTime    = now;
            m_lastClickFeature = f.id;
            if (dbl) {
                editFeature(f.id);
                return;  // the document may have changed
            }
            if (m_mode == Mode::EditFeature) finishFeature(true);
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode != Mode::Model) enterModel();
            m_selectedFeature = f.id;
        }
        y += 34;
    }

    // Part info at the bottom
    std::string info = m_build.empty ? "No solid yet" : std::to_string(m_build.tris.size()) + " triangles";
    DrawText(info.c_str(), 14, H - kStatusH - 28, 16, kSubtle);
    if (!m_build.empty) {
        Vector3 s = Vector3Subtract(m_build.boundsMax, m_build.boundsMin);
        std::string size = fmt(s.x) + " x " + fmt(s.z) + " x " + fmt(s.y) + " mm";
        DrawText(size.c_str(), 14, H - kStatusH - 50, 16, kSubtle);
    }
}

void App::drawProperties() {
    if (!panelVisible()) return;
    int W = GetScreenWidth(), H = GetScreenHeight();
    float x = (float)(W - kPanelW);
    DrawRectangle((int)x, kToolbarH + 1, kPanelW, H - kToolbarH - kStatusH - 1, kPanelBg);
    DrawLine((int)x, kToolbarH, (int)x, H - kStatusH, kBorder);

    switch (m_mode) {
    case Mode::PickPlane: {
        beginPanel(x, kToolbarH, kPanelW, "New sketch");
        panelText("Click one of the coloured planes, or a flat face of your part, to sketch on it.", kSubtle);
        if (panelButton("Top (ground)")) { createSketch(topPlane(), "Top"); return; }
        if (panelButton("Front")) { createSketch(frontPlane(), "Front"); return; }
        if (panelButton("Right")) { createSketch(rightPlane(), "Right"); return; }
        m_panelY += 10;
        if (panelButton("Cancel")) enterModel();
        break;
    }
    case Mode::PickProfile: {
        beginPanel(x, kToolbarH, kPanelW, m_newFeatureType == FeatureType::Extrude ? "Extrude" : "Revolve");
        panelText("Click inside a closed shape of a sketch. Shapes drawn inside it become holes.", kSubtle);
        if (m_newFeatureType == FeatureType::Revolve)
            panelText("Revolve spins the shape around the sketch's X or Y axis (the red/green lines through its origin).", kSubtle);
        if (panelButton("Cancel")) enterModel();
        break;
    }
    case Mode::EditFeature: {
        Feature* f = m_doc.find(m_featureId);
        if (!f) break;
        beginPanel(x, kToolbarH, kPanelW, f->name.c_str());
        if (f->type == FeatureType::Pattern || f->type == FeatureType::Mirror) {
            const Feature* src = m_doc.find(f->sourceId);
            std::string t = std::string("Copies ") + (src ? src->name : "?");
            panelText(t.c_str(), kSubtle);
            if (f->type == FeatureType::Pattern) {
                float cnt = (float)f->count;
                if (panelNumber(1, "Count", cnt)) { f->count = std::max(1, (int)std::lround(cnt)); rebuild(); }
                int circ = f->circular ? 1 : 0;
                if (panelToggle("Type", "Line", "Circle", circ)) { f->circular = circ == 1; rebuild(); }
                if (!f->circular) panelNumber(2, "Spacing (mm)", f->spacing);
                else panelNumber(2, "Total angle", f->angle);
                int dir = f->direction;
                if (panelChoice(f->circular ? "Around" : "Direction", {"X", "Y", "Z"}, dir)) { f->direction = dir; rebuild(); }
            } else {
                int pl = f->direction;
                if (panelChoice("Across", {"Top", "Front", "Right"}, pl)) { f->direction = pl; rebuild(); }
                panelText("Mirrors across one of the origin planes (through 0,0,0).", kSubtle);
            }
            int idx = m_doc.indexOf(f->id);
            if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
                panelText(m_build.errors[idx].c_str(), kError);
            m_panelY += 8;
            panelText("Enter = OK, Esc = Cancel", kSubtle);
            if (panelButton("OK")) { finishFeature(true); return; }
            if (panelButton("Cancel")) { finishFeature(false); return; }
            break;
        }
        if (f->type == FeatureType::Extrude) {
            panelNumber(1, "Distance (mm)", f->distance);
            int sym = f->symmetric ? 1 : 0;
            if (panelToggle("Side", "One", "Both", sym)) f->symmetric = sym == 1;
            if (!f->symmetric) {
                if (panelButton("Flip direction")) { f->distance = -f->distance; m_dirty = true; rebuild(); }
            }
        } else {
            panelNumber(1, "Angle (deg)", f->angle);
            int axis = f->axis;
            if (panelToggle("Axis", "X axis", "Y axis", axis)) f->axis = axis;
        }
        int op = f->cut ? 1 : 0;
        if (panelToggle("Operation", "Join", "Cut", op)) f->cut = op == 1;
        int idx = m_doc.indexOf(f->id);
        if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
            panelText(m_build.errors[idx].c_str(), kError);
        m_panelY += 8;
        panelText("Enter = OK, Esc = Cancel", kSubtle);
        if (panelButton("OK")) { finishFeature(true); return; }
        if (panelButton("Cancel")) { finishFeature(false); return; }
        break;
    }
    case Mode::Sketch: {
        Feature* sk = currentSketch();
        if (!sk) break;
        std::string title = sk->name + " (" + sk->planeName + ")";
        beginPanel(x, kToolbarH, kPanelW, title.c_str());
        Shape* s = nullptr;
        for (Shape& sh : sk->shapes)
            if (sh.id == m_selectedShape) s = &sh;
        if (s) {
            std::string head = std::string(shapeTypeName(s->type)) + (s->type == ShapeType::Polyline && s->closed ? " (closed)" : "");
            panelText(head.c_str(), kText);
            switch (s->type) {
            case ShapeType::Rect:
                panelNumber(10, "X", s->pos.x);
                panelNumber(11, "Y", s->pos.y);
                panelNumber(12, "Width", s->w);
                panelNumber(13, "Height", s->h);
                panelNumber(14, "Corner radius", s->radius);
                break;
            case ShapeType::Circle:
                panelNumber(10, "Centre X", s->pos.x);
                panelNumber(11, "Centre Y", s->pos.y);
                panelNumber(12, "Diameter", s->diameter);
                break;
            case ShapeType::Slot: {
                panelNumber(10, "End 1 X", s->pos.x);
                panelNumber(11, "End 1 Y", s->pos.y);
                panelNumber(12, "End 2 X", s->pos2.x);
                panelNumber(13, "End 2 Y", s->pos2.y);
                panelNumber(14, "Width", s->diameter);
                break;
            }
            case ShapeType::Polygon: {
                panelNumber(10, "Centre X", s->pos.x);
                panelNumber(11, "Centre Y", s->pos.y);
                panelNumber(12, "Diameter", s->diameter);
                float sides = (float)s->sides;
                if (panelNumber(13, "Sides", sides)) { s->sides = std::max(3, std::min(64, (int)std::lround(sides))); rebuild(); }
                panelNumber(15, "Rotation (deg)", s->rotation);
                panelNumber(14, "Corner radius", s->radius);
                break;
            }
            case ShapeType::Polyline: {
                if (s->closed) panelNumber(14, "Corner radius", s->radius);
                size_t shown = std::min<size_t>(s->pts.size(), 8);
                for (size_t i = 0; i < shown; i++) {
                    std::string lx = "Point " + std::to_string(i + 1) + " X";
                    std::string ly = "Point " + std::to_string(i + 1) + " Y";
                    panelNumber(100 + (int)i * 2, lx.c_str(), s->pts[i].x);
                    panelNumber(101 + (int)i * 2, ly.c_str(), s->pts[i].y);
                }
                if (s->pts.size() > shown) panelText("(more points not shown)", kSubtle);
                break;
            }
            }
            if (panelButton("Delete shape")) { deleteSelectedShape(); return; }
        } else {
            panelText("Draw with Line (L), Rectangle (R), Circle (C), Slot (O) or Polygon (P). While drawing, type numbers for exact sizes.", kSubtle);
            panelText("Use Select (S): click a shape to change its numbers, or drag it to move it. Changes update the part right away.", kSubtle);
        }
        m_panelY += 8;
        if (panelButton("Look at sketch")) lookAt(sk->plane);
        if (panelButton("Finish sketch")) { finishSketch(); return; }
        break;
    }
    case Mode::Measure: {
        beginPanel(x, kToolbarH, kPanelW, "Measure");
        panelText("Click two points: corners and sketch points snap. Esc when done.", kSubtle);
        if (m_measurePts.size() == 2) {
            Vector3 d = Vector3Subtract(m_measurePts[1], m_measurePts[0]);
            std::string dist = "Distance: " + fmt(Vector3Length(d)) + " mm";
            panelText(dist.c_str(), kText);
            std::string dx = "X: " + fmt(std::fabs(d.x)) + "   Y: " + fmt(std::fabs(d.z)) + "   Z: " + fmt(std::fabs(d.y));
            panelText(dx.c_str(), kSubtle);
        } else if (m_measurePts.size() == 1) {
            panelText("Now click the second point.", kText);
        }
        if (panelButton("Done")) enterModel();
        break;
    }
    case Mode::Model: {
        Feature* f = m_doc.find(m_selectedFeature);
        if (!f) break;
        beginPanel(x, kToolbarH, kPanelW, f->name.c_str());
        int idx = m_doc.indexOf(f->id);
        if (f->type == FeatureType::Sketch) {
            std::string t = "Sketch on " + f->planeName + ", " + std::to_string(f->shapes.size()) + " shape(s)";
            panelText(t.c_str(), kSubtle);
        } else {
            const Feature* sk = m_doc.find(f->sketchId);
            std::string t = std::string(f->type == FeatureType::Extrude ? "Extrude " : "Revolve ") +
                            (f->cut ? "(cut)" : "(join)") + " from " + (sk ? sk->name : "?");
            panelText(t.c_str(), kSubtle);
        }
        if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty())
            panelText(m_build.errors[idx].c_str(), kError);
        if (panelButton(f->type == FeatureType::Sketch ? "Edit sketch" : "Edit")) { editFeature(f->id); return; }
        if (f->type == FeatureType::Sketch) {
            if (panelButton(f->hidden ? "Show" : "Hide")) { f->hidden = !f->hidden; m_dirty = true; updateTitle(); }
        }
        if (panelButton("Delete")) { deleteFeature(f->id); return; }
        panelText("Tip: double-click a timeline item to edit it.", kSubtle);
        break;
    }
    }
}

void App::drawStatus() {
    int h = GetScreenHeight(), w = GetScreenWidth();
    DrawRectangle(0, h - kStatusH, w, kStatusH, kPanelBg);
    DrawLine(0, h - kStatusH, w, h - kStatusH, kBorder);

    std::string hint;
    std::vector<std::string> fields;
    switch (m_mode) {
    case Mode::Model:
        hint = "K sketch  E extrude  V revolve  A pattern  I mirror  M measure  F fit  0-3 views  Ctrl+S save  Ctrl+E export STL  |  Right drag orbit, middle drag pan, wheel zoom";
        break;
    case Mode::PickPlane:   hint = "Click a plane or a flat face to sketch on. Esc: cancel."; break;
    case Mode::PickProfile: hint = "Click inside a closed shape. Esc: cancel."; break;
    case Mode::EditFeature: hint = "Type a number. Enter: OK, Esc: cancel."; break;
    case Mode::Measure:     hint = "Click two points. Esc: done."; break;
    case Mode::Sketch:
        switch (m_tool) {
        case SketchTool::Select: hint = "Click a shape to edit its numbers, drag to move it. Del: delete. L/R/C/O/P: draw. Enter or Esc: finish sketch."; break;
        case SketchTool::Line:
            hint = m_linePts.empty() ? "Click to start a line." : "Click the next point or type a length + Enter. Click the start point to close. Esc: stop.";
            if (!m_linePts.empty()) fields = {"Length"};
            break;
        case SketchTool::Rect:
            hint = m_started ? "Click the opposite corner, or type width, Tab, height, Enter." : "Click the first corner.";
            if (m_started) fields = {"Width", "Height"};
            break;
        case SketchTool::Circle:
            hint = m_started ? "Click to set the size, or type a diameter + Enter." : "Click the centre.";
            if (m_started) fields = {"Diameter"};
            break;
        case SketchTool::Slot:
            hint = m_started ? "Click the other end, or type length, Tab, width, Enter." : "Click the first end of the slot.";
            if (m_started) fields = {"Length", "Width"};
            break;
        case SketchTool::Polygon:
            hint = m_started ? "Click to set size and rotation, or type a diameter + Enter. Change sides in the panel." : "Click the centre.";
            if (m_started) fields = {"Diameter"};
            break;
        }
        break;
    }

    int x = 12;
    for (size_t i = 0; i < fields.size(); i++) {
        std::string label = fields[i] + ":";
        DrawText(label.c_str(), x, h - 27, 18, DARKGRAY);
        x += MeasureText(label.c_str(), 18) + 6;
        Rectangle box = {(float)x, (float)h - 31, 90, 26};
        DrawRectangleRec(box, WHITE);
        DrawRectangleLinesEx(box, (int)i == m_activeField ? 2.0f : 1.0f, (int)i == m_activeField ? kAccent : LIGHTGRAY);
        std::string v = m_fields[i].empty() ? "" : m_fields[i] + " mm";
        DrawText(v.c_str(), x + 6, h - 27, 18, BLACK);
        x += 100;
    }
    if (!fields.empty()) x += 10;
    DrawText(hint.c_str(), x, h - 26, 17, {70, 75, 90, 255});

    if (GetTime() - m_messageTime < 4.0) {
        int mw = MeasureText(m_message.c_str(), 20);
        float cx = kTimelineW + (w - kTimelineW - (panelVisible() ? kPanelW : 0)) / 2.0f;
        DrawRectangleRounded({cx - mw / 2.0f - 14, kToolbarH + 16.0f, (float)mw + 28, 34}, 0.3f, 6, {40, 45, 60, 230});
        DrawText(m_message.c_str(), (int)(cx - mw / 2.0f), kToolbarH + 23, 20, WHITE);
    }
}

void App::draw() {
    BeginDrawing();
    ClearBackground(kBackground);

    Vector3 cam = m_orbit.camera().position;
    SetShaderValue(m_shader, m_viewPosLoc, &cam, SHADER_UNIFORM_VEC3);

    const Feature* active = m_doc.find(m_sketchId);
    BeginMode3D(m_orbit.camera());
    if (m_mode == Mode::Sketch && active) drawGrid(active->plane, 200, true);
    else drawGrid(topPlane(), 200, false);

    drawPart();

    for (const Feature& f : m_doc.features) {
        if (f.type != FeatureType::Sketch) continue;
        bool isActive = (m_mode == Mode::Sketch && f.id == m_sketchId);
        bool show = !f.hidden || isActive || m_mode == Mode::PickProfile || f.id == m_selectedFeature;
        if (show && !isActive) drawSketch(f, false);
    }
    // The sketch being edited is drawn on top of everything, so it never hides inside the part.
    if (m_mode == Mode::Sketch && active) {
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        drawSketch(*active, true);
        drawInProgress();
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    }
    if (m_mode == Mode::PickProfile && m_hoverSketch >= 0)
        if (const Feature* f = m_doc.find(m_hoverSketch)) drawRegionFill(*f, m_hoverProfile, {235, 120, 20, 90});
    if (m_mode == Mode::PickPlane) {
        drawOriginPlanes();
    }
    if (m_mode == Mode::Measure) drawMeasure();
    EndMode3D();

    // Overlays in screen space
    if (m_mode == Mode::Sketch && active && m_mouseOnPlane && mouseInViewport() && m_tool != SketchTool::Select) {
        Vector2 cur = sketchPoint();
        Vector2 s = GetWorldToScreen(active->plane.to3D(cur, 0.05f), m_orbit.camera());
        if (m_snapped) DrawCircleLines((int)s.x, (int)s.y, 7, kHighlight);
        else DrawCircle((int)s.x, (int)s.y, 3, kHighlight);
        bool hasA, hasB;
        float a = typed(0, hasA), b = typed(1, hasB);
        const SketchPlane& p = active->plane;
        if (m_tool == SketchTool::Line && !m_linePts.empty()) {
            Vector2 last = m_linePts.back();
            drawLabel(p.to3D(Vector2Scale(Vector2Add(last, cur), 0.5f)), fmt(Vector2Distance(last, cur)) + " mm");
        }
        if (m_tool == SketchTool::Rect && m_started) {
            Vector2 d = Vector2Subtract(m_mouse2D, m_start);
            float w = hasA ? std::fabs(a) : std::fabs(d.x), h = hasB ? std::fabs(b) : std::fabs(d.y);
            float sx = d.x < 0 ? -1.0f : 1.0f, sy = d.y < 0 ? -1.0f : 1.0f;
            drawLabel(p.to3D({m_start.x + sx * w / 2, m_start.y}), fmt(w) + " mm");
            drawLabel(p.to3D({m_start.x + sx * w, m_start.y + sy * h / 2}), fmt(h) + " mm");
        }
        if (m_tool == SketchTool::Circle && m_started) {
            float d = hasA ? std::fabs(a) : 2 * Vector2Distance(m_start, m_mouse2D);
            drawLabel(p.to3D(m_start), "D " + fmt(d) + " mm");
        }
    }
    if (m_mode == Mode::Sketch && active && m_selectedShape >= 0) {
        for (const Shape& s : active->shapes) {
            if (s.id != m_selectedShape) continue;
            const SketchPlane& p = active->plane;
            switch (s.type) {
            case ShapeType::Rect:
                drawLabel(p.to3D({s.pos.x + s.w / 2, s.pos.y}), fmt(std::fabs(s.w)));
                drawLabel(p.to3D({s.pos.x + s.w, s.pos.y + s.h / 2}), fmt(std::fabs(s.h)));
                break;
            case ShapeType::Circle:
            case ShapeType::Polygon:
                drawLabel(p.to3D(s.pos), "D " + fmt(s.diameter));
                break;
            case ShapeType::Slot:
                drawLabel(p.to3D(Vector2Scale(Vector2Add(s.pos, s.pos2), 0.5f)),
                          fmt(Vector2Distance(s.pos, s.pos2)) + " x " + fmt(s.diameter));
                break;
            case ShapeType::Polyline:
                for (size_t i = 0; i + 1 < s.pts.size() + (s.closed ? 1 : 0); i++) {
                    Vector2 a = s.pts[i], b = s.pts[(i + 1) % s.pts.size()];
                    drawLabel(p.to3D(Vector2Scale(Vector2Add(a, b), 0.5f)), fmt(Vector2Distance(a, b)));
                }
                break;
            }
        }
    }
    if (m_mode == Mode::PickPlane && m_hoverPlane >= 0 && mouseInViewport()) {
        const char* names[4] = {"Top", "Front", "Right", "This face"};
        Vector2 mp = GetMousePosition();
        DrawText(names[m_hoverPlane], (int)mp.x + 16, (int)mp.y + 12, 18, kText);
    }
    if (m_mode == Mode::Measure && m_measurePts.size() == 2) {
        Vector3 mid = Vector3Scale(Vector3Add(m_measurePts[0], m_measurePts[1]), 0.5f);
        drawLabel(mid, fmt(Vector3Distance(m_measurePts[0], m_measurePts[1])) + " mm");
    }
    if (m_mode == Mode::EditFeature) {
        if (const Feature* f = m_doc.find(m_featureId))
            if (const Feature* sk = m_doc.find(f->sketchId)) {
                Polygon2 outer;
                std::vector<Polygon2> holes;
                if (regionFor(*sk, f->shapeId, outer, holes)) {
                    Vector2 c{};
                    for (Vector2 q : outer) c = Vector2Add(c, q);
                    c = Vector2Scale(c, 1.0f / outer.size());
                    if (f->type == FeatureType::Extrude)
                        drawLabel(sk->plane.to3D(c, f->symmetric ? std::fabs(f->distance) : f->distance), fmt(f->distance) + " mm");
                    else
                        drawLabel(sk->plane.to3D(c), fmt(f->angle) + " deg");
                }
            }
    }

    drawToolbar();
    drawTimeline();
    drawProperties();
    drawStatus();
    EndDrawing();
}
