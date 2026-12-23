// Where a little more material helps the most (Studies.h: stronger). The part gets a skin of empty cubes round it
// that may be filled, and the plastic goes to those that make it give way the least. The part itself is left alone.
#include "Carve.h"
#include "Studies.h"

#include "raymath.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace fea {

namespace {

// Cells that must stay empty, whatever they could do for the strength.
struct Room {
    int nx, ny, nz;
    float h;
    Vector3 lo;  // the corner of cell 0
    std::vector<char> part, blocked;
    size_t at(int i, int j, int k) const { return (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k); }
    Vector3 middle(int i, int j, int k) const { return {lo.x + (i + 0.5f) * h, lo.y + (j + 0.5f) * h, lo.z + (k + 0.5f) * h}; }

    // everything straight out from these faces, up to `reach`
    void clearOver(const std::vector<Triangle3>& tris, float reach) {
        for (const Triangle3& t : tris) {
            const Vector3 out = Vector3Scale(t.normal, reach);
            Vector3 a = Vector3Min(t.a, Vector3Min(t.b, t.c)), b = Vector3Max(t.a, Vector3Max(t.b, t.c));
            a = Vector3Min(a, Vector3Add(a, out));
            b = Vector3Max(b, Vector3Add(b, out));
            const int i0 = std::max(0, (int)((a.x - lo.x) / h) - 1), i1 = std::min(nx - 1, (int)((b.x - lo.x) / h) + 1);
            const int j0 = std::max(0, (int)((a.y - lo.y) / h) - 1), j1 = std::min(ny - 1, (int)((b.y - lo.y) / h) + 1);
            const int k0 = std::max(0, (int)((a.z - lo.z) / h) - 1), k1 = std::min(nz - 1, (int)((b.z - lo.z) / h) + 1);
            for (int k = k0; k <= k1; k++)
                for (int j = j0; j <= j1; j++)
                    for (int i = i0; i <= i1; i++) {
                        const Vector3 p = middle(i, j, k);
                        const float d = Vector3DotProduct(Vector3Subtract(p, t.a), t.normal);
                        if (d < 0 || d > reach) continue;
                        if (pointTriangle(Vector3Subtract(p, Vector3Scale(t.normal, d)), t) < h * 0.71f) blocked[at(i, j, k)] = 1;
                    }
        }
    }
    // A flat face against a wall or a table: nothing beyond that plane at all
    void clearBeyond(Vector3 on, Vector3 n) {
        for (int k = 0; k < nz; k++)
            for (int j = 0; j < ny; j++)
                for (int i = 0; i < nx; i++)
                    if (Vector3DotProduct(Vector3Subtract(middle(i, j, k), on), n) > 0) blocked[at(i, j, k)] = 1;
    }
    // Holes and pockets: air with part on both sides along two of the three axes. Kept open, with room for a
    // screw or a tool in front of them.
    void clearHoles(int reach) {
        std::vector<char> sides(part.size(), 0);  // bit per axis: part on both sides
        const int n[3] = {nx, ny, nz};
        for (int a = 0; a < 3; a++) {
            const int b = (a + 1) % 3, c = (a + 2) % 3;
            for (int q = 0; q < n[b]; q++)
                for (int r = 0; r < n[c]; r++) {
                    int first = -1, last = -1, p[3];
                    p[b] = q; p[c] = r;
                    for (p[a] = 0; p[a] < n[a]; p[a]++) if (part[at(p[0], p[1], p[2])]) { if (first < 0) first = p[a]; last = p[a]; }
                    for (p[a] = first + 1; first >= 0 && p[a] < last; p[a]++) if (!part[at(p[0], p[1], p[2])]) sides[at(p[0], p[1], p[2])] |= 1 << a;
                }
        }
        const int room = std::max(1, (int)std::ceil(1.5f / h));
        std::vector<char> hole(part.size(), 0);
        for (int k = 0; k < nz; k++)
            for (int j = 0; j < ny; j++)
                for (int i = 0; i < nx; i++) {
                    const int s = sides[at(i, j, k)];
                    for (int a = 0; a < 3; a++) {
                        if ((s | 1 << a) != 7) continue;
                        int d[3];
                        const int reachOut[3] = {a == 0 ? reach : room, a == 1 ? reach : room, a == 2 ? reach : room};
                        // only the rim has to spread: cells deep inside a hole have the same neighbours
                        for (d[2] = -reachOut[2]; d[2] <= reachOut[2]; d[2]++)
                            for (d[1] = -reachOut[1]; d[1] <= reachOut[1]; d[1]++)
                                for (d[0] = -reachOut[0]; d[0] <= reachOut[0]; d[0]++) {
                                    const int x = i + d[0], y = j + d[1], z = k + d[2];
                                    if (x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz) hole[at(x, y, z)] = 1;
                                }
                    }
                }
        for (size_t q = 0; q < hole.size(); q++) blocked[q] |= hole[q];
    }
};

bool stopped(Cancel c) { return c && *c; }

}  // namespace

