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
#include <set>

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
    m_pickSketch = -1;
    m_newPipe = false;
    m_mode = Mode::PickProfile;
}

Document App::docNow() const {
    Document d = m_doc;
    if (m_rollback >= 0)
        for (size_t i = m_rollback; i < d.features.size(); i++) d.features[i].suppressed = true;
    return d;
}

const sheet::Layout* App::sheetNow(int id) {
    if (m_sheetNowId != id || m_sheetNowBuild != m_buildCount) {
        m_sheetNowId = id;
        m_sheetNowBuild = m_buildCount;
        m_sheetNowError.clear();
        if (!flatPattern(docNow(), m_build, id, m_sheetNow, m_sheetNowError, m_sheetNote) && m_sheetNowError.empty()) m_sheetNowError = "There is no flat pattern";
    }
    return m_sheetNowError.empty() ? &m_sheetNow : nullptr;
}

Vector3 App::sheetPosed(int id, Vector3 p, bool direction) const {
    auto at = m_build.sheets.find(id);
    if (at == m_build.sheets.end()) return p;
    const manifold::vec3 q = at->second.pose * manifold::vec4(p.x, p.y, p.z, direction ? 0.0 : 1.0);
    return {(float)q.x, (float)q.y, (float)q.z};
}

bool App::sheetIsFlat(int id) const {
    const Feature* s = m_doc.find(id);
    auto at = m_build.sheets.find(id);
    return s && at != m_build.sheets.end() && at->second.flat && !s->flatView && !s->sheetFlat;
}

void App::foldAgain() {
    for (Feature& f : m_doc.features) f.flatView = false;
}

int App::sheetEdgeAt(const EdgeRef& e) const {
    for (size_t k = 0; k < m_sheetPickEdges.size(); k++) {
        const SheetPickEdge& s = m_sheetPickEdges[k];
        const Vector3 d = Vector3Subtract(s.b, s.a);
        const float l = Vector3Length(d);
        // both ends of what was picked lie along it, on the upper or lower face (it runs through the middle of the sheet)
        bool on = l > 1e-3f;
        for (Vector3 p : {e.a, e.b}) {
            const float at = Vector3DotProduct(Vector3Subtract(p, s.a), d) / fmaxf(l * l, 1e-6f);
            const float off = Vector3Distance(p, Vector3Add(s.a, Vector3Scale(d, at)));
            on = on && at > -0.01f && at < 1.01f && off < m_sheetPickThick * 0.55f + 0.01f;
        }
        if (on) return (int)k;
    }
    return -1;
}

void App::startHem() { startFlange(1); }

// A flange that follows a drawn line, with a bend at every corner of it
void App::startContourFlange() {
    const int sheetId = currentSheet();
    if (sheetId < 0) { message("Make a sheet first (Sheet: pick a sketch shape)"); return; }
    if (sheetIsFlat(sheetId)) { message("The sheet is unfolded here. Add Refold first"); return; }
    if (m_mode == Mode::EditFeature) finishFeature(true);
    const Drawn drawn = takeDrawing(FeatureType::Web);  // (a line that is picked, or the only one in the picked sketch)
    enterModel();
    m_newFeatureType = FeatureType::Flange;
    m_loftFirstSketch = m_loftFirstShape = -1;
    m_pickSketch = drawn.sketch;
    m_newPipe = false;
    if (drawn.shapes.size() == 1) { createFeature(drawn.sketch, drawn.shapes[0]); return; }
    m_mode = Mode::PickProfile;
}

// The edges of its sheet that a line of a sketch begins or ends at, or else the nearest one that stands square to the sketch
void App::edgeAtLine(Feature& f) {
    const Feature* sk = m_doc.find(f.sketchId);
    const Shape* line = nullptr;
    if (sk) for (const Shape& s : sk->shapes) if (s.id == f.shapeId) line = &s;
    sheet::Layout L;
    std::string err;
    if (!line || line->pts.size() < 2 || !sheet::layout(docNow(), f.sourceId, L, err)) return;
    float best = 1e30f;
    for (const sheet::Edge& e : L.edges) {
        Vector3 a, b;
        if (e.used || !sheet::edgeInWorld(L, e, a, b)) continue;
        a = sheetPosed(f.sourceId, a);
        b = sheetPosed(f.sourceId, b);
        const Vector3 ab = Vector3Subtract(b, a);
        const float l = Vector3Length(ab);
        if (l < 1e-3f || std::fabs(Vector3DotProduct(ab, sk->plane.n)) < 0.98f * l) continue;
        for (Vector2 end : {line->pts.front(), line->pts.back()}) {  // (how far along the edge the sketch lies doesn't matter)
            const Vector3 d = Vector3Subtract(sk->plane.to3D(end), a);
            const float along = Vector3DotProduct(d, ab) / l, off = std::sqrt(std::max(0.0f, Vector3DotProduct(d, d) - along * along)) + 0.01f * std::max({0.0f, -along, along - l});
            if (off < best) { best = off; sheet::setSheetEdges(f, {{e.owner, e.seg, 0}}); }
        }
    }
}

// ---------------------------------------------------------------------------
// Convert to sheet metal: a sheet made from a solid (SheetConvert.cpp)
// ---------------------------------------------------------------------------
const Feature* App::convertTool() const {
    const Feature* f = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr;
    return f && f->type == FeatureType::SheetMetal && f->convert ? f : nullptr;
}

