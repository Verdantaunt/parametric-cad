#include "SketchLines.h"

#include "Geometry.h"
#include "SketchSnap.h"
#include "SketchSolver.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

Shape* shapeIn(Feature& sk, int id) {
    for (Shape& s : sk.shapes)
        if (s.id == id) return &s;
    return nullptr;
}
const Shape* shapeIn(const Feature& sk, int id) { return shapeIn(const_cast<Feature&>(sk), id); }

SketchRule makeRule(RuleType t, std::vector<SketchRef> refs) {
    SketchRule r;
    r.type = t;
    r.refs = std::move(refs);
    return r;
}
SketchRef point(int shape, int i) { return {shape, RefKind::Point, i}; }
SketchRef line(int shape, int i) { return {shape, RefKind::Line, i}; }
SketchRef circle(int shape, int i) { return {shape, RefKind::Circle, i}; }

float bulgeOf(const Shape& s, int i) { return i >= 0 && i < (int)s.bulges.size() ? s.bulges[i] : 0.0f; }
bool  bent(const Shape& s, int i) { return std::fabs(bulgeOf(s, i)) > 1e-5f; }

// The corners and bends of a rectangle, polygon or chain, numbered as in SketchRef, without rounded corners.
bool chainOf(const Shape& s, Shape& out) {
    out = s;
    if (s.type == ShapeType::Polyline) return !s.spline && s.pts.size() >= 2;
    if (s.type != ShapeType::Rect && s.type != ShapeType::Polygon) return false;
    out.type = ShapeType::Polyline;
    out.pts = shapeKeyPoints(s);
    out.pts.pop_back();  // (the middle)
    out.closed = true;
    out.bulges.clear();
    out.cons.clear();
    out.exprs.clear();
    out.numberNames.clear();
    return true;
}

// A number that is called something else now keeps its formula and the name that other formulas use for it.
void keepNumber(const Shape& from, const std::string& was, Shape& to, const std::string& now) {
    if (auto e = from.exprs.find(was); e != from.exprs.end()) to.exprs[now] = e->second;
    if (auto e = from.numberNames.find(was); e != from.numberNames.end()) to.numberNames[now] = e->second;
}
void keepNumber(const Shape& from, const std::string& was, SketchRule& to) {
    if (auto e = from.exprs.find(was); e != from.exprs.end()) to.exprs["value"] = e->second;
    if (auto e = from.numberNames.find(was); e != from.numberNames.end()) to.name = e->second;
}

// The lines `run` (numbers that follow each other) of a chain, as an open chain. from: which point of the chain each point was.
Shape pieceOf(const Shape& s, const std::vector<int>& run, std::vector<int>* from = nullptr) {
    Shape p = s;
    const int n = (int)s.pts.size();
    p.pts.clear();
    p.bulges.clear();
    p.cons.clear();
    p.exprs.clear();
    p.numberNames.clear();
    p.link.clear();
    p.arcPieces.clear();
    p.closed = false;
    p.radius = 0;
    bool arcs = false;
    for (size_t k = 0; k <= run.size(); k++) {
        const int at = k < run.size() ? run[k] : (run.back() + 1) % n;
        p.pts.push_back(s.pts[at]);
        if (from) from->push_back(at);
        if (k < run.size()) { p.bulges.push_back(bulgeOf(s, at)); arcs = arcs || bent(s, at); }
        for (const char* axis : {"x", "y"})
            keepNumber(s, "p" + std::to_string(at) + axis, p, "p" + std::to_string(k) + axis);
    }
    if (!arcs) p.bulges.clear();
    // the chain's own constraints between lines that are still together
    auto place = [&](int seg) { return (int)(std::find(run.begin(), run.end(), seg) - run.begin()); };
    for (SketchConstraint c : s.cons) {
        const int was = c.seg, now = place(c.seg);
        if (now == (int)run.size()) continue;
        const bool needsBefore = c.type == ConstraintType::Perpendicular || c.type == ConstraintType::Tangent || c.type == ConstraintType::Angle;
        if (needsBefore && now == 0) continue;
        if (c.type == ConstraintType::Equal || c.type == ConstraintType::Parallel) {
            c.seg2 = place(c.seg2);
            if (c.seg2 == (int)run.size()) continue;
        }
        c.seg = now;
        p.cons.push_back(c);
        const char* key = c.type == ConstraintType::Length ? "len" : c.type == ConstraintType::Angle ? "ang" : nullptr;
        if (key) keepNumber(s, key + std::to_string(was), p, key + std::to_string(now));
    }
    return p;
}

