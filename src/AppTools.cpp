// Hole, the basic shapes (box, cylinder, sphere, torus, tube) and Move/Copy on screen: their dialogs, picking in the
// view, and the arrows, rings and points to drag there.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace ui;

namespace {

const Color kPicked = {40, 140, 255, 255};
const Color kHoleRed = {232, 72, 60, 255}, kHoleLine = {255, 138, 120, 255};
const Color kAxis[3] = {{240, 82, 60, 255}, {104, 208, 74, 255}, {66, 140, 255, 255}};

enum Field {
    HoleDia = 2260, HoleDepth, HoleD2, HoleDepth2, HoleTip, HoleSink, HoleOff1, HoleOff2, HolePitch, HoleRoom,
    HoleAround = 2290, HoleAlong,      // in a round face: which way round it, and how far from the middle of its length
    SizeA = 2270, SizeB, SizeC, SizeAngle,  // length, width, height; or diameter, wall, height
    MoveX = 2280, MoveUp, MoveBack, TurnX, TurnUp, TurnBack  // along and about the axes of the world. The user's Y is Back, with the other sign
};
// The field for user axis 0..2 (X, Y, Z)
int moveField(int axis) { return MoveX + swapUpAxis(axis); }
int turnField(int axis) { return TurnX + swapUpAxis(axis); }

void triangle(Vector2 a, Vector2 b, Vector2 c, Color col) { DrawTriangle(a, b, c, col); DrawTriangle(a, c, b, col); }

void arrowTo(Vector2 from, Vector2 tip, Color c, float wide) {
    Vector2 u = Vector2Normalize(Vector2Subtract(tip, from)), n = {-u.y, u.x}, back = Vector2Subtract(tip, Vector2Scale(u, 13));
    DrawLineEx(from, back, wide, c);
    triangle(tip, Vector2Add(back, Vector2Scale(n, 7)), Vector2Subtract(back, Vector2Scale(n, 7)), c);
}

float& part(Vector3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

float fromLine(Vector2 p, Vector2 a, Vector2 b) {
    Vector2 d = Vector2Subtract(b, a);
    float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), d) / std::max(Vector2DotProduct(d, d), 1e-6f), 0, 1);
    return Vector2Distance(p, Vector2Add(a, Vector2Scale(d, t)));
}

// Where a ray meets a plane. False when it runs along it.
bool onPlane(Ray ray, Vector3 at, Vector3 n, Vector3& out) {
    float down = Vector3DotProduct(ray.direction, n);
    if (std::fabs(down) < 1e-4f) return false;
    float t = Vector3DotProduct(Vector3Subtract(at, ray.position), n) / down;
    out = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
    return t > 0;
}

float stepped(float v) {  // Shift: fine steps
    const float step = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? 0.1f : 0.5f;
    return std::round(v / step) * step + 0.0f;
}

}  // namespace

// ---------------------------------------------------------------------------
// Which dialog, opening it, and its numbers
// ---------------------------------------------------------------------------
App::ToolKind App::toolKind(const Feature& f) const {
    if (f.type == FeatureType::Hole) return ToolKind::Hole;
    if (f.type == FeatureType::Move) return ToolKind::Move;
    return f.primitive && primitiveShape(const_cast<Document&>(m_doc), f) ? ToolKind::Shape : ToolKind::None;
}

App::ToolKind App::toolOpen() const {
    const Feature* f = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr;
    return f ? toolKind(*f) : ToolKind::None;
}

// Before a dialog of these opens. An old move turned about one axis through the origin: the same as one of the three angles.
void App::openTool(int id) {
    m_moreFor = -1;
    m_dialogScroll = 0;
    Feature* f = m_doc.find(id);
    if (!f || toolKind(*f) == ToolKind::None) return;
    m_edgeBuild = buildModelBefore(m_doc, id, m_buildMemory.get());
    m_conBodies.clear();
    dropBefore();
    m_toolDrag = {};
    m_toolSpots.clear();
    m_toolSpotTris.clear();
    m_toolSlot = f->type == FeatureType::Hole ? (f->holePlaced ? (int)std::min<size_t>(f->edges.size(), 1) + 1 : 0) : -1;
    m_holeCircle = f->type == FeatureType::Hole && f->sketchId >= 0 && !f->holePlaced;
    m_holeMany   = f->type == FeatureType::Hole && f->holePlaced && !f->holeMore.empty();
    m_holeActive = 0;
    m_moveCleared = m_ptp[0].set = m_ptp[1].set = false;
    m_toolActive = MoveX;
    if (f->type == FeatureType::Move) {
        m_moveType = 0;
        if ((f->angle != 0 || f->exprs.count("angle")) && f->turn.x == 0 && f->turn.y == 0 && f->turn.z == 0) {
            static const char* keys[3] = {"turnX", "turnY", "turnZ"};
            const int k = std::clamp(f->moveAxis, 0, 2);
            part(f->turn, k) = f->angle;
            f->angle = 0;
            if (auto it = f->exprs.find("angle"); it != f->exprs.end()) { f->exprs[keys[k]] = it->second; f->exprs.erase("angle"); }
            f->pivotKind = 0;
        }
    }
}

// Undo or redo of one step (a dragged arrow, a picked face) while the dialog is open: it stays open. False if the step was the dialog itself.
bool App::toolStays() {
    const Feature* f = m_mode == Mode::EditFeature && (int)m_undo.size() > m_editBase ? m_doc.find(m_featureId) : nullptr;
    if (!f || toolKind(*f) == ToolKind::None) return false;
    const int type = m_moveType;
    const bool more = m_moreOpen, many = m_holeMany;
    const int active = m_holeActive;
    openTool(m_featureId);
    if (f->type == FeatureType::Hole && !m_holeCircle) m_holeMany = m_holeMany || many;
    m_holeActive = std::min(active, (int)f->holeMore.size());
    m_moveType = type;
    m_moreOpen = more;
    m_moreFor = m_featureId;
    m_focusField = -1;
    m_fieldUndoTaken = false;
    m_selectedFeature = m_featureId;
    return true;
}

float* App::toolNumber(int field) {
    Feature* f = m_doc.find(m_featureId);
    if (!f) return nullptr;
    switch (field) {
    case HoleDia: return &f->holeDia;
    case HoleDepth: return &f->distance;
    case HoleD2: return &f->holeD2;
    case HoleDepth2: return &f->holeDepth2;
    case HoleTip: return &f->holeTip;
    case HoleSink: return &f->holeSink;
    case HoleOff1: case HoleOff2: return &holeOff(*f, m_holeActive, field - HoleOff1);
    case HoleAround: case HoleAlong: {
        Feature* plane = m_doc.find(ownPlane(m_doc, f->sketchId));
        Feature* sk = plane ? m_doc.find(f->sketchId) : nullptr;
        if (!sk) return nullptr;
        if (field == HoleAround) return &plane->angle;
        for (Shape& s : sk->shapes) if (s.id == f->shapeId) return &s.pos.x;
        return nullptr;
    }
    case HolePitch: return &f->pitch;
    case HoleRoom: return &f->clearance;
    case MoveX: case MoveUp: case MoveBack: return &part(f->move, field - MoveX);
    case TurnX: case TurnUp: case TurnBack: return &part(f->turn, field - TurnX);
    case SizeAngle: return &f->angle;
    default: break;
    }
    Shape* s = primitiveShape(m_doc, *f);
    if (!s) return nullptr;
    if (field == SizeC) return &f->distance;
    if (field == SizeA) return f->primitive == 1 ? &s->w : f->primitive == 4 ? &s->pos.x : &s->diameter;
    if (field == SizeB) return f->primitive == 1 ? &s->h : f->primitive == 4 ? &s->diameter : f->primitive == 5 ? &f->wall : nullptr;
    return nullptr;
}

// A number was changed: what goes along with it.
void App::toolChanged(int field, float was) {
    Feature* f = m_doc.find(m_featureId);
    if (!f) return;
    if (field == SizeA || field == SizeB)
        if (Shape* s = primitiveShape(m_doc, *f)) {
            const float* v = toolNumber(field);
            sizeChanged(*s, v == &s->w ? was : s->w, v == &s->h ? was : s->h, v == &s->diameter ? was : s->diameter);
        }
    if (field == HoleDia && f->holePlaced && f->holeDia > 0)
        if (Feature* sk = m_doc.find(f->sketchId))
            for (Shape& s : sk->shapes)
                for (int k = 0; k < holeCount(*f); k++) if (s.id == holeShape(*f, k)) s.diameter = f->holeDia;
}

bool App::toolField(int id, const char* label) {
    float* v = toolNumber(id);
    if (!v) return false;
    text(label, m_panelX, m_panelY + 5, 13, col::subtle);
    Rectangle r = {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24};
    m_panelY += kRowH;
    return numberAt(id, r, *v, "", [&](float was) { toolChanged(id, was); });
}

void App::focusNumber(int id, float& value) {
    m_focusField = id;
    m_fieldFresh = true;
    m_focusFrame = m_frame;
    std::string key;
    auto* slot = exprSlot(m_doc, &value, key);
    if (slot && slot->count(key)) m_fieldBuf = shownFlipped(m_doc, &value) ? flippedFormula((*slot)[key]) : (*slot)[key];
    else m_fieldBuf = TextFormat("%g", shownNumber(value));
}

void App::focusTool(int field) {
    const Feature* f = m_doc.find(m_featureId);
    m_focusField = -1;
    if (!f) return;
    if (field < 0) {
        if (f->type == FeatureType::Hole) field = f->sketchId < 0 ? -1 : f->holeThrough ? (int)HoleDia : (int)HoleDepth;
        else if (f->type == FeatureType::Move) field = m_moveCleared || m_moveType == 3 ? -1 : m_moveType == 2 ? (int)TurnX : (int)MoveX;
        else field = SizeA;
    }
    if (field < 0) return;
    if (field >= MoveX && field <= TurnBack) m_toolActive = field;
    if (float* v = toolNumber(field)) focusNumber(field, *v);
}

// Why OK is grey
const char* App::toolUnfinished(const Feature& f) const {
    if (f.type == FeatureType::Hole) {
        if (f.sketchId < 0) return m_holeCircle ? "Click a circle in a sketch first." : "Click a face of the part first.";
        if (f.holePlaced && f.holeDia <= 0) return "The diameter must be more than 0.";
        if (!f.holeThrough && f.holeTip != 0 && (f.holeTip < 10 || f.holeTip > 179)) return "The drill point must be between 10 and 179 degrees.";
        return !f.holeThrough && std::fabs(f.distance) < 1e-4f ? "The depth can't be 0." : "";
    }
    if (f.type == FeatureType::Move) return m_moveCleared ? "Click the body to move first." : "";
    const Shape* s = primitiveShape(const_cast<Document&>(m_doc), f);
    if (!s) return "";
    if (f.primitive == 1 ? std::fabs(s->w) < 1e-3f || std::fabs(s->h) < 1e-3f : s->diameter < 1e-3f) return "Its sizes must be more than 0.";
    if (f.type == FeatureType::Extrude && std::fabs(f.distance) < 1e-4f) return "The height can't be 0.";
    if (f.primitive == 4 && s->pos.x < s->diameter / 2) return "The ring must be bigger than its tube is thick.";
    return f.primitive == 5 && f.wall <= 0 ? "The wall must be more than 0." : "";
}

std::string App::toolHint() const {
    const Feature* f = m_doc.find(m_featureId);
    if (!f) return "";
    if (f->type == FeatureType::Hole) {
        if (m_holeCircle) return f->sketchId < 0 ? "Click a circle in a sketch: the hole goes there. Esc: cancel." : "Click more circles in the same sketch, or one again to take it out. Enter: OK, Esc: cancel.";
        if (f->sketchId < 0) return "Click the face to drill in, something round to drill in the middle of, or a circle in a sketch. Esc: cancel.";
        if (m_holeMany) return f->edges.size() < 2 ? "Click the face for each hole, or an edge to measure from. Drag a dot to move that hole. Enter: OK, Esc: cancel."
                                                   : "Click the face for each hole. Click a dot to pick that hole, and type its distances. Enter: OK, Esc: cancel.";
        return f->edges.size() < 2 ? "Click an edge of the face to measure from, or drag the white dot. Type the size. Enter: OK, Esc: cancel."
                                   : "Drag the white dot or the arrow, or type a number. Enter: OK, Esc: cancel.";
    }
    if (f->type == FeatureType::Move) {
        if (m_toolSlot == 2) return "Click the point to turn around. Esc: cancel.";
        if (m_moveType == 3) return m_ptp[0].set && !m_ptp[1].set ? "Click where that point should go. Enter: OK, Esc: cancel." : "Click a point on the part to move: a corner, the middle of an edge or a hole. Enter: OK, Esc: cancel.";
        return m_moveCleared ? "Click the body to move. Esc: cancel." : "Drag an arrow, a square or a ring, or type a number. Click bodies to add them or take them out. Enter: OK, Esc: cancel.";
    }
    if (m_toolSlot == 0) return "Click a flat face, a construction plane or an origin plane for it to stand on. Esc: cancel.";
    return "Drag the arrows, or type a number (Tab: next). Enter: OK, Esc: cancel.";
}

// ---------------------------------------------------------------------------
// Hole
// ---------------------------------------------------------------------------
void App::startHole() {
    if (m_build.empty) { message("Make a solid first, then drill it"); return; }
    const PartPick* face = flatPick();
    if (!face && pickOwner() && m_picks[0].radius > 0) face = &m_picks[0];  // a round one is fine too
    const PartPick there = face ? *face : PartPick{};
    const Vector3  way = face ? m_edgeBuild.tris[face->tri].normal : Vector3{};
    enterModel();
    beginChange();
    Feature f;
    f.id          = m_doc.nextId++;
    f.type        = FeatureType::Hole;
    f.name        = m_doc.newName(f.type);
    f.cut         = true;
    f.body        = currentBody();
    f.holeThrough = false;
    f.distance    = 10;
    f.holeDia     = 6;
    f.holeD2      = 11;
    f.holeDepth2  = 4;
    f.holeTip     = 118;
    addFeature(f);
    openTool(f.id);
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    m_focusField      = -1;
    if (there.tri >= 0)  // a face is picked: where it was clicked
        if (const TriangleHit hit = hitPart(m_edgeBuild, {Vector3Add(there.at, Vector3Scale(way, 0.05f)), Vector3Negate(way)}, seenOnly())) holeOnFace(hit.tri, hit.point);
}

// The middle of the hole on its face, the way it is drilled, and its sketch's plane
bool App::holeSpot(const Feature& f, Vector3& at, Vector3& dir, SketchPlane& p, float* circle, int which) const {
    const Feature* sk = m_doc.find(f.sketchId);
    if (!sk) return false;
    for (const Shape& s : sk->shapes)
        if (s.id == holeShape(f, which < 0 ? m_holeActive : which) && s.type == ShapeType::Circle) {
            p   = sk->plane;
            at  = p.to3D(s.pos);
            dir = f.holeFlip ? p.n : Vector3Negate(p.n);
            if (circle) *circle = s.diameter;
            return true;
        }
    return false;
}

