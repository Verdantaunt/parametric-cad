// Putting parts together: inserting designs as components, dragging them around, locking one in place, joints that
// show where the part will go, and the warning when parts run into each other.

#include "App.h"
#include "FileDialog.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {

void growBox(const BuildResult& r, size_t index, Vector3& lo, Vector3& hi) {
    for (size_t t = r.bodyTris[index].first; t < r.bodyTris[index].second; t++)
        for (Vector3 v : {r.tris[t].a, r.tris[t].b, r.tris[t].c}) { lo = Vector3Min(lo, v); hi = Vector3Max(hi, v); }
}

float& axisOf(Vector3& v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; }
float  axisOf(const Vector3& v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; }

const Color kClash = {230, 60, 45, 255};
const Color kHoldDot = {250, 250, 250, 255};

}  // namespace

// ---------------------------------------------------------------------------
// Components: names, selecting, making, locking
// ---------------------------------------------------------------------------
std::string App::partName(int body) const {
    const Component* c = m_doc.componentOf(body);
    return c ? c->name : m_doc.bodyName(body);
}

std::string App::lockedPart(const std::vector<int>& bodies) const {
    for (int b : bodies)
        if (const Component* c = m_doc.componentOf(b); c && c->fixed) return c->name;
    return "";
}

int App::selectedComponent() const {
    if (m_selBodies.empty()) return -1;
    const Component* c = m_doc.componentOf(*m_selBodies.begin());
    if (!c) return -1;
    std::set<int> all;
    for (int b : c->bodies)
        if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), b) != m_build.bodyIds.end()) all.insert(b);
    return all == m_selBodies ? c->id : -1;
}

// A click in the view takes the whole component; one body of it can be picked in the browser.
void App::selectPart(int body, bool add) {
    std::vector<int> all = m_doc.together(body);
    bool was = m_selBodies.count(body) > 0;
    if (!add) m_selBodies.clear();
    for (int b : all) {
        if (std::find(m_build.bodyIds.begin(), m_build.bodyIds.end(), b) == m_build.bodyIds.end()) continue;
        if (add && was) m_selBodies.erase(b);
        else m_selBodies.insert(b);
    }
    m_selectedBody = body;
    m_selectedFeature = -1;
}

Avail App::needComponent() const {
    return Avail(!m_selBodies.empty() && m_doc.componentOf(*m_selBodies.begin()), "Works on a component: click one in the view first. (Insert a design, or make one from bodies.)");
}

void App::makeComponent() {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_selBodies.empty()) { message("Select the bodies that belong together first (Shift+click adds one)"); return; }
    for (int b : m_selBodies)
        if (const Component* c = m_doc.componentOf(b); c && c->inserted) { message(c->name + " is a component already"); return; }
    beginChange();
    int n = 1;
    auto taken = [&](const std::string& name) {
        for (const Component& c : m_doc.components) if (c.name == name) return true;
        return false;
    };
    while (taken("Component" + std::to_string(n))) n++;
    Component made;
    made.id = m_doc.nextId++;
    made.name = "Component" + std::to_string(n);
    made.bodies.assign(m_selBodies.begin(), m_selBodies.end());
    for (Component& c : m_doc.components)  // (bodies leave the component they were in)
        c.bodies.erase(std::remove_if(c.bodies.begin(), c.bodies.end(), [&](int b) { return m_selBodies.count(b) > 0; }), c.bodies.end());
    m_doc.components.push_back(made);
    rebuild();
    message("Made " + made.name + ". Drag it to move it, right-click it in the browser to give it a name.");
}

void App::takeApart(int id) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    Component* c = m_doc.component(id);
    if (!c) return;
    beginChange();
    c = m_doc.component(id);
    std::string name = c->name;
    bool linked = c->inserted;
    if (Feature* f = m_doc.find(id); linked && f) { f->linkPath.clear(); f->linkRel.clear(); f->linkStamp = 0; }
    m_doc.components.erase(std::remove_if(m_doc.components.begin(), m_doc.components.end(), [&](const Component& k) { return k.id == id; }), m_doc.components.end());
    rebuild();
    message(name + (linked ? " is loose bodies now, and no longer follows its file" : " is loose bodies now"));
}

void App::renameComponent(int id) {
    const Component* c = m_doc.component(id);
    if (!c) return;
    askName("Rename component", c->name, [this, id](const std::string& to) -> std::string {
        if (to.empty()) return "Type a name";
        Component* k = m_doc.component(id);
        if (!k) return "";
        beginChange();
        k = m_doc.component(id);
        for (int b : k->bodies)  // a body that was called after it
            if (auto n = m_doc.bodyNames.find(b); n != m_doc.bodyNames.end() && n->second == k->name) n->second = to;
        if (Feature* f = m_doc.find(id); f && k->inserted) f->name = to;
        k->name = to;
        m_dirty = true;
        updateTitle();
        return "";
    });
}

void App::removeComponent(int id) {
    const Component* c = m_doc.component(id);
    if (!c) return;
    if (m_mode == Mode::EditFeature) finishFeature(true);
    std::string name = c->name;
    beginChange();
    Document next = m_doc;
    deleteComponent(next, id);
    showVersion(std::move(next));
    m_selBodies.clear();
    m_selectedFeature = -1;
    enterModel();
    rebuild();
    message("Deleted " + name + ". Ctrl+Z brings it back.");
}

void App::lockComponent(int id) {
    if (!m_doc.component(id)) return;
    beginChange();
    Component* c = m_doc.component(id);
    c->fixed = !c->fixed;
    m_dirty = true;
    updateTitle();
    message(c->name + (c->fixed ? " is locked in place. In a joint the other part comes to it." : " can be moved again"));
}

