// The dialogs that work on picked faces: press pull, delete face, draft and thicken. And how far an extrude goes.
// The faces are picked on m_edgeBuild, the part as it was before the feature.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <set>

using namespace ui;

static std::string fmtAngle(float deg) { char b[32]; std::snprintf(b, sizeof(b), "%g\xC2\xB0", deg); return b; }
static std::string count(size_t n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

const Feature* App::faceTool() const {
    const Feature* f = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr;
    return f && isFaceFeature(f->type) ? f : nullptr;
}

bool App::pickingEnd() const {
    const Feature* f = m_mode == Mode::EditFeature && toolOpen() == ToolKind::None ? m_doc.find(m_featureId) : nullptr;
    return f && f->type == FeatureType::Extrude && f->extent == 2 && m_pickOneFace;
}

// ---------------------------------------------------------------------------
// Starting
// ---------------------------------------------------------------------------
void App::startFaceTool(FeatureType type, const EdgeRef* face) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_build.empty) { message("Make a solid first"); return; }
    std::vector<EdgeRef> given;  // picked before the tool was started
    int on = -1;
    const Drawn drawn = type == FeatureType::Emboss || type == FeatureType::SplitFace ? takeDrawing(type) : Drawn{};
    if (face) given = {*face};
    else if (type != FeatureType::Draft)  // (that one asks for the face that stays first)
        for (const PartPick& p : takePicks(false, true)) { given.push_back(faceRef(p)); on = p.body; }
    enterModel();
    beginChange();
    Feature f;
    f.id   = m_doc.nextId++;
    f.type = type;
    f.name = m_doc.newName(f.type);
    f.body = on >= 0 ? on : workBody();
    if (type == FeatureType::PressPull) { f.distance = 5; f.pullRound = true; }
    if (type == FeatureType::Draft) f.angle = 3;
    if (type == FeatureType::Thicken) {
        f.distance = 2;
        f.sourceId = f.body;
        f.body     = maxBody(-1) + 1;
    }
    if (type == FeatureType::Emboss) f.distance = 1;
    if (type == FeatureType::SplitFace) { f.splitBy = 2; f.moveAxis = 1; f.distance = 0; }
    if (type == FeatureType::ReplaceFace) { f.distance = 0; f.edges = {EdgeRef{}}; }  // [0]: where they go, not picked yet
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
    m_pickOneFace     = false;
    m_faceChain       = type == FeatureType::Draft || type == FeatureType::Thicken;
    const bool chain = m_faceChain;
    if (given.size() > 1) m_faceChain = false;  // these ones and no others
    for (const EdgeRef& e : given) {
        const int tri = faceTri(e, on);
        const Feature* now = m_doc.find(f.id);
        const bool has = std::any_of(now->edges.begin(), now->edges.end(), [&](const EdgeRef& o) { return tri >= 0 && wholeFace(faceTri(o, on)) == wholeFace(tri); });
        if (tri >= 0 && !has) { m_hoverFace = tri; m_pickOneFace = false; faceClick(); }
    }
    m_faceChain = chain;
    rebuild();
    if (Feature* made = m_doc.find(f.id)) focusMainField(*made);
}

void App::startPressPull() {
    if (takePicks(false, true).empty() && !takePicks(true, false).empty()) { startEdgeFillet(false); return; }  // on an edge it rounds, like in Fusion
    startFaceTool(FeatureType::PressPull);
}

