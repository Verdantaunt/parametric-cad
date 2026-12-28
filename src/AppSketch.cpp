// Working in a sketch the way Fusion does: what the mouse snaps to and lines up with while drawing, dragging points,
// lines and circle edges with the rules kept, and the marks for all of it. The maths is in SketchSnap.cpp and
// SketchSolver.cpp; the rules and dimensions themselves are in AppRules.cpp.

#include "App.h"
#include "SketchFollow.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {
const Color kMark = {255, 205, 60, 255};  // what the next point snaps to

bool ctrlDown() { return IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL); }
bool altDown() { return IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT); }

void dashed(Vector2 a, Vector2 b, float w, Color c) {
    float len = Vector2Distance(a, b);
    if (len < 1 || len > 20000) return;
    for (float t = 0; t < len; t += 8) DrawLineEx(Vector2Lerp(a, b, t / len), Vector2Lerp(a, b, std::min(len, t + 4) / len), w, c);
}
}  // namespace

float App::gridStep() const {
    if (!m_snapGrid) return 0;
    return pixelSize() > 0.5f ? 5.0f : pixelSize() < 0.04f ? 0.5f : 1.0f;
}

bool App::sketchDraws() const {  // tools that put down points
    switch (m_tool) {
    case SketchTool::Select: case SketchTool::Project: case SketchTool::Fillet: case SketchTool::Mirror:
    case SketchTool::Dimension: case SketchTool::Trim: case SketchTool::Extend: case SketchTool::Honeycomb: case SketchTool::Rule: case SketchTool::Intersect:
    case SketchTool::TanCircle: case SketchTool::Break: case SketchTool::Offset: return false;
    case SketchTool::Pattern: return m_spCircular != 0;  // (its centre)
    default: return true;
    }
}

SnapOptions App::snapOptions(const Feature& sk, Vector2 raw, float tol) const {
    SnapOptions o;
    o.skip = [this](const Shape& s) { return (s.construction && !m_showConstruction) || (m_dragging && m_dragSkip.count(s.id)); };
    // corners of the part that lie on this sketch's plane (handy on faces)
    for (Vector3 v : m_build.vertices)
        if (std::fabs(Vector3DotProduct(Vector3Subtract(v, sk.plane.origin), sk.plane.n)) < 0.01f)
            if (Vector2 q = sk.plane.to2D(v); Vector2Distance(q, raw) < tol) o.corners.push_back(q);
    return o;
}

const std::vector<PartEdge>& App::sketchEdges(const Feature& sk) const {
    size_t key = (size_t)m_buildCount * 1000003 + (size_t)sk.id * 131 + 1;
    for (int b : m_hiddenBodies) key = key * 31 + (size_t)b;
    if (key == m_partEdgesKey || (m_dragging && m_partEdgesKey)) return m_partEdges;
    m_partEdgesKey = key;
    // Only what is there before the sketch: it can't hang on something that is made from it.
    bool later = false;
    for (size_t i = m_doc.indexOf(sk.id) + 1; i < m_doc.features.size(); i++) later = later || !m_doc.features[i].suppressed;
    const BuildResult before = later ? buildModelBefore(m_doc, sk.id, m_buildMemory.get()) : BuildResult{};
    const BuildResult& part = later ? before : m_build;
    m_partEdges = edgesIn(part, sk.plane, m_hiddenBodies);
    m_half = halfModel(part, sk.plane, m_hiddenBodies);
    m_cutEdges = sectionEdges(m_half, sk.plane);
    addSection(m_partEdges, m_cutEdges);
    return m_partEdges;
}

// The outline of the edge of the part under the Project or Intersect tool
void App::showEdge(const Feature& sk, const PartEdge& p) {
    m_projLoops = {{p.ref.a, p.ref.b}};
    if (!p.arc && !p.round) return;
    m_projLoops[0].clear();
    const Vector2 c = sk.plane.to2D(p.centre);
    if (p.arc) {
        const Vector2 f = Vector2Subtract(sk.plane.to2D(p.from), c);
        const float turn = p.turn * (Vector3DotProduct(p.n, sk.plane.n) < 0 ? -1.0f : 1.0f);
        for (int k = -31; k <= 32; k++) m_projLoops[0].push_back(sk.plane.to3D(Vector2Add(c, Vector2Rotate(f, turn * std::abs(k) / 32))));  // there and back: a loop is closed
    } else {
        for (int k = 0; k < 64; k++) m_projLoops[0].push_back(sk.plane.to3D({c.x + p.radius * std::cos(k * PI / 32), c.y + p.radius * std::sin(k * PI / 32)}));
    }
}