// The lines that are in `want` (or that aren't), in runs that follow each other round the shape.
std::vector<std::vector<int>> runsOf(const Shape& chain, const std::set<int>& want, bool in) {
    const int n = segmentCount(chain);
    std::vector<std::vector<int>> out;
    int start = 0;
    if (chain.closed)  // begin right after a line that isn't in it
        for (int i = 0; i < n; i++)
            if ((want.count(i) > 0) != in) { start = i + 1; break; }
    bool open = false;
    for (int k = 0; k < n; k++) {
        const int i = (start + k) % n;
        if ((want.count(i) > 0) != in) { open = false; continue; }
        if (!open) out.push_back({});
        open = true;
        out.back().push_back(i);
    }
    return out;
}

void dropDims(Feature& sk, int id) {
    sk.dims.erase(std::remove_if(sk.dims.begin(), sk.dims.end(), [&](const SketchDim& d) { return d.shapeA == id || d.shapeB == id; }), sk.dims.end());
}

float along(Vector2 p, Vector2 a, Vector2 b) {  // 0..1
    const Vector2 ab = Vector2Subtract(b, a);
    return Clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / std::max(Vector2DotProduct(ab, ab), 1e-12f), 0, 1);
}

// The line of the chain that runs through p, or the nearest.
int lineAt(const Shape& s, Vector2 p) {
    int best = 0;
    float least = 1e30f;
    for (int i = 0; i < segmentCount(s); i++) {
        const Vector2 a = s.pts[i], b = s.pts[(i + 1) % s.pts.size()];
        float d = 1e30f;
        if (bent(s, i)) for (Vector2 q : arcPoints(a, b, bulgeOf(s, i))) d = std::min(d, Vector2Distance(p, q));
        else d = Vector2Distance(p, Vector2Lerp(a, b, along(p, a, b)));
        if (d < least) { least = d; best = i; }
    }
    return best;
}

}  // namespace

int lineCount(const Shape& s) {
    if (s.type == ShapeType::Polyline) return s.spline ? 0 : segmentCount(s);
    if (s.type == ShapeType::Rect) return 4;
    if (s.type == ShapeType::Polygon) return (int)shapeKeyPoints(s).size() - 1;
    return 0;
}

bool manyLines(const Shape& s) { return lineCount(s) > 1; }

