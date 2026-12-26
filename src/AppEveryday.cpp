// Small things that save a click or say what happened: the operation that follows the part, copying bodies,
// renaming, and messages after undo and delete.

#include "App.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <cstdlib>

namespace {
bool hasOperation(FeatureType t) {
    return t == FeatureType::Extrude || t == FeatureType::Revolve || t == FeatureType::Loft || t == FeatureType::Sweep;
}

std::string shortNumber(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3g", v);
    return buf;
}
}  // namespace

int App::workBody() const {
    for (int b : m_selBodies)
        if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), b) != m_build.bodyIds.end()) return b;
    return currentBody();
}

// As in Fusion: what stands free of the part is a body of its own, what touches it joins it, and what goes into it cuts.
// Only while the dialog of a new feature is open, and until an operation is picked by hand.
void App::chooseOperation() {
    if (m_autoOp < 0) return;
    const int at = m_doc.indexOf(m_autoOp);
    if (at < 0 || !hasOperation(m_doc.features[at].type)) { m_autoOp = -1; return; }
    Document probe = m_doc;
    probe.features.resize(at + 1);
    Feature& alone = probe.features.back();
    alone.cut  = false;
    alone.body = maxBody(alone.id) + 1;
    const BuildResult r = buildModel(probe, m_buildMemory.get());
    if (r.bodyIds.size() < 2 && !(r.bodyIds.size() == 1 && r.bodyIds[0] != alone.body)) {  // nothing else is there
        if (r.bodyIds.empty()) return;
        m_doc.features[at].cut = false;
        return;
    }
    std::set<int> skip = m_hiddenBodies;  // not what nobody can see, and not a design that is only borrowed
    for (int b : r.bodyIds)
        if (const Component* c = m_doc.componentOf(b); c && c->inserted) skip.insert(b);
    const Meeting m = meets(r, alone.body, skip);
    if (m.own <= 0) return;  // it isn't a solid yet: a number is half typed
    Feature& f = m_doc.features[at];
    const Feature* sk = m_doc.find(f.sketchId);
    const bool inward = f.type == FeatureType::Extrude && f.distance < 0 && !f.symmetric && sk && (sk->attachFeature >= 0 || sk->planeName == "Face");
    f.cut  = m.shared > 0 && (inward || m.shared > 0.5 * m.own);
    f.body = m.body ? m.body : alone.body;
}

bool App::cutsNothing(const Feature& f) {
    if (m_idleCutBuild == m_buildCount) return m_idleCut;
    m_idleCutBuild = m_buildCount;
    m_idleCut = false;
    const int at = m_doc.indexOf(f.id);
    if (at < 0 || (at < (int)m_build.errors.size() && !m_build.errors[at].empty()) || (f.extent == 2 && f.edges.empty())) return false;
    auto total = [](const BuildResult& r) {
        double v = 0;
        for (const BodyStats& b : bodyStats(r)) v += b.volume;
        return v;
    };
    const double before = total(buildModelBefore(m_doc, f.id, m_buildMemory.get()));
    if (at + 1 != (int)m_doc.features.size() && m_builtUpTo < 0) return false;  // later steps change it as well
    m_idleCut = before > 0 && std::fabs(before - total(m_build)) < std::max(1e-3, 4e-7 * before);  // (the sums round a little differently)
    return m_idleCut;
}

std::string App::operationName(const Feature& f) const {
    if (f.cut || f.type == FeatureType::Hole) return "cut";
    for (int i = 0; i < m_doc.indexOf(f.id); i++) {  // something is in that body before it?
        const Feature& o = m_doc.features[i];
        if (o.type == FeatureType::Sketch || o.type == FeatureType::Construct || o.suppressed) continue;
        if (o.type == FeatureType::Move) {
            const std::vector<int> made = moveResult(o);
            if (std::find(made.begin(), made.end(), f.body) != made.end()) return "join";
        }
        if (o.type == FeatureType::Split && o.combineOp == 0 && o.sourceId == f.body) return "join";
        if (std::max(1, o.body) == std::max(1, f.body)) return "join";
        for (const LinkPart& p : o.parts) if (p.body == f.body) return "join";
    }
    return "new body";
}

// ---------------------------------------------------------------------------
// Copying bodies, renaming
// ---------------------------------------------------------------------------
void App::copyBodies() {
    if (m_selBodies.empty()) {
        message(m_selectedFeature >= 0 ? "Ctrl+C copies bodies: click one in the view first. A step is copied with Ctrl+D."
                                       : "Nothing is selected. Click a body, then press Ctrl+C.");
        return;
    }
    m_bodyClip.assign(m_selBodies.begin(), m_selBodies.end());
    message("Copied " + bodyNames(m_bodyClip) + ". Ctrl+V puts a copy beside " + (m_bodyClip.size() > 1 ? "them." : "it."));
}

