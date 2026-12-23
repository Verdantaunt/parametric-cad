// Stress simulation: linear elastic FEA on voxels (see Stress.h).
#include "Stress.h"

#include <raymath.h>

#include <algorithm>
#include <array>
#include <utility>
#include <tuple>
#include <cmath>
#include <map>
#include <thread>
#include <unordered_map>

namespace fea {

const std::vector<Material>& materials() {
    // Typical values for 3D-printed parts along the layers; the last number is the bond between the
    // layers from maker data sheets (upright against flat test bars), on the careful side. Then metals.
    static const std::vector<Material> m = {
        {"PLA", 3500, 0.36f, 45, 1.24f, 0.7f},
        {"PETG", 2100, 0.38f, 40, 1.27f, 0.6f},
        {"ABS", 2000, 0.35f, 35, 1.04f, 0.45f},
        {"Steel", 210000, 0.30f, 235, 7.85f},
        {"ASA", 2200, 0.36f, 35, 1.07f, 0.6f},
        {"PC", 2200, 0.37f, 55, 1.19f, 0.6f},
        {"Nylon", 1800, 0.39f, 45, 1.12f, 0.45f},
        {"PLA-CF", 3900, 0.36f, 36, 1.22f, 0.5f},
        {"Nylon-CF", 3800, 0.36f, 75, 1.06f, 0.6f},
        {"Resin", 2500, 0.38f, 45, 1.18f, 0.9f},
        {"Aluminium", 69000, 0.33f, 240, 2.70f},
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

Color safetyColor(float safety) {
    static const struct { float s; Color c; } stops[] = {
        {1.0f, {225, 45, 40, 255}}, {1.5f, {240, 140, 40, 255}}, {2.0f, {240, 215, 60, 255}},
        {3.0f, {70, 190, 85, 255}}, {8.0f, {50, 110, 215, 255}}};
    if (!(safety > stops[0].s)) return stops[0].c;
    for (int i = 1; i < 5; i++)
        if (safety < stops[i].s) return ColorLerp(stops[i - 1].c, stops[i].c, (safety - stops[i - 1].s) / (stops[i].s - stops[i - 1].s));
    return stops[4].c;
}

namespace {

// Eigenvalues (ascending) and vectors (columns of V) of a small symmetric matrix: Jacobi rotations.
template <int N>
void eigenSym(double A[N][N], double w[N], double V[N][N]) {
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) V[i][j] = i == j;
    for (int sweep = 0; sweep < 60; sweep++) {
        double off = 0, all = 0;
        for (int i = 0; i < N; i++)
            for (int j = 0; j < N; j++) { all += A[i][j] * A[i][j]; if (i != j) off += A[i][j] * A[i][j]; }
        if (off <= 1e-26 * all) break;
        for (int p = 0; p < N; p++)
            for (int q = p + 1; q < N; q++) {
                if (std::fabs(A[p][q]) < 1e-300) continue;
                double th = (A[q][q] - A[p][p]) / (2 * A[p][q]);
                double t = (th >= 0 ? 1 : -1) / (std::fabs(th) + std::sqrt(th * th + 1));
                double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < N; k++) { double a = A[k][p], b = A[k][q]; A[k][p] = c * a - s * b; A[k][q] = s * a + c * b; }
                for (int k = 0; k < N; k++) { double a = A[p][k], b = A[q][k]; A[p][k] = c * a - s * b; A[q][k] = s * a + c * b; }
                for (int k = 0; k < N; k++) { double a = V[k][p], b = V[k][q]; V[k][p] = c * a - s * b; V[k][q] = s * a + c * b; }
            }
    }
    int order[N];
    for (int i = 0; i < N; i++) order[i] = i;
    std::sort(order, order + N, [&](int a, int b) { return A[a][a] < A[b][b]; });
    double W[N][N];
    for (int i = 0; i < N; i++) {
        w[i] = A[order[i]][order[i]];
        for (int k = 0; k < N; k++) W[k][i] = V[k][order[i]];
    }
    for (int i = 0; i < N; i++)
        for (int k = 0; k < N; k++) V[k][i] = W[k][i];
}

float vonMises(const float* q) {
    float a = q[0] - q[1], b = q[1] - q[2], c = q[2] - q[0];
    return std::sqrt(0.5f * (a * a + b * b + c * c) + 3 * (q[3] * q[3] + q[4] * q[4] + q[5] * q[5]));
}

float triArea(const Triangle3& t) {
    return 0.5f * Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
}
Vector3 triMiddle(const Triangle3& t) { return Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3); }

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

Vector3 closestOnTri(Vector3 p, const Triangle3& t) {
    // closest point on triangle (Ericson, Real-Time Collision Detection 5.1.5)
    Vector3 a = t.a, b = t.b, c = t.c;
    Vector3 ab = Vector3Subtract(b, a), ac = Vector3Subtract(c, a), ap = Vector3Subtract(p, a);
    float d1 = Vector3DotProduct(ab, ap), d2 = Vector3DotProduct(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    Vector3 bp = Vector3Subtract(p, b);
    float d3 = Vector3DotProduct(ab, bp), d4 = Vector3DotProduct(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return Vector3Add(a, Vector3Scale(ab, d1 / (d1 - d3)));
    Vector3 cp = Vector3Subtract(p, c);
    float d5 = Vector3DotProduct(ab, cp), d6 = Vector3DotProduct(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return Vector3Add(a, Vector3Scale(ac, d2 / (d2 - d6)));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
        return Vector3Add(b, Vector3Scale(Vector3Subtract(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    float den = 1.0f / (va + vb + vc);
    float v = vb * den, w = vc * den;
    return Vector3Add(a, Vector3Add(Vector3Scale(ab, v), Vector3Scale(ac, w)));
}

float pointTriDist(Vector3 p, const Triangle3& t) { return Vector3Distance(p, closestOnTri(p, t)); }

double meshVolume(const std::vector<Triangle3>& tris) {
    double v = 0;
    for (const Triangle3& t : tris) v += Vector3DotProduct(t.a, Vector3CrossProduct(t.b, t.c)) / 6.0;
    return std::fabs(v);
}

}  // namespace

float pointTriangle(Vector3 p, const Triangle3& t) { return pointTriDist(p, t); }
Vector3 closestOnTriangle(Vector3 p, const Triangle3& t) { return closestOnTri(p, t); }

// Cuts a triangle until no side is longer than `limit` and hands out the bits. A side is always cut in
// the middle, and only if it is too long, so neighbouring triangles stay joined corner to corner.
template <typename Fn>
static void cutUp(const Triangle3& whole, float limit, std::vector<Triangle3>& stack, Fn&& each) {
    stack.assign(1, whole);
    while (!stack.empty()) {
        Triangle3 t = stack.back();
        stack.pop_back();
        const float ab = Vector3Distance(t.a, t.b), bc = Vector3Distance(t.b, t.c), ca = Vector3Distance(t.c, t.a);
        if (std::max(ab, std::max(bc, ca)) <= limit) { each(t); continue; }
        if (bc >= ab && bc >= ca) t = {t.b, t.c, t.a, t.normal};  // the longest side first
        else if (ca >= ab) t = {t.c, t.a, t.b, t.normal};
        Vector3 m = Vector3Scale(Vector3Add(t.a, t.b), 0.5f);
        stack.push_back({t.a, m, t.c, t.normal});
        stack.push_back({m, t.b, t.c, t.normal});
    }
}

bool faceAxis(const std::vector<Triangle3>& tris, const std::vector<int>& face, Vector3& point, Vector3& dir, float& radius) {
    radius = 0;
    double M[3][3] = {}, area = 0;
    Vector3 mid = {0, 0, 0}, mean = {0, 0, 0};
    for (int k : face) {
        const Triangle3& t = tris[k];
        float a = triArea(t);
        const float n[3] = {t.normal.x, t.normal.y, t.normal.z};
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) M[i][j] += (double)a * n[i] * n[j];
        mid = Vector3Add(mid, Vector3Scale(triMiddle(t), a));
        mean = Vector3Add(mean, Vector3Scale(t.normal, a));
        area += a;
    }
    if (area <= 1e-9) return false;
    for (auto& row : M) for (double& v : row) v /= area;
    mid = Vector3Scale(mid, (float)(1 / area));
    double w[3], V[3][3];
    eigenSym<3>(M, w, V);
    if (w[1] < 1e-4) {  // every normal along one line: flat
        point = mid;
        dir = Vector3Length(mean) > 0.01 * area ? Vector3Normalize(mean) : Vector3{(float)V[0][2], (float)V[1][2], (float)V[2][2]};
        return true;
    }
    if (w[0] > 1e-4 || w[1] < 1e-3) return false;
    // Round: every normal is square to the axis. Its place: n . p = n . centre + r for every triangle.
    auto col = [&](int c) { return Vector3{(float)V[0][c], (float)V[1][c], (float)V[2][c]}; };
    dir = col(0);
    float big = std::fabs(dir.x) > std::fabs(dir.y) ? dir.x : dir.y;
    if (std::fabs(dir.z) > std::fabs(big)) big = dir.z;
    if (big < 0) dir = Vector3Negate(dir);
    Vector3 u = col(1), v = col(2);
    double L[3][3] = {}, b[3] = {};
    for (int k : face) {
        const Triangle3& t = tris[k];
        Vector3 p = Vector3Subtract(triMiddle(t), mid);
        double a = triArea(t), row[3] = {Vector3DotProduct(t.normal, u), Vector3DotProduct(t.normal, v), 1}, rhs = Vector3DotProduct(t.normal, p);
        for (int i = 0; i < 3; i++) {
            b[i] += a * row[i] * rhs;
            for (int j = 0; j < 3; j++) L[i][j] += a * row[i] * row[j] / area;
        }
    }
    for (double& x : b) x /= area;
    double lw[3], lv[3][3], x[3] = {};
    eigenSym<3>(L, lw, lv);
    if (lw[0] < 1e-7) return false;  // too few directions to tell where the middle is
    for (int c = 0; c < 3; c++) {
        double q = (lv[0][c] * b[0] + lv[1][c] * b[1] + lv[2][c] * b[2]) / lw[c];
        for (int i = 0; i < 3; i++) x[i] += q * lv[i][c];
    }
    double miss = 0;
    for (int k : face) {
        Vector3 p = Vector3Subtract(triMiddle(tris[k]), mid);
        double e = Vector3DotProduct(tris[k].normal, p) - x[0] * Vector3DotProduct(tris[k].normal, u) - x[1] * Vector3DotProduct(tris[k].normal, v) - x[2];
        miss = std::max(miss, std::fabs(e));
    }
    if (miss > 0.03 * std::fabs(x[2]) + 1e-4) return false;  // an oval, a cam, ...
    point = Vector3Add(mid, Vector3Add(Vector3Scale(u, (float)x[0]), Vector3Scale(v, (float)x[1])));
    radius = (float)std::fabs(x[2]);
    return radius > 1e-4f;
}

static float brickWeight(int a, Vector3 in) {
    return ((a & 1) ? in.x : 1 - in.x) * (((a >> 1) & 1) ? in.y : 1 - in.y) * (((a >> 2) & 1) ? in.z : 1 - in.z);
}

// The cube at (or next to) a point just under the surface, and where in it (0..1).
static int elementAt(const Result& R, Vector3 p, Vector3& in) {
    const int nx = R.nx, ny = R.ny, nz = R.nz;
    auto cell = [&](int i, int j, int k) { return R.cellElem[(size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k)]; };
    const float fx = (p.x - R.origin.x) / R.h, fy = (p.y - R.origin.y) / R.h, fz = (p.z - R.origin.z) / R.h;
    int ci = std::clamp((int)std::floor(fx), 0, nx - 1), cj = std::clamp((int)std::floor(fy), 0, ny - 1), ck = std::clamp((int)std::floor(fz), 0, nz - 1);
    int best = cell(ci, cj, ck);
    if (best < 0) {
        float bd = 1e30f;
        const int oi = ci, oj = cj, ok = ck;
        for (int dk = -2; dk <= 2; dk++)
            for (int dj = -2; dj <= 2; dj++)
                for (int di = -2; di <= 2; di++) {
                    int a = oi + di, b = oj + dj, e = ok + dk;
                    if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
                    int el = cell(a, b, e);
                    if (el < 0) continue;
                    float dd = (a + 0.5f - fx) * (a + 0.5f - fx) + (b + 0.5f - fy) * (b + 0.5f - fy) + (e + 0.5f - fz) * (e + 0.5f - fz);
                    if (dd < bd) { bd = dd; best = el; ci = a; cj = b; ck = e; }
                }
    }
    in = {std::clamp(fx - ci, 0.0f, 1.0f), std::clamp(fy - cj, 0.0f, 1.0f), std::clamp(fz - ck, 0.0f, 1.0f)};
    return best;
}

// Triangles in bits about the size of the cubes (at most some 20000), and each corner's nearest cube.
static Skin cutSkin(const Result& R, const std::vector<Triangle3>& tris) {
    Skin k;
    double area = 0;
    for (const Triangle3& t : tris) area += triArea(t);
    const float bit = std::max(R.h * 1.6f, (float)std::sqrt(area / 6000));
    std::vector<Triangle3> cutting;
    for (const Triangle3& t : tris) cutUp(t, bit, cutting, [&](const Triangle3& q) { k.tris.push_back(q); });
    k.node.assign(k.tris.size() * 24, -1);
    k.at.assign(k.tris.size() * 3, {0, 0, 0});
    for (size_t t = 0; t < k.tris.size(); t++) {
        const Triangle3& tr = k.tris[t];
        const Vector3 pts[3] = {tr.a, tr.b, tr.c};
        for (int c = 0; c < 3; c++) {
            int e = elementAt(R, Vector3Subtract(pts[c], Vector3Scale(tr.normal, R.h * 0.25f)), k.at[t * 3 + c]);
            if (e < 0) continue;
            for (int a = 0; a < 8; a++) k.node[(t * 3 + c) * 8 + a] = R.elemNode[(size_t)e * 8 + a];
        }
    }
    return k;
}

static void shade(const Result& R, Skin& k) {
    const size_t corners = k.at.size();
    k.stress.assign(corners, 0);
    k.layer.assign(corners, 0);
    k.use.assign(corners, 0);
    k.disp.assign(corners, {0, 0, 0});
    for (size_t c = 0; c < corners; c++) {
        if (k.node[c * 8] < 0) continue;
        for (int a = 0; a < 8; a++) {
            const float w = brickWeight(a, k.at[c]);
            const size_t n = (size_t)k.node[c * 8 + a];
            k.stress[c] += w * R.nodeStress[n];
            k.layer[c] += w * R.nodeLayer[n];
            k.disp[c] = Vector3Add(k.disp[c], Vector3Scale(Vector3{R.nodeDisp[n * 3], R.nodeDisp[n * 3 + 1], R.nodeDisp[n * 3 + 2]}, w));
        }
        k.use[c] = k.stress[c] / R.yield;
        if (R.layerYield > 0) k.use[c] = std::max(k.use[c], k.layer[c] / R.layerYield);
    }
}

Result solve(const Setup& s, std::atomic<float>* progress, std::atomic<bool>* cancel) {
    Result R;
    auto setP = [&](float v) { if (progress) progress->store(v); };
    auto stop = [&] { return cancel && cancel->load(); };
    if (s.tris.empty()) { R.error = "Nothing to simulate"; return R; }
    if (s.supports.empty()) { R.error = "Pick a face that is held first"; return R; }
    if (s.loads.empty()) { R.error = "Add a load first"; return R; }
    auto loadName = [&](size_t l) { return s.loads[l].name.empty() ? "Load " + std::to_string(l + 1) : s.loads[l].name; };
    setP(0.01f);

    std::vector<Triangle3> places = s.tris;  // what supports and loads point into
    places.insert(places.end(), s.spots.begin(), s.spots.end());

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

    // --- corners that are held --------------------------------------------------------------
    const int NX = nx + 1, NY = ny + 1, NZ = nz + 1;
    auto nodeId = [&](int i, int j, int k) { return (size_t)i + (size_t)NX * ((size_t)j + (size_t)NY * k); };
    auto nodePos = [&](int i, int j, int k) { return Vector3{org.x + i * h, org.y + j * h, org.z + k * h}; };
    std::vector<char> solidNode((size_t)NX * NY * NZ, 0);
    for (int k = 0; k < nz; k++)
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++)
                if (cellElem[cellId(i, j, k)] >= 0)
                    for (int a = 0; a < 8; a++) solidNode[nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1))] = 1;
    // Each held corner keeps the directions it cannot move in (3 = fixed), square to each other.
    struct Hold { int n = 0; Vector3 d[3]; };
    std::vector<int> holdOf((size_t)NX * NY * NZ, -1);
    std::vector<Hold> holds;
    std::vector<int> supportOf;  // per hold: the support that got there first
    auto addDir = [](Hold& H, Vector3 d) {
        for (int i = 0; i < H.n; i++) d = Vector3Subtract(d, Vector3Scale(H.d[i], Vector3DotProduct(d, H.d[i])));
        if (H.n < 3 && Vector3Length(d) > 0.05f) H.d[H.n++] = Vector3Normalize(d);
    };
    for (size_t si = 0; si < s.supports.size(); si++) {
        const Support& sup = s.supports[si];
        const float tol = h * 1.0f;
        std::unordered_map<size_t, std::pair<float, int>> close;  // corner -> distance to the face, triangle
        for (int ti : sup.tris) {
            if (ti < 0 || ti >= (int)places.size()) continue;
            const Triangle3& t = places[ti];
            Vector3 a = Vector3Min(t.a, Vector3Min(t.b, t.c)), b = Vector3Max(t.a, Vector3Max(t.b, t.c));
            int i0 = std::max(0, (int)std::floor((a.x - tol - org.x) / h)), i1 = std::min(nx, (int)std::ceil((b.x + tol - org.x) / h));
            int j0 = std::max(0, (int)std::floor((a.y - tol - org.y) / h)), j1 = std::min(ny, (int)std::ceil((b.y + tol - org.y) / h));
            int k0 = std::max(0, (int)std::floor((a.z - tol - org.z) / h)), k1 = std::min(nz, (int)std::ceil((b.z + tol - org.z) / h));
            for (int k = k0; k <= k1; k++)
                for (int j = j0; j <= j1; j++)
                    for (int i = i0; i <= i1; i++) {
                        size_t n = nodeId(i, j, k);
                        if (!solidNode[n]) continue;
                        float d = pointTriDist(nodePos(i, j, k), t);
                        if (d > tol) continue;
                        auto [it, fresh] = close.try_emplace(n, d, ti);
                        if (!fresh && d < it->second.first) it->second = {d, ti};
                    }
        }
        Vector3 ap, ad;
        float ar = 0;
        bool round = sup.slide && faceAxis(places, sup.tris, ap, ad, ar) && ar > 0;
        for (const auto& [n, hit] : close) {
            if (holdOf[n] < 0) { holdOf[n] = (int)holds.size(); holds.push_back({}); supportOf.push_back((int)si); }
            Hold& H = holds[holdOf[n]];
            if (!sup.slide) { H.n = 3; H.d[0] = {1, 0, 0}; H.d[1] = {0, 1, 0}; H.d[2] = {0, 0, 1}; continue; }
            Vector3 d = places[hit.second].normal;
            if (round) {  // straight out from the axis, so the facets of the mesh do not stop it turning
                Vector3 q = Vector3Subtract(nodePos((int)(n % NX), (int)((n / NX) % NY), (int)(n / ((size_t)NX * NY))), ap);
                q = Vector3Subtract(q, Vector3Scale(ad, Vector3DotProduct(q, ad)));
                if (Vector3Length(q) > 1e-5f) d = Vector3Normalize(q);
            }
            addDir(H, d);
        }
    }

    // --- keep only the material joined to the held faces (loose bits would float away) ------------
    // Each lump of joined cubes must be held so well that it can neither slide nor turn.
    {
        std::vector<char> seen((size_t)nx * ny * nz, 0);
        std::vector<char> keep((size_t)nx * ny * nz, 0);
        std::vector<size_t> stack, lump;
        size_t biggest = 0;
        bool biggestLoose = false, any = false;
        for (size_t c0 = 0; c0 < cellElem.size(); c0++) {
            if (cellElem[c0] < 0 || seen[c0]) continue;
            lump.clear();
            stack.assign(1, c0);
            seen[c0] = 1;
            while (!stack.empty()) {
                size_t c = stack.back();
                stack.pop_back();
                lump.push_back(c);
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
            // how well is it held? Every held direction c at x stops one mix of sliding and turning: (c, x × c)
            std::vector<size_t> held;
            for (size_t c : lump) {
                int i = (int)(c % nx), j = (int)((c / nx) % ny), k = (int)(c / ((size_t)nx * ny));
                for (int a = 0; a < 8; a++) {
                    size_t n = nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1));
                    if (holdOf[n] >= 0) held.push_back(n);
                }
            }
            std::sort(held.begin(), held.end());
            held.erase(std::unique(held.begin(), held.end()), held.end());
            bool firm = false;
            if (!held.empty()) {
                auto at = [&](size_t n) { return nodePos((int)(n % NX), (int)((n / NX) % NY), (int)(n / ((size_t)NX * NY))); };
                Vector3 mean = {0, 0, 0};
                for (size_t n : held) mean = Vector3Add(mean, Vector3Scale(at(n), 1.0f / held.size()));
                double spread = 0;
                for (size_t n : held) spread += Vector3DistanceSqr(at(n), mean) / held.size();
                float inv = spread > 0 ? (float)(1 / std::sqrt(spread)) : 0;
                double G[6][6] = {}, w[6], V[6][6];
                for (size_t n : held) {
                    Vector3 x = Vector3Scale(Vector3Subtract(at(n), mean), inv);
                    const Hold& H = holds[holdOf[n]];
                    for (int q = 0; q < H.n; q++) {
                        Vector3 m = Vector3CrossProduct(x, H.d[q]);
                        const double r[6] = {H.d[q].x, H.d[q].y, H.d[q].z, m.x, m.y, m.z};
                        for (int a = 0; a < 6; a++)
                            for (int b = 0; b < 6; b++) G[a][b] += r[a] * r[b] / held.size();
                    }
                }
                eigenSym<6>(G, w, V);
                firm = w[0] > 1e-5;
            }
            if (lump.size() > biggest) { biggest = lump.size(); biggestLoose = !held.empty() && !firm; }
            if (firm) { any = true; for (size_t c : lump) keep[c] = 1; }
        }
        if (biggestLoose) { R.error = "It can still slide or turn: hold another face"; return R; }
        if (!any) { R.error = "The held faces are too small for the grid: try Fine"; return R; }
        int count = 0;
        for (size_t c = 0; c < cellElem.size(); c++) cellElem[c] = keep[c] ? count++ : -1;
        R.elements = count;
    }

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
    const size_t nl = s.loads.size();
    R.nodeAt.resize(nn);
    R.nodeHeld.assign(nn, 0);
    std::vector<std::pair<int, Hold>> held;  // compact corner, how it is held
    std::vector<int> heldBy;                 // ... and by which support
    for (size_t n = 0; n < nodeIdx.size(); n++) {
        if (nodeIdx[n] < 0) continue;
        R.nodeAt[nodeIdx[n]] = nodePos((int)(n % NX), (int)((n / NX) % NY), (int)(n / ((size_t)NX * NY)));
        if (holdOf[n] >= 0) { held.push_back({nodeIdx[n], holds[holdOf[n]]}); heldBy.push_back(supportOf[holdOf[n]]); R.nodeHeld[nodeIdx[n]] = 1; }
    }
    // Takes away the part of a movement (or force) the supports stop.
    auto project = [&](std::vector<double>& v) {
        for (const auto& [n, H] : held) {
            double* q = &v[(size_t)n * 3];
            if (H.n == 3) { q[0] = q[1] = q[2] = 0; continue; }
            for (int i = 0; i < H.n; i++) {
                double d = q[0] * H.d[i].x + q[1] * H.d[i].y + q[2] * H.d[i].z;
                q[0] -= d * H.d[i].x; q[1] -= d * H.d[i].y; q[2] -= d * H.d[i].z;
            }
        }
    };
    R.cellElem = cellElem;
    R.elemNode = elemNodes;
    auto locate = [&](Vector3 p, Vector3& in) { return elementAt(R, p, in); };

    // --- the infill: how much of each cube is wall, by how deep under the surface it sits ---------------
    // Inside the walls an open pattern is left, and that is softer than its share of plastic says: a
    // lattice loses about the power 1.5. Its bars see the stress of solid plastic stretched just as much.
    const float fill = std::clamp(s.infill, 0.0f, 1.0f);
    std::vector<float> stiff(R.elements, 1.0f), plastic(R.elements, 1.0f);
    if (fill < 0.999f) {
        const float core = std::max(0.005f, std::pow(fill, 1.5f));
        const int reach = std::min(40, (int)std::ceil(s.walls / h) + 1);
        std::vector<int> depth(R.elements, 0);  // squared, in cells, to the nearest air
        for (int e = 0; e < R.elements; e++) {
            int c = elemCell[e], i = c % nx, j = (c / nx) % ny, k = c / (nx * ny), best = (reach + 1) * (reach + 1);
            for (int q = 1; q * q < best; q++)  // shells round the cell, from the inside out
                for (int dk = -q; dk <= q; dk++)
                    for (int dj = -q; dj <= q; dj++)
                        for (int di = -q; di <= q; di += (std::abs(dk) == q || std::abs(dj) == q) ? 1 : 2 * q) {
                            int d2 = di * di + dj * dj + dk * dk;
                            if (d2 >= best) continue;
                            int a = i + di, b = j + dj, g = k + dk;
                            if (a < 0 || b < 0 || g < 0 || a >= nx || b >= ny || g >= nz || cellElem[cellId(a, b, g)] < 0) best = d2;
                        }
            depth[e] = best;
        }
        for (int e = 0; e < R.elements; e++) {
            float under = (std::sqrt((float)depth[e]) - 1) * h;  // from the surface to the cube's near side
            float wall = std::clamp((s.walls - under) / h, 0.0f, 1.0f);
            stiff[e] = wall + (1 - wall) * core;
            plastic[e] = wall + (1 - wall) * fill;
        }
    }
    double filled = 0;
    for (float v : plastic) filled += v;
    R.mass = (float)(vol * 1e-3 * s.material.density * filled / R.elements);
    // The force on every corner from load l at size 1. False (with R.error set) if it cannot work.
    auto cornerWeight = [](int a, Vector3 in) { return brickWeight(a, in); };
    std::vector<double> given(N);  // the forces before the supports take their part
    auto loadForces = [&](size_t l, std::vector<double>& f) {
        const Load& L = s.loads[l];
        std::fill(f.begin(), f.end(), 0.0);
        auto push = [&](int e, Vector3 in, Vector3 v) {
            for (int a = 0; a < 8; a++) {
                double w = cornerWeight(a, in);
                double* q = &f[(size_t)elemNodes[(size_t)e * 8 + a] * 3];
                q[0] += w * v.x; q[1] += w * v.y; q[2] += w * v.z;
            }
        };
        if (L.kind == LoadKind::Weight) {
            // the body's true weight (N), shared evenly by its cubes
            float each = (float)(vol * 1e-6 * s.material.density * 9.81 / R.elements);
            for (int e = 0; e < R.elements; e++) push(e, {0.5f, 0.5f, 0.5f}, Vector3Scale(L.dir, each * plastic[e]));
        } else {
            // cut the faces into bits no bigger than a cube; each bit pushes on the cube behind it
            struct Bit { int elem; Vector3 in, at, n; float area; };
            std::vector<Bit> bits;
            double landed = 0, total = 0;
            std::vector<Triangle3> stack;
            for (int ti : L.tris) {
                if (ti < 0 || ti >= (int)places.size()) continue;
                cutUp(places[ti], h * 0.7f, stack, [&](const Triangle3& t) {
                    Bit b{-1, {}, triMiddle(t), t.normal, triArea(t)};
                    b.elem = locate(Vector3Subtract(b.at, Vector3Scale(b.n, h * 0.25f)), b.in);
                    total += b.area;
                    if (b.elem < 0) return;
                    landed += b.area;
                    bits.push_back(b);
                });
            }
            if (landed <= 0 || landed < total * 0.5) { R.error = loadName(l) + " is not on the part that is held"; return false; }
            if (L.kind == LoadKind::Force && Vector3Length(L.dir) < 0.5f) {
                R.error = loadName(l) + ": a round face has no in or out, pick another direction";
                return false;
            }
            float part = (float)(1 / landed);
            if (L.kind == LoadKind::Force)
                for (const Bit& b : bits) push(b.elem, b.in, Vector3Scale(L.dir, b.area * part));
            else if (L.kind == LoadKind::Pressure)
                for (const Bit& b : bits) push(b.elem, b.in, Vector3Scale(b.n, -b.area * (float)(total / landed)));
            else {
                Vector3 ap, ad;
                float ar;
                if (L.ownAxis) { ap = L.axisAt; ad = L.axisDir; }
                else if (!faceAxis(places, L.tris, ap, ad, ar)) { R.error = loadName(l) + ": a twist needs one flat or round face"; return false; }
                double sum = 0;
                for (const Bit& b : bits) sum += b.area * Vector3LengthSqr(Vector3CrossProduct(ad, Vector3Subtract(b.at, ap)));
                if (sum <= 0) { R.error = loadName(l) + ": this face is too small to twist"; return false; }
                for (const Bit& b : bits) push(b.elem, b.in, Vector3Scale(Vector3CrossProduct(ad, Vector3Subtract(b.at, ap)), (float)(b.area / sum)));
            }
        }
        double all = 0, left = 0;
        for (double v : f) all += v * v;
        given = f;
        project(f);
        for (double v : f) left += v * v;
        if (left <= all * 1e-10) { R.error = loadName(l) + " only pushes where the part is held"; return false; }
        return true;
    };

    // --- solve K u = f: conjugate gradients, Jacobi preconditioner, element by element ----------------
    double K0[24][24];
    unitStiffness(s.material.nu, K0);
    const double scale = (double)s.material.E * h;
    std::vector<double> diag(N, 0.0);
    for (int e = 0; e < R.elements; e++)
        for (int a = 0; a < 8; a++)
            for (int d = 0; d < 3; d++) diag[(size_t)elemNodes[(size_t)e * 8 + a] * 3 + d] += K0[3 * a + d][3 * a + d] * scale * stiff[e];
    for (double& d : diag) if (d <= 0) d = 1;

    unsigned nth = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    if (R.elements < 4000) nth = 1;
    std::vector<std::vector<double>> part(nth, std::vector<double>(nth > 1 ? N : 0));
    auto matvec = [&](const std::vector<double>& x, std::vector<double>& y, bool free = false) {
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
                    for (int d = 0; d < 3; d++) out[(size_t)en[a] * 3 + d] += ye[3 * a + d] * scale * stiff[e];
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
        if (!free) project(y);
    };

    // stress at each corner of a brick from the movement of its 8 corners
    double D[6][6];
    elasticity(s.material.E, s.material.nu, D);
    double Sc[8][6][24];
    for (int a = 0; a < 8; a++) {
        float dc[8][3];
        double B[6][24];
        shapeDerivs((a & 1) ? 1.f : -1.f, ((a >> 1) & 1) ? 1.f : -1.f, ((a >> 2) & 1) ? 1.f : -1.f, h, dc);
        bMatrix(dc, B);
        for (int i = 0; i < 6; i++)
            for (int j = 0; j < 24; j++) {
                Sc[a][i][j] = 0;
                for (int k = 0; k < 6; k++) Sc[a][i][j] += D[i][k] * B[k][j];
            }
    }
    std::vector<int> nodeCnt(nn, 0);
    for (int n : elemNodes) nodeCnt[n]++;

    std::vector<double> u(N), r(N), z(N), p(N), Ap(N);
    for (size_t l = 0; l < nl; l++) {
        if (!loadForces(l, r)) return R;
        std::fill(u.begin(), u.end(), 0.0);
        double fnorm = 0;
        for (double v : r) fnorm += v * v;
        fnorm = std::sqrt(fnorm);
        auto precondition = [&] {
            for (size_t q = 0; q < N; q++) z[q] = r[q] / diag[q];
            project(z);
            double sum = 0;
            for (size_t q = 0; q < N; q++) sum += r[q] * z[q];
            return sum;
        };
        double rz = precondition();
        p = z;
        const double tol = 1e-6;
        const int maxIt = 20000;
        double rel = 1;
        int it = 0;
        while (it < maxIt) {
            if (stop()) { R.error = "Stopped"; return R; }
            matvec(p, Ap);
            it++;
            double pAp = 0;
            for (size_t q = 0; q < N; q++) pAp += p[q] * Ap[q];
            if (pAp <= 0) break;
            double alpha = rz / pAp;
            double rr = 0;
            for (size_t q = 0; q < N; q++) { u[q] += alpha * p[q]; r[q] -= alpha * Ap[q]; rr += r[q] * r[q]; }
            rel = std::sqrt(rr) / fnorm;
            setP(0.05f + 0.93f * ((float)l + (float)std::clamp(std::log(rel) / std::log(tol), 0.0, 1.0)) / nl);
            if (rel < tol) break;
            double rzNew = precondition();
            double beta = rzNew / rz;
            rz = rzNew;
            for (size_t q = 0; q < N; q++) p[q] = z[q] + beta * p[q];
        }
        R.iterations += it;
        if (!(rel < 1e-3)) { R.error = "Could not work it out: hold the part better, or try Fine"; return R; }

        // the stresses, averaged over the cubes that share each corner
        Result::Unit unit;
        unit.disp.assign(u.begin(), u.end());
        std::vector<double> sum((size_t)nn * 6, 0.0);
        for (int e = 0; e < R.elements; e++) {
            const int* en = &elemNodes[(size_t)e * 8];
            double ue[24];
            for (int a = 0; a < 8; a++)
                for (int d = 0; d < 3; d++) ue[3 * a + d] = u[(size_t)en[a] * 3 + d];
            for (int a = 0; a < 8; a++)
                for (int i = 0; i < 6; i++) {
                    double v = 0;
                    for (int j = 0; j < 24; j++) v += Sc[a][i][j] * ue[j];
                    sum[(size_t)en[a] * 6 + i] += v;
                }
        }
        unit.stress.resize(sum.size());
        for (size_t q = 0; q < sum.size(); q++) unit.stress[q] = (float)(sum[q] / nodeCnt[q / 6]);
        // what the supports push back with: whatever is left over at the held corners
        matvec(u, Ap, true);
        unit.react.assign(s.supports.size(), {0, 0, 0});
        for (size_t q = 0; q < held.size(); q++) {
            const size_t n = (size_t)held[q].first * 3;
            Vector3& v = unit.react[heldBy[q]];
            v = Vector3Add(v, {(float)(Ap[n] - given[n]), (float)(Ap[n + 1] - given[n + 1]), (float)(Ap[n + 2] - given[n + 2])});
        }
        R.units.push_back(std::move(unit));
    }

    // --- what combine() needs to know about the grid --------------------------------------------------
    R.nodeNext.assign((size_t)nn * 26, -1);
    for (int k = 0; k < NZ; k++)
        for (int j = 0; j < NY; j++)
            for (int i = 0; i < NX; i++) {
                int n = nodeIdx[nodeId(i, j, k)];
                if (n < 0) continue;
                int slot = 0;
                for (int dk = -1; dk <= 1; dk++)
                    for (int dj = -1; dj <= 1; dj++)
                        for (int di = -1; di <= 1; di++) {
                            if (!di && !dj && !dk) continue;
                            int a = i + di, b = j + dj, e = k + dk;
                            if (a >= 0 && b >= 0 && e >= 0 && a < NX && b < NY && e < NZ) R.nodeNext[(size_t)n * 26 + slot] = nodeIdx[nodeId(a, b, e)];
                            slot++;
                        }
            }
    R.yield = s.material.yield;
    if (Vector3Length(s.layers) > 0.5f && s.material.layer > 0) {
        R.layers = Vector3Normalize(s.layers);
        R.layerYield = s.material.yield * s.material.layer;
    }
    R.ok = true;
    R.skin = cutSkin(R, s.tris);
    std::vector<float> amounts;
    for (const Load& L : s.loads) amounts.push_back(L.amount);
    combine(R, amounts);
    setP(1.0f);
    return R;
}

void combine(Result& R, const std::vector<float>& amounts) {
    if (!R.ok || amounts.size() != R.units.size()) return;
    const size_t nn = R.nodeAt.size();
    const bool layered = R.layerYield > 0;
    std::vector<float>& sum = R.tensor;
    sum.assign(nn * 6, 0.0f);
    R.nodeDisp.assign(nn * 3, 0.0f);
    R.nodeStress.assign(nn, 0.0f);
    R.nodeLayer.assign(nn, 0.0f);
    R.reactions.assign(R.units.empty() ? 0 : R.units[0].react.size(), {0, 0, 0});
    for (size_t l = 0; l < R.units.size(); l++) {
        const float k = amounts[l];
        for (size_t q = 0; q < sum.size(); q++) sum[q] += k * R.units[l].stress[q];
        for (size_t q = 0; q < R.nodeDisp.size(); q++) R.nodeDisp[q] += k * R.units[l].disp[q];
        for (size_t q = 0; q < R.reactions.size(); q++) R.reactions[q] = Vector3Add(R.reactions[q], Vector3Scale(R.units[l].react[q], k));
    }
    // share of the strength used up at a corner: by the plastic, or by the bond between the layers
    auto useOf = [&](size_t n) {
        float u = R.nodeStress[n] / R.yield;
        return layered ? std::max(u, R.nodeLayer[n] / R.layerYield) : u;
    };
    R.maxDisp = R.maxStress = R.maxLayer = 0;
    int top = -1;
    float anywhere = 0, topUse = 0;
    for (size_t n = 0; n < nn; n++) {
        R.nodeStress[n] = vonMises(&sum[n * 6]);
        if (layered) R.nodeLayer[n] = layerPull(&sum[n * 6], R.layers);
        const float* d = &R.nodeDisp[n * 3];
        R.maxDisp = std::max(R.maxDisp, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        anywhere = std::max(anywhere, R.nodeStress[n]);
        // the held faces themselves are an idealised, infinitely stiff clamp: skip their corners
        if (R.nodeHeld[n]) continue;
        R.maxStress = std::max(R.maxStress, R.nodeStress[n]);
        R.maxLayer = std::max(R.maxLayer, R.nodeLayer[n]);
        if (useOf(n) > topUse) { topUse = useOf(n); top = (int)n; }
    }
    if (top < 0) { R.maxStress = anywhere; topUse = anywhere / R.yield; }

    // the weakest spots: weaker than everything around them, and well apart
    R.spots.clear();
    if (top >= 0) {
        Vector3 lo = R.nodeAt[0], hi = lo;
        for (Vector3 p : R.nodeAt) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
        const float apart = std::max(3 * R.h, 0.15f * Vector3Distance(lo, hi));
        std::vector<int> peaks;
        for (size_t n = 0; n < nn; n++) {
            const float mine = useOf(n);
            if (R.nodeHeld[n] || mine < 0.4f * topUse || (int)n == top) continue;
            bool peak = true;
            for (int q = 0; q < 26 && peak; q++) {
                int o = R.nodeNext[n * 26 + q];
                if (o >= 0 && !R.nodeHeld[o] && useOf(o) > mine) peak = false;
            }
            if (peak) peaks.push_back((int)n);
        }
        std::sort(peaks.begin(), peaks.end(), [&](int a, int b) { float x = useOf(a), y = useOf(b); return x != y ? x > y : a < b; });
        peaks.insert(peaks.begin(), top);
        for (int n : peaks) {
            if (R.spots.size() >= 3) break;
            bool clear = true;
            for (const HotSpot& s : R.spots) clear &= Vector3Distance(s.at, R.nodeAt[n]) >= apart;
            if (!clear) continue;
            HotSpot s;
            s.at = R.nodeAt[n];
            s.stress = R.nodeStress[n];
            s.layer = R.nodeLayer[n];
            s.byLayers = layered && s.layer / R.layerYield > s.stress / R.yield;
            s.safety = 1 / std::max(1e-9f, useOf(n));
            float most = 0;
            for (size_t l = 0; l < R.units.size(); l++) {
                float v = std::fabs(amounts[l]) * vonMises(&R.units[l].stress[(size_t)n * 6]);
                if (v > most) { most = v; s.load = (int)l; }
            }
            R.spots.push_back(s);
        }
        R.maxAt = R.nodeAt[top];
    }
    R.safety = topUse > 0 ? std::min(1 / topUse, 999.0f) : 999;
    shade(R, R.skin);
}

Skin paint(const Result& R, const std::vector<Triangle3>& tris) {
    Skin k;
    if (!R.ok) return k;
    k = cutSkin(R, tris);
    shade(R, k);
    return k;
}

Sample sampleAt(const Result& R, Vector3 p, Vector3 n) {
    Sample out;
    if (!R.ok) return out;
    Vector3 in;
    int e = elementAt(R, Vector3Subtract(p, Vector3Scale(n, R.h * 0.25f)), in);
    if (e < 0) return out;
    float use = 0;
    for (int a = 0; a < 8; a++) {
        const float w = brickWeight(a, in);
        const size_t q = (size_t)R.elemNode[(size_t)e * 8 + a];
        out.stress += w * R.nodeStress[q];
        out.layer += w * R.nodeLayer[q];
        out.disp = Vector3Add(out.disp, Vector3Scale(Vector3{R.nodeDisp[q * 3], R.nodeDisp[q * 3 + 1], R.nodeDisp[q * 3 + 2]}, w));
    }
    use = out.stress / R.yield;
    if (R.layerYield > 0) use = std::max(use, out.layer / R.layerYield);
    out.safety = use > 0 ? std::min(1 / use, 999.0f) : 999;
    out.ok = true;
    return out;
}

float layerPull(const float* q, Vector3 d) {
    const Vector3 t = {q[0] * d.x + q[3] * d.y + q[5] * d.z, q[3] * d.x + q[1] * d.y + q[4] * d.z, q[5] * d.x + q[4] * d.y + q[2] * d.z};
    const float n = Vector3DotProduct(t, d), slide2 = std::max(0.0f, Vector3LengthSqr(t) - n * n), pull = std::max(0.0f, n);
    return std::sqrt(pull * pull + 3 * slide2);
}

float safetyWithLayers(const Result& R, Vector3 d, float yield, float layerYield) {
    float use = 0;
    for (size_t n = 0; n < R.nodeAt.size(); n++) {
        if (R.nodeHeld[n]) continue;
        use = std::max(use, R.nodeStress[n] / yield);
        if (layerYield > 0) use = std::max(use, layerPull(&R.tensor[n * 6], d) / layerYield);
    }
    return use > 0 ? std::min(1 / use, 999.0f) : 999;
}

Alone loadAlone(const Result& R, int l, float amount) {
    Alone out;
    if (l < 0 || l >= (int)R.units.size()) return out;
    const Result::Unit& u = R.units[l];
    for (size_t n = 0; n < R.nodeAt.size(); n++) {
        out.disp = std::max(out.disp, Vector3Length({u.disp[n * 3], u.disp[n * 3 + 1], u.disp[n * 3 + 2]}));
        if (!R.nodeHeld[n]) out.stress = std::max(out.stress, vonMises(&u.stress[n * 6]));
    }
    out.disp *= std::fabs(amount);
    out.stress *= std::fabs(amount);
    return out;
}

std::vector<float> useShares(const Result& R, const std::vector<float>& limits) {
    std::vector<float> out(limits.size() + 1, 0.0f);
    if (R.elements <= 0) return out;
    for (int e = 0; e < R.elements; e++) {
        float stress = 0, layer = 0;
        for (int a = 0; a < 8; a++) {
            const size_t n = (size_t)R.elemNode[(size_t)e * 8 + a];
            stress += R.nodeStress[n] / 8;
            layer += R.nodeLayer[n] / 8;
        }
        const float use = std::max(stress / R.yield, R.layerYield > 0 ? layer / R.layerYield : 0.0f);
        size_t k = 0;
        while (k < limits.size() && use * limits[k] <= 1) k++;
        out[k] += 1.0f / R.elements;
    }
    return out;
}

float mostAmount(const Result& R, const std::vector<float>& amounts, int l, float target) {
    if (!R.ok || l < 0 || l >= (int)R.units.size() || amounts.size() != R.units.size() || target <= 0) return -1;
    const std::vector<float>& one = R.units[l].stress;
    std::vector<float> rest = R.tensor;
    for (size_t q = 0; q < rest.size(); q++) rest[q] -= amounts[l] * one[q];
    const float way = amounts[l] < 0 ? -1.0f : 1.0f;
    auto holds = [&](float k) {
        float q[6];
        for (size_t n = 0; n < R.nodeAt.size(); n++) {
            if (R.nodeHeld[n]) continue;
            for (int i = 0; i < 6; i++) q[i] = rest[n * 6 + i] + way * k * one[n * 6 + i];
            if (vonMises(q) * target > R.yield) return false;
            if (R.layerYield > 0 && layerPull(q, R.layers) * target > R.layerYield) return false;
        }
        return true;
    };
    if (!holds(0)) return -1;
    float lo = 0, hi = std::max(1e-3f, std::fabs(amounts[l]));
    while (holds(hi)) { lo = hi; hi *= 4; if (hi > 1e9f) return 1e9f; }
    for (int i = 0; i < 24 && hi - lo > hi * 1e-3f; i++) (holds((lo + hi) / 2) ? lo : hi) = (lo + hi) / 2;
    return lo;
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
