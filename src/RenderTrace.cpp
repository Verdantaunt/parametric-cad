#include "RenderTrace.h"

#include "RenderPatterns.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define PT_SSE 1
#endif

namespace pt {

const char* patternSource() { return pat::patSource(); }

int cores() { return std::clamp((int)std::thread::hardware_concurrency() - 1, 1, 64); }

namespace {

using V = pat::vec3;
using pat::cross;
using pat::dot;
using pat::normalize;

constexpr float kFar = 1e30f;

V       v(Vector3 a) { return {a.x, a.y, a.z}; }
float   lum(V c) { return c.x * 0.2126f + c.y * 0.7152f + c.z * 0.0722f; }
float   sq(float x) { return x * x; }
V       least(V a, V b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
V       most(V a, V b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
float   part(V a, int k) { return k == 0 ? a.x : k == 1 ? a.y : a.z; }
void    frame(V n, V& t, V& b) {  // two directions square to n
    const float s = n.z >= 0 ? 1.0f : -1.0f, a = -1 / (s + n.z), c = n.x * n.y * a;
    t = {1 + s * n.x * n.x * a, s * c, -s * n.x};
    b = {c, s + n.y * n.y * a, -n.y};
}
V turnBy(const Matrix& m, V a) { return {m.m0 * a.x + m.m4 * a.y + m.m8 * a.z, m.m1 * a.x + m.m5 * a.y + m.m9 * a.z, m.m2 * a.x + m.m6 * a.y + m.m10 * a.z}; }
V moveBy(const Matrix& m, V a) { return turnBy(m, a) + V(m.m12, m.m13, m.m14); }
V turnBack(const Matrix& m, V a) { return {m.m0 * a.x + m.m1 * a.y + m.m2 * a.z, m.m4 * a.x + m.m5 * a.y + m.m6 * a.z, m.m8 * a.x + m.m9 * a.y + m.m10 * a.z}; }

// ---------------------------------------------------------------------------
// Four numbers at a time
// ---------------------------------------------------------------------------
#ifdef PT_SSE
struct F4 {
    __m128 m;
    F4() : m(_mm_setzero_ps()) {}
    F4(__m128 a) : m(a) {}
    explicit F4(float a) : m(_mm_set1_ps(a)) {}
    static F4 load(const float* p) { return _mm_loadu_ps(p); }
    void store(float* p) const { _mm_storeu_ps(p, m); }
};
inline F4 operator+(F4 a, F4 b) { return _mm_add_ps(a.m, b.m); }
inline F4 operator-(F4 a, F4 b) { return _mm_sub_ps(a.m, b.m); }
inline F4 operator*(F4 a, F4 b) { return _mm_mul_ps(a.m, b.m); }
inline F4 operator/(F4 a, F4 b) { return _mm_div_ps(a.m, b.m); }
inline F4 lower(F4 a, F4 b) { return _mm_min_ps(a.m, b.m); }
inline F4 higher(F4 a, F4 b) { return _mm_max_ps(a.m, b.m); }
inline F4 both(F4 a, F4 b) { return _mm_and_ps(a.m, b.m); }
inline F4 under(F4 a, F4 b) { return _mm_cmple_ps(a.m, b.m); }   // all bits set where a <= b
inline int which(F4 mask) { return _mm_movemask_ps(mask.m); }
#else
struct F4 {
    float m[4] = {0, 0, 0, 0};
    F4() = default;
    explicit F4(float a) { for (float& x : m) x = a; }
    static F4 load(const float* p) { F4 r; std::memcpy(r.m, p, 16); return r; }
    void store(float* p) const { std::memcpy(p, m, 16); }
};
template <class Op> inline F4 each(F4 a, F4 b, Op op) { F4 r; for (int k = 0; k < 4; k++) r.m[k] = op(a.m[k], b.m[k]); return r; }
inline F4 operator+(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x + y; }); }
inline F4 operator-(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x - y; }); }
inline F4 operator*(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x * y; }); }
inline F4 operator/(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x / y; }); }
inline F4 lower(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x < y ? x : y; }); }
inline F4 higher(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x > y ? x : y; }); }
inline F4 both(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x != 0 && y != 0 ? 1.0f : 0.0f; }); }
inline F4 under(F4 a, F4 b) { return each(a, b, [](float x, float y) { return x <= y ? 1.0f : 0.0f; }); }
inline int which(F4 mask) { int r = 0; for (int k = 0; k < 4; k++) if (mask.m[k] != 0) r |= 1 << k; return r; }
#endif

// Four boxes, or four triangles, beside each other
struct Node {
    float lo[3][4], hi[3][4];
    int   to[4];     // >= 0: a node, < 0: ~first group of triangles
    int   count[4];  // groups in it (leaves), 0 = nothing here
};
struct Four {
    float a[3][4], e1[3][4], e2[3][4];
    int   tri[4];
};

struct Hit { float t = kFar, u = 0, v = 0; int tri = -1; };

}  // namespace

struct Shapes::Data {
    std::vector<Triangle>  tris;
    std::vector<V>         flat;    // each triangle's own normal
    std::vector<Body>      bodies;
    std::vector<Node>      nodes;
    std::vector<Four>      fours;
    float                  off = 1e-4f;  // how far from a surface a new ray starts
    // sharp edges, in a tree of boxes
    struct EdgeNode { V lo, hi; int left = -1, first = 0, count = 0; };
    std::vector<SharpEdge> edges;
    std::vector<EdgeNode>  edgeNodes;

    void build();
    Hit  nearest(V o, V d, float far) const;
    V    rounded(V p, V n, float r) const;
};

namespace {

struct Item { V lo, hi, mid; int index; };

// Splits items[first, end) where the two halves together are cheapest to look through; 0 = keep them together
int splitItems(std::vector<Item>& it, int first, int end, int keep) {
    const int n = end - first;
    if (n <= keep) return 0;
    V lo(kFar), hi(-kFar), ml(kFar), mh(-kFar);
    for (int i = first; i < end; i++) { lo = least(lo, it[i].lo); hi = most(hi, it[i].hi); ml = least(ml, it[i].mid); mh = most(mh, it[i].mid); }
    constexpr int kBins = 16;
    float best = kFar;
    int axis = -1, at = 0;
    auto area = [](V a, V b) { const V d = b - a; return d.x < 0 ? 0.0f : d.x * d.y + d.y * d.z + d.z * d.x; };
    for (int k = 0; k < 3; k++) {
        const float from = part(ml, k), size = part(mh, k) - from;
        if (size <= 1e-9f) continue;
        struct Bin { V lo{kFar}, hi{-kFar}; int n = 0; } bin[kBins];
        for (int i = first; i < end; i++) {
            Bin& b = bin[std::min(kBins - 1, (int)((part(it[i].mid, k) - from) / size * kBins))];
            b.lo = least(b.lo, it[i].lo); b.hi = most(b.hi, it[i].hi); b.n++;
        }
        float right[kBins];
        V l(kFar), h(-kFar);
        int c = 0;
        for (int b = kBins - 1; b > 0; b--) { l = least(l, bin[b].lo); h = most(h, bin[b].hi); c += bin[b].n; right[b] = c ? area(l, h) * c : 0; }
        l = V(kFar); h = V(-kFar); c = 0;
        for (int b = 0; b < kBins - 1; b++) {
            l = least(l, bin[b].lo); h = most(h, bin[b].hi); c += bin[b].n;
            if (!c || c == n) continue;
            const float cost = area(l, h) * c + right[b + 1];
            if (cost < best) { best = cost; axis = k; at = b; }
        }
    }
    if (axis < 0) {  // all in one spot
        return first + n / 2;
    }
    const float from = part(ml, axis), size = part(mh, axis) - from;
    auto m = std::partition(it.begin() + first, it.begin() + end, [&](const Item& i) { return std::min(kBins - 1, (int)((part(i.mid, axis) - from) / size * kBins)) <= at; });
    return (int)(m - it.begin());
}

struct Pair { V lo, hi; int left = -1, right = -1, first = 0, count = 0; };

int buildPairs(std::vector<Item>& it, int first, int end, int keep, std::vector<Pair>& out) {
    // (a stack of its own: a chain of thin triangles can go deep)
    struct Job { int first, end, node; };
    out.push_back({});
    const int root = (int)out.size() - 1;
    std::vector<Job> jobs = {{first, end, root}};
    while (!jobs.empty()) {
        const Job j = jobs.back();
        jobs.pop_back();
        V lo(kFar), hi(-kFar);
        for (int i = j.first; i < j.end; i++) { lo = least(lo, it[i].lo); hi = most(hi, it[i].hi); }
        out[j.node].lo = lo; out[j.node].hi = hi;
        const int m = splitItems(it, j.first, j.end, keep);
        if (!m) { out[j.node].first = j.first; out[j.node].count = j.end - j.first; continue; }
        const int l = (int)out.size();
        out.push_back({}); out.push_back({});
        out[j.node].left = l; out[j.node].right = l + 1;
        jobs.push_back({j.first, m, l});
        jobs.push_back({m, j.end, l + 1});
    }
    return root;
}

}  // namespace

