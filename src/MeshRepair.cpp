#include "MeshRepair.h"
#include "FaceRefs.h"

#include <manifold/manifold.h>
#include <manifold/polygon.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <unordered_map>

namespace {

using manifold::Manifold;
using manifold::vec2;
using manifold::vec3;
using Tri = std::array<uint32_t, 3>;

struct Side { uint32_t a, b; int tri; };  // an edge of a triangle, the way round that the triangle has it

struct Box {
    vec3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
    void take(vec3 p) { for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); } }
    bool meets(const Box& o) const { for (int k = 0; k < 3; k++) if (lo[k] > o.hi[k] || hi[k] < o.lo[k]) return false; return true; }
    bool holds(const Box& o) const { for (int k = 0; k < 3; k++) if (lo[k] > o.lo[k] || hi[k] < o.hi[k]) return false; return true; }
};

// Things by where they are, in cubes of one size
class Cubes {
public:
    explicit Cubes(double size) : m_size(size) {}
    void put(vec3 p, uint32_t what) { m_in[key(p, 0, 0, 0)].push_back(what); }
    void put(const Box& b, uint32_t what) {
        long lo[3], hi[3];
        for (int k = 0; k < 3; k++) { lo[k] = cell(b.lo[k]); hi[k] = cell(b.hi[k]); }
        for (long x = lo[0]; x <= hi[0]; x++) for (long y = lo[1]; y <= hi[1]; y++) for (long z = lo[2]; z <= hi[2]; z++) m_in[mix(x, y, z)].push_back(what);
    }
    template <class F> void near(vec3 p, F f) const {
        for (int x = -1; x <= 1; x++) for (int y = -1; y <= 1; y++) for (int z = -1; z <= 1; z++) at(key(p, x, y, z), f);
    }
    template <class F> void here(vec3 p, F f) const { at(key(p, 0, 0, 0), f); }

private:
    long cell(double v) const { return (long)std::floor(v / m_size); }
    static uint64_t mix(long x, long y, long z) { return ((uint64_t)(x & 0x1fffff) << 42) | ((uint64_t)(y & 0x1fffff) << 21) | (uint64_t)(z & 0x1fffff); }
    uint64_t key(vec3 p, int x, int y, int z) const { return mix(cell(p.x) + x, cell(p.y) + y, cell(p.z) + z); }
    template <class F> void at(uint64_t k, F f) const { auto it = m_in.find(k); if (it != m_in.end()) for (uint32_t w : it->second) f(w); }
    double m_size;
    std::unordered_map<uint64_t, std::vector<uint32_t>> m_in;
};

class Fixer {
public:
    std::vector<vec3> P;
    std::vector<Tri>  T;
    RepairReport&     rep;
    double            size = 0;  // corner to corner of the whole mesh

    explicit Fixer(RepairReport& r) : rep(r) {}

    void load(const ImportedMesh& m) {
        Box b;
        P.resize(m.verts.size() / 3);
        for (size_t v = 0; v < P.size(); v++) P[v] = {m.verts[3 * v], m.verts[3 * v + 1], m.verts[3 * v + 2]};
        T.reserve(m.tris.size() / 3);
        for (size_t k = 0; k + 2 < m.tris.size(); k += 3) {
            const Tri t = {m.tris[k], m.tris[k + 1], m.tris[k + 2]};
            bool good = true;
            for (uint32_t v : t) good = good && v < P.size() && std::isfinite(P[v].x) && std::isfinite(P[v].y) && std::isfinite(P[v].z);
            if (!good || t[0] == t[1] || t[1] == t[2] || t[2] == t[0]) { rep.doubles++; continue; }
            for (uint32_t v : t) b.take(P[v]);
            T.push_back(t);
        }
        size = T.empty() ? 0 : linalg::length(b.hi - b.lo);
    }

    void save(ImportedMesh& m) const {
        m = {};
        std::vector<uint32_t> number(P.size(), UINT32_MAX);
        for (const Tri& t : T)
            for (uint32_t v : t) {
                if (number[v] == UINT32_MAX) {
                    number[v] = (uint32_t)(m.verts.size() / 3);
                    m.verts.insert(m.verts.end(), {(float)P[v].x, (float)P[v].y, (float)P[v].z});
                }
                m.tris.push_back(number[v]);
            }
    }