void App::pasteBodies(const std::vector<int>& bodies) {
    std::vector<int> there;
    for (int b : bodies)
        if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), b) != m_build.bodyIds.end()) there.push_back(b);
    if (there.empty()) { message("What was copied is gone. Click a body and press Ctrl+C."); return; }
    if (const Component* c = m_doc.componentOf(there[0]); c && c->inserted) {  // a linked design: one more of the whole of it
        insertAgain(c->id);
        return;
    }
    startMove(there);
    if (const Feature* f = m_doc.find(m_featureId)) {  // the copy is what comes next, not the original
        const std::vector<int> made = moveResult(*f);
        m_selBodies = {made.begin(), made.end()};
    }
    fitView();
    message("Here is the copy. Drag an arrow or type where it goes, then press Enter.");
}

bool App::startRename(const std::string& key, const std::string& name) {
    if (!m_browserKeys.count(key)) return false;
    m_renameKey      = key;
    m_renameWas      = m_renameText = m_fieldBuf = name;
    m_focusField     = kRenameField;
    m_fieldFresh     = true;
    m_fieldUndoTaken = false;
    m_focusFrame     = m_frame;
    return true;
}

void App::finishRename() {
    const std::string key = std::exchange(m_renameKey, ""), name = m_renameText;
    if (IsKeyPressed(KEY_ESCAPE) || name == m_renameWas) return;
    const int id = std::atoi(key.c_str() + 5);
    if (key.rfind("body", 0) != 0 && name.empty()) return;
    beginChange();
    if (Feature* f = key.rfind("step", 0) == 0 ? m_doc.find(id) : nullptr) f->name = name;
    if (key.rfind("body", 0) == 0) m_doc.bodyNames[id] = name;  // ("" = its number again)
    if (key.rfind("view", 0) == 0 && id < (int)m_doc.views.size()) m_doc.views[id].name = name;
    m_dirty = true;
    updateTitle();
}

// ---------------------------------------------------------------------------
// Views with a name
// ---------------------------------------------------------------------------
void App::saveView() {
    int number = 1;
    while (std::any_of(m_doc.views.begin(), m_doc.views.end(), [&](const SavedView& v) { return v.name == "View" + std::to_string(number); })) number++;
    askName("Save this view", "View" + std::to_string(number), [this](const std::string& name) -> std::string {
        if (name.empty()) return "Type a name";
        beginChange();
        m_doc.views.push_back({name, m_orbit.target(), m_orbit.yaw(), m_orbit.pitch(), m_orbit.distance()});
        m_browserFolded["Views"] = false;
        m_dirty = true;
        updateTitle();
        message("Saved " + name + ". It is under Views in the browser");
        return "";
    });
}

void App::viewMenu(int index) {
    m_ctxView  = index;
    m_ctxGroup = -1;
    m_menuItems.clear();
    m_menuItems.push_back({9866, ui::Icon::Rename, "Rename", "", true, false, ""});
    m_menuItems.push_back({9867, ui::Icon::LookAt, "Change it to how it looks now", "", true, false, ""});
    m_menuItems.push_back({9868, ui::Icon::Delete, "Delete", "", true, false, ""});
    m_menuOpen = 93;
    m_ctxPos = GetMousePosition();
    m_menuRect.x = m_ctxPos.x;
}

void App::renameSelected() {
    std::string name;
    if (Feature* f = m_doc.find(m_selectedFeature)) {
        name = f->name;
        if (startRename("step " + std::to_string(f->id), name)) return;
        m_focusField = 95;
    } else if (selectedComponent() >= 0) {
        renameComponent(selectedComponent());
        return;
    } else if (m_selBodies.size() == 1) {
        m_selectedBody = *m_selBodies.begin();
        if (startRename("body " + std::to_string(m_selectedBody), m_doc.bodyName(m_selectedBody))) return;
        m_bodyPanel = true;
        name = m_doc.bodyName(m_selectedBody);
        m_focusField = 98;
    } else {
        message(m_selBodies.empty() ? "Nothing is selected. Click a body, or a step in the timeline, then press F2 to rename it."
                                    : "Select one body to rename it.");
        return;
    }
    m_fieldBuf       = name;
    m_fieldFresh     = true;
    m_fieldUndoTaken = false;
}