void Shapes::Data::build() {
    const int n = (int)tris.size();
    flat.resize(n);
    std::vector<Item> it;
    it.reserve(n);
    float reach = 0;
    for (int i = 0; i < n; i++) {
        const V a = v(tris[i].a), b = v(tris[i].b), c = v(tris[i].c);
        const V g = cross(b - a, c - a);
        const float l = pat::length(g);
        flat[i] = l > 0 ? g / l : V(0, 1, 0);
        if (l <= 0) continue;
        it.push_back({least(least(a, b), c), most(most(a, b), c), (a + b + c) / 3.0f, i});
        for (V p : {a, b, c}) reach = std::max({reach, std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)});
    }
    off = std::max(1e-5f, reach * 4e-6f);
    if (!it.empty()) {
        std::vector<Pair> pairs;
        pairs.reserve(it.size());
        buildPairs(it, 0, (int)it.size(), 4, pairs);
        // two levels at a time become one node with four boxes
        struct Job { int pair, node; };
        nodes.push_back({});
        std::vector<Job> jobs;
        auto leaf = [&](const Pair& p, Node& nd, int k) {
            nd.to[k] = ~(int)fours.size();
            nd.count[k] = (p.count + 3) / 4;
            for (int g = 0; g < nd.count[k]; g++) {
                Four f{};
                for (int j = 0; j < 4; j++) {
                    const int at = g * 4 + j;
                    f.tri[j] = at < p.count ? it[p.first + at].index : -1;
                    if (f.tri[j] < 0) continue;
                    const V a = v(tris[f.tri[j]].a), e1 = v(tris[f.tri[j]].b) - a, e2 = v(tris[f.tri[j]].c) - a;
                    for (int x = 0; x < 3; x++) { f.a[x][j] = part(a, x); f.e1[x][j] = part(e1, x); f.e2[x][j] = part(e2, x); }
                }
                fours.push_back(f);
            }
        };
        jobs.push_back({0, 0});
        while (!jobs.empty()) {
            const Job j = jobs.back();
            jobs.pop_back();
            int kids[4] = {j.pair, -1, -1, -1}, count = 1;
            while (count < 4) {  // open the biggest box that isn't a leaf
                int big = -1;
                float size = -1;
                for (int k = 0; k < count; k++) {
                    const Pair& p = pairs[kids[k]];
                    const V d = p.hi - p.lo;
                    if (p.left >= 0 && d.x * d.y + d.y * d.z + d.z * d.x > size) { size = d.x * d.y + d.y * d.z + d.z * d.x; big = k; }
                }
                if (big < 0) break;
                const Pair& p = pairs[kids[big]];
                kids[big] = p.left;
                kids[count++] = p.right;
            }
            for (int k = 0; k < 4; k++) {
                const bool here = k < count;
                const Pair p = here ? pairs[kids[k]] : Pair{V(kFar), V(-kFar)};
                for (int x = 0; x < 3; x++) { nodes[j.node].lo[x][k] = part(p.lo, x); nodes[j.node].hi[x][k] = part(p.hi, x); }
                nodes[j.node].count[k] = 0;
                nodes[j.node].to[k] = 0;
                if (!here) continue;
                if (p.left < 0) leaf(p, nodes[j.node], k);
                else {
                    nodes[j.node].to[k] = (int)nodes.size();
                    nodes[j.node].count[k] = -1;
                    jobs.push_back({kids[k], (int)nodes.size()});
                    nodes.push_back({});
                }
            }
        }
    }
    if (!edges.empty()) {
        std::vector<Item> ei;
        for (size_t i = 0; i < edges.size(); i++) {
            const V a = v(edges[i].a), b = v(edges[i].b);
            ei.push_back({least(a, b), most(a, b), (a + b) * 0.5f, (int)i});
        }
        std::vector<Pair> pairs;
        buildPairs(ei, 0, (int)ei.size(), 3, pairs);
        std::vector<SharpEdge> sorted;
        for (const Item& i : ei) sorted.push_back(edges[i.index]);
        edges = std::move(sorted);
        for (const Pair& p : pairs) edgeNodes.push_back({p.lo, p.hi, p.left, p.first, p.count});
    }
}

Hit Shapes::Data::nearest(V o, V d, float far) const {
    Hit h;
    h.t = far;
    if (nodes.empty()) return h;
    auto safe = [](float x) { return std::fabs(x) > 1e-12f ? 1 / x : (x < 0 ? -1e12f : 1e12f); };
    const V inv = {safe(d.x), safe(d.y), safe(d.z)};
    const F4 ox(o.x), oy(o.y), oz(o.z), dx(d.x), dy(d.y), dz(d.z), ix(inv.x), iy(inv.y), iz(inv.z), zero(0.0f);
    const int sx = inv.x < 0, sy = inv.y < 0, sz = inv.z < 0;
    struct Todo { int to, count; float t; } stack[256];
    int top = 0;
    stack[top++] = {0, -1, 0};
    while (top) {
        const Todo now = stack[--top];
        if (now.t > h.t) continue;
        if (now.count > 0) {
            for (int g = ~now.to, end = g + now.count; g < end; g++) {
                const Four& f = fours[g];
                const F4 e1x = F4::load(f.e1[0]), e1y = F4::load(f.e1[1]), e1z = F4::load(f.e1[2]);
                const F4 e2x = F4::load(f.e2[0]), e2y = F4::load(f.e2[1]), e2z = F4::load(f.e2[2]);
                const F4 px = dy * e2z - dz * e2y, py = dz * e2x - dx * e2z, pz = dx * e2y - dy * e2x;
                const F4 det = e1x * px + e1y * py + e1z * pz;
                const F4 tx = ox - F4::load(f.a[0]), ty = oy - F4::load(f.a[1]), tz = oz - F4::load(f.a[2]);
                const F4 one(1.0f), id = one / det, edge(-1e-6f);
                const F4 u = (tx * px + ty * py + tz * pz) * id;
                const F4 qx = ty * e1z - tz * e1y, qy = tz * e1x - tx * e1z, qz = tx * e1y - ty * e1x;
                const F4 w = (dx * qx + dy * qy + dz * qz) * id;
                const F4 t = (e2x * qx + e2y * qy + e2z * qz) * id;
                // (an empty place has det 0: its numbers are not numbers, and every comparison with those is false)
                const int m = which(both(both(under(edge, u), under(edge, w)), both(under(u + w, one - edge), both(under(F4(1e-9f), t), under(t, F4(h.t))))));
                if (!m) continue;
                float tt[4], uu[4], ww[4];
                t.store(tt); u.store(uu); w.store(ww);
                for (int k = 0; k < 4; k++)
                    if (m >> k & 1 && f.tri[k] >= 0 && tt[k] < h.t) h = {tt[k], uu[k], ww[k], f.tri[k]};
            }
            continue;
        }
        const Node& nd = nodes[now.to];
        const F4 x0 = (F4::load(sx ? nd.hi[0] : nd.lo[0]) - ox) * ix, x1 = (F4::load(sx ? nd.lo[0] : nd.hi[0]) - ox) * ix;
        const F4 y0 = (F4::load(sy ? nd.hi[1] : nd.lo[1]) - oy) * iy, y1 = (F4::load(sy ? nd.lo[1] : nd.hi[1]) - oy) * iy;
        const F4 z0 = (F4::load(sz ? nd.hi[2] : nd.lo[2]) - oz) * iz, z1 = (F4::load(sz ? nd.lo[2] : nd.hi[2]) - oz) * iz;
        const F4 in = higher(higher(x0, y0), higher(z0, zero)), out = lower(lower(x1, y1), lower(z1, F4(h.t)));
        const int m = which(under(in, out * F4(1.0000004f)));
        if (!m) continue;
        float t[4];
        in.store(t);
        // the nearest is looked at first: it goes on the stack last
        const int base = top;
        for (int k = 0; k < 4; k++) {
            if (!(m >> k & 1) || !nd.count[k]) continue;
            int at = top++;
            while (at > base && stack[at - 1].t < t[k]) { stack[at] = stack[at - 1]; at--; }
            stack[at] = {nd.to[k], nd.count[k], t[k]};
        }
        if (top > 250) break;
    }
    return h;
}

// The normal n at p, bent towards the other face where p is closer than r to a sharp outside corner: as if it were rounded.
V Shapes::Data::rounded(V p, V n, float r) const {
    if (edgeNodes.empty() || r <= 0) return n;
    int stack[128], top = 0;
    stack[top++] = 0;
    V bend(0.0f);
    float strongest = 0;
    while (top) {
        const EdgeNode& nd = edgeNodes[stack[--top]];
        const V gap = most(most(nd.lo - p, p - nd.hi), V(0.0f));
        if (dot(gap, gap) > r * r) continue;
        if (nd.left >= 0) {
            if (top < 126) { stack[top++] = nd.left; stack[top++] = nd.left + 1; }
            continue;
        }
        for (int i = nd.first; i < nd.first + nd.count; i++) {
            const SharpEdge& e = edges[i];
            const V a = v(e.a), ab = v(e.b) - a;
            const float t = std::clamp(dot(p - a, ab) / std::max(dot(ab, ab), 1e-12f), 0.0f, 1.0f);
            const V off = p - (a + ab * t);
            const float d2 = dot(off, off);
            if (d2 >= r * r) continue;
            const V n1 = v(e.n1), n2 = v(e.n2);
            const float m1 = dot(n, n1), m2 = dot(n, n2);
            if (std::max(m1, m2) < 0.9f) continue;  // an edge of another face
            const float w = 1 - std::sqrt(d2) / r;
            const V half = normalize(n1 + n2 + n * 1e-4f);
            if (w > strongest) strongest = w;
            bend += (half - n) * (w * w * w);  // (at a corner several edges pull; the nearest most)
        }
    }
    if (strongest <= 0) return n;
    const float l = pat::length(bend);
    if (l < 1e-6f) return n;
    // the strongest pull decides how far, all together which way
    const V aim = normalize(n + bend * (1 / std::max(strongest * strongest * strongest, 1e-6f)));
    return normalize(pat::mix(n, aim, strongest));
}