    // --- what is beside what ---

    std::vector<refs::EdgeUse> uses() const {
        std::vector<uint32_t> flat;
        flat.reserve(3 * T.size());
        for (const Tri& t : T) flat.insert(flat.end(), t.begin(), t.end());
        return refs::edgeUses(flat, P.size());
    }
    Side sideOf(uint32_t s) const { return {T[s / 3][s % 3], T[s / 3][(s % 3 + 1) % 3], (int)(s / 3)}; }

    // Does something with each edge: the sides that lie there
    template <class F> void eachEdge(F f) const {
        const std::vector<refs::EdgeUse> u = uses();
        std::vector<Side> at;
        for (size_t i = 0, j; i < u.size(); i = j) {
            at.clear();
            for (j = i; j < u.size() && u[j].low == u[i].low && u[j].high == u[i].high; j++) at.push_back(sideOf(u[j].side));
            f(at);
        }
    }
    // Sides with nothing on the other side. turned: triangles that only lie the wrong way round don't count.
    std::vector<Side> open(bool turned) const {
        std::vector<Side> out;
        eachEdge([&](const std::vector<Side>& at) {
            if (turned) { if (at.size() % 2) out.push_back(at.back()); return; }
            int more = 0;
            for (const Side& s : at) more += s.a < s.b ? 1 : -1;
            for (size_t k = at.size(); k-- > 0 && more;)
                if ((at[k].a < at[k].b) == (more > 0)) { out.push_back(at[k]); more += more > 0 ? -1 : 1; }
        });
        return out;
    }

    // --- 1. corners that should be the same ---

    void dropDoubles() {
        std::vector<std::pair<Tri, uint32_t>> all;
        for (uint32_t k = 0; k < T.size(); k++) {
            Tri t = T[k];
            if (t[0] == t[1] || t[1] == t[2] || t[2] == t[0]) continue;  // squashed when corners were joined
            std::sort(t.begin(), t.end());
            all.push_back({t, k});
        }
        std::sort(all.begin(), all.end());
        std::vector<char> keep(T.size(), 0);
        for (size_t k = 0; k < all.size(); k++) {
            if (k && all[k].first == all[k - 1].first) rep.doubles++;
            else keep[all[k].second] = 1;
        }
        size_t n = 0;
        for (size_t k = 0; k < T.size(); k++) if (keep[k]) T[n++] = T[k];
        T.resize(n);
    }

    bool joinCorners(double near) {
        std::vector<Side> sides = open(true);
        if (sides.empty()) return false;
        std::vector<uint32_t> rim;
        for (const Side& s : sides) { rim.push_back(s.a); rim.push_back(s.b); }
        std::sort(rim.begin(), rim.end());
        rim.erase(std::unique(rim.begin(), rim.end()), rim.end());
        Cubes cubes(near);
        std::vector<uint32_t> to(P.size());
        std::iota(to.begin(), to.end(), 0);
        int joined = 0;
        for (uint32_t v : rim) {  // each goes to the nearest one that stays
            uint32_t best = v;
            double d = near;
            cubes.near(P[v], [&](uint32_t o) { const double l = linalg::length(P[o] - P[v]); if (l < d) { d = l; best = o; } });
            if (best == v) cubes.put(P[v], v);
            else { to[v] = best; joined++; }
        }
        if (!joined) return false;
        for (Tri& t : T) for (uint32_t& v : t) v = to[v];
        rep.gaps += joined;
        dropDoubles();
        return true;
    }

