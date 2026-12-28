#include "SketchFollow.h"

#include "Geometry.h"
#include "SketchLines.h"
#include "raymath.h"

#include <cmath>

static Vector2 sub(Vector2 a, Vector2 b) { return {a.x - b.x, a.y - b.y}; }
static float dot(Vector2 a, Vector2 b) { return a.x * b.x + a.y * b.y; }
static float cross(Vector2 a, Vector2 b) { return a.x * b.y - a.y * b.x; }

static const Shape* shapeIn(const Feature& sk, int id) {
    for (const Shape& s : sk.shapes) if (s.id == id) return &s;
    return nullptr;
}

// Rectangles, polygons and rounded corners as the chain of lines that they look like
static Shape chainOf(const Shape& s) {
    if (s.type == ShapeType::Polyline && s.radius <= 0) return s;
    Feature f;
    f.shapes = {s};
    f.shapes[0].exprs.clear();
    f.nextShapeId = s.id + 1;
    loosen(f, s.id);
    return f.shapes[0];
}

std::vector<SketchSide> sketchSides(const Shape& shape) {
    std::vector<SketchSide> out;
    if (shape.type == ShapeType::Circle) {
        SketchSide c;
        c.round = true; c.c = shape.pos; c.r = shape.diameter / 2;
        return {c};
    }
    auto side = [&](Vector2 a, Vector2 b, float bulge) {
        SketchSide e;
        e.a = a; e.b = b; e.bulge = bulge;
        const Vector2 d = sub(b, a);
        if (std::fabs(bulge) > 1e-5f && Vector2Length(d) > 1e-6f) {
            e.arc = true;
            const float up = (1 - bulge * bulge) / (4 * bulge);  // from the middle of the chord to the centre, in chords
            e.c = {(a.x + b.x) / 2 - d.y * up, (a.y + b.y) / 2 + d.x * up};
            e.r = Vector2Distance(e.c, a);
        }
        out.push_back(e);
    };
    if (shape.type == ShapeType::Slot) {
        const Vector2 d = sub(shape.pos2, shape.pos);
        const float l = Vector2Length(d), r = shape.diameter / 2;
        if (l < 1e-5f) return out;
        const Vector2 n = {-d.y / l * r, d.x / l * r}, a = shape.pos, b = shape.pos2;
        side(sub(b, n), {b.x + n.x, b.y + n.y}, 1);
        side({a.x + n.x, a.y + n.y}, sub(a, n), 1);
        side(sub(a, n), sub(b, n), 0);
        side({b.x + n.x, b.y + n.y}, {a.x + n.x, a.y + n.y}, 0);
        return out;
    }
    const Shape s = chainOf(shape);
    if (s.type != ShapeType::Polyline || s.spline) return out;
    for (int i = 0; i < segmentCount(s); i++) side(s.pts[i], s.pts[(i + 1) % s.pts.size()], i < (int)s.bulges.size() ? s.bulges[i] : 0);
    return out;
}

namespace {
// What is drawn in one plane, seen straight on to another one
struct View {
    const SketchPlane &from, &to;
    bool  flat;     // side by side: everything keeps its form
    bool  flipped;  // ...but is seen from behind
    float turn = 0;
    View(const SketchPlane& a, const SketchPlane& b) : from(a), to(b) {
        const float along = Vector3DotProduct(a.n, b.n);
        flat    = std::fabs(along) > 0.999999f;
        flipped = along < 0;
        const Vector2 x = sub(at({1, 0}), at({0, 0}));
        turn = std::atan2(x.y, x.x);
    }
    Vector2 at(Vector2 p) const { return to.to2D(from.to3D(p)); }
    float   bent(float bulge) const { return flipped ? -bulge : bulge; }
    float   turned(float degrees) const { return turn * RAD2DEG + (flipped ? -degrees : degrees); }
};
}  // namespace

