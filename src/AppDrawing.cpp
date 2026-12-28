// DRAWING workspace: a paper sheet with views, sections and details of the part, dimensions, notes, a parts list with
// balloons and a title block,
// exported as PDF or DXF. The views come from src/Drawing.cpp; this file is the screen side.

#include "App.h"
#include "Drawing.h"
#include "Fits.h"
#include "FileDialog.h"
#include "Library.h"
#include "Ui.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <set>

using namespace ui;

namespace {

constexpr float kDwgPanelW = 300;  // the card on the right
constexpr float kDwgTreeW = 216;   // the tree on the left
constexpr float kDwgBarH = 92;     // the sheets at the bottom

// Draws the sheet on screen: sheet mm -> UI pixels.
class ScreenPainter : public dwg::Painter {
public:
    Vector2 origin{0, 0};
    float   zoom = 1;  // pixels per mm
    std::map<uint64_t, Texture2D>* pictures = nullptr;  // where shaded views are kept
    std::set<uint64_t> used;
    void image(const dwg::Shade& s, Rectangle r, Rectangle part) override {
        if (!pictures) return;
        Texture2D& t = (*pictures)[s.id];
        if (!t.id) {
            t = LoadTextureFromImage({(void*)s.rgba.data(), s.w, s.h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
            GenTextureMipmaps(&t);
            SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
            SetTextureWrap(t, TEXTURE_WRAP_CLAMP);  // or the far edge shows as a faint line
        }
        used.insert(s.id);
        Vector2 p = S({r.x, r.y});
        DrawTexturePro(t, {part.x * s.w, part.y * s.h, part.width * s.w, part.height * s.h}, {p.x, p.y, r.width * zoom, r.height * zoom}, {0, 0}, 0, WHITE);
    }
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

// An edge of a view: in two pieces when a break lies across it
float distToEdge(const dwg::Layout& l, int view, Vector2 p, const std::pair<Vector2, Vector2>& e) {
    float d = 1e30f;
    for (const auto& s : l.trim(view, {e.first, e.second})) for (size_t i = 0; i + 1 < s.size(); i++) d = std::min(d, distToSeg(p, s[i], s[i + 1]));
    return d;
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
        if (a[i].kind != b[i].kind || a[i].parent != b[i].parent || a[i].flip != b[i].flip || a[i].orient != b[i].orient || a[i].sheet != b[i].sheet || a[i].turn != b[i].turn || !Vector2Equals(a[i].a, b[i].a) || !Vector2Equals(a[i].b, b[i].b)) return true;
    return false;
}

}  // namespace

std::string App::drawingFileTitle() const { return m_path.empty() ? "Untitled" : stem(m_path); }

Rectangle App::drawingArea() const {
    return {0, (float)kToolbarH, ui::screenW(), ui::screenH() - kToolbarH - kStatusBarH - kDwgBarH};
}

Rectangle App::dwgTreeRect() const { return {10, (float)kToolbarH + 10, kDwgTreeW, m_dwgTreeOpen ? std::min(m_dwgTreeH, drawingArea().height - 20) : 28}; }

Rectangle App::dwgBarRect() const { return {0, ui::screenH() - kStatusBarH - kDwgBarH, ui::screenW(), kDwgBarH}; }

Rectangle App::dwgCardRect() const {
    if (!m_dwgCard) return {};
    return {ui::screenW() - kDwgPanelW - 10, (float)kToolbarH + 10, kDwgPanelW, std::min(std::max(m_dwgCardH, 60.0f), drawingArea().height - 20)};
}

void App::enterDrawing(bool on) {
    if (on == m_drawingWs) return;
    if (on) {
        if (m_mode != Mode::Model) enterModel();
        if (std::any_of(m_doc.features.begin(), m_doc.features.end(), [](const Feature& f) { return f.flatView; })) { foldAgain(); rebuild(); }  // the drawing has its own flat pattern
        m_drawingWs = true;
        m_dwgZoom = 0;  // fit at the next frame
        m_dwgTool = kDwgSelect;
        m_dwgStep = 0;
        m_dwgSel = m_dwgHover = m_dwgDrag = {};
        m_dwgCard = false;
        dwgForgetThumbs();
        dwgStartFromTemplate();
        updateDrawingViews();
        if (m_build.empty) message("Drawing: there is no part yet. Make one in DESIGN, then come back.");
    } else {
        dwgCancel();
        m_drawingWs = false;
        if ((m_focusField >= 860 && m_focusField < 870) || (m_focusField >= 1800 && m_focusField < 1850) || (m_focusField >= 10200 && m_focusField < 10300)) m_focusField = -1;
    }
}

const BuildResult& App::dwgBuild(const DrawingSheet& sheet) {
    if (sheet.threads || !hasThreads(m_doc)) return m_build;
    if (m_dwgPlainAt == m_buildCount) return m_dwgPlain;
    m_dwgPlainAt = m_buildCount;
    if (!m_dwgMemory) m_dwgMemory = makeBuildMemory();
    Document now = m_doc;  // up to the marker in the timeline, like m_build
    if (m_builtUpTo >= 0) for (size_t i = m_builtUpTo; i < now.features.size(); i++) now.features[i].suppressed = true;
    m_dwgPlain = buildPlainThreads(now, m_build, m_dwgMemory.get());
    return m_dwgPlain;
}

void App::updateDrawingViews() {
    DrawingSheet& sh = m_doc.drawing;
    const BuildResult& b = dwgBuild(sh);
    // Only the bodies that are shown. Worked out again only when the part really changed.
    double sum = (double)b.tris.size() + 1e3 * m_hiddenBodies.size();
    for (int h : m_hiddenBodies) sum += h * 7.3;
    for (const Triangle3& t : b.tris) sum += t.a.x * 1.1 + t.a.y * 1.3 + t.a.z * 1.7 + t.b.x * 0.7 + t.c.y * 0.3 + t.c.z * 0.9;
    for (size_t i = 0; i < b.bodyIds.size() && i < b.bodyTris.size(); i++) sum += b.bodyIds[i] * 3.1 * (i + 1) + b.bodyTris[i].second * 0.17;
    // a flat pattern can change while the folded part stays the same (another K factor)
    const bool flats = m_dwgBuild != m_buildCount && !m_dwgModel.flats.empty();
    if (m_dwgBuild != m_buildCount) { dwgForgetThumbs(); m_dwgModel.flats.clear(); }
    m_dwgBuild = m_buildCount;
    const bool standard = sum != m_dwgSum || !m_dwgHave || m_dwgExploded != sh.exploded;
    if (standard || m_dwgSheet != m_doc.sheetAt || m_dwgProjection != sh.projection || dwgExtrasChanged(m_dwgExtra, sh.views) || flats) {
        dwg::readFlats(m_dwgModel, m_doc, m_build, sh);
        dwg::refresh(m_dwgModel, b, m_hiddenBodies, sh, standard);
    }
    m_dwgExtra = sh.views;
    m_dwgSum = sum;
    m_dwgExploded = sh.exploded;
    m_dwgProjection = sh.projection;
    m_dwgSheet = m_doc.sheetAt;
    m_dwgHave = true;
}

void App::exportDrawing(DwgFile kind, const std::string& given) {
    if (given.empty() && missingSteps([this, kind] { exportDrawing(kind, ""); })) return;
    if (m_build.empty) { message("There is no part to draw yet"); return; }
    dwgCancel();
    updateDrawingViews();
    static const char* const ends[] = {"pdf", "dxf", "csv"};
    static const char* const names[] = {"PDF drawing", "DXF drawing", "Tables (CSV)"};
    const std::string title = drawingFileTitle();
    const dwg::Scene open = dwg::makeScene(m_doc, m_dwgModel, title);
    if (kind == kDwgCsv && !open.sheet->partsList && open.holes.empty() && !open.bendTable.rows && open.sheet->revisions.empty()) {
        message("There is no table on this sheet. Add a parts list, a hole table or a revision history first.");
        return;
    }
    std::string path = given.empty() ? askExportFile(names[kind], ends[kind], title + "." + ends[kind]) : given;
    if (path.empty()) return;
    std::string err;
    if (kind == kDwgPdf) {
        std::vector<std::unique_ptr<dwg::SheetWork>> keep;  // the scenes point into these
        std::vector<dwg::Scene> pages;
        for (int i = 0; i < m_doc.sheetCount(); i++) {
            if (i == m_doc.sheetAt) { pages.push_back(open); continue; }
            keep.push_back(dwg::workOut(m_doc, i, dwgBuild(m_doc.sheet(i)), m_hiddenBodies, title, m_doc.sheet(i).exploded == m_dwgExploded && m_doc.sheet(i).threads == m_doc.drawing.threads ? &m_dwgModel : nullptr));
            pages.push_back(keep.back()->scene);
        }
        err = dwg::writePdf(path, pages);
    } else {
        err = kind == kDwgDxf ? dwg::writeDxf(path, open) : dwg::writeCsv(path, open);
    }
    const int n = m_doc.sheetCount();
    if (!err.empty()) message(err);
    else message("Saved " + path + (kind == kDwgPdf && n > 1 ? "  (" + std::to_string(n) + " sheets)" : kind == kDwgDxf ? n > 1 ? "  (this sheet, paper size, mm)" : "  (paper size, mm)" : ""));
}

std::string App::drawingHint() const {
    const bool placing = m_dwgStep == 2;
    switch (m_dwgTool) {
    case kDwgDim:
        if (m_dwgStep == 0) return "Dimension: click an edge, a corner, a circle or a round corner. Esc: back to Select.";
        if (m_dwgStep == 1) return "Click the second point in the same view.";
        return m_dwgHasEdge ? "Click to place it. Or click another edge: the angle between them, or their distance when they are parallel."
                            : "Move the mouse to place the dimension (up/down = horizontal, sideways = vertical, corner = along), click to place.";
    case kDwgLinear: case kDwgAligned:
        return placing ? "Click to place it." : m_dwgStep == 0 ? "Click an edge, or the first of two points. Esc: back to Select." : "Click the second point in the same view.";
    case kDwgAngle:
        return placing ? "Move the mouse to choose the side, click to place." : m_dwgStep == 0 ? "Angle: click the first edge. Esc: back to Select." : "Click the second edge in the same view.";
    case kDwgRadius: return placing ? "Click to place it." : "Radius: click a round corner or a circle. Esc: back to Select.";
    case kDwgDiameter: return placing ? "Click to place it." : "Diameter: click a circle or a round corner. Esc: back to Select.";
    case kDwgOrdinate:
        return placing ? "Sideways = height above the zero point, up or down = distance along. Click to place."
             : m_dwgStep == 0 ? "Ordinate: click the zero point, often a corner. Esc: back to Select." : "Click a point to measure. Esc: done with this zero point.";
    case kDwgBaseline: case kDwgChain:
        if (placing) return "Click to place the first one.";
        if (m_dwgMore) return m_dwgTool == kDwgBaseline ? "Click more points: each is measured from the first one. Esc: done." : "Click more points: each is measured from the last one. Esc: done.";
        return m_dwgStep == 0 ? "Click the point to start from. Esc: back to Select." : "Click the next point in the same view.";
    case kDwgBase: return "Base view: click where it goes. What it looks at, its style and scale are in the card on the right. Esc: cancel.";
    case kDwgProjected: return placing ? "Move to a side of the view, or a corner for a view at an angle. Click to place, as many as you like. Enter: done." : m_dwgStep == 1 ? "Move to another side for one more view. Enter or Esc: done." : "Projected view: click the view to project from. Esc: back to Select.";
    case kDwgSection:
        if (m_dwgStep == 0) return "Section: click where the cut starts, in a flat view. It snaps to corners and hole centres.";
        if (m_dwgStep == 1) return "Click where the cut ends (level and upright lines snap). The whole part is cut along this line.";
        return "Move the section to where it should be, on the side you want to look from it. Click to place. Esc: cancel.";
    case kDwgDetail:
        if (m_dwgStep == 0) return "Detail: click the middle of the area to show bigger.";
        if (m_dwgStep == 1) return "Move the mouse to set the size of the circle, then click.";
        return "Move the detail to where it should be, click to place. Esc: cancel.";
    case kDwgBalloon:
        return m_dwgStep == 0 ? "Balloon: click a part in any view. Esc: back to Select." : "Click where the number goes. Esc: cancel.";
    case kDwgText: return "Text: click where it goes. Esc: back to Select.";
    case kDwgNote:
        return m_dwgStep == 0 ? "Leader: click what it points at. Esc: back to Select." : "Click where the text goes. Esc: cancel.";
    case kDwgCentreLine: return m_dwgStep == 0 ? "Centre line: click the first edge, or a point. Esc: back to Select." : m_dwgHasEdge ? "Click the second edge." : "Click the second point.";
    case kDwgCentreMark: return "Centre mark: click a circle. Esc: back to Select.";
    case kDwgPattern: return "Centre mark pattern: click one of the holes that lie in a ring. Esc: back to Select.";
    case kDwgExtend: return m_dwgStep == 0 ? "Edge extension: click the first edge. Esc: back to Select." : "Click the second edge: both are carried on to where they meet.";
    case kDwgSurface: return placing ? "Click where the sign goes." : "Surface texture: click the edge of the face. Esc: back to Select.";
    case kDwgFrame: return placing ? "Click where the frame goes." : "Feature control frame: click what it is about. Esc: back to Select.";
    case kDwgDatum: return placing ? "Click where the letter goes." : "Datum: click the edge to measure from. Esc: back to Select.";
    case kDwgHoleNote: return placing ? "Click to place the note." : "Hole note: click a hole, or its middle line from the side. It says the size, depth, thread and how many there are. Esc: back to Select.";
    case kDwgWeld: return placing ? "Click where the sign goes." : "Weld: click the joint. Esc: back to Select.";
    case kDwgBreak: return m_dwgStep == 0 ? "Break view: click where the part to leave out begins, in a flat view. Esc: back to Select." : "Click where it ends. Move sideways to make the view shorter, up or down to make it lower.";
    case kDwgLine: return m_dwgStep == 0 ? "Line: click where it starts, on a view or on the sheet. Esc: back to Select." : "Click the next point. Click the first one to close it. Enter or Esc: done. Alt: no snapping.";
    case kDwgRect: return m_dwgStep == 0 ? "Rectangle: click the first corner. Esc: back to Select." : "Click the opposite corner. Alt: no snapping.";
    case kDwgCircle: return m_dwgStep == 0 ? "Circle: click the middle. Esc: back to Select." : "Click how big it is. Alt: no snapping.";
    case kDwgArc: return m_dwgStep == 0 ? "Arc: click where it starts. Esc: back to Select." : m_dwgDraw.pts.size() < 2 ? "Click where it ends." : "Move the mouse to bend it, click when it is right.";
    case kDwgGap: return "Dimension break: click a dimension or a leader, and its lines break where others cross them. Click it again to undo that. Esc: back to Select.";
    case kDwgPicture: return "Click where the picture goes. Esc: cancel.";
    }
    return "Click anything to change it, drag to move it, right-click for more.  V base view, D dimension, C section, T leader, F fit  |  Wheel zoom, right drag pan";
}

// ---------------------------------------------------------------------------
// Tools
// ---------------------------------------------------------------------------
void App::setDwgTool(int tool) {
    dwgCancel();
    const dwg::Pick was = m_dwgSel;
    m_dwgTool = tool;
    m_dwgHover = {};
    m_dwgHasEdge = false;
    m_dwgMore = 0;
    if (tool != kDwgSelect) m_dwgSel = {};
    DrawingSheet& sh = m_doc.drawing;
    if (tool == kDwgBase && !m_build.empty) {  // it hangs on the mouse from the start, and its card is open
        m_dwgBefore = sh;
        beginChange();
        DrawingView v;
        v.kind = 2;
        v.parent = -1;
        Vector2 paper = dwg::paperSize(sh.paper, sh.portrait);
        v.pos = Vector2Scale(paper, 0.5f);
        sh.views.push_back(v);
        m_dwgSel = {dwg::Pick::View, dwg::FirstExtra + (int)sh.views.size() - 1, ""};
        m_dwgStep = 2;
        updateDrawingViews();
    }
    if (tool == kDwgProjected && was.kind == dwg::Pick::View && dwg::canProject(sh, was.index)) {
        m_dwgDimView = was.index;  // the picked view is the one to project from
        m_dwgStep = 1;
    }
}

void App::dwgAddFlat() {
    int sheet = 0;
    for (const Feature& f : m_doc.features) if (f.type == FeatureType::SheetMetal && !f.suppressed) sheet = f.id;
    setDwgTool(kDwgBase);
    if (m_dwgStep != 2 || !sheet) return;
    DrawingSheet& sh = m_doc.drawing;
    sh.views.back().sheet = sheet;
    if (sh.views.size() == 1 && sh.off[0] && sh.off[1] && sh.off[2]) sh.autoDims = true;  // a sheet for the flat pattern alone: with the size of the piece to cut
    updateDrawingViews();
}

void App::dwgCancel() {
    if (dwgDraws() && m_dwgStep == 1 && m_dwgTool == kDwgLine && m_dwgDraw.pts.size() > 1) { dwgDrawDone(); return; }  // the lines so far stay
    m_dwgDraw = {};
    if (m_dwgStep == 2 && !dwgMeasures() && m_dwgTool != kDwgSelect) {  // it was already on the sheet: take it off again
        m_doc.drawing = m_dwgBefore;
        if (!m_undo.empty()) m_undo.pop_back();
        m_dwgSel = {};
        updateDrawingViews();
    }
    m_dwgStep = 0;
    m_dwgMore = 0;
    m_dwgHasEdge = false;
}

Avail App::dwgNeedsTurnable() const {
    const int i = m_dwgSel.index - dwg::FirstExtra;
    const bool view = m_dwgSel.kind == dwg::Pick::View;
    if (view && i < 0) return Avail(false, "The front, top, side and isometric views stay the way they are. Add a base view to turn one.");
    if (view && i < (int)m_doc.drawing.views.size() && m_doc.drawing.views[i].kind == 1) return Avail(false, "A detail turns with the view it is taken from.");
    return Avail(view && i < (int)m_doc.drawing.views.size(), "Pick a view you have added first.");
}

void App::dwgTurn() {
    if (!dwgNeedsTurnable().ok) return;
    if (m_dwgStep != 2) beginChange();
    dwg::turnView(m_doc.drawing, m_dwgSel.index);
    m_dirty = true;
    updateDrawingViews();
}

void App::dwgOpenSheet(int i) {  // sheetCount() = a new one
    dwgCancel();
    m_focusField = -1;
    m_dwgSel = m_dwgHover = m_dwgDrag = {};
    m_dwgTool = kDwgSelect;
    if (i >= m_doc.sheetCount()) {
        beginChange();
        m_doc.addSheet();
        m_dirty = true;
        dwgForgetThumbs();
        message("A blank sheet. Press V to put a view of the part on it.");
    } else {
        m_doc.openSheet(i);
    }
    m_dwgZoom = 0;
    updateDrawingViews();
}

void App::dwgHoleTable() {
    DrawingSheet& sh = m_doc.drawing;
    dwgCancel();
    if (sh.holeView >= 0) { beginChange(); sh.holeView = -1; m_dwgSel = {}; m_dirty = true; return; }
    const dwg::Layout l = dwg::makeScene(m_doc, m_dwgModel, "").l;
    int best = -1;
    size_t most = 0;
    for (int v = 0; v < (int)m_dwgModel.views.size(); v++) {
        if (!l.has(v) || !dwg::canProject(sh, v)) continue;
        size_t n = dwg::holeRows(m_dwgModel.views[v]).size();
        if (n && m_dwgSel.kind == dwg::Pick::View && m_dwgSel.index == v) { best = v; break; }
        if (n > most) { most = n; best = v; }
    }
    if (best < 0) { message("None of the views looks straight into a round hole"); return; }
    beginChange();
    sh.holeView = best;
    sh.holeMove = {0, 0};
    {  // the first corner with nothing in it, else the top left one
        const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, "");
        const Rectangle fr = sc.l.frame, t = sc.holeTable.box;
        const float right = fr.width - t.width, low = fr.height - t.height;
        for (Vector2 at : {Vector2{0, 0}, Vector2{right, 0}, Vector2{0, low}, Vector2{right, low - sc.l.titleBlock.height}}) {
            const Rectangle box = {fr.x + at.x, fr.y + at.y, t.width, t.height};
            bool free = !CheckCollisionRecs(box, sc.l.parts) && !CheckCollisionRecs(box, sc.l.titleBlock) && (sc.revTable.rows == 0 || !CheckCollisionRecs(box, sc.revTable.box));
            for (int v = 0; v < (int)m_dwgModel.views.size(); v++) free &= !sc.l.has(v) || !CheckCollisionRecs(box, sc.l.box[v]);
            if (free) { sh.holeMove = at; break; }
        }
    }
    m_dirty = true;
    m_dwgTool = kDwgSelect;
    m_dwgSel = {dwg::Pick::Holes, 0, ""};
}

void App::dwgBendTable() {
    DrawingSheet& sh = m_doc.drawing;
    dwgCancel();
    if (sh.bendView >= 0) { beginChange(); sh.bendView = -1; m_dwgSel = {}; m_dirty = true; return; }
    int best = -1;
    for (int v = 0; v < (int)m_dwgModel.views.size(); v++)
        if (!m_dwgModel.views[v].bends.empty() && (best < 0 || (m_dwgSel.kind == dwg::Pick::View && m_dwgSel.index == v))) best = v;
    if (best < 0) { message("Put a flat pattern of a bent sheet on the drawing first"); return; }
    beginChange();
    sh.bendView = best;
    sh.bendMove = {0, 0};
    {  // the first corner with nothing in it, else the top left one
        const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, "");
        const Rectangle fr = sc.l.frame, t = sc.bendTable.box;
        const float right = fr.width - t.width, low = fr.height - t.height;
        for (Vector2 at : {Vector2{0, 0}, Vector2{right, 0}, Vector2{0, low}, Vector2{right, low - sc.l.titleBlock.height}}) {
            const Rectangle r = {fr.x + at.x - 2, fr.y + at.y - 2, t.width + 4, t.height + 4};
            bool clear = !CheckCollisionRecs(r, sc.l.titleBlock) && !(sc.holeTable.box.width > 0 && CheckCollisionRecs(r, sc.holeTable.box)) && !(sc.revTable.rows && CheckCollisionRecs(r, sc.revTable.box)) && !(sc.l.partsCount && CheckCollisionRecs(r, sc.l.parts));
            for (int v = 0; v < (int)m_dwgModel.views.size(); v++) clear &= !sc.l.has(v) || !CheckCollisionRecs(r, {sc.l.box[v].x - 2, sc.l.box[v].y - 2, sc.l.box[v].width + 4, sc.l.box[v].height + 4});
            if (clear) { sh.bendMove = at; break; }
        }
    }
    m_dirty = true;
    m_dwgTool = kDwgSelect;
    m_dwgSel = {dwg::Pick::Bends, 0, ""};
}

void App::dwgAddRevision() {
    DrawingSheet& sh = m_doc.drawing;
    beginChange();
    DrawingRevision v;
    v.rev = sh.revisions.empty() ? "A" : sh.revisions.back().rev;
    if (!sh.revisions.empty() && !v.rev.empty()) {  // A, B, C or 1, 2, 3
        if (v.rev.find_first_not_of("0123456789") == std::string::npos && v.rev.size() < 9) v.rev = std::to_string(std::stoi(v.rev) + 1);
        else v.rev.back()++;
    }
    v.by = sh.drawnBy;
    std::time_t now = std::time(nullptr);
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y-%m-%d", std::localtime(&now));
    v.date = buf;
    sh.revisions.push_back(v);
    m_dirty = true;
    setDwgTool(kDwgSelect);
    m_dwgSel = {dwg::Pick::Revs, 0, ""};
}

// In two straight columns beside the view, the way the automatic ones stand
void App::dwgAlignBalloons(const dwg::Scene& sc) {
    DrawingSheet& sh = m_doc.drawing;
    std::map<std::pair<int, bool>, std::vector<int>> columns;  // view and side -> balloons placed by hand
    for (int i = 0; i < (int)sh.balloons.size(); i++) if (!sh.balloons[i].hide && sc.l.has(sh.balloons[i].view)) columns[{sh.balloons[i].view, sh.balloons[i].pos.x > 0}].push_back(i);
    if (columns.empty()) { message("They are in line already: only balloons you have moved yourself can be out of it"); return; }
    beginChange();
    m_dirty = true;
    if (sh.autoBalloons) {  // back to where they stand by themselves
        sh.balloons.erase(std::remove_if(sh.balloons.begin(), sh.balloons.end(), [](const DrawingBalloon& b) { return !b.hide; }), sh.balloons.end());
        return;
    }
    for (auto& [key, list] : columns) {
        std::sort(list.begin(), list.end(), [&](int a, int b) { return sh.balloons[a].pos.y < sh.balloons[b].pos.y; });
        float x = 0, y = -1e30f;
        for (int i : list) if (std::fabs(sh.balloons[i].pos.x) > std::fabs(x)) x = sh.balloons[i].pos.x;
        for (int i : list) {
            y = std::max(sh.balloons[i].pos.y, y + 2 * dwg::kBalloonR + 2.5f);
            sh.balloons[i].pos = {x, y};
        }
    }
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
    if (m_dwgSel.kind == P::Title) return;
    if (m_dwgSel.kind == P::View && i < dwg::FirstExtra) {
        beginChange();
        if (i == dwg::Iso) sh.iso = false;
        else sh.off[i] = true;
        m_dwgSel = {};
        m_dirty = true;
        message("Click the eye beside the view in the list on the left to bring it back");
        return;
    }
    beginChange();
    switch (m_dwgSel.kind) {
    case P::Dim: if (i >= 0 && i < (int)sh.dims.size()) sh.dims.erase(sh.dims.begin() + i); break;
    case P::AutoDim: dwgAutoEdit(m_dwgSel.key).hide = true; break;
    case P::View: case P::Cut: dwg::removeView(sh, i); break;
    case P::Note: if (i >= 0 && i < (int)sh.notes.size()) sh.notes.erase(sh.notes.begin() + i); break;
    case P::Table: case P::Row: sh.partsList = false; break;
    case P::Mark: if (i >= 0 && i < (int)sh.marks.size()) sh.marks.erase(sh.marks.begin() + i); break;
    case P::Symbol: if (i >= 0 && i < (int)sh.symbols.size()) sh.symbols.erase(sh.symbols.begin() + i); break;
    case P::Holes: sh.holeView = -1; break;
    case P::Bends: sh.bendView = -1; break;
    case P::Revs: sh.revisions.clear(); break;
    case P::Break: if (i >= 0 && i < (int)sh.breaks.size()) sh.breaks.erase(sh.breaks.begin() + i); break;
    case P::Shape: if (i >= 0 && i < (int)sh.shapes.size()) sh.shapes.erase(sh.shapes.begin() + i); break;
    case P::Picture: if (i >= 0 && i < (int)sh.pictures.size()) sh.pictures.erase(sh.pictures.begin() + i); break;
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
        if (m_dwgStep > 0) {
            dwgCancel();
            if (m_dwgTool == kDwgBase || m_dwgTool == kDwgProjected || m_dwgTool == kDwgPicture) setDwgTool(kDwgSelect);
        } else if (m_dwgTool != kDwgSelect) setDwgTool(kDwgSelect);
        else m_dwgSel = {};
    }
    if ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) && m_dwgTool == kDwgProjected) { dwgCancel(); setDwgTool(kDwgSelect); }
    if ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) && m_dwgTool == kDwgLine && m_dwgStep == 1) dwgCancel();
    if (IsKeyPressed(KEY_L)) setDwgTool(kDwgLine);
    if (IsKeyPressed(KEY_S)) setDwgTool(kDwgSelect);
    if (IsKeyPressed(KEY_F)) m_dwgZoom = 0;
    if (!m_build.empty) {
        if (IsKeyPressed(KEY_D)) setDwgTool(kDwgDim);
        if (IsKeyPressed(KEY_C)) setDwgTool(kDwgSection);
        if (IsKeyPressed(KEY_M)) setDwgTool(kDwgDetail);
        if (IsKeyPressed(KEY_B)) setDwgTool(kDwgBalloon);
        if (IsKeyPressed(KEY_T)) setDwgTool(kDwgNote);
        if (IsKeyPressed(KEY_V)) setDwgTool(kDwgBase);
        if (IsKeyPressed(KEY_J)) setDwgTool(kDwgProjected);
        if (IsKeyPressed(KEY_O)) setDwgTool(kDwgOrdinate);
        if (IsKeyPressed(KEY_K)) setDwgTool(kDwgBreak);
        if (IsKeyPressed(KEY_H)) dwgHoleTable();
        if (IsKeyPressed(KEY_N)) setDwgTool(kDwgHoleNote);
        if (IsKeyPressed(KEY_R) && dwgNeedsTurnable().ok) dwgTurn();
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
    if (d.kind == 5) { d.offset = std::max(4.0f, Vector2Distance(ms, a)); return; }
    if (d.kind == 6 || d.kind == 7) { d.offset = d.kind == 6 ? ms.y - a.y : a.x - ms.x; return; }
    if (d.kind == 3 || d.kind == 4 || d.kind == 8) {
        Vector2 rel = Vector2Subtract(ms, a);
        d.offset = std::atan2(rel.y, rel.x) * RAD2DEG;
        d.b.y = std::max(3.0f, Vector2Length(rel) - (d.kind == 8 ? 0 : d.b.x * l.viewScale(d.view)));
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
        if (i >= dwg::FirstExtra) {
            if (i - dwg::FirstExtra < (int)sh.views.size()) {
                DrawingView& v = sh.views[i - dwg::FirstExtra];
                v.pos = to;
                if (v.kind == 3 && v.b.x == 0) v.pos.x = 0;  // straight above, below or beside the view it comes from
                if (v.kind == 3 && v.b.y == 0) v.pos.y = 0;
            }
            break;
        }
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
    case P::Symbol: if (i < (int)sh.symbols.size()) sh.symbols[i].pos = to; break;
    case P::Break: {
        if (i >= (int)sh.breaks.size() || m_dwgHandle < 0) break;
        DrawingBreak& b = sh.breaks[i];
        if (b.view >= (int)m_dwgModel.views.size() || !l.has(b.view)) break;
        const dwg::ViewGeom& g = m_dwgModel.views[b.view];
        auto along = [&](Vector2& p) -> float& { return b.level ? p.y : p.x; };
        const bool aFirst = along(b.a) <= along(b.b);
        float &from = along(aFirst ? b.a : b.b), &end = along(aFirst ? b.b : b.a);
        const float lo = b.level ? g.lo.y : g.lo.x, hi = b.level ? g.hi.y : g.hi.x, least = (hi - lo) * 0.02f;
        const float step = dwgStepSize(l, b.view), v = std::round((m_dwgDragFrom.x + (b.level ? -delta.y : delta.x) / m_dwgDragK) / step) * step;
        if (m_dwgHandle == 0) from = std::clamp(v, lo + least, std::max(lo + least, end - least));
        else end = std::clamp(v, std::min(from + least, hi - least), hi - least);
        break;
    }
    case P::Shape: {
        if (i >= (int)sh.shapes.size() || m_dwgDragPts.empty()) break;
        DrawingShape& s = sh.shapes[i];
        const float step = dwgStepSize(l, s.view);
        Vector2 d = s.view < 0 ? delta : Vector2{delta.x / m_dwgDragK, -delta.y / m_dwgDragK};
        if (!(IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT))) d = {std::round(d.x / step) * step, std::round(d.y / step) * step};
        std::vector<Vector2> p = m_dwgDragPts;
        const int h = m_dwgHandle;
        if (h < 0 || (s.kind == 2 && h == 0)) for (Vector2& q : p) q = Vector2Add(q, d);
        else if (s.kind == 1 && h >= 2) { (h == 2 ? p[0].x : p[1].x) += d.x; (h == 2 ? p[1].y : p[0].y) += d.y; }
        else if (h < (int)p.size()) p[h] = Vector2Add(p[h], d);
        const float small = 0.01f;
        if (s.kind == 1 && (std::fabs(p[0].x - p[1].x) < small || std::fabs(p[0].y - p[1].y) < small)) break;
        if (s.kind != 1 && Vector2Distance(p[0], p[1]) < small) break;
        s.pts = p;
        break;
    }
    case P::Picture: {
        if (i >= (int)sh.pictures.size()) break;
        DrawingPicture& p = sh.pictures[i];
        if (m_dwgHandle < 0) { p.pos = to; break; }
        const bool right = m_dwgHandle == 1 || m_dwgHandle == 2, low = m_dwgHandle >= 2;  // the corner across from it stays
        const Vector2 still = {right ? p.pos.x : p.pos.x + p.width, low ? p.pos.y : p.pos.y + p.width * p.ratio};
        p.width = std::clamp(std::max(right ? ms.x - still.x : still.x - ms.x, (low ? ms.y - still.y : still.y - ms.y) / p.ratio), 3.0f, 1500.0f);
        p.pos = {right ? still.x : still.x - p.width, low ? still.y : still.y - p.width * p.ratio};
        break;
    }
    case P::Holes:
        sh.holeMove = {std::clamp(to.x, 0.0f, std::max(0.0f, l.frame.width - sc.holeTable.box.width)), std::clamp(to.y, 0.0f, std::max(0.0f, l.frame.height - sc.holeTable.box.height))};
        break;
    case P::Bends:
        sh.bendMove = {std::clamp(to.x, 0.0f, std::max(0.0f, l.frame.width - sc.bendTable.box.width)), std::clamp(to.y, 0.0f, std::max(0.0f, l.frame.height - sc.bendTable.box.height))};
        break;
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
    if (m_dwgTool == kDwgPicture && !sh.pictures.empty()) {
        DrawingPicture& p = sh.pictures.back();
        p.pos = {ms.x - p.width / 2, ms.y - p.width * p.ratio / 2};
    } else if (dwgSigns() && !sh.symbols.empty()) {
        DrawingSymbol& y = sh.symbols.back();
        y.pos = Vector2Subtract(ms, l.toSheet(y.view, y.at));
    } else if (m_dwgTool == kDwgBase && !sh.views.empty()) {
        sh.views.back().pos = ms;
    } else if (m_dwgTool == kDwgProjected && !sh.views.empty()) {
        DrawingView& v = sh.views.back();
        const Rectangle b = l.box[v.parent];
        Vector2 side = {ms.x > b.x + b.width + 4 ? 1.0f : ms.x < b.x - 4 ? -1.0f : 0.0f, ms.y < b.y - 4 ? 1.0f : ms.y > b.y + b.height + 4 ? -1.0f : 0.0f};
        if (side.x != 0 || side.y != 0) {
            v.b = side;
            v.pos = Vector2Subtract(ms, l.centre[v.parent]);
            if (side.x == 0) v.pos.x = 0;
            if (side.y == 0) v.pos.y = 0;
        }
    } else if (m_dwgTool == kDwgNote && !sh.notes.empty()) {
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
    for (Texture2D& t : m_dwgOldPictures) UnloadTexture(t);
    m_dwgOldPictures.clear();
    if (m_dwgBuild != m_buildCount || m_dwgExploded != m_doc.drawing.exploded || m_dwgSheet != m_doc.sheetAt || m_dwgProjection != m_doc.drawing.projection ||
        dwgExtrasChanged(m_dwgExtra, m_doc.drawing.views)) updateDrawingViews();
    DrawingSheet& sh = m_doc.drawing;
    if (m_dwgDrag.kind == P::None && m_dwgStep == 0) dwg::remember(sh, m_dwgModel);
    {  // what was picked may be gone after an undo
        const int i = m_dwgSel.index, n = m_dwgSel.kind == P::Dim ? (int)sh.dims.size() : m_dwgSel.kind == P::Note ? (int)sh.notes.size() : m_dwgSel.kind == P::Mark ? (int)sh.marks.size()
                : m_dwgSel.kind == P::Symbol ? (int)sh.symbols.size() : m_dwgSel.kind == P::View || m_dwgSel.kind == P::Cut ? dwg::FirstExtra + (int)sh.views.size() : m_dwgSel.kind == P::Revs ? (int)sh.revisions.size()
                : m_dwgSel.kind == P::Break ? (int)sh.breaks.size() : m_dwgSel.kind == P::Shape ? (int)sh.shapes.size() : m_dwgSel.kind == P::Picture ? (int)sh.pictures.size() : i + 1;
        if (i >= n) m_dwgSel = {};
    }
    Rectangle area = drawingArea();
    const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle());
    const dwg::Layout& l = sc.l;
    const std::vector<dwg::ViewGeom>& views = m_dwgModel.views;
    if (m_dwgZoom <= 0) {  // between the tree and the card
        Rectangle tree = dwgTreeRect();
        const float x0 = tree.x + tree.width + 12, x1 = ui::screenW() - kDwgPanelW - 22;  // room for the card, open or not
        m_dwgZoom = std::min((x1 - x0) / l.paper.x, (area.height - 24) / l.paper.y);
        m_dwgOrigin = {x0 + (x1 - x0 - l.paper.x * m_dwgZoom) / 2, area.y + (area.height - l.paper.y * m_dwgZoom) / 2};
    }
    Vector2 mouse = GetMousePosition();
    bool inArea = CheckCollisionPointRec(mouse, area) && m_menuOpen < 0 && !CheckCollisionPointRec(mouse, dwgTreeRect()) && !CheckCollisionPointRec(mouse, dwgCardRect()) &&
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
        if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { m_dwgPanning = true; m_dwgRightDown = mouse; m_dwgRightOn = m_dwgHover; }
    }
    if (m_dwgPanning) {
        if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            m_dwgOrigin = Vector2Add(m_dwgOrigin, GetMouseDelta());
        } else {
            m_dwgPanning = false;
            if (IsMouseButtonReleased(MOUSE_BUTTON_RIGHT) && Vector2Distance(mouse, m_dwgRightDown) < 4 && inArea) {  // a click: the menu
                if (m_dwgStep > 0 || m_dwgTool != kDwgSelect) setDwgTool(kDwgSelect);
                else { m_dwgSel = m_dwgRightOn; dwgContextMenu(sc); }
                return;
            }
        }
    }

    ScreenPainter sp;
    sp.zoom = m_dwgZoom;
    sp.origin = m_dwgOrigin;
    const dwg::Measure width = [&](const std::string& s, float h) { return sp.textWidth(s, h); };
    auto viewUnder = [&](const std::function<bool(int)>& fits) {  // the last one is on top
        for (int v = (int)views.size() - 1; v >= 0; v--) {
            if (!l.has(v) || !fits(v)) continue;
            Rectangle b = l.box[v];
            if (CheckCollisionPointRec(ms, {b.x - 3, b.y - 3, b.width + 6, b.height + 6})) return v;
        }
        return -1;
    };
    auto any = [](int) { return true; };
    auto projects = [&](int v) { return dwg::canProject(sh, v); };

    // what is under the mouse
    m_dwgHover = {};
    m_dwgSnapOk = m_dwgCircleOk = m_dwgArcOk = m_dwgEdgeOk = false;
    m_dwgBeside = -1;
    m_dwgHoverBody = 0;
    const int t = m_dwgTool;
    if (inArea && !m_dwgPanning && m_dwgDrag.kind == P::None) {
        m_dwgHandle = -1;
        if (t == kDwgSelect || t == kDwgGap) {
            float best = 6 * pxMm;
            auto line = [&](Vector2 a, Vector2 b, P pick) {
                float dd = distToSeg(ms, a, b);
                if (dd < best) { best = dd; m_dwgHover = pick; }
            };
            auto shape = [&](const dwg::DimShape& s, P pick) {
                for (const auto& [a, b] : s.lines) line(a, b, pick);
                for (const auto* lines : {&s.curves, &s.chain})
                    for (const auto& c : *lines)
                        for (size_t i = 0; i + 1 < c.size(); i++) line(c[i], c[i + 1], pick);
                for (const dwg::SheetText& w : s.texts) if (dwg::hitText(w, ms)) { best = 0; m_dwgHover = pick; }
            };
            for (int k = 0; k < (int)sh.shapes.size(); k++)
                for (const auto& c : dwg::shapeLines(sh.shapes[k], l))
                    for (size_t i = 0; i + 1 < c.size(); i++) line(c[i], c[i + 1], {P::Shape, k, ""});
            for (int v = 0; v < (int)views.size(); v++) {
                if (!l.has(v) || !l.broken(v)) continue;
                for (const dwg::Cutout& cut : l.cuts[v]) {
                    const auto two = dwg::breakLines(l, v, cut);
                    for (int side = 0; side < 2; side++)
                        for (size_t i = 0; i + 1 < two[side].size(); i++) {
                            const float before = best;
                            line(two[side][i], two[side][i + 1], {P::Break, cut.index, ""});
                            if (best < before) m_dwgHandle = side;
                        }
                }
            }
            for (int k = 0; k < (int)sh.marks.size(); k++) if (l.has(sh.marks[k].view)) shape(dwg::markShape(sh.marks[k], l, views[sh.marks[k].view]), {P::Mark, k, ""});
            for (int k = 0; k < (int)sc.dims.size(); k++) {
                const DrawingDim& d = sc.dims[k];
                if (!l.has(d.view) || !dwg::isFlat(sh, d.view)) continue;
                shape(dwg::dimShape(d, l, width), k < sc.autoCount ? P{P::AutoDim, k, d.key} : P{P::Dim, k - sc.autoCount, ""});
            }
            for (int k = 0; k < (int)sh.notes.size(); k++) shape(dwg::noteShape(sh.notes[k], l, width), {P::Note, k, ""});
            for (int k = 0; k < (int)sh.symbols.size(); k++) shape(dwg::symbolShape(sh.symbols[k], l, width), {P::Symbol, k, ""});
            for (int k = 0; k < (int)sh.views.size(); k++) {
                dwg::CutMark m = dwg::cutMark(sh.views[k], l);
                P pick{P::Cut, dwg::FirstExtra + k, ""};
                for (size_t i = 0; i + 1 < m.line.size(); i++) line(m.line[i], m.line[i + 1], pick);
                for (const auto& [a, b] : m.shafts) line(a, b, pick);
                for (dwg::SheetText w : m.letters) { w.w = width(w.s, w.h); if (dwg::hitText(w, ms)) { best = 0; m_dwgHover = pick; } }
            }
            for (const dwg::Balloon& b : sc.balloons)
                if (Vector2Distance(ms, b.centre) < dwg::kBalloonR + 1) m_dwgHover = {P::Balloon, sc.items[b.item].bodies[0], ""};
            if (m_dwgHover.kind == P::None && l.partsCount) {
                for (int i = 0; i < l.partsCount; i++)
                    if (CheckCollisionPointRec(ms, l.partsRow(i))) m_dwgHover = {P::Row, sc.items[i].bodies[0], ""};
                if (m_dwgHover.kind == P::None && CheckCollisionPointRec(ms, l.partsRow(-1))) m_dwgHover = {P::Table, 0, ""};
            }
            if (m_dwgHover.kind == P::None && CheckCollisionPointRec(ms, sc.holeTable.box)) m_dwgHover = {P::Holes, 0, ""};
            if (m_dwgHover.kind == P::None && sc.bendTable.rows && CheckCollisionPointRec(ms, sc.bendTable.box)) m_dwgHover = {P::Bends, 0, ""};
            if (m_dwgHover.kind == P::None && CheckCollisionPointRec(ms, sc.revTable.box)) m_dwgHover = {P::Revs, 0, ""};
            for (int k = (int)sh.pictures.size() - 1; k >= 0 && m_dwgHover.kind == P::None; k--) {
                const DrawingPicture& pic = sh.pictures[k];
                if (CheckCollisionPointRec(ms, {pic.pos.x, pic.pos.y, pic.width, pic.width * pic.ratio})) m_dwgHover = {P::Picture, k, ""};
            }
            if (m_dwgHover.kind == P::None) {
                int v = viewUnder(any);
                if (v >= 0) m_dwgHover = {P::View, v, ""};
            }
            if (m_dwgHover.kind == P::None && CheckCollisionPointRec(ms, l.titleBlock)) m_dwgHover = {P::Title, 0, ""};
            if (m_dwgHover.kind != P::Break) m_dwgHandle = -1;
            if (t == kDwgGap) { if (!dwgCanGap(m_dwgHover)) m_dwgHover = {}; }
            else {  // the corners of what is picked come first
                const std::vector<Vector2> corners = dwgHandles(l);
                for (int k = 0; k < (int)corners.size(); k++)
                    if (Vector2Distance(ms, corners[k]) < 7 * pxMm) { m_dwgHover = m_dwgSel; m_dwgHandle = k; }
            }
        } else if (dwgDraws()) {
            dwgDrawPoint(sc, ms);
        } else if (t == kDwgBreak) {
            m_dwgSnapView = m_dwgStep == 1 ? m_dwgDimView : viewUnder([&](int v) { return dwg::canBreak(sh, v); });
            if (m_dwgSnapView >= 0) {
                m_dwgSnap = l.toView(m_dwgSnapView, ms);
                if (m_dwgStep == 0) m_dwgHover = {P::View, m_dwgSnapView, ""};
            }
        } else if (m_dwgStep < 2 || (t == kDwgDim && m_dwgHasEdge)) {
            // What this tool can use now: corners (also line ends and hole centres), edges, circles, round corners
            const bool first = m_dwgStep == 0, placing = m_dwgStep == 2, symbol = dwgSigns();
            const bool measures = dwgMeasures(), edgePair = t == kDwgAngle || t == kDwgExtend || (t == kDwgCentreLine && !first && m_dwgHasEdge);
            const bool corners = !placing && !edgePair && t != kDwgRadius && t != kDwgDiameter && t != kDwgHoleNote && t != kDwgCentreMark && t != kDwgPattern && t != kDwgBalloon && t != kDwgProjected && t != kDwgText;
            const bool edges = edgePair || placing || symbol || (first && (t == kDwgDim || t == kDwgLinear || t == kDwgAligned || t == kDwgCentreLine));
            const bool circles = first && (t == kDwgDim || t == kDwgRadius || t == kDwgDiameter || t == kDwgHoleNote || t == kDwgCentreMark || t == kDwgPattern);
            const bool arcs = first && (t == kDwgDim || t == kDwgRadius || t == kDwgDiameter);
            const bool drawn = measures || t == kDwgCentreLine || t == kDwgCentreMark || t == kDwgPattern || t == kDwgExtend;  // only in flat views
            float best = 9 * pxMm, bestC = 6 * pxMm, bestE = 6 * pxMm;
            for (int v = 0; v < (int)views.size(); v++) {
                if (!l.has(v) || (!first && v != m_dwgDimView) || (drawn && !dwg::isFlat(sh, v)) || (t == kDwgSection && !projects(v))) continue;
                Rectangle b = l.box[v];
                if (!CheckCollisionPointRec(ms, {b.x - 12, b.y - 12, b.width + 24, b.height + 24})) continue;
                const float k = l.viewScale(v);
                if (corners)
                    for (Vector2 p : dwg::snapPoints(sh, views[v], v)) {
                        if (l.gone(v, p)) continue;
                        float dd = Vector2Distance(ms, l.toSheet(v, p));
                        if (dd < best) { best = dd; m_dwgSnapOk = true; m_dwgSnap = p; m_dwgSnapView = v; }
                    }
                if (m_dwgSnapOk) continue;
                std::vector<dwg::Circle> rings = views[v].circles;
                if (drawn) for (const dwg::Circle& c : dwg::shapeCircles(sh, v)) rings.push_back(c);
                if (circles)
                    for (const dwg::Circle& c : rings) {
                        float dd = std::fabs(Vector2Distance(ms, l.toSheet(v, c.c)) - c.r * k);
                        if (dd < bestC) { bestC = dd; m_dwgCircleOk = true; m_dwgCircle = c; m_dwgSnapView = v; }
                    }
                if (arcs)
                    for (const dwg::Arc& a : views[v].arcs) {
                        Vector2 rel = Vector2Subtract(l.toView(v, ms), a.c);
                        float turn = std::atan2(rel.y, rel.x), mid = (a.a0 + a.a1) / 2, dd = std::fabs(Vector2Length(rel) - a.r) * k;
                        if (dd < bestC && std::fabs(std::remainder(turn - mid, 2 * PI)) < (a.a1 - a.a0) / 2) { bestC = dd; m_dwgCircleOk = false; m_dwgArcOk = true; m_dwgArc = a; m_dwgSnapView = v; }
                    }
                std::vector<DwgEdge> straight = views[v].straight;
                if (drawn) for (const DwgEdge& e : dwg::shapeEdges(sh, v)) straight.push_back(e);
                if (edges && !m_dwgCircleOk && !m_dwgArcOk)
                    for (const auto& e : straight) {
                        if (!first && Vector2Equals(e.first, m_dwgEdge1.first) && Vector2Equals(e.second, m_dwgEdge1.second)) continue;
                        float dd = distToEdge(l, v, ms, e);
                        if (dd < bestE) { bestE = dd; m_dwgEdgeOk = true; m_dwgEdge = e; m_dwgSnapView = v; }
                    }
            }
            if (m_dwgSnapOk) m_dwgCircleOk = m_dwgArcOk = m_dwgEdgeOk = false;
            if (t == kDwgHoleNote && first && !m_dwgCircleOk)
                for (int v = 0; v < (int)views.size(); v++) {
                    if (!l.has(v) || !dwg::isFlat(sh, v) || !CheckCollisionPointRec(ms, l.box[v])) continue;
                    Vector2 mouth;
                    const int bore = dwg::boreBeside(views[v], l.toView(v, ms), 7 * pxMm / l.viewScale(v), mouth);
                    if (bore < 0) continue;
                    m_dwgBeside = bore;
                    m_dwgSnap = mouth;
                    m_dwgSnapView = v;
                }
            if (symbol && m_dwgEdgeOk) {  // it stands on the edge, right under the mouse
                Vector2 a = m_dwgEdge.first, ab = Vector2Subtract(m_dwgEdge.second, a);
                m_dwgSnap = Vector2Add(a, Vector2Scale(ab, std::clamp(Vector2DotProduct(Vector2Subtract(l.toView(m_dwgSnapView, ms), a), ab) / Vector2LengthSqr(ab), 0.0f, 1.0f)));
            }
            if (t == kDwgBalloon) {
                m_dwgSnapView = viewUnder(any);
                if (m_dwgSnapView >= 0) m_dwgHoverBody = dwg::bodyAt(views[m_dwgSnapView], l.toView(m_dwgSnapView, ms));
            } else if (t == kDwgProjected) {
                if (first) { m_dwgSnapView = viewUnder(projects); m_dwgHover = m_dwgSnapView >= 0 ? P{P::View, m_dwgSnapView, ""} : P{}; }
            } else if ((t == kDwgSection || t == kDwgDetail || t == kDwgNote) && !m_dwgSnapOk) {  // these can also start anywhere on a view
                m_dwgSnapView = m_dwgStep == 1 ? m_dwgDimView : t == kDwgSection ? viewUnder(projects) : viewUnder(any);
                if (m_dwgSnapView >= 0) m_dwgSnap = l.toView(m_dwgSnapView, ms);
            }
            if (m_dwgStep == 1 && t == kDwgSection) {  // nearly level or upright: make it so
                Vector2 d = Vector2Subtract(m_dwgSnap, m_dwgP1);
                if (std::fabs(d.y) < std::fabs(d.x) * 0.14f) m_dwgSnap.y = m_dwgP1.y;
                else if (std::fabs(d.x) < std::fabs(d.y) * 0.14f) m_dwgSnap.x = m_dwgP1.x;
            }
        }
    }

    // the view a projected one comes from is known: it hangs on the mouse
    if (t == kDwgProjected && m_dwgStep == 1 && inArea && l.has(m_dwgDimView)) {
        Rectangle b = l.box[m_dwgDimView];
        bool free = !CheckCollisionPointRec(ms, {b.x - 4, b.y - 4, b.width + 8, b.height + 8});
        for (int v = 0; v < (int)m_dwgModel.views.size(); v++) free &= !l.has(v) || !CheckCollisionPointRec(ms, l.box[v]);  // (not on top of the one just placed)
        if (free) {
            m_dwgBefore = sh;
            beginChange();
            DrawingView v;
            v.kind = 3;
            v.parent = m_dwgDimView;
            v.b = {1, 0};
            sh.views.push_back(v);
            m_dwgSel = {P::View, dwg::FirstExtra + (int)sh.views.size() - 1, ""};
            m_dwgStep = 2;
            dwgPlace(sc, ms);
            updateDrawingViews();
            return;
        }
    }

    // the dimension being placed follows the mouse
    if (dwgMeasures() && m_dwgStep == 2 && l.has(m_dwgPending.view)) {
        DrawingDim& d = m_dwgPending;
        if (d.kind == 5) dwgAngleTo(l, ms);
        else if (d.kind == 6 || d.kind == 7) {
            Vector2 rel = Vector2Subtract(ms, l.toSheet(d.view, d.a));
            d.kind = std::fabs(rel.x) > std::fabs(rel.y) ? 7 : 6;
            dimTo(d, l, ms);
            for (const DrawingDim& o : sh.dims) {  // in line with the ones placed before
                if (o.view != d.view || o.kind != d.kind || !Vector2Equals(o.b, d.b)) continue;
                Vector2 oa = l.toSheet(d.view, o.a), a = l.toSheet(d.view, d.a);
                float offset = d.kind == 6 ? oa.y + o.offset - a.y : a.x - (oa.x - o.offset);
                if (std::fabs(offset - d.offset) < 5) { d.offset = offset; break; }
            }
        } else {
            if (d.kind < 3) {
                Vector2 a = l.toSheet(d.view, m_dwgP1), b = l.toSheet(d.view, m_dwgP2);
                float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
                bool inX = ms.x > x0 && ms.x < x1, inY = ms.y > y0 && ms.y < y1;
                if (t == kDwgAligned) d.kind = 2;
                else if (x1 - x0 < 0.01f) d.kind = 1;
                else if (y1 - y0 < 0.01f) d.kind = 0;
                else if (inX && !inY) d.kind = 0;
                else if (inY && !inX) d.kind = 1;
                else if (!inX && !inY && t == kDwgDim) d.kind = 2;
                else if (d.kind == 2) d.kind = 0;
                d.a = m_dwgP1;
                d.b = m_dwgP2;
            }
            dimTo(d, l, ms);
        }
    } else if (m_dwgStep == 2 && !dwgMeasures() && t != kDwgSelect && inArea) {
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
    dwgUpdateThumbs();

    // clicks
    if (!inArea || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || m_mouseUsed) return;
    if (m_focusField >= 0) m_focusField = -1;
    if (t == kDwgSelect) {
        m_dwgSel = m_dwgDrag = m_dwgHover;
        m_dwgCard = m_dwgSel.kind != P::None;
        if (m_dwgSel.kind == P::Title) { m_dwgSel = m_dwgDrag = {}; m_dwgSheetCard = true; return; }  // the sheet settings
        m_dwgDragStart = ms;
        m_dwgDragMoved = false;
        const int i = m_dwgHover.index;
        m_dwgDragFrom = {0, 0};
        switch (m_dwgHover.kind) {
        case P::View: m_dwgDragFrom = i < dwg::FirstExtra ? sh.move[i] : sh.views[i - dwg::FirstExtra].kind == 2 ? l.centre[i] : Vector2Subtract(l.centre[i], l.centre[sh.views[i - dwg::FirstExtra].parent]); break;
        case P::Cut: m_dwgDragFrom = sh.views[i - dwg::FirstExtra].a; m_dwgDragFrom2 = sh.views[i - dwg::FirstExtra].b; break;
        case P::Note: m_dwgDragFrom = sh.notes[i].pos; break;
        case P::Symbol: m_dwgDragFrom = sh.symbols[i].pos; break;
        case P::Holes: m_dwgDragFrom = sh.holeMove; break;
        case P::Bends: m_dwgDragFrom = sh.bendMove; break;
        case P::Picture: m_dwgDragFrom = sh.pictures[i].pos; break;
        case P::Shape: m_dwgDragPts = sh.shapes[i].pts; m_dwgDragK = sh.shapes[i].view < 0 ? 1 : l.viewScale(sh.shapes[i].view); break;
        case P::Break: {
            const DrawingBreak& b = sh.breaks[i];
            const float p = b.level ? b.a.y : b.a.x, q = b.level ? b.b.y : b.b.x;
            m_dwgDragFrom.x = m_dwgHandle == 1 ? std::max(p, q) : std::min(p, q);
            m_dwgDragK = b.view < (int)views.size() ? l.viewScale(b.view) : 1;
            break;
        }
        case P::Table: case P::Row: m_dwgDragFrom = sh.partsMove; break;
        case P::Balloon:
            for (const dwg::Balloon& b : sc.balloons)
                if (sc.items[b.item].bodies[0] == i) { m_dwgDragFrom = Vector2Subtract(b.centre, l.centre[b.view]); break; }
            break;
        default: break;
        }
        return;
    }
    if (dwgMeasures()) { dwgMeasureClick(sc); return; }
    if (dwgDraws()) { dwgDrawClick(); return; }
    if (t == kDwgBreak) { dwgBreakClick(sc); return; }
    if (t == kDwgGap) {
        if (m_dwgHover.kind == P::None) message("Click a dimension, or a text with an arrow");
        else dwgToggleGaps(m_dwgHover);
        return;
    }
    if (t >= kDwgCentreLine && t <= kDwgExtend) { dwgMarkClick(sc); return; }
    auto add = [&] {  // put it on the sheet now, it follows the mouse until the next click
        m_dwgBefore = sh;
        beginChange();
        m_dwgStep = 2;
    };
    if (m_dwgStep == 0) {
        switch (t) {
        case kDwgSection: case kDwgDetail: case kDwgProjected:
            if (m_dwgSnapView < 0) { message(t == kDwgSection ? "Click in a flat view, like the front, top or side" : t == kDwgDetail ? "Click in a view" : "Click a flat view, like the front, top or side"); break; }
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
        case kDwgSurface: case kDwgFrame: case kDwgDatum: case kDwgWeld: {
            if (!m_dwgSnapOk && !m_dwgEdgeOk) { message("Click an edge or a corner of a view"); break; }
            add();
            DrawingSymbol y;
            y.kind = t == kDwgWeld ? 3 : t - kDwgSurface;
            y.view = m_dwgSnapView;
            y.at = m_dwgSnap;
            if (y.kind == 0) { y.type = 1; y.text = "Ra 3.2"; }
            if (y.kind == 1) { y.type = 7; y.text = "0.1"; y.datums = "A"; }
            if (y.kind == 3) y.text = "a4";
            if (y.kind == 2) {  // the next letter
                char c = 'A';
                for (bool taken = true; taken && c < 'Z'; c += taken) {
                    taken = false;
                    for (const DrawingSymbol& o : sh.symbols) taken |= o.kind == 2 && o.text == std::string(1, c);
                }
                y.text = std::string(1, c);
            }
            sh.symbols.push_back(y);
            m_dwgSel = {P::Symbol, (int)sh.symbols.size() - 1, ""};
            break;
        }
        case kDwgText: case kDwgNote: {
            add();
            DrawingNote n;
            n.text = "Note";
            if (t == kDwgNote && m_dwgSnapView >= 0) { n.view = m_dwgSnapView; n.at = m_dwgSnap; }
            sh.notes.push_back(n);
            m_dwgSel = {P::Note, (int)sh.notes.size() - 1, ""};
            if (n.view < 0) {  // nothing to point at: it goes right here
                sh.notes.back().pos = ms;
                m_dwgStep = 0;
                m_dwgTool = kDwgSelect;
                m_dwgCard = true;
                dwgFocus(1800, n.text);
            }
            break;
        }
        }
    } else if (m_dwgStep == 1) {
        if ((t != kDwgSection && t != kDwgDetail) || Vector2Distance(m_dwgSnap, m_dwgP1) * l.viewScale(m_dwgDimView) < 1) return;
        add();
        DrawingView v;
        v.kind = t == kDwgDetail ? 1 : 0;
        v.parent = m_dwgDimView;
        v.letter = dwg::nextLetter(sh);
        v.a = m_dwgP1;
        v.b = v.kind ? Vector2{Vector2Distance(m_dwgSnap, m_dwgP1), 0} : m_dwgSnap;
        v.pos = Vector2Subtract(ms, l.centre[v.parent]);
        sh.views.push_back(v);
        m_dwgSel = {P::View, dwg::FirstExtra + (int)sh.views.size() - 1, ""};
        updateDrawingViews();
    } else {
        // placed: back to Select, with its settings in the card
        m_dwgStep = 0;
        m_dirty = true;
        if (t != kDwgBalloon) {  // balloons usually come in a row
            m_dwgTool = kDwgSelect;
            m_dwgCard = true;
        }
        if (t == kDwgNote) dwgFocus(1800, sh.notes.back().text);
        if (t == kDwgSection || t == kDwgDetail || t == kDwgBase || t == kDwgProjected) {
            updateDrawingViews();
            dwg::Scene now = dwg::makeScene(m_doc, m_dwgModel, "");
            int me = (int)views.size() - 1;
            if (!now.l.has(me)) message("The line does not cut the part. Drag it over the part, or press Del.");
            else
                for (int v = 0; v < me; v++)
                    if (now.l.has(v) && CheckCollisionRecs(now.l.box[me], now.l.box[v])) { message("It covers another view. Pick a bigger paper or a smaller scale for more room."); break; }
            if (t == kDwgProjected && now.l.has(me)) {  // on to the next side of the same view, until Esc or Enter
                m_dwgTool = t;
                m_dwgStep = 1;
                m_dwgDimView = sh.views.back().parent;
                m_dwgSel = {};
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Lines by hand, breaks and pictures
// ---------------------------------------------------------------------------
std::vector<Vector2> App::dwgHandles(const dwg::Layout& l) const {
    const DrawingSheet& sh = m_doc.drawing;
    const int i = m_dwgSel.index;
    std::vector<Vector2> out;
    if (m_dwgSel.kind == dwg::Pick::Picture && i < (int)sh.pictures.size()) {
        const DrawingPicture& p = sh.pictures[i];
        const float w = p.width, h = p.width * p.ratio;
        out = {p.pos, {p.pos.x + w, p.pos.y}, {p.pos.x + w, p.pos.y + h}, {p.pos.x, p.pos.y + h}};
    }
    if (m_dwgSel.kind == dwg::Pick::Shape && i < (int)sh.shapes.size() && (sh.shapes[i].view < 0 || l.has(sh.shapes[i].view))) {
        const DrawingShape& s = sh.shapes[i];
        out = s.pts;
        if (s.kind == 1) { out.push_back({s.pts[0].x, s.pts[1].y}); out.push_back({s.pts[1].x, s.pts[0].y}); }
        if (s.view >= 0) for (Vector2& p : out) p = l.toSheet(s.view, p);
    }
    return out;
}

// A round number of mm (or inches) that is at least a few pixels
float App::dwgStepSize(const dwg::Layout& l, int view) const {
    const float px = m_dwgZoom * (view < 0 ? 1 : l.viewScale(view));
    for (float s : {0.001f, 0.005f, 0.01f, 0.05f, 0.1f, 0.5f, 1.0f, 5.0f, 10.0f, 50.0f}) if (s * l.units.per() * px >= 3) return s * l.units.per();
    return 100 * l.units.per();
}

void App::dwgDrawPoint(const dwg::Scene& sc, Vector2 ms) {
    const DrawingSheet& sh = m_doc.drawing;
    const dwg::Layout& l = sc.l;
    const bool first = m_dwgStep == 0, freely = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    const std::vector<Vector2>& pts = m_dwgDraw.pts;
    float best = 8 / m_dwgZoom;
    int view = first ? -1 : m_dwgDraw.view;
    if (first)  // what is drawn on a view belongs to it
        for (int v = (int)m_dwgModel.views.size() - 1; v >= 0 && view < 0; v--) if (l.has(v) && CheckCollisionPointRec(ms, l.box[v])) view = v;
    auto near = [&](Vector2 p, int v) {
        const float d = Vector2Distance(ms, v < 0 ? p : l.toSheet(v, p));
        if (d >= best) return;
        best = d;
        m_dwgSnapOk = true;
        m_dwgSnap = p;
        m_dwgSnapView = v;
    };
    m_dwgSnapView = view;
    m_dwgSnap = view < 0 ? ms : l.toView(view, ms);
    if (freely) return;
    for (int v = 0; v < (int)m_dwgModel.views.size(); v++) {
        if (!l.has(v) || (!first && v != view)) continue;
        for (Vector2 p : dwg::snapPoints(sh, m_dwgModel.views[v], v)) if (!l.gone(v, p)) near(p, v);
    }
    if (first || view < 0) for (const DrawingShape& s : sh.shapes) if (s.view < 0) for (Vector2 p : dwg::shapePoints(s)) near(p, -1);
    if (!first) for (size_t i = 0; i + 1 < pts.size(); i++) near(pts[i], view);
    if (m_dwgSnapOk) return;
    const float step = dwgStepSize(l, view);
    const Vector2 zero = view < 0 ? Vector2{0, 0} : m_dwgModel.views[view].lo;
    m_dwgSnap = {zero.x + std::round((m_dwgSnap.x - zero.x) / step) * step, zero.y + std::round((m_dwgSnap.y - zero.y) / step) * step};
    if (!first && (m_dwgTool == kDwgLine || (m_dwgTool == kDwgArc && pts.size() == 1))) {  // nearly level or upright: make it so
        const Vector2 d = Vector2Subtract(m_dwgSnap, pts.back());
        if (std::fabs(d.y) < std::fabs(d.x) * 0.06f) m_dwgSnap.y = pts.back().y;
        else if (std::fabs(d.x) < std::fabs(d.y) * 0.06f) m_dwgSnap.x = pts.back().x;
    }
}

void App::dwgDrawClick() {
    std::vector<Vector2>& pts = m_dwgDraw.pts;
    if (m_dwgStep == 0) {
        m_dwgDraw = {};
        m_dwgDraw.kind = m_dwgTool - kDwgLine;
        m_dwgDraw.view = m_dwgSnapView;
        pts = {m_dwgSnap};
        m_dwgSel = {};
        m_dwgStep = 1;
        return;
    }
    const float small = 1e-3f;
    if (m_dwgTool == kDwgLine) {
        if (Vector2Distance(m_dwgSnap, pts.back()) < small) { if (pts.size() > 1) dwgDrawDone(); return; }  // the same place twice: done
        if (pts.size() > 2 && Vector2Distance(m_dwgSnap, pts[0]) < small) { m_dwgDraw.closed = true; dwgDrawDone(); return; }
        pts.push_back(m_dwgSnap);
        return;
    }
    const Vector2 d = Vector2Subtract(m_dwgSnap, pts[0]);
    if (Vector2Length(d) < small || (m_dwgTool == kDwgRect && (std::fabs(d.x) < small || std::fabs(d.y) < small))) return;
    if (m_dwgTool == kDwgArc && pts.size() == 2) {
        Vector2 c;
        float r, from, to;
        if (!dwg::arcThrough(pts[0], pts[1], m_dwgSnap, c, r, from, to)) { message("That is a straight line. Move the mouse away from it to bend it."); return; }
    }
    pts.push_back(m_dwgSnap);
    if (m_dwgTool != kDwgArc || pts.size() == 3) dwgDrawDone();
}

void App::dwgDrawDone() {
    beginChange();
    DrawingSheet& sh = m_doc.drawing;
    sh.shapes.push_back(m_dwgDraw);
    m_dwgDraw = {};
    m_dirty = true;
    m_dwgStep = 0;
    m_dwgSel = {dwg::Pick::Shape, (int)sh.shapes.size() - 1, ""};
    m_dwgCard = true;
}

void App::dwgBreakClick(const dwg::Scene& sc) {
    const dwg::Layout& l = sc.l;
    if (m_dwgStep == 0) {
        if (m_dwgSnapView < 0) { message("Click in a flat view, like the front, top or side, or a section. Not a detail."); return; }
        m_dwgDimView = m_dwgSnapView;
        m_dwgP1 = m_dwgSnap;
        m_dwgStep = 1;
        return;
    }
    DrawingBreak b;
    b.view = m_dwgDimView;
    const Vector2 d = Vector2Subtract(m_dwgSnap, m_dwgP1);
    b.level = std::fabs(d.y) > std::fabs(d.x);
    const dwg::ViewGeom& g = m_dwgModel.views[b.view];
    const float step = dwgStepSize(l, b.view), lo = b.level ? g.lo.y : g.lo.x, hi = b.level ? g.hi.y : g.hi.x, least = (hi - lo) * 0.02f;
    float from = b.level ? m_dwgP1.y : m_dwgP1.x, to = b.level ? m_dwgSnap.y : m_dwgSnap.x;
    if (from > to) std::swap(from, to);
    from = std::max(std::round(from / step) * step, lo + least);
    to = std::min(std::round(to / step) * step, hi - least);
    if ((to - from) * l.viewScale(b.view) <= b.gap) { message("Click further away: that is less than the gap the break itself needs"); return; }
    b.a = b.level ? Vector2{g.lo.x, from} : Vector2{from, g.lo.y};
    b.b = b.level ? Vector2{g.lo.x, to} : Vector2{to, g.lo.y};
    beginChange();
    m_doc.drawing.breaks.push_back(b);
    m_dirty = true;
    m_dwgStep = 0;
    m_dwgTool = kDwgSelect;
    m_dwgSel = {dwg::Pick::Break, (int)m_doc.drawing.breaks.size() - 1, ""};
    m_dwgCard = true;
}

bool App::dwgCanGap(const dwg::Pick& p) const {
    using P = dwg::Pick;
    return p.kind == P::Dim || p.kind == P::AutoDim || (p.kind == P::Note && p.index < (int)m_doc.drawing.notes.size() && m_doc.drawing.notes[p.index].view >= 0);
}

void App::dwgToggleGaps(const dwg::Pick& p) {
    if (!dwgCanGap(p)) return;
    using P = dwg::Pick;
    DrawingSheet& sh = m_doc.drawing;
    if (p.kind == P::Dim && p.index >= (int)sh.dims.size()) return;
    beginChange();
    bool& gaps = p.kind == P::Dim ? sh.dims[p.index].gaps : p.kind == P::Note ? sh.notes[p.index].gaps : dwgAutoEdit(p.key).gaps;
    gaps = !gaps;
    m_dirty = true;
    message(gaps ? "Its lines break where others cross them" : "Its lines are whole again");
}

// Ask for a picture file (or take the one given) and read it. false = there is none, and the user knows why.
bool App::dwgReadPicture(const std::string& given, DrawingPicture& p) {
    const std::string path = given.empty() ? openFileDialog("Picture", "png;*.jpg;*.jpeg;*.bmp") : given;
    if (path.empty()) return false;
    std::string bytes;
    if (!lib::readFile(path, bytes)) { message("Could not open " + path); return false; }
    if (bytes.size() > 8 * 1024 * 1024) { message("That picture is too big (over 8 MB): make it smaller first"); return false; }
    const size_t dot = path.find_last_of('.');
    p.ext = dot == std::string::npos ? ".png" : path.substr(dot);
    for (char& c : p.ext) c = (char)std::tolower((unsigned char)c);
    p.data = toBase64(bytes);
    const auto shade = dwg::pictureShade(p);
    if (!shade) { message("Could not read that picture (PNG, JPG or BMP)"); return false; }
    p.ratio = (float)shade->h / shade->w;
    return true;
}

void App::dwgAddPicture(const std::string& given) {
    DrawingPicture p;
    if (!dwgReadPicture(given, p)) return;
    setDwgTool(kDwgSelect);
    DrawingSheet& sh = m_doc.drawing;
    const Vector2 paper = dwg::paperSize(sh.paper, sh.portrait), mouse = GetMousePosition();
    p.width = std::min({60.0f, paper.x * 0.4f, paper.y * 0.4f / p.ratio});
    p.pos = m_dwgZoom > 0 ? Vector2{(mouse.x - m_dwgOrigin.x) / m_dwgZoom - p.width / 2, (mouse.y - m_dwgOrigin.y) / m_dwgZoom - p.width * p.ratio / 2} : Vector2Scale(paper, 0.3f);
    m_dwgBefore = sh;
    beginChange();
    sh.pictures.push_back(p);
    m_dwgTool = kDwgPicture;  // it hangs on the mouse until the next click
    m_dwgStep = 2;
    m_dwgSel = {dwg::Pick::Picture, (int)sh.pictures.size() - 1, ""};
}

// ---------------------------------------------------------------------------
// Measuring tools
// ---------------------------------------------------------------------------
void App::dwgAngleTo(const dwg::Layout& l, Vector2 ms) {
    DrawingDim& d = m_dwgPending;
    Vector2 rel = Vector2Subtract(l.toView(d.view, ms), d.a);
    auto dirOf = [](const DwgEdge& e) { return Vector2Normalize(Vector2Subtract(e.second, e.first)); };
    const DwgEdge edges[2] = {m_dwgEdge1, {m_dwgP1, m_dwgP2}};
    const Vector2 u = dirOf(edges[0]), v = dirOf(edges[1]);
    const float k = u.x * v.y - u.y * v.x;
    if (std::fabs(k) < 1e-4f) return;
    // the mouse as so much along the one edge and so much along the other: the signs say which of the four corners it is in
    const float side[2] = {(rel.x * v.y - rel.y * v.x) / k, (u.x * rel.y - u.y * rel.x) / k};
    Vector2* legs[2] = {&d.b, &d.c};
    for (int i = 0; i < 2; i++) {
        Vector2 way = Vector2Scale(i ? v : u, side[i] < 0 ? -1.0f : 1.0f);
        float far = 0;  // to the end of the edge on that side
        for (Vector2 p : {edges[i].first, edges[i].second}) far = std::max(far, Vector2DotProduct(Vector2Subtract(p, d.a), way));
        *legs[i] = Vector2Add(d.a, Vector2Scale(way, std::max(far, 0.5f / l.viewScale(d.view))));
    }
    dimTo(d, l, ms);
}

// Straight across a hole or a shaft seen from the side: that size is a diameter, so it says so
static void markRound(DrawingDim& d, const dwg::Model& m) {
    if (d.kind < 3 && d.prefix.empty() && d.view >= 0 && d.view < (int)m.views.size() && dwg::acrossRound(m.views[d.view], d.a, d.b)) d.prefix = "\xC3\x98";
}

void App::dwgAddDim(DrawingDim d) {
    markRound(d, m_dwgModel);
    beginChange();
    m_doc.drawing.dims.push_back(d);
    m_dirty = true;
    m_dwgSel = {dwg::Pick::Dim, (int)m_doc.drawing.dims.size() - 1, ""};
}

void App::dwgMeasureClick(const dwg::Scene& sc) {
    const int t = m_dwgTool;
    const dwg::Layout& l = sc.l;
    DrawingSheet& sh = m_doc.drawing;
    auto start = [&](int kind, Vector2 a, Vector2 b) {
        m_dwgPending = DrawingDim{};
        m_dwgPending.view = m_dwgSnapView;
        m_dwgPending.kind = kind;
        m_dwgPending.a = a;
        m_dwgPending.b = b;
        m_dwgDimView = m_dwgSnapView;
        m_dwgStep = 2;
    };
    // The angle between two edges, or how far apart they are when they are parallel
    auto twoEdges = [&](bool distances) {
        Vector2 at;
        if (dwg::lineCross(m_dwgEdge1.first, m_dwgEdge1.second, m_dwgEdge.first, m_dwgEdge.second, at)) {
            m_dwgP1 = m_dwgEdge.first;
            m_dwgP2 = m_dwgEdge.second;
            start(5, at, m_dwgEdge1.second);
            m_dwgPending.c = m_dwgEdge.second;
            m_dwgHasEdge = false;
            return;
        }
        if (!distances) { message("These two edges are parallel: there is no angle between them"); return; }
        // between two ends across from each other, so the size is measured square to the edges
        Vector2 a = m_dwgEdge1.first, n = Vector2Normalize(Vector2Subtract(m_dwgEdge1.second, a));
        n = {-n.y, n.x};
        float gap = Vector2DotProduct(Vector2Subtract(m_dwgEdge.first, a), n);
        if (std::fabs(gap) < 1e-3f) { message("These two edges lie on the same line"); return; }
        Vector2 b = m_dwgEdge.first;
        for (Vector2 p : {m_dwgEdge1.first, m_dwgEdge1.second})
            for (Vector2 q : {m_dwgEdge.first, m_dwgEdge.second})
                if (Vector2Distance(p, q) < Vector2Distance(a, b)) { a = p; b = q; }
        const bool level = std::fabs(n.x) < 1e-3f, upright = std::fabs(n.y) < 1e-3f;
        if (!level && !upright && std::fabs(Vector2Distance(a, b) - std::fabs(gap)) > 2e-3f) { message("No two ends of these edges are straight across from each other. Click two points instead."); return; }
        m_dwgP1 = a;
        m_dwgP2 = b;
        start(level ? 1 : upright ? 0 : 2, a, b);
        // (dragging picks its direction by itself; this one must stay square to the edges)
        if (level) m_dwgP1.x = m_dwgP2.x;
        if (upright) m_dwgP1.y = m_dwgP2.y;
        m_dwgHasEdge = false;
    };
    if (m_dwgStep == 0) {
        m_dwgHasEdge = false;
        if (t == kDwgHoleNote) {
            const std::vector<dwg::ViewGeom>& views = m_dwgModel.views;
            const int hole = m_dwgCircleOk ? dwg::boreAt(views[m_dwgSnapView], m_dwgCircle.c, m_dwgCircle.r) : -1;
            if (hole < 0 && m_dwgBeside >= 0) {  // seen from the side: the arrow goes to where it opens
                start(8, m_dwgSnap, {views[m_dwgSnapView].mesh->bores[m_dwgBeside].r, 8});
                m_dwgPending.offset = -45;
                m_dwgPending.hole = 1;
                return;
            }
            if (hole < 0) { message(m_dwgCircleOk ? "This circle is not a hole that goes straight in. Use Diameter for it." : "Click a hole, or its middle line when you see it from the side"); return; }
            for (const dwg::Circle& c : views[m_dwgSnapView].circles)  // the arrow goes to its widest ring
                if (!c.hidden && c.r > m_dwgCircle.r && Vector2Distance(c.c, m_dwgCircle.c) < 0.01f && dwg::boreAt(views[m_dwgSnapView], c.c, c.r) == hole) m_dwgCircle = c;
            start(3, m_dwgCircle.c, {m_dwgCircle.r, 8});
            m_dwgPending.offset = -45;
            m_dwgPending.hole = 1;
        } else if (m_dwgSnapOk) {
            m_dwgP1 = m_dwgSnap;
            m_dwgDimView = m_dwgSnapView;
            m_dwgStep = 1;
        } else if (m_dwgCircleOk || m_dwgArcOk) {
            const bool radius = t == kDwgRadius || (t == kDwgDim && m_dwgArcOk);
            start(radius ? 4 : 3, m_dwgArcOk ? m_dwgArc.c : m_dwgCircle.c, {m_dwgArcOk ? m_dwgArc.r : m_dwgCircle.r, 8});
            m_dwgPending.offset = -45;
            if (m_dwgArcOk) m_dwgPending.c = {m_dwgArc.a0 * RAD2DEG, m_dwgArc.a1 * RAD2DEG};
        } else if (m_dwgEdgeOk) {
            m_dwgEdge1 = m_dwgEdge;
            m_dwgHasEdge = true;
            m_dwgDimView = m_dwgSnapView;
            if (t == kDwgAngle) { m_dwgStep = 1; return; }
            m_dwgP1 = m_dwgEdge.first;
            m_dwgP2 = m_dwgEdge.second;
            start(2, m_dwgP1, m_dwgP2);
        } else {
            message(t == kDwgAngle ? "Click a straight edge of a flat view" : t == kDwgRadius || t == kDwgDiameter ? "Click a circle or a round corner of a flat view"
                  : t == kDwgDim ? "Click an edge, a corner or a circle of a flat view" : "Click a corner or a line end of a flat view");
        }
        return;
    }
    if (m_dwgStep == 1) {
        if (t == kDwgAngle) { if (m_dwgEdgeOk) twoEdges(false); return; }
        if (!m_dwgSnapOk) return;
        if (t == kDwgOrdinate) {
            start(6, m_dwgSnap, m_dwgP1);
            return;
        }
        if (m_dwgMore && !sh.dims.empty()) {  // baseline and chain: the next one places itself
            DrawingDim d = sh.dims.back();
            const Vector2 dir = d.kind == 0 ? Vector2{1, 0} : Vector2{0, 1}, n = {-dir.y, dir.x};
            if (t == kDwgBaseline) {
                d.offset += (d.offset < 0 ? -8.0f : 8.0f) + Vector2DotProduct(Vector2Subtract(l.toSheet(d.view, d.a), l.toSheet(d.view, m_dwgP1)), n);
                d.a = m_dwgP1;
            } else {  // on the same line as the last one
                d.offset += Vector2DotProduct(Vector2Subtract(l.toSheet(d.view, d.a), l.toSheet(d.view, d.b)), n);
                d.a = d.b;
            }
            d.b = m_dwgSnap;
            if (std::fabs(d.kind == 0 ? d.b.x - d.a.x : d.b.y - d.a.y) < 1e-3f) { message("That point is no further along: nothing to measure"); return; }
            dwgAddDim(d);
            m_dwgMore++;
            return;
        }
        if (Vector2Distance(m_dwgSnap, m_dwgP1) * l.viewScale(m_dwgDimView) < 1) return;
        m_dwgP2 = m_dwgSnap;
        start(2, m_dwgP1, m_dwgP2);
        return;
    }
    if (t == kDwgDim && m_dwgHasEdge && m_dwgEdgeOk) { twoEdges(true); return; }
    dwgAddDim(m_dwgPending);
    m_dwgHasEdge = false;
    m_dwgStep = t == kDwgOrdinate || t == kDwgBaseline || t == kDwgChain ? 1 : 0;  // these go on with the next point
    if (t == kDwgBaseline || t == kDwgChain) m_dwgMore = 1;
}

// Centre lines, centre marks and edges carried on
void App::dwgMarkClick(const dwg::Scene& sc) {
    const int t = m_dwgTool;
    DrawingMark m;
    m.view = m_dwgSnapView;
    if (m_dwgStep == 0) {
        if (t == kDwgCentreMark || t == kDwgPattern) {
            if (!m_dwgCircleOk) { message("Click a circle in a flat view"); return; }
            m.kind = t == kDwgCentreMark ? 1 : 2;
            m.a = m_dwgCircle.c;
            m.b = {m_dwgCircle.r, 0};
            if (t == kDwgPattern) {
                float ring = 0;
                if (!dwg::holeCircle(sc.model->views[m.view], m_dwgCircle, m.a, ring)) { message("There must be at least three holes of this size in a ring"); return; }
                m.b = {ring, m_dwgCircle.r};
            }
        } else {
            if (!m_dwgEdgeOk && !m_dwgSnapOk) { message(t == kDwgExtend ? "Click a straight edge of a flat view" : "Click an edge or a corner of a flat view"); return; }
            m_dwgHasEdge = m_dwgEdgeOk;
            m_dwgEdge1 = m_dwgEdge;
            m_dwgP1 = m_dwgSnap;
            m_dwgDimView = m_dwgSnapView;
            m_dwgStep = 1;
            return;
        }
    } else if (t == kDwgExtend) {
        if (!m_dwgEdgeOk) return;
        m.kind = 3;
        if (!dwg::lineCross(m_dwgEdge1.first, m_dwgEdge1.second, m_dwgEdge.first, m_dwgEdge.second, m.c)) { message("These two edges are parallel: they never meet"); return; }
        auto near = [&](const DwgEdge& e) { return Vector2Distance(e.first, m.c) < Vector2Distance(e.second, m.c) ? e.first : e.second; };
        m.a = near(m_dwgEdge1);
        m.b = near(m_dwgEdge);
    } else if (m_dwgHasEdge) {
        if (!m_dwgEdgeOk) return;
        DwgEdge e = m_dwgEdge;  // the same way round as the first one
        if (Vector2DotProduct(Vector2Subtract(e.second, e.first), Vector2Subtract(m_dwgEdge1.second, m_dwgEdge1.first)) < 0) std::swap(e.first, e.second);
        m.a = Vector2Lerp(m_dwgEdge1.first, e.first, 0.5f);
        m.b = Vector2Lerp(m_dwgEdge1.second, e.second, 0.5f);
    } else {
        if (!m_dwgSnapOk || Vector2Distance(m_dwgSnap, m_dwgP1) < 1e-3f) return;
        m.a = m_dwgP1;
        m.b = m_dwgSnap;
    }
    if (m.kind == 0 && Vector2Distance(m.a, m.b) < 1e-3f) return;
    beginChange();
    m_doc.drawing.marks.push_back(m);
    m_dirty = true;
    m_dwgSel = {dwg::Pick::Mark, (int)m_doc.drawing.marks.size() - 1, ""};
    m_dwgStep = 0;
    m_dwgHasEdge = false;
}

// Right click
void App::dwgContextMenu(const dwg::Scene&) {
    using P = dwg::Pick;
    clearActions();
    DrawingSheet& sh = m_doc.drawing;
    const int i = m_dwgSel.index;
    const float x = GetMousePosition().x, y = GetMousePosition().y;
    auto newGroup = [&] { m_menuItems.back().line = m_menuItems.size() > 1; };  // a thin line above the one just added
    if (m_dwgSel.kind == P::View) {
        const int style = i < dwg::FirstExtra ? sh.style[i] : sh.views[i - dwg::FirstExtra].style, now = style < 0 ? dwg::styleOf(sh, i) : style;
        for (int k = 0; k < 4; k++)
            addAction(k >= 2 ? Icon::Body : Icon::Edges, dwg::kStyleNames[k], [this, i, k] {
                DrawingSheet& s = m_doc.drawing;
                if (i >= dwg::FirstExtra + (int)s.views.size()) return;
                beginChange();
                (i < dwg::FirstExtra ? s.style[i] : s.views[i - dwg::FirstExtra].style) = k;
                m_dirty = true;
            }, true, "", now == k);
        const bool from = dwg::canProject(sh, i);
        addAction(Icon::ProjectedView, "Projected view", [this] { setDwgTool(kDwgProjected); }, from, "J", false, "Only flat views can be projected from.");
        newGroup();
        Avail turn = dwgNeedsTurnable();
        addAction(Icon::TurnView, "Rotate", [this] { dwgTurn(); }, turn.ok, "R", false, turn.why.c_str());
        addAction(Icon::DimArrange, "Arrange dimensions", [this, i] { beginChange(); m_dirty = true; dwg::arrangeDims(m_doc.drawing, dwg::makeScene(m_doc, m_dwgModel, ""), i); }, dwg::isFlat(sh, i), "", false, "There are no dimensions on a view at an angle.");
    }
    if (m_dwgSel.kind == P::View) addAction(Icon::BreakView, "Break view", [this] { setDwgTool(kDwgBreak); }, dwg::canBreak(sh, i), "K", false, "Only flat views can be broken, and not details.");
    if (dwgCanGap(m_dwgSel)) {
        const bool on = m_dwgSel.kind == P::Dim ? sh.dims[i].gaps : m_dwgSel.kind == P::Note ? sh.notes[i].gaps
                      : std::any_of(sh.autoEdits.begin(), sh.autoEdits.end(), [&](const DrawingDim& e) { return e.key == m_dwgSel.key && e.gaps; });
        addAction(Icon::DimGap, "Break where others cross", [this, p = m_dwgSel] { dwgToggleGaps(p); }, true, "", on);
    }
    if (m_dwgSel.kind != P::None && m_dwgSel.kind != P::Title) {
        addAction(Icon::Settings, "Edit", [this] { m_dwgCard = true; });
        newGroup();
        addAction(Icon::Delete, "Delete", [this] { dwgDelete(); }, true, "Del");
    } else {
        m_dwgSel = {};
        addAction(Icon::BaseView, "Base view", [this] { setDwgTool(kDwgBase); }, !m_build.empty, "V", false, "There is no part yet.");
        addAction(Icon::Dimension, "Dimension", [this] { setDwgTool(kDwgDim); }, !m_build.empty, "D", false, "There is no part yet.");
        addAction(Icon::HoleNote, "Hole note", [this] { setDwgTool(kDwgHoleNote); }, !m_build.empty, "N", false, "There is no part yet.");
        addAction(Icon::Text, "Text", [this] { setDwgTool(kDwgText); }, !m_build.empty, "", false, "There is no part yet.");
        newGroup();
        addAction(Icon::Line, "Line", [this] { setDwgTool(kDwgLine); }, true, "L");
        addAction(Icon::Picture, "Picture...", [this] { dwgAddPicture(); });
        addAction(Icon::SheetSetup, "Sheet settings", [this] { m_dwgCard = m_dwgSheetCard = true; });
        newGroup();
        addAction(Icon::New, "New sheet", [this] { dwgOpenSheet(m_doc.sheetCount()); });
        addAction(Icon::Fit, "Fit", [this] { m_dwgZoom = 0; }, true, "F");
        newGroup();
    }
    openActions(x, y);
}

// ---------------------------------------------------------------------------
// Pictures of the sheets
// ---------------------------------------------------------------------------
void App::dwgForgetThumbs() {
    for (Texture2D& t : m_dwgThumbs) if (t.id) UnloadTexture(t);
    m_dwgThumbs.clear();
}

void App::dwgUpdateThumbs() {
    if ((int)m_dwgThumbs.size() != m_doc.sheetCount()) { dwgForgetThumbs(); m_dwgThumbs.resize(m_doc.sheetCount()); }
    // The open sheet's again a moment after the last click or key
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) || m_undo.size() != m_dwgThumbUndo) m_dwgThumbAt = m_frame + 12;
    m_dwgThumbUndo = m_undo.size();
    int i = -1;
    if (m_frame == m_dwgThumbAt && m_dwgDrag.kind == dwg::Pick::None && m_dwgStep == 0) i = m_doc.sheetAt;
    for (int k = 0; k < (int)m_dwgThumbs.size() && i < 0; k++) if (!m_dwgThumbs[k].id) i = k;  // one per frame
    if (i < 0) return;
    Image img{};
    if (i == m_doc.sheetAt) img = sheetPicture(dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle()), 260);
    else img = sheetPicture(dwg::workOut(m_doc, i, dwgBuild(m_doc.sheet(i)), m_hiddenBodies, drawingFileTitle(), m_doc.sheet(i).exploded == m_dwgExploded && m_doc.sheet(i).threads == m_doc.drawing.threads ? &m_dwgModel : nullptr)->scene, 260);
    if (!img.data) return;
    if (m_dwgThumbs[i].id) UnloadTexture(m_dwgThumbs[i]);
    m_dwgThumbs[i] = LoadTextureFromImage(img);
    SetTextureFilter(m_dwgThumbs[i], TEXTURE_FILTER_BILINEAR);
    UnloadImage(img);
}

void App::drawDrawingSheet() {
    using P = dwg::Pick;
    Rectangle area = drawingArea();
    DrawRectangleRec(area, col::bgBottom);
    if (m_dwgZoom <= 0) return;
    if (m_dwgBuild != m_buildCount || m_dwgExploded != m_doc.drawing.exploded || m_dwgSheet != m_doc.sheetAt || m_dwgProjection != m_doc.drawing.projection ||
        dwgExtrasChanged(m_dwgExtra, m_doc.drawing.views)) updateDrawingViews();
    const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle());
    const dwg::Layout& l = sc.l;
    BeginScissorMode((int)(area.x * ui::scale()), (int)(area.y * ui::scale()), (int)(area.width * ui::scale()), (int)(area.height * ui::scale()));
    ScreenPainter sp;
    sp.zoom = m_dwgZoom;
    sp.origin = m_dwgOrigin;
    sp.pictures = &m_dwgPictures;
    // the paper, with a shadow
    Rectangle paper = {m_dwgOrigin.x, m_dwgOrigin.y, l.paper.x * m_dwgZoom, l.paper.y * m_dwgZoom};
    DrawRectangleRec({paper.x + 4, paper.y + 4, paper.width, paper.height}, Color{0, 0, 0, 90});
    DrawRectangleRec(paper, Color{252, 252, 250, 255});
    DrawRectangleLinesEx(paper, 1, col::border);

    dwg::Highlight hl;
    hl.select = col::accent;
    hl.selected = m_dwgSel;
    hl.hover = m_dwgHover;
    hl.marksLoose = m_screenshot.empty();
    const Color hc = hl.hot;
    if (m_build.empty) {
        text("No part yet: make one in the DESIGN workspace.", paper.x + 30, paper.y + 30, 18, Color{90, 90, 90, 255});
    }
    dwg::paintSheet(sp, sc, hl);
    for (auto it = m_dwgPictures.begin(); it != m_dwgPictures.end();) {  // pictures of views that changed since
        if (sp.used.count(it->first)) { ++it; continue; }
        m_dwgOldPictures.push_back(it->second);
        it = m_dwgPictures.erase(it);
    }

    // a box around the view under the mouse and the picked view
    auto viewBox = [&](int v, Color c, bool named) {
        if (!l.has(v)) return;
        Rectangle b = l.box[v];
        Vector2 p0 = sp.S({b.x - 3, b.y - 3}), p1 = sp.S({b.x + b.width + 3, b.y + b.height + 3});
        const float w = p1.x - p0.x, h = p1.y - p0.y;
        for (float t = 0; t < 1; t += 1 / std::max(1.0f, w / 8)) for (float y : {p0.y, p1.y}) DrawLineEx({p0.x + t * w, y}, {std::min(p0.x + t * w + 5, p1.x), y}, 1, c);
        for (float t = 0; t < 1; t += 1 / std::max(1.0f, h / 8)) for (float x : {p0.x, p1.x}) DrawLineEx({x, p0.y + t * h}, {x, std::min(p0.y + t * h + 5, p1.y)}, 1, c);
        const int extra = v - dwg::FirstExtra;  // sections and details have their own name above them
        const bool below = extra >= 0 && extra < (int)m_doc.drawing.views.size() && m_doc.drawing.views[extra].kind < 2;
        if (named) text(dwg::slotName(m_doc.drawing, v), p0.x + 3, below ? p1.y + 4 : p0.y - 18, 14, col::accent);
    };
    if (m_dwgHover.kind == P::View && m_dwgDrag.kind == P::None && m_screenshot.empty()) viewBox(m_dwgHover.index, col::accent, true);
    if (m_dwgSel.kind == P::View) viewBox(m_dwgSel.index, col::accent, false);

    auto label = [&](const std::string& s) {  // beside the mouse
        const Vector2 m = GetMousePosition();
        const float w = textWidth(s, 14) + 12;
        DrawRectangleRec({m.x + 14, m.y + 12, w, 22}, col::panel);
        DrawRectangleLinesEx({m.x + 14, m.y + 12, w, 22}, 1, col::border);
        text(s, m.x + 20, m.y + 15, 14, col::text);
    };
    auto snapBox = [&](Vector2 at) { const Vector2 p = sp.S(at); DrawRectangleLinesEx({p.x - 5, p.y - 5, 10, 10}, 2, hc); };
    if (m_dwgStep == 0 && m_screenshot.empty())
        for (Vector2 at : dwgHandles(l)) {
            const Vector2 p = sp.S(at);
            DrawRectangleRec({p.x - 4, p.y - 4, 8, 8}, Color{252, 252, 250, 255});
            DrawRectangleLinesEx({p.x - 4, p.y - 4, 8, 8}, 1.5f, col::accent);
        }
    if (dwgDraws()) {
        DrawingShape s = m_dwgDraw;
        const int v = m_dwgSnapView;
        const Vector2 at = v >= 0 && l.has(v) ? l.toSheet(v, m_dwgSnap) : m_dwgSnap;
        const bool over = CheckCollisionPointRec(GetMousePosition(), area) && !CheckCollisionPointRec(GetMousePosition(), dwgTreeRect());
        if (m_dwgStep == 1) {
            s.pts.push_back(m_dwgSnap);
            for (const auto& c : dwg::shapeLines(s, l)) sp.polyline(c, 0.5f, 0, hc);
            const Vector2 a = s.pts[s.kind == 0 ? s.pts.size() - 2 : 0], b = m_dwgSnap;
            auto len = [&](float mm) { return dwg::lengthText(mm, l.units, false); };
            std::string size;
            if (s.kind == 0 || (s.kind == 3 && s.pts.size() == 2)) size = len(Vector2Distance(a, b)) + "   " + dwg::fmtMm(std::atan2(s.view < 0 ? a.y - b.y : b.y - a.y, b.x - a.x) * RAD2DEG) + "\xC2\xB0";
            if (s.kind == 1) size = len(std::fabs(a.x - b.x)) + " x " + len(std::fabs(a.y - b.y));
            if (s.kind == 2) size = "\xC3\x98" + len(Vector2Distance(a, b) * 2);
            if (s.kind == 3 && s.pts.size() == 3) {
                Vector2 c;
                float r, from, to;
                if (dwg::arcThrough(s.pts[0], s.pts[1], s.pts[2], c, r, from, to)) size = "R" + len(r);
            }
            if (over && !size.empty()) label(size);
        }
        if (over && m_dwgSnapOk) snapBox(at);
        else if (over) DrawCircleV(sp.S(at), 3, hc);
    } else if (m_dwgTool == kDwgBreak) {
        if (m_dwgStep == 1 && l.has(m_dwgDimView)) {  // what would go
            const Rectangle b = l.box[m_dwgDimView];
            const Vector2 d = Vector2Subtract(m_dwgSnap, m_dwgP1), p = l.toSheet(m_dwgDimView, m_dwgP1), q = l.toSheet(m_dwgDimView, m_dwgSnap);
            const bool level = std::fabs(d.y) > std::fabs(d.x);
            const Vector2 s = sp.S(level ? Vector2{b.x - 3, std::min(p.y, q.y)} : Vector2{std::min(p.x, q.x), b.y - 3}),
                          e = sp.S(level ? Vector2{b.x + b.width + 3, std::max(p.y, q.y)} : Vector2{std::max(p.x, q.x), b.y + b.height + 3});
            DrawRectangleRec({s.x, s.y, e.x - s.x, e.y - s.y}, Fade(hc, 0.18f));
            if (level) { DrawLineEx(s, {e.x, s.y}, 2, hc); DrawLineEx({s.x, e.y}, e, 2, hc); }
            else { DrawLineEx(s, {s.x, e.y}, 2, hc); DrawLineEx({e.x, s.y}, e, 2, hc); }
            label("leaves out " + dwg::lengthText(std::fabs(level ? d.y : d.x), l.units, false));
        }
    } else
    // tools: snap marker, first point, what is being placed
    if (m_dwgTool != kDwgSelect && m_dwgTool != kDwgGap && (m_dwgStep < 2 || m_dwgEdgeOk)) {
        const bool from = m_dwgStep == 1 && l.has(m_dwgDimView);
        auto edge = [&](const DwgEdge& e, int v, Color c) {
            for (const auto& s : l.trim(v, {e.first, e.second})) for (size_t i = 0; i + 1 < s.size(); i++) DrawLineEx(sp.S(s[i]), sp.S(s[i + 1]), 3, c);
        };
        if (from && m_dwgTool != kDwgProjected) {
            Vector2 first = sp.S(l.toSheet(m_dwgDimView, m_dwgP1)), now = sp.S(l.toSheet(m_dwgDimView, m_dwgSnap));
            if (m_dwgTool == kDwgSection) DrawLineEx(first, now, 2, hc);
            if (m_dwgTool == kDwgDetail) DrawRing(first, Vector2Distance(first, now) - 1, Vector2Distance(first, now) + 1, 0, 360, 64, hc);
            if (m_dwgHasEdge) edge(m_dwgEdge1, m_dwgDimView, col::accent);
            else DrawCircleV(first, 4, col::accent);
        }
        if (m_dwgTool == kDwgProjected && from) viewBox(m_dwgDimView, col::accent, false);
        if (m_dwgSnapOk && l.has(m_dwgSnapView)) {
            snapBox(l.toSheet(m_dwgSnapView, m_dwgSnap));
        } else if (m_dwgCircleOk && l.has(m_dwgSnapView)) {
            Vector2 c = sp.S(l.toSheet(m_dwgSnapView, m_dwgCircle.c));
            float r = m_dwgCircle.r * l.viewScale(m_dwgSnapView) * m_dwgZoom;
            DrawRing(c, r - 1.5f, r + 1.5f, 0, 360, 64, hc);
        } else if (m_dwgArcOk && l.has(m_dwgSnapView)) {
            Vector2 c = sp.S(l.toSheet(m_dwgSnapView, m_dwgArc.c));
            float r = m_dwgArc.r * l.viewScale(m_dwgSnapView) * m_dwgZoom;
            DrawRing(c, r - 1.5f, r + 1.5f, -m_dwgArc.a1 * RAD2DEG, -m_dwgArc.a0 * RAD2DEG, 32, hc);
        } else if (m_dwgBeside >= 0 && l.has(m_dwgSnapView)) {  // a hole from the side: its two walls
            const dwg::ViewGeom& g = m_dwgModel.views[m_dwgSnapView];
            const dwg::Bore& b = g.mesh->bores[m_dwgBeside];
            const Vector2 way = {Vector3DotProduct(b.dir, g.axes.u), Vector3DotProduct(b.dir, g.axes.v)}, out = {-way.y * b.r, way.x * b.r}, end = Vector2Add(m_dwgSnap, Vector2Scale(way, b.depth));
            for (float side : {-1.0f, 1.0f}) edge({Vector2Add(m_dwgSnap, Vector2Scale(out, side)), Vector2Add(end, Vector2Scale(out, side))}, m_dwgSnapView, hc);
        } else if (m_dwgEdgeOk && l.has(m_dwgSnapView)) {
            edge(m_dwgEdge, m_dwgSnapView, hc);
        }
        if (m_dwgHoverBody)
            for (const dwg::PartItem& it : sc.items)
                if (std::find(it.bodies.begin(), it.bodies.end(), m_dwgHoverBody) != it.bodies.end()) {
                    label(std::to_string(it.number) + "  " + it.name);
                }
    }
    if (dwgMeasures() && m_dwgStep == 2 && l.has(m_dwgPending.view)) {
        DrawingDim now = m_dwgPending;
        markRound(now, m_dwgModel);
        if (now.hole == 1 && dwg::describeHole(now, m_dwgModel.views[now.view], l.units))
            if (const int n = dwg::sameHoles(m_dwgModel.views[now.view], dwg::boreOf(now, m_dwgModel.views[now.view])); n > 1) now.prefix = std::to_string(n) + "\xC3\x97 ";
        dwg::DimShape s = dwg::dimShape(now, l, [&](const std::string& t, float h) { return sp.textWidth(t, h); });
        for (const auto& [a, b] : s.lines) sp.polyline({a, b}, 0.25f, 0, hc);
        for (const auto& c : s.curves) sp.polyline(c, 0.25f, 0, hc);
        for (const auto& ar : s.arrows) sp.fill(ar, hc);
        for (const dwg::SheetText& t : s.texts) dwg::writeText(sp, t.s, t.at, t.h, t.angle, t.align, hc);
    }
    EndScissorMode();
    // zoom read-out
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s  %s  |  zoom %d%%", dwg::paperName(m_doc.drawing.paper), dwg::scaleText(l.scale).c_str(),
                  (int)std::round(m_dwgZoom / (96 / 25.4f) * 100));
    DrawRectangleRec({area.x + area.width - textWidth(buf, 13) - 20, area.y + area.height - 26, textWidth(buf, 13) + 12.0f, 20}, col::panel);  // the paper may lie under it
    text(buf, area.x + area.width - textWidth(buf, 13) - 14, area.y + area.height - 22, 13, col::subtle);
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
    Rectangle r = {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24};
    std::string tmp = value;
    bool changed = textField(id, r, tmp);
    m_dwgTexts.push_back({id, tmp});
    if (tmp.empty() && m_focusField != id && !ghost.empty()) text(ghost, r.x + 6, r.y + 4, 13, col::faint);
    m_panelY += kRowH;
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
        text(v, m_panelX + m_panelW - kFieldW, m_panelY + 5, 14, col::text, Weight::Bold);
        m_panelY += kRowH;
    };
    auto number = [&](int id, const char* label, float& value) {
        text(label, m_panelX, m_panelY + 5, 13, col::subtle);
        float tmp = value;
        m_fieldTarget = nullptr;
        bool changed = numberField(id, {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24}, tmp);
        m_hasPendingExpr = false;
        m_panelY += kRowH;
        if (changed && tmp != value) {
            if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
            m_dirty = true;
            value = tmp;
        }
    };
    // a length, in the unit of the sheet
    const float per = sc.l.units.per();
    const std::string unitName = per > 1 ? " (in)" : " (mm)";
    auto length = [&](int id, const std::string& label, float& mm) {
        float v = mm / per;
        if (m_focusField != id) v = std::round(v * 1e4f) / 1e4f;
        const float was = v;
        number(id, (label + unitName).c_str(), v);
        if (v != was) mm = v * per;
        return v != was;
    };
    auto pickOne = [&](const char* label, const std::vector<std::string>& names, int now) {
        int v = panelDrop(label, names, now);
        if (v != now) { beginChange(); m_dirty = true; }
        return v;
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
        shows("Shows", dwg::dimText(*shown, sc.l.units));
        if (m_dwgSel.kind == P::Dim && sc.loose[sc.autoCount + i])
            panelText("What this measured is not on the part any more, so the number may be wrong. Delete it and place a new one.", col::error);
        // An automatic one keeps following the part; what you set here is kept beside it once something changes.
        DrawingDim d = *shown;
        if (m_dwgSel.kind == P::Dim) d.prefix = sh.dims[i].prefix;
        else {
            d.prefix.clear();
            for (const DrawingDim& e : sh.autoEdits) if (e.key == d.key) d.prefix = e.prefix;
        }
        const DrawingDim was = d;
        dwgText(865, "Before (2x, R)", d.prefix, shown->prefix);
        dwgText(866, "After it", d.suffix);
        dwgText(1801, "Text under it", d.note);
        const dwg::ViewGeom& geom = m_dwgModel.views[d.view];
        const int bore = dwg::boreOf(d, geom);
        const bool round = d.kind < 3 && (dwg::endsWith(shown->prefix, "\xC3\x98") || !shown->holeSize.empty());  // the size of a shaft from the side
        const bool inside = bore < 0 ? !round : geom.mesh->bores[bore].inside;
        if (bore >= 0 && inside && d.kind == 3) {
            const int says = shown->holeDia > 0;
            if (const int v = pickOne("Says", {"The diameter only", "All about the hole"}, says); v != says) d.hole = v;
        }
        std::vector<std::string> ways = {"None", "\xC2\xB1 the same", "+ / -", "Limits"};
        if (d.kind != 5 && d.kind != 4) for (const char* w : {"Fit (H7)", "Fit with + / -", "Fit with limits"}) ways.push_back(w);
        if (const int v = pickOne("Tolerance", ways, d.tol); v != d.tol) {
            d.tol = v;
            if (v >= 4 && d.fit.empty()) {
                if (fits::known(d.suffix.substr(d.suffix.find_first_not_of(' ') == std::string::npos ? 0 : d.suffix.find_first_not_of(' ')))) {  // typed after the number, the way it was done before
                    d.fit = d.suffix.substr(d.suffix.find_first_not_of(' '));
                    d.suffix.clear();
                } else d.fit = shown->holeSize.empty() ? inside ? "H7" : "h6" : inside ? "6H" : "6g";
            }
        }
        if (d.tol >= 4) {
            dwgText(10201, "Fit", d.fit);
            float lo = 0, up = 0;
            const float size = d.kind == 3 || d.kind == 8 ? (shown->holeDia > 0 ? shown->holeDia : d.b.x * 2) : d.kind == 0 || d.kind == 6 ? std::fabs(d.b.x - d.a.x) : d.kind == 1 || d.kind == 7 ? std::fabs(d.b.y - d.a.y) : Vector2Distance(d.a, d.b);
            const bool thread = !shown->holeSize.empty();
            std::string hole, shaft;
            auto gives = [&](const std::string& cls) {
                auto one = [](float v) { char buf[16]; std::snprintf(buf, sizeof buf, "%+.3f", v); return std::fabs(v) < 5e-5f ? std::string("0") : std::string(buf); };
                shows(cls.c_str(), one(up) + " / " + one(lo));
            };
            if (thread) panelText("On a thread this is its own class, like 6H in a hole and 6g on a screw.", col::subtle);
            else if (fits::pair(d.fit, hole, shaft)) {
                if (fits::limits(hole, size, lo, up)) gives(hole + " gives");
                if (fits::limits(shaft, size, lo, up)) gives(shaft + " gives");
                if (d.tol > 4) panelText("Two parts have no limits together, so only the classes are written.", col::subtle);
            } else if (fits::limits(d.fit, size, lo, up)) gives("Gives (mm)");
            else panelText(fits::known(d.fit) ? "There is no such class for this size." : "Not a class like H7, g6 or H7/g6.", col::tooltipWarn);
            if (!thread) {
                std::vector<std::string> names = {"Choose..."}, classes = {""};
                auto offer = [&](const std::vector<fits::Common>& list) { for (const fits::Common& c : list) { names.push_back(std::string(c.cls) + "  " + c.what); classes.push_back(c.cls); } };
                if (bore < 0 || inside) offer(fits::kHoles);
                if (bore < 0 || !inside) offer(fits::kShafts);
                if (m_build.bodyIds.size() > 1) offer(fits::kPairs);
                if (const int v = panelDrop("Common ones", names, 0); v > 0) { beginChange(); d.fit = classes[v]; }
            }
        }
        auto tolerance = [&](int id, const char* label, float& v) { if (d.kind == 5) number(id, label, v); else length(id, label, v); };
        if (d.tol == 1) tolerance(1802, "Plus and minus", d.tolUp);
        if (d.tol == 2 || d.tol == 3) { tolerance(1802, "Upper", d.tolUp); tolerance(1803, "Lower", d.tolLo); }
        d.gaps = pickOne("Crossed by others", {"Whole", "Broken"}, d.gaps) == 1;
        if (d.fit != was.fit || d.hole != was.hole || d.prefix != was.prefix || d.suffix != was.suffix || d.note != was.note || d.tol != was.tol || d.tolUp != was.tolUp || d.tolLo != was.tolLo || d.gaps != was.gaps) {
            DrawingDim& e = *dwgSelectedDim();
            e.prefix = d.prefix;
            e.suffix = d.suffix;
            e.note = d.note;
            e.fit = d.fit;
            e.hole = d.hole;
            e.tol = d.tol;
            e.tolUp = d.tolUp;
            e.tolLo = d.tolLo;
            e.gaps = d.gaps;
            m_dirty = true;
        }
        gone = panelButton(m_dwgSel.kind == P::Dim ? "Delete dimension  (Del)" : "Hide this dimension  (Del)");
        break;
    }
    case P::View: case P::Cut: {
        const bool own = i >= dwg::FirstExtra;
        if (own && i - dwg::FirstExtra >= (int)sh.views.size()) { m_dwgSel = {}; return; }
        DrawingView none;
        DrawingView& v = own ? sh.views[i - dwg::FirstExtra] : none;
        section(own ? v.kind == 0 ? "SECTION VIEW" : v.kind == 1 ? "DETAIL VIEW" : v.kind == 2 ? "BASE VIEW" : "PROJECTED VIEW" : i == dwg::Iso ? "ISOMETRIC VIEW" : i == dwg::Front ? "FRONT VIEW" : i == dwg::Top ? "TOP VIEW" : "SIDE VIEW");
        const bool placing = m_dwgStep == 2;  // it is one change with putting it there
        auto change = [&] { if (!placing) beginChange(); m_dirty = true; };
        if (own && v.kind < 2) dwgText(1804, "Letter", v.letter);
        if (own && v.kind == 2) {
            std::vector<std::string> names(dwg::kOrientNames, dwg::kOrientNames + 10);
            std::vector<int> sheets;
            for (const Feature& f : m_doc.features) if (f.type == FeatureType::SheetMetal && !f.suppressed) sheets.push_back(f.id);
            int now = v.orient;
            for (size_t k = 0; k < sheets.size(); k++) {
                if (sheets[k] == v.sheet) now = 10 + (int)k;
                names.push_back(sheets.size() > 1 ? "Flat pattern, " + m_doc.find(sheets[k])->name : std::string("Flat pattern"));
            }
            int to = panelDrop("Looks at", names, now);
            if (to != now) { change(); v.sheet = to >= 10 ? sheets[to - 10] : 0; v.orient = to >= 10 ? 0 : to; }
        }
        {
            int& style = own ? v.style : sh.style[i];
            std::vector<std::string> names = {std::string(own && v.kind == 1 ? "Like its view" : "Like the sheet")};
            for (const char* n : dwg::kStyleNames) names.push_back(n);
            int to = panelDrop("Style", names, style + 1) - 1;
            if (to != style) { change(); style = to; }
        }
        if (own) {
            text("Scale", m_panelX, m_panelY + 5, 13, col::subtle);
            float k = sc.l.viewScale(i), bx = m_panelX + m_panelW - kFieldW;
            static const float steps[] = {100, 50, 20, 10, 5, 2, 1, 0.5f, 0.2f, 0.1f, 0.05f, 0.02f, 0.01f};
            int at = 0, last = (int)(sizeof steps / sizeof steps[0]) - 1;
            while (at < last && steps[at] > k * 1.001f) at++;
            if (button({bx, m_panelY, 26, 24}, "-", false, at < last)) { change(); v.scale = steps[at + 1]; }
            textCentered(dwg::scaleText(k), {bx + 27, m_panelY, 46, 24}, 14, col::text, Weight::Bold);
            if (button({bx + 74, m_panelY, 26, 24}, "+", false, at > 0)) { change(); v.scale = steps[at - 1]; }
            if (button({bx + 104, m_panelY, 46, 24}, "Auto", v.scale <= 0)) { change(); v.scale = 0; }
            m_panelY += kRowH;
        }
        if (own && v.kind == 1) {
            float d = v.b.x * 2;
            length(1805, "Circle size", d);
            if (d > 0.01f) v.b.x = d / 2;
        }
        if (own && v.kind == 0 && panelButton("Look the other way")) { beginChange(); v.flip = !v.flip; m_dirty = true; }
        if (own && v.kind != 1 && panelButton("Turn a quarter  (R)")) dwgTurn();
        panelText(placing ? "Click on the sheet to place it." : !own ? "Drag it to move it. The dimensions come along."
                  : v.kind == 0 ? "Drag the line with the arrows to cut somewhere else." : v.kind == 1 ? "Drag the small circle to show another place." : "Drag it to move it.", col::subtle);
        if (!placing) gone = panelButton(own ? "Delete view  (Del)" : "Take off the sheet  (Del)");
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
        {
            static const char* const ready[] = {"Break sharp edges 0.2-0.5 mm", "All undimensioned fillets R1", "Remove burrs", "Do not scale the drawing", "Deburr and degrease before painting", "Anodised, natural", "Powder coated, black", "Hardened 58-62 HRC", "3D printed: 0.2 mm layers, 20 % infill", "Tighten to 10 Nm"};
            std::vector<std::string> names = {"Choose..."};
            for (const char* r : ready) names.push_back(r);
            if (const int v = panelDrop("Ready-made", names, 0); v > 0) {
                beginChange();
                std::string& t = sh.notes[i].text;
                t = t.empty() || t == "Note" ? ready[v - 1] : t + "|" + ready[v - 1];
                m_focusField = -1;
                m_dirty = true;
            }
        }
        if (sh.notes[i].view >= 0) sh.notes[i].gaps = pickOne("Crossed by others", {"Whole", "Broken"}, sh.notes[i].gaps) == 1;
        gone = panelButton("Delete note  (Del)");
        break;
    case P::Mark: {
        static const char* const names[4] = {"CENTRE LINE", "CENTRE MARK", "CENTRE MARK PATTERN", "EDGE EXTENSION"};
        if (i >= (int)sh.marks.size()) { m_dwgSel = {}; return; }
        section(names[sh.marks[i].kind]);
        if (sh.marks[i].kind == 2) shows("Ring", "\xC3\x98" + dwg::lengthText(sh.marks[i].b.x * 2, sc.l.units));
        if (sh.marks[i].kind == 3) panelText("Dimensions can start from the corner where the lines meet.", col::subtle);
        gone = panelButton("Delete  (Del)");
        break;
    }
    case P::Symbol: {
        if (i >= (int)sh.symbols.size()) { m_dwgSel = {}; return; }
        DrawingSymbol& y = sh.symbols[i];
        if (y.kind == 0) {
            section("SURFACE TEXTURE");
            y.type = pickOne("Made by", {"Any way", "Machining", "Left as it is"}, y.type);
            dwgText(1811, "Roughness", y.text, "Ra 3.2");
            y.around = pickOne("Counts for", {"This face", "All round"}, y.around) == 1;
        } else if (y.kind == 1) {
            section("FEATURE CONTROL FRAME");
            y.type = pickOne("Kind", std::vector<std::string>(dwg::kGeoNames, dwg::kGeoNames + 14), std::clamp(y.type, 0, 13));
            dwgText(1812, ("Tolerance" + unitName).c_str(), y.text, "0.1");
            y.dia = pickOne("Zone", {"Flat", "Round (\xC3\x98)"}, y.dia) == 1;
            y.material = pickOne("Condition", {"None", "Most material (M)", "Least material (L)"}, y.material);
            dwgText(1813, "Datums (A B C)", y.datums);
            y.around = pickOne("Counts for", {"This one", "All round"}, y.around) == 1;
            const bool had = y.two;
            y.two = pickOne("Second line", {"None", "Under it"}, y.two) == 1;
            if (y.two && !had && y.text2.empty()) { y.type2 = y.type; y.text2 = "0.05"; }
            if (y.two) {
                y.type2 = pickOne("Kind ", std::vector<std::string>(dwg::kGeoNames, dwg::kGeoNames + 14), std::clamp(y.type2, 0, 13));
                dwgText(10202, ("Tolerance" + unitName).c_str(), y.text2, "0.05");
                y.dia2 = pickOne("Zone ", {"Flat", "Round (\xC3\x98)"}, y.dia2) == 1;
                dwgText(10203, "Datums (A B C)", y.datums2);
            }
        } else if (y.kind == 3) {
            section("WELD");
            y.type = pickOne("Kind", std::vector<std::string>(dwg::kWeldNames, dwg::kWeldNames + 6), std::clamp(y.type, 0, 5));
            y.side = pickOne("Which side", {"By the arrow", "The other side", "Both"}, y.side);
            dwgText(1811, "Size", y.text, "a4");
            if (y.side == 2) dwgText(10202, "Size, other side", y.text2, y.text);
            dwgText(10801, "Length", y.run, "3\xC3\x97" "50 (100)");
            if (y.side == 2) dwgText(10802, "Length, other side", y.run2, y.run);
            y.around = pickOne("Goes", {"Along the joint", "All the way round"}, y.around) == 1;
            y.site = pickOne("Made", {"In the workshop", "Where it is put up"}, y.site) == 1;
            dwgText(10204, "At the end", y.datums, "111, 135");
            panelText("a4 = a throat of 4 mm, z6 = legs of 6 mm. Length 3\xC3\x97" "50 (100) = three pieces of 50 mm with 100 mm between them; empty = the whole joint. The dashed line is for the other side of the joint.", col::subtle);
        } else {
            section("DATUM");
            dwgText(1814, "Letter", y.text);
        }
        gone = panelButton("Delete  (Del)");
        break;
    }
    case P::Break: {
        if (i >= (int)sh.breaks.size()) { m_dwgSel = {}; return; }
        DrawingBreak& b = sh.breaks[i];
        section("BREAK");
        shows("In", dwg::slotName(sh, b.view));
        float &p = b.level ? b.a.y : b.a.x, &q = b.level ? b.b.y : b.b.x;
        float out = std::fabs(q - p);
        if (length(1832, "Leaves out", out) && out > 0.01f) {  // as much more or less at both ends
            const float m = (p + q) / 2, way = q < p ? -0.5f : 0.5f;
            p = m - out * way;
            q = m + out * way;
        }
        if (length(1833, "Gap on the sheet", b.gap)) b.gap = std::clamp(b.gap, 0.5f, 50.0f);
        b.style = pickOne("Break lines", {"Zigzag", "Wavy"}, b.style);
        b.along = pickOne("Views in line", {"Break them too", "Only this one"}, b.along ? 0 : 1) == 0;
        panelText("Dimensions still show the real size. Drag a break line to leave out more or less.", col::subtle);
        gone = panelButton("Remove break  (Del)");
        break;
    }
    case P::Shape: {
        if (i >= (int)sh.shapes.size()) { m_dwgSel = {}; return; }
        DrawingShape& s = sh.shapes[i];
        static const char* const names[4] = {"LINE", "RECTANGLE", "CIRCLE", "ARC"};
        section(names[s.kind]);
        shows("On", s.view < 0 ? "The sheet" : dwg::slotName(sh, s.view));
        Vector2 &a = s.pts[0], &b = s.pts[1];
        if (s.kind == 0 && s.pts.size() == 2) {
            const float up = s.view < 0 ? -1.0f : 1.0f;  // on the sheet y goes down
            float len = Vector2Distance(a, b), turn = std::round(std::atan2((b.y - a.y) * up, b.x - a.x) * RAD2DEG * 100) / 100;
            const float was = turn;
            const bool longer = length(1834, "Length", len);
            number(1835, "Angle", turn);
            if ((longer || turn != was) && len > 0.01f) b = {a.x + len * std::cos(turn * DEG2RAD), a.y + len * std::sin(turn * DEG2RAD) * up};
        }
        if (s.kind == 1) {
            float w = std::fabs(b.x - a.x), h = std::fabs(b.y - a.y);
            if (length(1834, "Width", w) && w > 0.01f) b.x = a.x + (b.x < a.x ? -w : w);
            if (length(1835, "Height", h) && h > 0.01f) b.y = a.y + (b.y < a.y ? -h : h);
        }
        if (s.kind == 2) {
            float d = Vector2Distance(a, b) * 2;
            if (length(1834, "Diameter", d) && d > 0.01f) b = {a.x + d / 2, a.y};
        }
        s.line = pickOne("Line", {"Thick", "Thin", "Dashed", "Centre line"}, s.line);
        if (s.kind == 0 && s.pts.size() > 2) s.closed = pickOne("Ends", {"Open", "Closed"}, s.closed) == 1;
        panelText(s.view < 0 ? "Drag it to move it, or a square to change its shape." : "It belongs to the view: it follows the part, and dimensions can use it.", col::subtle);
        gone = panelButton("Delete  (Del)");
        break;
    }
    case P::Picture: {
        if (i >= (int)sh.pictures.size()) { m_dwgSel = {}; return; }
        DrawingPicture& p = sh.pictures[i];
        section("PICTURE");
        float w = p.width, h = p.width * p.ratio;
        if (length(1836, "Width", w)) p.width = std::clamp(w, 3.0f, 1500.0f);
        if (length(1837, "Height", h)) p.width = std::clamp(h / p.ratio, 3.0f, 1500.0f);
        p.frame = pickOne("Frame", {"None", "Thin line"}, p.frame) == 1;
        panelText("Drag it to move it, a corner to make it bigger. It lies under the views. A DXF only gets its outline.", col::subtle);
        gone = panelButton("Delete picture  (Del)");
        break;
    }
    case P::Holes:
        section("HOLE TABLE");
        shows("View", dwg::slotName(sh, sh.holeView));
        shows("Holes", std::to_string(sc.holes.size()));
        sh.holeGroup = pickOne("Lines", {"One for each hole", "One for each kind"}, sh.holeGroup) == 1;
        panelText(sh.holeGroup ? "Equal holes share a letter and are counted. Drag the table to move it." : "X and Y are measured from the small circle at the lower left of the view. Drag the table to move it.", col::subtle);
        gone = panelButton("Remove hole table  (Del)");
        break;
    case P::Bends:
        section("BEND TABLE");
        shows("View", dwg::slotName(sh, sh.bendView));
        shows("Bends", std::to_string(sc.bendTable.rows));
        panelText("The numbers stand on the bends of the flat pattern. Up = the edge comes towards you. The radius is on the inside. Drag the table to move it.", col::subtle);
        gone = panelButton("Remove bend table  (Del)");
        break;
    case P::Revs: {
        section("REVISION HISTORY");
        const int n = (int)sh.revisions.size(), from = std::max(0, n - 4);  // the newest ones can be changed here
        int away = -1;
        for (int k = from; k < n; k++) {
            DrawingRevision& v = sh.revisions[k];
            const int id = 1816 + (k - from) * 4;
            dwgText(id, "Revision", v.rev);
            dwgText(id + 1, "What changed", v.text);
            dwgText(id + 2, "Date", v.date);
            dwgText(id + 3, "By", v.by);
            if (n > 1 && panelButton(("Remove revision " + v.rev).c_str())) away = k;
            m_panelY += 4;
        }
        if (away >= 0) { beginChange(); sh.revisions.erase(sh.revisions.begin() + away); m_dirty = true; }
        if (panelButton("Add a revision")) { dwgAddRevision(); m_dwgCard = true; return; }
        gone = panelButton("Remove the table  (Del)");
        break;
    }
    default: break;
    }
    if (gone) dwgDelete();
}

