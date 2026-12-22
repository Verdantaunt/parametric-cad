// DRAWING workspace: a paper sheet with flat views of the part, dimensions and a title block,
// exported as PDF or DXF. The views come from src/Drawing.cpp; this file is the screen side.

#include "App.h"
#include "Drawing.h"
#include "FileDialog.h"
#include "Ui.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {

constexpr float kDwgPanelW = 300;  // the settings panel docked on the right

// Draws the sheet on screen: sheet mm -> UI pixels.
class ScreenPainter : public dwg::Painter {
public:
    Vector2 origin{0, 0};
    float   zoom = 1;  // pixels per mm
    Vector2 S(Vector2 p) const { return {origin.x + p.x * zoom, origin.y + p.y * zoom}; }

    void polyline(const std::vector<Vector2>& pts, float width, int style, Color c) override {
        float px = std::max(1.0f, width * zoom * 0.9f);
        dwg::dashes(pts, style, [&](Vector2 a, Vector2 b) { DrawLineEx(S(a), S(b), px, c); });
    }
    void fill(const std::vector<Vector2>& pts, Color c) override {
        for (size_t i = 1; i + 1 < pts.size(); i++) {
            DrawTriangle(S(pts[0]), S(pts[i]), S(pts[i + 1]), c);
            DrawTriangle(S(pts[0]), S(pts[i + 1]), S(pts[i]), c);  // either winding
        }
    }
    void text(const std::string& s, Vector2 at, float h, float angleDeg, int align, Color c) override {
        float px = h * 1.21f * zoom;  // font size that gives letters about h mm tall, like Helvetica in the PDF
        if (px < 3) return;
        const Font& f = ui::font((int)std::ceil(px));
        float w = MeasureTextEx(f, s.c_str(), px, 0).x;
        Vector2 org = {align == 1 ? w / 2 : align == 2 ? w : 0, px * 0.8f};  // baseline
        DrawTextPro(f, s.c_str(), S(at), org, angleDeg, px, 0, c);
    }
    float textWidth(const std::string& s, float h) override {
        float px = std::max(h * 1.21f * zoom, 1.0f);
        return MeasureTextEx(ui::font((int)std::ceil(px)), s.c_str(), px, 0).x / zoom;
    }
};

float distToSeg(Vector2 p, Vector2 a, Vector2 b) {
    Vector2 ab = Vector2Subtract(b, a);
    float l2 = Vector2DotProduct(ab, ab);
    float t = l2 > 0 ? std::clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / l2, 0.0f, 1.0f) : 0;
    return Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t)));
}

std::string stem(const std::string& path) {
    size_t s = path.find_last_of("/\\");
    std::string n = s == std::string::npos ? path : path.substr(s + 1);
    size_t d = n.rfind('.');
    return d == std::string::npos ? n : n.substr(0, d);
}

}  // namespace

std::string App::drawingFileTitle() const { return m_path.empty() ? "Untitled" : stem(m_path); }

Rectangle App::drawingArea() const {
    return {0, (float)kToolbarH, ui::screenW() - kDwgPanelW, ui::screenH() - kToolbarH - kStatusBarH};
}

void App::enterDrawing(bool on) {
    if (on == m_drawingWs) return;
    if (on) {
        if (m_mode != Mode::Model) enterModel();
        m_drawingWs = true;
        m_dwgZoom = 0;  // fit at the next frame
        m_dwgTool = 0;
        m_dwgStep = 0;
        m_dwgSel = -1;
        updateDrawingViews();
        if (m_build.empty) message("Drawing: there is no part yet. Make one in DESIGN, then come back.");
    } else {
        m_drawingWs = false;
        if (m_focusField >= 860 && m_focusField < 870) m_focusField = -1;
    }
}

