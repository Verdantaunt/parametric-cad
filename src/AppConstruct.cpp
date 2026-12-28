// Construction planes, axes and points on screen: the CONSTRUCT tools with their dialog, picking what they are made from,
// drawing them, and picking one for a sketch, mirror, split, revolve or pattern.

#include "App.h"
#include "SketchSolver.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

using namespace ui;

static const Color kConColor  = {236, 160, 52, 255};  // the amber of the origin planes in the icons
static const Color kConPicked = {40, 140, 255, 255};

bool App::editingConstruct() const {
    const Feature* f = m_doc.find(m_featureId);
    return m_mode == Mode::EditFeature && f && f->type == FeatureType::Construct;
}

const ConGeom* App::conGeom(int id) const {
    auto it = m_build.construct.find(id);
    return it == m_build.construct.end() ? nullptr : &it->second;
}

Icon App::conIcon(ConKind k) {
    static const Icon icons[kConKinds] = {Icon::ConOffset, Icon::ConAngle, Icon::ConTangent, Icon::ConMid, Icon::ConThree,
                                          Icon::ConCylinder, Icon::ConTwoPoints, Icon::ConEdge, Icon::ConVertex, Icon::ConCentre};
    return icons[std::clamp((int)k, 0, kConKinds - 1)];
}

// What a sketch lies on, for lists and headings
std::string App::sketchOn(const Feature& sk) const {
    if (sk.conId < 0) return sk.planeName;
    const Feature* c = m_doc.find(sk.conId);
    return c ? c->name : "a deleted plane";
}

// ---------------------------------------------------------------------------
// The tools
// ---------------------------------------------------------------------------
void App::startConstruct(ConKind k) {
    // a plane or axis that is selected is the first thing it is made from
    int from = m_mode == Mode::Model ? m_selectedFeature : -1;
    // ... or the faces and straight edges that are picked
    std::vector<std::pair<ConRef, EdgeRef>> picked;
    for (const PartPick& p : takePicks(true, true)) {
        if (m_edgeBuild.bodyPose.count(p.body) || p.edges.size() > 1 || (p.edges.empty() && !p.flat)) continue;
        ConRef ref;
        ref.kind = p.edges.empty() ? ConRef::Face : ConRef::Edge;
        ref.body = p.body;
        EdgeRef e = p.edges.empty() ? faceRef(p) : p.edges[0];
        if (p.edges.empty()) e.b = e.a;
        picked.push_back({ref, e});
    }
    if (m_mode == Mode::EditFeature) finishFeature(true);
    if (m_mode == Mode::Sketch) finishSketch();
    enterModel();
    beginChange();
    Feature f;
    f.id       = m_doc.nextId++;
    f.type     = FeatureType::Construct;
    f.conKind  = k;
    f.name     = m_doc.newName(k);
    f.distance = 10;
    f.angle    = k == ConKind::AnglePlane ? 45.0f : 0.0f;
    f.conRefs.resize(con::slotCount(k));
    f.edges.resize(f.conRefs.size());
    const int fits = con::slotFits(k, 0);
    if (const ConGeom* g = conGeom(from))
        if ((g->type == ConGeom::Plane && (fits & con::FitPlane)) || (g->type == ConGeom::Axis && (fits & con::FitLine)) || (g->type == ConGeom::Point && (fits & con::FitPoint))) {
            f.conRefs[0].kind = ConRef::Feature;
            f.conRefs[0].id   = from;
        }
    for (const auto& [ref, e] : picked)
        for (int i = 0; i < (int)f.conRefs.size(); i++)
            if (f.conRefs[i].kind == ConRef::None && (con::slotFits(k, i) & (ref.kind == ConRef::Face ? con::FitPlane : con::FitLine))) {
                f.conRefs[i] = ref;
                f.edges[i]   = e;
                break;
            }
    addFeature(f);
    openConstruct(f.id);
    rebuild();
    beginEdit(true);
    m_featureId       = f.id;
    m_selectedFeature = f.id;
    m_fieldUndoTaken  = true;
    m_focusField      = -1;
    if (conFilled(f)) focusMainField(f);
}

// The part as it is before this feature, to pick from.
void App::openConstruct(int id) {
    const Feature* f = m_doc.find(id);
    m_edgeBuild = buildModelBefore(m_doc, id, m_buildMemory.get());
    m_conBodies.clear();
    m_conHover = {};
    m_conMarksOf = -1;
    m_conSlot = 0;
    if (!f) return;
    while (m_conSlot + 1 < (int)f->conRefs.size() && f->conRefs[m_conSlot].kind != ConRef::None) m_conSlot++;
    if (conFilled(*f)) m_conSlot = 0;
}

bool App::conFilled(const Feature& f) const {
    if ((int)f.conRefs.size() < con::slotCount(f.conKind)) return false;
    for (const ConRef& r : f.conRefs) if (r.kind == ConRef::None) return false;
    return true;
}

// Takes away the planes, axes and holes that were started and left empty (undo can bring one back).
void App::dropEmptyConstruct() {
    for (int id : m_conEmpty) {
        const int at = m_doc.indexOf(id);
        if (at < 0 || (m_mode == Mode::EditFeature && m_featureId == id)) continue;
        const Feature& f = m_doc.features[at];
        if (f.type == FeatureType::Hole ? f.sketchId >= 0 : f.type != FeatureType::Construct || conFilled(f)) continue;
        m_doc.features.erase(m_doc.features.begin() + at);
        if (m_rollback > at) m_rollback--;
        if (m_selectedFeature == id) m_selectedFeature = -1;
        rebuild();
    }
}

Avail App::conAvail(ConKind k) const {
    const int fits = con::slotFits(k, 0);
    if (fits & (con::FitPlane | con::FitLine)) return {};  // the origin is always there
    if (!m_build.empty) return {};
    if (fits == con::FitRound) return needPart();
    for (const Feature& f : m_doc.features)
        if (f.type == FeatureType::Sketch && !f.shapes.empty()) return {};
    return {false, "Needs a part or a sketch to take the point from."};
}

