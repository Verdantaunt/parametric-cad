#include "DrawTurned.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace dwg {

static constexpr float kNear = 5e-3f;

bool Turned::says(float radius) const {
    if (!ok()) return false;
    auto same = [&](float q) { return std::fabs(q - radius) < 0.01f + q * 1e-3f; };
    if (same(r)) return true;
    for (const TurnedStep& s : steps) if (same(s.r)) return true;
    for (const auto& [from, to] : bevels) if (radius > from && radius < to) return true;
    return false;
}

// Where the shoulder between two steps is, when it has a chamfer or a rounding: the upright piece of the outline there
static bool shoulderAt(const ViewGeom& g, const Turned& t, float from, float to, float inner, float outer, float& at) {
    float longest = 0;
    for (const auto& [a, b] : g.straight) {
        const float ta = t.level ? a.x : a.y, tb = t.level ? b.x : b.y, ra = std::fabs((t.level ? a.y : a.x) - t.mid), rb = std::fabs((t.level ? b.y : b.x) - t.mid);
        if (std::fabs(ta - tb) > kNear || ta < from - kNear || ta > to + kNear) continue;
        if (std::min(ra, rb) < inner - kNear || std::max(ra, rb) > outer + kNear) continue;
        if (std::fabs(ra - rb) > longest) { longest = std::fabs(ra - rb); at = ta; }
    }
    return longest > (outer - inner) * 0.05f;
}

// How far the part reaches from a line: anywhere along it, or where a plane across it at `along` cuts the part
static float reach(const Mesh& mesh, Vector3 at, Vector3 dir, const float* along = nullptr) {
    float most = 0;
    auto far = [&](Vector3 p) {
        const Vector3 rel = Vector3Subtract(p, at);
        most = std::max(most, Vector3LengthSqr(Vector3Subtract(rel, Vector3Scale(dir, Vector3DotProduct(rel, dir)))));
    };
    for (const Triangle3& t : mesh.tris) {
        const Vector3 p[3] = {t.a, t.b, t.c};
        if (!along) { for (const Vector3& q : p) far(q); continue; }
        float h[3];
        for (int k = 0; k < 3; k++) h[k] = Vector3DotProduct(p[k], dir) - *along;
        if ((h[0] > 0) == (h[1] > 0) && (h[1] > 0) == (h[2] > 0)) continue;
        for (int k = 0; k < 3; k++) if (const int n = (k + 1) % 3; (h[k] > 0) != (h[n] > 0)) far(Vector3Lerp(p[k], p[n], h[k] / (h[k] - h[n])));
    }
    return std::sqrt(most);
}

// A hub inside a rim is seen only where it sticks out: the longest stretch of the step with nothing outside it
static bool sticksOut(const Mesh& mesh, const Turned& t, TurnedStep& s) {
    const float slack = std::max(kNear * 2, s.r * 2e-3f);
    std::vector<float> stops = {s.t0, s.t1};
    for (const Triangle3& tri : mesh.tris)
        for (const Vector3& p : {tri.a, tri.b, tri.c}) {
            const float h = Vector3DotProduct(p, t.dir);
            if (h <= s.t0 + kNear || h >= s.t1 - kNear || std::any_of(stops.begin(), stops.end(), [&](float o) { return std::fabs(o - h) < kNear; })) continue;
            const Vector3 rel = Vector3Subtract(p, t.at);
            if (Vector3Length(Vector3Subtract(rel, Vector3Scale(t.dir, Vector3DotProduct(rel, t.dir)))) > s.r + slack) stops.push_back(h);
            if (stops.size() > 40) return true;  // something winding: as it is
        }
    std::sort(stops.begin(), stops.end());
    float from = 0, to = 0, begin = stops[0];
    for (size_t i = 0; i + 1 < stops.size(); i++) {
        const float middle = (stops[i] + stops[i + 1]) / 2;
        if (reach(mesh, t.at, t.dir, &middle) > s.r + slack) begin = stops[i + 1];
        else if (stops[i + 1] - begin > to - from) { from = begin; to = stops[i + 1]; }
    }
    s.t0 = from;
    s.t1 = to;
    return to - from > 0.02f;
}

static Turned lookFor(const DrawingSheet& sheet, const std::vector<ViewGeom>& g);

// Asked for every picture on the screen, so the last answers are kept
Turned findTurned(const DrawingSheet& sheet, const std::vector<ViewGeom>& g) {
    if (!sheet.autoDims || !sheet.turned || g.size() < 3 || g[Front].empty || !g[Front].mesh) return {};
    struct Known { std::weak_ptr<const Mesh> mesh; Axes axes; bool off[3]; Turned t; };
    static thread_local std::vector<Known> known;
    const Axes& x = g[Front].axes;
    for (const Known& k : known)
        if (k.mesh.lock() == g[Front].mesh && k.axes.u == x.u && k.axes.v == x.v && std::equal(k.off, k.off + 3, std::begin(sheet.off))) return k.t;
    Known k{g[Front].mesh, x, {}, lookFor(sheet, g)};
    std::copy(std::begin(sheet.off), std::begin(sheet.off) + 3, k.off);
    if (known.size() >= 8) known.erase(known.begin());
    known.push_back(k);
    return k.t;
}

