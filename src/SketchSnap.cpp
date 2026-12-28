// See SketchSnap.h.

#include "SketchSnap.h"
#include "SketchEdit.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace {

Vector2 add(Vector2 a, Vector2 b) { return Vector2Add(a, b); }
Vector2 sub(Vector2 a, Vector2 b) { return Vector2Subtract(a, b); }
Vector2 mul(Vector2 a, float k) { return Vector2Scale(a, k); }
float   dot(Vector2 a, Vector2 b) { return a.x * b.x + a.y * b.y; }
float   cross(Vector2 a, Vector2 b) { return a.x * b.y - a.y * b.x; }
float   dist(Vector2 a, Vector2 b) { return Vector2Distance(a, b); }

const Shape* shapeOf(const Feature& sk, int id) {
    for (const Shape& s : sk.shapes)
        if (s.id == id) return &s;
    return nullptr;
}

Vector2 onSegment(Vector2 p, Vector2 a, Vector2 b) {
    Vector2 ab = sub(b, a);
    float l = dot(ab, ab);
    return l < 1e-12f ? a : add(a, mul(ab, std::clamp(dot(sub(p, a), ab) / l, 0.0f, 1.0f)));
}

bool meetLines(Vector2 a, Vector2 d, Vector2 b, Vector2 e, Vector2& out) {
    float k = cross(d, e);
    if (std::fabs(k) < 1e-6f * Vector2Length(d) * Vector2Length(e)) return false;
    out = add(a, mul(d, cross(sub(b, a), e) / k));
    return true;
}

// Is this key point the middle of its shape?
bool isCentre(const Shape& s, int i) {
    switch (s.type) {
    case ShapeType::Circle: case ShapeType::Gear: return true;
    case ShapeType::Rect: return i == 4;
    case ShapeType::Ellipse: return i == 0;
    case ShapeType::Polygon: return i + 1 == (int)shapeKeyPoints(s).size();
    default: return false;
    }
}

// It lies on an edge of the part. Something drawn in the same place wins over it.
bool ofPart(const Shape& s) { return !s.link.empty(); }

// Points other things can be in line with.
std::vector<Vector2> linePoints(const Feature& sk, const SnapOptions& o) {
    std::vector<Vector2> out{{0, 0}};
    for (const Shape& s : sk.shapes) {
        if ((o.skip && o.skip(s)) || s.type == ShapeType::Text) continue;
        std::vector<Vector2> k = shapeKeyPoints(s);
        if (k.size() > 40) continue;  // an imported outline: it would line up with everything
        out.insert(out.end(), k.begin(), k.end());
        if (out.size() > 600) break;
    }
    return out;
}

// The nearest point (along the guide) that has the same x (or y) as p, within tol.
bool inLine(const std::vector<Vector2>& pts, Vector2 p, float tol, bool sameX, Vector2& with) {
    float best = 1e9f;
    for (Vector2 q : pts) {
        float off = std::fabs(sameX ? q.x - p.x : q.y - p.y), away = std::fabs(sameX ? q.y - p.y : q.x - p.x);
        if (off > tol || away < tol) continue;
        float score = away + off * 20;
        if (score < best) { best = score; with = q; }
    }
    return best < 1e8f;
}

SketchRule rule(RuleType t, std::vector<SketchRef> refs) {
    SketchRule r;
    r.type = t;
    r.refs = std::move(refs);
    return r;
}

}  // namespace

bool nearestPart(const Feature& sk, const std::vector<SketchEntity>& all, Vector2 p, float tol, SketchEntity& out, Vector2& on,
                 const std::function<bool(const Shape&)>& skip) {
    float best = tol;
    bool found = false, part = false;
    const Shape* s = nullptr;
    bool skipped = false;
    for (const SketchEntity& e : all) {
        if (e.ref.kind != RefKind::Line && e.ref.kind != RefKind::Circle) continue;
        if (!s || s->id != e.ref.shape) {
            s = shapeOf(sk, e.ref.shape);
            skipped = s && skip && skip(*s);
        }
        if (!s || skipped) continue;
        Vector2 q;
        if (e.ref.kind == RefKind::Line) {
            q = onSegment(p, e.a, e.b);
        } else {
            Vector2 d = sub(p, e.a);
            float l = Vector2Length(d);
            if (l < 1e-6f || s->type == ShapeType::Gear) continue;  // (a gear's pitch circle can't be seen)
            q = add(e.a, mul(d, e.r / l));
            if (s->type == ShapeType::Polyline) {  // only the piece of the circle that is drawn
                size_t n = s->pts.size();
                if (e.ref.index >= (int)s->bulges.size()) continue;
                Vector2 a = s->pts[e.ref.index], b = s->pts[(e.ref.index + 1) % n];
                float sweep = 4 * std::atan(s->bulges[e.ref.index]);
                float from = std::atan2(a.y - e.a.y, a.x - e.a.x), at = std::atan2(d.y, d.x) - from;
                at = std::fmod(at, 2 * PI);
                if (sweep > 0 && at < 0) at += 2 * PI;
                if (sweep < 0 && at > 0) at -= 2 * PI;
                if (std::fabs(at) > std::fabs(sweep)) q = dist(p, a) < dist(p, b) ? a : b;
            } else if (s->type == ShapeType::Slot) {
                Vector2 out2 = sub(e.a, e.ref.index == 0 ? s->pos2 : s->pos);
                if (dot(sub(q, e.a), out2) < 0) continue;  // the half inside the slot isn't drawn
            }
        }
        float d = dist(p, q);
        if (d < best + (ofPart(*s) ? found && !part ? -2e-3f : 0 : part ? 2e-3f : 0)) { best = d; part = ofPart(*s); out = e; on = q; found = true; }
    }
    return found;
}