// ---------------------------------------------------------------------------
// Saying what happened
// ---------------------------------------------------------------------------
void App::tellUndone(const char* what, const Document& older, const Document& newer) {
    Document a = older, b = newer;  // without the big things: they are slow to write out, and never the change itself
    for (Document* d : {&a, &b})
        for (Feature& f : d->features) { f.canvasData.clear(); f.meshVerts.clear(); f.meshTris.clear(); f.meshFaces.clear(); f.meshSurfaces.clear(); }
    for (Document* d : {&a, &b})
        for (int i = 0; i < d->sheetCount(); i++) for (DrawingPicture& p : d->sheet(i).pictures) p.data.clear();
    message(what + describeChange(a, b));
}

std::set<int> App::failedSteps() const {
    std::set<int> out;
    for (size_t i = 0; i < m_build.errors.size() && i < m_doc.features.size(); i++)
        if (!m_build.errors[i].empty()) out.insert(m_doc.features[i].id);
    return out;
}

// After a delete: what went along with it, and what no longer works without it.
void App::tellDeleted(const Document& before, const std::set<int>& failedBefore, const std::string& name, const std::set<int>& asked) {
    auto list = [](const std::vector<std::string>& names) {
        std::string out;
        for (size_t i = 0; i < names.size() && i < 3; i++) out += (i ? ", " : "") + names[i];
        return names.size() > 3 ? out + " and " + std::to_string(names.size() - 3) + " more" : out;
    };
    std::vector<std::string> gone, broken;
    for (const Feature& f : before.features)
        if (!m_doc.find(f.id) && f.name != name && !asked.count(f.id)) gone.push_back(f.name);
    for (int id : failedSteps())
        if (!failedBefore.count(id)) broken.push_back(m_doc.find(id)->name);
    std::string text = "Deleted " + name;
    if (!gone.empty()) text += ", and what was made with it: " + list(gone);
    if (!broken.empty()) text += ". Now " + list(broken) + (broken.size() > 1 ? " have" : " has") + " a problem";
    message(text + ". Ctrl+Z brings it back.");
}

std::string App::openingIn(const Feature& sketch) const {
    std::vector<Vector2> ends;
    for (const Shape& s : sketch.shapes)
        if (!s.construction && s.type == ShapeType::Polyline && !shapeClosed(s) && s.pts.size() >= 2) {
            ends.push_back(s.pts.front());
            ends.push_back(s.pts.back());
        }
    if (ends.empty()) return "";
    std::vector<Vector2> loose;  // ends that nothing else is joined to
    for (size_t i = 0; i < ends.size(); i++) {
        bool met = false;
        for (size_t k = 0; k < ends.size() && !met; k++) met = k != i && Vector2Distance(ends[i], ends[k]) < 1e-3f;
        if (!met) loose.push_back(ends[i]);
    }
    float gap = 1e30f;
    for (size_t i = 0; i < loose.size(); i++)
        for (size_t k = i + 1; k < loose.size(); k++) gap = std::min(gap, Vector2Distance(loose[i], loose[k]));
    if (gap > 1e29f) return sketch.name + " has no closed area.";
    return sketch.name + " isn't closed: there is an opening of " + shortNumber(gap) + " mm between two line ends.";
}

// ---------------------------------------------------------------------------
// Extrude on a face of the part: the same as Press pull
// ---------------------------------------------------------------------------
void App::faceUnderExtrude() {
    m_hoverFace = -1;
    const bool thread = m_newFeatureType == FeatureType::Thread;
    if ((m_newFeatureType != FeatureType::Extrude && !thread) || m_build.empty) return;
    if (m_pullBuild != m_buildCount) {  // the faces are looked up (and drawn) in here
        // (with whole faces: a round one lights up all the way round)
        m_edgeBuild = buildModelBefore(m_doc, m_builtUpTo >= 0 ? m_doc.features[m_builtUpTo].id : -1, m_buildMemory.get());
        m_pullBuild = m_buildCount;
    }
    const Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
    const TriangleHit hit = hitPart(m_edgeBuild, ray, seenOnly());
    if (hit.tri < 0) return;
    if (con::Round round; thread && !conRound(hit.tri, round)) return;
    if (const Feature* sk = m_doc.find(m_hoverSketch)) {
        Vector2 p;
        float dist;
        // a sketch that is used up and hidden doesn't shine through the part, and doesn't cover a hole that was made from it
        if (sk->id == m_pickSketch || !sk->hidden || !sk->plane.intersect(ray, p, &dist) || (!thread && dist <= hit.distance + 0.01f)) return;
        m_hoverSketch = m_hoverProfile = -1;
    }
    m_hoverFace = hit.tri;
}