// Project: the lines of the other sketches that can be seen. Right on a line that one line, inside a closed shape all of it.
bool App::otherSketchHover(const Ray& ray) {
    const auto was = m_projLine;
    m_projLine = {};
    const Feature* into = currentSketch();
    if (!into) return false;
    const Camera cam = m_orbit.camera();
    const Vector2 mouse = GetMousePosition();
    const TriangleHit part = hitPart(m_build, ray, seenOnly());
    const float room = pixelSize() * 4;  // a line on a face isn't behind it
    float best = 8, nearest = 1e30f;
    std::vector<std::vector<Vector3>> loops;
    for (const Feature& f : m_doc.features) {
        if (f.id == into->id) break;  // the ones after it are made later
        if (f.type != FeatureType::Sketch || f.hidden || f.suppressed) continue;
        Vector2 on{};
        float far = 1e30f;
        const float down = Vector3DotProduct(ray.direction, f.plane.n);
        if (std::fabs(down) > 1e-3f) {
            const float t = Vector3DotProduct(Vector3Subtract(f.plane.origin, ray.position), f.plane.n) / down;
            if (t > 0) { far = t; on = f.plane.to2D(Vector3Add(ray.position, Vector3Scale(ray.direction, t))); }
        }
        auto tryLine = [&](const Shape& s, int line, const Polygon2& pts, bool closed) {
            for (size_t i = 0; i + (closed ? 0 : 1) < pts.size(); i++) {
                const Vector3 a = f.plane.to3D(pts[i]), b = f.plane.to3D(pts[(i + 1) % pts.size()]);
                const Vector2 p = ui::toScreen(a, cam), d = Vector2Subtract(ui::toScreen(b, cam), p);
                const float t = Clamp(Vector2DotProduct(Vector2Subtract(mouse, p), d) / std::max(Vector2DotProduct(d, d), 1e-6f), 0, 1);
                const float away = Vector2Distance(mouse, Vector2Add(p, Vector2Scale(d, t)));
                if (away >= best) continue;
                if (part && Vector3Distance(ray.position, Vector3Lerp(a, b, t)) > part.distance + room) continue;  // behind the part
                best = away;
                m_projLine = {f.id, s.id, line};
                loops.assign(1, {});
                for (Vector2 q : pts) loops[0].push_back(f.plane.to3D(q));
                if (!closed) for (size_t k = pts.size(); k-- > 0;) loops[0].push_back(f.plane.to3D(pts[k]));  // there and back: a loop is closed
            }
        };
        for (const Shape& s : f.shapes) {
            if (s.construction && !m_showConstruction) continue;
            const std::vector<SketchSide> sides = sketchSides(s);
            for (size_t k = 0; k < sides.size(); k++) {
                const SketchSide& e = sides[k];
                if (e.round) { tryLine(s, (int)k, shapeOutline(s), true); continue; }
                Polygon2 pts = {e.a};
                if (e.arc) for (Vector2 p : arcPoints(e.a, e.b, e.bulge)) pts.push_back(p);
                else pts.push_back(e.b);
                tryLine(s, (int)k, pts, false);
            }
            if (sides.empty()) for (const Polygon2& l : shapeLoops(s, f.shapes)) tryLine(s, -1, l, shapeClosed(s));
        }
        if (best < 8 || far > nearest || far > part.distance + room) continue;
        if (const int id = pickShape(f, on, true); id >= 0)
            for (const Shape& s : f.shapes) {
                if (s.id != id) continue;
                nearest = far;
                m_projLine = {f.id, id, -1};
                loops.clear();
                for (const Polygon2& l : shapeLoops(s, f.shapes)) {
                    loops.push_back({});
                    for (Vector2 q : l) loops.back().push_back(f.plane.to3D(q));
                }
            }
    }
    if (m_projLine.sketch < 0) {
        if (was.sketch >= 0) { m_projLoops.clear(); m_projTri = m_projEdge = -1; }
        return false;
    }
    m_projTri = m_projEdge = -1;
    m_projLoops = std::move(loops);
    return true;
}

void App::projectLine() {
    const Feature* from = m_doc.find(m_projLine.sketch);
    Feature* sk = currentSketch();
    if (!from || !sk) return;
    const std::string name = from->name;
    const bool all = m_projLine.line < 0;  // (building forgets what is under the mouse)
    for (const Shape& o : sk->shapes)
        if (o.link.size() == 1 && o.link[0].sketch == from->id && o.link[0].shape == m_projLine.shape && o.link[0].line == m_projLine.line && !o.borrowed) {
            message(all ? "That shape is in the sketch already" : "That line is in the sketch already");
            return;
        }
    Shape s;
    std::string why;
    if (!takeFromSketch(*from, m_projLine.shape, m_projLine.line, *sk, s, why)) { message(why); return; }
    beginChange();
    sk = currentSketch();
    s.id = sk->nextShapeId++;
    s.construction = m_newConstruction;
    sk->shapes.push_back(s);
    m_dirty = true;
    rebuild();
    message((all ? "The shape is in the sketch now, and follows " : "The line is in the sketch now, and follows ") + name);
}

// Intersect: the whole outline of the part where the sketch plane cuts it, or one edge of that when the mouse is right on it.
void App::sectionHover() {
    const Feature* sk = currentSketch();
    int tri = -1, edge = -1;
    if (sk && m_mouseOnPlane) {
        sketchEdges(*sk);
        const Vector3 at = sk->plane.to3D(m_mouseRaw2D);
        const Ray up = {Vector3Add(at, sk->plane.n), Vector3Negate(sk->plane.n)};
        const TriangleHit hit = hitPart(m_half, up);  // the cut face is the top of what is left
        if (hit && std::fabs(hit.distance - 1) < 0.02f && Vector3DotProduct(m_half.tris[hit.tri].normal, sk->plane.n) > 0.9999f) tri = hit.tri;
        const Feature all = withPart(*sk, m_mouseRaw2D);
        SketchEntity e;
        Vector2 on;
        auto other = [&](const Shape& s) { return s.id < kPartShape || !m_partEdges[s.id - kPartShape].section; };
        if (nearestPart(all, sketchEntities(all), m_mouseRaw2D, pixelSize() * (tri >= 0 ? 4 : 8), e, on, other)) edge = e.ref.shape - kPartShape;
    }
    if (edge == m_projEdge && tri == m_projTri) return;
    m_projEdge = edge;
    m_projTri = tri;
    if (edge >= 0) showEdge(*sk, m_partEdges[edge]);
    else m_projLoops = tri >= 0 ? flatFaceLoops(m_half, tri) : std::vector<std::vector<Vector3>>{};
}

// Where the plane cuts through the part: thin lines to draw against.
void App::drawSection(const Feature& sk) const {
    sketchEdges(sk);
    const Color c = Fade(col::accent, m_tool == SketchTool::Intersect ? 0.9f : 0.5f);
    for (const PartEdge& p : m_cutEdges) {
        if (!p.arc && !p.round) { DrawLine3D(p.ref.a, p.ref.b, c); continue; }
        const Vector2 m = sk.plane.to2D(p.centre);
        const Vector2 f = p.arc ? Vector2Subtract(sk.plane.to2D(p.from), m) : Vector2{p.radius, 0};
        const float turn = !p.arc ? 2 * PI : p.turn * (Vector3DotProduct(p.n, sk.plane.n) < 0 ? -1.0f : 1.0f);
        for (int k = 0; k < 48; k++)
            DrawLine3D(sk.plane.to3D(Vector2Add(m, Vector2Rotate(f, turn * k / 48))), sk.plane.to3D(Vector2Add(m, Vector2Rotate(f, turn * (k + 1) / 48))), c);
    }
}

