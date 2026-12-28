#include "Document.h"
#include "SheetMetal.h"
#include "Parameters.h"
#include "Construct.h"
#include "Render.h"
#include "Stress.h"
#include "SketchEdit.h"
#include "SketchSolver.h"
#include "MeshImport.h"
#include "raymath.h"
#include "TextOutline.h"
#include "Demos.h"
#include "Expr.h"
#include <tuple>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>
#include <set>
#include <manifold/cross_section.h>
#include <manifold/polygon.h>
#include <nlohmann/json.hpp>
#include <cmath>

using json = nlohmann::json;

// ---------------------------------------------------------------------------
// Planes
// ---------------------------------------------------------------------------
Vector3 SketchPlane::to3D(Vector2 p, float lift) const {
    return Vector3Add(Vector3Add(Vector3Add(origin, Vector3Scale(u, p.x)), Vector3Scale(v, p.y)), Vector3Scale(n, lift));
}

Vector2 SketchPlane::to2D(Vector3 p) const {
    Vector3 d = Vector3Subtract(p, origin);
    return {Vector3DotProduct(d, u), Vector3DotProduct(d, v)};
}

bool SketchPlane::intersect(Ray ray, Vector2& out, float* distance) const {
    float denom = Vector3DotProduct(ray.direction, n);
    if (std::fabs(denom) < 1e-6f) return false;
    float t = Vector3DotProduct(Vector3Subtract(origin, ray.position), n) / denom;
    if (t <= 0) return false;
    out = to2D(Vector3Add(ray.position, Vector3Scale(ray.direction, t)));
    if (distance) *distance = t;
    return true;
}

void tiltPlane(SketchPlane& p, float deg) {
    float a = deg * DEG2RAD;
    p.v = Vector3Normalize(Vector3RotateByAxisAngle(p.v, p.u, a));
    p.n = Vector3Normalize(Vector3RotateByAxisAngle(p.n, p.u, a));
}

SketchPlane topPlane()   { return {{0, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, 1, 0}}; }
SketchPlane frontPlane() { return {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; }
SketchPlane rightPlane() { return {{0, 0, 0}, {0, 0, -1}, {0, 1, 0}, {1, 0, 0}}; }

SketchPlane planeFromFace(Vector3 point, Vector3 normal) {
    SketchPlane p;
    p.n = Vector3Normalize(normal);
    // Pick a sensible "right" direction so face sketches line up with the world.
    if (std::fabs(p.n.y) > 0.9f) p.u = {1, 0, 0};
    else p.u = Vector3Normalize(Vector3CrossProduct({0, 1, 0}, p.n));
    p.u = Vector3Normalize(Vector3Subtract(p.u, Vector3Scale(p.n, Vector3DotProduct(p.u, p.n))));
    p.v = Vector3CrossProduct(p.n, p.u);
    // Origin: the world origin pushed onto the face's plane, so coordinates stay meaningful.
    p.origin = Vector3Scale(p.n, Vector3DotProduct(point, p.n));
    return p;
}

// ---------------------------------------------------------------------------
// Shapes
// ---------------------------------------------------------------------------
bool shapeClosed(const Shape& s) {
    return s.type != ShapeType::Polyline || (s.closed && s.pts.size() >= 3);
}

bool isProfile(const Shape& s) { return shapeClosed(s) && !s.construction; }

const char* shapeTypeName(ShapeType t) {
    switch (t) {
    case ShapeType::Rect:   return "Rectangle";
    case ShapeType::Circle: return "Circle";
    case ShapeType::Slot:    return "Slot";
    case ShapeType::Text:    return "Text";
    case ShapeType::Offset:  return "Offset";
    case ShapeType::Polygon: return "Polygon";
    case ShapeType::Ellipse: return "Ellipse";
    case ShapeType::Gear:    return "Gear";
    default:                return "Line";
    }
}

Polygon2 shapeOutline(const Shape& s) {
    switch (s.type) {
    case ShapeType::Rect: {
        float x0 = std::min(s.pos.x, s.pos.x + s.w), x1 = std::max(s.pos.x, s.pos.x + s.w);
        float y0 = std::min(s.pos.y, s.pos.y + s.h), y1 = std::max(s.pos.y, s.pos.y + s.h);
        Polygon2 p = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        return roundCorners(p, s.radius);
    }
    case ShapeType::Circle: {
        Polygon2 p;
        float r = s.diameter / 2;
        int segs = 96;
        for (int i = 0; i < segs; i++) {
            float a = i * 2.0f * PI / segs;
            p.push_back({s.pos.x + r * std::cos(a), s.pos.y + r * std::sin(a)});
        }
        return p;
    }
    case ShapeType::Slot: {
        Polygon2 p;
        float r = s.diameter / 2;
        Vector2 d = Vector2Subtract(s.pos2, s.pos);
        float base = Vector2Length(d) > 1e-5f ? std::atan2(d.y, d.x) : 0.0f;
        const int n = 24;
        for (int k = 0; k <= n; k++) {  // round end at pos2
            float a = base - PI / 2 + PI * k / n;
            p.push_back({s.pos2.x + r * std::cos(a), s.pos2.y + r * std::sin(a)});
        }
        for (int k = 0; k <= n; k++) {  // round end at pos
            float a = base + PI / 2 + PI * k / n;
            p.push_back({s.pos.x + r * std::cos(a), s.pos.y + r * std::sin(a)});
        }
        return p;
    }
    case ShapeType::Gear: {
        std::vector<Shape> g = gearShapes({0, 0}, s.sides, s.w, 0, s.h);
        Polygon2 p = g.empty() ? Polygon2{} : g[0].pts;
        float a = s.rotation * DEG2RAD, ca = std::cos(a), sa = std::sin(a);
        for (Vector2& q : p) q = {s.pos.x + q.x * ca - q.y * sa, s.pos.y + q.x * sa + q.y * ca};
        return p;
    }
    case ShapeType::Ellipse: {
        Polygon2 p;
        const int n = 96;
        float a = s.rotation * DEG2RAD, ca = std::cos(a), sa = std::sin(a);
        float rx = std::fabs(s.w) / 2, ry = std::fabs(s.h) / 2;
        for (int i = 0; i < n; i++) {
            float t = i * 2.0f * PI / n;
            float x = rx * std::cos(t), y = ry * std::sin(t);
            p.push_back({s.pos.x + x * ca - y * sa, s.pos.y + x * sa + y * ca});
        }
        return p;
    }
    case ShapeType::Polygon: {
        Polygon2 p;
        int n = std::max(3, std::min(s.sides, 64));
        float r = s.diameter / 2;
        bool star = s.starInner > 0.01f;
        float ri = r * std::min(s.starInner, 99.0f) / 100.0f;
        for (int i = 0; i < n; i++) {
            float a = (s.rotation + 90.0f) * DEG2RAD + i * 2.0f * PI / n;
            p.push_back({s.pos.x + r * std::cos(a), s.pos.y + r * std::sin(a)});
            if (star) {
                float b = a + PI / n;  // an inner point halfway to the next tip
                p.push_back({s.pos.x + ri * std::cos(b), s.pos.y + ri * std::sin(b)});
            }
        }
        return roundCorners(p, s.radius);
    }
    case ShapeType::Text:
    case ShapeType::Offset: {
        std::vector<Polygon2> loops = shapeLoops(s, {});
        return loops.empty() ? Polygon2{} : loops[0];
    }
    case ShapeType::Polyline:
        if (s.spline) return splinePoints(s.pts, shapeClosed(s));
        if (hasArcs(s)) return expandBulges(s.pts, s.bulges, shapeClosed(s), s.link.empty() ? std::vector<int>{} : s.arcPieces);
        if (shapeClosed(s)) return roundCorners(s.pts, s.radius);
        return s.pts;
    }
    return {};
}

bool hasArcs(const Shape& s) {
    for (float b : s.bulges)
        if (std::fabs(b) > 1e-5f) return true;
    return false;
}

int segmentCount(const Shape& s) {
    if (s.type != ShapeType::Polyline || s.pts.size() < 2) return 0;
    return (int)(s.closed ? s.pts.size() : s.pts.size() - 1);
}

SketchConstraint* findConstraint(Shape& s, ConstraintType t, int seg) {
    for (SketchConstraint& c : s.cons)
        if (c.type == t && c.seg == seg) return &c;
    return nullptr;
}

bool solveConstraints(Shape& s) {
    int nseg = segmentCount(s);
    if (s.cons.empty() || nseg == 0) return true;
    size_t n = s.pts.size();
    Vector2 anchor = s.pts[0];
    auto A = [&](int seg) -> Vector2& { return s.pts[seg]; };
    auto B = [&](int seg) -> Vector2& { return s.pts[(seg + 1) % n]; };
    float worst = 0;
    for (int iter = 0; iter < 400; iter++) {
        worst = 0;
        for (const SketchConstraint& c : s.cons) {
            if (c.seg < 0 || c.seg >= nseg) continue;
            Vector2& a = A(c.seg);
            Vector2& b = B(c.seg);
            switch (c.type) {
            case ConstraintType::Horizontal: {
                float m = (a.y + b.y) / 2, e = std::fabs(a.y - b.y);
                a.y = b.y = m;
                worst = std::max(worst, e);
                break;
            }
            case ConstraintType::Vertical: {
                float m = (a.x + b.x) / 2, e = std::fabs(a.x - b.x);
                a.x = b.x = m;
                worst = std::max(worst, e);
                break;
            }
            case ConstraintType::Length: {
                float want = std::max(0.01f, c.value);
                Vector2 d = Vector2Subtract(b, a);
                float len = Vector2Length(d);
                Vector2 dir = len > 1e-6f ? Vector2Scale(d, 1.0f / len) : Vector2{1, 0};
                float e = (len - want) / 2;
                a = Vector2Add(a, Vector2Scale(dir, e));
                b = Vector2Subtract(b, Vector2Scale(dir, e));
                worst = std::max(worst, std::fabs(len - want));
                break;
            }
            case ConstraintType::Equal: {
                if (c.seg2 < 0 || c.seg2 >= nseg || c.seg2 == c.seg) break;
                Vector2& a2 = A(c.seg2);
                Vector2& b2 = B(c.seg2);
                float l1 = Vector2Distance(a, b), l2 = Vector2Distance(a2, b2);
                // a locked length on either line wins; otherwise meet in the middle
                const SketchConstraint* lock1 = nullptr;
                const SketchConstraint* lock2 = nullptr;
                for (const SketchConstraint& o : s.cons) {
                    if (o.type != ConstraintType::Length) continue;
                    if (o.seg == c.seg) lock1 = &o;
                    if (o.seg == c.seg2) lock2 = &o;
                }
                float want = lock1 ? lock1->value : lock2 ? lock2->value : (l1 + l2) / 2;
                auto resize = [&](Vector2& p, Vector2& q, float len) {
                    Vector2 d = Vector2Subtract(q, p);
                    float l = Vector2Length(d);
                    Vector2 dir = l > 1e-6f ? Vector2Scale(d, 1.0f / l) : Vector2{1, 0};
                    float e = (l - len) / 2;
                    p = Vector2Add(p, Vector2Scale(dir, e));
                    q = Vector2Subtract(q, Vector2Scale(dir, e));
                };
                resize(a, b, want);
                resize(a2, b2, want);
                worst = std::max(worst, std::fabs(l1 - l2));
                break;
            }
            case ConstraintType::Parallel: {
                if (c.seg2 < 0 || c.seg2 >= nseg || c.seg2 == c.seg) break;
                Vector2& a2 = A(c.seg2);
                Vector2& b2 = B(c.seg2);
                Vector2 d1 = Vector2Subtract(b, a), d2 = Vector2Subtract(b2, a2);
                float l1 = Vector2Length(d1), l2 = Vector2Length(d2);
                if (l1 < 1e-6f || l2 < 1e-6f) break;
                Vector2 u1 = Vector2Scale(d1, 1.0f / l1), u2 = Vector2Scale(d2, 1.0f / l2);
                if (Vector2DotProduct(u1, u2) < 0) u2 = Vector2Negate(u2);
                Vector2 avg = Vector2Normalize(Vector2Add(u1, u2));
                worst = std::max(worst, std::fabs(u1.x * u2.y - u1.y * u2.x) * std::max(l1, l2));
                // turn both lines toward their average direction, around their middles
                auto turn = [&](Vector2& p, Vector2& q, float l, bool flip) {
                    Vector2 m = Vector2Scale(Vector2Add(p, q), 0.5f);
                    Vector2 d = Vector2Scale(flip ? Vector2Negate(avg) : avg, l / 2);
                    p = Vector2Lerp(p, Vector2Subtract(m, d), 0.5f);
                    q = Vector2Lerp(q, Vector2Add(m, d), 0.5f);
                };
                turn(a, b, l1, false);
                turn(a2, b2, l2, Vector2DotProduct(d1, d2) < 0);
                break;
            }
            case ConstraintType::Tangent: break;  // handled after the point rules
            case ConstraintType::Perpendicular: {
                // to the segment before it, around their shared corner a
                int prev = c.seg - 1;
                if (prev < 0) { if (!s.closed) break; prev = nseg - 1; }
                Vector2 p = A(prev);
                Vector2 u = Vector2Subtract(p, a), v = Vector2Subtract(b, a);
                float lu = Vector2Length(u), lv = Vector2Length(v);
                if (lu < 1e-6f || lv < 1e-6f) break;
                // turn v halfway toward the nearest direction square to u
                Vector2 perp = {-u.y / lu, u.x / lu};
                if (Vector2DotProduct(perp, v) < 0) perp = Vector2Negate(perp);
                Vector2 target = Vector2Add(a, Vector2Scale(perp, lv));
                worst = std::max(worst, std::fabs(Vector2DotProduct(u, v)) / lu);
                b = Vector2Lerp(b, target, 0.5f);
                break;
            }
            case ConstraintType::Angle: {
                // the corner at a, between the segment before (towards p) and this one (towards b)
                int prev = c.seg - 1;
                if (prev < 0) { if (!s.closed) break; prev = nseg - 1; }
                Vector2 p = A(prev);
                Vector2 u = Vector2Subtract(p, a), v = Vector2Subtract(b, a);
                float lu = Vector2Length(u), lv = Vector2Length(v);
                if (lu < 1e-6f || lv < 1e-6f) break;
                float want = std::clamp(c.value, 0.5f, 179.5f) * DEG2RAD;
                Vector2 un = Vector2Scale(u, 1.0f / lu);
                // two directions make that angle with u: keep the one on the side v is on now
                float side = un.x * v.y - un.y * v.x >= 0 ? 1.0f : -1.0f;
                float ca = std::cos(want), sa = std::sin(want) * side;
                Vector2 dir = {un.x * ca - un.y * sa, un.x * sa + un.y * ca};
                Vector2 target = Vector2Add(a, Vector2Scale(dir, lv));
                float now = std::acos(std::clamp(Vector2DotProduct(un, Vector2Scale(v, 1.0f / lv)), -1.0f, 1.0f));
                worst = std::max(worst, std::fabs(now - want) * lv);
                b = Vector2Lerp(b, target, 0.5f);
                break;
            }
            }
        }
        // Tangent: bend an arc so it flows smoothly out of (or into) the segment before it.
        // Only arcs change shape here, so this never fights the point rules above.
        for (const SketchConstraint& c : s.cons) {
            if (c.type != ConstraintType::Tangent || c.seg < 0 || c.seg >= nseg) continue;
            int prev = c.seg - 1;
            if (prev < 0) { if (!s.closed) continue; prev = nseg - 1; }
            if (s.bulges.size() < (size_t)nseg) s.bulges.resize(nseg, 0.0f);
            float& bThis = s.bulges[c.seg];
            float& bPrev = s.bulges[prev];
            if (bThis != 0.0f) {
                Vector2 t = arcEndTangent(A(prev), B(prev), bPrev);
                float nb = tangentBulge(t, A(c.seg), B(c.seg));
                if (std::fabs(nb) > 1e-5f) bThis = nb;
            } else if (bPrev != 0.0f) {
                Vector2 d = Vector2Subtract(B(c.seg), A(c.seg));
                if (Vector2Length(d) < 1e-6f) continue;
                Vector2 back = Vector2Negate(Vector2Normalize(d));
                float nb = -tangentBulge(back, B(prev), A(prev));
                if (std::fabs(nb) > 1e-5f) bPrev = nb;
            }
        }
        // Keep point 1 where it was: the shape moves only when you drag it.
        Vector2 shift = Vector2Subtract(anchor, s.pts[0]);
        for (Vector2& p : s.pts) p = Vector2Add(p, shift);
        if (worst < 1e-4f) break;
    }
    return worst < 1e-2f;
}

int joinLines(const Shape& a, int endA, const Shape& b, int endB, Shape& out) {
    if (a.type != ShapeType::Polyline || b.type != ShapeType::Polyline || a.spline || b.spline || shapeClosed(a) || shapeClosed(b)) return -1;
    if (a.pts.size() < 2 || b.pts.size() < 2) return -1;
    auto pieces = [](const Shape& s, bool reverse, Polygon2& p, std::vector<float>& bu) {
        p = s.pts;
        bu = s.bulges;
        bu.resize(p.size() - 1, 0.0f);
        if (reverse) {
            std::reverse(p.begin(), p.end());
            std::reverse(bu.begin(), bu.end());
            for (float& x : bu) x = -x;
        }
    };
    Polygon2 pa, pb;
    std::vector<float> ba, bb;
    pieces(a, endA == 0, pa, ba);  // a ends at the shared point
    pieces(b, endB == 1, pb, bb);  // b starts there
    out = a;
    out.cons.clear();
    out.radius = 0;
    out.pts = pa;
    out.pts.insert(out.pts.end(), pb.begin() + 1, pb.end());
    out.bulges = ba;
    out.bulges.insert(out.bulges.end(), bb.begin(), bb.end());
    int corner = (int)pa.size() - 1;
    if (out.pts.size() > 3 && Vector2Distance(out.pts.front(), out.pts.back()) < 1e-3f) {  // the two make a loop
        out.pts.pop_back();
        out.closed = true;
    }
    bool arcs = false;
    for (float x : out.bulges) arcs |= std::fabs(x) > 1e-6f;
    if (!arcs) out.bulges.clear();
    return corner;
}

std::string filletCorner(Shape& s, int vertex, float radius, bool chamfer) {
    int n = (int)s.pts.size();
    int nseg = segmentCount(s);
    if (s.type != ShapeType::Polyline || n < 3) return "Only line shapes have corners to round";
    if (s.spline) return "A spline is already smooth";
    if (!s.closed && (vertex <= 0 || vertex >= n - 1)) return "The ends of an open line have no corner";
    int prevSeg = vertex > 0 ? vertex - 1 : nseg - 1;
    int nextSeg = vertex;
    if (s.bulges.size() < (size_t)nseg) s.bulges.resize(nseg, 0.0f);
    if (s.bulges[prevSeg] != 0.0f || s.bulges[nextSeg] != 0.0f) return "Both sides of the corner must be straight lines";
    Vector2 c = s.pts[vertex];
    Vector2 a = s.pts[(vertex + n - 1) % n], b = s.pts[(vertex + 1) % n];
    Vector2 u = Vector2Subtract(a, c), v = Vector2Subtract(b, c);
    float lu = Vector2Length(u), lv = Vector2Length(v);
    if (lu < 1e-6f || lv < 1e-6f) return "That corner has a zero-length line";
    u = Vector2Scale(u, 1.0f / lu);
    v = Vector2Scale(v, 1.0f / lv);
    float theta = std::acos(std::clamp(Vector2DotProduct(u, v), -1.0f, 1.0f));  // the corner's inside angle
    if (theta < 1e-3f || theta > PI - 1e-3f) return "That corner is straight, there is nothing to round";
    float d = chamfer ? radius : radius / std::tan(theta / 2);  // from the corner to where the arc touches each line
    if (d >= lu - 1e-4f || d >= lv - 1e-4f) return chamfer ? "The chamfer is too big for the lines at that corner" : "The radius is too big for the lines at that corner";
    Vector2 t1 = Vector2Add(c, Vector2Scale(u, d)), t2 = Vector2Add(c, Vector2Scale(v, d));
    // travel turns left (CCW) when the cross product of the two directions is positive
    Vector2 in = Vector2Negate(u);
    float turn = in.x * v.y - in.y * v.x;
    float sweep = PI - theta;
    float bulge = chamfer ? 0.0f : std::tan(sweep / 4) * (turn > 0 ? 1.0f : -1.0f);

    // The corner becomes t1, t2 is inserted after it, and the arc is segment `vertex`.
    s.pts[vertex] = t1;
    s.pts.insert(s.pts.begin() + vertex + 1, t2);
    s.bulges.insert(s.bulges.begin() + vertex, bulge);
    // Rules on the two shortened lines that no longer hold (lengths, corner angles) are dropped;
    // the rest move along with the renumbered segments.
    int prevNew = prevSeg < vertex ? prevSeg : prevSeg + 1, nextNew = vertex + 1;
    auto shift = [&](int seg) { return seg >= vertex ? seg + 1 : seg; };
    std::vector<SketchConstraint> kept;
    for (SketchConstraint k : s.cons) {
        k.seg = shift(k.seg);
        if (k.seg2 >= 0) k.seg2 = shift(k.seg2);
        bool touches = k.seg == prevNew || k.seg == nextNew || k.seg2 == prevNew || k.seg2 == nextNew;
        if (touches && (k.type == ConstraintType::Length || k.type == ConstraintType::Equal)) continue;
        if ((k.type == ConstraintType::Perpendicular || k.type == ConstraintType::Tangent || k.type == ConstraintType::Angle) && k.seg == nextNew) continue;
        kept.push_back(k);
    }
    s.cons = kept;
    auto renumber = [&](const std::map<std::string, std::string>& old) {
        std::map<std::string, std::string> exprs;
        for (const auto& [key, val] : old) {
            int idx = -1;
            char axis = 0;
            if (std::sscanf(key.c_str(), "len%d", &idx) == 1) {
                int ns = shift(idx);
                bool stillLocked = false;
                for (const SketchConstraint& k : s.cons) stillLocked |= k.type == ConstraintType::Length && k.seg == ns;
                if (stillLocked) exprs["len" + std::to_string(ns)] = val;
            } else if (std::sscanf(key.c_str(), "p%d%c", &idx, &axis) == 2) {
                if (idx == vertex) continue;  // the corner point is gone
                exprs["p" + std::to_string(idx > vertex ? idx + 1 : idx) + axis] = val;
            } else {
                exprs[key] = val;
            }
        }
        return exprs;
    };
    s.exprs = renumber(s.exprs);
    s.numberNames = renumber(s.numberNames);
    return "";
}

Shape mirrorShape(const Shape& s, Vector2 o, Vector2 d, std::string& error) {
    error.clear();
    d = Vector2Normalize(d);
    auto R = [&](Vector2 p) {
        Vector2 v = Vector2Subtract(p, o);
        return Vector2Add(o, Vector2Subtract(Vector2Scale(d, 2 * Vector2DotProduct(v, d)), v));
    };
    bool axisAligned = std::fabs(d.x) < 1e-5f || std::fabs(d.y) < 1e-5f;
    Shape m = s;
    m.link.clear();  // a copy is not where the part's edge is
    m.borrowed = m.section = false;
    m.exprs.clear();  // formulas described the original's position
    m.numberNames.clear();
    switch (s.type) {
    case ShapeType::Text:   error = "Text can't be mirrored (it would read backwards)"; return s;
    case ShapeType::Offset: error = "Mirror the original shape, then offset the copy"; return s;
    case ShapeType::Circle: m.pos = R(s.pos); break;
    case ShapeType::Slot:   m.pos = R(s.pos); m.pos2 = R(s.pos2); break;
    case ShapeType::Ellipse:
    case ShapeType::Gear:
    case ShapeType::Polygon: {
        m.pos = R(s.pos);
        float phi = std::atan2(d.y, d.x) * RAD2DEG;
        m.rotation = 2 * phi - s.rotation;
        break;
    }
    case ShapeType::Rect: {
        Vector2 a = R(s.pos), b = R({s.pos.x + s.w, s.pos.y + s.h});
        if (axisAligned) {
            m.pos = {std::min(a.x, b.x), std::min(a.y, b.y)};
            m.w = std::fabs(b.x - a.x);
            m.h = std::fabs(b.y - a.y);
        } else {  // a tilted mirror line gives a tilted rectangle: keep it as four lines
            m.type = ShapeType::Polyline;
            m.closed = true;
            m.pts = {a, R({s.pos.x + s.w, s.pos.y}), b, R({s.pos.x, s.pos.y + s.h})};
        }
        break;
    }
    case ShapeType::Polyline: {
        for (Vector2& p : m.pts) p = R(p);
        for (float& b : m.bulges) b = -b;  // a mirror turns every arc the other way
        if (!axisAligned) {
            std::vector<SketchConstraint> kept;
            for (const SketchConstraint& c : m.cons)
                if (c.type != ConstraintType::Horizontal && c.type != ConstraintType::Vertical) kept.push_back(c);
            m.cons = kept;
        }
        break;
    }
    }
    return m;
}

Shape scaleShape(const Shape& s, Vector2 c, float k, std::string& error) {
    error.clear();
    if (k <= 1e-4f) { error = "The scale must be more than 0"; return s; }
    if (s.type == ShapeType::Offset) { error = "Scale the original shape: the offset follows it"; return s; }
    auto S = [&](Vector2 p) { return Vector2Add(c, Vector2Scale(Vector2Subtract(p, c), k)); };
    Shape m = s;
    m.link.clear();  // a copy is not where the part's edge is
    m.borrowed = m.section = false;
    m.exprs.clear();
    m.numberNames.clear();
    m.pos = S(s.pos);
    m.pos2 = S(s.pos2);
    m.w = s.w * k;
    m.h = s.h * k;
    m.diameter = s.diameter * k;
    m.radius = s.radius * k;
    for (Vector2& p : m.pts) p = S(p);
    for (SketchConstraint& q : m.cons)
        if (q.type == ConstraintType::Length) q.value *= k;
    return m;
}

Shape rotateShape(const Shape& s, Vector2 c, float degrees, std::string& error) {
    error.clear();
    float a = degrees * DEG2RAD, ca = std::cos(a), sa = std::sin(a);
    auto R = [&](Vector2 p) {
        Vector2 v = Vector2Subtract(p, c);
        return Vector2{c.x + v.x * ca - v.y * sa, c.y + v.x * sa + v.y * ca};
    };
    Shape m = s;
    m.link.clear();  // a copy is not where the part's edge is
    m.borrowed = m.section = false;
    m.exprs.clear();
    m.numberNames.clear();
    float quarter = std::fmod(std::fabs(degrees), 90.0f);
    bool square = quarter < 1e-3f || quarter > 90 - 1e-3f;  // a quarter turn keeps lines flat or upright
    switch (s.type) {
    case ShapeType::Offset: error = "Copy the original shape, then offset the copies"; return s;
    case ShapeType::Circle: m.pos = R(s.pos); break;
    case ShapeType::Slot:   m.pos = R(s.pos); m.pos2 = R(s.pos2); break;
    case ShapeType::Polygon:
    case ShapeType::Ellipse:
    case ShapeType::Gear:
    case ShapeType::Text:   m.pos = R(s.pos); m.rotation = s.rotation + degrees; break;
    case ShapeType::Rect: {
        Vector2 p[4] = {R(s.pos), R({s.pos.x + s.w, s.pos.y}), R({s.pos.x + s.w, s.pos.y + s.h}), R({s.pos.x, s.pos.y + s.h})};
        if (square) {
            Vector2 lo = p[0], hi = p[0];
            for (Vector2 q : p) { lo = Vector2Min(lo, q); hi = Vector2Max(hi, q); }
            m.pos = lo;
            m.w = hi.x - lo.x;
            m.h = hi.y - lo.y;
        } else {
            m.type = ShapeType::Polyline;
            m.closed = true;
            m.pts = {p[0], p[1], p[2], p[3]};
        }
        break;
    }
    case ShapeType::Polyline: {
        for (Vector2& p : m.pts) p = R(p);
        if (!square) {
            std::vector<SketchConstraint> kept;
            for (const SketchConstraint& k : m.cons)
                if (k.type != ConstraintType::Horizontal && k.type != ConstraintType::Vertical) kept.push_back(k);
            m.cons = kept;
        } else if (std::fmod(std::fabs(degrees) + 45.0f, 180.0f) > 90.0f) {
            for (SketchConstraint& k : m.cons)  // a 90 or 270 degree turn swaps flat and upright
                if (k.type == ConstraintType::Horizontal) k.type = ConstraintType::Vertical;
                else if (k.type == ConstraintType::Vertical) k.type = ConstraintType::Horizontal;
        }
        break;
    }
    }
    return m;
}

bool isMultiLoop(const Shape& s) { return s.type == ShapeType::Text || s.type == ShapeType::Offset; }

std::vector<Polygon2> shapeLoops(const Shape& s, const std::vector<Shape>& all) {
    if (s.type == ShapeType::Text) {
        std::vector<GlyphSpan> spans;
        std::vector<Polygon2> loops = textOutline(s.text, std::max(0.1f, s.h), s.font, &spans);
        const Shape* path = nullptr;
        if (s.sourceShape >= 0)
            for (const Shape& o : all)
                if (o.id == s.sourceShape && o.id != s.id && o.type != ShapeType::Text && o.type != ShapeType::Offset) path = &o;
        Polygon2 pl = path ? shapeOutline(*path) : Polygon2{};
        if (pl.size() >= 2) {
            // Text along a curve: every letter sits on the curve, centred at its distance along it and
            // turned with it. Closed curves run clockwise so the letters stand on the outside;
            // `closed` puts them on the other side.
            bool ring = shapeClosed(*path);
            if (ring) {
                if (signedArea(pl) > 0) std::reverse(pl.begin(), pl.end());
                pl.push_back(pl.front());
            }
            if (s.closed) std::reverse(pl.begin(), pl.end());
            std::vector<float> len(pl.size(), 0.0f);
            for (size_t i = 1; i < pl.size(); i++) len[i] = len[i - 1] + Vector2Distance(pl[i - 1], pl[i]);
            float total = len.back();
            if (total < 1e-4f) return {};
            std::vector<Polygon2> out;
            for (size_t g = 0; g < spans.size(); g++) {
                int end = g + 1 < spans.size() ? spans[g + 1].firstLoop : (int)loops.size();
                if (end <= spans[g].firstLoop) continue;  // a space
                float mid = (spans[g].x0 + spans[g].x1) / 2, at = s.w + mid;
                if (ring) at = std::fmod(std::fmod(at, total) + total, total);
                else if (at < 0 || at > total) continue;  // runs off the end of the curve
                size_t k = 1;
                while (k + 1 < len.size() && len[k] < at) k++;
                float segLen = len[k] - len[k - 1];
                float t = segLen > 1e-6f ? (at - len[k - 1]) / segLen : 0.0f;
                Vector2 base = Vector2Lerp(pl[k - 1], pl[k], t);
                // a smoother direction: look a little way along both sides
                auto pointAt = [&](float d) {
                    if (ring) d = std::fmod(std::fmod(d, total) + total, total);
                    d = std::max(0.0f, std::min(total, d));
                    size_t j = 1;
                    while (j + 1 < len.size() && len[j] < d) j++;
                    float sl = len[j] - len[j - 1];
                    return Vector2Lerp(pl[j - 1], pl[j], sl > 1e-6f ? (d - len[j - 1]) / sl : 0.0f);
                };
                float look = std::max(0.2f, (spans[g].x1 - spans[g].x0) * 0.5f);
                Vector2 dir = Vector2Subtract(pointAt(at + look), pointAt(at - look));
                if (Vector2Length(dir) < 1e-6f) dir = Vector2Subtract(pl[k], pl[k - 1]);
                dir = Vector2Normalize(dir);
                Vector2 up = {-dir.y, dir.x};
                for (int li = spans[g].firstLoop; li < end; li++) {
                    Polygon2 l = loops[li];
                    for (Vector2& p : l) {
                        float dx = p.x - mid, dy = p.y;
                        p = {base.x + dir.x * dx + up.x * dy, base.y + dir.y * dx + up.y * dy};
                    }
                    out.push_back(l);
                }
            }
            return out;
        }
        float a = s.rotation * DEG2RAD, ca = std::cos(a), sa = std::sin(a);
        for (Polygon2& l : loops)
            for (Vector2& p : l) p = {s.pos.x + p.x * ca - p.y * sa, s.pos.y + p.x * sa + p.y * ca};
        return loops;
    }
    if (s.type == ShapeType::Offset) {
        const Shape* src = nullptr;
        for (const Shape& o : all)
            if (o.id == s.sourceShape) src = &o;
        if (!src || src->type == ShapeType::Text) return {};
        if (src->type == ShapeType::Offset && src->id >= s.id) return {};  // offsets of offsets only look back, so they never go in circles
        if (!shapeClosed(*src)) {
            // An open line: a wall s.w thick centred on it, flat ends, round at the bends.
            Polygon2 line = shapeOutline(*src);
            float h = std::fabs(s.w) / 2;
            if (line.size() < 2 || h < 1e-4f) return {};
            manifold::Polygons parts;
            for (size_t i = 0; i + 1 < line.size(); i++) {
                Vector2 a = line[i], b = line[i + 1], d = Vector2Subtract(b, a);
                float len = Vector2Length(d);
                if (len < 1e-6f) continue;
                Vector2 n = {-d.y / len * h, d.x / len * h};
                parts.push_back({{a.x - n.x, a.y - n.y}, {b.x - n.x, b.y - n.y}, {b.x + n.x, b.y + n.y}, {a.x + n.x, a.y + n.y}});
                if (i > 0) {  // round joint
                    manifold::SimplePolygon c;
                    for (int k = 0; k < 32; k++) c.push_back({a.x + h * std::cos(2 * PI * k / 32), a.y + h * std::sin(2 * PI * k / 32)});
                    parts.push_back(c);
                }
            }
            for (auto& sp : parts) {  // all counter-clockwise, so they melt together
                double area = 0;
                for (size_t k = 0; k < sp.size(); k++) area += sp[k].x * sp[(k + 1) % sp.size()].y - sp[(k + 1) % sp.size()].x * sp[k].y;
                if (area < 0) std::reverse(sp.begin(), sp.end());
            }
            manifold::CrossSection cs(parts, manifold::CrossSection::FillRule::Positive);
            std::vector<Polygon2> out;
            for (const auto& sp : cs.ToPolygons()) {
                Polygon2 p;
                for (auto v : sp) p.push_back({(float)v.x, (float)v.y});
                if (p.size() >= 3) out.push_back(p);
            }
            return out;
        }
        manifold::Polygons polys;
        for (const Polygon2& l : shapeLoops(*src, all)) {
            manifold::SimplePolygon sp;
            for (Vector2 p : l) sp.push_back({p.x, p.y});
            polys.push_back(sp);
        }
        manifold::CrossSection cs(polys, manifold::CrossSection::FillRule::EvenOdd);
        cs = cs.Offset(s.w, manifold::CrossSection::JoinType::Round, 2.0, 64);
        std::vector<Polygon2> out;
        for (const auto& sp : cs.ToPolygons()) {
            Polygon2 p;
            for (auto v : sp) p.push_back({(float)v.x, (float)v.y});
            if (p.size() >= 3) out.push_back(p);
        }
        return out;
    }
    if (!shapeClosed(s) && s.type == ShapeType::Polyline) return {shapeOutline(s)};
    return {shapeOutline(s)};
}

void translateShape(Shape& s, Vector2 d) {
    // Moving by hand wins over position formulas (sizes keep theirs).
    for (auto it = s.exprs.begin(); it != s.exprs.end();) {
        const std::string& k = it->first;
        bool pos = k == "x" || k == "y" || k == "x2" || k == "y2" || (k.size() > 1 && k[0] == 'p' && std::isdigit((unsigned char)k[1]));
        it = pos ? s.exprs.erase(it) : std::next(it);
    }
    s.pos  = Vector2Add(s.pos, d);
    s.pos2 = Vector2Add(s.pos2, d);
    for (Vector2& p : s.pts) p = Vector2Add(p, d);
}

Vector3 userAxis(int axis) {
    if (axis == 0) return {1, 0, 0};
    if (axis == 1) return {0, 0, -1};
    return {0, 1, 0};
}

Vector3 toUser(Vector3 w)   { return {w.x, flipped(w.z), w.y}; }
Vector3 fromUser(Vector3 u) { return {u.x, u.z, flipped(u.y)}; }

bool dimPoint(const Feature& sketch, int shapeId, int pt, Vector2& out) {
    if (shapeId == 0) { out = {0, 0}; return true; }
    for (const Shape& s : sketch.shapes)
        if (s.id == shapeId) {
            std::vector<Vector2> k = shapeKeyPoints(s);
            if (pt < 0 || pt >= (int)k.size()) return false;
            out = k[pt];
            return true;
        }
    return false;
}

void applySketchDims(Feature& sketch) {
    for (const SketchDim& d : sketch.dims) {
        Vector2 a, b;
        if (!dimPoint(sketch, d.shapeA, d.ptA, a) || !dimPoint(sketch, d.shapeB, d.ptB, b)) continue;
        Vector2 want = {a.x + d.dx, a.y + d.dy};
        Vector2 move = Vector2Subtract(want, b);
        if (Vector2Length(move) < 1e-6f) continue;
        for (Shape& s : sketch.shapes)
            if (s.id == d.shapeB) {
                // a plain shift, keeping the shape's own formulas for sizes
                switch (s.type) {
                case ShapeType::Polyline: for (Vector2& p : s.pts) p = Vector2Add(p, move); break;
                default: s.pos = Vector2Add(s.pos, move); s.pos2 = Vector2Add(s.pos2, move); break;
                }
            }
    }
}

std::vector<Vector2> shapeKeyPoints(const Shape& s) {
    switch (s.type) {
    case ShapeType::Rect:
        return {s.pos, {s.pos.x + s.w, s.pos.y}, {s.pos.x + s.w, s.pos.y + s.h}, {s.pos.x, s.pos.y + s.h},
                {s.pos.x + s.w / 2, s.pos.y + s.h / 2}};
    case ShapeType::Circle: return {s.pos};
    case ShapeType::Slot:   return {s.pos, s.pos2};
    case ShapeType::Text:   return {s.pos};
    case ShapeType::Offset: return {};
    case ShapeType::Polygon: {
        Shape t = s;
        t.radius = 0;
        std::vector<Vector2> pts = shapeOutline(t);
        pts.push_back(s.pos);
        return pts;
    }
    case ShapeType::Gear: return {s.pos};
    case ShapeType::Ellipse: {
        float a = s.rotation * DEG2RAD;
        Vector2 u = {std::cos(a) * s.w / 2, std::sin(a) * s.w / 2}, v = {-std::sin(a) * s.h / 2, std::cos(a) * s.h / 2};
        return {s.pos, Vector2Add(s.pos, u), Vector2Subtract(s.pos, u), Vector2Add(s.pos, v), Vector2Subtract(s.pos, v)};
    }
    case ShapeType::Polyline: return s.pts;
    }
    return {};
}

// ---------------------------------------------------------------------------
// Document
// ---------------------------------------------------------------------------
const Component* Document::componentOf(int body) const {
    for (const Component& c : components)
        if (std::find(c.bodies.begin(), c.bodies.end(), body) != c.bodies.end()) return &c;
    return nullptr;
}

Component* Document::component(int id) {
    for (Component& c : components)
        if (c.id == id) return &c;
    return nullptr;
}

int Document::heldFrom(int after) const {
    if (after <= 0) return 0;
    const int i = indexOf(after);
    return i < 0 ? (int)features.size() : i + 1;  // (that step is gone: from the end)
}

std::vector<int> Document::inside(const Component& c) const {
    std::vector<int> out = c.bodies, open = {c.id};
    std::set<int> seen = {c.id};
    while (!open.empty()) {
        const int id = open.back();
        open.pop_back();
        for (const Component& k : components)
            if (k.parent == id && seen.insert(k.id).second) {
                out.insert(out.end(), k.bodies.begin(), k.bodies.end());
                open.push_back(k.id);
            }
    }
    return out;
}

const Component* Document::outermost(int body) const {
    const Component* c = componentOf(body);
    for (int depth = 0; c && depth < 32; depth++) {
        const Component* up = c->parent >= 0 ? component(c->parent) : nullptr;
        if (!up) break;
        c = up;
    }
    return c;
}

std::vector<int> Document::mates(int body, int at) const {
    const Component* best = nullptr;
    const Component* c = componentOf(body);
    for (int depth = 0; c && depth < 32; depth++) {  // the outermost one that holds at that step already
        if (!c->after || heldFrom(c->after) <= at) best = c;
        c = c->parent >= 0 ? component(c->parent) : nullptr;
    }
    return best ? inside(*best) : std::vector<int>{body};
}

std::vector<int> Document::together(int body, int at) const {
    std::vector<int> out = mates(body, at);
    if (rigidGroups.empty()) return out;
    auto has = [&](int b) { return std::find(out.begin(), out.end(), b) != out.end(); };
    for (bool more = true; more;) {
        more = false;
        for (const RigidGroup& g : rigidGroups) {
            if (g.off || std::none_of(g.bodies.begin(), g.bodies.end(), has) || heldFrom(g.after) > at) continue;
            for (int b : g.bodies)
                if (!has(b))
                    for (int m : mates(b, at)) if (!has(m)) { out.push_back(m); more = true; }
        }
    }
    return out;
}

bool Document::sameComponent(int a, int b) const {
    if (a == b) return true;
    const Component* c = outermost(a);
    return c && c == outermost(b);
}

bool Document::sameUnit(int a, int b, int at) const {
    if (a == b) return true;
    if (rigidGroups.empty() && !componentOf(a)) return false;
    const std::vector<int> all = together(a, at);
    return std::find(all.begin(), all.end(), b) != all.end();
}

RigidGroup* Document::group(int id) {
    for (RigidGroup& g : rigidGroups)
        if (g.id == id) return &g;
    return nullptr;
}

int Document::maxBody(int exceptId) const {
    int m = 1;
    for (const Feature& f : features) {
        if (f.id == exceptId || f.type == FeatureType::Sketch || f.type == FeatureType::Construct) continue;
        m = std::max({m, f.body, f.type == FeatureType::Move ? f.copyBody : 0});
        if (f.type == FeatureType::Split) m = std::max({m, f.combineOp == 0 ? f.sourceId : 0, f.pegKind == 1 ? f.pegBody : 0});
        for (int b : f.copyBodies) m = std::max(m, b);
        for (const LinkPart& p : f.parts) m = std::max(m, p.body);
    }
    return m;
}

void dropFromStudy(StressStudy& st, int body) {
    const auto on = [&](const StressFace& q) { return (q.body < 0 ? st.body : q.body) == body; };
    auto drop = [&](auto& items) {
        for (int i = (int)items.size() - 1; i >= 0; i--) {
            auto& f = items[i].faces;
            f.erase(std::remove_if(f.begin(), f.end(), on), f.end());
            if (f.empty()) items.erase(items.begin() + i);
        }
    };
    const bool first = st.body == body;
    drop(st.holds);
    drop(st.loads);
    drop(st.warm);
    st.probes.erase(std::remove_if(st.probes.begin(), st.probes.end(), on), st.probes.end());
    if (on(st.dropSpot)) { st.dropSpot = {}; if (st.dropOn == 6) st.dropOn = 0; }
    st.touches.erase(std::remove_if(st.touches.begin(), st.touches.end(), [&](const StressTouch& t) { return t.a == body || t.b == body; }), st.touches.end());
    st.more.erase(std::remove_if(st.more.begin(), st.more.end(), [&](const StressPart& p) { return p.body == body; }), st.more.end());
    if (!first) return;
    if (st.more.empty()) { st.body = -1; return; }
    const StressPart next = st.more[0];
    auto own = [&](StressFace& f) { if (f.body == next.body) f.body = -1; };
    for (StressHold& h : st.holds) for (StressFace& f : h.faces) own(f);
    for (StressLoad& l : st.loads) for (StressFace& f : l.faces) own(f);
    for (StressHeat& w : st.warm) for (StressFace& f : w.faces) own(f);
    for (StressFace& f : st.probes) own(f);
    own(st.dropSpot);
    st.body = next.body;
    st.material = next.material;
    st.more.erase(st.more.begin());
}

void forgetBodies(Document& doc, const std::set<int>& gone) {
    if (gone.empty()) return;
    const auto is = [&](int b) { return gone.count(b) > 0; };
    auto drop = [&](auto& list, const auto& which) { list.erase(std::remove_if(list.begin(), list.end(), which), list.end()); };
    const auto on = [&](const auto& f) { return is(f.body); };
    for (int b : gone) {
        doc.bodyNames.erase(b);
        doc.bodyColors.erase(b);
        if (b == 1) doc.color = {0, 0, 0, 0};
        doc.hiddenBodies.erase(b);
        doc.render.materials.erase(b);
        doc.render.tweaks.erase(b);
        dropFromStudy(doc.stress, b);
    }
    drop(doc.render.faces, on);
    drop(doc.render.decals, on);
    drop(doc.okTouch, [&](const std::pair<int, int>& p) { return is(p.first) || is(p.second); });
    for (Component& c : doc.components) if (!c.inserted) drop(c.bodies, is);
    for (RigidGroup& g : doc.rigidGroups) drop(g.bodies, is);
    for (int i = 0; i < doc.sheetCount(); i++) {
        drop(doc.sheet(i).balloons, on);
        for (int b : gone) doc.sheet(i).partMaterials.erase(b);
    }
}

void forgetUnusedBodies(const Document& before, Document& now) {
    std::set<int> gone;
    for (int b = now.maxBody() + 1; b <= before.maxBody(); b++) gone.insert(b);
    forgetBodies(now, gone);
}

void ownCopies(const Document& doc, Feature& f) {
    int next = doc.maxBody();
    if (f.copyBody > 0) f.copyBody = ++next;
    for (int& b : f.copyBodies) b = ++next;
}

void syncComponents(Document& doc) {
    std::vector<Component>& list = doc.components;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Component& c) { return c.inserted && !doc.find(c.id); }), list.end());
    for (const Feature& f : doc.features) {
        if (f.type != FeatureType::Import || f.cut || f.linkPath.empty()) continue;
        Component* c = doc.component(f.id);
        if (!c) {
            list.push_back({f.id, f.name, {}, false, true, 0, {}, -1});
            c = &list.back();
        }
        c->inserted = true;
        c->bodies.clear();
        for (const LinkPart& p : f.parts) c->bodies.push_back(p.body);
        if (c->bodies.empty()) c->bodies.push_back(std::max(1, f.body));
    }
    // a body is in one component only, and an inserted design keeps its own
    std::set<int> taken;
    for (int own = 1; own >= 0; own--)
        for (Component& c : list) {
            if (c.inserted != (own == 1)) continue;
            c.bodies.erase(std::remove_if(c.bodies.begin(), c.bodies.end(), [&](int b) { return !taken.insert(b).second; }), c.bodies.end());
        }
    for (Component& c : list) {  // one that holds itself, or lies in something that is gone, stands on its own
        int up = c.parent;
        for (int depth = 0; up >= 0 && depth < 32 && up != c.id; depth++) { const Component* k = doc.component(up); up = k ? k->parent : -1; }
        if (up >= 0 || !doc.component(c.parent)) c.parent = -1;
    }
    std::set<int> hollow;
    for (const Component& c : list) if (doc.inside(c).empty()) hollow.insert(c.id);
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Component& c) { return hollow.count(c.id) > 0; }), list.end());
    doc.rigidGroups.erase(std::remove_if(doc.rigidGroups.begin(), doc.rigidGroups.end(), [](const RigidGroup& g) { return g.bodies.size() < 2; }), doc.rigidGroups.end());
}

