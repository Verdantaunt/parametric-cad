// Faces and edges picked in the model before a tool is started, like in Fusion: click a face or an edge (Shift or Ctrl adds
// one), then F, Q, E, H, K or Del works on it. The body it is on counts as selected too, so hiding, moving and colouring
// still work after the same click. A double click picks the whole body or component.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace ui;

static float triArea(const Triangle3& t) { return Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2; }

// Radius of the circle that these pieces of an edge lie on, 0 when they don't lie on one.
static float circleRadius(const std::vector<EdgeRef>& pieces) {
    if (pieces.size() < 3) return 0;
    const Vector3 a = pieces[0].a, b = pieces[pieces.size() / 3].a, c = pieces[pieces.size() * 2 / 3].a;
    const Vector3 ab = Vector3Subtract(b, a), ac = Vector3Subtract(c, a), n = Vector3CrossProduct(ab, ac);
    const float nn = Vector3DotProduct(n, n);
    if (nn < 1e-8f) return 0;
    const Vector3 to = Vector3Scale(Vector3Add(Vector3Scale(Vector3CrossProduct(n, ab), Vector3DotProduct(ac, ac)),
                                               Vector3Scale(Vector3CrossProduct(ac, n), Vector3DotProduct(ab, ab))), 1 / (2 * nn));
    const Vector3 centre = Vector3Add(a, to);
    const float r = Vector3Length(to);
    for (const EdgeRef& e : pieces)
        for (Vector3 p : {e.a, e.b})
            if (std::fabs(Vector3Distance(p, centre) - r) > 0.01f + r * 0.005f || std::fabs(Vector3DotProduct(Vector3Subtract(p, a), n)) > 0.01f * std::sqrt(nn)) return 0;
    return r;
}

// The faces and edges of the part as it is shown. False while the parts are somewhere else than they were built
// (motion study, exploded view, a part being dragged): then a click picks the whole body.
bool App::facesReady() {
    if ((m_mode != Mode::Model && m_mode != Mode::Measure) || m_build.empty || m_drawingWs || m_renderWs || m_stressOpen) return false;
    if (m_motionPlaying || m_studyOpen || m_explodeOn || m_partDrag.live) return false;
    return makeFaces();
}

// m_edgeBuild: the part with a number for every face. Made again only when the part has changed.
bool App::makeFaces() {
    if (m_job) return false;  // the part that is shown is about to be replaced
    if (m_pickBuilt != m_buildCount || m_pickMesh != m_edgeBuild.tris.data()) {
        const bool back = m_rollback >= 0 && m_rollback < (int)m_doc.features.size();
        m_edgeBuild = buildModelBefore(m_doc, back ? m_doc.features[m_rollback].id : -1, buildMemory());
        m_conBodies.clear();
        m_pickedOf = m_roundOf = m_chainBuild = nullptr;
        m_pickBuilt = m_buildCount;
        m_pickMesh  = m_edgeBuild.tris.data();
    }
    return m_edgeBuild.triFace.size() == m_edgeBuild.tris.size();
}

void App::dropPicks() {
    m_picks.clear();
    m_picksBodies.clear();
}

// Something else was selected, or the part was built again: the picks are gone.
void App::checkPicks() {
    if (m_picks.empty()) return;
    const bool rebuilt = m_picksBuilt != m_buildCount, other = m_selBodies != m_picksBodies || m_selectedFeature >= 0;
    if (!rebuilt && !other) return;
    if (m_selBodies == m_picksBodies) m_selBodies.clear();  // (only selected because of the face)
    dropPicks();
}

// The body under the mouse, or the one whose outline is only just missed: its outer edges are as easy to hit as the others.
int App::bodyHere() {
    const int body = pickBody();
    if (body >= 0 || !facesReady()) return body;
    const int edge = edgeUnderMouse(6);
    return edge >= 0 && Vector3Length(m_edgeBuild.edgeNormals[edge].first) > 0.5f ? m_edgeBuild.edgeBody[edge] : -1;
}