Feature App::withPart(const Feature& sk, Vector2 at) const {
    Feature out = sk;
    const std::vector<PartEdge>& edges = sketchEdges(sk);
    std::vector<std::pair<float, Shape>> near;
    for (size_t k = 0; k < edges.size(); k++) {
        Shape s;
        if (!tiedShape(edges[k], sk.plane, s)) continue;
        auto same = [](Vector2 a, Vector2 b) { return Vector2Distance(a, b) < 1e-3f; };
        bool there = false;  // already in the sketch, by itself or as a side of an outline
        for (const Shape& o : sk.shapes) {
            if (o.link.empty() || there) continue;
            if (s.type == ShapeType::Circle) there = o.type == s.type && same(o.pos, s.pos) && std::fabs(o.diameter - s.diameter) < 1e-3f;
            else for (int i = 0; o.type == s.type && i < segmentCount(o); i++) {
                Vector2 a = o.pts[i], b = o.pts[(i + 1) % o.pts.size()];
                const float bend = i < (int)o.bulges.size() ? std::fabs(o.bulges[i]) : 0, mine = s.bulges.empty() ? 0 : std::fabs(s.bulges[0]);
                if (std::fabs(bend - mine) > 1e-3f) continue;
                there = there || (same(a, s.pts[0]) && same(b, s.pts[1])) || (same(a, s.pts[1]) && same(b, s.pts[0]));
            }
        }
        if (there) continue;
        float d;
        if (s.type == ShapeType::Circle) d = std::min(Vector2Distance(at, s.pos), std::fabs(Vector2Distance(at, s.pos) - s.diameter / 2));
        else if (edges[k].arc) {
            const Vector2 c = sk.plane.to2D(edges[k].centre);
            d = std::min({std::fabs(Vector2Distance(at, c) - edges[k].radius), Vector2Distance(at, c), Vector2Distance(at, s.pts[0]), Vector2Distance(at, s.pts[1])});
        } else {
            Vector2 ab = Vector2Subtract(s.pts[1], s.pts[0]);
            d = Vector2Distance(at, Vector2Add(s.pts[0], Vector2Scale(ab, Clamp(Vector2DotProduct(Vector2Subtract(at, s.pts[0]), ab) / Vector2DotProduct(ab, ab), 0, 1))));
        }
        s.id = kPartShape + (int)k;
        s.construction = false;  // (hiding the construction lines doesn't hide the part)
        near.push_back({d, s});
    }
    const size_t most = std::min<size_t>(near.size(), 40);
    std::partial_sort(near.begin(), near.begin() + most, near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t k = 0; k < most; k++) out.shapes.push_back(near[k].second);
    return out;
}

void App::tie(Feature& sk, SketchRef& ref) const {
    if (ref.kind == RefKind::Origin || ref.kind == RefKind::AxisX || ref.kind == RefKind::AxisY) return;
    const int k = ref.shape - kPartShape;
    if (k < 0 || k >= (int)m_partEdges.size()) return;
    Shape s;
    if (!tiedShape(m_partEdges[k], sk.plane, s)) return;
    const EdgeRef& want = m_partEdges[k].ref;
    for (const Shape& o : sk.shapes)  // two points on the same edge
        if (o.link.size() == 1 && Vector3Distance(o.link[0].a, want.a) < 1e-4f && Vector3Distance(o.link[0].b, want.b) < 1e-4f) { ref.shape = o.id; return; }
    s.id = ref.shape = sk.nextShapeId++;
    s.borrowed = true;
    sk.shapes.push_back(s);
}

void App::tie(Feature& sk, SnapHit& hit) const {
    if (hit.hasRef) tie(sk, hit.ref);
    if (hit.hasRef2) tie(sk, hit.ref2);
}

// Where the next point goes, and what it is tied to there. Alt or Ctrl: nothing, just where the mouse is.
void App::updateAim(const Feature& drawn, Vector2 raw) {
    const Feature sk = sketchDraws() ? withPart(drawn, raw) : Feature{};
    const float tol = pixelSize() * 10, step = gridStep();
    m_aim = LineAim{};
    m_aim.to = raw;
    if (!sketchDraws()) {
        if (step > 0) m_aim.to = {std::round(raw.x / step) * step, std::round(raw.y / step) * step};
    } else if (!altDown() && !ctrlDown()) {
        SnapOptions o = snapOptions(sk, raw, tol);
        if (m_tool == SketchTool::Line && !m_linePts.empty()) {
            // lines pointed at while drawing: the new one can be parallel or square to them
            SketchEntity e;
            Vector2 on;
            if (nearestPart(sk, sketchEntities(sk), raw, tol * 0.6f, e, on, o.skip) && e.ref.kind == RefKind::Line) {
                m_aimNear.erase(std::remove(m_aimNear.begin(), m_aimNear.end(), e.ref), m_aimNear.end());
                m_aimNear.insert(m_aimNear.begin(), e.ref);
                if (m_aimNear.size() > 2) m_aimNear.pop_back();
            }
            m_aim = aimLine(sk, m_linePts, m_lineBulges, raw, tol, step, m_aimNear, o);
        } else if (aimsLikeLine()) {
            m_aim = aimLine(sk, {m_start}, {}, raw, tol, step, {}, o);
        } else {
            o.corners.insert(o.corners.end(), m_linePts.begin(), m_linePts.end());  // back to the start closes an arc chain or spline
            o.corners.insert(o.corners.end(), m_c3Pts.begin(), m_c3Pts.end());
            m_aim = aimPoint(sk, raw, tol, step, o);
        }
    }
    m_mouse2D = m_aim.to;
    m_snapped = m_aim.hit.kind != SnapHit::None;
    followArc();
}

