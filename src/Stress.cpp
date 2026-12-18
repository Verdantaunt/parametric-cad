// Stress simulation: linear elastic FEA on voxels (see Stress.h).
#include "Stress.h"

#include <raymath.h>

#include <algorithm>
#include <array>
#include <tuple>
#include <cmath>
#include <map>
#include <thread>
#include <unordered_map>

namespace fea {

const std::vector<Material>& materials() {
    // Typical values for 3D-printed parts (along the layers) and for mild steel (S235).
    static const std::vector<Material> m = {
        {"PLA", 3500, 0.36f, 45, 1.24f},
        {"PETG", 2100, 0.38f, 40, 1.27f},
        {"ABS", 2000, 0.35f, 35, 1.04f},
        {"Steel", 210000, 0.30f, 235, 7.85f},
    };
    return m;
}

Color stressColor(float v, float top) {
    float t = top > 0 ? std::clamp(v / top, 0.0f, 1.0f) : 0;
    // blue, cyan, green, yellow, red
    static const Color stops[5] = {{40, 70, 220, 255}, {40, 190, 230, 255}, {60, 200, 80, 255}, {240, 220, 50, 255}, {230, 50, 40, 255}};
    float f = t * 4;
    int i = std::min(3, (int)f);
    return ColorLerp(stops[i], stops[i + 1], f - i);
}

namespace {

// --- element stiffness of a unit brick (E = 1, size 1) ------------------------------------------
// Corner a of the brick sits at (a&1, (a>>1)&1, (a>>2)&1).
void shapeDerivs(float xi, float eta, float zeta, float h, float d[8][3]) {
    for (int a = 0; a < 8; a++) {
        float sa = (a & 1) ? 1.f : -1.f, ta = ((a >> 1) & 1) ? 1.f : -1.f, ua = ((a >> 2) & 1) ? 1.f : -1.f;
        float s = 2.0f / h;  // d(xi)/dx
        d[a][0] = 0.125f * sa * (1 + ta * eta) * (1 + ua * zeta) * s;
        d[a][1] = 0.125f * ta * (1 + sa * xi) * (1 + ua * zeta) * s;
        d[a][2] = 0.125f * ua * (1 + sa * xi) * (1 + ta * eta) * s;
    }
}

void elasticity(float E, float nu, double D[6][6]) {
    double lam = E * nu / ((1 + nu) * (1 - 2 * nu)), mu = E / (2 * (1 + nu));
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 6; j++) D[i][j] = 0;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) D[i][j] = lam;
        D[i][i] = lam + 2 * mu;
        D[i + 3][i + 3] = mu;
    }
}

// B matrix (6 x 24): strains [exx eyy ezz gxy gyz gzx] from the 24 corner movements.
void bMatrix(const float d[8][3], double B[6][24]) {
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 24; j++) B[i][j] = 0;
    for (int a = 0; a < 8; a++) {
        double bx = d[a][0], by = d[a][1], bz = d[a][2];
        B[0][3 * a] = bx;
        B[1][3 * a + 1] = by;
        B[2][3 * a + 2] = bz;
        B[3][3 * a] = by; B[3][3 * a + 1] = bx;
        B[4][3 * a + 1] = bz; B[4][3 * a + 2] = by;
        B[5][3 * a] = bz; B[5][3 * a + 2] = bx;
    }
}

void unitStiffness(float nu, double K[24][24]) {
    double D[6][6];
    elasticity(1, nu, D);
    for (int i = 0; i < 24; i++)
        for (int j = 0; j < 24; j++) K[i][j] = 0;
    const float g = 1.0f / std::sqrt(3.0f);
    for (int gp = 0; gp < 8; gp++) {
        float d[8][3];
        shapeDerivs((gp & 1) ? g : -g, ((gp >> 1) & 1) ? g : -g, ((gp >> 2) & 1) ? g : -g, 1.0f, d);
        double B[6][24], DB[6][24];
        bMatrix(d, B);
        for (int i = 0; i < 6; i++)
            for (int j = 0; j < 24; j++) {
                double s = 0;
                for (int k = 0; k < 6; k++) s += D[i][k] * B[k][j];
                DB[i][j] = s;
            }
        const double detJ = 0.125;  // (h/2)^3 with h = 1
        for (int i = 0; i < 24; i++)
            for (int j = 0; j < 24; j++) {
                double s = 0;
                for (int k = 0; k < 6; k++) s += B[k][i] * DB[k][j];
                K[i][j] += s * detJ;
            }
    }
}