// ---------------------------------------------------------------------------
// Inserting designs
// ---------------------------------------------------------------------------
void App::insertMenu() {
    scanLibrary(true);
    clearActions();
    std::vector<lib::Model> list;
    std::string project = openProject();
    auto add = [&](const lib::Model& m) {
        if (lib::samePath(m.path, m_path)) return;
        for (const lib::Model& o : list) if (o.path == m.path) return;
        list.push_back(m);
    };
    if (const lib::Project* p = m_lib.project(project)) for (const lib::Model& m : p->models) add(m);  // what belongs to this first
    for (const lib::Model& m : m_lib.models()) add(m);
    size_t room = (size_t)std::max(3.0f, std::min(14.0f, (ui::screenH() - kToolbarH - 110) / 30));
    for (const lib::Model& m : list) {
        if (m_menuItems.size() >= room) break;
        addAction(Icon::Component, fit(m.name, 230, 13), [this, p = m.path] { insertFromLibrary(p); }, true, m.project == project ? "" : fit(m.project, 110, 13));
    }
    addAction(Icon::Open, "From a file...", [this] { importFile(); });
    addAction(Icon::Data, "Show the data panel, to drag from", [this] { if (!m_dataOpen) toggleDataPanel(); }, !m_dataOpen, "", false, "It is showing already: drag a model from it into the view.");
    openActions(GetMousePosition().x - 20, (float)kToolbarH);
}

void App::insertAgain(int id) {
    const Component* c = m_doc.component(id);
    const Feature* f = m_doc.find(id);
    if (!c || !f || !c->inserted) return;
    insertComponent(componentFile(*f, m_path));
}

void App::insertComponent(const std::string& given, std::optional<Vector3> at) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    std::string path = given.empty() ? openFileDialog("ParametricCAD design", "pcad") : given;
    if (path.empty()) return;
    if (!m_path.empty() && lib::samePath(path, m_path)) { message("A design can't hold itself"); return; }
    ComponentData data;
    std::string err;
    if (!componentData(path, data, err)) { message("Can't insert that design: " + err); return; }
    enterModel();
    beginChange();
    Feature f;
    f.id        = m_doc.nextId++;
    f.type      = FeatureType::Import;
    std::string base = lib::stem(path);
    int n = 1;
    auto taken = [&](const std::string& name) {
        for (const Component& c : m_doc.components) if (c.name == name) return true;
        return false;
    };
    while (taken(base + ":" + std::to_string(n))) n++;
    f.name      = base + ":" + std::to_string(n);
    f.meshFile  = lib::fileName(path);
    f.meshPlace = false;
    f.angle     = 0;
    f.linkPath  = path;
    f.linkRel   = componentRelPath(path, m_path);
    f.linkStamp = fileStamp(path);
    fillComponent(m_doc, f, data, true);
    if (at) {
        f.move = {std::round(at->x - (data.lo.x + data.hi.x) / 2), at->y - data.lo.y, std::round(at->z - (data.lo.z + data.hi.z) / 2)};
    } else if (!m_build.empty) {  // beside what is there, if it would end up inside it
        bool meets = false;
        for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
            Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
            growBox(m_build, i, lo, hi);
            meets = meets || (lo.x < data.hi.x && hi.x > data.lo.x && lo.y < data.hi.y && hi.y > data.lo.y && lo.z < data.hi.z && hi.z > data.lo.z);
        }
        if (meets) f.move.x = std::ceil(m_build.boundsMax.x - data.lo.x + std::max(5.0f, (data.hi.x - data.lo.x) * 0.15f));
    }
    addFeature(f);
    bool first = m_build.empty;
    rebuild();
    if (first || !at) fitView();
    m_selBodies.clear();
    for (const LinkPart& p : f.parts) m_selBodies.insert(p.body);
    m_selectedBody = f.body;
    m_selectedFeature = -1;
    if (first) m_designTab = 1;
    message("Inserted " + f.name + ". Drag it where you want it, or press J to join it to another part.");
}

// A model dragged from the data panel: where it would land, on top of what is under the mouse or on the ground
bool App::dropSpot(Vector3& at) const {
    Vector2 m = GetMousePosition();
    if (m.x <= std::max((float)kViewLeft, (float)kDataW) || m.x >= ui::screenW() || m.y <= kToolbarH || m.y >= ui::screenH() - kStatusH) return false;
    Ray ray = ui::toWorldRay(m, m_orbit.camera());
    if (!m_build.empty)
        if (TriangleHit hit = hitPart(m_build, ray, seenOnly())) { at = hit.point; return true; }
    if (std::fabs(ray.direction.y) < 1e-4f) { at = {0, 0, 0}; return true; }
    float t = -ray.position.y / ray.direction.y;
    if (t < 0 || t > 1e5f) { at = {0, 0, 0}; return true; }
    at = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
    at.y = 0;
    return true;
}

void App::dragFromPanel() {
    if (m_dragModel.empty() || m_home) return;
    if (!m_dragLive && IsMouseButtonDown(MOUSE_BUTTON_LEFT) && Vector2Distance(GetMousePosition(), m_dragStart) > 6) m_dragLive = true;
    bool let = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    if (m_dragLive) {
        Vector3 at;
        bool over = dropSpot(at);
        Vector2 m = GetMousePosition();
        if (!over) {  // still on the panel: its name goes with the mouse
            std::string s = lib::stem(m_dragModel);
            Rectangle r = {m.x + 12, m.y + 8, textWidth(s, 14, Weight::Bold) + 42, 28};
            DrawRectangleRec(r, col::panel);
            DrawRectangleLinesEx(r, 1, col::accent);
            icon(Icon::Component, {r.x + 6, r.y + 5, 18, 18}, col::text);
            text(s, r.x + 32, r.y + 6, 14, col::text, Weight::Bold);
        }
        if (over && let) later([this, path = m_dragModel, at] { insertComponent(path, at); });
    }
    if (let || !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        m_dragModel.clear();
        m_dragLive = false;
    }
}