// Takes the sketch that was made for this hole away again.
void App::dropHoleSketch(Feature& f) {
    const int own = ownSketch(m_doc, f), id = f.id;
    f.sketchId = f.shapeId = -1;
    f.holePlaced = false;
    f.edges.clear();
    for (int k = 0; k < holeCount(f); k++)
        for (int e = 0; e < 2; e++) f.exprs.erase(holeOffKey(f, k, e));
    f.holeMore.clear();
    f.holeRound.clear();
    m_holeActive = 0;
    if (own < 0) return;
    for (int gone : {ownPlane(m_doc, own), own}) {
        const int at = m_doc.indexOf(gone);
        if (at < 0) continue;
        m_doc.features.erase(m_doc.features.begin() + at);  // (f is somewhere else now)
        if (m_rollback > at) m_rollback--;
    }
    (void)id;
}

void App::holeOnFace(int tri, Vector3 point) {
    const Vector3 n = Vector3Normalize(m_edgeBuild.tris[tri].normal);
    const int body = bodyOfTri(m_edgeBuild, tri);
    Feature* f = m_doc.find(m_featureId);
    con::Round round;
    const bool curved = conRound(tri, round);
    if (curved && Vector3DotProduct(n, Vector3Subtract(point, Vector3Add(round.centre, Vector3Scale(round.dir, Vector3DotProduct(Vector3Subtract(point, round.centre), round.dir))))) < 0) {
        message("A hole can't start on the inside of another one: click the outside");
        return;
    }
    if (Vector3 at, dir; f->holePlaced && !curved && ownPlane(m_doc, f->sketchId) < 0) {  // on the face it is on already: just another place on it
        SketchPlane p;
        if (holeSpot(*f, at, dir, p) && Vector3DotProduct(p.n, n) > 0.9999f && std::fabs(Vector3DotProduct(Vector3Subtract(point, at), n)) < 1e-2f && (f->body == 0 || f->body == body)) {
            if (m_holeMany) addHole(p.to2D(point)); else holeTo(p.to2D(point));
            return;
        }
        if (!f->holeMore.empty()) { message("These holes all sit on one face. Press OK, then make a new hole for this one"); return; }
    }
    if (m_featureIsNew && !f->holePlaced && !f->holeThrough && f->distance == 10)  // in a sheet it goes through: nobody drills 10 mm into 2
        for (const auto& [step, place] : m_edgeBuild.sheets)
            if (place.body == body) f->holeThrough = true;
    if (f->sketchId >= 0) { dropHoleSketch(*f); f = m_doc.find(m_featureId); }
    int at = m_doc.indexOf(f->id);
    Feature lean;  // round: a hidden plane against it, for the sketch to lie on
    if (curved) {
        lean.id      = m_doc.nextId++;
        lean.type    = FeatureType::Construct;
        lean.conKind = ConKind::TangentPlane;
        lean.name    = m_doc.newName(lean.conKind);
        lean.hidden  = true;
        lean.angle   = std::round(con::tangentAngle(round, point) / 15) * 15 + 0.0f;
        ConRef ref;
        ref.kind = ConRef::Round;
        ref.body = body;
        lean.conRefs = {ref};
        lean.edges   = {{point, point, n, {0, 0, 0}, false}};
    }
    int cap = 1, owner = tri < (int)m_edgeBuild.triFeature.size() ? m_edgeBuild.triFeature[tri] : -1;
    int on = findCapFace(m_doc, point, n, cap, owner);
    if (m_doc.indexOf(on) >= at) on = -1;
    Feature sk;
    sk.id            = m_doc.nextId++;
    sk.type          = FeatureType::Sketch;
    sk.name          = m_doc.newName(sk.type);
    sk.hidden        = true;
    sk.plane         = planeFromFace(point, n);
    sk.planeName     = "Face";
    sk.attachFeature = on;
    sk.attachCap     = cap;
    sk.edges         = {{point, point, n, {0, 0, 0}, false}};
    if (curved) {
        const Vector3 axis = con::steady(round.dir), out = Vector3Normalize(Vector3Subtract(point, Vector3Add(round.centre, Vector3Scale(round.dir, Vector3DotProduct(Vector3Subtract(point, round.centre), round.dir)))));
        sk.plane         = con::againstRound(Vector3Add(round.centre, Vector3Scale(out, round.radius)), out, axis);
        sk.planeName     = kRoundPlane;
        sk.conId         = lean.id;
        sk.attachFeature = -1;
        sk.edges.clear();
    }
    Shape c;
    c.id       = sk.nextShapeId++;
    c.type     = ShapeType::Circle;
    c.pos      = sk.plane.to2D(point);
    c.pos      = {std::round(c.pos.x * 2) / 2, std::round(c.pos.y * 2) / 2};
    if (curved) c.pos.y = 0;  // straight at the axis
    if (f->holeDia <= 0) f->holeDia = 6;
    c.diameter = f->holeDia;
    sk.shapes  = {c};
    f->sketchId   = sk.id;
    f->shapeId    = c.id;
    f->holePlaced = true;
    f->holeFlip   = false;
    if (f->body != 0 || m_featureIsNew) f->body = body;
    if (curved) {
        m_doc.features.insert(m_doc.features.begin() + at++, lean);
        if (m_rollback >= 0) m_rollback++;
    }
    m_doc.features.insert(m_doc.features.begin() + at, sk);
    if (m_rollback >= 0) m_rollback++;
    m_holeCircle = false;
    m_toolSlot   = 1;
    m_dirty      = true;
    rebuild();
    focusTool();
}

// Which way into the part from a circle on this plane: true = the way the plane points, false = the other way. Where the nearest
// material is, and when it is just as near on both sides, where there is most of it.
bool drillsForward(const BuildResult& part, const SketchPlane& p, const Shape& circle) {
    double gap[2] = {}, deep[2] = {};  // behind the plane, in front of it
    const double none = 1e6;
    for (int k = 0; k < 9; k++) {  // in the middle and around it, so that a hole that is there already isn't all it sees
        const float turn = k * 0.7f + 0.13f, r = k ? 0.45f * circle.diameter : 0.0f;
        const Vector2 at = {circle.pos.x + r * std::cos(turn), circle.pos.y + r * std::sin(turn)};
        std::vector<std::pair<double, int>> hits;  // where the line through it goes in (1) and out (-1)
        for (const Triangle3& t : part.tris) {
            const float way = Vector3DotProduct(t.normal, p.n);
            if (std::fabs(way) < 1e-5f) continue;
            const Vector2 a = p.to2D(t.a), b = p.to2D(t.b), c = p.to2D(t.c);
            const auto side = [&](Vector2 u, Vector2 v) { return ((double)v.x - u.x) * ((double)at.y - u.y) - ((double)v.y - u.y) * ((double)at.x - u.x); };
            const double s0 = side(a, b), s1 = side(b, c), s2 = side(c, a);
            if ((s0 < 0 || s1 < 0 || s2 < 0) && (s0 > 0 || s1 > 0 || s2 > 0)) continue;
            hits.push_back({Vector3DotProduct(Vector3Subtract(t.a, p.to3D(at)), t.normal) / way, way < 0 ? 1 : -1});
        }
        std::sort(hits.begin(), hits.end());
        double near[2] = {none, none};
        int in = 0;
        for (size_t h = 0; h + 1 < hits.size(); h++) {
            in += hits[h].second;
            const double from = hits[h].first, to = hits[h + 1].first;
            if (in <= 0 || to - from < 1e-3) continue;
            if (to > 1e-3) { deep[1] += to - std::max(from, 0.0); near[1] = std::min(near[1], std::max(from, 0.0)); }
            if (from < -1e-3) { deep[0] += std::min(to, 0.0) - from; near[0] = std::min(near[0], std::max(-to, 0.0)); }
        }
        for (int s = 0; s < 2; s++) gap[s] += near[s] / 9;
    }
    if (std::fabs(gap[0] - gap[1]) > 1e-2) return gap[1] < gap[0];
    if (std::fabs(deep[0] - deep[1]) > 1e-2) return deep[1] > deep[0];
    const Vector3 middle = Vector3Scale(Vector3Add(part.boundsMin, part.boundsMax), 0.5f);  // (the circle is beside the part)
    return Vector3DotProduct(Vector3Subtract(middle, p.origin), p.n) > 0.01f;
}

void App::holeOnCircle(int sketchId, int shapeId) {
    Feature* f = m_doc.find(m_featureId);
    const Feature* sk = m_doc.find(sketchId);
    const Shape* c = nullptr;
    if (sk) for (const Shape& s : sk->shapes) if (s.id == shapeId && s.type == ShapeType::Circle) c = &s;
    if (!c) { message("Click a circle: the hole goes where the circle is"); return; }
    if (m_doc.indexOf(sketchId) > m_doc.indexOf(f->id)) { message("That sketch comes after the hole in the timeline"); return; }
    if (m_holeCircle && f->sketchId == sketchId) {  // one more, or one less
        for (int k = 0; k < holeCount(*f); k++) if (holeShape(*f, k) == shapeId) { if (holeCount(*f) > 1) dropHole(k); return; }
        f->holeMore.push_back({shapeId});
        m_dirty = true;
        rebuild();
        return;
    }
    dropHoleSketch(*f);
    f = m_doc.find(m_featureId);
    const Feature& on = *m_doc.find(sketchId);
    f->sketchId   = sketchId;
    f->shapeId    = shapeId;
    f->holeFlip   = drillsForward(m_edgeBuild, on.plane, *c);
    f->holePlaced = false;
    if (f->holeScrew < 0) { f->holeDia = 0; f->exprs.erase("holeDia"); }  // the size of the circle
    m_doc.find(sketchId)->hidden = true;
    m_holeCircle = true;
    m_dirty = true;
    rebuild();
    focusTool();
}

// The middle of the picked hole goes here on its face. Measured from edges: the distances follow.
void App::holeTo(Vector2 to) {
    Feature* f = m_doc.find(m_featureId);
    Feature* sk = f ? m_doc.find(f->sketchId) : nullptr;
    if (!sk || !f->holePlaced) return;
    f->holeRound.erase(holeShape(*f, m_holeActive));  // (it leaves the middle it was in)
    to = {stepped(to.x), ownPlane(m_doc, sk->id) >= 0 ? 0 : stepped(to.y)};  // (in a round face it keeps pointing at the axis)
    auto now = m_build.foundEdges.find(f->id);
    for (size_t k = 0; k < f->edges.size() && k < 2; k++) {
        Vector2 on, in;
        const EdgeRef& e = now != m_build.foundEdges.end() && k < now->second.size() ? now->second[k] : f->edges[k];
        if (!holeEdge(e, sk->plane, on, in)) continue;
        holeOff(*f, m_holeActive, (int)k) = stepped(Vector2DotProduct(Vector2Subtract(to, on), in));
        f->exprs.erase(holeOffKey(*f, m_holeActive, (int)k));
    }
    for (Shape& s : sk->shapes) if (s.id == holeShape(*f, m_holeActive)) { s.pos = to; s.exprs.erase("x"); s.exprs.erase("y"); }
    m_dirty = true;
    rebuild();
}

// One more hole on the same face, like the ones that are there
void App::addHole(Vector2 at) {
    Feature* f = m_doc.find(m_featureId);
    Feature* sk = f ? m_doc.find(f->sketchId) : nullptr;
    if (!sk || !f->holePlaced) return;
    Shape c;
    c.id       = sk->nextShapeId++;
    c.type     = ShapeType::Circle;
    c.diameter = f->holeDia;
    sk->shapes.push_back(c);
    f->holeMore.push_back({c.id});
    m_holeActive = (int)f->holeMore.size();
    holeTo(at);
    focusTool(f->edges.empty() ? -1 : (int)HoleOff1);
}

void App::dropHole(int k) {
    Feature* f = m_doc.find(m_featureId);
    if (!f || f->holeMore.empty()) return;
    removeHole(m_doc, *f, k);
    if (m_holeActive > k || m_holeActive > (int)f->holeMore.size()) m_holeActive--;
    m_focusField = -1;
    m_dirty = true;
    rebuild();
}

void App::holeEdgePick(int seg) {
    Feature* f = m_doc.find(m_featureId);
    Vector3 at, dir;
    SketchPlane p;
    if (!f || !holeSpot(*f, at, dir, p)) return;
    const bool chain = std::exchange(m_edgeChain, false);  // a straight edge that runs on into a bend or a rounding is still straight
    const bool round = edgePick(seg).size() > 1;
    m_edgeChain = chain;
    if (round) { message("Pick a straight edge to measure from"); return; }
    const EdgeRef e = edgeChain(seg);
    Vector2 on, in;
    if (!holeEdge(e, p, on, in)) return;
    const size_t slot = std::min<size_t>(m_toolSlot == 2 ? 1 : 0, f->edges.size());
    if (f->edges.size() > 1 - slot && f->edges.size() >= 1) {  // the other one
        const size_t other = 1 - slot;
        Vector2 on2, in2;
        if (other < f->edges.size() && holeEdge(f->edges[other], p, on2, in2) && std::fabs(in.x * in2.y - in.y * in2.x) < 0.02f) {
            message("That edge runs the same way as the other: pick one that crosses it");
            return;
        }
    }
    if (slot < f->edges.size()) f->edges[slot] = e; else f->edges.push_back(e);
    for (int k = 0; k < holeCount(*f); k++) {
        SketchPlane same;
        if (!holeSpot(*f, at, dir, same, nullptr, k)) continue;
        const float off = Vector2DotProduct(Vector2Subtract(p.to2D(at), on), in);
        holeOff(*f, k, (int)slot) = k == m_holeActive ? std::round(off * 2) / 2 : std::round(off * 100) / 100;  // the others stay put
        f->exprs.erase(holeOffKey(*f, k, (int)slot));
    }
    m_toolSlot = 2;
    m_dirty = true;
    rebuild();
    focusTool(slot ? HoleOff2 : HoleOff1);
}

// Round things under the face: screw posts and holes in the part below, so that holes in a lid land right over them.
// Each is moved up to the face; its `ref` stays where it is.
void App::roundsBelow(const SketchPlane& p) {
    std::set<int> depths;  // in 1/100 mm
    auto depth = [&](Vector3 v) { return Vector3DotProduct(Vector3Subtract(v, p.origin), p.n); };
    for (size_t i = 0; i < m_edgeBuild.edges.size(); i++) {
        const auto& [a, b] = m_edgeBuild.edges[i];
        if (const float d = depth(a); d < -0.02f && std::fabs(d - depth(b)) < 1e-3f && !m_hiddenBodies.count(m_edgeBuild.edgeBody[i])) depths.insert((int)std::round(d * 100));
    }
    int looked = 0;
    for (auto it = depths.rbegin(); it != depths.rend() && looked < 40; ++it, looked++) {  // the nearest first
        SketchPlane at = p;
        at.origin = Vector3Add(p.origin, Vector3Scale(p.n, *it / 100.0f));
        for (PartEdge e : edgesIn(m_edgeBuild, at, m_hiddenBodies)) {
            if (!e.round) continue;
            e.centre = p.to3D(p.to2D(e.centre));
            bool there = false;
            for (const PartEdge& o : m_holeRounds) there = there || Vector3Distance(o.centre, e.centre) < 0.02f;
            if (!there) m_holeRounds.push_back(e);
        }
    }
}