int Document::indexOf(int id) const {
    for (size_t i = 0; i < features.size(); i++)
        if (features[i].id == id) return (int)i;
    return -1;
}

Feature* Document::find(int id) {
    int i = indexOf(id);
    return i >= 0 ? &features[i] : nullptr;
}

const Feature* Document::find(int id) const {
    int i = indexOf(id);
    return i >= 0 ? &features[i] : nullptr;
}

std::string Document::newName(FeatureType t) const {
    const char* base = t == FeatureType::Sketch ? "Sketch" : t == FeatureType::Extrude ? "Extrude"
                     : t == FeatureType::Revolve ? "Revolve" : t == FeatureType::Pattern ? "Pattern"
                     : t == FeatureType::Loft ? "Loft" : t == FeatureType::Hole ? "Hole" : t == FeatureType::Sweep ? "Sweep" : t == FeatureType::EdgeFillet ? "Fillet" : t == FeatureType::BodyShell ? "Shell" : t == FeatureType::Move ? "Move" : t == FeatureType::Thread ? "Thread" : t == FeatureType::Combine ? "Combine" : t == FeatureType::Joint ? "Joint" : t == FeatureType::Import ? "Mesh" : t == FeatureType::Split ? "Split" : t == FeatureType::Scale ? "Scale" : t == FeatureType::LayFlat ? "LayFlat" : t == FeatureType::PressPull ? "PressPull" : t == FeatureType::Coil ? "Coil" : t == FeatureType::Rib ? "Rib" : t == FeatureType::SheetMetal ? "Sheet" : t == FeatureType::Flange ? "Flange" : t == FeatureType::Bend ? "Bend" : t == FeatureType::Construct ? "Plane" : t == FeatureType::Remove ? "Remove" : t == FeatureType::DeleteFace ? "DeleteFace" : t == FeatureType::Draft ? "Draft" : t == FeatureType::Thicken ? "Thicken" : t == FeatureType::Emboss ? "Emboss" : t == FeatureType::SplitFace ? "SplitFace" : t == FeatureType::ReplaceFace ? "ReplaceFace" : t == FeatureType::Web ? "Web" : t == FeatureType::Bounding ? "Bounding" : t == FeatureType::Unfold ? "Unfold" : t == FeatureType::Refold ? "Refold" : t == FeatureType::FitGap ? "Room" : "Mirror";
    int n = 1;
    for (const Feature& f : features)
        if (f.type == t) n++;
    // (after a step was deleted the next number can belong to a later one)
    while (std::any_of(features.begin(), features.end(), [&](const Feature& f) { return f.name == base + std::to_string(n); })) n++;
    return std::string(base) + std::to_string(n);
}

std::string Document::newName(ConKind k) const {
    const std::string base = con::baseName(k);
    for (int n = 1;; n++) {
        bool taken = false;
        for (const Feature& f : features) taken = taken || f.name == base + std::to_string(n);
        if (!taken) return base + std::to_string(n);
    }
}

static void capRange(const Feature& f, float& lo, float& hi) {
    float d = f.distance;
    if (f.symmetric) { lo = -std::fabs(d); hi = std::fabs(d); }
    else {
        const float other = f.twoSides ? (d < 0 ? f.distance2 : -f.distance2) : 0.0f;
        lo = std::min(other, d);
        hi = std::max(other, d);
    }
    lo += f.startOffset;
    hi += f.startOffset;
}