float pointTriDist(Vector3 p, const Triangle3& t) {
    // closest point on triangle (Ericson, Real-Time Collision Detection 5.1.5)
    Vector3 a = t.a, b = t.b, c = t.c;
    Vector3 ab = Vector3Subtract(b, a), ac = Vector3Subtract(c, a), ap = Vector3Subtract(p, a);
    float d1 = Vector3DotProduct(ab, ap), d2 = Vector3DotProduct(ac, ap);
    if (d1 <= 0 && d2 <= 0) return Vector3Distance(p, a);
    Vector3 bp = Vector3Subtract(p, b);
    float d3 = Vector3DotProduct(ab, bp), d4 = Vector3DotProduct(ac, bp);
    if (d3 >= 0 && d4 <= d3) return Vector3Distance(p, b);
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return Vector3Distance(p, Vector3Add(a, Vector3Scale(ab, d1 / (d1 - d3))));
    Vector3 cp = Vector3Subtract(p, c);
    float d5 = Vector3DotProduct(ab, cp), d6 = Vector3DotProduct(ac, cp);
    if (d6 >= 0 && d5 <= d6) return Vector3Distance(p, c);
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return Vector3Distance(p, Vector3Add(a, Vector3Scale(ac, d2 / (d2 - d6))));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
        return Vector3Distance(p, Vector3Add(b, Vector3Scale(Vector3Subtract(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6)))));
    float den = 1.0f / (va + vb + vc);
    float v = vb * den, w = vc * den;
    return Vector3Distance(p, Vector3Add(a, Vector3Add(Vector3Scale(ab, v), Vector3Scale(ac, w))));
}

double meshVolume(const std::vector<Triangle3>& tris) {
    double v = 0;
    for (const Triangle3& t : tris) v += Vector3DotProduct(t.a, Vector3CrossProduct(t.b, t.c)) / 6.0;
    return std::fabs(v);
}

}  // namespace

