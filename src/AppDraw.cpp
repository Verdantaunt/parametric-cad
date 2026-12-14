// Drawing: the 3D view, the toolbar, the timeline, the properties panel and small widgets.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace ui;

// References, so a theme change shows up right away.
static const Color& kBorder    = col::border;
static const Color& kText      = col::text;
static const Color& kSubtle    = col::subtle;
static const Color& kAccent    = col::accent;
static const Color& kSketch    = col::sketch;
static const Color& kOpenLine  = col::openLine;
static const Color& kHighlight = col::highlight;
static const Color& kPartColor = col::part;
static const Color& kEdgeColor = col::edge;
static const Color& kError     = col::error;

// The old raylib-font calls, now drawn with Inter (slightly smaller sizes look right).
static void uiDrawText(const char* s, int x, int y, int size, Color c) {
    int fs = size >= 16 ? size - 3 : size - 1;
    ui::text(s, (float)x, (float)y + 1, fs, c);
}
static int uiMeasure(const char* s, int size) {
    int fs = size >= 16 ? size - 3 : size - 1;
    return (int)ui::textWidth(s, fs);
}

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
    Color bg = active ? kAccent : hover ? col::hover : col::chip;
    if (!enabled) bg = col::panelHeader;
    DrawRectangleRounded(r, 0.2f, 6, bg);
    if (!active) DrawRectangleRoundedLinesEx(r, 0.2f, 6, 1.0f, hover ? col::borderHover : col::border);
    Color tc = active ? WHITE : enabled ? kText : col::faint;
    textCentered(label, r, 14, tc, active ? Weight::Bold : Weight::Regular);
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
    DrawRectangleRec(r, col::field);
    DrawRectangleLinesEx(r, focused ? 2.0f : 1.0f, focused ? kAccent : (hover ? kSubtle : kBorder));
    std::string text = focused ? m_fieldBuf : fmt(value);
    if (focused && m_fieldFresh) {
        int tw = uiMeasure(text.c_str(), 18);
        DrawRectangle((int)r.x + 5, (int)r.y + 4, tw + 4, (int)r.height - 8, col::fieldSelect);
    }
    uiDrawText(text.c_str(), (int)r.x + 7, (int)(r.y + (r.height - 18) / 2), 18, col::text);
    if (focused && !m_fieldFresh && std::fmod(GetTime(), 1.0) < 0.5) {
        int tw = uiMeasure(text.c_str(), 18);
        DrawLine((int)r.x + 9 + tw, (int)r.y + 5, (int)r.x + 9 + tw, (int)(r.y + r.height - 5), col::text);
    }
    return changed;
}

bool App::textField(int id, Rectangle r, std::string& value) {
    Vector2 m = GetMousePosition();
    bool hover = CheckCollisionPointRec(m, r);
    bool changed = false;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (hover) {
            if (m_focusField != id) {
                m_focusField = id;
                m_fieldBuf = value;
                m_fieldFresh = true;
                m_fieldUndoTaken = false;
            }
            m_mouseUsed = true;
        } else if (m_focusField == id && m_frame != m_focusFrame) {
            m_focusField = -1;
        }
    }
    bool focused = m_focusField == id;
    if (focused) {
        for (int ch : m_chars) {
            if (ch < 32) continue;
            if (m_fieldFresh) { m_fieldBuf.clear(); m_fieldFresh = false; }
            int len = 0;
            const char* utf8 = CodepointToUTF8(ch, &len);
            m_fieldBuf.append(utf8, len);
        }
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) {
            if (m_fieldFresh) { m_fieldBuf.clear(); m_fieldFresh = false; }
            else {
                while (!m_fieldBuf.empty() && (m_fieldBuf.back() & 0xC0) == 0x80) m_fieldBuf.pop_back();
                if (!m_fieldBuf.empty()) m_fieldBuf.pop_back();
            }
        }
        if (m_fieldBuf != value) { value = m_fieldBuf; changed = true; }
    }
    DrawRectangleRec(r, WHITE);
    DrawRectangleLinesEx(r, focused ? 2.0f : 1.0f, focused ? kAccent : (hover ? kSubtle : kBorder));
    std::string shown = focused ? m_fieldBuf : value;
    if (focused && m_fieldFresh) {
        float tw = textWidth(shown, 14);
        DrawRectangle((int)r.x + 5, (int)r.y + 5, (int)tw + 4, (int)r.height - 10, {200, 215, 240, 255});
    }
    text(shown, r.x + 7, r.y + (r.height - 14) / 2 - 1, 14, BLACK);
    if (focused && !m_fieldFresh && std::fmod(GetTime(), 1.0) < 0.5) {
        float tw = textWidth(shown, 14);
        DrawLine((int)(r.x + 9 + tw), (int)r.y + 6, (int)(r.x + 9 + tw), (int)(r.y + r.height - 6), BLACK);
    }
    return changed;
}

bool App::panelTextField(int id, const char* label, std::string& value) {
    uiDrawText(label, (int)m_panelX, (int)m_panelY + 6, 18, kSubtle);
    std::string tmp = value;
    bool changed = textField(id, {m_panelX + m_panelW - 170, m_panelY, 170, 30}, tmp);
    m_panelY += 38;
    if (changed) {
        if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
        m_dirty = true;
        value = tmp;
        rebuild();
    }
    return changed;
}

void App::beginPanel(float x, float y, float w, const char* title) {
    (void)x; (void)y; (void)w;
    // The card itself is drawn by drawProperties(); this fills in its header.
    Rectangle r = m_dialogRect;
    DrawRectangleRounded({r.x, r.y, r.width, 38}, 0.25f, 6, col::panelHeader);
    DrawRectangle((int)r.x, (int)r.y + 24, (int)r.width, 14, col::panelHeader);
    DrawLine((int)r.x, (int)r.y + 38, (int)(r.x + r.width), (int)r.y + 38, col::border);
    text(title, r.x + 14, r.y + 11, 16, col::text, Weight::Bold);
    m_panelX = r.x + 14;
    m_panelW = r.width - 28;
    m_panelY = r.y + 50;
}