void App::startConvert() {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first"); return; }
    EdgeRef face;
    int on = -1;
    for (const PartPick& p : takePicks(false, true)) if (on < 0 && p.flat) { face = faceRef(p); on = p.body; }
    enterModel();
    beginChange();
    foldAgain();
    Feature f;
    f.id = m_doc.nextId++;
    f.type = FeatureType::SheetMetal;
    f.name = m_doc.newName(f.type);
    f.convert = true;
    f.body = on >= 0 ? on : workBody();
    setupSheetFeature(f);
    addFeature(f);
    m_edgeBuild = buildModelBefore(m_doc, f.id, m_buildMemory.get());
    m_pickedOf = m_roundOf = m_chainBuild = nullptr;
    beginEdit(true);
    m_featureId = m_selectedFeature = f.id;
    m_fieldUndoTaken = true;
    m_pickOneFace = false;
    m_hoverFace = -1;
    if (const int tri = on >= 0 ? faceTri(face, on) : -1; tri >= 0) convertFace(*m_doc.find(f.id), tri);
    else rebuild();
    focusMainField(*m_doc.find(f.id));
}

// This face stays where it is. The bends go with the thickness there, unless other numbers were typed.
void App::convertFace(Feature& f, int tri) {
    if (!flatFace(tri)) { message("That face is curved. Click a flat one"); return; }
    const Vector3 at = tri == m_hoverFace ? m_hoverFacePoint : faceCentre(m_edgeBuild, tri);
    if (const int body = bodyOfTri(m_edgeBuild, tri); f.edges.empty() || body != std::max(1, f.body)) { f.edges.resize(1); f.body = body; }
    f.edges[0] = {at, at, m_edgeBuild.tris[tri].normal, {0, 0, 0}, false};
    m_pickOneFace = false;
    const float was = f.sheetThickness;
    m_dirty = true;
    rebuild();
    Feature* now = m_doc.find(m_featureId);
    if (!now || !now->net || was <= 0 || std::fabs(now->sheetThickness - was) < 1e-4f) return;
    const float by = now->sheetThickness / was;
    if (!now->exprs.count("bendRadius")) now->bendRadius *= by;
    for (auto [key, v] : {std::pair{"reliefWidth", &now->reliefWidth}, std::pair{"reliefDepth", &now->reliefDepth}}) if (!now->exprs.count(key)) *v = now->sheetThickness;
    m_dirty = true;
    rebuild();
}

void App::convertHover() {
    const Feature* f = convertTool();
    m_sheetHoverEdge = -1;
    if (!mouseInViewport()) return;
    const bool face = f->edges.empty() || m_pickOneFace;
    if (!face && f->net) {
        const Vector2 mouse = GetMousePosition();
        float best = 10;
        for (size_t k = 0; k < f->net->corners.size(); k++) {
            const auto& c = f->net->corners[k];
            const Vector2 a = ui::toScreen(c.a, m_orbit.camera()), ab = Vector2Subtract(ui::toScreen(c.b, m_orbit.camera()), a);
            const float s = Clamp(Vector2DotProduct(Vector2Subtract(mouse, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-6f), 0, 1);
            if (const float d = Vector2Distance(mouse, Vector2Add(a, Vector2Scale(ab, s))); d < best) { best = d; m_sheetHoverEdge = (int)k; }
        }
    }
    if (!face) return;
    const TriangleHit hit = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly());
    if (hit && flatFace(hit.tri)) { m_hoverFace = hit.tri; m_hoverFacePoint = hit.point; }
}

void App::convertClick() {
    Feature* f = m_doc.find(m_featureId);
    if (m_hoverFace >= 0) { convertFace(*f, m_hoverFace); focusMainField(*m_doc.find(m_featureId)); return; }
    if (!f->net || m_sheetHoverEdge < 0 || m_sheetHoverEdge >= (int)f->net->corners.size()) return;
    const sheet::Net::Corner c = f->net->corners[m_sheetHoverEdge];
    if (!c.bent && !c.ripped) { message("This corner is open already. Rip one of the others and it is bent instead"); return; }
    const Vector3 mid = Vector3Scale(Vector3Add(c.a, c.b), 0.5f), along = Vector3Normalize(Vector3Subtract(c.b, c.a));
    if (c.ripped) {
        for (size_t k = f->edges.size(); k-- > 1;) {
            const EdgeRef& e = f->edges[k];
            const Vector3 d = Vector3Subtract(Vector3Scale(Vector3Add(e.a, e.b), 0.5f), mid);
            const float s = Vector3DotProduct(d, along);
            if (Vector3Distance(d, Vector3Scale(along, s)) < 0.05f && std::fabs(Vector3DotProduct(Vector3Normalize(Vector3Subtract(e.b, e.a)), along)) > 0.999f) f->edges.erase(f->edges.begin() + k);
        }
    } else {
        f->edges.push_back({c.a, c.b, c.n1, c.n2, false});
    }
    m_dirty = true;
    rebuild();
}