Result solve(const Setup& s, std::atomic<float>* progress, std::atomic<bool>* cancel) {
    Result R;
    auto setP = [&](float v) { if (progress) progress->store(v); };
    auto stop = [&] { return cancel && cancel->load(); };
    if (s.tris.empty()) { R.error = "Nothing to simulate"; return R; }
    if (s.fixedTris.empty()) { R.error = "Pick a fixed face first"; return R; }
    if (s.loadTris.empty()) { R.error = "Pick a face for the force"; return R; }
    setP(0.01f);

    // --- grid ---------------------------------------------------------------------------------
    Vector3 lo = s.tris[0].a, hi = lo;
    for (const Triangle3& t : s.tris)
        for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    Vector3 size = Vector3Subtract(hi, lo);
    double vol = meshVolume(s.tris);
    if (vol <= 1e-9) { R.error = "The body has no volume"; return R; }
    float h = (float)std::cbrt(vol / std::max(500, s.targetElements));
    float longest = std::max(size.x, std::max(size.y, size.z));
    h = std::max(h, longest / 300.0f);
    // fit the thinnest side to a whole number of cells, so plates and beams keep their true thickness
    float thinnest = std::min(size.x, std::min(size.y, size.z));
    if (thinnest > 1e-4f) h = thinnest / std::max(1.0f, std::round(thinnest / h));
    int nx = std::max(1, (int)std::ceil(size.x / h)), ny = std::max(1, (int)std::ceil(size.y / h)), nz = std::max(1, (int)std::ceil(size.z / h));
    Vector3 mid = Vector3Scale(Vector3Add(lo, hi), 0.5f);
    Vector3 org = {mid.x - nx * h / 2, mid.y - ny * h / 2, mid.z - nz * h / 2};
    R.h = h; R.nx = nx; R.ny = ny; R.nz = nz; R.origin = org;

    // --- fill: a ray up through each column of cells, odd crossings = inside -----------------------
    std::vector<int> cellElem((size_t)nx * ny * nz, -1);
    auto cellId = [&](int i, int j, int k) { return (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k); };
    {
        std::vector<std::vector<float>> hits((size_t)nx * nz);
        const float jx = h * 0.01371f, jz = h * 0.00719f;  // keeps rays off shared edges
        for (const Triangle3& t : s.tris) {
            float x0 = std::min({t.a.x, t.b.x, t.c.x}), x1 = std::max({t.a.x, t.b.x, t.c.x});
            float z0 = std::min({t.a.z, t.b.z, t.c.z}), z1 = std::max({t.a.z, t.b.z, t.c.z});
            int i0 = std::max(0, (int)std::floor((x0 - org.x) / h - 0.5f)), i1 = std::min(nx - 1, (int)std::ceil((x1 - org.x) / h - 0.5f));
            int k0 = std::max(0, (int)std::floor((z0 - org.z) / h - 0.5f)), k1 = std::min(nz - 1, (int)std::ceil((z1 - org.z) / h - 0.5f));
            for (int k = k0; k <= k1; k++)
                for (int i = i0; i <= i1; i++) {
                    float px = org.x + (i + 0.5f) * h + jx, pz = org.z + (k + 0.5f) * h + jz;
                    // barycentric in the x-z plane
                    float d = (t.b.z - t.c.z) * (t.a.x - t.c.x) + (t.c.x - t.b.x) * (t.a.z - t.c.z);
                    if (std::fabs(d) < 1e-12f) continue;
                    float w0 = ((t.b.z - t.c.z) * (px - t.c.x) + (t.c.x - t.b.x) * (pz - t.c.z)) / d;
                    float w1 = ((t.c.z - t.a.z) * (px - t.c.x) + (t.a.x - t.c.x) * (pz - t.c.z)) / d;
                    float w2 = 1 - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    hits[(size_t)i + (size_t)nx * k].push_back(w0 * t.a.y + w1 * t.b.y + w2 * t.c.y);
                }
        }
        for (int k = 0; k < nz; k++)
            for (int i = 0; i < nx; i++) {
                auto& v = hits[(size_t)i + (size_t)nx * k];
                if (v.size() < 2) continue;
                std::sort(v.begin(), v.end());
                for (size_t q = 0; q + 1 < v.size(); q += 2) {
                    int j0 = std::max(0, (int)std::ceil((v[q] - org.y) / h - 0.5f));
                    int j1 = std::min(ny - 1, (int)std::floor((v[q + 1] - org.y) / h - 0.5f));
                    for (int j = j0; j <= j1; j++) cellElem[cellId(i, j, k)] = 0;
                }
            }
    }
    setP(0.05f);
    if (stop()) { R.error = "Stopped"; return R; }

    // --- nodes held still / pushed on --------------------------------------------------------------
    const int NX = nx + 1, NY = ny + 1, NZ = nz + 1;
    auto nodeId = [&](int i, int j, int k) { return (size_t)i + (size_t)NX * ((size_t)j + (size_t)NY * k); };
    auto nodePos = [&](int i, int j, int k) { return Vector3{org.x + i * h, org.y + j * h, org.z + k * h}; };
    std::vector<char> solidNode((size_t)NX * NY * NZ, 0);
    for (int k = 0; k < nz; k++)
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++)
                if (cellElem[cellId(i, j, k)] >= 0)
                    for (int a = 0; a < 8; a++) solidNode[nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1))] = 1;
    auto markNear = [&](const std::vector<int>& list, std::vector<char>& mark) {
        float tol = h * 1.0f;
        for (int ti : list) {
            if (ti < 0 || ti >= (int)s.tris.size()) continue;
            const Triangle3& t = s.tris[ti];
            Vector3 a = Vector3Min(t.a, Vector3Min(t.b, t.c)), b = Vector3Max(t.a, Vector3Max(t.b, t.c));
            int i0 = std::max(0, (int)std::floor((a.x - tol - org.x) / h)), i1 = std::min(nx, (int)std::ceil((b.x + tol - org.x) / h));
            int j0 = std::max(0, (int)std::floor((a.y - tol - org.y) / h)), j1 = std::min(ny, (int)std::ceil((b.y + tol - org.y) / h));
            int k0 = std::max(0, (int)std::floor((a.z - tol - org.z) / h)), k1 = std::min(nz, (int)std::ceil((b.z + tol - org.z) / h));
            for (int k = k0; k <= k1; k++)
                for (int j = j0; j <= j1; j++)
                    for (int i = i0; i <= i1; i++) {
                        size_t n = nodeId(i, j, k);
                        if (solidNode[n] && !mark[n] && pointTriDist(nodePos(i, j, k), t) <= tol) mark[n] = 1;
                    }
        }
    };
    std::vector<char> fixedN((size_t)NX * NY * NZ, 0), loadN((size_t)NX * NY * NZ, 0);
    markNear(s.fixedTris, fixedN);
    markNear(s.loadTris, loadN);

    // --- keep only the material joined to the fixed faces (loose bits would float away) -----------
    {
        std::vector<char> seen((size_t)nx * ny * nz, 0);
        std::vector<size_t> stack;
        for (int k = 0; k < nz; k++)
            for (int j = 0; j < ny; j++)
                for (int i = 0; i < nx; i++) {
                    size_t c = cellId(i, j, k);
                    if (cellElem[c] < 0) continue;
                    for (int a = 0; a < 8; a++)
                        if (fixedN[nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1))]) { seen[c] = 1; stack.push_back(c); break; }
                }
        while (!stack.empty()) {
            size_t c = stack.back();
            stack.pop_back();
            int i = (int)(c % nx), j = (int)((c / nx) % ny), k = (int)(c / ((size_t)nx * ny));
            for (int dk = -1; dk <= 1; dk++)
                for (int dj = -1; dj <= 1; dj++)
                    for (int di = -1; di <= 1; di++) {  // cells sharing a corner are joined
                        int a = i + di, b = j + dj, e = k + dk;
                        if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
                        size_t d = cellId(a, b, e);
                        if (cellElem[d] < 0 || seen[d]) continue;
                        seen[d] = 1;
                        stack.push_back(d);
                    }
        }
        int count = 0;
        for (size_t c = 0; c < cellElem.size(); c++) cellElem[c] = (cellElem[c] >= 0 && seen[c]) ? count++ : -1;
        R.elements = count;
    }
    if (R.elements == 0) { R.error = "The fixed face does not touch the body"; return R; }

    // --- compact node numbering, element corner lists -----------------------------------------------
    std::vector<int> nodeIdx((size_t)NX * NY * NZ, -1);
    std::vector<int> elemNodes((size_t)R.elements * 8);
    std::vector<int> elemCell(R.elements);
    int nn = 0;
    for (int k = 0; k < nz; k++)
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++) {
                int e = cellElem[cellId(i, j, k)];
                if (e < 0) continue;
                elemCell[e] = (int)cellId(i, j, k);
                for (int a = 0; a < 8; a++) {
                    size_t n = nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1));
                    if (nodeIdx[n] < 0) nodeIdx[n] = nn++;
                    elemNodes[(size_t)e * 8 + a] = nodeIdx[n];
                }
            }
    const size_t N = (size_t)nn * 3;
    std::vector<char> fixedDof(N, 0);
    std::vector<double> f(N, 0.0);
    int nFixed = 0, nLoad = 0;
    for (size_t n = 0; n < nodeIdx.size(); n++) {
        if (nodeIdx[n] < 0) continue;
        if (fixedN[n]) { nFixed++; for (int d = 0; d < 3; d++) fixedDof[(size_t)nodeIdx[n] * 3 + d] = 1; }
        else if (loadN[n]) nLoad++;
    }
    if (nFixed == 0) { R.error = "The fixed face is too small for the grid: try Fine"; return R; }
    if (nLoad == 0) { R.error = "The force face is not on the part that is held (or it is all fixed)"; return R; }
    for (size_t n = 0; n < nodeIdx.size(); n++)
        if (nodeIdx[n] >= 0 && loadN[n] && !fixedN[n]) {
            f[(size_t)nodeIdx[n] * 3 + 0] = s.force.x / nLoad;
            f[(size_t)nodeIdx[n] * 3 + 1] = s.force.y / nLoad;
            f[(size_t)nodeIdx[n] * 3 + 2] = s.force.z / nLoad;
        }

    // --- solve K u = f: conjugate gradients, Jacobi preconditioner, element by element ----------------
    double K0[24][24];
    unitStiffness(s.material.nu, K0);
    const double scale = (double)s.material.E * h;
    std::vector<double> diag(N, 0.0);
    for (int e = 0; e < R.elements; e++)
        for (int a = 0; a < 8; a++)
            for (int d = 0; d < 3; d++) diag[(size_t)elemNodes[(size_t)e * 8 + a] * 3 + d] += K0[3 * a + d][3 * a + d] * scale;
    for (size_t q = 0; q < N; q++) if (fixedDof[q] || diag[q] <= 0) diag[q] = 1;

    unsigned nth = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    if (R.elements < 4000) nth = 1;
    std::vector<std::vector<double>> part(nth, std::vector<double>(nth > 1 ? N : 0));
    auto matvec = [&](const std::vector<double>& x, std::vector<double>& y) {
        auto run = [&](unsigned t, std::vector<double>& out) {
            int e0 = (int)((long long)R.elements * t / nth), e1 = (int)((long long)R.elements * (t + 1) / nth);
            std::fill(out.begin(), out.end(), 0.0);
            double xe[24], ye[24];
            for (int e = e0; e < e1; e++) {
                const int* en = &elemNodes[(size_t)e * 8];
                for (int a = 0; a < 8; a++)
                    for (int d = 0; d < 3; d++) xe[3 * a + d] = x[(size_t)en[a] * 3 + d];
                for (int r = 0; r < 24; r++) {
                    double sum = 0;
                    for (int c = 0; c < 24; c++) sum += K0[r][c] * xe[c];
                    ye[r] = sum;
                }
                for (int a = 0; a < 8; a++)
                    for (int d = 0; d < 3; d++) out[(size_t)en[a] * 3 + d] += ye[3 * a + d] * scale;
            }
        };
        if (nth == 1) { run(0, y); }
        else {
            std::vector<std::thread> pool;
            for (unsigned t = 0; t < nth; t++) pool.emplace_back(run, t, std::ref(part[t]));
            for (auto& th : pool) th.join();
            for (size_t q = 0; q < N; q++) {
                double sum = 0;
                for (unsigned t = 0; t < nth; t++) sum += part[t][q];
                y[q] = sum;
            }
        }
        for (size_t q = 0; q < N; q++) if (fixedDof[q]) y[q] = 0;
    };
    std::vector<double> u(N, 0.0), r(N), z(N), p(N), Ap(N);
    for (size_t q = 0; q < N; q++) r[q] = fixedDof[q] ? 0 : f[q];
    double fnorm = 0;
    for (double v : r) fnorm += v * v;
    fnorm = std::sqrt(fnorm);
    if (fnorm <= 0) { R.error = "The force is zero"; return R; }
    for (size_t q = 0; q < N; q++) { z[q] = r[q] / diag[q]; p[q] = z[q]; }
    double rz = 0;
    for (size_t q = 0; q < N; q++) rz += r[q] * z[q];
    const double tol = 1e-6;
    const int maxIt = 20000;
    int it = 0;
    for (; it < maxIt; it++) {
        if (stop()) { R.error = "Stopped"; return R; }
        matvec(p, Ap);
        double pAp = 0;
        for (size_t q = 0; q < N; q++) pAp += p[q] * Ap[q];
        if (pAp <= 0) break;
        double alpha = rz / pAp;
        double rr = 0;
        for (size_t q = 0; q < N; q++) { u[q] += alpha * p[q]; r[q] -= alpha * Ap[q]; rr += r[q] * r[q]; }
        double rel = std::sqrt(rr) / fnorm;
        setP(0.1f + 0.85f * (float)std::clamp(std::log(rel) / std::log(tol), 0.0, 1.0));
        if (rel < tol) { it++; break; }
        double rzNew = 0;
        for (size_t q = 0; q < N; q++) { z[q] = r[q] / diag[q]; rzNew += r[q] * z[q]; }
        double beta = rzNew / rz;
        rz = rzNew;
        for (size_t q = 0; q < N; q++) p[q] = z[q] + beta * p[q];
    }
    R.iterations = it;

    // --- stress in each element (at its middle), then averaged onto the corners --------------------
    double D[6][6];
    elasticity(s.material.E, s.material.nu, D);
    // B at each corner of the brick: stresses worked out right at the corners (better at the surface
    // than the middle value), then averaged over the elements that share each corner
    double Bc[8][6][24];
    for (int a = 0; a < 8; a++) {
        float dc[8][3];
        shapeDerivs((a & 1) ? 1.f : -1.f, ((a >> 1) & 1) ? 1.f : -1.f, ((a >> 2) & 1) ? 1.f : -1.f, h, dc);
        bMatrix(dc, Bc[a]);
    }
    auto vonMises = [&](const double B[6][24], const double ue[24]) {
        double eps[6] = {0}, sg[6] = {0};
        for (int i = 0; i < 6; i++)
            for (int j = 0; j < 24; j++) eps[i] += B[i][j] * ue[j];
        for (int i = 0; i < 6; i++)
            for (int j = 0; j < 6; j++) sg[i] += D[i][j] * eps[j];
        return std::sqrt(0.5 * ((sg[0] - sg[1]) * (sg[0] - sg[1]) + (sg[1] - sg[2]) * (sg[1] - sg[2]) + (sg[2] - sg[0]) * (sg[2] - sg[0])) +
                         3 * (sg[3] * sg[3] + sg[4] * sg[4] + sg[5] * sg[5]));
    };
    R.elemStress.assign(R.elements, 0);
    std::vector<double> nodeSum(nn, 0.0);
    std::vector<int> nodeCnt(nn, 0);
    for (int e = 0; e < R.elements; e++) {
        const int* en = &elemNodes[(size_t)e * 8];
        double ue[24];
        for (int a = 0; a < 8; a++)
            for (int d = 0; d < 3; d++) ue[3 * a + d] = u[(size_t)en[a] * 3 + d];
        double avg = 0;
        for (int a = 0; a < 8; a++) {
            double vm = vonMises(Bc[a], ue);
            avg += vm / 8;
            nodeSum[en[a]] += vm;
            nodeCnt[en[a]]++;
        }
        R.elemStress[e] = (float)avg;
    }
    std::vector<float> nodeStress(nn);
    for (int n = 0; n < nn; n++) nodeStress[n] = nodeCnt[n] ? (float)(nodeSum[n] / nodeCnt[n]) : 0;
    for (int n = 0; n < nn; n++) {
        float d = (float)std::sqrt(u[(size_t)n * 3] * u[(size_t)n * 3] + u[(size_t)n * 3 + 1] * u[(size_t)n * 3 + 1] + u[(size_t)n * 3 + 2] * u[(size_t)n * 3 + 2]);
        R.maxDisp = std::max(R.maxDisp, d);
    }
    // Highest stress: the corner-averaged value (single elements on the stair-stepped surface
    // give spikes that are not really there).
    for (size_t g = 0; g < nodeIdx.size(); g++) {
        int n = nodeIdx[g];
        if (n < 0 || fixedN[g]) continue;  // the clamp itself is an idealised edge: skip its corners
        if (nodeStress[n] > R.maxStress) {
            R.maxStress = nodeStress[n];
            int i = (int)(g % NX), j = (int)((g / NX) % NY), k = (int)(g / ((size_t)NX * NY));
            R.maxAt = nodePos(i, j, k);
        }
    }
    if (R.maxStress <= 0)
        for (float v : nodeStress) R.maxStress = std::max(R.maxStress, v);

    // --- onto the surface: each triangle corner looks up the nearest element and blends its corners --
    R.vertStress.assign(s.tris.size() * 3, 0);
    R.vertDisp.assign(s.tris.size() * 3, {0, 0, 0});
    for (size_t t = 0; t < s.tris.size(); t++) {
        const Triangle3& tr = s.tris[t];
        Vector3 pts[3] = {tr.a, tr.b, tr.c};
        for (int c = 0; c < 3; c++) {
            Vector3 p = Vector3Subtract(pts[c], Vector3Scale(tr.normal, h * 0.25f));
            float fx = (p.x - org.x) / h, fy = (p.y - org.y) / h, fz = (p.z - org.z) / h;
            int ci = std::clamp((int)std::floor(fx), 0, nx - 1), cj = std::clamp((int)std::floor(fy), 0, ny - 1), ck = std::clamp((int)std::floor(fz), 0, nz - 1);
            int best = cellElem[cellId(ci, cj, ck)];
            if (best < 0) {
                float bd = 1e30f;
                for (int dk = -2; dk <= 2; dk++)
                    for (int dj = -2; dj <= 2; dj++)
                        for (int di = -2; di <= 2; di++) {
                            int a = ci + di, b = cj + dj, e = ck + dk;
                            if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
                            int el = cellElem[cellId(a, b, e)];
                            if (el < 0) continue;
                            float dd = (a + 0.5f - fx) * (a + 0.5f - fx) + (b + 0.5f - fy) * (b + 0.5f - fy) + (e + 0.5f - fz) * (e + 0.5f - fz);
                            if (dd < bd) { bd = dd; best = el; ci = a; cj = b; ck = e; }
                        }
            }
            if (best < 0) continue;
            float lx = std::clamp(fx - ci, 0.0f, 1.0f), ly = std::clamp(fy - cj, 0.0f, 1.0f), lz = std::clamp(fz - ck, 0.0f, 1.0f);
            float sv = 0;
            Vector3 dv = {0, 0, 0};
            for (int a = 0; a < 8; a++) {
                float w = ((a & 1) ? lx : 1 - lx) * (((a >> 1) & 1) ? ly : 1 - ly) * (((a >> 2) & 1) ? lz : 1 - lz);
                int n = elemNodes[(size_t)best * 8 + a];
                sv += w * nodeStress[n];
                dv = Vector3Add(dv, Vector3Scale(Vector3{(float)u[(size_t)n * 3], (float)u[(size_t)n * 3 + 1], (float)u[(size_t)n * 3 + 2]}, w));
            }
            R.vertStress[t * 3 + c] = sv;
            R.vertDisp[t * 3 + c] = dv;
        }
    }
    R.safety = R.maxStress > 0 ? s.material.yield / R.maxStress : 999;
    R.ok = true;
    setP(1.0f);
    return R;
}