void App::updateDrawingViews() {
    // Only the bodies that are shown. Worked out again only when the part really changed.
    std::vector<Triangle3> tris;
    if (m_hiddenBodies.empty()) tris = m_build.tris;
    else
        for (size_t b = 0; b < m_build.bodyIds.size() && b < m_build.bodyTris.size(); b++)
            if (!m_hiddenBodies.count(m_build.bodyIds[b]))
                tris.insert(tris.end(), m_build.tris.begin() + m_build.bodyTris[b].first, m_build.tris.begin() + m_build.bodyTris[b].second);
    double sum = (double)tris.size();
    for (const Triangle3& t : tris) sum += t.a.x * 1.1 + t.a.y * 1.3 + t.a.z * 1.7 + t.b.x * 0.7 + t.c.y * 0.3 + t.c.z * 0.9;
    m_dwgBuild = m_buildCount;
    if (sum == m_dwgSum && m_dwgHave) return;
    m_dwgSum = sum;
    m_dwgHave = true;
    for (int v = 0; v < 4; v++) m_dwgViews[v] = dwg::projectView(tris, v);
}

std::vector<DrawingDim> App::drawingDims(int& autoCount) const {
    std::vector<DrawingDim> all;
    if (m_doc.drawing.autoDims) all = dwg::autoDimensions(m_doc.drawing, m_dwgViews);
    autoCount = (int)all.size();
    all.insert(all.end(), m_doc.drawing.dims.begin(), m_doc.drawing.dims.end());
    return all;
}

void App::exportDrawing(bool pdf, const std::string& given) {
    if (m_build.empty) { message("There is no part to draw yet"); return; }
    updateDrawingViews();
    std::string name = drawingFileTitle() + (pdf ? ".pdf" : ".dxf");
    std::string path = given.empty() ? saveFileDialog(pdf ? "PDF drawing" : "DXF drawing", pdf ? "pdf" : "dxf", name) : given;
    if (path.empty()) return;
    dwg::Layout l = dwg::layoutSheet(m_doc.drawing, m_dwgViews);
    int autoCount;
    std::vector<DrawingDim> dims = drawingDims(autoCount);
    std::string err = pdf ? dwg::writePdf(path, m_doc.drawing, l, m_dwgViews, dims, drawingFileTitle())
                          : dwg::writeDxf(path, m_doc.drawing, l, m_dwgViews, dims, drawingFileTitle());
    if (err.empty()) message("Saved the drawing as " + path + (pdf ? "" : " (paper size, mm)"));
    else message(err);
}

std::string App::drawingHint() const {
    if (m_dwgTool == 1) {
        if (m_dwgStep == 0) return "Dimension: click a corner or line end (it snaps), or click a circle for its diameter. Esc: back to Select.";
        if (m_dwgStep == 1) return "Click the second point in the same view.";
        return "Move the mouse to place the dimension (up/down = horizontal, sideways = vertical, corner = along), click to place.";
    }
    return "Drag views to move them, drag a dimension to move it. D: dimension  Del: delete  F: fit sheet  |  Wheel zoom, middle or right drag pan";
}

// Keys in the drawing workspace (Ctrl keys are handled before this).
void App::drawingKeys() {
    if (IsKeyPressed(KEY_ESCAPE)) {
        if (m_dwgStep > 0) m_dwgStep = 0;
        else if (m_dwgTool != 0) m_dwgTool = 0;
        else m_dwgSel = -1;
    }
    if (IsKeyPressed(KEY_D)) { m_dwgTool = 1; m_dwgStep = 0; }
    if (IsKeyPressed(KEY_S)) { m_dwgTool = 0; m_dwgStep = 0; }
    if (IsKeyPressed(KEY_F)) m_dwgZoom = 0;
    if ((IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) && m_dwgSel >= 0 && m_dwgSel < (int)m_doc.drawing.dims.size()) {
        beginChange();
        m_doc.drawing.dims.erase(m_doc.drawing.dims.begin() + m_dwgSel);
        m_dwgSel = -1;
        m_dirty = true;
        updateTitle();
    }
}