float App::coarsePitch(float diameter, bool hole) {
    static const float sizes[][2] = {{2, 0.4f}, {2.5f, 0.45f}, {3, 0.5f}, {4, 0.7f}, {5, 0.8f}, {6, 1.0f}, {8, 1.25f},
                                     {10, 1.5f}, {12, 1.75f}, {14, 2.0f}, {16, 2.0f}, {20, 2.5f}, {24, 3.0f}, {30, 3.5f}};
    float pitch = 3.5f, best = 1e9f;
    if (diameter > (hole ? 26.5f : 30.0f)) return pitch;
    for (const auto& [size, step] : sizes)
        if (const float off = std::fabs((hole ? size - step : size) - diameter); off < best) { best = off; pitch = step; }
    return pitch;
}

// Fusion's way to a thread: click the rod or the hole. It gets a hidden sketch on the end of the round face, with a circle
// tied to the edge there, so that the thread follows when the rod gets thicker or moves.
bool App::threadOnRound(int tri, bool sayWhy) {
    con::Round round;
    if (tri < 0 || tri >= (int)m_edgeBuild.tris.size() || !conRound(tri, round)) return false;
    const Vector3 axis = con::steady(round.dir);
    const int body = bodyOfTri(m_edgeBuild, tri);
    const Vector3 corner = Vector3Subtract(m_edgeBuild.tris[tri].a, round.centre);
    const bool inside = Vector3DotProduct(m_edgeBuild.tris[tri].normal, Vector3Subtract(corner, Vector3Scale(axis, Vector3DotProduct(corner, axis)))) < 0;
    if (round.radius < 0.5f) { if (sayWhy) message("That is too small for a thread"); return sayWhy; }

    // It starts at the end that has a flat face: on it, or (when the end is chamfered) near it. The one that faces you, when both have.
    struct End { Vector3 at, n; int face = -1; float gap = 1e30f; bool seen = false; } ends[2];
    for (int k = 0; k < 2; k++) {
        End& e = ends[k];
        e.n  = Vector3Scale(axis, k ? -1.0f : 1.0f);
        e.at = Vector3Add(round.centre, Vector3Scale(e.n, round.half));
        e.seen = Vector3DotProduct(e.n, Vector3Subtract(m_orbit.camera().position, m_orbit.camera().target)) > 0;
        for (int t = 0; t < (int)m_edgeBuild.tris.size(); t++) {
            const Triangle3& tr = m_edgeBuild.tris[t];
            if (Vector3DotProduct(tr.normal, e.n) < 0.9999f || bodyOfTri(m_edgeBuild, t) != body) continue;
            float near = 1e30f;  // from the axis
            for (Vector3 v : {tr.a, tr.b, tr.c}) {
                const Vector3 d = Vector3Subtract(v, e.at);
                near = std::min(near, Vector3Length(Vector3Subtract(d, Vector3Scale(e.n, Vector3DotProduct(d, e.n)))));
            }
            const float off = std::fabs(Vector3DotProduct(Vector3Subtract(tr.a, e.at), e.n));
            if (near < round.radius * 1.6f + 0.1f && off < round.radius && off < e.gap - 1e-3f) { e.gap = off; e.face = t; }
        }
    }
    const bool second = std::fabs(ends[0].gap - ends[1].gap) > 0.01f ? ends[1].gap < ends[0].gap : ends[1].seen;
    const End& end = ends[second ? 1 : 0];

    Feature sk;
    sk.type   = FeatureType::Sketch;
    sk.hidden = true;
    if (end.face >= 0) {
        const Triangle3& t = m_edgeBuild.tris[end.face];
        const Vector3 on = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3);
        const int owner = end.face < (int)m_edgeBuild.triFeature.size() ? m_edgeBuild.triFeature[end.face] : -1;
        sk.plane         = planeFromFace(on, end.n);
        sk.planeName     = "Face";
        sk.attachFeature = findCapFace(m_doc, on, end.n, sk.attachCap, owner);
        sk.edges         = {{on, on, end.n, {0, 0, 0}, false}};
        const float off = Vector3DotProduct(Vector3Subtract(end.at, on), end.n);
        if (std::fabs(off) > 1e-3f) {
            sk.planeOffset  = off;
            sk.plane.origin = Vector3Add(sk.plane.origin, Vector3Scale(sk.plane.n, off));
        }
    } else {
        sk.plane = planeFromFace(end.at, end.n);
    }
    Shape c;
    bool tied = false;
    for (const PartEdge& e : edgesIn(m_edgeBuild, sk.plane, m_hiddenBodies))
        if (!tied && e.round && std::fabs(e.radius - round.radius) < 0.02f && Vector3Distance(e.centre, end.at) < 0.02f) tied = tiedShape(e, sk.plane, c);
    if (!tied) {
        c          = Shape{};
        c.type     = ShapeType::Circle;
        c.pos      = sk.plane.to2D(end.at);
        c.diameter = 2 * round.radius;
    }
    c.construction = false;

    enterModel();
    beginChange();
    sk.id   = m_doc.nextId++;
    sk.name = m_doc.newName(sk.type);
    c.id    = sk.nextShapeId++;
    sk.shapes = {c};
    addFeature(sk);
    Feature f;
    f.id           = m_doc.nextId++;
    f.type         = FeatureType::Thread;
    f.name         = m_doc.newName(f.type);
    f.sketchId     = sk.id;
    f.shapeId      = c.id;
    f.body         = body;
    f.threadOnFace = f.threadFull = true;
    f.threadInside = inside;
    f.pitch        = coarsePitch(2 * round.radius, inside);
    f.distance     = std::round(20 * round.half) / 10;
    addFeature(f);
    openTool(f.id);
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    m_focusField      = -1;
    return true;
}

