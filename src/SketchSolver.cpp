// The sketch solver (see SketchSolver.h).
//
// Every shape is a short list of numbers (its "params": points, sizes, turns). The rules, the shapes' own line
// rules and the sketch dimensions each give one or two "residuals": numbers that are 0 when the rule holds.
// A damped Gauss-Newton search (Levenberg-Marquardt) changes the params until all residuals are ~0, while
// moving everything as little as possible. All of it runs in double precision on a copy of the params, so
// the small steps used to measure slopes are not lost in float rounding.
//
// Degrees of freedom: the slopes of all residuals (the Jacobian) at the solved sketch tell which param
// changes keep every rule true. Those changes form the "null space"; a param that takes no part in any of
// them can't move: it is fixed. A shape whose params are all fixed is fully constrained.

#include "SketchSolver.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace {

struct V2 {
    double x = 0, y = 0;
};
V2     operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
V2     operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
V2     operator*(V2 a, double k) { return {a.x * k, a.y * k}; }
double dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
double cross(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
double len(V2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
V2     unit(V2 a) {
    double l = len(a);
    return l > 1e-12 ? a * (1.0 / l) : V2{1, 0};
}
const double kDeg = 3.14159265358979323846 / 180.0;

// ---------------------------------------------------------------------------
// Params of a shape and the geometry they make
// ---------------------------------------------------------------------------
int polyCount(const Shape& s) { return (int)s.pts.size(); }
int segCount(const Shape& s) { return segmentCount(s); }

// Layout: polyline x0 y0 x1 y1 ... then one bulge per segment; rect x y w h; circle x y d; slot x y x2 y2 d;
// polygon x y d rot; ellipse x y w h rot; text / gear x y; offset nothing.
int paramCount(const Shape& s) {
    switch (s.type) {
    case ShapeType::Polyline: return polyCount(s) * 2 + segCount(s);
    case ShapeType::Rect:     return 4;
    case ShapeType::Circle:   return 3;
    case ShapeType::Slot:     return 5;
    case ShapeType::Polygon:  return 4;
    case ShapeType::Ellipse:  return 5;
    case ShapeType::Text:
    case ShapeType::Gear:     return 2;
    case ShapeType::Offset:   return 0;
    }
    return 0;
}

// The float a param lives in, and the formula key that would pin it.
float* paramSlot(Shape& s, int i, std::string& key) {
    switch (s.type) {
    case ShapeType::Polyline: {
        int n = polyCount(s);
        if (i < n * 2) {
            key = "p" + std::to_string(i / 2) + (i % 2 ? "y" : "x");
            return i % 2 ? &s.pts[i / 2].y : &s.pts[i / 2].x;
        }
        int seg = i - n * 2;
        if (s.bulges.size() < (size_t)segCount(s)) s.bulges.resize(segCount(s), 0.0f);
        key = "";
        return &s.bulges[seg];
    }
    case ShapeType::Rect: {
        float* f[] = {&s.pos.x, &s.pos.y, &s.w, &s.h};
        const char* k[] = {"x", "y", "w", "h"};
        key = k[i];
        return f[i];
    }
    case ShapeType::Circle: {
        float* f[] = {&s.pos.x, &s.pos.y, &s.diameter};
        const char* k[] = {"x", "y", "diameter"};
        key = k[i];
        return f[i];
    }
    case ShapeType::Slot: {
        float* f[] = {&s.pos.x, &s.pos.y, &s.pos2.x, &s.pos2.y, &s.diameter};
        const char* k[] = {"x", "y", "x2", "y2", "diameter"};
        key = k[i];
        return f[i];
    }
    case ShapeType::Polygon: {
        float* f[] = {&s.pos.x, &s.pos.y, &s.diameter, &s.rotation};
        const char* k[] = {"x", "y", "diameter", "rotation"};
        key = k[i];
        return f[i];
    }
    case ShapeType::Ellipse: {
        float* f[] = {&s.pos.x, &s.pos.y, &s.w, &s.h, &s.rotation};
        const char* k[] = {"x", "y", "w", "h", "rotation"};
        key = k[i];
        return f[i];
    }
    case ShapeType::Text:
    case ShapeType::Gear: {
        float* f[] = {&s.pos.x, &s.pos.y};
        const char* k[] = {"x", "y"};
        key = k[i];
        return f[i];
    }
    case ShapeType::Offset: break;
    }
    key = "";
    return nullptr;
}

double paramValue(const Shape& s, int i) {
    std::string key;
    float* f = paramSlot(const_cast<Shape&>(s), i, key);
    return f ? *f : 0.0;
}

// Can the solver move this param at all? (Formulas win; a straight polyline segment stays straight.)
bool paramMovable(const Shape& s, int i) {
    if (!s.link.empty()) return false;  // it lies on the part
    std::string key;
    float* f = paramSlot(const_cast<Shape&>(s), i, key);
    if (!f) return false;
    if (!key.empty() && s.exprs.count(key)) return false;
    if (s.type == ShapeType::Polyline && i >= polyCount(s) * 2) {
        if (s.spline) return false;
        return std::fabs(*f) > 1e-5f;  // only arcs bend
    }
    if (s.type == ShapeType::Polyline && s.spline) return true;
    return true;
}

// Geometry from params P (the full list of one shape).
int keyPointCount(const Shape& s) {
    switch (s.type) {
    case ShapeType::Polyline: return polyCount(s);
    case ShapeType::Rect:     return 5;
    case ShapeType::Circle:   return 1;
    case ShapeType::Slot:     return 2;
    case ShapeType::Polygon: {
        int n = std::max(3, std::min(s.sides, 64));
        return (s.starInner > 0.01f ? 2 * n : n) + 1;
    }
    case ShapeType::Ellipse: return 5;
    case ShapeType::Text:
    case ShapeType::Gear:    return 1;
    case ShapeType::Offset:  return 0;
    }
    return 0;
}

bool keyPoint(const Shape& s, const double* P, int i, V2& out) {
    if (i < 0 || i >= keyPointCount(s)) return false;
    switch (s.type) {
    case ShapeType::Polyline: out = {P[2 * i], P[2 * i + 1]}; return true;
    case ShapeType::Rect: {
        V2 c[5] = {{P[0], P[1]}, {P[0] + P[2], P[1]}, {P[0] + P[2], P[1] + P[3]}, {P[0], P[1] + P[3]},
                   {P[0] + P[2] / 2, P[1] + P[3] / 2}};
        out = c[i];
        return true;
    }
    case ShapeType::Circle:
    case ShapeType::Text:
    case ShapeType::Gear: out = {P[0], P[1]}; return true;
    case ShapeType::Slot: out = i == 0 ? V2{P[0], P[1]} : V2{P[2], P[3]}; return true;
    case ShapeType::Polygon: {
        int n = std::max(3, std::min(s.sides, 64));
        bool star = s.starInner > 0.01f;
        int corners = star ? 2 * n : n;
        if (i == corners) { out = {P[0], P[1]}; return true; }
        double r = P[2] / 2, a;
        if (star) {
            a = (P[3] + 90.0) * kDeg + (i / 2) * 2.0 * 3.14159265358979323846 / n;
            if (i % 2) { a += 3.14159265358979323846 / n; r *= std::min(s.starInner, 99.0f) / 100.0; }
        } else {
            a = (P[3] + 90.0) * kDeg + i * 2.0 * 3.14159265358979323846 / n;
        }
        out = {P[0] + r * std::cos(a), P[1] + r * std::sin(a)};
        return true;
    }
    case ShapeType::Ellipse: {
        double a = P[4] * kDeg;
        V2 c = {P[0], P[1]}, u = {std::cos(a) * P[2] / 2, std::sin(a) * P[2] / 2},
           v = {-std::sin(a) * P[3] / 2, std::cos(a) * P[3] / 2};
        V2 k[5] = {c, c + u, c - u, c + v, c - v};
        out = k[i];
        return true;
    }
    case ShapeType::Offset: return false;
    }
    return false;
}

bool lineOf(const Shape& s, const double* P, int i, V2& a, V2& b) {
    switch (s.type) {
    case ShapeType::Polyline: {
        int n = polyCount(s);
        if (i < 0 || i >= segCount(s)) return false;
        return keyPoint(s, P, i, a) && keyPoint(s, P, (i + 1) % n, b);
    }
    case ShapeType::Rect:
        if (i < 0 || i > 3) return false;
        return keyPoint(s, P, i, a) && keyPoint(s, P, (i + 1) % 4, b);
    case ShapeType::Polygon: {
        int corners = keyPointCount(s) - 1;
        if (i < 0 || i >= corners) return false;
        return keyPoint(s, P, i, a) && keyPoint(s, P, (i + 1) % corners, b);
    }
    case ShapeType::Slot:
        if (i != 0) return false;
        return keyPoint(s, P, 0, a) && keyPoint(s, P, 1, b);
    case ShapeType::Ellipse:
        if (i == 0) return keyPoint(s, P, 2, a) && keyPoint(s, P, 1, b);
        if (i == 1) return keyPoint(s, P, 4, a) && keyPoint(s, P, 3, b);
        return false;
    default: return false;
    }
}

bool circleOf(const Shape& s, const double* P, int i, V2& c, double& r) {
    switch (s.type) {
    case ShapeType::Circle:
        if (i != 0) return false;
        c = {P[0], P[1]}; r = std::fabs(P[2]) / 2;
        return true;
    case ShapeType::Slot:
        if (i < 0 || i > 1) return false;
        c = i == 0 ? V2{P[0], P[1]} : V2{P[2], P[3]}; r = std::fabs(P[4]) / 2;
        return true;
    case ShapeType::Polygon:
        if (i != 0) return false;
        c = {P[0], P[1]}; r = std::fabs(P[2]) / 2;
        return true;
    case ShapeType::Gear:
        if (i != 0) return false;
        c = {P[0], P[1]}; r = std::fabs(s.w) * s.sides / 2.0;  // pitch circle: module x teeth / 2
        return true;
    case ShapeType::Polyline: {
        int n = polyCount(s), nseg = segCount(s);
        if (i < 0 || i >= nseg || s.spline) return false;
        double bulge = P[2 * n + i];
        if (std::fabs(bulge) < 1e-9) return false;
        V2 a = {P[2 * i], P[2 * i + 1]}, b = {P[2 * ((i + 1) % n)], P[2 * ((i + 1) % n) + 1]};
        V2 d = b - a;
        double l = len(d);
        if (l < 1e-9) return false;
        double sweep = 4.0 * std::atan(bulge);
        V2 left = {-d.y / l, d.x / l};
        double h = (l / 2) / std::tan(sweep / 2);
        c = (a + b) * 0.5 + left * h;
        r = (l / 2) / std::fabs(std::sin(sweep / 2));
        return true;
    }
    default: return false;
    }
}

// ---------------------------------------------------------------------------
// The working set: every shape's params as doubles, and which of them the solver moves
// ---------------------------------------------------------------------------
struct Work {
    const Feature*            sk = nullptr;
    std::map<int, int>        byId;    // shape id -> index in shapes
    std::vector<std::vector<double>> P;  // per shape, all params
    std::vector<std::vector<double>> stored;  // ...and what they were before solving
    struct Var { int shape, param; };
    std::vector<Var>          vars;

    const Shape* shape(int id, int& idx) const {
        auto it = byId.find(id);
        if (it == byId.end()) return nullptr;
        idx = it->second;
        return &sk->shapes[idx];
    }
    void set(const std::vector<double>& x) {
        for (size_t k = 0; k < vars.size(); k++) P[vars[k].shape][vars[k].param] = x[k];
    }
    std::vector<double> get() const {
        std::vector<double> x(vars.size());
        for (size_t k = 0; k < vars.size(); k++) x[k] = P[vars[k].shape][vars[k].param];
        return x;
    }

    bool point(const SketchRef& r, V2& out) const {
        if (r.kind == RefKind::Origin) { out = {0, 0}; return true; }
        int i;
        const Shape* s = shape(r.shape, i);
        if (!s) return false;
        if (r.kind == RefKind::Circle) {  // a circle used as a point: its centre
            double rad;
            return circleOf(*s, P[i].data(), r.index, out, rad);
        }
        if (r.kind != RefKind::Point) return false;
        return keyPoint(*s, P[i].data(), r.index, out);
    }
    bool line(const SketchRef& r, V2& a, V2& b) const {
        if (r.kind == RefKind::AxisX) { a = {0, 0}; b = {1, 0}; return true; }
        if (r.kind == RefKind::AxisY) { a = {0, 0}; b = {0, 1}; return true; }
        if (r.kind != RefKind::Line) return false;
        int i;
        const Shape* s = shape(r.shape, i);
        return s && lineOf(*s, P[i].data(), r.index, a, b);
    }
    bool circle(const SketchRef& r, V2& c, double& rad) const {
        if (r.kind != RefKind::Circle) return false;
        int i;
        const Shape* s = shape(r.shape, i);
        return s && circleOf(*s, P[i].data(), r.index, c, rad);
    }
};

void loadWork(Work& w, const Feature& sk) {
    w.sk = &sk;
    w.byId.clear();
    w.P.assign(sk.shapes.size(), {});
    for (size_t i = 0; i < sk.shapes.size(); i++) {
        const Shape& s = sk.shapes[i];
        w.byId[s.id] = (int)i;
        int n = paramCount(s);
        w.P[i].resize(n);
        for (int k = 0; k < n; k++) w.P[i][k] = paramValue(s, k);
    }
    w.stored = w.P;
}

bool isPointRef(const SketchRef& r) { return r.kind == RefKind::Point || r.kind == RefKind::Origin || r.kind == RefKind::Circle; }
bool isLineRef(const SketchRef& r) { return r.kind == RefKind::Line || r.kind == RefKind::AxisX || r.kind == RefKind::AxisY; }
bool isCircleRef(const SketchRef& r) { return r.kind == RefKind::Circle; }

double wrapPi(double a) {
    while (a > 3.14159265358979323846) a -= 2 * 3.14159265358979323846;
    while (a < -3.14159265358979323846) a += 2 * 3.14159265358979323846;
    return a;
}

// Where a line and a circle that should be tangent already meet at an end of the line, or two arcs at their ends:
// there the usual "distance = radius" is at its greatest and has no slope, so the solver can't use it. Which
// ends meet is read from the sketch as it was before solving, so it doesn't change on the way.
// Returns the point (as the solver has it now) in `out`.
bool sharedEnd(const Work& w, const SketchRef& r, const SketchRef& other, V2& out) {
    auto ends = [&](const std::vector<std::vector<double>>& P, const SketchRef& f, V2* e) {
        int i;
        const Shape* s = w.shape(f.shape, i);
        if (!s || !(f.kind == RefKind::Line || (f.kind == RefKind::Circle && s->type == ShapeType::Polyline))) return false;
        return lineOf(*s, P[i].data(), f.index, e[0], e[1]);
    };
    V2 e[2], o[2], now[2], c;
    double rad;
    int i;
    if (!ends(w.stored, r, e) || !ends(w.P, r, now)) return false;
    // An end that a constraint keeps on that circle belongs there, also when it isn't right now (the circle just got a new size)
    if (other.kind == RefKind::Circle)
        for (const SketchRule& on : w.sk->rules) {
            V2 at;
            if (on.type != RuleType::PointOnCircle || on.refs.size() != 2 || !(on.refs[1] == other) || on.refs[0].shape != r.shape || !w.point(on.refs[0], at)) continue;
            for (int k = 0; k < 2; k++)
                if (len(at - now[k]) < 1e-9) { out = now[k]; return true; }
        }
    bool arc = ends(w.stored, other, o);
    const Shape* s = w.shape(other.shape, i);
    if (!arc && !(s && circleOf(*s, w.stored[i].data(), other.index, c, rad))) return false;
    for (int k = 0; k < 2; k++)
        if (arc ? len(e[k] - o[0]) < 1e-3 || len(e[k] - o[1]) < 1e-3 : std::fabs(len(e[k] - c) - rad) < 1e-3) {
            out = now[k];
            return true;
        }
    return false;
}

// A distance measured to the edge of a circle instead of to its middle: this much longer or shorter.
double rims(const Work& w, const SketchRule& r) {
    double sum = 0, rad;
    V2 c;
    for (size_t i = 0; i < r.refs.size() && i < 2; i++)
        if (r.rim[i] && w.circle(r.refs[i], c, rad)) sum += r.rim[i] * rad;
    return sum;
}

// ---- offset: lines and arcs at a distance beside others ----
struct OffsetPiece {
    V2     a, b, c;            // ends, and the middle of an arc
    double r = 0, sweep = 0;   // 0 = a straight line
    V2     along(V2 p) const { return sweep == 0 ? unit(b - a) : unit(V2{-(p - c).y, (p - c).x}) * (sweep > 0 ? 1.0 : -1.0); }
};
V2 leftOf(V2 u) { return {-u.y, u.x}; }

// refs[1] and on, each turned so that it starts where the one before it ends.
bool offsetPieces(const Work& w, const std::vector<SketchRef>& refs, std::vector<OffsetPiece>& out) {
    const size_t n = refs.size();
    std::vector<std::pair<V2, V2>> was(n);
    out.assign(n > 0 ? n - 1 : 0, {});
    for (size_t k = 1; k < n; k++) {
        int i;
        const Shape* s = w.shape(refs[k].shape, i);
        OffsetPiece& o = out[k - 1];
        if (!s || !(refs[k].kind == RefKind::Line || refs[k].kind == RefKind::Circle)) return false;
        if (!lineOf(*s, w.stored[i].data(), refs[k].index, was[k].first, was[k].second) || !lineOf(*s, w.P[i].data(), refs[k].index, o.a, o.b)) return false;
        if (refs[k].kind == RefKind::Circle) {
            if (s->type != ShapeType::Polyline || !circleOf(*s, w.P[i].data(), refs[k].index, o.c, o.r)) return false;
            o.sweep = 4.0 * std::atan(w.P[i][2 * polyCount(*s) + refs[k].index]);
        }
    }
    auto turn = [&](size_t k) { std::swap(was[k].first, was[k].second); std::swap(out[k - 1].a, out[k - 1].b); out[k - 1].sweep = -out[k - 1].sweep; };
    if (n > 2) {
        auto off = [&](V2 p) { return std::min(len(p - was[2].first), len(p - was[2].second)); };
        if (off(was[1].first) < off(was[1].second) - 1e-3) turn(1);
    }
    for (size_t k = 2; k < n; k++)
        if (len(was[k].second - was[k - 1].second) < len(was[k].first - was[k - 1].second)) turn(k);
    return true;
}

// Where two pieces, both moved `by` to the left, meet. at: their corner.
bool offsetCorner(const OffsetPiece& p, const OffsetPiece& q, V2 at, double by, V2& out) {
    const V2 u = p.along(at), v = q.along(at), nu = leftOf(u), nv = leftOf(v);
    const double turn = cross(u, v), same = dot(u, v);
    if (same > 0 && std::fabs(turn) < 2e-3) { out = at + unit(nu + nv) * by; return true; }
    if (same < -0.999) return false;  // it turns back on itself
    const V2 guess = at + (nu + nv) * (by / (1 + same));
    if (p.sweep == 0 && q.sweep == 0) { out = guess; return true; }
    std::vector<V2> meet;
    auto round = [&](const OffsetPiece& o) { return o.r - (o.sweep > 0 ? by : -by); };
    if (p.sweep != 0 && q.sweep != 0) {
        const V2 d = q.c - p.c;
        const double l = len(d), r = round(p), s = round(q);
        if (l < 1e-9 || r < 0 || s < 0) return false;
        const double x = (l * l + r * r - s * s) / (2 * l), h = r * r - x * x;
        if (h < 0) return false;
        for (double k : {1.0, -1.0}) meet.push_back(p.c + unit(d) * x + leftOf(unit(d)) * (k * std::sqrt(h)));
    } else {
        const OffsetPiece &line = p.sweep == 0 ? p : q, &arc = p.sweep == 0 ? q : p;
        const V2 dir = unit(line.b - line.a), from = line.a + leftOf(dir) * by;
        const double x = dot(arc.c - from, dir), far = cross(dir, arc.c - from), r = round(arc), h = r * r - far * far;
        if (h < 0 || r < 0) return false;
        for (double k : {1.0, -1.0}) meet.push_back(from + dir * (x + k * std::sqrt(h)));
    }
    out = len(meet[0] - guess) < len(meet[1] - guess) ? meet[0] : meet[1];
    return true;
}

bool offsetPlaces(const std::vector<OffsetPiece>& from, bool closed, double by, std::vector<V2>& pts, std::vector<double>& bulges) {
    const size_t n = from.size();
    pts.assign(closed ? n : n + 1, {});
    bulges.assign(n, 0.0);
    for (size_t k = 0; k < pts.size(); k++) {
        if (!closed && k == 0) pts[k] = from[0].a + leftOf(from[0].along(from[0].a)) * by;
        else if (!closed && k == n) pts[k] = from[n - 1].b + leftOf(from[n - 1].along(from[n - 1].b)) * by;
        else if (!offsetCorner(from[(k + n - 1) % n], from[k], (from[(k + n - 1) % n].b + from[k].a) * 0.5, by, pts[k])) return false;
    }
    for (size_t k = 0; k < n; k++) {
        const OffsetPiece& o = from[k];
        if (o.sweep == 0) continue;
        const V2 a = pts[k] - o.c, b = pts[(k + 1) % pts.size()] - o.c;
        const double sweep = o.sweep + wrapPi(std::atan2(cross(a, b), dot(a, b)) - o.sweep);
        if (std::fabs(sweep) < 1e-6 || std::fabs(sweep) > 6.28 || sweep * o.sweep < 0) return false;
        bulges[k] = std::tan(sweep / 4);
    }
    return true;
}

// A whole circle or slot beside another: the same middles, and the edge further in (left) or out.
bool offsetWhole(const Work& w, const SketchRule& r, const Shape*& mine, const Shape*& other, int& i, int& j) {
    if (r.refs.size() != 2) return false;
    mine = w.shape(r.refs[0].shape, i);
    other = w.shape(r.refs[1].shape, j);
    return mine && other && mine->type == other->type && (mine->type == ShapeType::Circle || mine->type == ShapeType::Slot);
}

void offsetResiduals(const Work& w, const SketchRule& r, std::vector<double>& out) {
    const double by = r.value * (r.flag < 0 ? -1 : 1);
    const Shape *mine = nullptr, *other = nullptr;
    int i, j;
    if (offsetWhole(w, r, mine, other, i, j)) {
        const int size = mine->type == ShapeType::Circle ? 2 : 4;
        for (int k = 0; k < size; k++) out.push_back(w.P[i][k] - w.P[j][k]);
        out.push_back((std::fabs(w.P[i][size]) - std::fabs(w.P[j][size])) / 2 + by);
        return;
    }
    std::vector<OffsetPiece> from;
    std::vector<V2> pts;
    std::vector<double> bulges;
    mine = r.refs.size() > 1 ? w.shape(r.refs[0].shape, i) : nullptr;
    if (!mine || mine->type != ShapeType::Polyline || mine->spline || segCount(*mine) != (int)r.refs.size() - 1 || !offsetPieces(w, r.refs, from)) return;
    const int n = polyCount(*mine);
    if (!offsetPlaces(from, mine->closed, by, pts, bulges) || (int)pts.size() != n) {  // (the same number of them, however it goes)
        out.insert(out.end(), 2 * n + std::count_if(from.begin(), from.end(), [](const OffsetPiece& o) { return o.sweep != 0; }), 1.0);
        return;
    }
    for (int k = 0; k < n; k++) { out.push_back(w.P[i][2 * k] - pts[k].x); out.push_back(w.P[i][2 * k + 1] - pts[k].y); }
    for (size_t k = 0; k < from.size(); k++)
        if (from[k].sweep != 0) out.push_back((w.P[i][2 * n + k] - bulges[k]) * std::max(1.0, from[k].r));
}

// How far beside it is now, to the left counted as more than 0.
double offsetNow(const Work& w, const SketchRule& r) {
    const Shape *mine = nullptr, *other = nullptr;
    int i, j;
    if (offsetWhole(w, r, mine, other, i, j)) {
        const int size = mine->type == ShapeType::Circle ? 2 : 4;
        return (std::fabs(w.P[j][size]) - std::fabs(w.P[i][size])) / 2;
    }
    std::vector<OffsetPiece> from;
    V2 a, b;
    mine = r.refs.empty() ? nullptr : w.shape(r.refs[0].shape, i);
    if (!mine || !offsetPieces(w, r.refs, from) || from.empty() || !lineOf(*mine, w.P[i].data(), 0, a, b)) return 0;
    if (from[0].sweep == 0) return cross(unit(from[0].b - from[0].a), a - from[0].a);
    return (from[0].r - len(a - from[0].c)) * (from[0].sweep > 0 ? 1 : -1);
}

// The residuals of one rule, appended to out. Missing geometry gives no residuals.
void ruleResiduals(const Work& w, const SketchRule& r, std::vector<double>& out) {
    const auto& R = r.refs;
    auto n = R.size();
    V2 p, q, a, b, a2, b2, c, c2;
    double rad, rad2;
    switch (r.type) {
    case RuleType::Coincident:
    case RuleType::Concentric:
        if (n == 2 && w.point(R[0], p) && w.point(R[1], q)) { out.push_back(p.x - q.x); out.push_back(p.y - q.y); }
        break;
    case RuleType::PointOnLine:
        if (n == 2 && w.point(R[0], p) && w.line(R[1], a, b)) out.push_back(cross(unit(b - a), p - a));
        break;
    case RuleType::PointOnCircle:
        if (n == 2 && w.point(R[0], p) && w.circle(R[1], c, rad)) out.push_back(len(p - c) - rad);
        break;
    case RuleType::Midpoint:
        if (n == 2 && w.point(R[0], p) && w.line(R[1], a, b)) {
            V2 m = (a + b) * 0.5;
            out.push_back(p.x - m.x);
            out.push_back(p.y - m.y);
        }
        break;
    case RuleType::Horizontal:
    case RuleType::Vertical: {
        bool ok = n == 1 ? w.line(R[0], a, b) : n == 2 && w.point(R[0], a) && w.point(R[1], b);
        if (ok) out.push_back(r.type == RuleType::Horizontal ? a.y - b.y : a.x - b.x);
        break;
    }
    case RuleType::Parallel:
    case RuleType::Perpendicular:
        if (n == 2 && w.line(R[0], a, b) && w.line(R[1], a2, b2)) {
            V2 u = unit(b - a), v = unit(b2 - a2);
            double scale = std::max(1.0, (len(b - a) + len(b2 - a2)) / 2);
            out.push_back((r.type == RuleType::Parallel ? cross(u, v) : dot(u, v)) * scale);
        }
        break;
    case RuleType::Tangent:
        if (n != 2) break;
        if (R[0].kind == RefKind::Line && w.line(R[0], a, b) && w.circle(R[1], c, rad) && sharedEnd(w, R[0], R[1], p))
            out.push_back(dot(unit(b - a), c - p));
        else if (R[1].kind == RefKind::Line && w.line(R[1], a, b) && w.circle(R[0], c, rad) && sharedEnd(w, R[1], R[0], p))
            out.push_back(dot(unit(b - a), c - p));
        else if (w.circle(R[0], c, rad) && w.circle(R[1], c2, rad2) && sharedEnd(w, R[0], R[1], p))
            out.push_back(cross(unit(c - p), c2 - p));
        else if (isLineRef(R[0]) && w.line(R[0], a, b) && w.circle(R[1], c, rad))
            out.push_back(cross(unit(b - a), c - a) * (r.flag < 0 ? -1 : 1) - rad);
        else if (isLineRef(R[1]) && w.line(R[1], a, b) && w.circle(R[0], c, rad))
            out.push_back(cross(unit(b - a), c - a) * (r.flag < 0 ? -1 : 1) - rad);
        else if (w.circle(R[0], c, rad) && w.circle(R[1], c2, rad2))
            out.push_back(r.flag == 1 ? len(c - c2) - std::fabs(rad - rad2) : len(c - c2) - (rad + rad2));
        break;
    case RuleType::Equal:
        if (n != 2) break;
        if (w.line(R[0], a, b) && w.line(R[1], a2, b2)) out.push_back(len(b - a) - len(b2 - a2));
        else if (w.circle(R[0], c, rad) && w.circle(R[1], c2, rad2)) out.push_back(rad - rad2);
        break;
    case RuleType::Symmetric:
        if (n == 3 && w.point(R[0], p) && w.point(R[1], q) && w.line(R[2], a, b)) {
            V2 u = unit(b - a), m = (p + q) * 0.5;
            out.push_back(cross(u, m - a));
            out.push_back(dot(u, q - p));
        }
        break;
    case RuleType::Fix:
        if (n == 1 && w.point(R[0], p)) { out.push_back(p.x - r.at.x); out.push_back(p.y - r.at.y); }
        break;
    case RuleType::Distance: {
        if (n == 1 && w.line(R[0], a, b)) out.push_back(len(b - a) - r.value);
        else if (n == 2 && isPointRef(R[0]) && isPointRef(R[1]) && w.point(R[0], p) && w.point(R[1], q)) out.push_back(len(q - p) + rims(w, r) - r.value);
        else if (n == 2 && isPointRef(R[0]) && w.point(R[0], p) && w.line(R[1], a, b))
            out.push_back(cross(unit(b - a), p - a) * (r.flag < 0 ? -1 : 1) * (r.across ? 2 : 1) + rims(w, r) - r.value);
        else if (n == 2 && w.line(R[0], a, b) && w.line(R[1], a2, b2))
            out.push_back(cross(unit(b - a), (a2 + b2) * 0.5 - a) * (r.flag < 0 ? -1 : 1) * (r.across ? 2 : 1) - r.value);
        break;
    }
    case RuleType::HDistance:
    case RuleType::VDistance: {
        bool ok = n == 1 ? w.line(R[0], a, b) : n == 2 && w.point(R[0], a) && w.point(R[1], b);
        if (ok) {
            double d = r.type == RuleType::HDistance ? b.x - a.x : b.y - a.y;
            out.push_back(d * (r.flag < 0 ? -1 : 1) + rims(w, r) - r.value);
        }
        break;
    }
    case RuleType::Angle:
        if (n == 2 && w.line(R[0], a, b) && w.line(R[1], a2, b2)) {
            V2 u = b - a, v = b2 - a2;
            double ang = std::atan2(cross(u, v), dot(u, v));
            double want = (std::abs(r.flag) == 2 ? 180.0 - r.value : r.value) * kDeg * (r.flag < 0 ? -1 : 1);
            double scale = std::max(1.0, (len(u) + len(v)) / 2);
            out.push_back(wrapPi(ang - want) * scale);
        }
        break;
    case RuleType::Offset: offsetResiduals(w, r, out); break;
    case RuleType::Collinear:
        if (n == 2 && w.line(R[0], a, b) && w.line(R[1], a2, b2)) {
            V2 u = unit(b - a);
            out.push_back(cross(u, a2 - a));
            out.push_back(cross(u, b2 - a));
        }
        break;
    case RuleType::Diameter:
    case RuleType::Radius:
        if (n == 1 && w.circle(R[0], c, rad)) out.push_back((r.type == RuleType::Diameter ? 2 * rad : rad) - r.value);
        break;
    }
}

// The polyline's own segment rules (Shape::cons), as residuals.
void consResiduals(const Shape& s, const double* P, std::vector<double>& out) {
    int nseg = segCount(s), n = polyCount(s);
    if (s.type != ShapeType::Polyline || nseg == 0) return;
    auto pt = [&](int i) { return V2{P[2 * (i % n)], P[2 * (i % n) + 1]}; };
    auto prevSeg = [&](int seg) { return seg > 0 ? seg - 1 : s.closed ? nseg - 1 : -1; };
    for (const SketchConstraint& c : s.cons) {
        if (c.seg < 0 || c.seg >= nseg) continue;
        V2 a = pt(c.seg), b = pt(c.seg + 1);
        switch (c.type) {
        case ConstraintType::Length: out.push_back(len(b - a) - std::max(0.01f, c.value)); break;
        case ConstraintType::Horizontal: out.push_back(a.y - b.y); break;
        case ConstraintType::Vertical: out.push_back(a.x - b.x); break;
        case ConstraintType::Equal:
            if (c.seg2 >= 0 && c.seg2 < nseg && c.seg2 != c.seg) out.push_back(len(b - a) - len(pt(c.seg2 + 1) - pt(c.seg2)));
            break;
        case ConstraintType::Parallel:
            if (c.seg2 >= 0 && c.seg2 < nseg && c.seg2 != c.seg) {
                V2 a2 = pt(c.seg2), b2 = pt(c.seg2 + 1);
                out.push_back(cross(unit(b - a), unit(b2 - a2)) * std::max(1.0, (len(b - a) + len(b2 - a2)) / 2));
            }
            break;
        case ConstraintType::Perpendicular:
        case ConstraintType::Angle: {
            int pv = prevSeg(c.seg);
            if (pv < 0) break;
            V2 u = pt(pv) - a, v = b - a;
            double lu = len(u), lv = len(v);
            if (lu < 1e-9 || lv < 1e-9) break;
            double want = c.type == ConstraintType::Perpendicular ? 90.0 : std::clamp((double)c.value, 0.5, 179.5);
            double now = std::acos(std::clamp(dot(u, v) / (lu * lv), -1.0, 1.0)) / kDeg;
            out.push_back((now - want) * kDeg * std::max(1.0, (lu + lv) / 2));
            break;
        }
        case ConstraintType::Tangent: {
            int pv = prevSeg(c.seg);
            if (pv < 0) break;
            double bp = P[2 * n + pv], bt = P[2 * n + c.seg];
            // direction of travel leaving the previous segment and starting this one
            auto endDir = [](V2 p0, V2 p1, double bulge) {
                double sweep = 4.0 * std::atan(bulge);
                V2 d = unit(p1 - p0);
                double t = sweep / 2;  // the end tangent is the chord turned by half the sweep
                return V2{d.x * std::cos(t) - d.y * std::sin(t), d.x * std::sin(t) + d.y * std::cos(t)};
            };
            auto startDir = [](V2 p0, V2 p1, double bulge) {
                double sweep = 4.0 * std::atan(bulge);
                V2 d = unit(p1 - p0);
                double t = -sweep / 2;
                return V2{d.x * std::cos(t) - d.y * std::sin(t), d.x * std::sin(t) + d.y * std::cos(t)};
            };
            V2 t1 = endDir(pt(pv), pt(pv + 1), bp), t2 = startDir(a, b, bt);
            out.push_back(cross(t1, t2) * std::max(1.0, len(b - a)));
            break;
        }
        }
    }
}

// Every residual the sketch has. With onlyShapes set: shape rules and dims are limited to those shapes.
void allResiduals(const Work& w, const std::set<int>* onlyShapes, std::vector<double>& out) {
    out.clear();
    const Feature& sk = *w.sk;
    for (const SketchRule& r : sk.rules)
        if (!r.driven) ruleResiduals(w, r, out);
    for (size_t i = 0; i < sk.shapes.size(); i++) {
        const Shape& s = sk.shapes[i];
        if (s.cons.empty() || (onlyShapes && !onlyShapes->count(s.id))) continue;
        consResiduals(s, w.P[i].data(), out);
    }
    for (const SketchDim& d : sk.dims) {
        if (onlyShapes && !onlyShapes->count(d.shapeA) && !onlyShapes->count(d.shapeB)) continue;
        V2 a, b;
        SketchRef ra{d.shapeA, d.shapeA == 0 ? RefKind::Origin : RefKind::Point, d.ptA};
        SketchRef rb{d.shapeB, RefKind::Point, d.ptB};
        if (!w.point(ra, a) || !w.point(rb, b)) continue;
        out.push_back(b.x - a.x - d.dx);
        out.push_back(b.y - a.y - d.dy);
    }
}

// Solve a small symmetric positive definite system A x = b (n x n, row major) in place. False if singular.
bool solveSpd(std::vector<double>& A, std::vector<double>& b, int n) {
    // Gaussian elimination with partial pivoting (robust enough for the damped normal equations)
    for (int c = 0; c < n; c++) {
        int piv = c;
        for (int r = c + 1; r < n; r++)
            if (std::fabs(A[r * n + c]) > std::fabs(A[piv * n + c])) piv = r;
        if (std::fabs(A[piv * n + c]) < 1e-14) return false;
        if (piv != c) {
            for (int k = 0; k < n; k++) std::swap(A[c * n + k], A[piv * n + k]);
            std::swap(b[c], b[piv]);
        }
        for (int r = c + 1; r < n; r++) {
            double f = A[r * n + c] / A[c * n + c];
            if (f == 0) continue;
            for (int k = c; k < n; k++) A[r * n + k] -= f * A[c * n + k];
            b[r] -= f * b[c];
        }
    }
    for (int c = n - 1; c >= 0; c--) {
        double s = b[c];
        for (int k = c + 1; k < n; k++) s -= A[c * n + k] * b[k];
        b[c] = s / A[c * n + c];
    }
    return true;
}

// How hard a pull pulls compared to a rule (1).
const double kPull = 0.1, kWeakPull = 0.01;

// Everything the search brings to 0: the rules (the first `hard` numbers), then the pulls.
size_t withPulls(const Work& w, const std::set<int>* only, const std::vector<SketchPull>& pulls, std::vector<double>& r) {
    allResiduals(w, only, r);
    size_t hard = r.size();
    for (const SketchPull& p : pulls) {
        double k = p.weak ? kWeakPull : kPull;
        V2 q;
        double rad;
        if (p.ref.kind == RefKind::Circle) {
            if (w.circle(p.ref, q, rad)) r.push_back(k * (len(V2{p.to.x, p.to.y} - q) - rad));
        } else if (w.point(p.ref, q)) {
            r.push_back(k * (q.x - p.to.x));
            r.push_back(k * (q.y - p.to.y));
        }
    }
    return hard;
}

// Numeric Jacobian of the residuals over the vars (m x n, row major), at x.
void jacobian(Work& w, const std::set<int>* only, const std::vector<SketchPull>& pulls, std::vector<double> x, size_t m,
              std::vector<double>& J) {
    size_t n = x.size();
    J.assign(m * n, 0.0);
    std::vector<double> lo, hi;
    for (size_t k = 0; k < n; k++) {
        double h = 1e-6 * std::max(1.0, std::fabs(x[k])), old = x[k];
        x[k] = old + h;
        w.set(x);
        withPulls(w, only, pulls, hi);
        x[k] = old - h;
        w.set(x);
        withPulls(w, only, pulls, lo);
        x[k] = old;
        if (lo.size() != m || hi.size() != m) continue;
        for (size_t i = 0; i < m; i++) J[i * n + k] = (hi[i] - lo[i]) / (2 * h);
    }
    w.set(x);
}

double worstOf(const std::vector<double>& r, size_t hard) {
    double worst = 0;
    for (size_t i = 0; i < hard; i++) worst = std::max(worst, std::fabs(r[i]));
    return worst;
}

// Levenberg-Marquardt: minimise |r|^2, pulls included. Every step also pays mu |step|^2 (a "proximal" step),
// which picks the smallest move among the many that fix the residuals: shapes the rules don't need to move stay
// put, and slopes that are only measured approximately can't send a point flying. Returns the largest residual
// of the rules.
double minimise(Work& w, const std::set<int>* only, const std::vector<SketchPull>& pulls, std::vector<double>& x, double mu,
                int iterations) {
    size_t n = x.size();
    std::vector<double> r, J, rTry;
    size_t hard = 0;
    auto cost = [&](const std::vector<double>& xx, const std::vector<double>& from, std::vector<double>& res) {
        w.set(xx);
        hard = withPulls(w, only, pulls, res);
        double c = 0;
        for (double v : res) c += v * v;
        for (size_t k = 0; k < n; k++) c += mu * (xx[k] - from[k]) * (xx[k] - from[k]);
        return c;
    };
    double c = cost(x, x, r);
    double lambda = 1e-3;
    for (int it = 0; it < iterations; it++) {
        if (worstOf(r, r.size()) < 1e-9) break;
        std::vector<double> x0 = x;  // each step starts from where the last one ended
        c = cost(x, x0, r);
        double before = c;
        size_t m = r.size();
        jacobian(w, only, pulls, x, m, J);
        // normal equations: (J'J + mu I) d = -J'r
        std::vector<double> A(n * n, 0.0), g(n, 0.0);
        for (size_t i = 0; i < m; i++) {
            const double* row = &J[i * n];
            for (size_t a = 0; a < n; a++) {
                if (row[a] == 0) continue;
                g[a] += row[a] * r[i];
                for (size_t b = 0; b < n; b++) A[a * n + b] += row[a] * row[b];
            }
        }
        for (size_t k = 0; k < n; k++) A[k * n + k] += mu;
        bool improved = false;
        for (int tries = 0; tries < 12; tries++) {
            std::vector<double> M = A, d(n);
            for (size_t k = 0; k < n; k++) { M[k * n + k] += lambda * (A[k * n + k] + 1e-9); d[k] = -g[k]; }
            if (!solveSpd(M, d, (int)n)) { lambda *= 10; continue; }
            std::vector<double> xt = x;
            for (size_t k = 0; k < n; k++) xt[k] += d[k];
            double ct = cost(xt, x0, rTry);
            if (ct < c) {
                x = xt; r = rTry; c = ct;
                lambda = std::max(1e-12, lambda / 10);
                improved = true;
                break;
            }
            lambda *= 10;
        }
        if (!improved) break;
        // pulled as far as the rules let it: the rest is polishing
        if (!pulls.empty() && worstOf(r, hard) < 1e-4 && before - c < 1e-10 * (1 + before)) break;
    }
    w.set(x);
    hard = withPulls(w, only, pulls, r);
    return worstOf(r, hard);
}

// Which params of which shapes a set of refs touches (for picking the solver's variables).
void touch(const Work& w, const SketchRef& r, std::set<std::pair<int, int>>& out) {
    if (r.kind == RefKind::Origin || r.kind == RefKind::AxisX || r.kind == RefKind::AxisY) return;
    int i;
    const Shape* s = w.shape(r.shape, i);
    if (!s) return;
    if (s->type != ShapeType::Polyline) {
        for (int k = 0; k < paramCount(*s); k++) out.insert({i, k});
        return;
    }
    int n = polyCount(*s);
    auto pt = [&](int p) { p = ((p % n) + n) % n; out.insert({i, 2 * p}); out.insert({i, 2 * p + 1}); };
    if (r.kind == RefKind::Point) pt(r.index);
    else if (r.kind == RefKind::Line) { pt(r.index); pt(r.index + 1); }
    else if (r.kind == RefKind::Circle) { pt(r.index); pt(r.index + 1); out.insert({i, 2 * n + r.index}); }
}

}  // namespace

// ---------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------
bool solveSketchRules(Feature& sk, int dragShape, int dragPoint, Vector2 dragTo) {
    std::vector<SketchPull> pulls;
    if (dragShape >= 0) pulls.push_back({{dragShape, RefKind::Point, dragPoint}, dragTo});
    return solveSketchRules(sk, pulls);
}

// A new radius on a rounded corner: the two lines stay where they are, and the arc slides along them. Left to the solver alone,
// the lines would give way as much as the arc does.
static void slideCorners(Feature& sk) {
    for (const SketchRule& rule : sk.rules) {
        if (rule.driven || (rule.type != RuleType::Radius && rule.type != RuleType::Diameter) || rule.refs.empty() || rule.refs[0].kind != RefKind::Circle) continue;
        const double want = std::fabs(rule.value) / (rule.type == RuleType::Diameter ? 2 : 1);
        for (Shape& s : sk.shapes) {
            const int n = (int)s.pts.size(), segs = segmentCount(s), i = rule.refs[0].index;
            if (s.id != rule.refs[0].shape || s.type != ShapeType::Polyline || s.spline || segs < 3 || i < 0 || i >= segs || (!s.closed && (i == 0 || i == segs - 1))) continue;
            const int before = (i + segs - 1) % segs, after = (i + 1) % segs;
            auto bulge = [&](int k) { return k < (int)s.bulges.size() ? (double)s.bulges[k] : 0.0; };
            if (bulge(i) == 0 || bulge(before) != 0 || bulge(after) != 0) continue;
            auto at = [&](int k) { const Vector2 p = s.pts[k % n]; return V2{p.x, p.y}; };
            const V2 from = at(before), t1 = at(i), t2 = at(i + 1), to = at(after + 1);
            const V2 in = unit(t1 - from), out = unit(to - t2);
            const double chord = len(t2 - t1), sweep = 4 * std::atan(bulge(i)), now = chord / 2 / std::fabs(std::sin(sweep / 2)), turn = cross(in, out);
            if (std::fabs(now - want) < 1e-4 || want < 1e-3 || std::fabs(turn) < 1e-3) continue;
            if (std::fabs(wrapPi(std::atan2(turn, dot(in, out)) - sweep)) > 1e-2) continue;  // the arc isn't smooth with its lines
            const V2 corner = t1 + in * (cross(t2 - t1, out) / turn);
            const double gap = want * std::tan(std::fabs(sweep) / 2);
            if (std::fabs(len(corner - t1) - len(corner - t2)) > 1e-2 || gap > len(corner - from) - 1e-3 || gap > len(to - corner) - 1e-3) continue;
            const V2 a = corner - in * gap, b = corner + out * gap;
            s.pts[i] = {(float)a.x, (float)a.y};
            s.pts[(i + 1) % n] = {(float)b.x, (float)b.y};
        }
    }
}

bool solveSketchRules(Feature& sk, const std::vector<SketchPull>& pulls) {
    if (sk.rules.empty() && pulls.empty()) return true;
    if (pulls.empty()) slideCorners(sk);
    Work w;
    loadWork(w, sk);
    // the variables: params the rules (and the involved shapes' own rules) reach
    std::set<std::pair<int, int>> want;
    std::set<int> involved;
    for (const SketchRule& r : sk.rules) {
        if (r.driven) continue;
        for (const SketchRef& ref : r.refs) {
            touch(w, ref, want);
            if (ref.kind == RefKind::Point || ref.kind == RefKind::Line || ref.kind == RefKind::Circle) involved.insert(ref.shape);
        }
        if (int i; r.type == RuleType::Offset && !r.refs.empty() && w.shape(r.refs[0].shape, i))  // all of the new shape
            for (int k = 0; k < paramCount(sk.shapes[i]); k++) want.insert({i, k});
    }
    for (const SketchPull& p : pulls) {
        touch(w, p.ref, want);
        involved.insert(p.ref.shape);
    }
    for (size_t i = 0; i < sk.shapes.size(); i++) {
        const Shape& s = sk.shapes[i];
        if (!involved.count(s.id) || s.type != ShapeType::Polyline) continue;
        int n = polyCount(s);
        for (const SketchConstraint& c : s.cons) {  // the points the shape's own rules couple
            for (int seg : {c.seg, c.seg2, c.seg - 1}) {
                if (seg < 0 || seg >= segCount(s)) continue;
                for (int p : {seg, (seg + 1) % n}) { want.insert({(int)i, 2 * p}); want.insert({(int)i, 2 * p + 1}); }
                if (c.type == ConstraintType::Tangent) want.insert({(int)i, 2 * n + seg});
            }
        }
    }
    for (auto [i, k] : want)
        if (paramMovable(sk.shapes[i], k)) w.vars.push_back({i, k});
    if (w.vars.empty()) return true;

    if (pulls.empty()) {  // nothing changed since it was solved last (as far as stored numbers can tell)?
        std::vector<double> r;
        allResiduals(w, &involved, r);
        if (worstOf(r, r.size()) < 1e-5) return true;
    }

    std::vector<double> x = w.get();
    if (!pulls.empty()) minimise(w, &involved, pulls, x, 1e-3, 40);
    double worst = minimise(w, &involved, {}, x, 1e-3, pulls.empty() ? 80 : 60);  // (after a pull: make the rules exact again)
    // write back
    for (size_t k = 0; k < w.vars.size(); k++) {
        std::string key;
        Shape& s = sk.shapes[w.vars[k].shape];
        if (float* f = paramSlot(s, w.vars[k].param, key)) *f = (float)x[k];
    }
    for (Shape& s : sk.shapes) {
        if (s.type == ShapeType::Circle || s.type == ShapeType::Slot || s.type == ShapeType::Polygon) s.diameter = std::fabs(s.diameter);
    }
    return worst < 1e-3;
}

bool SketchFreedom::shapeFixed(int id) const {
    return std::find(fixedShapes.begin(), fixedShapes.end(), id) != fixedShapes.end();
}
bool SketchFreedom::pointFixed(int id, int pt) const {
    for (const auto& [sid, pts] : fixedPoints)
        if (sid == id) return pt >= 0 && pt < (int)pts.size() && pts[pt];
    return shapeFixed(id);
}

namespace {
// The slopes of everything the sketch must keep, reduced so that the free directions can be read off: column pivotCol[i]
// is decided by the columns that are not a pivot, through row i.
struct Reduced {
    bool                valid = false;  // false when the sketch is too big to check
    std::vector<double> J;
    std::vector<int>    pivotCol;
    std::vector<char>   isPivot;
};
Reduced reduceSketch(Work& w, const Feature& sk) {
    Reduced out;
    loadWork(w, sk);
    for (size_t i = 0; i < sk.shapes.size(); i++)
        for (int k = 0; k < paramCount(sk.shapes[i]); k++)
            if (paramMovable(sk.shapes[i], k)) w.vars.push_back({(int)i, k});
    size_t n = w.vars.size();
    if (n > 400) return out;  // too big to check every frame
    out.valid = true;
    std::vector<double> x = w.get(), r;
    std::vector<double>& J = out.J;
    // The stored numbers are rounded, so two rules that say the same don't quite agree. Solve that away first.
    if (n && n <= 150) {
        std::vector<double> was = x;
        if (minimise(w, nullptr, {}, x, 1e-3, 4) > 1e-3) { x = was; w.set(x); }  // rules that can't be met: as it is
    }
    allResiduals(w, nullptr, r);
    size_t m = r.size();
    jacobian(w, nullptr, {}, x, m, J);
    for (size_t i = 0; i < m; i++) {  // every rule counts the same, whatever it is measured in
        double most = 0;
        for (size_t k = 0; k < n; k++) most = std::max(most, std::fabs(J[i * n + k]));
        if (most > 1e-9)
            for (size_t k = 0; k < n; k++) J[i * n + k] /= most;
    }
    // reduced row echelon form of J, to find the free directions
    std::vector<int>& pivotCol = out.pivotCol;
    size_t row = 0;
    const double tol = 1e-6;
    std::vector<char>& isPivot = out.isPivot;
    isPivot.assign(n, 0);
    for (size_t c = 0; c < n && row < m; c++) {
        size_t piv = row;
        for (size_t i = row + 1; i < m; i++)
            if (std::fabs(J[i * n + c]) > std::fabs(J[piv * n + c])) piv = i;
        if (std::fabs(J[piv * n + c]) < tol) continue;
        if (piv != row)
            for (size_t k = 0; k < n; k++) std::swap(J[row * n + k], J[piv * n + k]);
        double d = J[row * n + c];
        for (size_t k = 0; k < n; k++) J[row * n + k] /= d;
        for (size_t i = 0; i < m; i++) {
            if (i == row) continue;
            double f = J[i * n + c];
            if (f == 0) continue;
            for (size_t k = 0; k < n; k++) J[i * n + k] -= f * J[row * n + k];
        }
        pivotCol.push_back((int)c);
        isPivot[c] = 1;
        row++;
    }
    return out;
}
}  // namespace

SketchFreedom sketchFreedom(const Feature& sk) {
    SketchFreedom out;
    Work w;
    const Reduced red = reduceSketch(w, sk);
    if (!red.valid) return out;
    out.valid = true;
    const std::vector<double>& J = red.J;
    const std::vector<int>& pivotCol = red.pivotCol;
    const std::vector<char>& isPivot = red.isPivot;
    const size_t n = w.vars.size();
    out.dof = (int)(n - pivotCol.size());
    // a var is fixed when no free direction moves it: free var -> moves; pivot var moves when its row
    // has a (non-tiny) entry in a free column
    std::vector<char> moves(n, 0);
    for (size_t c = 0; c < n; c++)
        if (!isPivot[c]) moves[c] = 1;
    for (size_t i = 0; i < pivotCol.size(); i++)
        for (size_t c = 0; c < n; c++)
            if (!isPivot[c] && std::fabs(J[i * n + c]) > 1e-6) { moves[pivotCol[i]] = 1; break; }
    std::map<std::pair<int, int>, bool> varMoves;
    for (size_t k = 0; k < n; k++) varMoves[{w.vars[k].shape, w.vars[k].param}] = moves[k];
    auto paramMoves = [&](int i, int k) {
        auto it = varMoves.find({i, k});
        return it != varMoves.end() && it->second;
    };
    for (size_t i = 0; i < sk.shapes.size(); i++) {
        const Shape& s = sk.shapes[i];
        if (s.type == ShapeType::Offset) continue;  // decided below, from its source
        bool fixed = true;
        for (int k = 0; k < paramCount(s); k++)
            if (paramMoves((int)i, k)) fixed = false;
        if (fixed) out.fixedShapes.push_back(s.id);
        if (s.type == ShapeType::Polyline) {
            std::vector<char> pts(s.pts.size());
            for (size_t p = 0; p < s.pts.size(); p++) pts[p] = !paramMoves((int)i, 2 * (int)p) && !paramMoves((int)i, 2 * (int)p + 1);
            out.fixedPoints.push_back({s.id, pts});
        }
    }
    for (const Shape& s : sk.shapes)
        if (s.type == ShapeType::Offset && out.shapeFixed(s.sourceShape)) out.fixedShapes.push_back(s.id);
    return out;
}

bool ruleHolds(const Feature& sk, const SketchRule& rule) {
    Work w;
    loadWork(w, sk);
    std::vector<double> r;
    ruleResiduals(w, rule, r);
    return !r.empty() && worstOf(r, r.size()) < 2e-3;
}

bool refPoint(const Feature& sk, const SketchRef& r, Vector2& out) {
    Work w;
    loadWork(w, sk);
    V2 p;
    if (!w.point(r, p)) return false;
    out = {(float)p.x, (float)p.y};
    return true;
}
bool refLine(const Feature& sk, const SketchRef& r, Vector2& a, Vector2& b) {
    Work w;
    loadWork(w, sk);
    V2 p, q;
    if (!w.line(r, p, q)) return false;
    a = {(float)p.x, (float)p.y};
    b = {(float)q.x, (float)q.y};
    return true;
}
bool refCircle(const Feature& sk, const SketchRef& r, Vector2& c, float& radius) {
    Work w;
    loadWork(w, sk);
    V2 p;
    double rad;
    if (!w.circle(r, p, rad)) return false;
    c = {(float)p.x, (float)p.y};
    radius = (float)rad;
    return true;
}

std::vector<SketchEntity> sketchEntities(const Feature& sk) {
    std::vector<SketchEntity> out;
    Work w;
    loadWork(w, sk);
    auto f = [](V2 v) { return Vector2{(float)v.x, (float)v.y}; };
    for (size_t i = 0; i < sk.shapes.size(); i++) {
        const Shape& s = sk.shapes[i];
        const double* P = w.P[i].data();
        int kc = keyPointCount(s);
        for (int k = 0; k < kc; k++) {
            V2 p;
            if (keyPoint(s, P, k, p)) out.push_back({{s.id, RefKind::Point, k}, f(p), f(p), 0});
        }
        bool straightSides = s.type == ShapeType::Rect || s.type == ShapeType::Polygon ||
                             (s.type == ShapeType::Polyline && !s.spline);
        if (straightSides) {
            for (int k = 0; k < 256; k++) {
                V2 a, b;
                if (!lineOf(s, P, k, a, b)) break;
                if (s.type == ShapeType::Polyline && std::fabs(P[2 * polyCount(s) + k]) > 1e-6) continue;  // an arc
                out.push_back({{s.id, RefKind::Line, k}, f(a), f(b), 0});
            }
        }
        int nc = s.type == ShapeType::Polyline ? segCount(s) : s.type == ShapeType::Slot ? 2 : 1;
        if ((s.type == ShapeType::Polyline && s.spline) || s.type == ShapeType::Polygon) nc = 0;  // no circle you can see
        for (int k = 0; k < nc; k++) {
            V2 c;
            double r;
            if (circleOf(s, P, k, c, r)) out.push_back({{s.id, RefKind::Circle, k}, f(c), f(c), (float)r});
        }
    }
    return out;
}

int ruleRefCount(RuleType t) {
    switch (t) {
    case RuleType::Fix: case RuleType::Diameter: case RuleType::Radius: return 1;
    case RuleType::Symmetric: return 3;
    default: return 2;
    }
}

const char* ruleName(RuleType t) {
    switch (t) {
    case RuleType::Coincident:    return "Coincident";
    case RuleType::PointOnLine:   return "Point on line";
    case RuleType::PointOnCircle: return "Point on circle";
    case RuleType::Midpoint:      return "Midpoint";
    case RuleType::Horizontal:    return "Horizontal";
    case RuleType::Vertical:      return "Vertical";
    case RuleType::Parallel:      return "Parallel";
    case RuleType::Perpendicular: return "Perpendicular";
    case RuleType::Tangent:       return "Tangent";
    case RuleType::Concentric:    return "Concentric";
    case RuleType::Equal:         return "Equal";
    case RuleType::Symmetric:     return "Symmetric";
    case RuleType::Fix:           return "Fix";
    case RuleType::Distance:      return "Distance";
    case RuleType::HDistance:     return "Horizontal distance";
    case RuleType::VDistance:     return "Vertical distance";
    case RuleType::Angle:         return "Angle";
    case RuleType::Diameter:      return "Diameter";
    case RuleType::Radius:        return "Radius";
    case RuleType::Collinear:     return "Collinear";
    case RuleType::Offset:        return "Offset";
    }
    return "Constraint";
}

const char* ruleGlyph(RuleType t) {
    switch (t) {
    case RuleType::Coincident:    return "\xE2\x97\x8F";  // filled dot
    case RuleType::PointOnLine:   return "\xE2\x97\x8F";
    case RuleType::PointOnCircle: return "\xE2\x97\x8F";
    case RuleType::Midpoint:      return "M";
    case RuleType::Horizontal:    return "H";
    case RuleType::Vertical:      return "V";
    case RuleType::Parallel:      return "//";
    case RuleType::Perpendicular: return "\xE2\x8A\xA5";  // up tack
    case RuleType::Tangent:       return "T";
    case RuleType::Concentric:    return "\xE2\x97\x8E";  // bullseye
    case RuleType::Equal:         return "=";
    case RuleType::Symmetric:     return "[]";
    case RuleType::Fix:           return "\xF0\x9F\x94\x92";
    default:                      return "";
    }
}

bool ruleHasValue(RuleType t) {
    return t == RuleType::Distance || t == RuleType::HDistance || t == RuleType::VDistance || t == RuleType::Angle ||
           t == RuleType::Diameter || t == RuleType::Radius || t == RuleType::Offset;
}

bool ruleAccepts(RuleType t, const std::vector<SketchRef>& R) {
    size_t n = R.size();
    auto P = [&](size_t i) { return i < n && isPointRef(R[i]); };
    auto L = [&](size_t i) { return i < n && isLineRef(R[i]); };
    auto C = [&](size_t i) { return i < n && isCircleRef(R[i]); };
    switch (t) {
    case RuleType::Coincident:    return n == 2 && P(0) && P(1) && !(R[0] == R[1]);
    case RuleType::Concentric:    return n == 2 && C(0) && (C(1) || P(1)) && !(R[0] == R[1]);
    case RuleType::PointOnLine:   return n == 2 && P(0) && L(1);
    case RuleType::PointOnCircle: return n == 2 && P(0) && C(1) && R[0].shape != R[1].shape;
    case RuleType::Midpoint:      return n == 2 && P(0) && L(1);
    case RuleType::Horizontal:
    case RuleType::Vertical:      return (n == 1 && R[0].kind == RefKind::Line) || (n == 2 && P(0) && P(1) && !(R[0] == R[1]));
    case RuleType::Parallel:
    case RuleType::Perpendicular: return n == 2 && L(0) && L(1) && !(R[0] == R[1]);
    case RuleType::Tangent:       return n == 2 && ((L(0) && C(1)) || (C(0) && L(1)) || (C(0) && C(1) && !(R[0] == R[1])));
    case RuleType::Collinear:     return n == 2 && L(0) && L(1) && !(R[0] == R[1]);
    case RuleType::Equal:         return n == 2 && ((L(0) && L(1)) || (C(0) && C(1))) && !(R[0] == R[1]);
    case RuleType::Symmetric:     return n == 3 && P(0) && P(1) && L(2) && !(R[0] == R[1]);
    case RuleType::Fix:           return n == 1 && R[0].kind == RefKind::Point;
    case RuleType::Distance:
        return (n == 1 && R[0].kind == RefKind::Line) || (n == 2 && P(0) && P(1) && !(R[0] == R[1])) ||
               (n == 2 && P(0) && L(1)) || (n == 2 && L(0) && L(1) && !(R[0] == R[1]));
    case RuleType::HDistance:
    case RuleType::VDistance:     return (n == 1 && R[0].kind == RefKind::Line) || (n == 2 && P(0) && P(1) && !(R[0] == R[1]));
    case RuleType::Angle:         return n == 2 && L(0) && L(1) && !(R[0] == R[1]);
    case RuleType::Diameter:
    case RuleType::Radius:        return n == 1 && C(0);
    case RuleType::Offset:
        for (const SketchRef& f : R)
            if (f.kind != RefKind::Line && f.kind != RefKind::Circle) return false;
        return n >= 2;
    }
    return false;
}

float ruleMeasure(const Feature& sk, const SketchRule& r) {
    Work w;
    loadWork(w, sk);
    if (r.type == RuleType::Offset) return (float)offsetNow(w, r);
    SketchRule probe = r;
    probe.value = 0;
    probe.flag = 1;
    probe.rim[0] = probe.rim[1] = 0;  // (which side it is on is read from the middle)
    std::vector<double> out;
    ruleResiduals(w, probe, out);
    if (out.empty()) return 0;
    double v = out[0];
    if (r.type == RuleType::Angle) {
        double scale = 1;
        V2 a, b, a2, b2;
        if (w.line(r.refs[0], a, b) && w.line(r.refs[1], a2, b2)) scale = std::max(1.0, (len(b - a) + len(b2 - a2)) / 2);
        v = v / scale / kDeg;
    }
    return (float)v;
}

void dropRulesFor(Feature& sk, int shapeId) {
    sk.rules.erase(std::remove_if(sk.rules.begin(), sk.rules.end(), [&](const SketchRule& r) {
                       for (const SketchRef& ref : r.refs)
                           if ((ref.kind == RefKind::Point || ref.kind == RefKind::Line || ref.kind == RefKind::Circle) && ref.shape == shapeId)
                               return true;
                       return false;
                   }),
                   sk.rules.end());
}

float ruleShown(const Feature& sk, const SketchRule& r) {
    float m = std::fabs(ruleMeasure(sk, r));
    if (r.rim[0] || r.rim[1]) {
        Work w;
        loadWork(w, sk);
        m = std::max(0.0f, m + (float)rims(w, r));
    }
    return r.type == RuleType::Angle && std::abs(r.flag) == 2 ? 180.0f - m : m;
}

void measureDriven(Feature& sk) {
    for (SketchRule& r : sk.rules)
        if (r.driven) r.value = std::round(ruleShown(sk, r) * 1000) / 1000;
}

void orientRule(const Feature& sk, SketchRule& r) {
    if (ruleHasValue(r.type)) {
        int way = ruleMeasure(sk, r) < 0 ? -1 : 1;
        r.flag = r.type == RuleType::Angle && std::abs(r.flag) == 2 ? 2 * way : way;
    }
    if (r.type != RuleType::Tangent || r.refs.size() != 2) return;
    Work w;
    loadWork(w, sk);
    V2 a, b, c, c2;
    double rad, rad2;
    const SketchRef& l = isLineRef(r.refs[0]) ? r.refs[0] : r.refs[1];
    const SketchRef& ci = isLineRef(r.refs[0]) ? r.refs[1] : r.refs[0];
    if (isLineRef(l) && w.line(l, a, b) && w.circle(ci, c, rad)) r.flag = cross(b - a, c - a) < 0 ? -1 : 1;
    else if (w.circle(r.refs[0], c, rad) && w.circle(r.refs[1], c2, rad2)) r.flag = len(c - c2) < std::max(rad, rad2) ? 1 : 0;  // one inside the other
}

RuleFit addSketchRule(Feature& sk, SketchRule rule) {
    for (const SketchRule& r : sk.rules) {
        bool same = r.type == rule.type && r.refs.size() == rule.refs.size() && !r.driven && r.rim[0] == rule.rim[0] && r.rim[1] == rule.rim[1];
        for (size_t i = 0; same && i < r.refs.size(); i++) {
            bool found = false;
            for (const SketchRef& f : rule.refs) found = found || f == r.refs[i];
            same = found;
        }
        if (same) return RuleFit::Redundant;
    }
    orientRule(sk, rule);
    SketchFreedom before = sketchFreedom(sk);
    Feature test = sk;
    test.rules.push_back(rule);
    if (!solveSketchRules(test)) return RuleFit::Conflict;
    if (before.valid) {
        SketchFreedom after = sketchFreedom(test);
        if (after.valid && after.dof >= before.dof) return RuleFit::Redundant;
    }
    sk = std::move(test);
    return RuleFit::Good;
}

float ruleError(const Feature& sk, const SketchRule& rule) {
    Work w;
    loadWork(w, sk);
    std::vector<double> r;
    ruleResiduals(w, rule, r);
    return r.empty() ? 1e9f : (float)worstOf(r, r.size());
}

std::vector<char> rulesThatHelp(const Feature& sk, const std::vector<SketchRule>& offers, int& left) {
    std::vector<char> use(offers.size(), 0);
    Work w;
    const Reduced red = reduceSketch(w, sk);
    left = -1;
    if (!red.valid) return use;
    const size_t n = w.vars.size();
    std::map<int, std::vector<size_t>> varsOf;  // shape -> its numbers
    for (size_t k = 0; k < n; k++) varsOf[w.vars[k].shape].push_back(k);
    std::vector<std::vector<double>> rows;  // each has a 1 in its own column, and a 0 there in all that come after it
    std::vector<int> pivot = red.pivotCol;
    for (size_t i = 0; i < pivot.size(); i++) rows.emplace_back(red.J.begin() + i * n, red.J.begin() + (i + 1) * n);
    for (size_t o = 0; o < offers.size() && pivot.size() < n; o++) {
        std::vector<double> now, lo, hi;
        ruleResiduals(w, offers[o], now);
        if (now.empty()) continue;
        std::vector<std::vector<double>> add(now.size(), std::vector<double>(n, 0.0));
        std::set<int> shapes;
        for (const SketchRef& r : offers[o].refs)
            if (int i; w.shape(r.shape, i)) shapes.insert(i);
        for (int i : shapes)
            for (size_t k : varsOf[i]) {
                double& v = w.P[i][w.vars[k].param];
                const double old = v, h = 1e-6 * std::max(1.0, std::fabs(old));
                lo.clear(); hi.clear();
                v = old + h; ruleResiduals(w, offers[o], hi);
                v = old - h; ruleResiduals(w, offers[o], lo);
                v = old;
                for (size_t q = 0; q < now.size() && hi.size() == now.size() && lo.size() == now.size(); q++) add[q][k] = (hi[q] - lo[q]) / (2 * h);
            }
        const size_t had = rows.size();
        for (std::vector<double>& row : add) {
            double most = 0;
            for (double v : row) most = std::max(most, std::fabs(v));
            if (most < 1e-9) continue;
            for (double& v : row) v /= most;
            for (size_t i = 0; i < rows.size(); i++) {
                const double f = row[pivot[i]];
                if (f == 0) continue;
                for (size_t k = 0; k < n; k++) row[k] -= f * rows[i][k];
            }
            size_t at = 0;
            for (size_t k = 1; k < n; k++)
                if (std::fabs(row[k]) > std::fabs(row[at])) at = k;
            if (std::fabs(row[at]) < 1e-4) continue;
            const double d = row[at];
            for (double& v : row) v /= d;
            rows.push_back(row);
            pivot.push_back((int)at);
        }
        // Half of it is decided already: only when the whole of it is true as it is, or the two would pull against each other
        const size_t got = rows.size() - had;
        use[o] = got == now.size() || (got > 0 && worstOf(now, now.size()) < 2e-3);
        if (!use[o]) { rows.resize(had); pivot.resize(had); }
    }
    left = (int)(n - pivot.size());
    return use;
}

bool freeMove(const Feature& sk, int which, float most, std::vector<Shape>& out) {
    Work w;
    const Reduced red = reduceSketch(w, sk);
    if (!red.valid || which < 0) return false;
    const size_t n = w.vars.size();
    int col = -1;
    for (size_t c = 0; c < n && col < 0; c++)
        if (!red.isPivot[c] && which-- == 0) col = (int)c;
    if (col < 0) return false;
    std::vector<double> d(n, 0.0);
    d[col] = 1;
    for (size_t i = 0; i < red.pivotCol.size(); i++) d[red.pivotCol[i]] = -red.J[i * n + col];
    // how far the fastest point goes (a turn or a size has other units than a place)
    const std::vector<double> x = w.get();
    auto places = [&](double k) {
        std::vector<double> y = x;
        for (size_t v = 0; v < n; v++) y[v] += k * d[v];
        w.set(y);
        std::vector<V2> all;
        for (size_t i = 0; i < sk.shapes.size(); i++) {
            V2 p;
            double rad;
            for (int q = 0; q < keyPointCount(sk.shapes[i]); q++)
                if (keyPoint(sk.shapes[i], w.P[i].data(), q, p)) all.push_back(p);
            for (int q = 0; q < std::max(1, segCount(sk.shapes[i])); q++)
                if (circleOf(sk.shapes[i], w.P[i].data(), q, p, rad)) all.push_back({rad, 0});
        }
        return all;
    };
    const double h = 1e-4;
    const std::vector<V2> a = places(0), b = places(h);
    double fast = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); i++) fast = std::max(fast, len(b[i] - a[i]) / h);
    if (fast < 1e-9) return false;
    std::vector<double> y = x;
    for (size_t v = 0; v < n; v++) y[v] += most / fast * d[v];
    w.set(y);
    if (n <= 150) minimise(w, nullptr, {}, y, 1e-3, 6);  // back to where the constraints hold: a line that turns keeps its length
    w.set(y);
    out = sk.shapes;
    for (size_t k = 0; k < n; k++) {
        std::string key;
        if (float* f = paramSlot(out[w.vars[k].shape], w.vars[k].param, key)) *f = (float)y[k];
    }
    return true;
}

bool offsetOutline(const Feature& sk, const std::vector<SketchRef>& from, bool closed, float by, std::vector<Vector2>& pts, std::vector<float>& bulges) {
    Work w;
    loadWork(w, sk);
    std::vector<SketchRef> refs{SketchRef{}};
    refs.insert(refs.end(), from.begin(), from.end());
    std::vector<OffsetPiece> pieces;
    std::vector<V2> p;
    std::vector<double> b;
    if (from.empty() || !offsetPieces(w, refs, pieces) || !offsetPlaces(pieces, closed, by, p, b)) return false;
    pts.clear();
    bulges.assign(b.begin(), b.end());
    for (V2 v : p) pts.push_back({(float)v.x, (float)v.y});
    for (size_t k = 0; k < pieces.size(); k++) {  // nothing got turned round or shrunk away
        const V2 a = p[k], e = p[(k + 1) % p.size()];
        const OffsetPiece& o = pieces[k];
        if (len(e - a) < 1e-3 || (o.sweep == 0 && dot(e - a, o.b - o.a) < 0) || (o.sweep != 0 && (o.r - (o.sweep > 0 ? by : -by) < 1e-3 || std::fabs(4 * std::atan(b[k]) - o.sweep) > 2))) return false;
    }
    return true;
}