    // A corner of one triangle in the middle of the edge of another: that edge gets a corner there too.
    bool splitEdges(double near) {
        const std::vector<Side> sides = open(true);
        if (sides.empty()) return false;
        double length = 0;
        for (const Side& s : sides) length += linalg::length(P[s.b] - P[s.a]);
        Cubes cubes(std::max(near * 4, length / sides.size()));
        std::vector<uint32_t> rim;
        for (const Side& s : sides) { rim.push_back(s.a); rim.push_back(s.b); }
        std::sort(rim.begin(), rim.end());
        rim.erase(std::unique(rim.begin(), rim.end()), rim.end());
        for (uint32_t v : rim) cubes.put(P[v], v);
        const double step = std::max(near * 4, length / sides.size());
        std::vector<char> cut(T.size(), 0);
        std::vector<Tri> more;
        for (const Side& s : sides) {
            if (cut[s.tri]) continue;  // the other sides of it are for the next round
            const vec3 a = P[s.a], d = P[s.b] - a;
            const double l = linalg::length(d);
            if (l < 2 * near) continue;
            std::vector<std::pair<double, uint32_t>> on;
            const int steps = (int)std::min(100000.0, l / step) + 1;
            for (int k = 0; k <= steps; k++)
                cubes.near(a + d * ((double)k / steps), [&](uint32_t v) {
                    if (v == s.a || v == s.b) return;
                    const double at = linalg::dot(P[v] - a, d) / (l * l);
                    if (at * l < near || (1 - at) * l < near || linalg::length(P[v] - a - d * at) > near) return;
                    on.push_back({at, v});
                });
            std::sort(on.begin(), on.end());
            on.erase(std::unique(on.begin(), on.end()), on.end());
            if (on.empty()) continue;
            cut[s.tri] = 1;
            uint32_t tip = 0;
            for (uint32_t v : T[s.tri]) if (v != s.a && v != s.b) tip = v;
            uint32_t from = s.a;
            for (auto& [at, v] : on) if (v != tip) { more.push_back({from, v, tip}); from = v; rep.gaps++; }
            more.push_back({from, s.b, tip});
        }
        if (more.empty()) return false;
        size_t n = 0;
        for (size_t k = 0; k < T.size(); k++) if (!cut[k]) T[n++] = T[k];
        T.resize(n);
        T.insert(T.end(), more.begin(), more.end());
        dropDoubles();
        return true;
    }

    // --- 2. pieces, and which way round their triangles are ---

    struct Piece { std::vector<int> tris; double area = 0, volume = 0; Box box; int within = -1; bool open = false, hollow = false; };

    double areaOf(const Tri& t) const { return linalg::length(linalg::cross(P[t[1]] - P[t[0]], P[t[2]] - P[t[0]])) / 2; }

    // Puts the triangles of each piece the same way round as most of them (with turn) and measures the pieces.
    std::vector<Piece> pieces(bool turn) {
        std::vector<std::array<int, 3>> beside(T.size(), {-1, -1, -1});
        const std::vector<refs::EdgeUse> u = uses();
        std::vector<char> rim(T.size(), 0);
        for (size_t i = 0, j; i < u.size(); i = j) {
            for (j = i; j < u.size() && u[j].low == u[i].low && u[j].high == u[i].high; j++) {}
            if (j - i == 2) { beside[u[i].side / 3][u[i].side % 3] = (int)(u[i + 1].side / 3); beside[u[i + 1].side / 3][u[i + 1].side % 3] = (int)(u[i].side / 3); }
            else if ((j - i) % 2) for (size_t k = i; k < j; k++) rim[u[k].side / 3] = 1;
        }
        std::vector<Piece> out;
        std::vector<signed char> way(T.size(), 0);
        for (size_t s = 0; s < T.size(); s++) {
            if (way[s]) continue;
            out.push_back({});
            Piece& p = out.back();
            way[s] = 1;
            p.tris = {(int)s};
            double right = 0, wrong = 0;
            for (size_t k = 0; k < p.tris.size(); k++) {
                const int t = p.tris[k];
                const double a = areaOf(T[t]);
                (way[t] > 0 ? right : wrong) += a;
                p.open = p.open || rim[t];
                for (uint32_t v : T[t]) p.box.take(P[v]);
                for (int e = 0; e < 3; e++) {
                    const int o = beside[t][e];
                    if (o < 0 || way[o]) continue;
                    bool same = true;  // neighbours go opposite ways along the edge they share
                    for (int f = 0; f < 3; f++) if (T[o][f] == T[t][e] && T[o][(f + 1) % 3] == T[t][(e + 1) % 3]) same = false;
                    way[o] = (signed char)(same ? way[t] : -way[t]);
                    p.tris.push_back(o);
                }
            }
            p.area = right + wrong;
            const int keep = right >= wrong ? 1 : -1;
            const vec3 mid = (p.box.lo + p.box.hi) / 2.0;
            for (int t : p.tris) {
                if (turn && way[t] != keep) { std::swap(T[t][1], T[t][2]); rep.turned++; }
                p.volume += linalg::dot(P[T[t][0]] - mid, linalg::cross(P[T[t][1]] - mid, P[T[t][2]] - mid)) / 6;
            }
        }
        return out;
    }

