// The Measure tool (I): click one thing for its size, a second one for the distance and angle between them. Three points
// give the angle at the middle one. What is under the mouse is shown before the click.

#include "App.h"
#include "Ui.h"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

using namespace ui;

namespace {
const Color kFirst{40, 140, 255, 255}, kSecond{70, 200, 120, 255}, kWay{255, 200, 60, 255};

int named(const std::string& what) { return (int)(std::hash<std::string>()(what) & 0x3fffffff) | 0x40000000; }  // a key that no edge or face has

float toPiece(Vector2 p, Vector2 a, Vector2 b) {
    const Vector2 ab = Vector2Subtract(b, a);
    const float   t  = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / std::max(Vector2DotProduct(ab, ab), 1e-6f), 0, 1);
    return Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t)));
}

float areaOf(const Triangle3& t) { return Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2; }

// What a row of line pieces is: one straight line, a circle or part of one, or some other curve
void shapeOf(MeasureThing& t, std::pair<Vector3, Vector3> picked) {
    for (const auto& [a, b] : t.lines) t.length += Vector3Distance(a, b);
    con::Circle c;
    if (t.lines.size() == 1) {
        t.kind = MeasureThing::Line;
        t.at   = t.lines[0].first;
        t.dir  = Vector3Normalize(Vector3Subtract(t.lines[0].second, t.lines[0].first));
    } else if (con::circleOf(t.lines, picked, c)) {
        t.kind   = MeasureThing::Circle;
        t.at     = c.centre;
        t.dir    = c.normal;
        t.radius = c.radius;
        double sweep = 0;  // the pieces are a little shorter than the arc they stand for
        for (const auto& [a, b] : t.lines) sweep += 2 * std::asin(std::min(1.0, (double)Vector3Distance(a, b) / (2.0 * c.radius)));
        t.whole  = sweep > 2 * PI - 1e-3;
        t.length = t.whole ? 2 * PI * c.radius : (float)(sweep * c.radius);
    } else {
        t.kind = MeasureThing::Curve;
        t.at   = t.lines[0].first;
    }
}
}  // namespace

// ---------------------------------------------------------------------------
// What is under the mouse
// ---------------------------------------------------------------------------
MeasureThing App::measureEdge(int piece) const {
    MeasureThing t;
    t.name = "Edge";
    t.key  = piece;
    for (const EdgeRef& e : edgePick(piece)) t.lines.push_back({e.a, e.b});
    if (t.lines.empty()) return t;
    shapeOf(t, m_edgeBuild.edges[piece]);
    if (t.kind == MeasureThing::Circle) t.name = t.whole ? "Circle" : "Arc";
    return t;
}

MeasureThing App::measureFace(int tri) {
    MeasureThing t;
    const int face = wholeFace(tri);
    if (face < 0) return t;
    t.key  = face;
    t.name = "Face";
    t.kind = flatFace(tri) ? MeasureThing::Flat : MeasureThing::Surface;
    t.at   = m_edgeBuild.tris[tri].a;
    t.dir  = m_edgeBuild.tris[tri].normal;
    std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, float> open;  // sides that only one triangle of the face has
    auto corner = [](Vector3 v) { return std::array<float, 3>{v.x, v.y, v.z}; };
    for (size_t k = 0; k < m_edgeBuild.tris.size(); k++) {
        if (m_edgeBuild.triFace[k] != face) continue;
        const Triangle3& q = m_edgeBuild.tris[k];
        t.tris.push_back({q.a, q.b, q.c});
        t.area += areaOf(q);
        for (const auto& [a, b] : {std::make_pair(q.a, q.b), std::make_pair(q.b, q.c), std::make_pair(q.c, q.a)})
            if (!open.erase({corner(b), corner(a)})) open[{corner(a), corner(b)}] = Vector3Distance(a, b);
    }
    for (const auto& [side, l] : open) t.around += l;
    if (con::Round r; t.kind == MeasureThing::Surface && conRound(tri, r)) {
        t.kind   = MeasureThing::Round;
        t.name   = "Round face";
        t.at     = r.centre;
        t.dir    = r.dir;
        t.radius = r.radius;
        t.length = 2 * r.half;
    } else if (t.kind == MeasureThing::Surface) t.name = "Curved face";
    return t;
}