void App::drawDropGhost() {
    Vector3 at;
    if (!m_dragLive || m_home || m_dragModel.empty() || !dropSpot(at)) return;
    if (m_dropPath != m_dragModel) {
        if (m_dropMesh.loaded) UnloadModel(m_dropMesh.model);
        m_dropMesh = PartMesh{};
        m_dropPath = m_dragModel;
        ComponentData data;
        std::string err;
        if (!componentData(m_dragModel, data, err)) return;  // (dropping it says why)
        m_dropLo = data.lo;
        m_dropHi = data.hi;
        std::vector<Triangle3> tris;
        auto corner = [&](uint32_t i) { return Vector3{data.verts[3 * i], data.verts[3 * i + 2], -data.verts[3 * i + 1]}; };
        for (size_t k = 0; k + 2 < data.tris.size(); k += 3) {
            Triangle3 t;
            t.a = corner(data.tris[k]); t.b = corner(data.tris[k + 1]); t.c = corner(data.tris[k + 2]);
            t.normal = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
            tris.push_back(t);
        }
        uploadPart(m_dropMesh, tris, m_shader);
    }
    if (!m_dropMesh.loaded) return;
    Model m = m_dropMesh.model;
    m.transform = MatrixTranslate(std::round(at.x - (m_dropLo.x + m_dropHi.x) / 2), at.y - m_dropLo.y, std::round(at.z - (m_dropLo.z + m_dropHi.z) / 2));
    DrawModel(m, {0, 0, 0}, 1.0f, Fade(ColorLerp(col::part, col::accent, 0.35f), 0.7f));
}

// ---------------------------------------------------------------------------
// Dragging parts
// ---------------------------------------------------------------------------
// Bodies of a component, and parts that are joined to something. (A loose body stays where it was drawn: Move does that.)
bool App::canDrag(int body) const {
    if (body < 0 || m_explodeOn || m_motionPlaying || m_gravityOn || m_stressOpen) return false;
    if (m_doc.componentOf(body) || placingJoint(m_doc, m_build, body)) return true;
    for (int b : m_build.bodyIds)
        if (const Feature* j = placingJoint(m_doc, m_build, b); j && j->sourceId == body) return true;
    return false;
}

void App::startPartDrag() {
    PartDrag& d = m_partDrag;
    // A joint with motion under it (its own, or that of what it sits on) decides how the part can move.
    d.driver = -1;
    int at = d.body;
    for (int depth = 0; depth < 32; depth++) {
        const Feature* j = placingJoint(m_doc, m_build, at);
        if (!j) break;
        if (j->motion) {
            for (int k = 0; k < 8 && j->linkJoint >= 0; k++) {
                const Feature* o = m_doc.find(j->linkJoint);
                if (!o || !o->motion) break;
                j = o;
            }
            d.driver = j->id;
            d.value = m_studyOpen && m_jointValues.count(j->id) ? m_jointValues.at(j->id) : jointRest(*j);
            break;
        }
        at = j->sourceId;
    }
    if (m_studyOpen && d.driver < 0) { message("Only parts on a moving joint can be dragged in the motion study"); d.body = -1; return; }
    if (d.driver >= 0) {
        for (int b : m_build.bodyIds)
            if (const Feature* j = placingJoint(m_doc, m_build, b); j && (j->id == d.driver || j->linkJoint == d.driver)) {
                if (std::find(d.bodies.begin(), d.bodies.end(), b) == d.bodies.end()) d.bodies.push_back(b);
                for (int k : carriedBodies(m_doc, m_build, b))
                    if (std::find(d.bodies.begin(), d.bodies.end(), k) == d.bodies.end()) d.bodies.push_back(k);
            }
    } else {
        d.bodies = joinedBodies(m_doc, m_build, d.body);
        if (std::string lock = lockedPart(d.bodies); !lock.empty()) {
            message(lock == partName(d.body) ? lock + " is locked in place. Right-click it to unlock it." : partName(d.body) + " is joined to " + lock + ", which is locked in place");
            d.body = -1;
            return;
        }
    }
    d.lo = {1e30f, 1e30f, 1e30f};
    d.hi = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        if (std::find(d.bodies.begin(), d.bodies.end(), m_build.bodyIds[i]) != d.bodies.end()) { growBox(m_build, i, d.lo, d.hi); continue; }
        if (m_hiddenBodies.count(m_build.bodyIds[i])) continue;
        Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
        growBox(m_build, i, lo, hi);
        d.others.push_back({lo, hi});
    }
    d.live = true;
    d.up = false;
    d.from = {1e30f, 0, 0};
    if (!m_selBodies.count(d.body)) selectPart(d.body, false);
    m_bodyPanel = false;
}