bool App::panelNumber(int id, const char* label, float& value) {
    uiDrawText(label, (int)m_panelX, (int)m_panelY + 6, 18, kSubtle);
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
    uiDrawText(label, (int)m_panelX, (int)m_panelY + 6, 18, kSubtle);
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
    uiDrawText(label, (int)m_panelX, (int)m_panelY + 6, 18, kSubtle);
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
            if (uiMeasure(test.c_str(), 16) > m_panelW && !line.empty()) {
                uiDrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
                m_panelY += 21;
                line = word;
            } else {
                line = test;
            }
            word.clear();
            if (ch == '\n') {
                uiDrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
                m_panelY += 21;
                line.clear();
            }
        } else {
            word += ch;
        }
    }
    if (!line.empty()) {
        uiDrawText(line.c_str(), (int)m_panelX, (int)m_panelY, 16, c);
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
        Color c = isMajor ? col::gridMajor : col::gridMinor;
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
        for (const Polygon2& o : shapeLoops(s, sk.shapes)) {
            size_t n = o.size();
            for (size_t i = 0; i + 1 < n; i++) DrawLine3D(nudge(sk.plane.to3D(o[i], 0.05f)), nudge(sk.plane.to3D(o[i + 1], 0.05f)), c);
            if (shapeClosed(s) && n > 2) DrawLine3D(nudge(sk.plane.to3D(o[n - 1], 0.05f)), nudge(sk.plane.to3D(o[0], 0.05f)), c);
        }
    }
    if (active && m_selectedShape >= 0) {
        for (const Shape& s : sk.shapes)
            if (s.id == m_selectedShape && shapeClosed(s) && !isMultiLoop(s)) drawRegionFill(sk, s.id, {235, 120, 20, 50});
    }
}

void App::drawPart() const {
    if (!m_part.loaded) return;
    Color c = kPartColor;
    if (m_mode == Mode::Sketch) c = col::partSketch;
    DrawModel(m_part.model, {0, 0, 0}, 1.0f, c);
    Vector3 cam = m_orbit.camera().position;
    auto nudge = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(Vector3Subtract(cam, p), 0.002f)); };
    if (m_showEdges)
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
    int w = uiMeasure(text.c_str(), 18);
    DrawRectangle((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, col::label);
    DrawRectangleLines((int)s.x - w / 2 - 5, (int)s.y - 12, w + 10, 22, col::labelBorder);
    uiDrawText(text.c_str(), (int)s.x - w / 2, (int)s.y - 9, 18, col::text);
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
// ---------------------------------------------------------------------------
// Top: dark app bar, tabs, ribbon with grouped tools
// ---------------------------------------------------------------------------
void App::setTip(int id, Rectangle r, const char* title, const char* body) {
    m_tipId    = id;
    m_tipRect  = r;
    m_tipTitle = title;
    m_tipBody  = body ? body : "";
}

bool App::iconButton(int id, Rectangle r, int iconId, const char* label, const char* tip, bool active, bool enabled) {
    Vector2 m = GetMousePosition();
    bool hover = enabled && CheckCollisionPointRec(m, r);
    if (active) DrawRectangleRounded(r, 0.18f, 6, col::accentSoft);
    else if (hover) DrawRectangleRounded(r, 0.18f, 6, col::hover);
    if (active) DrawRectangleRoundedLinesEx(r, 0.18f, 6, 1.0f, Fade(col::accent, 0.5f));
    Color ic = enabled ? col::text : col::faint;
    if (label && label[0] && !theme.compactRibbon) {
        icon((Icon)iconId, {r.x + (r.width - 30) / 2, r.y + 5, 30, 30}, ic);
        textCentered(label, {r.x, r.y + r.height - 19, r.width, 16}, 12, enabled ? col::text : col::faint);
    } else {
        float s = std::min(r.width, r.height) - 8;
        icon((Icon)iconId, {r.x + (r.width - s) / 2, r.y + (r.height - s) / 2, s, s}, ic);
    }
    if (hover) setTip(id, r, tip ? tip : label, nullptr);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        m_mouseUsed = true;
        return true;
    }
    return false;
}