static Turned lookFor(const DrawingSheet& sheet, const std::vector<ViewGeom>& g) {
    Turned none;
    const Mesh& mesh = *g[Front].mesh;
    if (mesh.body.empty() || std::any_of(mesh.body.begin(), mesh.body.end(), [&](int b) { return b != mesh.body[0]; })) return none;
    for (int view = 0; view < 3; view++) {
        const ViewGeom& v = g[view];
        if (v.empty || sheet.off[view]) continue;
        for (const bool level : {true, false}) {
            Turned t;
            t.view = view;
            t.level = level;
            t.dir = level ? v.axes.u : v.axes.v;
            const Vector3 up = level ? v.axes.v : v.axes.u;
            const float low = level ? v.lo.y : v.lo.x, high = level ? v.hi.y : v.hi.x;
            t.mid = (low + high) / 2;
            t.lo = level ? v.lo.x : v.lo.y;
            t.hi = level ? v.hi.x : v.hi.y;
            const float size = (high - low) / 2, slack = 0.01f + size * 2e-3f;  // (many flats are not quite as wide as the circle)
            const Bore* biggest = nullptr;
            for (const Bore& b : mesh.bores)
                if (!b.inside && std::fabs(Vector3DotProduct(b.dir, t.dir)) > 0.99999f && std::fabs(Vector3DotProduct(b.at, up) - t.mid) < slack && std::fabs(b.r - size) < slack && (!biggest || b.r > biggest->r)) biggest = &b;
            if (biggest) {
                t.r = biggest->r;
                t.at = biggest->at;
            } else {  // a pulley: no straight wall on the widest place, but seen from the end it is a circle
                for (const ViewGeom& end : g) {
                    if (end.empty || end.mesh != v.mesh || !end.cut.empty() || std::fabs(Vector3DotProduct(end.axes.dir, t.dir)) < 0.99999f) continue;
                    for (const Circle& c : end.circles) {
                        const Vector3 at = Vector3Add(Vector3Scale(end.axes.u, c.c.x), Vector3Scale(end.axes.v, c.c.y));
                        if (std::fabs(c.r - size) < slack && std::fabs(Vector3DotProduct(at, up) - t.mid) < slack) { t.r = c.r; t.at = at; }
                    }
                }
                if (t.r <= 0) continue;
            }
            if (reach(mesh, t.at, t.dir) > t.r + slack) continue;  // a round top on a square foot
            const Vector3 across = v.axes.dir;
            for (const Bore& b : mesh.bores) {
                if (b.inside || std::fabs(Vector3DotProduct(b.dir, t.dir)) < 0.99999f) continue;
                if (std::fabs(Vector3DotProduct(b.at, up) - t.mid) > slack || std::fabs(Vector3DotProduct(Vector3Subtract(b.at, t.at), across)) > slack) continue;
                TurnedStep s;
                const float p = Vector3DotProduct(b.at, t.dir), q = p + b.depth * Vector3DotProduct(b.dir, t.dir);
                s.t0 = std::min(p, q);
                s.t1 = std::max(p, q);
                s.r = b.r;
                s.thread = b.thread;
                if (s.t1 - s.t0 > 0.02f) t.steps.push_back(s);
            }
            // An outside wall behind another one (the middle of a groove in an end face) is no step
            std::vector<TurnedStep> seen;
            for (const TurnedStep& s : t.steps) {
                bool behind = false;
                for (const TurnedStep& o : t.steps) behind |= o.r > s.r + kNear && std::min(o.t1, s.t1) - std::max(o.t0, s.t0) > (s.t1 - s.t0) * 0.5f;
                TurnedStep now = s;
                if (!behind && sticksOut(mesh, t, now)) seen.push_back(now);
            }
            std::sort(seen.begin(), seen.end(), [](const TurnedStep& a, const TurnedStep& b) { return a.t0 < b.t0; });
            t.steps.clear();
            for (const TurnedStep& s : seen) {  // the short smooth end of a threaded rod belongs to the thread
                if (!t.steps.empty()) {
                    TurnedStep& p = t.steps.back();
                    const bool one = std::fabs(p.r - s.r) < 0.01f && s.t0 - p.t1 < 0.02f;
                    const float runOut = std::max(p.thread.pitch, s.thread.pitch) * 2.5f;
                    if (one && ((p.thread.d > 0) == (s.thread.d > 0) || (p.thread.d > 0 ? s.t1 - s.t0 : p.t1 - p.t0) < runOut)) {
                        if (s.thread.d > 0) p.thread = s.thread;
                        p.t1 = s.t1;
                        continue;
                    }
                }
                t.steps.push_back(s);
            }
            const int n = (int)t.steps.size();
            // Lengths go from shoulder to shoulder
            std::vector<float> cuts = {t.lo};
            auto cut = [&](float at) { if (at - cuts.back() > 0.02f) cuts.push_back(at); };
            auto small = [](float gap, float r) { return gap <= r * 0.35f; };
            for (int i = 0; i <= n; i++) {
                const float from = i ? t.steps[i - 1].t1 : t.lo, to = i < n ? t.steps[i].t0 : t.hi, gap = to - from;
                if (gap < 0.02f) { if (i && i < n) cut(from); continue; }
                const float inner = i && i < n ? std::min(t.steps[i - 1].r, t.steps[i].r) : 0, outer = i && i < n ? std::max(t.steps[i - 1].r, t.steps[i].r) : i ? t.steps[i - 1].r : n ? t.steps[0].r : 0;
                if (small(gap, outer)) t.bevels.push_back({std::max(inner - gap * 1.5f, outer - gap * 2.5f), outer});
                float at = 0;
                if (!i || i == n) {
                    if (small(gap, outer)) continue;  // the chamfer or rounding at the end
                    cut(i ? from : to);
                } else if (small(gap, outer) && shoulderAt(v, t, from, to, inner, outer, at)) cut(at);
                else { cut(from); cut(to); }
            }
            if (t.hi - cuts.back() > 0.02f) cuts.push_back(t.hi); else cuts.back() = t.hi;
            if (cuts.size() <= 13) t.cuts = cuts;
            // Every diameter once, at the end where nothing bigger is in the way
            for (int i = 0; i < n; i++) {
                TurnedStep& s = t.steps[i];
                if (std::fabs(s.r - t.r) < 0.01f) { s.size = false; if (s.thread.d > 0) t.whole = s.thread; continue; }
                for (int k = 0; k < i; k++) if (std::fabs(t.steps[k].r - s.r) < 0.01f && (t.steps[k].thread.d > 0) == (s.thread.d > 0) && (s.thread.knurl > 0) == (t.steps[k].thread.knurl > 0)) s.size = false;
                int over[2] = {0, 0};
                for (int k = 0; k < n; k++) if (t.steps[k].r > s.r + kNear) over[k > i]++;
                s.side = over[1] < over[0] || (over[0] == over[1] && s.t0 + s.t1 > t.lo + t.hi) ? 1 : 0;
            }
            if (n > 9) for (TurnedStep& s : t.steps) s.size = false;  // more than anyone can read: only the overall sizes
            // The one furthest out along the part stands closest to it, so no line crosses another number
            for (int i = 0; i < n; i++) if (t.steps[i].size && t.steps[i].side == 0) t.steps[i].row = t.rows[0]++;
            for (int i = n - 1; i >= 0; i--) if (t.steps[i].size && t.steps[i].side == 1) t.steps[i].row = t.rows[1]++;
            return t;
        }
    }
    return none;
}

