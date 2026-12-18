// SHEET METAL tab: a plate from a sketch, flanges on its edges, bends along sketch lines, unfold
// and the flat pattern as DXF. The geometry is in src/SheetMetal.cpp; this file is the screen side.

#include "App.h"
#include "FileDialog.h"
#include "SheetMetal.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

using namespace ui;

namespace {
std::string num(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", std::round(v * 100) / 100);
    return buf;
}
}  // namespace

// The sheet a new flange or bend goes on: the selected sheet (or the sheet of a selected flange /
// bend), else the last sheet in the timeline.
int App::currentSheet() const {
    if (const Feature* f = m_doc.find(m_selectedFeature)) {
        if (f->type == FeatureType::SheetMetal) return f->id;
        if ((f->type == FeatureType::Flange || f->type == FeatureType::Bend) && m_doc.find(f->sourceId)) return f->sourceId;
    }
    if (const Feature* f = m_doc.find(m_featureId); f && m_mode == Mode::EditFeature) {
        if (f->type == FeatureType::SheetMetal) return f->id;
        if (f->type == FeatureType::Flange || f->type == FeatureType::Bend) return f->sourceId;
    }
    return sheet::lastSheet(m_doc);
}

bool App::editingFlange() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::Flange;
}

void App::startSheet() { startFeature(FeatureType::SheetMetal); }

void App::startBend() {
    if (currentSheet() < 0) { message("Make a sheet first (Sheet: pick a closed sketch shape)"); return; }
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    enterModel();
    m_newFeatureType = FeatureType::Bend;
    m_loftFirstSketch = m_loftFirstShape = -1;
    m_newPipe = false;
    m_mode = Mode::PickProfile;
}

void App::startFlange() {
    int sheetId = currentSheet();
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    if (sheetId < 0) { message("Make a sheet first (Sheet: pick a closed sketch shape)"); return; }
    const Feature* s = m_doc.find(sheetId);
    if (s && s->sheetFlat) {  // flanges are picked on the folded part
        beginChange();
        m_doc.find(sheetId)->sheetFlat = false;
    }
    enterModel();
    beginChange();
    Feature f;
    f.id = m_doc.nextId++;
    f.type = FeatureType::Flange;
    f.name = m_doc.newName(f.type);
    f.sourceId = sheetId;
    f.body = s ? s->body : 1;
    f.edgeOwner = 0;
    f.edgeSeg = -1;  // none yet: click one
    f.distance = 20;
    f.angle = 90;
    addFeature(f);
    rebuild();
    m_mode = Mode::EditFeature;
    m_featureId = f.id;
    m_featureIsNew = true;
    m_selectedFeature = f.id;
    m_fieldUndoTaken = true;
    m_sheetPickBuild = -1;
    focusMainField(f);
}

// Before a sheet or bend is made from the shape clicked: is it the right kind?
bool App::sheetPickOk(int sketchId, int shapeId) {
    const Feature* sk = m_doc.find(sketchId);
    const Shape* sh = nullptr;
    if (sk)
        for (const Shape& s : sk->shapes)
            if (s.id == shapeId) sh = &s;
    if (m_newFeatureType == FeatureType::SheetMetal) {
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (!sk || !regionFor(*sk, shapeId, outer, holes)) { message("Click inside a closed shape: it becomes the plate"); return false; }
        return true;
    }
    if (m_newFeatureType == FeatureType::Bend) {
        if (!sh || shapeClosed(*sh) || sh->type != ShapeType::Polyline || sh->pts.size() < 2) { message("Click a straight line across the plate"); return false; }
        return true;
    }
    return true;
}

void App::setupSheetFeature(Feature& f) {
    if (f.type == FeatureType::SheetMetal) {
        // the same sheet rules as the last sheet, so parts made of one sheet match
        if (const Feature* last = m_doc.find(sheet::lastSheet(m_doc))) {
            f.sheetThickness = last->sheetThickness;
            f.bendRadius = last->bendRadius;
            f.kFactor = last->kFactor;
        }
        f.distance = 0;
        f.angle = 90;
        return;
    }
    if (f.type == FeatureType::Bend) {
        f.sourceId = currentSheet();
        if (const Feature* s = m_doc.find(f.sourceId)) f.body = s->body;
        f.angle = 90;
        f.distance = 0;
    }
}

void App::focusSheetField(const Feature& f) {
    float v = f.type == FeatureType::SheetMetal ? f.sheetThickness : f.type == FeatureType::Flange ? f.distance : f.angle;
    const char* key = f.type == FeatureType::SheetMetal ? "sheetThickness" : f.type == FeatureType::Flange ? "distance" : "angle";
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    m_focusField = 990;
    m_fieldBuf = buf;
    if (auto it = f.exprs.find(key); it != f.exprs.end()) m_fieldBuf = it->second;
    m_fieldFresh = true;
    m_focusFrame = m_frame;
}