// Mouse in the drawing workspace: zoom, pan, pick, drag, dimension tool. Runs before draw().
void App::drawingInput() {
    if (m_dwgBuild != m_buildCount) updateDrawingViews();
    Rectangle area = drawingArea();
    dwg::Layout l = dwg::layoutSheet(m_doc.drawing, m_dwgViews);
    if (m_dwgZoom <= 0) {
        m_dwgZoom = std::min(area.width / l.paper.x, area.height / l.paper.y) * 0.94f;
        m_dwgOrigin = {area.x + (area.width - l.paper.x * m_dwgZoom) / 2, area.y + (area.height - l.paper.y * m_dwgZoom) / 2};
    }
    Vector2 mouse = GetMousePosition();
    bool inArea = CheckCollisionPointRec(mouse, area) && m_menuOpen < 0 &&
                  !(m_settingsOpen && CheckCollisionPointRec(mouse, m_settingsRect)) &&
                  !(m_historyOpen && CheckCollisionPointRec(mouse, m_historyRect));
    auto toSheet = [&](Vector2 s) { return Vector2{(s.x - m_dwgOrigin.x) / m_dwgZoom, (s.y - m_dwgOrigin.y) / m_dwgZoom}; };
    Vector2 ms = toSheet(mouse);
    float pxMm = 1 / m_dwgZoom;  // one pixel in sheet mm

    // zoom about the mouse, pan with the middle or right button
    if (inArea) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            float z = std::clamp(m_dwgZoom * std::pow(1.15f, wheel), 0.3f, 60.0f);
            m_dwgOrigin = {mouse.x - ms.x * z, mouse.y - ms.y * z};
            m_dwgZoom = z;
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) m_dwgPanning = true;
    }
    if (m_dwgPanning) {
        if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT))
            m_dwgOrigin = Vector2Add(m_dwgOrigin, GetMouseDelta());
        else m_dwgPanning = false;
    }

    int autoCount;
    std::vector<DrawingDim> dims = drawingDims(autoCount);
    ScreenPainter sp;
    sp.zoom = m_dwgZoom;
    sp.origin = m_dwgOrigin;

    // what is under the mouse
    m_dwgHover = -1;
    m_dwgHoverView = -1;
    m_dwgSnapOk = false;
    m_dwgCircleOk = false;
    if (inArea && !m_dwgPanning) {
        if (m_dwgTool == 0) {
            float best = 6 * pxMm;
            for (int k = autoCount; k < (int)dims.size(); k++) {
                const DrawingDim& d = dims[k];
                if (d.view < 0 || d.view > 2 || !l.shown[d.view]) continue;
                dwg::DimShape s = dwg::dimShape(d, l, sp.textWidth(dwg::dimText(d), 3.5f));
                for (const auto& [a, b] : s.lines) {
                    float dd = distToSeg(ms, a, b);
                    if (dd < best) { best = dd; m_dwgHover = k - autoCount; }
                }
                // the text: turn the mouse into the text's own direction
                float tw = sp.textWidth(s.text, 3.5f), ang = s.textAngle * DEG2RAD;
                Vector2 rel = Vector2Subtract(ms, s.textAt);
                float along = rel.x * std::cos(ang) + rel.y * std::sin(ang), up = -(-rel.x * std::sin(ang) + rel.y * std::cos(ang));
                float x0 = s.textAlign == 1 ? -tw / 2 : 0;
                if (along > x0 - 1 && along < x0 + tw + 1 && up > -1 && up < 4.5f) { m_dwgHover = k - autoCount; best = 0; }
            }
            if (m_dwgHover < 0)
                for (int v = 0; v < 4; v++) {
                    if (!l.shown[v]) continue;
                    Rectangle b = l.box[v];
                    if (CheckCollisionPointRec(ms, {b.x - 3, b.y - 3, b.width + 6, b.height + 6})) m_dwgHoverView = v;
                }
        } else {
            // dimension tool: snap to corners and line ends, else a circle's edge
            float best = 9 * pxMm;
            for (int v = 0; v < 3; v++) {
                if (!l.shown[v] || (m_dwgStep >= 1 && v != m_dwgDimView)) continue;
                for (Vector2 p : m_dwgViews[v].points) {
                    float dd = Vector2Distance(ms, l.toSheet(v, p));
                    if (dd < best) { best = dd; m_dwgSnapOk = true; m_dwgSnap = p; m_dwgSnapView = v; }
                }
            }
            if (!m_dwgSnapOk && m_dwgStep == 0) {
                float bestC = 6 * pxMm;
                for (int v = 0; v < 3; v++) {
                    if (!l.shown[v]) continue;
                    for (const dwg::Circle& c : m_dwgViews[v].circles) {
                        float dd = std::fabs(Vector2Distance(ms, l.toSheet(v, c.c)) - c.r * l.scale);
                        if (dd < bestC) { bestC = dd; m_dwgCircleOk = true; m_dwgCircle = c; m_dwgSnapView = v; }
                    }
                }
            }
        }
    }

    // the dimension being placed follows the mouse
    if (m_dwgTool == 1 && m_dwgStep == 2) {
        DrawingDim& d = m_dwgPending;
        if (d.kind == 3) {
            Vector2 c = l.toSheet(d.view, d.a);
            Vector2 rel = Vector2Subtract(ms, c);
            d.offset = std::atan2(rel.y, rel.x) * RAD2DEG;
            d.b.y = std::max(3.0f, Vector2Length(rel) - d.b.x * l.scale);
        } else {
            Vector2 a = l.toSheet(d.view, m_dwgP1), b = l.toSheet(d.view, m_dwgP2);
            float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
            bool inX = ms.x > x0 && ms.x < x1, inY = ms.y > y0 && ms.y < y1;
            if (x1 - x0 < 0.01f) d.kind = 1;
            else if (y1 - y0 < 0.01f) d.kind = 0;
            else if (inX && !inY) d.kind = 0;
            else if (inY && !inX) d.kind = 1;
            else if (!inX && !inY) d.kind = 2;
            Vector2 dirS = d.kind == 0 ? Vector2{1, 0} : d.kind == 1 ? Vector2{0, 1} : Vector2Normalize(Vector2Subtract(b, a));
            Vector2 n = {-dirS.y, dirS.x};
            d.a = m_dwgP1;
            d.b = m_dwgP2;
            d.offset = Vector2DotProduct(Vector2Subtract(ms, a), n);
        }
    }

    // dragging what was picked
    if (m_dwgDrag > 0) {
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_dwgDrag = 0;
        else {
            Vector2 delta = Vector2Subtract(ms, m_dwgDragStart);
            if (!m_dwgDragMoved && Vector2Length(delta) > 2 * pxMm) { beginChange(); m_dwgDragMoved = true; }
            if (m_dwgDragMoved) {
                DrawingSheet& sh = m_doc.drawing;
                if (m_dwgDrag == 1) {  // a view: projected views stay lined up with the front view
                    Vector2 m = Vector2Add(m_dwgDragFrom, delta);
                    if (m_dwgDragView == dwg::Top) m.x = m_dwgDragFrom.x;
                    if (m_dwgDragView == dwg::Side) m.y = m_dwgDragFrom.y;
                    sh.move[m_dwgDragView] = m;
                } else if (m_dwgDrag == 2 && m_dwgSel >= 0 && m_dwgSel < (int)sh.dims.size()) {
                    DrawingDim& d = sh.dims[m_dwgSel];
                    if (d.kind == 3) {
                        Vector2 rel = Vector2Subtract(ms, l.toSheet(d.view, d.a));
                        d.offset = std::atan2(rel.y, rel.x) * RAD2DEG;
                        d.b.y = std::max(3.0f, Vector2Length(rel) - d.b.x * l.scale);
                    } else {
                        Vector2 a = l.toSheet(d.view, d.a), b = l.toSheet(d.view, d.b);
                        Vector2 dirS = d.kind == 0 ? Vector2{1, 0} : d.kind == 1 ? Vector2{0, 1} : Vector2Normalize(Vector2Subtract(b, a));
                        d.offset = Vector2DotProduct(Vector2Subtract(ms, a), Vector2{-dirS.y, dirS.x});
                    }
                }
                m_dirty = true;
            }
        }
    }

    // clicks
    if (inArea && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) {
        if (m_focusField >= 0) m_focusField = -1;
        if (m_dwgTool == 0) {
            if (m_dwgHover >= 0) {
                m_dwgSel = m_dwgHover;
                m_dwgDrag = 2;
                m_dwgDragStart = ms;
                m_dwgDragMoved = false;
            } else if (m_dwgHoverView >= 0) {
                m_dwgSel = -1;
                m_dwgDrag = 1;
                m_dwgDragView = m_dwgHoverView;
                m_dwgDragStart = ms;
                m_dwgDragFrom = m_doc.drawing.move[m_dwgHoverView];
                m_dwgDragMoved = false;
            } else {
                m_dwgSel = -1;
            }
        } else if (m_dwgStep == 0) {
            if (m_dwgSnapOk) {
                m_dwgP1 = m_dwgSnap;
                m_dwgDimView = m_dwgSnapView;
                m_dwgStep = 1;
            } else if (m_dwgCircleOk) {
                m_dwgPending = DrawingDim{};
                m_dwgPending.view = m_dwgSnapView;
                m_dwgPending.kind = 3;
                m_dwgPending.a = m_dwgCircle.c;
                m_dwgPending.b = {m_dwgCircle.r, 8};
                m_dwgPending.offset = -45;
                m_dwgDimView = m_dwgSnapView;
                m_dwgStep = 2;
            } else {
                message("Click a corner or line end of a view (or a circle)");
            }
        } else if (m_dwgStep == 1) {
            if (m_dwgSnapOk && Vector2Distance(m_dwgSnap, m_dwgP1) > 1e-4f) {
                m_dwgP2 = m_dwgSnap;
                m_dwgPending = DrawingDim{};
                m_dwgPending.view = m_dwgDimView;
                m_dwgPending.a = m_dwgP1;
                m_dwgPending.b = m_dwgP2;
                m_dwgStep = 2;
            }
        } else {
            beginChange();
            m_doc.drawing.dims.push_back(m_dwgPending);
            m_dwgSel = (int)m_doc.drawing.dims.size() - 1;
            m_dwgStep = 0;
            m_dirty = true;
            updateTitle();
        }
    }
}