// ---------------------------------------------------------------------------
// Which triangles are picked
// ---------------------------------------------------------------------------
static float distanceTo(Vector3 p, const Triangle3& t) {
    const Vector3 q = Vector3Subtract(p, Vector3Scale(t.normal, Vector3DotProduct(Vector3Subtract(p, t.a), t.normal)));
    const Vector3 corner[3] = {t.a, t.b, t.c};
    bool in = true;
    float best = 1e30f;
    for (int k = 0; k < 3; k++) {
        const Vector3 a = corner[k], ab = Vector3Subtract(corner[(k + 1) % 3], a), ap = Vector3Subtract(p, a);
        if (Vector3DotProduct(Vector3CrossProduct(ab, Vector3Subtract(q, a)), t.normal) < 0) in = false;
        const float s = Clamp(Vector3DotProduct(ap, ab) / std::max(Vector3DotProduct(ab, ab), 1e-12f), 0, 1);
        best = std::min(best, Vector3Distance(p, Vector3Add(a, Vector3Scale(ab, s))));
    }
    return in ? Vector3Distance(p, q) : best;
}

// The triangle of m_edgeBuild that a stored pick lies on (-1: none; body -1: any).
int App::faceTri(const EdgeRef& e, int body) const {
    int found = -1;
    float best = 0.02f;
    for (size_t b = 0; b < m_edgeBuild.bodyIds.size() && b < m_edgeBuild.bodyTris.size(); b++) {
        if (body >= 0 && m_edgeBuild.bodyIds[b] != body) continue;
        for (size_t k = m_edgeBuild.bodyTris[b].first; k < m_edgeBuild.bodyTris[b].second; k++) {
            const Triangle3& t = m_edgeBuild.tris[k];
            if (Vector3DotProduct(t.normal, e.n1) < 0.999f || std::fabs(Vector3DotProduct(Vector3Subtract(e.a, t.a), t.normal)) > best) continue;
            if (const float d = distanceTo(e.a, t); d < best) { best = d; found = (int)k; }
        }
    }
    if (found >= 0) return found;
    // The middle of a ring isn't on it: the face in the same plane that has its middle there. (Four screw posts of one height
    // have four rings in one plane.)
    struct Middle { Vector3 sum{0, 0, 0}; float area = 0; int tri = -1; };
    std::map<int, Middle> faces;
    for (size_t k = 0; k < m_edgeBuild.tris.size(); k++) {
        const Triangle3& t = m_edgeBuild.tris[k];
        if ((body >= 0 && bodyOfTri(m_edgeBuild, (int)k) != body) || !sameFace(e, t.a, t.normal)) continue;
        const float area = 0.5f * Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
        Middle& m = faces[wholeFace((int)k)];
        m.sum = Vector3Add(m.sum, Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), area / 3));
        m.area += area;
        if (m.tri < 0) m.tri = (int)k;
    }
    float nearest = 1e30f;
    for (const auto& [face, m] : faces)
        if (const float d = m.area > 0 ? Vector3Distance(e.a, Vector3Scale(m.sum, 1 / m.area)) : 1e29f; d < nearest) { nearest = d; found = m.tri; }
    return found;
}

int App::wholeFace(int tri) const { return tri >= 0 && tri < (int)m_edgeBuild.triFace.size() ? m_edgeBuild.triFace[tri] : -1; }

// The faces that go on smoothly from this one: a rounding and the walls it joins. Two flat ones never do.
const std::set<int>& App::chainOf(int tri) const {
    const int start = wholeFace(tri);
    if (m_chainBuild == m_edgeBuild.tris.data() && m_chainFace == start && m_chainOn == m_faceChain) return m_chain;
    m_chainBuild = m_edgeBuild.tris.data();
    m_chainFace  = start;
    m_chainOn    = m_faceChain;
    m_chain      = {start};
    if (!m_faceChain || start < 0) return m_chain;
    const FaceNeighbours next = smoothNeighbours(m_edgeBuild);
    std::vector<int> todo{start};
    while (!todo.empty()) {
        const int at = todo.back();
        todo.pop_back();
        if (auto it = next.find(at); it != next.end())
            for (int n : it->second)
                if (m_chain.insert(n).second) todo.push_back(n);
    }
    return m_chain;
}