static bool circleSeen(const View& v, Vector2 c, float r, Shape& out, std::string& why) {
    out.pos = v.at(c);
    if (v.flat) { out.type = ShapeType::Circle; out.diameter = 2 * r; return true; }
    const float lean = std::fabs(Vector3DotProduct(v.from.n, v.to.n));
    if (lean < 0.01f) { why = "That circle is edge-on to this sketch"; return false; }
    const Vector3 across = Vector3Normalize(Vector3CrossProduct(v.from.n, v.to.n));  // it keeps its width this way
    out.type = ShapeType::Ellipse;
    out.w = 2 * r;
    out.h = 2 * r * lean;
    out.rotation = std::atan2(Vector3DotProduct(across, v.to.v), Vector3DotProduct(across, v.to.u)) * RAD2DEG;
    return true;
}

bool takeFromSketch(const Feature& from, int shape, int line, const Feature& into, Shape& out, std::string& why) {
    const Shape* src = shapeIn(from, shape);
    if (!src) { why = "It is gone"; return false; }
    const View v(from.plane, into.plane);
    const char* const leaning = "That curve can only be projected into a sketch that lies the same way";
    out = Shape{};
    EdgeRef tie;
    tie.sketch = from.id; tie.shape = shape; tie.line = line;
    if (line >= 0) {
        const std::vector<SketchSide> sides = sketchSides(*src);
        if (line >= (int)sides.size()) { why = "It is gone"; return false; }
        const SketchSide& e = sides[line];
        tie.sides = (int)sides.size();
        tie.a = from.plane.to3D(e.round ? e.c : e.a);
        tie.b = from.plane.to3D(e.round ? Vector2{e.c.x + e.r, e.c.y} : e.b);
        tie.n1 = {e.bulge, 0, 0};
        out.link = {tie};
        if (e.round) return circleSeen(v, e.c, e.r, out, why);
        if (e.arc && !v.flat) { why = leaning; return false; }
        out.type = ShapeType::Polyline;
        out.pts = {v.at(e.a), v.at(e.b)};
        if (e.arc) out.bulges = {v.bent(e.bulge)};
        if (Vector2Distance(out.pts[0], out.pts[1]) < 0.01f) { why = "That line is end-on to this sketch, so there is nothing to see of it"; return false; }
        return true;
    }
    out.link = {tie};
    switch (src->type) {
    case ShapeType::Circle: return circleSeen(v, src->pos, src->diameter / 2, out, why);
    case ShapeType::Offset: why = "That is an old kind of offset, which can't be projected"; return false;
    case ShapeType::Text:
        if (v.flipped) { why = "Those letters are seen from behind here"; return false; }
        [[fallthrough]];
    case ShapeType::Slot: case ShapeType::Ellipse: case ShapeType::Gear:
        if (!v.flat) { why = leaning; return false; }
        out.type = src->type;
        out.pos = v.at(src->pos); out.pos2 = v.at(src->pos2);
        out.w = src->w; out.h = src->h; out.diameter = src->diameter; out.sides = src->sides;
        out.text = src->text; out.font = src->font;
        out.rotation = v.turned(src->rotation);
        return true;
    default: break;
    }
    const Shape s = chainOf(*src);
    if (s.type != ShapeType::Polyline) { why = "That can't be projected"; return false; }
    if (hasArcs(s) && !v.flat) { why = leaning; return false; }
    out.type = ShapeType::Polyline;
    out.closed = s.closed;
    out.spline = s.spline;
    for (Vector2 p : s.pts) out.pts.push_back(v.at(p));
    for (float b : s.bulges) out.bulges.push_back(v.bent(b));
    float size = 0;
    for (Vector2 p : out.pts) size = std::max(size, Vector2Distance(p, out.pts[0]));
    if (size < 0.01f || (s.closed && std::fabs(signedArea(shapeOutline(out))) < 1e-3f)) { why = "That shape is edge-on to this sketch"; return false; }
    return true;
}