void App::updatePartDrag() {
    PartDrag& d = m_partDrag;
    if (!d.live) return;
    if (m_mode != Mode::Model) { endPartDrag(false); return; }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { endPartDrag(true); return; }
    const Camera& cam = m_orbit.camera();
    Ray ray = ui::toWorldRay(GetMousePosition(), cam);
    bool fine = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT), shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    if (d.driver >= 0) {
        const Feature* j = m_doc.find(d.driver);
        if (!j) { endPartDrag(false); return; }
        // the value that brings the spot that was taken hold of nearest to the mouse
        JointValues values = m_studyOpen ? m_jointValues : JointValues{};
        Vector2 mouse = GetMousePosition();
        auto miss = [&](float v) {
            values[d.driver] = v;
            return Vector2Distance(ui::toScreen(Vector3Transform(d.grab, bodyMotion(m_doc, m_build, d.body, values)), cam), mouse);
        };
        float lo = std::min(j->motionMin, j->motionMax), hi = std::max(j->motionMin, j->motionMax);
        float v = std::clamp(d.value, lo, hi), step = std::max((hi - lo) / 16, 1e-3f), best = miss(v);
        for (int k = 0; k < 60 && step > 0.02f; k++) {
            float a = std::clamp(v - step, lo, hi), b = std::clamp(v + step, lo, hi), ma = miss(a), mb = miss(b);
            if (ma < best && ma <= mb) { v = a; best = ma; }
            else if (mb < best) { v = b; best = mb; }
            else step *= 0.5f;
        }
        d.value = fine ? v : std::clamp(std::round(v), lo, hi);
        if (m_studyOpen) d.value = clampJoint(*j, d.value);
        if (m_studyOpen) m_jointValues[d.driver] = d.value;
    } else {
        // Along the ground; with a view from the side, along the wall facing you. Shift: up and down.
        Vector3 look = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
        Vector3 now = d.grab;
        if (shift != d.up || d.from.x > 1e29f) { d.base = d.by; d.from = {1e30f, 0, 0}; d.up = shift; }
        Vector3 hold = Vector3Add(d.grab, d.base);
        bool ok = true;
        if (d.up) {
            // the spot on the upright line through where it is held, nearest to the mouse's ray
            Vector3 u = {0, 1, 0}, w = Vector3Subtract(hold, ray.position);
            float b = Vector3DotProduct(u, ray.direction), den = 1 - b * b;
            ok = den > 0.01f;
            if (ok) now = Vector3Add(hold, Vector3Scale(u, (b * Vector3DotProduct(ray.direction, w) - Vector3DotProduct(u, w)) / den));
        } else {
            Vector3 n = std::fabs(look.y) > 0.3f ? Vector3{0, 1, 0} : std::fabs(look.x) > std::fabs(look.z) ? Vector3{1, 0, 0} : Vector3{0, 0, 1};
            float den = Vector3DotProduct(ray.direction, n);
            ok = std::fabs(den) > 0.02f;
            float t = ok ? Vector3DotProduct(Vector3Subtract(hold, ray.position), n) / den : 0;
            ok = ok && t > 0 && t < 1e5f;
            if (ok) now = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
        }
        if (ok) {
            if (d.from.x > 1e29f) d.from = now;
            Vector3 by = Vector3Add(d.base, Vector3Subtract(now, d.from));
            d.flush = 0;
            if (!fine) {
                float grid = pixelSize() < 0.04f ? 0.1f : 1.0f, reach = pixelSize() * 9;
                for (int k = 0; k < 3; k++) {
                    float& v = axisOf(by, k);
                    if (std::fabs(v - axisOf(d.base, k)) < 1e-4f) continue;  // it doesn't go this way now
                    float free = v, best = reach;
                    v = std::round(v / grid) * grid;
                    auto snap = [&](float to, float side) {  // this side of the part level with that
                        if (float off = std::fabs(side + free - to); off < best) { best = off; v = to - side; d.flush |= 1 << k; }
                    };
                    for (const auto& [lo, hi] : d.others) {
                        bool near = true;  // only what it is beside or over
                        for (int o = 0; o < 3; o++)
                            if (o != k) near = near && axisOf(d.lo, o) + axisOf(by, o) < axisOf(hi, o) + 40 * reach && axisOf(d.hi, o) + axisOf(by, o) > axisOf(lo, o) - 40 * reach;
                        if (!near) continue;
                        for (float to : {axisOf(lo, k), axisOf(hi, k)}) { snap(to, axisOf(d.lo, k)); snap(to, axisOf(d.hi, k)); }
                        snap((axisOf(lo, k) + axisOf(hi, k)) / 2, (axisOf(d.lo, k) + axisOf(d.hi, k)) / 2);
                    }
                    if (k == 1) snap(0, d.lo.y);  // the ground
                }
            }
            d.by = by;
        }
    }
    // what it runs into. A heavy part is only looked at now and then.
    if (m_warnCollisions && (Vector3Distance(d.by, d.hitBy) > 1e-4f || d.value != d.hitValue) && GetTime() - d.hitAt > d.hitCost * 5) {
        double t0 = GetTime();
        d.hitBy = d.by;
        d.hitValue = d.value;
        d.hits.clear();
        if (d.driver < 0) d.hits = bodiesHit(m_build, d.bodies, dragMatrix(d.body));
        else for (int b : d.bodies)
            for (int h : bodiesHit(m_build, {b}, dragMatrix(b)))
                if (std::find(d.bodies.begin(), d.bodies.end(), h) == d.bodies.end()) d.hits.push_back(h);
        auto fineWith = [&](int h) {
            for (auto [a, b] : m_doc.okTouch)
                if ((a == h && std::find(d.bodies.begin(), d.bodies.end(), b) != d.bodies.end()) || (b == h && std::find(d.bodies.begin(), d.bodies.end(), a) != d.bodies.end())) return true;
            return false;
        };
        d.hits.erase(std::remove_if(d.hits.begin(), d.hits.end(), fineWith), d.hits.end());
        d.hitAt = GetTime();
        d.hitCost = d.hitAt - t0;
    }
}

Matrix App::dragMatrix(int body) const {
    const PartDrag& d = m_partDrag;
    if (!d.live) return MatrixIdentity();
    if (d.driver < 0) return std::find(d.bodies.begin(), d.bodies.end(), body) == d.bodies.end() ? MatrixIdentity() : MatrixTranslate(d.by.x, d.by.y, d.by.z);
    return bodyMotion(m_doc, m_build, body, {{d.driver, d.value}});
}

