// DRAWING workspace: a paper sheet with views, sections and details of the part, dimensions, notes, a parts list with
// balloons and a title block,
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

// Did a section or detail change so that its view must be worked out again? (Moving or renaming it doesn't count.)
bool dwgExtrasChanged(const std::vector<DrawingView>& a, const std::vector<DrawingView>& b) {
    if (a.size() != b.size()) return true;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i].kind != b[i].kind || a[i].parent != b[i].parent || a[i].flip != b[i].flip || !Vector2Equals(a[i].a, b[i].a) || !Vector2Equals(a[i].b, b[i].b)) return true;
    return false;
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
        m_dwgTool = kDwgSelect;
        m_dwgStep = 0;
        m_dwgSel = m_dwgHover = m_dwgDrag = {};
        updateDrawingViews();
        if (m_build.empty) message("Drawing: there is no part yet. Make one in DESIGN, then come back.");
    } else {
        dwgCancel();
        m_drawingWs = false;
        if ((m_focusField >= 860 && m_focusField < 870) || (m_focusField >= 1800 && m_focusField < 1850)) m_focusField = -1;
    }
}

void App::updateDrawingViews() {
    // Only the bodies that are shown. Worked out again only when the part really changed.
    double sum = (double)m_build.tris.size() + 1e3 * m_hiddenBodies.size();
    for (int b : m_hiddenBodies) sum += b * 7.3;
    for (const Triangle3& t : m_build.tris) sum += t.a.x * 1.1 + t.a.y * 1.3 + t.a.z * 1.7 + t.b.x * 0.7 + t.c.y * 0.3 + t.c.z * 0.9;
    for (size_t i = 0; i < m_build.bodyIds.size() && i < m_build.bodyTris.size(); i++) sum += m_build.bodyIds[i] * 3.1 * (i + 1) + m_build.bodyTris[i].second * 0.17;
    m_dwgBuild = m_buildCount;
    if (sum != m_dwgSum || !m_dwgHave || m_dwgExploded != m_doc.drawing.exploded) {
        dwg::buildViews(m_dwgModel, m_build, m_hiddenBodies, m_doc.drawing.exploded);
        dwg::buildExtraViews(m_dwgModel, m_build, m_hiddenBodies, m_doc.drawing);
    } else if (dwgExtrasChanged(m_dwgExtra, m_doc.drawing.views)) {
        dwg::buildExtraViews(m_dwgModel, m_build, m_hiddenBodies, m_doc.drawing);
    }
    m_dwgExtra = m_doc.drawing.views;
    m_dwgSum = sum;
    m_dwgExploded = m_doc.drawing.exploded;
    m_dwgHave = true;
}

void App::exportDrawing(bool pdf, const std::string& given) {
    if (given.empty() && missingSteps([this, pdf] { exportDrawing(pdf, ""); })) return;
    if (m_build.empty) { message("There is no part to draw yet"); return; }
    dwgCancel();
    updateDrawingViews();
    std::string name = drawingFileTitle() + (pdf ? ".pdf" : ".dxf");
    std::string path = given.empty() ? saveFileDialog(pdf ? "PDF drawing" : "DXF drawing", pdf ? "pdf" : "dxf", name) : given;
    if (path.empty()) return;
    dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle());
    std::string err = pdf ? dwg::writePdf(path, sc) : dwg::writeDxf(path, sc);
    if (err.empty()) message("Saved the drawing as " + path + (pdf ? "" : " (paper size, mm)"));
    else message(err);
}

std::string App::drawingHint() const {
    switch (m_dwgTool) {
    case kDwgDim:
        if (m_dwgStep == 0) return "Dimension: click a corner or line end (it snaps), or click a circle for its diameter. Esc: back to Select.";
        if (m_dwgStep == 1) return "Click the second point in the same view.";
        return "Move the mouse to place the dimension (up/down = horizontal, sideways = vertical, corner = along), click to place.";
    case kDwgSection:
        if (m_dwgStep == 0) return "Section: click where the cut starts, in the front, top or side view. It snaps to corners and hole centres.";
        if (m_dwgStep == 1) return "Click where the cut ends (level and upright lines snap). The whole part is cut along this line.";
        return "Move the section to where it should be, on the side you want to look from it. Click to place. Esc: cancel.";
    case kDwgDetail:
        if (m_dwgStep == 0) return "Detail: click the middle of the area to show bigger.";
        if (m_dwgStep == 1) return "Move the mouse to set the size of the circle, then click.";
        return "Move the detail to where it should be, click to place. Esc: cancel.";
    case kDwgBalloon:
        return m_dwgStep == 0 ? "Balloon: click a part in any view. Esc: back to Select." : "Click where the number goes. Esc: cancel.";
    case kDwgNote:
        return m_dwgStep == 0 ? "Note: click what it points at, or an empty spot for text without an arrow." : "Click where the text goes. Esc: cancel.";
    }
    return "Click anything to change it, drag to move it.  D dimension, C section, M detail, P parts list, B balloon, T note, Del delete, F fit  |  Wheel zoom, right drag pan";
}

// ---------------------------------------------------------------------------
// Tools
// ---------------------------------------------------------------------------
void App::setDwgTool(int tool) {
    dwgCancel();
    m_dwgTool = tool;
    m_dwgHover = {};
    if (tool != kDwgSelect) m_dwgSel = {};
}

void App::dwgCancel() {
    if (m_dwgStep == 2 && m_dwgTool != kDwgDim && m_dwgTool != kDwgSelect) {  // it was already on the sheet: take it off again
        m_doc.drawing = m_dwgBefore;
        if (!m_undo.empty()) m_undo.pop_back();
        m_dwgSel = {};
        updateDrawingViews();
    }
    m_dwgStep = 0;
}

DrawingDim& App::dwgAutoEdit(const std::string& key) {
    for (DrawingDim& e : m_doc.drawing.autoEdits) if (e.key == key) return e;
    DrawingDim e;
    e.key = key;
    m_doc.drawing.autoEdits.push_back(e);
    return m_doc.drawing.autoEdits.back();
}