// The list on the left: the sheets, and what is on the open one.
void App::drawDwgTree(const dwg::Scene& sc) {
    using P = dwg::Pick;
    DrawingSheet& sh = m_doc.drawing;
    const Rectangle r = dwgTreeRect();
    const Vector2 mouse = GetMousePosition();
    const bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed && !m_menuClickTaken && m_menuOpen < 0;
    DrawRectangleRec({r.x, r.y, r.width, 28}, col::panel);
    DrawRectangleLinesEx({r.x, r.y, r.width, 28}, 1, col::border);
    text("BROWSER", r.x + 11, r.y + 8, 13, col::text, Weight::Bold);
    const float hx = r.x + r.width - 20, hy = r.y + 11;
    if (m_dwgTreeOpen) DrawTriangle({hx, hy}, {hx + 4, hy + 6}, {hx + 8, hy}, col::subtle);
    else DrawTriangle({hx + 1, hy - 2}, {hx + 1, hy + 7}, {hx + 7, hy + 2.5f}, col::subtle);
    if (click && CheckCollisionPointRec(mouse, {r.x, r.y, r.width, 28})) { m_dwgTreeOpen = !m_dwgTreeOpen; m_mouseUsed = true; }
    if (!m_dwgTreeOpen) return;
    const float rowH = 23;
    float y = r.y + 34;
    BeginScissorMode((int)(r.x * ui::scale()), (int)(r.y * ui::scale()), (int)(r.width * ui::scale()), (int)(r.height * ui::scale()));
    // eye: 0 hidden, 1 shown, -1 no eye. Returns 0 nothing, 1 the row was clicked, 2 the eye.
    auto row = [&](int depth, Icon ic, const std::string& label, bool selected, int eye = -1, bool bold = false) {
        const float x = r.x + 6 + depth * 18;
        const std::string name = ui::fit(label, r.x + r.width - x - (eye >= 0 ? 48.0f : 30.0f), 13, bold ? Weight::Bold : Weight::Regular);
        Rectangle chip = {x, y, 30 + (eye >= 0 ? 18.0f : 0.0f) + textWidth(name, 13, bold ? Weight::Bold : Weight::Regular), rowH - 2};
        const bool hover = CheckCollisionPointRec(mouse, chip) && m_menuOpen < 0 && mouse.y < r.y + r.height;
        DrawRectangleRec(chip, selected ? col::accentSoft : hover ? col::hover : col::panel);
        float ix = x + 3;
        const Rectangle er = {ix, y + 2, 17, 17};
        if (eye >= 0) { icon(eye ? Icon::Eye : Icon::EyeOff, er, eye ? col::text : col::faint); ix += 18; }
        icon(ic, {ix, y + 2, 17, 17}, eye == 0 ? col::faint : col::subtle);
        text(name, ix + 21, y + 4, 13, selected ? col::onAccent : eye == 0 ? col::subtle : col::text, bold ? Weight::Bold : Weight::Regular);
        y += rowH;
        if (!hover || !click) return 0;
        m_mouseUsed = true;
        return eye >= 0 && CheckCollisionPointRec(mouse, er) ? 2 : 1;
    };
    auto pick = [&](P what) { setDwgTool(kDwgSelect); m_dwgSel = what; m_dwgCard = true; m_dwgSheetCard = what.kind == P::None; };
    auto breaksOf = [&](int v) {
        for (int k = 0; k < (int)sh.breaks.size(); k++)
            if (sh.breaks[k].view == v && row(2, Icon::BreakView, "Break", m_dwgSel.kind == P::Break && m_dwgSel.index == k)) pick({P::Break, k, ""});
    };
    int open = -1;
    if (row(0, Icon::SheetSetup, "Sheet settings", m_dwgCard && m_dwgSel.kind == P::None)) pick({});
    for (int i = 0; i < m_doc.sheetCount() && open < 0; i++) {
        const bool here = i == m_doc.sheetAt;
        const std::string name = m_doc.sheet(i).name.empty() ? "Sheet" + std::to_string(i + 1) : m_doc.sheet(i).name;
        if (row(0, Icon::Drawing, name, false, -1, here) && !here) { open = i; break; }
        if (!here) continue;
        const std::vector<dwg::ViewGeom>& g = m_dwgModel.views;
        const bool standard = i == 0 || sh.iso || !sh.off[0] || !sh.off[1] || !sh.off[2];
        for (int v = 0; v < (int)g.size(); v++) {
            const DrawingView* own = v >= dwg::FirstExtra && v - dwg::FirstExtra < (int)sh.views.size() ? &sh.views[v - dwg::FirstExtra] : nullptr;
            const bool sel = (m_dwgSel.kind == P::View || m_dwgSel.kind == P::Cut) && m_dwgSel.index == v;
            if (own) {
                const Icon ic = own->kind == 0 ? Icon::Section : own->kind == 1 ? Icon::DetailView : own->kind == 2 ? Icon::BaseView : Icon::ProjectedView;
                if (row(1, ic, dwg::slotName(sh, v), sel)) { pick({P::View, v, ""}); break; }
                breaksOf(v);
                continue;
            }
            const bool on = v == dwg::Iso ? sh.iso : !sh.off[v];
            if (!standard) continue;  // a sheet made up by hand has no use for them
            const int hit = row(1, v == dwg::Iso ? Icon::Body : Icon::BaseView, dwg::slotName(sh, v), sel, on);
            if (hit == 2 || (hit == 1 && !on)) {
                dwgCancel();
                beginChange();
                if (v == dwg::Iso) sh.iso = !sh.iso;
                else sh.off[v] = !sh.off[v];
                m_dirty = true;
                if (sel) m_dwgSel = {};
            } else if (hit) pick({P::View, v, ""});
            breaksOf(v);
        }
        for (int k = 0; k < (int)sh.pictures.size(); k++)
            if (row(1, Icon::Picture, sh.pictures.size() > 1 ? "Picture " + std::to_string(k + 1) : "Picture", m_dwgSel.kind == P::Picture && m_dwgSel.index == k)) pick({P::Picture, k, ""});
        if (sh.partsList && row(1, Icon::PartsList, "Parts list (" + std::to_string(sc.items.size()) + ")", m_dwgSel.kind == P::Table || m_dwgSel.kind == P::Row)) pick({P::Table, 0, ""});
        if (sh.holeView >= 0 && row(1, Icon::HoleTable, "Hole table (" + std::to_string(sc.holes.size()) + ")", m_dwgSel.kind == P::Holes)) pick({P::Holes, 0, ""});
        if (sc.bendTable.rows && row(1, Icon::BendTable, "Bend table (" + std::to_string(sc.bendTable.rows) + ")", m_dwgSel.kind == P::Bends)) pick({P::Bends, 0, ""});
        if (!sh.revisions.empty() && row(1, Icon::Revisions, "Revisions (" + std::to_string(sh.revisions.size()) + ")", m_dwgSel.kind == P::Revs)) pick({P::Revs, 0, ""});
    }
    if (open < 0) m_dwgTreeH = y - r.y + 6;
    EndScissorMode();
    if (open >= 0) dwgOpenSheet(open);
}