void App::endPartDrag(bool keep) {
    PartDrag d = m_partDrag;
    m_partDrag = PartDrag{};
    if (!d.live || !keep || m_studyOpen) return;  // (in the motion study the joint just stays there)
    if (d.driver >= 0) {
        const Feature* j = m_doc.find(d.driver);
        if (!j || std::fabs(d.value - jointRest(*j)) < 1e-4f) return;
        beginChange();
        Feature& f = *m_doc.find(d.driver);
        (f.motion == 2 ? f.distance : f.motion == 3 ? f.hingeAngle : f.angle) = d.value;
        f.exprs.erase(f.motion == 2 ? "distance" : f.motion == 3 ? "hingeAngle" : "angle");
    } else {
        if (Vector3Length(d.by) < 1e-4f) return;
        beginChange();
        size_t before = m_doc.features.size();
        placeBodies(m_doc, d.bodies, d.by, m_rollback);
        if (m_rollback >= 0 && m_doc.features.size() > before) m_rollback = m_rollback + 1 >= (int)m_doc.features.size() ? -1 : m_rollback + 1;
    }
    m_dirty = true;
    rebuild();
    updateTitle();
}

void App::drawPartDrag() const {
    const PartDrag& d = m_partDrag;
    if (!d.live) return;
    std::string s;
    if (d.driver >= 0) {
        const Feature* j = m_doc.find(d.driver);
        if (j) {
            s = j->name + "  " + fmt(d.value) + (j->motion == 2 ? " mm" : "\xC2\xB0");
            if (d.value <= std::min(j->motionMin, j->motionMax) || d.value >= std::max(j->motionMin, j->motionMax)) s += "   the joint's limit";
        }
    } else {
        s = "X " + fmt(d.by.x) + "   Y " + fmt(d.by.y) + "   Z " + fmt(d.by.z) + " mm";
        if (d.flush) s += "   level with its neighbour";
    }
    std::string hit;
    for (int b : d.hits) {
        std::string n = partName(b);
        if (hit.find(n) == std::string::npos) hit += (hit.empty() ? "Runs into " : ", ") + n;
    }
    Vector2 m = GetMousePosition();
    float w = std::max(textWidth(s, 14), textWidth(hit, 14)) + 20, h = hit.empty() ? 26.0f : 46.0f;
    Rectangle r = {std::min(m.x + 18, ui::screenW() - w - 6), m.y + 16, w, h};
    DrawRectangleRec(r, col::panel);
    DrawRectangleLinesEx(r, 1, hit.empty() ? col::border : kClash);
    text(s, r.x + 10, r.y + 6, 14, col::text);
    if (!hit.empty()) text(hit, r.x + 10, r.y + 25, 14, col::error);
}

// ---------------------------------------------------------------------------
// Joints: where they take hold, and the part shown where it will go
// ---------------------------------------------------------------------------
// Pointing at a round wall (a hole, a shaft) means the round edge at its end: the flat face there, held on to in the
// middle of that edge. Sets m_hoverFace and gives the middle of the edge piece, or false when the wall isn't round.
bool App::roundWall(Vector3& on) {
    const auto& T = m_edgeBuild.tris;
    std::vector<int> wall;
    flatFaceLoops(m_edgeBuild, m_hoverFace, nullptr, &wall);
    if (wall.empty() || wall.size() > 12) return false;
    const std::set<int> mine(wall.begin(), wall.end());
    const Vector3 n = T[m_hoverFace].normal;
    auto same = [](Vector3 a, Vector3 b) { return Vector3Distance(a, b) < 1e-3f; };
    bool curved = false, inside = false;
    struct End { int tri; Vector3 a, b; };
    std::vector<End> ends;
    size_t first = 0, last = T.size();
    for (auto [from, to] : m_edgeBuild.bodyTris) if ((size_t)m_hoverFace >= from && (size_t)m_hoverFace < to) { first = from; last = to; }
    for (size_t k = first; k < last; k++) {
        if (mine.count((int)k)) continue;
        const Vector3 v[3] = {T[k].a, T[k].b, T[k].c};
        for (int w : wall) {
            const Vector3 u[3] = {T[w].a, T[w].b, T[w].c};
            std::vector<Vector3> shared;
            Vector3 other{0, 0, 0};
            for (Vector3 p : v) {
                bool in = false;
                for (Vector3 q : u) in = in || same(p, q);
                if (in) shared.push_back(p); else other = p;
            }
            if (shared.size() != 2) continue;
            const float turn = Vector3DotProduct(T[k].normal, n);
            if (turn > 0.8f && turn < 0.99999f) {
                curved = true;
                inside = inside || Vector3DotProduct(Vector3Subtract(other, shared[0]), n) > 1e-4f;
            } else if (std::fabs(turn) < 0.05f) ends.push_back({(int)k, shared[0], shared[1]});
        }
    }
    if (!curved) return false;
    if (ends.empty()) return roundEnd(on);
    const Camera& cam = m_orbit.camera();
    const Vector2 mouse = GetMousePosition();
    float best = 1e30f;
    int at = -1;
    for (const End& e : ends) {
        Vector3 mid = Vector3Scale(Vector3Add(e.a, e.b), 0.5f);
        float d = Vector2Distance(ui::toScreen(mid, cam), mouse);
        if (inside && Vector3DotProduct(T[e.tri].normal, Vector3Subtract(cam.position, mid)) < 0) d += 1e5f;  // looking into a hole: its near end
        if (d < best) { best = d; at = e.tri; on = mid; }
    }
    m_hoverFace = at;
    return true;
}