void App::drawConvert3D() {
    const Feature* f = convertTool();
    if (!f) return;
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    const int stays = f->edges.empty() ? -1 : wholeFace(faceTri(f->edges[0], std::max(1, f->body))), hot = m_hoverFace < 0 ? -1 : wholeFace(m_hoverFace);
    const Vector3 eye = m_orbit.camera().position;
    for (size_t k = 0; k < m_edgeBuild.tris.size() && k < m_edgeBuild.triFace.size(); k++) {
        const int face = m_edgeBuild.triFace[k];
        const Triangle3& t = m_edgeBuild.tris[k];
        if (face < 0 || (face != stays && face != hot) || Vector3DotProduct(Vector3Subtract(eye, t.a), t.normal) <= 0) continue;
        DrawTriangle3D(t.a, t.b, t.c, face == hot ? Color{col::highlight.r, col::highlight.g, col::highlight.b, 110} : Color{60, 190, 110, 100});
    }
    if (f->net && !m_pickOneFace)
        for (size_t k = 0; k < f->net->corners.size(); k++) {
            const auto& c = f->net->corners[k];
            const bool hover = (int)k == m_sheetHoverEdge;
            const float r = pixelSize() * (hover ? 2.5f : c.ripped ? 2.2f : 1.2f);
            DrawCylinderEx(c.a, c.b, r, r, 6, hover ? col::highlight : c.ripped ? Color{40, 140, 255, 255} : c.bent ? Fade(col::highlight, 0.45f) : Fade(col::subtle, 0.5f));
        }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

void App::drawConvertDialog(Feature* f) {
    if (const int hit = panelPick("Face that stays", !f->edges.empty(), f->edges.empty() || m_pickOneFace, m_build.lostEdges.count(f->id) > 0 && !f->net, "1 face"); hit == 1) m_pickOneFace = !f->edges.empty();
    else if (hit == 2) { f->edges.clear(); m_pickOneFace = false; m_dirty = true; rebuild(); }
    if (f->edges.empty()) { panelText("Click a flat face of a solid that is as thick all over.", col::text); return; }
    const size_t rips = f->edges.size() - 1;
    const std::string shown = std::to_string(rips) + " selected";
    if (const int hit = panelPick("Rips", rips > 0, !m_pickOneFace, false, shown.c_str()); hit == 1) m_pickOneFace = false;
    else if (hit == 2) { f->edges.resize(1); m_dirty = true; rebuild(); }
    if (!f->net) return;
    panelText(("The sheet is " + num(f->net->t) + " mm thick.").c_str(), col::subtle);
    if (!f->net->corners.empty() && !rips) panelText("Click a corner (orange line) to rip it open.", col::subtle);
}

void App::startFlange(int hem) {
    int sheetId = currentSheet();
    std::vector<EdgeRef> given;  // edges that were picked first
    for (const PartPick& p : takePicks(true, false)) given.insert(given.end(), p.edges.begin(), p.edges.end());
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    if (sheetId < 0) { message("Make a sheet first (Sheet: pick a sketch shape)"); return; }
    if (sheetIsFlat(sheetId)) { message("The sheet is unfolded here. Add Refold first"); return; }
    enterModel();
    beginChange();
    Feature* s = m_doc.find(sheetId);
    s->sheetFlat = s->flatView = false;  // flanges are picked on the folded part
    const bool first = std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return isSheetFeature(o.type) && o.id != sheetId && o.sourceId == sheetId; });
    if (first && s->cornerGap < 0) s->cornerGap = 0.5f;  // a sheet from an older version with nothing on it yet
    Feature f;
    f.id = m_doc.nextId++;
    f.type = FeatureType::Flange;
    f.name = m_doc.newName(f.type);
    if (hem)
        for (int n = 1;; n++)
            if (f.name = "Hem" + std::to_string(n); std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return o.name == f.name; })) break;
    f.sourceId = sheetId;
    f.body = s->body;
    f.edgeOwner = 0;
    f.edgeSeg = -1;  // none yet: click one
    f.hem = hem;
    f.hemGap = std::max(1.0f, s->sheetThickness);
    f.distance = hem ? std::max(8.0f, 6 * s->sheetThickness) : 20;
    f.angle = 90;
    f.bendPos = 1;
    f.heightFrom = hem ? 0 : 1;
    addFeature(f);
    rebuild();
    beginEdit(true);
    m_featureId = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken = true;
    m_sheetPickBuild = -1;
    if (!given.empty()) {
        refreshSheetPick();
        std::set<int> take;
        for (const EdgeRef& e : given) if (int k = sheetEdgeAt(e); k >= 0) take.insert(k);
        for (int k : take) toggleSheetEdge(*m_doc.find(m_featureId), m_sheetPickEdges[k]);
        if (!take.empty()) { m_dirty = true; rebuild(); }
    }
    focusMainField(*m_doc.find(m_featureId));
}

void App::addUnfold(bool flat) {
    const int id = currentSheet();
    if (id < 0) { message("Make a sheet first (Sheet: pick a sketch shape)"); return; }
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    enterModel();
    beginChange();
    foldAgain();
    Feature f;
    f.id = m_doc.nextId++;
    f.type = flat ? FeatureType::Unfold : FeatureType::Refold;
    f.name = m_doc.newName(f.type);
    f.sourceId = id;
    f.body = m_doc.find(id)->body;
    addFeature(f);
    m_selectedFeature = f.id;
    m_dirty = true;
    rebuild();
    message(flat ? "Unfolded. Sketch and cut across the bends, then click Refold" : "Folded again, with the cuts in it");
}