// Between two edges that are close together on the screen, like on the rim of a thin wall: the half in the middle is the face, or there
// would be no spot left to click it.
bool App::inThinFace(int edge) const {
    const Vector2 mouse = GetMousePosition();
    const ui::ScreenView screen(m_orbit.camera());
    auto way = [&](size_t k) {  // from the mouse to the nearest spot on the edge
        const Vector2 a = screen(m_edgeBuild.edges[k].first), ab = Vector2Subtract(screen(m_edgeBuild.edges[k].second), a);
        const float t = Clamp(Vector2DotProduct(Vector2Subtract(mouse, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-6f), 0, 1);
        return Vector2Subtract(Vector2Add(a, Vector2Scale(ab, t)), mouse);
    };
    const Vector2 w = way(edge);
    const float   d = Vector2Length(w);
    if (d < 1.5f) return false;  // right on it
    for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
        const Vector2 v = way(k);
        const float   e = Vector2Length(v);
        if (e < 0.5f || e > 3 * d || Vector2DotProduct(v, w) > -0.8f * e * d) continue;
        if (edgeInSight(m_edgeBuild, (int)k, mouse)) return true;
    }
    return false;
}

void App::updateOver() {
    m_overFace = m_overEdge = m_overSketch = m_overArea = -1;
    const bool faces = m_hoverBody >= 0 && facesReady();
    if (faces) m_overEdge = edgeUnderMouse(6);
    if (m_overEdge >= 0 && hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()) && inThinFace(m_overEdge)) m_overEdge = -1;
    if (m_overEdge >= 0 && Vector3Length(m_edgeBuild.edgeNormals[m_overEdge].first) < 0.5f) m_overEdge = -1;
    // a closed area lies on the face: that is what you see, so that is what lights up
    if (m_overEdge < 0 && !m_stressOpen && pickProfileUnderMouse(m_overSketch, m_overArea)) return;
    if (faces && m_overEdge < 0) m_overFace = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()).tri;
}

bool App::pickedAlready(const PartPick& p) const {
    return std::any_of(m_picks.begin(), m_picks.end(), [&](const PartPick& o) { return o.same(p); });
}

// The face or edge under the mouse
bool App::pickUnderMouse(PartPick& p) {
    updateOver();
    if (m_overEdge >= 0) {
        p.edges = edgePick(m_overEdge);
        p.body  = m_edgeBuild.edgeBody[m_overEdge];
        for (const EdgeRef& e : p.edges) p.size += Vector3Distance(e.a, e.b);
        p.radius = circleRadius(p.edges);
        // whichever piece was clicked, the edge is the same: its first piece is the one that comes first in the part
        for (size_t k = 0; k < m_edgeBuild.edges.size() && p.key < 0; k++)
            for (const EdgeRef& e : p.edges)
                if (m_edgeBuild.edgeBody[k] == p.body && Vector3Distance(m_edgeBuild.edges[k].first, e.a) < 1e-4f && Vector3Distance(m_edgeBuild.edges[k].second, e.b) < 1e-4f) p.key = (int)k;
        if (p.key < 0) p.key = m_overEdge;
        return !p.edges.empty();
    }
    if (m_overFace < 0) return false;
    const TriangleHit hit = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly());
    if (!hit) return false;
    p.key  = wholeFace(hit.tri);
    p.body = bodyOfTri(m_edgeBuild, hit.tri);
    p.tri  = hit.tri;
    p.at   = hit.point;
    p.flat = flatFace(hit.tri);
    for (size_t k = 0; k < m_edgeBuild.tris.size(); k++)
        if (m_edgeBuild.triFace[k] == p.key) p.size += triArea(m_edgeBuild.tris[k]);
    if (con::Round r; !p.flat && conRound(hit.tri, r)) p.radius = r.radius;
    return true;
}