Shapes::Shapes(std::vector<Triangle> tris, std::vector<Body> bodies, std::vector<SharpEdge> edges) : m_data(new Data) {
    m_data->tris = std::move(tris);
    m_data->bodies = std::move(bodies);
    m_data->edges = std::move(edges);
    V l(kFar), h(-kFar);
    for (const Triangle& t : m_data->tris)
        for (Vector3 p : {t.a, t.b, t.c}) { l = least(l, v(p)); h = most(h, v(p)); }
    if (!m_data->tris.empty()) { lo = {l.x, l.y, l.z}; hi = {h.x, h.y, h.z}; }
    m_data->build();
}
Shapes::~Shapes() = default;
size_t Shapes::size() const { return m_data->tris.size(); }

namespace {

// ---------------------------------------------------------------------------
// Random numbers that are spread evenly: a Sobol sequence, shuffled per pixel (Burley 2020)
// ---------------------------------------------------------------------------
uint32_t flipBits(uint32_t x) {
    x = x >> 16 | x << 16;
    x = (x & 0xff00ff00u) >> 8 | (x & 0x00ff00ffu) << 8;
    x = (x & 0xf0f0f0f0u) >> 4 | (x & 0x0f0f0f0fu) << 4;
    x = (x & 0xccccccccu) >> 2 | (x & 0x33333333u) << 2;
    return (x & 0xaaaaaaaau) >> 1 | (x & 0x55555555u) << 1;
}
uint32_t shuffleUp(uint32_t x, uint32_t seed) {
    x += seed;
    x ^= x * 0x6c50b47cu;
    x ^= x * 0xb82f1e52u;
    x ^= x * 0xc7afe638u;
    x ^= x * 0x8d22f6e6u;
    return x;
}
uint32_t shuffleBits(uint32_t x, uint32_t seed) { return flipBits(shuffleUp(flipBits(x), seed)); }
uint32_t sobolY(uint32_t i) {
    uint32_t r = 0;
    for (uint32_t c = 0x80000000u; i; i >>= 1, c ^= c >> 1)
        if (i & 1) r ^= c;
    return r;
}
uint32_t stir(uint32_t a, uint32_t b) {
    a ^= b + 0x9e3779b9u + (a << 6) + (a >> 2);
    a = (a ^ (a >> 16)) * 0x7feb352du;
    a = (a ^ (a >> 15)) * 0x846ca68bu;
    return a ^ (a >> 16);
}
struct Dice {
    uint32_t pixel, pass, dim = 0;
    void two(float& a, float& b) {
        const uint32_t s = stir(pixel, dim++), i = shuffleBits(pass, s);
        a = (shuffleBits(flipBits(i), stir(s, 1)) >> 8) * (1.0f / 16777216.0f);
        b = (shuffleBits(sobolY(i), stir(s, 2)) >> 8) * (1.0f / 16777216.0f);
    }
    float one() { float a, b; two(a, b); return a; }
};

// ---------------------------------------------------------------------------
// The light from all round, and how to aim at its bright places
// ---------------------------------------------------------------------------
struct Light {
    const rnd::Around* around;
    const rnd::Picture* pic;
    float turn, cosT, sinT;
    std::vector<float> rows, cells;  // running sums: over the rows, and along each row
    float total = 0;
    V     onFloor{0.0f};             // what a free floor gets, divided by pi

    Light(const rnd::Around& a, float turnDeg, bool aboveOnly) : around(&a), pic(&a.all), turn(turnDeg), cosT(std::cos(turnDeg * DEG2RAD)), sinT(std::sin(turnDeg * DEG2RAD)) {
        const int w = pic->w, h = pic->h;
        rows.resize(h + 1, 0.0f);
        cells.resize((size_t)(w + 1) * h, 0.0f);
        double sum = 0;
        for (int y = 0; y < h; y++) {
            const float sinV = std::sin((y + 0.5f) / h * PI), cosV = std::cos((y + 0.5f) / h * PI);
            const float size = sinV * (PI / h) * (2 * PI / w);
            double row = 0;
            for (int x = 0; x < w; x++) {
                const V c = v(pic->px[(size_t)y * w + x]);
                cells[(size_t)y * (w + 1) + x] = (float)row;
                if (!aboveOnly || y < h / 2) row += lum(c) * sinV;
                if (cosV > 0) onFloor += c * (cosV * size / PI);
            }
            cells[(size_t)y * (w + 1) + w] = (float)row;
            rows[y] = (float)sum;
            sum += row;
        }
        rows[h] = (float)sum;
        total = (float)sum;
    }
    V toWorld(V d) const { return {d.x * cosT + d.z * sinT, d.y, d.z * cosT - d.x * sinT}; }
    V toPic(V d) const { return {d.x * cosT - d.z * sinT, d.y, d.z * cosT + d.x * sinT}; }
    int cell(V d) const {
        const V q = toPic(d);
        const float u = std::atan2(q.x, q.z) * (0.5f / PI) + 0.5f, a = std::acos(std::clamp(q.y, -1.0f, 1.0f)) / PI;
        return std::min((int)(a * pic->h), pic->h - 1) * pic->w + std::clamp((int)(u * pic->w), 0, pic->w - 1);
    }
    V    from(V d) const { return v(pic->px[cell(d)]); }
    // chance per steradian that aim() picks d
    float chance(V d) const {
        if (total <= 0) return 0;
        const int c = cell(d), y = c / pic->w, x = c % pic->w;
        const float* row = &cells[(size_t)y * (pic->w + 1)];
        return (row[x + 1] - row[x]) / total * (pic->w * pic->h) / (2 * PI * PI * std::max(std::sin((y + 0.5f) / pic->h * PI), 1e-6f));
    }
    V aim(float a, float b) const {
        const int w = pic->w, h = pic->h;
        a *= total;
        const int y = std::clamp((int)(std::upper_bound(rows.begin(), rows.end(), a) - rows.begin()) - 1, 0, h - 1);
        const float* row = &cells[(size_t)y * (w + 1)];
        b *= row[w];
        const int x = std::clamp((int)(std::upper_bound(row, row + w + 1, b) - row) - 1, 0, w - 1);
        const float fy = std::clamp((a - rows[y]) / std::max(rows[y + 1] - rows[y], 1e-20f), 0.0f, 0.9999f);
        const float fx = std::clamp((b - row[x]) / std::max(row[x + 1] - row[x], 1e-20f), 0.0f, 0.9999f);
        const float t = ((x + fx) / w - 0.5f) * 2 * PI, down = (y + fy) / h * PI;
        return toWorld({std::sin(down) * std::sin(t), std::cos(down), std::sin(down) * std::cos(t)});
    }
};

// ---------------------------------------------------------------------------
// What light does at a surface
// ---------------------------------------------------------------------------
struct Surface {
    V     flat, n, smooth;       // the triangle's normal, with its bumps, without them (all on the side the ray came from)
    V     base{0.5f};
    float metal = 0, rough = 0.5f, coat = 0, along = 0, glow = 0;
    V     brush;                 // way of the brush lines
    int   pattern = 0;
    float ior = 1.5f;
    bool  into = true;           // the ray goes into the part
};

// How much a microscopically rough surface (GGX) sends from v to l; all in the frame of the normal (z)
struct Shine {
    float ax, ay;
    float spread(V w) const { return std::sqrt(1 + (sq(ax * w.x) + sq(ay * w.y)) / std::max(w.z * w.z, 1e-12f)); }
    float D(V h) const { const float k = sq(h.x / ax) + sq(h.y / ay) + h.z * h.z; return 1 / (PI * ax * ay * k * k); }
    float G1(V w) const { return 2 / (1 + spread(w)); }
    float G2(V a, V b) const { return 2 / (spread(a) + spread(b)); }
    float chance(V vw, V h) const { return G1(vw) * D(h) / (4 * std::max(vw.z, 1e-6f)); }  // of the direction mirrored in h
    V     facet(V vw, float a, float b) const {  // a visible facet (Heitz 2018)
        const V s = normalize(V(ax * vw.x, ay * vw.y, vw.z));
        const float l = s.x * s.x + s.y * s.y;
        const V t1 = l > 1e-12f ? V(-s.y, s.x, 0) / std::sqrt(l) : V(1, 0, 0), t2 = cross(s, t1);
        const float r = std::sqrt(a), f = 2 * PI * b, p1 = r * std::cos(f), q = 0.5f * (1 + s.z);
        const float p2 = (1 - q) * std::sqrt(std::max(0.0f, 1 - p1 * p1)) + q * r * std::sin(f);
        const V h = t1 * p1 + t2 * p2 + s * std::sqrt(std::max(0.0f, 1 - p1 * p1 - p2 * p2));
        return normalize(V(ax * h.x, ay * h.y, std::max(1e-6f, h.z)));
    }
};
float width(float rough) { return std::max(0.0016f, rough * rough); }
float fifth(float x) { x = std::clamp(1 - x, 0.0f, 1.0f); const float y = x * x; return y * y * x; }
// The share of light a rough mirror sends on (Karis' fit): x * F0 + y
void mirrorShare(float r, float nv, float& x, float& y) {
    const float a = 1 - r, b = 0.0425f - 0.0275f * r, c = 1.04f - 0.572f * r, d = 0.022f * r - 0.04f;
    const float e = std::min(a * a, std::exp2(-9.28f * nv)) * a + b;
    x = -1.04f * e + c;
    y = 1.04f * e + d;
}
// The share of light that a rough mirror sends on after one bounce, by roughness and angle. The rest bounces on between its
// facets and comes out as well, only later: without it rough metals get too dark. Worked out once, by trying.
float oneBounce(float r, float nv) {
    constexpr int N = 16, M = 24;
    static const std::vector<float> table = [] {
        std::vector<float> t;
        for (int j = 0; j < N; j++)
            for (int i = 0; i < N; i++) {
                const float a = width((float)j / (N - 1)), z = std::max(0.02f, (float)i / (N - 1));
                const Shine shine = {a, a};
                const V v(std::sqrt(1 - z * z), 0, z);
                float sum = 0;
                for (int k = 0; k < M * M; k++) {
                    const V h = shine.facet(v, (k % M + 0.5f) / M, (k / M + 0.5f) / M), l = h * (2 * dot(v, h)) - v;
                    if (l.z > 0) sum += shine.G2(v, l) / shine.G1(v);
                }
                t.push_back(sum / (M * M));
            }
        return t;
    }();
    const float x = std::clamp(nv, 0.0f, 1.0f) * (N - 1), y = std::clamp(r, 0.0f, 1.0f) * (N - 1);
    const int i = std::min((int)x, N - 2), j = std::min((int)y, N - 2);
    const float fx = x - i, fy = y - j, *q = &table[(size_t)j * N + i];
    return (q[0] * (1 - fx) + q[1] * fx) * (1 - fy) + (q[N] * (1 - fx) + q[N + 1] * fx) * fy;
}
float glassMirror(float c, float eta) {  // Fresnel for glass; eta = outside / inside as the ray sees it
    const float s2 = eta * eta * (1 - c * c);
    if (s2 >= 1) return 1;
    const float t = std::sqrt(1 - s2), a = (eta * c - t) / (eta * c + t), b = (c - eta * t) / (c + eta * t);
    return 0.5f * (a * a + b * b);
}

// Everything but glass: paint, plastic, metal, with a clear coat over it
struct Skin {
    const Surface& s;
    V     vw;            // towards the eye
    V     t, b, ct, cb;  // frames of the bumpy and the smooth normal
    V     vn, vc;        // vw in them
    Shine shine, coat;
    V     f0, matt;
    float boost = 1;     // light that bounces between the facets before it leaves
    float pCoat = 0, pShine = 0, pMatt = 0;
    float under = 1;     // light the coat lets through