// The side that lies where the old one was, longest together with it. The sketch may have been cut, broken or joined there.
static bool sideNear(const Feature& from, const EdgeRef& was, int& shape, int& line) {
    const Vector2 a = from.plane.to2D(was.a), b = from.plane.to2D(was.b);
    const float bulge = was.n1.x, tol = 0.02f;
    SketchSide old;
    old.a = a; old.b = b;
    if (std::fabs(bulge) > 1e-5f) {
        const Vector2 d = sub(b, a);
        const float up = (1 - bulge * bulge) / (4 * bulge);
        old.arc = true;
        old.c = {(a.x + b.x) / 2 - d.y * up, (a.y + b.y) / 2 + d.x * up};
        old.r = Vector2Distance(old.c, a);
    }
    float best = 0;
    for (const Shape& s : from.shapes) {
        const std::vector<SketchSide> sides = sketchSides(s);
        for (size_t k = 0; k < sides.size(); k++) {
            const SketchSide& e = sides[k];
            float common = 0;
            if (old.arc != (e.arc || e.round)) continue;
            if (old.arc) {
                if (Vector2Distance(e.c, old.c) > tol || std::fabs(e.r - old.r) > tol) continue;
                common = 1 / (1 + (e.round ? 0 : Vector2Distance({(e.a.x + e.b.x) / 2, (e.a.y + e.b.y) / 2}, {(a.x + b.x) / 2, (a.y + b.y) / 2})));
            } else {
                const float l = Vector2Distance(a, b);
                if (l < 1e-6f) continue;
                const Vector2 u = {(b.x - a.x) / l, (b.y - a.y) / l};
                if (std::fabs(cross(u, sub(e.a, a))) > tol || std::fabs(cross(u, sub(e.b, a))) > tol) continue;
                const float p = dot(u, sub(e.a, a)), q = dot(u, sub(e.b, a));
                common = std::min(std::max(p, q), l) - std::max(std::min(p, q), 0.0f);
            }
            if (common > best + 1e-4f) { best = common; shape = s.id; line = (int)k; }
        }
    }
    return best > 0;
}

bool followSketch(const Feature& from, const Feature& into, Shape& s, bool& moved) {
    if (s.link.empty() || s.link[0].sketch != from.id) return false;
    int shape = s.link[0].shape, line = s.link[0].line;
    if (line != -1) {
        const Shape* src = shapeIn(from, shape);
        const std::vector<SketchSide> sides = src ? sketchSides(*src) : std::vector<SketchSide>{};
        const bool same = line >= 0 && line < (int)sides.size() && (int)sides.size() == s.link[0].sides;
        if (!same && !(sides.size() == 1 && sides[0].round) && !sideNear(from, s.link[0], shape, line)) return false;
    }
    Shape now;
    std::string why;
    if (!takeFromSketch(from, shape, line, into, now, why)) return false;
    auto differ = [](Vector2 a, Vector2 b) { return Vector2Distance(a, b) > 1e-5f; };
    auto off = [](float a, float b) { return std::fabs(a - b) > 1e-5f; };
    bool changed = now.type != s.type || now.pts.size() != s.pts.size() || now.closed != s.closed || now.bulges.size() != s.bulges.size() || now.text != s.text || now.font != s.font || now.sides != s.sides;
    for (size_t k = 0; k < now.pts.size() && !changed; k++) changed = differ(now.pts[k], s.pts[k]);
    for (size_t k = 0; k < now.bulges.size() && !changed; k++) changed = off(now.bulges[k], s.bulges[k]);
    changed = changed || differ(now.pos, s.pos) || differ(now.pos2, s.pos2) || off(now.w, s.w) || off(now.h, s.h) || off(now.diameter, s.diameter) || off(now.rotation, s.rotation);
    now.id = s.id;
    now.construction = s.construction;
    now.borrowed = s.borrowed;
    now.numberNames = s.numberNames;
    s = std::move(now);
    moved = moved || changed;
    return true;
}