bool App::pickFaceToPull() {
    if (m_newFeatureType != FeatureType::Extrude || m_hoverFace < 0) return false;
    startPressPull();
    if (!faceTool()) return false;
    m_hoverFace = hitPart(m_edgeBuild, ui::toWorldRay(GetMousePosition(), m_orbit.camera()), seenOnly()).tri;
    handleViewportClick();
    if (const Feature* f = m_doc.find(m_featureId)) focusMainField(*f);
    return true;
}

// ---------------------------------------------------------------------------
// Fillet and chamfer: how big one there is room for
// ---------------------------------------------------------------------------
float App::edgeRoom(const Feature& f) {
    if (m_roomBuild == m_buildCount) return m_room;
    m_roomBuild = m_buildCount;
    m_room = 0;
    if (f.edges.size() > 200) return 0;  // (a long curved edge: too slow to look at for every number typed)
    float room = 1e30f;
    for (const EdgeRef& e : f.edges) {
        const Vector3 along = Vector3Normalize(Vector3Subtract(e.b, e.a));
        const float turn = std::acos(Clamp(Vector3DotProduct(e.n1, e.n2), -1, 1));
        if (e.concave || turn < 0.1f || Vector3Length(e.n1) < 0.5f || Vector3Length(e.n2) < 0.5f) continue;
        const float perMm = f.edgeChamfer ? 1.0f : std::tan(turn / 2);  // how far onto the face a size of 1 mm reaches
        for (int side = 0; side < 2; side++) {
            const Vector3 n = side ? e.n2 : e.n1, other = side ? e.n1 : e.n2;
            Vector3 in = Vector3CrossProduct(n, along);  // across the face, away from the edge
            if (Vector3DotProduct(in, other) > 0) in = Vector3Negate(in);
            float wide = 0;
            for (size_t t = 0; t < m_edgeBuild.tris.size(); t++) {
                const Triangle3& q = m_edgeBuild.tris[t];
                if (Vector3DotProduct(q.normal, n) < 0.9999f || std::fabs(Vector3DotProduct(Vector3Subtract(q.a, e.a), n)) > 1e-3f || bodyOfTri(m_edgeBuild, (int)t) != f.body) continue;
                for (Vector3 p : {q.a, q.b, q.c}) wide = std::max(wide, Vector3DotProduct(Vector3Subtract(p, e.a), in));
            }
            if (wide < 1e-3f) continue;
            for (const EdgeRef& o : f.edges)  // the edge straight across takes its share of the same face
                if (std::fabs(Vector3DotProduct(Vector3Subtract(o.a, e.a), in) - wide) < 1e-2f && std::fabs(Vector3DotProduct(Vector3Subtract(o.b, e.a), in) - wide) < 1e-2f &&
                    std::fabs(Vector3DotProduct(Vector3Subtract(o.a, e.a), n)) < 1e-2f) { wide /= 2; break; }
            room = std::min(room, wide / perMm);
        }
    }
    if (room < 1e29f) m_room = room;
    return m_room;
}