    Skin(const Surface& sf, V view) : s(sf), vw(view) {
        // brush lines set the frame, so that reflections are drawn out square to them
        V line = s.brush - s.n * dot(s.brush, s.n);
        if (s.along > 0 && dot(line, line) > 1e-4f) { t = normalize(line); b = cross(s.n, t); }
        else frame(s.n, t, b);
        frame(s.smooth, ct, cb);
        vn = {dot(vw, t), dot(vw, b), std::max(dot(vw, s.n), 1e-4f)};
        vc = {dot(vw, ct), dot(vw, cb), std::max(dot(vw, s.smooth), 1e-4f)};
        const float a = width(s.rough), k = std::sqrt(1 - 0.9f * std::clamp(s.along, 0.0f, 1.0f));
        shine = {std::max(0.0016f, a * k), std::min(1.0f, a / k)};
        coat = {width(0.03f), width(0.03f)};
        f0 = pat::mix(V(0.04f), s.base, s.metal);
        float x, y;
        mirrorShare(s.rough, vn.z, x, y);
        const V share = f0 * x + V(y);
        boost = 1 / std::max(oneBounce(s.rough, vn.z), 0.1f) - 1;
        matt = s.base * ((1 - s.metal) / PI);
        const float cf = s.coat * (0.04f + 0.96f * fifth(vc.z));
        under = 1 - cf;
        pCoat = s.coat > 0 ? std::max(cf, 0.08f * s.coat) : 0;
        pShine = under * lum(share);
        pMatt = under * lum(s.base) * (1 - s.metal) * (1 - y);
        pShine = std::max(pShine, 0.1f * (pShine + pMatt));
        const float all = std::max(pCoat + pShine + pMatt, 1e-6f);
        pCoat /= all; pShine /= all; pMatt /= all;
    }
    // Light from l that goes to the eye, times the cosine; `chance` is that of pick() giving l
    V value(V l, float& chance) const {
        chance = 0;
        V out(0.0f);
        const float nl = dot(l, s.n);
        if (nl > 1e-5f) {
            const V ln = {dot(l, t), dot(l, b), nl};
            const V h = normalize(ln + vn);
            const float vh = std::max(dot(vn, h), 0.0f);
            const V f = f0 + (V(1.0f) - f0) * fifth(vh);
            const float d = shine.D(h) * shine.G2(vn, ln) / (4 * vn.z);
            out += f * (V(1.0f) + f0 * boost) * (d * under);
            const float in = (1 - 0.04f - 0.96f * fifth(nl)) * (1 - 0.04f - 0.96f * fifth(vn.z)) * 1.08f;
            out += matt * (nl * in * under);
            chance += pShine * shine.chance(vn, h) + pMatt * nl / PI;
        }
        if (s.coat > 0) {
            const V lc = {dot(l, ct), dot(l, cb), dot(l, s.smooth)};
            if (lc.z > 1e-5f) {
                const V h = normalize(lc + vc);
                const float f = 0.04f + 0.96f * fifth(std::max(dot(vc, h), 0.0f));
                out += V(s.coat * f * coat.D(h) * coat.G2(vc, lc) / (4 * vc.z));
                chance += pCoat * coat.chance(vc, h);
            }
        }
        return out;
    }
    V pick(float which, float a, float bb) const {
        if (which < pCoat) {
            const V h = coat.facet(vc, a, bb), l = h * (2 * dot(vc, h)) - vc;
            return ct * l.x + cb * l.y + s.smooth * l.z;
        }
        if (which < pCoat + pShine) {
            const V h = shine.facet(vn, a, bb), l = h * (2 * dot(vn, h)) - vn;
            return t * l.x + b * l.y + s.n * l.z;
        }
        const float r = std::sqrt(a), f = 2 * PI * bb;
        return t * (r * std::cos(f)) + b * (r * std::sin(f)) + s.n * std::sqrt(std::max(0.0f, 1 - a));
    }
};

// ---------------------------------------------------------------------------
// One scene, made ready
// ---------------------------------------------------------------------------
struct Glow { int tri; float area; };

}  // namespace

struct Ready {
    const Scene& sc;
    const Shapes::Data& g;
    Light light;
    std::vector<Glow> glows;
    std::vector<float> glowSum;
    std::vector<int> glowOf;        // by triangle, -1 = gives no light
    float roof;                     // more light than this after a bounce is cut: single bright specks
    V eyeX, eyeY, eyeZ;

    explicit Ready(const Scene& s) : sc(s), g(s.shapes->data()), light(*s.around, s.turn, s.floor), roof(14 / std::max(s.around->exposure, 1e-6f)) {
        eyeZ = normalize(v(s.eye.forward));
        eyeX = normalize(cross(eyeZ, v(s.eye.up)));
        eyeY = cross(eyeX, eyeZ);
        glowSum.push_back(0);
        bool any = false;
        for (const Look& l : s.looks) any = any || l.material.glow > 0;
        if (!any) return;
        glowOf.assign(g.tris.size(), -1);
        for (size_t i = 0; i < g.tris.size(); i++) {
            const Look& l = s.looks[g.tris[i].look];
            if (l.material.glow <= 0) continue;
            const float area = 0.5f * pat::length(cross(v(g.tris[i].b) - v(g.tris[i].a), v(g.tris[i].c) - v(g.tris[i].a)));
            const float power = area * l.material.glow * std::max(lum(v(l.base)), 0.01f);
            if (power <= 0) continue;
            glowOf[i] = (int)glows.size();
            glows.push_back({(int)i, area});
            glowSum.push_back(glowSum.back() + power);
        }
    }

    const Look& lookOf(int tri) const { return sc.looks[g.tris[tri].look]; }
    bool  glass(int tri) const { return lookOf(tri).material.pattern == rnd::kGlass; }
    V     glowLight(const Look& l) const { return v(l.base) * (l.material.glow / sc.around->exposure); }
    float glowShare() const { return glows.empty() ? 0.0f : 0.5f; }  // of the shadow rays
    float glowChance(int tri, V d, float t) const {  // per steradian, of picking the point a ray hit
        const int k = glowOf.empty() ? -1 : glowOf[tri];
        if (k < 0) return 0;
        return glowShare() * (glowSum[k + 1] - glowSum[k]) / glowSum.back() / glows[k].area * t * t / std::max(std::fabs(dot(d, g.flat[tri])), 1e-4f);
    }