SnapHit snapToSketch(const Feature& sk, Vector2 p, float tol, const SnapOptions& o) {
    SnapHit hit;
    float best = tol;
    bool held = false;  // what is in `hit` lies on the part
    auto take = [&](SnapHit::Kind k, Vector2 q, bool part = false) {
        float d = dist(p, q);
        if (hit.kind == SnapHit::None ? d >= best : d >= best + (part == held ? 0 : part ? -2e-3f : 2e-3f)) return false;
        held = part;
        best = d;
        hit = SnapHit{};
        hit.kind = k;
        hit.pos = q;
        return true;
    };
    for (const Shape& s : sk.shapes) {
        if (o.skip && o.skip(s)) continue;
        std::vector<Vector2> k = shapeKeyPoints(s);
        for (size_t i = 0; i < k.size(); i++)
            if (take(isCentre(s, (int)i) ? SnapHit::Centre : SnapHit::Point, k[i], ofPart(s))) {
                hit.ref = {s.id, RefKind::Point, (int)i};
                hit.hasRef = true;
            }
    }
    for (const SketchEntity& e : sketchEntities(sk)) {  // the middle of an arc
        const Shape* s = e.ref.kind == RefKind::Circle ? shapeOf(sk, e.ref.shape) : nullptr;
        if (s && s->type == ShapeType::Polyline && !(o.skip && o.skip(*s)) && take(SnapHit::Centre, e.a, ofPart(*s))) { hit.ref = e.ref; hit.hasRef = true; }
    }
    if (take(SnapHit::Origin, {0, 0})) { hit.ref = {0, RefKind::Origin, 0}; hit.hasRef = true; }
    for (Vector2 c : o.corners) {  // corners of the part: its edges, which give a rule, go first
        if (dist(p, c) >= best) continue;
        bool round = false;  // only where two of the small flat pieces of a round edge meet: the edge itself holds on better
        for (const SketchEntity& e : sketchEntities(sk)) {
            const Shape* s = e.ref.kind == RefKind::Circle && !round ? shapeOf(sk, e.ref.shape) : nullptr;
            SketchEntity f;
            Vector2 on;
            round = round || (s && ofPart(*s) && nearestPart(sk, {e}, c, 5e-3f, f, on, o.skip));
        }
        if (!round) take(SnapHit::Corner, c, true);
    }
    if (hit.kind != SnapHit::None) return hit;

    std::vector<SketchEntity> all = sketchEntities(sk);
    auto curvesAt = [&](Vector2 q) {  // for a crossing: which two
        for (const SketchEntity& e : all) {
            if (hit.hasRef2 || (e.ref.kind != RefKind::Line && e.ref.kind != RefKind::Circle)) continue;
            SketchEntity f;
            Vector2 on;
            if (!nearestPart(sk, {e}, q, 2e-3f, f, on, o.skip)) continue;
            if (!hit.hasRef) { hit.ref = f.ref; hit.hasRef = true; }
            else { hit.ref2 = f.ref; hit.hasRef2 = true; }
        }
    };
    if (o.aids) {
        for (const SketchEntity& e : all) {
            const Shape* s = e.ref.kind == RefKind::Line || e.ref.kind == RefKind::Circle ? shapeOf(sk, e.ref.shape) : nullptr;
            if (!s || (o.skip && o.skip(*s))) continue;
            if (e.ref.kind == RefKind::Line) {
                if (take(SnapHit::Middle, mul(add(e.a, e.b), 0.5f), ofPart(*s))) { hit.ref = e.ref; hit.hasRef = true; }
            } else if (s->type == ShapeType::Circle) {
                for (Vector2 d : {Vector2{e.r, 0}, Vector2{-e.r, 0}, Vector2{0, e.r}, Vector2{0, -e.r}})
                    if (take(SnapHit::Quarter, add(e.a, d))) { hit.ref = e.ref; hit.hasRef = true; }
            }
        }
        for (Vector2 q : sketchCrossings(sk))
            if (take(SnapHit::Cross, q)) curvesAt(q);
        if (hit.kind != SnapHit::None) return hit;
    }
    if (!o.curves) return hit;
    SketchEntity e;
    Vector2 on;
    if (nearestPart(sk, all, p, tol * 0.6f, e, on, o.skip)) {
        hit.kind = SnapHit::Curve;
        hit.pos = on;
        hit.ref = e.ref;
        hit.hasRef = true;
    } else if (!o.skip && nearestOnCurve(sk, p, tol * 0.6f, on)) {  // splines, text...: on it, but no rule for that
        hit.kind = SnapHit::Curve;
        hit.pos = on;
    }
    return hit;
}

