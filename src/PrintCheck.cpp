// The print check (see Printing.h): walks over the finished part and looks for what a printer has trouble with.

#include "Printing.h"
#include "raymath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <unordered_map>

namespace print {

namespace {

std::string mm(double v) {
    const double r = v < 1 ? std::round(v * 100) / 100 : v < 10 ? std::round(v * 10) / 10 : std::round(v);
    return std::string(TextFormat("%g", r)) + " mm";
}

double areaOf(const Triangle3& t) { return Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2; }

// One body's triangles and which of them lie side by side
struct Skin {
    const BuildResult&              r;
    size_t                          first, end;
    float                           bed = 1e30f, top = -1e30f;
    Vector3                         lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    std::vector<std::array<int, 3>> beside;  // the triangle across a-b, b-c, c-a (from `first`), -1 = none

    Skin(const BuildResult& result, size_t from, size_t to) : r(result), first(from), end(to), beside(to - from, {-1, -1, -1}) {
        struct Hash { size_t operator()(const std::array<int, 3>& k) const { return ((size_t)k[0] * 73856093u) ^ ((size_t)k[1] * 19349663u) ^ ((size_t)k[2] * 83492791u); } };
        std::unordered_map<std::array<int, 3>, int, Hash> number;
        std::vector<std::array<int, 3>> corners(end - first);
        for (size_t t = first; t < end; t++) {
            const Vector3 p[3] = {r.tris[t].a, r.tris[t].b, r.tris[t].c};
            for (int k = 0; k < 3; k++) {
                lo = Vector3Min(lo, p[k]);
                hi = Vector3Max(hi, p[k]);
                const std::array<int, 3> at = {(int)std::lround(p[k].x * 2000), (int)std::lround(p[k].y * 2000), (int)std::lround(p[k].z * 2000)};
                corners[t - first][k] = number.emplace(at, (int)number.size()).first->second;
            }
        }
        bed = lo.y;
        top = hi.y;
        std::unordered_map<uint64_t, std::pair<int, int>> open;
        for (int t = 0; t < (int)corners.size(); t++)
            for (int k = 0; k < 3; k++) {
                const uint64_t a = (uint32_t)corners[t][k], b = (uint32_t)corners[t][(k + 1) % 3];
                if (a == b) continue;
                if (auto it = open.find(b << 32 | a); it != open.end()) {
                    beside[t][k] = it->second.first;
                    beside[it->second.first][it->second.second] = t;
                    open.erase(it);
                } else open[a << 32 | b] = {t, k};
            }
    }
    const Triangle3& tri(int t) const { return r.tris[first + t]; }
    int maker(int t) const { return first + t < r.triFeature.size() ? r.triFeature[first + t] : -1; }