// A point was put down where the mouse snapped to: remember what it sat on.
void App::keepHit() {
    if (m_aim.hit.kind != SnapHit::None) m_snapHits.push_back(m_aim.hit);
}

void App::clearAids() {
    m_snapHits.clear();
    m_newRules.clear();
    m_aimNear.clear();
    m_arcHold = false;
}

// A finished shape goes into the sketch, tied to what it was drawn on.
int App::addDrawn(Shape s) {
    beginChange();
    Feature* sk = currentSketch();
    s.id = sk->nextShapeId++;
    if (m_newConstruction) s.construction = true;
    for (SnapHit& h : m_snapHits) tie(*sk, h);
    for (SketchRule& r : m_newRules)
        for (SketchRef& f : r.refs) tie(*sk, f);
    sk->shapes.push_back(s);
    joinShape(*sk, s.id, m_snapHits, m_newRules);
    clearAids();
    rebuild();
    return s.id;
}

void App::undoChainPoint() {
    if (m_linePts.empty()) return;
    m_linePts.pop_back();
    if (!m_lineBulges.empty()) m_lineBulges.pop_back();
    int segs = std::max(0, (int)m_linePts.size() - 1);
    m_newRules.erase(std::remove_if(m_newRules.begin(), m_newRules.end(), [&](const SketchRule& r) {
        for (const SketchRef& f : r.refs)
            if (f.shape == kNewShape && f.index >= segs) return true;
        return false;
    }), m_newRules.end());
    m_arcPending = false;
    m_fields[0].clear();
    m_fields[1].clear();
    m_activeField = 0;
    if (m_linePts.empty()) clearAids();
}

// Line tool: press on the last point and pull away = an arc that carries on from the line. Just a click there = done.
void App::updateArcHold() {
    if (!m_arcHold) return;
    if (m_mode != Mode::Sketch || m_linePts.empty()) { m_arcHold = false; return; }
    bool away = Vector2Distance(GetMousePosition(), m_arcHoldFrom) > 8;
    if (away && m_tool == SketchTool::Line && m_linePts.size() >= 2) m_tool = SketchTool::Arc;
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
    m_arcHold = false;
    if (m_tool == SketchTool::Arc) {
        if (away) sketchCommit(false);
        m_tool = SketchTool::Line;
    } else if (!away) {
        sketchCancel();  // keeps the lines drawn so far
    }
}

// ---------------------------------------------------------------------------
// Picking and dragging
// ---------------------------------------------------------------------------
SketchPart App::pickSketchPart(const Feature& sk) const {
    SketchPart out;
    if (!m_mouseOnPlane) return out;
    const Camera cam = m_orbit.camera();
    Vector2 mouse = GetMousePosition();
    float best = 9;
    bool held = false;
    for (const Shape& s : sk.shapes) {
        const bool on = !s.link.empty();  // it lies on the part: something drawn in the same place wins over it
        if ((s.construction && !m_showConstruction) || s.type == ShapeType::Text || s.type == ShapeType::Offset) continue;
        std::vector<Vector2> k = shapeKeyPoints(s);
        for (size_t i = 0; i < k.size(); i++) {
            float d = Vector2Distance(ui::toScreen(sk.plane.to3D(k[i]), cam), mouse);
            if (out.shape < 0 ? d < best : d < best + (on == held ? 0 : on ? -0.2f : 0.2f)) { best = d; held = on; out = {s.id, SketchPart::Point, {s.id, RefKind::Point, (int)i}}; }
        }
    }
    if (out.shape >= 0) return out;
    SketchEntity e;
    Vector2 on;
    auto skip = [this](const Shape& s) { return s.construction && !m_showConstruction; };
    float reach = pixelSize() * 6;
    const bool line = nearestPart(sk, sketchEntities(sk), m_mouseRaw2D, reach, e, on, skip);
    if (line) reach = Vector2Distance(on, m_mouseRaw2D);
    int offset = -1;  // an offset has no lines of its own, but it is picked by its line all the same
    for (const Shape& s : sk.shapes) {
        if (s.type != ShapeType::Offset || skip(s)) continue;
        for (const Polygon2& l : shapeLoops(s, sk.shapes))
            for (size_t i = 0; i < l.size(); i++) {
                const Vector2 a = l[i], ab = Vector2Subtract(l[(i + 1) % l.size()], a);
                const float t = Clamp(Vector2DotProduct(Vector2Subtract(m_mouseRaw2D, a), ab) / std::max(Vector2DotProduct(ab, ab), 1e-9f), 0, 1);
                const float d = Vector2Distance(m_mouseRaw2D, Vector2Add(a, Vector2Scale(ab, t)));
                if (d < reach) { reach = d; offset = s.id; }
            }
    }
    if (offset >= 0) return {offset, SketchPart::Whole, {}};
    if (line) return {e.ref.shape, SketchPart::Edge, e.ref};
    if (int id = pickShape(sk, m_mouseRaw2D); id >= 0) {
        for (const Shape& s : sk.shapes)
            if (s.id == id && !skip(s)) return {id, SketchPart::Whole, {}};
    }
    return out;
}