LineAim aimPoint(const Feature& sk, Vector2 raw, float tol, float step, const SnapOptions& o) {
    LineAim out;
    out.hit = snapToSketch(sk, raw, tol, o);
    auto tidy = [&](float v) { return step > 0 ? std::round(v / step) * step : v; };
    if (out.hit.kind == SnapHit::Curve && out.hit.hasRef) {  // along a flat or upright line: by whole steps
        Vector2 a, b, q = out.hit.pos;
        if (refLine(sk, out.hit.ref, a, b)) {
            if (std::fabs(a.x - b.x) < 1e-5f) q.y = std::clamp(tidy(q.y), std::min(a.y, b.y), std::max(a.y, b.y));
            else if (std::fabs(a.y - b.y) < 1e-5f) q.x = std::clamp(tidy(q.x), std::min(a.x, b.x), std::max(a.x, b.x));
            out.hit.pos = q;
        }
    }
    if (out.hit.kind != SnapHit::None) { out.to = out.hit.pos; return out; }
    std::vector<Vector2> pts = linePoints(sk, o);
    Vector2 with, p = raw;
    bool x = inLine(pts, raw, tol * 0.5f, true, with);
    p.x = x ? with.x : tidy(raw.x);
    Vector2 withX = with;
    bool y = inLine(pts, raw, tol * 0.5f, false, with);
    p.y = y ? with.y : tidy(raw.y);
    if (x) out.guides.push_back({withX, p});
    if (y) out.guides.push_back({with, p});
    out.to = p;
    return out;
}