// ---------------------------------------------------------------------------
// What is under the mouse
// ---------------------------------------------------------------------------
// How big to draw a plane: round what it was made from, or round the whole part. False when it isn't there.
bool App::conPlaneRect(const ConGeom& g, Vector3 corners[4]) const {
    SketchPlane p = g.plane;
    float u = g.halfU, v = g.halfV;
    if (g.sized) p.origin = g.centre;
    else {
        Vector2 lo = {-20, -20}, hi = {20, 20};
        if (!m_build.empty) {
            lo = {1e30f, 1e30f}; hi = {-1e30f, -1e30f};
            for (int k = 0; k < 8; k++) {
                Vector2 q = p.to2D({k & 1 ? m_build.boundsMax.x : m_build.boundsMin.x, k & 2 ? m_build.boundsMax.y : m_build.boundsMin.y, k & 4 ? m_build.boundsMax.z : m_build.boundsMin.z});
                lo = Vector2Min(lo, q); hi = Vector2Max(hi, q);
            }
        }
        p.origin = p.to3D(Vector2Scale(Vector2Add(lo, hi), 0.5f));
        u = (hi.x - lo.x) / 2; v = (hi.y - lo.y) / 2;
    }
    // a bit larger than that, and never a sliver
    float grow = std::max(4.0f, 0.15f * std::max(u, v));
    u += grow; v += grow;
    u = std::max(u, 0.35f * v); v = std::max(v, 0.35f * u);
    corners[0] = p.to3D({-u, -v}); corners[1] = p.to3D({u, -v}); corners[2] = p.to3D({u, v}); corners[3] = p.to3D({-u, v});
    return true;
}

void App::conAxisEnds(const ConGeom& g, Vector3& a, Vector3& b) const {
    float half = g.halfU;
    Vector3 mid = g.centre;
    if (!g.sized) {
        mid = g.plane.origin;
        half = m_build.empty ? 20 : Vector3Distance(m_build.boundsMin, m_build.boundsMax) / 2;
    }
    half += std::max(5.0f, 0.2f * half);
    a = Vector3Subtract(mid, Vector3Scale(g.plane.n, half));
    b = Vector3Add(mid, Vector3Scale(g.plane.n, half));
}

static float segmentDistance(Vector2 p, Vector2 a, Vector2 b) {
    Vector2 ab = Vector2Subtract(b, a);
    float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / std::max(Vector2DotProduct(ab, ab), 1e-6f), 0, 1);
    return Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t)));
}

bool App::conShown(const Feature& f) const {
    if (f.type != FeatureType::Construct || f.suppressed || !conGeom(f.id)) return false;
    return !f.hidden || f.id == m_selectedFeature || f.id == m_featureId || f.id == m_stripHover;
}

// The construction feature under the mouse, of these types (1 plane, 2 axis, 4 point). distance: along the mouse's ray for the
// inside of a plane, 0 when the mouse is on a line of it. onlyLines: the inside of planes doesn't count.
int App::pickConstruct(int types, bool onlyLines, float* distance) const {
    Vector2 mouse = GetMousePosition();
    Ray ray = ui::toWorldRay(mouse, m_orbit.camera());
    ui::ScreenView screen(m_orbit.camera());
    int near = -1, inside = -1;
    float bestPx = 7, best = 1e30f;
    for (const Feature& f : m_doc.features) {
        if (f.id == m_featureId || !conShown(f)) continue;
        const ConGeom& g = *conGeom(f.id);
        if (!(types & (1 << g.type))) continue;
        if (g.type == ConGeom::Point) {
            float d = Vector2Distance(mouse, screen(g.plane.origin)) - 3;
            if (d < bestPx) { bestPx = d; near = f.id; }
        } else if (g.type == ConGeom::Axis) {
            Vector3 a, b;
            conAxisEnds(g, a, b);
            float d = segmentDistance(mouse, screen(a), screen(b));
            if (d < bestPx) { bestPx = d; near = f.id; }
        } else {
            Vector3 c[4];
            conPlaneRect(g, c);
            for (int k = 0; k < 4; k++) {
                float d = segmentDistance(mouse, screen(c[k]), screen(c[(k + 1) % 4]));
                if (d < bestPx) { bestPx = d; near = f.id; }
            }
            Vector2 p, lo = g.plane.to2D(c[0]), hi = g.plane.to2D(c[2]);
            float dist;
            if (!onlyLines && g.plane.intersect(ray, p, &dist) && p.x > lo.x && p.x < hi.x && p.y > lo.y && p.y < hi.y && dist < best) { best = dist; inside = f.id; }
        }
    }
    if (distance) *distance = near >= 0 ? 0 : best;
    return near >= 0 ? near : inside;
}

// The triangles of one body of the part before this feature, for finding round faces.
const App::ConBody& App::conBody(int body) {
    auto [it, fresh] = m_conBodies.insert({body, {}});
    ConBody& b = it->second;
    if (fresh)
        for (size_t k = 0; k < m_edgeBuild.bodyIds.size(); k++)
            if (m_edgeBuild.bodyIds[k] == body) {
                b.first = m_edgeBuild.bodyTris[k].first;
                for (size_t t = b.first; t < m_edgeBuild.bodyTris[k].second; t++) b.tris.push_back({m_edgeBuild.tris[t].a, m_edgeBuild.tris[t].b, m_edgeBuild.tris[t].c});
                b.next = con::neighbours(b.tris);
            }
    return b;
}

bool App::conRound(int tri, con::Round& out) {
    if (tri < 0) return false;
    const ConBody& b = conBody(bodyOfTri(m_edgeBuild, tri));
    return con::roundAt(b.tris, b.next, tri - (int)b.first, out);
}