void App::drawToolbar() {
    int W = GetScreenWidth();
    // App bar
    DrawRectangle(0, 0, W, kAppBarH, col::appBar);
    float x = 10;
    auto quick = [&](int id, Icon ic, const char* tip, bool enabled = true) {
        Rectangle r = {x, 4, 28, 26};
        Vector2 m = GetMousePosition();
        bool hover = enabled && CheckCollisionPointRec(m, r);
        if (hover) DrawRectangleRounded(r, 0.2f, 6, col::appBarHover);
        bool keepTheme = theme.colorIcons;
        theme.colorIcons = false;  // plain icons on the dark bar
        icon(ic, {r.x + 4, r.y + 3, 20, 20}, enabled ? col::appBarText : col::appBarFaint);
        theme.colorIcons = keepTheme;
        if (hover) setTip(id, r, tip, nullptr);
        x += 32;
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { m_mouseUsed = true; return true; }
        return false;
    };
    if (quick(1, Icon::New, "New project  (Ctrl+N)")) newDocument();
    if (quick(2, Icon::Open, "Open project  (Ctrl+O)")) openDocument();
    if (quick(3, Icon::Save, "Save project  (Ctrl+S)")) saveDocument(false);
    if (quick(4, Icon::Export, "Export STL for your slicer  (Ctrl+E)")) exportStl();
    x += 10;
    if (quick(5, Icon::Undo, "Undo  (Ctrl+Z)", !m_undo.empty())) undo();
    if (quick(6, Icon::Redo, "Redo  (Ctrl+Y)", !m_redo.empty())) redo();

    std::string name = m_path.empty() ? "Untitled" : m_path.substr(m_path.find_last_of("/\\") + 1);
    if (m_dirty) name += "  *";
    textCentered(name, {0, 0, (float)W, (float)kAppBarH}, 15, col::appBarText, Weight::Bold);
    float brandW = textWidth("ParametricCAD", 13);
    text("ParametricCAD", (float)W - brandW - 14, 10, 13, col::appBarFaint);
    {
        // Theme switch, left of the program name
        Rectangle r = {(float)W - brandW - 50, 4, 28, 26};
        bool hover = CheckCollisionPointRec(GetMousePosition(), r);
        if (hover) DrawRectangleRounded(r, 0.2f, 6, col::appBarHover);
        bool keepTheme = theme.colorIcons;
        theme.colorIcons = false;
        icon(Icon::Theme, {r.x + 5, r.y + 4, 18, 18}, col::appBarText);
        theme.colorIcons = keepTheme;
        static std::string s_tip;
        s_tip = std::string("Theme: ") + themeName(currentTheme()) + "  (click to switch)";
        if (hover) setTip(7, r, s_tip.c_str(), "Light, Dark, Compact or Graphite");
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { m_mouseUsed = true; cycleTheme(); }
    }

    // Tabs
    float ty = kAppBarH;
    DrawRectangle(0, (int)ty, W, kTabH, col::tabBar);
    bool sketching = m_mode == Mode::Sketch;
    auto tab = [&](float tx, const char* label, bool activeTab, Color accent) {
        float w = textWidth(label, 13, Weight::Bold) + 32;
        Rectangle r = {tx, ty + 4, w, (float)kTabH - 4};
        if (activeTab) {
            DrawRectangleRec(r, col::ribbon);
            DrawRectangle((int)r.x, (int)r.y, (int)r.width, 3, accent);
        }
        textCentered(label, {r.x, r.y + 1, r.width, r.height}, 13, activeTab ? col::text : col::subtle, Weight::Bold);
        return tx + w + 2;
    };
    float tx = tab(12, "SOLID", !sketching, col::accent);
    if (sketching) tab(tx, "SKETCH", true, col::ok);

    // Ribbon
    float ry = (float)kAppBarH + kTabH;
    DrawRectangle(0, (int)ry, W, kRibbonH, col::ribbon);
    DrawLine(0, kToolbarH, W, kToolbarH, col::ribbonLine);
    x = 14;
    const bool compact = theme.compactRibbon;
    const float bw = compact ? 36 : 62, bh = compact ? 32 : 56;
    auto groupStart = [&]() { return x; };
    auto groupEnd = [&](float start, const char* title) {
        float need = textWidth(title, 11, Weight::Bold) + 10;
        if (x - start < need) x = start + need;
        textCentered(title, {start, ry + bh + (compact ? 4 : 6), x - start - 4, 16}, 11, col::subtle, Weight::Bold);
        DrawLine((int)x + 4, (int)ry + 8, (int)x + 4, (int)(ry + kRibbonH - 8), col::ribbonLine);
        x += 14;
    };
    auto tool = [&](int id, Icon ic, const char* label, const char* tip, bool active, bool enabled = true) {
        bool r = iconButton(id, {x, ry + 4, bw, bh}, (int)ic, label, tip, active, enabled);
        x += bw + 2;
        return r;
    };

    if (sketching) {
        float g = groupStart();
        if (tool(20, Icon::Line, "Line", "Line  (L)\nClick point after point. Type a length + Enter.", m_tool == SketchTool::Line)) setSketchTool(SketchTool::Line);
        if (tool(21, Icon::Rect, "Rectangle", "Rectangle  (R)\nTwo corners, or type width Tab height.", m_tool == SketchTool::Rect)) setSketchTool(SketchTool::Rect);
        if (tool(22, Icon::Circle, "Circle", "Circle  (C)\nCentre, then size. Type a diameter.", m_tool == SketchTool::Circle)) setSketchTool(SketchTool::Circle);
        if (tool(23, Icon::Slot, "Slot", "Slot  (O)\nTwo ends, type length Tab width.", m_tool == SketchTool::Slot)) setSketchTool(SketchTool::Slot);
        if (tool(24, Icon::Polygon, "Polygon", "Polygon  (P)\nCentre, then size. Sides in the dialog.", m_tool == SketchTool::Polygon)) setSketchTool(SketchTool::Polygon);
        if (tool(31, Icon::Text, "Text", "Text  (T)\nClick where the text starts, then type.", m_tool == SketchTool::Text)) setSketchTool(SketchTool::Text);
        groupEnd(g, "CREATE");
        g = groupStart();
        if (tool(25, Icon::Select, "Select", "Select / move  (S)\nClick a shape to edit its numbers, drag to move.", m_tool == SketchTool::Select)) setSketchTool(SketchTool::Select);
        if (tool(32, Icon::Offset, "Offset", "Offset  (G)\nAn outline at a distance around the selected shape.", false, m_selectedShape >= 0)) offsetSelectedShape();
        if (tool(26, Icon::Delete, "Delete", "Delete the selected shape  (Del)", false, m_selectedShape >= 0)) deleteSelectedShape();
        groupEnd(g, "MODIFY");
        g = groupStart();
        if (tool(27, Icon::Extrude, "Extrude", "Extrude  (E)", false)) startFeature(FeatureType::Extrude);
        if (tool(28, Icon::Revolve, "Revolve", "Revolve  (V)", false)) startFeature(FeatureType::Revolve);
        groupEnd(g, "SOLID");
        g = groupStart();
        if (tool(29, Icon::LookAt, "Look At", "Look straight at the sketch", false))
            if (Feature* sk = currentSketch()) lookAt(sk->plane);
        groupEnd(g, "VIEW");
        g = groupStart();
        float fw = compact ? 36 : 86;
        Rectangle fr = {x, ry + 4, fw, bh};
        if (iconButton(30, fr, (int)Icon::Finish, "Finish Sketch", "Finish the sketch  (Enter)", false)) finishSketch();
        x += fw + 2;
        groupEnd(g, "FINISH");
    } else {
        bool copyOk = m_selectedFeature >= 0 && m_doc.find(m_selectedFeature) &&
                      m_doc.find(m_selectedFeature)->type != FeatureType::Sketch;
        float g = groupStart();
        if (tool(40, Icon::Sketch, "Sketch", "Create Sketch  (K)\nPick a plane or a flat face.", m_mode == Mode::PickPlane)) startSketch();
        groupEnd(g, "SKETCH");
        g = groupStart();
        bool extr = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Extrude;
        bool rev  = m_mode == Mode::PickProfile && m_newFeatureType == FeatureType::Revolve;
        if (tool(41, Icon::Extrude, "Extrude", "Extrude  (E)\nPull a closed shape into a solid, or cut with it.", extr)) startFeature(FeatureType::Extrude);
        if (tool(42, Icon::Revolve, "Revolve", "Revolve  (V)\nSpin a shape around a sketch axis.", rev)) startFeature(FeatureType::Revolve);
        if (tool(43, Icon::Pattern, "Pattern", "Pattern  (A)\nSelect a feature in the timeline first.", false, copyOk)) startCopy(FeatureType::Pattern);
        if (tool(44, Icon::Mirror, "Mirror", "Mirror  (I)\nSelect a feature in the timeline first.", false, copyOk)) startCopy(FeatureType::Mirror);
        groupEnd(g, "CREATE");
        g = groupStart();
        const Feature* selF = m_doc.find(m_selectedFeature);
        bool extOk = selF && selF->type == FeatureType::Extrude;
        auto modifyExtrude = [&](int which) {
            int id = m_selectedFeature;
            editFeature(id);
            Feature* f = m_doc.find(id);
            if (!f) return;
            if (which == 0 && f->endEdge == 0) f->endEdge = 1;
            if (which == 1 && f->endEdge == 0) f->endEdge = 2;
            if (which == 2) f->shell = true;
            m_focusField = -1;
            rebuild();
        };
        if (tool(49, Icon::Fillet, "Fillet", "Fillet  \nRound the edges of the selected extrude.", false, extOk)) modifyExtrude(0);
        if (tool(50, Icon::Chamfer, "Chamfer", "Chamfer\nBevel the edges of the selected extrude.", false, extOk)) modifyExtrude(1);
        if (tool(51, Icon::Shell, "Shell", "Shell\nHollow out the selected extrude.", false, extOk)) modifyExtrude(2);
        groupEnd(g, "MODIFY");
        g = groupStart();
        if (tool(45, Icon::Measure, "Measure", "Measure  (M)\nDistance between two points.", m_mode == Mode::Measure)) { enterModel(); m_mode = Mode::Measure; }
        groupEnd(g, "INSPECT");
        g = groupStart();
        if (tool(46, Icon::Fit, "Fit", "Fit the part in view  (F)", false)) fitView();
        if (tool(47, Icon::Home, "Home", "Home view  (0)", false)) setStandardView(0);
        groupEnd(g, "VIEW");
        g = groupStart();
        if (tool(48, Icon::Export, "STL", "Export STL  (Ctrl+E)\nFor your slicer.", false, !m_build.empty)) exportStl();
        groupEnd(g, "MAKE");
    }
}