// Before a sheet or bend is made from the shape clicked: is it the right kind?
bool App::sheetPickOk(int sketchId, int shapeId) {
    const Feature* sk = m_doc.find(sketchId);
    const Shape* sh = nullptr;
    if (sk)
        for (const Shape& s : sk->shapes)
            if (s.id == shapeId) sh = &s;
    if (m_newFeatureType == FeatureType::SheetMetal) {
        if (sh && !shapeClosed(*sh)) {
            if (sh->type == ShapeType::Polyline && sh->pts.size() >= 2) return true;  // a bent profile
            message("Click a closed shape, or a line with straight sides");
            return false;
        }
        Polygon2 outer;
        std::vector<Polygon2> holes;
        if (!sk || !regionFor(*sk, shapeId, outer, holes)) { message("Click inside a closed shape (a plate) or on an open line (a bent profile)"); return false; }
        return true;
    }
    if (m_newFeatureType == FeatureType::Flange) {
        if (!sh || shapeClosed(*sh) || sh->type != ShapeType::Polyline || sh->pts.size() < 2) { message("Click an open line: the shape of the flange, seen from its end"); return false; }
        if (std::any_of(sh->bulges.begin(), sh->bulges.end(), [](float b) { return std::fabs(b) > 1e-5f; })) { message("The line must have straight sides only: its corners become the bends"); return false; }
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
        f.cornerGap = 0.5f;
        f.reliefKind = 1;
        f.reliefWidth = f.reliefDepth = f.sheetThickness;
        if (const Feature* last = m_doc.find(sheet::lastSheet(m_doc))) {
            f.sheetThickness = last->sheetThickness;
            f.bendRadius = last->bendRadius;
            f.kFactor = last->kFactor;
            f.reliefWidth = f.reliefDepth = f.sheetThickness;
            if (last->cornerGap >= 0) {
                f.cornerGap = last->cornerGap;
                f.reliefKind = last->reliefKind; f.reliefWidth = last->reliefWidth; f.reliefDepth = last->reliefDepth;
                f.cornerKind = last->cornerKind; f.cornerSize = last->cornerSize;
            }
        }
        f.distance = 0;
        f.angle = 90;
        if (const Feature* sk = m_doc.find(f.sketchId))
            for (const Shape& sh : sk->shapes)
                if (sh.id == f.shapeId && !shapeClosed(sh)) { f.contour = true; f.distance = 40; }
        return;
    }
    if (f.type == FeatureType::Flange) {  // (one that follows a line)
        f.sourceId = currentSheet();
        if (const Feature* s = m_doc.find(f.sourceId)) f.body = s->body;
        for (int n = 1;; n++)
            if (f.name = "ContourFlange" + std::to_string(n); std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return o.name == f.name; })) break;
        f.angle = 90;
        f.edgeSeg = -1;
        edgeAtLine(f);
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
    if (f.type == FeatureType::Unfold || f.type == FeatureType::Refold) return;
    if (f.type == FeatureType::Flange && f.sketchId >= 0) { m_focusField = -1; return; }
    if (f.type == FeatureType::Flange && f.hem > 2) return;  // (its length follows from the shape)
    const bool width = f.type == FeatureType::SheetMetal && f.contour;
    float v = width ? f.distance : f.type == FeatureType::SheetMetal ? f.sheetThickness : f.type == FeatureType::Flange ? f.distance : f.angle;
    const char* key = width ? "distance" : f.type == FeatureType::SheetMetal ? "sheetThickness" : f.type == FeatureType::Flange ? "distance" : "angle";
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    if (f.convert) { v = f.bendRadius; key = "bendRadius"; std::snprintf(buf, sizeof buf, "%g", v); }
    m_focusField = width ? 9500 : f.convert ? 991 : 990;
    m_fieldBuf = buf;
    if (auto it = f.exprs.find(key); it != f.exprs.end()) m_fieldBuf = it->second;
    m_fieldFresh = true;
    m_focusFrame = m_frame;
}

static const char* const kHems[] = {"", "Closed", "Open", "Teardrop", "Rolled"};

std::string App::sheetSummary(const Feature& f) const {
    if (f.type == FeatureType::SheetMetal && f.convert)
        return m_doc.bodyName(std::max(1, f.body)) + " as sheet metal, " + num(f.sheetThickness) + " mm, bend radius " + num(f.bendRadius) + " mm, K " + num(f.kFactor) + (f.edges.size() > 1 ? ", " + std::to_string(f.edges.size() - 1) + " ripped" : std::string()) + (f.flatView ? ", shown flat" : "");
    if (f.type == FeatureType::SheetMetal)
        return std::string(f.contour ? "Bent profile " + num(std::fabs(f.distance)) + " mm wide, sheet " : "Sheet ") + num(f.sheetThickness) + " mm, bend radius " + num(f.bendRadius) + " mm, K " + num(f.kFactor) + (f.sheetFlat || f.flatView ? ", shown flat" : "");
    const Feature* s = m_doc.find(f.sourceId);
    std::string on = s ? s->name : std::string("?");
    if (f.type == FeatureType::Unfold) return on + " lies flat from here on, until a Refold";
    if (f.type == FeatureType::Refold) return on + " is folded again, with what was cut while it lay flat";
    if (f.type == FeatureType::Flange) {
        const size_t n = f.moreEdges.size() + (f.edgeSeg >= 0);
        const std::string where = " on " + on + (n > 1 ? ", " + std::to_string(n) + " edges" : std::string());
        if (f.sketchId >= 0) { const Feature* sk = m_doc.find(f.sketchId); return "Flange" + where + ", shaped like the line in " + (sk ? sk->name : std::string("?")); }
        if (f.hem) return std::string(kHems[f.hem]) + " hem" + where + (f.hem < 3 ? ", " + num(f.distance) + " mm" : std::string());
        return "Flange" + where + ", " + num(f.distance) + " mm, " + num(f.angle) + "\xC2\xB0 " + (f.holeFlip ? "down" : "up");
    }
    return "Bend " + on + " " + num(f.angle) + "\xC2\xB0 " + (f.holeFlip ? "down" : "up") + " along a sketch line";
}

