#include "Pick.h"
#include "raymath.h"
#include <map>
#include <set>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <tuple>
#include <unordered_map>

// ---------------------------------------------------------------------------
// The tree: every node is a box. A leaf holds a few triangles, other nodes have two children that lie
// right after each other in the list.
// ---------------------------------------------------------------------------
struct PickTree {
    struct Node {
        Vector3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        int     first = 0;  // leaf: first place in order; otherwise the first child
        int     count = 0;  // leaf: how many triangles; 0 = not a leaf
    };
    std::vector<Node> nodes;
    std::vector<int>  order;  // triangle numbers, grouped by leaf
    std::vector<int>  roots;  // one per body
};

namespace {

constexpr int kLeaf = 6;

float axisOf(Vector3 v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

// 21 bits with two empty places after each of them.
uint64_t spread(uint64_t v) {
    v = (v | v << 32) & 0x1f00000000ffffull;
    v = (v | v << 16) & 0x1f0000ff0000ffull;
    v = (v | v << 8) & 0x100f00f00f00f00full;
    v = (v | v << 4) & 0x10c30c30c30c30c3ull;
    return (v | v << 2) & 0x1249249249249249ull;
}

void fillNode(PickTree& tree, const std::vector<Triangle3>& tris, int at, int first, int end) {
    PickTree::Node n;
    if (end - first <= kLeaf) {
        n.first = end > first ? first : -1;  // (-1: a body without triangles)
        n.count = std::max(0, end - first);
        for (int i = first; i < end; i++) {
            const Triangle3& t = tris[tree.order[i]];
            n.lo = Vector3Min(n.lo, Vector3Min(t.a, Vector3Min(t.b, t.c)));
            n.hi = Vector3Max(n.hi, Vector3Max(t.a, Vector3Max(t.b, t.c)));
        }
    } else {
        n.first = (int)tree.nodes.size();
        tree.nodes.emplace_back();
        tree.nodes.emplace_back();
        int half = (first + end) / 2;
        fillNode(tree, tris, n.first, first, half);
        fillNode(tree, tris, n.first + 1, half, end);
        n.lo = Vector3Min(tree.nodes[n.first].lo, tree.nodes[n.first + 1].lo);
        n.hi = Vector3Max(tree.nodes[n.first].hi, tree.nodes[n.first + 1].hi);
    }
    tree.nodes[at] = n;
}

// The triangles are put in order along a curve that visits every place in space and stays close to
// where it was (a Morton curve), so any stretch of the list lies close together. Halving the list
// again and again then gives the boxes.
std::shared_ptr<const PickTree> buildTree(const BuildResult& r) {
    auto tree = std::make_shared<PickTree>();
    tree->order.resize(r.tris.size());
    tree->nodes.reserve(r.tris.size());
    Vector3 size = Vector3Subtract(r.boundsMax, r.boundsMin);
    float scale = 2097151.0f / std::max(1e-6f, std::max(size.x, std::max(size.y, size.z)));
    std::vector<std::pair<uint64_t, int>> keys;
    for (const auto& range : r.bodyTris) {
        int first = (int)range.first, end = (int)std::min(range.second, r.tris.size());
        keys.clear();
        for (int k = first; k < end; k++) {
            const Triangle3& t = r.tris[k];
            Vector3 m = Vector3Scale(Vector3Subtract(Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3), r.boundsMin), scale);
            auto step = [](float v) { return spread((uint64_t)std::clamp(v, 0.0f, 2097151.0f)); };
            keys.push_back({step(m.x) | step(m.y) << 1 | step(m.z) << 2, k});
        }
        std::sort(keys.begin(), keys.end());
        for (int k = first; k < end; k++) tree->order[k] = keys[k - first].second;
        int root = (int)tree->nodes.size();
        tree->roots.push_back(root);
        tree->nodes.emplace_back();
        fillNode(*tree, r.tris, root, first, end);
    }
    return tree;
}

// Where the ray enters the box (0 when it starts inside), or a negative number when it misses it.
float enterBox(const PickTree::Node& n, Vector3 from, Vector3 dir) {
    float in = 0, out = 1e30f;
    for (int axis = 0; axis < 3; axis++) {
        float o = axisOf(from, axis), d = axisOf(dir, axis);
        // a hair bigger, so flat boxes (a face along an axis) aren't missed by rounding
        float lo = axisOf(n.lo, axis), hi = axisOf(n.hi, axis);
        float pad = 1e-4f + 1e-5f * std::max(std::fabs(lo), std::fabs(hi));
        lo -= pad;
        hi += pad;
        if (std::fabs(d) < 1e-12f) {
            if (o < lo || o > hi) return -1;
            continue;
        }
        float a = (lo - o) / d, b = (hi - o) / d;
        if (a > b) std::swap(a, b);
        in = std::max(in, a);
        out = std::min(out, b);
        if (in > out + 1e-4f * std::fabs(out)) return -1;
    }
    return in;
}

}  // namespace