void App::drawDrawingSheet() {
    Rectangle area = drawingArea();
    DrawRectangleRec(area, col::bgBottom);
    if (m_dwgZoom <= 0) return;
    dwg::Layout l = dwg::layoutSheet(m_doc.drawing, m_dwgViews);
    BeginScissorMode((int)(area.x * ui::scale()), (int)(area.y * ui::scale()), (int)(area.width * ui::scale()), (int)(area.height * ui::scale()));
    ScreenPainter sp;
    sp.zoom = m_dwgZoom;
    sp.origin = m_dwgOrigin;
    // the paper, with a shadow
    Rectangle paper = {m_dwgOrigin.x, m_dwgOrigin.y, l.paper.x * m_dwgZoom, l.paper.y * m_dwgZoom};
    DrawRectangleRec({paper.x + 4, paper.y + 4, paper.width, paper.height}, Color{0, 0, 0, 90});
    DrawRectangleRec(paper, Color{252, 252, 250, 255});
    DrawRectangleLinesEx(paper, 1, col::border);

    int autoCount;
    std::vector<DrawingDim> dims = drawingDims(autoCount);
    dwg::Highlight hl;
    hl.select = col::accent;
    hl.hover = Color{230, 120, 20, 255};
    if (m_dwgSel >= 0) hl.selectedDim = autoCount + m_dwgSel;
    if (m_dwgHover >= 0 && m_dwgHover != m_dwgSel) hl.hoverDim = autoCount + m_dwgHover;
    if (m_build.empty) {
        text("No part yet: make one in the DESIGN workspace.", paper.x + 30, paper.y + 30, 18, Color{90, 90, 90, 255});
    }
    dwg::paintSheet(sp, m_doc.drawing, l, m_dwgViews, dims, drawingFileTitle(), hl);

    // a box around the view under the mouse (it can be dragged)
    if (m_dwgTool == 0 && m_dwgHoverView >= 0 && m_dwgDrag == 0 && m_screenshot.empty()) {
        Rectangle b = l.box[m_dwgHoverView];
        Vector2 p0 = sp.S({b.x - 3, b.y - 3}), p1 = sp.S({b.x + b.width + 3, b.y + b.height + 3});
        DrawRectangleLinesEx({p0.x, p0.y, p1.x - p0.x, p1.y - p0.y}, 1, Fade(col::accent, 0.7f));
        text(dwg::viewName(m_dwgHoverView), p0.x + 3, p0.y - 18, 14, col::accent);
    }
    if (m_dwgDrag == 1) {
        Rectangle b = l.box[m_dwgDragView];
        Vector2 p0 = sp.S({b.x - 3, b.y - 3}), p1 = sp.S({b.x + b.width + 3, b.y + b.height + 3});
        DrawRectangleLinesEx({p0.x, p0.y, p1.x - p0.x, p1.y - p0.y}, 1, col::accent);
    }
    // dimension tool: snap marker, first point, the dimension being placed
    if (m_dwgTool == 1) {
        Color hc = Color{230, 120, 20, 255};
        if (m_dwgStep >= 1) {
            Vector2 p = sp.S(l.toSheet(m_dwgDimView, m_dwgP1));
            DrawCircleV(p, 4, col::accent);
        }
        if (m_dwgSnapOk) {
            Vector2 p = sp.S(l.toSheet(m_dwgSnapView, m_dwgSnap));
            DrawRectangleLinesEx({p.x - 5, p.y - 5, 10, 10}, 2, hc);
        } else if (m_dwgCircleOk) {
            Vector2 c = sp.S(l.toSheet(m_dwgSnapView, m_dwgCircle.c));
            DrawRing(c, m_dwgCircle.r * l.scale * m_dwgZoom - 1.5f, m_dwgCircle.r * l.scale * m_dwgZoom + 1.5f, 0, 360, 64, hc);
        }
        if (m_dwgStep == 2) {
            std::vector<DrawingDim> one = {m_dwgPending};
            dwg::DimShape s = dwg::dimShape(m_dwgPending, l, sp.textWidth(dwg::dimText(m_dwgPending), 3.5f));
            for (const auto& [a, b] : s.lines) sp.polyline({a, b}, 0.25f, 0, hc);
            for (const auto& ar : s.arrows) sp.fill(ar, hc);
            sp.text(s.text, s.textAt, 3.5f, s.textAngle, s.textAlign, hc);
        }
    }
    EndScissorMode();
    // zoom read-out
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s  %s  |  zoom %d%%", dwg::paperName(m_doc.drawing.paper), dwg::scaleText(l.scale).c_str(),
                  (int)std::round(m_dwgZoom / (96 / 25.4f) * 100));
    text(buf, area.x + 10, area.y + area.height - 22, 13, col::subtle);
}