int findCapFace(const Document& doc, Vector3 point, Vector3 normal, int& cap, int owner) {
    for (const Feature& f : doc.features) {
        if (f.type != FeatureType::Extrude || f.extent || f.suppressed || (owner >= 0 && f.id != owner)) continue;
        const Feature* sk = doc.find(f.sketchId);
        if (!sk) continue;
        if (std::fabs(Vector3DotProduct(Vector3Normalize(normal), sk->plane.n)) < 0.999f) continue;
        float h = Vector3DotProduct(Vector3Subtract(point, sk->plane.origin), sk->plane.n);
        float lo, hi;
        capRange(f, lo, hi);
        if (std::fabs(h - hi) < 0.01f) { cap = 1; return f.id; }
        if (std::fabs(h - lo) < 0.01f) { cap = 0; return f.id; }
    }
    return -1;
}

void attachPlane(const Document& doc, Feature& s) {
    if (s.type != FeatureType::Sketch || s.attachFeature < 0 || s.planeTilt != 0) return;
    const Feature* f = doc.find(s.attachFeature);
    if (!f || f->type != FeatureType::Extrude || f->extent) return;  // (one without a fixed length: buildModel finds its end)
    const Feature* base = doc.find(f->sketchId);
    if (!base) return;
    float lo, hi;
    capRange(*f, lo, hi);
    Vector3 point = Vector3Add(base->plane.origin, Vector3Scale(base->plane.n, s.attachCap ? hi : lo));
    s.plane.origin = Vector3Scale(s.plane.n, Vector3DotProduct(point, s.plane.n) + s.planeOffset);
}

void updateAttachedPlanes(Document& doc) {
    for (Feature& s : doc.features)
        if (s.edges.empty() || s.edges[0].names.empty()) attachPlane(doc, s);
}

// Inside and not touching: every point of `inner` is inside `outer` and clear of its sides.
static bool strictlyInside(const Polygon2& inner, const Polygon2& outer) {
    if (!polygonInsidePolygon(inner, outer)) return false;
    for (Vector2 p : inner)
        for (size_t k = 0; k < outer.size(); k++) {
            Vector2 a = outer[k], ab = Vector2Subtract(outer[(k + 1) % outer.size()], a);
            float t = Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / fmaxf(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
            if (Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t))) < 2e-3f) return false;
        }
    return true;
}

std::string toBase64(const std::string& in) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    for (size_t i = 0; i < in.size(); i += 3) {
        unsigned v = (unsigned char)in[i] << 16;
        if (i + 1 < in.size()) v |= (unsigned char)in[i + 1] << 8;
        if (i + 2 < in.size()) v |= (unsigned char)in[i + 2];
        out.push_back(t[(v >> 18) & 63]);
        out.push_back(t[(v >> 12) & 63]);
        out.push_back(i + 1 < in.size() ? t[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < in.size() ? t[v & 63] : '=');
    }
    return out;
}

std::string fromBase64(const std::string& in) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    unsigned buf = 0;
    int bits = 0;
    for (char c : in) {
        int v = val(c);
        if (v < 0) continue;
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((char)((buf >> bits) & 0xFF));
        }
    }
    return out;
}

// Screw holes sized for 3D printing (a little looser than machining tables): M2 .. M20.
const char* const kScrewNames[kScrewCount] = {"M2", "M2.5", "M3", "M4", "M5", "M6", "M8", "M10", "M12", "M16", "M20"};
static const float kScrewD[kScrewCount]    = {2, 2.5f, 3, 4, 5, 6, 8, 10, 12, 16, 20};
static const float kScrewP[kScrewCount]    = {0.4f, 0.45f, 0.5f, 0.7f, 0.8f, 1, 1.25f, 1.5f, 1.75f, 2, 2.5f};  // ISO coarse pitch
static const float kFree[kScrewCount]      = {2.4f, 2.9f, 3.4f, 4.5f, 5.5f, 6.6f, 9.0f, 11.0f, 13.5f, 17.5f, 22.0f};      // clearance
static const float kBoreD[kScrewCount]     = {4.4f, 5.1f, 6.2f, 7.8f, 9.4f, 11.0f, 14.0f, 17.0f, 19.0f, 25.0f, 31.0f};    // socket head + room
static const float kBoreH[kScrewCount]     = {2.3f, 2.8f, 3.3f, 4.3f, 5.3f, 6.3f, 8.3f, 10.4f, 12.4f, 16.4f, 20.5f};
static const float kSinkD[kScrewCount]     = {4.7f, 5.8f, 7.0f, 9.3f, 11.5f, 13.7f, 18.2f, 22.8f, 27.3f, 34.1f, 40.9f};   // flat head, 90 degrees
static const float kInsertD[kScrewCount]   = {3.2f, 3.6f, 4.0f, 5.6f, 6.4f, 8.0f, 9.7f};    // heat-set inserts, up to M8
static const float kInsertH[kScrewCount]   = {4.5f, 5.1f, 6.2f, 8.6f, 10.0f, 13.2f, 13.2f};
static const float kNutW[kScrewCount]      = {4.2f, 5.2f, 5.7f, 7.2f, 8.2f, 10.2f, 13.3f, 17.3f, 19.3f, 24.4f, 30.4f};      // across the flats of a nut + room
static const float kNutH[kScrewCount]      = {1.9f, 2.3f, 2.7f, 3.5f, 5.0f, 5.5f, 7.1f, 8.7f, 11.1f, 15.1f, 18.3f};       // how high it is + room
static const float kTap[kScrewCount]       = {1.7f, 2.1f, 2.5f, 3.3f, 4.2f, 5.0f, 6.8f, 8.5f, 10.2f, 14.0f, 17.5f};       // screw cuts its own thread

bool   screwHasInsert(int screw) { return screw >= 0 && screw < kScrewCount && kInsertD[screw] > 0; }
double threadDepth(double pitch) { return 0.5413 * pitch; }  // 5/8 of the sharp-V height: 60 degree flanks

void applyHoleHead(Feature& f, int type) {
    f.holeType = type;
    if (type == 0 || f.holeScrew < 0 || f.holeScrew >= kScrewCount) return;
    f.holeD2 = type == 1 ? kBoreD[f.holeScrew] : type == 3 ? kNutW[f.holeScrew] : kSinkD[f.holeScrew];
    f.exprs.erase("holeD2");
    if (type == 2) return;
    f.holeDepth2 = type == 3 ? kNutH[f.holeScrew] : kBoreH[f.holeScrew];
    f.exprs.erase("holeDepth2");
}

void applyHolePreset(Feature& f, int screw, int kind) {
    if (screw < 0 || screw >= kScrewCount) return;
    if (kind == 3 && !screwHasInsert(screw)) kind = 0;
    f.holeScrew = screw;
    f.holeKind  = kind;
    f.holeType  = kind == 1 ? 1 : kind == 2 ? 2 : 0;
    f.holeDia   = kind == 3 ? kInsertD[screw] : kind == 4 ? kTap[screw] : kind == kHoleThread ? kScrewD[screw] : kFree[screw];
    f.holeD2    = kind == 1 ? kBoreD[screw] : kind == 2 ? kSinkD[screw] : f.holeD2;
    f.holeDepth2 = kind == 1 ? kBoreH[screw] : f.holeDepth2;
    if (kind == 3) { f.holeThrough = false; f.distance = kInsertH[screw]; }
    if (kind == kHoleThread) {
        f.pitch     = kScrewP[screw];
        f.clearance = std::clamp(std::round(f.pitch * 4) / 20, 0.1f, 0.3f);  // a fifth of the pitch: a fine thread has less to give away
        f.exprs.erase("pitch");
        f.exprs.erase("clearance");
    }
    for (const char* k : {"holeDia", "holeD2", "holeDepth2", "distance"}) f.exprs.erase(k);
}

float& holeOff(Feature& f, int k, int edge) {
    if (k > 0 && k <= (int)f.holeMore.size()) return edge ? f.holeMore[k - 1].off2 : f.holeMore[k - 1].off1;
    return edge ? f.holeOff2 : f.holeOff1;
}

std::string holeOffKey(const Feature& f, int k, int edge) {
    const std::string key = edge ? "holeOff2" : "holeOff1";
    return k > 0 && k <= (int)f.holeMore.size() ? key + "@" + std::to_string(f.holeMore[k - 1].shapeId) : key;
}

void removeHole(Document& doc, Feature& f, int k) {
    if (f.holeMore.empty() || k < 0 || k >= holeCount(f)) return;
    const int own = ownSketch(doc, f), shape = holeShape(f, k);
    for (int e = 0; e < 2; e++) {
        f.exprs.erase(holeOffKey(f, k, e));
        if (k > 0) continue;
        if (auto it = f.exprs.find(holeOffKey(f, 1, e)); it != f.exprs.end()) {  // the next one becomes the first
            const std::string formula = it->second;
            f.exprs.erase(it);
            f.exprs[holeOffKey(f, 0, e)] = formula;
        }
    }
    if (k == 0) {
        f.shapeId  = f.holeMore[0].shapeId;
        f.holeOff1 = f.holeMore[0].off1;
        f.holeOff2 = f.holeMore[0].off2;
    }
    f.holeMore.erase(f.holeMore.begin() + std::max(0, k - 1));
    f.holeRound.erase(shape);
    if (Feature* sk = own >= 0 ? doc.find(own) : nullptr)
        sk->shapes.erase(std::remove_if(sk->shapes.begin(), sk->shapes.end(), [&](const Shape& s) { return s.id == shape; }), sk->shapes.end());
}

size_t shapesPrint(const Feature& sketch) {
    size_t h = sketch.shapes.size() * 131 + (size_t)sketch.id * 1000003;
    auto add = [&](size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    auto num = [&](float v) { add(std::hash<float>{}(v)); };
    auto text = [&](const std::string& t) { add(std::hash<std::string>{}(t)); };
    for (const Shape& s : sketch.shapes) {
        add((size_t)s.id); add((size_t)s.type); add((s.closed ? 1 : 0) + (s.construction ? 2 : 0) + (s.spline ? 4 : 0));
        num(s.pos.x); num(s.pos.y); num(s.pos2.x); num(s.pos2.y); num(s.w); num(s.h); num(s.diameter);
        add((size_t)s.sides); num(s.starInner); num(s.rotation); num(s.radius); add((size_t)s.sourceShape);
        text(s.text); text(s.font);
        add(s.pts.size());
        for (Vector2 p : s.pts) { num(p.x); num(p.y); }
        for (float b : s.bulges) num(b);
    }
    return h;
}

std::vector<Vector2> fillTriangles(const Polygon2& outer, const std::vector<Polygon2>& holes) {
    manifold::Polygons loops;
    auto add = [&](const Polygon2& p) {
        manifold::SimplePolygon q;
        for (Vector2 v : p) q.push_back({v.x, v.y});
        loops.push_back(std::move(q));
    };
    add(outer);
    for (const Polygon2& h : holes) add(h);
    // even-odd: it doesn't matter which way round the loops go
    loops = manifold::CrossSection(loops, manifold::CrossSection::FillRule::EvenOdd).ToPolygons();
    std::vector<Vector2> points, out;
    for (const auto& l : loops)
        for (auto v : l) points.push_back({(float)v.x, (float)v.y});
    for (auto t : manifold::Triangulate(loops))
        for (int k = 0; k < 3; k++) out.push_back(points[t[k]]);
    return out;
}

bool regionFor(const Feature& sketch, int shapeId, Polygon2& outer, std::vector<Polygon2>& holes) {
    const Shape* target = nullptr;
    for (const Shape& s : sketch.shapes)
        if (s.id == shapeId) target = &s;
    const SketchRegion* region = target ? nullptr : findRegion(sketch, shapeId);
    if (region) target = &region->shape;
    if (!target || !isProfile(*target)) return false;
    holes.clear();
    if (target->type == ShapeType::Text) {
        // Text: all its loops, filled even-odd.
        std::vector<Polygon2> loops = shapeLoops(*target, sketch.shapes);
        if (loops.empty()) return false;
        outer = loops[0];
        holes.assign(loops.begin() + 1, loops.end());
        return true;
    }
    if (target->type == ShapeType::Offset) {
        // An offset behaves like any closed curve: whatever lies inside it (like the shape it came from) is a hole.
        std::vector<Polygon2> loops = shapeLoops(*target, sketch.shapes);
        if (loops.empty()) return false;
        size_t big = 0;
        for (size_t i = 1; i < loops.size(); i++)
            if (std::fabs(signedArea(loops[i])) > std::fabs(signedArea(loops[big]))) big = i;
        outer = loops[big];
        for (size_t i = 0; i < loops.size(); i++)
            if (i != big) holes.push_back(loops[i]);
    } else {
        outer = shapeOutline(*target);
    }
    // Shapes inside become holes; text inside becomes letter-shaped holes.
    std::vector<Polygon2> inside;
    std::vector<std::vector<Polygon2>> texts;
    for (const Shape& s : sketch.shapes) {
        if (s.id == shapeId || !isProfile(s)) continue;
        if (isMultiLoop(s)) {
            std::vector<Polygon2> loops = shapeLoops(s, sketch.shapes);
            bool all = !loops.empty();
            for (const Polygon2& l : loops)
                if (!polygonInsidePolygon(l, outer)) all = false;
            if (!all) continue;
            if (s.type == ShapeType::Offset && loops.size() == 1) inside.push_back(loops[0]);
            else texts.push_back(loops);
            continue;
        }
        Polygon2 o = shapeOutline(s);
        if (region ? strictlyInside(o, outer) : polygonInsidePolygon(o, outer)) inside.push_back(o);
    }
    // Areas closed by separate lines count too, when they sit clear inside (not sharing a side).
    for (const SketchRegion& r : sketchRegions(sketch)) {
        if (r.shape.id == shapeId || (!region && !r.openOnly)) continue;
        if (strictlyInside(r.shape.pts, outer)) inside.push_back(r.shape.pts);
    }
    std::vector<Rectangle> box;  // a sketch can have hundreds of holes: only compare those whose boxes meet
    for (const Polygon2& p : inside) {
        Vector2 lo = p[0], hi = p[0];
        for (Vector2 v : p) { lo = Vector2Min(lo, v); hi = Vector2Max(hi, v); }
        box.push_back({lo.x, lo.y, hi.x, hi.y});  // (corners, not sizes)
    }
    for (size_t j = 0; j < inside.size(); j++) {
        bool nested = false;
        for (size_t k = 0; k < inside.size() && !nested; k++) {
            if (k == j || box[j].x < box[k].x || box[j].y < box[k].y || box[j].width > box[k].width || box[j].height > box[k].height) continue;
            nested = polygonInsidePolygon(inside[j], inside[k]);
        }
        for (const Polygon2& h : holes)
            if (polygonInsidePolygon(inside[j], h)) nested = true;
        if (!nested) holes.push_back(inside[j]);
    }
    // Text sitting inside one of the holes is already cut away with it.
    for (const auto& loops : texts) {
        bool nested = false;
        for (const Polygon2& h : holes)
            if (polygonInsidePolygon(loops[0], h)) nested = true;
        if (!nested) holes.insert(holes.end(), loops.begin(), loops.end());
    }
    return outer.size() >= 3;
}

bool isOpenCurve(const Feature& sketch, int shapeId) {
    for (const Shape& s : sketch.shapes)
        if (s.id == shapeId) return s.type == ShapeType::Polyline && !s.closed && !s.construction && s.pts.size() >= 2;
    return false;
}

std::vector<int> linesJoined(const Feature& sketch, int shapeId) {
    std::vector<int> all;
    if (!isOpenCurve(sketch, shapeId)) return all;
    std::vector<std::pair<int, Polygon2>> lines;
    for (const Shape& s : sketch.shapes)
        if (isOpenCurve(sketch, s.id)) lines.push_back({s.id, shapeOutline(s)});
    auto on = [](Vector2 p, const Polygon2& line) {
        for (size_t i = 0; i + 1 < line.size(); i++) {
            const Vector2 d = Vector2Subtract(line[i + 1], line[i]);
            const float t = Clamp(Vector2DotProduct(Vector2Subtract(p, line[i]), d) / std::max(Vector2LengthSqr(d), 1e-12f), 0, 1);
            if (Vector2Distance(p, Vector2Add(line[i], Vector2Scale(d, t))) < 2e-3f) return true;
        }
        return false;
    };
    auto touch = [&](const Polygon2& a, const Polygon2& b) {
        return a.size() > 1 && b.size() > 1 && (on(a.front(), b) || on(a.back(), b) || on(b.front(), a) || on(b.back(), a));
    };
    all.push_back(shapeId);
    for (size_t k = 0; k < all.size(); k++) {
        const auto at = std::find_if(lines.begin(), lines.end(), [&](const auto& l) { return l.first == all[k]; });
        for (const auto& [id, line] : lines)
            if (std::find(all.begin(), all.end(), id) == all.end() && touch(at->second, line)) all.push_back(id);
    }
    return all;
}

bool thinRegion(const Feature& sketch, int shapeId, float thickness, Polygon2& outer, std::vector<Polygon2>& holes) {
    if (!isOpenCurve(sketch, shapeId) || thickness <= 1e-4f) return false;
    const Shape* s = nullptr;
    for (const Shape& o : sketch.shapes)
        if (o.id == shapeId) s = &o;
    Polygon2 path = shapeOutline(*s);
    if (path.size() < 2) return false;
    double r = thickness / 2.0;
    // One rectangle per segment (flat ends), a disc at each inner joint (round corners)
    std::vector<manifold::CrossSection> parts;
    for (size_t i = 0; i + 1 < path.size(); i++) {
        Vector2 a = path[i], b = path[i + 1];
        Vector2 d = Vector2Subtract(b, a);
        float len = Vector2Length(d);
        if (len < 1e-6f) continue;
        Vector2 n = {-d.y / len * (float)r, d.x / len * (float)r};
        manifold::SimplePolygon q = {{a.x + n.x, a.y + n.y}, {a.x - n.x, a.y - n.y}, {b.x - n.x, b.y - n.y}, {b.x + n.x, b.y + n.y}};
        manifold::CrossSection c(q, manifold::CrossSection::FillRule::NonZero);
        if (c.Area() < 0) c = manifold::CrossSection(manifold::SimplePolygon(q.rbegin(), q.rend()), manifold::CrossSection::FillRule::NonZero);
        parts.push_back(c);
        if (i > 0) parts.push_back(manifold::CrossSection::Circle(r, 48).Translate({a.x, a.y}));
    }
    if (parts.empty()) return false;
    manifold::CrossSection cs = manifold::CrossSection::BatchBoolean(parts, manifold::OpType::Add);
    std::vector<Polygon2> loops;
    for (const auto& sp : cs.ToPolygons()) {
        Polygon2 p;
        for (auto v : sp) p.push_back({(float)v.x, (float)v.y});
        if (p.size() >= 3) loops.push_back(p);
    }
    if (loops.empty()) return false;
    size_t big = 0;
    for (size_t i = 1; i < loops.size(); i++)
        if (std::fabs(signedArea(loops[i])) > std::fabs(signedArea(loops[big]))) big = i;
    outer = loops[big];
    holes.clear();
    for (size_t i = 0; i < loops.size(); i++)
        if (i != big && signedArea(loops[i]) * signedArea(outer) < 0) holes.push_back(loops[i]);
    return true;
}

bool featureRegion(const Feature& sketch, const Feature& f, Polygon2& outer, std::vector<Polygon2>& holes) {
    if (f.thin > 0 && isOpenCurve(sketch, f.shapeId)) return thinRegion(sketch, f.shapeId, f.thin, outer, holes);
    return regionFor(sketch, f.shapeId, outer, holes);
}

// ---------------------------------------------------------------------------
// Parameters and formulas
// ---------------------------------------------------------------------------
void visitNumbers(Feature& f, const NumberVisitor& fn) {
    fn("distance", f.distance); fn("distance2", f.distance2); fn("startOffset", f.startOffset); fn("thin", f.thin); fn("angle", f.angle); fn("taper", f.taper); fn("twist", f.twist); fn("endScale", f.endScale); fn("wrapRadius", f.wrapRadius); fn("knurl", f.knurl); fn("pipeD", f.pipeD); fn("pipeWall", f.pipeWall);
    fn("endSize", f.endSize); fn("startSize", f.startSize); fn("wall", f.wall);
    fn("spacing", f.spacing); fn("spacing2", f.spacing2); fn("planeOffset", f.planeOffset); fn("planeTilt", f.planeTilt); fn("canvasWidth", f.canvasWidth);
    fn("holeD2", f.holeD2); fn("holeDepth2", f.holeDepth2); fn("holeDia", f.holeDia); fn("holeTip", f.holeTip); fn("holeSink", f.holeSink); fn("holeSkin", f.holeSkin); fn("pegD", f.pegD); fn("pegDeep", f.pegDeep); fn("holeOff1", f.holeOff1); fn("holeOff2", f.holeOff2); fn("edgeSize", f.edgeSize); fn("edgeSize2", f.edgeSize2);
    for (int k = 1; k < holeCount(f); k++)
        for (int e = 0; e < 2; e++) fn(holeOffKey(f, k, e), holeOff(f, k, e));
    fn("offX", f.offX); fn("offY", f.offY);
    fn("moveX", f.move.x); fn("moveY", f.move.y); fn("moveZ", f.move.z);
    fn("turnX", f.turn.x); fn("turnY", f.turn.y); fn("turnZ", f.turn.z);
    fn("pitch", f.pitch); fn("clearance", f.clearance); fn("coilTurns", f.coilTurns); fn("coilWire", f.coilWire);
    fn("sheetThickness", f.sheetThickness); fn("bendRadius", f.bendRadius); fn("kFactor", f.kFactor);
    fn("sheetWidth", f.sheetWidth); fn("widthOff1", f.widthOff1); fn("widthOff2", f.widthOff2); fn("ownRadius", f.ownRadius); fn("hemGap", f.hemGap); fn("loftPull1", f.loftPull1); fn("loftPull2", f.loftPull2);
    fn("cornerGap", f.cornerGap); fn("reliefWidth", f.reliefWidth); fn("reliefDepth", f.reliefDepth); fn("cornerSize", f.cornerSize);
    fn("motionMin", f.motionMin); fn("motionMax", f.motionMax); fn("hingeAngle", f.hingeAngle); fn("linkRatio", f.linkRatio);
    fn("tiltX", f.tiltX); fn("tiltY", f.tiltY); fn("axesTurn", f.axesTurn); fn("screwPitch", f.screwPitch);
    fn("wayMin0", f.wayMin[0]); fn("wayMax0", f.wayMax[0]); fn("wayMin1", f.wayMin[1]); fn("wayMax1", f.wayMax[1]);
    fn("scale", f.scale); fn("meshReduce", f.meshReduce);
}

void visitNumbers(Shape& s, const NumberVisitor& fn) {
    fn("x", s.pos.x); fn("y", s.pos.y); fn("x2", s.pos2.x); fn("y2", s.pos2.y);
    fn("w", s.w); fn("h", s.h); fn("starInner", s.starInner); fn("diameter", s.diameter); fn("radius", s.radius); fn("rotation", s.rotation);
    for (SketchConstraint& c : s.cons)
        if (c.type == ConstraintType::Length) fn("len" + std::to_string(c.seg), c.value);
        else if (c.type == ConstraintType::Angle) fn("ang" + std::to_string(c.seg), c.value);
    for (size_t i = 0; i < s.pts.size(); i++) {
        fn("p" + std::to_string(i) + "x", s.pts[i].x);
        fn("p" + std::to_string(i) + "y", s.pts[i].y);
    }
}

void sizeSphere(Shape& s, float diameter) {
    const Vector2 p = s.pts[0];
    s.diameter = diameter;
    s.pts = {p, {p.x + diameter / 2, p.y + diameter / 2}, {p.x, p.y + diameter}};
}

static bool halfCircle(const Shape& s) {
    if (s.type != ShapeType::Polyline || !s.closed || s.spline || s.pts.size() != 3 || s.bulges.size() < 2) return false;
    const float q = std::tan(PI / 8), r = (s.pts[2].y - s.pts[0].y) / 2;
    return std::fabs(s.bulges[0] - q) < 1e-4f && std::fabs(s.bulges[1] - q) < 1e-4f && (s.bulges.size() < 3 || s.bulges[2] == 0) &&
           std::fabs(s.pts[2].x - s.pts[0].x) < 1e-4f && std::fabs(s.pts[1].x - s.pts[0].x - r) < 1e-3f && std::fabs(s.pts[1].y - s.pts[0].y - r) < 1e-3f;
}

void sizeChanged(Shape& s, float w, float h, float diameter) {
    if (s.type == ShapeType::Polyline && s.diameter != diameter && halfCircle(s)) sizeSphere(s, s.diameter);
    if (!s.centred) return;
    if (s.type == ShapeType::Rect) {  // the middle stays where it is
        if (!s.exprs.count("x")) s.pos.x -= (s.w - w) / 2;
        if (!s.exprs.count("y")) s.pos.y -= (s.h - h) / 2;
    }
    if (s.type == ShapeType::Circle && !s.exprs.count("y")) s.pos.y += (s.diameter - diameter) / 2;
}

Shape* primitiveShape(Document& doc, const Feature& f) {
    if (f.primitive < 1 || f.primitive > 5 || f.type != (f.primitive == 3 || f.primitive == 4 ? FeatureType::Revolve : FeatureType::Extrude)) return nullptr;
    Feature* sk = doc.find(f.sketchId);
    if (!sk || sk->type != FeatureType::Sketch || sk->shapes.size() != 1 || !sk->rules.empty() || !sk->dims.empty()) return nullptr;
    Shape& s = sk->shapes[0];
    if (s.id != f.shapeId || s.construction || f.thin > 0) return nullptr;
    if (f.type == FeatureType::Revolve && (f.axis != 1 || f.conId >= 0)) return nullptr;
    if (f.primitive == 1) return s.type == ShapeType::Rect ? &s : nullptr;
    if (f.primitive == 3) return halfCircle(s) ? &s : nullptr;
    return s.type == ShapeType::Circle && (f.primitive != 5 || f.shell) ? &s : nullptr;
}

// Row by row, the matrix of turning about X, then Y, then Z
static void turnMatrix(Vector3 turn, double m[3][3]) {
    const double a = turn.x * PI / 180, b = turn.y * PI / 180, c = turn.z * PI / 180;
    const double sa = std::sin(a), ca = std::cos(a), sb = std::sin(b), cb = std::cos(b), sc = std::sin(c), cc = std::cos(c);
    const double r[3][3] = {{cc * cb, cc * sb * sa - sc * ca, cc * sb * ca + sc * sa}, {sc * cb, sc * sb * sa + cc * ca, sc * sb * ca - cc * sa}, {-sb, cb * sa, cb * ca}};
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) m[i][k] = r[i][k];
}