bool loosen(Feature& sk, int id) {
    Shape* s = shapeIn(sk, id);
    if (!s) return false;
    const bool chain = s->type == ShapeType::Polyline;
    const float radius = s->radius;
    if (chain && !(s->closed && !s->spline && radius > 0)) return false;
    Shape next;
    if (!chainOf(*s, next)) return false;
    const Shape was = *s;
    const Feature before = sk;
    next.radius = 0;
    std::vector<int> arcs;
    if (radius > 0) {
        for (int v = (int)next.pts.size() - 1; v >= 0; v--) {
            const size_t had = next.pts.size();
            if (!filletCorner(next, v, radius).empty() || next.pts.size() == had) continue;
            for (int& a : arcs) a++;
            arcs.push_back(v);
        }
    }
    *s = next;
    carryRules(before, sk, id, {id});
    dropDims(sk, id);
    auto add = [&](RuleType t, std::vector<SketchRef> refs) { return addSketchRule(sk, makeRule(t, std::move(refs))) == RuleFit::Good; };
    if (!chain && was.type == ShapeType::Rect)
        for (int i = 0; i < segmentCount(next); i++)
            if (!bent(next, i)) {
                const Vector2 d = Vector2Subtract(next.pts[(i + 1) % next.pts.size()], next.pts[i]);
                add(std::fabs(d.x) > std::fabs(d.y) ? RuleType::Horizontal : RuleType::Vertical, {line(id, i)});
            }
    // rounded corners: smooth, and all the same size
    for (size_t k = 0; k < arcs.size(); k++) {
        const int n = segmentCount(next), a = arcs[k];
        add(RuleType::Tangent, {line(id, (a + n - 1) % n), circle(id, a)});
        add(RuleType::Tangent, {line(id, (a + 1) % n), circle(id, a)});
        if (k > 0) { add(RuleType::Equal, {circle(id, arcs[0]), circle(id, a)}); continue; }
        SketchRule size = makeRule(RuleType::Radius, {circle(id, a)});
        size.value = radius;
        keepNumber(was, "radius", size);
        addSketchRule(sk, size);
    }
    // sizes that were formulas, or that formulas use
    if (was.type == ShapeType::Rect && radius <= 0)
        for (auto [key, i] : {std::pair<const char*, int>{"w", 0}, {"h", 1}})
            if (was.exprs.count(key) || was.numberNames.count(key)) {
                SketchRule size = makeRule(RuleType::Distance, {line(id, i)});
                size.value = std::fabs(i ? was.h : was.w);
                keepNumber(was, key, size);
                addSketchRule(sk, size);
            }
    // What held the middle holds the middle of a diagonal now: a helper line whose ends lie on two sides each
    const int middle = (int)shapeKeyPoints(was).size() - 1;
    if (!chain) {
        int helper = -1;
        for (const SketchRule& r : before.rules) {
            if (r.driven || std::find(r.refs.begin(), r.refs.end(), point(id, middle)) == r.refs.end()) continue;
            if (was.type != ShapeType::Rect) continue;
            if (helper < 0) {
                Shape d;
                d.id = helper = sk.nextShapeId++;
                d.construction = true;
                const std::vector<Vector2> k = shapeKeyPoints(was);
                d.pts = {k[0], k[2]};
                sk.shapes.push_back(d);
                auto sideAt = [&](int side) { return line(id, lineAt(next, Vector2Lerp(k[side], k[(side + 1) % 4], 0.5f))); };
                add(RuleType::PointOnLine, {point(helper, 0), sideAt(0)});
                add(RuleType::PointOnLine, {point(helper, 0), sideAt(3)});
                add(RuleType::PointOnLine, {point(helper, 1), sideAt(1)});
                add(RuleType::PointOnLine, {point(helper, 1), sideAt(2)});
            }
            SketchRef other;
            bool two = r.refs.size() == 2;
            if (two) other = r.refs[0] == point(id, middle) ? r.refs[1] : r.refs[0];
            if (r.type == RuleType::Coincident && two) { add(RuleType::Midpoint, {other, line(helper, 0)}); continue; }
            // anything else needs a point there
            Shape dot;
            dot.id = sk.nextShapeId++;
            dot.pts = {was.type == ShapeType::Rect ? shapeKeyPoints(was)[middle] : was.pos};
            dot.construction = true;
            sk.shapes.push_back(dot);
            add(RuleType::Midpoint, {point(dot.id, 0), line(helper, 0)});
            SketchRule same = r;
            for (SketchRef& f : same.refs)
                if (f == point(id, middle)) f = point(dot.id, 0);
            addSketchRule(sk, same);
        }
    }
    return true;
}