    // Is this place inside the piece? Counts how often a line from there goes through it.
    bool inside(vec3 at, const Piece& p) const {
        const vec3 d = linalg::normalize(vec3(0.5773, 0.2113, 0.7887));
        int hits = 0;
        for (int k : p.tris) {
            const vec3 a = P[T[k][0]], e1 = P[T[k][1]] - a, e2 = P[T[k][2]] - a, h = linalg::cross(d, e2);
            const double det = linalg::dot(e1, h);
            if (std::fabs(det) < 1e-300) continue;
            const vec3 s = at - a, q = linalg::cross(s, e1);
            const double u = linalg::dot(s, h) / det, v = linalg::dot(d, q) / det;
            if (u >= 0 && v >= 0 && u + v <= 1 && linalg::dot(e2, q) / det > 0) hits++;
        }
        return hits % 2;
    }

    void turnRight() {
        std::vector<Piece> all = pieces(true);
        if (all.size() > 1) {  // scraps: loose bits that enclose nothing
            double area = 0;
            for (const Piece& p : all) area += p.area;
            std::vector<char> gone(T.size(), 0);
            int scraps = 0;
            for (const Piece& p : all) {
                if (!p.open || p.area > 0.002 * area) continue;
                for (int t : p.tris) gone[t] = 1;
                scraps++;
            }
            if (scraps) {
                size_t n = 0;
                for (size_t k = 0; k < T.size(); k++) if (!gone[k]) T[n++] = T[k];
                T.resize(n);
                rep.loose += scraps;
                all = pieces(true);
            }
        }
        // A piece inside another one is a hollow when it is the other way round than that one. The outermost show outwards.
        std::vector<int> order(all.size());
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return std::fabs(all[a].volume) > std::fabs(all[b].volume); });
        if (order.size() <= 2000)
            for (size_t k = 0; k < order.size(); k++)
                for (size_t o = k; o-- > 0;) {  // the smallest one it is in
                    if (!all[order[o]].box.holds(all[order[k]].box) || !inside(P[T[all[order[k]].tris[0]][0]], all[order[o]])) continue;
                    all[order[k]].within = order[o];
                    break;
                }
        for (int k : order) {
            Piece& p = all[k];
            const bool hollow = p.within >= 0 && (p.volume < 0) != (all[p.within].volume < 0) && !all[p.within].hollow;
            p.hollow = hollow;
            if ((p.volume < 0) == hollow) continue;
            for (int t : p.tris) std::swap(T[t][1], T[t][2]);
            rep.turned += (int)p.tris.size();
            // (p.volume keeps the way the file had it: the ones inside are compared with that)
        }
    }

    // --- 3. holes ---

    // The rims of the holes, each the way round that its cover needs
    std::vector<std::vector<uint32_t>> rims() const {
        std::unordered_map<uint32_t, std::vector<uint32_t>> next;
        size_t left = 0;
        for (const Side& s : open(false)) { next[s.b].push_back(s.a); left++; }
        std::vector<uint32_t> starts;
        for (auto& [v, to] : next) starts.push_back(v);
        std::sort(starts.begin(), starts.end());
        std::vector<std::vector<uint32_t>> out;
        for (uint32_t start : starts)
            while (!next[start].empty()) {
                std::vector<uint32_t> way = {start};
                std::unordered_map<uint32_t, size_t> where = {{start, 0}};
                while (true) {
                    auto it = next.find(way.back());
                    if (it == next.end() || it->second.empty()) return {};  // (can't be: as many ways in as out)
                    const uint32_t v = it->second.back();
                    it->second.pop_back();
                    left--;
                    auto seen = where.find(v);
                    if (seen == where.end()) { where[v] = way.size(); way.push_back(v); continue; }
                    std::vector<uint32_t> loop(way.begin() + seen->second, way.end());  // back where it was: that is one round
                    for (size_t k = seen->second + 1; k < way.size(); k++) where.erase(way[k]);
                    way.resize(seen->second + 1);
                    if (loop.size() > 2) out.push_back(std::move(loop));
                    if (way.size() == 1) break;
                }
            }
        (void)left;
        return out;
    }

    vec3 areaVector(const std::vector<uint32_t>& loop) const {
        vec3 n{0, 0, 0};
        for (size_t k = 1; k + 1 < loop.size(); k++) n += linalg::cross(P[loop[k]] - P[loop[0]], P[loop[k + 1]] - P[loop[0]]);
        return n / 2.0;
    }

    // The cover with the least surface, bent as little as can be
    void coverBent(const std::vector<uint32_t>& loop) {
        const int n = (int)loop.size();
        std::vector<double> cost((size_t)n * n, 0);
        std::vector<int> mid((size_t)n * n, -1);
        // the triangle that is there already on the other side of each edge of the rim
        std::map<std::pair<uint32_t, uint32_t>, vec3> past;
        for (const auto& [a, b, normal] : m_rimNormals) past[{a, b}] = normal;
        auto unit = [&](int a, int b, int c) {
            const vec3 x = linalg::cross(P[loop[b]] - P[loop[a]], P[loop[c]] - P[loop[a]]);
            const double l = linalg::length(x);
            return l > 0 ? x / l : vec3(0, 0, 0);
        };
        auto bent = [&](int a, int b, vec3 m) {  // how much the cover turns at the rim
            auto it = past.find({loop[b], loop[a]});
            return it == past.end() ? 0.0 : 1 - linalg::dot(it->second, m);
        };
        for (int gap = 2; gap < n; gap++)
            for (int i = 0; i + gap < n; i++) {
                const int k = i + gap;
                double best = 1e300;
                for (int m = i + 1; m < k; m++) {
                    const double area = linalg::length(linalg::cross(P[loop[m]] - P[loop[i]], P[loop[k]] - P[loop[i]])) / 2;
                    const vec3 u = unit(i, m, k);
                    double turn = 0;
                    if (m == i + 1) turn += bent(i, m, u);
                    if (k == m + 1) turn += bent(m, k, u);
                    if (gap == n - 1) turn += bent(k, i, u);
                    const double c = cost[i * n + m] + cost[m * n + k] + area * (1 + 0.3 * turn);
                    if (c < best) { best = c; mid[i * n + k] = m; }
                }
                cost[i * n + k] = best;
            }
        std::vector<std::pair<int, int>> todo = {{0, n - 1}};
        while (!todo.empty()) {
            const auto [i, k] = todo.back();
            todo.pop_back();
            if (k - i < 2) continue;
            const int m = mid[i * n + k];
            T.push_back({loop[i], loop[m], loop[k]});
            todo.push_back({i, m});
            todo.push_back({m, k});
        }
    }

    bool coverFlat(const std::vector<std::vector<uint32_t>>& loops, vec3 n) {
        n = linalg::normalize(n);
        const vec3 x = linalg::normalize(linalg::cross(std::fabs(n.x) < 0.7 ? vec3(1, 0, 0) : vec3(0, 1, 0), n)), y = linalg::cross(n, x);
        manifold::PolygonsIdx polys;
        double want = 0;
        for (const std::vector<uint32_t>& loop : loops) {
            manifold::SimplePolygonIdx poly;
            for (uint32_t v : loop) poly.push_back({vec2(linalg::dot(P[v], x), linalg::dot(P[v], y)), (int)v});
            polys.push_back(poly);
            want += linalg::dot(areaVector(loop), n);
        }
        std::vector<manifold::ivec3> tris;
        try { tris = manifold::TriangulateIdx(polys, size * 1e-6); } catch (...) { return false; }
        double got = 0;
        for (auto t : tris) got += linalg::length(linalg::cross(P[t[1]] - P[t[0]], P[t[2]] - P[t[0]])) / 2;
        if (loops.size() > 1 && std::fabs(got - want) > 0.02 * std::fabs(want)) return false;
        for (auto t : tris) T.push_back({(uint32_t)t[0], (uint32_t)t[1], (uint32_t)t[2]});
        return !tris.empty();
    }

    void coverHoles() {
        std::vector<std::vector<uint32_t>> loops = rims();
        if (loops.empty()) return;
        m_rimNormals.clear();
        for (const Side& s : open(false)) {
            const vec3 c = linalg::cross(P[T[s.tri][1]] - P[T[s.tri][0]], P[T[s.tri][2]] - P[T[s.tri][0]]);
            const double l = linalg::length(c);
            if (l > 0) m_rimNormals.push_back({s.a, s.b, c / l});
        }
        rep.holes += (int)loops.size();
        // Flat ones in one plane go together: a floor that is missing has the rims of its screw holes in it.
        const double near = size * 1e-4;
        struct Flat { std::vector<std::vector<uint32_t>> loops; vec3 n; double big; vec3 at; };
        std::vector<Flat> flats;
        std::sort(loops.begin(), loops.end(), [&](const auto& a, const auto& b) { return linalg::length(areaVector(a)) > linalg::length(areaVector(b)); });
        for (std::vector<uint32_t>& loop : loops) {
            const vec3 a = areaVector(loop);
            const double l = linalg::length(a);
            if (loop.size() == 3) {  // one triangle: as part of a bigger flat one, or by itself
                if (l < 1e-300) { T.push_back({loop[0], loop[1], loop[2]}); continue; }
            }
            const vec3 n = l > 0 ? a / l : vec3(0, 0, 1);
            vec3 mid{0, 0, 0};
            for (uint32_t v : loop) mid += P[v] / (double)loop.size();
            double off = 0;
            for (uint32_t v : loop) off = std::max(off, std::fabs(linalg::dot(P[v] - mid, n)));
            if (off > near || l < near * near) {
                if (loop.size() <= 300) coverBent(loop);
                else if (!coverFlat({loop}, n)) coverFan(loop);
                continue;
            }
            bool found = false;
            for (Flat& f : flats) {
                double away = 0;
                for (uint32_t v : loop) away = std::max(away, std::fabs(linalg::dot(P[v] - f.at, f.n)));
                if (away > near) continue;
                f.loops.push_back(loop);
                found = true;
                break;
            }
            if (!found) flats.push_back({{loop}, n, l, mid});
        }
        for (Flat& f : flats) {
            if (coverFlat(f.loops, f.n)) continue;
            for (const std::vector<uint32_t>& loop : f.loops)
                if (!coverFlat({loop}, areaVector(loop))) coverFan(loop);
        }
    }

    void coverFan(const std::vector<uint32_t>& loop) {
        vec3 mid{0, 0, 0};
        for (uint32_t v : loop) mid += P[v] / (double)loop.size();
        P.push_back(mid);
        for (size_t k = 0; k < loop.size(); k++) T.push_back({loop[k], loop[(k + 1) % loop.size()], (uint32_t)(P.size() - 1)});
    }