TriangleHit hitBody(const BuildResult& r, size_t index, Ray ray, const PickFilter& visible, float maxDistance) {
    TriangleHit best;
    best.distance = maxDistance;
    if (index >= r.bodyTris.size() || index >= r.bodyIds.size()) return best;
    if (!r.pickTree) r.pickTree = buildTree(r);
    const PickTree& tree = *r.pickTree;
    std::vector<std::pair<int, float>> todo = {{tree.roots[index], 0.0f}};
    while (!todo.empty()) {
        auto [at, enter] = todo.back();
        todo.pop_back();
        if (enter > best.distance) continue;
        const PickTree::Node& n = tree.nodes[at];
        if (n.count > 0) {
            for (int i = n.first; i < n.first + n.count; i++) {
                const Triangle3& t = r.tris[tree.order[i]];
                RayCollision c = GetRayCollisionTriangle(ray, t.a, t.b, t.c);
                if (!c.hit || c.distance >= best.distance) continue;
                if (visible && !visible(r.bodyIds[index], c.point)) continue;
                best.tri = tree.order[i];
                best.body = r.bodyIds[index];
                best.distance = c.distance;
                best.point = c.point;
            }
        } else if (n.first >= 0) {
            float a = enterBox(tree.nodes[n.first], ray.position, ray.direction);
            float b = enterBox(tree.nodes[n.first + 1], ray.position, ray.direction);
            // the nearest box last, so it is looked at first
            if (a >= 0 && b >= 0 && a > b) { todo.push_back({n.first, a}); todo.push_back({n.first + 1, b}); continue; }
            if (b >= 0) todo.push_back({n.first + 1, b});
            if (a >= 0) todo.push_back({n.first, a});
        }
    }
    return best;
}

TriangleHit hitPart(const BuildResult& r, Ray ray, const PickFilter& visible) {
    TriangleHit best;
    for (size_t b = 0; b < r.bodyIds.size(); b++)
        if (TriangleHit h = hitBody(r, b, ray, visible, best.distance)) best = h;
    return best;
}