void App::pick(const PartPick& p, bool add) {
    std::set<int> bodies;
    if (!add) m_picks.clear();
    const auto was = std::find_if(m_picks.begin(), m_picks.end(), [&](const PartPick& o) { return o.same(p); });
    if (was != m_picks.end()) m_picks.erase(was);
    else m_picks.push_back(p);
    for (const PartPick& o : m_picks)
        for (int b : m_doc.together(o.body))
            if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), b) != m_build.bodyIds.end()) bodies.insert(b);
    m_selBodies = m_picksBodies = bodies;
    m_picksBuilt = m_buildCount;
    m_selectedFeature = -1;
    if (!m_picks.empty()) m_selectedBody = m_picks.back().body;
}

// A click on the part. Twice at the same place picks all of the body or component.
void App::partClick(int body, bool add) {
    const bool again = GetTime() - m_partClickTime < 0.4 && Vector2Distance(GetMousePosition(), m_partClickAt) < 5;
    m_partClickTime = again ? -1 : GetTime();
    m_partClickAt   = GetMousePosition();
    const bool whole = !m_selBodies.empty() && m_picks.empty();  // whole bodies are selected: Shift adds another one
    PartPick p;
    if (again || (add && whole) || !pickUnderMouse(p)) {
        dropPicks();
        selectPart(body, add && !again);
        return;
    }
    pick(p, add);
}

// The same for the closed areas of a sketch. Twice at the same place opens the sketch.
std::vector<int> App::pickedAreas() const {
    const Feature* sk = m_mode == Mode::Model && m_areasBuilt == m_buildCount ? m_doc.find(m_selectedFeature) : nullptr;
    return sk && sk->type == FeatureType::Sketch && sk->id == m_areasSketch ? m_areas : std::vector<int>{};
}

void App::areaClick(int sketch, int shape, bool add) {
    const bool again = GetTime() - m_partClickTime < 0.4 && Vector2Distance(GetMousePosition(), m_partClickAt) < 5;
    m_partClickTime = again ? -1 : GetTime();
    m_partClickAt   = GetMousePosition();
    if (again && !add) { openSketch(sketch); return; }
    std::vector<int> list = pickedAreas();
    if (!add || m_selectedFeature != sketch) list.clear();
    if (auto it = std::find(list.begin(), list.end(), shape); it != list.end()) list.erase(it);
    else list.push_back(shape);
    dropPicks();
    m_selBodies.clear();
    m_selectedFeature = list.empty() ? -1 : sketch;
    m_areas       = list;
    m_areasSketch = sketch;
    m_areasBuilt  = m_buildCount;
}

bool App::offersHidden() const {
    if (m_newFeatureType != FeatureType::Extrude && m_newFeatureType != FeatureType::Revolve) return true;
    return std::none_of(m_doc.features.begin(), m_doc.features.end(), [](const Feature& f) { return f.type == FeatureType::Sketch && !f.hidden && !f.shapes.empty(); });
}

// All of them can be clicked, but twenty old sketches on top of each other hide the one that is meant. So only the ones that
// nothing is made from yet are drawn, and the one under the mouse.
bool App::sketchWaits(const Feature& sketch) {
    if (sketch.id == m_hoverSketch || sketch.id == m_loftFirstSketch) return true;
    const Feature* open = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr;
    if (open && open->sketchId == sketch.id) return true;
    const FeatureType tool = open ? open->type : m_newFeatureType;
    const bool circles = tool == FeatureType::Hole || tool == FeatureType::Thread || tool == FeatureType::Coil;
    if (m_waitingBuilt != m_buildCount || m_waitingFor != (int)tool) {
        m_waitingBuilt = m_buildCount;
        m_waitingFor   = (int)tool;
        m_waiting.clear();
        int last = -1;
        for (const Feature& f : m_doc.features) {
            if (f.type != FeatureType::Sketch || std::none_of(f.shapes.begin(), f.shapes.end(), [&](const Shape& s) { return !circles || s.type == ShapeType::Circle; })) continue;
            last = f.id;
            if (std::none_of(m_doc.features.begin(), m_doc.features.end(), [&](const Feature& o) { return &o != open && o.type != FeatureType::Sketch && builtFrom(o, f); })) m_waiting.insert(f.id);
        }
        if (m_waiting.empty() && last >= 0) m_waiting.insert(last);
    }
    return m_waiting.count(sketch.id) > 0;
}