// ---------------------------------------------------------------------------
// Left: browser
// ---------------------------------------------------------------------------
void App::drawTimeline() {
    int H = GetScreenHeight();
    const bool floating = theme.floatingBrowser;
    // L/BW: left edge and width of the browser; it is either a docked column or a card over the 3D view.
    const float L = floating ? 10.0f : 0.0f;
    const float BW = floating ? 236.0f : (float)kTimelineW;
    float top = (float)kToolbarH + (floating ? 10 : 1), bottom = (float)H - kStatusH;
    if (floating) {
        float h = m_browserOpen ? std::min(m_browserH, bottom - top - 60) : 30.0f;
        m_browserRect = {L, top, BW, h};
        DrawRectangleRounded({L + 1, top + 3, BW, h}, 0.04f, 6, col::shadow);
        DrawRectangleRounded(m_browserRect, m_browserOpen ? 0.04f : 0.2f, 6, Fade(col::panel, 0.96f));
        DrawRectangleRounded({L, top, BW, 30}, 0.2f, 6, col::panelHeader);
        if (m_browserOpen) DrawRectangle((int)L, (int)top + 20, (int)BW, 10, col::panelHeader);
        DrawRectangleRoundedLinesEx(m_browserRect, m_browserOpen ? 0.04f : 0.2f, 6, 1.0f, col::border);
    } else {
        m_browserRect = {0, top, BW, bottom - top};
        DrawRectangle(0, (int)top, (int)BW, (int)(bottom - top), col::panel);
        DrawLine((int)BW, (int)top, (int)BW, (int)bottom, col::border);
        DrawRectangle(0, (int)top, (int)BW, 30, col::panelHeader);
    }
    {
        // Header with a collapse arrow
        float hx = L + 12, hy = top + 11;
        if (m_browserOpen) DrawTriangle({hx, hy}, {hx + 4, hy + 6}, {hx + 8, hy}, col::subtle);
        else DrawTriangle({hx + 1, hy - 1}, {hx + 1, hy + 8}, {hx + 7, hy + 3.5f}, col::subtle);
        text("BROWSER", L + 26, top + 8, 12, col::subtle, Weight::Bold);
        Rectangle hr = {L, top, BW, 30};
        if (CheckCollisionPointRec(GetMousePosition(), hr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_browserOpen = !m_browserOpen;
            m_mouseUsed = true;
        }
        if (!m_browserOpen) {
            if (!floating) m_browserRect.height = 30;
            return;
        }
    }

    Vector2 m = GetMousePosition();
    float y = top + 38;
    auto row = [&](int depth, Icon ic, const std::string& label, bool selected, Color tc) {
        Rectangle r = {L + 4, y, BW - 8, 26};
        bool hover = CheckCollisionPointRec(m, r);
        if (selected) DrawRectangleRounded(r, 0.2f, 6, col::accentSoft);
        else if (hover) DrawRectangleRounded(r, 0.2f, 6, col::hover);
        float x = L + 12 + depth * 16.0f;
        icon(ic, {x, y + 4, 18, 18}, col::subtle);
        text(label, x + 24, y + 5, 14, tc);
        y += 28;
        return hover;
    };
    auto header = [&](int depth, const std::string& label) {
        float x = L + 12 + depth * 16.0f;
        DrawTriangle({x + 2, y + 9}, {x + 7, y + 16}, {x + 12, y + 9}, col::subtle);
        icon(Icon::Folder, {x + 16, y + 4, 18, 18}, col::subtle);
        text(label, x + 40, y + 5, 14, col::text, Weight::Bold);
        y += 28;
    };

    std::string docName = m_path.empty() ? "Untitled" : m_path.substr(m_path.find_last_of("/\\") + 1);
    header(0, docName);
    header(1, "Origin");
    const char* planeNames[3] = {"Top plane", "Front plane", "Right plane"};
    SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
    const char* planeShort[3] = {"Top", "Front", "Right"};
    for (int i = 0; i < 3; i++) {
        bool hover = row(2, Icon::Plane, planeNames[i], false, col::text);
        if (hover) setTip(200 + i, {L + 4, y - 28, BW - 8, 26}, "Click to start a sketch on this plane", nullptr);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode == Mode::EditFeature) finishFeature(true);
            createSketch(planes[i], planeShort[i]);
            return;
        }
    }
    header(1, "Sketches");
    for (Feature& f : m_doc.features) {
        if (f.type != FeatureType::Sketch) continue;
        bool sel = f.id == m_selectedFeature || f.id == m_sketchId;
        float rowY = y;
        bool hover = row(2, Icon::Sketch, f.name + "  (" + f.planeName + ")", sel, f.hidden ? col::subtle : col::text);
        Rectangle eye = {L + BW - 34, rowY + 3, 22, 20};
        bool eh = CheckCollisionPointRec(m, eye);
        icon(f.hidden ? Icon::EyeOff : Icon::Eye, eye, eh ? col::text : col::faint);
        if (eh) setTip(300 + f.id, eye, f.hidden ? "Show sketch" : "Hide sketch", nullptr);
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            if (eh) {
                f.hidden = !f.hidden;
                m_dirty = true;
                updateTitle();
                m_mouseUsed = true;
            } else if (hover) {
                m_mouseUsed = true;
                double now = GetTime();
                bool dbl = (now - m_lastClickTime < 0.4 && m_lastClickFeature == f.id);
                m_lastClickTime = now;
                m_lastClickFeature = f.id;
                if (dbl) { editSketch(f.id); return; }
                if (m_mode == Mode::EditFeature) finishFeature(true);
                if (m_mode == Mode::Sketch) finishSketch();
                if (m_mode != Mode::Model) enterModel();
                m_selectedFeature = f.id;
                return;
            }
        }
    }
    header(1, "Bodies");
    if (!m_build.empty) {
        float rowY = y;
        row(2, Icon::Body, "Body1", false, m_partHidden ? col::subtle : col::text);
        Rectangle eye = {L + BW - 34, rowY + 3, 22, 20};
        bool eh = CheckCollisionPointRec(m, eye);
        icon(m_partHidden ? Icon::EyeOff : Icon::Eye, eye, eh ? col::text : col::faint);
        if (eh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { m_partHidden = !m_partHidden; m_mouseUsed = true; }
    } else {
        text("(nothing yet)", L + 60, y + 5, 13, col::faint);
        y += 28;
    }

    // Part info: at the bottom of the docked column, or at the end of the card
    std::string info = m_build.empty ? "No solid yet" : std::to_string(m_build.tris.size()) + " triangles";
    float infoY = floating ? y + 30 : bottom - 24;
    if (floating) DrawLine((int)L + 10, (int)y + 6, (int)(L + BW - 10), (int)y + 6, col::border);
    text(info, L + 14, infoY, 13, col::subtle);
    if (!m_build.empty) {
        Vector3 s = Vector3Subtract(m_build.boundsMax, m_build.boundsMin);
        std::string size = fmt(s.x) + " x " + fmt(s.z) + " x " + fmt(s.y) + " mm";
        text(size, L + 14, infoY - 20, 13, col::subtle);
    }
    m_browserH = infoY + 26 - top;
}