bool App::flatFace(int tri) const {
    const int face = wholeFace(tri);
    if (face < 0) return false;
    for (size_t k = 0; k < m_edgeBuild.tris.size(); k++) {
        const Triangle3& t = m_edgeBuild.tris[k];
        if (m_edgeBuild.triFace[k] == face && Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) > 1e-4f &&
            Vector3DotProduct(t.normal, m_edgeBuild.tris[tri].normal) < 0.9999f) return false;
    }
    return true;
}

// The body the faces of the open dialog are on
static int& faceBody(Feature& f) { return f.type == FeatureType::Thicken ? f.sourceId : f.body; }

// ---------------------------------------------------------------------------
// Clicking and showing them
// ---------------------------------------------------------------------------
void App::faceClick() {
    Feature* f = m_doc.find(m_featureId);
    if (!f || m_hoverFace < 0 || m_hoverFace >= (int)m_edgeBuild.tris.size()) return;
    const Triangle3& t = m_edgeBuild.tris[m_hoverFace];
    const int body = bodyOfTri(m_edgeBuild, m_hoverFace), face = wholeFace(m_hoverFace);
    const bool flat = flatFace(m_hoverFace);
    EdgeRef pick;
    pick.a  = flat ? faceCentre(m_edgeBuild, m_hoverFace) : Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3);
    pick.n1 = t.normal;
    if (f->type == FeatureType::Extrude) {
        f->edges      = {pick};
        m_pickOneFace = false;
    } else {
        int& on = faceBody(*f);
        const bool replace = f->type == FeatureType::ReplaceFace;
        const size_t first = firstFace(*f);
        dropLostPicks(*f);
        if (replace && m_pickOneFace && first) {  // where the faces go: a face of any body
            if (!flat) { message("That face is curved. They can only go to a flat one"); return; }
            for (size_t i = first; i < f->edges.size(); i++)
                if (wholeFace(faceTri(f->edges[i], std::max(1, on))) == face) { message("That is one of the faces to move. Click the flat face they should go to"); return; }
            f->edges[0]   = pick;
            m_pickOneFace = false;
            m_dirty = true;
            rebuild();
            focusMainField(*m_doc.find(m_featureId));
            return;
        }
        if (std::max(1, on) != body) f->edges.resize(replace ? std::min(first, f->edges.size()) : 0);  // one body at a time: start over on this one
        on = body;
        if (f->edges.size() < first || (first && m_pickOneFace)) {
            if (!flat) { message("That face is curved. The one that stays has to be flat"); return; }
            if (f->edges.empty()) f->edges.push_back(pick);
            else f->edges[0] = pick;
            for (size_t i = f->edges.size(); i-- > 1;)
                if (wholeFace(faceTri(f->edges[i], body)) == face) f->edges.erase(f->edges.begin() + i);
            m_pickOneFace = false;
        } else {
            if (first && wholeFace(faceTri(f->edges[0], replace ? -1 : body)) == face) { message(replace ? "That is the face they go to. Click the ones to move" : "That is the face that stays. Click the ones that should lean"); return; }
            bool out = false;
            for (size_t i = f->edges.size(); i-- > first;)
                if (wholeFace(faceTri(f->edges[i], body)) == face) { f->edges.erase(f->edges.begin() + i); out = true; }
            // the rest of the chain goes the same way
            for (int other : chainOf(m_hoverFace)) {
                if (other == face) continue;
                int big = -1;
                float most = 0;
                for (size_t k = 0; k < m_edgeBuild.tris.size(); k++) {
                    if (m_edgeBuild.triFace[k] != other) continue;
                    const Triangle3& o = m_edgeBuild.tris[k];
                    const float size = Vector3Length(Vector3CrossProduct(Vector3Subtract(o.b, o.a), Vector3Subtract(o.c, o.a)));
                    if (size > most) { most = size; big = (int)k; }
                }
                if (big < 0) continue;
                const Triangle3& o = m_edgeBuild.tris[big];
                const bool level = flatFace(big);
                if (first && !replace && level && std::fabs(Vector3DotProduct(o.normal, f->edges[0].n1)) > 0.999f) continue;  // lies like the one that stays: can't lean
                bool had = false;
                for (size_t i = f->edges.size(); i-- > first;)
                    if (wholeFace(faceTri(f->edges[i], body)) == other) { had = true; if (out) f->edges.erase(f->edges.begin() + i); }
                if (out || had) continue;
                EdgeRef also;
                also.a  = level ? faceCentre(m_edgeBuild, big) : Vector3Scale(Vector3Add(Vector3Add(o.a, o.b), o.c), 1.0f / 3);
                also.n1 = o.normal;
                f->edges.push_back(also);
            }
            if (!out) f->edges.push_back(pick);
            if (replace && first && Vector3Length(f->edges[0].n1) < 0.5f) m_pickOneFace = true;  // the next one is where it goes
        }
    }
    m_dirty = true;
    rebuild();
    if (Feature* now = m_doc.find(m_featureId)) focusMainField(*now);
}