// The sheets along the bottom, with + for a new one
void App::drawDwgSheets() {
    const Rectangle bar = dwgBarRect();
    const Vector2 mouse = GetMousePosition();
    DrawRectangleRec(bar, col::panel);
    DrawLine((int)bar.x, (int)bar.y, (int)(bar.x + bar.width), (int)bar.y, col::border);
    const float h = 58, w = 86, step = w + 10;
    const int n = m_doc.sheetCount();
    const float most = std::max(0.0f, (n + 1) * step + 20 - bar.width);
    if (CheckCollisionPointRec(mouse, bar)) m_dwgSheetScroll -= GetMouseWheelMove() * 60;
    m_dwgSheetScroll = std::clamp(m_dwgSheetScroll, 0.0f, most);
    int open = -1;
    for (int i = 0; i <= n; i++) {
        Rectangle t = {bar.x + 12 + i * step - m_dwgSheetScroll, bar.y + 8, w, h};
        const bool over = CheckCollisionPointRec(mouse, {t.x, t.y, w, h + 20}) && m_menuOpen < 0, here = i == m_doc.sheetAt;
        if (i == n) {
            if (over) DrawRectangleRec(t, col::hover);
            DrawRectangleLinesEx(t, 1, over ? col::accent : col::border);
            DrawRectangleRec({t.x + w / 2 - 9, t.y + h / 2 - 1.5f, 18, 3}, over ? col::accent : col::subtle);
            DrawRectangleRec({t.x + w / 2 - 1.5f, t.y + h / 2 - 9, 3, 18}, over ? col::accent : col::subtle);
            if (over) setTip(1855, t, "New sheet\nA blank one with the same paper and title block.\nAll the sheets become pages of the same PDF.", nullptr);
        } else {
            if (i < (int)m_dwgThumbs.size() && m_dwgThumbs[i].id) {
                const Texture2D& p = m_dwgThumbs[i];
                const float k = std::min(w / p.width, h / p.height), pw = p.width * k, ph = p.height * k;
                Rectangle at = {t.x + (w - pw) / 2, t.y + (h - ph) / 2, pw, ph};
                DrawTexturePro(p, {0, 0, (float)p.width, (float)p.height}, at, {0, 0}, 0, WHITE);
                DrawRectangleLinesEx({at.x - 1, at.y - 1, pw + 2, ph + 2}, here ? 2 : 1, here ? col::accent : over ? col::text : col::border);
            }
            const std::string name = m_doc.sheet(i).name.empty() ? "Sheet" + std::to_string(i + 1) : m_doc.sheet(i).name;
            textCentered(ui::fit(name, w, 12), {t.x, t.y + h + 3, w, 14}, 12, here ? col::accent : col::text);
        }
        if (over && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed && !m_menuClickTaken) { m_mouseUsed = true; if (!here) open = i; }
        if (over && i < n && IsMouseButtonReleased(MOUSE_BUTTON_RIGHT)) {
            clearActions();
            addAction(Icon::SheetSetup, "Sheet settings", [this, i] { if (i != m_doc.sheetAt) dwgOpenSheet(i); setDwgTool(kDwgSelect); m_dwgSel = {}; m_dwgCard = m_dwgSheetCard = true; });
            addAction(Icon::Delete, "Delete sheet", [this, i] {
                if (i >= m_doc.sheetCount()) return;
                dwgCancel();
                beginChange();
                m_doc.removeSheet(i);
                m_dirty = true;
                m_dwgSel = {};
                m_dwgZoom = 0;
                dwgForgetThumbs();
                updateDrawingViews();
            }, n > 1, "", false, "A drawing has at least one sheet.");
            openActions(mouse.x, mouse.y);
        }
    }
    if (open >= 0) dwgOpenSheet(open);
}