// ---------------------------------------------------------------------------
// Bottom: timeline strip
// ---------------------------------------------------------------------------
void App::drawTimelineStrip() {
    int W = GetScreenWidth(), H = GetScreenHeight();
    float y = (float)H - kStatusH;
    DrawRectangle(0, (int)y, W, kStripH, col::strip);
    DrawLine(0, (int)y, W, (int)y, col::border);
    Vector2 m = GetMousePosition();

    // Step buttons: jump to the first / previous / next / last feature
    float x = 10;
    int selIndex = -1;
    for (size_t i = 0; i < m_doc.features.size(); i++)
        if (m_doc.features[i].id == m_selectedFeature) selIndex = (int)i;
    int n = (int)m_doc.features.size();
    for (int b = 0; b < 4; b++) {
        Rectangle r = {x, y + 11, 24, 24};
        int target = b == 0 ? 0 : b == 1 ? (selIndex < 0 ? n - 1 : selIndex - 1) : b == 2 ? (selIndex < 0 ? 0 : selIndex + 1) : n - 1;
        bool enabled = n > 0 && target >= 0 && target < n;
        bool hover = enabled && CheckCollisionPointRec(m, r);
        if (hover) DrawRectangleRounded(r, 0.25f, 6, col::hover);
        Color c = enabled ? (hover ? col::accent : col::subtle) : col::faint;
        float cx = r.x + 12, cy = r.y + 12;
        bool left = b < 2;
        float d = left ? -1.0f : 1.0f;
        if (b == 0 || b == 3) DrawRectangleV({cx + d * 5 - (left ? 1.5f : 0), cy - 5}, {1.6f, 10}, c);
        Vector2 t1 = {cx - d * 4, cy - 5}, t2 = {cx - d * 4, cy + 5}, t3 = {cx + d * 4, cy};
        DrawTriangle(t1, t2, t3, c);
        DrawTriangle(t1, t3, t2, c);
        static const char* tips[4] = {"First feature", "Previous feature", "Next feature", "Last feature"};
        if (hover) setTip(900 + b, r, tips[b], nullptr);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            if (m_mode == Mode::EditFeature) finishFeature(true);
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode != Mode::Model) enterModel();
            m_selectedFeature = m_doc.features[target].id;
            return;
        }
        x += 26;
    }
    x += 16;
    DrawLine((int)x - 10, (int)y + 8, (int)x - 10, (int)y + kStripH - 8, col::border);
    for (size_t i = 0; i < m_doc.features.size(); i++) {
        const Feature& f = m_doc.features[i];
        Rectangle r = {x, y + 6, 34, 34};
        bool hover = CheckCollisionPointRec(m, r);
        bool sel = f.id == m_selectedFeature || f.id == m_featureId || f.id == m_sketchId;
        bool err = i < m_build.errors.size() && !m_build.errors[i].empty();
        Color bg = sel ? col::accentSoft : hover ? col::hover : col::chip;
        DrawRectangleRounded(r, 0.2f, 6, bg);
        DrawRectangleRoundedLinesEx(r, 0.2f, 6, sel ? 2.0f : 1.0f, err ? col::error : sel ? col::accent : col::border);
        Icon ic = f.type == FeatureType::Sketch ? Icon::Sketch : f.type == FeatureType::Extrude ? (f.cut ? Icon::Cut : Icon::Extrude)
                : f.type == FeatureType::Revolve ? Icon::Revolve : f.type == FeatureType::Pattern ? Icon::Pattern : Icon::Mirror;
        icon(ic, {r.x + 5, r.y + 5, 24, 24}, err ? col::error : col::text);
        if (hover) {
            std::string tipBody;
            if (f.type == FeatureType::Extrude) tipBody = (f.cut ? "Cut, " : "Join, ") + fmt(f.distance) + " mm";
            if (f.type == FeatureType::Revolve) tipBody = fmt(f.angle) + " deg";
            if (f.type == FeatureType::Pattern) tipBody = std::to_string(f.count) + " copies";
            if (err) tipBody += (tipBody.empty() ? "" : "\n") + std::string("Problem: ") + m_build.errors[i];
            tipBody += (tipBody.empty() ? "" : "\n") + std::string("Double-click to edit");
            static std::string s_body;
            s_body = tipBody;
            setTip(1000 + f.id, r, f.name.c_str(), s_body.c_str());
        }
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
            m_mouseUsed = true;
            double now = GetTime();
            bool dbl = (now - m_lastClickTime < 0.4 && m_lastClickFeature == f.id);
            m_lastClickTime = now;
            m_lastClickFeature = f.id;
            if (dbl) { editFeature(f.id); return; }
            if (m_mode == Mode::EditFeature) finishFeature(true);
            if (m_mode == Mode::Sketch) finishSketch();
            if (m_mode != Mode::Model) enterModel();
            m_selectedFeature = f.id;
            return;
        }
        x += 40;
    }
    if (m_doc.features.empty()) text("Your features will line up here.", x, y + 16, 13, col::faint);
}

