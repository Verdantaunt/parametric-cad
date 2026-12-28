// The dialogs of the tools that work with a drawing and a part at once: emboss, split face, split body along a drawing or a face,
// web and the rails of a loft. Also replace face and the bounding solid. The shapes are made in SolidTools.cpp.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

using namespace ui;

// ---------------------------------------------------------------------------
// The slot for a drawing
// ---------------------------------------------------------------------------
// The open dialog, when it can take shapes of a sketch from the view.
const Feature* App::drawnTool() const {
    const Feature* f = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr;
    if (!f) return nullptr;
    switch (f->type) {
    case FeatureType::Emboss: case FeatureType::Web: return f;
    case FeatureType::Split: case FeatureType::SplitFace: return f->splitBy == 2 && f->conId < 0 ? f : nullptr;
    case FeatureType::Loft: return m_drawPick ? f : nullptr;  // (a rail)
    default: return nullptr;
    }
}

// Does a click on a shape of a sketch use it now? When there is a drawing already, only after a click on its slot.
bool App::pickingDrawing() const {
    const Feature* f = drawnTool();
    if (!f) return false;
    if (m_drawPick || f->type == FeatureType::Web) return true;
    return f->sketchId < 0 && (f->type != FeatureType::SplitFace || !f->edges.empty());  // (the faces come first there)
}

// The sketches whose shapes can be clicked: the ones that are shown and the one that is used. All of them when none is
// shown and none is used yet.
bool App::offersDrawing(const Feature& sketch) const {
    const Feature* f = drawnTool();
    if (!f || m_doc.indexOf(sketch.id) > m_doc.indexOf(f->id)) return false;
    if (!sketch.hidden || sketch.id == f->sketchId) return true;
    for (const auto& rail : f->loftRails) if (rail.first == sketch.id) return true;
    if (f->sketchId >= 0 && f->type != FeatureType::Loft) return false;  // (one is used already: the hidden ones stay out of the way)
    for (const Feature& o : m_doc.features) {
        if (o.id == f->id) break;
        if (o.type == FeatureType::Sketch && !o.hidden && !o.shapes.empty()) return false;
    }
    return true;
}

// What is picked before the tool is started: areas, the selected shape of the open sketch, or all that fits in the selected sketch
// when that is one thing (for webs: every open line, they often come in rows). Call it before enterModel().
App::Drawn App::takeDrawing(FeatureType type) const {
    const bool line = type == FeatureType::Web, either = type == FeatureType::Split || type == FeatureType::SplitFace;
    Drawn d;
    const Feature* sk = m_mode == Mode::Sketch ? m_doc.find(m_sketchId) : m_mode == Mode::Model ? m_doc.find(m_selectedFeature) : nullptr;
    if (!sk || sk->type != FeatureType::Sketch) return d;
    if (!line)
        if (const std::vector<int> areas = pickedAreas(); !areas.empty()) return {sk->id, areas};
    const std::set<int> some = m_mode == Mode::Sketch ? pickedShapes() : std::set<int>{};  // picked in the open sketch: only those
    for (const Shape& s : sk->shapes) {
        const bool open = !shapeClosed(s);
        if (s.construction || (open && s.pts.size() < 2) || (!some.empty() && !some.count(s.id))) continue;  // (a point is no line)
        if (open ? line || either : !line && isProfile(s)) d.shapes.push_back(s.id);
    }
    if (d.shapes.empty() || (!line && d.shapes.size() > 1)) return {};
    d.sketch = sk->id;
    return d;
}

void App::useDrawing(Feature& f, int sketchId, std::vector<int> shapes) {
    if (shapes.empty()) return;
    if (f.sketchId != sketchId) {  // the one used before comes back, when it was this dialog that hid it
        if (Feature* old = m_doc.find(f.sketchId); old && m_drawHid == f.sketchId) old->hidden = false;
        m_drawHid = -1;
        if (Feature* s = m_doc.find(sketchId); s && !s->hidden) { s->hidden = true; m_drawHid = sketchId; }
    }
    f.sketchId = sketchId;
    f.shapeId  = shapes[0];
    f.moreShapes.assign(shapes.begin() + 1, shapes.end());
}