DrawingDim* App::dwgSelectedDim() {
    DrawingSheet& sh = m_doc.drawing;
    if (m_dwgSel.kind == dwg::Pick::Dim && m_dwgSel.index >= 0 && m_dwgSel.index < (int)sh.dims.size()) return &sh.dims[m_dwgSel.index];
    if (m_dwgSel.kind == dwg::Pick::AutoDim) return &dwgAutoEdit(m_dwgSel.key);
    return nullptr;
}

void App::dwgDelete() {
    using P = dwg::Pick;
    DrawingSheet& sh = m_doc.drawing;
    const int i = m_dwgSel.index;
    if (m_dwgSel.kind == P::None) return;
    if (m_dwgSel.kind == P::View && i < dwg::FirstExtra) {
        if (i != dwg::Iso) { message("The front, top and side views stay on the sheet. Switch the isometric view off with its button."); return; }
        beginChange();
        sh.iso = false;
        m_dwgSel = {};
        return;
    }
    beginChange();
    switch (m_dwgSel.kind) {
    case P::Dim: if (i >= 0 && i < (int)sh.dims.size()) sh.dims.erase(sh.dims.begin() + i); break;
    case P::AutoDim: dwgAutoEdit(m_dwgSel.key).hide = true; break;
    case P::View: case P::Cut: dwg::removeView(sh, i); break;
    case P::Note: if (i >= 0 && i < (int)sh.notes.size()) sh.notes.erase(sh.notes.begin() + i); break;
    case P::Table: case P::Row: sh.partsList = false; break;
    case P::Balloon: {  // every balloon of this item, and no automatic one instead
        for (const dwg::PartItem& it : dwg::partItems(m_doc, m_dwgModel.bodies)) {
            if (it.bodies[0] != i) continue;
            sh.balloons.erase(std::remove_if(sh.balloons.begin(), sh.balloons.end(), [&](const DrawingBalloon& b) {
                return std::find(it.bodies.begin(), it.bodies.end(), b.body) != it.bodies.end(); }), sh.balloons.end());
        }
        if (sh.autoBalloons) { DrawingBalloon b; b.body = i; b.hide = true; sh.balloons.push_back(b); }
        break;
    }
    default: break;
    }
    m_dwgSel = m_dwgHover = {};
    updateDrawingViews();
}

// Keys in the drawing workspace (Ctrl keys are handled before this).
void App::drawingKeys() {
    if (IsKeyPressed(KEY_ESCAPE)) {
        if (m_dwgStep > 0) dwgCancel();
        else if (m_dwgTool != kDwgSelect) setDwgTool(kDwgSelect);
        else m_dwgSel = {};
    }
    if (IsKeyPressed(KEY_S)) setDwgTool(kDwgSelect);
    if (IsKeyPressed(KEY_F)) m_dwgZoom = 0;
    if (!m_build.empty) {
        if (IsKeyPressed(KEY_D)) setDwgTool(kDwgDim);
        if (IsKeyPressed(KEY_C)) setDwgTool(kDwgSection);
        if (IsKeyPressed(KEY_M)) setDwgTool(kDwgDetail);
        if (IsKeyPressed(KEY_B)) setDwgTool(kDwgBalloon);
        if (IsKeyPressed(KEY_T)) setDwgTool(kDwgNote);
        if (IsKeyPressed(KEY_P)) {
            dwgCancel();
            beginChange();
            m_doc.drawing.partsList = !m_doc.drawing.partsList;
            if (m_doc.drawing.partsList) m_doc.drawing.autoBalloons = true;
        }
    }
    if ((IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) && m_dwgStep == 0) dwgDelete();
}

// A dimension follows the mouse.
static void dimTo(DrawingDim& d, const dwg::Layout& l, Vector2 ms) {
    Vector2 a = l.toSheet(d.view, d.a);
    if (d.kind == 3) {
        Vector2 rel = Vector2Subtract(ms, a);
        d.offset = std::atan2(rel.y, rel.x) * RAD2DEG;
        d.b.y = std::max(3.0f, Vector2Length(rel) - d.b.x * l.viewScale(d.view));
        return;
    }
    Vector2 b = l.toSheet(d.view, d.b);
    Vector2 dir = d.kind == 0 ? Vector2{1, 0} : d.kind == 1 ? Vector2{0, 1} : Vector2Normalize(Vector2Subtract(b, a));
    d.offset = Vector2DotProduct(Vector2Subtract(ms, a), Vector2{-dir.y, dir.x});
}