// ---------------------------------------------------------------------------
// Bottom of the 3D view: a small floating toolbar for the view
// ---------------------------------------------------------------------------
void App::drawNavBar() {
    if (!theme.navBar) { m_navRect = {}; return; }
    int W = GetScreenWidth(), H = GetScreenHeight();
    bool sketching = m_mode == Mode::Sketch;
    int count = sketching ? 8 : 7;
    float bs = 30, gap = 2, sep = 12;
    float w = count * (bs + gap) + 2 * sep + 12;
    float x = kViewLeft + (W - kViewLeft - w) / 2.0f, y = (float)H - kStatusH - 46;
    m_navRect = {x, y, w, bs + 8};
    DrawRectangleRounded({x + 1, y + 3, w, bs + 8}, 0.3f, 8, col::shadow);
    DrawRectangleRounded(m_navRect, 0.3f, 8, col::overlay);
    DrawRectangleRoundedLinesEx(m_navRect, 0.3f, 8, 1.0f, col::border);
    x += 6;
    auto btn = [&](int id, Icon ic, const char* tip, bool active) {
        bool r = iconButton(id, {x, y + 4, bs, bs}, (int)ic, nullptr, tip, active);
        x += bs + gap;
        return r;
    };
    auto separator = [&]() {
        DrawLine((int)(x + sep / 2 - 1), (int)y + 8, (int)(x + sep / 2 - 1), (int)(y + bs), col::border);
        x += sep;
    };
    if (btn(800, Icon::Orbit, "Orbit\nRight-drag in the view to orbit, middle-drag to pan.", false))
        message("Right-drag to orbit, middle-drag to pan, wheel to zoom");
    if (btn(801, Icon::ZoomIn, "Zoom in  (wheel)", false)) m_orbit.zoom(0.8f);
    if (btn(802, Icon::ZoomOut, "Zoom out  (wheel)", false)) m_orbit.zoom(1.25f);
    if (btn(803, Icon::Fit, "Fit  (F)", false)) fitView();
    separator();
    if (btn(804, Icon::Home, "Home view  (0)", false)) setStandardView(0);
    if (sketching && btn(805, Icon::LookAt, "Look at the sketch", false))
        if (Feature* sk = currentSketch()) lookAt(sk->plane);
    separator();
    if (btn(806, Icon::Grid, m_showGrid ? "Hide the grid" : "Show the grid", m_showGrid)) m_showGrid = !m_showGrid;
    if (btn(807, Icon::Edges, m_showEdges ? "Shaded without edges" : "Shaded with edges", m_showEdges)) m_showEdges = !m_showEdges;
}