// A web can go two ways from its drawing: the way where the part is.
void App::webWay() {
    const int at = m_doc.indexOf(m_featureId);
    auto fails = [&] { return at >= 0 && at < (int)m_build.errors.size() && !m_build.errors[at].empty() && !m_build.warning(at, m_featureId); };
    if (!fails()) return;
    m_doc.features[at].holeFlip = !m_doc.features[at].holeFlip;
    rebuild();
    if (!fails()) return;
    m_doc.features[at].holeFlip = !m_doc.features[at].holeFlip;
    rebuild();
}

// ---------------------------------------------------------------------------
// Picking in the view
// ---------------------------------------------------------------------------
// Split body takes its picks here too, though it isn't a tool on faces.
bool App::solidPicks() const {
    const Feature* f = m_mode == Mode::EditFeature && toolOpen() == ToolKind::None ? m_doc.find(m_featureId) : nullptr;
    return f && (drawnTool() || f->type == FeatureType::Split || f->type == FeatureType::SplitFace || f->type == FeatureType::ReplaceFace || f->type == FeatureType::Emboss);
}

void App::solidHover() {
    const Feature* f = m_doc.find(m_featureId);
    m_hoverSketch = m_hoverProfile = m_hoverCon = -1;
    if (!mouseInViewport()) return;
    if (pickingDrawing()) {
        pickProfileUnderMouse(m_hoverSketch, m_hoverProfile);
        if (m_hoverSketch >= 0 || m_drawPick || f->type == FeatureType::Web) return;
    }
    if (f->type == FeatureType::Split && drawnTool()) return;  // the drawing stays until something else is chosen in the dialog
    if (conWanted() == ConGeom::Plane) {
        m_hoverCon = pickConstruct(1 << ConGeom::Plane, false);
        if (m_hoverCon >= 0) return;
    }
    m_hoverFace = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()).tri;
    if (f->type == FeatureType::Split && !flatFace(m_hoverFace)) m_hoverFace = -1;
}

void App::solidClick() {
    Feature* f = m_doc.find(m_featureId);
    if (m_hoverSketch >= 0 && pickingDrawing()) { drawingClick(); return; }
    if (m_hoverCon >= 0) { conUse(m_hoverCon); return; }
    if (m_hoverFace >= 0 && f->type == FeatureType::Split) {
        const Triangle3& t = m_edgeBuild.tris[m_hoverFace];
        const Vector3 at = faceCentre(m_edgeBuild, m_hoverFace);
        if (f->splitBy != 1 || f->conId >= 0) splitWith(*f, 1);
        f->edges = {{at, at, t.normal, {0, 0, 0}, false}};
        m_dirty = true;
        rebuild();
        focusMainField(*m_doc.find(m_featureId));
        return;
    }
    if (m_hoverFace >= 0) { faceClick(); return; }
    if (m_drawPick || f->type == FeatureType::Web)
        message(f->type == FeatureType::Web ? "Click an open line of a sketch" : f->type == FeatureType::Emboss ? "Click inside a closed shape or a text" : "Click a line or a shape of a sketch");
}

void App::drawingClick() {
    Feature* f = m_doc.find(m_featureId);
    const Feature* sk = m_doc.find(m_hoverSketch);
    const int id = m_hoverProfile;
    if (f->type == FeatureType::Loft) {
        const std::pair<int, int> rail{sk->id, id};
        if (auto it = std::find(f->loftRails.begin(), f->loftRails.end(), rail); it != f->loftRails.end()) f->loftRails.erase(it);
        else {
            if (f->loftCentre) f->loftRails.clear();  // (there is only one)
            f->loftRails.push_back(rail); m_doc.find(sk->id)->hidden = true;
        }
        m_drawPick = false;
        m_dirty = true;
        rebuild();
        return;
    }
    std::vector<int> all;
    if (f->sketchId == sk->id && f->shapeId >= 0) { all = f->moreShapes; all.insert(all.begin(), f->shapeId); }
    // to split with it is one line, or any number of areas
    const bool split = f->type == FeatureType::Split || f->type == FeatureType::SplitFace;
    auto open = [&](int shape) { return isOpenCurve(*sk, shape); };
    if (auto it = std::find(all.begin(), all.end(), id); it != all.end()) { if (all.size() > 1) all.erase(it); }
    else if (split && (open(id) || (!all.empty() && open(all[0])))) all = {id};
    else all.push_back(id);
    const bool first = f->sketchId < 0;
    useDrawing(*f, sk->id, all);
    if (split) m_drawPick = false;
    m_dirty = true;
    rebuild();
    if (first && f->type == FeatureType::Web) webWay();
    focusMainField(*m_doc.find(m_featureId));
}