LineAim aimLine(const Feature& sk, const std::vector<Vector2>& chain, const std::vector<float>& bulges, Vector2 raw, float tol,
                float step, const std::vector<SketchRef>& near, const SnapOptions& o) {
    LineAim out;
    if (chain.empty()) return aimPoint(sk, raw, tol, step, o);
    const Vector2 from = chain.back();
    const int seg = (int)chain.size() - 1;
    const SketchRef me{kNewShape, RefKind::Line, seg};
    auto flatRule = [&](Vector2 to) {  // exactly flat or upright, whatever it was snapped to
        if (dist(from, to) < 1e-4f) return;
        if (std::fabs(to.y - from.y) < 1e-4f) out.rules.push_back(rule(RuleType::Horizontal, {me}));
        else if (std::fabs(to.x - from.x) < 1e-4f) out.rules.push_back(rule(RuleType::Vertical, {me}));
    };

    // the points of the chain itself
    float best = tol;
    for (size_t i = 0; i < chain.size(); i++)
        if (float d = dist(raw, chain[i]); d < best) {
            best = d;
            out.hit = SnapHit{};
            out.hit.kind = SnapHit::Point;
            out.hit.pos = out.to = chain[i];
            out.hit.ref = {kNewShape, RefKind::Point, (int)i};
            out.hit.hasRef = true;
        }
    SnapHit hit = snapToSketch(sk, raw, best, o);
    if (hit.kind == SnapHit::None || hit.kind == SnapHit::Curve) {
        if (out.hit.kind != SnapHit::None) { flatRule(out.to); return out; }
    }
    if (hit.kind != SnapHit::None && hit.kind != SnapHit::Curve) {
        out.hit = hit;
        out.to = hit.pos;
        flatRule(out.to);
        return out;
    }

    // what it could be parallel or square to: the line before it, and those pointed at
    struct Way { Vector2 d; RuleType type; SketchRef with; bool alone; };
    std::vector<Way> ways = {{{1, 0}, RuleType::Horizontal, {}, true}, {{0, 1}, RuleType::Vertical, {}, true}};
    if (seg > 0) {
        float b = seg - 1 < (int)bulges.size() ? bulges[seg - 1] : 0;
        if (std::fabs(b) > 1e-5f) {
            Vector2 t = arcEndTangent(chain[seg - 1], chain[seg], b);
            ways.push_back({t, RuleType::Tangent, {kNewShape, RefKind::Circle, seg - 1}, false});
        } else {
            Vector2 d = Vector2Normalize(sub(chain[seg], chain[seg - 1]));
            ways.push_back({{-d.y, d.x}, RuleType::Perpendicular, {kNewShape, RefKind::Line, seg - 1}, false});
        }
    }
    for (const SketchRef& r : near) {
        Vector2 a, b;
        if (r.kind != RefKind::Line || !refLine(sk, r, a, b) || dist(a, b) < 1e-4f) continue;
        Vector2 d = Vector2Normalize(sub(b, a));
        ways.push_back({d, RuleType::Parallel, r, false});
        ways.push_back({{-d.y, d.x}, RuleType::Perpendicular, r, false});
    }

    const Vector2 v = sub(raw, from);
    const float l = Vector2Length(v);
    if (hit.kind == SnapHit::Curve) {
        out.hit = hit;
        out.to = hit.pos;
        // on a line or circle: also square to it, tangent to it, or flat/upright up to it, when that is near
        SketchEntity e;
        std::vector<std::pair<Vector2, SketchRule>> spots;
        Vector2 a, b, c;
        float r;
        if (hit.hasRef && refLine(sk, hit.ref, a, b) && dist(a, b) > 1e-4f) {
            Vector2 d = Vector2Normalize(sub(b, a)), foot = add(a, mul(d, dot(sub(from, a), d))), q;
            if (dist(foot, from) > tol) spots.push_back({foot, rule(RuleType::Perpendicular, {me, hit.ref})});
            for (const Way& w : ways)
                if (meetLines(from, w.d, a, d, q) && dist(q, from) > tol)
                    spots.push_back({q, w.alone ? rule(w.type, {me}) : rule(w.type, {me, w.with})});
        } else if (hit.hasRef && refCircle(sk, hit.ref, c, r)) {
            Vector2 w = sub(c, from);
            float far = Vector2Length(w);
            if (far > r * 1.001f) {
                float along = std::sqrt(far * far - r * r), turn = std::asin(std::min(1.0f, r / far));
                for (float side : {-1.0f, 1.0f}) {
                    float t = std::atan2(w.y, w.x) + side * turn;
                    spots.push_back({add(from, {along * std::cos(t), along * std::sin(t)}), rule(RuleType::Tangent, {me, hit.ref})});
                }
                for (float side : {-1.0f, 1.0f})  // straight at the middle: square to the circle, no rule for it
                    for (int up = 0; up < 2; up++) {
                        float off = up ? from.x - c.x : from.y - c.y;
                        if (std::fabs(off) >= r) continue;
                        float half = side * std::sqrt(r * r - off * off);
                        spots.push_back({up ? Vector2{from.x, c.y + half} : Vector2{c.x + half, from.y}, rule(up ? RuleType::Vertical : RuleType::Horizontal, {me})});
                    }
            }
        }
        float near2 = tol * 0.8f;
        for (const auto& [q, r2] : spots)
            if (float d = dist(q, raw); d < near2) { near2 = d; out.to = out.hit.pos = q; out.rules = {r2}; }
        if (out.rules.empty()) flatRule(out.to);
        return out;
    }

    // free: does it point one of those ways?
    const Way* way = nullptr;
    float bestOff = std::min(tol * 1.2f, l * 0.07f);
    // Flat and upright also catch a line that is still short, where a few pixels are many degrees: else the grid pulls it askew.
    const float shortOff = std::max(bestOff, std::min({l * 0.3f, tol * 0.5f, std::max(step * 0.5f, tol * 0.3f)}));
    for (const Way& w : ways) {
        if (w.type == RuleType::Tangent && dot(v, w.d) < 0) continue;  // back along the arc
        float off = std::fabs(cross(w.d, v));
        if (off < (w.alone && !way ? shortOff : bestOff) - 1e-5f) { bestOff = off; way = &w; }
    }
    std::vector<Vector2> pts = linePoints(sk, o);
    pts.insert(pts.end(), chain.begin(), chain.end() - 1);
    if (!way) {
        LineAim p = aimPoint(sk, raw, tol, step, o);
        // in line with a point drawn earlier in this chain
        Vector2 with;
        std::vector<Vector2> mine(chain.begin(), chain.end() - 1);
        for (bool sameX : {true, false}) {
            if (!inLine(mine, raw, tol * 0.5f, sameX, with)) continue;
            (sameX ? p.to.x : p.to.y) = sameX ? with.x : with.y;
            p.guides.erase(std::remove_if(p.guides.begin(), p.guides.end(), [&](const auto& g) { return std::fabs(sameX ? g.first.x - g.second.x : g.first.y - g.second.y) < 1e-5f; }), p.guides.end());
            p.guides.push_back({with, p.to});
        }
        for (auto& g : p.guides) g.second = p.to;
        p.rules.clear();
        out = p;
        flatRule(out.to);
        return out;
    }
    float along = dot(v, way->d);
    Vector2 to = add(from, mul(way->d, along)), with;
    // where along it: level with another point, or a whole step
    bool lined = false;
    for (bool sameX : {true, false}) {
        float part = sameX ? way->d.x : way->d.y;
        if (lined || std::fabs(part) < 0.05f || !inLine(pts, to, tol * 0.5f, sameX, with)) continue;
        along = ((sameX ? with.x : with.y) - (sameX ? from.x : from.y)) / part;
        if (std::fabs(along) < tol) continue;
        to = add(from, mul(way->d, along));
        out.guides.push_back({with, to});
        lined = true;
    }
    if (!lined && step > 0) {
        if (way->alone) {  // flat or upright: stop on the grid
            if (way->type == RuleType::Horizontal) to.x = std::round(to.x / step) * step;
            else to.y = std::round(to.y / step) * step;
        } else {
            to = add(from, mul(way->d, std::round(along / step) * step));
        }
    }
    if (way->type == RuleType::Horizontal) to.y = from.y;
    if (way->type == RuleType::Vertical) to.x = from.x;
    out.to = to;
    if (dist(from, to) > 1e-4f) out.rules.push_back(way->alone ? rule(way->type, {me}) : rule(way->type, {me, way->with}));
    return out;
}