// The picked faces in blue and the one under the mouse in orange. They show through the part: where they were
// may be inside it now.
void App::drawPickedFaces() {
    const Feature* f = m_doc.find(m_featureId);
    if (!f || m_edgeBuild.triFace.size() != m_edgeBuild.tris.size()) return;
    const bool draft = firstFace(*f) > 0, any = f->type == FeatureType::Extrude || f->type == FeatureType::Split;
    std::vector<EdgeRef> key = f->edges;
    const int on = any ? -1 : std::max(1, f->type == FeatureType::Thicken ? f->sourceId : f->body);
    bool same = m_pickedOf == m_edgeBuild.tris.data() && key.size() == m_pickedKey.size();
    for (size_t k = 0; same && k < key.size(); k++) same = Vector3Equals(key[k].a, m_pickedKey[k].a) && Vector3Equals(key[k].n1, m_pickedKey[k].n1);
    if (!same) {
        m_pickedFaces.clear();
        m_pickedStay = -1;
        const auto gone = m_build.lostEdges.find(f->id);
        for (size_t k = 0; k < key.size(); k++) {
            bool lost = false;
            if (gone != m_build.lostEdges.end())
                for (const EdgeRef& g : gone->second) lost = lost || (Vector3Distance(g.a, key[k].a) < 1e-4f && Vector3Distance(g.n1, key[k].n1) < 1e-4f);
            const int face = lost ? -1 : wholeFace(faceTri(key[k], draft && !k && f->type == FeatureType::ReplaceFace ? -1 : on));
            if (draft && !k) m_pickedStay = face;
            else if (face >= 0) m_pickedFaces.insert(face);
        }
        m_pickedOf  = m_edgeBuild.tris.data();
        m_pickedKey = key;
    }
    const bool one = any || m_pickOneFace || (draft && f->edges.empty());
    const std::set<int> hover = m_hoverFace < 0 ? std::set<int>{} : one ? std::set<int>{wholeFace(m_hoverFace)} : chainOf(m_hoverFace);
    const Vector3 eye = m_orbit.camera().position;
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    for (size_t k = 0; k < m_edgeBuild.tris.size(); k++) {
        const int face = m_edgeBuild.triFace[k];
        const bool hot = hover.count(face) > 0, stay = face == m_pickedStay;
        if (!hot && !stay && !m_pickedFaces.count(face)) continue;
        const Triangle3& t = m_edgeBuild.tris[k];
        if (Vector3DotProduct(Vector3Subtract(eye, t.a), t.normal) <= 0) continue;  // seen from behind
        const Color c = hot ? Color{col::highlight.r, col::highlight.g, col::highlight.b, 110} : stay ? Color{60, 190, 110, 100} : Color{40, 140, 255, 100};
        DrawTriangle3D(t.a, t.b, t.c, c);
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

// ---------------------------------------------------------------------------
// The dialogs
// ---------------------------------------------------------------------------
bool App::drawFaceDialog(Feature* f) {
    const bool replace = f->type == FeatureType::ReplaceFace;
    const size_t first = firstFace(*f), n = f->edges.size() > first ? f->edges.size() - first : 0;
    const std::string shown = count(n, "face");
    auto facesSlot = [&](const char* label) {
        const int hit = panelPick(label, n > 0, !m_pickOneFace && !pickingDrawing() && f->edges.size() >= first, false, shown.c_str());
        if (hit) m_pickOneFace = m_drawPick = false;
        if (hit == 2) { f->edges.resize(first); m_dirty = true; rebuild(); }
    };
    if (f->type == FeatureType::Emboss) panelDrawing(f, "Drawing");
    if (first && !replace) {
        const int hit = panelPick("Face that stays", !f->edges.empty(), f->edges.empty() || m_pickOneFace, false, "1 face");
        if (hit == 1) m_pickOneFace = true;
        if (hit == 2) { f->edges.clear(); m_pickOneFace = false; m_dirty = true; rebuild(); }
    }
    facesSlot(replace ? "Faces to move" : first ? "Faces that lean" : "Faces");
    panelCheck("Tangent chain", m_faceChain);
    const char* hint = "";
    switch (f->type) {
    case FeatureType::PressPull:
        panelNumber(1, "Distance (mm)", f->distance);
        if (panelCheck("Edges follow", f->pullRound)) { m_dirty = true; rebuild(); }
        hint = "More than 0 pulls the faces out, less than 0 pushes them in. On a hole: more than 0 makes it smaller.";
        break;
    case FeatureType::Draft:
        panelNumber(1, "Angle (deg)", f->angle);
        if (panelButton("Lean the other way")) { f->angle = -f->angle; f->exprs.erase("angle"); m_dirty = true; rebuild(); }
        hint = "The part keeps its size at the green face. More than 0 makes it narrower away from there, less than 0 wider.";
        break;
    case FeatureType::Thicken:
        panelNumber(1, "Thickness (mm)", f->distance);
        if (panelButton("Flip direction")) { f->distance = -f->distance; f->exprs.erase("distance"); m_dirty = true; rebuild(); }
        panelOperation(f);
        hint = "A plate of even thickness on the faces, curved ones too. Less than 0 goes into the part.";
        break;
    case FeatureType::Emboss: {
        panelNumber(1, f->cut ? "Depth (mm)" : "Height (mm)", f->distance);
        int sunk = f->cut ? 1 : 0;
        if (panelToggle("Kind", "Raised", "Sunk", sunk)) { f->cut = sunk == 1; m_dirty = true; rebuild(); }
        bool wound = !f->straight;
        if (panelCheck("Wrap round curves", wound); wound == f->straight) { f->straight = !wound; m_dirty = true; rebuild(); }
        hint = f->straight ? "The drawing goes straight onto the face, so on a round one it gets longer towards the sides."
                           : "On a round face the drawing is wrapped like a label and keeps its lengths. Draw it on a plane beside the part.";
        break;
    }
    case FeatureType::SplitFace:
        panelSplitWith(f);
        hint = "Puts a line on the faces, so that each side can be pulled, coloured or leaned on its own. The shape stays the same.";
        break;
    case FeatureType::ReplaceFace: {
        int way = 0;
        const int was = f->conId;
        if (panelCon(*f, "Go to", {"A flat face"}, way, f->conId, ConGeom::Plane)) {
            if (was < 0 && f->conId >= 0 && !f->edges.empty()) f->edges.erase(f->edges.begin());
            if (was >= 0 && f->conId < 0) f->edges.insert(f->edges.begin(), EdgeRef{});
            m_pickOneFace = f->conId < 0;
            rebuild();
        }
        if (firstFace(*f)) {
            const bool there = !f->edges.empty() && Vector3Length(f->edges[0].n1) > 0.5f;
            const int hit = panelPick("Face", there, m_pickOneFace, false, "1 face");
            if (hit) m_pickOneFace = true;
            if (hit == 2) { f->edges[0] = EdgeRef{}; m_dirty = true; rebuild(); }
        }
        panelNumber(1, "Offset (mm)", f->distance);
        hint = "The faces are moved until they lie in the plane of the green face, or a construction plane, and the part is filled or cut on the way.";
        break;
    }
    default:
        hint = "Holes, pockets, posts, roundings and bevels: click all their faces. The faces around them are carried on until they meet.";
        break;
    }
    if (float dia = 0, now = 0; f->type == FeatureType::PressPull && n == 1 && roundPick(*f, dia, now)) {
        const std::string t = "Diameter " + fmt(dia) + " mm, now " + (now > 0 ? fmt(now) + " mm" : std::string("closed"));
        panelText(t.c_str(), col::text);
    }
    panelText(hint, col::subtle);
    panelLostPicks(*f);
    const int idx = m_doc.indexOf(f->id);
    if (n && !(f->type != FeatureType::PressPull && cantFinish()[0]) && idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty() && !m_build.lostEdges.count(f->id)) panelText(m_build.errors[idx].c_str(), problemColor(idx));
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

// Is the one picked face round? Its diameter before and after.
bool App::roundPick(const Feature& f, float& before, float& after) {
    if (m_roundOf != m_edgeBuild.tris.data() || !Vector3Equals(m_roundAt, f.edges[0].a)) {
        m_roundOf  = m_edgeBuild.tris.data();
        m_roundAt  = f.edges[0].a;
        m_roundDia = 0;
        const int tri = faceTri(f.edges[0], std::max(1, f.body));
        m_conBodies.clear();
        con::Round r;
        if (tri >= 0 && !flatFace(tri) && conRound(tri, r)) {
            const Vector3 out = Vector3Subtract(f.edges[0].a, r.centre), flat = Vector3Subtract(out, Vector3Scale(r.dir, Vector3DotProduct(out, r.dir)));
            m_roundDia = 2 * r.radius * (Vector3DotProduct(flat, f.edges[0].n1) < 0 ? -1.0f : 1.0f);  // less than 0: a hole
        }
    }
    if (m_roundDia == 0) return false;
    before = std::fabs(m_roundDia);
    after  = before + (m_roundDia < 0 ? -2 : 2) * f.distance;
    return true;
}

// The top of the extrude dialog: where it starts, which way, and how far
void App::panelExtent(Feature* f) {
    static const char* kExtents[] = {"Distance", "To a face", "Through all"};
    const int order[] = {0, 2, 1};
    const int was = f->extent == 1 ? 2 : f->extent == 2 ? 1 : 0;
    if (const int now = panelDrop("Extent", {kExtents[0], kExtents[1], kExtents[2]}, was); now != was) {
        f->extent = order[now];
        if (std::exchange(m_throughOp, -1) == f->id) {
            m_autoOp = f->id;
            if (!f->exprs.count("distance")) f->distance = m_throughWas;
        }
        m_pickOneFace = f->extent == 2;
        if (f->extent == 2) {
            f->symmetric = false;
            m_edgeBuild  = buildModelBefore(m_doc, f->id, m_buildMemory.get());
            m_pickedOf   = nullptr;
        } else f->edges.clear();
        if (f->extent == 1 && m_autoOp == f->id && !m_build.bodyIds.empty() && m_doc.indexOf(f->id) > 1) {  // through everything: a hole, until something else is picked
            m_autoOp = -1;
            m_throughOp  = f->id;
            m_throughWas = f->distance;
            if (f->body > maxBody(f->id)) f->body = std::min(maxBody(f->id), currentBody());
            const Feature* sk = m_doc.find(f->sketchId);
            if (maxBody(f->id) > 0) f->cut = true;
            if (f->cut && sk && sk->planeName == "Face" && f->distance > 0 && !f->exprs.count("distance")) f->distance = -f->distance;
        }
        m_dirty = true;
        rebuild();
        focusMainField(*f);
    }
    if (f->extent == 2) {
        const int hit = panelPick("Ends at", !f->edges.empty(), m_pickOneFace, m_build.lostEdges.count(f->id) > 0, "1 face");
        if (hit) m_pickOneFace = true;
        if (hit == 2) { f->edges.clear(); m_dirty = true; rebuild(); }
    }
    std::vector<std::string> ways = {"One side", "Two sides"};
    if (f->extent == 0) ways.push_back("Symmetric");
    const int dir = f->symmetric ? (f->extent == 0 ? 2 : 1) : f->twoSides ? 1 : 0;
    if (const int now = panelDrop("Direction", ways, dir); now != dir) {
        f->symmetric = now == 2;
        f->twoSides  = now == 1;
        m_dirty = true;
        rebuild();
    }
    if (f->extent == 0) panelNumber(1, "Distance (mm)", f->distance);
    if (f->twoSides && f->extent != 1) panelNumber(2401, f->extent == 0 ? "Other side (mm)" : "Back (mm)", f->distance2);
    panelNumber(2400, "Start offset", f->startOffset);
    if (!f->symmetric && f->extent != 2 && !(f->extent == 1 && f->twoSides) && panelButton("Flip direction")) {
        f->distance = -f->distance;
        f->exprs.erase("distance");
        m_dirty = true;
        rebuild();
    }
}

// One line about it, for the panel of a selected step
std::string App::faceSummary(const Feature& f) const {
    const size_t n = f.edges.size();
    const std::string of = " of " + m_doc.bodyName(std::max(1, f.type == FeatureType::Thicken ? f.sourceId : f.body));
    switch (f.type) {
    case FeatureType::PressPull: return (f.distance >= 0 ? "Pull " : "Push ") + count(n, "face") + of + " " + fmt(std::fabs(f.distance)) + " mm";
    case FeatureType::DeleteFace: return "Takes " + count(n, "face") + of + " away and closes the part";
    case FeatureType::Draft: return "Leans " + count(n ? n - 1 : 0, "face") + of + " by " + fmtAngle(f.angle);
    case FeatureType::Thicken: return "A " + fmt(std::fabs(f.distance)) + " mm plate on " + count(n, "face") + of + (f.cut ? " (cut)" : "");
    case FeatureType::Emboss: {
        const Feature* sk = m_doc.find(f.sketchId);
        return (sk ? sk->name : std::string("?")) + (f.cut ? " sunk " : " raised ") + fmt(f.distance) + " mm on " + count(n, "face") + of;
    }
    case FeatureType::SplitFace: return "Splits " + count(n, "face") + of;
    case FeatureType::ReplaceFace: {
        const Feature* plane = m_doc.find(f.conId);
        return "Moves " + count(n > firstFace(f) ? n - firstFace(f) : 0, "face") + of + " to " + (f.conId < 0 ? "another face" : plane ? plane->name : "a deleted plane") + (f.distance ? ", " + fmt(f.distance) + " mm off" : "");
    }
    default: return "";
    }
}

std::string App::faceHint() const {
    const Feature* f = faceTool();
    if (!f) return "";
    const std::string end = " Enter: OK, Esc: cancel.";
    switch (f->type) {
    case FeatureType::PressPull: return "Click faces, flat or curved (click again to take one out). Type how far to pull them out; below 0 pushes them in." + end;
    case FeatureType::DeleteFace: return "Click the faces to take away, flat or curved. Click again to keep one." + end;
    case FeatureType::Draft: return (f->edges.empty() || m_pickOneFace ? "Click the flat face where the part keeps its size." : "Click the faces that should lean and type the angle.") + end;
    default: return "Click faces, flat or curved, and type how thick the plate gets." + end;
    }
}