bool App::isRoundEdge(int seg) const {
    if (seg < 0 || seg >= (int)m_edgeBuild.edges.size()) return false;
    std::vector<std::pair<Vector3, Vector3>> pieces;
    for (const EdgeRef& e : edgePick(seg)) pieces.push_back({e.a, e.b});
    con::Circle c;
    return con::circleOf(pieces, m_edgeBuild.edges[seg], c);
}

int App::edgeOfRound(int tri) {
    con::Round r;
    if (!conRound(tri, r)) return -1;
    int best = -1;
    float gap = 1e30f;
    const int body = bodyOfTri(m_edgeBuild, tri);
    for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
        const auto& [a, b] = m_edgeBuild.edges[k];
        if (m_edgeBuild.edgeBody[k] != body || std::fabs(Vector3DotProduct(Vector3Subtract(b, a), r.dir)) > 1e-3f) continue;
        const Vector3 d = Vector3Subtract(a, r.centre), e = Vector3Subtract(b, r.centre);
        const float along = Vector3DotProduct(d, r.dir), tol = 0.01f + r.radius * 0.01f;
        if (std::fabs(Vector3Length(Vector3Subtract(d, Vector3Scale(r.dir, along))) - r.radius) > tol ||
            std::fabs(Vector3Length(Vector3Subtract(e, Vector3Scale(r.dir, along))) - r.radius) > tol) continue;
        if (const float far = std::fabs(std::fabs(along) - r.half); far < gap) { gap = far; best = (int)k; }
    }
    return best;
}