std::string App::sheetSummary(const Feature& f) const {
    if (f.type == FeatureType::SheetMetal)
        return std::string("Sheet ") + num(f.sheetThickness) + " mm, bend radius " + num(f.bendRadius) + " mm, K " + num(f.kFactor) + (f.sheetFlat ? ", shown flat" : "");
    const Feature* s = m_doc.find(f.sourceId);
    std::string on = s ? s->name : std::string("?");
    if (f.type == FeatureType::Flange)
        return "Flange on " + on + ", " + num(f.distance) + " mm, " + num(f.angle) + "\xC2\xB0 " + (f.holeFlip ? "down" : "up");
    return "Bend " + on + " " + num(f.angle) + "\xC2\xB0 " + (f.holeFlip ? "down" : "up") + " along a sketch line";
}

void App::toggleUnfold() {
    int id = currentSheet();
    if (id < 0) { message("Make a sheet first"); return; }
    if (m_mode == Mode::EditFeature) finishFeature(true);
    beginChange();
    Feature* s = m_doc.find(id);
    s->sheetFlat = !s->sheetFlat;
    m_dirty = true;
    rebuild();
    message(s->sheetFlat ? s->name + " unfolded: this is the flat pattern" : s->name + " folded again");
}

void App::exportFlatDxf(const std::string& given) {
    int id = currentSheet();
    if (id < 0) { message("Make a sheet first"); return; }
    sheet::Layout L;
    std::string err;
    if (!sheet::layout(m_doc, id, L, err)) { message(err); return; }
    const Feature* s = m_doc.find(id);
    std::string path = given.empty() ? saveFileDialog("DXF drawing", "dxf", (s ? s->name : std::string("sheet")) + "_flat.dxf") : given;
    if (path.empty()) return;
    std::ofstream out(path, std::ios::binary);
    if (!out) { message("Could not write " + path); return; }
    out << sheet::flatDxf(L);
    message("Saved the flat pattern (" + num(L.flatW) + " x " + num(L.flatH) + " mm, " + std::to_string(L.bendLines.size()) + " bend line(s)) as " + path);
}

// Flange being edited: the edges it can go on (the sheet without this flange), where they are on screen.
void App::refreshSheetPick() {
    const Feature* f = m_doc.find(m_featureId);
    if (!f || m_sheetPickBuild == m_buildCount) return;
    m_sheetPickBuild = m_buildCount;
    m_sheetPickEdges.clear();
    sheet::Layout L;
    std::string err;
    Document d = m_doc;
    if (m_rollback >= 0)
        for (size_t i = m_rollback; i < d.features.size(); i++) d.features[i].suppressed = true;
    if (!sheet::layout(d, f->sourceId, L, err, f->id)) return;
    const Feature* s = m_doc.find(f->sourceId);
    if (s && s->sheetFlat) return;
    for (const sheet::Edge& e : L.edges) {
        if (e.used || Vector2Distance(e.a, e.b) < 1e-3f) continue;
        SheetPickEdge pe;
        pe.owner = e.owner;
        pe.seg = e.seg;
        if (sheet::edgeInWorld(L, e, pe.a, pe.b)) m_sheetPickEdges.push_back(pe);
    }
}