// The same on any other round shape, a cone or a loft: the nearest round edge of the part with a flat face on it.
bool App::roundEnd(Vector3& on) {
    const auto& T = m_edgeBuild.tris;
    const auto& E = m_edgeBuild.edges;
    const Camera& cam = m_orbit.camera();
    const Vector2 mouse = GetMousePosition();
    const int body = bodyOfTri(m_edgeBuild, m_hoverFace);
    std::vector<std::pair<float, int>> near;
    for (size_t k = 0; k < E.size(); k++) {
        if (m_edgeBuild.edgeBody[k] != body) continue;
        const Vector3 mid = Vector3Lerp(E[k].first, E[k].second, 0.5f);
        near.push_back({Vector2Distance(ui::toScreen(mid, cam), mouse), (int)k});
    }
    std::sort(near.begin(), near.end());
    auto same = [](Vector3 a, Vector3 b) { return Vector3Distance(a, b) < 1e-3f; };
    std::set<int> tried;
    for (size_t i = 0, tries = 0; i < near.size() && tries < 8; i++) {
        const int seg = near[i].second;
        if (tried.count(seg)) continue;
        tries++;
        std::vector<std::pair<Vector3, Vector3>> pieces;
        for (const EdgeRef& e : edgePick(seg)) {
            pieces.push_back({e.a, e.b});
            for (const auto& [d, k] : near) if (same(E[k].first, e.a) && same(E[k].second, e.b)) tried.insert(k);
        }
        con::Circle c;
        if (!con::circleOf(pieces, E[seg], c)) continue;
        for (size_t t = 0; t < T.size(); t++) {
            if (std::fabs(Vector3DotProduct(T[t].normal, c.normal)) < 0.9999f) continue;
            int on1 = 0, on2 = 0;
            for (Vector3 v : {T[t].a, T[t].b, T[t].c}) { on1 += same(v, E[seg].first); on2 += same(v, E[seg].second); }
            if (!on1 || !on2) continue;
            m_hoverFace = (int)t;
            on = Vector3Lerp(E[seg].first, E[seg].second, 0.5f);
            return true;
        }
    }
    return false;
}

void App::updateFacePoints() {
    if (!editingJoint() || pickingHinge()) { m_facePoints.clear(); m_facePointTris.clear(); m_facePointSel = -1; return; }
    const auto& T = m_edgeBuild.tris;
    Vector2 mouse = GetMousePosition();
    const Camera& cam = m_orbit.camera();
    if (m_facePointBuild != m_buildCount) { m_facePointBuild = m_buildCount; m_facePoints.clear(); m_facePointTris.clear(); m_facePointSel = -1; }
    auto nearest = [&](bool onlyHoles) {
        int sel = -1;
        float best = 1e30f;
        for (size_t k = 0; k < m_facePoints.size(); k++) {
            const FacePoint& p = m_facePoints[k];
            if (onlyHoles && p.kind != 1) continue;
            Vector2 at = ui::toScreen(p.at, cam);
            float reach = 13;
            if (onlyHoles) reach = std::max(reach, p.radius / pixelSize());
            if (float d = Vector2Distance(at, mouse); d < reach && d < best) { best = d; sel = (int)k; }
        }
        return sel;
    };
    bool same = m_hoverFace >= 0 && std::find(m_facePointTris.begin(), m_facePointTris.end(), m_hoverFace) != m_facePointTris.end();
    if (!same && !m_facePointTris.empty() && m_facePointTris[0] < (int)T.size())
        if (int hole = nearest(true); hole >= 0) {  // looking into a hole of the face: it is still about that face
            m_facePointSel = hole;
            m_hoverFace = m_facePointTris[0];
            return;
        }
    if (m_hoverFace < 0) { m_facePoints.clear(); m_facePointTris.clear(); m_facePointSel = -1; return; }
    Vector3 rim;
    const bool round = !same && roundWall(rim);
    same = same || (round && std::find(m_facePointTris.begin(), m_facePointTris.end(), m_hoverFace) != m_facePointTris.end());
    if (!same) {
        m_facePointTris.clear();
        flatFaceLoops(m_edgeBuild, m_hoverFace, nullptr, &m_facePointTris);
        if (m_facePointTris.empty()) m_facePointTris = {m_hoverFace};
        std::vector<std::array<Vector3, 3>> face;
        for (int t : m_facePointTris) face.push_back({T[t].a, T[t].b, T[t].c});
        m_facePoints = facePoints(face, T[m_hoverFace].normal);
        m_facePointCentre = faceCentre(m_edgeBuild, m_hoverFace);
    }
    if (round) {  // the round edge it ends in
        m_facePointSel = -1;
        float best = 0.2f;
        for (size_t k = 0; k < m_facePoints.size(); k++) {
            if (m_facePoints[k].kind != 1) continue;
            float off = std::fabs(Vector3Distance(m_facePoints[k].at, rim) - m_facePoints[k].radius);
            if (off < best) { best = off; m_facePointSel = (int)k; }
        }
        return;
    }
    m_facePointSel = nearest(false);
    if (m_facePointSel < 0) {  // on the edge of a hole or a round end: its middle. Or that is as good as in the middle of the face
        const Vector3 n = T[m_hoverFace].normal;
        const Ray ray = ui::toWorldRay(mouse, cam);
        const float down = Vector3DotProduct(ray.direction, n);
        const Vector3 at = std::fabs(down) < 1e-4f ? m_facePointCentre : Vector3Add(ray.position, Vector3Scale(ray.direction, Vector3DotProduct(Vector3Subtract(m_facePointCentre, ray.position), n) / down));
        float best = 9 * pixelSize();
        for (size_t k = 0; k < m_facePoints.size(); k++)
            if (const float off = std::fabs(Vector3Distance(m_facePoints[k].at, at) - m_facePoints[k].radius); m_facePoints[k].kind == 1 && off < best) { best = off; m_facePointSel = (int)k; }
        for (size_t k = 0; k < m_facePoints.size() && m_facePointSel < 0; k++)
            if (m_facePoints[k].kind == 1 && Vector3Distance(m_facePoints[k].at, m_facePointCentre) < 0.02f * m_facePoints[k].radius) m_facePointSel = (int)k;
        return;
    }
    // The middle of the face has to be clearly nearer: with a hole in about the same place, the hole is what is meant
    if (m_facePointSel >= 0 && Vector2Distance(ui::toScreen(m_facePointCentre, cam), mouse) + 5 < Vector2Distance(ui::toScreen(m_facePoints[m_facePointSel].at, cam), mouse))
        m_facePointSel = -1;
}