// ---------------------------------------------------------------------------
// View cube (top right): click a face to look from that side
// ---------------------------------------------------------------------------
void App::drawViewCube() {
    int W = GetScreenWidth();
    (void)W;
    Rectangle area = cubeRect();
    Camera3D main = m_orbit.camera();
    Vector3 dir = Vector3Normalize(Vector3Subtract(main.position, main.target));
    Camera3D cam{};
    cam.position = Vector3Scale(dir, 6.6f);
    cam.target = {0, 0, 0};
    cam.up = {0, 1, 0};
    cam.fovy = 30;
    cam.projection = CAMERA_PERSPECTIVE;

    struct Face { Vector3 n; const char* label; };
    static const Face faces[6] = {{{0, 1, 0}, "TOP"}, {{0, -1, 0}, "BOTTOM"}, {{0, 0, 1}, "FRONT"},
                                  {{0, 0, -1}, "BACK"}, {{1, 0, 0}, "RIGHT"}, {{-1, 0, 0}, "LEFT"}};

    // Which face is under the mouse?
    m_cubeHover = -1;
    Vector2 m = GetMousePosition();
    if (CheckCollisionPointRec(m, area)) {
        Vector2 local = {(m.x - area.x) * 2, (m.y - area.y) * 2};
        Ray ray = GetScreenToWorldRayEx(local, cam, kCubeSize * 2, kCubeSize * 2);
        float best = 1e30f;
        for (int i = 0; i < 6; i++) {
            Vector3 n = faces[i].n;
            float denom = Vector3DotProduct(ray.direction, n);
            if (denom >= 0) continue;
            float t = (1.0f - Vector3DotProduct(ray.position, n)) / denom;
            Vector3 p = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
            if (std::fabs(p.x) <= 1.001f && std::fabs(p.y) <= 1.001f && std::fabs(p.z) <= 1.001f && t < best) {
                best = t;
                m_cubeHover = i;
            }
        }
        if (m_cubeHover >= 0) setTip(500 + m_cubeHover, area, faces[m_cubeHover].label, "Click to look from this side");
        if (m_cubeHover >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            Vector3 n = faces[m_cubeHover].n;
            float yaw = std::atan2(n.x, n.z) * RAD2DEG;
            if (std::fabs(n.y) > 0.5f) {  // keep the current heading when looking from top/bottom
                Vector3 d = Vector3Normalize(Vector3Subtract(main.position, main.target));
                yaw = std::atan2(d.x, d.z) * RAD2DEG;
            }
            m_orbit.setView(main.target, yaw, std::asin(n.y) * RAD2DEG, m_orbit.distance());
            m_mouseUsed = true;
        }
    }

    BeginTextureMode(m_cube);
    ClearBackground(BLANK);
    BeginMode3D(cam);
    for (int i = 0; i < 6; i++) {
        Vector3 n = faces[i].n;
        Vector3 u = std::fabs(n.y) > 0.5f ? Vector3{1, 0, 0} : Vector3{0, 1, 0};
        Vector3 v = Vector3CrossProduct(n, u);
        Vector3 c = n;
        Vector3 a = Vector3Add(c, Vector3Add(Vector3Scale(u, -1), Vector3Scale(v, -1)));
        Vector3 b = Vector3Add(c, Vector3Add(Vector3Scale(u, 1), Vector3Scale(v, -1)));
        Vector3 cc = Vector3Add(c, Vector3Add(Vector3Scale(u, 1), Vector3Scale(v, 1)));
        Vector3 d = Vector3Add(c, Vector3Add(Vector3Scale(u, -1), Vector3Scale(v, 1)));
        float shade = 0.80f + 0.20f * std::max(0.0f, Vector3DotProduct(n, dir));
        Color fc = i == m_cubeHover ? col::cubeHover
                                    : Color{(unsigned char)(col::cubeFace.r * shade), (unsigned char)(col::cubeFace.g * shade),
                                            (unsigned char)(col::cubeFace.b * shade), 255};
        rlDisableBackfaceCulling();
        DrawTriangle3D(a, b, cc, fc);
        DrawTriangle3D(a, cc, d, fc);
        rlDrawRenderBatchActive();
        rlEnableBackfaceCulling();
        Color ec = col::cubeEdge;
        DrawLine3D(a, b, ec); DrawLine3D(b, cc, ec); DrawLine3D(cc, d, ec); DrawLine3D(d, a, ec);
    }
    EndMode3D();
    // Labels on faces that point at us
    for (int i = 0; i < 6; i++) {
        float facing = Vector3DotProduct(faces[i].n, dir);
        if (facing < 0.25f) continue;
        Vector2 s = GetWorldToScreenEx(faces[i].n, cam, kCubeSize * 2, kCubeSize * 2);
        int size = 26;
        float tw = textWidth(faces[i].label, size, Weight::Bold);
        text(faces[i].label, s.x - tw / 2, s.y - size / 2.0f, size, Fade(col::cubeText, std::min(1.0f, (facing - 0.25f) * 2.5f)), Weight::Bold);
    }
    EndTextureMode();
}

void App::drawTooltip() {
    if (m_tipId != m_tipIdLast) {
        m_tipStart  = GetTime();
        m_tipIdLast = m_tipId;
    }
    if (m_tipId < 0 || GetTime() - m_tipStart < 0.45) return;
    // Split "Title\nmore lines"
    std::vector<std::string> lines;
    std::string all = m_tipTitle + (m_tipBody.empty() ? "" : "\n" + m_tipBody), cur;
    for (char c : all) {
        if (c == '\n') { lines.push_back(cur); cur.clear(); }
        else cur += c;
    }
    lines.push_back(cur);
    float w = 0;
    for (size_t i = 0; i < lines.size(); i++) w = std::max(w, textWidth(lines[i], 13, i == 0 ? Weight::Bold : Weight::Regular));
    float h = lines.size() * 18.0f + 12;
    float x = m_tipRect.x, y = m_tipRect.y + m_tipRect.height + 6;
    if (x + w + 20 > GetScreenWidth()) x = GetScreenWidth() - w - 24;
    if (y + h > GetScreenHeight()) y = m_tipRect.y - h - 6;
    DrawRectangleRounded({x + 2, y + 3, w + 20, h}, 0.15f, 6, col::shadow);
    DrawRectangleRounded({x, y, w + 20, h}, 0.15f, 6, col::tooltip);
    DrawRectangleRoundedLinesEx({x, y, w + 20, h}, 0.15f, 6, 1.0f, col::border);
    for (size_t i = 0; i < lines.size(); i++)
        text(lines[i], x + 10, y + 6 + i * 18.0f, 13, i == 0 ? col::text : col::subtle, i == 0 ? Weight::Bold : Weight::Regular);
}

void App::drawProperties() {
    if (!panelVisible()) return;
    int W = GetScreenWidth();
    float x = (float)(W - kPanelW - 14), y = (float)kToolbarH + 10;
    m_dialogRect = {x, y, (float)kPanelW, m_dialogH};
    DrawRectangleRounded({x + 2, y + 4, (float)kPanelW, m_dialogH}, 0.04f, 6, col::shadow);
    DrawRectangleRounded(m_dialogRect, 0.04f, 6, col::dialog);
    DrawRectangleRoundedLinesEx(m_dialogRect, 0.04f, 6, 1.0f, col::border);
    m_panelY = y + 40;
    drawPropertiesBody(x);
    float h = m_panelY - y + 6;
    if (h > 60) m_dialogH = h;
}

