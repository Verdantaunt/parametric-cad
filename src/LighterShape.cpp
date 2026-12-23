// The solid that is left when the cubes that do no work are taken away (Studies.h: lighter). The surface runs
// smoothly between the cubes, and the part's own faces stay exactly where they are.
#include "Studies.h"

#include "Carve.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace fea {

manifold::Manifold smoothSolid(std::vector<float> v, int nx, int ny, int nz, float cell, Vector3 corner) {
    auto at = [&](int i, int j, int k) { return (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k); };
    // rounds off the steps between the cubes: each cell takes half from its six neighbours, twice
    for (int round = 0; round < 2; round++) {
        const std::vector<float> was = v;
        for (int k = 1; k + 1 < nz; k++)
            for (int j = 1; j + 1 < ny; j++)
                for (int i = 1; i + 1 < nx; i++)
                    v[at(i, j, k)] = 0.5f * was[at(i, j, k)] + (was[at(i - 1, j, k)] + was[at(i + 1, j, k)] + was[at(i, j - 1, k)] + was[at(i, j + 1, k)] + was[at(i, j, k - 1)] + was[at(i, j, k + 1)]) / 12;
    }
    const double h = cell;
    const manifold::vec3 lo(corner.x, corner.y, corner.z);
    auto amount = [&](manifold::vec3 p) {
        const double fx = std::clamp((p.x - lo.x) / h, 0.0, nx - 1.001), fy = std::clamp((p.y - lo.y) / h, 0.0, ny - 1.001), fz = std::clamp((p.z - lo.z) / h, 0.0, nz - 1.001);
        const int i = (int)fx, j = (int)fy, k = (int)fz;
        double sum = 0;
        for (int c = 0; c < 8; c++) {
            const int di = c & 1, dj = (c >> 1) & 1, dk = (c >> 2) & 1;
            sum += v[at(i + di, j + dj, k + dk)] * (di ? fx - i : 1 - fx + i) * (dj ? fy - j : 1 - fy + j) * (dk ? fz - k : 1 - fz + k);
        }
        return sum - 0.5;
    };
    const manifold::Box box(lo + manifold::vec3(0.01 * h), manifold::vec3(lo.x + (nx - 1) * h, lo.y + (ny - 1) * h, lo.z + (nz - 1) * h));
    manifold::Manifold left = manifold::Manifold::LevelSet(amount, box, h);
    if (left.IsEmpty()) return left;
    // the cut surface follows the grid in small steps: they are rubbed out without the shape shrinking
    // (Taubin: a round that smooths, then one that pushes back out a little more)
    {
        manifold::MeshGL g = left.GetMeshGL();
        const size_t n = g.vertProperties.size() / g.numProp;
        for (int round = 0; round < 24; round++) {
            const float step = round % 2 ? -0.53f : 0.5f;
            std::vector<Vector3> sum(n);
            std::vector<int> count(n);
            auto pos = [&](size_t i) { const float* q = &g.vertProperties[i * g.numProp]; return Vector3{q[0], q[1], q[2]}; };
            for (size_t t = 0; t < g.triVerts.size(); t++) {
                const size_t a = g.triVerts[t], b = g.triVerts[t % 3 == 2 ? t - 2 : t + 1];  // each edge once from each side
                sum[a] = Vector3Add(sum[a], pos(b));
                count[a]++;
            }
            for (size_t i = 0; i < n; i++) {
                if (!count[i]) continue;
                const Vector3 now = pos(i), to = Vector3Lerp(now, Vector3Scale(sum[i], 1.0f / count[i]), step);
                float* q = &g.vertProperties[i * g.numProp];
                q[0] = to.x; q[1] = to.y; q[2] = to.z;
            }
        }
        const manifold::Manifold smooth(g);
        if (smooth.Status() == manifold::Manifold::Error::NoError && !smooth.IsEmpty()) left = smooth;
    }
    return left;
}