Stronger stronger(const Setup& s, const Result& R, const std::vector<float>& amounts, float add, float reach, Progress p, Cancel c) {
    Stronger out;
    if (!R.ok || !R.grid || amounts.size() != R.units.size() || amounts.empty()) { out.error = "Needs a load first"; return out; }
    const Grid& old = *R.grid;
    const float h = R.h;
    const int g = std::max(2, (int)std::ceil(reach / h)) + 2;  // two rows of air outermost, for the smooth surface

    // --- where it may grow ---
    Room room{R.nx + 2 * g, R.ny + 2 * g, R.nz + 2 * g, h, {R.origin.x - g * h, R.origin.y - g * h, R.origin.z - g * h}, {}, {}};
    const int nx = room.nx, ny = room.ny, nz = room.nz;
    room.part.assign((size_t)nx * ny * nz, 0);
    room.blocked = room.part;
    std::vector<int> oldElem(room.part.size(), -1);
    for (int e = 0; e < old.elements(); e++) {
        const int q = old.elemCell[e];
        const size_t w = room.at(q % R.nx + g, q / R.nx % R.ny + g, q / (R.nx * R.ny) + g);
        room.part[w] = 1;
        oldElem[w] = e;
    }
    std::vector<Triangle3> places = s.tris;
    places.insert(places.end(), s.spots.begin(), s.spots.end());
    std::vector<std::pair<Vector3, Vector3>> walls;
    for (const Support& u : s.supports) {
        std::vector<Triangle3> face;
        bool flat = !u.tris.empty();
        for (int t : u.tris) {
            if (t < 0 || t >= (int)places.size()) continue;
            face.push_back(places[t]);
            flat &= t < (int)s.tris.size() && Vector3DotProduct(places[t].normal, face[0].normal) > 0.999f;
        }
        if (face.empty()) continue;
        if (flat) { walls.push_back({face[0].a, face[0].normal}); room.clearBeyond(face[0].a, face[0].normal); }
        else room.clearOver(face, reach + 2 * h);
    }
    for (const Load& l : s.loads) {
        std::vector<Triangle3> face;
        for (int t : l.tris) if (t >= 0 && t < (int)places.size()) face.push_back(places[t]);
        room.clearOver(face, reach + 2 * h);
    }
    room.clearHoles(g);

    std::vector<char> grow(room.part.size(), 0);
    size_t cells = 0;
    {
        std::vector<std::array<int, 3>> ball;
        const float r = reach / h;
        const int q = (int)std::ceil(r);
        for (int k = -q; k <= q; k++) for (int j = -q; j <= q; j++) for (int i = -q; i <= q; i++) if (i * i + j * j + k * k <= r * r + 0.01f) ball.push_back({i, j, k});
        for (int k = 2; k < nz - 2; k++)
            for (int j = 2; j < ny - 2; j++)
                for (int i = 2; i < nx - 2; i++) {
                    if (!room.part[room.at(i, j, k)]) continue;
                    if (room.part[room.at(i - 1, j, k)] && room.part[room.at(i + 1, j, k)] && room.part[room.at(i, j - 1, k)] && room.part[room.at(i, j + 1, k)] && room.part[room.at(i, j, k - 1)] && room.part[room.at(i, j, k + 1)]) continue;
                    for (const auto& d : ball) {
                        const int x = i + d[0], y = j + d[1], z = k + d[2];
                        if (x < 2 || y < 2 || z < 2 || x >= nx - 2 || y >= ny - 2 || z >= nz - 2) continue;
                        const size_t w = room.at(x, y, z);
                        if (!room.part[w] && !room.blocked[w] && !grow[w]) { grow[w] = 1; cells++; }
                    }
                }
    }
    if (cells < 8) { out.error = "No room to grow: let it reach further out"; return out; }

    // --- the bigger grid. The part's own corners keep their numbers, so loads and holds fit as they are ---
    Grid big;
    big.nx = nx; big.ny = ny; big.nz = nz;
    big.h = old.h; big.E = old.E; big.nu = old.nu;
    big.holds = old.holds;
    std::vector<int> cellElem(room.part.size(), -1), node((size_t)(nx + 1) * (ny + 1) * (nz + 1), -1);
    auto corner = [&](int i, int j, int k) { return (size_t)i + (size_t)(nx + 1) * ((size_t)j + (size_t)(ny + 1) * k); };
    big.nodes = old.nodes;
    big.nodeLat.resize(old.nodes);
    for (int n = 0; n < old.nodes; n++) {
        const int q = old.nodeLat[n];
        const size_t w = corner(q % (R.nx + 1) + g, q / (R.nx + 1) % (R.ny + 1) + g, q / ((R.nx + 1) * (R.ny + 1)) + g);
        node[w] = n;
        big.nodeLat[n] = (int)w;
    }
    std::vector<char> stays;
    for (int k = 0; k < nz; k++)
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++) {
                const size_t w = room.at(i, j, k);
                if (!room.part[w] && !grow[w]) continue;
                cellElem[w] = big.elements();
                big.elemCell.push_back((int)w);
                big.stiff.push_back(room.part[w] ? old.stiff[oldElem[w]] : 1.0f);
                stays.push_back(room.part[w]);
                for (int a = 0; a < 8; a++) {
                    const size_t q = corner(i + (a & 1), j + (a >> 1 & 1), k + (a >> 2 & 1));
                    if (node[q] < 0) { node[q] = big.nodes++; big.nodeLat.push_back((int)q); }
                    big.elemNode.push_back(node[q]);
                }
            }
    const int n = big.elements(), mine = old.elements();
    GridSolver solver(big);
    Vec f(solver.size(), 0.0), u(solver.size(), 0.0);
    for (size_t l = 0; l < amounts.size(); l++)
        for (size_t q = 0; q < R.units[l].force.size(); q++) f[q] += (double)amounts[l] * R.units[l].force[q];
    solver.project(f);
    auto work = [&](const Vec& v) { double w = 0; for (size_t q = 0; q < v.size(); q++) w += f[q] * v[q]; return w; };
    std::vector<char> skip(big.nodes, 0);
    std::copy(R.nodeHeld.begin(), R.nodeHeld.end(), skip.begin());
    int steps = 0;
    auto test = [&](const std::vector<char>& on, float& safety, double& gives) {
        std::vector<float> stiff(n);
        for (int e = 0; e < n; e++) stiff[e] = big.stiff[e] * (on[e] ? 1.0f : 1e-4f);
        solver.setStiff(stiff);
        if (!solver.solve(f, u, 1e-4, steps, c)) { out.error = stopped(c) ? "Stopped" : "Could not work it out"; return false; }
        safety = cubeSafety(R, solver, u, on, skip);
        gives = work(u);
        return true;
    };
    double before = 0, after = 0;
    if (!test(stays, out.before, before)) return out;

    // --- fill in, and keep the best ---
    const double extra = std::min((double)add * mine, cells * 0.9);
    std::vector<float> x(n), keep;
    for (int e = 0; e < n; e++) x[e] = stays[e] ? 1.0f : (float)(extra / cells);
    if (!carve(solver, big.stiff, cellElem, f, stays, mine + extra, x, u, out.rounds, out.error, p, c)) return out;
    const std::vector<char> on = bestCubes(x, stays, (size_t)extra, keep);
    if (!test(on, out.after, after)) return out;
    out.stiffer = after > 0 ? (float)(before / after) : 1;

    // --- the solid: the new cubes, reaching a little into the part so the two become one ---
    std::vector<float> v(room.part.size(), 0);
    for (int e = 0; e < n; e++) if (!stays[e]) v[big.elemCell[e]] = keep[e];
    std::vector<char> known(v.size());
    for (size_t q = 0; q < v.size(); q++) known[q] = !room.part[q];
    for (int round = 0; round < 2; round++) {
        const std::vector<float> was = v;
        const std::vector<char> knew = known;
        for (int k = 1; k + 1 < nz; k++)
            for (int j = 1; j + 1 < ny; j++)
                for (int i = 1; i + 1 < nx; i++) {
                    const size_t w = room.at(i, j, k);
                    if (knew[w]) continue;
                    float best = -1;
                    const size_t next[6] = {room.at(i - 1, j, k), room.at(i + 1, j, k), room.at(i, j - 1, k), room.at(i, j + 1, k), room.at(i, j, k - 1), room.at(i, j, k + 1)};
                    for (size_t o : next) if (knew[o]) best = std::max(best, was[o]);
                    if (best >= 0) { v[w] = best; known[w] = 1; }
                }
    }
    manifold::Manifold grown = smoothSolid(std::move(v), nx, ny, nz, h, room.middle(0, 0, 0));
    for (const auto& [on2, dir] : walls) grown = grown.TrimByPlane({-dir.x, -dir.y, -dir.z}, -Vector3DotProduct(dir, on2));
    const manifold::Manifold whole = solidOf(s.tris);
    if (whole.Status() == manifold::Manifold::Error::NoError && !whole.IsEmpty()) out.added = (float)((grown - whole).Volume() / whole.Volume());
    grown = withoutCrumbs(grown);
    out.shape = trianglesOf(grown);
    if (out.shape.empty()) { out.error = "Found no place where more plastic helps"; return out; }
    out.ok = true;
    if (p) *p = 1;
    return out;
}

}  // namespace fea