void App::beginSketchDrag(const Feature& sk, const SketchPart& part) {
    for (const Shape& s : sk.shapes)
        if (s.id == part.shape && !s.link.empty()) return;  // it lies on the part and moves with that
    m_dragPart = m_pressPart = part;
    if (m_selShapes.count(part.shape)) m_dragPart.what = SketchPart::Whole;  // one of a group: all of it moves
    m_dragging = true;
    m_dragMoved = false;
    m_dragWas = sk.shapes;
    m_dragFrom = m_dragLast = m_mouseRaw2D;
    m_dragMouse = GetMousePosition();
    m_dragSkip = m_selShapes;
    m_dragSkip.insert(part.shape);
    m_dragHit = SnapHit{};
    // whatever touches the point that is dragged comes along, so it is nothing to snap to
    if (part.what == SketchPart::Point)
        for (const Shape& s : sk.shapes) {
            if (s.id != part.shape) continue;
            std::vector<Vector2> k = shapeKeyPoints(s);
            for (const Shape& o : sk.shapes)
                for (Vector2 q : shapeKeyPoints(o))
                    if (part.ref.index < (int)k.size() && Vector2Distance(q, k[part.ref.index]) < 1e-3f) m_dragSkip.insert(o.id);
        }
}

void App::updateSketchDrag() {
    if (!m_dragging) return;
    Feature* sk = currentSketch();
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) || m_mode != Mode::Sketch || !sk) { endSketchDrag(); return; }
    if (!m_mouseOnPlane || (!m_dragMoved && Vector2Distance(GetMousePosition(), m_dragMouse) < 4)) return;
    const Shape* was = nullptr;
    for (const Shape& s : m_dragWas)
        if (s.id == m_dragPart.shape) was = &s;
    if (!was) { m_dragging = false; return; }
    std::vector<Vector2> key = shapeKeyPoints(*was);
    const float step = altDown() ? 0 : gridStep();
    auto tidy = [&](Vector2 v) { return step > 0 ? Vector2{std::round(v.x / step) * step, std::round(v.y / step) * step} : v; };

    // a point: onto what it is near, or in line with it. A line or a whole shape: by whole steps.
    Vector2 to = m_mouseRaw2D, d;
    int kind = m_dragPart.what, index = m_dragPart.ref.index;
    m_dragHit = SnapHit{};
    m_aim = LineAim{};
    if (kind == SketchPart::Point && index < (int)key.size()) {
        if (!altDown()) {
            float tol = pixelSize() * 10;
            m_aim = aimPoint(withPart(*sk, m_mouseRaw2D), m_mouseRaw2D, tol, step, snapOptions(*sk, m_mouseRaw2D, tol));
            to = m_aim.to;
            m_dragHit = m_aim.hit;
        }
        d = Vector2Subtract(to, key[index]);
    } else {
        d = tidy(Vector2Subtract(m_mouseRaw2D, m_dragFrom));
        to = kind == SketchPart::Edge && was->type == ShapeType::Circle ? to : Vector2Add(m_dragFrom, d);
    }
    if (kind == SketchPart::Edge && m_dragPart.ref.kind == RefKind::Circle && was->type == ShapeType::Circle && step > 0) {
        // the edge of a circle: whole steps in diameter
        float r = std::max(step / 2, std::round(2 * Vector2Distance(to, was->pos) / step) * step / 2);
        Vector2 way = Vector2Subtract(to, was->pos);
        to = Vector2Add(was->pos, Vector2Scale(Vector2Length(way) > 1e-6f ? Vector2Normalize(way) : Vector2{1, 0}, r));
    }
    if (Vector2Distance(to, m_dragLast) < 1e-5f) return;
    m_dragLast = to;

    // what is pulled where
    std::vector<SketchPull> pulls;
    std::set<int> moving{m_dragPart.shape};
    if (kind == SketchPart::Whole) moving.insert(m_selShapes.begin(), m_selShapes.end());
    std::vector<std::pair<Vector2, Vector2>> moved;  // old and new place of every pulled point
    auto pull = [&](int shape, int i, Vector2 from, Vector2 by) {
        pulls.push_back({{shape, RefKind::Point, i}, Vector2Add(from, by)});
        moved.push_back({from, Vector2Add(from, by)});
    };
    auto stay = [&](int i) { if (i >= 0 && i < (int)key.size()) pulls.push_back({{was->id, RefKind::Point, i}, key[i], true}); };
    const int n = (int)key.size();
    bool rectMiddle = was->type == ShapeType::Rect && index == 4 && kind == SketchPart::Point;
    if (kind == SketchPart::Whole || rectMiddle || (kind == SketchPart::Point && was->type == ShapeType::Gear)) {
        kind = SketchPart::Whole;
        for (const Shape& s : m_dragWas) {
            if (!moving.count(s.id)) continue;
            std::vector<Vector2> k = shapeKeyPoints(s);
            int count = s.type == ShapeType::Polyline ? (int)k.size() : s.type == ShapeType::Rect ? 3 : s.type == ShapeType::Slot ? 2 : 1;
            for (int i = 0; i < count && i < (int)k.size(); i++) {
                int j = s.type == ShapeType::Polygon ? (int)k.size() - 1 : i;  // (the centre comes last)
                pull(s.id, j, k[j], d);
            }
        }
    } else if (kind == SketchPart::Point) {
        pull(was->id, index, key[index], d);
        if (was->type == ShapeType::Rect) stay((index + 2) % 4);
        if (was->type == ShapeType::Polygon && index != n - 1) stay(n - 1);
        if (was->type == ShapeType::Ellipse && index != 0) stay(0);
        if (was->type == ShapeType::Slot) stay(1 - index);
    } else if (m_dragPart.ref.kind == RefKind::Line) {
        int a = index, b = was->type == ShapeType::Rect ? (index + 1) % 4 : was->type == ShapeType::Polygon ? (index + 1) % (n - 1) : (index + 1) % n;
        if (was->type != ShapeType::Polyline) {  // a side: only straight out or in
            Vector2 u = Vector2Normalize(Vector2Subtract(key[b], key[a]));
            d = Vector2Subtract(d, Vector2Scale(u, Vector2DotProduct(d, u)));
        }
        pull(was->id, a, key[a], d);
        pull(was->id, b, key[b], d);
        if (was->type == ShapeType::Rect) { stay((index + 2) % 4); stay((index + 3) % 4); }
        if (was->type == ShapeType::Polygon) stay(n - 1);
    } else {  // the edge of a circle or an arc comes to the mouse
        pulls.push_back({m_dragPart.ref, to});
        if (was->type == ShapeType::Polyline) { stay(index); stay((index + 1) % n); }
        else if (was->type == ShapeType::Slot) { stay(0); stay(1); }
        else stay(n - 1);
    }
    // ends of other lines sitting on a pulled point come along, also when no rule says so
    if (moved.size() < 200)
        for (const Shape& o : m_dragWas) {
            if (moving.count(o.id) || o.type != ShapeType::Polyline || o.pts.size() > 200) continue;
            for (size_t i = 0; i < o.pts.size(); i++)
                for (const auto& [from, there] : moved)
                    if (Vector2Distance(o.pts[i], from) < 1e-3f) { pulls.push_back({{o.id, RefKind::Point, (int)i}, there}); break; }
        }

    Feature test = *sk;
    bool ruled = false;
    std::set<int> pulled;
    for (const SketchPull& p : pulls) pulled.insert(p.ref.shape);
    for (const SketchRule& r : test.rules)
        for (const SketchRef& f : r.refs) ruled = ruled || (!r.driven && f.shape > 0 && pulled.count(f.shape));
    bool simple = pulls.size() > 120;  // far too many points to weigh against each other: just move them
    for (Shape& s : test.shapes) {
        if (!pulled.count(s.id)) continue;
        ruled = ruled || !s.cons.empty();
        // dragging wins over a formula for where a point is
        if (kind == SketchPart::Whole) translateShape(s, {0, 0});
        else if (s.type == ShapeType::Polyline)
            for (const SketchPull& p : pulls)
                if (p.ref.shape == s.id && p.ref.kind == RefKind::Point && !p.weak) {
                    s.exprs.erase("p" + std::to_string(p.ref.index) + "x");
                    s.exprs.erase("p" + std::to_string(p.ref.index) + "y");
                }
    }
    if (kind == SketchPart::Whole && (!ruled || simple)) {
        for (Shape& s : test.shapes)
            for (const Shape& o : m_dragWas)
                if (o.id == s.id && moving.count(s.id) && s.link.empty()) {
                    std::map<std::string, std::string> exprs = s.exprs;
                    s = o;
                    s.exprs = exprs;
                    translateShape(s, d);
                }
        for (const SketchPull& p : pulls)
            for (Shape& s : test.shapes)
                if (s.id == p.ref.shape && !moving.count(s.id) && s.link.empty() && p.ref.index < (int)s.pts.size()) s.pts[p.ref.index] = p.to;
    } else {
        if (!solveSketchRules(test, pulls)) return;  // it can't go there: it stays at the last place it could
        if (!ruled)
            for (Shape& s : test.shapes) {  // nothing but the mouse decided: leave no 39.99999
                if (!pulled.count(s.id)) continue;
                auto neat = [](float& v) { v = std::round(v * 1000) / 1000; };
                for (float* v : {&s.pos.x, &s.pos.y, &s.pos2.x, &s.pos2.y, &s.w, &s.h, &s.diameter}) neat(*v);
                for (Vector2& q : s.pts) { neat(q.x); neat(q.y); }
            }
    }
    for (const Shape& s : test.shapes)  // not down to nothing
        if (pulled.count(s.id) && ((s.type == ShapeType::Rect && (std::fabs(s.w) < 0.01f || std::fabs(s.h) < 0.01f)) || (s.type == ShapeType::Circle && s.diameter < 0.01f))) return;
    if (!m_dragMoved) { beginChange(); m_dragMoved = true; sk = currentSketch(); }
    sk->shapes = test.shapes;
    rebuild();
}