private:
    struct RimNormal { uint32_t a, b; vec3 n; };
    std::vector<RimNormal> m_rimNormals;
};

Manifold solidOf(const ImportedMesh& m) {
    manifold::MeshGL g;
    g.numProp = 3;
    g.vertProperties = m.verts;
    g.triVerts = m.tris;
    return Manifold(g);
}

ImportedMesh meshOf(const Manifold& m) {
    const manifold::MeshGL g = m.GetMeshGL();
    ImportedMesh out;
    const size_t corners = g.vertProperties.size() / g.numProp;
    std::vector<uint32_t> same(corners);
    std::iota(same.begin(), same.end(), 0);
    for (size_t k = 0; k < g.mergeFromVert.size(); k++) same[g.mergeFromVert[k]] = g.mergeToVert[k];
    std::vector<uint32_t> number(corners, UINT32_MAX);
    for (uint32_t v : g.triVerts) {
        while (same[v] != v) v = same[v];
        if (number[v] == UINT32_MAX) {
            number[v] = (uint32_t)(out.verts.size() / 3);
            for (int k = 0; k < 3; k++) out.verts.push_back(g.vertProperties[v * g.numProp + k]);
        }
        out.tris.push_back(number[v]);
    }
    return out;
}

}  // namespace

std::string RepairReport::text() const {
    std::string s;
    auto add = [&](const char* did, int n, const char* one, const char* more, const char* after = "") {
        if (n) s += (s.empty() ? "" : ", ") + std::string(did) + " " + std::to_string(n) + " " + (n == 1 ? one : more) + after;
    };
    add("covered", holes, "hole", "holes");
    add("closed", gaps, "small gap", "small gaps");
    add("turned", turned, "triangle", "triangles", " the right way round");
    add("took away", doubles, "extra triangle", "extra triangles");
    add("took away", loose, "loose scrap", "loose scraps");
    add("melted", melted, "piece", "pieces", " together");
    return s;
}