    // What light goes through the glass between two points; nothing when something else is in the way
    V through(V o, V d, float far) const {
        V pass(1.0f);
        for (int k = 0; k < 12; k++) {
            const Hit h = g.nearest(o, d, far);
            if (h.tri < 0) return pass;
            if (!glass(h.tri)) return V(0.0f);
            pass *= glassPass(h.tri, d);
            o = o + d * (h.t + g.off);
            far -= h.t + g.off;
        }
        return V(0.0f);
    }
    V glassTint(int tri) const {
        const V c = v(lookOf(tri).base);
        return {std::sqrt(c.x), std::sqrt(c.y), std::sqrt(c.z)};  // twice through the surface gives the colour
    }
    V glassPass(int tri, V d) const {
        const float c = std::fabs(dot(d, g.flat[tri]));
        return glassTint(tri) * (1 - (0.04f + 0.96f * fifth(c)));
    }

    Surface at(const Hit& h, V p, V d, float px) const {
        const Triangle& t = g.tris[h.tri];
        const Look& lk = lookOf(h.tri);
        const rnd::Material& m = lk.material;
        Surface s;
        s.flat = g.flat[h.tri];
        s.into = dot(d, s.flat) < 0;
        V n = v(t.na) * (1 - h.u - h.v) + v(t.nb) * h.u + v(t.nc) * h.v;
        n = dot(n, n) > 1e-8f && dot(n, s.flat) > 0 ? normalize(n) : s.flat;
        if (sc.edge > 0 && s.into) {
            const V soft = g.rounded(p, n, sc.edge);
            // at the outline the rounding would look away from the eye: only as far as still can be seen
            const float was = -dot(n, d);
            float k = 1;
            while (k > 0.05f && -dot(normalize(pat::mix(n, soft, k)), d) < 0.45f * was) k *= 0.7f;
            if (k > 0.05f) n = normalize(pat::mix(n, soft, k));
        }
        if (!s.into) { s.flat = -s.flat; n = -n; }
        s.base = v(lk.base);
        s.metal = m.metal; s.rough = m.rough; s.coat = m.coat; s.glow = m.glow; s.along = m.along;
        s.pattern = m.pattern; s.ior = m.ior;
        const Body& body = g.bodies[t.body];
        V bumpy = n;
        if (m.pattern != rnd::kPlain && m.pattern != rnd::kGlass) {
            const bool up = m.pattern == rnd::kLayers;  // printed layers lie flat whichever way the part was made
            const V q = up ? V(p.x, p.y - sc.floorY, p.z) : moveBy(body.toPart, p);
            const V qn = up ? n : normalize(turnBy(body.toPart, n));
            const pat::PatLook o = pat::patLook(m.pattern, q, qn, s.base, v(lk.second), s.rough, s.metal, m.scale);
            s.base = o.base; s.rough = std::clamp(o.rough, 0.0f, 1.0f); s.metal = o.metal;
            const V bn = pat::patNormal(m.pattern, q, qn, m.scale, m.bump, px);
            bumpy = up ? bn : normalize(turnBack(body.toPart, bn));
        }
        if (m.along > 0) s.brush = turnBack(body.toPart, V(1, 0, 0));
        for (const Decal& dc : sc.decals) {
            if (dc.body != t.body || !dc.pic) continue;
            const V off = p - v(dc.at);
            if (std::fabs(dot(off, v(dc.out))) > dc.depth || dot(n, v(dc.out)) < 0.17f) continue;
            const float x = dot(off, v(dc.right)) / dc.w + 0.5f, y = 0.5f - dot(off, v(dc.up)) / dc.h;
            if (x < 0 || x >= 1 || y < 0 || y >= 1) continue;
            const float fx = x * dc.picW - 0.5f, fy = y * dc.picH - 0.5f;
            const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
            V c(0.0f);
            float a = 0;
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    const Color q = (*dc.pic)[(size_t)std::clamp(y0 + j, 0, dc.picH - 1) * dc.picW + std::clamp(x0 + i, 0, dc.picW - 1)];
                    const float w = (i ? fx - x0 : 1 - fx + x0) * (j ? fy - y0 : 1 - fy + y0) * q.a / 255.0f;
                    c += v(rnd::linear(q)) * w;
                    a += w;
                }
            if (a <= 0.002f) continue;
            const float k = a * dc.opacity;
            s.base = pat::mix(s.base, c / a, k);
            s.metal *= 1 - k;
            s.glow *= 1 - k;
            s.rough = pat::mix(s.rough, 0.35f, k * 0.7f);
            if (s.pattern == rnd::kGlass && k > 0.5f) s.pattern = rnd::kPlain;
            bumpy = normalize(pat::mix(bumpy, n, k * 0.7f));
        }
        // a normal that looks away from the eye would give black spots
        auto face = [&](V a) { const float c = dot(a, d); return c > -0.02f ? normalize(a - d * (c + 0.02f)) : a; };
        s.smooth = face(n);
        s.n = face(bumpy);
        return s;
    }

    // A ray that leaves a round face starts on the round shape, not on the flat triangle in its place: else the triangles
    // show where the light only just gets past (Hanika 2021)
    V leave(const Hit& h, V p, V side) const {
        const Triangle& t = g.tris[h.tri];
        const float w = 1 - h.u - h.v, s = dot(side, g.flat[h.tri]) < 0 ? -1.0f : 1.0f;
        V up(0.0f);
        const Vector3 *c[3] = {&t.a, &t.b, &t.c}, *n[3] = {&t.na, &t.nb, &t.nc};
        const float k[3] = {w, h.u, h.v};
        for (int i = 0; i < 3; i++) {
            const V cn = v(*n[i]) * s;
            up += cn * (-std::min(0.0f, dot(p - v(*c[i]), cn)) * k[i]);
        }
        return p + up + side * g.off;
    }

    struct Seen {
        V light{0.0f}; float alpha = 1; V colour{0.0f}, normal{0.0f};
        float aimed = 0, reached = 0;  // floor seen by the eye: light that was looked for, and how much of it got there
    };
    Seen trace(V o, V d, Dice& dice, float px, float open) const;
};