void App::dwgDragTo(const dwg::Scene& sc, Vector2 ms) {
    using P = dwg::Pick;
    DrawingSheet& sh = m_doc.drawing;
    const dwg::Layout& l = sc.l;
    const Vector2 delta = Vector2Subtract(ms, m_dwgDragStart);
    const int i = m_dwgDrag.index;
    const Vector2 to = Vector2Add(m_dwgDragFrom, delta);
    switch (m_dwgDrag.kind) {
    case P::View:
        if (i >= dwg::FirstExtra) { if (i - dwg::FirstExtra < (int)sh.views.size()) sh.views[i - dwg::FirstExtra].pos = to; break; }
        sh.move[i] = to;  // projected views stay lined up with the front view
        if (i == dwg::Top) sh.move[i].x = m_dwgDragFrom.x;
        if (i == dwg::Side) sh.move[i].y = m_dwgDragFrom.y;
        break;
    case P::Cut: {
        if (i - dwg::FirstExtra >= (int)sh.views.size()) break;
        DrawingView& v = sh.views[i - dwg::FirstExtra];
        float k = l.viewScale(v.parent);
        Vector2 d = {delta.x / k, -delta.y / k};
        v.a = Vector2Add(m_dwgDragFrom, d);
        if (v.kind == 0) v.b = Vector2Add(m_dwgDragFrom2, d);
        break;
    }
    case P::Dim:
        if (i < (int)sh.dims.size()) dimTo(sh.dims[i], l, ms);
        break;
    case P::AutoDim:
        for (int k = 0; k < sc.autoCount; k++)
            if (sc.dims[k].key == m_dwgDrag.key) {
                DrawingDim d = sc.dims[k];
                dimTo(d, l, ms);
                DrawingDim& e = dwgAutoEdit(d.key);
                e.offset = d.offset;
                e.b.y = d.b.y;
                e.moved = true;
            }
        break;
    case P::Balloon: {
        const dwg::Balloon* b = nullptr;
        for (const dwg::Balloon& x : sc.balloons) if (sc.items[x.item].bodies[0] == i && !b) b = &x;
        if (!b) break;
        if (b->hand < 0) sh.balloons.push_back({b->body, b->view, l.toView(b->view, b->tip), to, false});  // from now on it stays where you put it
        else if (b->hand < (int)sh.balloons.size()) sh.balloons[b->hand].pos = to;
        break;
    }
    case P::Note: if (i < (int)sh.notes.size()) sh.notes[i].pos = to; break;
    case P::Table: case P::Row: {
        Vector2 home = Vector2Subtract({l.parts.x, l.parts.y}, sh.partsMove);
        sh.partsMove = {std::clamp(to.x, l.frame.x - home.x, l.frame.x + l.frame.width - l.parts.width - home.x),
                        std::clamp(to.y, l.frame.y - home.y, l.frame.y + l.frame.height - l.parts.height - home.y)};
        if (Vector2Length(sh.partsMove) < 3) sh.partsMove = {0, 0};  // back in its corner
        break;
    }
    default: break;
    }
}

void App::dwgPlace(const dwg::Scene& sc, Vector2 ms) {
    DrawingSheet& sh = m_doc.drawing;
    const dwg::Layout& l = sc.l;
    if (m_dwgTool == kDwgNote && !sh.notes.empty()) {
        DrawingNote& n = sh.notes.back();
        n.pos = n.view < 0 ? ms : Vector2Subtract(ms, l.centre[n.view]);
    } else if (m_dwgTool == kDwgBalloon && !sh.balloons.empty()) {
        DrawingBalloon& b = sh.balloons.back();
        b.pos = Vector2Subtract(ms, l.centre[b.view]);
    } else if (!sh.views.empty()) {
        DrawingView& v = sh.views.back();
        Vector2 p = Vector2Subtract(ms, l.centre[v.parent]);
        if (v.kind == 0) {
            // The side decides which way it looks. First angle: what you see looking right is drawn on the right.
            Vector2 a = l.toSheet(v.parent, v.a), d = Vector2Normalize(Vector2Subtract(l.toSheet(v.parent, v.b), a));
            Vector2 n = {-d.y, d.x};  // looking this way (sheet) when not flipped
            float side = Vector2DotProduct(Vector2Subtract(ms, a), n);
            if (std::fabs(side) > 2) v.flip = (side < 0) == (sh.projection == 0);
            float along = Vector2DotProduct(p, d);  // lined up with the parent view when close to it
            if (std::fabs(along) < 6) p = Vector2Subtract(p, Vector2Scale(d, along));
        }
        v.pos = p;
    }
}