// Split body and split face: something else to split with. The distance is measured anew from there.
void App::splitAnew(Feature& f) {
    if (f.conId < 0 && f.splitBy == 0) setUserAxis(f, 2);  // (a number along Z is kept the other way round)
    f.distance = 0;
    f.exprs.erase("distance");
}

// With an axis (0), a flat face (1) or a drawing (2)
void App::splitWith(Feature& f, int what) {
    splitAnew(f);
    f.conId   = -1;
    f.splitBy = what;
    if (f.type == FeatureType::Split && what != 1) f.edges.clear();
    m_drawPick = false;
}

// The drawing that is used, in blue, seen through the part
void App::drawPickedDrawing() {
    const Feature* f = drawnTool();
    if (!f) return;
    auto show = [&](int sketchId, int shape) {
        const Feature* sk = m_doc.find(sketchId);
        if (!sk) return;
        if (!isOpenCurve(*sk, shape)) { drawRegionFill(*sk, shape, {40, 120, 235, 90}); return; }
        const float r = pixelSize() * 1.6f;
        for (const Shape& s : sk->shapes) {
            if (s.id != shape) continue;
            const Polygon2 line = shapeOutline(s);
            for (size_t k = 0; k + 1 < line.size(); k++) DrawCylinderEx(sk->plane.to3D(line[k]), sk->plane.to3D(line[k + 1]), r, r, 6, {40, 120, 235, 255});
        }
    };
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    if (f->type == FeatureType::Loft) for (const auto& [sk, shape] : f->loftRails) show(sk, shape);
    else if (f->sketchId >= 0) {
        show(f->sketchId, f->shapeId);
        for (int s : f->moreShapes) show(f->sketchId, s);
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

// ---------------------------------------------------------------------------
// Starting
// ---------------------------------------------------------------------------
void App::startSolidTool(FeatureType type, int kind) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first"); return; }
    const Drawn drawn = type == FeatureType::Web ? takeDrawing(type) : Drawn{};
    std::vector<EdgeRef> given;  // the rim, picked first
    int on = -1;
    if (kind == 2) for (const PartPick& p : takePicks(false, true)) if (p.flat) { given.push_back(faceRef(p)); on = p.body; }
    const int body = on >= 0 ? on : workBody();
    const bool one = !m_selBodies.empty() || m_build.bodyIds.size() < 2;  // a body is picked, or there is only one
    enterModel();
    beginChange();
    Feature f;
    f.id   = m_doc.nextId++;
    f.type = type;
    f.name = m_doc.newName(f.type);
    f.body = body;
    if (type == FeatureType::Web) f.distance = 2;
    else {
        f.distance = 0;
        f.sourceId = one ? body : 0;
        f.body     = maxBody(-1) + 1;
        f.moveAxis = 1;  // up
        f.combineOp = kind;
        if (kind == 2) {
            f.sourceId = 0;
            f.edges    = given;
            for (int n = 1;; n++)
                if (f.name = "Inside" + std::to_string(n); std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return o.name == f.name; })) break;
        }
    }
    f.moreShapes.clear();
    m_drawPick = false;
    m_drawHid  = -1;
    addFeature(f);
    if (drawn.sketch >= 0) useDrawing(*m_doc.find(f.id), drawn.sketch, drawn.shapes);
    m_edgeBuild = buildModelBefore(m_doc, f.id, m_buildMemory.get());
    m_pickedOf = m_roundOf = m_chainBuild = nullptr;
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    rebuild();
    if (drawn.sketch >= 0) webWay();
    focusMainField(*m_doc.find(f.id));
}