manifold::Manifold solidOf(const std::vector<Triangle3>& part) {
    manifold::MeshGL mesh;
    mesh.numProp = 3;
    for (const Triangle3& t : part)
        for (Vector3 p : {t.a, t.b, t.c}) {
            mesh.triVerts.push_back((uint32_t)mesh.triVerts.size());
            mesh.vertProperties.insert(mesh.vertProperties.end(), {p.x, p.y, p.z});
        }
    mesh.Merge();
    return manifold::Manifold(mesh);
}

manifold::Manifold withoutCrumbs(const manifold::Manifold& left) {
    double most = 0;
    std::vector<manifold::Manifold> bits = left.Decompose();
    for (const auto& b : bits) most = std::max(most, b.Volume());
    std::vector<manifold::Manifold> big;
    for (const auto& b : bits) if (b.Volume() > most * 0.02) big.push_back(b);
    return manifold::Manifold::BatchBoolean(big, manifold::OpType::Add);
}

std::vector<Triangle3> trianglesOf(const manifold::Manifold& left) {
    std::vector<Triangle3> out;
    const manifold::MeshGL m = left.GetMeshGL();
    for (size_t t = 0; t + 2 < m.triVerts.size(); t += 3) {
        Vector3 p[3];
        for (int c = 0; c < 3; c++) {
            const float* q = &m.vertProperties[(size_t)m.triVerts[t + c] * m.numProp];
            p[c] = {q[0], q[1], q[2]};
        }
        out.push_back({p[0], p[1], p[2], Vector3Normalize(Vector3CrossProduct(Vector3Subtract(p[1], p[0]), Vector3Subtract(p[2], p[0])))});
    }
    return out;
}

std::vector<Triangle3> lighterShape(const Result& R, const Lighter& l, const std::vector<Triangle3>& part) {
    std::vector<Triangle3> out;
    if (!l.ok || R.cellElem.empty()) return out;
    // how much each cell is needed; air close by gets the value of the part next to it, so the cut at the
    // part's own faces is made by the part itself
    const int nx = R.nx + 4, ny = R.ny + 4, nz = R.nz + 4;
    auto at = [&](int i, int j, int k) { return (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k); };
    std::vector<float> v((size_t)nx * ny * nz, -1);
    for (int k = 0; k < R.nz; k++)
        for (int j = 0; j < R.ny; j++)
            for (int i = 0; i < R.nx; i++) {
                const int e = R.cellElem[(size_t)i + (size_t)R.nx * ((size_t)j + (size_t)R.ny * k)];
                if (e >= 0) v[at(i + 2, j + 2, k + 2)] = l.keep[e];
            }
    for (int round = 0; round < 2; round++) {
        const std::vector<float> was = v;
        for (int k = 0; k < nz; k++)
            for (int j = 0; j < ny; j++)
                for (int i = 0; i < nx; i++) {
                    if (was[at(i, j, k)] >= 0) continue;
                    float sum = 0, n = 0;
                    for (int dk = -1; dk <= 1; dk++)
                        for (int dj = -1; dj <= 1; dj++)
                            for (int di = -1; di <= 1; di++) {
                                const int a = i + di, b = j + dj, c = k + dk;
                                if (a < 0 || b < 0 || c < 0 || a >= nx || b >= ny || c >= nz || was[at(a, b, c)] < 0) continue;
                                const float w = 1.0f / (di * di + dj * dj + dk * dk);
                                sum += w * was[at(a, b, c)];
                                n += w;
                            }
                    if (n > 0) v[at(i, j, k)] = sum / n;
                }
    }
    for (float& q : v) q = std::max(q, 0.0f);
    manifold::Manifold left = smoothSolid(std::move(v), nx, ny, nz, R.h, {R.origin.x - 1.5f * R.h, R.origin.y - 1.5f * R.h, R.origin.z - 1.5f * R.h});
    const manifold::Manifold whole = solidOf(part);
    if (whole.Status() == manifold::Manifold::Error::NoError && !whole.IsEmpty()) left = left ^ whole;
    return trianglesOf(withoutCrumbs(left));  // bits that hang on to nothing go
}

}  // namespace fea