// The tree, the sheets, and the card with settings on the right: of what is picked, else of the sheet.
void App::drawDrawingPanel() {
    const dwg::Scene sc = dwg::makeScene(m_doc, m_dwgModel, drawingFileTitle());
    const bool placingBase = m_dwgTool == kDwgBase && m_dwgStep == 2;
    if (placingBase) m_dwgCard = true;
    if (m_dwgSel.kind != dwg::Pick::None) m_dwgSheetCard = false;
    else if (!m_dwgSheetCard) m_dwgCard = false;  // what it was about is gone
    if (m_dwgCard && (m_dwgStep == 0 || placingBase)) {
        const Rectangle r = dwgCardRect();
        const bool picked = m_dwgSel.kind != dwg::Pick::None;
        DrawRectangleRec(r, col::panel);
        DrawRectangleLinesEx(r, 1, col::border);
        titleBar({r.x + 1, r.y + 1, r.width - 2, 24}, picked ? "EDIT" : "SHEET SETTINGS");
        const Rectangle shut = {r.x + r.width - 24, r.y + 3, 20, 20};
        const bool onShut = CheckCollisionPointRec(GetMousePosition(), shut);
        if (onShut) DrawRectangleRec(shut, col::hover);
        for (float s : {-1.0f, 1.0f}) DrawLineEx({shut.x + 10 - 4 * s, shut.y + 6}, {shut.x + 10 + 4 * s, shut.y + 14}, 1.5f, onShut ? col::text : col::subtle);
        m_panelX = r.x + 12;
        m_panelW = r.width - 24;
        m_panelY = r.y + 34;
        const Rectangle in = {r.x + 1, r.y + 26, r.width - 7, r.height - 28};
        const float over = std::max(0.0f, m_dwgCardH - r.height);  // what does not fit
        if (over > 0 && CheckCollisionPointRec(GetMousePosition(), in) && m_menuOpen < 0) m_dwgCardScroll -= GetMouseWheelMove() * 44;
        m_dwgCardScroll = std::clamp(m_dwgCardScroll, 0.0f, over);
        m_panelY -= m_dwgCardScroll;
        clipPanel(in);
        m_dwgTexts.clear();
        const int typing = m_focusField;
        if (picked) drawDwgSelection(sc);
        else drawDwgSheetSettings(sc);
        unclipPanel();
        if (IsKeyPressed(KEY_TAB))  // on to the next text, or with Shift the one before
            for (int k = 0, n = (int)m_dwgTexts.size(); k < n; k++)
                if (m_dwgTexts[k].first == typing) {
                    const auto& [id, value] = m_dwgTexts[(k + (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? n - 1 : 1)) % n];
                    dwgFocus(id, value);
                    m_fieldUndoTaken = false;
                    break;
                }
        m_dwgCardH = m_panelY + m_dwgCardScroll - r.y + 8;
        if (over > 0) {
            const float room = in.height, h = room * room / (room + over);
            DrawRectangleRec({r.x + r.width - 5, in.y + (room - h) * m_dwgCardScroll / over, 3, h}, col::faint);
        }
        if (onShut && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_menuClickTaken) {
            m_mouseUsed = true;
            if (placingBase) setDwgTool(kDwgSelect);
            m_dwgCard = false;
            m_dwgSel = {};
        }
        if (CheckCollisionPointRec(GetMousePosition(), r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_mouseUsed = true;
    }
    drawDwgTree(sc);
    drawDwgSheets();
}

// A sheet as a picture `w` pixels wide. Not while a frame is being drawn.
Image App::sheetPicture(const dwg::Scene& sc, int w) {
    const dwg::Layout& l = sc.l;
    int W = w * 2, H = (int)std::lround(W * l.paper.y / l.paper.x);
    RenderTexture2D rt = LoadRenderTexture(W, H);
    if (rt.id == 0) return Image{};
    std::map<uint64_t, Texture2D> pictures;
    BeginTextureMode(rt);
    ClearBackground(Color{252, 252, 250, 255});
    ScreenPainter sp;
    sp.zoom = W / l.paper.x;
    sp.pictures = &pictures;
    dwg::paintSheet(sp, sc);
    EndTextureMode();
    for (auto& [id, t] : pictures) UnloadTexture(t);
    Image img = LoadImageFromTexture(rt.texture);
    UnloadRenderTexture(rt);
    ImageFlipVertical(&img);
    ImageResize(&img, w, H / 2);
    return img;
}

// The open sheet of a design as a picture, for the documentation pages.
Image App::renderDrawing(const Document& doc, const BuildResult& b, const std::string& title, int w) {
    if (doc.drawing.threads || !hasThreads(doc)) return sheetPicture(dwg::workOut(doc, doc.sheetAt, b, {}, title)->scene, w);
    return sheetPicture(dwg::workOut(doc, doc.sheetAt, buildPlainThreads(doc, b), {}, title)->scene, w);
}