// ---------------------------------------------------------------------------
// Flat faces
// ---------------------------------------------------------------------------
std::vector<std::vector<Vector3>> flatFaceLoops(const BuildResult& r, int tri, float* area, std::vector<int>* members) {
    if (area) *area = 0;
    if (members) members->clear();
    if (tri < 0 || tri >= (int)r.tris.size()) return {};
    const auto& T = r.tris;
    Vector3 n = T[tri].normal;
    float off = Vector3DotProduct(T[tri].a, n);
    size_t first = 0, end = T.size();
    for (const auto& range : r.bodyTris)
        if ((size_t)tri >= range.first && (size_t)tri < range.second) { first = range.first; end = range.second; }
    // all triangles of the body on the same plane...
    std::vector<int> flat;
    for (size_t k = first; k < end; k++)
        if (Vector3DotProduct(T[k].normal, n) > 0.999f && std::fabs(Vector3DotProduct(T[k].a, n) - off) < 1e-3f) flat.push_back((int)k);
    // ...their corners as numbers (points within a thousandth of a mm are the same corner)...
    struct Grid {
        long long x, y, z;
        bool operator==(const Grid& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct GridHash {
        size_t operator()(const Grid& g) const {
            size_t h = (size_t)g.x * 0x9e3779b97f4a7c15ull;
            h = (h ^ (h >> 29) ^ (size_t)g.y) * 0xbf58476d1ce4e5b9ull;
            h = (h ^ (h >> 32) ^ (size_t)g.z) * 0x94d049bb133111ebull;
            return h ^ (h >> 31);
        }
    };
    std::unordered_map<Grid, int, GridHash> numberOf;
    numberOf.reserve(flat.size() * 2);
    std::vector<Vector3> points;
    auto number = [&](Vector3 p) {
        auto [it, added] = numberOf.try_emplace({std::llround(p.x * 1000.0), std::llround(p.y * 1000.0), std::llround(p.z * 1000.0)}, (int)points.size());
        if (added) points.push_back(p);
        return it->second;
    };
    struct Side { int lo, hi, from, to, face; };  // face = place in flat
    std::vector<Side> sides;
    sides.reserve(flat.size() * 3);
    int seed = 0;
    for (size_t i = 0; i < flat.size(); i++) {
        const Triangle3& t = T[flat[i]];
        if (flat[i] == tri) seed = (int)i;
        int c[3] = {number(t.a), number(t.b), number(t.c)};
        for (int k = 0; k < 3; k++) {
            int p = c[k], q = c[(k + 1) % 3];
            if (p != q) sides.push_back({std::min(p, q), std::max(p, q), p, q, (int)i});
        }
    }
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return std::tie(a.lo, a.hi, a.face) < std::tie(b.lo, b.hi, b.face); });
    // ...and those that hang together with the first one: triangles that share a side get the same group
    std::vector<int> group(flat.size());
    std::iota(group.begin(), group.end(), 0);
    auto find = [&](int i) {
        while (group[i] != i) i = group[i] = group[group[i]];
        return i;
    };
    for (size_t i = 1; i < sides.size(); i++)
        if (sides[i].lo == sides[i - 1].lo && sides[i].hi == sides[i - 1].hi) group[find(sides[i].face)] = find(sides[i - 1].face);
    int mine = find(seed);
    for (size_t i = 0; i < flat.size(); i++) {
        if (find((int)i) != mine) continue;
        const Triangle3& t = T[flat[i]];
        if (area) *area += 0.5f * Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
        if (members) members->push_back(flat[i]);
    }
    // the outline: sides with only one triangle of the face, chained head to tail
    std::unordered_multimap<int, int> next;  // from corner -> to corner
    std::vector<int> starts;
    for (size_t i = 0; i < sides.size();) {
        size_t e = i + 1;
        while (e < sides.size() && sides[e].lo == sides[i].lo && sides[e].hi == sides[i].hi) e++;
        if (e == i + 1 && find(sides[i].face) == mine) {
            next.emplace(sides[i].from, sides[i].to);
            starts.push_back(sides[i].from);
        }
        i = e;
    }
    std::vector<std::vector<Vector3>> loops;
    for (int start : starts) {
        std::vector<Vector3> loop;
        int at = start;
        for (auto it = next.find(at); it != next.end(); it = next.find(at)) {
            loop.push_back(points[at]);
            at = it->second;
            next.erase(it);
            if (at == start) break;
        }
        if (loop.size() >= 3) loops.push_back(std::move(loop));
    }
    std::sort(loops.begin(), loops.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
    return loops;
}

// The centre of the flat face that triangle `tri` of `b` is part of (area-weighted, connected
// triangles on the same plane only).
Vector3 faceCentre(const BuildResult& b, int tri) {
    const auto& T = b.tris;
    Vector3 n = T[tri].normal;
    float off = Vector3DotProduct(T[tri].a, n);
    auto key = [](Vector3 p) { return std::make_tuple(std::lround(p.x * 1000), std::lround(p.y * 1000), std::lround(p.z * 1000)); };
    std::map<std::tuple<long, long, long>, std::vector<int>> byVert;
    for (size_t k = 0; k < T.size(); k++)
        if (Vector3DotProduct(T[k].normal, n) > 0.999f && std::fabs(Vector3DotProduct(T[k].a, n) - off) < 1e-3f)
            for (Vector3 v : {T[k].a, T[k].b, T[k].c}) byVert[key(v)].push_back((int)k);
    std::set<int> seen = {tri};
    std::vector<int> todo = {tri};
    Vector3 sum = {0, 0, 0};
    float area = 0;
    while (!todo.empty()) {
        int k = todo.back();
        todo.pop_back();
        const Triangle3& t = T[k];
        float a = 0.5f * Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
        sum = Vector3Add(sum, Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), a / 3));
        area += a;
        for (Vector3 v : {t.a, t.b, t.c})
            for (int o : byVert[key(v)])
                if (seen.insert(o).second) todo.push_back(o);
    }
    return area > 0 ? Vector3Scale(sum, 1 / area) : T[tri].a;
}

int bodyOfTri(const BuildResult& b, int tri) {
    for (size_t i = 0; i < b.bodyTris.size(); i++)
        if (tri >= (int)b.bodyTris[i].first && tri < (int)b.bodyTris[i].second) return b.bodyIds[i];
    return 1;
}