// Follows one path of light backwards from the eye. open: how much of its light the floor gets in this pixel, as far as known.
Ready::Seen Ready::trace(V o, V d, Dice& dice, float px, float open) const {
    Seen out;
    const rnd::Around& ar = *sc.around;
    V beta(1.0f);
    float chance = 0;        // of the last direction, for weighing it against aiming at the lamps
    bool  sharp = true;      // no lamp was aimed at from the last surface: what the ray finds counts in full
    bool  straight = true;   // still what the eye sees directly (or through glass): the backdrop shows
    bool  clear = true;      // ... or in mirrors
    bool  soft = false;      // after a matt surface glass no longer bends light: the lamps are aimed at straight through it
    bool  marked = false;    // colour and normal for smoothing the grain are noted
    int   bounces = 0;
    // A free floor looks exactly like the backdrop under the horizon. A ray from it only tells what the part takes away:
    // so an empty floor has no grain at all. In shadow it is the other way round, and the ray tells what gets there: `open` is
    // how much of each. (Any mix gives the same picture in the end.)
    struct { bool on = false; V shows{0.0f}, share{0.0f}, pass{1.0f}; bool catches = false, first = false; float open = 1; } floor;

    auto add = [&](V c) {
        if (bounces > 0) { const float l = lum(c), most = soft ? roof * 0.25f : roof; if (l > most) c *= most / l; }
        out.light += c;
    };
    auto mark = [&](V colour, V normal) { if (!marked) { marked = true; out.colour = colour; out.normal = normal; } };

    for (int step = 0; step < 40; step++) {
        const Hit h = g.nearest(o, d, kFar);
        const float ft = sc.floor && !floor.on && d.y < -1e-6f && o.y > sc.floorY ? (sc.floorY - o.y) / d.y : kFar;

        if (ft < h.t) {
            // ---- the floor ----
            const V p = o + d * ft;
            const Vector3 dd = {d.x, d.y, d.z};
            V shows = v(rnd::floorColour(ar, dd, sc.back, sc.backColour));
            if (!clear) {  // light it sends on to the part: no more than a real floor would
                const float most = 0.75f * lum(light.onFloor), l = lum(shows);
                if (l > most) shows *= most / l;
            }
            const bool catches = sc.back == rnd::kBackNone && straight;
            if (straight) mark(V(1.0f), V(0, 1, 0));
            const V up(0, 1, 0);
            const V from = p + up * (g.off * 2);
            float a, b;
            if (sc.mirror > 0 && bounces < 3) {
                const float k = sc.mirror * (0.3f + 0.7f * std::pow(1 - std::max(-d.y, 0.0f), 4.0f));
                if (dice.one() < k) {
                    dice.two(a, b);
                    const Shine sh{width(sc.mirrorRough), width(sc.mirrorRough)};
                    const V w = {-d.x, -d.z, -d.y};  // (its frame: z is up)
                    const V m = sh.facet(w, a, b);
                    const V r = m * (2 * dot(w, m)) - w;
                    if (r.z > 1e-4f) {
                        const V rd = {r.x, r.z, r.y};
                        // only the part shows in the floor: the backdrop is in its colour already
                        if (g.nearest(from, rd, kFar).tri >= 0) {
                            o = from; d = rd;
                            sharp = true; straight = false; bounces++;
                            continue;
                        }
                    }
                } else dice.two(a, b);
            }
            // half the rays aim at the lamps, half go anywhere
            const float which = dice.one();
            dice.two(a, b);
            V w;
            if (which < 0.5f && light.total > 0) w = light.aim(a, b);
            else {
                const float r = std::sqrt(a), f = 2 * PI * b;
                w = {r * std::cos(f), std::sqrt(std::max(0.0f, 1 - a)), r * std::sin(f)};
            }
            if (w.y <= 1e-5f) { out.light += catches ? V(0.0f) : beta * shows; if (catches) out.alpha = 0; return out; }
            const float q = 0.5f * light.chance(w) + 0.5f * w.y / PI;
            const V got = light.from(w) * (w.y / PI / q);
            const V e = light.onFloor;
            floor.on = true;
            floor.shows = beta * shows;
            floor.share = {got.x / std::max(e.x, 1e-6f), got.y / std::max(e.y, 1e-6f), got.z / std::max(e.z, 1e-6f)};
            floor.pass = V(1.0f);
            floor.catches = catches;
            floor.first = straight;
            floor.open = straight ? open : 1.0f;
            // what the part sends to the floor
            beta = beta * shows / V(std::max(e.x, 1e-6f), std::max(e.y, 1e-6f), std::max(e.z, 1e-6f)) * (w.y / PI / q);
            o = from; d = w;
            straight = clear = false; soft = true; sharp = true; bounces++;
            continue;
        }

        if (h.tri < 0) {
            // ---- out of the scene ----
            if (floor.on) {
                const V left = V(floor.open) + floor.share * (floor.pass - V(floor.open));
                if (floor.first) { out.aimed = lum(floor.share); out.reached = lum(floor.share * floor.pass); }
                if (floor.catches) out.alpha = 1 - lum(left);
                else out.light += floor.shows * left;
                return out;
            }
            const Vector3 dd = {d.x, d.y, d.z};
            if (straight) {
                if (sc.back == rnd::kBackNone) { out.alpha = bounces || step ? 1 - lum(beta) : 0; return out; }
                mark(V(1.0f), V(0.0f));
                out.light += beta * v(d.y < 0 && !(sc.back == rnd::kBackAround && ar.seen) ? rnd::floorColour(ar, dd, sc.back, sc.backColour) : rnd::backdrop(ar, dd, sc.turn, sc.back, sc.backColour));
                return out;
            }
            float weigh = 1;
            if (!sharp) {
                const float l = (1 - glowShare()) * light.chance(d);
                weigh = chance * chance / (chance * chance + l * l);
            }
            // (under the horizon there is a floor that is switched off or behind the eye: no lamps there)
            add(beta * (sharp && clear ? v(rnd::lookUp(ar.all, dd, sc.turn)) : light.from(d)) * weigh);
            return out;
        }

        // ---- the part ----
        const V p = o + d * h.t;
        if (soft && glass(h.tri)) {
            const V pass = glassPass(h.tri, d);
            beta *= pass;
            floor.pass *= pass;
            o = p + d * g.off;
            continue;
        }
        if (floor.on) {
            const V left = (V(1.0f) - floor.share) * floor.open;
            if (floor.first) out.aimed = lum(floor.share);
            if (floor.catches) { out.alpha = 1 - lum(left); return out; }
            out.light += floor.shows * left;
            floor.on = false;
        }
        const Surface s = at(h, p, d, bounces == 0 ? px * h.t : 0.0f);
        if (s.glow > 0 && s.into) {
            const V e = glowLight(lookOf(h.tri));
            float weigh = 1;
            if (!sharp) { const float l = glowChance(h.tri, d, h.t); weigh = chance * chance / (chance * chance + l * l); }
            mark(V(1.0f), s.n);
            add(beta * e * weigh);
            return out;
        }
        const V vw = -d;
        float a, b;
        if (s.pattern == rnd::kGlass) {
            const float eta = s.into ? 1 / s.ior : s.ior;
            const Shine sh{width(s.rough), width(s.rough)};
            V t1, t2;
            frame(s.smooth, t1, t2);
            const V vn = {dot(vw, t1), dot(vw, t2), std::max(dot(vw, s.smooth), 1e-4f)};
            dice.two(a, b);
            const V m = sh.ax < 0.002f ? V(0, 0, 1) : sh.facet(vn, a, b);
            const V hw = t1 * m.x + t2 * m.y + s.smooth * m.z;
            const float c = std::max(dot(vw, hw), 1e-4f);
            const float f = glassMirror(c, eta);
            if (dice.one() < f) {
                d = normalize(hw * (2 * c) - vw);
                if (dot(d, s.flat) < 0) d = normalize(d - s.flat * (2 * dot(d, s.flat)));
                o = p + s.flat * g.off;
                if (s.into) { mark(V(1.0f), s.n); straight = false; }
            } else {
                const float k = std::sqrt(std::max(0.0f, 1 - eta * eta * (1 - c * c)));
                d = normalize(hw * (eta * c - k) - vw * eta);
                beta *= glassTint(h.tri);
                if (dot(d, s.flat) > 0) d = normalize(d - s.flat * (2 * dot(d, s.flat)));
                o = p - s.flat * g.off;
            }
            sharp = true;
            if (step > 6) bounces++;
            if (bounces > 8) return out;
            continue;
        }
        const Skin skin(s, vw);
        if (!marked) {
            // through a mirror the grain follows what is seen in it
            const bool mirror = s.metal > 0.8f && s.rough < 0.12f && bounces < 2;
            if (!mirror) mark(most(s.base, V(0.04f)), s.n);
        }
        const V from = leave(h, p, s.flat);
        // aim at a lamp
        {
            const float which = dice.one();
            dice.two(a, b);
            const float gs = glowShare();
            if (which < gs) {
                const float at = std::min((which / gs) * glowSum.back(), glowSum.back() * 0.999999f);
                const int k = std::clamp((int)(std::upper_bound(glowSum.begin(), glowSum.end(), at) - glowSum.begin()) - 1, 0, (int)glows.size() - 1);
                const Triangle& t = g.tris[glows[k].tri];
                const float r = std::sqrt(a);
                const V q = v(t.a) * (1 - r) + v(t.b) * (r * (1 - b)) + v(t.c) * (r * b);
                const V to = q - from;
                const float len = pat::length(to);
                const V l = to / std::max(len, 1e-9f);
                if (len > g.off * 4 && dot(l, s.flat) > 0 && dot(l, g.flat[glows[k].tri]) < 0) {
                    float other;
                    const V f = skin.value(l, other);
                    if (lum(f) > 0) {
                        const float ch = glowChance(glows[k].tri, l, len);
                        const V pass = through(from, l, len - g.off * 4);
                        add(beta * f * pass * glowLight(lookOf(glows[k].tri)) * (ch / (ch * ch + other * other)));
                    }
                }
            } else if (light.total > 0) {
                const V l = light.aim(a, b);
                if (dot(l, s.flat) > 0) {
                    float other;
                    const V f = skin.value(l, other);
                    const float ch = (1 - gs) * light.chance(l);
                    if (ch > 0 && lum(f) > 0) {
                        const V pass = through(from, l, kFar);
                        if (lum(pass) > 0) add(beta * f * pass * light.from(l) * (ch / (ch * ch + other * other)));
                    }
                }
            }
        }
        // and on
        const float which = dice.one();
        dice.two(a, b);
        V l = skin.pick(which, a, b);
        const V f = skin.value(l, chance);
        if (chance <= 1e-9f || !(lum(f) > 0)) return out;  // (down between the facets)
        // a bump or a rounded edge can send light into the flat triangle under it: up again
        if (dot(l, s.flat) <= 1e-5f) l = normalize(l - s.flat * (2 * dot(l, s.flat) - 1e-4f));
        beta *= f / chance;
        o = from;
        d = l;
        bounces++;
        sharp = false;
        straight = false;
        if (which >= skin.pCoat + skin.pShine || s.rough > 0.3f) soft = true;
        if (soft || s.rough > 0.15f) clear = false;
        if (bounces > 7) return out;
        if (bounces > 2) {
            const float stay = std::clamp(std::max({beta.x, beta.y, beta.z}), 0.05f, 0.97f);
            if (dice.one() > stay) return out;
            beta *= 1 / stay;
        }
        if (!(lum(beta) > 1e-5f)) return out;  // (also when it isn't a number)
    }
    return out;
}

// ---------------------------------------------------------------------------
// The picture: tiles on all cores
// ---------------------------------------------------------------------------
namespace { constexpr int kTile = 16; }

void Tracer::start(std::shared_ptr<const Scene> scene, int w, int h, int passes, float clean, int threads) {
    stop();
    m_scene = std::move(scene);
    m_w = std::max(1, w); m_h = std::max(1, h);
    m_tw = (m_w + kTile - 1) / kTile; m_th = (m_h + kTile - 1) / kTile;
    m_goal = std::max(1, passes);
    m_clean = clean;
    m_px.assign((size_t)m_w * m_h, Pixel{});
    m_tiles.reset(new Tile[(size_t)m_tw * m_th]);
    m_next = 0; m_work = 0; m_first = 0;
    m_left = m_tw * m_th;
    m_quit = false;
    const int n = threads > 0 ? threads : cores();
    m_running = n;
    for (int k = 0; k < n; k++) m_threads.emplace_back([this] { work(); m_running--; });
}