// Mouse in the drawing workspace: zoom, pan, pick, drag, tools. Runs before draw().
void App::drawingInput() {
    using P = dwg::Pick;
    if (m_dwgBuild != m_buildCount || m_dwgExploded != m_doc.drawing.exploded || dwgExtrasChanged(m_dwgExtra, m_doc.drawing.views)) updateDrawingViews();
    Rectangle area = drawingArea();
    const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle());
    const dwg::Layout& l = sc.l;
    const std::vector<dwg::ViewGeom>& views = m_dwgModel.views;
    DrawingSheet& sh = m_doc.drawing;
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

    ScreenPainter sp;
    sp.zoom = m_dwgZoom;
    sp.origin = m_dwgOrigin;
    const dwg::Measure width = [&](const std::string& s, float h) { return sp.textWidth(s, h); };
    auto viewUnder = [&](bool flatOnly) {  // the last one is on top
        for (int v = (int)views.size() - 1; v >= 0; v--) {
            if (!l.has(v) || (flatOnly && (v >= dwg::Iso))) continue;
            Rectangle b = l.box[v];
            if (CheckCollisionPointRec(ms, {b.x - 3, b.y - 3, b.width + 6, b.height + 6})) return v;
        }
        return -1;
    };

    // what is under the mouse
    m_dwgHover = {};
    m_dwgSnapOk = false;
    m_dwgCircleOk = false;
    m_dwgHoverBody = 0;
    if (inArea && !m_dwgPanning && m_dwgDrag.kind == P::None) {
        if (m_dwgTool == kDwgSelect) {
            float best = 6 * pxMm;
            auto line = [&](Vector2 a, Vector2 b, P pick) {
                float dd = distToSeg(ms, a, b);
                if (dd < best) { best = dd; m_dwgHover = pick; }
            };
            auto shape = [&](const dwg::DimShape& s, P pick) {
                for (const auto& [a, b] : s.lines) line(a, b, pick);
                for (const dwg::SheetText& t : s.texts) if (dwg::hitText(t, ms)) { best = 0; m_dwgHover = pick; }
            };
            for (int k = 0; k < (int)sc.dims.size(); k++) {
                const DrawingDim& d = sc.dims[k];
                if (!l.has(d.view) || !dwg::isFlat(sh, d.view)) continue;
                shape(dwg::dimShape(d, l, width), k < sc.autoCount ? P{P::AutoDim, k, d.key} : P{P::Dim, k - sc.autoCount, ""});
            }
            for (int k = 0; k < (int)sh.notes.size(); k++) shape(dwg::noteShape(sh.notes[k], l, width), {P::Note, k, ""});
            for (int k = 0; k < (int)sh.views.size(); k++) {
                dwg::CutMark m = dwg::cutMark(sh.views[k], l);
                P pick{P::Cut, dwg::FirstExtra + k, ""};
                for (size_t i = 0; i + 1 < m.line.size(); i++) line(m.line[i], m.line[i + 1], pick);
                for (const auto& [a, b] : m.shafts) line(a, b, pick);
                for (dwg::SheetText t : m.letters) { t.w = width(t.s, t.h); if (dwg::hitText(t, ms)) { best = 0; m_dwgHover = pick; } }
            }
            for (const dwg::Balloon& b : sc.balloons)
                if (Vector2Distance(ms, b.centre) < dwg::kBalloonR + 1) m_dwgHover = {P::Balloon, sc.items[b.item].bodies[0], ""};
            if (m_dwgHover.kind == P::None && l.partsCount) {
                for (int i = 0; i < l.partsCount; i++)
                    if (CheckCollisionPointRec(ms, l.partsRow(i))) m_dwgHover = {P::Row, sc.items[i].bodies[0], ""};
                if (m_dwgHover.kind == P::None && CheckCollisionPointRec(ms, l.partsRow(-1))) m_dwgHover = {P::Table, 0, ""};
            }
            if (m_dwgHover.kind == P::None) {
                int v = viewUnder(false);
                if (v >= 0) m_dwgHover = {P::View, v, ""};
            }
        } else if (m_dwgStep < 2) {
            // snap to corners, line ends and hole centres, else (dimensions) to a circle's edge
            float best = 9 * pxMm;
            for (int v = 0; v < (int)views.size(); v++) {
                if (!l.has(v) || (m_dwgStep == 1 && v != m_dwgDimView)) continue;
                if (m_dwgTool == kDwgDim && !dwg::isFlat(sh, v)) continue;
                if (m_dwgTool == kDwgSection && v >= dwg::Iso) continue;
                if (m_dwgTool == kDwgBalloon) continue;
                for (Vector2 p : views[v].points) {
                    float dd = Vector2Distance(ms, l.toSheet(v, p));
                    if (dd < best) { best = dd; m_dwgSnapOk = true; m_dwgSnap = p; m_dwgSnapView = v; }
                }
            }
            if (!m_dwgSnapOk && m_dwgStep == 0 && m_dwgTool == kDwgDim) {
                float bestC = 6 * pxMm;
                for (int v = 0; v < (int)views.size(); v++) {
                    if (!l.has(v) || !dwg::isFlat(sh, v)) continue;
                    for (const dwg::Circle& c : views[v].circles) {
                        float dd = std::fabs(Vector2Distance(ms, l.toSheet(v, c.c)) - c.r * l.viewScale(v));
                        if (dd < bestC) { bestC = dd; m_dwgCircleOk = true; m_dwgCircle = c; m_dwgSnapView = v; }
                    }
                }
            }
            if (m_dwgTool == kDwgBalloon) {
                m_dwgSnapView = viewUnder(false);
                if (m_dwgSnapView >= 0) m_dwgHoverBody = dwg::bodyAt(views[m_dwgSnapView], l.toView(m_dwgSnapView, ms));
            } else if (m_dwgTool != kDwgDim && !m_dwgSnapOk) {  // these tools can also start anywhere on a view
                m_dwgSnapView = m_dwgStep == 1 ? m_dwgDimView : viewUnder(m_dwgTool == kDwgSection);
                if (m_dwgSnapView >= 0) m_dwgSnap = l.toView(m_dwgSnapView, ms);
            }
            if (m_dwgStep == 1 && m_dwgTool == kDwgSection) {  // nearly level or upright: make it so
                Vector2 d = Vector2Subtract(m_dwgSnap, m_dwgP1);
                if (std::fabs(d.y) < std::fabs(d.x) * 0.14f) m_dwgSnap.y = m_dwgP1.y;
                else if (std::fabs(d.x) < std::fabs(d.y) * 0.14f) m_dwgSnap.x = m_dwgP1.x;
            }
        }
    }

    // the dimension being placed follows the mouse
    if (m_dwgTool == kDwgDim && m_dwgStep == 2 && l.has(m_dwgPending.view)) {
        DrawingDim& d = m_dwgPending;
        if (d.kind != 3) {
            Vector2 a = l.toSheet(d.view, m_dwgP1), b = l.toSheet(d.view, m_dwgP2);
            float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
            bool inX = ms.x > x0 && ms.x < x1, inY = ms.y > y0 && ms.y < y1;
            if (x1 - x0 < 0.01f) d.kind = 1;
            else if (y1 - y0 < 0.01f) d.kind = 0;
            else if (inX && !inY) d.kind = 0;
            else if (inY && !inX) d.kind = 1;
            else if (!inX && !inY) d.kind = 2;
            d.a = m_dwgP1;
            d.b = m_dwgP2;
        }
        dimTo(d, l, ms);
    } else if (m_dwgStep == 2 && m_dwgTool != kDwgSelect && inArea) {
        dwgPlace(sc, ms);
    }

    // dragging what was picked
    if (m_dwgDrag.kind != P::None) {
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_dwgDrag = {};
        else {
            if (!m_dwgDragMoved && Vector2Distance(ms, m_dwgDragStart) > 2 * pxMm) { beginChange(); m_dwgDragMoved = true; }
            if (m_dwgDragMoved) { dwgDragTo(sc, ms); m_dirty = true; }
        }
    }

    // clicks
    if (!inArea || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || m_mouseUsed) return;
    if (m_focusField >= 0) m_focusField = -1;
    if (m_dwgTool == kDwgSelect) {
        m_dwgSel = m_dwgDrag = m_dwgHover;
        m_dwgDragStart = ms;
        m_dwgDragMoved = false;
        const int i = m_dwgHover.index;
        m_dwgDragFrom = {0, 0};
        switch (m_dwgHover.kind) {
        case P::View: m_dwgDragFrom = i < dwg::FirstExtra ? sh.move[i] : Vector2Subtract(l.centre[i], l.centre[sh.views[i - dwg::FirstExtra].parent]); break;
        case P::Cut: m_dwgDragFrom = sh.views[i - dwg::FirstExtra].a; m_dwgDragFrom2 = sh.views[i - dwg::FirstExtra].b; break;
        case P::Note: m_dwgDragFrom = sh.notes[i].pos; break;
        case P::Table: case P::Row: m_dwgDragFrom = sh.partsMove; break;
        case P::Balloon:
            for (const dwg::Balloon& b : sc.balloons)
                if (sc.items[b.item].bodies[0] == i) { m_dwgDragFrom = Vector2Subtract(b.centre, l.centre[b.view]); break; }
            break;
        default: break;
        }
        return;
    }
    auto add = [&] {  // put it on the sheet now, it follows the mouse until the next click
        m_dwgBefore = sh;
        beginChange();
        m_dwgStep = 2;
    };
    if (m_dwgStep == 0) {
        switch (m_dwgTool) {
        case kDwgDim:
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
            break;
        case kDwgSection: case kDwgDetail:
            if (m_dwgSnapView < 0) { message(m_dwgTool == kDwgSection ? "Click in the front, top or side view" : "Click in a view"); break; }
            m_dwgP1 = m_dwgSnap;
            m_dwgDimView = m_dwgSnapView;
            m_dwgStep = 1;
            break;
        case kDwgBalloon: {
            if (!m_dwgHoverBody) { message("Click a part in one of the views"); break; }
            add();
            const std::vector<dwg::PartItem> items = sc.items;
            for (const dwg::PartItem& it : items) {
                if (std::find(it.bodies.begin(), it.bodies.end(), m_dwgHoverBody) == it.bodies.end()) continue;
                m_dwgSel = {P::Balloon, it.bodies[0], ""};  // one number per part: this one replaces the old one
                sh.balloons.erase(std::remove_if(sh.balloons.begin(), sh.balloons.end(), [&](const DrawingBalloon& b) {
                    return std::find(it.bodies.begin(), it.bodies.end(), b.body) != it.bodies.end(); }), sh.balloons.end());
            }
            sh.balloons.push_back({m_dwgHoverBody, m_dwgSnapView, l.toView(m_dwgSnapView, ms), Vector2Subtract(ms, l.centre[m_dwgSnapView]), false});
            break;
        }
        case kDwgNote: {
            add();
            DrawingNote n;
            n.text = "Note";
            if (m_dwgSnapView >= 0) { n.view = m_dwgSnapView; n.at = m_dwgSnap; }
            sh.notes.push_back(n);
            m_dwgSel = {P::Note, (int)sh.notes.size() - 1, ""};
            if (n.view < 0) {  // nothing to point at: it goes right here
                sh.notes.back().pos = ms;
                m_dwgStep = 0;
                m_dwgTool = kDwgSelect;
                dwgFocus(1800, n.text);
            }
            break;
        }
        }
    } else if (m_dwgStep == 1) {
        if (Vector2Distance(m_dwgSnap, m_dwgP1) * l.viewScale(m_dwgDimView) < 1 || (m_dwgTool == kDwgDim && !m_dwgSnapOk)) return;
        if (m_dwgTool == kDwgDim) {
            m_dwgP2 = m_dwgSnap;
            m_dwgPending = DrawingDim{};
            m_dwgPending.view = m_dwgDimView;
            m_dwgPending.a = m_dwgP1;
            m_dwgPending.b = m_dwgP2;
            m_dwgStep = 2;
            return;
        }
        add();
        DrawingView v;
        v.kind = m_dwgTool == kDwgDetail ? 1 : 0;
        v.parent = m_dwgDimView;
        v.letter = dwg::nextLetter(sh);
        v.a = m_dwgP1;
        v.b = v.kind ? Vector2{Vector2Distance(m_dwgSnap, m_dwgP1), 0} : m_dwgSnap;
        v.pos = Vector2Subtract(ms, l.centre[v.parent]);
        sh.views.push_back(v);
        m_dwgSel = {P::View, dwg::FirstExtra + (int)sh.views.size() - 1, ""};
        updateDrawingViews();
    } else if (m_dwgTool == kDwgDim) {
        beginChange();
        sh.dims.push_back(m_dwgPending);
        m_dwgSel = {P::Dim, (int)sh.dims.size() - 1, ""};
        m_dwgStep = 0;
    } else {
        // placed: back to Select, with its settings in the panel
        const int was = m_dwgTool;
        m_dwgStep = 0;
        if (was != kDwgBalloon) m_dwgTool = kDwgSelect;  // balloons usually come in a row
        if (was == kDwgNote) dwgFocus(1800, sh.notes.back().text);
        if (was == kDwgSection || was == kDwgDetail) {
            updateDrawingViews();
            dwg::Scene now = dwg::makeScene(m_doc, m_dwgModel, "");
            int me = (int)views.size() - 1;
            if (!now.l.has(me)) message("The line does not cut the part. Drag it over the part, or press Del.");
            else
                for (int v = 0; v < me; v++)
                    if (now.l.has(v) && CheckCollisionRecs(now.l.box[me], now.l.box[v])) { message("It covers another view. Pick a bigger paper or a smaller scale in the panel for more room."); break; }
        }
    }
}