std::vector<int> takeOut(Feature& sk, int id, const std::set<int>& lines, bool keep) {
    std::vector<int> made;
    const Shape* first = shapeIn(sk, id);
    if (!first || lines.empty()) return made;
    if ((int)lines.size() >= lineCount(*first) && !keep) {
        sk.shapes.erase(sk.shapes.begin() + (first - sk.shapes.data()));
        dropRulesFor(sk, id);
        dropDims(sk, id);
        return made;
    }
    if (!manyLines(*first)) return made;
    // rounding the corners gives the lines other numbers: find them again by their middles
    std::vector<Vector2> middles;
    Shape chain;
    if (!chainOf(*first, chain)) return made;
    for (int i : lines)
        if (i >= 0 && i < segmentCount(chain)) {
            const Vector2 a = chain.pts[i], b = chain.pts[(i + 1) % chain.pts.size()];
            const Polygon2 arc = bent(chain, i) ? arcPoints(a, b, bulgeOf(chain, i)) : Polygon2{};
            middles.push_back(arc.empty() ? Vector2Lerp(a, b, 0.5f) : arc[(arc.size() - 1) / 2]);
        }
    loosen(sk, id);
    const Feature before = sk;
    const Shape* s = shapeIn(before, id);
    std::set<int> out;
    for (Vector2 m : middles) out.insert(lineAt(*s, m));

    std::vector<Shape> pieces;
    std::vector<std::vector<int>> runs = runsOf(*s, out, false);
    const bool tied = !s->link.empty();
    if (tied) {  // lines on the part: each keeps its own edge, so they become lines of their own
        std::vector<std::vector<int>> single;
        for (const auto& r : runs)
            for (int i : r) single.push_back({i});
        runs = single;
    }
    const size_t left = runs.size();
    if (keep)
        for (int i : out) runs.push_back({i});
    std::vector<int> ids;
    for (size_t k = 0; k < runs.size(); k++) {
        Shape p = pieceOf(*s, runs[k]);
        p.id = k == 0 ? id : sk.nextShapeId++;
        if (k >= left) made.push_back(p.id);
        ids.push_back(p.id);
        pieces.push_back(p);
    }
    const size_t at = s - before.shapes.data();
    sk.shapes.erase(sk.shapes.begin() + at);
    sk.shapes.insert(sk.shapes.begin() + at, pieces.begin(), pieces.end());
    carryRules(before, sk, id, ids);
    dropDims(sk, id);
    if (tied)
        for (size_t k = 0; k < runs.size(); k++) {
            const int i = runs[k][0];
            Shape* p = shapeIn(sk, ids[k]);
            if (s->link[0].sketch >= 0) {  // follows a whole shape of another sketch: each line looks for its own there
                EdgeRef e = s->link[0];
                e.line = -2;
                e.a = sk.plane.to3D(p->pts.front());
                e.b = sk.plane.to3D(p->pts.back());
                e.n1 = {p->bulges.empty() ? 0 : p->bulges[0], 0, 0};
                p->link = {e};
            } else if (i < (int)s->link.size()) p->link = {s->link[i]};
            if (i < (int)s->arcPieces.size()) p->arcPieces = {s->arcPieces[i]};
            p->section = s->section;
        }
    else if (keep)
        for (int k : made) joinShape(sk, k, {}, {});
    return made;
}

std::string breakLine(Feature& sk, int id, int which, Vector2 p) {
    Shape* s = shapeIn(sk, id);
    if (!s) return "Click a line or an arc to break it";
    if (!s->link.empty()) return "That line is projected. Break its link first (click it, then Break link)";
    if (s->type == ShapeType::Circle || s->type == ShapeType::Ellipse) return "A circle has no ends to break it into. Trim it instead (T)";
    if (lineCount(*s) == 0) return "Only lines and arcs can be broken";
    if (loosen(sk, id)) { s = shapeIn(sk, id); which = lineAt(*s, p); }
    const Feature before = sk;
    const int n = (int)s->pts.size();
    if (which < 0 || which >= segmentCount(*s)) return "Click a line or an arc to break it";
    const Vector2 a = s->pts[which], b = s->pts[(which + 1) % n];
    float b0 = 0, b1 = 0;
    if (bent(*s, which)) {
        const float sweep = 4 * std::atan(bulgeOf(*s, which));
        const Vector2 ch = Vector2Subtract(b, a);
        const float l = Vector2Length(ch), h = (l / 2) / std::tan(sweep / 2);
        const Vector2 c = Vector2Add(Vector2Lerp(a, b, 0.5f), Vector2Scale({-ch.y / l, ch.x / l}, h));
        const Vector2 u = Vector2Subtract(a, c), v = Vector2Subtract(p, c);
        float turn = std::atan2(u.x * v.y - u.y * v.x, Vector2DotProduct(u, v));
        if (turn * sweep < 0) turn += sweep > 0 ? 2 * PI : -2 * PI;
        if (std::fabs(turn) >= std::fabs(sweep)) return "Click between the ends of the arc";
        p = Vector2Add(c, Vector2Rotate(u, turn));
        b0 = std::tan(turn / 4);
        b1 = std::tan((sweep - turn) / 4);
    } else {
        p = Vector2Lerp(a, b, along(p, a, b));
    }
    if (Vector2Distance(p, a) < 1e-3f || Vector2Distance(p, b) < 1e-3f) return "There is a corner here already";
    s->bulges.resize(segmentCount(before.shapes[s - sk.shapes.data()]), 0.0f);
    s->pts.insert(s->pts.begin() + which + 1, p);
    s->bulges[which] = b0;
    s->bulges.insert(s->bulges.begin() + which + 1, b1);
    // what is numbered after the new point
    auto moved = [&](int i) { return i > which ? i + 1 : i; };
    std::vector<SketchConstraint> cons;
    Shape renamed;  // (only its formulas and names)
    for (SketchConstraint c : s->cons) {
        const bool here = c.seg == which || c.seg2 == which;
        if (here && (c.type == ConstraintType::Length || c.type == ConstraintType::Equal)) continue;
        const char* key = c.type == ConstraintType::Length ? "len" : c.type == ConstraintType::Angle ? "ang" : nullptr;
        const int was = c.seg;
        c.seg = moved(c.seg);
        if (c.seg2 >= 0) c.seg2 = moved(c.seg2);
        cons.push_back(c);
        if (key) keepNumber(*s, key + std::to_string(was), renamed, key + std::to_string(c.seg));
    }
    for (int i = 0; i < (int)before.shapes[s - sk.shapes.data()].pts.size(); i++)
        for (const char* axis : {"x", "y"}) keepNumber(*s, "p" + std::to_string(i) + axis, renamed, "p" + std::to_string(moved(i)) + axis);
    s->cons = cons;
    s->exprs = renamed.exprs;
    s->numberNames = renamed.numberNames;
    carryRules(before, sk, id, {id});
    joinShape(sk, id, {}, {});
    return "";
}