// ---------------------------------------------------------------------------
// The dialogs
// ---------------------------------------------------------------------------
void App::panelDrawing(Feature* f, const char* label) {
    const bool has = f->sketchId >= 0;
    const Feature* sk = m_doc.find(f->sketchId);
    const size_t n = 1 + f->moreShapes.size();
    const std::string shown = !has ? "" : n > 1 ? std::to_string(n) + (f->type == FeatureType::Web ? " lines" : " shapes") : sk ? sk->name : "?";
    const int hit = panelPick(label, has, pickingDrawing(), has && !sk, shown.c_str());
    if (hit) m_drawPick = f->type != FeatureType::Web;
    if (hit) m_pickOneFace = false;
    if (hit == 2) {
        if (Feature* old = m_doc.find(f->sketchId); old && m_drawHid == f->sketchId) old->hidden = false;
        m_drawHid = -1;
        f->sketchId = f->shapeId = -1;
        f->moreShapes.clear();
        m_dirty = true;
        rebuild();
    }
    if (pickingDrawing() && std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return o.type == FeatureType::Sketch && !o.shapes.empty() && offersDrawing(o); }))
        panelText(f->type == FeatureType::Web ? "There is no sketch to take a line from yet. Cancel, draw one on a plane above the place, and come back."
                                              : "There is no sketch to take it from yet. Cancel, draw one on a plane over the part, and come back.", col::error);
}

// What split body and split face have in common: with what, and where. True when it was changed.
void App::panelSplitWith(Feature* f) {
    const bool body = f->type == FeatureType::Split;
    std::vector<std::string> ways = {"Across X", "Across Y", "Across Z (up)", "A drawing"};
    if (body) ways.push_back("A flat face");
    int now = f->splitBy == 2 ? 3 : f->splitBy == 1 ? 4 : swapUpAxis(f->moveAxis);
    const bool plane = f->conId >= 0;
    if (panelCon(*f, "Split with", ways, now, f->conId, ConGeom::Plane)) {
        if (const int con = f->conId; con >= 0) {  // measured from the plane now
            if (!plane) { f->conId = -1; splitAnew(*f); }
            f->splitBy = 0;
            f->conId   = con;
            if (body) f->edges.clear();
        } else {
            const bool fresh = plane || f->splitBy != 0;
            if (now >= 3) splitWith(*f, now == 3 ? 2 : 1);
            else {
                if (fresh) splitWith(*f, 0);
                setUserAxis(*f, now);
                if (fresh) splitMiddle(*f);
            }
        }
        m_dirty = true;
        rebuild();
        focusMainField(*f);
    }
    if (f->splitBy == 2 && f->conId < 0) { panelDrawing(f, "Line or shape"); return; }
    if (f->splitBy == 1 && f->conId < 0) {
        const int hit = panelPick("Face", !f->edges.empty(), true, m_build.lostEdges.count(f->id) > 0, "1 face");
        if (hit == 2) { f->edges.clear(); m_dirty = true; rebuild(); }
    }
    const bool from = f->conId >= 0 || f->splitBy == 1;
    panelNumber(1, from ? "Distance from it" : "Position (mm)", f->distance);
    if (!from && panelButton("Middle of the body")) { splitMiddle(*f); m_dirty = true; rebuild(); }
}

// Puts the plane halfway through the body as it is before this split
void App::splitMiddle(Feature& f) {
    const BuildResult before = buildModelBefore(m_doc, f.id, m_buildMemory.get());
    float lo = 1e30f, hi = -1e30f;
    for (size_t b = 0; b < before.bodyIds.size(); b++) {
        if (before.bodyIds[b] != std::max(1, f.body)) continue;
        for (size_t t = before.bodyTris[b].first; t < before.bodyTris[b].second; t++)
            for (Vector3 v : {before.tris[t].a, before.tris[t].b, before.tris[t].c}) {
                const float c = f.moveAxis == 0 ? v.x : f.moveAxis == 1 ? v.y : v.z;
                lo = std::min(lo, c); hi = std::max(hi, c);
            }
    }
    if (lo > hi) return;
    f.distance = std::round((lo + hi) / 2 * 100) / 100;
    f.exprs.erase("distance");
}

// Fill inside: the room in a jar or a box, as a body
const Feature* App::fillTool() const {
    const Feature* f = m_mode == Mode::EditFeature && toolOpen() == ToolKind::None ? m_doc.find(m_featureId) : nullptr;
    return f && f->type == FeatureType::Bounding && f->combineOp == 2 ? f : nullptr;
}

void App::drawLoftPoints() {
    if (!picksLoft()) return;
    const Camera cam = m_orbit.camera();
    for (const Feature& sk : m_doc.features) {
        if (sk.type != FeatureType::Sketch || sk.hidden) continue;
        for (const Shape& s : sk.shapes) {
            if (s.type != ShapeType::Polyline || s.closed || s.pts.size() != 1) continue;
            const Vector2 p = ui::toScreen(sk.plane.to3D(s.pts[0]), cam);
            const Color c = m_hoverSketch == sk.id && m_hoverProfile == s.id ? col::highlight : col::text;
            DrawLineEx({p.x - 6, p.y}, {p.x + 6, p.y}, 1.5f, c);
            DrawLineEx({p.x, p.y - 6}, {p.x, p.y + 6}, 1.5f, c);
        }
    }
}