Vector3 turnedBy(Vector3 v, Vector3 turn) {
    double m[3][3];
    turnMatrix(turn, m);
    return {(float)(m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z), (float)(m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z), (float)(m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z)};
}

Vector3 turnMore(Vector3 turn, int axis, float deg) {
    auto tidy = [](double d) { d = std::round(std::remainder(d, 360.0) * 1000) / 1000; return (float)(d == -180 ? 180 : d + 0.0); };
    float* own = axis == 0 ? &turn.x : axis == 1 ? &turn.y : &turn.z;
    // turning about Z comes last, and an axis that is the only one turned about stays the only one
    if (axis == 2 || (turn.y == 0 && turn.z == 0 && axis == 0) || (turn.x == 0 && turn.z == 0 && axis == 1)) { *own = tidy((double)*own + deg); return turn; }
    double now[3][3], more[3][3], m[3][3] = {};
    turnMatrix(turn, now);
    turnMatrix({axis == 0 ? deg : 0.0f, axis == 1 ? deg : 0.0f, 0.0f}, more);
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) m[i][k] += more[i][j] * now[j][k];
    double b = std::asin(std::clamp(-m[2][0], -1.0, 1.0)), a, c;
    if (std::fabs(m[2][0]) < 0.999999) { a = std::atan2(m[2][1], m[2][2]); c = std::atan2(m[1][0], m[0][0]); }
    else { a = 0; c = std::atan2(-m[0][1], m[1][1]); }  // straight up or down: X and Z turn about the same line
    return {tidy(a * 180 / PI), tidy(b * 180 / PI), tidy(c * 180 / PI)};
}

int ownSketch(const Document& doc, const Feature& f) {
    if (!(f.type == FeatureType::Hole ? f.holePlaced : f.primitive > 0)) return -1;
    const Feature* sk = doc.find(f.sketchId);
    if (!sk || sk->type != FeatureType::Sketch || !sk->hidden) return -1;
    for (const Feature& o : doc.features) {
        if (o.id == f.id) continue;
        if (o.sketchId == sk->id || o.sketchId2 == sk->id) return -1;
        for (auto [s, shape] : o.loftMore) if (s == sk->id) return -1;
        for (auto [s, shape] : o.loftRails) if (s == sk->id) return -1;
        for (const ConRef& r : o.conRefs) if (!r.onPart() && r.kind != ConRef::None && r.id == sk->id) return -1;
    }
    return sk->id;
}

int ownPlane(const Document& doc, int sketchId) {
    const Feature* sk = doc.find(sketchId);
    if (!sk || sk->planeName != kRoundPlane) return -1;
    const Feature* plane = doc.find(sk->conId);
    if (!plane || plane->type != FeatureType::Construct || plane->conKind != ConKind::TangentPlane || !plane->hidden) return -1;
    for (const Feature& o : doc.features)
        if (o.id != sketchId && o.id != plane->id && builtFrom(o, *plane)) return -1;
    return plane->id;
}

void deleteStep(Document& doc, int id) {
    const int idx = doc.indexOf(id);
    if (idx < 0) return;
    const Document before = doc;
    struct Tidy { const Document& was; Document& now; ~Tidy() { dropGoneNumbers(was, now); forgetUnusedBodies(was, now); } } tidy{before, doc};  // (at every return)
    const bool isSketch = doc.features[idx].type == FeatureType::Sketch;
    const int own = ownSketch(doc, doc.features[idx]), from = isSketch ? -1 : doc.features[idx].sketchId;
    const int plane = ownPlane(doc, isSketch ? id : own);
    doc.features.erase(doc.features.begin() + idx);
    // the sketch it was made from shows again when nothing else uses it: otherwise there is nothing left to see
    if (Feature* sk = doc.find(from); sk && from != own && std::none_of(doc.features.begin(), doc.features.end(), [&](const Feature& o) { return o.sketchId == from || o.sketchId2 == from; })) sk->hidden = false;
    for (int gone : {own, plane})
        if (int at = doc.indexOf(gone); gone >= 0 && at >= 0) doc.features.erase(doc.features.begin() + at);
    if (!isSketch) return;
    // Features built from this sketch can't exist without it.
    for (size_t i = 0; i < doc.features.size();)
        if (doc.features[i].sketchId == id || doc.features[i].sketchId2 == id) doc.features.erase(doc.features.begin() + i);
        else {
            for (auto* list : {&doc.features[i].loftMore, &doc.features[i].loftRails})  // a loft just loses that one shape or rail
                list->erase(std::remove_if(list->begin(), list->end(), [id](const std::pair<int, int>& p) { return p.first == id; }), list->end());
            i++;
        }
}

bool builtFrom(const Feature& late, const Feature& early) {
    const int id = early.id;
    auto named = [&](const std::vector<EdgeRef>& picks) {
        for (const EdgeRef& e : picks)
            for (const auto& [f1, f2] : e.names)
                if (f1.feature == id || f2.feature == id || f1.source == id || f2.source == id) return true;
        return false;
    };
    if (late.sketchId == id || late.sketchId2 == id || late.attachFeature == id || late.conId == id || late.conId2 == id) return true;
    for (const auto* list : {&late.loftMore, &late.loftRails})
        if (std::any_of(list->begin(), list->end(), [&](const std::pair<int, int>& p) { return p.first == id; })) return true;
    if (std::any_of(late.conRefs.begin(), late.conRefs.end(), [&](const ConRef& r) { return (r.id == id && r.kind != ConRef::Origin && r.kind != ConRef::None); })) return true;
    // (for these, sourceId is a step; for others it is a body)
    if ((late.type == FeatureType::Pattern || late.type == FeatureType::Mirror || isSheetFeature(late.type)) && late.sourceId == id) return true;
    if (late.type == FeatureType::Flange) {
        if (late.edgeOwner == id) return true;
        for (const Feature::SheetEdge& e : late.moreEdges) if (e.owner == id) return true;
    }
    if (named(late.edges)) return true;
    for (const auto& [shape, pick] : late.holeRound) if (named({pick})) return true;
    for (const Shape& s : late.shapes) if (named(s.link) || (!s.link.empty() && s.link[0].sketch == id)) return true;
    return false;
}

std::string moveStep(Document& doc, int id, int to) {
    const int from = doc.indexOf(id);
    if (from < 0 || to < 0 || to >= (int)doc.features.size() || to == from) return "";
    std::vector<Feature> list = doc.features;
    const int own = ownSketch(doc, list[from]), ownAt = doc.indexOf(own);
    const Feature step = list[from];
    if (own >= 0 && ownAt >= 0 && ownAt < from) {  // goes along, right before it
        const Feature sketch = list[ownAt];
        list.erase(list.begin() + from);
        list.erase(list.begin() + ownAt);
        const int at = std::clamp(to > from ? to - 1 : to > ownAt ? to - 1 : to, 0, (int)list.size());
        list.insert(list.begin() + at, step);
        list.insert(list.begin() + at, sketch);
    } else {
        list.erase(list.begin() + from);
        list.insert(list.begin() + to, step);
    }
    for (size_t late = 0; late < list.size(); late++)  // everything still comes after what it is made from
        for (size_t k = late + 1; k < list.size(); k++)
            if (builtFrom(list[late], list[k]) && doc.indexOf(list[k].id) < doc.indexOf(list[late].id))
                return list[late].name + " is made from " + list[k].name + ", so it has to come after it";
    doc.features = std::move(list);
    return "";
}

std::string moveSteps(Document& doc, const std::vector<int>& ids, int gap) {
    const int n = (int)doc.features.size();
    std::set<int> moving(ids.begin(), ids.end());
    for (int id : ids)  // (a sketch that only this step uses goes along)
        if (const Feature* f = doc.find(id)) if (const int own = ownSketch(doc, *f); own >= 0) moving.insert(own);
    gap = std::clamp(gap, 0, n);
    std::vector<Feature> list, take;
    int at = 0;
    for (int i = 0; i < n; i++) {
        if (moving.count(doc.features[i].id)) { take.push_back(doc.features[i]); continue; }
        if (i < gap) at++;
        list.push_back(doc.features[i]);
    }
    if (take.empty()) return "";
    const int before = at > 0 ? list[at - 1].id : -1, after = at < (int)list.size() ? list[at].id : -1;
    list.insert(list.begin() + at, take.begin(), take.end());
    for (size_t late = 0; late < list.size(); late++)  // everything still comes after what it is made from
        for (size_t k = late + 1; k < list.size(); k++)
            if (builtFrom(list[late], list[k]) && doc.indexOf(list[k].id) < doc.indexOf(list[late].id))
                return list[late].name + " is made from " + list[k].name + ", so it has to come after it";
    for (StepGroup& g : doc.groups) {
        const bool whole = std::all_of(g.steps.begin(), g.steps.end(), [&](int s) { return moving.count(s) > 0; });
        if (whole || g.has(before) || g.has(after)) continue;  // still beside one of its own
        g.steps.erase(std::remove_if(g.steps.begin(), g.steps.end(), [&](int s) { return moving.count(s) > 0; }), g.steps.end());
    }
    doc.features = std::move(list);
    tidyGroups(doc);
    return "";
}

int groupOf(const Document& doc, int step) {
    for (size_t g = 0; g < doc.groups.size(); g++) if (doc.groups[g].has(step)) return (int)g;
    return -1;
}

void tidyGroups(Document& doc) {
    if (doc.groups.empty()) return;
    std::set<int> taken;
    for (StepGroup& g : doc.groups) {
        int first = -1, last = -1;
        for (size_t i = 0; i < doc.features.size(); i++)
            if (g.has(doc.features[i].id) && !taken.count(doc.features[i].id)) { if (first < 0) first = (int)i; last = (int)i; }
        g.steps.clear();
        for (int i = first; i >= 0 && i <= last && !taken.count(doc.features[i].id); i++) {
            g.steps.push_back(doc.features[i].id);
            taken.insert(doc.features[i].id);
        }
    }
    doc.groups.erase(std::remove_if(doc.groups.begin(), doc.groups.end(), [](const StepGroup& g) { return g.steps.empty(); }), doc.groups.end());
}

int makeGroup(Document& doc, const std::vector<int>& ids) {
    StepGroup made;
    made.steps = ids;
    for (StepGroup& g : doc.groups)  // groups that are all in it are taken up in it, the others keep the rest
        g.steps.erase(std::remove_if(g.steps.begin(), g.steps.end(), [&](int s) { return made.has(s); }), g.steps.end());
    int number = 1;
    while (std::any_of(doc.groups.begin(), doc.groups.end(), [&](const StepGroup& g) { return g.name == "Group" + std::to_string(number); })) number++;
    made.name = "Group" + std::to_string(number);
    made.id   = doc.nextId++;
    doc.groups.insert(doc.groups.begin(), made);  // (first: it may take what lies between its steps)
    tidyGroups(doc);
    return doc.groups.empty() ? -1 : 0;
}

std::map<std::string, std::string>* exprSlot(Document& doc, const float* p, std::string& key) {
    if (!p) return nullptr;
    for (Feature& f : doc.features) {
        std::map<std::string, std::string>* found = nullptr;
        visitNumbers(f, [&](const std::string& k, float& v) { if (&v == p) { found = &f.exprs; key = k; } });
        if (found) return found;
        for (Shape& s : f.shapes) {
            visitNumbers(s, [&](const std::string& k, float& v) { if (&v == p) { found = &s.exprs; key = k; } });
            if (found) return found;
        }
        for (SketchRule& r : f.rules)
            if (&r.value == p) { key = "value"; return &r.exprs; }
    }
    return nullptr;
}

bool shownFlipped(const Feature& f, const std::string& key) {
    const bool placed = f.type == FeatureType::Move || f.type == FeatureType::Import;
    if (key == "moveZ" || key == "turnZ") return placed;
    if (key == "angle") return placed && f.moveAxis == 2;
    return key == "distance" && (f.type == FeatureType::Split || f.type == FeatureType::SplitFace) && f.moveAxis == 2 && f.conId < 0 && f.splitBy == 0;  // (from a plane: along its normal)
}

bool shownFlipped(const Document& doc, const float* p) {
    if (!p) return false;
    for (const Feature& f : doc.features) {
        if (f.type != FeatureType::Move && f.type != FeatureType::Import && f.type != FeatureType::Split && f.type != FeatureType::SplitFace) continue;
        if (p == &f.move.z) return shownFlipped(f, "moveZ");
        if (p == &f.turn.z) return shownFlipped(f, "turnZ");
        if (p == &f.angle) return shownFlipped(f, "angle");
        if (p == &f.distance) return shownFlipped(f, "distance");
    }
    return false;
}

std::string flippedFormula(const std::string& e) {
    if (e.empty()) return e;
    if (isValidName(e)) return "-" + e;
    if (e[0] == '-' && isValidName(e.substr(1))) return e.substr(1);
    if (e.size() > 3 && e[0] == '-' && e[1] == '(' && e.back() == ')') {  // -( ... ), when those two belong together
        int depth = 0;
        size_t i = 1;
        for (; i < e.size(); i++) {
            depth += e[i] == '(' ? 1 : e[i] == ')' ? -1 : 0;
            if (depth == 0) break;
        }
        if (i + 1 == e.size()) return e.substr(2, e.size() - 3);
    }
    return "-(" + e + ")";
}

void flipNumber(Feature& f, const std::string& key, float& value) {
    value = flipped(value);
    if (auto it = f.exprs.find(key); it != f.exprs.end()) it->second = flippedFormula(it->second);
}

void setUserAxis(Feature& f, int axis) {
    const bool split = f.type == FeatureType::Split || f.type == FeatureType::SplitFace;
    const char* key = split ? "distance" : "angle";
    const bool was = shownFlipped(f, key);
    f.moveAxis = swapUpAxis(axis);
    if (shownFlipped(f, key) == was) return;
    flipNumber(f, key, split ? f.distance : f.angle);
    if (split) f.holeFlip = !f.holeFlip;  // the half on the plus side of the axis stays, whichever axis it is
}

// ---------------------------------------------------------------------------
// Saving / loading (JSON)
// ---------------------------------------------------------------------------
static json vec3(Vector3 v) { return {v.x, v.y, v.z}; }
static json vec2(Vector2 v) { return {v.x, v.y}; }
static Vector3 toVec3(const json& j) { return {j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>()}; }  // (at: a list that is too short is an error, with [] it reads what lies behind it)
static Vector2 toVec2(const json& j) { return {j.at(0).get<float>(), j.at(1).get<float>()}; }
static Color toColor(const json& j) { return {j.at(0).get<unsigned char>(), j.at(1).get<unsigned char>(), j.at(2).get<unsigned char>(), 255}; }

// Picked edges and faces: [a, b, n1, n2, concave, {names, rel}]. Programs from before names read the first five.
static json edgesToJson(const std::vector<EdgeRef>& edges) {
    json es = json::array();
    for (const EdgeRef& e : edges) {
        json je = {vec3(e.a), vec3(e.b), vec3(e.n1), vec3(e.n2)};
        if (e.concave || !e.names.empty() || e.sketch >= 0) je.push_back(e.concave);
        if (e.sketch >= 0) je.push_back({{"sketch", {e.sketch, e.shape, e.line, e.sides}}});
        if (!e.names.empty()) {
            json names = json::array();
            for (const auto& [p, q] : e.names) names.push_back({p.feature, p.source, p.role, q.feature, q.source, q.role});
            je.push_back({{"names", names}, {"rel", {vec3(e.relA), vec3(e.relB), vec3(e.relN1), vec3(e.relN2)}}});
            if (e.alone) je.back()["alone"] = true;
        }
        es.push_back(je);
    }
    return es;
}

static std::vector<EdgeRef> edgesFromJson(const json& es) {
    std::vector<EdgeRef> out;
    for (const json& je : es) {
        EdgeRef e{toVec3(je.at(0)), toVec3(je.at(1)), toVec3(je.at(2)), toVec3(je.at(3)), je.size() > 4 && je[4].is_boolean() && je[4].get<bool>()};
        if (je.size() > 5 && je[5].is_object() && je[5].contains("names") && je[5].contains("rel")) {
            for (const json& n : je[5].at("names"))
                e.names.push_back({{n.at(0).get<int>(), n.at(1).get<int>(), n.at(2).get<std::string>()}, {n.at(3).get<int>(), n.at(4).get<int>(), n.at(5).get<std::string>()}});
            const json& r = je[5].at("rel");
            e.relA = toVec3(r.at(0)); e.relB = toVec3(r.at(1)); e.relN1 = toVec3(r.at(2)); e.relN2 = toVec3(r.at(3));
            e.alone = je[5].value("alone", false);
        }
        if (je.size() > 5 && je[5].is_object() && je[5].contains("sketch")) {
            const json& k = je[5].at("sketch");
            e.sketch = k.at(0).get<int>(); e.shape = k.at(1).get<int>(); e.line = k.at(2).get<int>(); e.sides = k.at(3).get<int>();
        }
        out.push_back(e);
    }
    return out;
}

// ---- sheets of the drawing ----
void Document::openSheet(int i) {
    if (i < 0 || i >= sheetCount() || i == sheetAt) return;
    std::map<int, std::string> materials = drawing.partMaterials;  // these are the same on every sheet
    otherSheets.insert(otherSheets.begin() + sheetAt, std::move(drawing));
    drawing = std::move(otherSheets[i]);
    otherSheets.erase(otherSheets.begin() + i);
    drawing.partMaterials = std::move(materials);
    sheetAt = i;
}

int Document::addSheet() {
    DrawingSheet n;
    const DrawingSheet& o = drawing;
    n.paper = o.paper; n.portrait = o.portrait; n.zones = o.zones; n.projection = o.projection; n.generalTol = o.generalTol;
    n.title = o.title; n.partNo = o.partNo; n.material = o.material; n.drawnBy = o.drawnBy; n.date = o.date;
    n.hidden = o.hidden; n.centreLines = o.centreLines; n.units = o.units; n.decimals = o.decimals;
    n.turned = o.turned; n.fill = o.fill;
    n.holeNotes = o.holeNotes; n.axes = o.axes; n.threads = o.threads;
    n.titleStyle = o.titleStyle; n.company = o.company; n.checkedBy = o.checkedBy; n.approvedBy = o.approvedBy; n.surface = o.surface; n.weight = o.weight;
    n.fields = o.fields; n.logo = o.logo;
    n.made = true;
    n.iso = n.autoDims = false;  // blank: the views are put on it by hand
    n.off[0] = n.off[1] = n.off[2] = true;
    otherSheets.push_back(n);
    openSheet(sheetCount() - 1);
    return sheetAt;
}

void Document::removeSheet(int i) {
    if (i < 0 || i >= sheetCount() || sheetCount() < 2) return;
    if (i == sheetAt) openSheet(i ? i - 1 : 1);
    otherSheets.erase(otherSheets.begin() + (i < sheetAt ? i : i - 1));
    if (i < sheetAt) sheetAt--;
}

static json sheetToJson(const DrawingSheet& dw) {
    json jd = {{"paper", dw.paper}, {"projection", dw.projection}, {"scale", dw.scaleIndex}, {"hidden", dw.hidden},
               {"iso", dw.iso}, {"autoDims", dw.autoDims}, {"centreLines", dw.centreLines},
               {"title", dw.title}, {"partNo", dw.partNo}, {"material", dw.material}, {"drawnBy", dw.drawnBy}, {"date", dw.date}};
    json mv = json::array();
    for (Vector2 m : dw.move) mv.push_back(vec2(m));
    jd["move"] = mv;
    json dims = json::array();
    auto dimJson = [&](const DrawingDim& d) {
        json j = {{"view", d.view}, {"kind", d.kind}, {"a", vec2(d.a)}, {"b", vec2(d.b)}, {"offset", d.offset},
                  {"prefix", d.prefix}, {"suffix", d.suffix}};
        if (d.c.x != 0 || d.c.y != 0) j["c"] = vec2(d.c);
        if (d.tol) { j["tol"] = d.tol; j["tolUp"] = d.tolUp; j["tolLo"] = d.tolLo; }
        if (!d.fit.empty()) j["fit"] = d.fit;
        if (d.hole >= 0) j["hole"] = d.hole;
        if (!d.note.empty()) j["note"] = d.note;
        if (!d.key.empty()) j["key"] = d.key;
        if (d.moved) j["moved"] = true;
        if (d.hide) j["hide"] = true;
        if (d.gaps) j["gaps"] = true;
        return j;
    };
    for (const DrawingDim& d : dw.dims) dims.push_back(dimJson(d));
    jd["dims"] = dims;
    for (const DrawingDim& d : dw.autoEdits) jd["autoEdits"].push_back(dimJson(d));
    for (const DrawingView& v : dw.views) {
        json j = {{"kind", v.kind}, {"parent", v.parent}, {"a", vec2(v.a)}, {"b", vec2(v.b)}, {"flip", v.flip},
                  {"scale", v.scale}, {"pos", vec2(v.pos)}, {"letter", v.letter}};
        if (v.kind == 2) j["orient"] = v.orient;
        if (v.kind == 2 && v.sheet > 0) j["sheet"] = v.sheet;
        if (v.turn != 0) j["turn"] = v.turn;
        if (v.style >= 0) j["style"] = v.style;
        jd["views"].push_back(j);
    }
    for (const DrawingBalloon& b : dw.balloons)
        jd["balloons"].push_back({{"body", b.body}, {"view", b.view}, {"at", vec2(b.at)}, {"pos", vec2(b.pos)}, {"hide", b.hide}});
    for (const DrawingNote& n : dw.notes) {
        jd["notes"].push_back({{"text", n.text}, {"view", n.view}, {"at", vec2(n.at)}, {"pos", vec2(n.pos)}});
        if (n.gaps) jd["notes"].back()["gaps"] = true;
    }
    for (const DrawingBreak& b : dw.breaks)
        jd["breaks"].push_back({{"view", b.view}, {"level", b.level}, {"a", vec2(b.a)}, {"b", vec2(b.b)}, {"gap", b.gap}, {"style", b.style}, {"along", b.along}});
    for (const DrawingShape& s : dw.shapes) {
        json pts = json::array();
        for (Vector2 p : s.pts) pts.push_back(vec2(p));
        jd["shapes"].push_back({{"kind", s.kind}, {"view", s.view}, {"pts", pts}, {"line", s.line}, {"closed", s.closed}});
    }
    for (const DrawingPicture& p : dw.pictures)
        jd["pictures"].push_back({{"data", p.data.get()}, {"ext", p.ext}, {"pos", vec2(p.pos)}, {"width", p.width}, {"ratio", p.ratio}, {"frame", p.frame}});
    if (dw.units) jd["units"] = dw.units;
    if (dw.decimals >= 0) jd["decimals"] = dw.decimals;
    if (dw.partsList) { jd["partsList"] = true; jd["partsMove"] = vec2(dw.partsMove); }
    if (dw.autoBalloons) jd["autoBalloons"] = true;
    if (dw.exploded) jd["exploded"] = true;
    jd["turned"] = dw.turned;
    jd["fill"] = dw.fill;
    jd["holeNotes"] = dw.holeNotes;
    jd["axes"] = dw.axes;
    jd["threads"] = dw.threads;
    if (dw.generalTol) jd["generalTol"] = dw.generalTol;
    for (const auto& [b, m] : dw.partMaterials) jd["partMaterials"][std::to_string(b)] = m;
    if (dw.made) jd["made"] = true;
    if (dw.portrait) jd["portrait"] = true;
    if (!dw.zones) jd["zones"] = false;
    if (!dw.name.empty()) jd["name"] = dw.name;
    if (dw.off[0] || dw.off[1] || dw.off[2] || dw.off[3]) jd["off"] = {dw.off[0], dw.off[1], dw.off[2], dw.off[3]};
    if (dw.style[0] >= 0 || dw.style[1] >= 0 || dw.style[2] >= 0 || dw.style[3] >= 0) jd["style"] = {dw.style[0], dw.style[1], dw.style[2], dw.style[3]};
    for (const DrawingMark& m : dw.marks)
        jd["marks"].push_back({{"kind", m.kind}, {"view", m.view}, {"a", vec2(m.a)}, {"b", vec2(m.b)}, {"c", vec2(m.c)}});
    for (const DrawingSymbol& y : dw.symbols) {
        jd["symbols"].push_back({{"kind", y.kind}, {"view", y.view}, {"at", vec2(y.at)}, {"pos", vec2(y.pos)}, {"type", y.type}, {"text", y.text},
                                 {"dia", y.dia}, {"material", y.material}, {"datums", y.datums}});
        json& j = jd["symbols"].back();
        if (y.around) j["around"] = true;
        if (y.side) j["side"] = y.side;
        if (y.site) j["site"] = true;
        if (y.two) { j["two"] = true; j["type2"] = y.type2; j["dia2"] = y.dia2; j["datums2"] = y.datums2; }
        if (!y.text2.empty()) j["text2"] = y.text2;
        if (!y.run.empty()) j["run"] = y.run;
        if (!y.run2.empty()) j["run2"] = y.run2;
    }
    for (const DrawingRevision& v : dw.revisions)
        jd["revisions"].push_back({{"rev", v.rev}, {"text", v.text}, {"date", v.date}, {"by", v.by}});
    if (dw.holeView >= 0) { jd["holeView"] = dw.holeView; jd["holeMove"] = vec2(dw.holeMove); }
    if (dw.holeGroup) jd["holeGroup"] = true;
    if (dw.bendView >= 0) { jd["bendView"] = dw.bendView; jd["bendMove"] = vec2(dw.bendMove); }
    if (dw.titleStyle) jd["titleStyle"] = dw.titleStyle;
    if (!dw.company.empty()) jd["company"] = dw.company;
    if (!dw.checkedBy.empty()) jd["checkedBy"] = dw.checkedBy;
    if (!dw.approvedBy.empty()) jd["approvedBy"] = dw.approvedBy;
    if (!dw.surface.empty()) jd["surface"] = dw.surface;
    if (!dw.weight.empty()) jd["weight"] = dw.weight;
    for (const auto& [name, value] : dw.fields) jd["fields"].push_back({name, value});
    if (!dw.logo.data.empty()) jd["logo"] = {{"data", dw.logo.data.get()}, {"ext", dw.logo.ext}, {"ratio", dw.logo.ratio}};
    for (const auto& [slot, f] : dw.follow) {
        json round = json::array();
        for (Vector3 c : f.round) round.push_back({c.x, c.y, c.z});
        jd["follow"][std::to_string(slot)] = {{"x", f.x}, {"y", f.y}, {"round", round}};
    }
    return jd;
}