// Settings for the sheet on the right: paper, scale, views, title block, selected dimension, export.
void App::drawDrawingPanel() {
    Rectangle r = {ui::screenW() - kDwgPanelW, (float)kToolbarH, kDwgPanelW, ui::screenH() - kToolbarH - kStatusBarH};
    DrawRectangleRec(r, col::panel);
    DrawLine((int)r.x, (int)r.y, (int)r.x, (int)(r.y + r.height), col::border);
    if (CheckCollisionPointRec(GetMousePosition(), r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        // a click in the panel: widgets below take it; keep it away from the sheet
    }
    titleBar({r.x + 1, r.y + 1, r.width - 2, 24}, "Drawing");
    m_panelX = r.x + 12;
    m_panelW = r.width - 24;
    m_panelY = r.y + 34;
    DrawingSheet& sh = m_doc.drawing;
    dwg::Layout l = dwg::layoutSheet(sh, m_dwgViews);
    auto section = [&](const char* t) {
        text(t, m_panelX, m_panelY + 2, 12, col::subtle, Weight::Bold);
        m_panelY += 20;
    };
    auto onOff = [&](const char* label, bool& v) {
        int i = v ? 0 : 1;
        if (panelToggle(label, "On", "Off", i)) { beginChange(); v = i == 0; m_dirty = true; }
    };
    section("SHEET");
    int paper = sh.paper;
    if (panelChoice("Paper", {"A4", "A3", "A2"}, paper)) { beginChange(); sh.paper = paper; m_dwgZoom = 0; m_dirty = true; }
    {
        text("Scale", m_panelX, m_panelY + 4, 16, col::subtle);
        float bx = m_panelX + m_panelW - 170;
        int cur = 0;
        for (int i = 0; i < dwg::kScaleCount; i++)
            if (std::fabs(dwg::kScales[i] - l.scale) < 1e-6f) cur = i;
        if (button({bx, m_panelY, 26, 24}, "-", false, cur < dwg::kScaleCount - 1)) { beginChange(); sh.scaleIndex = cur + 1; m_dirty = true; }
        textCentered(dwg::scaleText(l.scale), {bx + 28, m_panelY, 60, 24}, 14, col::text, Weight::Bold);
        if (button({bx + 90, m_panelY, 26, 24}, "+", false, cur > 0)) { beginChange(); sh.scaleIndex = cur - 1; m_dirty = true; }
        if (button({bx + 120, m_panelY, 50, 24}, "Auto", sh.scaleIndex < 0)) { beginChange(); sh.scaleIndex = -1; m_dirty = true; }
        m_panelY += 30;
        rowLine();
    }
    int proj = sh.projection;
    if (panelToggle("Projection", "1st (ISO)", "3rd (US)", proj)) { beginChange(); sh.projection = proj; m_dirty = true; }
    onOff("Hidden lines", sh.hidden);
    onOff("Centre lines", sh.centreLines);
    onOff("Isometric view", sh.iso);
    onOff("Auto dimensions", sh.autoDims);
    if (panelButton("Put views back in place")) {
        beginChange();
        for (Vector2& m : sh.move) m = {0, 0};
        m_dirty = true;
    }
    m_panelY += 4;
    section("TITLE BLOCK");
    panelTextField(860, "Title", sh.title);
    if (sh.title.empty() && m_focusField != 860) text(drawingFileTitle(), m_panelX + m_panelW - 164, m_panelY - 26, 13, col::faint);
    panelTextField(861, "Part number", sh.partNo);
    panelTextField(862, "Material", sh.material);
    panelTextField(863, "Drawn by", sh.drawnBy);
    panelTextField(864, "Date", sh.date);
    if (sh.date.empty() && m_focusField != 864) text("today", m_panelX + m_panelW - 164, m_panelY - 26, 13, col::faint);
    m_panelY += 4;
    if (m_dwgSel >= 0 && m_dwgSel < (int)sh.dims.size()) {
        section("DIMENSION");
        DrawingDim& d = sh.dims[m_dwgSel];
        text("Shows", m_panelX, m_panelY + 4, 16, col::subtle);
        text(dwg::dimText(d), m_panelX + m_panelW - 170, m_panelY + 4, 16, col::text, Weight::Bold);
        m_panelY += 30;
        rowLine();
        panelTextField(865, "Before (2x, R)", d.prefix);
        panelTextField(866, "After (H7, +-0.1)", d.suffix);
        if (m_dwgSel >= 0 && m_dwgSel < (int)sh.dims.size() && panelButton("Delete dimension  (Del)")) {
            beginChange();
            sh.dims.erase(sh.dims.begin() + m_dwgSel);
            m_dwgSel = -1;
            m_dirty = true;
        }
        m_panelY += 4;
    }
    section("EXPORT");
    float bw = (m_panelW - 6) / 2;
    if (button({m_panelX, m_panelY, bw, 28}, "PDF...", false, !m_build.empty)) exportDrawing(true);
    if (button({m_panelX + bw + 6, m_panelY, bw, 28}, "DXF...", false, !m_build.empty)) exportDrawing(false);
    m_panelY += 36;
    if (CheckCollisionPointRec(GetMousePosition(), r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_mouseUsed = true;
}

// The whole sheet as a picture `w` pixels wide, for the documentation pages.
Image App::renderDrawing(const Document& doc, const BuildResult& b, const std::string& title, int w) {
    dwg::ViewGeom views[4];
    for (int v = 0; v < 4; v++) views[v] = dwg::projectView(b.tris, v);
    dwg::Layout l = dwg::layoutSheet(doc.drawing, views);
    std::vector<DrawingDim> dims;
    if (doc.drawing.autoDims) dims = dwg::autoDimensions(doc.drawing, views);
    dims.insert(dims.end(), doc.drawing.dims.begin(), doc.drawing.dims.end());
    int W = w * 2, H = (int)std::lround(W * l.paper.y / l.paper.x);
    RenderTexture2D rt = LoadRenderTexture(W, H);
    if (rt.id == 0) return Image{};
    BeginTextureMode(rt);
    ClearBackground(Color{252, 252, 250, 255});
    ScreenPainter sp;
    sp.zoom = W / l.paper.x;
    dwg::paintSheet(sp, doc.drawing, l, views, dims, title, {});
    EndTextureMode();
    Image img = LoadImageFromTexture(rt.texture);
    UnloadRenderTexture(rt);
    ImageFlipVertical(&img);
    ImageResize(&img, w, H / 2);
    return img;
}