void keepWidths(Feature& sk, int id, int vertex, float away) {
    const Shape* s = shapeIn(sk, id);
    if (!s || s->type != ShapeType::Polyline || s->spline) return;
    const int n = segmentCount(*s);
    if (n < 3) return;
    auto way = [&](int i) { return Vector2Normalize(Vector2Subtract(s->pts[(i + 1) % s->pts.size()], s->pts[i])); };
    for (int side : {(vertex + n - 1) % n, vertex % n}) {
        if (!s->closed && (side == 0 || side == n - 1)) continue;
        const int before = (side + n - 1) % n, after = (side + 1) % n;
        if (bent(*s, side) || bent(*s, before) || bent(*s, after)) continue;
        if (std::fabs(Vector2DotProduct(way(side), way(before))) > 1e-4f || std::fabs(Vector2DotProduct(way(side), way(after))) > 1e-4f) continue;
        for (SketchRule& r : sk.rules) {
            if (r.type != RuleType::Distance || r.refs.size() != 1 || !(r.refs[0] == line(id, side))) continue;
            const Vector2 label = pictureOf(sk, r, away).label;
            r.refs = {line(id, before), line(id, after)};
            r.labelOffset = {0, 0};
            orientRule(sk, r);
            r.labelOffset = Vector2Subtract(label, pictureOf(sk, r, away).anchor);
        }
    }
}

std::vector<Shape> copiesOf(const Feature& sk, const std::vector<CopyOf>& what) {
    std::vector<Shape> out;
    for (const CopyOf& c : what) {
        const Shape* s = shapeIn(sk, c.shape);
        Shape chain;
        if (!s) continue;
        if (c.lines.empty() || !manyLines(*s) || (int)c.lines.size() >= lineCount(*s) || !chainOf(*s, chain)) { out.push_back(*s); continue; }
        for (const auto& run : runsOf(chain, c.lines, true)) out.push_back(pieceOf(chain, run));
    }
    return out;
}