static const char* const kLook[] = {"paper", "portrait", "zones", "projection", "hidden", "iso", "autoDims", "centreLines", "holeNotes", "axes", "threads", "units", "decimals", "generalTol",
                                    "turned", "fill", "titleStyle", "company", "drawnBy", "checkedBy", "approvedBy", "surface", "fields", "logo"};

std::string sheetLook(const DrawingSheet& sheet) {
    const json all = sheetToJson(sheet);
    json out = {{"app", "ParametricCAD drawing template"}};
    for (const char* k : kLook) if (all.contains(k)) out[k] = all[k];
    return out.dump(1, ' ', false, json::error_handler_t::replace);
}

std::string saveDocument(const Document& doc) {
    json root;
    root["app"]     = "ParametricCAD";
    root["version"] = 1;
    root["nextId"]  = doc.nextId;
    json feats = json::array();
    for (const Feature& f : doc.features) {
        json jf;
        jf["id"]     = f.id;
        jf["name"]   = f.name;
        jf["hidden"] = f.hidden;
        if (f.suppressed) jf["suppressed"] = true;
        if (f.runToEnd) jf["runToEnd"] = true;
        if (f.threadPlain) jf["threadPlain"] = true;  // (only in what builds are compared by)
        if (!f.exprs.empty()) jf["exprs"] = f.exprs;
        if (!f.numberNames.empty()) jf["numberNames"] = f.numberNames;
        if (f.type == FeatureType::Sketch) {
            jf["type"]  = "sketch";
            jf["planeName"] = f.planeName;
            jf["planeOffset"] = f.planeOffset;
            if (f.planeTilt != 0) jf["planeTilt"] = f.planeTilt;
            if (!f.canvasData.empty()) {
                jf["canvasData"] = f.canvasData; jf["canvasExt"] = f.canvasExt; jf["canvasWidth"] = f.canvasWidth;
                jf["canvasOpacity"] = f.canvasOpacity; jf["canvasX"] = f.canvasPos.x; jf["canvasY"] = f.canvasPos.y;
            }
            jf["plane"] = {{"origin", vec3(f.plane.origin)}, {"u", vec3(f.plane.u)}, {"v", vec3(f.plane.v)}, {"n", vec3(f.plane.n)}};
            jf["nextShapeId"] = f.nextShapeId;
            jf["attachFeature"] = f.attachFeature;
            jf["attachCap"] = f.attachCap;
            json shapes = json::array();
            for (const Shape& s : f.shapes) {
                json js;
                js["id"] = s.id;
                const char* names[] = {"polyline", "rect", "circle", "slot", "polygon", "text", "offset", "ellipse", "gear"};
                js["type"] = names[(int)s.type];
                js["text"] = s.text;
                if (!s.font.empty()) js["font"] = s.font;
                js["sourceShape"] = s.sourceShape;
                js["pos"] = vec2(s.pos);
                js["pos2"] = vec2(s.pos2);
                js["sides"] = s.sides;
                if (s.starInner > 0) js["starInner"] = s.starInner;
                js["rotation"] = s.rotation;
                js["w"] = s.w; js["h"] = s.h; js["diameter"] = s.diameter; js["radius"] = s.radius;
                js["closed"] = s.closed;
                if (s.construction) js["construction"] = true;
                if (s.centred) js["centred"] = true;
                if (!s.link.empty()) js["link"] = edgesToJson(s.link);
                if (s.section) js["section"] = true;
                if (s.borrowed) js["borrowed"] = true;
                if (s.spline) js["spline"] = true;
                json pts = json::array();
                for (Vector2 p : s.pts) pts.push_back(vec2(p));
                js["pts"] = pts;
                if (hasArcs(s)) js["bulges"] = s.bulges;
                if (!s.exprs.empty()) js["exprs"] = s.exprs;
                if (!s.numberNames.empty()) js["numberNames"] = s.numberNames;
                if (!s.cons.empty()) {
                    json cs = json::array();
                    for (const SketchConstraint& c : s.cons)
                        cs.push_back({{"type", (int)c.type}, {"seg", c.seg}, {"value", c.value}, {"seg2", c.seg2}});
                    js["cons"] = cs;
                }
                shapes.push_back(js);
            }
            jf["shapes"] = shapes;
            if (!f.dims.empty()) {
                json ds = json::array();
                for (const SketchDim& d : f.dims) ds.push_back({d.shapeA, d.ptA, d.shapeB, d.ptB, d.dx, d.dy});
                jf["dims"] = ds;
            }
            if (!f.rules.empty()) {
                json rs = json::array();
                for (const SketchRule& r : f.rules) {
                    json refs = json::array();
                    for (const SketchRef& ref : r.refs) refs.push_back({ref.shape, (int)ref.kind, ref.index});
                    json jr = {{"t", (int)r.type}, {"r", refs}};
                    if (r.value != 0) jr["v"] = r.value;
                    if (r.flag != 0) jr["f"] = r.flag;
                    if (r.type == RuleType::Fix) jr["at"] = vec2(r.at);
                    if (!r.exprs.empty()) jr["e"] = r.exprs;
                    if (r.labelOffset.x != 0 || r.labelOffset.y != 0) jr["lo"] = vec2(r.labelOffset);
                    if (r.rim[0] || r.rim[1]) jr["rim"] = {r.rim[0], r.rim[1]};
                    if (r.across) jr["across"] = true;
                    if (r.driven) jr["d"] = true;
                    if (!r.name.empty()) jr["n"] = r.name;
                    rs.push_back(jr);
                }
                jf["rules"] = rs;
            }
            if (!f.edges.empty()) jf["face"] = edgesToJson(f.edges);
            if (f.conId >= 0) jf["conId"] = f.conId;
        } else {
            jf["type"]      = f.type == FeatureType::Extrude ? "extrude" : f.type == FeatureType::Revolve ? "revolve"
                            : f.type == FeatureType::Pattern ? "pattern" : f.type == FeatureType::Loft ? "loft" : f.type == FeatureType::Hole ? "hole" : f.type == FeatureType::Sweep ? "sweep" : f.type == FeatureType::EdgeFillet ? "edgefillet" : f.type == FeatureType::BodyShell ? "bodyshell" : f.type == FeatureType::Move ? "move" : f.type == FeatureType::Thread ? "thread" : f.type == FeatureType::Combine ? "combine" : f.type == FeatureType::Joint ? "joint" : f.type == FeatureType::Import ? "import" : f.type == FeatureType::Split ? "split" : f.type == FeatureType::Scale ? "scale" : f.type == FeatureType::LayFlat ? "layflat" : f.type == FeatureType::PressPull ? "presspull" : f.type == FeatureType::Coil ? "coil" : f.type == FeatureType::Rib ? "rib" : f.type == FeatureType::SheetMetal ? "sheetmetal" : f.type == FeatureType::Flange ? "flange" : f.type == FeatureType::Unfold ? "unfold" : f.type == FeatureType::Refold ? "refold" : f.type == FeatureType::Bend ? "bend" : f.type == FeatureType::Construct ? "construct" : f.type == FeatureType::Remove ? "remove" : f.type == FeatureType::DeleteFace ? "deleteface" : f.type == FeatureType::Draft ? "draft" : f.type == FeatureType::Thicken ? "thicken" : f.type == FeatureType::Emboss ? "emboss" : f.type == FeatureType::SplitFace ? "splitface" : f.type == FeatureType::ReplaceFace ? "replaceface" : f.type == FeatureType::Web ? "web" : f.type == FeatureType::Bounding ? "bounding" : f.type == FeatureType::FitGap ? "fitgap" : "mirror";
            if (f.type == FeatureType::Remove) jf["bodies"] = f.moveBodies;
            if (f.type == FeatureType::Construct) {
                jf["conKind"] = (int)f.conKind;
                jf["conRefs"] = json::array();
                for (const ConRef& r : f.conRefs) jf["conRefs"].push_back({(int)r.kind, r.id, r.shape, r.index, r.body});
            }
            if (f.conId >= 0) jf["conId"] = f.conId;
            if (f.conId2 >= 0) jf["conId2"] = f.conId2;
            if (f.mirrorAt) jf["mirrorAt"] = f.mirrorAt;
            if (!f.edges.empty()) jf["edges"] = edgesToJson(f.edges);
            jf["edgeSize"] = f.edgeSize;
            jf["edgeChamfer"] = f.edgeChamfer;
            if (f.edgeTwo) { jf["edgeTwo"] = true; jf["edgeSize2"] = f.edgeSize2; }
            if (f.splitBy) jf["splitBy"] = f.splitBy;
            if (f.straight) jf["straight"] = true;
            if (f.type == FeatureType::SplitFace || f.type == FeatureType::Bounding) { jf["moveAxis"] = f.moveAxis; jf["combineOp"] = f.combineOp; }
            if (f.type == FeatureType::Move) { jf["move"] = vec3(f.move); jf["moveAxis"] = f.moveAxis; if (f.copyBody) jf["copyBody"] = f.copyBody; if (!f.moveBodies.empty()) jf["bodies"] = f.moveBodies;
                if (!f.copyBodies.empty()) jf["copyBodies"] = f.copyBodies;
                if (f.turn.x || f.turn.y || f.turn.z) jf["turn"] = vec3(f.turn);
                if (f.pivotKind) { jf["pivotKind"] = f.pivotKind; jf["pivot"] = vec3(f.pivot); }
            }
            if (f.type == FeatureType::Hole) {
                if (f.holeTip != 0) jf["holeTip"] = f.holeTip;
                if (f.holeSink != 90) jf["holeSink"] = f.holeSink;
                if (f.holeRoof) jf["holeRoof"] = f.holeRoof;
                if (f.holeSkin > 0) jf["holeSkin"] = f.holeSkin;
                if (!f.edges.empty()) { jf["holeOff1"] = f.holeOff1; jf["holeOff2"] = f.holeOff2; }
                if (holeThreaded(f)) { jf["pitch"] = f.pitch; jf["clearance"] = f.clearance; }
                for (const Feature::HoleSpot& h : f.holeMore) jf["holeMore"].push_back({{"shape", h.shapeId}, {"off1", h.off1}, {"off2", h.off2}});
                for (const auto& [shape, edge] : f.holeRound) jf["holeRound"].push_back({{"shape", shape}, {"edge", edgesToJson({edge})}});
            }
            if (f.primitive) jf["primitive"] = f.primitive;
            if (f.holePlaced) jf["holePlaced"] = true;
            if (f.pullRound) jf["pullRound"] = true;
            if (f.type == FeatureType::Split) { jf["moveAxis"] = f.moveAxis; jf["combineOp"] = f.combineOp; }
            if (f.type == FeatureType::Split && f.pegKind) {
                jf["pegKind"] = f.pegKind; jf["pegCount"] = f.pegCount; jf["pegBody"] = f.pegBody;
                jf["pegD"] = f.pegD; jf["pegDeep"] = f.pegDeep; jf["clearance"] = f.clearance;
            }
            if (f.type == FeatureType::FitGap) jf["clearance"] = f.clearance;
            if (f.type == FeatureType::Scale) jf["scale"] = f.scale;
            if (f.body != 1) jf["body"] = f.body;
            if (f.type == FeatureType::Combine) { jf["combineOp"] = f.combineOp; jf["keepTool"] = f.keepTool; }
            if (f.type == FeatureType::Import) {
                jf["meshFile"] = f.meshFile;
                if (!f.canvasData.empty()) {  // lithophane: the picture and its sizes, the mesh is made from them
                    jf["canvasData"] = f.canvasData; jf["canvasExt"] = f.canvasExt; jf["canvasWidth"] = f.canvasWidth;
                    jf["thin"] = f.thin; jf["holeFlip"] = f.holeFlip;
                }
                jf["meshVerts"] = meshToText(f.meshVerts);
                jf["meshTris"] = meshToText(f.meshTris);
                if (!f.meshSurfaces.empty()) { jf["meshFaces"] = meshToText(f.meshFaces); jf["meshSurfaces"] = meshToText(f.meshSurfaces); }
                jf["scale"] = f.scale;
                jf["meshPlace"] = f.meshPlace;
                if (f.meshReduce > 0) jf["meshReduce"] = f.meshReduce;
                if (!f.meshFixed.empty()) jf["meshFixed"] = f.meshFixed;
                if (!f.linkPath.empty()) { jf["linkPath"] = f.linkPath; jf["linkRel"] = f.linkRel; jf["linkStamp"] = f.linkStamp; }
                if (f.move.x || f.move.y || f.move.z) jf["move"] = vec3(f.move);
                if (f.moveAxis != 1) jf["moveAxis"] = f.moveAxis;
                for (const LinkPart& p : f.parts) {
                    json jp = {{"source", p.source}, {"body", p.body}, {"first", p.first}, {"end", p.end}};
                    if (!p.name.empty()) jp["name"] = p.name;
                    if (!p.path.empty()) jp["path"] = p.path;
                    jf["parts"].push_back(jp);
                }
            }
            if (f.type == FeatureType::Joint && f.motion) {
                jf["motion"] = f.motion; jf["motionMin"] = f.motionMin; jf["motionMax"] = f.motionMax;
                if (f.motion == 3) {
                    jf["hingeA"] = {f.hingeA.x, f.hingeA.y, f.hingeA.z};
                    jf["hingeB"] = {f.hingeB.x, f.hingeB.y, f.hingeB.z};
                    jf["hingeAngle"] = f.hingeAngle;
                }
                if (f.linkJoint >= 0) { jf["linkJoint"] = f.linkJoint; jf["linkRatio"] = f.linkRatio; }
                if (f.motion >= 4) { jf["wayMin"] = {f.wayMin[0], f.wayMin[1]}; jf["wayMax"] = {f.wayMax[0], f.wayMax[1]}; }
                if (f.endless) jf["endless"] = true;
                if (f.screwPitch) jf["screwPitch"] = f.screwPitch;
            }
            if (f.type == FeatureType::Joint) {
                if (f.asBuilt) jf["asBuilt"] = true;
                if (f.jointFlip) jf["flip"] = true;
                if (f.closes) jf["closes"] = true;
                for (auto [key, v] : f.ringAt) jf["ringAt"].push_back({key, v});
                if (f.posed) jf["posed"] = true;
                if (f.builtAt) jf["builtAt"] = f.builtAt;
                if (f.tiltX || f.tiltY) { jf["tiltX"] = f.tiltX; jf["tiltY"] = f.tiltY; }
                if (f.axesTurn) jf["axesTurn"] = f.axesTurn;
                if (f.offX || f.offY) { jf["offX"] = f.offX; jf["offY"] = f.offY; }
                if (f.snaps[0].kind || f.snaps[1].kind)
                    for (const JointSnap& s : f.snaps) jf["snaps"].push_back({{"kind", s.kind}, {"off", vec3(s.off)}});
            }
            if (f.type == FeatureType::Coil) { jf["pitch"] = f.pitch; jf["coilTurns"] = f.coilTurns; jf["coilWire"] = f.coilWire; jf["coilSquare"] = f.coilSquare; }
            if (f.type == FeatureType::SheetMetal) { jf["sheetThickness"] = f.sheetThickness; jf["bendRadius"] = f.bendRadius; jf["kFactor"] = f.kFactor; if (f.sheetFlat) jf["sheetFlat"] = true;
                if (f.flatView) jf["flatView"] = true;
                if (f.contour) jf["contour"] = true;
                if (f.convert) jf["convert"] = true;
                if (f.cornerGap >= 0) jf["cornerGap"] = f.cornerGap;
                if (f.reliefKind) { jf["reliefKind"] = f.reliefKind; jf["reliefWidth"] = f.reliefWidth; jf["reliefDepth"] = f.reliefDepth; }
                if (f.cornerKind) { jf["cornerKind"] = f.cornerKind; jf["cornerSize"] = f.cornerSize; }
            }
            if (f.type == FeatureType::Flange) { jf["edgeOwner"] = f.edgeOwner; jf["edgeSeg"] = f.edgeSeg;
                for (const Feature::SheetEdge& e : f.moreEdges) jf["moreEdges"].push_back({e.owner, e.seg, e.key});
                if (f.edgeKey) jf["edgeKey"] = f.edgeKey;
                if (const std::vector<Feature::SheetEdge> all = sheet::sheetEdges(f); std::any_of(all.begin(), all.end(), [](const Feature::SheetEdge& e) { return e.of > 0; }))
                    for (const Feature::SheetEdge& e : all) jf["edgeAt"].push_back({(float)e.of, e.a.x, e.a.y, e.b.x, e.b.y});
                if (f.bendPos) jf["bendPos"] = f.bendPos;
                if (f.heightFrom) jf["heightFrom"] = f.heightFrom;
                if (f.widthKind) { jf["widthKind"] = f.widthKind; jf["sheetWidth"] = f.sheetWidth; jf["widthOff1"] = f.widthOff1; jf["widthOff2"] = f.widthOff2; }
                if (f.hem) { jf["hem"] = f.hem; jf["hemGap"] = f.hemGap; }
            }
            if (isSheetFeature(f.type) && f.ownRadius >= 0) jf["ownRadius"] = f.ownRadius;
            if (f.type == FeatureType::Bend && f.bendLine) jf["bendLine"] = f.bendLine;
            if (f.type == FeatureType::Thread) { jf["pitch"] = f.pitch; jf["threadInside"] = f.threadInside; jf["clearance"] = f.clearance; jf["threadRight"] = f.threadRight; jf["threadExact"] = f.threadExact; if (f.threadOnFace) jf["threadOnFace"] = true; if (f.threadFull) jf["threadFull"] = true; }
            jf["sketchId2"] = f.sketchId2;
            jf["shapeId2"]  = f.shapeId2;
            if (f.pipeD > 0) { jf["pipeD"] = f.pipeD; jf["pipeWall"] = f.pipeWall; }
            if (!f.loftMore.empty()) {
                json lm = json::array();
                for (auto [a, b] : f.loftMore) lm.push_back({a, b});
                jf["loftMore"] = lm;
            }
            for (auto [a, b] : f.loftRails) jf["loftRails"].push_back({a, b});
            if (f.type == FeatureType::Loft) {
                if (f.loftHoles) jf["loftHoles"] = true;
                if (f.loftCentre) jf["loftCentre"] = true;
                if (f.loftClosed) jf["loftClosed"] = true;
                if (f.loftStart) { jf["loftStart"] = f.loftStart; jf["loftPull1"] = f.loftPull1; }
                if (f.loftEnd) { jf["loftEnd"] = f.loftEnd; jf["loftPull2"] = f.loftPull2; }
            }
            jf["taper"] = f.taper; if (f.twist != 0) jf["twist"] = f.twist; if (f.endScale != 100) jf["endScale"] = f.endScale; if (f.wrapRadius > 0) { jf["wrapRadius"] = f.wrapRadius; jf["wrapAxis"] = f.wrapAxis; } if (f.knurl > 0) { jf["knurl"] = f.knurl; jf["knurlStraight"] = f.knurlStraight; } if (f.thin > 0) jf["thin"] = f.thin; jf["endEdge"] = f.endEdge; jf["endSize"] = f.endSize;
            jf["startEdge"] = f.startEdge; jf["startSize"] = f.startSize;
            jf["shell"] = f.shell; jf["wall"] = f.wall; jf["shellOpenEnd"] = f.shellOpenEnd; if (f.shellOpenStart) jf["shellOpenStart"] = true;
            jf["holeType"] = f.holeType; jf["holeThrough"] = f.holeThrough;
            jf["holeD2"] = f.holeD2; jf["holeDepth2"] = f.holeDepth2; jf["holeDia"] = f.holeDia; jf["holeScrew"] = f.holeScrew; jf["holeKind"] = f.holeKind; jf["holeFlip"] = f.holeFlip;
            jf["sourceId"]  = f.sourceId;
            jf["circular"]  = f.circular;
            if (f.alongPath) { jf["alongPath"] = true; jf["pathTurn"] = f.pathTurn; }
            jf["count"]     = f.count;
            jf["spacing"]   = f.spacing;
            jf["direction"] = f.direction;
            if (f.count2 > 1) { jf["count2"] = f.count2; jf["spacing2"] = f.spacing2; jf["direction2"] = f.direction2; }
            jf["sketchId"]  = f.sketchId;
            jf["shapeId"]   = f.shapeId;
            if (!f.moreShapes.empty()) jf["moreShapes"] = f.moreShapes;
            jf["distance"]  = f.distance;
            jf["cut"]       = f.cut;
            jf["symmetric"] = f.symmetric;
            if (f.extent) jf["extent"] = f.extent;
            if (f.twoSides) { jf["twoSides"] = true; jf["distance2"] = f.distance2; }
            if (f.startOffset != 0) jf["startOffset"] = f.startOffset;
            jf["axis"]      = f.axis;
            jf["angle"]     = f.angle;
        }
        feats.push_back(jf);
    }
    root["features"] = feats;
    json params = json::array();
    for (const Param& p : doc.params) {
        json jp = {{"name", p.name}, {"expr", p.expr}};
        if (!p.unit.empty()) jp["unit"] = p.unit;
        if (!p.comment.empty()) jp["comment"] = p.comment;
        params.push_back(jp);
    }
    root["params"] = params;
    if (!doc.views.empty()) {
        json views = json::array();
        for (const SavedView& v : doc.views) views.push_back({{"name", v.name}, {"target", {v.target.x, v.target.y, v.target.z}}, {"yaw", v.yaw}, {"pitch", v.pitch}, {"distance", v.distance}});
        root["views"] = views;
    }
    if (!doc.groups.empty()) {
        json groups = json::array();
        for (const StepGroup& g : doc.groups) groups.push_back({{"id", g.id}, {"name", g.name}, {"steps", g.steps}, {"folded", g.folded}});
        root["groups"] = groups;
    }
    if (!doc.variants.empty()) {
        json vs = json::array();
        for (const Variant& v : doc.variants) vs.push_back({{"name", v.name}, {"values", v.values}});
        root["variants"] = vs;
    }
    if (!doc.fonts.empty()) root["fonts"] = doc.fonts;
    if (doc.color.a) root["color"] = {doc.color.r, doc.color.g, doc.color.b};
    if (!doc.hiddenBodies.empty()) root["hiddenBodies"] = doc.hiddenBodies;
    if (!doc.bodyNames.empty()) {
        json bn = json::object();
        for (const auto& [b, n] : doc.bodyNames) bn[std::to_string(b)] = n;
        root["bodyNames"] = bn;
    }
    for (const Component& c : doc.components) {
        json jc = {{"id", c.id}, {"name", c.name}, {"bodies", c.bodies}};
        if (c.fixed) jc["fixed"] = true;
        if (c.inserted) jc["inserted"] = true;
        if (c.parent >= 0) jc["parent"] = c.parent;
        if (c.after) jc["after"] = c.after;
        for (auto [key, v] : c.then) jc["then"].push_back({key, v});
        root["components"].push_back(jc);
    }
    for (const RigidGroup& g : doc.rigidGroups) {
        json jg = {{"id", g.id}, {"name", g.name}, {"bodies", g.bodies}};
        if (g.off) jg["off"] = true;
        if (g.after) jg["after"] = g.after;
        for (auto [key, v] : g.then) jg["then"].push_back({key, v});
        root["rigidGroups"].push_back(jg);
    }
    for (const auto& [a, b] : doc.okTouch) root["okTouch"].push_back({a, b});
    if (doc.hasDrawing()) {
        root["drawing"] = sheetToJson(doc.drawing);
        for (const DrawingSheet& o : doc.otherSheets) root["otherSheets"].push_back(sheetToJson(o));
        if (doc.sheetAt) root["sheetAt"] = doc.sheetAt;
    }
    if (doc.render.used()) {
        const RenderScene& rs = doc.render;
        json jr = {{"env", rs.env < rnd::kEnvFile ? rs.env : 0}, {"floor", rs.floor}, {"reflect", rs.reflect}, {"plainBack", rs.back == rnd::kBackPlain},
                   {"lightTurn", rs.lightTurn}, {"lightHeight", rs.lightHeight}, {"softness", rs.softness},
                   {"brightness", rs.brightness}, {"size", rs.size}, {"quality", rs.quality}};
        // (programs before v1.29 read what is above; the rest is only there when it isn't as usual)
        if (rs.env >= rnd::kEnvFile) jr["ownLight"] = true;
        if (rs.back > rnd::kBackPlain) jr["back"] = rs.back;
        if (const RenderScene usual; !ColorIsEqual(rs.backColour, usual.backColour)) jr["backColour"] = {rs.backColour.r, rs.backColour.g, rs.backColour.b};
        for (auto [key, v, usual] : std::initializer_list<std::tuple<const char*, float, float>>{{"contrast", rs.contrast, 0.0f}, {"warmth", rs.warmth, 0.0f}, {"saturation", rs.saturation, 1.0f},
                                                                                                {"edge", rs.edge, 0.2f}, {"lens", rs.lens, 29.0f}, {"blur", rs.blur, 0.0f}})
            if (v != usual) jr[key] = v;
        if (rs.focusSet) jr["focus"] = vec3(rs.focus);
        if (rs.size == rnd::kSizeOwn) jr["ownSize"] = {rs.ownW, rs.ownH};
        if (!rs.ownData.empty()) { jr["ownName"] = rs.ownName; jr["ownData"] = rs.ownData; }
        json mats = json::object();  // by name, so the library can grow and change order
        for (const auto& [b, m] : rs.materials) mats[std::to_string(b)] = rnd::material(m).name;
        jr["materials"] = mats;
        auto tweak = [](const RenderTweak& t) {
            json j = json::object();
            if (t.colour.a) j["colour"] = {t.colour.r, t.colour.g, t.colour.b};
            if (t.rough >= 0) j["rough"] = t.rough;
            if (t.scale != 1) j["scale"] = t.scale;
            return j;
        };
        for (const auto& [b, t] : rs.tweaks) if (t.used()) jr["tweaks"][std::to_string(b)] = tweak(t);
        for (const RenderFace& f : rs.faces) {
            json j = {{"body", f.body}, {"face", edgesToJson({f.face})}, {"material", rnd::material(f.material).name}};
            if (f.tweak.used()) j["tweak"] = tweak(f.tweak);
            jr["faces"].push_back(j);
        }
        for (const RenderDecal& d : rs.decals)
            jr["decals"].push_back({{"name", d.name}, {"data", d.data}, {"ext", d.ext}, {"body", d.body}, {"face", edgesToJson({d.face})}, {"move", vec2(d.move)},
                                    {"width", d.width}, {"turn", d.turn}, {"opacity", d.opacity}, {"mirrored", d.mirrored}});
        root["render"] = jr;
    }
    if (doc.stress.used()) {
        const StressStudy& st = doc.stress;
        auto faces = [](const std::vector<StressFace>& list) {
            json a = json::array();
            for (const StressFace& f : list) {
                a.push_back({f.p.x, f.p.y, f.p.z, f.n.x, f.n.y, f.n.z});
                if (f.spot > 0 || f.body >= 0) a.back().push_back(f.spot);
                if (f.body >= 0) a.back().push_back(f.body);
            }
            return a;
        };
        json js = {{"body", st.body}, {"weight", st.weight}, {"material", fea::materials()[std::clamp(st.material, 0, (int)fea::materials().size() - 1)].name}, {"detail", st.detail},
                   {"layers", st.layers}, {"infill", st.infill}, {"walls", st.walls}};
        json holds = json::array(), loads = json::array();
        for (const StressHold& h : st.holds) {
            holds.push_back({{"kind", h.kind}, {"faces", faces(h.faces)}});
            if (h.tight != 0) holds.back()["tight"] = h.tight;
            if (h.turned) holds.back()["turned"] = true;
        }
        for (const StressLoad& l : st.loads) {
            loads.push_back({{"kind", l.kind}, {"amount", l.amount}, {"dir", l.dir}, {"faces", faces(l.faces)}});
            if (l.kind == 0 && l.dir == 8) loads.back()["way"] = {l.way.x, l.way.y, l.way.z};
            if (!st.cases.empty()) {
                std::vector<float> sizes = l.sizes;
                sizes.resize(st.cases.size(), 0.0f);
                sizes[std::clamp(st.caseAt, 0, (int)sizes.size() - 1)] = l.amount;
                loads.back()["sizes"] = sizes;
            }
        }
        if (!st.probes.empty()) js["probes"] = faces(st.probes);
        if (st.kind && st.kind != 5) js["kind"] = st.kind;  // (older versions don't know the drop test: they open it as a stress study)
        if (!st.cases.empty()) {
            js["cases"] = json::array();
            for (size_t c = 0; c < st.cases.size(); c++) js["cases"].push_back({{"name", st.cases[c].name}, {"weight", (int)c == st.caseAt ? st.weight : st.cases[c].weight}});
            js["caseAt"] = st.caseAt;
        }
        if (st.bothWays) js["bothWays"] = true;
        if (!st.more.empty()) {
            js["more"] = json::array();
            for (const StressPart& p : st.more) js["more"].push_back({{"body", p.body}, {"material", fea::materials()[std::clamp(p.material, 0, (int)fea::materials().size() - 1)].name}});
        }
        if (st.join != 0.05f) js["join"] = st.join;
        if (st.touch) js["touch"] = st.touch;
        if (st.grip != 0.3f) js["grip"] = st.grip;
        if (!st.touches.empty()) {
            js["touches"] = json::array();
            for (const StressTouch& t : st.touches) js["touches"].push_back({t.a, t.b, t.how});
        }
        if (st.keep != 50) js["keep"] = st.keep;
        if (st.kind == 5 || st.dropHigh != 1000 || st.dropOn) {
            js["drop"] = {{"open", st.kind == 5}, {"high", st.dropHigh}, {"on", st.dropOn}};
            if (st.dropOn == 6) js["drop"]["spot"] = faces({st.dropSpot});
        }
        if (!st.warm.empty() || st.air != 20 || st.cooling != 10) {
            json warm = json::array();
            for (const StressHeat& w : st.warm) warm.push_back({{"fixed", w.fixed}, {"amount", w.amount}, {"faces", faces(w.faces)}});
            js["warm"] = warm;
            js["air"] = st.air;
            js["cooling"] = st.cooling;
        }
        js["holds"] = holds;
        js["loads"] = loads;
        root["stress"] = js;
    }
    if (!doc.bodyColors.empty()) {
        json bc = json::object();
        for (const auto& [b, c] : doc.bodyColors) bc[std::to_string(b)] = {c.r, c.g, c.b};
        root["bodyColors"] = bc;
    }
    // (text that isn't proper UTF-8, from an old file or a strange file name, must not stop the saving)
    return root.dump(2, ' ', false, json::error_handler_t::replace);
}