void App::conUpdateHover() {
    const Feature* f = m_doc.find(m_featureId);
    m_conHover = {};
    if (!f || m_conSlot >= (int)f->conRefs.size()) return;
    const int fits = con::slotFits(f->conKind, m_conSlot), me = m_doc.indexOf(f->id);
    const Vector2 mouse = GetMousePosition();
    const Ray ray = ui::toWorldRay(mouse, m_orbit.camera());
    ui::ScreenView screen(m_orbit.camera());
    PickFilter seen = seenOnly();
    TriangleHit hit = hitPart(m_edgeBuild, ray, seen);
    ConHover& h = m_conHover;
    auto onPart = [&](ConRef::Kind kind, int body, EdgeRef e, const char* name) {
        h.ref = {};
        h.ref.kind = kind;
        h.ref.body = body;
        // opened hinges show bodies swung: it is remembered where it is on the closed assembly
        if (auto pose = m_edgeBuild.bodyPose.find(body); pose != m_edgeBuild.bodyPose.end()) {
            Matrix back = MatrixInvert(pose->second);
            auto turn = [&](Vector3 v) { return Vector3Subtract(Vector3Transform(v, back), Vector3Transform({0, 0, 0}, back)); };
            e.a = Vector3Transform(e.a, back); e.b = Vector3Transform(e.b, back); e.n1 = turn(e.n1); e.n2 = turn(e.n2);
        }
        h.edge = e;
        h.name = name;
    };
    auto other = [&](ConRef::Kind kind, int id, int shape, int index, const std::string& name) {
        h.ref = {};
        h.ref.kind = kind; h.ref.id = id; h.ref.shape = shape; h.ref.index = index;
        h.edge = {};
        h.name = name;
    };
    auto sketches = [&](const std::function<void(const Feature&)>& fn) {
        for (int i = 0; i < me; i++)
            if (const Feature& s = m_doc.features[i]; s.type == FeatureType::Sketch && !s.hidden && !s.suppressed) fn(s);
    };

    // points first, then lines, then faces: the smaller thing is the harder one to hit
    if (fits & con::FitPoint) {
        float best = 10;
        Vector3 at{0, 0, 0};
        int body = 0;
        for (size_t k = 0; k < m_edgeBuild.vertices.size(); k++) {
            if (seen && !seen(m_edgeBuild.vertexBody[k], m_edgeBuild.vertices[k])) continue;
            float d = Vector2Distance(mouse, screen(m_edgeBuild.vertices[k]));
            if (d < best) { best = d; at = m_edgeBuild.vertices[k]; body = m_edgeBuild.vertexBody[k]; }
        }
        if (best < 10 && !(hit && Vector3Distance(ray.position, at) > hit.distance + 0.02f * hit.distance)) {  // (not one behind the part)
            // it is remembered as the end of the longest straight edge there; a joint in a curve isn't a corner
            EdgeRef longest;
            float len = 0;
            for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
                auto [a, b] = m_edgeBuild.edges[k];
                if (m_edgeBuild.edgeBody[k] != body || (Vector3Distance(a, at) > 1e-3f && Vector3Distance(b, at) > 1e-3f)) continue;
                if (Vector3Length(m_edgeBuild.edgeNormals[k].first) < 0.5f || edgePick((int)k).size() != 1) continue;
                EdgeRef e = edgeChain((int)k);
                if (Vector3Distance(e.b, at) < 1e-3f) std::swap(e.a, e.b);
                if (Vector3Distance(e.a, at) > 1e-3f || Vector3Distance(e.a, e.b) <= len) continue;
                len = Vector3Distance(e.a, e.b);
                longest = e;
            }
            if (len > 0) { onPart(ConRef::Corner, body, longest, "Corner"); return; }
        }
        if (Vector2Distance(mouse, screen({0, 0, 0})) < 9) { other(ConRef::Origin, 6, 0, 0, "Origin"); return; }
        if (int id = pickConstruct(1 << ConGeom::Point, true); id >= 0 && m_doc.indexOf(id) < me) { other(ConRef::Feature, id, 0, 0, m_doc.find(id)->name); return; }
    }
    if (fits & (con::FitPoint | con::FitCircle)) {
        float best = 9;
        sketches([&](const Feature& s) {
            for (const Shape& sh : s.shapes) {
                const bool circle = sh.type == ShapeType::Circle;
                if (!(fits & con::FitPoint) && !circle) continue;
                std::vector<Vector2> pts = shapeKeyPoints(sh);
                for (size_t i = 0; i < pts.size(); i++) {
                    float d = Vector2Distance(mouse, screen(s.plane.to3D(pts[i])));
                    if (d < best) { best = d; other(ConRef::SketchPoint, s.id, sh.id, (int)i, s.name + (circle ? ", centre of circle" : ", point")); }
                }
                if (!circle) continue;
                Polygon2 o = shapeOutline(sh);  // pointing at the circle itself is good too
                for (size_t i = 0; i < o.size(); i++) {
                    float d = segmentDistance(mouse, screen(s.plane.to3D(o[i])), screen(s.plane.to3D(o[(i + 1) % o.size()]))) + 2;
                    if (d < best) { best = d; other(ConRef::SketchPoint, s.id, sh.id, 0, s.name + ", centre of circle"); }
                }
            }
        });
        if (h.ref.kind != ConRef::None) return;
    }
    if (fits & (con::FitCircle | con::FitLine)) {
        float best = 9;
        int seg = -1;
        for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
            const auto& [a, b] = m_edgeBuild.edges[k];
            if (seen && !seen(m_edgeBuild.edgeBody[k], a) && !seen(m_edgeBuild.edgeBody[k], b)) continue;
            if (Vector3Length(m_edgeBuild.edgeNormals[k].first) < 0.5f) continue;
            float d = segmentDistance(mouse, screen(a), screen(b));
            if (d < best && !(hit && std::min(Vector3Distance(ray.position, a), Vector3Distance(ray.position, b)) > hit.distance * 1.02f + Vector3Distance(a, b))) { best = d; seg = (int)k; }
        }
        if (seg >= 0) {
            std::vector<EdgeRef> all = edgePick(seg);
            const int body = m_edgeBuild.edgeBody[seg];
            if (fits & con::FitLine) {
                if (all.size() == 1) { onPart(ConRef::Edge, body, all[0], "Edge"); return; }
            } else if (all.size() > 1) {
                std::vector<std::pair<Vector3, Vector3>> pieces;
                for (const EdgeRef& e : all) pieces.push_back({e.a, e.b});
                con::Circle c;
                if (con::circleOf(pieces, m_edgeBuild.edges[seg], c)) {
                    onPart(ConRef::Circle, body, {m_edgeBuild.edges[seg].first, m_edgeBuild.edges[seg].second, m_edgeBuild.edgeNormals[seg].first, m_edgeBuild.edgeNormals[seg].second, !m_edgeBuild.edgeConvex[seg]}, "Centre of circle");
                    return;
                }
            }
        }
    }
    if (fits & con::FitLine) {
        float best = 8;
        sketches([&](const Feature& s) {
            for (const SketchEntity& e : sketchEntities(s)) {
                if (e.ref.kind != RefKind::Line || e.ref.shape <= 0) continue;
                float d = segmentDistance(mouse, screen(s.plane.to3D(e.a)), screen(s.plane.to3D(e.b)));
                if (d < best) { best = d; other(ConRef::SketchLine, s.id, e.ref.shape, e.ref.index, s.name + ", line"); }
            }
        });
        if (h.ref.kind != ConRef::None) return;
        if (int id = pickConstruct(1 << ConGeom::Axis, true); id >= 0 && m_doc.indexOf(id) < me) { other(ConRef::Feature, id, 0, 0, m_doc.find(id)->name); return; }
        static const char* names[3] = {"X axis", "Y axis", "Z axis"};
        for (int k = 0; k < 3; k++) {
            Vector3 to = Vector3Scale(userAxis(k), 50);
            float d = segmentDistance(mouse, screen(Vector3Negate(to)), screen(to));
            if (d < best) { best = d; other(ConRef::Origin, 3 + k, 0, 0, names[k]); }
        }
        if (h.ref.kind != ConRef::None) return;
    }
    if ((fits & con::FitRound) && hit) {
        con::Round r;
        if (conRound(hit.tri, r)) {
            const Triangle3& t = m_edgeBuild.tris[hit.tri];
            onPart(ConRef::Round, hit.body, {hit.point, hit.point, Vector3Normalize(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))), {}, false}, "Round face");
        }
        return;
    }
    if (fits & con::FitPlane) {
        float best = 1e30f;
        con::Round r;
        if (hit) {
            best = hit.distance;  // whatever is behind the part can't be picked through it
            if (!conRound(hit.tri, r)) onPart(ConRef::Face, hit.body, {faceCentre(m_edgeBuild, hit.tri), {}, m_edgeBuild.tris[hit.tri].normal, {}, false}, "Face");
            h.edge.b = h.edge.a;
        }
        float d;
        if (int id = pickConstruct(1 << ConGeom::Plane, false, &d); id >= 0 && m_doc.indexOf(id) < me && d < best) { best = d; other(ConRef::Feature, id, 0, 0, m_doc.find(id)->name); }
        static const char* names[3] = {"Top plane", "Front plane", "Right plane"};
        SketchPlane planes[3] = {topPlane(), frontPlane(), rightPlane()};
        for (int i = 0; i < 3; i++) {
            Vector2 p;
            if (planes[i].intersect(ray, p, &d) && std::fabs(p.x) < 50 && std::fabs(p.y) < 50 && d < best) { best = d; other(ConRef::Origin, i, 0, 0, names[i]); }
        }
    }
}