std::vector<int> mirrorTied(Feature& sk, const std::vector<CopyOf>& what, const SketchRef& axis, std::string& error) {
    error.clear();
    Vector2 a, b;
    if (!refLine(sk, axis, a, b)) { error = "Click a straight line (or the red or green axis) to mirror across"; return {}; }
    const Vector2 d = Vector2Normalize(Vector2Subtract(b, a));
    auto across = [&](Vector2 p) {
        const Vector2 v = Vector2Subtract(p, a);
        return Vector2Add(a, Vector2Subtract(Vector2Scale(d, 2 * Vector2DotProduct(v, d)), v));
    };
    struct Made { Shape shape; int source; std::vector<int> from; };
    std::vector<Made> made;
    for (const CopyOf& c : what) {
        const Shape* s = shapeIn(sk, c.shape);
        if (!s) continue;
        std::vector<Made> parts;
        Shape chain;
        if (!c.lines.empty() && manyLines(*s) && (int)c.lines.size() < lineCount(*s) && chainOf(*s, chain)) {
            for (const auto& run : runsOf(chain, c.lines, true)) {
                Made m;
                m.source = s->id;
                m.shape = pieceOf(chain, run, &m.from);
                parts.push_back(m);
            }
        } else {
            parts.push_back({*s, s->id, {}});
        }
        for (Made& m : parts) {
            m.shape = mirrorShape(m.shape, a, d, error);
            if (!error.empty()) return {};
            m.shape.cons.clear();  // the original's own constraints reach it through the mirror
            made.push_back(m);
        }
    }
    std::vector<int> ids;
    std::vector<SketchRef> onAxis;
    const std::vector<SketchRule> before = sk.rules;
    std::vector<SketchRule> held;  // the copy ends on the same circle or line as the original does
    for (Made& m : made) {
        const Shape src = *shapeIn(sk, m.source);
        Shape& s = m.shape;
        const int id = s.id = sk.nextShapeId++;
        ids.push_back(id);
        sk.shapes.push_back(s);
        const std::vector<Vector2> was = shapeKeyPoints(src), now = shapeKeyPoints(s);
        if (now.size() > 60) continue;  // too many to hold on to one by one
        // every number of the copy is decided by exactly one of these, so none is too many
        auto twin = [&](int mine) {
            int other = -1;
            for (size_t k = 0; k < was.size(); k++)
                if (Vector2Distance(across(was[k]), now[mine]) < 1e-3f) { other = (int)k; break; }
            if (!m.from.empty() && mine < (int)m.from.size()) other = m.from[mine];
            if (other < 0) return;
            for (SketchRule r : before) {
                if ((r.type != RuleType::PointOnCircle && r.type != RuleType::PointOnLine) || r.refs.size() != 2 || !(r.refs[0] == point(src.id, other))) continue;
                const int on = r.refs[1].shape;
                if (r.refs[1] == axis || std::any_of(made.begin(), made.end(), [&](const Made& o) { return o.source == on; })) continue;
                r.refs[0] = point(id, mine);
                held.push_back(r);
            }
            if (Vector2Distance(was[other], now[mine]) < 1e-3f) {  // on the mirror line: joined, and it stays on that line
                sk.rules.push_back(makeRule(RuleType::Coincident, {point(id, mine), point(src.id, other)}));
                onAxis.push_back(point(src.id, other));
            }
            else sk.rules.push_back(makeRule(RuleType::Symmetric, {point(id, mine), point(src.id, other), axis}));
        };
        auto same = [&](SketchRef mine, SketchRef other) { sk.rules.push_back(makeRule(RuleType::Equal, {mine, other})); };
        switch (s.type) {
        case ShapeType::Polyline:
            for (int i = 0; i < (int)s.pts.size(); i++) twin(i);
            if (!s.spline)
                for (int i = 0; i < segmentCount(s); i++)
                    if (bent(s, i)) same(circle(id, i), circle(src.id, m.from.empty() ? i : m.from[i]));
            break;
        case ShapeType::Rect: twin(0); twin(2); break;
        case ShapeType::Circle: twin(0); same(circle(id, 0), circle(src.id, 0)); break;
        case ShapeType::Slot: twin(0); twin(1); same(circle(id, 0), circle(src.id, 0)); break;
        case ShapeType::Polygon: twin((int)now.size() - 1); twin(0); break;
        case ShapeType::Ellipse: twin(0); twin(1); same(line(id, 1), line(src.id, 1)); break;
        case ShapeType::Gear: twin(0); break;
        case ShapeType::Text: case ShapeType::Offset: break;
        }
    }
    for (const SketchRef& p : onAxis) addSketchRule(sk, makeRule(RuleType::PointOnLine, {p, axis}));  // (left out when something else holds it there)
    // A tangent to a round boss, mirrored across its middle: without this the boss could slide off the mirror line, away from the copy.
    for (const SketchRule& r : held)
        if (ruleHolds(sk, r)) addSketchRule(sk, r);
    return ids;
}