// Only looks at the flat pattern: nothing in the timeline changes, and later cuts are in it too.
void App::toggleUnfold() {
    int id = currentSheet();
    if (id < 0) { message("Make a sheet first"); return; }
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    beginChange();
    Feature* s = m_doc.find(id);
    const bool flat = !(s->flatView || s->sheetFlat);
    s->sheetFlat = false;
    s->flatView = flat;
    m_dirty = true;
    rebuild();
}

void App::exportFlatDxf(const std::string& given) {
    int id = currentSheet();
    if (id < 0) { message("Make a sheet first"); return; }
    const sheet::Layout* now = sheetNow(id);
    if (!now) { message(m_sheetNowError); return; }
    const sheet::Layout L = *now;
    const Feature* s = m_doc.find(id);
    std::string path = given.empty() ? askExportFile("DXF drawing", "dxf", (s ? s->name : std::string("sheet")) + "_flat.dxf") : given;
    if (path.empty()) return;
    std::ofstream out(path, std::ios::binary);
    if (!out) { message("Could not write " + path); return; }
    out << sheet::flatDxf(L);
    message("Saved the flat pattern (" + num(L.flatW) + " x " + num(L.flatH) + " mm, " + std::to_string(L.bendLines.size()) + " bend line(s)) as " + path + (m_sheetNote.empty() ? "" : ". " + m_sheetNote));
}