bool sameDocument(const Document& a, const Document& b) {
    if (a.features.size() != b.features.size()) return false;
    Document x = a, y = b;
    x.hiddenBodies = y.hiddenBodies = {};  // a way of looking at it, not the design
    for (size_t i = 0; i < x.features.size(); i++) {  // the big things are shared between versions: quick to compare
        Feature &f = x.features[i], &g = y.features[i];
        if (f.canvasData != g.canvasData || f.meshVerts != g.meshVerts || f.meshTris != g.meshTris || f.meshFaces != g.meshFaces || f.meshSurfaces != g.meshSurfaces) return false;
        for (Feature* k : {&f, &g}) { k->canvasData.clear(); k->meshVerts.clear(); k->meshTris.clear(); k->meshFaces.clear(); k->meshSurfaces.clear(); }
    }
    if (x.sheetCount() != y.sheetCount() || x.sheetAt != y.sheetAt) return false;
    for (int i = 0; i < x.sheetCount(); i++) {
        std::vector<DrawingPicture> &p = x.sheet(i).pictures, &q = y.sheet(i).pictures;
        if (x.sheet(i).logo.data != y.sheet(i).logo.data) return false;
        x.sheet(i).logo.data.clear();
        y.sheet(i).logo.data.clear();
        if (p.size() != q.size()) return false;
        for (size_t k = 0; k < p.size(); k++) {
            if (p[k].data != q[k].data) return false;
            p[k].data.clear();
            q[k].data.clear();
        }
    }
    if (x.render.ownData != y.render.ownData || x.render.decals.size() != y.render.decals.size()) return false;
    for (size_t k = 0; k < x.render.decals.size(); k++)
        if (x.render.decals[k].data != y.render.decals[k].data) return false;
    for (Document* d : {&x, &y}) for (RenderDecal& c : d->render.decals) c.data.clear();
    return saveDocument(x) == saveDocument(y);
}

// A number that went wrong (infinite) is saved as null. Leave those out, so the rest of the design opens.
static void dropNulls(json& j) {
    if (j.is_object())
        for (auto it = j.begin(); it != j.end();) {
            if (it->is_null()) it = j.erase(it);
            else dropNulls(*it++);
        }
    else if (j.is_array())
        for (json& e : j) {
            if (e.is_null()) e = 0;
            else dropNulls(e);
        }
}

static DrawingSheet sheetFromJson(const json& jd) {
    DrawingSheet dw;
    dw.paper = std::clamp(jd.value("paper", 0), 0, 8);
    dw.projection = jd.value("projection", 0);
    dw.scaleIndex = jd.value("scale", -1);
    dw.hidden = jd.value("hidden", true);
    dw.iso = jd.value("iso", true);
    dw.autoDims = jd.value("autoDims", true);
    dw.centreLines = jd.value("centreLines", true);
    dw.title = jd.value("title", "");
    dw.partNo = jd.value("partNo", "");
    dw.material = jd.value("material", "");
    dw.drawnBy = jd.value("drawnBy", "");
    dw.date = jd.value("date", "");
    dw.made = jd.value("made", false);
    if (jd.contains("move"))
        for (size_t i = 0; i < 4 && i < jd.at("move").size(); i++) dw.move[i] = toVec2(jd.at("move")[i]);
    auto readDims = [&](const char* name, std::vector<DrawingDim>& to) {
        if (!jd.contains(name)) return;
        for (const json& j : jd.at(name)) {
            DrawingDim dd;
            dd.view = j.value("view", 0);
            dd.kind = j.value("kind", 0);
            dd.a = toVec2(j.at("a"));
            dd.b = toVec2(j.at("b"));
            if (j.contains("c")) dd.c = toVec2(j.at("c"));
            dd.offset = j.value("offset", 10.0f);
            dd.prefix = j.value("prefix", "");
            dd.suffix = j.value("suffix", "");
            dd.tol = std::clamp(j.value("tol", 0), 0, 6);
            dd.tolUp = j.value("tolUp", 0.1f);
            dd.tolLo = j.value("tolLo", -0.1f);
            dd.note = j.value("note", "");
            dd.fit = j.value("fit", "");
            dd.hole = std::clamp(j.value("hole", -1), -1, 1);
            dd.key = j.value("key", "");
            dd.moved = j.value("moved", false);
            dd.hide = j.value("hide", false);
            dd.gaps = j.value("gaps", false);
            to.push_back(dd);
        }
    };
    readDims("dims", dw.dims);
    readDims("autoEdits", dw.autoEdits);
    if (jd.contains("views"))
        for (const json& j : jd.at("views")) {
            DrawingView v;
            v.kind = std::clamp(j.value("kind", 0), 0, 3);
            v.parent = v.kind == 2 ? -1 : std::clamp(j.value("parent", 0), 0, 3 + (int)dw.views.size());  // only views before it
            v.orient = std::clamp(j.value("orient", 0), 0, 9);
            if (v.kind == 2) v.sheet = std::max(j.value("sheet", 0), 0);
            v.turn = j.value("turn", 0.0f);
            v.style = std::clamp(j.value("style", -1), -1, 3);
            v.a = toVec2(j.at("a"));
            v.b = toVec2(j.at("b"));
            v.flip = j.value("flip", false);
            v.scale = j.value("scale", 0.0f);
            v.pos = toVec2(j.at("pos"));
            v.letter = j.value("letter", "");
            dw.views.push_back(v);
        }
    if (jd.contains("balloons"))
        for (const json& j : jd.at("balloons"))
            dw.balloons.push_back({j.value("body", 1), j.value("view", 3), toVec2(j.at("at")), toVec2(j.at("pos")), j.value("hide", false)});
    if (jd.contains("notes"))
        for (const json& j : jd.at("notes"))
            dw.notes.push_back({j.value("text", ""), j.value("view", -1), toVec2(j.at("at")), toVec2(j.at("pos")), j.value("gaps", false)});
    if (jd.contains("breaks"))
        for (const json& j : jd.at("breaks"))
            dw.breaks.push_back({j.value("view", 0), j.value("level", false), toVec2(j.at("a")), toVec2(j.at("b")), std::clamp(j.value("gap", 4.0f), 0.0f, 100.0f),
                                 std::clamp(j.value("style", 0), 0, 1), j.value("along", true)});
    if (jd.contains("shapes"))
        for (const json& j : jd.at("shapes")) {
            DrawingShape s;
            s.kind = std::clamp(j.value("kind", 0), 0, 3);
            s.view = std::max(j.value("view", -1), -1);
            for (const json& p : j.at("pts")) s.pts.push_back(toVec2(p));
            s.line = std::clamp(j.value("line", 0), 0, 3);
            s.closed = j.value("closed", false);
            if (s.kind == 0 ? s.pts.size() >= 2 : s.pts.size() == (s.kind == 3 ? 3u : 2u)) dw.shapes.push_back(s);
        }
    if (jd.contains("pictures"))
        for (const json& j : jd.at("pictures")) {
            DrawingPicture p;
            p.data = j.value("data", std::string());
            p.ext = j.value("ext", ".png");
            p.pos = toVec2(j.at("pos"));
            p.width = std::clamp(j.value("width", 60.0f), 1.0f, 2000.0f);
            p.ratio = std::clamp(j.value("ratio", 1.0f), 0.01f, 100.0f);
            p.frame = j.value("frame", false);
            if (!p.data.empty()) dw.pictures.push_back(p);
        }
    dw.units = std::clamp(jd.value("units", 0), 0, 3);
    dw.decimals = std::clamp(jd.value("decimals", -1), -1, 4);
    dw.partsList = jd.value("partsList", false);
    if (jd.contains("partsMove")) dw.partsMove = toVec2(jd.at("partsMove"));
    dw.autoBalloons = jd.value("autoBalloons", false);
    dw.exploded = jd.value("exploded", false);
    dw.turned = jd.value("turned", false);
    dw.fill = jd.value("fill", false);
    dw.holeNotes = jd.value("holeNotes", false);
    dw.axes = jd.value("axes", false);
    dw.threads = std::clamp(jd.value("threads", 1), 0, 1);
    dw.generalTol = jd.value("generalTol", 0);
    if (jd.contains("partMaterials"))
        for (const auto& [k, m] : jd.at("partMaterials").items()) dw.partMaterials[std::stoi(k)] = m.get<std::string>();
    dw.portrait = jd.value("portrait", false);
    dw.zones = jd.value("zones", true);
    dw.name = jd.value("name", "");
    for (size_t i = 0; i < 4; i++) {
        if (jd.contains("off") && i < jd.at("off").size()) dw.off[i] = jd.at("off")[i].get<bool>();
        if (jd.contains("style") && i < jd.at("style").size()) dw.style[i] = std::clamp(jd.at("style")[i].get<int>(), -1, 3);
    }
    if (jd.contains("marks"))
        for (const json& j : jd.at("marks"))
            dw.marks.push_back({std::clamp(j.value("kind", 0), 0, 3), j.value("view", 0), toVec2(j.at("a")), toVec2(j.at("b")), toVec2(j.at("c"))});
    if (jd.contains("symbols"))
        for (const json& j : jd.at("symbols")) {
            dw.symbols.push_back({std::clamp(j.value("kind", 0), 0, 3), j.value("view", 0), toVec2(j.at("at")), toVec2(j.at("pos")), j.value("type", 0), j.value("text", ""),
                                  j.value("dia", false), std::clamp(j.value("material", 0), 0, 2), j.value("datums", "")});
            DrawingSymbol& y = dw.symbols.back();
            y.around = j.value("around", false);
            y.side = std::clamp(j.value("side", 0), 0, 2);
            y.site = j.value("site", false);
            y.two = j.value("two", false);
            y.type2 = std::clamp(j.value("type2", 0), 0, 13);
            y.dia2 = j.value("dia2", false);
            y.text2 = j.value("text2", "");
            y.run = j.value("run", "");
            y.run2 = j.value("run2", "");
            y.datums2 = j.value("datums2", "");
        }
    if (jd.contains("revisions"))
        for (const json& j : jd.at("revisions")) dw.revisions.push_back({j.value("rev", ""), j.value("text", ""), j.value("date", ""), j.value("by", "")});
    dw.holeView = jd.value("holeView", -1);
    if (jd.contains("holeMove")) dw.holeMove = toVec2(jd.at("holeMove"));
    dw.holeGroup = jd.value("holeGroup", false);
    dw.bendView = jd.value("bendView", -1);
    if (jd.contains("bendMove")) dw.bendMove = toVec2(jd.at("bendMove"));
    dw.titleStyle = std::clamp(jd.value("titleStyle", 0), 0, 1);
    dw.company = jd.value("company", "");
    dw.checkedBy = jd.value("checkedBy", "");
    dw.approvedBy = jd.value("approvedBy", "");
    dw.surface = jd.value("surface", "");
    dw.weight = jd.value("weight", "");
    if (jd.contains("fields"))
        for (const json& j : jd.at("fields")) if (j.is_array() && j.size() == 2 && dw.fields.size() < 8) dw.fields.push_back({j[0].get<std::string>(), j[1].get<std::string>()});
    if (jd.contains("logo")) {
        dw.logo.data = jd.at("logo").value("data", std::string());
        dw.logo.ext = jd.at("logo").value("ext", ".png");
        dw.logo.ratio = std::clamp(jd.at("logo").value("ratio", 1.0f), 0.01f, 100.0f);
    }
    if (jd.contains("follow"))
        for (const auto& [k, j] : jd.at("follow").items()) {
            DrawingFollow& f = dw.follow[std::stoi(k)];
            f.x = j.at("x").get<std::vector<float>>();
            f.y = j.at("y").get<std::vector<float>>();
            for (const json& c : j.at("round")) f.round.push_back({c.at(0).get<float>(), c.at(1).get<float>(), c.at(2).get<float>()});
        }
    return dw;
}

bool applyLook(DrawingSheet& sheet, const std::string& look) {
    try {
        json from = json::parse(look);
        dropNulls(from);
        if (from.value("app", "") != "ParametricCAD drawing template") return false;
        json to = sheetToJson(sheet);
        // what is typed in a box of the same name stays
        if (from.contains("fields") && to.contains("fields"))
            for (json& f : from["fields"])
                for (const json& had : to["fields"]) if (had.at(0) == f.at(0) && !had.at(1).get<std::string>().empty()) f = had;
        for (const char* k : kLook) {
            if (!from.contains(k) && (std::string(k) == "turned" || std::string(k) == "fill")) continue;  // (a template from before they were there)
            to.erase(k);
            if (from.contains(k)) to[k] = from[k];
        }
        sheet = sheetFromJson(to);
        return true;
    } catch (const std::exception&) { return false; }
}