void App::endSketchDrag() {
    if (!m_dragging) return;
    m_dragging = false;
    const SketchPart pickedNow = m_pressPart;
    m_dragSkip.clear();
    m_dragWas.clear();
    m_aim = LineAim{};
    Feature* sk = currentSketch();
    if (std::exchange(m_pickLater, false) && !m_dragMoved) {  // a click on one of several: just that one
        const SketchPart one = pickedNow;
        clearPicked();
        pickPart(one, false);
    }
    if (!m_dragMoved || !sk || m_mode != Mode::Sketch) return;
    if (m_dragPart.what != SketchPart::Point || !m_dragHit.hasRef) return;
    // let go on a point or a line: it stays there from now on
    tie(*sk, m_dragHit);
    if (joinShape(*sk, m_dragPart.shape, {m_dragHit}, {}) > 0) {
        rebuild();
        message("Joined: they stay together from now on (Ctrl+Z takes the whole drag back)");
    }
}

// ---------------------------------------------------------------------------
// Marks
// ---------------------------------------------------------------------------
// The small pictures of the rules, drawn with lines on a 12 x 12 grid.
void App::ruleMark(RuleType t, Rectangle r, Color c) const {
    const float s = r.width / 12, w = std::max(1.2f, 1.5f * s);
    auto p = [&](float x, float y) { return Vector2{r.x + x * s, r.y + y * s}; };
    auto line = [&](float x0, float y0, float x1, float y1) { DrawLineEx(p(x0, y0), p(x1, y1), w, c); };
    auto ring = [&](float x, float y, float q) { DrawRing(p(x, y), q * s - w / 2, q * s + w / 2, 0, 360, 24, c); };
    auto dot = [&](float x, float y, float q) { DrawCircleV(p(x, y), q * s, c); };
    switch (t) {
    case RuleType::Horizontal: line(1, 6, 11, 6); dot(1.8f, 6, 2.1f); dot(10.2f, 6, 2.1f); break;
    case RuleType::Vertical: line(6, 1, 6, 11); dot(6, 1.8f, 2.1f); dot(6, 10.2f, 2.1f); break;
    case RuleType::Parallel: line(2, 10, 6, 2); line(6, 10, 10, 2); break;
    case RuleType::Perpendicular: line(6, 1.5f, 6, 10); line(1.5f, 10, 10.5f, 10); break;
    case RuleType::Tangent: ring(5, 7.2f, 3.4f); line(1, 2.6f, 11, 2.6f); break;
    case RuleType::Concentric: ring(6, 6, 4.8f); ring(6, 6, 1.9f); break;
    case RuleType::Equal: line(2, 4, 10, 4); line(2, 8, 10, 8); break;
    case RuleType::Midpoint: line(1, 9.5f, 11, 9.5f); line(6, 2.5f, 3.2f, 7.5f); line(6, 2.5f, 8.8f, 7.5f); line(3.2f, 7.5f, 8.8f, 7.5f); break;
    case RuleType::Symmetric: line(6, 1, 6, 11); line(1, 3, 4, 6); line(4, 6, 1, 9); line(11, 3, 8, 6); line(8, 6, 11, 9); break;
    case RuleType::Collinear: line(1, 10, 4.5f, 6.5f); line(7.5f, 4.5f, 11, 1); dot(6, 5.5f, 1); break;
    case RuleType::Fix: DrawRectangleV(p(2, 5.5f), {8 * s, 5.5f * s}, c); DrawRing(p(6, 5.5f), 2 * s, 3.4f * s, 180, 360, 16, c); break;
    case RuleType::Coincident: ring(6, 6, 3.6f); dot(6, 6, 1.6f); break;
    case RuleType::PointOnLine: line(1.5f, 10.5f, 10.5f, 1.5f); dot(6, 6, 2.4f); break;
    case RuleType::PointOnCircle: DrawRing(p(3, 11), 6.5f * s - w / 2, 6.5f * s + w / 2, -90, 0, 20, c); dot(7.6f, 6.4f, 2.4f); break;
    default: break;
    }
}

