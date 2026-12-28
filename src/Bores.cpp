#include "Bores.h"

#include "raymath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace dwg {

namespace {

struct Corner {
    int64_t x, y, z;
    int     body;
    bool operator==(const Corner& o) const { return x == o.x && y == o.y && z == o.z && body == o.body; }
};
struct CornerHash {
    size_t operator()(const Corner& k) const { return (size_t)((k.x * 73856093) ^ (k.y * 19349663) ^ (k.z * 83492791) ^ (k.body * 2654435761LL)); }
};
struct Side { int t[2] = {-1, -1}; int count = 0; };

// One round wall. Heights are measured along d.
struct Wall {
    int     body = 0, feature = -1;
    Vector3 p{0, 0, 0}, d{0, 1, 0};
    float   r = 0, z0 = 0, z1 = 0;
    bool    inside = true, whole = true;
    // at each end (0 low, 1 high)
    struct End {
        bool  closed = false;   // something goes across the hole here
        float tip = 0;          // ... a cone of this angle
        float sinkR = 0, sinkZ = 0, sinkAngle = 0;  // a cone that opens
    } end[2];
    int  wider[2] = {-1, -1};   // the wall this one opens into at that end (a counterbore)
    bool isWider = false;
    float height(Vector3 q) const { return Vector3DotProduct(q, d); }
    float away(Vector3 q) const { const Vector3 v = Vector3Subtract(q, p); return Vector3Length(Vector3Subtract(v, Vector3Scale(d, Vector3DotProduct(v, d)))); }
};

}  // namespace