// Fill the active selection with this.
void App::conPick(const ConRef& ref, const EdgeRef& edge) {
    Feature* f = m_doc.find(m_featureId);
    if (!f || f->type != FeatureType::Construct || m_conSlot < 0 || m_conSlot >= con::slotCount(f->conKind)) return;
    f->conRefs.resize(con::slotCount(f->conKind));
    f->edges.resize(f->conRefs.size());
    for (int k = 0; k < (int)f->conRefs.size(); k++)
        if (k != m_conSlot && f->conRefs[k] == ref && (!ref.onPart() || (Vector3Distance(f->edges[k].a, edge.a) < 1e-3f && Vector3Distance(f->edges[k].n1, edge.n1) < 1e-3f))) {
            message("That one is picked already: click another");
            return;
        }
    f->conRefs[m_conSlot] = ref;
    f->edges[m_conSlot] = edge;
    if (f->conKind == ConKind::TangentPlane) {  // it touches where it was clicked, to the nearest 15 degrees
        con::Round r;
        const Ray ray = ui::toWorldRay(GetMousePosition(), m_orbit.camera());
        if (TriangleHit hit = hitPart(m_edgeBuild, ray, seenOnly()); hit && conRound(hit.tri, r)) {
            f->angle = std::round(con::tangentAngle(r, hit.point) / 15) * 15 + 0.0f;
            f->exprs.erase("angle");
        }
    }
    for (int k = 0; k < (int)f->conRefs.size(); k++)
        if (f->conRefs[k].kind == ConRef::None) { m_conSlot = k; break; }
    m_dirty = true;
    m_conHover = {};
    rebuild();
    f = m_doc.find(m_featureId);
    if (f && conFilled(*f)) focusMainField(*f);
}

void App::conClick() {
    if (m_conHover.ref.kind != ConRef::None) conPick(m_conHover.ref, m_conHover.edge);
}

// ---------------------------------------------------------------------------
// Using one: a sketch, mirror, split, revolve or pattern
// ---------------------------------------------------------------------------
// The type the open dialog can take from the view, or -1.
int App::conWanted() const {
    if (m_mode != Mode::EditFeature) return -1;
    const Feature* f = m_doc.find(m_featureId);
    if (!f) return -1;
    if (f->type == FeatureType::Mirror || (f->type == FeatureType::Split && !pickingDrawing()) || (f->type == FeatureType::SplitFace && !f->edges.empty() && !m_drawPick) ||
        (f->type == FeatureType::ReplaceFace && m_pickOneFace) || (f->type == FeatureType::Bounding && f->combineOp == 2)) return ConGeom::Plane;
    if (f->type == FeatureType::Revolve || (f->type == FeatureType::Pattern && !f->alongPath)) return ConGeom::Axis;
    return -1;
}

void App::conUse(int id) {
    Feature* f = m_doc.find(m_featureId);
    if (!f || !m_doc.find(id)) return;
    if (f->type == FeatureType::Split || f->type == FeatureType::SplitFace) {  // from now on it is measured from the plane
        if (f->conId < 0) splitAnew(*f);
        f->splitBy = 0;
        m_drawPick = false;
        if (f->type == FeatureType::Split) f->edges.clear();
    }
    if (f->type == FeatureType::ReplaceFace) {
        if (firstFace(*f) && !f->edges.empty()) f->edges.erase(f->edges.begin());
        m_pickOneFace = false;
    }
    if (f->type == FeatureType::Revolve) f->axis = 3;
    if (f->type == FeatureType::Mirror || f->type == FeatureType::Pattern) { f->mirrorAt = 0; f->edges.clear(); }
    f->conId = id;
    m_dirty = true;
    rebuild();
    focusMainField(*m_doc.find(m_featureId));
}

// A sketch that is moved can only lie on a plane made before it.
bool App::canSketchOn(int id) const {
    const ConGeom* g = conGeom(id);
    return g && g->type == ConGeom::Plane && (m_replaceSketch < 0 || m_doc.indexOf(id) < m_doc.indexOf(m_replaceSketch));
}

void App::placeSketchOn(int id) {
    if (!canSketchOn(id)) { message("That plane is made after the sketch: move it earlier in the timeline first"); return; }
    const SketchPlane p = conGeom(id)->plane;
    placeSketch(p, m_doc.find(id)->name, id);
}

// A drop-down with some fixed choices and the construction planes or axes before this feature. True when it was changed.
bool App::panelCon(Feature& f, const char* label, std::vector<std::string> options, int& value, int& conId, ConGeom::Type type) {
    const int fixed = (int)options.size();
    std::vector<int> ids;
    for (int i = 0; i < m_doc.indexOf(f.id); i++)
        if (const Feature& c = m_doc.features[i]; c.type == FeatureType::Construct && con::typeOf(c.conKind) == type) { ids.push_back(c.id); options.push_back(c.name); }
    if (conId >= 0 && std::find(ids.begin(), ids.end(), conId) == ids.end()) {
        const Feature* c = m_doc.find(conId);
        ids.push_back(conId);
        options.push_back(c ? c->name : "(deleted)");
    }
    int now = value;
    for (size_t k = 0; k < ids.size(); k++) if (ids[k] == conId) now = fixed + (int)k;
    int next = panelDrop(label, options, now);
    if (next == now) return false;
    if (next < fixed) { conId = -1; value = next; }
    else conId = ids[next - fixed];
    m_dirty = true;
    return true;
}

// ---------------------------------------------------------------------------
// The dialog
// ---------------------------------------------------------------------------
// A selection: "Select", or how much is selected with a cross to let it go. The active one has a blue outline and takes the clicks.
int App::panelPick(const char* label, bool filled, bool active, bool lost, const char* shown) {
    text(label, m_panelX, m_panelY + 5, 13, col::subtle);
    Rectangle r = {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24};
    m_panelY += kRowH;
    Vector2 m = GetMousePosition();
    Rectangle cross = {r.x + r.width - 24, r.y, 24, r.height};
    const bool hover = CheckCollisionPointRec(m, r), onCross = filled && CheckCollisionPointRec(m, cross);
    DrawRectangleRec(r, active ? Fade(col::accent, 0.14f) : hover ? col::hover : col::field);
    DrawRectangleLinesEx(r, active ? 2.0f : 1.0f, lost ? col::error : active ? col::accent : col::border);
    icon(Icon::Select, {r.x + 6, r.y + 4, 16, 16}, col::text);
    text(lost ? "Gone" : filled ? shown ? ui::fit(shown, r.width - 54, 13).c_str() : "1 selected" : "Select", r.x + 27, r.y + 5, 13, lost ? col::error : col::text);
    if (filled) {
        if (onCross) DrawRectangleRec({cross.x + 2, cross.y + 2, cross.width - 4, cross.height - 4}, col::hover);
        ui::cross(cross, 7, onCross ? col::text : col::subtle);
    }
    if (!hover || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || m_mouseUsed) return 0;
    m_mouseUsed = true;
    return onCross ? 2 : 1;
}