// While drawing or dragging a point: where it lands, what it is on, what it lines up with.
void App::drawAim(const Feature& drawn, Vector2 at) const {
    const Feature sk = withPart(drawn, m_mouseRaw2D);
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p, 0.05f), cam); };
    Vector2 s = scr(at);
    bool typedAway = Vector2Distance(at, m_aim.to) > 1e-3f;  // a typed length or angle: not where it snapped
    if (!typedAway) {
        for (const auto& [from, to] : m_aim.guides) {
            dashed(scr(from), scr(to), 1, kMark);
            Vector2 q = scr(from);
            DrawRectangleLinesEx({q.x - 4, q.y - 4, 8, 8}, 1, kMark);
        }
        // the line it is on, parallel to, square to or tangent to lights up
        auto light = [&](const SketchRef& r) {
            Vector2 a, b;
            float rad;
            if (r.shape == kNewShape) {
                if (r.kind == RefKind::Line && r.index + 1 < (int)m_linePts.size()) DrawLineEx(scr(m_linePts[r.index]), scr(m_linePts[r.index + 1]), 2.5f, kMark);
            } else if (refLine(sk, r, a, b)) {
                DrawLineEx(scr(a), scr(b), 2.5f, kMark);
            } else if (refCircle(sk, r, a, rad)) {
                Vector2 last{};
                for (int k = 0; k <= 64; k++) {
                    Vector2 p = scr({a.x + rad * std::cos(k * PI / 32), a.y + rad * std::sin(k * PI / 32)});
                    if (k) DrawLineEx(last, p, 1.5f, Fade(kMark, 0.8f));
                    last = p;
                }
            }
        };
        for (const SketchRule& r : m_aim.rules)
            if (r.refs.size() == 2) light(r.refs[1]);
        if (m_aim.hit.hasRef && m_aim.hit.ref.kind != RefKind::Point && m_aim.hit.ref.kind != RefKind::Origin) light(m_aim.hit.ref);
        // the spot: its own shape for each kind of snap
        switch (m_aim.hit.kind) {
        case SnapHit::Point: case SnapHit::Corner: DrawRectangleLinesEx({s.x - 6, s.y - 6, 12, 12}, 2, kMark); break;
        case SnapHit::Origin: DrawRectangleLinesEx({s.x - 6, s.y - 6, 12, 12}, 2, kMark); DrawCircleV(s, 2.5f, kMark); break;
        case SnapHit::Centre: DrawRing(s, 5, 7, 0, 360, 24, kMark); DrawCircleV(s, 2, kMark); break;
        case SnapHit::Middle: DrawTriangleLines({s.x, s.y - 8}, {s.x - 7.5f, s.y + 5}, {s.x + 7.5f, s.y + 5}, kMark); DrawTriangleLines({s.x, s.y - 6}, {s.x - 6, s.y + 4}, {s.x + 6, s.y + 4}, kMark); break;
        case SnapHit::Quarter: for (int k = 0; k < 4; k++) { float a = k * PI / 2; DrawLineEx({s.x + 7 * std::cos(a), s.y + 7 * std::sin(a)}, {s.x + 7 * std::cos(a + PI / 2), s.y + 7 * std::sin(a + PI / 2)}, 2, kMark); } break;
        case SnapHit::Cross: case SnapHit::Curve: DrawLineEx({s.x - 5, s.y - 5}, {s.x + 5, s.y + 5}, 2, kMark); DrawLineEx({s.x - 5, s.y + 5}, {s.x + 5, s.y - 5}, 2, kMark); break;
        default: DrawCircleV(s, 3, col::highlight);
        }
    } else {
        DrawCircleV(s, 3, col::highlight);
    }
    // the rules it will get, beside the mouse
    std::vector<RuleType> marks;
    if (!typedAway && m_aim.hit.hasRef) {
        RefKind k = m_aim.hit.ref.kind;
        if (m_aim.hit.kind == SnapHit::Middle) marks.push_back(RuleType::Midpoint);
        else if (k == RefKind::Line) marks.push_back(RuleType::PointOnLine);
        else if (k == RefKind::Circle) marks.push_back(RuleType::PointOnCircle);
        else marks.push_back(RuleType::Coincident);
    }
    if (m_fields[1].empty() || m_tool != SketchTool::Line)  // (a typed angle decides the direction)
        for (const SketchRule& r : m_aim.rules) marks.push_back(r.type);
    float x = s.x + 14, y = s.y + 14;
    for (RuleType t : marks) {
        Rectangle box = {x, y, 18, 18};
        DrawRectangleRec(box, Fade(col::panel, 0.9f));
        DrawRectangleLinesEx(box, 1, kMark);
        ruleMark(t, {x + 3, y + 3, 12, 12}, kMark);
        x += 21;
    }
}