// ---------------------------------------------------------------------------
// Rules for a new shape
// ---------------------------------------------------------------------------
int joinShape(Feature& sk, int id, const std::vector<SnapHit>& hits, std::vector<SketchRule> rules) {
    const Shape* s = shapeOf(sk, id);
    if (!s) return 0;
    std::vector<SketchRule> want;
    std::vector<Vector2> key = shapeKeyPoints(*s);
    const bool chain = s->type == ShapeType::Polyline;
    for (int i = 0; i < (int)key.size(); i++) {
        SketchRef mine{id, RefKind::Point, i};
        const SnapHit* hit = nullptr;
        for (const SnapHit& h : hits)
            if (h.kind != SnapHit::None && dist(h.pos, key[i]) < 1e-4f) hit = &h;
        // ends and corners that sit exactly on another point (also without a snap: typed in, or on the grid)
        bool end = !(s->type == ShapeType::Rect && i == 4) && !(chain && key.size() > 2 && i > 0 && i + 1 < (int)key.size());
        if (hit || end) {
            if (Vector2Length(key[i]) < 1e-4f) { want.push_back(rule(RuleType::Coincident, {mine, {0, RefKind::Origin, 0}})); continue; }
            bool joined = false;
            for (const Shape& o : sk.shapes) {
                if (joined || o.id == id) continue;
                std::vector<Vector2> k = shapeKeyPoints(o);
                for (int j = 0; j < (int)k.size() && !joined; j++)
                    if (dist(k[j], key[i]) < 1e-4f) {
                        want.push_back(rule(RuleType::Coincident, {mine, {o.id, RefKind::Point, j}}));
                        joined = true;
                    }
            }
            if (joined) continue;
        }
        if (!hit) continue;
        auto on = [&](const SketchRef& r) {
            if (r.shape == id || r.shape == kNewShape) return;
            if (r.kind == RefKind::Line) want.push_back(rule(RuleType::PointOnLine, {mine, r}));
            if (r.kind == RefKind::Circle) want.push_back(rule(RuleType::PointOnCircle, {mine, r}));
        };
        if (hit->kind == SnapHit::Centre && hit->hasRef && hit->ref.kind == RefKind::Circle && s->type == ShapeType::Circle)
            want.push_back(rule(RuleType::Concentric, {{id, RefKind::Circle, 0}, hit->ref}));
        else if (hit->kind == SnapHit::Middle && hit->hasRef && hit->ref.shape != id) want.push_back(rule(RuleType::Midpoint, {mine, hit->ref}));
        else if (hit->kind == SnapHit::Curve || hit->kind == SnapHit::Quarter || hit->kind == SnapHit::Cross) {
            if (hit->hasRef) on(hit->ref);
            const Shape* round = hit->kind == SnapHit::Quarter && hit->hasRef && hit->ref.shape != id ? shapeOf(sk, hit->ref.shape) : nullptr;
            if (round && round->type == ShapeType::Circle)  // straight above, below or beside the middle: it stays there, and doesn't slide along
                want.push_back(rule(std::fabs(key[i].x - round->pos.x) < std::fabs(key[i].y - round->pos.y) ? RuleType::Vertical : RuleType::Horizontal, {mine, {round->id, RefKind::Point, 0}}));
            if (hit->hasRef2) on(hit->ref2);
        }
    }
    int points = (int)key.size();
    for (SketchRule r : rules) {
        for (SketchRef& f : r.refs)
            if (f.shape == kNewShape && f.kind != RefKind::Origin && f.kind != RefKind::AxisX && f.kind != RefKind::AxisY) {
                f.shape = id;
                if (f.kind == RefKind::Point && points > 0) f.index %= points;  // the last point of a closed chain is the first
            }
        want.push_back(r);
    }
    int added = 0;
    for (SketchRule& r : want)
        if (addSketchRule(sk, r) == RuleFit::Good) added++;
    return added;
}

void carryRules(const Feature& before, Feature& sk, int id, const std::vector<int>& now) {
    const Shape* old = shapeOf(before, id);
    if (!old) return;
    for (Shape& s : sk.shapes)  // cut or bent: it is no longer the edge of the part it was tied to
        if (std::find(now.begin(), now.end(), s.id) != now.end()) { s.link.clear(); s.borrowed = s.section = false; }
    std::vector<SketchEntity> was = sketchEntities(before), is;
    for (const SketchEntity& e : sketchEntities(sk))
        if (std::find(now.begin(), now.end(), e.ref.shape) != now.end()) is.push_back(e);
    // the same thing in the new shapes. whole: also the same ends (for lengths and middles).
    // anyWay: it doesn't matter which end of the line comes first
    auto find = [&](const SketchRef& r, bool whole, bool anyWay, SketchRef& out) {
        const SketchEntity* e = nullptr;
        for (const SketchEntity& w : was)
            if (w.ref == r) e = &w;
        if (!e) return false;
        float best = 1e-3f;
        bool found = false;
        for (const SketchEntity& n : is) {
            if (r.kind == RefKind::Point && n.ref.kind == RefKind::Point && dist(n.a, e->a) < best) { out = n.ref; best = dist(n.a, e->a); found = true; }
            if (r.kind == RefKind::Circle && n.ref.kind == RefKind::Circle && !found && dist(n.a, e->a) < 1e-2f && std::fabs(n.r - e->r) < 1e-2f) { out = n.ref; found = true; }
            if (r.kind == RefKind::Line && n.ref.kind == RefKind::Line) {
                Vector2 d = sub(e->b, e->a);
                float l = Vector2Length(d);
                if (l < 1e-6f) continue;
                d = mul(d, 1 / l);
                if (std::fabs(cross(d, sub(n.a, e->a))) > 1e-3f || std::fabs(cross(d, sub(n.b, e->a))) > 1e-3f ) continue;
                bool turned = dot(d, sub(n.b, n.a)) < 0;
                if (turned && !anyWay) continue;
                Vector2 na = turned ? n.b : n.a, nb = turned ? n.a : n.b;
                if (whole && (dist(na, e->a) > 1e-3f || dist(nb, e->b) > 1e-3f)) continue;
                float shared = std::min(dot(sub(nb, e->a), d), l) - std::max(dot(sub(na, e->a), d), 0.0f);
                if (shared > best) { best = shared; out = n.ref; found = true; }
            }
        }
        if (!found && r.kind == RefKind::Point && isCentre(*old, r.index))  // the middle of a circle that is an arc now
            for (const SketchEntity& n : is)
                if (!found && n.ref.kind == RefKind::Circle && dist(n.a, e->a) < 1e-2f) { out = n.ref; found = true; }
        return found;
    };
    std::vector<SketchRule> kept;
    for (SketchRule r : before.rules) {
        bool ok = true, mine = false;
        bool whole = r.type == RuleType::Offset || r.type == RuleType::Midpoint || r.type == RuleType::Equal || (r.refs.size() == 1 && r.type != RuleType::Horizontal && r.type != RuleType::Vertical);
        bool anyWay = r.type != RuleType::Angle && r.type != RuleType::Tangent && r.type != RuleType::Offset && !(ruleHasValue(r.type) && r.refs.size() > 1);
        for (SketchRef& f : r.refs) {
            if (f.kind != RefKind::Point && f.kind != RefKind::Line && f.kind != RefKind::Circle) continue;
            if (f.shape != id) continue;
            mine = true;
            SketchRef to;
            ok = ok && !(r.type == RuleType::Offset && &f == &r.refs[0]) && find(f, whole, anyWay, to);  // (an offset that was cut is on its own)
            if (ok) f = to;
        }
        if (ok && mine && !ruleAccepts(r.type, r.refs)) ok = false;
        if (ok) kept.push_back(r);
    }
    sk.rules = kept;
}