std::vector<Bore> findBores(const std::vector<Triangle3>& tris, const std::vector<int>& body, const std::vector<int>& feature,
                            const std::map<int, ThreadInfo>& threads) {
    const int n = (int)tris.size();
    auto threadOf = [&](int t) -> const ThreadInfo* {
        if (t >= (int)feature.size()) return nullptr;
        auto it = threads.find(feature[t]);
        return it != threads.end() && it->second.d > 0 ? &it->second : nullptr;
    };
    std::unordered_map<Corner, int, CornerHash> ids;
    std::vector<Vector3> at;
    std::vector<std::array<int, 3>> corners(n);
    std::vector<Vector3> normal(n);
    std::vector<char> sliver(n, 0);
    std::unordered_map<uint64_t, Side> sides;
    auto keyOf = [](int a, int b) { return ((uint64_t)std::min(a, b) << 32) | (uint32_t)std::max(a, b); };
    for (int i = 0; i < n; i++) {
        const Vector3 q[3] = {tris[i].a, tris[i].b, tris[i].c};
        for (int k = 0; k < 3; k++) {
            const Corner c{std::llround(q[k].x * 1000.0), std::llround(q[k].y * 1000.0), std::llround(q[k].z * 1000.0), body[i]};
            auto [it, fresh] = ids.emplace(c, (int)at.size());
            if (fresh) at.push_back(q[k]);
            corners[i][k] = it->second;
        }
        const Vector3 cross = Vector3CrossProduct(Vector3Subtract(q[1], q[0]), Vector3Subtract(q[2], q[0]));
        const float len = Vector3Length(cross), longest = std::max({Vector3Distance(q[0], q[1]), Vector3Distance(q[1], q[2]), Vector3Distance(q[2], q[0])});
        normal[i] = len > 1e-12f ? Vector3Scale(cross, 1 / len) : Vector3{0, 0, 0};
        sliver[i] = len < 0.005f * longest;
        const auto& c = corners[i];
        if (c[0] == c[1] || c[1] == c[2] || c[2] == c[0]) { sliver[i] = 2; continue; }
        for (int k = 0; k < 3; k++) {
            Side& s = sides[keyOf(c[k], c[(k + 1) % 3])];
            if (s.count < 2) s.t[s.count] = i;
            s.count++;
        }
    }
    auto across = [&](int t, int k) {  // the triangle on the other side of edge k
        if (sliver[t] == 2) return -1;
        const Side& s = sides[keyOf(corners[t][k], corners[t][(k + 1) % 3])];
        return s.count != 2 ? -1 : s.t[0] == t ? s.t[1] : s.t[0];
    };

    // Two triangles that meet at a small angle say which circle they would be on; then it is followed as far as it goes.
    std::vector<Wall> walls;
    std::vector<int> wallOf(n, -1), tried(n, -1);
    std::vector<int> found;
    int attempt = 0;
    for (int t0 = 0; t0 < n; t0++) {
        if (wallOf[t0] >= 0 || tried[t0] >= 0 || sliver[t0]) continue;
        for (int k = 0; k < 3; k++) {
            const int t1 = across(t0, k);
            if (t1 < 0 || sliver[t1] || wallOf[t1] >= 0) continue;
            const float turn = Vector3DotProduct(normal[t0], normal[t1]);
            if (turn > 0.99999f || turn < 0.86f) continue;
            const Vector3 a = at[corners[t0][k]], b = at[corners[t0][(k + 1) % 3]];
            if (Vector3Distance(a, b) < 1e-3f) continue;
            Vector3 d = Vector3Normalize(Vector3CrossProduct(normal[t0], normal[t1]));
            const Vector3 along = Vector3Normalize(Vector3Subtract(b, a));
            if (std::fabs(Vector3DotProduct(d, along)) < 0.9995f) continue;
            // (the normals are the better measure of a slanted middle line, the edge of a straight one)
            int axis = -1;
            for (int j = 0; j < 3; j++) if (std::fabs((&along.x)[j]) > 0.99995f) axis = j;
            if (axis >= 0) { d = {0, 0, 0}; (&d.x)[axis] = 1; } else d = along;
            // the far side of each facet, seen along d
            auto flat = [&](Vector3 q) { const Vector3 v = Vector3Subtract(q, a); return Vector3Subtract(v, Vector3Scale(d, Vector3DotProduct(v, d))); };
            // (a facet can be in several pieces side by side, where the other end of the hole meets a round face)
            auto farOf = [&](int t) {
                Vector3 best{0, 0, 0};
                std::vector<int> facet = {t};
                for (size_t i = 0; i < facet.size(); i++) {
                    for (int c : corners[facet[i]]) { const Vector3 v = flat(at[c]); if (Vector3Length(v) > Vector3Length(best)) best = v; }
                    for (int e = 0; e < 3 && facet.size() < 40; e++) {
                        const int o = across(facet[i], e);
                        if (o < 0 || Vector3DotProduct(normal[o], normal[t]) < 0.99999f || std::find(facet.begin(), facet.end(), o) != facet.end()) continue;
                        facet.push_back(o);
                    }
                }
                return best;
            };
            const Vector3 p0 = farOf(t0), p1 = farOf(t1);
            const float l0 = Vector3LengthSqr(p0), l1 = Vector3LengthSqr(p1), mix = Vector3DotProduct(p0, p1), den = 2 * (l0 * l1 - mix * mix);
            if (den < 1e-14f) continue;
            const Vector3 toMid = Vector3Add(Vector3Scale(p0, l1 * (l0 - mix) / den), Vector3Scale(p1, l0 * (l1 - mix) / den));
            Wall w;
            w.r = Vector3Length(toMid);
            if (w.r < 0.05f || w.r > 5000) continue;
            w.p = Vector3Add(a, toMid);
            w.d = d;
            w.body = body[t0];
            const float width = std::sqrt(std::max(l0, l1)), sag = w.r - std::sqrt(std::max(w.r * w.r - width * width / 4, 0.0f));
            const float tol = std::max(w.r * 1e-3f, sag * 1.2f) + 1e-3f;
            const ThreadInfo* kind = threadOf(t0);
            auto fits = [&](int t) {
                if (wallOf[t] >= 0 || threadOf(t) != kind) return false;
                if (!sliver[t] && std::fabs(Vector3DotProduct(normal[t], d)) > 0.05f) return false;
                for (int c : corners[t]) if (std::fabs(w.away(at[c]) - w.r) > tol) return false;
                if (sliver[t]) return true;
                // It faces the middle line. (A strip of a hole straight across a shaft has all its corners on the shaft too.)
                const Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(tris[t].a, tris[t].b), tris[t].c), 1 / 3.0f);
                const Vector3 v = Vector3Subtract(mid, w.p), out = Vector3Subtract(v, Vector3Scale(d, Vector3DotProduct(v, d)));
                return std::fabs(Vector3DotProduct(normal[t], out)) > 0.9f * Vector3Length(out);
            };
            if (!fits(t0) || !fits(t1)) continue;
            found.assign({t0});
            attempt++;
            tried[t0] = attempt;
            for (size_t i = 0; i < found.size(); i++)
                for (int e = 0; e < 3; e++) {
                    const int o = across(found[i], e);
                    if (o < 0 || tried[o] == attempt || !fits(o)) continue;
                    tried[o] = attempt;
                    found.push_back(o);
                }
            if (found.size() < 8) { for (int t : found) tried[t] = -1; continue; }
            // All the way round?
            std::vector<float> angles;
            const Vector3 u = Vector3Normalize(p0), v = Vector3CrossProduct(d, u);
            w.z0 = 1e30f;
            w.z1 = -1e30f;
            double sum = 0;
            std::vector<float> far;
            for (int t : found)
                for (int c : corners[t]) {
                    const Vector3 q = Vector3Subtract(at[c], w.p);
                    angles.push_back(std::atan2(Vector3DotProduct(q, v), Vector3DotProduct(q, u)));
                    w.z0 = std::min(w.z0, w.height(at[c]));
                    w.z1 = std::max(w.z1, w.height(at[c]));
                    far.push_back(w.away(at[c]));
                }
            std::sort(far.begin(), far.end());  // (where something else meets it there are corners on the flats too, further in)
            for (size_t i = far.size() / 2; i < far.size(); i++) sum += far[i];
            std::sort(angles.begin(), angles.end());
            float gap = angles.front() + 2 * PI - angles.back();
            for (size_t i = 1; i < angles.size(); i++) gap = std::max(gap, angles[i] - angles[i - 1]);
            if (gap > 1.75f) continue;  // (what was tried isn't tried again from its other triangles)
            w.whole = gap < 0.62f;
            w.r = std::round((float)(sum / (far.size() - far.size() / 2)) * 1e4f) / 1e4f;
            const Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(tris[t0].a, tris[t0].b), tris[t0].c), 1 / 3.0f);
            w.inside = Vector3DotProduct(normal[t0], Vector3Subtract(w.p, mid)) > 0;
            std::map<int, int> owners;
            for (int t : found) if (t < (int)feature.size()) owners[feature[t]]++;
            for (const auto& [f, count] : owners) if (w.feature < 0 || count > owners[w.feature]) w.feature = f;
            for (int t : found) wallOf[t] = (int)walls.size();
            walls.push_back(w);
            break;
        }
    }

    // What is at the ends of the holes
    std::vector<std::vector<int>> members(walls.size());
    for (int t = 0; t < n; t++) if (wallOf[t] >= 0) members[wallOf[t]].push_back(t);
    std::vector<char> wantsWider(walls.size() * 2, 0);
    for (size_t i = 0; i < walls.size(); i++) {
        Wall& w = walls[i];
        if (!w.inside) continue;
        for (int e = 0; e < 2; e++) {
            const float z = e ? w.z1 : w.z0, out = e ? 1.0f : -1.0f;
            std::map<int, float> kinds;  // how much of the rim meets a face that slopes so much (in hundredths)
            std::map<int, int> first;
            for (int t : members[i])
                for (int k = 0; k < 3; k++) {
                    int o = across(t, k);
                    if (o < 0 || wallOf[o] == (int)i) continue;
                    const Vector3 a = at[corners[t][k]], b = at[corners[t][(k + 1) % 3]];
                    if (std::fabs((w.height(a) + w.height(b)) / 2 - z) > std::max(w.r * 0.02f, 2e-3f)) continue;
                    if (sliver[o]) continue;
                    const int slope = (int)std::lround(Vector3DotProduct(normal[o], w.d) * out * 100);
                    kinds[slope] += Vector3Distance(a, b);
                    first.emplace(slope, o);
                }
            int most = 0;
            float length = 0;
            for (const auto& [slope, len] : kinds) if (len > length) { length = len; most = slope; }
            if (length < w.r) continue;  // it runs out in something that isn't level: an opening
            if (most <= -99) w.end[e].closed = true;
            else if (most >= 99) wantsWider[i * 2 + e] = 1;
            else if (std::abs(most) > 3) {  // a cone: to a point, or out to the surface
                const float k = Vector3DotProduct(normal[first[most]], w.d) * out, half = std::asin(std::clamp(std::fabs(k), 0.0f, 1.0f));
                const float grow = std::tan(half) * (k > 0 ? 1.0f : -1.0f);
                std::vector<int> cone = {first[most]};
                attempt++;
                tried[cone[0]] = attempt;
                float r = w.r, end = z;
                for (size_t c = 0; c < cone.size(); c++) {
                    for (int q : corners[cone[c]]) {
                        const float far = w.away(at[q]);
                        if (k > 0 ? far > r : far < r) { r = far; end = w.height(at[q]); }
                    }
                    for (int s = 0; s < 3; s++) {
                        const int o = across(cone[c], s);
                        if (o < 0 || tried[o] == attempt || wallOf[o] >= 0) continue;
                        if (!sliver[o] && std::fabs(Vector3DotProduct(normal[o], w.d) * out - k) > 0.03f) continue;
                        bool on = true;
                        for (int q : corners[o]) on &= std::fabs(w.away(at[q]) - (w.r + (w.height(at[q]) - z) * out * grow)) < w.r * 0.01f + 5e-3f;
                        if (!on) continue;
                        tried[o] = attempt;
                        cone.push_back(o);
                    }
                }
                if (k < 0) {
                    w.end[e].closed = r < w.r * 0.1f;
                    if (w.end[e].closed) w.end[e].tip = half * 2 * RAD2DEG;
                } else if (r > w.r + 0.15f) {
                    w.end[e].sinkR = r;
                    w.end[e].sinkZ = end;
                    w.end[e].sinkAngle = std::round(half * 2 * RAD2DEG);
                }
            }
        }
    }
    auto sameLine = [&](const Wall& a, const Wall& b) {
        return a.body == b.body && std::fabs(Vector3DotProduct(a.d, b.d)) > 0.99999f && a.away(b.p) < std::max(0.01f, a.r * 2e-3f);
    };
    for (size_t i = 0; i < walls.size(); i++)
        for (int e = 0; e < 2; e++) {
            if (!wantsWider[i * 2 + e]) continue;
            Wall& w = walls[i];
            const Vector3 rim = Vector3Add(w.p, Vector3Scale(w.d, (e ? w.z1 : w.z0) - w.height(w.p)));
            for (size_t j = 0; j < walls.size(); j++) {
                Wall& o = walls[j];
                if (j == i || !o.inside || o.r <= w.r || !sameLine(w, o)) continue;
                const float z = o.height(rim);
                for (int f = 0; f < 2; f++)
                    if (o.end[f].closed && std::fabs((f ? o.z1 : o.z0) - z) < 5e-3f) { w.wider[e] = (int)j; o.isWider = true; }
            }
        }

    std::vector<Bore> out;
    for (size_t i = 0; i < walls.size(); i++) {
        const Wall& w = walls[i];
        if (w.isWider) continue;
        Bore b;
        b.body = w.body;
        b.feature = w.feature;
        b.inside = w.inside;
        b.whole = w.whole;
        b.r = w.r;
        if (auto it = threads.find(w.feature); it != threads.end() && (it->second.d <= 0 || it->second.inside == w.inside)) b.thread = it->second;
        // From the outside in: the wider parts at each end, and how far out the hole reaches there
        float reach[2] = {w.z0, w.z1};
        std::vector<Bore::Step> steps[2];
        for (int e = 0; e < 2; e++) {
            const Wall* now = &w;
            int side = e;
            for (int guard = 0; guard < 8; guard++) {
                const Wall::End& end = now->end[side];
                if (end.sinkR > 0) {
                    const Vector3 q = Vector3Add(now->p, Vector3Scale(now->d, end.sinkZ - now->height(now->p)));
                    reach[e] = w.height(q);
                    Bore::Step s;
                    s.cone = true;
                    s.r = end.sinkR;
                    s.angle = end.sinkAngle;
                    steps[e].push_back(s);
                    break;
                }
                if (now->wider[side] < 0) break;
                const Wall* next = &walls[now->wider[side]];
                const int far = Vector3DotProduct(next->d, w.d) > 0 ? e : 1 - e;
                const Vector3 q = Vector3Add(next->p, Vector3Scale(next->d, (far ? next->z1 : next->z0) - next->height(next->p)));
                const float bottom = side == e && now == &w ? (e ? w.z1 : w.z0) : reach[e];
                reach[e] = w.height(q);
                Bore::Step s;
                s.r = next->r;
                s.depth = bottom;  // (turned into a depth below)
                steps[e].push_back(s);
                now = next;
                side = far;
            }
        }
        const bool shut[2] = {w.end[0].closed, w.end[1].closed};
        b.through = !shut[0] && !shut[1];
        const int open = !w.inside ? 0 : shut[0] != shut[1] ? (shut[0] ? 1 : 0) : steps[1].size() > steps[0].size() ? 1 : 0;
        b.tip = shut[1 - open] ? w.end[1 - open].tip : 0;
        b.dir = open ? Vector3Negate(w.d) : w.d;
        b.at = Vector3Add(w.p, Vector3Scale(w.d, reach[open] - w.height(w.p)));
        b.from = std::fabs(reach[open] - (open ? w.z1 : w.z0));
        b.depth = std::fabs(reach[open] - (open ? w.z0 : w.z1));
        for (int e : {open, 1 - open})
            for (Bore::Step s : steps[e]) {
                s.far = e != open;
                if (!s.cone) s.depth = std::fabs(reach[e] - s.depth);
                b.steps.push_back(s);
            }
        out.push_back(b);
    }
    return out;
}

}  // namespace dwg