// For a tool that starts now: what was picked for it, on one body. It isn't selected afterwards.
std::vector<App::PartPick> App::takePicks(bool edges, bool faces) {
    std::vector<PartPick> out;
    if (m_mode == Mode::Model && m_picksBuilt == m_buildCount && m_pickMesh == m_edgeBuild.tris.data())
        for (const PartPick& p : m_picks)
            if ((p.edges.empty() ? faces : edges) && (out.empty() || out[0].body == p.body)) out.push_back(p);
    return out;
}

const App::PartPick* App::flatPick() const {
    return m_mode == Mode::Model && m_picks.size() == 1 && m_picks[0].edges.empty() && m_picks[0].flat && m_picksBuilt == m_buildCount && m_pickMesh == m_edgeBuild.tris.data() ? &m_picks[0] : nullptr;
}

const Feature* App::pickOwner() const {
    if (m_mode != Mode::Model || m_picks.size() != 1 || !m_picks[0].edges.empty() || m_picksBuilt != m_buildCount || m_pickMesh != m_edgeBuild.tris.data()) return nullptr;
    const int tri = m_picks[0].tri;
    const Feature* f = tri >= 0 && tri < (int)m_edgeBuild.triFeature.size() ? m_doc.find(m_edgeBuild.triFeature[tri]) : nullptr;
    return f;
}

// How a face is stored in a step: a point on it and the way it looks
EdgeRef App::faceRef(const PartPick& p) const {
    const Triangle3& t = m_edgeBuild.tris[p.tri];
    EdgeRef e;
    e.a  = p.flat ? faceCentre(m_edgeBuild, p.tri) : Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3);
    e.n1 = t.normal;
    return e;
}

// Del with faces picked: they go, and the faces around them close the part, like in Fusion.
void App::deletePicked() {
    const size_t n = takePicks(false, true).size();
    if (!n) { message("An edge can't be deleted. Click the face of a rounding, hole or bevel, or double-click the part to delete all of it"); return; }
    startFaceTool(FeatureType::DeleteFace);
    const int at = m_doc.indexOf(m_featureId);
    if (at < 0) return;
    if (m_doc.features[at].edges.empty() || (at < (int)m_build.errors.size() && !m_build.errors[at].empty())) {
        finishFeature(false);
        message(std::string(n > 1 ? "Those faces" : "That face") + " can't be deleted: the ones around it don't close the part. To delete the whole body, double-click it first");
        return;
    }
    finishFeature(true);
    m_selectedFeature = -1;
    message("Deleted " + std::to_string(n) + (n > 1 ? " faces" : " face") + ". Ctrl+Z brings " + (n > 1 ? "them" : "it") + " back");
}

std::string App::picksInfo() const {
    if (m_picks.empty()) return "";
    size_t edges = 0;
    float  length = 0, area = 0;
    for (const PartPick& p : m_picks)
        if (p.edges.empty()) area += p.size;
        else { edges++; length += p.size; }
    const size_t faces = m_picks.size() - edges;
    std::string s;
    if (faces) s = std::to_string(faces) + (faces == 1 ? " face" : " faces") + "  |  Area " + fmt(area) + " mm\xC2\xB2";
    if (edges) s += (faces ? "  |  " : "") + std::to_string(edges) + (edges == 1 ? " edge" : " edges") + "  |  Length " + fmt(length) + " mm";
    if (m_picks.size() == 1 && m_picks[0].radius > 0) s += "  |  Radius " + fmt(m_picks[0].radius) + " mm";
    return s;
}