void App::drawDrawingSheet() {
    using P = dwg::Pick;
    Rectangle area = drawingArea();
    DrawRectangleRec(area, col::bgBottom);
    if (m_dwgZoom <= 0) return;
    if (m_dwgBuild != m_buildCount || m_dwgExploded != m_doc.drawing.exploded || dwgExtrasChanged(m_dwgExtra, m_doc.drawing.views)) updateDrawingViews();
    const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle());
    const dwg::Layout& l = sc.l;
    BeginScissorMode((int)(area.x * ui::scale()), (int)(area.y * ui::scale()), (int)(area.width * ui::scale()), (int)(area.height * ui::scale()));
    ScreenPainter sp;
    sp.zoom = m_dwgZoom;
    sp.origin = m_dwgOrigin;
    // the paper, with a shadow
    Rectangle paper = {m_dwgOrigin.x, m_dwgOrigin.y, l.paper.x * m_dwgZoom, l.paper.y * m_dwgZoom};
    DrawRectangleRec({paper.x + 4, paper.y + 4, paper.width, paper.height}, Color{0, 0, 0, 90});
    DrawRectangleRec(paper, Color{252, 252, 250, 255});
    DrawRectangleLinesEx(paper, 1, col::border);

    dwg::Highlight hl;
    hl.select = col::accent;
    hl.selected = m_dwgSel;
    hl.hover = m_dwgHover;
    const Color hc = hl.hot;
    if (m_build.empty) {
        text("No part yet: make one in the DESIGN workspace.", paper.x + 30, paper.y + 30, 18, Color{90, 90, 90, 255});
    }
    dwg::paintSheet(sp, sc, hl);

    // a box around the view under the mouse and the picked view
    auto viewBox = [&](int v, Color c, bool named) {
        if (!l.has(v)) return;
        Rectangle b = l.box[v];
        Vector2 p0 = sp.S({b.x - 3, b.y - 3}), p1 = sp.S({b.x + b.width + 3, b.y + b.height + 3});
        DrawRectangleLinesEx({p0.x, p0.y, p1.x - p0.x, p1.y - p0.y}, 1, c);
        if (named && v < dwg::FirstExtra) text(dwg::viewName(v), p0.x + 3, p0.y - 18, 14, col::accent);
    };
    if (m_dwgHover.kind == P::View && m_dwgDrag.kind == P::None && m_screenshot.empty()) viewBox(m_dwgHover.index, Fade(col::accent, 0.7f), true);
    if (m_dwgSel.kind == P::View && (m_dwgSel.index >= dwg::FirstExtra || m_dwgDrag.kind == P::View)) viewBox(m_dwgSel.index, col::accent, false);

    // tools: snap marker, first point, what is being placed
    if (m_dwgTool != kDwgSelect && m_dwgStep < 2) {
        Vector2 first = m_dwgStep == 1 && l.has(m_dwgDimView) ? sp.S(l.toSheet(m_dwgDimView, m_dwgP1)) : Vector2{0, 0};
        if (m_dwgStep == 1 && l.has(m_dwgDimView)) {
            Vector2 now = sp.S(l.toSheet(m_dwgDimView, m_dwgSnap));
            if (m_dwgTool == kDwgSection) DrawLineEx(first, now, 2, hc);
            if (m_dwgTool == kDwgDetail) DrawRing(first, Vector2Distance(first, now) - 1, Vector2Distance(first, now) + 1, 0, 360, 64, hc);
            DrawCircleV(first, 4, col::accent);
        }
        if (m_dwgSnapOk && l.has(m_dwgSnapView)) {
            Vector2 p = sp.S(l.toSheet(m_dwgSnapView, m_dwgSnap));
            DrawRectangleLinesEx({p.x - 5, p.y - 5, 10, 10}, 2, hc);
        } else if (m_dwgCircleOk && l.has(m_dwgSnapView)) {
            Vector2 c = sp.S(l.toSheet(m_dwgSnapView, m_dwgCircle.c));
            float r = m_dwgCircle.r * l.viewScale(m_dwgSnapView) * m_dwgZoom;
            DrawRing(c, r - 1.5f, r + 1.5f, 0, 360, 64, hc);
        }
        if (m_dwgHoverBody)
            for (const dwg::PartItem& it : sc.items)
                if (std::find(it.bodies.begin(), it.bodies.end(), m_dwgHoverBody) != it.bodies.end()) {
                    Vector2 m = GetMousePosition();
                    std::string name = std::to_string(it.number) + "  " + it.name;
                    float w = textWidth(name, 14) + 12;
                    DrawRectangleRec({m.x + 14, m.y + 12, w, 22}, col::panel);
                    DrawRectangleLinesEx({m.x + 14, m.y + 12, w, 22}, 1, col::border);
                    text(name, m.x + 20, m.y + 15, 14, col::text);
                }
    }
    if (m_dwgTool == kDwgDim && m_dwgStep == 2 && l.has(m_dwgPending.view)) {
        dwg::DimShape s = dwg::dimShape(m_dwgPending, l, [&](const std::string& t, float h) { return sp.textWidth(t, h); });
        for (const auto& [a, b] : s.lines) sp.polyline({a, b}, 0.25f, 0, hc);
        for (const auto& ar : s.arrows) sp.fill(ar, hc);
        for (const dwg::SheetText& t : s.texts) sp.text(t.s, t.at, t.h, t.angle, t.align, hc);
    }
    EndScissorMode();
    // zoom read-out
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s  %s  |  zoom %d%%", dwg::paperName(m_doc.drawing.paper), dwg::scaleText(l.scale).c_str(),
                  (int)std::round(m_dwgZoom / (96 / 25.4f) * 100));
    text(buf, area.x + 10, area.y + area.height - 22, 13, col::subtle);
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------
void App::dwgFocus(int id, const std::string& value) {  // type into this field right away
    m_focusField = id;
    m_focusFrame = m_frame;
    m_fieldBuf = value;
    m_fieldFresh = true;
    m_fieldUndoTaken = true;  // part of the change that made it
}