    // Lumps of triangles that hang together
    std::vector<std::vector<int>> lumps(const std::function<bool(int)>& in) const {
        std::vector<char> todo(beside.size());
        for (size_t t = 0; t < todo.size(); t++) todo[t] = in((int)t);
        std::vector<std::vector<int>> out;
        for (size_t t = 0; t < todo.size(); t++) {
            if (!todo[t]) continue;
            out.push_back({(int)t});
            todo[t] = 0;
            std::vector<int>& list = out.back();
            for (size_t i = 0; i < list.size(); i++)
                for (int o : beside[list[i]]) if (o >= 0 && todo[o]) { todo[o] = 0; list.push_back(o); }
        }
        return out;
    }
    // The step that made most of these
    int mostly(const std::vector<int>& list) const {
        std::map<int, double> area;
        for (int t : list) area[maker(t)] += areaOf(tri(t));
        int best = -1;
        double most = 0;
        for (const auto& [f, a] : area) if (f >= 0 && a > most) { most = a; best = f; }
        return best;
    }
};

// What hangs in the air: which part of an overhang can't be bridged, and how far it is from what holds it
struct Hanging {
    double  bad = 0;       // mm2, seen from above
    double  span = 0;      // the longest bridge it needs, where both ends are held
    double  out = 0;       // how far it sticks out, where only one side is held
    bool    loose = true;  // nothing holds it at all
    bool    flat = true;
    Vector3 at{0, 0, 0};
    std::vector<std::pair<Vector3, Vector3>> inside;  // the edges where a wall under it turns out into it
};

Hanging hanging(const Skin& s, const std::vector<int>& lump, const std::vector<char>& over, float bridge) {
    Hanging h;
    struct Side { Vector2 a, b; bool held; };
    std::vector<Side> sides;
    Vector2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    double level = 0, sum = 0;
    for (int t : lump) {
        const Triangle3& q = s.tri(t);
        const Vector3 p[3] = {q.a, q.b, q.c};
        const double area = areaOf(q);
        if (area > 1e-4 && q.normal.y > -0.999f) h.flat = false;
        for (int k = 0; k < 3; k++) {
            lo = Vector2Min(lo, {p[k].x, p[k].z});
            hi = Vector2Max(hi, {p[k].x, p[k].z});
            level += p[k].y * area / 3;
            const int o = s.beside[t][k];
            if (o >= 0 && over[o]) continue;
            const Vector3 a = p[k], b = p[(k + 1) % 3];
            bool held = std::max(a.y, b.y) < s.bed + 0.02f;
            if (o >= 0 && !held) {
                const Triangle3& n = s.tri(o);
                const float mid = (a.y + b.y) / 2;
                held = std::min({n.a.y, n.b.y, n.c.y}) < std::min(a.y, b.y) - 1e-3f && (n.a.y + n.b.y + n.c.y) / 3 < mid - 1e-4f;
                // the corner between a wall and what sticks out of it: a bevel fits in there
                if (held && h.flat && std::fabs(n.normal.y) < 0.1f && Vector3Distance(a, b) > 0.05f) h.inside.push_back({a, b});
            }
            h.loose = h.loose && !held;
            sides.push_back({{a.x, a.z}, {b.x, b.z}, held});
        }
        sum += area;
    }
    level /= std::max(sum, 1e-9);
    const float wide = std::max(hi.x - lo.x, hi.y - lo.y), step = std::max(0.2f, wide / 28);
    const float limit = h.flat ? bridge : bridge / 2;  // the round top of a hole sags sooner than a flat ceiling
    // Points all over it, seen from above: how far to its edge each way, and is there something to hold on to?
    std::map<std::pair<int, int>, Vector3> cells;
    for (int t : lump) {
        const Triangle3& q = s.tri(t);
        const Vector2 a{q.a.x, q.a.z}, b{q.b.x, q.b.z}, c{q.c.x, q.c.z};
        const float det = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (std::fabs(det) < 1e-9f) continue;
        const Vector2 l = Vector2Min(a, Vector2Min(b, c)), m = Vector2Max(a, Vector2Max(b, c));
        for (int i = (int)std::ceil((l.x - lo.x) / step - 0.5f); i <= (int)std::floor((m.x - lo.x) / step - 0.5f); i++)
            for (int j = (int)std::ceil((l.y - lo.y) / step - 0.5f); j <= (int)std::floor((m.y - lo.y) / step - 0.5f); j++) {
                const Vector2 p{lo.x + (i + 0.5f) * step, lo.y + (j + 0.5f) * step};
                const float u = ((p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y)) / det, v = ((b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y)) / det;
                if (u < 0 || v < 0 || u + v > 1) continue;
                cells[{i, j}] = {p.x, q.a.y + u * (q.b.y - q.a.y) + v * (q.c.y - q.a.y), p.y};
            }
    }
    double worst = -1, off = 1e9;
    for (const auto& [ij, p] : cells) {
        constexpr int kWays = 16;
        double far[kWays];
        bool   held[kWays];
        for (int k = 0; k < kWays; k++) {
            const float a = 2 * PI * (k + 0.03f) / kWays;  // (a hair turned, so that it doesn't run exactly through corners)
            const Vector2 d{std::cos(a), std::sin(a)};
            far[k] = 1e9;
            held[k] = false;
            for (const Side& e : sides) {
                const Vector2 u = Vector2Subtract(e.b, e.a), w{e.a.x - p.x, e.a.y - p.z};
                const float det = d.x * u.y - d.y * u.x;
                if (std::fabs(det) < 1e-9f) continue;
                const float along = (w.x * u.y - w.y * u.x) / det, on = (w.x * d.y - w.y * d.x) / det;
                if (along >= 0 && on >= -1e-4f && on <= 1.0001f && along < far[k]) { far[k] = along; held[k] = e.held; }
            }
        }
        double span = 1e9, out = 1e9;
        for (int k = 0; k < kWays; k++) {
            if (held[k]) out = std::min(out, far[k]);
            if (held[k] && held[(k + kWays / 2) % kWays]) span = std::min(span, far[k] + far[(k + kWays / 2) % kWays]);
        }
        if (span <= limit || out <= 0.6) continue;
        h.bad += step * step;
        const double far0 = out < 1e8 ? out : 1e6 - Vector2Distance({p.x, p.z}, Vector2Scale(Vector2Add(lo, hi), 0.5f));  // (held by nothing: its middle)
        if (span < 1e8) h.span = std::max(h.span, span);
        else if (out < 1e8) h.out = std::max(h.out, out);
        const double aside = Vector2Distance({p.x, p.z}, Vector2Scale(Vector2Add(lo, hi), 0.5f));  // of many that are as bad, the one in the middle
        if (far0 > worst + 0.05 || (far0 > worst - 0.05 && aside < off)) { worst = std::max(worst, far0); off = aside; h.at = p; }
    }
    if (h.out > 0) h.out += step / 2;
    return h;
}

}  // namespace

std::vector<Issue> check(const Document& doc, const BuildResult& r, const Rules& rules, const std::set<int>& skip) {
    std::vector<Issue> found;
    std::vector<int> across;
    const std::vector<float> thick = wallThickness(r, std::max(1.0f, rules.wall * 1.5f), &across);
    auto nameOf = [&](int id) { const Feature* f = doc.find(id); return f ? f->name : std::string(); };
    auto reachOf = [&](const std::vector<size_t>& tris) {
        Vector3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (size_t t : tris) for (Vector3 p : {r.tris[t].a, r.tris[t].b, r.tris[t].c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
        return tris.empty() ? 5.0f : std::max(1.0f, Vector3Distance(lo, hi) / 2);
    };
    // The same step gets one line, however many spots it makes
    auto add = [&](Issue i) {
        if (i.fix != Fix::None && i.fix != Fix::Chamfer && i.fix != Fix::Edit)
            for (Issue& o : found)
                if (o.kind == i.kind && o.fix == i.fix && o.body == i.body && o.feature == i.feature && o.other == i.other) {
                    if (i.size > o.size) { o.at = i.at; o.out = i.out; o.what = i.what; o.advice = i.advice; o.reach = i.reach; }
                    o.size += i.size;
                    o.tris.insert(o.tris.end(), i.tris.begin(), i.tris.end());
                    return;
                }
        found.push_back(std::move(i));
    };
    for (size_t b = 0; b < r.bodyIds.size(); b++) {
        const int id = r.bodyIds[b];
        if (skip.count(id) || r.bodyTris[b].first >= r.bodyTris[b].second) continue;
        const Skin s(r, r.bodyTris[b].first, r.bodyTris[b].second);
        const std::string body = doc.bodyName(id);
        const Vector3 size = Vector3Subtract(s.hi, s.lo), middle = Vector3Scale(Vector3Add(s.lo, s.hi), 0.5f);
        double supportNow = 0, supportBest = 0;
        const Vector3 down = bestWayDown(r, id, rules.angle, supportNow, supportBest);
        const bool canTurn = down.y > -0.999f;

        // 1. Bigger than the printer
        const float a = std::max(size.x, size.z), c = std::min(size.x, size.z), bedA = std::max(rules.bedX, rules.bedY), bedC = std::min(rules.bedX, rules.bedY);
        if (a > bedA + 0.01f || c > bedC + 0.01f || size.y > rules.bedZ + 0.01f) {
            float is[3] = {size.x, size.y, size.z}, can[3] = {rules.bedX, rules.bedY, rules.bedZ};
            std::sort(is, is + 3);
            std::sort(can, can + 3);
            const bool turned = is[0] <= can[0] && is[1] <= can[1] && is[2] <= can[2];
            Issue i;
            i.kind = Trouble::TooBig;
            i.fix = turned ? Fix::None : Fix::CutInTwo;
            i.body = id;
            i.what = body + " is " + mm(size.x) + " x " + mm(size.z) + " x " + mm(size.y) + ": too big for the printer";
            i.advice = turned ? "It fits when it is laid down another way: use Lay flat on face." : "Cut it in two, with pegs that line the halves up.";
            i.size = (double)size.x * size.z;
            i.at = middle;
            i.reach = Vector3Length(size) / 2;
            found.push_back(i);
        }

        // 2. Nothing under it
        std::vector<char> over(s.beside.size());
        for (size_t t = 0; t < over.size(); t++) over[t] = isOverhang(s.tri((int)t), rules.angle, s.bed);
        for (const std::vector<int>& lump : s.lumps([&](int t) { return over[t]; })) {
            double area = 0;
            for (int t : lump) area += areaOf(s.tri(t)) * -s.tri(t).normal.y;
            if (area < 1.5) continue;
            const Hanging h = hanging(s, lump, over, rules.bridge);
            if (h.bad < 1.5) continue;
            Issue i;
            i.kind = Trouble::Overhang;
            i.body = id;
            i.feature = s.mostly(lump);
            i.size = h.bad;
            i.at = h.at;
            i.out = {0, -1, 0};
            for (int t : lump) i.tris.push_back(s.first + t);
            i.reach = reachOf(i.tris);
            i.hold = h.inside;
            float low = 1e30f;
            for (int t : lump) low = std::min({low, s.tri(t).a.y, s.tri(t).b.y, s.tri(t).c.y});
            const bool onBed = low < s.bed + 0.02f;
            const Feature* f = doc.find(i.feature);
            const std::string name = f ? f->name : body;
            const Feature* sk = f ? doc.find(f->sketchId) : nullptr;
            const auto plane = sk ? r.sketchPlanes.find(sk->id) : r.sketchPlanes.end();
            const Vector3 n = plane != r.sketchPlanes.end() ? plane->second.n : sk ? sk->plane.n : Vector3{0, 1, 0};
            if (f && f->type == FeatureType::Hole && !h.flat && !holeThreaded(*f) && !f->holeRoof && std::fabs(n.y) < 0.8f) {
                i.fix = Fix::Teardrop;
                i.what = "The roof of " + name + " will sag: the hole lies on its side";
                i.advice = "A teardrop roof prints without support. Screws and rods still fit.";
            } else if (f && onBed && !h.flat && f->type == FeatureType::EdgeFillet && !f->edgeChamfer) {
                bool all = !f->edges.empty();
                for (const EdgeRef& e : f->edges) all = all && std::max(e.a.y, e.b.y) < s.bed + 0.05f;
                i.fix = all ? Fix::Bevel : Fix::Edit;
                i.what = name + " rounds the edge on the print bed, which starts almost level";
                i.advice = all ? "A 45\xC2\xB0 bevel there prints cleanly." : "Take the bottom edges out of it, and give those a chamfer instead.";
            } else if (f && onBed && !h.flat && f->type == FeatureType::Extrude && (n.y * f->distance > 0 ? f->startEdge : f->endEdge) == 1 && std::fabs(n.y) > 0.99f && !f->symmetric) {
                i.fix = Fix::Bevel;
                i.what = name + " has a round edge on the print bed, which starts almost level";
                i.advice = "A 45\xC2\xB0 bevel there prints cleanly.";
            } else {
                const std::string at = f ? " (" + name + ")" : "";
                if (h.loose && !onBed) i.what = "Starts in the air, " + mm(low - s.bed) + " above the bed" + at;
                else if (h.out > 0) i.what = "Sticks out " + mm(h.out) + " with nothing under it" + at;
                else if (h.span > 0) i.what = "A bridge of " + mm(h.span) + " through the air" + at;
                else i.what = "Leans over too far to print" + at;
                const bool bevel = h.flat && !h.inside.empty() && h.out > 0 && h.out <= 25 && h.out < low - s.bed;
                if (canTurn && supportBest < 0.1 * supportNow) { i.fix = Fix::TurnIt; i.advice = "Turned another way it needs no support, or hardly any."; }
                else if (bevel) { i.fix = Fix::Chamfer; i.advice = "A 45\xC2\xB0 bevel in the corner under it carries it."; }
                else if (canTurn && supportBest < 0.6 * supportNow) { i.fix = Fix::TurnIt; i.advice = "Turned another way it needs less support."; }
                else i.advice = h.span > 0 && h.out == 0 ? "Put a wall or a rib under the middle, or print it with support." : "Print it with support, or change the shape so it grows out at 45\xC2\xB0 or steeper.";
            }
            add(std::move(i));
        }
        // The step inside a counterbore or nut pocket that opens downwards: its ring is laid on nothing
        for (const Feature& f : doc.features) {
            if (f.type != FeatureType::Hole || f.suppressed || (f.holeType != 1 && f.holeType != 3) || f.holeSkin > 0 || (f.body && f.body != id)) continue;
            const Feature* sk = doc.find(f.sketchId);
            const auto plane = sk ? r.sketchPlanes.find(sk->id) : r.sketchPlanes.end();
            if (!sk || std::fabs((plane != r.sketchPlanes.end() ? plane->second.n : sk->plane.n).y) < 0.866f) continue;  // on its side
            std::vector<int> ring;
            for (int t = 0; t < (int)over.size(); t++) if (over[t] && s.maker(t) == f.id && s.tri(t).normal.y < -0.999f) ring.push_back(t);
            if (ring.empty()) continue;
            if (std::any_of(found.begin(), found.end(), [&](const Issue& o) { return o.kind == Trouble::Overhang && o.body == id && o.feature == f.id; })) continue;
            Issue i;
            i.kind = Trouble::Overhang;
            i.fix = Fix::Skin;
            i.body = id;
            i.feature = f.id;
            for (int t : ring) { i.tris.push_back(s.first + t); i.size += areaOf(s.tri(t)); }
            i.what = std::string(f.holeType == 3 ? "The nut pocket" : "The counterbore") + " of " + f.name + " opens downwards";
            i.advice = "Leave one thin layer across the hole to print on. Push the screw through it.";
            const Triangle3& q = s.tri(ring[0]);
            i.at = Vector3Scale(Vector3Add(q.a, Vector3Add(q.b, q.c)), 1.0f / 3);
            i.out = {0, -1, 0};
            i.reach = std::max(2.0f, f.holeD2);
            add(std::move(i));
        }

        // 3. Too thin
        std::vector<char> thin(s.beside.size());
        for (size_t t = 0; t < thin.size(); t++) {
            const int o = s.first + t < across.size() ? across[s.first + t] : -1;
            if (o < (int)s.first || o >= (int)s.end || thick[s.first + t] > rules.wall - 0.01f) continue;
            if (Vector3DotProduct(r.tris[o].normal, s.tri((int)t).normal) > -0.8f) continue;  // the tip of a wedge
            const Feature* f = doc.find(s.maker((int)t));
            if (f && (f->type == FeatureType::Thread || holeThreaded(*f) || (f->type == FeatureType::Hole && f->holeSkin > 0 && s.maker(o - (int)s.first) == f->id))) continue;
            thin[t] = 1;
        }
        struct Thin { std::vector<int> tris; Vector3 lo, hi; };
        std::vector<Thin> walls;
        for (std::vector<int>& lump : s.lumps([&](int t) { return thin[t]; })) {
            Thin w{std::move(lump), {1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
            for (int t : w.tris) for (Vector3 p : {s.tri(t).a, s.tri(t).b, s.tri(t).c}) { w.lo = Vector3Min(w.lo, p); w.hi = Vector3Max(w.hi, p); }
            for (size_t k = 0; k < walls.size();) {  // both sides of one wall, and what touches it, are one spot
                const Thin& o = walls[k];
                const float m = rules.wall;
                if (w.lo.x > o.hi.x + m || w.lo.y > o.hi.y + m || w.lo.z > o.hi.z + m || o.lo.x > w.hi.x + m || o.lo.y > w.hi.y + m || o.lo.z > w.hi.z + m) { k++; continue; }
                w.tris.insert(w.tris.end(), o.tris.begin(), o.tris.end());
                w.lo = Vector3Min(w.lo, o.lo);
                w.hi = Vector3Max(w.hi, o.hi);
                walls.erase(walls.begin() + k);
                k = 0;
            }
            walls.push_back(std::move(w));
        }
        for (const Thin& w : walls) {
            Issue i;
            float least = 1e30f;
            for (int t : w.tris) {
                i.size += areaOf(s.tri(t));
                i.tris.push_back(s.first + t);
                if (const float th = thick[s.first + t]; th < least && areaOf(s.tri(t)) > 0.05) {
                    least = th;
                    i.at = Vector3Scale(Vector3Add(s.tri(t).a, Vector3Add(s.tri(t).b, s.tri(t).c)), 1.0f / 3);
                    i.out = s.tri(t).normal;
                }
            }
            if (i.size < 3 || least > 1e29f) continue;
            i.kind = Trouble::ThinWall;
            i.body = id;
            i.feature = s.mostly(w.tris);
            i.reach = reachOf(i.tris);
            i.what = "Only " + mm(least) + " thick" + (i.feature >= 0 ? " (" + nameOf(i.feature) + ")" : " in " + body);
            i.fix = i.feature >= 0 ? Fix::Edit : Fix::None;
            i.advice = "Two lines of a 0.4 mm nozzle need 0.8 mm. Make it thicker, or it comes out weak or not at all.";
            add(std::move(i));
        }

        // 4. Hardly anything holds it to the bed
        double foot = 0;
        for (size_t t = 0; t < s.beside.size(); t++) {
            const Triangle3& q = s.tri((int)t);
            if (std::max({q.a.y, q.b.y, q.c.y}) < s.bed + 0.02f) foot += areaOf(q);
        }
        if (size.y > 8 && size.y * size.y > 40 * foot) {
            Issue i;
            i.kind = Trouble::SmallFoot;
            i.body = id;
            i.fix = canTurn ? Fix::TurnIt : Fix::None;
            i.what = body + " stands on " + (foot < 1 ? std::string("next to nothing") : std::string(TextFormat("%.0f", foot)) + " mm\xC2\xB2") + " and is " + mm(size.y) + " high";
            i.advice = canTurn ? "It can come loose while printing. It lies better another way up." : "It can come loose while printing. Turn on a brim in the slicer.";
            i.size = size.y;
            i.at = {middle.x, s.bed, middle.z};
            i.out = {0, -1, 0};
            i.reach = Vector3Length(size) / 2;
            found.push_back(i);
        }
    }

    // 5. Parts that are meant to go together, but can't: one can't move either way along some direction
    if (r.bodyIds.size() > 1 && r.bodyIds.size() <= 60) {
        std::map<std::pair<int, int>, int> shut;  // pair -> bit for each of the six ways
        const float nudge = 0.08f;
        for (int id : r.bodyIds) {
            if (skip.count(id)) continue;
            for (int way = 0; way < 6; way++) {
                const float d = way % 2 ? -nudge : nudge;
                for (int o : bodiesHit(r, {id}, MatrixTranslate(way / 2 == 0 ? d : 0, way / 2 == 1 ? d : 0, way / 2 == 2 ? d : 0)))
                    if (!skip.count(o)) shut[{id, o}] |= 1 << way;
            }
        }
        std::map<int, double> volume;
        std::map<int, std::pair<Vector3, Vector3>> box;
        for (const BodyStats& st : bodyStats(r)) { volume[st.body] = st.volume; box[st.body] = {st.lo, st.hi}; }
        for (const auto& [pair, ways] : shut) {
            const auto [p, q] = pair;
            if (p > q || !((ways & 3) == 3 || (ways & 12) == 12 || (ways & 48) == 48)) continue;
            Issue i;
            i.kind = Trouble::TightFit;
            i.fix = Fix::MakeRoom;
            const bool pIn = volume[p] < volume[q];  // the small one goes into the big one
            i.body = pIn ? q : p;
            i.other = pIn ? p : q;
            i.what = doc.bodyName(i.other) + " has no room in " + doc.bodyName(i.body);
            i.advice = "Printed parts need about " + mm(rules.room) + " between them to go together.";
            const Vector3 lo = Vector3Max(box[p].first, box[q].first), hi = Vector3Min(box[p].second, box[q].second);
            i.at = Vector3Scale(Vector3Add(lo, hi), 0.5f);
            i.reach = std::max(2.0f, Vector3Distance(lo, hi) / 2);
            i.size = i.reach;
            found.push_back(i);
        }
    }
    auto rank = [](Trouble k) { return k == Trouble::TooBig ? 0 : k == Trouble::TightFit ? 1 : k == Trouble::Overhang ? 2 : k == Trouble::ThinWall ? 3 : 4; };
    std::stable_sort(found.begin(), found.end(), [&](const Issue& a, const Issue& b) { return rank(a.kind) != rank(b.kind) ? rank(a.kind) < rank(b.kind) : a.size > b.size; });
    return found;
}

}  // namespace print