bool App::jointPick(EdgeRef& face, JointSnap& snap, int& body) const {
    if (m_hoverFace < 0 || m_hoverFace >= (int)m_edgeBuild.tris.size()) return false;
    const Triangle3& t = m_edgeBuild.tris[m_hoverFace];
    body = bodyOfTri(m_edgeBuild, m_hoverFace);
    bool known = !m_facePointTris.empty() && std::find(m_facePointTris.begin(), m_facePointTris.end(), m_hoverFace) != m_facePointTris.end();
    face = {known ? m_facePointCentre : faceCentre(m_edgeBuild, m_hoverFace), {0, 0, 0}, t.normal, {0, 0, 0}};
    snap = {};
    if (known && m_facePointSel >= 0 && m_facePointSel < (int)m_facePoints.size())
        snap = {m_facePoints[m_facePointSel].kind, Vector3Subtract(m_facePoints[m_facePointSel].at, face.a)};
    if (auto pose = m_edgeBuild.bodyPose.find(body); pose != m_edgeBuild.bodyPose.end()) {
        // a body swung open by a hinge: the joint works on the closed assembly
        Matrix back = MatrixInvert(pose->second);
        Vector3 tip = Vector3Transform(Vector3Add(face.a, face.n1), back), hold = Vector3Transform(Vector3Add(face.a, snap.off), back);
        face.a = Vector3Transform(face.a, back);
        face.n1 = Vector3Normalize(Vector3Subtract(tip, face.a));
        snap.off = Vector3Subtract(hold, face.a);
    }
    return true;
}

void App::repickJoint(Feature& f) {
    f.edges.clear();
    f.snaps[0] = f.snaps[1] = {};
    f.hingeA = f.hingeB = {0, 0, 0};
    f.offX = f.offY = 0;
    f.exprs.erase("offX");
    f.exprs.erase("offY");
    f.sourceId = -1;
    m_dirty = true;
    rebuild();
}

// The next face of a joint. Which of the two parts moves doesn't depend on the order of the clicks alone: one that
// is locked, or already sits on something, stays. Returns why the face can't be used, or "".
std::string App::addJointFace(Feature& f, EdgeRef face, JointSnap snap, int body, bool* swapped) const {
    if (swapped) *swapped = false;
    if (f.edges.size() >= 2) return "Both faces are picked. Press Pick the faces again in the panel to change them.";
    if (f.edges.empty()) {
        f.body = body;
        f.edges = {face};
        f.snaps[0] = snap;
        f.snaps[1] = {};
        return "";
    }
    if (m_doc.sameUnit(body, f.body)) return "Now click a face on another part";
    auto held = [&](int b) {  // locked, or carrying something that is
        std::vector<int> go = carriedBodies(m_doc, m_edgeBuild, b);
        go.push_back(b);
        return !lockedPart(go).empty();
    };
    bool a = held(f.body), b = held(body);
    if (a && b) return "Both parts are locked in place. Unlock one first: right-click it in the browser.";
    f.sourceId = body;
    f.edges.push_back(face);
    f.snaps[1] = snap;
    if (a || (!b && placingJoint(m_doc, m_edgeBuild, f.body) && !placingJoint(m_doc, m_edgeBuild, body))) {
        std::swap(f.body, f.sourceId);
        std::swap(f.edges[0], f.edges[1]);
        std::swap(f.snaps[0], f.snaps[1]);
        if (swapped) *swapped = true;
    }
    return "";
}

void App::jointClick() {
    EdgeRef face;
    JointSnap snap;
    int body;
    if (!jointPick(face, snap, body)) return;
    Feature* f = m_doc.find(m_featureId);
    bool swapped;
    std::string why = addJointFace(*f, face, snap, body, &swapped);
    if (!why.empty()) { message(why); return; }
    if (swapped) message(partName(f->sourceId) + " stays where it is: " + partName(f->body) + " moves to it");
    m_dirty = true;
    rebuild();
}

