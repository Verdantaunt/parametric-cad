// Selecting things in the 3D view: clicking bodies, dragging a box over several, the right-click
// menu, and the export dialog that asks which bodies go into an STL or 3MF file.

#include "App.h"
#include "FileDialog.h"
#include "SketchEdit.h"
#include "StlExport.h"
#include "Ui.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>

using namespace ui;

// ---------------------------------------------------------------------------
// Picking
// ---------------------------------------------------------------------------
int App::pickBody(Vector3* point) const {
    if (m_build.empty || m_parts.empty()) return -1;
    Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
    float best = 1e30f;
    int out = -1;
    for (size_t b = 0; b < m_build.bodyIds.size() && b < m_build.bodyTris.size(); b++) {
        int id = m_build.bodyIds[b];
        if (m_hiddenBodies.count(id)) continue;
        // the ray moved into the body's own frame instead of moving every triangle (bodies only
        // turn and shift, so distances stay the same)
        Matrix pose = motionMatrix(id), inv = MatrixInvert(pose);
        Vector3 o = Vector3Transform(ray.position, inv);
        Vector3 e = Vector3Transform(Vector3Add(ray.position, ray.direction), inv);
        Ray r = {o, Vector3Normalize(Vector3Subtract(e, o))};
        PickFilter seen;
        if (sectionOn())  // the cut-away half can't be clicked
            seen = [pl = sectionPlane(), pose](int, Vector3 p) {
                p = Vector3Transform(p, pose);
                return p.x * pl.x + p.y * pl.y + p.z * pl.z <= pl.w + 1e-4f;
            };
        if (TriangleHit hit = hitBody(m_build, b, r, seen, best)) {
            best = hit.distance;
            out = id;
            if (point) *point = hit.point;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Box selection: drag over empty space. Left to right picks what is completely inside the box
// (solid blue frame), right to left also what the box only touches (dashed green frame).
// ---------------------------------------------------------------------------
void App::updateBoxSelect() {
    Vector2 m = GetMousePosition();
    if (m_boxPending && !m_boxSel && Vector2Distance(m, m_boxStart) > 5) {
        if (m_partDrag.body >= 0) {  // it started on a part that can be moved
            m_boxPending = false;
            startPartDrag();
            return;
        }
        m_boxSel = true;
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
    // released
    bool wasBox = m_boxSel, wasPending = m_boxPending;
    m_boxPending = m_boxSel = false;
    if (wasBox) { finishBoxSelect(m); return; }
    if (!wasPending || m_mode != Mode::Model) return;
    // a plain click in the model: the body under the mouse, or a sketch shape, or nothing
    bool add = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    int body = bodyHere();
    updateOver();
    const bool onSketch = m_overSketch >= 0;  // in front of the part or on its face
    int construct = pickConstruct(7, body >= 0 || onSketch);  // over the part only the lines of a plane count, not its inside
    m_bodyPanel = false;
    if (construct >= 0) {
        m_selectedFeature = construct;
        m_selBodies.clear();
    } else if (onSketch) {
        areaClick(m_overSketch, m_overArea, add);
    } else if (body >= 0) {
        partClick(body, add);
    } else if (!add) {
        m_selBodies.clear();
        m_selectedFeature = -1;
    }
}

void App::finishBoxSelect(Vector2 end) {
    Rectangle box = {std::min(m_boxStart.x, end.x), std::min(m_boxStart.y, end.y), std::fabs(end.x - m_boxStart.x), std::fabs(end.y - m_boxStart.y)};
    bool crossing = end.x < m_boxStart.x;
    bool add = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    const Camera& cam = m_orbit.camera();
    Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    ui::ScreenView screen(cam);
    auto inside = [&](Vector3 p) {
        if (Vector3DotProduct(Vector3Subtract(p, cam.position), fwd) <= 0) return false;  // behind the camera
        return CheckCollisionPointRec(screen(p), box);
    };
    // does a set of points count: all of them inside (window) or any of them (crossing)
    auto pick = [&](const std::vector<Vector3>& pts) {
        if (pts.empty()) return false;
        int in = 0;
        for (Vector3 p : pts) in += inside(p) ? 1 : 0;
        return crossing ? in > 0 : in == (int)pts.size();
    };
    if (m_mode == Mode::Sketch) {
        Feature* sk = currentSketch();
        if (!sk) return;
        if (!add) clearPicked();
        else if (m_selShapes.empty() && m_selectedShape >= 0) m_selShapes.insert(m_selectedShape);
        for (const Shape& s : sk->shapes) {
            std::vector<Vector3> pts;
            for (const Polygon2& l : shapeLoops(s, sk->shapes))
                for (Vector2 p : l) pts.push_back(sk->plane.to3D(p));
            if (pick(pts)) m_selShapes.insert(s.id);
        }
        m_selectedShape = m_selShapes.empty() ? -1 : *m_selShapes.begin();
        if (m_sketchWait != SketchWait::None) { shapeArrived(); return; }
        if (!m_selShapes.empty()) message(counted(m_selShapes.size(), "shape", "shapes") + " selected: Del deletes them, drag one to move them all");
        return;
    }
    if (m_mode != Mode::Model) return;
    if (!add) m_selBodies.clear();
    m_selectedFeature = -1;
    m_bodyPanel = false;
    for (size_t b = 0; b < m_build.bodyIds.size() && b < m_build.bodyTris.size(); b++) {
        int id = m_build.bodyIds[b];
        if (m_hiddenBodies.count(id)) continue;
        auto [a, z] = m_build.bodyTris[b];
        size_t n = z - a, step = std::max<size_t>(1, n / 1500);  // enough corners to judge by
        Matrix mm = motionMatrix(id);
        std::vector<Vector3> pts;
        for (size_t k = a; k < z; k += step) {
            const Triangle3& t = m_build.tris[k];
            for (Vector3 v : {t.a, t.b, t.c}) pts.push_back(Vector3Transform(v, mm));
        }
        if (pick(pts)) m_selBodies.insert(id);
    }
    if (!m_selBodies.empty()) m_selectedBody = *m_selBodies.begin();
    message(m_selBodies.empty() ? std::string("Nothing inside the box") : std::to_string(m_selBodies.size()) + " body(s) selected. Right-click for what you can do with them.");
}

void App::drawBoxSelect() const {
    if (!m_boxSel) return;
    Vector2 m = GetMousePosition();
    Rectangle r = {std::min(m_boxStart.x, m.x), std::min(m_boxStart.y, m.y), std::fabs(m.x - m_boxStart.x), std::fabs(m.y - m_boxStart.y)};
    bool crossing = m.x < m_boxStart.x;
    Color c = crossing ? Color{80, 200, 110, 255} : Color{70, 150, 255, 255};
    DrawRectangleRec(r, Fade(c, 0.12f));
    if (!crossing) {
        DrawRectangleLinesEx(r, 1.0f, c);
    } else {  // dashed: "touching is enough"
        auto dash = [&](Vector2 a, Vector2 b) {
            float len = Vector2Distance(a, b);
            for (float t = 0; t < len; t += 8) DrawLineV(Vector2Lerp(a, b, t / len), Vector2Lerp(a, b, std::min(len, t + 4) / len), c);
        };
        Vector2 p0 = {r.x, r.y}, p1 = {r.x + r.width, r.y}, p2 = {r.x + r.width, r.y + r.height}, p3 = {r.x, r.y + r.height};
        dash(p0, p1); dash(p1, p2); dash(p3, p2); dash(p0, p3);
    }
    const char* hint = crossing ? "touching" : "inside";
    ui::text(hint, r.x + r.width + 6, r.y + r.height + 4, 12, c);
}

// ---------------------------------------------------------------------------
// Right-click menu: what you can do with what is selected (or with the view, when nothing is)
// ---------------------------------------------------------------------------
void App::openContextMenu(int group) {
    m_ctxGroup = group;
    m_ctxRigid = std::exchange(m_ctxNext, -1);
    m_menuItems.clear();
    bool line = false;
    auto item = [&](int id, Icon ic, const std::string& label, const std::string& key = "", const Avail& on = {}, bool active = false) {
        m_menuItems.push_back({id, ic, label, key, on.ok, active, on.why, line && !m_menuItems.empty()});
        line = false;
    };
    auto newGroup = [&] { line = true; };  // the next line starts a new group: a thin line above it
    const Avail two = needTwoBodies(), one(m_selectedShape >= 0, "Works on one shape: click it first."),
                hidden(!m_hiddenBodies.empty(), "Every body is showing already.");
    if (m_mode == Mode::Sketch) {
        if (m_started || !m_linePts.empty() || !m_c3Pts.empty()) {  // in the middle of drawing: like Enter, Esc and Ctrl+Z
            const bool chain = m_linePts.size() >= 2;
            item(5080, chain ? Icon::Finish : Icon::Delete, chain ? "OK, keep the lines" : "Cancel", "Esc");
            if (!m_linePts.empty()) item(5082, Icon::Undo, "Undo the last point", "Ctrl+Z");
            item(5046, Icon::LookAt, "Look at the sketch");
            m_menuOpen = 93;
            m_ctxPos = GetMousePosition();
            m_menuRect.x = m_ctxPos.x;
            return;
        }
        if (m_tool != SketchTool::Select || m_sketchWait != SketchWait::None) item(5080, Icon::Select, "Done with this tool", "Esc");
        else if (const CmdEntry* e = toolToRepeat()) item(5081, e->icon, "Repeat " + e->label);
        bool any = m_selectedShape >= 0 || !m_selShapes.empty();
        const Feature* sk = m_doc.find(m_sketchId);
        if (m_hoverRule >= 0) { m_selRule = m_hoverRule; clearPicked(); any = false; }  // the click was on it
        else if (any) m_selRule = -1;
        if (sk && m_selRule >= 0) {
            const SketchRule* r = m_selRule < (int)sk->rules.size() ? &sk->rules[m_selRule] : nullptr;
            if (r && ruleHasValue(r->type)) {
                item(5060, Icon::Dimension, "Change the value", "", Avail(!r->driven, "It only shows a measure. Let it steer first."));
                item(5061, Icon::Measure, r->driven ? "Let it steer the sketch" : "Only show the measure", "", {}, r->driven);
                if (r->type == RuleType::Diameter || r->type == RuleType::Radius) item(5062, Icon::Circle, r->type == RuleType::Diameter ? "Show as radius" : "Show as diameter");
                const bool far = r->type == RuleType::Distance || r->type == RuleType::HDistance || r->type == RuleType::VDistance;
                bool round = false;
                for (const SketchRef& f : r->refs) round = round || f.kind == RefKind::Circle || roundAt(*sk, f);
                if (far && r->refs.size() == 2 && round && !r->across) {
                    const int now = r->rim[0] ? r->rim[0] : r->rim[1];
                    if (now != -1) item(10612, Icon::Dimension, "Measure to the near edge of the circle");
                    if (now != 0) item(10611, Icon::Dimension, "Measure to the middle of the circle");
                    if (now != 1) item(10610, Icon::Dimension, "Measure to the far edge of the circle");
                }
                const bool toLine = r->refs.size() == 2 && (r->refs[1].kind == RefKind::Line || r->refs[1].kind == RefKind::AxisX || r->refs[1].kind == RefKind::AxisY);
                if (r->type == RuleType::Distance && toLine && !r->rim[0]) item(10613, Icon::Circle, r->across ? "Show as distance to the line" : "Show as diameter round the line");
            }
            item(5063, Icon::Delete, "Delete", "Del");
        }
        int n = (int)m_selShapes.size();
        if (any) {
            const size_t parts = m_selParts.size();
            item(5040, Icon::Delete, parts > 1 ? "Delete these lines" : n > 1 ? "Delete " + std::to_string(n) + " shapes" : "Delete", "Del");
            item(5041, Icon::Offset, "Copy", "Ctrl+C");
            item(5042, Icon::Offset, "Offset", "O", one);
            item(5043, Icon::Mirror, "Mirror", "Shift+I");
            item(5044, Icon::Line, "Construction on / off", "X");
        }
        item(5047, Icon::Select, "Select all shapes", "Ctrl+A");
        item(5046, Icon::LookAt, "Look at the sketch");
        item(5045, Icon::Finish, "Finish sketch", "Enter");
    } else if (m_mode == Mode::Model && !m_picks.empty()) {
        size_t faces = 0, edges = 0;
        for (const PartPick& p : m_picks) (p.edges.empty() ? faces : edges)++;
        const Component* comp = m_doc.component(selectedComponent());
        const Avail own(!comp || !comp->inserted, "This component is another design. Open that one to change its shape.");
        const std::string these = faces > 1 ? "these faces" : "this face";
        item(-5, Icon::Body, (comp ? comp->name : m_doc.bodyName(m_picks[0].body)) + ": " + (faces ? std::to_string(faces) + (faces > 1 ? " faces" : " face") : "") + (faces && edges ? ", " : "") +
             (edges ? std::to_string(edges) + (edges > 1 ? " edges" : " edge") : ""), "", Avail(false, ""));
        if (const CmdEntry* e = toolToRepeat()) item(5081, e->icon, "Repeat " + e->label);
        if (const Feature* f = pickOwner()) {
            item(5090, Icon::Params, "Edit " + f->name);
            if (m_doc.find(f->sketchId)) item(5091, Icon::Sketch, "Edit its sketch");
        }
        newGroup();
        if (flatPick()) {
            item(5073, Icon::Sketch, "Sketch on this face", "K");
            item(5074, Icon::Hole, "Hole here", "H", own);
        }
        newGroup();
        if (faces) {
            item(5070, Icon::PressPull, "Press pull " + these, "Q", own);
            item(5072, Icon::Thicken, "Thicken " + these, "", own);
            item(5120, Icon::SplitFace, "Split " + these, "", own);
            item(5121, Icon::ReplaceFace, "Move " + these + " to another", "", own);
        }
        newGroup();
        item(5084, Icon::Fillet, edges ? "Fillet" : "Fillet the edges around", "F", own);
        item(5085, Icon::Chamfer, edges ? "Chamfer" : "Chamfer the edges around", "", own);
        if (faces) item(5071, Icon::DeleteFace, "Delete " + these, "Del", own);
        newGroup();
        if (flatPick()) item(5066, Icon::ConOffset, "Offset plane from this face");
        if (flatPick()) item(5087, Icon::LookAt, "Look at this face");
        newGroup();
        item(5086, Icon::Select, comp ? "Select the whole component" : "Select the whole body", "Double-click");
        item(5056, Icon::Move, "Move/Copy", "M");
        item(5006, Icon::Paint, "Colour...", "A");
        newGroup();
        item(5001, Icon::EyeOff, "Hide", "V");
        item(5002, Icon::Eye, "Show only this");
        item(5003, Icon::Eye, "Show all bodies", "", hidden);
        newGroup();
        item(5013, Icon::Select, "Clear selection", "Esc");
    } else if (const RigidGroup* g = m_doc.group(m_ctxRigid); g && m_mode == Mode::Model) {
        item(-5, Icon::RigidGroup, g->name, "", Avail(false, ""));
        item(9410, g->off ? Icon::Eye : Icon::EyeOff, g->off ? "Switch on" : "Switch off");
        item(9411, Icon::Rename, "Rename...");
        item(9412, Icon::Bin, "Delete the group");
    } else if (m_mode == Mode::Model && !m_selBodies.empty()) {
        int n = (int)m_selBodies.size();
        const Component* comp = m_doc.component(selectedComponent());
        std::string what = comp ? comp->name : n == 1 ? m_doc.bodyName(*m_selBodies.begin()) : std::to_string(n) + " bodies";
        item(-5, comp ? Icon::Component : Icon::Body, what, "", Avail(false, ""));
        if (comp) {
            item(5050, comp->fixed ? Icon::Unlock : Icon::Lock, comp->fixed ? "Unlock" : "Lock in place");
            if (comp->inserted) {
                item(5051, Icon::Insert, "Insert another one");
                if (jointToRepeat(comp->id)) item(9416, Icon::Joint, "Insert another, joined the same way");
                item(9414, Icon::Extrude, "Edit in place");
                item(5052, Icon::OpenOutside, "Open its design");
                item(5058, Icon::Move, "Position...");
            }
            if (!comp->inserted) item(9415, Icon::Extrude, activeComponent() == comp->id ? "Stop working on it" : "Work on this one only");
            item(5053, Icon::Rename, "Rename...");
        }
        if (const CmdEntry* e = toolToRepeat()) item(5081, e->icon, "Repeat " + e->label);
        newGroup();
        item(5056, Icon::Move, "Move/Copy", "M");
        bool shown = false;
        for (int b : m_selBodies) shown = shown || !m_hiddenBodies.count(b);
        newGroup();
        const bool flat = m_ctxOnFace && m_ctxFlat;
        if (flat) item(5073, Icon::Sketch, "Sketch on this face", "K");
        newGroup();
        if (m_ctxOnFace && !comp) {
            if (flat) item(5074, Icon::Hole, "Hole here", "H");
            item(5070, Icon::PressPull, "Press pull this face", "Q");
            item(5071, Icon::DeleteFace, "Delete this face");
            item(5072, Icon::Thicken, "Thicken this face");
            item(5120, Icon::SplitFace, "Split this face");
            item(5121, Icon::ReplaceFace, "Move this face to another");
        }
        newGroup();
        item(5001, shown ? Icon::EyeOff : Icon::Eye, shown ? "Hide" : "Show", "V");
        item(5002, Icon::Eye, "Show only " + std::string(n == 1 ? "this" : "these"));
        item(5003, Icon::Eye, "Show all bodies", "", hidden);
        newGroup();
        item(5004, Icon::Export, "Export selected as STL...");
        item(5005, Icon::Export, "Export selected as 3MF...");
        item(5012, Icon::ExportStep, "Export selected as STEP...");
        newGroup();
        item(5006, Icon::Paint, "Colour...", "A");
        if (!comp) item(9862, Icon::Rename, "Rename", "F2", Avail(n == 1, "Works on one body: select only that one."));
        if (!comp) item(5007, Icon::Params, "Name and properties", "", Avail(n == 1, "Works on one body: select only that one."));
        if (!comp) item(5057, Icon::MakeComponent, m_doc.outermost(*m_selBodies.begin()) ? "Put these in one component" : "Make a component");
        if (needGroup().ok) item(9413, Icon::RigidGroup, "Hold these together (rigid group)");
        newGroup();
        item(5008, Icon::Hinge, "Hinge (swing on an edge)", "", two);
        item(5009, Icon::TurnJoint, "Turn joint", "", two);
        item(5010, Icon::SliderJoint, "Slider joint", "", two);
        newGroup();
        if (comp) {
            item(5054, Icon::Body, comp->inserted ? "Unlink and make loose bodies" : "Make loose bodies");
        }
        item(5055, Icon::Bin, "Delete", "Del");
        newGroup();
        item(5013, Icon::Select, "Clear selection", "Esc");
    } else if (m_mode == Mode::Model && (m_ctxGroup >= 0 || pickedSteps().size() > 1)) {
        stepMenu();
    } else if (m_mode == Mode::Model && m_selectedFeature >= 0) {
        const Feature* f = m_doc.find(m_selectedFeature);
        if (!f) return;
        item(-5, f->type == FeatureType::Joint ? Icon::Joint : f->type == FeatureType::Sketch ? Icon::Sketch : f->type == FeatureType::Construct ? conIcon(f->conKind) : f->type == FeatureType::Remove ? Icon::Bin : Icon::Extrude, f->name, "", Avail(false, ""));
        if (const CmdEntry* e = toolToRepeat()) item(5081, e->icon, "Repeat " + e->label);
        if (f->type == FeatureType::Sketch && !f->shapes.empty()) {
            item(5088, Icon::Extrude, "Extrude", "E");
            item(5089, Icon::Revolve, "Revolve");
        }
        newGroup();
        bool lost = m_build.lostEdges.count(f->id) > 0;
        if (lost && f->type != FeatureType::Sketch) item(5020, Icon::Select, f->type == FeatureType::Construct ? "Pick again what it is made from" : f->type == FeatureType::EdgeFillet ? "Pick its edges again" : f->edges.size() > 1 ? "Pick its faces again" : "Pick its face again");
        if (f->type == FeatureType::Sketch && lost) item(5027, Icon::Select, "Pick a new face");
        if (f->type != FeatureType::Remove) item(5020, Icon::Params, f->type == FeatureType::Sketch ? "Edit sketch" : "Edit", "Enter");
        if (f->type == FeatureType::Sketch && !lost) item(5027, Icon::Select, "Place on another face");
        if (f->type == FeatureType::Joint && f->motion) {
            item(5024, Icon::Motion, m_motionPlaying && m_motionOnly == f->id ? "Stop playing" : "Play this joint");
            item(5025, Icon::Motion, "Motion study");
        }
        if (f->type == FeatureType::Sketch) item(5026, f->hidden ? Icon::Eye : Icon::EyeOff, f->hidden ? "Show sketch" : "Hide sketch", "V");
        if (f->type == FeatureType::Construct) {
            const ConGeom* g = conGeom(f->id);
            const Avail there(g != nullptr, "It isn't there now: it is switched off, has an error, or comes after the timeline marker.");
            if (con::typeOf(f->conKind) == ConGeom::Plane) {
                item(5064, Icon::Sketch, "New sketch on it", "K", there);
                item(5065, Icon::LookAt, "Look at it", "", there);
                item(5066, Icon::ConOffset, "Offset plane from it", "", there);
                item(5067, Icon::Mirror, "Mirror the part across it", "", !there.ok ? there : needPart());
                item(5068, Icon::Split, "Split the body along it", "", !there.ok ? there : needPart());
            }
            if (con::typeOf(f->conKind) == ConGeom::Axis) item(5067, Icon::Pattern, "Pattern the part around it", "", !there.ok ? there : needPart());
            item(5026, f->hidden ? Icon::Eye : Icon::EyeOff, f->hidden ? "Show" : "Hide", "V");
        }
        newGroup();
        if (f->type != FeatureType::Sketch && m_doc.find(f->sketchId)) item(5028, Icon::Sketch, "Edit its sketch");
        item(5029, Icon::Undo, "Roll the timeline back to here", "", Avail(m_doc.indexOf(f->id) + 1 != (m_rollback >= 0 ? m_rollback : (int)m_doc.features.size()), "The marker is here already."));
        if (m_build.timedOut.count(f->id)) item(5059, Icon::Play, "Let it run to the end...");
        else if (f->runToEnd) item(5059, Icon::Play, "Stop it after 30 s again");
        item(5021, f->suppressed ? Icon::Eye : Icon::EyeOff, f->suppressed ? "Switch on (unsuppress)" : "Switch off (suppress)");
        newGroup();
        item(9850, Icon::Rename, "Rename", "F2");
        item(9851, Icon::Params, "Its numbers in Parameters");
        if (const int g = groupOf(m_doc, f->id); g >= 0) item(9853, Icon::Folder, "Take out of " + m_doc.groups[g].name);
        newGroup();
        if (f->type != FeatureType::Remove) item(5022, Icon::Offset, "Duplicate", "Ctrl+D");
        item(5023, Icon::Delete, "Delete", "Del");
    } else if (m_mode == Mode::Model) {
        if (const CmdEntry* e = toolToRepeat()) item(5081, e->icon, "Repeat " + e->label);
        newGroup();
        item(5032, Icon::Select, "Select all bodies", "Ctrl+A", needPart());
        item(5033, Icon::Eye, "Show all bodies", "", hidden);
        newGroup();
        item(5030, Icon::Fit, "Fit view", "F6");
        item(5031, Icon::Home, "Home view", "0");
        item(9863, Icon::LookAt, "Save this view...");
        newGroup();
        item(5034, Icon::Motion, "Motion study");
        item(5035, Icon::Section, m_section ? "Close section view" : "Section view", "", {}, m_section);
        item(5036, Icon::XRay, m_xray ? "Solid view" : "See-through (X-ray)", "", {}, m_xray);
        newGroup();
        item(5037, Icon::Sketch, "New sketch", "K");
    } else {
        const bool dialog = m_mode == Mode::EditFeature;
        const char* why = dialog ? cantFinish() : "";
        if (dialog) item(5038, Icon::Finish, "OK", "Enter", Avail(!why[0], why));
        item(5083, Icon::Delete, dialog ? "Cancel" : "Done", "Esc");
        item(5030, Icon::Fit, "Fit view", "F6");
    }
    m_menuOpen = 93;
    m_ctxPos = GetMousePosition();
    m_ctxOnFace = false;
    m_menuRect.x = m_ctxPos.x;
}

void App::runContextPick(int id) {
    if (id >= 9850 && id < 9900) { runTimelinePick(id); return; }
    if (id == 9413) { makeRigidGroup(); return; }
    if (id == 9416) { insertJoined(selectedComponent()); return; }
    if (id == 9414) { editInPlace(selectedComponent()); return; }
    if (id == 9415) { activate(activeComponent() == selectedComponent() ? -1 : selectedComponent()); return; }
    if (id >= 9410 && id < 9430) { groupPick(id); return; }
    switch (id) {
    // sketch
    case 5040:
        deleteSelectedShape();
        break;
    case 5041: copyShape(); break;
    case 5042: offsetSelectedShape(); break;
    case 5043: startSketchMirror(); break;
    case 5044: toggleConstruction(); break;
    case 5060: case 5061: case 5062: case 5063: case 10610: case 10611: case 10612: case 10613: ruleMenuPick(id); break;
    case 5080:
        sketchCancel();
        setSketchTool(SketchTool::Select);
        break;
    case 5081: if (const CmdEntry* e = toolToRepeat()) runCommand(CmdEntry(*e)); break;
    case 5082: undoChainPoint(); break;
    case 5083: m_escape = true; break;
    case 5084: startEdgeFillet(false); toolUsed(49); break;
    case 5085: startEdgeFillet(true); toolUsed(50); break;
    case 5086: {
        const int body = m_picks.empty() ? -1 : m_picks[0].body;
        dropPicks();
        if (body >= 0) selectPart(body, false);
        break;
    }
    case 5088: startFeature(FeatureType::Extrude); break;
    case 5089: startFeature(FeatureType::Revolve); break;
    case 5090: if (const Feature* f = pickOwner()) editFeature(f->id); break;
    case 5091: if (const Feature* f = pickOwner()) openSketch(f->sketchId); break;
    case 5087: if (const PartPick* p = flatPick()) lookAt(planeFromFace(p->at, m_edgeBuild.tris[p->tri].normal)); break;
    case 5056: startMove(); toolUsed(56); break;
    case 5045: finishSketch(); break;
    case 5046: if (Feature* sk = currentSketch()) lookAt(sk->plane); break;
    case 5047:
        if (Feature* sk = currentSketch()) {
            clearPicked();
            for (const Shape& s : sk->shapes) m_selShapes.insert(s.id);
            m_selectedShape = m_selShapes.empty() ? -1 : *m_selShapes.begin();
        }
        break;
    // bodies
    case 5001: toggleShown(); break;
    case 5002:
        m_hiddenBodies.clear();
        for (int b : m_build.bodyIds)
            if (!m_selBodies.count(b)) m_hiddenBodies.insert(b);
        break;
    case 5003: case 5033: m_hiddenBodies.clear(); break;
    case 5004: openExportDialog(0); break;
    case 5005: openExportDialog(1); break;
    case 5012: openExportDialog(2); break;
    case 5006:
        if (!m_selBodies.empty()) m_selectedBody = *m_selBodies.begin();
        m_colorPicker = true;
        break;
    case 5007:
        if (!m_selBodies.empty()) m_selectedBody = *m_selBodies.begin();
        m_bodyPanel = true;
        break;
    case 5008: startJoint(3); break;
    case 5009: startJoint(1); break;
    case 5010: startJoint(2); break;
    case 5013: dropPicks(); m_selBodies.clear(); break;
    case 5050: lockComponent(selectedComponent()); break;
    case 5051: insertAgain(selectedComponent()); break;
    case 5052:
        if (const Feature* f = m_doc.find(selectedComponent())) later([this, w = componentFile(*f, m_path)] { requestOpen(w); });
        break;
    case 5053: renameComponent(selectedComponent()); break;
    case 5054: takeApart(selectedComponent()); break;
    case 5055:
        if (selectedComponent() >= 0) removeComponent(selectedComponent());
        else removeBodies();
        break;
    case 5057: makeComponent(); break;
    case 5058: editFeature(selectedComponent()); break;
    // a feature from the timeline or the browser
    case 5020:
        if (const Feature* f = m_doc.find(m_selectedFeature)) {
            if (f->type == FeatureType::Sketch) openSketch(f->id);
            else editFeature(f->id);
        }
        break;
    case 5059:
        if (Feature* t = m_doc.find(m_selectedFeature); t && !t->runToEnd) runToEnd(t->id);
        else if (t) {
            beginChange();
            m_doc.find(m_selectedFeature)->runToEnd = false;
            m_dirty = true;
            rebuild();
        }
        break;
    case 5021: if (const Feature* f = m_doc.find(m_selectedFeature)) switchSteps({f->id}, !f->suppressed); break;
    case 5028:
        if (const Feature* f = m_doc.find(m_selectedFeature)) openSketch(f->sketchId);
        break;
    case 5029: setMarker(m_doc.indexOf(m_selectedFeature) + 1); break;
    case 5027: startReplaceSketch(m_selectedFeature); break;
    case 5064: startSketch(); break;
    case 5065: if (const ConGeom* g = conGeom(m_selectedFeature)) lookAt(g->plane); break;
    case 5066: startConstruct(ConKind::OffsetPlane); break;
    case 5067:
        if (const ConGeom* g = conGeom(m_selectedFeature)) startCopy(g->type == ConGeom::Plane ? FeatureType::Mirror : FeatureType::Pattern);
        break;
    case 5068: startSplitScale(FeatureType::Split); break;
    case 5073:
        m_selectedFeature = -1;  // (startSketch would use a plane that is selected)
        startSketch();
        if (m_mode != Mode::PickPlane) break;
        m_hoverFacePlane  = planeFromFace(m_ctxFace.a, m_ctxFace.n1);
        m_hoverFacePoint  = m_ctxFace.a;
        m_hoverFaceAttach = findCapFace(m_doc, m_ctxFace.a, m_ctxFace.n1, m_hoverFaceCap, m_ctxTri < (int)m_build.triFeature.size() ? m_build.triFeature[m_ctxTri] : -1);
        placeSketch(m_hoverFacePlane, "Face");
        break;
    case 5074:
        startHole();
        if (toolOpen() == ToolKind::Hole)
            if (const TriangleHit hit = hitPart(m_edgeBuild, {Vector3Add(m_ctxFace.a, Vector3Scale(m_ctxFace.n1, 0.05f)), Vector3Negate(m_ctxFace.n1)}, seenOnly())) holeOnFace(hit.tri, hit.point);
        break;
    case 5070: startFaceTool(FeatureType::PressPull, m_picks.empty() ? &m_ctxFace : nullptr); toolUsed(71); break;
    case 5071: if (m_picks.empty()) startFaceTool(FeatureType::DeleteFace, &m_ctxFace); else deletePicked(); break;
    case 5072: startFaceTool(FeatureType::Thicken, m_picks.empty() ? &m_ctxFace : nullptr); toolUsed(352); break;
    case 5120: startFaceTool(FeatureType::SplitFace, m_picks.empty() ? &m_ctxFace : nullptr); toolUsed(9302); break;
    case 5121: startFaceTool(FeatureType::ReplaceFace, m_picks.empty() ? &m_ctxFace : nullptr); toolUsed(9303); break;
    case 5022: duplicateFeature(m_selectedFeature); break;
    case 5023: deleteFeature(m_selectedFeature); break;
    case 5024: {
        bool playing = m_motionPlaying && m_motionOnly == m_selectedFeature;
        m_jointValues.clear();
        playMotion(!playing, m_selectedFeature);
        break;
    }
    case 5025: case 5034: openMotionStudy(true); break;
    case 5026:
        if (Feature* f = m_doc.find(m_selectedFeature)) { f->hidden = !f->hidden; m_dirty = true; updateTitle(); }
        break;
    // the view
    case 5030: fitView(); break;
    case 5031: setStandardView(0, true); break;
    case 5032: m_selBodies.clear(); for (int b : m_build.bodyIds) if (!m_hiddenBodies.count(b)) m_selBodies.insert(b); break;
    case 5035: m_section = !m_section; break;
    case 5036: m_xray = !m_xray; break;
    case 5037: startSketch(); break;
    case 5038:
        if (m_mode == Mode::EditFeature) finishFeature(true);
        else enterModel();
        break;
    default: break;
    }
}

// ---------------------------------------------------------------------------
// Export dialog: tick the bodies that go into the file, pick how, then choose where to save
// ---------------------------------------------------------------------------
void App::openExportDialog(int format) {
    if (missingSteps([this, format] { openExportDialog(format); })) return;
    needWholePart();
    if (m_build.empty) { message("Nothing to export yet: extrude something first"); return; }
    m_exportFormat = format;
    m_exportBodies.clear();
    if (!m_selBodies.empty()) m_exportBodies = m_selBodies;  // what is selected, or else every body you can see
    else
        for (int b : m_build.bodyIds)
            if (!m_hiddenBodies.count(b)) m_exportBodies.insert(b);
    if (m_exportBodies.empty())
        for (int b : m_build.bodyIds) m_exportBodies.insert(b);
    m_exportOpen = true;
    m_menuOpen = -1;
}

void App::drawExportDialog() {
    if (!m_exportOpen) return;
    if (IsKeyPressed(KEY_ESCAPE)) { m_exportOpen = false; return; }
    const bool enter = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER);
    const float rowH = 26;
    size_t n = m_build.bodyIds.size();
    float w = 400, listH = rowH * std::min<size_t>(n, 10);
    float h = 34 + 28 + listH + 12 + (m_exportFormat == 0 ? 3 * 26 + 30 : m_exportFormat == 1 ? 40 : 88) + 48;
    float x = std::round((screenW() - w) / 2), y = std::round(std::max((float)kToolbarH + 20, (screenH() - h) / 2 - 40));
    Rectangle r = {x, y, w, h};
    m_dialogRect = r;  // keeps clicks out of the 3D view
    DrawRectangle((int)x + 3, (int)y + 4, (int)w, (int)h, col::shadow);
    DrawRectangleRec(r, col::dialog);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    titleBar({x + 1, y + 1, w - 2, 26}, m_exportFormat == 0 ? "EXPORT STL" : m_exportFormat == 1 ? "EXPORT 3MF" : "EXPORT STEP");
    Vector2 m = GetMousePosition();
    if (CheckCollisionPointRec(m, r) && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))) m_mouseUsed = true;
    float cy = y + 34;
    text("Bodies to export:", x + 12, cy + 4, 13, col::subtle);
    if (button({x + w - 132, cy, 56, 22}, "All")) for (int b : m_build.bodyIds) m_exportBodies.insert(b);
    if (button({x + w - 70, cy, 58, 22}, "None")) m_exportBodies.clear();
    cy += 28;
    Rectangle list = {x + 10, cy, w - 20, listH};
    DrawRectangleRec(list, col::field);
    bevel(list, true);
    for (size_t i = 0; i < n && i < 10; i++) {
        int id = m_build.bodyIds[i];
        Rectangle row = {list.x + 2, cy + 1, list.width - 4, rowH - 2};
        bool hover = CheckCollisionPointRec(m, row);
        bool on = m_exportBodies.count(id) > 0;
        if (hover) DrawRectangleRec(row, col::hover);
        tickBox({row.x + 5, row.y + 4, 16, 16}, on, hover);
        Color bc = m_doc.bodyColor(id);
        DrawRectangleRec({row.x + 26, row.y + 6, 13, 13}, bc.a ? bc : col::part);
        DrawRectangleLinesEx({row.x + 26, row.y + 6, 13, 13}, 1.0f, col::border);
        text(m_doc.bodyName(id), row.x + 46, row.y + 5, 13, on ? col::text : col::subtle);
        std::string info = std::to_string(m_build.bodyTris[i].second - m_build.bodyTris[i].first) + " tri" + (m_hiddenBodies.count(id) ? ", hidden" : "");
        text(info, row.x + row.width - textWidth(info, 12) - 8, row.y + 6, 12, col::subtle);
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { if (on) m_exportBodies.erase(id); else m_exportBodies.insert(id); }
        cy += rowH;
    }
    if (n > 10) text("(first 10 bodies shown)", x + 12, cy - 2, 11, col::subtle);
    cy = list.y + listH + 12;
    if (m_exportFormat == 0) {
        static const char* modes[3] = {"One STL file with all ticked bodies", "One STL file per body", "One file, laid out side by side for printing"};
        for (int k = 0; k < 3; k++) {
            Rectangle rr = {x + 12, cy, w - 24, 24};
            bool hover = CheckCollisionPointRec(m, rr);
            DrawCircleV({rr.x + 8, rr.y + 12}, 6, col::field);
            DrawCircleLinesV({rr.x + 8, rr.y + 12}, 6, col::border);
            if (m_exportSplit == k) DrawCircleV({rr.x + 8, rr.y + 12}, 3, col::accent);
            text(modes[k], rr.x + 22, rr.y + 5, 13, hover ? col::text : (m_exportSplit == k ? col::text : col::subtle));
            if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_exportSplit = k;
            cy += 26;
        }
        text("STL has no units or colours: slicers read it as mm.", x + 12, cy + 4, 12, col::subtle);
        cy += 30;
    } else if (m_exportFormat == 2) {
        const char* lines[5] = {"For Fusion and other CAD programs. Sizes are in mm.", "Exact: flat faces, holes, cylinders, cones, balls and rings.",
                                "Close: other smooth curves, such as splines, lofts, twists and threads.", "Not smooth: curved parts of meshes become small flat pieces.",
                                "The sketches and steps behind the part are not in the file."};
        for (int k = 0; k < 5; k++) text(lines[k], x + 12, cy + 2 + 16 * k, 12, col::subtle);
        cy += 88;
    } else {
        text("Each body becomes its own object with its colour,", x + 12, cy + 2, 12, col::subtle);
        text("so the slicer can set them up one by one.", x + 12, cy + 18, 12, col::subtle);
        cy += 40;
    }
    int count = (int)m_exportBodies.size();
    std::string go = count ? "Export " + std::to_string(count) + " bod" + (count == 1 ? "y..." : "ies...") : "Tick a body first";
    if (button({x + w - 230, y + h - 38, 130, 28}, go.c_str(), count > 0, count > 0) || (enter && count > 0)) { runExport(); return; }
    if (button({x + w - 92, y + h - 38, 80, 28}, "Cancel")) m_exportOpen = false;
}

void App::runExport() {
    m_exportOpen = false;
    // the build cut down to the ticked bodies
    BuildResult part;
    for (size_t i = 0; i < m_build.bodyIds.size(); i++) {
        int id = m_build.bodyIds[i];
        if (!m_exportBodies.count(id)) continue;
        auto [a, b] = m_build.bodyTris[i];
        size_t start = part.tris.size();
        part.tris.insert(part.tris.end(), m_build.tris.begin() + a, m_build.tris.begin() + b);
        part.bodyIds.push_back(id);
        part.bodyTris.push_back({start, part.tris.size()});
    }
    if (part.tris.empty()) { message("The ticked bodies are empty"); return; }
    std::string base = "part";
    if (!m_path.empty()) {
        size_t slash = m_path.find_last_of("/\\");
        std::string name = slash == std::string::npos ? m_path : m_path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        base = dot == std::string::npos ? name : name.substr(0, dot);
    }
    if (m_exportBodies.size() == 1 && m_build.bodyIds.size() > 1) base += "_" + m_doc.bodyName(*m_exportBodies.begin());
    base = lib::cleanFileName(base);
    if (m_exportFormat == 2) {
        std::string path = askExportFile("STEP file", "step", base + ".step");
        if (!path.empty()) exportStep(path, m_exportBodies);
        return;
    }
    if (m_exportFormat == 1) {
        std::string path = askExportFile("3MF file", "3mf", base + ".3mf");
        if (path.empty()) return;
        std::vector<MfBody> all = mfBodies(), keep;
        for (size_t i = 0; i < all.size() && i < m_build.bodyIds.size(); i++)
            if (m_exportBodies.count(m_build.bodyIds[i])) keep.push_back(all[i]);
        if (write3mf(path, keep)) message("Exported " + std::to_string(keep.size()) + " body(s) to " + path);
        else message("Could not write " + path);
        return;
    }
    if (m_exportSplit == 1) {
        std::string path = askExportFile("STL files (one per body)", "stl", base + ".stl");
        if (path.empty()) return;
        if (path.size() > 4 && (path.substr(path.size() - 4) == ".stl" || path.substr(path.size() - 4) == ".STL")) path = path.substr(0, path.size() - 4);
        int written = 0;
        std::set<std::string> used;
        for (size_t i = 0; i < part.bodyIds.size(); i++) {
            std::string nm = lib::cleanFileName(m_doc.bodyName(part.bodyIds[i]));
            if (!used.insert(lib::lower(nm)).second) nm += "_" + std::to_string(part.bodyIds[i]);  // two bodies with one name
            std::vector<Triangle3> tris(part.tris.begin() + part.bodyTris[i].first, part.tris.begin() + part.bodyTris[i].second);
            if (writeStl(path + "_" + nm + ".stl", tris)) written++;
        }
        if (written < (int)part.bodyIds.size()) message("Could not write " + std::to_string(part.bodyIds.size() - written) + " of the files next to " + path);
        else message("Exported " + std::to_string(written) + " STL file(s) next to " + path);
        return;
    }
    std::string path = askExportFile(m_exportSplit == 2 ? "STL file (laid out for printing)" : "STL file", "stl", base + (m_exportSplit == 2 ? "_plate.stl" : ".stl"));
    if (path.empty()) return;
    std::vector<Triangle3> tris = m_exportSplit == 2 ? layoutForPrint(part) : part.tris;
    if (writeStl(path, tris)) message("Exported " + std::to_string(part.bodyIds.size()) + " body(s) to " + path);
    else message("Could not write " + path);
}