void tieSizes(Feature& sk, int original, int copy) {
    const Shape *o = shapeIn(sk, original), *c = shapeIn(sk, copy);
    if (!o || !c || o->type != c->type) return;
    auto same = [&](SketchRef a, SketchRef b) { sk.rules.push_back(makeRule(RuleType::Equal, {b, a})); };
    switch (o->type) {
    case ShapeType::Circle: case ShapeType::Slot: case ShapeType::Polygon: same(circle(original, 0), circle(copy, 0)); break;
    case ShapeType::Rect: case ShapeType::Ellipse: same(line(original, 0), line(copy, 0)); same(line(original, 1), line(copy, 1)); break;
    default: break;
    }
}

// A rule between shapes that all grew by the same factor. Fixed points are fixed where they are now.
static void fitRule(const Feature& sk, SketchRule& r, float grown) {
    if (r.type == RuleType::Fix && !r.refs.empty()) refPoint(sk, r.refs[0], r.at);
    if (std::fabs(grown - 1) > 1e-6f && ruleHasValue(r.type) && r.type != RuleType::Angle) {
        r.value *= grown;
        r.exprs.clear();
    }
    r.labelOffset = Vector2Scale(r.labelOffset, grown);
    if (r.type == RuleType::Tangent || r.type == RuleType::Angle || r.type == RuleType::HDistance || r.type == RuleType::VDistance || r.type == RuleType::Distance || r.type == RuleType::Offset) orientRule(sk, r);
}

static bool between(const SketchRule& r, const std::set<int>& ids) {  // nothing in it from outside
    return std::all_of(r.refs.begin(), r.refs.end(), [&](const SketchRef& f) { return ids.count(f.shape) > 0 && f.kind != RefKind::Origin && f.kind != RefKind::AxisX && f.kind != RefKind::AxisY; });
}

std::vector<int> addCopies(Feature& sk, const std::vector<Shape>& shapes, std::vector<SketchRule> rules, float grown) {
    std::map<int, int> to;
    std::set<int> from;
    std::vector<int> made;
    for (Shape s : shapes) {
        const int was = s.id;
        s.id = sk.nextShapeId++;
        s.link.clear();
        s.borrowed = s.section = false;
        s.exprs.clear();
        s.numberNames.clear();  // those are the original's
        to[was] = s.id;
        from.insert(was);
        made.push_back(s.id);
        sk.shapes.push_back(s);
    }
    for (SketchRule r : rules) {
        if (r.type == RuleType::Fix || !between(r, from)) continue;
        for (SketchRef& f : r.refs) f.shape = to[f.shape];
        r.name.clear();
        fitRule(sk, r, grown);
        if (r.driven || ruleHolds(sk, r)) sk.rules.push_back(r);
    }
    measureDriven(sk);
    return made;
}

int replaceMoved(Feature& sk, const std::vector<Shape>& moved, float grown) {
    std::set<int> ids;
    for (const Shape& m : moved) {
        ids.insert(m.id);
        if (Shape* s = shapeIn(sk, m.id)) *s = m;
    }
    int lost = 0;
    std::vector<SketchRule> kept;
    for (SketchRule r : sk.rules) {
        const bool touches = std::any_of(r.refs.begin(), r.refs.end(), [&](const SketchRef& f) { return ids.count(f.shape) > 0; });
        if (touches && between(r, ids)) fitRule(sk, r, grown);
        if (!touches || r.driven || ruleHolds(sk, r)) kept.push_back(r);
        else lost++;
    }
    sk.rules = kept;
    sk.dims.erase(std::remove_if(sk.dims.begin(), sk.dims.end(), [&](const SketchDim& d) { return ids.count(d.shapeB) > 0; }), sk.dims.end());
    measureDriven(sk);
    return lost;
}