static const char* slotLabel(ConKind k, int slot) {
    switch (k) {
    case ConKind::OffsetPlane: return "Plane";
    case ConKind::AnglePlane: return "Line";
    case ConKind::TangentPlane: case ConKind::CylinderAxis: return "Round face";
    case ConKind::MidPlane: return slot ? "Second plane" : "First plane";
    case ConKind::PointsPlane: return slot == 0 ? "First point" : slot == 1 ? "Second point" : "Third point";
    case ConKind::PointsAxis: return slot ? "Second point" : "First point";
    case ConKind::EdgeAxis: return "Edge";
    case ConKind::VertexPoint: return "Corner";
    case ConKind::CentrePoint: return "Circle";
    }
    return "";
}

std::string App::conHint() const {
    const Feature* f = m_doc.find(m_featureId);
    if (!f) return "";
    const int fits = con::slotFits(f->conKind, m_conSlot);
    std::string what = fits & con::FitPlane ? "a flat face, an origin plane or a construction plane" : fits & con::FitLine ? "a straight edge, a line in a sketch or an axis"
                     : fits & con::FitRound ? "a round face: a hole, a post or a rounded edge" : fits & con::FitPoint ? "a corner, a round edge (its centre) or a point in a sketch"
                     : "a round edge, or a circle in a sketch";
    return "Click " + what + ".";
}

// Returns true when the dialog closed.
bool App::drawConstructDialog(Feature* f) {
    const int idx = m_doc.indexOf(f->id);
    const std::string error = idx >= 0 && idx < (int)m_build.errors.size() ? m_build.errors[idx] : "";
    const bool full = conFilled(*f);
    auto lost = m_build.lostEdges.find(f->id);
    for (int k = 0; k < (int)f->conRefs.size(); k++) {
        bool gone = false;
        if (lost != m_build.lostEdges.end() && f->conRefs[k].onPart())
            for (const EdgeRef& e : lost->second) gone = gone || (Vector3Distance(e.a, f->edges[k].a) < 1e-4f && Vector3Distance(e.n1, f->edges[k].n1) < 1e-4f);
        int did = panelPick(slotLabel(f->conKind, k), f->conRefs[k].kind != ConRef::None, m_conSlot == k, gone);
        if (did) m_conSlot = k;
        if (did == 2) {
            f->conRefs[k] = {};
            f->edges[k] = {};
            m_focusField = -1;
            m_dirty = true;
            rebuild();
            return false;
        }
    }
    if (full) {
        if (f->conKind == ConKind::OffsetPlane) {
            panelNumber(1, "Distance (mm)", f->distance);
            if (panelButton("Flip direction")) { f->distance = -f->distance; f->exprs.erase("distance"); m_dirty = true; rebuild(); }
        }
        if (f->conKind == ConKind::AnglePlane || f->conKind == ConKind::TangentPlane) panelNumber(1, "Angle (deg)", f->angle);
        if (const ConGeom* g = conGeom(f->id); g && g->twoWays)
            if (panelButton("The other way between them")) { f->holeFlip = !f->holeFlip; m_dirty = true; rebuild(); }
    }
    static const char* tips[kConKinds] = {
        "Sits this far from a face or another plane. Use it to sketch in the air, or to mirror and split the part there.",
        "Goes through the line. 0\xC2\xB0 is level, 90\xC2\xB0 stands up.",
        "Touches the round face along one line. The angle goes round it: 0\xC2\xB0 is the top, or the X side of an upright one.",
        "Halfway between two faces. When they lean against each other: through the middle of the angle.",
        "Goes through all three points.",
        "The middle line of a hole, a post or a rounded edge. Spin a sketch or a pattern round it.",
        "Goes from the first point through the second.",
        "Lies along the edge. A pattern can follow it, and a sketch can spin round it.",
        "Stays on that corner. Use it for a plane or an axis.",
        "The middle of a round edge. Use it for a plane or an axis."};
    panelText(full ? tips[(int)f->conKind] : conHint().c_str(), col::subtle);
    if (full && !error.empty()) panelText(error.c_str(), col::error);
    m_panelY += 8;
    if (panelButton("OK", cantFinish())) { finishFeature(true); return true; }
    if (panelButton("Cancel")) { finishFeature(false); return true; }
    return false;
}