// The circle on this face that the mouse is on, or close to the middle of (inside it, on top of a post)
void App::roundUnderMouse(const SketchPlane& p, const TriangleHit& hit) {
    if (m_holeRoundsBuild != m_buildCount || Vector3Distance(p.n, m_holeRoundsOn.n) > 1e-4f || std::fabs(Vector3DotProduct(Vector3Subtract(p.origin, m_holeRoundsOn.origin), p.n)) > 1e-3f) {
        m_holeRounds = edgesIn(m_edgeBuild, p, m_hiddenBodies);
        m_holeRounds.erase(std::remove_if(m_holeRounds.begin(), m_holeRounds.end(), [](const PartEdge& e) { return !e.round && !e.arc; }), m_holeRounds.end());
        m_holeRoundsFlat = m_holeRounds.size();
        roundsBelow(p);
        m_holeRoundsOn = p;
        m_holeRoundsBuild = m_buildCount;
    }
    const Vector2 mouse = GetMousePosition();
    Vector2 on;
    if (!p.intersect(ui::toWorldRay(mouse, m_orbit.camera()), on)) return;
    float best = 1e30f;
    for (size_t k = 0; k < m_holeRounds.size(); k++) {
        const PartEdge& e = m_holeRounds[k];
        const float mm = pixelAt(e.centre), r = e.radius / mm, d = Vector2Distance(on, p.to2D(e.centre)) / mm;
        const bool below = k >= m_holeRoundsFlat;
        bool rim = !below && std::fabs(d - r) < 6 && !(hit && hit.distance < Vector3Distance(m_orbit.camera().position, p.to3D(on)) - 0.05f);  // (not behind something)
        if (rim && e.arc) rim = fromLine(mouse, ui::toScreen(e.ref.a, m_orbit.camera()), ui::toScreen(e.ref.b, m_orbit.camera())) < 6 || Vector3Distance(p.to3D(on), Vector3Lerp(e.from, e.to, 0.5f)) < Vector3Distance(e.from, e.to) / 2 + mm * 4;
        const bool middle = e.round && hit && std::fabs(Vector3DotProduct(Vector3Subtract(hit.point, e.centre), p.n)) < 1e-2f && d < r &&
                            ((d < r * 0.8f && r < 45 && !below) || Vector2Distance(mouse, ui::toScreen(e.centre, m_orbit.camera())) < 14);  // (anywhere on a small post)
        const float far = rim ? std::fabs(d - r) : d;
        if ((rim || middle) && far < best) { best = far; m_holeRound = (int)k; }
    }
}

// A click on it: the hole goes in the middle, and stays there when the round thing moves.
void App::holeOnRound() {
    const PartEdge on = m_holeRounds[m_holeRound];
    Feature* f = m_doc.find(m_featureId);
    bool pin = false;  // clicked on top of a pin, not beside a hole
    if (m_hoverFace >= 0 && m_hoverFace < (int)m_edgeBuild.tris.size()) {
        const Triangle3& t = m_edgeBuild.tris[m_hoverFace];
        pin = Vector3Distance(Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3), on.centre) < on.radius;
    }
    Vector3 at, dir;
    SketchPlane p;
    auto fits = [&] { return f->holePlaced && holeSpot(*f, at, dir, p) && std::fabs(Vector3DotProduct(p.n, m_holeRoundsOn.n)) > 0.9999f && std::fabs(Vector3DotProduct(Vector3Subtract(on.centre, p.origin), p.n)) < 1e-2f; };
    if (fits()) {
        for (int k = 0; k < holeCount(*f) && m_holeMany; k++)  // there is one here already: that one
            if (holeSpot(*f, at, dir, p, nullptr, k) && Vector3Distance(at, on.centre) < 1e-2f) { m_holeActive = k; return; }
        if (m_holeMany) addHole(p.to2D(on.centre)); else holeTo(p.to2D(on.centre));
    } else {
        int tri = m_hoverFace;
        for (int k = 0; k < (int)m_edgeBuild.tris.size() && tri < 0; k++) {  // clicked on its edge: a face beside it, in the same plane
            const Triangle3& t = m_edgeBuild.tris[k];
            if (Vector3DotProduct(t.normal, m_holeRoundsOn.n) < 0.9999f || std::fabs(Vector3DotProduct(Vector3Subtract(t.a, on.centre), t.normal)) > 1e-2f) continue;
            for (Vector3 v : {t.a, t.b, t.c}) if (Vector3Distance(v, on.ref.a) < 1e-3f) tri = k;
        }
        if (tri < 0) return;
        holeOnFace(tri, on.centre);
    }
    f = m_doc.find(m_featureId);
    Feature* sk = m_doc.find(f->sketchId);
    if (!sk || !fits()) return;
    const int shape = holeShape(*f, m_holeActive);
    for (Shape& s : sk->shapes) if (s.id == shape) s.pos = p.to2D(on.centre);
    f->holeRound[shape] = on.ref;
    // On top of a pin: the size it starts out with would drill the whole pin away. Half the pin is a hole you can see and change.
    if (pin && m_featureIsNew && f->holeScrew < 0 && f->holeKind == 0 && f->holeDia >= on.radius * 1.8f) f->holeDia = std::max(0.5f, std::round(on.radius * 2) / 2);
    m_dirty = true;
    rebuild();
    focusTool();
}

// How far a through hole goes: to the far side of what it cuts.
float App::holeReach(const Feature& f, Vector3 at, Vector3 dir) const {
    float far = 1;
    for (size_t b = 0; b < m_edgeBuild.bodyIds.size(); b++) {
        if (f.body != 0 && m_edgeBuild.bodyIds[b] != std::max(1, f.body)) continue;
        for (size_t k = m_edgeBuild.bodyTris[b].first; k < m_edgeBuild.bodyTris[b].second; k++)
            for (Vector3 v : {m_edgeBuild.tris[k].a, m_edgeBuild.tris[k].b, m_edgeBuild.tris[k].c}) far = std::max(far, Vector3DotProduct(Vector3Subtract(v, at), dir));
    }
    return far;
}

// While drilling, the part is shown without the hole and the hole in red, as it is easier to see where it goes.
const std::vector<PartMesh>& App::beforeParts() const {
    if (m_beforeParts.empty())
        for (size_t i = 0; i < m_edgeBuild.bodyIds.size(); i++) {
            auto [a, b] = m_edgeBuild.bodyTris[i];
            m_beforeParts.emplace_back();
            uploadPart(m_beforeParts.back(), std::vector<Triangle3>(m_edgeBuild.tris.begin() + a, m_edgeBuild.tris.begin() + b), m_shader);
            uploadEdgesOf(m_beforeParts.back(), m_edgeBuild, m_edgeBuild.bodyIds[i]);
        }
    return m_beforeParts;
}

void App::dropBefore() {
    for (PartMesh& p : m_beforeParts) dropPart(p);
    m_beforeParts.clear();
}

// ---------------------------------------------------------------------------
// Basic shapes
// ---------------------------------------------------------------------------
// Put the shape on another plane. `at`: where its middle goes.
void App::shapeOn(SketchPlane plane, const std::string& name, Vector3 at, int conId) {
    Feature* f = m_doc.find(m_featureId);
    Shape* s = f ? primitiveShape(m_doc, *f) : nullptr;
    if (!s) return;
    Feature* sk = m_doc.find(f->sketchId);
    const bool ground = name == "Top", face = name == "Face";
    sk->conId = -1;
    sk->attachFeature = -1;
    sk->edges.clear();
    sk->planeOffset = sk->planeTilt = 0;
    sk->exprs.erase("planeOffset");
    sk->exprs.erase("planeTilt");
    if (f->type == FeatureType::Revolve) {  // a profile that stands on the plane and is spun around its middle line
        if (ground) { sk->plane = frontPlane(); sk->planeName = "Front"; }
        else {
            sk->plane = {at, plane.u, plane.n, Vector3CrossProduct(plane.u, plane.n)};
            sk->planeName = "On " + (face ? std::string("a face") : name);
        }
    } else {
        sk->plane = plane;
        sk->planeName = name;
        sk->conId = conId;
        if (face) {
            sk->attachFeature = m_hoverFaceAttach;
            sk->attachCap = m_hoverFaceCap;
            sk->edges = {{m_hoverFacePoint, m_hoverFacePoint, plane.n, {0, 0, 0}, false}};
        }
        const Vector2 to = plane.to2D(at);
        s->pos = s->type == ShapeType::Rect ? Vector2{std::round(to.x) - s->w / 2, std::round(to.y) - s->h / 2} : Vector2{std::round(to.x), std::round(to.y)};
        s->exprs.erase("x");
        s->exprs.erase("y");
    }
    m_toolSlot = -1;
    m_dirty = true;
    rebuild();
    focusTool();
}

// ---------------------------------------------------------------------------
// Move
// ---------------------------------------------------------------------------
std::vector<int> App::movedBodies(const Feature& f) const {
    return f.moveBodies.empty() ? std::vector<int>{std::max(1, f.body)} : f.moveBodies;
}

// The same bodies as they stand after the move: themselves, or their copies
std::vector<int> App::moveResult(const Feature& f) const {
    if (f.moveBodies.empty()) return {f.copyBody > 0 ? f.copyBody : std::max(1, f.body)};
    return f.copyBodies.empty() ? f.moveBodies : f.copyBodies;
}

void App::setMoved(Feature& f, std::vector<int> bodies, bool copy) {
    std::map<int, int> had;  // a body that was copied already keeps its copy: later features may use it
    const std::vector<int> was = movedBodies(f), out = moveResult(f);
    if (f.copyBody > 0 || !f.copyBodies.empty())
        for (size_t k = 0; k < was.size() && k < out.size(); k++) had[was[k]] = out[k];
    f.copyBody = 0;
    f.copyBodies.clear();
    f.moveBodies.clear();
    f.body = bodies[0];
    if (bodies.size() > 1) f.moveBodies = bodies;
    if (copy) {
        int next = maxBody(f.id);
        for (auto [b, c] : had) next = std::max(next, c);
        std::vector<int> to;
        for (int b : bodies) to.push_back(had.count(b) ? had[b] : ++next);
        if (bodies.size() > 1) f.copyBodies = to; else f.copyBody = to[0];
    }
    m_dirty = true;
    rebuild();
}

void App::moveClick(int body) {
    Feature* f = m_doc.find(m_featureId);
    if (!f || body < 0) return;
    std::vector<int> now = movedBodies(*f), out = moveResult(*f);
    const bool copy = f->copyBody > 0 || !f->copyBodies.empty();
    if (copy) for (size_t k = 0; k < out.size() && k < now.size(); k++) if (out[k] == body) body = now[k];
    if (m_moveCleared) now.clear();
    const bool in = std::find(now.begin(), now.end(), body) != now.end();
    for (int b : joinedBodies(m_doc, m_build, body)) {
        auto it = std::find(now.begin(), now.end(), b);
        if (in && it != now.end()) now.erase(it);
        if (!in && it == now.end()) now.push_back(b);
    }
    if (now.empty()) return;  // the last one stays: the cross in the dialog lets go of it
    if (std::string lock = lockedPart(now); !lock.empty()) { message(lock + " is locked in place. Right-click it to unlock it."); return; }
    m_moveCleared = false;
    setMoved(*f, now, copy);
    focusTool();
}

// What it turns around, where that was before the move
Vector3 App::movePivotNow(const Feature& f) const {
    if (f.pivotKind == 2) return f.pivot;
    if (f.pivotKind == 1) {
        if (auto it = m_build.movePivot.find(f.id); it != m_build.movePivot.end()) return it->second;
        return {0, 0, 0};
    }
    return {0, 0, 0};
}

// Another point to turn around. What is moved stays where it is now: the distances make up for it.
void App::setPivot(int kind, Vector3 point) {
    Feature* f = m_doc.find(m_featureId);
    if (!f) return;
    const Vector3 was = movePivotNow(*f);
    f->pivotKind = kind;
    f->pivot = kind == 2 ? point : Vector3{0, 0, 0};
    m_dirty = true;
    rebuild();
    f = m_doc.find(m_featureId);
    if (f->turn.x == 0 && f->turn.y == 0 && f->turn.z == 0) return;
    const Vector3 by = Vector3Subtract(was, movePivotNow(*f)), more = Vector3Subtract(by, turnedBy(by, f->turn));
    if (Vector3Length(more) < 1e-4f) return;
    f->move = Vector3Add(f->move, more);
    for (const char* k : {"moveX", "moveY", "moveZ"}) f->exprs.erase(k);
    rebuild();
}

// ---------------------------------------------------------------------------
// Pointing and clicking in the view
// ---------------------------------------------------------------------------
// The corners, edge middles and hole middles of the flat face under the mouse, and the one nearest to it
void App::findSpots(const BuildResult& b) {
    m_toolSpot = -1;
    const Vector2 mouse = GetMousePosition();
    const TriangleHit hit = hitPart(b, ui::toWorldRay(mouse, m_orbit.camera()), seenOnly());
    if (m_toolSpotBuild != m_buildCount) { m_toolSpots.clear(); m_toolSpotTris.clear(); m_toolSpotBuild = m_buildCount; }
    auto nearest = [&](float reach) {
        for (size_t k = 0; k < m_toolSpots.size(); k++)
            if (float d = Vector2Distance(ui::toScreen(m_toolSpots[k].at, m_orbit.camera()), mouse); d < reach) { reach = d; m_toolSpot = (int)k; }
    };
    nearest(13);
    if (m_toolSpot >= 0 || !hit) { if (!hit && m_toolSpot < 0) { m_toolSpots.clear(); m_toolSpotTris.clear(); } return; }
    if (std::find(m_toolSpotTris.begin(), m_toolSpotTris.end(), hit.tri) != m_toolSpotTris.end()) return;
    m_toolSpotTris.clear();
    flatFaceLoops(b, hit.tri, nullptr, &m_toolSpotTris);
    std::vector<std::array<Vector3, 3>> face;
    for (int t : m_toolSpotTris) face.push_back({b.tris[t].a, b.tris[t].b, b.tris[t].c});
    m_toolSpots = facePoints(face, b.tris[hit.tri].normal);
    nearest(13);
}