// Under the mouse with Select: the point or line a drag would take. While dragging: a faint picture of how it was.
void App::drawSketchDrag(const Feature& sk) const {
    const Camera cam = m_orbit.camera();
    auto scr = [&](Vector2 p) { return ui::toScreen(sk.plane.to3D(p, 0.05f), cam); };
    if (m_dragging && m_dragMoved) {
        for (const Shape& s : m_dragWas) {
            bool same = false;
            for (const Shape& o : sk.shapes)
                same = same || (o.id == s.id && o.pts.size() == s.pts.size() && Vector2Distance(o.pos, s.pos) < 1e-4f && Vector2Distance(o.pos2, s.pos2) < 1e-4f && o.w == s.w && o.h == s.h &&
                                o.diameter == s.diameter && std::equal(o.pts.begin(), o.pts.end(), s.pts.begin(), [](Vector2 a, Vector2 b) { return Vector2Distance(a, b) < 1e-4f; }));
            if (same || (s.construction && !m_showConstruction)) continue;
            for (const Polygon2& l : shapeLoops(s, m_dragWas))
                for (size_t i = 0; i + (shapeClosed(s) ? 0 : 1) < l.size(); i++) DrawLineEx(scr(l[i]), scr(l[(i + 1) % l.size()]), 1, Fade(col::text, 0.3f));
        }
        if (m_dragPart.what == SketchPart::Point) {
            Vector2 p;
            if (refPoint(sk, m_dragPart.ref, p)) drawAim(sk, p);
        }
        return;
    }
    if (m_tool != SketchTool::Select || m_dragging || m_hoverRule >= 0 || !mouseInViewport()) return;
    const SketchPart& h = m_hoverPart;
    Vector2 a, b;
    float r;
    if (h.what == SketchPart::Point && refPoint(sk, h.ref, a)) {
        DrawCircleV(scr(a), 5, col::highlight);
    } else if (h.what == SketchPart::Edge && h.ref.kind == RefKind::Line && refLine(sk, h.ref, a, b)) {
        DrawLineEx(scr(a), scr(b), 3, col::highlight);
    } else if (h.what == SketchPart::Edge && refCircle(sk, h.ref, a, r)) {
        for (const Shape& s : sk.shapes) {
            if (s.id != h.shape) continue;
            Polygon2 o;
            if (s.type == ShapeType::Polyline) {
                int i = h.ref.index;
                o = arcPoints(s.pts[i], s.pts[(i + 1) % s.pts.size()], s.bulges[i]);
                o.insert(o.begin(), s.pts[i]);
            } else if (s.type == ShapeType::Circle) {
                for (int k = 0; k <= 64; k++) o.push_back({a.x + r * std::cos(k * PI / 32), a.y + r * std::sin(k * PI / 32)});
            }
            for (size_t i = 0; i + 1 < o.size(); i++) DrawLineEx(scr(o[i]), scr(o[i + 1]), 3, col::highlight);
        }
    }
}

// ---------------------------------------------------------------------------
// The three-point rectangle and the arc round a centre
// ---------------------------------------------------------------------------
// Two points give one side, the mouse how wide it gets.
bool App::turnedRect(Vector2 q[4]) const {
    if (m_c3Pts.size() < 2) return false;
    Vector2 a = m_c3Pts[0], b = m_c3Pts[1], u = Vector2Normalize(Vector2Subtract(b, a)), n = {-u.y, u.x};
    float h = Vector2DotProduct(Vector2Subtract(m_mouse2D, b), n);
    if (std::fabs(h) < 1e-3f) return false;
    if (float step = gridStep(); step > 0 && !m_snapped) h = std::copysign(std::max(step, std::round(std::fabs(h) / step) * step), h);
    Vector2 up = Vector2Scale(n, h);
    q[0] = a;
    q[1] = b;
    q[2] = Vector2Add(b, up);
    q[3] = Vector2Add(a, up);
    return true;
}

// How far round the mouse has gone since the start point, either way, up to almost a whole turn.
void App::followArc() {
    if (m_tool != SketchTool::ArcCentre || m_c3Pts.size() < 2) return;
    Vector2 s = Vector2Subtract(m_c3Pts[1], m_c3Pts[0]), v = Vector2Subtract(m_mouse2D, m_c3Pts[0]);
    if (Vector2Length(v) < 1e-5f) return;
    float turn = std::atan2(s.x * v.y - s.y * v.x, Vector2DotProduct(s, v));  // -pi..pi
    float off = turn - std::remainder(m_arcTurn, 2 * PI);
    m_arcTurn += std::remainder(off, 2 * PI);
    if (std::fabs(m_arcTurn) > 2 * PI) m_arcTurn = turn;  // all the way round: start again
}

bool App::centreArc(Vector2& end, float& bulge) const {
    if (m_c3Pts.size() < 2 || std::fabs(m_arcTurn) < 0.01f || std::fabs(m_arcTurn) > 2 * PI - 0.01f) return false;
    Vector2 c = m_c3Pts[0], s = Vector2Subtract(m_c3Pts[1], c);
    end = Vector2Add(c, Vector2Rotate(s, m_arcTurn));
    bulge = std::tan(m_arcTurn / 4);
    return true;
}