std::string App::conSummary(const Feature& f) const {
    std::string t = con::toolName(f.conKind);
    if (f.conKind == ConKind::OffsetPlane) t += ", " + fmt(f.distance) + " mm";
    if (f.conKind == ConKind::AnglePlane || f.conKind == ConKind::TangentPlane) t += ", " + fmt(f.angle) + "\xC2\xB0";
    const ConGeom* g = conGeom(f.id);
    if (const Vector3 at = g ? toUser(g->plane.origin) : Vector3{}; g && g->type == ConGeom::Point)
        t += " at " + fmt(at.x) + ", " + fmt(at.y) + ", " + fmt(at.z);
    std::string used;
    for (const Feature& o : m_doc.features) {
        bool uses = o.conId == f.id || o.conId2 == f.id;
        for (const ConRef& r : o.conRefs) uses = uses || (r.kind == ConRef::Feature && r.id == f.id);
        if (uses) used += (used.empty() ? "" : ", ") + o.name;
    }
    return t + (used.empty() ? ". Nothing uses it yet." : ". Used by " + used + ".");
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------
void App::drawConGeom(const ConGeom& g, Color line, float fill, bool strong) const {
    const float px = pixelSize();
    if (g.type == ConGeom::Point) {
        // a cross in a ball, seen through everything
        Vector3 o = g.plane.origin;
        DrawSphereEx(o, px * (strong ? 5.0f : 4.0f), 8, 10, line);
        for (Vector3 d : {Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}})
            DrawLine3D(Vector3Subtract(o, Vector3Scale(d, px * 11)), Vector3Add(o, Vector3Scale(d, px * 11)), line);
        return;
    }
    if (g.type == ConGeom::Axis) {
        // long dash, short dash, as a centre line is drawn
        Vector3 a, b;
        conAxisEnds(g, a, b);
        float len = Vector3Distance(a, b), step = std::max(px * 26, len / 400), at = 0;
        for (bool dash = true; at < len; dash = !dash) {
            float to = std::min(len, at + step * (dash ? 0.62f : 0.12f));
            DrawCylinderEx(Vector3Lerp(a, b, at / len), Vector3Lerp(a, b, to / len), px * (strong ? 1.8f : 1.1f), px * (strong ? 1.8f : 1.1f), 5, line);
            at = to + step * 0.13f;
        }
        return;
    }
    Vector3 c[4];
    conPlaneRect(g, c);
    if (fill > 0) {
        DrawTriangle3D(c[0], c[1], c[2], Fade(line, fill));
        DrawTriangle3D(c[0], c[2], c[3], Fade(line, fill));
    }
    for (int k = 0; k < 4; k++) {
        if (strong) DrawCylinderEx(c[k], c[(k + 1) % 4], px * 1.2f, px * 1.2f, 4, line);
        else DrawLine3D(c[k], c[(k + 1) % 4], line);
    }
}

// What a selection looks like on the part: its triangles, lines and points.
App::ConMark App::conMark(const ConRef& ref, const EdgeRef& edge) {
    ConMark out;
    EdgeRef e = edge;
    if (ref.onPart())
        if (auto pose = m_edgeBuild.bodyPose.find(ref.body); pose != m_edgeBuild.bodyPose.end()) {
            const Matrix& m = pose->second;
            auto turn = [&](Vector3 v) { return Vector3Subtract(Vector3Transform(v, m), Vector3Transform({0, 0, 0}, m)); };
            e.a = Vector3Transform(e.a, m); e.b = Vector3Transform(e.b, m); e.n1 = turn(e.n1); e.n2 = turn(e.n2);
        }
    const ConBody none;
    const ConBody& b = ref.onPart() ? conBody(ref.body) : none;
    switch (ref.kind) {
    case ConRef::Face: case ConRef::Round: {
        // the triangle it was picked on
        int seed = -1;
        float best = 1e30f;
        for (size_t t = 0; t < b.tris.size(); t++) {
            Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b.tris[t][1], b.tris[t][0]), Vector3Subtract(b.tris[t][2], b.tris[t][0])));
            if (Vector3DotProduct(n, e.n1) < 0.999f || std::fabs(Vector3DotProduct(Vector3Subtract(b.tris[t][0], e.a), n)) > 2e-3f) continue;
            float d = Vector3Distance(Vector3Scale(Vector3Add(Vector3Add(b.tris[t][0], b.tris[t][1]), b.tris[t][2]), 1.0f / 3), e.a);
            if (d < best) { best = d; seed = (int)t; }
        }
        if (seed < 0) break;
        auto add = [&](size_t t) { for (Vector3 v : b.tris[t]) out.tris.push_back(v); };
        if (ref.kind == ConRef::Face) {
            std::vector<int> members;
            flatFaceLoops(m_edgeBuild, (int)b.first + seed, nullptr, &members);
            for (int t : members) add(t - b.first);
        } else if (con::Round r; con::roundAt(b.tris, b.next, seed, r)) {
            // all of the round face that hangs together
            std::vector<char> seenTri(b.tris.size(), 0);
            std::vector<int> todo = {seed};
            seenTri[seed] = 1;
            while (!todo.empty()) {
                int t = todo.back();
                todo.pop_back();
                add(t);
                for (int o : b.next[t]) {
                    if (o < 0 || seenTri[o]) continue;
                    seenTri[o] = 1;
                    Vector3 c = Vector3CrossProduct(Vector3Subtract(b.tris[o][1], b.tris[o][0]), Vector3Subtract(b.tris[o][2], b.tris[o][0]));
                    bool on = std::fabs(Vector3DotProduct(c, r.dir)) < 0.01f * Vector3Length(c) + 1e-6f;
                    for (Vector3 v : b.tris[o]) {
                        Vector3 d = Vector3Subtract(v, r.centre);
                        on = on && std::fabs(Vector3Length(Vector3Subtract(d, Vector3Scale(r.dir, Vector3DotProduct(d, r.dir)))) - r.radius) < 0.01f * r.radius + 0.01f;
                    }
                    if (on) todo.push_back(o);
                }
            }
        }
        break;
    }
    case ConRef::Edge: out.lines.push_back({e.a, e.b}); break;
    case ConRef::Corner: out.points.push_back(e.a); break;
    case ConRef::Circle: {
        for (size_t k = 0; k < m_edgeBuild.edges.size(); k++) {
            auto [p, q] = m_edgeBuild.edges[k];
            if (m_edgeBuild.edgeBody[k] != ref.body || !((Vector3Distance(p, e.a) < 2e-3f && Vector3Distance(q, e.b) < 2e-3f) || (Vector3Distance(p, e.b) < 2e-3f && Vector3Distance(q, e.a) < 2e-3f))) continue;
            for (const EdgeRef& o : edgePick((int)k)) out.lines.push_back({o.a, o.b});
            con::Circle c;
            if (con::circleOf(out.lines, m_edgeBuild.edges[k], c)) out.points.push_back(c.centre);
            break;
        }
        break;
    }
    case ConRef::SketchLine: case ConRef::SketchPoint:
        if (const Feature* s = m_doc.find(ref.id)) {
            Vector2 p, q;
            SketchRef r;
            r.shape = ref.shape; r.index = ref.index;
            r.kind = ref.kind == ConRef::SketchLine ? RefKind::Line : RefKind::Point;
            if (r.kind == RefKind::Line && refLine(*s, r, p, q)) out.lines.push_back({s->plane.to3D(p), s->plane.to3D(q)});
            if (r.kind == RefKind::Point && refPoint(*s, r, p)) out.points.push_back(s->plane.to3D(p));
        }
        break;
    case ConRef::Origin:
        if (ref.id >= 3 && ref.id <= 5) out.lines.push_back({Vector3Scale(userAxis(ref.id - 3), -50), Vector3Scale(userAxis(ref.id - 3), 50)});
        if (ref.id == 6) out.points.push_back({0, 0, 0});
        break;
    default: break;
    }
    return out;
}