std::vector<int> connectedShapes(const Feature& sk, int id) {
    std::vector<int> out{id};
    auto ends = [](const Shape& s) {
        std::vector<Vector2> e;
        if (s.type == ShapeType::Polyline && !shapeClosed(s) && !s.pts.empty()) e = {s.pts.front(), s.pts.back()};
        return e;
    };
    for (size_t i = 0; i < out.size(); i++) {
        const Shape* s = shapeOf(sk, out[i]);
        if (!s) continue;
        std::vector<Vector2> mine = ends(*s);
        for (const Shape& o : sk.shapes) {
            if (std::find(out.begin(), out.end(), o.id) != out.end()) continue;
            bool meets = false;
            for (Vector2 a : mine)
                for (Vector2 b : ends(o)) meets = meets || dist(a, b) < 1e-3f;
            if (meets) out.push_back(o.id);
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Dimensions
// ---------------------------------------------------------------------------
namespace {

bool isLine(const SketchRef& r) { return r.kind == RefKind::Line || r.kind == RefKind::AxisX || r.kind == RefKind::AxisY; }

// The two ends of what a distance measures, with circles counted from their middles.
bool middles(const Feature& sk, const SketchRule& r, Vector2& a, Vector2& b) {
    Vector2 p, q;
    if (r.type == RuleType::Offset) {  // from the middle of the first line straight across, or out from the arc
        float rad, was;
        if (r.refs.size() < 2) return false;
        if (refLine(sk, r.refs[1], p, q) && refLine(sk, r.refs[0], a, b)) {
            const Vector2 d = Vector2Normalize(sub(q, p)), m = mul(add(a, b), 0.5f);
            b = m;
            a = add(p, mul(d, dot(sub(m, p), d)));
            return true;
        }
        if (!refCircle(sk, r.refs[1], p, was) || !refCircle(sk, r.refs[0], q, rad)) return false;
        Vector2 way{0.7071f, 0.7071f};
        const Shape* s = shapeOf(sk, r.refs[0].shape);
        if (s && s->type == ShapeType::Polyline && r.refs[0].index < (int)s->bulges.size())
            if (const Polygon2 arc = arcPoints(s->pts[r.refs[0].index], s->pts[(r.refs[0].index + 1) % s->pts.size()], s->bulges[r.refs[0].index]); !arc.empty()) way = Vector2Normalize(sub(arc[(arc.size() - 1) / 2], q));
        if (s && s->type == ShapeType::Slot) way = Vector2Normalize(sub(s->pos, s->pos2));
        a = add(p, mul(way, was));
        b = add(q, mul(way, rad));
        return true;
    }
    if (r.refs.size() == 1) return refLine(sk, r.refs[0], a, b);
    if (r.refs.size() != 2) return false;
    if (!isLine(r.refs[0]) && !isLine(r.refs[1])) return refPoint(sk, r.refs[0], a) && refPoint(sk, r.refs[1], b);
    if (!isLine(r.refs[1])) return false;
    if (isLine(r.refs[0])) {  // two lines: from the middle of the second straight across to the first
        if (!refLine(sk, r.refs[0], a, b) || !refLine(sk, r.refs[1], p, q)) return false;
        Vector2 m = mul(add(p, q), 0.5f), d = Vector2Normalize(sub(b, a));
        b = m;
        a = add(a, mul(d, dot(sub(m, a), d)));
        return true;
    }
    if (!refPoint(sk, r.refs[0], a) || !refLine(sk, r.refs[1], p, q)) return false;
    Vector2 d = Vector2Normalize(sub(q, p));
    b = add(p, mul(d, dot(sub(a, p), d)));
    return true;
}

// The two ends of what a distance measures.
bool measured(const Feature& sk, const SketchRule& r, Vector2& a, Vector2& b) {
    if (!middles(sk, r, a, b)) return false;
    if (r.across) b = add(a, mul(sub(b, a), 2));  // to the other side of the line
    if (!r.rim[0] && !r.rim[1]) return true;
    Vector2 d = r.type == RuleType::HDistance ? Vector2{b.x < a.x ? -1.0f : 1.0f, 0} : r.type == RuleType::VDistance ? Vector2{0, b.y < a.y ? -1.0f : 1.0f} : Vector2Normalize(sub(b, a));
    Vector2 c;
    float rad;
    if (r.rim[0] && refCircle(sk, r.refs[0], c, rad)) a = add(a, mul(d, -r.rim[0] * rad));
    if (r.rim[1] && r.refs.size() > 1 && refCircle(sk, r.refs[1], c, rad)) b = add(b, mul(d, r.rim[1] * rad));
    return true;
}

// Two lines: where they meet, and which way each goes from there.
bool corner(const Feature& sk, const SketchRule& r, Vector2& at, Vector2& u, Vector2& v) {
    Vector2 a, b, c, d;
    if (r.refs.size() != 2 || !refLine(sk, r.refs[0], a, b) || !refLine(sk, r.refs[1], c, d)) return false;
    u = Vector2Normalize(sub(b, a));
    v = Vector2Normalize(sub(d, c));
    return meetLines(a, u, c, v, at);
}

}  // namespace

void placeDimension(const Feature& sk, SketchRule& r, Vector2 mouse) {
    r.labelOffset = {0, 0};
    Vector2 a, b;
    if (r.type == RuleType::Distance || r.type == RuleType::HDistance || r.type == RuleType::VDistance) {
        r.across = false;
        auto centreLine = [&](const SketchRef& f) {
            const Shape* s = shapeOf(sk, f.shape);
            return f.kind == RefKind::AxisX || f.kind == RefKind::AxisY || (f.kind == RefKind::Line && s && s->construction);
        };
        if (r.refs.size() == 2 && isLine(r.refs[1]) && centreLine(r.refs[0]) && !centreLine(r.refs[1])) std::swap(r.refs[0], r.refs[1]);
        if (!measured(sk, r, a, b)) return;
        bool lines = false;
        for (const SketchRef& f : r.refs) lines = lines || (r.refs.size() == 2 && isLine(f));
        r.type = RuleType::Distance;
        // beside the box around the two points: upright. Above or below it: flat. Anywhere else: straight across.
        float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
        float slack = std::max(x1 - x0, y1 - y0) * 0.02f;
        if (!lines && x1 - x0 > slack && y1 - y0 > slack) {
            bool inX = mouse.x > x0 && mouse.x < x1, inY = mouse.y > y0 && mouse.y < y1;
            if (inX && !inY) r.type = RuleType::HDistance;
            if (inY && !inX) r.type = RuleType::VDistance;
        } else if (!lines && r.refs.size() == 2 && std::min(x1 - x0, y1 - y0) > 1e-3f) {
            // Almost on a line across or up: they are meant to be. Straight across, a new number would swing one round the other.
            r.type = x1 - x0 > y1 - y0 ? RuleType::HDistance : RuleType::VDistance;
        }
        // The number on the other side of an axis or a helper line: what is meant is the diameter round it
        if (r.refs.size() == 2 && centreLine(r.refs[1]) && !centreLine(r.refs[0]) && !r.rim[0] && dist(a, b) > 1e-4f) {
            r.across = dot(sub(mouse, b), sub(b, a)) > 0;
            if (r.across) measured(sk, r, a, b);
        }
        r.labelOffset = sub(mouse, mul(add(a, b), 0.5f));
    } else if (r.type == RuleType::Angle) {
        Vector2 at, u, v;
        if (!corner(sk, r, at, u, v)) return;
        Vector2 w = sub(mouse, at);
        float k = cross(u, v), p = cross(w, v) / k, q = cross(u, w) / k;  // mouse = at + p u + q v
        r.flag = (p >= 0) == (q >= 0) ? 1 : 2;
        r.labelOffset = w;
    } else if (r.type == RuleType::Diameter || r.type == RuleType::Radius) {
        Vector2 c;
        float rad;
        if (refCircle(sk, r.refs[0], c, rad)) r.labelOffset = sub(mouse, c);
    }
    orientRule(sk, r);
}

DimensionPicture pictureOf(const Feature& sk, const SketchRule& r, float away) {
    DimensionPicture out;
    bool own = r.labelOffset.x != 0 || r.labelOffset.y != 0;
    Vector2 a, b;
    if (r.type == RuleType::Distance || r.type == RuleType::HDistance || r.type == RuleType::VDistance || r.type == RuleType::Offset) {
        if (!measured(sk, r, a, b)) return out;
        Vector2 d = r.type == RuleType::HDistance ? Vector2{1, 0} : r.type == RuleType::VDistance ? Vector2{0, 1} : Vector2Normalize(sub(b, a));
        if (Vector2Length(d) < 0.5f) return out;
        Vector2 n = {-d.y, d.x};
        out.anchor = mul(add(a, b), 0.5f);
        if (own) {
            out.label = add(out.anchor, r.labelOffset);
        } else {
            bool between = r.type == RuleType::Offset || (r.refs.size() == 2 && (isLine(r.refs[0]) || isLine(r.refs[1])));
            // outside the shape it belongs to; the distance to a line sits right on the way across
            Vector2 mid{};
            const Shape* s = shapeOf(sk, r.refs[0].shape);
            std::vector<Vector2> k = s ? shapeKeyPoints(*s) : std::vector<Vector2>{};
            for (Vector2 p : k) mid = add(mid, mul(p, 1.0f / k.size()));
            float side = dot(n, sub(mid, out.anchor));
            float clear = away + std::fabs(dot(sub(b, a), n)) / 2;
            out.label = between ? out.anchor : add(out.anchor, mul(n, side > 1e-3f ? -clear : clear));
        }
        out.a = add(a, mul(n, dot(sub(out.label, a), n)));
        out.b = add(b, mul(n, dot(sub(out.label, b), n)));
        for (auto [p, q] : {std::pair{a, out.a}, std::pair{b, out.b}}) {
            float l = dist(p, q);
            if (l > 1e-4f) out.thin.push_back({p, add(q, mul(sub(q, p), away * 0.2f / l))});
        }
        out.ok = true;
    } else if (r.type == RuleType::Angle) {
        Vector2 u, v;
        if (!corner(sk, r, out.centre, u, v)) return out;
        out.anchor = out.centre;
        if (std::abs(r.flag) == 2) u = Vector2Negate(u);
        // from u to v the short way; the number may sit in the corner opposite
        if (own && dot(add(u, v), r.labelOffset) < 0) { u = Vector2Negate(u); v = Vector2Negate(v); }
        out.arc = true;
        out.from = std::atan2(u.y, u.x);
        out.sweep = std::atan2(cross(u, v), dot(u, v));
        out.radius = own ? Vector2Length(r.labelOffset) : away * 2;
        float mid = out.from + out.sweep / 2;
        out.label = own ? add(out.centre, r.labelOffset) : add(out.centre, {out.radius * std::cos(mid), out.radius * std::sin(mid)});
        out.a = add(out.centre, mul(u, out.radius));
        out.b = add(out.centre, mul(v, out.radius));
        // from the ends of the lines out to the arc, where they don't reach it
        for (int i = 0; i < 2; i++) {
            Vector2 p, q, w = i ? v : u;
            if (r.refs[i].kind != RefKind::Line || !refLine(sk, r.refs[i], p, q)) continue;
            float s = dot(sub(p, out.centre), w), t = dot(sub(q, out.centre), w);
            float lo = std::min(s, t), hi = std::max(s, t), at = hi < out.radius ? hi : lo > out.radius ? lo : out.radius;
            if (std::fabs(at - out.radius) > 1e-3f) out.thin.push_back({add(out.centre, mul(w, at)), add(out.centre, mul(w, out.radius + (at < out.radius ? away * 0.2f : 0)))});
        }
        out.ok = true;
    } else if (r.type == RuleType::Diameter || r.type == RuleType::Radius) {
        Vector2 c;
        float rad;
        if (r.refs.empty() || !refCircle(sk, r.refs[0], c, rad)) return out;
        out.anchor = c;
        // circles round one middle: each number at its own angle, or they lie on top of each other
        int before = 0;
        for (const SketchRule& o : sk.rules) {
            if (o.refs.empty()) continue;
            if (o.refs[0] == r.refs[0]) break;
            Vector2 oc;
            float orad;
            if ((o.type == RuleType::Diameter || o.type == RuleType::Radius) && o.labelOffset.x == 0 && o.labelOffset.y == 0 && refCircle(sk, o.refs[0], oc, orad) && dist(c, oc) < away) before++;
        }
        const float at = (45 - 33 * (float)(before % 10)) * DEG2RAD;
        Vector2 dir = own ? Vector2Normalize(r.labelOffset) : Vector2{std::cos(at), std::sin(at)};
        if (Vector2Length(dir) < 0.5f) dir = {1, 0};
        out.label = own ? add(c, r.labelOffset) : add(c, mul(dir, rad + away));
        if (!own && r.refs[0].shape != 0)  // an arc: point at the piece that is drawn
            if (const Shape* s = shapeOf(sk, r.refs[0].shape); s && s->type == ShapeType::Polyline && r.refs[0].index < (int)s->bulges.size()) {
                Polygon2 arc = arcPoints(s->pts[r.refs[0].index], s->pts[(r.refs[0].index + 1) % s->pts.size()], s->bulges[r.refs[0].index]);
                if (!arc.empty()) {
                    dir = Vector2Normalize(sub(arc[(arc.size() - 1) / 2], c));
                    out.label = add(c, mul(dir, rad + away));
                }
            }
        out.b = add(c, mul(dir, rad));
        out.a = r.type == RuleType::Diameter ? sub(c, mul(dir, rad)) : c;
        out.arrowA = r.type == RuleType::Diameter;
        if (dist(out.label, c) > rad) out.thin.push_back({out.b, out.label});
        out.ok = true;
    }
    return out;
}