void App::toolHover() {
    const Feature* f = m_doc.find(m_featureId);
    const ToolKind kind = toolOpen();
    const Vector2 mouse = GetMousePosition();
    const Ray ray = ui::toWorldRay(mouse, m_orbit.camera());
    m_hoverBody = -1;
    m_toolSpot = -1;
    m_holeRound = -1;
    if (m_toolDrag.live) return;
    for (const ToolHandle& h : toolHandles()) if ((h.boxed && CheckCollisionPointRec(mouse, h.box)) || handleGap(h, mouse) < 1) return;  // over an arrow, not the part
    if (kind == ToolKind::Move) {
        if (m_moveType == 3 || m_toolSlot == 2) findSpots(m_build);
        else m_hoverBody = pickBody();
        return;
    }
    if (kind == ToolKind::Shape && m_toolSlot != 0) return;
    const TriangleHit hit = hitPart(m_edgeBuild, ray, seenOnly());
    if (kind == ToolKind::Shape) {
        float best = 1e30f, d;
        con::Round r;
        if (hit && !conRound(hit.tri, r)) {
            best = hit.distance;
            const Vector3 n = m_edgeBuild.tris[hit.tri].normal;
            m_hoverPlane = 3;
            m_hoverFace = hit.tri;
            m_hoverFacePlane = planeFromFace(hit.point, n);
            m_hoverFacePoint = hit.point;
            m_hoverFaceAttach = findCapFace(m_doc, hit.point, n, m_hoverFaceCap, hit.tri < (int)m_edgeBuild.triFeature.size() ? m_edgeBuild.triFeature[hit.tri] : -1);
            if (m_doc.indexOf(m_hoverFaceAttach) >= m_doc.indexOf(f->sketchId)) m_hoverFaceAttach = -1;
        }
        const SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
        const bool onFace = m_hoverPlane == 3;  // the planes go through the middle of most parts: a face under the pointer is what is meant
        for (int i = 0; i < 3 && !onFace; i++)
            if (Vector2 p; planes[i].intersect(ray, p, &d) && std::fabs(p.x) < 50 && std::fabs(p.y) < 50 && d < best) { best = d; m_hoverPlane = i; m_hoverFace = -1; }
        if (int id = pickConstruct(1 << ConGeom::Plane, false, &d); id >= 0 && d < best && m_doc.indexOf(id) < m_doc.indexOf(f->sketchId)) { m_hoverPlane = 4; m_hoverCon = id; m_hoverFace = -1; }
        return;
    }
    // hole
    if (m_holeCircle || f->sketchId < 0) {
        pickProfileUnderMouse(m_hoverSketch, m_hoverProfile);
        const Feature* sk = m_doc.find(m_hoverSketch);
        bool circle = false;
        if (sk) for (const Shape& s : sk->shapes) circle = circle || (s.id == m_hoverProfile && s.type == ShapeType::Circle);
        if (!circle || m_doc.indexOf(m_hoverSketch) > m_doc.indexOf(f->id) || (!m_holeCircle && sk->hidden)) m_hoverSketch = m_hoverProfile = -1;
        if (m_holeCircle || m_hoverSketch >= 0) return;
    }
    Vector3 at, dir;
    SketchPlane p;
    if (f->holePlaced && ownPlane(m_doc, f->sketchId) < 0 && holeSpot(*f, at, dir, p)) roundUnderMouse(p, hit);
    if (con::Round r; m_holeRound < 0 && hit && !conRound(hit.tri, r)) roundUnderMouse(planeFromFace(hit.point, m_edgeBuild.tris[hit.tri].normal), hit);
    if (m_holeRound >= 0) {
        if (con::Round r; hit && !conRound(hit.tri, r) && Vector3DotProduct(m_edgeBuild.tris[hit.tri].normal, m_holeRoundsOn.n) > 0.9999f &&
            std::fabs(Vector3DotProduct(Vector3Subtract(hit.point, m_holeRoundsOn.origin), m_holeRoundsOn.n)) < 1e-2f) { m_hoverFace = hit.tri; m_hoverFacePoint = hit.point; }
        return;
    }
    if (m_toolSlot > 0 && holeSpot(*f, at, dir, p)) {
        float best = 9;
        ui::ScreenView screen(m_orbit.camera());
        const PickFilter seen = seenOnly();
        for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
            const auto& [a, b] = m_edgeBuild.edges[k];
            if (std::fabs(Vector3DotProduct(Vector3Subtract(a, at), p.n)) > 1e-2f || std::fabs(Vector3DotProduct(Vector3Subtract(b, at), p.n)) > 1e-2f) continue;
            const int body = k < m_edgeBuild.edgeBody.size() ? m_edgeBuild.edgeBody[k] : 0;
            if ((f->body != 0 && body != f->body) || (seen && !seen(body, a) && !seen(body, b)) || Vector3Length(m_edgeBuild.edgeNormals[k].first) < 0.5f) continue;
            if (float d = fromLine(mouse, screen(a), screen(b)); d < best) { best = d; m_hoverEdge = (int)k; }
        }
        if (m_hoverEdge >= 0) return;
    }
    if (hit) { m_hoverFace = hit.tri; m_hoverFacePoint = hit.point; }
}

void App::toolClick() {
    Feature* f = m_doc.find(m_featureId);
    switch (toolOpen()) {
    case ToolKind::Hole:
        if (m_hoverSketch >= 0) holeOnCircle(m_hoverSketch, m_hoverProfile);
        else if (m_holeCircle) message("Click a circle: the hole goes where the circle is");
        else if (m_holeRound >= 0) holeOnRound();
        else if (m_hoverEdge >= 0) holeEdgePick(m_hoverEdge);
        else if (m_hoverFace >= 0) holeOnFace(m_hoverFace, m_hoverFacePoint);
        break;
    case ToolKind::Shape: {
        if (m_toolSlot != 0 || m_hoverPlane < 0) break;
        const Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
        const SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
        static const char* names[3] = {"Top", "Front", "Right"};
        if (m_hoverPlane < 3) shapeOn(planes[m_hoverPlane], names[m_hoverPlane], {0, 0, 0});
        else if (m_hoverPlane == 3) {
            const int body = bodyOfTri(m_edgeBuild, m_hoverFace);
            if (m_featureIsNew) { if (f->body > maxBody(f->id) || !f->cut) f->body = body; }  // it grows out of that part
            shapeOn(m_hoverFacePlane, "Face", m_hoverFacePoint);
        } else if (const ConGeom* g = conGeom(m_hoverCon)) {
            Vector3 at = g->plane.origin;
            if (Vector2 p; g->plane.intersect(ray, p)) at = g->plane.to3D(p);
            shapeOn(g->plane, m_doc.find(m_hoverCon)->name, at, m_hoverCon);
        }
        break;
    }
    case ToolKind::Move: {
        if (m_toolSlot != 2 && m_moveType != 3) { moveClick(m_hoverBody); break; }
        if (m_toolSpot < 0) { message("Click a corner, the middle of an edge or the middle of a hole"); break; }
        const Vector3 at = m_toolSpots[m_toolSpot].at;
        if (m_toolSlot == 2) {  // the point is clicked where it is now; the move is about where it was
            m_toolSlot = -1;
            Vector3 c = movePivotNow(*f), back = Vector3Subtract(at, Vector3Add(c, f->move));
            const Vector3 x = turnedBy({1, 0, 0}, f->turn), y = turnedBy({0, 1, 0}, f->turn), z = turnedBy({0, 0, 1}, f->turn);
            const int hitBody = bodyOfTri(m_build, m_toolSpotTris.empty() ? 0 : m_toolSpotTris[0]);
            const std::vector<int> moved = moveResult(*f);
            const bool along = std::find(moved.begin(), moved.end(), hitBody) != moved.end();
            setPivot(2, along ? Vector3Add(c, {Vector3DotProduct(back, x), Vector3DotProduct(back, y), Vector3DotProduct(back, z)}) : at);
            focusTool(TurnX);
            break;
        }
        if (!m_ptp[0].set || m_ptp[1].set) { m_ptp[0] = {true, at}; m_ptp[1].set = false; break; }
        m_ptp[1] = {true, at};
        f->move = Vector3Add(f->move, Vector3Subtract(at, m_ptp[0].at));
        for (float* v : {&f->move.x, &f->move.y, &f->move.z}) *v = std::round(*v * 1000) / 1000 + 0.0f;
        for (const char* k : {"moveX", "moveY", "moveZ"}) f->exprs.erase(k);
        m_dirty = true;
        rebuild();
        break;
    }
    case ToolKind::None: break;
    }
}

// ---------------------------------------------------------------------------
// What can be dragged: arrows, squares, rings and the dot in the middle of a hole
// ---------------------------------------------------------------------------
// mm per pixel at a point (things far away are smaller)
float App::pixelAt(Vector3 p) const {
    const Camera cam = m_orbit.camera();
    if (m_orbit.ortho()) return pixelSize();
    const Vector3 look = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    return pixelSize() * std::max(0.01f, Vector3DotProduct(Vector3Subtract(p, cam.position), look)) / std::max(0.01f, m_orbit.distance());
}

// The box with a number beside `at`: clear of the dialog and the edges of the view.
Rectangle App::boxBeside(Vector2 at, Vector2 dir) const {
    Rectangle r = {dir.x < -0.35f ? at.x - 124 : at.x + 20, at.y - 13 + 14 * dir.y, 104, 26};
    const float right = (panelVisible() ? m_dialogRect.x : (float)ui::screenW()) - r.width - 10;
    if (r.x > right) r.x = std::max((float)kViewLeft + 10, std::min(right, at.x - 20 - r.width));
    r.x = std::max(r.x, (float)kPanelLeft + 10);
    if (CheckCollisionRecs(r, cubeRect())) r.x = std::max((float)kPanelLeft + 10, std::min(at.x - 20, cubeRect().x - 10) - r.width);
    r.y = std::clamp(r.y, (float)kToolbarH + 8, (float)ui::screenH() - kStatusH - r.height - 8);
    return r;
}

std::vector<App::ToolHandle> App::toolHandles() const {
    std::vector<ToolHandle> out;
    const ToolKind kind = toolOpen();
    const Feature* f = m_doc.find(m_featureId);
    if (kind == ToolKind::None || !f) return out;
    const Camera cam = m_orbit.camera();
    auto screen = [&](Vector3 p) { return ui::toScreen(p, cam); };
    // an arrow that starts on the part and reaches `length` pixels out from it
    auto arrow = [&](int field, Vector3 at, Vector3 dir, float gain, float length, Color c) {
        ToolHandle h;
        h.kind = ToolHandle::Arrow; h.field = field; h.at = at; h.dir = dir; h.gain = gain; h.color = c;
        const float mm = pixelAt(at);
        h.a = screen(at);
        const Vector2 v = Vector2Subtract(screen(Vector3Add(at, Vector3Scale(dir, mm * 20))), h.a);
        const float len = Vector2Length(v) / 20;  // 1 when it lies flat on the screen
        if (len < 0.12f) return;                  // it points at the viewer
        h.way = Vector2Scale(v, 1 / (len * 20));
        h.perMm = len / mm;
        h.tip = Vector2Add(h.a, Vector2Scale(h.way, length * std::max(len, 0.35f)));
        h.box = boxBeside(h.tip, h.way);
        h.boxed = true;
        out.push_back(h);
    };
    if (kind == ToolKind::Hole) {
        Vector3 at, dir;
        SketchPlane p;
        if (!holeSpot(*f, at, dir, p)) return out;
        if (!f->holeThrough) {
            const Vector3 end = Vector3Add(at, Vector3Scale(dir, f->distance));
            ToolHandle h;
            h.kind = ToolHandle::Arrow; h.field = HoleDepth; h.at = end; h.dir = dir; h.color = col::accent;
            h.a = screen(at);
            h.tip = screen(end);
            const Vector2 v = Vector2Subtract(screen(Vector3Add(at, dir)), h.a);
            h.perMm = Vector2Length(v);
            if (h.perMm * pixelAt(at) > 0.12f) {
                h.way = Vector2Scale(v, 1 / h.perMm);
                if (Vector2Distance(h.a, h.tip) < 26) h.tip = Vector2Add(h.a, Vector2Scale(h.way, f->distance < 0 ? -26.0f : 26.0f));
                h.box = boxBeside(h.tip, h.way);
                // the distances from the edges are shown here too: keep clear of them
                auto covers = [&](Rectangle r) {
                    return std::any_of(m_dimBoxes.begin(), m_dimBoxes.end(), [&](const auto& d) { return CheckCollisionRecs(r, d.second); });
                };
                const Rectangle first = h.box;
                for (int k = 1; k < 12 && covers(h.box); k++) {
                    h.box = first;
                    h.box.y += (k % 2 ? 1 : -1) * 14.0f * ((k + 1) / 2);
                }
                h.boxed = true;
                out.push_back(h);
            }
        }
        for (int k = 0; k < holeCount(*f) && f->holePlaced; k++) {
            if (!holeSpot(*f, at, dir, p, nullptr, k)) continue;
            ToolHandle h;
            h.kind = ToolHandle::Dot; h.axis = k; h.at = at; h.dir = p.n; h.a = h.tip = screen(at);
            out.push_back(h);
        }
        return out;
    }
    if (kind == ToolKind::Shape) {
        const Shape* s = primitiveShape(const_cast<Document&>(m_doc), *f);
        const Feature* sk = m_doc.find(f->sketchId);
        const SketchPlane& p = sk->plane;
        if (m_toolSlot == 0) return out;
        const float len = 62;
        auto facing = [&](Vector3 n) { return Vector3DotProduct(n, Vector3Subtract(cam.position, cam.target)) >= 0; };
        if (f->type == FeatureType::Extrude) {
            const Vector2 mid = s->type == ShapeType::Rect ? Vector2{s->pos.x + s->w / 2, s->pos.y + s->h / 2} : s->pos;
            const float lo = f->symmetric ? -std::fabs(f->distance) : 0, up = f->distance >= 0 ? 1.0f : -1.0f;
            const float half = (lo + (f->symmetric ? std::fabs(f->distance) : f->distance)) / 2;
            if (s->type == ShapeType::Rect) {
                const float w = s->w >= 0 ? 1.0f : -1.0f, d = s->h >= 0 ? 1.0f : -1.0f;
                const float u = s->centred && !facing(p.u) ? -1.0f : s->centred ? 1.0f : w, v = s->centred && !facing(p.v) ? -1.0f : s->centred ? 1.0f : d;
                arrow(SizeA, p.to3D({mid.x + u * std::fabs(s->w) / 2, mid.y}, half), Vector3Scale(p.u, u), (s->centred ? 2 : 1) * w, len, col::accent);
                arrow(SizeB, p.to3D({mid.x, mid.y + v * std::fabs(s->h) / 2}, half), Vector3Scale(p.v, v), (s->centred ? 2 : 1) * d, len, col::accent);
            } else {
                const float u = facing(p.u) ? 1.0f : -1.0f;
                arrow(SizeA, p.to3D({mid.x + u * s->diameter / 2, mid.y}, half), Vector3Scale(p.u, u), 2, len, col::accent);
                if (f->primitive == 5) {
                    const float v = facing(p.v) ? 1.0f : -1.0f;  // the wall grows inward: from its inside
                    arrow(SizeB, p.to3D({mid.x, mid.y + v * (s->diameter / 2 - f->wall)}, f->symmetric ? std::fabs(f->distance) : f->distance), Vector3Scale(p.v, -v), 1, 40, col::accent);
                }
            }
            arrow(SizeC, p.to3D(mid, f->symmetric ? std::fabs(f->distance) : f->distance), Vector3Scale(p.n, f->symmetric ? 1.0f : up), up, len, col::accent);
        } else if (f->primitive == 3) {
            const float u = facing(p.u) ? 1.0f : -1.0f;
            const Vector2 mid = {s->pts[0].x, (s->pts[0].y + s->pts[2].y) / 2};
            arrow(SizeA, p.to3D({mid.x + u * s->diameter / 2, mid.y}), Vector3Scale(p.u, u), 2, len, col::accent);
        } else {  // torus: the ring outwards, the tube upwards
            const float u = facing(p.u) ? 1.0f : -1.0f;
            arrow(SizeA, p.to3D({u * (s->pos.x + s->diameter / 2), s->pos.y}), Vector3Scale(p.u, u), 1, len, col::accent);
            const float n = facing(p.n) ? 1.0f : -1.0f;
            const Vector3 top = Vector3Add(p.to3D({0, s->pos.y + s->diameter / 2}), Vector3Scale(p.n, n * s->pos.x));
            arrow(SizeB, top, p.v, s->centred ? 1.0f : 2.0f, len, col::accent);
        }
        return out;
    }
    // move
    if (m_moveCleared || m_toolSlot == 2) return out;
    const Vector3 c = Vector3Add(movePivotNow(*f), f->move);
    const float mm = pixelAt(c);
    const Vector3 eye = Vector3Normalize(m_orbit.ortho() ? Vector3Subtract(cam.position, cam.target) : Vector3Subtract(cam.position, c));
    auto keepBox = [&](ToolHandle& h) { h.boxed = h.field == m_toolActive; };
    if (m_moveType < 2)
        for (int k = 0; k < 3; k++) {
            const size_t had = out.size();
            arrow(moveField(k), c, userAxis(k), k == 1 ? -1.0f : 1.0f, 145, kAxis[k]);
            if (out.size() > had) { out.back().axis = k; keepBox(out.back()); }
        }
    if (m_moveType < 2)
        for (int k = 0; k < 3; k++) {
            if (std::fabs(Vector3DotProduct(eye, userAxis(k))) < 0.12f) continue;  // seen from the side
            ToolHandle h;
            h.kind = ToolHandle::Square; h.axis = k; h.at = c; h.dir = userAxis(k); h.color = kAxis[k];
            const Vector3 u = userAxis((k + 1) % 3), v = userAxis((k + 2) % 3);
            for (Vector2 q : {Vector2{44, 44}, Vector2{72, 44}, Vector2{72, 72}, Vector2{44, 72}})
                h.line.push_back(screen(Vector3Add(c, Vector3Add(Vector3Scale(u, q.x * mm), Vector3Scale(v, q.y * mm)))));
            h.tip = Vector2Scale(Vector2Add(h.line[0], h.line[2]), 0.5f);
            out.push_back(h);
        }
    if (m_moveType == 0 || m_moveType == 2)
        for (int k = 0; k < 3; k++) {
            ToolHandle h;
            h.kind = ToolHandle::Ring; h.field = turnField(k); h.axis = k; h.at = c; h.dir = userAxis(k); h.color = kAxis[k];
            const Vector3 u = userAxis((k + 1) % 3), v = userAxis((k + 2) % 3);
            const float r = 118 * mm;
            auto on = [&](float t) { return Vector3Add(c, Vector3Add(Vector3Scale(u, r * std::cos(t)), Vector3Scale(v, r * std::sin(t)))); };
            for (int i = 0; i <= 24; i++) h.line.push_back(screen(on(PI / 2 * i / 24)));
            h.tip = h.line[12];
            h.way = Vector2Normalize(Vector2Subtract(h.line[13], h.line[11]));
            h.perMm = Vector2Distance(h.line[13], h.line[11]) / (PI / 2 / 12 * RAD2DEG);  // pixels per degree
            h.gain = std::fabs(Vector3DotProduct(eye, userAxis(k)));
            h.box = boxBeside(h.tip, {1, 0});
            h.angle = true;
            keepBox(h);
            out.push_back(h);
        }
    return out;
}