void App::drawConstruct3D() {
    if (m_renderWs || m_stressOpen) return;
    const Feature* active = m_mode == Mode::Sketch ? currentSketch() : nullptr;
    const bool editing = editingConstruct();
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    // planes go in front of and through the part, and don't hide anything behind them
    rlDisableDepthMask();
    auto look = [&](const Feature& f, bool onTop) {
        const ConGeom& g = *conGeom(f.id);
        if ((g.type != ConGeom::Plane) != onTop) return;
        const bool mine = f.id == m_featureId && editing, picked = f.id == m_selectedFeature && m_mode == Mode::Model;
        bool chosen = false;  // the open dialog uses it
        if (const Feature* e = m_mode == Mode::EditFeature ? m_doc.find(m_featureId) : nullptr) {
            chosen = e->conId == f.id || (e->conId2 == f.id && e->count2 > 1);
            for (const ConRef& r : e->conRefs) chosen = chosen || (r.kind == ConRef::Feature && r.id == f.id);
        }
        const bool hot = f.id == m_hoverCon || f.id == m_browserCon || f.id == m_stripHover || (editing && m_conHover.ref.kind == ConRef::Feature && m_conHover.ref.id == f.id);
        Color c = hot ? col::highlight : picked || chosen ? kConPicked : kConColor;
        drawConGeom(g, c, hot || picked || chosen || mine ? 0.32f : 0.16f, hot || picked || chosen || mine);
    };
    for (int top = 0; top < 2; top++) {
        if (top) { rlDrawRenderBatchActive(); rlDisableDepthTest(); }
        for (const Feature& f : m_doc.features)
            if (conShown(f) && !(active && active->conId == f.id)) look(f, top == 1);
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
    rlEnableDepthMask();
    if (!editing) { rlEnableBackfaceCulling(); return; }

    const Feature* f = m_doc.find(m_featureId);
    const int fits = con::slotFits(f->conKind, m_conSlot);
    const float px = pixelSize();
    if ((fits & con::FitPlane) && !conFilled(*f)) {
        m_hoverPlane = m_conHover.ref.kind == ConRef::Origin ? m_conHover.ref.id : -1;
        rlDrawRenderBatchActive();
        rlDisableDepthMask();  // (the marks behind them must show)
        drawOriginPlanes();
        rlDrawRenderBatchActive();
        rlEnableDepthMask();
        rlDisableBackfaceCulling();
    }
    if (m_conMarksOf != m_buildCount) {  // the selections only change with the design
        m_conMarksOf = m_buildCount;
        m_conMarks.clear();
        for (size_t k = 0; k < f->conRefs.size() && k < f->edges.size(); k++) m_conMarks.push_back(conMark(f->conRefs[k], f->edges[k]));
    }
    auto draw = [&](const ConMark& m, Color c, float w) {
        for (size_t t = 0; t + 2 < m.tris.size(); t += 3) {
            Vector3 n = Vector3Scale(Vector3Normalize(Vector3CrossProduct(Vector3Subtract(m.tris[t + 1], m.tris[t]), Vector3Subtract(m.tris[t + 2], m.tris[t]))), px * 0.5f);
            DrawTriangle3D(Vector3Add(m.tris[t], n), Vector3Add(m.tris[t + 1], n), Vector3Add(m.tris[t + 2], n), Fade(c, 0.4f));
        }
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        for (auto [a, b] : m.lines) DrawCylinderEx(a, b, px * w, px * w, 6, c);
        for (Vector3 p : m.points) DrawSphereEx(p, px * (w + 3), 8, 10, c);
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
    };
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    if (fits & con::FitLine) {
        static const Color colors[3] = {{220, 90, 80, 255}, {90, 180, 100, 255}, {80, 130, 230, 255}};
        for (int k = 0; k < 3; k++) DrawLine3D(Vector3Scale(userAxis(k), -50), Vector3Scale(userAxis(k), 50), colors[k]);
    }
    if (fits & con::FitPoint) {
        DrawSphereEx({0, 0, 0}, px * 3, 6, 8, kConColor);
        for (const Feature& s : m_doc.features) {
            if (s.id == f->id) break;
            if (s.type != FeatureType::Sketch || s.hidden || s.suppressed) continue;
            for (const Shape& sh : s.shapes)
                for (Vector2 p : shapeKeyPoints(sh)) DrawSphereEx(s.plane.to3D(p), px * 2.2f, 5, 6, kConColor);
        }
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
    for (const ConMark& m : m_conMarks) draw(m, kConPicked, 2.0f);
    if (m_conHover.ref.kind != ConRef::None) {
        if (!(m_conHover.ref == m_conHoverMarkOf.ref) || m_conHover.edge.a.x != m_conHoverMarkOf.edge.a.x || m_conHover.edge.a.y != m_conHoverMarkOf.edge.a.y ||
            m_conHover.edge.a.z != m_conHoverMarkOf.edge.a.z || Vector3Distance(m_conHover.edge.n1, m_conHoverMarkOf.edge.n1) > 0 || m_conHoverMarkBuild != m_buildCount) {
            m_conHoverMark = conMark(m_conHover.ref, m_conHover.edge);
            m_conHoverMarkOf = m_conHover;
            m_conHoverMarkBuild = m_buildCount;
        }
        draw(m_conHoverMark, col::highlight, 2.5f);
    }
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
}