// The picked faces and edges in blue, and lighter the one a click would pick
void App::drawPicks() {
    if (m_mode != Mode::Model || m_pickMesh != m_edgeBuild.tris.data() || m_pickBuilt != m_buildCount) return;
    if (m_partDrag.live || m_boxSel || m_explodeOn || m_studyOpen || m_motionPlaying) return;
    const bool over = m_overFace >= 0 || m_overEdge >= 0;
    if (!over && m_picks.empty()) return;
    std::set<int> faces;
    for (const PartPick& p : m_picks)
        if (p.edges.empty() && !m_hiddenBodies.count(p.body)) faces.insert(p.key);
    const int hot = m_overFace >= 0 && m_overFace < (int)m_edgeBuild.triFace.size() ? m_edgeBuild.triFace[m_overFace] : -1;
    const PickFilter seen = seenOnly();
    rlDrawRenderBatchActive();
    if (!faces.empty() || hot >= 0)
        for (size_t k = 0; k < m_edgeBuild.tris.size(); k++) {
            const int face = m_edgeBuild.triFace[k];
            const bool picked = faces.count(face) > 0;
            if (!picked && face != hot) continue;
            const Triangle3& t = m_edgeBuild.tris[k];
            if (seen && !(seen(0, t.a) && seen(0, t.b) && seen(0, t.c))) continue;  // the cut-away half
            auto near = [&](Vector3 p) { return m_orbit.nearer(p, 0.0012f); };  // a hair in front of the part, behind its edges
            DrawTriangle3D(near(t.a), near(t.b), near(t.c), Fade(Color{40, 120, 235, 255}, picked ? 0.62f : 0.28f));
        }
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    const float px = pixelSize();
    for (const PartPick& p : m_picks)
        if (!m_hiddenBodies.count(p.body))
            for (const EdgeRef& e : p.edges) DrawCylinderEx(e.a, e.b, px * 2, px * 2, 6, Color{40, 140, 255, 255});
    if (m_overEdge >= 0 && m_overEdge < (int)m_edgeBuild.edges.size()) {
        if (m_overEdgeOf != m_overEdge || m_overEdgeBuilt != m_buildCount) {
            m_overEdgeOf    = m_overEdge;
            m_overEdgeBuilt = m_buildCount;
            m_overPieces    = edgePick(m_overEdge);
        }
        for (const EdgeRef& e : m_overPieces) DrawCylinderEx(e.a, e.b, px * 1.6f, px * 1.6f, 6, Color{120, 200, 255, 255});
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

// ---------------------------------------------------------------------------
// Repeat, and measuring from a sketch
// ---------------------------------------------------------------------------
void App::toolUsed(int id) {
    // switches, view buttons and one-time actions: nobody wants those again
    static const std::set<int> no = {25, 26, 29, 30, 46, 47, 48, 53, 63, 66, 67, 68, 69, 74, 79, 83, 84, 94, 95, 97, 101, 103, 125, 126, 127, 133, 271, 291, 292};
    if (no.count(id)) return;
    m_lastTools.erase(std::remove(m_lastTools.begin(), m_lastTools.end(), id), m_lastTools.end());
    m_lastTools.insert(m_lastTools.begin(), id);
    if (m_lastTools.size() > 12) m_lastTools.pop_back();
}

const CmdEntry* App::toolToRepeat() const {
    for (int id : m_lastTools)
        if (auto it = m_cmdIndex.find(id); it != m_cmdIndex.end() && it->second.ctx != kCtxDrawing && (it->second.ctx == kCtxSketch) == (m_mode == Mode::Sketch) && id != 27 && id != 28) return &it->second;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Several shapes at once in a sketch, and tools that wait for one
// ---------------------------------------------------------------------------
std::set<int> App::pickedShapes() const {
    std::set<int> all = m_selShapes;
    if (m_selectedShape >= 0) all.insert(m_selectedShape);
    return all;
}

void App::waitForShape(SketchWait what) {
    setSketchTool(SketchTool::Select);
    clearPicked();
    m_sketchWait = what;
    message(what == SketchWait::Offset ? "Offset: click the line or shape to go around" : what == SketchWait::Mirror ? "Mirror: click the shape to copy, or drag a box over several" : what == SketchWait::Move ? "Move: click the line or shape to move, or drag a box over several" : "Pattern: click the shape to copy, or drag a box over several");
}

// Something was selected while a tool waited for it.
void App::shapeArrived() {
    if (m_sketchWait == SketchWait::None || pickedShapes().empty()) return;
    const SketchWait what = std::exchange(m_sketchWait, SketchWait::None);
    if (what == SketchWait::Offset) offsetSelectedShape();
    else if (what == SketchWait::Mirror) startSketchMirror();
    else if (what == SketchWait::Move) startSketchMove();
    else startSketchPattern();
}

// ---------------------------------------------------------------------------
// Typing in a box: arrows, Home, End, Del and a click move the cursor
// ---------------------------------------------------------------------------
float App::caretX(const std::string& buf, float size) const {
    return textWidth(buf.substr(0, buf.size() - std::min<size_t>(m_caretBack, buf.size())), size);
}

// True when the text was changed.
bool App::typeText(int id, std::string& buf, float textX, float size, bool any) {
    const auto inside = [&](size_t at) { return at < buf.size() && ((unsigned char)buf[at] & 0xC0) == 0x80; };  // in the middle of a letter
    if (m_caretOf != id) { m_caretOf = id; m_caretBack = 0; }
    if (m_fieldFresh) m_caretBack = 0;
    m_caretBack = std::min<int>(m_caretBack, (int)buf.size());
    size_t at = buf.size() - m_caretBack;
    const std::string was = buf;
    auto hit = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
    auto clear = [&] { buf.clear(); at = 0; m_fieldFresh = false; };
    for (int ch : m_chars) {
        if (ch < 32 || (!any && ch > 126)) continue;
        if (m_fieldFresh) clear();
        int len = 0;
        const char* utf8 = CodepointToUTF8(ch, &len);
        buf.insert(at, utf8, len);
        at += len;
    }
    if (hit(KEY_BACKSPACE)) {
        if (m_fieldFresh) clear();
        else if (at > 0) {
            size_t from = at - 1;
            while (from > 0 && inside(from)) from--;
            buf.erase(from, at - from);
            at = from;
        }
    }
    if (hit(KEY_DELETE)) {
        if (m_fieldFresh) clear();
        else if (at < buf.size()) {
            size_t to = at + 1;
            while (inside(to)) to++;
            buf.erase(at, to - at);
        }
    }
    const bool fresh = m_fieldFresh;
    if (hit(KEY_LEFT)) {
        if (fresh) at = 0;
        else if (at > 0) { at--; while (at > 0 && inside(at)) at--; }
        m_fieldFresh = false;
    }
    if (hit(KEY_RIGHT)) {
        if (!fresh && at < buf.size()) { at++; while (inside(at)) at++; }
        m_fieldFresh = false;
    }
    if (IsKeyPressed(KEY_HOME)) { at = 0; m_fieldFresh = false; }
    if (IsKeyPressed(KEY_END)) { at = buf.size(); m_fieldFresh = false; }
    if (textX >= 0) {  // clicked in the box while it was open already: the cursor goes there
        const bool twice = m_boxClickOf == id && GetTime() - m_boxClickTime < 0.5;
        at = 0;
        float best = 1e30f;
        for (size_t k = 0; k <= buf.size(); k++) {
            if (inside(k)) continue;
            if (const float d = std::fabs(textWidth(buf.substr(0, k), size) - textX); d < best) { best = d; at = k; }
        }
        m_fieldFresh = twice && !buf.empty();
        if (twice) at = buf.size();
    }
    if (textX >= 0) { m_boxClickOf = id; m_boxClickTime = GetTime(); }
    m_caretBack = (int)(buf.size() - at);
    return buf != was;
}