void App::drawPropertiesBody(float x) {
    int W = GetScreenWidth();
    (void)W;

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
        if (f->type == FeatureType::Extrude) {
            DrawLine((int)m_panelX, (int)m_panelY, (int)(m_panelX + m_panelW), (int)m_panelY, col::border);
            m_panelY += 8;
            panelNumber(3, "Taper (deg)", f->taper);
            int ee = f->endEdge;
            if (panelChoice("End edges", {"None", "Round", "Bevel"}, ee)) { f->endEdge = ee; rebuild(); }
            if (f->endEdge) panelNumber(4, f->endEdge == 1 ? "  Radius" : "  Size", f->endSize);
            int se = f->startEdge;
            if (panelChoice("Start edges", {"None", "Round", "Bevel"}, se)) { f->startEdge = se; rebuild(); }
            if (f->startEdge) panelNumber(5, f->startEdge == 1 ? "  Radius" : "  Size", f->startSize);
            int sh = f->shell ? 1 : 0;
            if (panelToggle("Shell", "Solid", "Hollow", sh)) { f->shell = sh == 1; rebuild(); }
            if (f->shell) {
                panelNumber(6, "  Wall", f->wall);
                int open = f->shellOpenEnd ? 0 : 1;
                if (panelToggle("  End", "Open", "Closed", open)) { f->shellOpenEnd = open == 0; rebuild(); }
            }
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
            case ShapeType::Text:
                panelTextField(90, "Text", s->text);
                panelNumber(12, "Height", s->h);
                panelNumber(10, "X", s->pos.x);
                panelNumber(11, "Y", s->pos.y);
                panelNumber(15, "Rotation (deg)", s->rotation);
                panelText("Extrude the text to emboss it. Draw it inside another shape to engrave it (or extrude it as Cut).", kSubtle);
                break;
            case ShapeType::Offset:
                panelNumber(91, "Distance", s->w);
                panelText("Positive = outward, negative = inward. Follows the original shape when it changes.", kSubtle);
                break;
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
    DrawRectangle(0, h - kStatusBarH, w, kStatusBarH, col::appBar);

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
        case SketchTool::Text:
            hint = "Click where the text should start (bottom left).";
            break;
        case SketchTool::Polygon:
            hint = m_started ? "Click to set size and rotation, or type a diameter + Enter. Change sides in the panel." : "Click the centre.";
            if (m_started) fields = {"Diameter"};
            break;
        }
        break;
    }

    text(hint, 12, (float)h - kStatusBarH + 6, 13, col::appBarText);

    // Typed dimensions while drawing: a floating input box near the bottom of the view.
    if (!fields.empty()) {
        float bw = 0;
        for (auto& f : fields) bw += textWidth(f + ":", 14) + 120;
        float bx = kViewLeft + (w - kViewLeft - bw) / 2.0f, by = (float)h - kStatusH - (theme.navBar ? 104 : 56);
        DrawRectangleRounded({bx - 10, by - 8, bw + 20, 44}, 0.2f, 6, col::overlay);
        DrawRectangleRoundedLinesEx({bx - 10, by - 8, bw + 20, 44}, 0.2f, 6, 1.0f, col::border);
        float x = bx;
        for (size_t i = 0; i < fields.size(); i++) {
            std::string label = fields[i] + ":";
            text(label, x, by + 6, 14, col::subtle);
            x += textWidth(label, 14) + 8;
            Rectangle box = {x, by, 100, 28};
            DrawRectangleRec(box, col::field);
            DrawRectangleLinesEx(box, (int)i == m_activeField ? 2.0f : 1.0f, (int)i == m_activeField ? kAccent : col::border);
            std::string v = m_fields[i].empty() ? "type..." : m_fields[i] + " mm";
            text(v, x + 8, by + 6, 14, m_fields[i].empty() ? col::faint : col::text);
            x += 112;
        }
    }

    if (GetTime() - m_messageTime < 4.0) {
        float mw = textWidth(m_message, 15);
        float cx = kViewLeft + (w - kViewLeft) / 2.0f;
        Rectangle r = {cx - mw / 2.0f - 16, kToolbarH + 14.0f, mw + 32, 34};
        DrawRectangleRounded(r, 0.4f, 8, {40, 45, 58, 235});
        textCentered(m_message, r, 15, WHITE);
    }
}

void App::draw() {
    m_tipId = -1;
    drawViewCube();  // renders into its own texture, before the main frame
    BeginDrawing();
    ClearBackground(col::bgTop);
    DrawRectangleGradientV(0, kToolbarH, GetScreenWidth(), GetScreenHeight() - kToolbarH - kStatusH, col::bgTop, col::bgBottom);

    Vector3 cam = m_orbit.camera().position;
    SetShaderValue(m_shader, m_viewPosLoc, &cam, SHADER_UNIFORM_VEC3);

    const Feature* active = m_doc.find(m_sketchId);
    BeginMode3D(m_orbit.camera());
    if (m_mode == Mode::Sketch && active) drawGrid(active->plane, 200, true);
    else if (m_showGrid) drawGrid(topPlane(), 200, false);

    if (!m_partHidden) drawPart();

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
        if (const Feature* f = m_doc.find(m_hoverSketch)) {
            bool multi = false;
            for (const Shape& s : f->shapes)
                if (s.id == m_hoverProfile && isMultiLoop(s)) multi = true;
            if (multi) {
                for (const Shape& s : f->shapes)
                    if (s.id == m_hoverProfile)
                        for (const Polygon2& l : shapeLoops(s, f->shapes))
                            for (size_t i = 0; i < l.size(); i++)
                                DrawLine3D(f->plane.to3D(l[i], 0.1f), f->plane.to3D(l[(i + 1) % l.size()], 0.1f), kHighlight);
            } else {
                drawRegionFill(*f, m_hoverProfile, {235, 120, 20, 90});
            }
        }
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
            case ShapeType::Text:
            case ShapeType::Offset:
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
        uiDrawText(names[m_hoverPlane], (int)mp.x + 16, (int)mp.y + 12, 18, kText);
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

    // View cube
    {
        Rectangle src = {0, 0, (float)m_cube.texture.width, -(float)m_cube.texture.height};
        Rectangle dst = cubeRect();
        DrawTexturePro(m_cube.texture, src, dst, {0, 0}, 0, WHITE);
        Rectangle home = {dst.x - 4, dst.y + dst.height - 4, 24, 24};
        bool hh = CheckCollisionPointRec(GetMousePosition(), home);
        icon(Icon::Home, home, hh ? col::accent : col::subtle);
        if (hh) setTip(600, home, "Home view  (0)", nullptr);
        if (hh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { setStandardView(0); m_mouseUsed = true; }
    }

    drawNavBar();
    drawToolbar();
    drawTimeline();
    drawTimelineStrip();
    drawProperties();
    drawStatus();
    drawTooltip();
    EndDrawing();
}