// A text field that only changes the sheet, so the part is not built again for every letter.
bool App::dwgText(int id, const char* label, std::string& value, const std::string& ghost) {
    text(label, m_panelX, m_panelY + 5, 13, col::subtle);
    Rectangle r = {m_panelX + m_panelW - 170, m_panelY, 170, 24};
    std::string tmp = value;
    bool changed = textField(id, r, tmp);
    if (tmp.empty() && m_focusField != id && !ghost.empty()) text(ghost, r.x + 6, r.y + 4, 13, col::faint);
    m_panelY += 30;
    if (changed) {
        if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
        m_dirty = true;
        value = tmp;
    }
    return changed;
}

// The panel's top part when something on the sheet is picked.
void App::drawDwgSelection(const dwg::Scene& sc) {
    using P = dwg::Pick;
    DrawingSheet& sh = m_doc.drawing;
    auto section = [&](const std::string& t) {
        text(t, m_panelX, m_panelY + 2, 12, col::subtle, Weight::Bold);
        m_panelY += 20;
    };
    auto shows = [&](const char* label, const std::string& v) {
        text(label, m_panelX, m_panelY + 5, 13, col::subtle);
        text(v, m_panelX + m_panelW - 170, m_panelY + 5, 14, col::text, Weight::Bold);
        m_panelY += 30;
    };
    auto number = [&](int id, const char* label, float& value) {
        text(label, m_panelX, m_panelY + 5, 13, col::subtle);
        float tmp = value;
        m_fieldTarget = nullptr;
        bool changed = numberField(id, {m_panelX + m_panelW - 120, m_panelY, 120, 24}, tmp);
        m_hasPendingExpr = false;
        m_panelY += 30;
        if (changed && tmp != value) {
            if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
            m_dirty = true;
            value = tmp;
        }
    };
    // one of several buttons in a row; true when another one was picked
    auto choice = [&](const std::vector<const char*>& names, int& value) {
        float bw = (m_panelW - 4 * (names.size() - 1)) / names.size();
        bool changed = false;
        for (int i = 0; i < (int)names.size(); i++)
            if (button({m_panelX + i * (bw + 4), m_panelY, bw, 24}, names[i], value == i) && value != i) { value = i; changed = true; }
        m_panelY += 32;
        return changed;
    };
    bool gone = false;
    const int i = m_dwgSel.index;
    switch (m_dwgSel.kind) {
    case P::Dim: case P::AutoDim: {
        const DrawingDim* shown = nullptr;
        for (int k = 0; k < (int)sc.dims.size(); k++)
            if (m_dwgSel.kind == P::Dim ? k == sc.autoCount + i : k < sc.autoCount && sc.dims[k].key == m_dwgSel.key) shown = &sc.dims[k];
        if (!shown) { m_dwgSel = {}; return; }
        section(m_dwgSel.kind == P::Dim ? "DIMENSION" : "AUTOMATIC DIMENSION");
        shows("Shows", dwg::dimText(*shown));
        // An automatic one keeps following the part; what you set here is kept beside it once something changes.
        DrawingDim d = *shown;
        if (m_dwgSel.kind == P::AutoDim) {
            d.prefix.clear();
            for (const DrawingDim& e : sh.autoEdits) if (e.key == d.key) d.prefix = e.prefix;
        }
        const DrawingDim was = d;
        dwgText(865, "Before (2x, R)", d.prefix, shown->prefix);
        dwgText(866, "After (H7)", d.suffix);
        dwgText(1801, "Text under it", d.note);
        text("Tolerance", m_panelX, m_panelY + 5, 13, col::subtle);
        m_panelY += 26;
        int tol = d.tol;
        if (choice({"None", "\xC2\xB1", "+ / -", "Limits"}, tol)) { beginChange(); d.tol = tol; }
        if (d.tol == 1) number(1802, "Plus and minus", d.tolUp);
        if (d.tol >= 2) { number(1802, "Upper", d.tolUp); number(1803, "Lower", d.tolLo); }
        if (d.prefix != was.prefix || d.suffix != was.suffix || d.note != was.note || d.tol != was.tol || d.tolUp != was.tolUp || d.tolLo != was.tolLo) {
            DrawingDim& e = *dwgSelectedDim();
            e.prefix = d.prefix;
            e.suffix = d.suffix;
            e.note = d.note;
            e.tol = d.tol;
            e.tolUp = d.tolUp;
            e.tolLo = d.tolLo;
            m_dirty = true;
        }
        gone = panelButton(m_dwgSel.kind == P::Dim ? "Delete dimension  (Del)" : "Hide this dimension  (Del)");
        break;
    }
    case P::View: case P::Cut: {
        if (i < dwg::FirstExtra) { m_dwgSel.kind == P::View ? section(std::string(dwg::viewName(i)) + " view") : void(); panelText("Drag it to move it.", col::subtle); return; }
        if (i - dwg::FirstExtra >= (int)sh.views.size()) { m_dwgSel = {}; return; }
        DrawingView& v = sh.views[i - dwg::FirstExtra];
        section(v.kind == 0 ? "SECTION VIEW" : "DETAIL VIEW");
        dwgText(1804, "Letter", v.letter);
        text("Scale", m_panelX, m_panelY + 5, 13, col::subtle);
        float k = sc.l.viewScale(i), bx = m_panelX + m_panelW - 170;
        static const float steps[] = {100, 50, 20, 10, 5, 2, 1, 0.5f, 0.2f, 0.1f, 0.05f, 0.02f, 0.01f};
        int at = 0, last = (int)(sizeof steps / sizeof steps[0]) - 1;
        while (at < last && steps[at] > k * 1.001f) at++;
        if (button({bx, m_panelY, 26, 24}, "-", false, at < last)) { beginChange(); v.scale = steps[at + 1]; }
        textCentered(dwg::scaleText(k), {bx + 28, m_panelY, 60, 24}, 14, col::text, Weight::Bold);
        if (button({bx + 90, m_panelY, 26, 24}, "+", false, at > 0)) { beginChange(); v.scale = steps[at - 1]; }
        if (button({bx + 120, m_panelY, 50, 24}, "Auto", v.scale <= 0)) { beginChange(); v.scale = 0; }
        m_panelY += 30;
        if (v.kind == 1) {
            float d = v.b.x * 2;
            number(1805, "Circle size (mm)", d);
            if (d > 0.01f) v.b.x = d / 2;
        } else if (panelButton("Look the other way")) { beginChange(); v.flip = !v.flip; }
        panelText(v.kind == 0 ? "Drag the line with the arrows to cut somewhere else." : "Drag the small circle to show another place.", col::subtle);
        gone = panelButton(v.kind == 0 ? "Delete section  (Del)" : "Delete detail  (Del)");
        break;
    }
    case P::Balloon: case P::Row: {
        const dwg::PartItem* item = nullptr;
        for (const dwg::PartItem& it : sc.items) if (it.bodies[0] == i) item = &it;
        if (!item) { m_dwgSel = {}; return; }
        section("ITEM " + std::to_string(item->number));
        shows("Quantity", std::to_string(item->bodies.size()));
        std::string name = item->name, material;
        auto m = sh.partMaterials.find(i);
        for (int b : item->bodies) if (m == sh.partMaterials.end()) m = sh.partMaterials.find(b);
        if (m != sh.partMaterials.end()) material = m->second;
        if (dwgText(1806, "Name", name)) for (int b : item->bodies) m_doc.bodyNames[b] = name;
        if (dwgText(1807, "Material", material, item->material))
            for (int b : item->bodies) { if (material.empty()) sh.partMaterials.erase(b); else sh.partMaterials[b] = material; }
        panelText("The name is the body's name in DESIGN too. Without a material typed here, the one from RENDER is used.", col::subtle);
        gone = panelButton(m_dwgSel.kind == P::Balloon ? "Remove balloon  (Del)" : "Remove parts list  (Del)");
        break;
    }
    case P::Table:
        section("PARTS LIST");
        panelText("Click a line to change its name or material. Drag the list to move it.", col::subtle);
        gone = panelButton("Remove parts list  (Del)");
        break;
    case P::Note:
        if (i >= (int)sh.notes.size()) { m_dwgSel = {}; return; }
        section("NOTE");
        dwgText(1800, "Text", sh.notes[i].text);
        panelText("| starts a new line.", col::subtle);
        gone = panelButton("Delete note  (Del)");
        break;
    default: break;
    }
    if (gone) dwgDelete();
}