MeasureThing App::measureBody(int body) const {
    MeasureThing t;
    const BuildResult& b = m_edgeBuild;
    for (size_t i = 0; i < b.bodyIds.size(); i++) {
        if (b.bodyIds[i] != body) continue;
        t.kind = MeasureThing::Body;
        t.key  = body;
        t.name = m_doc.bodyName(body);
        double volume = 0;
        const Vector3 from = b.tris[b.bodyTris[i].first].a;
        for (size_t k = b.bodyTris[i].first; k < b.bodyTris[i].second; k++) {
            const Triangle3& q = b.tris[k];
            t.tris.push_back({q.a, q.b, q.c});
            t.area += areaOf(q);
            volume += Vector3DotProduct(Vector3Subtract(q.a, from), Vector3CrossProduct(Vector3Subtract(q.b, from), Vector3Subtract(q.c, from))) / 6.0;
        }
        t.volume = (float)std::fabs(volume);
        t.at     = from;
    }
    return t;
}

void App::updateMeasure() {
    const Vector2 mouse = GetMousePosition();
    const ui::ScreenView screen(m_orbit.camera());
    const PickFilter seen = seenOnly();
    const bool parts = facesReady();
    std::string raw;                       // which thing it is: when that is the same as last time, so is the rest
    std::function<MeasureThing()> make;
    auto point = [](Vector3 p, const std::string& name, int key) { MeasureThing t; t.kind = MeasureThing::Point; t.at = p; t.name = name; t.key = key; return t; };

    if (m_measureBodies) {
        if (parts)
            if (const TriangleHit hit = hitPart(m_edgeBuild, ui::toWorldRay(mouse, m_orbit.camera()), seen)) {
                const int body = hit.body ? hit.body : bodyOfTri(m_edgeBuild, hit.tri);
                raw  = "body " + std::to_string(body);
                make = [this, body] { return measureBody(body); };
            }
    } else {
        if (m_measureCornersOf != m_buildCount) {  // the points along a round edge aren't corners: the edge goes on there
            m_measureCornersOf = m_buildCount;
            m_measureCorners.clear();
            std::map<std::array<float, 3>, std::vector<Vector3>> ways;
            for (const auto& [a, b] : m_build.edges) {
                const Vector3 way = Vector3Normalize(Vector3Subtract(b, a));
                ways[{a.x, a.y, a.z}].push_back(way);
                ways[{b.x, b.y, b.z}].push_back(Vector3Negate(way));
            }
            for (size_t k = 0; k < m_build.vertices.size(); k++) {
                const Vector3 p = m_build.vertices[k];
                const auto w = ways.find({p.x, p.y, p.z});
                if (w == ways.end() || w->second.size() != 2 || Vector3DotProduct(w->second[0], w->second[1]) > -0.85f) m_measureCorners.push_back((int)k);
            }
        }
        float best = 10;
        // corners, points of sketches and construction points
        for (int k : m_measureCorners) {
            const Vector3 p = m_build.vertices[k];
            if (seen && !seen(m_build.vertexBody[k], p)) continue;
            const float d = Vector2Distance(screen(p), mouse);
            if (d >= best) continue;
            if (const TriangleHit front = hitPart(m_build, ui::toWorldRay(screen(p), m_orbit.camera()), seen); front && Vector3Distance(front.point, m_orbit.camera().position) < Vector3Distance(p, m_orbit.camera().position) - pixelSize() * 4) continue;  // behind the part
            best = d;
            raw  = "corner " + std::to_string(k);
            make = [=] { return point(p, "Corner", k); };
        }
        for (const Feature& f : m_doc.features) {
            if (f.type != FeatureType::Sketch || f.hidden) continue;
            for (const Shape& s : f.shapes) {
                const std::vector<Vector2> pts = shapeKeyPoints(s);
                for (size_t i = 0; i < pts.size(); i++) {
                    const Vector3 p = f.plane.to3D(pts[i]);
                    const float d = Vector2Distance(screen(p), mouse);
                    if (d >= best) continue;
                    best = d;
                    raw  = "point " + std::to_string(f.id) + " " + std::to_string(s.id) + " " + std::to_string(i);
                    make = [=, name = f.name] { return point(p, "Point in " + name, named(raw)); };
                }
            }
        }
        auto ofStep = [&](int id) {
            const Feature* f = m_doc.find(id);
            const ConGeom* g = conGeom(id);
            if (!f || !g) return;
            raw  = "step " + std::to_string(id);
            make = [=, name = f->name, geom = *g] {
                MeasureThing t = point(geom.plane.origin, name, named(raw));
                t.kind = geom.type == ConGeom::Plane ? MeasureThing::Plane : geom.type == ConGeom::Axis ? MeasureThing::Axis : MeasureThing::Point;
                t.dir  = geom.plane.n;
                return t;
            };
        };
        if (raw.empty()) ofStep(pickConstruct(1 << ConGeom::Point, true));
        const int edge = raw.empty() && parts ? edgeUnderMouse(6) : -1;
        if (edge >= 0) {
            const auto [a, b] = m_edgeBuild.edges[edge];
            raw  = "edge " + std::to_string(edge);
            make = [this, edge] { return measureEdge(edge); };
            if (const Vector3 mid = Vector3Lerp(a, b, 0.5f); Vector2Distance(screen(mid), mouse) < 6 && Vector2Distance(screen(a), screen(b)) > 40) {
                raw  = "middle " + std::to_string(edge);
                make = [=] { return point(mid, "Middle of edge", named(raw)); };
            }
        }
        if (raw.empty()) {
            best = 6;
            for (const Feature& f : m_doc.features) {
                if (f.type != FeatureType::Sketch || f.hidden) continue;
                for (const Shape& s : f.shapes) {
                    const Polygon2 line = shapeOutline(s);
                    const bool closed = shapeClosed(s);
                    for (size_t i = 0; i + (closed ? 0 : 1) < line.size(); i++) {
                        const Vector3 a = f.plane.to3D(line[i]), b = f.plane.to3D(line[(i + 1) % line.size()]);
                        const float d = toPiece(mouse, screen(a), screen(b));
                        if (d >= best) continue;
                        best = d;
                        // corners split it: from this piece on as long as it bends gently
                        raw  = "line " + std::to_string(f.id) + " " + std::to_string(s.id) + " " + std::to_string(i);
                        make = [=, name = f.name, plane = f.plane] {
                            const int n = (int)line.size(), pieces = closed ? n : n - 1;
                            auto at = [&](int k) { return line[((k % n) + n) % n]; };
                            auto way = [&](int k) { return Vector2Normalize(Vector2Subtract(at(k + 1), at(k))); };
                            const float own = Vector2Distance(at((int)i), at((int)i + 1));
                            auto on = [&](int from, int to) {
                                const float l = Vector2Distance(at(to), at(to + 1));
                                return Vector2DotProduct(way(from), way(to)) > 0.94f && std::fabs(l - own) < own * 0.05f + 1e-3f;  // (an arc is cut into equal pieces)
                            };
                            int from = (int)i, to = (int)i;
                            while (to - from + 1 < pieces && (closed || to + 1 < pieces) && on(to, to + 1)) to++;
                            while (to - from + 1 < pieces && (closed || from > 0) && on(from, from - 1)) from--;
                            MeasureThing t;
                            for (int k = from; k <= to; k++) t.lines.push_back({plane.to3D(at(k)), plane.to3D(at(k + 1))});
                            shapeOf(t, {plane.to3D(at((int)i)), plane.to3D(at((int)i + 1))});
                            t.name = (t.kind == MeasureThing::Circle ? t.whole ? "Circle in " : "Arc in " : t.kind == MeasureThing::Line ? "Line in " : "Curve in ") + name;
                            t.key  = named(raw);
                            return t;
                        };
                    }
                }
            }
        }
        if (raw.empty()) ofStep(pickConstruct(1 << ConGeom::Axis, false));
        if (raw.empty()) {
            const TriangleHit hit = parts ? hitPart(m_edgeBuild, ui::toWorldRay(mouse, m_orbit.camera()), seen) : TriangleHit{};
            float away = 1e30f;
            if (const int id = pickConstruct(1 << ConGeom::Plane, false, &away); id >= 0 && (!hit || away < hit.distance)) ofStep(id);
            else if (hit) {
                raw  = "face " + std::to_string(wholeFace(hit.tri));
                make = [this, tri = hit.tri] { return measureFace(tri); };
            }
        }
    }
    if (raw == m_measureRaw && m_measureBuilt == m_buildCount) return;
    m_measureRaw   = raw;
    m_measureBuilt = m_buildCount;
    m_measureOver  = make ? make() : MeasureThing{};
    m_measureLive  = m_measured.size() == 1 && m_measureOver ? measureBetween(m_measured[0], m_measureOver) : MeasureResult{};
}