void App::sheetHover() {
    refreshSheetPick();
    m_sheetHoverEdge = -1;
    Vector2 mouse = GetMousePosition();
    float best = 10.0f;
    for (size_t k = 0; k < m_sheetPickEdges.size(); k++) {
        Vector2 a = ui::toScreen(m_sheetPickEdges[k].a, m_orbit.camera());
        Vector2 b = ui::toScreen(m_sheetPickEdges[k].b, m_orbit.camera());
        Vector2 ab = Vector2Subtract(b, a);
        float t = Clamp(Vector2DotProduct(Vector2Subtract(mouse, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-6f), 0, 1);
        float d = Vector2Distance(mouse, Vector2Add(a, Vector2Scale(ab, t)));
        if (d < best) { best = d; m_sheetHoverEdge = (int)k; }
    }
}

void App::sheetClick() {
    Feature* f = m_doc.find(m_featureId);
    if (!f || m_sheetHoverEdge < 0 || m_sheetHoverEdge >= (int)m_sheetPickEdges.size()) return;
    f->edgeOwner = m_sheetPickEdges[m_sheetHoverEdge].owner;
    f->edgeSeg = m_sheetPickEdges[m_sheetHoverEdge].seg;
    m_dirty = true;
    rebuild();
    focusMainField(*f);
}

void App::drawSheetEdges3D() {
    if (!editingFlange()) return;
    refreshSheetPick();
    const Feature* f = m_doc.find(m_featureId);
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    for (size_t k = 0; k < m_sheetPickEdges.size(); k++) {
        const SheetPickEdge& e = m_sheetPickEdges[k];
        bool picked = f && e.owner == f->edgeOwner && e.seg == f->edgeSeg;
        bool hover = (int)k == m_sheetHoverEdge;
        float r = pixelSize() * (hover ? 2.5f : picked ? 2.2f : 1.2f);
        Color c = hover ? col::highlight : picked ? Color{40, 140, 255, 255} : Fade(col::highlight, 0.35f);
        DrawCylinderEx(e.a, e.b, r, r, 6, c);
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

void App::drawSheetPickPanel(float x) {
    bool bend = m_newFeatureType == FeatureType::Bend;
    beginPanel(x, kToolbarH, kPanelW, bend ? "Bend" : "Sheet");
    if (bend) {
        panelText("Click a straight sketch line across a flat face of the sheet. The sheet folds along it.", col::text);
        panelText("Tip: sketch on the plate's sketch (or its top face) and draw one line right across.", col::subtle);
    } else {
        panelText("Click a closed sketch shape: it becomes a flat plate of sheet metal (holes in it are kept).", col::text);
        panelText("Then put flanges on its edges or bend it along sketch lines. The sketch is the flat pattern.", col::subtle);
    }
    if (panelButton("Cancel")) enterModel();
}

// The dialog while a sheet, flange or bend is edited. True when it closed (OK or Cancel).
bool App::drawSheetDialog(Feature* f) {
    int idx = m_doc.indexOf(f->id);
    if (f->type == FeatureType::SheetMetal) {
        panelText("Sheet rules: every bend of this sheet uses them.", col::subtle);
        if (panelNumber(990, "Thickness (mm)", f->sheetThickness) && f->sheetThickness < 0.05f) f->sheetThickness = 0.05f;
        if (panelNumber(991, "Bend radius (mm)", f->bendRadius) && f->bendRadius < 0) f->bendRadius = 0;
        if (panelNumber(992, "K-factor", f->kFactor)) f->kFactor = std::clamp(f->kFactor, 0.0f, 1.0f);
        panelText("Bend radius is the inside radius. K-factor says where the neutral layer sits (0.44 suits most steel and aluminium; 0.5 = the middle).", col::subtle);
        int side = f->holeFlip ? 1 : 0;
        if (panelToggle("Plate side", "Above", "Below", side)) { f->holeFlip = side == 1; m_dirty = true; rebuild(); }
        int flat = f->sheetFlat ? 1 : 0;
        if (panelToggle("Show", "Folded", "Flat", flat)) { f->sheetFlat = flat == 1; m_dirty = true; rebuild(); }
        sheet::Layout L;
        std::string err;
        if (sheet::layout(m_doc, f->id, L, err)) {
            std::string t = "Flat pattern " + num(L.flatW) + " x " + num(L.flatH) + " mm, " + std::to_string(L.bendLines.size()) + " bend(s)";
            panelText(t.c_str(), col::subtle);
        }
        if (maxBody(f->id) > 1) panelBody(*f, "Body", f->body, false, true);
    } else if (f->type == FeatureType::Flange) {
        panelText(f->edgeSeg < 0 ? "Click an edge of the sheet (orange lines) for the flange." : "Click another edge to move the flange there.",
                  f->edgeSeg < 0 ? col::text : col::subtle);
        if (panelNumber(990, "Length (mm)", f->distance) && f->distance < 0.1f) f->distance = 0.1f;
        if (panelNumber(991, "Angle (deg)", f->angle)) f->angle = std::clamp(f->angle, 1.0f, 180.0f);
        int dn = f->holeFlip ? 1 : 0;
        if (panelToggle("Direction", "Up", "Down", dn)) { f->holeFlip = dn == 1; m_dirty = true; rebuild(); }
        panelText("Length is the flat part after the bend. The bend uses the sheet's radius and K-factor.", col::subtle);
    } else {
        if (panelNumber(990, "Angle (deg)", f->angle)) f->angle = std::clamp(f->angle, 1.0f, 180.0f);
        int dn = f->holeFlip ? 1 : 0;
        if (panelToggle("Direction", "Up", "Down", dn)) { f->holeFlip = dn == 1; m_dirty = true; rebuild(); }
        if (panelButton("Fold the other side")) { f->symmetric = !f->symmetric; m_dirty = true; rebuild(); }
        panelText("The smaller side folds; the line is the middle of the bend in the flat pattern.", col::subtle);
    }
    if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty() && !(f->type == FeatureType::Flange && f->edgeSeg < 0))
        panelText(m_build.errors[idx].c_str(), col::error);
    m_panelY += 8;
    panelText("Enter = OK, Esc = Cancel", col::subtle);
    if (panelButton("OK")) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}