// How far the mouse is from a handle, 0..1 = on it
float App::handleGap(const ToolHandle& h, Vector2 mouse) const {
    switch (h.kind) {
    case ToolHandle::Arrow: return fromLine(mouse, Vector2Lerp(h.a, h.tip, toolOpen() == ToolKind::Move ? 0.35f : 0), h.tip) / 9;
    case ToolHandle::Dot: return Vector2Distance(mouse, h.tip) / 11;
    case ToolHandle::Square: {
        if (CheckCollisionPointTriangle(mouse, h.line[0], h.line[1], h.line[2]) || CheckCollisionPointTriangle(mouse, h.line[0], h.line[2], h.line[3])) return 0.5f;
        return 9;
    }
    case ToolHandle::Ring: {
        float best = Vector2Distance(mouse, h.tip) / 12;
        for (size_t i = 0; i + 1 < h.line.size(); i++) best = std::min(best, fromLine(mouse, h.line[i], h.line[i + 1]) / 7);
        return best;
    }
    }
    return 9;
}

// Every frame, before a click in the view goes to what lies there. True: the click (or drag) was for a handle.
bool App::updateToolDrag(bool inView) {
    if (toolOpen() == ToolKind::None || (m_toolDrag.live && m_toolDrag.id != m_featureId)) { m_toolDrag.live = false; return false; }
    const Vector2 mouse = GetMousePosition();
    if (m_toolDrag.live) {
        const ToolHandle& h = m_toolDrag.h;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            const int field = h.kind == ToolHandle::Dot ? (m_holeMany && !m_toolDrag.moved && !m_doc.find(m_featureId)->edges.empty() ? (int)HoleOff1 : -1) : h.kind == ToolHandle::Square ? moveField((h.axis + 1) % 3) : h.field;
            m_toolDrag.live = false;
            focusTool(field);  // let go: the number is ready to be typed over
        } else dragTool();
        return true;
    }
    if (!inView || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return false;
    const std::vector<ToolHandle> list = toolHandles();
    const ToolHandle* best = nullptr;
    float gap = 1;
    for (const ToolHandle& h : list) {
        if (h.boxed && CheckCollisionPointRec(mouse, h.box)) { focusTool(h.field); return true; }
        if (float g = handleGap(h, mouse); g < gap) { gap = g; best = &h; }
    }
    for (auto [field, r] : m_dimBoxes) if (CheckCollisionPointRec(mouse, r)) { focusTool(field); return true; }
    if (!best) return false;
    beginChange();
    Feature* f = m_doc.find(m_featureId);
    m_toolDrag = {};
    m_toolDrag.live  = true;
    m_toolDrag.id    = m_featureId;
    m_toolDrag.h     = *best;
    m_toolDrag.mouse = mouse;
    m_toolDrag.move  = f->move;
    m_toolDrag.turn  = f->turn;
    if (float* v = toolNumber(best->field)) {
        m_toolDrag.start = *v;
        if (best->kind == ToolHandle::Arrow) {  // dragging replaces a formula with a plain number
            std::string key;
            if (auto* slot = exprSlot(m_doc, v, key)) slot->erase(key);
        }
    }
    onPlane(ui::toWorldRay(mouse, m_orbit.camera()), best->at, best->dir, m_toolDrag.grab);
    m_focusField = -1;  // the typed field would fight the drag
    if (best->field >= MoveX && best->field <= TurnBack) m_toolActive = best->field;
    if (best->kind == ToolHandle::Dot && f->type == FeatureType::Hole) m_holeActive = best->axis;
    return true;
}

void App::dragTool() {
    Feature* f = m_doc.find(m_featureId);
    const ToolHandle& h = m_toolDrag.h;
    const Vector2 mouse = GetMousePosition(), by = Vector2Subtract(mouse, m_toolDrag.mouse);
    const Ray ray = ui::toWorldRay(mouse, m_orbit.camera());
    if (!f) return;
    if (h.kind == ToolHandle::Arrow) {
        float* v = toolNumber(h.field);
        if (!v) return;
        const bool move = f->type == FeatureType::Move;
        float to = stepped(m_toolDrag.start + h.gain * Vector2DotProduct(by, h.way) / h.perMm);
        const bool height = h.field == HoleDepth || (h.field == SizeC && f->type == FeatureType::Extrude);
        if (!move && !(height && h.field == SizeC)) to = std::max(to, 0.5f);          // a size
        if (height && std::fabs(to) < 0.1f) to = m_toolDrag.start < 0 ? -0.5f : 0.5f;  // (a height may go through 0 and down)
        if (f->primitive == 5 && h.field == SizeB) if (const Shape* s = primitiveShape(m_doc, *f)) to = std::min(to, std::max(0.5f, s->diameter / 2 - 0.5f));
        if (f->primitive == 4) if (const Shape* s = primitiveShape(m_doc, *f)) to = h.field == SizeA ? std::max(to, s->diameter / 2 + 0.5f) : std::min(to, s->pos.x * 2 - 1);
        if (to == *v) return;
        const float was = *v;
        *v = to;
        toolChanged(h.field, was);
    } else if (h.kind == ToolHandle::Dot) {
        if (Vector2Length(by) < 3 && !m_toolDrag.moved) return;
        m_toolDrag.moved = true;
        const Feature* sk = m_doc.find(f->sketchId);
        Vector3 at;
        if (sk && onPlane(ray, h.at, h.dir, at)) {
            const Vector2 to = sk->plane.to2D(Vector3Add(h.at, Vector3Subtract(at, m_toolDrag.grab)));
            if (Vector2Distance(to, m_toolDrag.last) > 1e-4f) { m_toolDrag.last = to; holeTo(to); }
        }
        return;
    } else if (h.kind == ToolHandle::Square) {
        Vector3 at;
        if (!onPlane(ray, h.at, h.dir, at)) return;
        const Vector3 d = Vector3Subtract(at, m_toolDrag.grab);
        Vector3 to = m_toolDrag.move, way = d;
        for (int k : {swapUpAxis((h.axis + 1) % 3), swapUpAxis((h.axis + 2) % 3)}) {
            part(to, k) = stepped(part(to, k) + part(way, k));
            f->exprs.erase(k == 0 ? "moveX" : k == 1 ? "moveY" : "moveZ");
        }
        if (Vector3Distance(to, f->move) < 1e-5f) return;
        f->move = to;
    } else {
        float deg = 0;
        Vector3 at;
        if (h.gain > 0.2f && onPlane(ray, h.at, h.dir, at)) {  // round the axis, from where it was grabbed
            const Vector3 u = userAxis((h.axis + 1) % 3), v = userAxis((h.axis + 2) % 3), a = Vector3Subtract(m_toolDrag.grab, h.at), b = Vector3Subtract(at, h.at);
            deg = (std::atan2(Vector3DotProduct(b, v), Vector3DotProduct(b, u)) - std::atan2(Vector3DotProduct(a, v), Vector3DotProduct(a, u))) * RAD2DEG;
        } else if (h.perMm > 1e-3f) deg = Vector2DotProduct(by, h.way) / h.perMm;
        const bool fine = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        deg = fine ? std::round(deg * 10) / 10 : std::round(deg);
        const Vector3 to = turnMore(m_toolDrag.turn, swapUpAxis(h.axis), h.axis == 1 ? -deg : deg);
        if (Vector3Distance(to, f->turn) < 1e-5f) return;
        f->turn = to;
        for (const char* k : {"turnX", "turnY", "turnZ"}) f->exprs.erase(k);
        m_toolDrag.deg = deg;
    }
    m_dirty = true;
    rebuild();
}