void App::forgetMeasure() {
    m_measured.clear();
    m_measureOver = {};
    m_measureRaw.clear();
    m_measureBuilt = -1;
}

void App::startMeasure() {
    const int sketch = m_mode == Mode::Sketch ? m_sketchId : -1;
    const ViewBack view = m_viewBack;
    if (sketch >= 0) m_viewBack.on = false;  // the view stays on the sketch
    std::vector<MeasureThing> picked;  // faces and edges that are picked already are the first things to measure
    if (m_picksBuilt == m_buildCount && m_pickMesh == m_edgeBuild.tris.data())
        for (const PartPick& p : takePicks(true, true)) if (picked.size() < 2) picked.push_back(p.edges.empty() ? measureFace(p.tri) : measureEdge(p.key));
    enterModel();
    if (sketch >= 0) m_viewBack = view;
    m_measureSketch = sketch;
    m_mode = Mode::Measure;
    forgetMeasure();
    dropPicks();
    m_selBodies.clear();
    m_measured = picked;
    if (m_measured.size() == 2) m_measureNow = measureBetween(m_measured[0], m_measured[1]);
}

void App::measureClick() {
    if (!m_measureOver) { forgetMeasure(); return; }
    const bool points = std::all_of(m_measured.begin(), m_measured.end(), [](const MeasureThing& t) { return t.kind == MeasureThing::Point; }) && m_measureOver.kind == MeasureThing::Point;
    if (m_measured.size() >= 3 || (m_measured.size() == 2 && !points)) m_measured.clear();
    if (!m_measured.empty() && m_measured.back().same(m_measureOver)) { m_measured.pop_back(); m_measureRaw = "again"; return; }  // clicked again: not that one
    m_measured.push_back(m_measureOver);
    if (m_measured.size() == 2) m_measureNow = measureBetween(m_measured[0], m_measured[1]);
    m_measureLive = {};
}