bool loadDocument(const std::string& text, Document& doc, std::string& error) {
    try {
        json root = json::parse(text);
        dropNulls(root);
        if (root.value("app", "") != "ParametricCAD") { error = "Not a ParametricCAD file"; return false; }
        Document d;
        d.nextId = root.value("nextId", 1);
        if (root.contains("color")) {
            d.color = toColor(root.at("color"));
        }
        if (root.contains("hiddenBodies")) d.hiddenBodies = root.at("hiddenBodies").get<std::set<int>>();
        if (root.contains("bodyNames"))
            for (const auto& [k, n] : root.at("bodyNames").items()) d.bodyNames[std::stoi(k)] = n.get<std::string>();
        if (root.contains("components"))
            for (const json& jc : root.at("components")) {
                Component c;
                c.id = jc.value("id", 0);
                c.name = jc.value("name", std::string());
                c.bodies = jc.value("bodies", std::vector<int>());
                c.fixed = jc.value("fixed", false);
                c.inserted = jc.value("inserted", false);
                c.parent = jc.value("parent", -1);
                c.after = jc.value("after", 0);
                if (jc.contains("then")) c.then = jc["then"].get<std::vector<std::pair<int, float>>>();
                d.components.push_back(c);
            }
        if (root.contains("rigidGroups"))
            for (const json& jg : root.at("rigidGroups")) {
                RigidGroup g;
                g.id = jg.value("id", 0);
                g.name = jg.value("name", std::string());
                g.bodies = jg.value("bodies", std::vector<int>());
                g.off = jg.value("off", false);
                g.after = jg.value("after", 0);
                if (jg.contains("then")) g.then = jg["then"].get<std::vector<std::pair<int, float>>>();
                d.rigidGroups.push_back(g);
            }
        if (root.contains("okTouch"))
            for (const json& p : root.at("okTouch"))
                if (p.is_array() && p.size() == 2) d.okTouch.push_back({p[0].get<int>(), p[1].get<int>()});
        if (root.contains("render")) {
            const json& jr = root.at("render");
            RenderScene& rs = d.render;
            rs.env = std::clamp(jr.value("env", 0), 0, rnd::kEnvCount - 1);
            rs.floor = jr.value("floor", true);
            rs.reflect = std::clamp(jr.value("reflect", 1), 0, 2);
            rs.back = std::clamp(jr.value("back", jr.value("plainBack", false) ? 1 : 0), 0, (int)rnd::kBackNone);
            rs.lightTurn = jr.value("lightTurn", 80.0f);
            rs.lightHeight = jr.value("lightHeight", 50.0f);
            rs.softness = jr.value("softness", 0.45f);
            rs.brightness = jr.value("brightness", 1.0f);
            rs.size = std::clamp(jr.value("size", 2), 0, rnd::kSizeCount - 1);
            rs.quality = std::clamp(jr.value("quality", 1), 0, rnd::kQualityCount - 1);
            rs.contrast = std::clamp(jr.value("contrast", 0.0f), -1.0f, 1.0f);
            rs.warmth = std::clamp(jr.value("warmth", 0.0f), -1.0f, 1.0f);
            rs.saturation = std::clamp(jr.value("saturation", 1.0f), 0.0f, 2.0f);
            rs.edge = std::clamp(jr.value("edge", 0.2f), 0.0f, 5.0f);
            rs.lens = std::clamp(jr.value("lens", 29.0f), 10.0f, 300.0f);
            rs.blur = std::clamp(jr.value("blur", 0.0f), 0.0f, 100.0f);
            if (jr.contains("backColour")) rs.backColour = toColor(jr.at("backColour"));
            if (jr.contains("focus")) { rs.focusSet = true; rs.focus = toVec3(jr.at("focus")); }
            if (jr.contains("ownSize")) { rs.ownW = std::clamp(jr.at("ownSize").at(0).get<int>(), 16, 8192); rs.ownH = std::clamp(jr.at("ownSize").at(1).get<int>(), 16, 8192); }
            rs.ownName = jr.value("ownName", "");
            rs.ownData = jr.value("ownData", "");
            if (jr.value("ownLight", false) && !rs.ownData.empty()) rs.env = rnd::kEnvFile;
            if (jr.contains("materials"))
                for (const auto& [k, n] : jr.at("materials").items()) {
                    int m = rnd::findMaterial(n.get<std::string>());
                    if (m >= 0) rs.materials[std::stoi(k)] = m;
                }
            auto tweak = [&](const json& j) {
                RenderTweak t;
                if (j.contains("colour")) t.colour = toColor(j.at("colour"));
                t.rough = std::min(j.value("rough", -1.0f), 1.0f);
                t.scale = std::clamp(j.value("scale", 1.0f), 0.05f, 50.0f);
                return t;
            };
            if (jr.contains("tweaks"))
                for (const auto& [k, t] : jr.at("tweaks").items()) rs.tweaks[std::stoi(k)] = tweak(t);
            if (jr.contains("faces"))
                for (const json& j : jr.at("faces")) {
                    RenderFace f;
                    const std::vector<EdgeRef> face = edgesFromJson(j.at("face"));
                    if (face.empty()) continue;
                    f.face = face[0];
                    f.body = j.value("body", 0);
                    f.material = std::max(0, rnd::findMaterial(j.value("material", "")));
                    if (j.contains("tweak")) f.tweak = tweak(j.at("tweak"));
                    rs.faces.push_back(f);
                }
            if (jr.contains("decals"))
                for (const json& j : jr.at("decals")) {
                    RenderDecal d;
                    const std::vector<EdgeRef> face = edgesFromJson(j.at("face"));
                    if (face.empty()) continue;
                    d.face = face[0];
                    d.name = j.value("name", ""); d.data = j.value("data", ""); d.ext = j.value("ext", ".png");
                    d.body = j.value("body", 0);
                    if (j.contains("move")) d.move = toVec2(j.at("move"));
                    d.width = std::clamp(j.value("width", 30.0f), 0.1f, 10000.0f);
                    d.turn = j.value("turn", 0.0f);
                    d.opacity = std::clamp(j.value("opacity", 100.0f), 0.0f, 100.0f);
                    d.mirrored = j.value("mirrored", false);
                    rs.decals.push_back(d);
                }
        }
        if (root.contains("stress")) {
            const json& js = root.at("stress");
            StressStudy& st = d.stress;
            auto faces = [](const json& j, const char* name = "faces") {
                std::vector<StressFace> out;
                if (j.contains(name))
                    for (const json& f : j.at(name))
                        out.push_back({{f.at(0).get<float>(), f.at(1).get<float>(), f.at(2).get<float>()},
                                       {f.at(3).get<float>(), f.at(4).get<float>(), f.at(5).get<float>()},
                                       f.size() > 6 ? std::clamp(f.at(6).get<float>(), 0.0f, 1e4f) : 0.0f, f.size() > 7 ? f.at(7).get<int>() : -1});
                return out;
            };
            st.body = js.value("body", -1);
            st.weight = js.value("weight", false);
            st.detail = std::clamp(js.value("detail", 1), 0, 2);
            st.layers = std::clamp(js.value("layers", 0), 0, 3);  // studies from before v1.24 did not count the layers
            st.infill = std::clamp(js.value("infill", 100.0f), 0.0f, 100.0f);
            st.walls = std::clamp(js.value("walls", 1.2f), 0.0f, 1000.0f);
            st.probes = faces(js, "probes");
            if (st.probes.size() > 8) st.probes.resize(8);
            st.kind = std::clamp(js.value("kind", 0), 0, 4);
            st.bothWays = js.value("bothWays", false);
            st.keep = std::clamp(js.value("keep", 50.0f), 10.0f, 95.0f);
            if (js.contains("drop")) {
                const json& d = js.at("drop");
                if (d.value("open", false)) st.kind = 5;
                st.dropHigh = std::clamp(d.value("high", 1000.0f), 1.0f, 1e6f);
                st.dropOn = std::clamp(d.value("on", 0), 0, 6);
                const std::vector<StressFace> spot = faces(d, "spot");
                if (!spot.empty()) st.dropSpot = spot[0];
                else if (st.dropOn == 6) st.dropOn = 0;
            }
            st.air = std::clamp(js.value("air", 20.0f), -273.0f, 5000.0f);
            st.cooling = std::clamp(js.value("cooling", 10.0f), 0.0f, 1e5f);
            if (js.contains("warm"))
                for (const json& j : js.at("warm")) {
                    StressHeat w{j.value("fixed", true), faces(j), std::clamp(j.value("amount", 60.0f), -1e5f, 1e5f)};
                    if (!w.faces.empty()) st.warm.push_back(w);
                }
            auto material = [](const json& j) {
                const std::string mat = j.value("material", "");
                for (size_t m = 0; m < fea::materials().size(); m++) if (mat == fea::materials()[m].name) return (int)m;
                return 0;
            };
            st.material = material(js);
            st.join = std::clamp(js.value("join", 0.05f), 0.001f, 10.0f);
            if (js.contains("more"))
                for (const json& j : js.at("more"))
                    if (st.more.size() < 19) st.more.push_back({j.value("body", 0), material(j)});
            st.touch = std::clamp(js.value("touch", 0), 0, 2);
            st.grip = std::clamp(js.value("grip", 0.3f), 0.0f, 2.0f);
            if (js.contains("touches"))
                for (const json& j : js.at("touches")) st.touches.push_back({j.at(0).get<int>(), j.at(1).get<int>(), std::clamp(j.at(2).get<int>(), 0, 2)});
            if (js.contains("holds"))
                for (const json& j : js.at("holds")) {
                    StressHold h{std::clamp(j.value("kind", 0), 0, 3), faces(j), std::clamp(j.value("tight", 0.0f), 0.0f, 1e6f), j.value("turned", false)};
                    if (!h.faces.empty()) st.holds.push_back(h);
                }
            if (js.contains("cases"))
                for (const json& j : js.at("cases"))
                    if (st.cases.size() < 6) st.cases.push_back({j.value("name", ""), j.value("weight", false)});
            st.caseAt = std::clamp(js.value("caseAt", 0), 0, std::max(0, (int)st.cases.size() - 1));
            if (js.contains("loads"))
                for (const json& j : js.at("loads")) {
                    StressLoad l;
                    l.kind = std::clamp(j.value("kind", 0), 0, 2);
                    l.faces = faces(j);
                    l.amount = std::clamp(j.value("amount", 100.0f), 0.0f, 1e7f);
                    l.dir = std::clamp(j.value("dir", 0), 0, l.kind == 0 ? 8 : 1);
                    if (j.contains("sizes"))
                        for (const json& v : j.at("sizes")) if (l.sizes.size() < st.cases.size()) l.sizes.push_back(std::clamp(v.get<float>(), 0.0f, 1e7f));
                    if (j.contains("way")) l.way = {j.at("way").at(0).get<float>(), j.at("way").at(1).get<float>(), j.at("way").at(2).get<float>()};
                    if (!l.faces.empty()) st.loads.push_back(l);
                }
        }
        if (root.contains("drawing")) d.drawing = sheetFromJson(root.at("drawing"));
        if (root.contains("otherSheets"))
            for (const json& j : root.at("otherSheets")) d.otherSheets.push_back(sheetFromJson(j));
        d.sheetAt = std::clamp(root.value("sheetAt", 0), 0, (int)d.otherSheets.size());
        if (root.contains("bodyColors"))
            for (const auto& [k, c] : root.at("bodyColors").items())
                d.bodyColors[std::stoi(k)] = toColor(c);
        if (root.contains("fonts"))
            for (const auto& [name, data] : root.at("fonts").items()) {
                d.fonts[name] = data.get<std::string>();
                registerFont(name, fromBase64(d.fonts[name]));
            }
        if (root.contains("params"))
            for (const json& jp : root.at("params")) {
                Param p;
                p.name = jp.value("name", "");
                p.expr = jp.value("expr", "0");
                p.unit = jp.value("unit", "");
                p.comment = jp.value("comment", "");
                d.params.push_back(p);
            }
        if (root.contains("views"))
            for (const json& jv : root.at("views")) {
                SavedView v;
                v.name     = jv.value("name", "View");
                const std::vector<float> t = jv.value("target", std::vector<float>());
                if (t.size() == 3) v.target = {t[0], t[1], t[2]};
                v.yaw      = jv.value("yaw", 0.0f);
                v.pitch    = jv.value("pitch", 0.0f);
                v.distance = std::clamp(jv.value("distance", 100.0f), 0.01f, 1e6f);
                d.views.push_back(v);
            }
        if (root.contains("groups"))
            for (const json& jg : root.at("groups")) {
                StepGroup g;
                g.id     = jg.value("id", 0);
                g.name   = jg.value("name", "Group");
                g.steps  = jg.value("steps", std::vector<int>());
                g.folded = jg.value("folded", false);
                d.groups.push_back(g);
            }
        if (root.contains("variants"))
            for (const json& jv : root.at("variants")) {
                Variant v;
                v.name = jv.value("name", "");
                if (jv.contains("values")) v.values = jv.at("values").get<std::map<std::string, std::string>>();
                d.variants.push_back(v);
            }
        for (const json& jf : root.at("features")) {
            Feature f;
            f.id     = jf.at("id").get<int>();
            f.name   = jf.value("name", "");
            f.hidden = jf.value("hidden", false);
            f.suppressed = jf.value("suppressed", false);
            f.runToEnd = jf.value("runToEnd", false);
            if (jf.contains("exprs")) f.exprs = jf.at("exprs").get<std::map<std::string, std::string>>();
            if (jf.contains("numberNames")) f.numberNames = jf.at("numberNames").get<std::map<std::string, std::string>>();
            std::string type = jf.at("type").get<std::string>();
            if (type == "sketch") {
                f.type = FeatureType::Sketch;
                f.planeName = jf.value("planeName", "");
                f.planeOffset = jf.value("planeOffset", 0.0f);
                f.planeTilt = jf.value("planeTilt", 0.0f);
                f.conId = jf.value("conId", -1);
                f.canvasData = jf.value("canvasData", std::string());
                f.canvasExt = jf.value("canvasExt", std::string(".png"));
                f.canvasWidth = jf.value("canvasWidth", 100.0f);
                f.canvasOpacity = jf.value("canvasOpacity", 50.0f);
                f.canvasPos = {jf.value("canvasX", 0.0f), jf.value("canvasY", 0.0f)};
                const json& p = jf.at("plane");
                f.plane = {toVec3(p.at("origin")), toVec3(p.at("u")), toVec3(p.at("v")), toVec3(p.at("n"))};
                f.nextShapeId = jf.value("nextShapeId", 1);
                f.attachFeature = jf.value("attachFeature", -1);
                f.attachCap = jf.value("attachCap", 1);
                if (jf.contains("dims"))
                    for (const json& jd : jf.at("dims"))
                        f.dims.push_back({jd.at(0).get<int>(), jd.at(1).get<int>(), jd.at(2).get<int>(), jd.at(3).get<int>(), jd.at(4).get<float>(), jd.at(5).get<float>()});
                if (jf.contains("face")) f.edges = edgesFromJson(jf.at("face"));
                if (jf.contains("rules"))
                    for (const json& jr : jf.at("rules")) {
                        SketchRule r;
                        r.type = (RuleType)jr.value("t", 0);
                        for (const json& ref : jr.at("r")) r.refs.push_back({ref.at(0).get<int>(), (RefKind)std::clamp(ref.at(1).get<int>(), 0, (int)RefKind::AxisY), ref.at(2).get<int>()});
                        r.value = jr.value("v", 0.0f);
                        r.flag = jr.value("f", 0);
                        if (jr.contains("at")) r.at = toVec2(jr.at("at"));
                        if (jr.contains("e")) r.exprs = jr.at("e").get<std::map<std::string, std::string>>();
                        if (jr.contains("lo")) r.labelOffset = toVec2(jr.at("lo"));
                        if (jr.contains("rim"))
                            for (int k = 0; k < 2; k++) r.rim[k] = std::clamp(jr.at("rim").at(k).get<int>(), -1, 1);
                        r.across = jr.value("across", false);
                        r.driven = jr.value("d", false);
                        r.name = jr.value("n", "");
                        f.rules.push_back(r);
                    }
                for (const json& js : jf.at("shapes")) {
                    Shape s;
                    s.id = js.at("id").get<int>();
                    std::string st = js.at("type").get<std::string>();
                    s.type = st == "rect" ? ShapeType::Rect : st == "circle" ? ShapeType::Circle
                           : st == "slot" ? ShapeType::Slot : st == "polygon" ? ShapeType::Polygon
                           : st == "text" ? ShapeType::Text : st == "offset" ? ShapeType::Offset : st == "ellipse" ? ShapeType::Ellipse : st == "gear" ? ShapeType::Gear : ShapeType::Polyline;
                    if (s.type == ShapeType::Polyline && st != "polyline") { error = "This design was made with a newer version of ParametricCAD (it has a shape called \"" + st + "\"). Update the program to open it."; return false; }
                    s.text = js.value("text", "");
                    s.font = js.value("font", "");
                    s.sourceShape = js.value("sourceShape", -1);
                    s.pos = toVec2(js.at("pos"));
                    if (js.contains("pos2")) s.pos2 = toVec2(js.at("pos2"));
                    s.sides = js.value("sides", 6);
                    s.starInner = js.value("starInner", 0.0f);
                    s.rotation = js.value("rotation", 0.0f);
                    s.w = js.value("w", 0.0f); s.h = js.value("h", 0.0f);
                    s.diameter = js.value("diameter", 0.0f); s.radius = js.value("radius", 0.0f);
                    s.closed = js.value("closed", false);
                    s.construction = js.value("construction", false);
                    s.centred = js.value("centred", false);
                    if (js.contains("link")) s.link = edgesFromJson(js.at("link"));
                    s.section = js.value("section", false);
                    s.borrowed = js.value("borrowed", false);
                    s.spline = js.value("spline", false);
                    for (const json& p2 : js.at("pts")) s.pts.push_back(toVec2(p2));
                    if (js.contains("bulges")) s.bulges = js.at("bulges").get<std::vector<float>>();
                    if (js.contains("exprs")) s.exprs = js.at("exprs").get<std::map<std::string, std::string>>();
                    if (js.contains("numberNames")) s.numberNames = js.at("numberNames").get<std::map<std::string, std::string>>();
                    if (js.contains("cons"))
                        for (const json& jc : js.at("cons"))
                            s.cons.push_back({(ConstraintType)jc.value("type", 0), jc.value("seg", 0), jc.value("value", 0.0f), jc.value("seg2", -1)});
                    f.shapes.push_back(s);
                }
            } else {
                f.type      = type == "revolve" ? FeatureType::Revolve : type == "pattern" ? FeatureType::Pattern
                            : type == "mirror" ? FeatureType::Mirror : type == "loft" ? FeatureType::Loft : type == "hole" ? FeatureType::Hole : type == "sweep" ? FeatureType::Sweep : type == "edgefillet" ? FeatureType::EdgeFillet : type == "bodyshell" ? FeatureType::BodyShell : type == "move" ? FeatureType::Move : type == "thread" ? FeatureType::Thread : type == "combine" ? FeatureType::Combine : type == "joint" ? FeatureType::Joint : type == "import" ? FeatureType::Import : type == "split" ? FeatureType::Split : type == "scale" ? FeatureType::Scale : type == "layflat" ? FeatureType::LayFlat : type == "presspull" ? FeatureType::PressPull : type == "coil" ? FeatureType::Coil : type == "rib" ? FeatureType::Rib : type == "sheetmetal" ? FeatureType::SheetMetal : type == "flange" ? FeatureType::Flange : type == "bend" ? FeatureType::Bend : type == "unfold" ? FeatureType::Unfold : type == "refold" ? FeatureType::Refold : type == "construct" ? FeatureType::Construct : type == "remove" ? FeatureType::Remove : type == "deleteface" ? FeatureType::DeleteFace : type == "draft" ? FeatureType::Draft : type == "thicken" ? FeatureType::Thicken : type == "emboss" ? FeatureType::Emboss : type == "splitface" ? FeatureType::SplitFace : type == "replaceface" ? FeatureType::ReplaceFace : type == "web" ? FeatureType::Web : type == "bounding" ? FeatureType::Bounding : type == "fitgap" ? FeatureType::FitGap : FeatureType::Extrude;
                // Not a step this version knows: opened as something else, the next save would destroy it
                if (f.type == FeatureType::Extrude && type != "extrude") { error = "This design was made with a newer version of ParametricCAD (it has a step called \"" + type + "\"). Update the program to open it."; return false; }
                if (f.type == FeatureType::Construct) {
                    f.conKind = (ConKind)std::clamp(jf.value("conKind", 0), 0, kConKinds - 1);
                    if (jf.contains("conRefs"))
                        for (const json& jr : jf.at("conRefs")) {
                            ConRef r;
                            r.kind = (ConRef::Kind)std::clamp(jr.at(0).get<int>(), 0, (int)ConRef::SketchPoint);
                            r.id = jr.at(1).get<int>(); r.shape = jr.at(2).get<int>(); r.index = jr.at(3).get<int>(); r.body = jr.at(4).get<int>();
                            f.conRefs.push_back(r);
                        }
                }
                f.conId = jf.value("conId", -1);
                f.conId2 = jf.value("conId2", -1);
                f.mirrorAt = std::clamp(jf.value("mirrorAt", 0), 0, 2);
                if (jf.contains("edges")) f.edges = edgesFromJson(jf.at("edges"));
                f.edgeSize = jf.value("edgeSize", 2.0f);
                f.edgeChamfer = jf.value("edgeChamfer", false);
                f.edgeTwo = jf.value("edgeTwo", false);
                f.edgeSize2 = jf.value("edgeSize2", 4.0f);
                f.splitBy = std::clamp(jf.value("splitBy", 0), 0, 2);
                f.straight = jf.value("straight", false);
                if (jf.contains("move")) f.move = toVec3(jf.at("move"));
                f.moveAxis = jf.value("moveAxis", 1);
                f.copyBody = jf.value("copyBody", 0);
                if (jf.contains("copyBodies")) f.copyBodies = jf["copyBodies"].get<std::vector<int>>();
                if (jf.contains("turn")) f.turn = toVec3(jf.at("turn"));
                f.pivotKind = std::clamp(jf.value("pivotKind", 0), 0, 2);
                if (jf.contains("pivot")) f.pivot = toVec3(jf.at("pivot"));
                f.holeTip = jf.value("holeTip", 0.0f);
                f.holeSink = jf.value("holeSink", 90.0f);
                f.holeRoof = std::clamp(jf.value("holeRoof", 0), 0, 2);
                f.holeSkin = jf.value("holeSkin", 0.0f);
                f.pegKind = std::clamp(jf.value("pegKind", 0), 0, 3);
                f.pegCount = std::clamp(jf.value("pegCount", 2), 1, 12);
                f.pegBody = jf.value("pegBody", 0);
                f.pegD = jf.value("pegD", 5.0f);
                f.pegDeep = jf.value("pegDeep", 8.0f);
                f.holeOff1 = jf.value("holeOff1", 10.0f);
                f.holeOff2 = jf.value("holeOff2", 10.0f);
                f.primitive = jf.value("primitive", 0);
                f.holePlaced = jf.value("holePlaced", false);
                f.pullRound = jf.value("pullRound", false);
                if (jf.contains("holeRound"))
                    for (const json& h : jf.at("holeRound"))
                        if (const std::vector<EdgeRef> e = edgesFromJson(h.at("edge")); !e.empty()) f.holeRound[h.value("shape", -1)] = e[0];
                if (jf.contains("holeMore"))
                    for (const json& h : jf.at("holeMore")) f.holeMore.push_back({h.value("shape", -1), h.value("off1", 10.0f), h.value("off2", 10.0f)});
                f.body = jf.value("body", 1);
                f.combineOp = jf.value("combineOp", 0);
                f.keepTool = jf.value("keepTool", false);
                if (f.type == FeatureType::Scale) f.scale = jf.value("scale", 1.0f);
                if (f.type == FeatureType::Import) {
                    f.meshFile = jf.value("meshFile", std::string());
                    f.canvasData = jf.value("canvasData", std::string());
                    f.canvasExt = jf.value("canvasExt", std::string(".png"));
                    f.canvasWidth = jf.value("canvasWidth", 100.0f);
                    f.thin = jf.value("thin", 0.8f);
                    std::vector<float>    verts;
                    std::vector<uint32_t> tris;
                    bool read = meshFromText(jf.value("meshVerts", std::string()), verts) && meshFromText(jf.value("meshTris", std::string()), tris);
                    std::vector<uint32_t> faces;
                    std::vector<double>   surfaces;
                    if (jf.contains("meshSurfaces") && meshFromText(jf.value("meshFaces", std::string()), faces) &&
                        meshFromText(jf.value("meshSurfaces", std::string()), surfaces) && faces.size() == tris.size() / 3) {
                        f.meshFaces = std::move(faces);
                        f.meshSurfaces = std::move(surfaces);
                    }
                    f.meshVerts = std::move(verts);
                    f.meshTris = std::move(tris);
                    if (!read) {
                        error = "The mesh in " + f.name + " is damaged";
                        return false;
                    }
                    f.scale = jf.value("scale", 1.0f);
                    f.linkPath = jf.value("linkPath", std::string());
                    f.linkRel = jf.value("linkRel", std::string());
                    f.linkStamp = jf.value("linkStamp", 0LL);
                    f.meshPlace = jf.value("meshPlace", true);
                    f.meshReduce = jf.value("meshReduce", 0.0f);
                    f.meshFixed = jf.value("meshFixed", std::string());
                    if (jf.contains("parts"))
                        for (const json& jp : jf.at("parts")) {
                            LinkPart p;
                            p.source = jp.value("source", 1);
                            p.body = std::max(1, jp.value("body", 1));
                            p.first = jp.value("first", 0u);
                            p.end = jp.value("end", 0u);
                            p.name = jp.value("name", std::string());
                            p.path = jp.value("path", std::vector<std::string>());
                            if (p.first > p.end || p.end > f.meshTris.size() || p.first % 3 || p.end % 3) { error = "The mesh in " + f.name + " is damaged"; return false; }
                            f.parts.push_back(p);
                        }
                }
                f.motion = jf.value("motion", 0);
                f.motionMin = jf.value("motionMin", 0.0f);
                f.motionMax = jf.value("motionMax", 90.0f);
                auto vec3 = [&](const char* key, Vector3& v) {
                    if (jf.contains(key) && jf[key].is_array() && jf[key].size() == 3) v = {jf[key][0].get<float>(), jf[key][1].get<float>(), jf[key][2].get<float>()};
                };
                vec3("hingeA", f.hingeA);
                vec3("hingeB", f.hingeB);
                f.hingeAngle = jf.value("hingeAngle", 0.0f);
                f.linkJoint = jf.value("linkJoint", -1);
                f.linkRatio = jf.value("linkRatio", 1.0f);
                f.asBuilt = jf.value("asBuilt", false);
                f.jointFlip = jf.value("flip", false);
                f.closes = jf.value("closes", false);
                f.posed = jf.value("posed", false);
                f.builtAt = jf.value("builtAt", 0.0f);
                if (jf.contains("ringAt")) f.ringAt = jf["ringAt"].get<std::vector<std::pair<int, float>>>();
                f.tiltX = jf.value("tiltX", 0.0f);
                f.tiltY = jf.value("tiltY", 0.0f);
                f.axesTurn = jf.value("axesTurn", 0.0f);
                f.endless = jf.value("endless", false);
                f.screwPitch = jf.value("screwPitch", 0.0f);
                for (int k = 0; k < 2; k++) {
                    if (jf.contains("wayMin") && jf["wayMin"].is_array() && jf["wayMin"].size() == 2) f.wayMin[k] = jf["wayMin"][k].get<float>();
                    if (jf.contains("wayMax") && jf["wayMax"].is_array() && jf["wayMax"].size() == 2) f.wayMax[k] = jf["wayMax"][k].get<float>();
                }
                f.offX = jf.value("offX", 0.0f);
                f.offY = jf.value("offY", 0.0f);
                if (jf.contains("snaps") && jf["snaps"].is_array() && jf["snaps"].size() == 2)
                    for (int k = 0; k < 2; k++) {
                        const json& js = jf["snaps"][k];
                        f.snaps[k].kind = std::clamp(js.value("kind", 0), 0, 3);
                        if (js.contains("off") && js["off"].size() == 3) f.snaps[k].off = {js["off"][0].get<float>(), js["off"][1].get<float>(), js["off"][2].get<float>()};
                    }
                if (jf.contains("bodies")) f.moveBodies = jf["bodies"].get<std::vector<int>>();
                f.pitch = jf.value("pitch", 1.25f);
                f.threadRight = jf.value("threadRight", false);
                f.threadExact = jf.value("threadExact", false);
                f.threadOnFace = jf.value("threadOnFace", false);
                f.threadFull = jf.value("threadFull", false);
                f.threadInside = jf.value("threadInside", false);
                f.clearance = jf.value("clearance", 0.2f);
                f.coilTurns = jf.value("coilTurns", 5.0f);
                f.coilWire = jf.value("coilWire", 2.0f);
                f.coilSquare = jf.value("coilSquare", false);
                f.sheetThickness = jf.value("sheetThickness", 1.5f);
                f.bendRadius = jf.value("bendRadius", 1.5f);
                f.kFactor = jf.value("kFactor", 0.44f);
                f.sheetFlat = jf.value("sheetFlat", false);
                f.edgeOwner = jf.value("edgeOwner", 0);
                f.edgeSeg = jf.value("edgeSeg", 0);
                if (jf.contains("moreEdges"))
                    for (const json& e : jf["moreEdges"])
                        if (e.is_array() && e.size() == 3) f.moreEdges.push_back({e[0].get<int>(), e[1].get<int>(), e[2].get<int>()});
                f.edgeKey = jf.value("edgeKey", 0);
                if (jf.contains("edgeAt")) {
                    std::vector<Feature::SheetEdge> all = sheet::sheetEdges(f);
                    for (size_t k = 0; k < all.size() && k < jf["edgeAt"].size(); k++)
                        if (const json& e = jf["edgeAt"][k]; e.is_array() && e.size() == 5) { all[k].of = (int)e[0].get<float>(); all[k].a = {e[1].get<float>(), e[2].get<float>()}; all[k].b = {e[3].get<float>(), e[4].get<float>()}; }
                    if (!all.empty()) sheet::setSheetEdges(f, all);
                }
                f.bendPos = std::clamp(jf.value("bendPos", 0), 0, 2);
                f.heightFrom = std::clamp(jf.value("heightFrom", 0), 0, 2);
                f.widthKind = std::clamp(jf.value("widthKind", 0), 0, 2);
                f.sheetWidth = jf.value("sheetWidth", 20.0f);
                f.widthOff1 = jf.value("widthOff1", 5.0f);
                f.widthOff2 = jf.value("widthOff2", 5.0f);
                f.ownRadius = jf.value("ownRadius", -1.0f);
                f.hem = std::clamp(jf.value("hem", 0), 0, 4);
                f.hemGap = jf.value("hemGap", 1.0f);
                f.bendLine = std::clamp(jf.value("bendLine", 0), 0, 2);
                f.cornerGap = jf.value("cornerGap", -1.0f);
                f.reliefKind = std::clamp(jf.value("reliefKind", 0), 0, 2);
                f.cornerKind = std::clamp(jf.value("cornerKind", 0), 0, 2);
                f.reliefWidth = jf.value("reliefWidth", 1.5f);
                f.reliefDepth = jf.value("reliefDepth", 1.5f);
                f.cornerSize = jf.value("cornerSize", 3.0f);
                f.contour = jf.value("contour", false);
                f.convert = jf.value("convert", false);
                f.flatView = jf.value("flatView", false);
                f.sketchId2 = jf.value("sketchId2", -1);
                f.shapeId2  = jf.value("shapeId2", -1);
                f.pipeD = jf.value("pipeD", 0.0f);
                f.pipeWall = jf.value("pipeWall", 0.0f);
                f.loftHoles = jf.value("loftHoles", false);
                f.loftCentre = jf.value("loftCentre", false);
                f.loftClosed = jf.value("loftClosed", false);
                f.loftStart = std::clamp(jf.value("loftStart", 0), 0, 1);
                f.loftEnd = std::clamp(jf.value("loftEnd", 0), 0, 1);
                f.loftPull1 = jf.value("loftPull1", 1.0f);
                f.loftPull2 = jf.value("loftPull2", 1.0f);
                if (jf.contains("loftRails"))
                    for (const auto& e : jf["loftRails"])
                        if (e.is_array() && e.size() == 2) f.loftRails.push_back({e[0].get<int>(), e[1].get<int>()});
                if (jf.contains("loftMore"))
                    for (const auto& e : jf["loftMore"])
                        if (e.is_array() && e.size() == 2) f.loftMore.push_back({e[0].get<int>(), e[1].get<int>()});
                f.taper = jf.value("taper", 0.0f);
                f.twist = jf.value("twist", 0.0f);
                f.endScale = jf.value("endScale", 100.0f);
                f.wrapRadius = jf.value("wrapRadius", 0.0f);
                f.wrapAxis = jf.value("wrapAxis", 0);
                f.knurl = jf.value("knurl", 0.0f);
                f.knurlStraight = jf.value("knurlStraight", false);
                f.thin = jf.value("thin", 0.0f);
                f.endEdge = jf.value("endEdge", 0); f.endSize = jf.value("endSize", 2.0f);
                f.startEdge = jf.value("startEdge", 0); f.startSize = jf.value("startSize", 2.0f);
                f.shell = jf.value("shell", false); f.wall = jf.value("wall", 2.0f);
                f.shellOpenEnd = jf.value("shellOpenEnd", true);
                f.shellOpenStart = jf.value("shellOpenStart", false);
                f.holeType = jf.value("holeType", 0); f.holeThrough = jf.value("holeThrough", true);
                f.holeD2 = jf.value("holeD2", 12.0f); f.holeDepth2 = jf.value("holeDepth2", 4.0f);
                f.holeDia = jf.value("holeDia", 0.0f); f.holeScrew = jf.value("holeScrew", -1); f.holeKind = jf.value("holeKind", 0);
                f.holeFlip = jf.value("holeFlip", false);
                f.sourceId  = jf.value("sourceId", -1);
                f.circular  = jf.value("circular", false);
                f.alongPath = jf.value("alongPath", false);
                f.pathTurn  = jf.value("pathTurn", true);
                f.count     = jf.value("count", 3);
                f.spacing   = jf.value("spacing", 20.0f);
                f.direction = jf.value("direction", 0);
                f.count2     = jf.value("count2", 1);
                f.spacing2   = jf.value("spacing2", 20.0f);
                f.direction2 = jf.value("direction2", 2);
                f.sketchId  = jf.value("sketchId", -1);
                f.shapeId   = jf.value("shapeId", -1);
                if (jf.contains("moreShapes")) f.moreShapes = jf.at("moreShapes").get<std::vector<int>>();
                f.distance  = jf.value("distance", 10.0f);
                f.cut       = jf.value("cut", false);
                f.symmetric = jf.value("symmetric", false);
                f.extent = std::clamp(jf.value("extent", 0), 0, 2);
                f.twoSides = jf.value("twoSides", false);
                f.distance2 = jf.value("distance2", 10.0f);
                f.startOffset = jf.value("startOffset", 0.0f);
                f.axis      = jf.value("axis", 1);
                f.angle     = jf.value("angle", 360.0f);
            }
            d.features.push_back(f);
        }
        for (const Feature& f : d.features) d.nextId = std::max(d.nextId, f.id < 2147483647 ? f.id + 1 : f.id);  // a new step never gets a number that is taken
        syncComponents(d);
        for (Feature& f : d.features) {  // joints that drive each other in a circle: one of them stands on its own
            std::set<int> seen = {f.id};
            for (const Feature* k = d.find(f.linkJoint); k; k = d.find(k->linkJoint))
                if (!seen.insert(k->id).second) { if (k->id == f.id) f.linkJoint = -1; break; }
        }
        doc = d;
        return true;
    } catch (const std::exception& e) {
        error = std::string("Could not read file: ") + e.what();
        return false;
    }
}