// ---------------------------------------------------------------------------
// Drawing in the view
// ---------------------------------------------------------------------------
void App::drawTool3D() {
    const ToolKind kind = toolOpen();
    if (kind == ToolKind::None) return;
    const Feature* f = m_doc.find(m_featureId);
    auto fillFace = [&](int tri, Color c) {
        if (tri < 0 || tri >= (int)m_edgeBuild.tris.size()) return;
        if (m_toolFaceOf != tri || m_toolFaceBuild != m_buildCount) {
            m_toolFace.clear();
            flatFaceLoops(m_edgeBuild, tri, nullptr, &m_toolFace);
            m_toolFaceOf = tri;
            m_toolFaceBuild = m_buildCount;
        }
        const Vector3 lift = Vector3Scale(m_edgeBuild.tris[tri].normal, pixelSize() * 0.5f);
        for (int k : m_toolFace) {
            const Triangle3& t = m_edgeBuild.tris[k];
            DrawTriangle3D(Vector3Add(t.a, lift), Vector3Add(t.b, lift), Vector3Add(t.c, lift), c);
        }
    };
    if (kind == ToolKind::Shape && m_toolSlot == 0) {
        drawOriginPlanes();
        rlDrawRenderBatchActive();
        fillFace(m_hoverFace, Fade(col::highlight, 0.45f));
        rlDrawRenderBatchActive();
    }
    if (kind != ToolKind::Hole) return;
    Vector3 at, dir;
    SketchPlane p;
    float circle = 0;
    const bool placed = holeSpot(*f, at, dir, p, &circle);
    rlDrawRenderBatchActive();
    if (placed && f->holePlaced) {  // the face it is on, light blue
        if (m_holeFaceBuild != m_buildCount) {
            m_holeFaceBuild = m_buildCount;
            m_holeFace.clear();
            Ray down = {Vector3Add(at, Vector3Scale(p.n, 0.5f)), Vector3Negate(p.n)};
            const TriangleHit hit = hitPart(m_edgeBuild, down, [&](int body, Vector3 v) { return (f->body == 0 || body == f->body) && std::fabs(Vector3DotProduct(Vector3Subtract(v, at), p.n)) < 0.02f; });
            if (hit) flatFaceLoops(m_edgeBuild, hit.tri, nullptr, &m_holeFace);
        }
        const Vector3 lift = Vector3Scale(p.n, pixelSize() * 0.4f);
        for (int k : m_holeFace) {
            const Triangle3& t = m_edgeBuild.tris[k];
            DrawTriangle3D(Vector3Add(t.a, lift), Vector3Add(t.b, lift), Vector3Add(t.c, lift), Fade(Color{120, 185, 235, 255}, 0.42f));
        }
    }
    if (!placed || (m_hoverFace >= 0 && std::find(m_holeFace.begin(), m_holeFace.end(), m_hoverFace) == m_holeFace.end())) fillFace(m_hoverFace, Fade(col::highlight, 0.35f));
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    const float thick = pixelSize();
    if (auto now = m_build.foundEdges.find(f->id); now != m_build.foundEdges.end())
        for (const EdgeRef& e : now->second) DrawCylinderEx(e.a, e.b, thick * 1.8f, thick * 1.8f, 6, kPicked);
    if (m_hoverEdge >= 0 && m_hoverEdge < (int)m_edgeBuild.edges.size()) {
        const EdgeRef e = edgeChain(m_hoverEdge);
        DrawCylinderEx(e.a, e.b, thick * 2.2f, thick * 2.2f, 6, col::highlight);
    }
    if (placed) {
        // the holes themselves, see-through red: rings (radius, depth) from the face down
        if (m_holeReachBuild != m_buildCount) {
            m_holeReachBuild = m_buildCount;
            m_holeReach.assign(holeCount(*f), 1);
            for (int k = 0; k < holeCount(*f); k++) if (holeSpot(*f, at, dir, p, nullptr, k)) m_holeReach[k] = holeReach(*f, at, dir);
        }
        const bool thread = holeThreaded(*f);
        const int n = holeCount(*f) > 12 ? 24 : 48;
        for (int k = 0; k < holeCount(*f); k++) {
            if (!holeSpot(*f, at, dir, p, &circle, k)) continue;
            const float strong = k == m_holeActive || m_holeCircle ? 1.0f : 0.6f;
            const float r = std::max(0.01f, (f->holeDia > 0 ? f->holeDia : circle) / 2), depth = f->holeThrough ? m_holeReach[std::min((size_t)k, m_holeReach.size() - 1)] : std::fabs(f->distance);
            const float bore = thread ? std::max(0.1f, r + f->clearance - (float)threadDepth(f->pitch)) : r;
            std::vector<Vector2> rings;
            const float r2 = std::max(r, f->holeD2 / 2);
            if (f->holeType == 1 || f->holeType == 3) { const float d = std::min(f->holeDepth2, depth); rings = {{r2, 0}, {r2, d}, {r, d}}; }
            else if (f->holeType == 2) rings = {{r2, 0}, {r, (r2 - r) / std::tan(std::clamp(f->holeSink, 10.0f, 170.0f) * DEG2RAD / 2)}};
            else rings = {{r, 0}};
            const float from = rings.back().y;
            rings.push_back({r, depth});
            const float tip = !f->holeThrough && f->holeTip > 0 ? bore / std::tan(std::clamp(f->holeTip, 10.0f, 179.0f) * DEG2RAD / 2) : 0;
            auto turn = [&](Vector2 q, float a) {
                return Vector3Add(at, Vector3Add(Vector3Scale(dir, q.y), Vector3Add(Vector3Scale(p.u, q.x * std::cos(a)), Vector3Scale(p.v, q.x * std::sin(a)))));
            };
            auto on = [&](Vector2 q, int i) { return turn(q, 2 * PI * i / n); };
            rlDisableBackfaceCulling();
            auto band = [&](Vector2 a, Vector2 b, float alpha) {
                for (int i = 0; i < n; i++) {
                    DrawTriangle3D(on(a, i), on(b, i), on(b, i + 1), Fade(kHoleRed, alpha * strong));
                    DrawTriangle3D(on(a, i), on(b, i + 1), on(a, i + 1), Fade(kHoleRed, alpha * strong));
                }
            };
            for (size_t j = 0; j + 1 < rings.size(); j++) band(rings[j], rings[j + 1], rings[j].x == rings[j + 1].x && rings[j].x == r ? 0.40f : 0.22f);
            band({0, depth + tip}, {bore, depth}, 0.45f);
            band({0, 0}, rings[0], 0.16f);
            rlDrawRenderBatchActive();
            rlEnableBackfaceCulling();
            for (size_t j = 0; j < rings.size(); j++)
                for (int i = 0; i < n; i++) DrawCylinderEx(on(rings[j], i), on(rings[j], i + 1), thick * (j ? 0.55f : 1.0f), thick * (j ? 0.55f : 1.0f), 4, Fade(kHoleLine, (j ? 0.75f : 1.0f) * strong));
            if (thread && f->pitch > 0.1f && depth > from) {  // the thread as a line that winds down
                const float turns = std::min((depth - from) / f->pitch, 60.0f), hand = Vector3DotProduct(dir, p.n) > 0 ? 1.0f : -1.0f;
                const int steps = (int)(turns * 24);
                for (int i = 0; i < steps; i++) {
                    auto spot = [&](int s) { return turn({r, from + f->pitch * s / 24}, hand * 2 * PI * s / 24); };
                    DrawLine3D(spot(i), spot(i + 1), Fade(kHoleLine, 0.8f * strong));
                }
            }
        }
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

// Pick faces and spots, handles and numbers, on top of the 3D view
void App::drawToolOverlay() {
    m_dimBoxes.clear();
    const ToolKind kind = toolOpen();
    if (kind == ToolKind::None) return;
    Feature* f = m_doc.find(m_featureId);
    const Camera cam = m_orbit.camera();
    const Vector2 mouse = GetMousePosition();
    const bool inView = mouseInViewport();
    auto screen = [&](Vector3 p) { return ui::toScreen(p, cam); };
    auto dot = [&](Vector2 q, float r, Color edge, Color c) { DrawCircleV(q, r + 1.8f, edge); DrawCircleV(q, r, c); };

    if (kind == ToolKind::Hole) {  // how far from its edges: green, a click on the number types over it
        Vector3 at, dir;
        SketchPlane p;
        auto now = m_build.foundEdges.find(f->id);
        if (holeSpot(*f, at, dir, p) && now != m_build.foundEdges.end() && !f->holeRound.count(holeShape(*f, m_holeActive)))
            for (size_t k = 0; k < now->second.size() && k < 2; k++) {
                Vector2 on, in, c = p.to2D(at);
                if (!holeEdge(now->second[k], p, on, in)) continue;
                const float off = holeOff(*f, m_holeActive, (int)k);
                const Vector2 a = screen(at), b = screen(p.to3D(Vector2Subtract(c, Vector2Scale(in, off)))), u = Vector2Normalize(Vector2Subtract(b, a));
                if (Vector2Distance(a, b) > 30) {
                    DrawLineEx(a, b, 1.4f, col::dimension);
                    for (int e = 0; e < 2; e++) {
                        const Vector2 tip = e ? b : Vector2Add(a, Vector2Scale(u, 8)), back = Vector2Add(tip, Vector2Scale(u, e ? -9.0f : 9.0f)), n = {-u.y * 3.5f, u.x * 3.5f};
                        triangle(tip, Vector2Add(back, n), Vector2Subtract(back, n), col::dimension);
                    }
                }
                const int id = k ? HoleOff2 : HoleOff1;
                const bool typing = m_focusField == id;
                const std::string t = typing ? m_fieldBuf : fmt(off);
                Vector2 mid = Vector2Lerp(a, b, 0.5f);
                const float w = std::max(24.0f, textWidth(t, 14, Weight::Bold) + 12) + (typing ? 34 : 0);
                const Rectangle r = {mid.x - w / 2, mid.y - 11, w, 22};
                if (typing) valueBox(r, t, "mm", true, m_fieldFresh);
                else {
                    DrawRectangleRec(r, col::field);
                    if (inView && CheckCollisionPointRec(mouse, r)) DrawRectangleLinesEx(r, 1, col::accent);
                    textCentered(t, r, 14, col::dimension, Weight::Bold);
                }
                m_dimBoxes.push_back({id, r});
            }
    }

    if (kind == ToolKind::Hole && inView && !m_toolDrag.live && m_holeRound >= 0 && m_holeRound < (int)m_holeRounds.size()) {  // in the middle of this
        const PartEdge& e = m_holeRounds[m_holeRound];
        const SketchPlane& p = m_holeRoundsOn;
        const int n = 64;
        const Vector3 first = e.arc ? Vector3Subtract(e.from, e.centre) : Vector3Scale(p.u, e.radius), side = Vector3CrossProduct(p.n, first);
        auto rim = [&](int i) { const float a = (e.arc ? e.turn : 2 * PI) * i / n; return screen(Vector3Add(e.centre, Vector3Add(Vector3Scale(first, std::cos(a)), Vector3Scale(side, std::sin(a))))); };
        for (int i = 0; i < n; i++) DrawLineEx(rim(i), rim(i + 1), 3, col::highlight);
        const Vector2 c = screen(e.centre);
        dot(c, 4, {30, 32, 42, 255}, col::highlight);
        const char* say = m_holeRound >= (int)m_holeRoundsFlat ? "Right over the round edge below" : "Middle";
        DrawRectangleRec({c.x + 10, c.y - 24, textWidth(say, 14) + 10, 20}, {30, 32, 42, 220});
        text(say, c.x + 15, c.y - 21, 14, col::text);
    }

    const std::vector<ToolHandle> list = toolHandles();
    int hot = -1;
    if (inView && !m_toolDrag.live) {
        float gap = 1;
        for (size_t k = 0; k < list.size(); k++) if (float g = handleGap(list[k], mouse); g < gap) { gap = g; hot = (int)k; }
    }
    auto lit = [&](const ToolHandle& h, int k) { return m_toolDrag.live ? m_toolDrag.h.kind == h.kind && m_toolDrag.h.field == h.field && m_toolDrag.h.axis == h.axis : k == hot; };
    for (int pass = 0; pass < 2; pass++)  // squares and rings under the arrows
        for (size_t k = 0; k < list.size(); k++) {
            const ToolHandle& h = list[k];
            const bool on = lit(h, (int)k);
            const Color c = on ? ColorLerp(h.color, WHITE, kind == ToolKind::Move ? 0.35f : 0.0f) : h.color;
            if (pass == 0 && h.kind == ToolHandle::Square) {
                triangle(h.line[0], h.line[1], h.line[2], Fade(c, on ? 0.85f : 0.55f));
                triangle(h.line[0], h.line[2], h.line[3], Fade(c, on ? 0.85f : 0.55f));
            }
            if (pass == 0 && h.kind == ToolHandle::Ring)
                for (size_t i = 0; i + 1 < h.line.size(); i++) DrawLineEx(h.line[i], h.line[i + 1], on ? 4.0f : 3.0f, c);
            if (pass == 1 && h.kind == ToolHandle::Arrow) arrowTo(h.a, h.tip, on && kind != ToolKind::Move ? col::highlight : c, on ? 4.0f : 3.0f);
            if (pass == 1 && h.kind == ToolHandle::Ring) dot(h.tip, on ? 6.5f : 5.5f, WHITE, h.color);
        }
    for (size_t k = 0; k < list.size(); k++)
        if (list[k].kind == ToolHandle::Dot) {
            const bool other = kind == ToolKind::Hole && list[k].axis != m_holeActive;
            dot(list[k].tip, lit(list[k], (int)k) ? 5.5f : other ? 3.0f : 4.0f, other ? Color{70, 86, 106, 255} : kPicked, other ? Color{207, 227, 242, 255} : WHITE);
        }
    if (kind == ToolKind::Move && !list.empty() && m_moveType != 3) dot(screen(Vector3Add(movePivotNow(*f), f->move)), 6, {30, 32, 42, 255}, WHITE);

    // spots to pick, and the two points of point to point
    if (kind == ToolKind::Move && (m_moveType == 3 || m_toolSlot == 2)) {
        if (inView)
            for (size_t k = 0; k < m_toolSpots.size(); k++) dot(screen(m_toolSpots[k].at), (int)k == m_toolSpot ? 5.5f : 3.0f, {30, 32, 42, 255}, (int)k == m_toolSpot ? col::highlight : WHITE);
        if (m_moveType == 3 && m_ptp[0].set) {
            const Vector2 a = screen(m_ptp[0].at);
            if (!m_ptp[1].set) {
                const Vector2 b = m_toolSpot >= 0 ? screen(m_toolSpots[m_toolSpot].at) : mouse;
                if (inView) for (float t = 0, len = Vector2Distance(a, b); t < len; t += 9) DrawLineEx(Vector2Lerp(a, b, t / len), Vector2Lerp(a, b, std::min(len, t + 5) / len), 1.6f, kPicked);
            }
            dot(m_ptp[1].set ? screen(m_ptp[1].at) : a, 5, WHITE, kPicked);
        }
    }

    for (const ToolHandle& h : list) {
        if (!h.boxed) continue;
        float* v = toolNumber(h.field);
        if (!v) continue;
        const bool typing = m_focusField == h.field;
        const std::string shown = typing ? m_fieldBuf : fmt(shownNumber(*v));
        Rectangle box = h.box;
        box.width = std::max(box.width, textWidth(shown, 14) + 46);
        valueBox(box, shown, h.angle ? "\xC2\xB0" : "mm", typing, m_fieldFresh);
    }
    if (kind == ToolKind::Shape && m_toolSlot == 0 && m_hoverPlane >= 0 && inView) {
        static const char* names[4] = {"Ground", "Front plane", "Right plane", "This face"};
        const Feature* on = m_doc.find(m_hoverCon);
        text(m_hoverPlane < 4 ? names[m_hoverPlane] : on ? on->name : "", mouse.x + 16, mouse.y + 12, 14, col::text);
    }
}

// ---------------------------------------------------------------------------
// The dialogs
// ---------------------------------------------------------------------------
// A row of small icon buttons, one of them chosen. `tips`: name and what it is, per button.
int App::panelIcons(const char* label, int tipId, const std::vector<Icon>& icons, const std::vector<std::pair<const char*, const char*>>& tips, int value) {
    text(label, m_panelX, m_panelY + 8, 13, col::subtle);
    int picked = value;
    for (size_t k = 0; k < icons.size(); k++) {
        const Rectangle r = {m_panelX + m_panelW - kFieldW + 36.0f * k, m_panelY, 32, 28};
        const bool over = CheckCollisionPointRec(GetMousePosition(), r), on = (int)k == value;
        DrawRectangleRec(r, on ? col::accentSoft : over ? col::hover : col::field);
        DrawRectangleLinesEx(r, on ? 2.0f : 1.0f, on ? col::accent : col::border);
        icon(icons[k], {r.x + 6, r.y + 4, 20, 20}, on ? col::onAccent : col::subtle);
        if (!over) continue;
        hoverOutline(r);
        setTip(tipId + (int)k, r, tips[k].first, tips[k].second);
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) { m_mouseUsed = true; picked = (int)k; }
    }
    m_panelY += 34;
    return picked;
}

bool App::panelCheck(const char* label, bool& value) {
    text(label, m_panelX, m_panelY + 5, 13, col::subtle);
    const Rectangle r = {m_panelX + m_panelW - kFieldW, m_panelY + 4, 16, 16}, row = {m_panelX, m_panelY, m_panelW, 26};
    const bool over = CheckCollisionPointRec(GetMousePosition(), row);
    tickBox(r, value, over);
    m_panelY += kRowH;
    if (!over || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || m_mouseUsed) return false;
    m_mouseUsed = true;
    value = !value;
    return true;
}

// New body, join or cut, and which body.
void App::panelOperation(Feature* f) {
    bool others = false;  // is there another part it can join or cut?
    int last = 1;
    for (int i = 0; i < m_doc.indexOf(f->id); i++)
        if (const Feature& o = m_doc.features[i]; o.type != FeatureType::Sketch && o.type != FeatureType::Construct) { others = true; if (!m_hiddenBodies.count(std::max(1, o.body))) last = std::max(1, o.body); }
    const int op = f->cut ? 2 : !others || f->body > maxBody(f->id) ? 0 : 1;
    const int next = panelDrop("Operation", {"New body", "Join", "Cut"}, op);
    if (next != op) {
        m_autoOp = m_throughOp = -1;  // chosen by hand from now on
        if (next && !others) message(next == 1 ? "There is nothing to join it to yet" : "There is nothing to cut yet");
        else {
            // On a face of the part a cut goes in and a join goes out
            if (const Feature* sk = m_doc.find(f->sketchId); f->type == FeatureType::Extrude && sk && sk->planeName == "Face" && !f->symmetric && !f->exprs.count("distance") &&
                f->cut != (next == 2) && (f->distance > 0) == (next == 2)) f->distance = -f->distance;
            f->cut  = next == 2;
            f->body = next == 0 ? maxBody(f->id) + 1 : op == 0 ? last : std::max(1, f->body);
            m_dirty = true;
            rebuild();
        }
    }
    if (op && maxBody(f->id) > 1) {
        const int was = f->body, follow = std::exchange(m_autoOp, -1);  // (picking a body builds the part, and that body has to stay)
        panelBody(*f, op == 2 ? "Cuts" : "Joins", f->body, op == 2, false);
        if (f->body == was) m_autoOp = follow;
        else m_throughOp = -1;
    }
    if (op == 2 && cutsNothing(*f)) panelText("This cut doesn't meet the part: nothing is taken away. Turn it around, or pick Join or New body.", Color{236, 140, 40, 255});
}

// The hole cut through the middle, with its numbers typed right where they belong
void App::drawHoleSection(Feature* f, float height) {
    const float cx = m_dialogRect.x + m_dialogRect.width / 2, y0 = m_panelY;
    const bool blind = !f->holeThrough, tip = blind && f->holeTip > 0, thread = holeThreaded(*f);
    const float top = y0 + 30, bottom = y0 + height - 8, tall = bottom - top;
    const float r = 26, r2 = 50, wide = 95;
    const bool step = f->holeType == 1 || f->holeType == 3;  // a counterbore, or a pocket for a nut
    const float d2 = step ? 0.24f * tall : f->holeType == 2 ? 0.17f * tall : 0;
    const float deep = blind ? 0.72f * tall : tall, end = tip ? deep + 0.10f * tall : deep;
    auto at = [&](float x, float y) { return Vector2{cx + x, top + y}; };
    // the outline of the material on the right side, from the top edge of the hole down
    std::vector<Vector2> side;
    if (f->holeType == 0) side = {{r, 0}};
    if (step) side = {{r2, 0}, {r2, d2}, {r, d2}};
    if (f->holeType == 2) side = {{r2, 0}, {r, d2}};
    const float in = thread ? r - 8 : r;  // the hole inside the thread
    if (thread) {
        const float from = side.back().y, turn = (deep - from) / std::max(3.0f, std::round((deep - from) / 11));
        for (float y = from; y < deep - turn / 2; y += turn) { side.push_back({in, y + turn / 2}); side.push_back({y + turn > deep - 1 ? in : r, y + turn}); }
    } else side.push_back({r, deep});
    std::vector<Polygon2> solid;
    if (blind) {
        Polygon2 all = {at(-wide, 0)};
        for (Vector2 q : side) all.push_back(at(-q.x, q.y));
        if (tip) all.push_back(at(0, end));
        for (auto it = side.rbegin(); it != side.rend(); ++it) all.push_back(at(it->x, it->y));
        all.push_back(at(wide, 0)); all.push_back(at(wide, tall)); all.push_back(at(-wide, tall));
        solid = {all};
    } else
        for (float s : {-1.0f, 1.0f}) {
            Polygon2 half = {at(s * wide, 0)};
            for (Vector2 q : side) half.push_back(at(s * q.x, q.y));
            half.push_back(at(s * wide, tall));
            solid.push_back(half);
        }
    const Color fill = {88, 100, 118, 255}, hatch = {126, 139, 158, 255};
    for (const Polygon2& poly : solid) {
        const std::vector<Vector2> tris = fillTriangles(poly, {});
        for (size_t k = 0; k + 2 < tris.size(); k += 3) triangle(tris[k], tris[k + 1], tris[k + 2], fill);
        for (float c = cx - wide + top; c < cx + wide + bottom; c += 11) {  // lines x + y = c, where they are inside
            std::vector<float> xs;
            for (size_t k = 0; k < poly.size(); k++) {
                const Vector2 a = poly[k], b = poly[(k + 1) % poly.size()];
                const float fa = a.x + a.y - c, fb = b.x + b.y - c;
                if ((fa < 0) == (fb < 0)) continue;
                xs.push_back(a.x + (b.x - a.x) * fa / (fa - fb));
            }
            std::sort(xs.begin(), xs.end());
            for (size_t k = 0; k + 1 < xs.size(); k += 2) DrawLineEx({xs[k], c - xs[k]}, {xs[k + 1], c - xs[k + 1]}, 1, hatch);
        }
        for (size_t k = 0; k < poly.size(); k++) DrawLineEx(poly[k], poly[(k + 1) % poly.size()], 1.6f, col::text);
    }
    if (f->holeType) DrawLineEx(at(-r, d2), at(r, d2), 1, Fade(col::text, 0.55f));
    if (tip) DrawLineEx(at(-in, deep), at(in, deep), 1, Fade(col::text, 0.55f));
    const Color axis = {236, 160, 52, 255};
    for (float y = -12; y < end + 8; y += 17) {
        DrawLineEx(at(0, y), at(0, std::min(y + 9, end + 8)), 1.3f, axis);
        if (y + 14 < end + 8) DrawLineEx(at(0, y + 12), at(0, y + 14), 1.3f, axis);
    }
    // sizes
    const Color c = col::dimension;
    const float fw = 60, left = m_dialogRect.x + 8, right = m_dialogRect.x + m_dialogRect.width - fw - 8;
    const size_t firstNumber = m_numbersShown.size();
    auto field = [&](int id, float x, float y, const char* unitText) {
        if (float* v = toolNumber(id)) numberAt(id, {x, y, fw, 24}, *v, unitText, [&](float was) { toolChanged(id, was); });
    };
    auto tick = [&](float x, float y) { DrawLineEx({x, y - 4}, {x, y + 4}, 1.2f, c); };
    if (f->holeType) {
        const float y = y0 + 12;
        DrawLineEx({cx - r2, y}, {cx + r2, y}, 1.2f, c);
        for (float s : {-r2, r2}) { tick(cx + s, y); DrawLineEx({cx + s, y + 4}, {cx + s, top - 3}, 1, Fade(c, 0.6f)); }
        field(HoleD2, cx - fw / 2, y0, "mm");
    }
    if (step) {
        const float x = left + 14;
        for (float y : {top, top + d2}) DrawLineEx({x, y}, {cx - (y == top ? wide + 3 : r2 + 3), y}, 1.2f, c);
        DrawLineEx({x, top}, {x, top + d2}, 1.2f, c);
        field(HoleDepth2, left, top + d2 / 2 - 12, "mm");
    }
    if (f->holeType == 2) {
        for (float s : {-1.0f, 1.0f}) DrawLineEx({cx + s * r2, top}, {cx + s * (r2 + 9), top - 9}, 1, Fade(c, 0.7f));
        field(HoleSink, left, top + 8, "\xC2\xB0");
    }
    if (blind) {
        const float x = right + fw - 16;
        DrawLineEx({cx + wide + 3, top}, {x, top}, 1.2f, c);
        DrawLineEx({cx + r + 3, top + deep}, {x, top + deep}, 1.2f, c);
        DrawLineEx({x, top}, {x, top + deep}, 1.2f, c);
        field(HoleDepth, right, top + deep / 2 - 12, "mm");
    }
    const float midY = top + (blind ? (d2 + deep) / 2 : (d2 + tall) / 2) - (tip ? 4 : 0);
    if (!thread) DrawLineEx({cx - r, midY}, {cx + r, midY}, 1.2f, c);
    if (thread) {  // the size is picked with the screw
        const float y = f->holeType ? midY : y0 + 12;
        const Rectangle box = {cx - 36, y - 12, 72, 24};
        if (!f->holeType) for (float s : {-r, r}) DrawLineEx({cx + s, y}, {cx + s, top - 3}, 1, Fade(c, 0.6f));
        DrawRectangleRec(box, col::field);
        textCentered("M" + fmt(f->holeDia) + " x " + fmt(f->pitch), box, 14, col::dimension, Weight::Bold);
    } else if (f->holeDia > 0) field(HoleDia, cx - fw / 2, midY - 12, "mm");
    else {  // as wide as the circle in the sketch, until something is typed here
        float circle = 0;
        Vector3 q, w;
        SketchPlane p;
        holeSpot(*f, q, w, p, &circle);
        const Rectangle box = {cx - fw / 2, midY - 12, fw, 24};
        const bool over = CheckCollisionPointRec(GetMousePosition(), box);
        valueBox(box, fmt(circle), "mm", false, false);
        if (over) setTip(2312, box, "The size of the circle", "The hole is as wide as the circle in the sketch. Click to type a size of its own.");
        if (over && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            m_mouseUsed = true;
            f->holeDia = circle;
            m_dirty = true;
            rebuild();
            focusTool(HoleDia);
        }
    }
    if (tip) field(HoleTip, cx - fw / 2, top + end + 4, "\xC2\xB0");
    // Tab goes from the width to the depth to the cone, whatever order they are drawn in
    std::sort(m_numbersShown.begin() + std::min(firstNumber, m_numbersShown.size()), m_numbersShown.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    m_panelY = y0 + height;
}

bool App::drawHoleDialog(Feature* f) {
    // on a low window the distances go beside their edges and the picture gets smaller, so OK is always there
    const float room = ui::screenH() - kToolbarH - kStatusH - 16;
    const bool tight = room < 690 + (m_holeMany && f->sketchId >= 0 ? 30 : 0) + (holeThreaded(*f) ? 30 : 0) + (holePrintRows(*f) ? 34 : 0);
    const int placeNow = m_holeCircle ? 2 : m_holeMany ? 1 : 0;
    const int place = panelDrop("Placement", {"Single hole", "Several holes", "At sketch circles"}, placeNow);
    if (place < 2 && placeNow < 2 && place != placeNow) {
        m_holeMany = place == 1;
        if (place == 1 && f->sketchId >= 0) message("Click the face once for each hole");
        if (place == 0) {  // the picked one stays
            const int keep = holeShape(*f, m_holeActive);
            while (!f->holeMore.empty()) removeHole(m_doc, *f, f->shapeId == keep ? 1 : 0);
            m_holeActive = 0;
            m_focusField = -1;
            m_dirty = true;
            rebuild();
        }
        return false;
    }
    if (place != placeNow) {
        m_holeCircle = place == 2;
        m_holeMany = place == 1;
        dropHoleSketch(*f);
        f = m_doc.find(m_featureId);
        if (f->holeDia <= 0) f->holeDia = 6;
        f->holeFlip = false;
        m_toolSlot = 0;
        m_focusField = -1;
        m_dirty = true;
        rebuild();
        return false;
    }
    if (m_holeCircle) {
        const std::string picked = std::to_string(holeCount(*f)) + " selected";
        if (panelPick("Circles", f->sketchId >= 0, true, f->sketchId >= 0 && !m_doc.find(f->sketchId), picked.c_str()) == 2) { dropHoleSketch(*f); m_focusField = -1; m_dirty = true; rebuild(); return false; }
        if (const Feature* sk = m_doc.find(f->sketchId)) {  // the rest of the circles as big as the first
            float size = 0;
            for (const Shape& s : sk->shapes) if (s.id == f->shapeId) size = s.diameter;
            std::vector<int> more;
            for (const Shape& s : sk->shapes) {
                bool in = s.type != ShapeType::Circle || s.construction || std::fabs(s.diameter - size) > 1e-3f;
                for (int k = 0; k < holeCount(*f); k++) in = in || holeShape(*f, k) == s.id;
                if (!in) more.push_back(s.id);
            }
            if (!more.empty() && panelButton(("Add the other " + std::to_string(more.size()) + " of the same size").c_str())) {
                for (int id : more) f->holeMore.push_back({id});
                m_dirty = true;
                rebuild();
            }
        }
    } else {
        if (int did = panelPick("Face", f->sketchId >= 0, m_toolSlot == 0, false)) {
            m_toolSlot = 0;
            if (did == 2) { dropHoleSketch(*f); m_focusField = -1; m_dirty = true; rebuild(); return false; }
        }
        if (m_holeMany && f->sketchId >= 0) {
            const std::string which = "Hole " + std::to_string(m_holeActive + 1) + " of " + std::to_string(holeCount(*f));
            if (int did = panelPick("Holes", true, false, false, which.c_str())) {  // a click goes on to the next one
                if (did == 2 && holeCount(*f) > 1) { dropHole(m_holeActive); return false; }
                if (did == 2) { dropHoleSketch(*f); m_toolSlot = 0; m_focusField = -1; m_dirty = true; rebuild(); return false; }
                m_holeActive = (m_holeActive + 1) % holeCount(*f);
                focusTool(f->edges.empty() ? -1 : (int)HoleOff1);
            }
        }
        auto lost = m_build.lostEdges.find(f->id);
        const bool centred = f->holeRound.count(holeShape(*f, m_holeActive)) > 0;
        if (centred) {
            if (panelPick("In the middle of", true, false, lost != m_build.lostEdges.end(), "Round edge") == 2) {
                f->holeRound.erase(holeShape(*f, m_holeActive));
                m_dirty = true;
                rebuild();
                return false;
            }
        }
        const bool curved = ownPlane(m_doc, f->sketchId) >= 0;
        if (curved) {
            toolField(HoleAround, "Angle round it");
            toolField(HoleAlong, "From the middle");
        }
        for (int k = 0; k < 2 && f->sketchId >= 0 && !centred && !curved; k++) {
            const bool has = k < (int)f->edges.size();
            bool gone = false;
            if (has && lost != m_build.lostEdges.end()) for (const EdgeRef& e : lost->second) gone = gone || Vector3Distance(e.a, f->edges[k].a) < 1e-4f;
            const float y = m_panelY;
            if (int did = panelPick(k ? "Edge 2" : "Edge 1", has, m_toolSlot == k + 1, gone)) {
                m_toolSlot = k + 1;
                if (did == 2) {
                    f->edges.erase(f->edges.begin() + k);
                    for (int h = 0; h < holeCount(*f); h++) {
                        const std::string first = holeOffKey(*f, h, 0), second = holeOffKey(*f, h, 1);
                        if (k == 0) {  // the second one becomes the first
                            holeOff(*f, h, 0) = holeOff(*f, h, 1);
                            f->exprs.erase(first);
                            if (auto it = f->exprs.find(second); it != f->exprs.end()) f->exprs[first] = it->second;
                        }
                        f->exprs.erase(second);
                    }
                    m_toolSlot = (int)f->edges.size() + 1;
                    m_focusField = -1;
                    m_dirty = true;
                    rebuild();
                    return false;
                }
            }
            if (!has) continue;
            const int id = k ? HoleOff2 : HoleOff1;
            if (tight) numberAt(id, {m_panelX + 52, y, 74, 24}, holeOff(*f, m_holeActive, k));
            else toolField(id, "   Distance");
        }
    }
    int thr = panelDrop("Extent", {"To a depth", "Through"}, f->holeThrough ? 1 : 0);
    if ((thr == 1) != f->holeThrough) { f->holeThrough = thr == 1; m_dirty = true; rebuild(); focusTool(); }
    const int type = panelIcons("Type", 10336, {Icon::HoleSimple, Icon::HoleBore, Icon::HoleSink, Icon::HoleNut},
                                {{"Simple", "The same width all the way."}, {"Counterbore", "A wider step at the top, so the head of a screw goes below the face."}, {"Countersink", "A cone at the top, for screws with a flat head."}, {"Nut pocket", "A pocket with six sides that holds a nut, so it can't turn.\nIts width is measured across the flats of the nut."}}, f->holeType);
    if (type != f->holeType) {
        const bool thrWas = f->holeThrough;
        const float deep = f->distance;
        if (f->holeScrew >= 0 && f->holeKind < 3) { applyHolePreset(*f, f->holeScrew, type == 3 ? 0 : type); applyHoleHead(*f, type); }  // the sizes of that screw's head, or of its nut
        else if (holeThreaded(*f)) applyHoleHead(*f, type);
        f->holeType = type;
        const Feature* sk = m_doc.find(f->sketchId);
        float dia = f->holeDia;
        if (sk && dia <= 0) for (const Shape& c : sk->shapes) if (c.id == f->shapeId) dia = c.diameter;
        if (type && f->holeD2 <= dia && !f->exprs.count("holeD2"))  // one from a smaller hole would do nothing here
            f->holeD2 = std::round(2 * (dia + std::clamp(dia * 0.8f, 1.0f, 10.0f))) / 2;
        f->holeThrough = thrWas;
        f->distance = deep;
        m_dirty = true;
        rebuild();
    }
    {
        // the screw, and how the hole should fit it, on one row
        std::vector<std::string> names = {m_holeCircle ? "From circle" : "None"};
        for (const char* n : kScrewNames) names.push_back(n);
        text("Screw", m_panelX, m_panelY + 5, 13, col::subtle);
        const float y = m_panelY;
        m_panelY += kRowH;
        const float xr = m_panelX + m_panelW;
        const bool has = f->holeScrew >= 0;
        const int now = has ? f->holeScrew + 1 : 0;
        const int next = dropAt("Screw", {xr - kFieldW, y, has ? 56.0f : (float)kFieldW, 24}, names, now);
        const int fitNow = f->holeKind >= 3 ? f->holeKind - 2 : 0;  // free fit, heat insert, tap, threaded
        const int fit = has ? dropAt("Fit", {xr - 90, y, 90, 24}, {"Free fit", "Heat insert", "Tap", "Threaded"}, fitNow) : 0;
        if (has && fit == 1 && fitNow != 1 && !screwHasInsert(f->holeScrew)) message("Heat inserts go up to M8 here");
        if (next != now || (has && fit != fitNow)) {
            if (next == 0) {
                f->holeScrew = -1;
                f->holeKind = 0;
                if (m_holeCircle) { f->holeDia = 0; f->exprs.erase("holeDia"); }
            } else {
                const bool thrWas = f->holeThrough;
                const int typeWas = f->holeType;
                applyHolePreset(*f, next - 1, fit > 0 ? fit + 2 : typeWas == 3 ? 0 : typeWas);
                if (fit == 3 || (fit == 0 && typeWas == 3)) applyHoleHead(*f, typeWas);
                if (fit != 1) f->holeThrough = thrWas;
                toolChanged(HoleDia, 0);
            }
            m_dirty = true;
            rebuild();
            focusTool();
        }
    }
    if (holeThreaded(*f)) {
        const float y = m_panelY, xr = m_panelX + m_panelW;
        text("Pitch", m_panelX, y + 5, 13, col::subtle);
        text("Room", xr - 102, y + 5, 13, col::subtle);
        m_panelY += kRowH;
        const Rectangle roomBox = {xr - 66, y, 66, 24};
        numberAt(HolePitch, {xr - 196, y, 80, 24}, f->pitch);
        numberAt(HoleRoom, roomBox, f->clearance);
        if (CheckCollisionPointRec(GetMousePosition(), {xr - 102, y, 102, 24}))
            setTip(2304, roomBox, "Room for the screw", "The thread is cut this much wider all round, in mm, because printed\nholes come out small. Too tight? Add 0.05. Too loose? Take some away.");
        if (f->pitch < 0.7f) panelText("Threads this small seldom print well. A heat insert holds better.", col::subtle);
    }
    if (!f->holeThrough) {
        const int tip = panelIcons("Drill point", 2303, {Icon::TipFlat, Icon::TipAngled}, {{"Flat", "A flat bottom."}, {"Angled", "The cone a drill leaves. 118\xC2\xB0 is a normal drill."}}, f->holeTip > 0 ? 1 : 0);
        if (tip != (f->holeTip > 0 ? 1 : 0)) { f->holeTip = tip ? 118.0f : 0.0f; f->exprs.erase("holeTip"); m_dirty = true; rebuild(); }
    }
    panelHolePrint(f);
    if (f->sketchId < 0) {
        panelText(m_holeCircle ? "Click a circle in a sketch: the hole goes there, straight into the part."
                               : m_holeMany ? "Click the face once for each hole. Then click up to two edges to measure them from."
                               : "Click the face to drill in. Then click up to two edges of it to measure from.", col::subtle);
    } else {
        if (maxBody(f->id) > 1) panelBody(*f, "Cuts", f->body, true, false);
        if (m_holeCircle && panelButton("Drill the other way")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
        const int idx = m_doc.indexOf(f->id);
        if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty()) panelText(m_build.errors[idx].c_str(), problemColor(idx));
        m_panelY += 4;
        const float used = m_panelY - m_dialogRect.y + 47;
        drawHoleSection(f, std::clamp(room - used, 132.0f, 212.0f));
    }
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

bool App::drawShapeDialog(Feature* f) {
    Shape* s = primitiveShape(m_doc, *f);
    const Feature* sk = m_doc.find(f->sketchId);
    const bool ground = sk->conId < 0 && sk->planeName == (f->type == FeatureType::Revolve ? "Front" : "Top") && sk->planeOffset == 0;
    std::string on = ground ? "Ground" : sketchOn(*sk);
    if (on.rfind("On ", 0) == 0) on = on == "On a face" ? "Face" : on.substr(3);
    if (int did = panelPick("Placed on", true, m_toolSlot == 0, false, on.c_str())) {
        if (did == 2 && !ground) { shapeOn(topPlane(), "Top", {0, 0, 0}); return false; }
        m_toolSlot = m_toolSlot == 0 ? -1 : 0;
        m_focusField = -1;
        if (m_toolSlot < 0) focusTool();
    }
    switch (f->primitive) {
    case 1: toolField(SizeA, "Length"); toolField(SizeB, "Width"); toolField(SizeC, "Height"); break;
    case 2: toolField(SizeA, "Diameter"); toolField(SizeC, "Height"); break;
    case 3: toolField(SizeA, "Diameter"); break;
    case 4: toolField(SizeA, "Ring radius"); toolField(SizeB, "Tube diameter"); break;
    default: toolField(SizeA, "Diameter"); toolField(SizeB, "Wall"); toolField(SizeC, "Height"); break;
    }
    if (f->primitive == 1)
        if (int from = panelDrop("Grows from", {"Middle", "Corner"}, s->centred ? 0 : 1); (from == 0) != s->centred) { s->centred = from == 0; m_dirty = true; rebuild(); }
    panelOperation(f);
    // the rest, folded away
    if (panelMore(*f, f->type == FeatureType::Revolve ? "More (only a part of the turn)" : f->primitive == 5 ? "More (taper, rounded edges)" : "More (taper, rounded edges, shell)")) {
        if (f->type == FeatureType::Revolve) toolField(SizeAngle, "Angle (deg)");
        else {
            const int sym = panelDrop("Height goes", {"One way", "Both ways"}, f->symmetric ? 1 : 0);
            if ((sym == 1) != f->symmetric) { f->symmetric = sym == 1; m_dirty = true; rebuild(); }
            panelExtrudeMore(f);
        }
    }
    const int idx = m_doc.indexOf(f->id);
    if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty()) panelText(m_build.errors[idx].c_str(), problemColor(idx));
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

// The line that folds the rest of a dialog out. It starts open when something in there is in use.
bool App::panelMore(const Feature& f, const char* what) {
    if (m_moreFor != f.id) {
        m_moreFor = f.id;
        if (f.type == FeatureType::Revolve) m_moreOpen = std::fabs(f.angle) < 359.99f;
        else if (f.type == FeatureType::SheetMetal) m_moreOpen = f.cornerKind != 0;
        else m_moreOpen = f.twist != 0 || f.endScale != 100 || f.wrapRadius > 0 || f.knurl > 0 || f.endEdge || f.startEdge || f.shell ||
                          (f.primitive && (f.taper != 0 || f.symmetric));
    }
    const Rectangle row = {m_dialogRect.x + 1, m_panelY - 1, m_dialogRect.width - 2, 26};
    const bool over = CheckCollisionPointRec(GetMousePosition(), row);
    if (over) DrawRectangleRec(row, col::hover);
    const float ty = m_panelY + 12;
    if (m_moreOpen) triangle({m_panelX, ty - 3}, {m_panelX + 8, ty - 3}, {m_panelX + 4, ty + 3}, col::subtle);
    else triangle({m_panelX + 1, ty - 4}, {m_panelX + 7, ty}, {m_panelX + 1, ty + 4}, col::subtle);
    text(what, m_panelX + 14, m_panelY + 5, 13, over ? col::text : col::subtle);
    m_panelY += kRowH;
    if (over && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_mouseUsed) { m_mouseUsed = true; m_moreOpen = !m_moreOpen; }
    return m_moreOpen;
}

bool App::drawMoveDialog(Feature* f) {
    const std::vector<int> moved = movedBodies(*f);
    const std::string shown = std::to_string(moved.size()) + " selected";
    if (int did = panelPick("Bodies", !m_moveCleared, m_moveType != 3 && m_toolSlot != 2, false, m_moveCleared ? nullptr : shown.c_str())) {
        if (did == 2) { m_moveCleared = true; m_focusField = -1; }
        if (m_moveType == 3) m_moveType = 0;
        m_toolSlot = -1;
    }
    const int type = panelIcons("Type", 2305, {Icon::Move, Icon::MoveAlong, Icon::MoveTurn, Icon::MovePoints},
                                {{"Free move", "Arrows, squares and rings: shift and turn it."}, {"Translate", "Only shift it."}, {"Rotate", "Only turn it."}, {"Point to point", "Click a point on the part, then where that point should go."}}, m_moveType);
    if (type != m_moveType) {
        m_moveType = type;
        m_toolSlot = -1;
        m_ptp[0].set = m_ptp[1].set = false;
        if (type < 3) m_toolActive = type == 2 ? TurnX : MoveX;
        focusTool();
    }
    if (m_moveType == 3) {
        if (int did = panelPick("Point on the part", m_ptp[0].set, !m_ptp[0].set || m_ptp[1].set, false)) { (void)did; m_ptp[0].set = m_ptp[1].set = false; }
        if (int did = panelPick("Goes to", m_ptp[1].set, m_ptp[0].set && !m_ptp[1].set, false)) { (void)did; m_ptp[1].set = false; }
    }
    if (m_moveType != 2) { toolField(MoveX, "X distance"); toolField(MoveBack, "Y distance"); toolField(MoveUp, "Z distance (up)"); }
    if (m_moveType == 0 || m_moveType == 2) {
        toolField(TurnX, "X angle"); toolField(TurnBack, "Y angle"); toolField(TurnUp, "Z angle");
        const int kind = f->pivotKind == 1 ? 0 : f->pivotKind == 0 ? 1 : 2, shownKind = m_toolSlot == 2 ? 2 : kind;
        const int next = panelDrop("Turn around", {moved.size() > 1 ? "Middle of them" : "Middle of body", "Origin", "A point"}, shownKind);
        if (next != shownKind) {
            m_toolSlot = next == 2 ? 2 : -1;
            m_focusField = -1;
            if (next < 2) { setPivot(next == 0 ? 1 : 0, {0, 0, 0}); focusTool(m_toolActive); return false; }
        }
        if (m_toolSlot == 2) panelText("Click the point to turn around: a corner, the middle of an edge or of a hole.", col::text);
    }
    if (bool copy = f->copyBody > 0 || !f->copyBodies.empty(); panelCheck("Create copy", copy)) { setMoved(*f, moved, copy); return false; }
    text("Drop onto the ground", m_panelX, m_panelY + 5, 13, col::subtle);
    const Rectangle drop = {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24};
    m_panelY += kRowH;
    if (button(drop, "Drop", false, !m_moveCleared)) {
        float low = 1e30f;
        const std::vector<int> out = moveResult(*f);
        for (size_t b = 0; b < m_build.bodyIds.size(); b++)
            if (std::find(out.begin(), out.end(), m_build.bodyIds[b]) != out.end())
                for (size_t k = m_build.bodyTris[b].first; k < m_build.bodyTris[b].second; k++)
                    low = std::min({low, m_build.tris[k].a.y, m_build.tris[k].b.y, m_build.tris[k].c.y});
        if (low < 1e29f) {
            f->move.y = std::round((f->move.y - low) * 10000) / 10000 + 0.0f;
            f->exprs.erase("moveY");
            m_dirty = true;
            rebuild();
            focusTool(m_moveType == 2 ? -1 : (int)MoveUp);
        }
    }
    const int idx = m_doc.indexOf(f->id);
    if (idx >= 0 && idx < (int)m_build.errors.size() && !m_build.errors[idx].empty()) panelText(m_build.errors[idx].c_str(), problemColor(idx));
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

// True when one of these dialogs was drawn (it may have closed itself).
bool App::drawToolDialog(Feature* f) {
    switch (toolKind(*f)) {
    case ToolKind::Hole: drawHoleDialog(f); return true;
    case ToolKind::Shape: drawShapeDialog(f); return true;
    case ToolKind::Move: drawMoveDialog(f); return true;
    case ToolKind::None: break;
    }
    return false;
}