// Flange being edited: the edges it can go on (the sheet without this flange), where they are on screen.
void App::refreshSheetPick() {
    const Feature* f = m_doc.find(m_featureId);
    if (!f || m_sheetPickBuild == m_buildCount) return;
    m_sheetPickBuild = m_buildCount;
    m_sheetPickEdges.clear();
    sheet::Layout L;
    std::string err;
    if (!sheet::layout(docNow(), f->sourceId, L, err, f->id)) return;
    const Feature* s = m_doc.find(f->sourceId);
    if (s && (s->sheetFlat || s->flatView)) return;
    m_sheetPickThick = L.t;
    for (const sheet::Edge& e : L.edges) {
        if (e.used || Vector2Distance(e.a, e.b) < 1e-3f) continue;
        SheetPickEdge pe;
        pe.owner = e.owner;
        pe.seg = e.seg;
        if (!sheet::edgeInWorld(L, e, pe.a, pe.b)) continue;
        pe.a = sheetPosed(f->sourceId, pe.a);
        pe.b = sheetPosed(f->sourceId, pe.b);
        m_sheetPickEdges.push_back(pe);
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

// Puts an edge in the flange, or takes it out
void App::toggleSheetEdge(Feature& f, const SheetPickEdge& e) {
    std::vector<Feature::SheetEdge> all = sheet::sheetEdges(f);
    int key = 0;
    for (const Feature::SheetEdge& o : all) key = std::max(key, o.key + 1);
    auto at = std::find_if(all.begin(), all.end(), [&](const Feature::SheetEdge& o) { return o.owner == e.owner && o.seg == e.seg; });
    if (at != all.end()) all.erase(at);
    else all.push_back({e.owner, e.seg, key});
    sheet::setSheetEdges(f, all);
}

bool App::inFlange(const Feature& f, const SheetPickEdge& e) const {
    if (f.edgeSeg >= 0 && f.edgeOwner == e.owner && f.edgeSeg == e.seg) return true;
    return std::any_of(f.moreEdges.begin(), f.moreEdges.end(), [&](const Feature::SheetEdge& o) { return o.owner == e.owner && o.seg == e.seg; });
}

void App::sheetClick() {
    Feature* f = m_doc.find(m_featureId);
    if (!f || m_sheetHoverEdge < 0 || m_sheetHoverEdge >= (int)m_sheetPickEdges.size()) return;
    toggleSheetEdge(*f, m_sheetPickEdges[m_sheetHoverEdge]);
    m_dirty = true;
    rebuild();
    focusMainField(*f);
}

// The arrow that sets a flange's length: at the tip, the way it goes
bool App::flangeArrow(const Feature& f, Vector3& tip, Vector3& out) const {
    if (f.edgeSeg < 0 || f.hem > 2 || f.sketchId >= 0 || m_sheetNowId != f.sourceId || m_sheetNowBuild != m_buildCount || !m_sheetNowError.empty()) return false;
    for (const sheet::Edge& e : m_sheetNow.edges) {
        if (e.owner != f.id || e.seg != f.edgeKey * 10) continue;
        Vector3 a, b;
        if (!sheet::edgeInWorld(m_sheetNow, e, a, b, &out)) return false;
        tip = sheetPosed(f.sourceId, Vector3Scale(Vector3Add(a, b), 0.5f));
        out = Vector3Normalize(sheetPosed(f.sourceId, out, true));
        return true;
    }
    return false;
}

void App::drawSheetEdges3D() {
    if (!editingFlange()) return;
    refreshSheetPick();
    const Feature* f = m_doc.find(m_featureId);
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    for (size_t k = 0; k < m_sheetPickEdges.size(); k++) {
        const SheetPickEdge& e = m_sheetPickEdges[k];
        bool picked = f && inFlange(*f, e);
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
    const bool profile = m_newFeatureType == FeatureType::Flange;
    beginPanel(x, kToolbarH, kPanelW, bend ? "Bend" : profile ? "Contour flange" : "Sheet");
    if (profile) {
        panelText("Click an open line with straight sides: the shape of the flange, seen from its end. It gets a bend at every corner.", col::text);
        panelText("Tip: sketch on a plane square to the edge, and start the line at the edge.", col::subtle);
    } else if (bend) {
        panelText("Click a straight sketch line across a flat face of the sheet. The sheet folds along it.", col::text);
        panelText("Tip: sketch on the plate's sketch (or its top face) and draw one line right across.", col::subtle);
    } else {
        panelText("Click a closed shape: it becomes a flat plate.", col::text);
        panelText("Or click an open line with straight sides: the sheet follows it, with a bend at every corner.", col::text);
    }
    if (panelButton("Cancel")) enterModel();
}

// What sheet is bent with. Starting values: a bending shop has its own numbers.
struct SheetRule { const char* name; float radius, k; };  // radius: in thicknesses
static const SheetRule kRules[] = {{"Steel", 1, 0.44f}, {"Stainless steel", 1.5f, 0.45f}, {"Aluminium, soft", 1, 0.42f}, {"Aluminium, hard", 3, 0.43f}};

static int ruleOf(const Feature& f, float thickness) {
    for (int i = 0; i < 4; i++)
        if (std::fabs(f.bendRadius - kRules[i].radius * thickness) < 1e-3f && std::fabs(f.kFactor - kRules[i].k) < 1e-4f) return i;
    return 4;
}

// The rules every bend of a sheet follows
void App::drawSheetRules(Feature* f) {
    std::vector<std::string> names;
    for (const SheetRule& r : kRules) names.push_back(r.name);
    names.push_back("Own numbers");
    const int rule = ruleOf(*f, f->sheetThickness), next = panelDrop("Bends like", names, rule);
    if (next != rule && next < 4) {
        f->bendRadius = kRules[next].radius * f->sheetThickness;
        f->kFactor = kRules[next].k;
        f->exprs.erase("bendRadius");
        f->exprs.erase("kFactor");
        m_dirty = true;
        rebuild();
    }
    if (!f->convert) {  // the sizes that go with the thickness follow it
        text("Thickness (mm)", m_panelX, m_panelY + 5, 13, col::subtle);
        const Rectangle r = {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24};
        m_panelY += kRowH;
        numberAt(990, r, f->sheetThickness, "", [&](float was) {
            f->sheetThickness = std::max(0.05f, f->sheetThickness);
            auto follow = [&](const char* key, float& v) { if (!f->exprs.count(key) && was > 0) v *= f->sheetThickness / was; };
            if (ruleOf(*f, was) < 4) follow("bendRadius", f->bendRadius);
            if (std::fabs(f->reliefWidth - was) < 1e-3f) follow("reliefWidth", f->reliefWidth);
            if (std::fabs(f->reliefDepth - was) < 1e-3f) follow("reliefDepth", f->reliefDepth);
        });
    }
    if (panelNumber(991, "Bend radius (mm)", f->bendRadius) && f->bendRadius < 0) f->bendRadius = 0;
    if (panelNumber(992, "K factor", f->kFactor)) f->kFactor = std::clamp(f->kFactor, 0.0f, 1.0f);
}

void App::drawFlangeDialog(Feature* f) {
    const size_t n = f->moreEdges.size() + (f->edgeSeg >= 0);
    const std::string shown = std::to_string(n) + " selected";
    if (panelPick("Edges", n > 0, true, false, shown.c_str()) == 2) {
        sheet::setSheetEdges(*f, {});
        m_dirty = true;
        rebuild();
    }
    if (!n) panelText("Click the edges of the sheet (orange lines).", col::text);
    if (f->sketchId >= 0) {
        const Feature* sk = m_doc.find(f->sketchId);
        panelText(("Shaped like the line in " + (sk ? sk->name : std::string("?")) + ". Change the line and the flange follows.").c_str(), col::subtle);
        int width = f->widthKind;
        if (panelChoice("Width", {"Whole edge", "Centred", "Two offsets"}, width)) { f->widthKind = width; m_dirty = true; rebuild(); }
        if (f->widthKind == 1 && panelNumber(9502, "Width (mm)", f->sheetWidth) && f->sheetWidth < 0.1f) f->sheetWidth = 0.1f;
        if (f->widthKind == 2) {
            if (panelNumber(9503, "First offset", f->widthOff1) && f->widthOff1 < 0) f->widthOff1 = 0;
            if (panelNumber(9504, "Second offset", f->widthOff2) && f->widthOff2 < 0) f->widthOff2 = 0;
        }
        return;
    }
    if (f->hem) {
        int kind = f->hem - 1;
        if (panelChoice("Type", {kHems[1], kHems[2], kHems[3], kHems[4]}, kind)) { f->hem = kind + 1; m_dirty = true; rebuild(); focusMainField(*f); }
        if (f->hem < 3 && panelNumber(990, "Length (mm)", f->distance) && f->distance < 0.1f) f->distance = 0.1f;
        if (f->hem > 1 && panelNumber(9501, f->hem == 4 ? "Inside diameter" : "Gap (mm)", f->hemGap) && f->hemGap < 0.1f) f->hemGap = 0.1f;
    } else {
        if (panelNumber(990, "Height (mm)", f->distance) && f->distance < 0.1f) f->distance = 0.1f;
        if (panelNumber(991, "Angle (deg)", f->angle)) f->angle = std::clamp(f->angle, 1.0f, 180.0f);
    }
    int dn = f->holeFlip ? 1 : 0;
    if (panelToggle("Direction", "Up", "Down", dn)) { f->holeFlip = dn == 1; m_dirty = true; rebuild(); }
    if (!f->hem) {
        int from = f->heightFrom == 0 ? 2 : f->heightFrom - 1;
        if (panelChoice("Height from", {"Outer faces", "Inner faces", "End of the bend"}, from)) { f->heightFrom = from == 2 ? 0 : from + 1; m_dirty = true; rebuild(); }
    }
    int pos = f->bendPos == 0 ? 2 : f->bendPos - 1;
    if (panelChoice("Bend position", {"Inside the edge", "Outside the edge", "From the edge on"}, pos)) { f->bendPos = pos == 2 ? 0 : pos + 1; m_dirty = true; rebuild(); }
    int width = f->widthKind;
    if (panelChoice("Width", {"Whole edge", "Centred", "Two offsets"}, width)) { f->widthKind = width; m_dirty = true; rebuild(); }
    if (f->widthKind == 1 && panelNumber(9502, "Width (mm)", f->sheetWidth) && f->sheetWidth < 0.1f) f->sheetWidth = 0.1f;
    if (f->widthKind == 2) {
        if (panelNumber(9503, "First offset", f->widthOff1) && f->widthOff1 < 0) f->widthOff1 = 0;
        if (panelNumber(9504, "Second offset", f->widthOff2) && f->widthOff2 < 0) f->widthOff2 = 0;
    }
}

// A bend that doesn't use the radius of the sheet
static void ownRadius(Feature* f, const Feature* sheet, bool own) {
    f->ownRadius = own ? sheet ? sheet->bendRadius : 1.5f : -1;
    f->exprs.erase("ownRadius");
}

// The dialog while a sheet, flange or bend is edited. True when it closed (OK or Cancel).
bool App::drawSheetDialog(Feature* f) {
    int idx = m_doc.indexOf(f->id);
    const Feature* s = m_doc.find(f->type == FeatureType::SheetMetal ? f->id : f->sourceId);
    if (f->type == FeatureType::SheetMetal) {
        if (f->convert) drawConvertDialog(f);
        if (f->contour) {
            if (panelNumber(9500, "Width (mm)", f->distance) && std::fabs(f->distance) < 0.1f) f->distance = 0.1f;
            int way = f->symmetric ? 2 : f->distance < 0 ? 1 : 0;
            if (panelChoice("Goes", {"One way", "The other way", "Both ways"}, way)) {
                f->symmetric = way == 2;
                f->distance = way == 1 ? -std::fabs(f->distance) : std::fabs(f->distance);
                f->exprs.erase("distance");
                m_dirty = true;
                rebuild();
            }
        }
        drawSheetRules(f);
        int side = f->holeFlip ? 1 : 0;
        if (!f->convert && panelToggle(f->contour ? "Side of the line" : "Plate side", f->contour ? "Left" : "Above", f->contour ? "Right" : "Below", side)) { f->holeFlip = side == 1; m_dirty = true; rebuild(); }
        if (panelMore(*f, "More (corners and slots)")) {
            bool fit = f->cornerGap >= 0;
            if (panelCheck("Fit flanges to each other", fit)) { f->cornerGap = fit ? 0.5f : -1; f->exprs.erase("cornerGap"); m_dirty = true; rebuild(); }
            if (fit) {
                if (panelNumber(9505, "Gap in corners", f->cornerGap) && f->cornerGap < 0) f->cornerGap = 0;
                panelChoice("Slot beside bends", {"None", "Straight", "Round"}, f->reliefKind);
                if (f->reliefKind) {
                    if (panelNumber(9506, "Slot width", f->reliefWidth) && f->reliefWidth < 0.05f) f->reliefWidth = 0.05f;
                    if (panelNumber(9507, "Slot depth", f->reliefDepth) && f->reliefDepth < 0) f->reliefDepth = 0;
                }
                panelChoice("Hole in corners", {"None", "Round", "Square"}, f->cornerKind);
                if (f->cornerKind && panelNumber(9508, "Hole size", f->cornerSize) && f->cornerSize < 0.1f) f->cornerSize = 0.1f;
            }
        }
        if (maxBody(f->id) > 1 && !f->convert) panelBody(*f, "Body", f->body, false, true);
    } else if (f->type == FeatureType::Unfold || f->type == FeatureType::Refold) {
        panelText(sheetSummary(*f).c_str(), col::text);
        if (f->type == FeatureType::Unfold) panelText("The plate stays where it is. Cuts made before Refold go across the bends.", col::subtle);
    } else {
        if (f->type == FeatureType::Flange) drawFlangeDialog(f);
        else {
            if (panelNumber(990, "Angle (deg)", f->angle)) f->angle = std::clamp(f->angle, 1.0f, 180.0f);
            int dn = f->holeFlip ? 1 : 0;
            if (panelToggle("Direction", "Up", "Down", dn)) { f->holeFlip = dn == 1; m_dirty = true; rebuild(); }
            int side = f->symmetric ? 1 : 0;
            if (panelToggle("Folds", "Smaller side", "Bigger side", side)) { f->symmetric = side == 1; m_dirty = true; rebuild(); }
            panelChoice("The line is", {"Middle of bend", "Start of bend", "End of bend"}, f->bendLine);
        }
        if (!f->hem) {
            int own = f->ownRadius >= 0 ? 1 : 0;
            if (panelToggle("Bend radius", "As the sheet", "Its own", own)) { ownRadius(f, s, own == 1); m_dirty = true; rebuild(); }
            if (f->ownRadius >= 0 && panelNumber(9509, "Radius (mm)", f->ownRadius) && f->ownRadius < 0) f->ownRadius = 0;
        }
    }
    const bool wrong = idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty() && !(f->type == FeatureType::Flange && f->edgeSeg < 0) && !(f->convert && f->edges.empty());
    if (wrong) panelText(m_build.errors[idx].c_str(), problemColor(idx));
    else if (const sheet::Layout* L = s ? sheetNow(s->id) : nullptr)
        panelText(("Flat pattern " + num(L->flatW) + " x " + num(L->flatH) + " mm, " + std::to_string(L->bendLines.size()) + (L->bendLines.size() == 1 ? " bend" : " bends")).c_str(), col::subtle);
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

// Over the view while a sheet is shown flat
void App::drawFlatBar() {
    const Feature* s = nullptr;
    for (const Feature& f : m_doc.features) if (f.type == FeatureType::SheetMetal && f.flatView && !f.suppressed) s = &f;
    if (!s || m_mode != Mode::Model) return;
    const int id = s->id;
    const sheet::Layout* L = sheetNow(id);
    const std::string size = L ? num(L->flatW) + " x " + num(L->flatH) + " mm, " + std::to_string(L->bendLines.size()) + (L->bendLines.size() == 1 ? " bend" : " bends") : m_sheetNowError;
    const float wide = textWidth(size, 13);
    const auto [x, y, w, h] = viewBar(118 + wide + 12 + 82 + 6 + 90 + 10, "Flat pattern");
    text(size, x + 112, y + 12, 13, col::subtle);
    float bx = x + 112 + wide + 14;
    const Rectangle save = {bx, y + 7, 82, 24}, fold = {bx + 88, y + 7, 90, 24};
    if (button(save, "Save DXF", false, L != nullptr)) exportFlatDxf("");
    if (CheckCollisionPointRec(GetMousePosition(), save)) setTip(9550, save, "Save the flat pattern as a DXF", m_sheetNote.empty() ? "The outline to cut (layer CUT) and the bend lines (layer BEND)." : m_sheetNote.c_str());
    if (button(fold, "Fold again", true, true)) toggleUnfold();
}

// The bend lines and what to do at each of them, on a sheet that is shown flat
void App::drawBendLines() {
    if (m_mode != Mode::Model && m_mode != Mode::Sketch && m_mode != Mode::EditFeature) return;
    for (const Feature& f : m_doc.features) {
        // the flat pattern, or unfolded in the timeline to be cut
        if (f.type != FeatureType::SheetMetal || f.suppressed || !((f.flatView && m_mode == Mode::Model) || sheetIsFlat(f.id))) continue;
        const sheet::Layout* L = sheetNow(f.id);
        if (!L) return;
        const Camera cam = m_orbit.camera();
        const float top = L->below ? 0.02f : L->t + 0.02f;
        for (const sheet::BendLine& b : L->bendLines) {
            const Vector2 p = ui::toScreen(sheetPosed(f.id, L->plane.to3D(b.a, top)), cam), q = ui::toScreen(sheetPosed(f.id, L->plane.to3D(b.b, top)), cam);
            const float l = Vector2Distance(p, q);
            if (l < 2) continue;
            const Vector2 d = Vector2Scale(Vector2Subtract(q, p), 1 / l);
            for (float at = 0; at < l; at += 12) DrawLineEx(Vector2Add(p, Vector2Scale(d, at)), Vector2Add(p, Vector2Scale(d, std::min(at + 7, l))), 1.5f, col::highlight);
            const std::string note = sheet::bendNote(b);
            const float w = textWidth(note, 12);
            if (m_mode == Mode::Sketch || l < w + 10) continue;
            const Vector2 m = Vector2Scale(Vector2Add(p, q), 0.5f);
            DrawRectangleRec({m.x - w / 2 - 4, m.y - 9, w + 8, 18}, Fade(col::overlay, 0.85f));
            text(note, m.x - w / 2, m.y - 7, 12, col::text);
        }
        return;
    }
}