// Settings on the right: what is picked, else the sheet: paper, scale, views, title block. Export at the bottom.
void App::drawDrawingPanel() {
    Rectangle r = {ui::screenW() - kDwgPanelW, (float)kToolbarH, kDwgPanelW, ui::screenH() - kToolbarH - kStatusBarH};
    DrawRectangleRec(r, col::panel);
    DrawLine((int)r.x, (int)r.y, (int)r.x, (int)(r.y + r.height), col::border);
    titleBar({r.x + 1, r.y + 1, r.width - 2, 24}, "Drawing");
    m_panelX = r.x + 12;
    m_panelW = r.width - 24;
    m_panelY = r.y + 34;
    DrawingSheet& sh = m_doc.drawing;
    const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle());
    const dwg::Layout& l = sc.l;
    if (m_dwgSel.kind != dwg::Pick::None && m_dwgStep == 0) drawDwgSelection(sc);
    auto section = [&](const char* t) {
        text(t, m_panelX, m_panelY + 2, 12, col::subtle, Weight::Bold);
        m_panelY += 20;
    };
    if (m_dwgSel.kind != dwg::Pick::None && m_dwgStep == 0) {
        if (panelButton("Back to the sheet settings  (Esc)")) m_dwgSel = {};
    } else {
        auto onOff = [&](const char* label, bool& v) {
            int i = v ? 0 : 1;
            if (panelToggle(label, "On", "Off", i)) { beginChange(); v = i == 0; m_dirty = true; }
        };
        section("SHEET");
        int paper = sh.paper;
        if (panelChoice("Paper", {"A4", "A3", "A2"}, paper)) { beginChange(); sh.paper = paper; m_dwgZoom = 0; m_dirty = true; }
        {
            text("Scale", m_panelX, m_panelY + 5, 13, col::subtle);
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
        int hidden = 0;
        for (const DrawingDim& e : sh.autoEdits) hidden += e.hide;
        for (const DrawingBalloon& b : sh.balloons) hidden += b.hide;
        if (hidden && panelButton(("Show " + std::to_string(hidden) + " hidden again").c_str())) {
            beginChange();
            for (DrawingDim& e : sh.autoEdits) e.hide = false;
            sh.balloons.erase(std::remove_if(sh.balloons.begin(), sh.balloons.end(), [](const DrawingBalloon& b) { return b.hide; }), sh.balloons.end());
        }
        m_panelY += 4;
        section("TITLE BLOCK");
        dwgText(860, "Title", sh.title, drawingFileTitle());
        dwgText(861, "Part number", sh.partNo);
        dwgText(862, "Material", sh.material);
        dwgText(863, "Drawn by", sh.drawnBy);
        dwgText(864, "Date", sh.date, "today");
        {
            text("ISO 2768", m_panelX, m_panelY + 5, 13, col::subtle);
            static const char* names[5] = {"Off", "f", "m", "c", "v"};
            float bx = m_panelX + m_panelW - 170;
            for (int i = 0; i < 5; i++) {
                Rectangle b = {bx + i * 34.5f, m_panelY, 32, 24};
                if (button(b, names[i], sh.generalTol == i) && sh.generalTol != i) { beginChange(); sh.generalTol = i; }
                if (CheckCollisionPointRec(GetMousePosition(), b)) setTip(1850 + i, b, "General tolerance", "Goes in the title block and counts for every size\nwithout a tolerance of its own (ISO 2768-1):\nf fine, m medium, c coarse, v very coarse.");
            }
            m_panelY += 30;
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
    dwg::Model model;
    dwg::buildViews(model, b, {}, doc.drawing.exploded);
    dwg::buildExtraViews(model, b, {}, doc.drawing);
    dwg::Scene sc = dwg::makeScene(doc, model, title);
    const dwg::Layout& l = sc.l;
    int W = w * 2, H = (int)std::lround(W * l.paper.y / l.paper.x);
    RenderTexture2D rt = LoadRenderTexture(W, H);
    if (rt.id == 0) return Image{};
    BeginTextureMode(rt);
    ClearBackground(Color{252, 252, 250, 255});
    ScreenPainter sp;
    sp.zoom = W / l.paper.x;
    dwg::paintSheet(sp, sc);
    EndTextureMode();
    Image img = LoadImageFromTexture(rt.texture);
    UnloadRenderTexture(rt);
    ImageFlipVertical(&img);
    ImageResize(&img, w, H / 2);
    return img;
}