// ---------------------------------------------------------------------------
// Showing it
// ---------------------------------------------------------------------------
void App::drawMeasure() {
    const float px = pixelSize();
    auto near = [&](Vector3 p) { return m_orbit.nearer(p, 0.0012f); };
    auto show = [&](const MeasureThing& t, Color c, bool strong) {
        if (!t) return;
        rlDrawRenderBatchActive();
        for (const auto& q : t.tris) DrawTriangle3D(near(q[0]), near(q[1]), near(q[2]), Fade(c, strong ? 0.55f : 0.28f));
        rlDrawRenderBatchActive();
        rlDisableDepthTest();
        for (const auto& [a, b] : t.lines) DrawCylinderEx(a, b, px * (strong ? 2 : 1.6f), px * (strong ? 2 : 1.6f), 6, c);
        if (t.kind == MeasureThing::Point) DrawSphere(t.at, px * 5, c);
        if (t.kind == MeasureThing::Circle || t.kind == MeasureThing::Round) DrawSphere(t.at, px * 3, c);
        const float far = m_orbit.distance();
        if (t.kind == MeasureThing::Axis) DrawCylinderEx(Vector3Subtract(t.at, Vector3Scale(t.dir, far)), Vector3Add(t.at, Vector3Scale(t.dir, far)), px * 1.6f, px * 1.6f, 6, c);
        if (t.kind == MeasureThing::Round && t.length > 0) DrawLine3D(Vector3Subtract(t.at, Vector3Scale(t.dir, t.length / 2)), Vector3Add(t.at, Vector3Scale(t.dir, t.length / 2)), c);
        rlDrawRenderBatchActive();
        rlEnableDepthTest();
        if (t.kind == MeasureThing::Plane)
            for (const Feature& f : m_doc.features)
                if (const ConGeom* g = f.type == FeatureType::Construct && f.name == t.name ? conGeom(f.id) : nullptr) {
                    Vector3 k[4];
                    conPlaneRect(*g, k);
                    for (int i = 0; i < 4; i++) DrawCylinderEx(k[i], k[(i + 1) % 4], px * 1.6f, px * 1.6f, 6, c);
                }
    };
    if (m_measureOver && std::none_of(m_measured.begin(), m_measured.end(), [&](const MeasureThing& t) { return t.same(m_measureOver); })) show(m_measureOver, m_measured.size() == 1 ? kSecond : kFirst, false);
    for (size_t i = 0; i < m_measured.size(); i++) show(m_measured[i], i % 2 ? kSecond : kFirst, true);

    const MeasureResult* r = m_measured.size() == 2 ? &m_measureNow : m_measured.size() == 1 && m_measureOver ? &m_measureLive : nullptr;
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    if (m_measured.size() == 3)
        for (int i = 0; i < 2; i++) DrawCylinderEx(m_measured[i].at, m_measured[i + 1].at, px, px, 6, kWay);
    if (r) {
        if (m_measured.size() == 2) {  // the way there along X, then Y, then Z
            const Vector3 d = Vector3Subtract(r->b, r->a), p1 = {r->b.x, r->a.y, r->a.z}, p2 = {r->b.x, r->a.y, r->b.z};
            const int ways = (std::fabs(d.x) > 1e-3f) + (std::fabs(d.y) > 1e-3f) + (std::fabs(d.z) > 1e-3f);
            if (ways > 1) {
                DrawLine3D(r->a, p1, Color{235, 80, 80, 255});
                DrawLine3D(p1, p2, Color{90, 200, 90, 255});
                DrawLine3D(p2, r->b, Color{80, 140, 255, 255});
            }
        }
        DrawCylinderEx(r->a, r->b, px * 1.2f, px * 1.2f, 6, kWay);
        if (r->hasCentre && std::fabs(r->centre - r->distance) > 1e-3f)
            for (int i = 0; i < 12; i++) DrawLine3D(Vector3Lerp(r->ca, r->cb, i / 12.0f), Vector3Lerp(r->ca, r->cb, (i + 0.55f) / 12), Fade(kWay, 0.9f));
    }
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

void App::drawMeasureLabels() {
    if (m_measured.size() == 3) {
        drawLabel(Vector3Lerp(m_measured[0].at, m_measured[1].at, 0.5f), fmt(Vector3Distance(m_measured[0].at, m_measured[1].at)) + " mm");
        drawLabel(Vector3Lerp(m_measured[1].at, m_measured[2].at, 0.5f), fmt(Vector3Distance(m_measured[1].at, m_measured[2].at)) + " mm");
        drawLabel(m_measured[1].at, fmt(angleAt(m_measured[1].at, m_measured[0].at, m_measured[2].at)) + "\xC2\xB0");
        return;
    }
    const MeasureResult* r = m_measured.size() == 2 ? &m_measureNow : m_measured.size() == 1 && m_measureOver && !m_measured[0].same(m_measureOver) ? &m_measureLive : nullptr;
    if (r) {
        const bool centre = r->hasCentre && std::fabs(r->centre - r->distance) > 1e-3f, apart = r->distance > 1e-3f;
        if (apart) drawLabel(Vector3Lerp(r->a, r->b, 0.5f), fmt(r->distance) + " mm");
        if (centre) drawLabel(Vector3Lerp(r->ca, r->cb, apart ? 0.25f : 0.5f), "centre " + fmt(r->centre) + " mm");
        if (!apart && !centre && r->hasAngle && r->angle > 0) drawLabel(r->a, fmt(r->angle) + "\xC2\xB0");
        return;
    }
    const MeasureThing& t = m_measured.empty() ? m_measureOver : m_measured[0];
    if (!t || t.kind == MeasureThing::Point || !mouseInViewport()) return;
    const std::string size = t.kind == MeasureThing::Circle || t.kind == MeasureThing::Round ? (t.whole || t.kind == MeasureThing::Round ? "\xC3\x98 " + fmt(t.radius * 2) : "R " + fmt(t.radius)) + " mm"
                             : t.length > 0 ? fmt(t.length) + " mm" : t.kind == MeasureThing::Body ? t.name : t.area > 0 ? fmt(t.area) + " mm\xC2\xB2" : t.name;
    const Vector2 m = GetMousePosition();
    const float w = textWidth(size, 14) + 14;
    DrawRectangleRec({m.x + 14, m.y + 12, w, 22}, col::label);
    DrawRectangleLinesEx({m.x + 14, m.y + 12, w, 22}, 1, col::labelBorder);
    text(size, m.x + 21, m.y + 16, 14, col::text);
}

void App::measurePanel() {
    const std::string copy = "Click to copy it";
    int rows = 0;
    auto row = [&](const std::string& label, const std::string& value, const std::string& number, bool strong = false) {
        const Rectangle r = {m_panelX - 6, m_panelY, m_panelW + 12, 22};
        const bool hover = CheckCollisionPointRec(GetMousePosition(), r);
        if (hover) DrawRectangleRec(r, col::hover);
        text(label, m_panelX, m_panelY + 4, 13, col::subtle);
        text(value, m_panelX + m_panelW - textWidth(value, strong ? 14 : 13, strong ? Weight::Bold : Weight::Regular), m_panelY + 4, strong ? 14 : 13, col::text, strong ? Weight::Bold : Weight::Regular);
        if (hover) setTip(9870 + rows, r, value.c_str(), copy.c_str());
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { SetClipboardText(number.c_str()); message("Copied " + number); m_mouseUsed = true; }
        rows++;
        m_panelY += 22;
    };
    auto number = [&](const std::string& label, float v, const std::string& unit, bool strong = false) {
        char exact[32];
        std::snprintf(exact, sizeof exact, "%.6g", v);
        row(label, fmt(v) + unit, exact, strong);
    };
    auto heading = [&](const std::string& name, Color c) {
        m_panelY += 4;
        DrawRectangleRec({m_panelX, m_panelY + 5, 9, 9}, c);
        text(fit(name, m_panelW - 16, 13, Weight::Bold), m_panelX + 16, m_panelY + 2, 13, col::text, Weight::Bold);
        m_panelY += 21;
    };
    auto place = [&](Vector3 p, const char* label) {
        p = toUser(p);
        const std::string s = fmt(p.x) + ", " + fmt(p.y) + ", " + fmt(p.z);
        row(label, s, s);
    };
    auto details = [&](const MeasureThing& t) {
        if (t.kind == MeasureThing::Point) place(t.at, "X, Y, Z");
        if (t.kind == MeasureThing::Circle || t.kind == MeasureThing::Round) { number("Diameter", t.radius * 2, " mm"); number("Radius", t.radius, " mm"); }
        if (t.length > 0) number(t.kind == MeasureThing::Circle && t.whole ? "Around" : "Length", t.length, " mm");
        if (t.kind == MeasureThing::Circle) place(t.at, "Centre");
        if (t.area > 0) number("Area", t.area, " mm\xC2\xB2");
        if (t.around > 0) number("Edge length", t.around, " mm");
        if (t.volume > 0) {
            number("Volume", t.volume / 1000, " cm\xC2\xB3");
            Vector3 lo = t.tris[0][0], hi = lo;
            for (const auto& q : t.tris) for (Vector3 p : q) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
            const std::string s = fmt(hi.x - lo.x) + " x " + fmt(hi.z - lo.z) + " x " + fmt(hi.y - lo.y);
            row("Size", s + " mm", s);
        }
    };
    if (const bool bodies = panelDrop("Click on", {"Faces, edges", "Bodies"}, m_measureBodies) != 0; bodies != m_measureBodies) { m_measureBodies = bodies; forgetMeasure(); }
    if (m_measured.empty()) {
        panelText("Click a face, edge, corner, sketch line or construction plane. Then click another one for the distance and angle between them.", col::subtle);
        if (m_measureOver) { heading(m_measureOver.name, Fade(kFirst, 0.5f)); details(m_measureOver); }
    }
    for (size_t i = 0; i < m_measured.size(); i++) {
        heading(std::to_string(i + 1) + "  " + m_measured[i].name, i % 2 ? kSecond : kFirst);
        details(m_measured[i]);
    }
    if (m_measured.size() == 1 && m_measureOver && !m_measured[0].same(m_measureOver)) { heading("2  " + m_measureOver.name, Fade(kSecond, 0.5f)); details(m_measureOver); }
    if (m_measured.size() == 2 || (m_measured.size() == 1 && m_measureOver && !m_measured[0].same(m_measureOver))) {
        const MeasureResult& r = m_measured.size() == 2 ? m_measureNow : m_measureLive;
        heading("Between them", kWay);
        number("Distance", r.distance, " mm", true);
        if (r.hasCentre && std::fabs(r.centre - r.distance) > 1e-3f) number("From the centre", r.centre, " mm", true);
        if (r.hasPlane) number("Straight out", r.plane, " mm");
        if (r.hasAngle && r.angle > 0) number("Angle", r.angle, "\xC2\xB0", true);
        if (r.hasAngle && r.angle > 0 && std::fabs(r.angle - 90) > 0.005f) number("The other way", 180 - r.angle, "\xC2\xB0");
        if (r.hasAngle && r.angle == 0) row("Angle", "Parallel", "0");
        const Vector3 d = toUser(Vector3Subtract(r.b, r.a));
        if (r.distance > 1e-3f) { number("Along X", std::fabs(d.x), " mm"); number("Along Y", std::fabs(d.y), " mm"); number("Along Z", std::fabs(d.z), " mm"); }
        if (m_measured.size() == 2 && m_measured[0].kind == MeasureThing::Point && m_measured[1].kind == MeasureThing::Point) panelText("Click a third point for an angle.", col::subtle);
    }
    if (m_measured.size() == 3) {
        heading("Between them", kWay);
        number("Angle at 2", angleAt(m_measured[1].at, m_measured[0].at, m_measured[2].at), "\xC2\xB0", true);
        number("1 to 2", Vector3Distance(m_measured[0].at, m_measured[1].at), " mm");
        number("2 to 3", Vector3Distance(m_measured[1].at, m_measured[2].at), " mm");
        number("1 to 3", Vector3Distance(m_measured[0].at, m_measured[2].at), " mm");
    }
    m_panelY += 6;
    if (!m_measured.empty() && panelButton("Start over")) forgetMeasure();
    if (panelButton("Done")) enterModel();
}