void Tracer::stop() {
    m_quit = true;
    for (std::thread& t : m_threads) t.join();
    m_threads.clear();
}

float Tracer::progress() const {
    if (!m_w) return 0;
    if (!m_left) return 1;
    return (float)((double)m_work / ((double)m_tw * m_th * m_goal));
}

int Tracer::passes() const { return !m_w || m_first < m_tw * m_th ? 0 : std::max<int>(1, (int)(m_work / (m_tw * m_th))); }

void Tracer::work() {
    const Ready r(*m_scene);
    const Eye& e = m_scene->eye;
    const int tiles = m_tw * m_th;
    const V eye = v(e.pos);
    const float wide = e.height * m_w / m_h, px = e.height / m_h;
    int idle = 0;
    while (!m_quit && m_left > 0) {
        // from the middle of the picture outwards would be nicer to look at, but rows are kinder to the memory
        const int64_t job = m_next++;
        const int ti = (int)(job % tiles);
        Tile& t = m_tiles[ti];
        if (t.done) { if (++idle > tiles) { std::this_thread::yield(); idle = 0; } continue; }
        if (t.busy.test_and_set(std::memory_order_acquire)) continue;  // somebody is still at the pass before this one
        if (t.done) { t.busy.clear(std::memory_order_release); continue; }
        idle = 0;
        const int tx = ti % m_tw * kTile, ty = ti / m_tw * kTile;
        // the first passes one by one, so there is soon something to see; later several at a time
        const int todo = std::min(m_goal - t.passes, t.passes < 8 ? 1 : 4);
        for (int k = 0; k < todo && !m_quit; k++) {
            const int pass = t.passes;
            for (int y = ty; y < std::min(ty + kTile, m_h); y++)
                for (int x = tx; x < std::min(tx + kTile, m_w); x++) {
                    Dice dice{stir((uint32_t)x * 1973u + 17u, (uint32_t)y * 9277u + 3u), (uint32_t)pass};
                    float a, b;
                    dice.two(a, b);
                    // edges look best when a pixel reaches a little into its neighbours
                    auto tent = [](float u) { return u < 0.5f ? std::sqrt(2 * u) - 1 : 1 - std::sqrt(2 - 2 * u); };
                    const float sx = ((x + 0.5f + tent(a) * 0.8f) / m_w - 0.5f) * wide, sy = (0.5f - (y + 0.5f + tent(b) * 0.8f) / m_h) * e.height;
                    V o = eye, d;
                    if (e.flat) { o = eye + r.eyeX * sx + r.eyeY * sy; d = r.eyeZ; }
                    else d = normalize(r.eyeZ + r.eyeX * sx + r.eyeY * sy);
                    if (e.blur > 0) {
                        dice.two(a, b);
                        const V sharp = o + d * (e.focus / std::max(dot(d, r.eyeZ), 1e-4f));
                        const float rr = std::sqrt(a) * e.blur, f = 2 * PI * b;
                        o = o + r.eyeX * (rr * std::cos(f)) + r.eyeY * (rr * std::sin(f));
                        d = normalize(sharp - o);
                    }
                    Pixel& p = m_px[(size_t)y * m_w + x];
                    const float open = pass > 1 && p.reached < p.aimed ? p.reached / p.aimed : 1.0f;  // (only from passes before this one)
                    const Ready::Seen s = r.trace(o, d, dice, e.flat ? 0.0f : px, open);
                    const float l = lum(s.light);
                    if (!std::isfinite(l)) continue;
                    p.aimed += s.aimed; p.reached += s.reached;
                    p.r += s.light.x; p.g += s.light.y; p.b += s.light.z; p.a += s.alpha; p.sq += l * l;
                    p.cr += s.colour.x; p.cg += s.colour.y; p.cb += s.colour.z; p.cq += dot(s.colour, s.colour);
                    p.nx += s.normal.x; p.ny += s.normal.y; p.nz += s.normal.z;
                }
            if (t.passes++ == 0) m_first++;
            m_work++;
        }
        settle(t, tx, ty);
        t.busy.clear(std::memory_order_release);
    }
}

// Is the tile good enough?
void Tracer::settle(Tile& t, int tx, int ty) {
    bool done = t.passes >= m_goal;
    if (!done && m_clean > 0 && t.passes >= 16 && t.passes % 8 == 0) {
        const float n = (float)t.passes, ex = m_scene->around->exposure;
        float sum = 0, worst = 0;
        int count = 0;
        for (int y = ty; y < std::min(ty + kTile, m_h); y++)
            for (int x = tx; x < std::min(tx + kTile, m_w); x++) {
                const Pixel& p = m_px[(size_t)y * m_w + x];
                const float mean = lum(V(p.r, p.g, p.b)) / n, var = std::max(0.0f, p.sq / n - mean * mean) / n;
                const float g = std::sqrt(var) * ex / (mean * ex + 0.25f);  // as the eye sees it: dark places count for less than their share
                sum += g; count++;
                worst = std::max(worst, g);
            }
        done = sum / count < m_clean && worst < m_clean * 6;
    }
    if (!done) return;
    t.done = true;
    m_work += m_goal - t.passes;
    m_left--;
}

Vector3 Tracer::light(int x, int y) const {
    const Pixel& p = m_px[(size_t)y * m_w + x];
    const float n = (float)std::max(1, m_tiles[(size_t)(y / kTile) * m_tw + x / kTile].passes);
    return {p.r / n, p.g / n, p.b / n};
}

// ---------------------------------------------------------------------------
// From light to a picture
// ---------------------------------------------------------------------------
namespace {
float film(float c) { return std::clamp((c * (2.51f * c + 0.03f)) / (c * (2.43f * c + 0.59f) + 0.14f), 0.0f, 1.0f); }  // the curve of a camera (ACES)
}

static V shown(V c, const Tone& t) {  // 0..255
    c *= t.exposure;
    c = {c.x * (1 + 0.35f * t.warmth), c.y * (1 + 0.04f * t.warmth), c.z * (1 - 0.35f * t.warmth)};
    if (t.contrast != 0) {
        auto bend = [&](float x) { return 0.18f * std::pow(std::max(x, 0.0f) / 0.18f, 1 + 0.6f * t.contrast); };
        c = {bend(c.x), bend(c.y), bend(c.z)};
    }
    if (t.saturation != 1) c = pat::mix(V(lum(c)), c, t.saturation);
    auto out = [](float x) { return std::pow(film(std::max(x, 0.0f)), 1 / 2.2f) * 255; };
    return {out(c.x), out(c.y), out(c.z)};
}

Color tone(Vector3 light, const Tone& t) {
    const V c = shown(v(light), t);
    return {(unsigned char)(c.x + 0.5f), (unsigned char)(c.y + 0.5f), (unsigned char)(c.z + 0.5f), 255};
}

Vector3 lightFor(Color shown, float exposure) {
    const Vector3 y = rnd::linear(shown);
    auto back = [&](float s) {  // the curve backwards
        s = std::clamp(s, 0.0f, 0.9995f);
        const float a = 2.51f - 2.43f * s, b = 0.03f - 0.59f * s, c = -0.14f * s;
        return (-b + std::sqrt(std::max(0.0f, b * b - 4 * a * c))) / (2 * a) / exposure;
    };
    return {back(y.x), back(y.y), back(y.z)};
}