// A metric M5 bolt (16 mm, hex head) or nut, with real printable threads.
static int addFastener(Document& doc, bool nut, int body, int insertAt) {
    const float af = 8, d = 5, pitch = 0.8f, head = 3.5f, len = 16, nutH = 4;
    std::vector<Feature> fs;
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = nut ? "Nut sketch" : "Head sketch";
    sk.plane = topPlane(); sk.planeName = "Top"; sk.hidden = true;
    Shape hex;
    hex.id = sk.nextShapeId++; hex.type = ShapeType::Polygon; hex.sides = 6; hex.diameter = af / std::cos(PI / 6); hex.rotation = 30;
    sk.shapes.push_back(hex);
    Shape circ;
    circ.id = sk.nextShapeId++; circ.type = ShapeType::Circle; circ.diameter = d; circ.construction = true;  // the thread's size and place
    sk.shapes.push_back(circ);
    fs.push_back(sk);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = nut ? "Nut" + std::to_string(e.id) : "Head" + std::to_string(e.id);
    e.sketchId = sk.id; e.shapeId = hex.id; e.distance = nut ? nutH : head; e.body = body;
    fs.push_back(e);
    if (nut) {
        Feature t;
        t.id = doc.nextId++; t.type = FeatureType::Thread; t.name = "Thread" + std::to_string(t.id);
        t.sketchId = sk.id; t.shapeId = circ.id; t.distance = nutH; t.pitch = pitch; t.threadInside = true; t.holeFlip = true; t.cut = true; t.body = body;
        fs.push_back(t);
    } else {
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Shaft sketch";
        s2.plane = topPlane(); s2.plane.origin = {0, head, 0}; s2.planeOffset = head; s2.planeName = "Top"; s2.hidden = true;
        Shape sc;
        sc.id = s2.nextShapeId++; sc.type = ShapeType::Circle; sc.diameter = d;
        s2.shapes.push_back(sc);
        fs.push_back(s2);
        Feature shaft;
        shaft.id = doc.nextId++; shaft.type = FeatureType::Extrude; shaft.name = "Shaft" + std::to_string(shaft.id);
        shaft.sketchId = s2.id; shaft.shapeId = sc.id; shaft.distance = len; shaft.body = body;
        fs.push_back(shaft);
        Feature t;
        t.id = doc.nextId++; t.type = FeatureType::Thread; t.name = "Thread" + std::to_string(t.id);
        t.sketchId = s2.id; t.shapeId = sc.id; t.distance = len; t.pitch = pitch; t.holeFlip = true; t.body = body;
        fs.push_back(t);
    }
    if (insertAt >= 0 && insertAt <= (int)doc.features.size()) doc.features.insert(doc.features.begin() + insertAt, fs.begin(), fs.end());
    else doc.features.insert(doc.features.end(), fs.begin(), fs.end());
    return fs.back().id;
}

// A box with a lid that pushes on, for electronics and odds and ends. Its sizes are parameters
// (box_w, box_d, box_h, box_wall, box_play) so the whole thing resizes from the Parameters window.
static int addEnclosure(Document& doc, int body, int insertAt) {
    std::string pre = "box";
    for (int n = 2; ; n++) {
        bool taken = false;
        for (const Param& p : doc.params) taken |= p.name == pre + "_w";
        if (!taken) break;
        pre = "box" + std::to_string(n);
    }
    const float W = 60, D = 40, H = 30, wall = 2, play = 0.2f, lipH = 4, lipWall = 1.5f, r = 3;
    std::string w = pre + "_w", d = pre + "_d", h = pre + "_h", wl = pre + "_wall", pl = pre + "_play";
    doc.params.push_back({w, "60", 0, ""});
    doc.params.push_back({d, "40", 0, ""});
    doc.params.push_back({h, "30", 0, ""});
    doc.params.push_back({wl, "2", 0, ""});
    doc.params.push_back({pl, "0.2", 0, ""});
    int lidBody = body + 1;
    for (const Feature& f : doc.features) lidBody = std::max(lidBody, f.body + 1);
    std::vector<Feature> fs;
    auto rect = [](int id, float x, float y, float rw, float rh, float rad) {
        Shape s; s.id = id; s.type = ShapeType::Rect; s.pos = {x, y}; s.w = rw; s.h = rh; s.radius = rad; return s;
    };
    // the box
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Box sketch";
    sk.plane = topPlane(); sk.planeName = "Top"; sk.hidden = true;
    Shape b = rect(sk.nextShapeId++, -W / 2, -D / 2, W, D, r);
    b.exprs = {{"x", "-" + w + " / 2"}, {"y", "-" + d + " / 2"}, {"w", w}, {"h", d}};
    sk.shapes.push_back(b);
    fs.push_back(sk);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Box";
    e.sketchId = sk.id; e.shapeId = b.id; e.distance = H; e.shell = true; e.wall = wall; e.shellOpenEnd = true; e.body = body;
    e.exprs = {{"distance", h}, {"wall", wl}};
    fs.push_back(e);
    // the lid, lying next to the box ready to print: a plate and a lip that fits inside the box
    Feature ls;
    ls.id = doc.nextId++; ls.type = FeatureType::Sketch; ls.name = "Lid sketch";
    ls.plane = topPlane(); ls.planeName = "Top"; ls.hidden = true;
    Shape plate = rect(ls.nextShapeId++, W / 2 + 10, -D / 2, W, D, r);
    plate.exprs = {{"x", w + " / 2 + 10"}, {"y", "-" + d + " / 2"}, {"w", w}, {"h", d}};
    ls.shapes.push_back(plate);
    fs.push_back(ls);
    Feature le;
    le.id = doc.nextId++; le.type = FeatureType::Extrude; le.name = "Lid";
    le.sketchId = ls.id; le.shapeId = plate.id; le.distance = wall; le.body = lidBody;
    le.exprs = {{"distance", wl}};
    fs.push_back(le);
    Feature lips;
    lips.id = doc.nextId++; lips.type = FeatureType::Sketch; lips.name = "Lip sketch";
    lips.plane = topPlane(); lips.plane.origin = {0, wall, 0}; lips.planeOffset = wall; lips.planeName = "Top"; lips.hidden = true;
    lips.exprs = {{"planeOffset", wl}};
    float in = wall + play;
    Shape lip = rect(lips.nextShapeId++, W / 2 + 10 + in, -D / 2 + in, W - 2 * in, D - 2 * in, std::max(0.5f, r - in));
    std::string inE = "(" + wl + " + " + pl + ")";
    lip.exprs = {{"x", w + " / 2 + 10 + " + inE}, {"y", "-" + d + " / 2 + " + inE}, {"w", w + " - 2 * " + inE}, {"h", d + " - 2 * " + inE}};
    lips.shapes.push_back(lip);
    fs.push_back(lips);
    Feature lipE;
    lipE.id = doc.nextId++; lipE.type = FeatureType::Extrude; lipE.name = "Lip";
    lipE.sketchId = lips.id; lipE.shapeId = lip.id; lipE.distance = lipH; lipE.shell = true; lipE.wall = lipWall; lipE.shellOpenEnd = true; lipE.body = lidBody;
    fs.push_back(lipE);
    bool used = false;
    for (const Feature& f : doc.features) used |= f.body == body && f.type != FeatureType::Sketch && f.type != FeatureType::Construct;
    if (!used && !doc.bodyNames.count(body)) doc.bodyNames[body] = "Box";
    doc.bodyNames[lidBody] = "Lid";
    if (insertAt >= 0 && insertAt <= (int)doc.features.size()) doc.features.insert(doc.features.begin() + insertAt, fs.begin(), fs.end());
    else doc.features.insert(doc.features.end(), fs.begin(), fs.end());
    applyParameters(doc);
    return e.id;
}

// A print-in-place hinge: two leaves lying flat, five knuckles round a pin, printed in one go and
// free to turn. Sizes are parameters: hinge_l (length), hinge_w (leaf width), hinge_play (gaps).
static int addHinge(Document& doc, int body, int insertAt) {
    std::string pre = "hinge";
    for (int n = 2; ; n++) {
        bool taken = false;
        for (const Param& p : doc.params) taken |= p.name == pre + "_l";
        if (!taken) break;
        pre = "hinge" + std::to_string(n);
    }
    std::string L = pre + "_l", W = pre + "_w", P = pre + "_play";
    doc.params.push_back({L, "40", 0, ""});
    doc.params.push_back({W, "15", 0, ""});
    doc.params.push_back({P, "0.4", 0, ""});
    const float D = 6, T = 3;  // knuckle diameter, leaf thickness (the knuckles sit on the ground)
    int bodyA = body, bodyB = body + 1;
    for (const Feature& f : doc.features) bodyB = std::max(bodyB, f.body + 1);
    std::vector<Feature> fs;
    auto sketch = [&](const std::string& name, bool right, const std::string& offsetExpr) {
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = name; sk.hidden = true;
        sk.plane = right ? rightPlane() : topPlane(); sk.planeName = right ? "Right" : "Top";
        if (!offsetExpr.empty()) sk.exprs["planeOffset"] = offsetExpr;
        return sk;
    };
    auto extrude = [&](const std::string& name, const Feature& sk, int shapeId, int b, const std::string& distExpr, float dist, bool cut = false) {
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = name;
        e.sketchId = sk.id; e.shapeId = shapeId; e.distance = dist; e.body = b; e.cut = cut;
        if (!distExpr.empty()) e.exprs["distance"] = distExpr;
        return e;
    };
    // knuckles: five pieces along X, A B A B A, each with a block joining it to its own leaf
    std::string seg = "(" + L + " / 5)";
    for (int k = 0; k < 5; k++) {
        bool a = k % 2 == 0;
        std::string start = "-" + L + " / 2 + " + std::to_string(k) + " * " + seg + (k > 0 ? " + " + P + " / 2" : "");
        std::string len = seg + (k > 0 ? " - " + P + " / 2" : "") + (k < 4 ? " - " + P + " / 2" : "");
        Feature sk = sketch("Knuckle " + std::to_string(k + 1), true, start);
        Shape c = makeCircle(sk.nextShapeId++, {0, T}, D);
        sk.shapes.push_back(c);
        // the joining block: from the axis out to under the leaf (sketch X here is -Z in the world)
        Shape blk = makeRect(sk.nextShapeId++, {a ? 0.0f : -(D / 2 + 1.0f), 0}, D / 2 + 1.0f, T);
        sk.shapes.push_back(blk);
        fs.push_back(sk);
        fs.push_back(extrude("Knuckle " + std::to_string(k + 1), sk, c.id, a ? bodyA : bodyB, len, 8));
        fs.push_back(extrude("Knuckle block " + std::to_string(k + 1), sk, blk.id, a ? bodyA : bodyB, len, 8));
    }
    // the leaves, clear of the other side's knuckles by the play
    Feature ls = sketch("Leaves", false, "");
    Shape la = makeRect(ls.nextShapeId++, {-20, D / 2 + 0.4f}, 40, 15);
    la.exprs = {{"x", "-" + L + " / 2"}, {"y", std::to_string(D / 2) + " + " + P}, {"w", L}, {"h", W}};
    Shape lb = makeRect(ls.nextShapeId++, {-20, -(D / 2 + 0.4f + 15)}, 40, 15);
    lb.exprs = {{"x", "-" + L + " / 2"}, {"y", "-(" + std::to_string(D / 2) + " + " + P + " + " + W + ")"}, {"w", L}, {"h", W}};
    ls.shapes = {la, lb};
    fs.push_back(ls);
    fs.push_back(extrude("Leaf A", ls, la.id, bodyA, "", T));
    fs.push_back(extrude("Leaf B", ls, lb.id, bodyB, "", T));
    // a hole through side B's knuckles, then the pin of side A through it
    Feature hs = sketch("Pin hole", true, "-" + L + " / 2");
    Shape hole = makeCircle(hs.nextShapeId++, {0, T}, 2.6f + 0.8f);
    hole.exprs = {{"diameter", "2.6 + 2 * " + P}};
    hs.shapes.push_back(hole);
    fs.push_back(hs);
    fs.push_back(extrude("Pin hole", hs, hole.id, bodyB, L, 40, true));
    Feature ps = sketch("Pin", true, "-" + L + " / 2");
    Shape pin = makeCircle(ps.nextShapeId++, {0, T}, 2.6f);
    ps.shapes.push_back(pin);
    fs.push_back(ps);
    fs.push_back(extrude("Pin", ps, pin.id, bodyA, L, 40));
    // Leaf B swings about the pin (as built: nothing moves in the model), so the motion study can open it
    Feature j;
    j.id = doc.nextId++; j.type = FeatureType::Joint; j.name = pre == "hinge" ? "Hinge" : "Hinge " + pre.substr(5);
    j.body = bodyB; j.sourceId = bodyA; j.asBuilt = true; j.distance = 0; j.angle = 0;
    j.edges.push_back({{0, T, D / 2 + 0.4f + 7.5f}, {}, {0, 1, 0}, {}, false});     // top of leaf B
    j.edges.push_back({{0, T, -(D / 2 + 0.4f + 7.5f)}, {}, {0, 1, 0}, {}, false});  // top of leaf A
    j.motion = 3; j.hingeA = {-20, T, 0}; j.hingeB = {20, T, 0}; j.motionMin = 0; j.motionMax = 180;
    fs.push_back(j);
    doc.bodyNames[bodyB] = "Leaf B";
    bool used = false;
    for (const Feature& f : doc.features) used |= f.body == bodyA && f.type != FeatureType::Sketch && f.type != FeatureType::Construct;
    if (!used && !doc.bodyNames.count(bodyA)) doc.bodyNames[bodyA] = "Leaf A";
    int first = fs[1].id;
    if (insertAt >= 0 && insertAt <= (int)doc.features.size()) doc.features.insert(doc.features.begin() + insertAt, fs.begin(), fs.end());
    else doc.features.insert(doc.features.end(), fs.begin(), fs.end());
    applyParameters(doc);
    return first;
}

// A snap-fit hook standing on a small base: a springy beam with a catch at the top (flat back so it
// holds, sloped front so it slides in). Length, thickness, catch and width are parameters.
static int addSnapHook(Document& doc, int body, int insertAt) {
    std::string pre = "snap";
    for (int n = 2; ; n++) {
        bool taken = false;
        for (const Param& p : doc.params) taken |= p.name == pre + "_l";
        if (!taken) break;
        pre = "snap" + std::to_string(n);
    }
    std::string L = pre + "_l", T = pre + "_t", H = pre + "_catch", W = pre + "_w";
    doc.params.push_back({L, "12", 0, ""});
    doc.params.push_back({T, "1.6", 0, ""});
    doc.params.push_back({H, "1", 0, ""});
    doc.params.push_back({W, "6", 0, ""});
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Snap hook"; sk.hidden = true;
    sk.plane = frontPlane(); sk.planeName = "Front";
    Shape hook;
    hook.id = sk.nextShapeId++; hook.type = ShapeType::Polyline; hook.closed = true;
    hook.pts = {{0, 0}, {1.6f, 0}, {1.6f, 12}, {2.6f, 12}, {1.6f, 13.8f}, {0, 13.8f}};
    hook.bulges = std::vector<float>(6, 0.0f);
    std::string top = "(" + L + " + 1.8 * " + H + ")";
    hook.exprs = {{"p1x", T}, {"p2x", T}, {"p2y", L}, {"p3x", T + " + " + H}, {"p3y", L}, {"p4x", T}, {"p4y", top}, {"p5y", top}};
    Shape base = makeRect(sk.nextShapeId++, {-3, -3}, 7.6f, 3);
    base.exprs = {{"w", T + " + 6"}};
    sk.shapes = {hook, base};
    std::vector<Feature> fs = {sk};
    for (const Shape* sh : {&hook, &base}) {
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = sh == &hook ? "Snap beam" : "Snap base";
        e.sketchId = sk.id; e.shapeId = sh->id; e.distance = 3; e.symmetric = true; e.body = body;
        e.exprs["distance"] = W + " / 2";
        fs.push_back(e);
    }
    int first = fs[1].id;
    if (insertAt >= 0 && insertAt <= (int)doc.features.size()) doc.features.insert(doc.features.begin() + insertAt, fs.begin(), fs.end());
    else doc.features.insert(doc.features.end(), fs.begin(), fs.end());
    applyParameters(doc);
    return first;
}

// A plate with holes that have 0.1 to 0.4 mm of room round a 10 mm pin, each with its number beside it, and the pin.
static int addFitTest(Document& doc, int insertAt) {
    const int body = doc.maxBody() + 1;  // never a piece of the part that is there
    auto sketch = [&](const char* name, float up) {
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = name; sk.hidden = true;
        sk.plane = topPlane(); sk.planeName = "Top";
        sk.plane.origin.y = up;
        return sk;
    };
    auto pull = [&](const char* name, const Feature& sk, int first, float by) {
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = name;
        e.sketchId = sk.id; e.shapeId = first; e.distance = by; e.body = body; e.cut = by < 0;
        return e;
    };
    Feature under = sketch("Fit test outline", 0), above = sketch("Fit test holes", 6);
    under.shapes.push_back(makeRect(under.nextShapeId++, {-33, -10}, 66, 24));
    Shape pin;
    pin.id = under.nextShapeId++; pin.type = ShapeType::Circle; pin.pos = {44, 0}; pin.diameter = 10;
    under.shapes.push_back(pin);
    std::vector<int> holes, words;
    for (int k = 1; k <= 4; k++) {
        Shape c;
        c.id = above.nextShapeId++; c.type = ShapeType::Circle; c.pos = {-40.0f + 16 * k, 0}; c.diameter = 10 + 0.2f * k;
        above.shapes.push_back(c);
        holes.push_back(c.id);
    }
    for (int k = 1; k <= 4; k++) {
        Shape t;
        t.id = above.nextShapeId++; t.type = ShapeType::Text; t.pos = {-43.8f + 16 * k, 7.6f}; t.h = 4; t.text = "0." + std::to_string(k);
        above.shapes.push_back(t);
        words.push_back(t.id);
    }
    Feature plate = pull("Fit test plate", under, under.shapes[0].id, 6), rod = pull("Fit test pin", under, pin.id, 16);
    Feature bores = pull("Fit test bores", above, holes[0], -6), marks = pull("Fit test numbers", above, words[0], -0.6f);
    rod.body = body + 1;
    rod.endEdge = 2; rod.endSize = 0.6f;
    bores.moreShapes.assign(holes.begin() + 1, holes.end());
    marks.moreShapes.assign(words.begin() + 1, words.end());
    const std::vector<Feature> fs = {under, plate, rod, above, bores, marks};
    if (insertAt >= 0 && insertAt <= (int)doc.features.size()) doc.features.insert(doc.features.begin() + insertAt, fs.begin(), fs.end());
    else doc.features.insert(doc.features.end(), fs.begin(), fs.end());
    applyParameters(doc);
    return plate.id;
}

int addPrimitiveFeatures(Document& doc, int kind, int body, int insertAt) {
    if (kind == 8) {  // a tube: a cylinder hollowed out with both ends open
        int id = addPrimitiveFeatures(doc, 1, body, insertAt);
        for (Feature& f : doc.features)
            if (f.id == id) { f.primitive = 5; f.shell = true; f.wall = 2; f.shellOpenEnd = true; f.shellOpenStart = true; f.name = "Tube" + std::to_string(id); }
        return id;
    }
    if (kind == 10) return addFitTest(doc, insertAt);
    if (kind == 9) return addSnapHook(doc, body, insertAt);
    if (kind == 7) return addHinge(doc, body, insertAt);
    if (kind == 6) return addEnclosure(doc, body, insertAt);
    if (kind == 4 || kind == 5) return addFastener(doc, kind == 5, body, insertAt);
    static const char* names[] = {"Box", "Cylinder", "Sphere", "Torus"};
    Feature sk;
    sk.id = doc.nextId++;
    sk.type = FeatureType::Sketch;
    sk.name = doc.newName(FeatureType::Sketch);
    bool upright = kind >= 2;  // sphere and torus: a profile on the Front plane spun around the vertical axis
    sk.plane = upright ? frontPlane() : topPlane();
    sk.planeName = upright ? "Front" : "Top";
    sk.hidden = true;
    Shape s;
    s.id = sk.nextShapeId++;
    if (kind == 0) { s.type = ShapeType::Rect; s.pos = {-10, -10}; s.w = 20; s.h = 20; s.centred = true; }
    else if (kind == 1) { s.type = ShapeType::Circle; s.pos = {0, 0}; s.diameter = 20; }
    else if (kind == 2) {  // half a circle, 20 across, resting on the ground
        s.type = ShapeType::Polyline;
        s.closed = true;
        s.pts = {{0, 0}, {10, 10}, {0, 20}};
        float q = std::tan(PI / 8);  // a quarter circle per segment
        s.bulges = {q, q, 0};
        s.diameter = 20;
    } else { s.type = ShapeType::Circle; s.pos = {15, 3}; s.diameter = 6; s.centred = true; }  // tube 6 across, 15 from the middle
    sk.shapes = {s};
    Feature f;
    f.id = doc.nextId++;
    f.type = kind <= 1 ? FeatureType::Extrude : FeatureType::Revolve;
    f.primitive = kind + 1;
    f.name = std::string(names[kind]) + std::to_string(f.id);
    f.sketchId = sk.id;
    f.shapeId = s.id;
    f.distance = 20;
    f.angle = 360;
    f.axis = 1;  // around the sketch's vertical axis
    f.body = body;
    if (insertAt >= 0 && insertAt <= (int)doc.features.size()) {
        doc.features.insert(doc.features.begin() + insertAt, f);
        doc.features.insert(doc.features.begin() + insertAt, sk);
    } else {
        doc.features.push_back(sk);
        doc.features.push_back(f);
    }
    return f.id;
}

// ---------------------------------------------------------------------------
// Variants (design table)
// ---------------------------------------------------------------------------
Variant captureVariant(const Document& doc, const std::string& name) {
    Variant v;
    v.name = name;
    for (const Param& p : doc.params) v.values[p.name] = p.expr;
    return v;
}

void useVariant(Document& doc, int index) {
    if (index < 0 || index >= (int)doc.variants.size()) return;
    for (Param& p : doc.params) {  // parameters the variant doesn't name keep their value
        auto it = doc.variants[index].values.find(p.name);
        if (it != doc.variants[index].values.end()) p.expr = it->second;
    }
}

int currentVariant(const Document& doc) {
    for (size_t i = 0; i < doc.variants.size(); i++) {
        bool same = true, any = false;
        for (const Param& p : doc.params) {
            auto it = doc.variants[i].values.find(p.name);
            if (it == doc.variants[i].values.end()) continue;
            any = true;
            if (it->second != p.expr) { same = false; break; }
        }
        if (same && any) return (int)i;
    }
    return -1;
}