void App::drawJointHelp() const {
    const Feature* f = m_doc.find(m_featureId);
    if (!f || !editingJoint()) return;
    // the part where it would go if this face was clicked
    EdgeRef face;
    JointSnap snap;
    int body;
    if (f->edges.size() == 1 && !f->asBuilt && jointPick(face, snap, body)) {
        Feature g = *f;
        if (addJointFace(g, face, snap, body).empty() && g.edges.size() == 2) {
            for (int k = 0; k < 2; k++) g.edges[k].a = Vector3Add(g.edges[k].a, g.snaps[k].off);
            Matrix by = jointPlacing(g);
            std::vector<int> go = carriedBodies(m_doc, m_edgeBuild, g.body);
            go.push_back(g.body);
            for (size_t i = 0; i < m_parts.size() && i < m_build.bodyIds.size(); i++) {
                int id = m_build.bodyIds[i];
                if (!m_parts[i].loaded || std::find(go.begin(), go.end(), id) == go.end()) continue;
                Model m = m_parts[i].model;
                m.transform = by;
                if (auto pose = m_build.bodyPose.find(id); pose != m_build.bodyPose.end()) m.transform = MatrixMultiply(MatrixInvert(pose->second), by);
                DrawModel(m, {0, 0, 0}, 1.0f, Fade(ColorLerp(col::part, col::accent, 0.45f), 0.62f));
            }
        }
    }
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    const float px = pixelSize();
    // where it can take hold: small dots, the chosen one big
    if (m_hoverFace >= 0 && !pickingHinge()) {
        for (size_t k = 0; k < m_facePoints.size() && m_facePoints.size() < 80; k++)
            if ((int)k != m_facePointSel) DrawSphereEx(m_facePoints[k].at, px * (m_facePoints[k].kind == 1 ? 4.0f : 3.0f), 6, 8, m_facePoints[k].kind == 1 ? kHoldDot : Fade(kHoldDot, 0.75f));
        Vector3 at = m_facePointSel >= 0 ? m_facePoints[m_facePointSel].at : m_facePointCentre;
        Vector3 n = m_edgeBuild.tris[m_hoverFace].normal;
        DrawSphereEx(at, px * 6, 8, 10, col::highlight);
        DrawCylinderEx(at, Vector3Add(at, Vector3Scale(n, px * 34)), px * 1.6f, px * 1.6f, 6, col::highlight);
    }
    if (f->edges.size() == 1) {  // the first one, where it was picked
        Vector3 at = Vector3Add(f->edges[0].a, f->snaps[0].off);
        if (auto pose = m_edgeBuild.bodyPose.find(f->body); pose != m_edgeBuild.bodyPose.end()) at = Vector3Transform(at, pose->second);
        DrawSphereEx(at, px * 6, 8, 10, col::accent);
    } else if (auto at = m_build.jointFaces.find(f->id); at != m_build.jointFaces.end()) {
        DrawSphereEx(at->second.second, px * 5, 8, 10, col::accent);
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

// ---------------------------------------------------------------------------
// Collision warning: looked for a moment after the design changed
// ---------------------------------------------------------------------------
void App::updateClashes() {
    if (m_clashBuild == m_buildCount) return;
    const Feature* joint = editingJoint() ? m_doc.find(m_featureId) : nullptr;
    bool now = m_mode == Mode::Model || (joint && joint->edges.size() >= 2);
    bool assembly = !m_doc.components.empty();
    for (const Feature& f : m_doc.features) assembly = assembly || (f.type == FeatureType::Joint && !f.suppressed);
    if (!m_warnCollisions || !assembly || m_build.bodyIds.size() < 2 || !now || m_builtUpTo >= 0) { m_clashes.clear(); m_clashAt = 0; return; }
    if (m_partDrag.live) return;
    static int waiting = -1;
    if (waiting != m_buildCount) {  // it changed just now
        waiting = m_buildCount;
        m_clashAt = GetTime() + std::clamp(m_clashCost * 4, 0.15, 4.0);
        m_clashes.clear();
    }
    if (GetTime() < m_clashAt) return;
    double t0 = GetTime();
    m_clashes = findOverlaps(m_build);
    m_clashes.erase(std::remove_if(m_clashes.begin(), m_clashes.end(), [&](const Overlap& o) {
        if (m_doc.sameUnit(o.bodyA, o.bodyB)) return true;
        for (auto [a, b] : m_doc.okTouch) if ((a == o.bodyA && b == o.bodyB) || (a == o.bodyB && b == o.bodyA)) return true;
        return o.volume < 0.01;
    }), m_clashes.end());
    m_clashCost = GetTime() - t0;
    m_clashBuild = m_buildCount;
}

void App::drawClashes() const {
    if (m_clashes.empty() || m_interference || m_clashBuild != m_buildCount || m_partDrag.live || m_studyOpen || m_motionPlaying || m_explodeOn || (m_mode != Mode::Model && !editingJoint())) return;
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    rlDisableBackfaceCulling();
    for (const Overlap& o : m_clashes) {
        if (m_hiddenBodies.count(o.bodyA) && m_hiddenBodies.count(o.bodyB)) continue;
        for (const Triangle3& t : o.tris) DrawTriangle3D(t.a, t.b, t.c, Fade(kClash, m_clashHover ? 0.75f : 0.4f));
    }
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlEnableDepthTest();
}

void App::drawClashBar() {
    m_clashHover = false;
    m_clashBar = {};
    if (m_clashes.empty() || m_interference || m_clashBuild != m_buildCount || m_partDrag.live || m_studyOpen || m_motionPlaying || (m_mode != Mode::Model && !editingJoint())) return;
    const Overlap& o = m_clashes[0];
    std::string s = partName(o.bodyA) + " and " + partName(o.bodyB) + " run into each other";
    if (m_clashes.size() > 1) s += ", and " + std::to_string(m_clashes.size() - 1) + " more";
    const float left = std::max((float)kPanelLeft, m_browserRect.x + m_browserRect.width) + 10, right = cubeRect().x - 10;
    const float buttons = 72 + 72 + 12;
    s = fit(s, std::max(80.0f, right - left - buttons - 60), 14);
    float w = textWidth(s, 14) + 46 + buttons;
    Rectangle r = {std::round(std::max(left, (left + right - w) / 2)), kToolbarH + 54.0f, w, 34};
    m_clashBar = r;
    DrawRectangleRec(r, col::panel);
    DrawRectangleLinesEx(r, 1, kClash);
    icon(Icon::Collide, {r.x + 8, r.y + 7, 20, 20}, col::text);
    text(s, r.x + 36, r.y + 9, 14, col::text);
    Vector2 m = GetMousePosition();
    m_clashHover = CheckCollisionPointRec(m, r);
    if (button({r.x + w - buttons, r.y + 5, 72, 24}, "Details")) { if (m_mode == Mode::EditFeature) finishFeature(true); runInterference(); return; }
    Rectangle ok = {r.x + w - buttons + 78, r.y + 5, 72, 24};
    if (CheckCollisionPointRec(m, ok)) setTip(2120, ok, "Ignore", "These parts may overlap, like a screw in its thread.\nNo warning about them again in this design.");
    if (button(ok, "Ignore")) {
        beginChange();
        for (const Overlap& c : m_clashes) m_doc.okTouch.push_back({c.bodyA, c.bodyB});
        m_clashes.clear();
        m_dirty = true;
        updateTitle();
    }
    if (m_clashHover && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))) m_mouseUsed = true;
}