std::vector<Color> Tracer::picture(const Tone& t, bool smooth, const std::atomic<bool>* quit) const {
    const int W = m_w, H = m_h;
    const size_t N = (size_t)W * H;
    struct Dot { V c; float a, var; V col, n; float cv, nv; };  // cv, nv: how unsure colour and direction still are
    std::vector<Dot> px(N);
    for (int k = 0; k < m_tw * m_th; k++) {
        Tile& tile = m_tiles[k];
        while (tile.busy.test_and_set(std::memory_order_acquire)) std::this_thread::yield();
        const float n = 1.0f / std::max(1, tile.passes);
        const int tx = k % m_tw * kTile, ty = k / m_tw * kTile;
        for (int y = ty; y < std::min(ty + kTile, H); y++)
            for (int x = tx; x < std::min(tx + kTile, W); x++) {
                const Pixel& p = m_px[(size_t)y * W + x];
                Dot& d = px[(size_t)y * W + x];
                d.c = V(p.r, p.g, p.b) * n;
                d.a = p.a * n;
                const float m = lum(d.c);
                d.var = tile.passes > 1 ? std::max(0.0f, p.sq * n - m * m) / (tile.passes - 1) : m * m + 0.01f;
                d.col = V(p.cr, p.cg, p.cb) * n;
                d.n = V(p.nx, p.ny, p.nz) * n;
                const float few = 1.0f / std::max(1, tile.passes - 1);
                d.cv = std::max(0.0f, p.cq * n - dot(d.col, d.col)) * few;
                d.nv = std::max(0.0f, 1 - dot(d.n, d.n)) * few;
            }
        tile.busy.clear(std::memory_order_release);
    }
    const int threads = std::clamp((int)std::thread::hardware_concurrency(), 1, 64);
    auto rows = [&](auto f) {
        std::vector<std::thread> pool;
        std::atomic<int> next{0};
        for (int k = 0; k < threads; k++) pool.emplace_back([&] { for (int y; (y = next++) < H && !(quit && *quit);) f(y); });
        for (std::thread& th : pool) th.join();
    };
    if (smooth) {
        // The grain is evened out between pixels that belong together: same colour, same direction, and no more different in light
        // than their grain explains. Five rounds, each reaching twice as far (à trous). The colour of the surface is taken out
        // first and put back after, so patterns stay sharp.
        const float ex = t.exposure;
        // Out of focus a pixel sees many colours and directions, which have grain themselves: then the colour stays in, and only
        // what differs by more than its own grain counts as different.
        const bool lens = m_scene && m_scene->eye.blur > 0;
        auto inks = [&](size_t i) { return lens ? V(1.0f) : most(px[i].col, V(0.03f)); };
        std::vector<V> c(N), c2(N);
        std::vector<float> va(N), va2(N);
        for (size_t i = 0; i < N; i++) {
            const V k = inks(i);
            c[i] = px[i].c * ex / k;
            const float lk = std::max(lum(k), 0.03f);
            va[i] = px[i].var * ex * ex / (lk * lk);
        }
        // single bright specks: no brighter than the brightest neighbour but one
        rows([&](int y) {
            for (int x = 0; x < W; x++) {
                const size_t me = (size_t)y * W + x;
                const float straightness = dot(px[me].n, px[me].n);
                if (!lens && straightness < 0.96f && straightness > 1e-6f) { c2[me] = c[me]; continue; }  // an outline: made of two things
                float first = 0, second = 0;
                for (int j = std::max(0, y - 1); j <= std::min(H - 1, y + 1); j++)
                    for (int i = std::max(0, x - 1); i <= std::min(W - 1, x + 1); i++) {
                        if (i == x && j == y) continue;
                        const float l = lum(c[(size_t)j * W + i]);
                        if (l > first) { second = first; first = l; } else if (l > second) second = l;
                    }
                const float l = lum(c[me]), most = second * 1.15f + 0.01f;
                c2[me] = l > most && va[me] > 1e-5f * l * l ? c[me] * (most / l) : c[me];
            }
        });
        c.swap(c2);
        // the grain itself is known only roughly: average it over the neighbours
        rows([&](int y) {
            for (int x = 0; x < W; x++) {
                float s = 0, w = 0;
                for (int j = std::max(0, y - 1); j <= std::min(H - 1, y + 1); j++)
                    for (int i = std::max(0, x - 1); i <= std::min(W - 1, x + 1); i++) { const float k = i == x && j == y ? 2.0f : 1.0f; s += va[(size_t)j * W + i] * k; w += k; }
                va2[(size_t)y * W + x] = s / w;
            }
        });
        va.swap(va2);
        static const float kernel[3] = {0.375f, 0.25f, 0.0625f};
        for (int round = 0; round < 5; round++) {
            const int step = 1 << round;
            rows([&](int y) {
                for (int x = 0; x < W; x++) {
                    const size_t i = (size_t)y * W + x;
                    const Dot& me = px[i];
                    if (va[i] < 1e-9f) { c2[i] = c[i]; va2[i] = va[i]; continue; }
                    const float ml = lum(c[i]);
                    V sum(0.0f);
                    float w = 0, vs = 0;
                    for (int dy = -2; dy <= 2; dy++) {
                        const int yy = y + dy * step;
                        if (yy < 0 || yy >= H) continue;
                        for (int dx = -2; dx <= 2; dx++) {
                            const int xx = x + dx * step;
                            if (xx < 0 || xx >= W) continue;
                            const size_t j = (size_t)yy * W + xx;
                            float k = kernel[std::abs(dx)] * kernel[std::abs(dy)];
                            if (j != i) {
                                const Dot& o = px[j];
                                const V dn = o.n - me.n, dc = o.col - me.col;
                                const float dl = lum(c[j]) - ml;
                                const float ddn = lens ? std::max(0.0f, dot(dn, dn) - 4 * (me.nv + o.nv)) : dot(dn, dn), ddc = lens ? std::max(0.0f, dot(dc, dc) - 4 * (me.cv + o.cv)) : dot(dc, dc);
                                const float far = ddn * 60 + ddc * 120 + sq(o.a - me.a) * 50 + dl * dl / (6.0f * (va[i] + va[j]) + 1e-8f);
                                if (far > 12) continue;
                                k *= std::exp(-far);
                            }
                            sum += c[j] * k;
                            w += k;
                            vs += va[j] * k * k;
                        }
                    }
                    c2[i] = sum / w;
                    va2[i] = vs / (w * w);
                }
            });
            c.swap(c2);
            va.swap(va2);
        }
        // An outline pixel is made of what is on both sides of it, so it belongs with neither: it keeps its own light, as far as
        // that lies between the evened out pixels beside it.
        auto outline = [&](size_t i) { const float nn = dot(px[i].n, px[i].n); return nn < 0.96f && nn > 1e-6f; };
        for (size_t i = 0; i < N; i++) c[i] = c[i] * inks(i) / ex;
        rows([&](int y) {
            for (int x = 0; x < W; x++) {
                const size_t me = (size_t)y * W + x;
                c2[me] = c[me];
                if (lens || !outline(me)) continue;
                V lo(1e30f), hi(0.0f);
                int sides = 0;
                for (int j = std::max(0, y - 1); j <= std::min(H - 1, y + 1); j++)
                    for (int i = std::max(0, x - 1); i <= std::min(W - 1, x + 1); i++) {
                        const size_t o = (size_t)j * W + i;
                        if (outline(o)) continue;
                        lo = least(lo, c[o]); hi = most(hi, c[o]);
                        sides++;
                    }
                // (much brighter than that, and not by chance: light on the edge itself)
                const bool glint = sides >= 2 && lum(px[me].c) - lum(hi) > 1.5f * std::sqrt(px[me].var);
                if (sides >= 2) c2[me] = glint ? px[me].c : least(most(px[me].c, lo), hi);
            }
        });
        for (size_t i = 0; i < N; i++) px[i].c = c2[i];
    }
    std::vector<Color> out(N);
    rows([&](int y) {
        for (int x = 0; x < W; x++) {
            const Dot& d = px[(size_t)y * W + x];
            const float a = std::clamp(d.a, 0.0f, 1.0f);
            const V c = shown(a > 0.002f ? d.c / a : V(0.0f), t);
            // a little noise in the rounding hides the stripes that 256 levels give a soft gradient
            const uint32_t h = stir((uint32_t)x * 7919u, (uint32_t)y * 104729u);
            auto level = [&](float x8, int k) { return (unsigned char)std::clamp(x8 + 0.02f + 0.96f * ((h >> (8 * k)) & 0xff) / 255.0f, 0.0f, 255.0f); };
            const Color q = {level(c.x, 0), level(c.y, 1), level(c.z, 2), (unsigned char)(a * 255 + 0.5f)};
            out[(size_t)y * W + x] = q;
        }
    });
    return out;
}

// ---------------------------------------------------------------------------
// In the background
// ---------------------------------------------------------------------------
void Job::start(std::function<std::shared_ptr<const Scene>()> make, int w, int h, int passes, float clean, const Tone& tone, double every) {
    stop();
    m_make = std::move(make);
    m_w = w; m_h = h; m_passes = passes; m_clean = clean; m_every = every;
    m_tone = tone;
    m_picture.clear();
    m_fresh = false;
    m_quit = m_done = m_enough = false;
    m_seconds = 0;
    m_thread = std::thread([this] { run(); });
}

void Job::stop() {
    m_quit = true;
    if (m_thread.joinable()) m_thread.join();
    m_tracer.stop();
}

void Job::setTone(const Tone& t) {
    std::lock_guard<std::mutex> g(m_lock);
    m_tone = t;
    m_toneNo++;
}

bool Job::take(std::vector<Color>& picture) {
    std::lock_guard<std::mutex> g(m_lock);
    if (!m_fresh) return false;
    m_fresh = false;
    picture.swap(m_picture);
    return true;
}

void Job::run() {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point begun = Clock::now();
    auto since = [](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
    const std::shared_ptr<const Scene> scene = m_make();
    if (m_quit || !scene) return;
    m_tracer.start(scene, m_w, m_h, m_passes, m_clean);
    Clock::time_point last = begun;
    int shaped = 0, toneNo = -1;
    bool whole = false;  // the picture of all passes is out
    while (!m_quit) {
        const bool end = m_tracer.done() || m_enough;
        if (end && m_tracer.running()) m_tracer.stop();
        const int passes = m_tracer.passes();
        Tone tone;
        int no;
        {
            std::lock_guard<std::mutex> g(m_lock);
            tone = m_tone;
            no = m_toneNo;
        }
        // the first picture as soon as every pixel has something, then when there is clearly more to see
        const bool more = m_every > 0 && passes > 0 && (shaped == 0 || (passes >= shaped * 3 / 2 && since(last) > m_every));
        if ((end && !whole) || more || (no != toneNo && shaped > 0)) {
            std::vector<Color> px = m_tracer.picture(tone, true, &m_quit);
            if (m_quit) return;
            if (end && !whole) { whole = true; m_seconds = since(begun); }
            shaped = std::max(1, passes);
            toneNo = no;
            {
                std::lock_guard<std::mutex> g(m_lock);
                m_picture.swap(px);
                m_fresh = true;
            }
            if (whole) m_done = true;
            last = Clock::now();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(whole ? 25 : 8));
    }
}

}  // namespace pt