int longestPiece(const Turned& t) {
    int best = 0;
    for (int i = 1; i + 1 < (int)t.cuts.size(); i++) if (t.cuts[i + 1] - t.cuts[i] > t.cuts[best + 1] - t.cuts[best] + kNear) best = i;
    return best;
}

std::vector<int> lengthRows(const Turned& t, float k, const Units& u, int& count) {
    const int n = (int)t.cuts.size() - 1, longest = longestPiece(t);
    std::vector<int> rows(std::max(n, 0), 0);
    count = 0;
    if (n < 2) return rows;
    struct Span { int i; float from, to; bool out; };
    std::vector<Span> spans;
    for (int i = 0; i < n; i++) {
        const float a = t.cuts[i] * k, b = t.cuts[i + 1] * k, w = helveticaWidth(lengthText(t.cuts[i + 1] - t.cuts[i], u) + (i == longest ? "()" : ""), 3.5f);
        const bool out = w > b - a, arrows = b - a < 7;
        spans.push_back({i, arrows ? a - 5 : a, out ? b + w + 5.5f : arrows ? b + 5 : b, out});
    }
    std::stable_sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.out < b.out; });
    for (const Span& s : spans) {
        int row = 0;
        for (bool clash = true; clash; row += clash) {
            clash = false;
            for (const Span& o : spans) {
                if (&o == &s) break;
                clash |= rows[o.i] == row && s.from < o.to - 0.1f && s.to > o.from + 0.1f;
            }
        }
        rows[s.i] = row;
        count = std::max(count, row + 1);
    }
    return rows;
}

}  // namespace dwg