bool repairMesh(ImportedMesh& mesh, RepairReport& report) {
    report = {};
    Fixer fix(report);
    fix.load(mesh);
    if (fix.T.empty()) return false;
    bool whole = report.doubles == 0 && fix.open(false).empty();
    if (!whole) {
        fix.dropDoubles();
        for (double near : {1e-7, 1e-6, 1e-5, 1e-4}) if (!fix.joinCorners(near * fix.size)) { if (fix.open(true).empty()) break; }
        for (double near : {1e-6, 1e-5, 1e-4})
            for (int round = 0; round < 6; round++) if (!fix.splitEdges(near * fix.size)) break;
        fix.turnRight();
        fix.coverHoles();
        if (fix.open(false).empty()) {}
        else { fix.dropDoubles(); fix.turnRight(); fix.coverHoles(); }
        if (!fix.open(false).empty()) return false;
    }
    std::vector<Fixer::Piece> pieces = fix.pieces(false);
    bool insideOut = false;
    for (const Fixer::Piece& p : pieces) insideOut = insideOut || p.volume < 0;
    if (whole && insideOut) { fix.turnRight(); pieces = fix.pieces(false); }
    ImportedMesh out = mesh;
    if (report.changed()) fix.save(out);
    // Pieces pushed into each other: one body with one skin, or a cut through it finds walls inside
    if (pieces.size() > 1 && pieces.size() <= 2000) {
        bool near = false;
        for (size_t a = 0; a < pieces.size() && !near; a++)
            for (size_t b = a + 1; b < pieces.size() && !near; b++) near = pieces[a].volume > 0 && pieces[b].volume > 0 && pieces[a].box.meets(pieces[b].box);
        if (near) {
            const Manifold all = solidOf(out);
            if (all.Status() == Manifold::Error::NoError) {
                std::vector<Manifold> solid, hollow;
                for (Manifold& m : all.Decompose()) (m.Volume() < 0 ? hollow : solid).push_back(m);
                Manifold one = Manifold::BatchBoolean(solid, manifold::OpType::Add);
                // (a hollow is a surface that shows inwards: turned round it is what to take away)
                for (const Manifold& h : hollow) {
                    ImportedMesh in = meshOf(h);
                    for (size_t k = 0; k + 2 < in.tris.size(); k += 3) std::swap(in.tris[k + 1], in.tris[k + 2]);
                    one -= solidOf(in);
                }
                double apart = 0;
                for (const Manifold& m : solid) apart += m.Volume();
                for (const Manifold& m : hollow) apart += m.Volume();
                if (one.Status() == Manifold::Error::NoError && !one.IsEmpty() && one.Volume() < apart * (1 - 1e-6)) {
                    const int now = (int)one.Decompose().size();
                    report.melted = std::max(1, (int)pieces.size() - now + 1);
                    out = meshOf(one);
                    pieces.resize(now);
                }
            }
        }
    }
    const Manifold check = solidOf(out);
    if (check.Status() != Manifold::Error::NoError || check.IsEmpty()) return false;
    report.pieces = (int)pieces.size();
    mesh = std::move(out);
    return true;
}

std::vector<ImportedMesh> loosePieces(const ImportedMesh& mesh) {
    std::vector<ImportedMesh> out;
    RepairReport rep;
    Fixer fix(rep);
    fix.load(mesh);
    std::vector<Fixer::Piece> all = fix.pieces(false);
    std::vector<int> order(all.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return all[a].volume > all[b].volume; });
    std::map<int, std::vector<Tri>> of;
    std::vector<int> solids;
    for (int k : order) {
        const Fixer::Piece& p = all[k];
        int to = k;
        if (p.volume < 0) {  // the smallest piece that it is in
            for (int s : solids) if (all[s].box.holds(p.box) && fix.inside(fix.P[fix.T[p.tris[0]][0]], all[s])) to = s;
            if (to == k) continue;
        } else solids.push_back(k);
        for (int t : p.tris) of[to].push_back(fix.T[t]);
    }
    for (int s : solids) {
        fix.T = of[s];
        out.push_back({});
        fix.save(out.back());
    }
    return out;
}