// --- picking a whole face ---------------------------------------------------------------------------
std::vector<int> smoothFace(const std::vector<Triangle3>& tris, size_t first, size_t end, int seed) {
    if (seed < (int)first || seed >= (int)end) return {};
    // corners that sit at the same place get the same key
    auto key = [](Vector3 p) {
        auto q = [](float v) { return (long long)std::llround(v * 1000.0); };
        return std::make_tuple(q(p.x), q(p.y), q(p.z));
    };
    std::map<std::tuple<long long, long long, long long>, int> ids;
    auto vid = [&](Vector3 p) { auto k = key(p); auto it = ids.find(k); if (it != ids.end()) return it->second; int n = (int)ids.size(); ids[k] = n; return n; };
    size_t n = end - first;
    std::vector<std::array<int, 3>> tv(n);
    std::map<std::pair<int, int>, std::vector<int>> edgeTris;
    for (size_t t = 0; t < n; t++) {
        const Triangle3& tr = tris[first + t];
        tv[t] = {vid(tr.a), vid(tr.b), vid(tr.c)};
        for (int e = 0; e < 3; e++) {
            int a = tv[t][e], b = tv[t][(e + 1) % 3];
            edgeTris[{std::min(a, b), std::max(a, b)}].push_back((int)t);
        }
    }
    auto area = [&](int t) {
        const Triangle3& tr = tris[first + t];
        return Vector3Length(Vector3CrossProduct(Vector3Subtract(tr.b, tr.a), Vector3Subtract(tr.c, tr.a))) * 0.5f;
    };
    auto neighbours = [&](int t, auto&& fn) {
        for (int e = 0; e < 3; e++) {
            int a = tv[t][e], b = tv[t][(e + 1) % 3];
            for (int o : edgeTris[{std::min(a, b), std::max(a, b)}]) if (o != t) fn(o);
        }
    };
    // 1. flat groups: triangles joined across edges that do not bend at all
    std::vector<int> group(n, -1);
    std::vector<float> groupArea;
    for (size_t t = 0; t < n; t++) {
        if (group[t] >= 0) continue;
        int g = (int)groupArea.size();
        groupArea.push_back(0);
        std::vector<int> st = {(int)t};
        group[t] = g;
        while (!st.empty()) {
            int c = st.back();
            st.pop_back();
            groupArea[g] += area(c);
            neighbours(c, [&](int o) {
                if (group[o] < 0 && Vector3DotProduct(tris[first + c].normal, tris[first + o].normal) > 0.9999f) { group[o] = g; st.push_back(o); }
            });
        }
    }
    // 2. a curved face is many small flat strips joined at gentle bends: walk across those
    int g0 = group[seed - first];
    std::vector<char> take(groupArea.size(), 0);
    take[g0] = 1;
    float a0 = groupArea[g0];
    auto gentle = [&](int c, int o) {
        float d = Vector3DotProduct(tris[first + c].normal, tris[first + o].normal);
        return d > 0.94f && d <= 0.9999f;
    };
    bool curved = false;
    for (size_t t = 0; t < n && !curved; t++)
        if (group[t] == g0)
            neighbours((int)t, [&](int o) {
                if (gentle((int)t, o) && groupArea[group[o]] < a0 * 4 && groupArea[group[o]] > a0 / 4) curved = true;
            });
    if (curved) {
        std::vector<int> st;
        for (size_t t = 0; t < n; t++) if (group[t] == g0) st.push_back((int)t);
        while (!st.empty()) {
            int c = st.back();
            st.pop_back();
            neighbours(c, [&](int o) {
                int g = group[o];
                if (take[g] || !gentle(c, o) || groupArea[g] > a0 * 4) return;
                take[g] = 1;
                for (size_t t = 0; t < n; t++) if (group[t] == g) st.push_back((int)t);
            });
        }
    }
    std::vector<int> out;
    for (size_t t = 0; t < n; t++) if (take[group[t]]) out.push_back((int)(first + t));
    return out;
}

}  // namespace fea