void App::fillHover() {
    m_hoverCon = -1;
    if (!mouseInViewport()) return;
    m_hoverCon = pickConstruct(1 << ConGeom::Plane, false);
    if (m_hoverCon >= 0) return;
    m_hoverFace = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()).tri;
    if (!flatFace(m_hoverFace)) m_hoverFace = -1;
}

void App::fillClick() {
    Feature* f = m_doc.find(m_featureId);
    if (m_hoverCon >= 0) { conUse(m_hoverCon); return; }
    if (m_hoverFace < 0) return;
    const int face = wholeFace(m_hoverFace);
    const size_t had = f->edges.size();
    f->edges.erase(std::remove_if(f->edges.begin(), f->edges.end(), [&](const EdgeRef& e) { return wholeFace(faceTri(e, -1)) == face; }), f->edges.end());
    if (f->edges.size() == had) {
        const Vector3 at = faceCentre(m_edgeBuild, m_hoverFace);
        f->edges.push_back({at, at, m_edgeBuild.tris[m_hoverFace].normal, {0, 0, 0}, false});
    }
    m_dirty = true;
    rebuild();
    focusMainField(*m_doc.find(m_featureId));
}

void App::drawFill3D() {
    const Feature* f = fillTool();
    if (!f) return;
    std::set<int> lids;
    for (const EdgeRef& e : f->edges) if (const int at = wholeFace(faceTri(e, -1)); at >= 0) lids.insert(at);
    const int hot = m_hoverFace < 0 ? -1 : wholeFace(m_hoverFace);
    if (lids.empty() && hot < 0) return;
    const Vector3 eye = m_orbit.camera().position;
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    for (size_t k = 0; k < m_edgeBuild.tris.size() && k < m_edgeBuild.triFace.size(); k++) {
        const int face = m_edgeBuild.triFace[k];
        const Triangle3& t = m_edgeBuild.tris[k];
        if (face < 0 || (face != hot && !lids.count(face)) || Vector3DotProduct(Vector3Subtract(eye, t.a), t.normal) <= 0) continue;
        DrawTriangle3D(t.a, t.b, t.c, face == hot ? Color{col::highlight.r, col::highlight.g, col::highlight.b, 110} : Color{40, 140, 255, 110});
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

void App::drawFillDialog(Feature* f) {
    const size_t n = f->edges.size() + (f->conId >= 0);
    const std::string shown = std::to_string(n) + " selected";
    if (panelPick("Lids", n > 0, true, m_build.lostEdges.count(f->id) > 0, shown.c_str()) == 2) { f->edges.clear(); f->conId = -1; m_dirty = true; rebuild(); }
    if (maxBody(f->id) > 1) panelBody(*f, "Inside of", f->sourceId, true, false);
    if (n) panelNumber(1, "Above the lid (mm)", f->distance);
    if (m_build.errors[m_doc.indexOf(f->id)].empty())
        for (const BodyStats& s : bodyStats(m_build))
            if (s.body == f->body) {
                const double ml = s.volume / 1000;
                panelText((ml >= 1000 ? fmt((float)(ml / 1000)) + " litres" : fmt((float)ml) + " ml fit in it").c_str(), col::text);
            }
    panelText("The room inside becomes a body of its own. Below 0 it is filled to under the rim.", col::subtle);
}

// Web and bounding solid. True when the dialog was closed.
bool App::drawSolidDialog(Feature* f) {
    if (f->type == FeatureType::Web) {
        panelDrawing(f, "Lines");
        panelNumber(1, "Thickness (mm)", f->distance);
        if (maxBody(f->id) > 1) panelBody(*f, "Body", f->body, false, false);
        if (panelButton("Flip direction")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
        panelText("Thin walls under the lines, down to the part. They carry on until they meet a wall, so the lines can be short. Click more lines to add them.", col::subtle);
    } else if (f->combineOp == 2) {
        drawFillDialog(f);
    } else {
        int kind = f->combineOp;
        if (panelToggle("Shape", "Box", "Cylinder", kind)) { f->combineOp = kind; m_dirty = true; rebuild(); }
        if (f->combineOp == 1) {
            const int now = swapUpAxis(std::clamp(f->moveAxis, 0, 2)), next = panelDrop("Along", {"X", "Y", "Z (up)"}, now);
            if (next != now) { f->moveAxis = swapUpAxis(next); m_dirty = true; rebuild(); }
        }
        if (maxBody(f->id) > 1) panelBody(*f, "Goes round", f->sourceId, true, false);
        panelNumber(1, "Room around (mm)", f->distance);
        if (auto it = std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), f->body); it != m_build.bodyIds.end() && f->combineOp == 0) {
            Vector3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            const auto [from, to] = m_build.bodyTris[it - m_build.bodyIds.begin()];
            for (size_t t = from; t < to; t++)
                for (Vector3 v : {m_build.tris[t].a, m_build.tris[t].b, m_build.tris[t].c}) { lo = Vector3Min(lo, v); hi = Vector3Max(hi, v); }
            const Vector3 size = Vector3Subtract(hi, lo);
            panelText((fmt(size.x) + " x " + fmt(size.z) + " x " + fmt(size.y) + " mm").c_str(), col::text);  // (Z is up)
        }
        panelText("A new body that just fits round the part: the block to cut it from, or a start for a box or a mould. It follows when the part changes.", col::subtle);
    }
    const int idx = m_doc.indexOf(f->id);
    if ((f->type != FeatureType::Web || f->sketchId >= 0) && idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty()) panelText(m_build.errors[idx].c_str(), problemColor(idx));
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

// In the loft dialog
void App::panelRails(Feature* f) {
    if (f->loftClosed) return;  // (it can't follow anything)
    int middle = f->loftCentre ? 1 : 0;
    if (panelToggle("Follow", "Rails", "Centre line", middle)) {
        f->loftCentre = middle == 1;
        if (f->loftCentre && f->loftRails.size() > 1) f->loftRails.resize(1);
        m_dirty = true;
        rebuild();
    }
    const bool full = f->loftCentre && !f->loftRails.empty();
    if (f->loftCentre) panelText(full ? "The loft goes along the centre line, square to it." : "A smooth line from the first shape to the last, through the middle of them.", col::subtle);
    else if (!f->loftRails.empty()) {
        const std::string t = std::to_string(f->loftRails.size()) + (f->loftRails.size() == 1 ? " rail" : " rails") + " to follow. A rail has to touch both shapes.";
        panelText(t.c_str(), col::subtle);
    }
    if (panelButton(m_drawPick ? "Click a line... (Esc: stop)" : f->loftCentre ? full ? "Pick another centre line" : "Pick a centre line" : "Add a rail to follow")) { m_drawPick = !m_drawPick; m_loftAdding = false; }
    if (!f->loftRails.empty() && panelButton(f->loftCentre ? "Remove the centre line" : "Remove the last rail")) { f->loftRails.pop_back(); m_dirty = true; rebuild(); }
}

// In the loft dialog: how it starts and ends, whether it goes round, and the holes
void App::panelLoftEnds(Feature* f) {
    auto isPoint = [&](int sketchId, int shape) {
        const Feature* sk = m_doc.find(sketchId);
        return sk && std::any_of(sk->shapes.begin(), sk->shapes.end(), [&](const Shape& s) { return s.id == shape && s.type == ShapeType::Polyline && !s.closed && s.pts.size() == 1; });
    };
    const std::pair<int, int> last = f->loftMore.empty() ? std::pair{f->sketchId2, f->shapeId2} : f->loftMore.back();
    const bool points[2] = {isPoint(f->sketchId, f->shapeId), isPoint(last.first, last.second)};
    if (!f->loftMore.empty() && !points[0] && !points[1] && panelCheck("Closed (back to the first shape)", f->loftClosed)) {
        if (f->loftClosed) { f->loftRails.clear(); m_drawPick = false; }
        m_dirty = true;
        rebuild();
    }
    for (int k = 0; k < 2 && !f->loftClosed; k++) {
        int& kind = k ? f->loftEnd : f->loftStart;
        const int next = panelDrop(k ? "At the end" : "At the start", points[k] ? std::vector<std::string>{"Pointed", "Rounded"} : std::vector<std::string>{"Free", "Square to it"}, kind);
        if (next != kind) { kind = next; m_dirty = true; rebuild(); }
        if (kind && (points[k] || !f->loftCentre)) panelNumber(11100 + k, "How strongly", k ? f->loftPull2 : f->loftPull1);
    }
    std::vector<std::pair<int, int>> shapes = {{f->sketchId, f->shapeId}, {f->sketchId2, f->shapeId2}};
    shapes.insert(shapes.end(), f->loftMore.begin(), f->loftMore.end());
    const bool holes = std::any_of(shapes.begin(), shapes.end(), [&](const auto& s) {
        Polygon2 outer;
        std::vector<Polygon2> in;
        const Feature* sk = m_doc.find(s.first);
        return sk && !isPoint(s.first, s.second) && regionFor(*sk, s.second, outer, in) && !in.empty();
    });
    if (holes && panelCheck("Holes go through it", f->loftHoles)) { m_dirty = true; rebuild(); }
}

// The second size of a fillet or a bevel
void App::panelTwoSizes(Feature* f) {
    const bool bevel = f->edgeChamfer;
    const int now = f->edgeTwo ? 1 : 0;
    const int next = panelDrop("Type", bevel ? std::vector<std::string>{"Equal distance", "Two distances"} : std::vector<std::string>{"Constant radius", "Variable radius"}, now);
    if (next != now) {
        f->edgeTwo = next == 1;
        if (f->edgeTwo && !f->exprs.count("edgeSize2")) f->edgeSize2 = f->edgeSize * 2;
        m_dirty = true;
        rebuild();
    }
    panelNumber(1, bevel ? (f->edgeTwo ? "Distance 1 (mm)" : "Distance (mm)") : f->edgeTwo ? "Radius, start (mm)" : "Radius (mm)", f->edgeSize);
    if (!f->edgeTwo) return;
    panelNumber(9310, bevel ? "Distance 2 (mm)" : "Radius, end (mm)", f->edgeSize2);
    if (panelButton(bevel ? "Swap sides" : "Swap ends")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
}

// ---------------------------------------------------------------------------
// Words
// ---------------------------------------------------------------------------
std::string App::solidHint() const {
    const Feature* f = m_doc.find(m_featureId);
    const std::string end = " Enter: OK, Esc: cancel.";
    if (!f) return "";
    switch (f->type) {
    case FeatureType::Emboss:
        if (pickingDrawing()) return "Click the text or the closed shapes to emboss (click again to take one out)." + end;
        return (f->edges.empty() ? "Click the face it goes on, flat or round." : "Type how high. Click more faces when it runs over several.") + end;
    case FeatureType::SplitFace:
        if (f->edges.empty()) return "Click the faces to split." + end;
        return (pickingDrawing() ? "Click the line or shape to split along." : "Click more faces to split them too.") + end;
    case FeatureType::ReplaceFace: return (m_pickOneFace ? "Click the flat face or the plane they should go to." : "Click the faces to move.") + end;
    case FeatureType::Split:
        return (drawnTool() ? "Click the line or shape to split along." : "Click a flat face or a construction plane to split there, or type a number.") + end;
    case FeatureType::Web: return "Click the lines to stand webs on (click again to take one out). Type the thickness." + end;
    case FeatureType::Loft: return std::string(f->loftCentre ? "Click a line that goes through the middle of the shapes." : "Click the line the loft should follow. It has to touch both shapes.") + " Esc: stop.";
    default: return "Type a number." + end;
    }
}

std::string App::solidSummary(const Feature& f) const {
    if (f.type == FeatureType::Web) {
        const Feature* sk = m_doc.find(f.sketchId);
        const size_t n = 1 + f.moreShapes.size();
        return std::to_string(n) + (n == 1 ? " web, " : " webs, ") + fmt(f.distance) + " mm thick, from " + (sk ? sk->name : "?");
    }
    if (f.combineOp == 2) return "The room inside " + (f.sourceId <= 0 ? std::string("all bodies") : m_doc.bodyName(f.sourceId)) + (f.distance ? ", " + fmt(f.distance) + " mm above the lid" : "");
    return std::string(f.combineOp == 1 ? "Cylinder" : "Box") + " round " + (f.sourceId <= 0 ? std::string("all bodies") : m_doc.bodyName(f.sourceId)) + (f.distance ? ", " + fmt(f.distance) + " mm bigger" : "");
}
