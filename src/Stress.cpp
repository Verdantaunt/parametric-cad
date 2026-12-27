// Stress simulation: linear elastic FEA on voxels (see Stress.h).
#include "Stress.h"
#include "Contact.h"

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
// `part`: only cubes of that part, unless it has none there.
static int elementAt(const Result& R, Vector3 p, Vector3& in, int part = -1) {
    const int nx = R.nx, ny = R.ny, nz = R.nz;
    auto cell = [&](int i, int j, int k) { return R.cellElem[(size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k)]; };
    const float fx = (p.x - R.origin.x) / R.h, fy = (p.y - R.origin.y) / R.h, fz = (p.z - R.origin.z) / R.h;
    int ci = std::clamp((int)std::floor(fx), 0, nx - 1), cj = std::clamp((int)std::floor(fy), 0, ny - 1), ck = std::clamp((int)std::floor(fz), 0, nz - 1);
    if (R.parts.size() < 2) part = -1;
    auto mine = [&](int e) { return e >= 0 && (part < 0 || R.elemPart[e] == part); };
    int best = cell(ci, cj, ck);
    if (!mine(best)) best = -1;
    if (best < 0) {
        float bd = 1e30f;
        const int oi = ci, oj = cj, ok = ck;
        for (int dk = -2; dk <= 2; dk++)
            for (int dj = -2; dj <= 2; dj++)
                for (int di = -2; di <= 2; di++) {
                    int a = oi + di, b = oj + dj, e = ok + dk;
                    if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
                    int el = cell(a, b, e);
                    if (!mine(el)) continue;
                    float dd = (a + 0.5f - fx) * (a + 0.5f - fx) + (b + 0.5f - fy) * (b + 0.5f - fy) + (e + 0.5f - fz) * (e + 0.5f - fz);
                    if (dd < bd) { bd = dd; best = el; ci = a; cj = b; ck = e; }
                }
    }
    if (best < 0 && part >= 0) return elementAt(R, p, in);
    in = {std::clamp(fx - ci, 0.0f, 1.0f), std::clamp(fy - cj, 0.0f, 1.0f), std::clamp(fz - ck, 0.0f, 1.0f)};
    return best;
}

// Triangles in bits about the size of the cubes (at most some 20000), and each corner's nearest cube.
static Skin cutSkin(const Result& R, const std::vector<Triangle3>& tris, const std::vector<int>& part) {
    Skin k;
    double area = 0;
    for (const Triangle3& t : tris) area += triArea(t);
    const float bit = std::max(R.h * 1.6f, (float)std::sqrt(area / 6000));
    std::vector<Triangle3> cutting;
    for (size_t t = 0; t < tris.size(); t++) {
        const int of = t < part.size() ? part[t] : 0;
        if (of >= 0 && R.parts[of].elements == 0) continue;  // left out
        cutUp(tris[t], bit, cutting, [&](const Triangle3& q) { k.tris.push_back(q); k.part.push_back((unsigned char)std::max(0, of)); });
    }
    k.node.assign(k.tris.size() * 24, -1);
    k.at.assign(k.tris.size() * 3, {0, 0, 0});
    for (size_t t = 0; t < k.tris.size(); t++) {
        const Triangle3& tr = k.tris[t];
        const Vector3 pts[3] = {tr.a, tr.b, tr.c};
        for (int c = 0; c < 3; c++) {
            int e = elementAt(R, Vector3Subtract(pts[c], Vector3Scale(tr.normal, R.h * 0.25f)), k.at[t * 3 + c], k.part[t]);
            if (e < 0) continue;
            for (int a = 0; a < 8; a++) k.node[(t * 3 + c) * 8 + a] = R.elemNode[(size_t)e * 8 + a];
        }
    }
    return k;
}

std::vector<FaceBit> faceBits(const Result& R, const std::vector<Triangle3>& tris, const std::vector<int>& face) {
    std::vector<FaceBit> out;
    std::vector<Triangle3> stack;
    for (int ti : face) {
        if (ti < 0 || ti >= (int)tris.size()) continue;
        cutUp(tris[ti], R.h * 0.7f, stack, [&](const Triangle3& t) {
            FaceBit b{-1, {}, triMiddle(t), t.normal, triArea(t)};
            b.elem = elementAt(R, Vector3Subtract(b.at, Vector3Scale(b.n, R.h * 0.25f)), b.in, ti < (int)R.trisPart.size() ? R.trisPart[ti] : -1);
            if (b.elem >= 0) out.push_back(b);
        });
    }
    return out;
}

float Result::useAt(size_t n) const {
    const PartAnswer& P = parts[cornerPart[n]];
    const float u = nodeStress[n] / P.yield;
    return P.layerYield > 0 ? std::max(u, nodeLayer[n] / P.layerYield) : u;
}

static void shade(const Result& R, Skin& k) {
    const size_t corners = k.at.size();
    k.stress.assign(corners, 0);
    k.layer.assign(corners, 0);
    k.use.assign(corners, 0);
    k.disp.assign(corners, {0, 0, 0});
    k.warmth.assign(R.nodeTemp.empty() ? 0 : corners, 0);
    for (size_t c = 0; c < corners; c++) {
        if (k.node[c * 8] < 0) continue;
        for (int a = 0; a < 8; a++) {
            const float w = brickWeight(a, k.at[c]);
            const size_t n = (size_t)k.node[c * 8 + a];
            k.stress[c] += w * R.nodeStress[n];
            k.layer[c] += w * R.nodeLayer[n];
            if (!k.warmth.empty()) k.warmth[c] += w * R.nodeTemp[R.cornerNode[n]];
            k.disp[c] = Vector3Add(k.disp[c], Vector3Scale(Vector3{R.nodeDisp[n * 3], R.nodeDisp[n * 3 + 1], R.nodeDisp[n * 3 + 2]}, w));
        }
        const PartAnswer& P = R.parts[R.cornerPart[k.node[c * 8]]];
        k.use[c] = k.stress[c] / P.yield;
        if (P.layerYield > 0) k.use[c] = std::max(k.use[c], k.layer[c] / P.layerYield);
    }
}

// Numbers per corner of the grid, `each` of them, handed on to the parts' own corners.
static std::vector<float> ownCorners(const Result& R, std::vector<float> v, int each) {
    v.resize(R.nodeAt.size() * each);
    for (size_t c = R.grid->nodes; c < R.nodeAt.size(); c++)
        for (int d = 0; d < each; d++) v[c * each + d] = v[(size_t)R.cornerNode[c] * each + d];
    return v;
}

void pullIn(const Result& R, std::vector<float>& t) {
    std::vector<float> now(R.pulls.size() * 6, 0.0f);
    for (size_t k = 0; k < R.pulls.size(); k++)
        for (int a = 0; a < 8; a++)
            for (int i = 0; i < 6; i++) now[k * 6 + i] += R.pulls[k].w[a] * t[(size_t)R.pulls[k].from[a] * 6 + i];
    for (size_t k = 0; k < R.pulls.size(); k++) std::copy(&now[k * 6], &now[k * 6] + 6, &t[(size_t)R.pulls[k].corner * 6]);
}

void fillUnit(const Result& R, const GridSolver& solver, const Vec& u, const Vec& pushed, const std::vector<double>& press, Result::Unit& unit) {
    const Grid& g = solver.grid();
    const size_t nc = R.nodeAt.size();
    const bool joints = !R.joints.empty();
    std::vector<double> sum(nc * 6, 0.0), own(joints ? nc * 3 : 0, 0.0);  // own: what a part's cubes pull with at its corners
    std::vector<double> cubes(nc, 0.0);
    std::vector<int> sharedBy(g.nodes, 0);
    std::vector<char> atJoint(nc, 0);
    for (size_t c = 0; c < nc; c++) sharedBy[R.cornerNode[c]]++;
    for (const Joint& J : R.joints) for (const Joint::Bit& b : J.bits) atJoint[b.a] = atJoint[b.b] = 1;
    for (int e = 0; e < g.elements(); e++) {
        const int* en = &g.elemNode[(size_t)e * 8];
        const int* ec = &R.elemNode[(size_t)e * 8];
        const Brick& b = solver.brickOf(e);
        double ue[24];
        for (int i = 0; i < 24; i++) ue[i] = u[(size_t)en[i / 3] * 3 + i % 3];
        const double share = R.fill[e];  // a cube that is mostly air has little to say
        for (int a = 0; a < 8; a++) {
            cubes[ec[a]] += share;
            for (int i = 0; i < 6; i++) {
                double v = i < 3 && !press.empty() ? -press[e] : 0;
                for (int j = 0; j < 24; j++) v += b.corner[a][i][j] * ue[j];
                sum[(size_t)ec[a] * 6 + i] += v * share;
            }
            if (!atJoint[ec[a]]) continue;
            for (int d = 0; d < 3; d++) {
                double v = 0;
                for (int j = 0; j < 24; j++) v += b.K[3 * a + d][j] * ue[j];
                own[(size_t)ec[a] * 3 + d] += v * g.stiff[e];
            }
        }
    }
    unit.disp = ownCorners(R, std::vector<float>(u.begin(), u.end()), 3);
    unit.stress.resize(sum.size());
    for (size_t q = 0; q < sum.size(); q++) unit.stress[q] = (float)(sum[q] / cubes[q / 6]);
    pullIn(R, unit.stress);
    for (size_t q = 0; q < own.size(); q++) own[q] -= pushed[q];  // the rest comes through the joint
    unit.pass.clear();
    for (const Joint& J : R.joints)
        for (const Joint::Bit& b : J.bits) {  // with more than two parts at a corner each pair takes its share
            const double* p = &own[(size_t)b.a * 3];
            const double* o = &own[(size_t)b.b * 3];
            const double k = 1.0 / sharedBy[R.cornerNode[b.a]];
            unit.pass.push_back({(float)((p[0] - o[0]) * k), (float)((p[1] - o[1]) * k), (float)((p[2] - o[2]) * k)});
        }
}

Result solve(const Setup& s, std::atomic<float>* progress, std::atomic<bool>* cancel) {
    Result R;
    auto setP = [&](float v) { if (progress) progress->store(v); };
    auto stop = [&] { return cancel && cancel->load(); };
    if (s.tris.empty()) { R.error = "Nothing to simulate"; return R; }
    // things that push but don't pull: see Contact.h
    bool touching = !s.screws.empty() || s.meet != Meet::Glued;
    for (const Support& q : s.supports) touching |= q.lean;
    for (const Pair& q : s.pairs) touching |= q.how != Meet::Glued;
    if (!s.wrong.empty()) { R.error = s.wrong; return R; }
    if (s.supports.empty() && s.screws.empty() && !s.free) { R.error = "Pick a face that is held first"; return R; }
    if (s.loads.empty() && !s.noLoads && !s.free) { R.error = "Add a load first"; return R; }
    auto loadName = [&](size_t l) { return s.loads[l].name.empty() ? "Load " + std::to_string(l + 1) : s.loads[l].name; };
    setP(0.01f);

    std::vector<Triangle3> places = s.tris;  // what supports and loads point into
    places.insert(places.end(), s.spots.begin(), s.spots.end());

    // --- the parts: one, or several in a row in s.tris ------------------------------------------------
    std::vector<Part> parts = s.parts;
    if (parts.empty()) parts.push_back({"", s.material, s.tris.size(), s.infill});
    const int np = (int)parts.size();
    const bool many = np > 1;
    if (np > 30) { R.error = "30 parts is the most"; return R; }
    std::vector<size_t> partEnd;
    std::vector<double> partVol;
    double vol = 0;
    for (const Part& p : parts) {
        const size_t from = partEnd.empty() ? 0 : partEnd.back(), to = std::min(s.tris.size(), from + p.tris);
        partEnd.push_back(to);
        partVol.push_back(meshVolume(std::vector<Triangle3>(s.tris.begin() + from, s.tris.begin() + to)));
        if (partVol.back() <= 1e-9) { R.error = many ? p.name + " has no volume" : "The body has no volume"; return R; }
        vol += partVol.back();
        PartAnswer a;
        a.name = p.name;
        a.material = p.index;
        a.yield = p.material.yield;
        a.density = p.material.density;
        if (Vector3Length(s.layers) > 0.5f && p.material.layer > 0) a.layerYield = p.material.yield * p.material.layer;
        R.parts.push_back(a);
    }
    R.trisPart.assign(places.size(), many ? -1 : 0);
    for (int p = 0; p < np; p++) std::fill(R.trisPart.begin() + (p ? partEnd[p - 1] : 0), R.trisPart.begin() + partEnd[p], p);
    for (size_t k = 0; k < s.spotPart.size() && k < s.spots.size(); k++) R.trisPart[s.tris.size() + k] = std::clamp(s.spotPart[k], -1, np - 1);

    // --- grid ---------------------------------------------------------------------------------
    Vector3 lo = s.tris[0].a, hi = lo;
    for (const Triangle3& t : s.tris)
        for (Vector3 p : {t.a, t.b, t.c}) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    Vector3 size = Vector3Subtract(hi, lo);
    float h = (float)std::cbrt(vol / std::max(500, s.targetElements));
    float longest = std::max(size.x, std::max(size.y, size.z));
    h = std::max(h, longest / 300.0f);
    // fit the thinnest side to a whole number of cells, so plates and beams keep their true thickness
    float thinnest = std::min(size.x, std::min(size.y, size.z));
    if (thinnest > 1e-4f) h = thinnest / std::max(1.0f, std::round(thinnest / h));
    // Several parts: the size and place of the grid that come closest to where all of them begin and end,
    // the thin ones first (a sheet between two plates should be as thick as it is)
    Vector3 shift = {0, 0, 0};
    if (many) {
        struct Plane { float at, weight; };
        std::vector<Plane> planes[3];
        for (int p = 0; p < np; p++) {
            Vector3 a = s.tris[p ? partEnd[p - 1] : 0].a, b = a;
            for (size_t k = p ? partEnd[p - 1] : 0; k < partEnd[p]; k++)
                for (Vector3 q : {s.tris[k].a, s.tris[k].b, s.tris[k].c}) { a = Vector3Min(a, q); b = Vector3Max(b, q); }
            const float from[3] = {a.x, a.y, a.z}, to[3] = {b.x, b.y, b.z};
            for (int d = 0; d < 3; d++)
                for (float at : {from[d], to[d]}) planes[d].push_back({at, 1 / std::max(1e-3f, to[d] - from[d])});
        }
        auto miss = [](const std::vector<Plane>& all, float size, float first) {
            float sum = 0;
            for (const Plane& q : all) { const float x = (q.at - first) / size, off = x - std::round(x); sum += q.weight * size * off * off; }
            return sum;
        };
        const float whole = h, low[3] = {lo.x, lo.y, lo.z};
        std::vector<float> sizes = {whole};  // also cubes that fit a whole number of times in one of the parts
        for (const auto& all : planes)
            for (const Plane& q : all)
                for (int k = 1; k <= 12; k++)
                    if (const float size = 1 / (q.weight * k); size > whole * 0.75f && size < whole * 1.35f) sizes.push_back(size);
        std::sort(sizes.begin() + 1, sizes.end());
        float best = 1e30f;
        for (size_t k = 0; k < sizes.size(); k++) {
            const float size = sizes[k];
            if (k && size < sizes[k - 1] * 1.001f && k > 1) continue;
            float sum = 0, first[3];
            for (int d = 0; d < 3; d++) {
                float least = 1e30f;
                for (const Plane& q : planes[d]) {  // a grid line through one of them
                    const float at = q.at - std::ceil((q.at - low[d]) / size - 1e-3f) * size, v = miss(planes[d], size, at);
                    if (v < least - 1e-7f) { least = v; first[d] = at; }
                }
                sum += least;
            }
            if (sum < best * 0.95f - 1e-6f) { best = sum; h = size; shift = {first[0], first[1], first[2]}; }
        }
    }
    int nx = std::max(1, (int)std::ceil(size.x / h)), ny = std::max(1, (int)std::ceil(size.y / h)), nz = std::max(1, (int)std::ceil(size.z / h));
    Vector3 mid = Vector3Scale(Vector3Add(lo, hi), 0.5f);
    Vector3 org = {mid.x - nx * h / 2, mid.y - ny * h / 2, mid.z - nz * h / 2};
    if (many) {
        org = shift;
        nx = std::max(1, (int)std::ceil((hi.x - org.x) / h - 1e-3f));
        ny = std::max(1, (int)std::ceil((hi.y - org.y) / h - 1e-3f));
        nz = std::max(1, (int)std::ceil((hi.z - org.z) / h - 1e-3f));
    }
    R.h = h; R.nx = nx; R.ny = ny; R.nz = nz; R.origin = org;

    // --- fill: a ray up through each column of cells, odd crossings = inside -----------------------
    std::vector<int> cellElem((size_t)nx * ny * nz, -1);
    std::vector<unsigned char> cellPart((size_t)nx * ny * nz, 0);
    std::unordered_map<size_t, unsigned> overlap;  // cells that are inside more than one part: which ones
    auto cellId = [&](int i, int j, int k) { return (size_t)i + (size_t)nx * ((size_t)j + (size_t)ny * k); };
    std::vector<int> partOrder(np);  // the biggest first: a screw that overlaps a block stays a screw
    for (int p = 0; p < np; p++) partOrder[p] = p;
    std::stable_sort(partOrder.begin(), partOrder.end(), [&](int a, int b) { return partVol[a] > partVol[b]; });
    for (int part : partOrder) {
        std::vector<std::vector<float>> hits((size_t)nx * nz);
        const float jx = h * 0.01371f, jz = h * 0.00719f;  // keeps rays off shared edges
        for (size_t ti = part ? partEnd[part - 1] : 0; ti < partEnd[part]; ti++) {
            const Triangle3& t = s.tris[ti];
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
                    for (int j = j0; j <= j1; j++) {
                        const size_t c = cellId(i, j, k);
                        if (cellElem[c] >= 0 && cellPart[c] != part) overlap[c] |= 1u << cellPart[c] | 1u << part;
                        cellElem[c] = 0;
                        cellPart[c] = (unsigned char)part;
                    }
                }
            }
    }
    // --- cubes that a slanted or round surface cuts: how much of them is inside, by 4 x 4 rays in each --------
    // They are as much softer. Without that the surface is a staircase, with a peak of stress in every step. What is held
    // and where parts meet keeps whole cubes: there the staircase does no harm, and a soft cube would.
    std::vector<float> cellFill(cellElem.size(), 1.0f);
    {
        std::vector<char> whole(cellElem.size(), 0);
        for (const Support& sup : s.supports)
            for (int ti : sup.tris) {
                if (ti < 0 || ti >= (int)places.size()) continue;
                const Triangle3& t = places[ti];
                const Vector3 a = Vector3Min(t.a, Vector3Min(t.b, t.c)), b = Vector3Max(t.a, Vector3Max(t.b, t.c));
                for (int k = std::max(0, (int)std::floor((a.z - org.z) / h - 1)); k <= std::min(nz - 1, (int)std::floor((b.z - org.z) / h + 1)); k++)
                    for (int j = std::max(0, (int)std::floor((a.y - org.y) / h - 1)); j <= std::min(ny - 1, (int)std::floor((b.y - org.y) / h + 1)); j++)
                        for (int i = std::max(0, (int)std::floor((a.x - org.x) / h - 1)); i <= std::min(nx - 1, (int)std::floor((b.x - org.x) / h + 1)); i++)
                            if (pointTriDist({org.x + (i + 0.5f) * h, org.y + (j + 0.5f) * h, org.z + (k + 0.5f) * h}, t) < h * 1.2f) whole[cellId(i, j, k)] = 1;
            }
        constexpr int kRays = 4;
        const int sx = nx * kRays, sz = nz * kRays;
        const float step = h / kRays, jx = step * 0.01371f, jz = step * 0.00719f;
        std::vector<float> fill(cellElem.size(), 0.0f);
        std::vector<unsigned char> fillPart(cellElem.size(), 255);
        std::vector<std::pair<int, float>> hits;
        for (int part = 0; part < np; part++) {
            hits.clear();
            for (size_t ti = part ? partEnd[part - 1] : 0; ti < partEnd[part]; ti++) {
                const Triangle3& t = s.tris[ti];
                const float d = (t.b.z - t.c.z) * (t.a.x - t.c.x) + (t.c.x - t.b.x) * (t.a.z - t.c.z);
                if (std::fabs(d) < 1e-12f) continue;
                const int i0 = std::max(0, (int)std::floor((std::min({t.a.x, t.b.x, t.c.x}) - org.x) / step - 0.5f)), i1 = std::min(sx - 1, (int)std::ceil((std::max({t.a.x, t.b.x, t.c.x}) - org.x) / step - 0.5f));
                const int k0 = std::max(0, (int)std::floor((std::min({t.a.z, t.b.z, t.c.z}) - org.z) / step - 0.5f)), k1 = std::min(sz - 1, (int)std::ceil((std::max({t.a.z, t.b.z, t.c.z}) - org.z) / step - 0.5f));
                for (int k = k0; k <= k1; k++)
                    for (int i = i0; i <= i1; i++) {
                        const float px = org.x + (i + 0.5f) * step + jx, pz = org.z + (k + 0.5f) * step + jz;
                        const float w0 = ((t.b.z - t.c.z) * (px - t.c.x) + (t.c.x - t.b.x) * (pz - t.c.z)) / d, w1 = ((t.c.z - t.a.z) * (px - t.c.x) + (t.a.x - t.c.x) * (pz - t.c.z)) / d, w2 = 1 - w0 - w1;
                        if (w0 >= 0 && w1 >= 0 && w2 >= 0) hits.push_back({i + sx * k, w0 * t.a.y + w1 * t.b.y + w2 * t.c.y});
                    }
            }
            std::sort(hits.begin(), hits.end());
            for (size_t q = 0; q + 1 < hits.size();) {
                if (hits[q].first != hits[q + 1].first) { q++; continue; }
                const int i = hits[q].first % sx / kRays, k = hits[q].first / sx / kRays;
                const float from = (hits[q].second - org.y) / h, to = (hits[q + 1].second - org.y) / h;
                for (int j = std::max(0, (int)std::floor(from)); j <= std::min(ny - 1, (int)std::floor(to)); j++) {
                    const size_t c = cellId(i, j, k);
                    const float in = std::min(to, j + 1.0f) - std::max(from, (float)j);
                    if (in <= 1e-5f) continue;
                    fill[c] += in / (kRays * kRays);
                    if (fillPart[c] == 255) fillPart[c] = (unsigned char)part;
                    else if (fillPart[c] != part) fillPart[c] = 254;  // two parts in it
                }
                q += 2;
            }
        }
        std::vector<size_t> more;
        for (int k = 0; k < nz; k++)
            for (int j = 0; j < ny; j++)
                for (int i = 0; i < nx; i++) {
                    const size_t c = cellId(i, j, k);
                    const bool in = cellElem[c] >= 0;
                    if (whole[c] || fillPart[c] >= 254 || fill[c] > 0.98f || (!in && fill[c] < 0.1f)) continue;
                    bool alone = true, beside = in;  // no other part near; a new one hangs on a cube that is mostly inside
                    for (int q = 0; q < 27 && alone; q++) {
                        const int a = i + q % 3 - 1, b = j + q / 3 % 3 - 1, e = k + q / 9 - 1;
                        if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
                        const size_t o = cellId(a, b, e);
                        alone = fillPart[o] == 255 || fillPart[o] == fillPart[c];
                        if (std::abs(a - i) + std::abs(b - j) + std::abs(e - k) == 1) beside |= cellElem[o] >= 0;
                    }
                    if (!alone || !beside) continue;
                    if (!in) more.push_back(c);
                    cellFill[c] = std::max(0.1f, fill[c]);
                }
        for (size_t c : more) { cellElem[c] = 0; cellPart[c] = fillPart[c]; }
    }
    setP(0.05f);
    if (stop()) { R.error = "Stopped"; return R; }

    // --- corners that are held --------------------------------------------------------------
    const int NX = nx + 1, NY = ny + 1, NZ = nz + 1;
    auto nodeId = [&](int i, int j, int k) { return (size_t)i + (size_t)NX * ((size_t)j + (size_t)NY * k); };
    auto nodePos = [&](int i, int j, int k) { return Vector3{org.x + i * h, org.y + j * h, org.z + k * h}; };
    const size_t lattice = (size_t)NX * NY * NZ;
    std::vector<unsigned> partsAt(lattice, 0);  // the parts with a cube at each corner of the grid, one bit each
    for (int k = 0; k < nz; k++)
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++)
                if (cellElem[cellId(i, j, k)] >= 0)
                    for (int a = 0; a < 8; a++) partsAt[nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1))] |= 1u << cellPart[cellId(i, j, k)];
    // Where two parts meet: are they really that close, or only in neighbouring cubes? Joined parts share
    // the corner; parts that are not each get their own. A corner that splits has more numbers past `lattice`.
    struct Meeting {
        size_t n;
        std::vector<int> part;                 // who is here
        std::vector<size_t> slot;              // ... and which corner number they use
        std::vector<Vector3> out, on, normal;  // the way out of each by its cubes, the nearest place on its surface, its normal
        std::vector<float> dist, gap;          // ... how far off that is; gap: part.size() squared
    };
    std::vector<Meeting> meetings;
    std::unordered_map<size_t, int> meetingAt;
    std::vector<size_t> extraLat;  // where the corners past `lattice` sit
    if (many) {
        for (size_t n = 0; n < lattice; n++) {
            if (!(partsAt[n] & (partsAt[n] - 1))) continue;
            Meeting m;
            m.n = n;
            for (int p = 0; p < np; p++) if (partsAt[n] >> p & 1) m.part.push_back(p);
            const size_t c = m.part.size();
            m.out.assign(c, {0, 0, 0});
            m.on = m.normal = m.out;
            m.dist.assign(c, 1e30f);
            m.gap.assign(c * c, 1e30f);
            meetingAt[n] = (int)meetings.size();
            meetings.push_back(std::move(m));
        }
        auto indexOf = [](const Meeting& m, int p) { return (int)(std::lower_bound(m.part.begin(), m.part.end(), p) - m.part.begin()); };
        for (Meeting& m : meetings) {
            const int i = (int)(m.n % NX), j = (int)((m.n / NX) % NY), k = (int)(m.n / ((size_t)NX * NY));
            for (int a = 0; a < 8; a++) {
                const int x = i - (a & 1), y = j - ((a >> 1) & 1), z = k - ((a >> 2) & 1);
                if (x < 0 || y < 0 || z < 0 || x >= nx || y >= ny || z >= nz || cellElem[cellId(x, y, z)] < 0) continue;
                const int q = indexOf(m, cellPart[cellId(x, y, z)]);
                const Vector3 way = {(a & 1) ? -1.0f : 1.0f, (a & 2) ? -1.0f : 1.0f, (a & 4) ? -1.0f : 1.0f};
                for (int o = 0; o < (int)m.part.size(); o++) m.out[o] = o == q ? Vector3Subtract(m.out[o], way) : Vector3Add(m.out[o], way);
                if (auto it = overlap.find(cellId(x, y, z)); it != overlap.end())
                    for (size_t o = 0; o < m.part.size(); o++)
                        for (size_t u = 0; u < m.part.size(); u++)
                            if (o != u && (it->second >> m.part[o] & 1) && (it->second >> m.part[u] & 1)) m.gap[o * m.part.size() + u] = 0;
            }
            for (Vector3& v : m.out) if (Vector3Length(v) > 0.1f) v = Vector3Normalize(v);
        }
        // every meeting near a triangle of part p, with p's place in it
        auto nearby = [&](auto&& each) {
            for (int p = 0; p < np; p++)
                for (size_t ti = p ? partEnd[p - 1] : 0; ti < partEnd[p]; ti++) {
                    const Triangle3& t = s.tris[ti];
                    const float tol = h * 1.8f;
                    const Vector3 a = Vector3Min(t.a, Vector3Min(t.b, t.c)), b = Vector3Max(t.a, Vector3Max(t.b, t.c));
                    const int i0 = std::max(0, (int)std::floor((a.x - tol - org.x) / h)), i1 = std::min(nx, (int)std::ceil((b.x + tol - org.x) / h));
                    const int j0 = std::max(0, (int)std::floor((a.y - tol - org.y) / h)), j1 = std::min(ny, (int)std::ceil((b.y + tol - org.y) / h));
                    const int k0 = std::max(0, (int)std::floor((a.z - tol - org.z) / h)), k1 = std::min(nz, (int)std::ceil((b.z + tol - org.z) / h));
                    for (int k = k0; k <= k1; k++)
                        for (int j = j0; j <= j1; j++)
                            for (int i = i0; i <= i1; i++) {
                                const size_t n = nodeId(i, j, k);
                                if (!(partsAt[n] >> p & 1) || !(partsAt[n] & (partsAt[n] - 1))) continue;
                                Meeting& m = meetings[meetingAt.find(n)->second];
                                each(m, indexOf(m, p), t);
                            }
                }
        };
        std::vector<float> score;  // the nearest triangle, but one that looks at the other part before one round the edge
        std::vector<size_t> scoreFrom(meetings.size() + 1, 0);
        for (size_t q = 0; q < meetings.size(); q++) scoreFrom[q + 1] = scoreFrom[q] + meetings[q].part.size();
        score.assign(scoreFrom.back(), 1e30f);
        nearby([&](Meeting& m, int me, const Triangle3& t) {
            const Vector3 p = nodePos((int)(m.n % NX), (int)((m.n / NX) % NY), (int)(m.n / ((size_t)NX * NY))), on = closestOnTri(p, t);
            const float d = Vector3Distance(p, on), v = d - 0.3f * h * Vector3DotProduct(t.normal, m.out[me]);
            if (d < m.dist[me]) { m.dist[me] = d; m.on[me] = on; }
            float& best = score[scoreFrom[&m - meetings.data()] + me];
            if (v < best) { best = v; m.normal[me] = t.normal; }
        });
        nearby([&](Meeting& m, int me, const Triangle3& t) {
            const size_t c = m.part.size();
            for (size_t o = 0; o < c; o++) {
                if ((int)o == me || m.dist[o] > 1e29f) continue;
                const float d = pointTriDist(m.on[o], t);
                m.gap[o * c + me] = std::min(m.gap[o * c + me], d);
                m.gap[me * c + o] = std::min(m.gap[me * c + o], d);
            }
        });
        const float join = std::max(1e-3f, s.join);
        for (Meeting& m : meetings) {
            const size_t c = m.part.size();
            std::vector<int> group(c);
            for (size_t o = 0; o < c; o++) group[o] = (int)o;
            for (size_t o = 0; o < c; o++)
                for (size_t u = o + 1; u < c; u++)
                    if (m.gap[o * c + u] <= join && group[o] != group[u] && s.meets(m.part[o], m.part[u]) == Meet::Glued) {
                        const int from = group[u], to = group[o];
                        for (int& g : group) if (g == from) g = to;
                    }
            m.slot.assign(c, m.n);
            for (size_t o = 0; o < c; o++) {
                if (group[o] == group[0]) continue;
                size_t first = 0;
                while (group[first] != group[o]) first++;
                if (first < o) { m.slot[o] = m.slot[first]; continue; }
                m.slot[o] = lattice + extraLat.size();
                extraLat.push_back(m.n);
            }
            for (size_t o = 0; o < c; o++) if (Vector3Length(m.normal[o]) < 0.5f) m.normal[o] = m.out[o];
        }
    }
    const size_t slots = lattice + extraLat.size();
    auto latOf = [&](size_t slot) { return slot < lattice ? slot : extraLat[slot - lattice]; };
    auto slotOf = [&](size_t n, int part) {
        if (!(partsAt[n] & (partsAt[n] - 1))) return n;
        const Meeting& m = meetings[meetingAt.find(n)->second];
        return m.slot[std::lower_bound(m.part.begin(), m.part.end(), part) - m.part.begin()];
    };
    auto slotPos = [&](size_t slot) { const size_t n = latOf(slot); return nodePos((int)(n % NX), (int)((n / NX) % NY), (int)(n / ((size_t)NX * NY))); };
    // Each held corner keeps the directions it cannot move in (3 = fixed), square to each other.
    struct Hold { int n = 0; Vector3 d[3]; };
    std::vector<int> holdOf(slots, -1);
    std::vector<Hold> holds;
    std::vector<int> supportOf;  // per hold: the support that got there first
    struct Rest { size_t slot; Vector3 n; int support; };  // corners that lean on something solid
    std::vector<Rest> rests;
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
            const int part = R.trisPart[ti];
            Vector3 a = Vector3Min(t.a, Vector3Min(t.b, t.c)), b = Vector3Max(t.a, Vector3Max(t.b, t.c));
            int i0 = std::max(0, (int)std::floor((a.x - tol - org.x) / h)), i1 = std::min(nx, (int)std::ceil((b.x + tol - org.x) / h));
            int j0 = std::max(0, (int)std::floor((a.y - tol - org.y) / h)), j1 = std::min(ny, (int)std::ceil((b.y + tol - org.y) / h));
            int k0 = std::max(0, (int)std::floor((a.z - tol - org.z) / h)), k1 = std::min(nz, (int)std::ceil((b.z + tol - org.z) / h));
            for (int k = k0; k <= k1; k++)
                for (int j = j0; j <= j1; j++)
                    for (int i = i0; i <= i1; i++) {
                        size_t n = nodeId(i, j, k);
                        if (!partsAt[n] || (part >= 0 && !(partsAt[n] >> part & 1))) continue;
                        if (many) {
                            int of = part;
                            for (int p = 0; of < 0; p++) if (partsAt[n] >> p & 1) of = p;
                            n = slotOf(n, of);
                        }
                        float d = pointTriDist(nodePos(i, j, k), t);
                        if (d > tol) continue;
                        auto [it, fresh] = close.try_emplace(n, d, ti);
                        if (!fresh && d < it->second.first) it->second = {d, ti};
                    }
        }
        Vector3 ap, ad;
        float ar = 0;
        bool round = (sup.slide || sup.lean) && faceAxis(places, sup.tris, ap, ad, ar) && ar > 0;
        // Only the outermost layer of corners: where one lies further out and at least as near, the one behind it is free
        auto behind = [&](size_t slot, float d, Vector3 out, int part) {
            const size_t n = latOf(slot);
            const int i = (int)(n % NX), j = (int)((n / NX) % NY), k = (int)(n / ((size_t)NX * NY));
            const float o[3] = {out.x, out.y, out.z};
            for (int q = 0; q < 3; q++) {
                if (std::fabs(o[q]) < 0.35f) continue;
                const int s = o[q] > 0 ? 1 : -1, a = i + (q == 0) * s, b = j + (q == 1) * s, c = k + (q == 2) * s;
                if (a < 0 || b < 0 || c < 0 || a >= NX || b >= NY || c >= NZ) continue;
                const size_t on = nodeId(a, b, c);
                if (part >= 0 && !(partsAt[on] >> part & 1)) continue;
                auto it = close.find(part >= 0 ? slotOf(on, part) : on);
                if (it != close.end() && it->second.first <= d + h * 1e-3f) return true;
            }
            return false;
        };
        for (const auto& [n, hit] : close) {
            if (behind(n, hit.first, places[hit.second].normal, R.trisPart[hit.second])) continue;
            if (!sup.lean && holdOf[n] < 0) { holdOf[n] = (int)holds.size(); holds.push_back({}); supportOf.push_back((int)si); }
            if (!sup.slide && !sup.lean) {
                Hold& H = holds[holdOf[n]]; H.n = 3; H.d[0] = {1, 0, 0}; H.d[1] = {0, 1, 0}; H.d[2] = {0, 0, 1}; continue; }
            Vector3 d = places[hit.second].normal;
            if (round) {  // straight out from the axis, so the facets of the mesh do not stop it turning
                Vector3 q = Vector3Subtract(slotPos(n), ap);
                q = Vector3Subtract(q, Vector3Scale(ad, Vector3DotProduct(q, ad)));
                if (Vector3Length(q) > 1e-5f) d = Vector3Normalize(q);
            }
            if (sup.lean) rests.push_back({n, d, (int)si});
            else addDir(holds[holdOf[n]], d);
        }
    }

    // --- where parts lean on each other, and which corners the screws hold -----------------------------------
    struct Lean { size_t a, b; int pa, pb; Vector3 n; float gap, area; };  // corners, parts, way out of a
    std::vector<Lean> leans;
    if (touching && many) {
        std::unordered_map<size_t, float> area;  // per corner and pair of parts
        for (size_t c = 0; c < cellElem.size(); c++) {
            if (cellElem[c] < 0) continue;
            const int at[3] = {(int)(c % nx), (int)((c / nx) % ny), (int)(c / ((size_t)nx * ny))}, most[3] = {nx, ny, nz};
            for (int d = 0; d < 3; d++) {
                if (at[d] + 1 >= most[d]) continue;
                const size_t o = cellId(at[0] + (d == 0), at[1] + (d == 1), at[2] + (d == 2));
                if (cellElem[o] < 0 || cellPart[o] == cellPart[c]) continue;
                const size_t pair = (size_t)std::min(cellPart[c], cellPart[o]) * 32 + std::max(cellPart[c], cellPart[o]);
                for (int q = 0; q < 4; q++) {
                    int p[3] = {at[0], at[1], at[2]};
                    p[d]++;
                    p[(d + 1) % 3] += q & 1;
                    p[(d + 2) % 3] += q >> 1;
                    area[nodeId(p[0], p[1], p[2]) * 1024 + pair] += h * h / 4;
                }
            }
        }
        const float join = std::max(1e-3f, s.join);
        for (const Meeting& m : meetings)
            for (size_t o = 0; o < m.part.size(); o++)
                for (size_t u = o + 1; u < m.part.size(); u++) {
                    const float gap = m.gap[o * m.part.size() + u];
                    if (m.slot[o] == m.slot[u] || s.meets(m.part[o], m.part[u]) == Meet::Glued || gap > std::max(join, h)) continue;
                    if (Vector3DotProduct(m.normal[o], m.normal[u]) > -0.3f) continue;  // only past each other's edge
                    const auto it = area.find(m.n * 1024 + (size_t)m.part[o] * 32 + m.part[u]);
                    leans.push_back({m.slot[o], m.slot[u], m.part[o], m.part[u], Vector3Normalize(Vector3Subtract(m.normal[o], m.normal[u])), gap <= join ? 0 : gap,
                                     std::max(it == area.end() ? 0.0f : it->second, h * h / 16)});
                }
    }
    using Spread = std::vector<std::pair<size_t, float>>;  // corners, and how much each of them takes: 1 in all
    struct Grab { Spread head, thread, near, far; float deep = 0; };
    std::vector<Grab> grabs;
    for (const Screw& q : s.screws) {
        // corners of one part around the screw, `from` to `to` along it, at least four of them
        auto around = [&](int part, float from, float to, float reach, float& deep) {
            Spread out;
            deep = 0;
            const float far = reach + 3 * h;
            const Vector3 p0 = Vector3Add(q.head, Vector3Scale(q.dir, from)), p1 = Vector3Add(q.head, Vector3Scale(q.dir, to));
            const Vector3 a = Vector3SubtractValue(Vector3Min(p0, p1), far), b = Vector3AddValue(Vector3Max(p0, p1), far);
            struct Near { size_t n; float r, t; Vector3 off; };
            std::vector<Near> all;
            for (int k = std::max(0, (int)((a.z - org.z) / h)); k <= std::min(nz, (int)((b.z - org.z) / h) + 1); k++)
                for (int j = std::max(0, (int)((a.y - org.y) / h)); j <= std::min(ny, (int)((b.y - org.y) / h) + 1); j++)
                    for (int i = std::max(0, (int)((a.x - org.x) / h)); i <= std::min(nx, (int)((b.x - org.x) / h) + 1); i++) {
                        const size_t n = nodeId(i, j, k);
                        if (!(partsAt[n] >> part & 1)) continue;
                        const Vector3 v = Vector3Subtract(nodePos(i, j, k), q.head);
                        const float t = Vector3DotProduct(v, q.dir);
                        if (t < from - 1e-3f || t > to + 1e-3f) continue;
                        const Vector3 off = Vector3Subtract(v, Vector3Scale(q.dir, t));
                        if (const float r = Vector3Length(off); r <= far) all.push_back({slotOf(n, part), r, t, off});
                    }
            std::sort(all.begin(), all.end(), [](const Near& x, const Near& y) { return x.r != y.r ? x.r < y.r : x.n < y.n; });
            size_t count = 0;
            while (count < all.size() && (all[count].r <= reach || count < 4 || all[count].r < all[count - 1].r + h * 1e-3f)) count++;
            all.resize(count);
            if (all.empty()) return out;
            // the shares: even, but so that their middle is on the screw and tilting the part doesn't stretch it
            const Vector3 u = Vector3Normalize(Vector3Perpendicular(q.dir)), w = Vector3CrossProduct(q.dir, u);
            double mx = 0, my = 0, xx = 0, xy = 0, yy = 0;
            for (const Near& e : all) { mx += Vector3DotProduct(e.off, u) / count; my += Vector3DotProduct(e.off, w) / count; }
            for (const Near& e : all) { const double x = Vector3DotProduct(e.off, u) - mx, y = Vector3DotProduct(e.off, w) - my; xx += x * x; xy += x * y; yy += y * y; }
            const double det = xx * yy - xy * xy;
            const double ka = det > 1e-6 * (xx + yy) * (xx + yy) ? (-mx * yy + my * xy) / det : 0, kb = det > 1e-6 * (xx + yy) * (xx + yy) ? (-my * xx + mx * xy) / det : 0;
            for (const Near& e : all) {
                deep = std::max(deep, e.t - from);
                out.push_back({e.n, (float)(1.0 / count + ka * (Vector3DotProduct(e.off, u) - mx) + kb * (Vector3DotProduct(e.off, w) - my))});
            }
            return out;
        };
        Grab g;
        float skip;
        g.head = around(q.part, -0.6f * h, 0.6f * h, q.radius * 1.75f, skip);
        g.near = around(q.part, q.length - 0.6f * h, q.length + 0.6f * h, q.radius + 0.9f * h, skip);
        if (q.into >= 0) {
            g.thread = around(q.into, q.length - 0.1f * h, q.length + 6 * q.radius, q.radius + 0.75f * h, g.deep);
            g.far = around(q.into, q.length - 0.6f * h, q.length + 0.6f * h, q.radius + 0.9f * h, skip);
        }
        if (g.head.empty() || g.near.empty() || (q.into >= 0 && (g.thread.empty() || g.far.empty()))) { R.error = q.name + " is too small for the cubes: try Fine"; return R; }
        grabs.push_back(std::move(g));
    }

    std::vector<std::pair<size_t, int>> loose;  // corners that get a very soft spring, and their part
    // --- keep only the material joined to the held faces (loose bits would float away) ------------
    // Each lump of joined cubes must be held so well that it can neither slide nor turn.
    {
        auto cornersOf = [&](const std::vector<size_t>& lump, auto&& wanted) {
            std::vector<size_t> out;
            for (size_t c : lump) {
                int i = (int)(c % nx), j = (int)((c / nx) % ny), k = (int)(c / ((size_t)nx * ny));
                for (int a = 0; a < 8; a++) {
                    size_t n = slotOf(nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1)), cellPart[c]);
                    if (wanted(n)) out.push_back(n);
                }
            }
            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
            return out;
        };
        // how well is it held? Every held direction c at x stops one mix of sliding and turning: (c, x × c)
        auto isFirm = [&](const std::vector<size_t>& held, auto&& holdAt) {
            if (held.empty()) return false;
            Vector3 mean = {0, 0, 0};
            for (size_t n : held) mean = Vector3Add(mean, Vector3Scale(slotPos(n), 1.0f / held.size()));
            double spread = 0;
            for (size_t n : held) spread += Vector3DistanceSqr(slotPos(n), mean) / held.size();
            float inv = spread > 0 ? (float)(1 / std::sqrt(spread)) : 0;
            double G[6][6] = {}, w[6], V[6][6];
            for (size_t n : held) {
                Vector3 x = Vector3Scale(Vector3Subtract(slotPos(n), mean), inv);
                const Hold H = holdAt(n);
                for (int q = 0; q < H.n; q++) {
                    Vector3 m = Vector3CrossProduct(x, H.d[q]);
                    const double r[6] = {H.d[q].x, H.d[q].y, H.d[q].z, m.x, m.y, m.z};
                    for (int a = 0; a < 6; a++)
                        for (int b = 0; b < 6; b++) G[a][b] += r[a] * r[b] / held.size();
                }
            }
            eigenSym<6>(G, w, V);
            return w[0] > 1e-5;
        };
        // lumps of cubes that share a corner. samePart: only within one part
        auto lumps = [&](bool samePart, auto&& each) {
            std::vector<char> seen(cellElem.size(), 0);
            std::vector<size_t> stack, lump;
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
                                if (cellPart[c] != cellPart[d]) {
                                    if (samePart) continue;
                                    bool joined = false;  // at any of the corners they share?
                                    for (int q = 0; q < 8 && !joined; q++) {
                                        const int x = (q & 1), y = ((q >> 1) & 1), z = ((q >> 2) & 1);
                                        if ((di && x != (di > 0)) || (dj && y != (dj > 0)) || (dk && z != (dk > 0))) continue;
                                        const size_t n = nodeId(i + x, j + y, k + z);
                                        joined = slotOf(n, cellPart[c]) == slotOf(n, cellPart[d]);
                                    }
                                    if (!joined) continue;
                                }
                                seen[d] = 1;
                                stack.push_back(d);
                            }
                }
                each(lump);
            }
        };
        if (many) {
            std::vector<size_t> cells(np, 0);
            for (size_t c = 0; c < cellElem.size(); c++) if (cellElem[c] >= 0) cells[cellPart[c]]++;
            for (int p = 0; p < np; p++)
                if (!cells[p]) { R.error = parts[p].name + " is too thin for the cubes: try Fine, or leave it out"; return R; }
            // a piece that hangs on a corner or an edge of its neighbour could swing freely
            std::vector<unsigned> joinedAt(slots, 0);
            for (const Meeting& m : meetings) for (size_t o = 0; o < m.part.size(); o++) joinedAt[m.slot[o]] |= 1u << m.part[o];
            std::string swings;
            lumps(true, [&](const std::vector<size_t>& lump) {
                auto joined = [&](size_t n) { return (joinedAt[n] & (joinedAt[n] - 1)) != 0; };
                const std::vector<size_t> held = cornersOf(lump, [&](size_t n) { return holdOf[n] >= 0 || joined(n); });
                if (touching || held.empty() || isFirm(held, [&](size_t n) { return joined(n) ? Hold{3, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}} : holds[holdOf[n]]; })) return;
                const int p = cellPart[lump[0]];
                if (lump.size() * 20 < cells[p]) { for (size_t c : lump) cellElem[c] = -1; return; }  // a crumb from the filling
                if (swings.empty()) swings = parts[p].name;
            });
            if (!swings.empty()) { R.error = swings + " can swing: it touches the rest at too small a place"; return R; }
        }
        std::vector<char> keep(cellElem.size(), 0);
        size_t biggest = 0;
        bool biggestLoose = false, any = false;
        if (touching) {  // everything that leans on, or is screwed to, something that is held
            std::vector<std::vector<size_t>> all;
            std::vector<int> lumpAt(slots, -1);
            std::vector<char> firm;
            lumps(false, [&](const std::vector<size_t>& lump) {
                for (size_t n : cornersOf(lump, [](size_t) { return true; })) lumpAt[n] = (int)all.size();
                const std::vector<size_t> held = cornersOf(lump, [&](size_t n) { return holdOf[n] >= 0; });
                firm.push_back(isFirm(held, [&](size_t n) { return holds[holdOf[n]]; }));
                all.push_back(lump);
            });
            std::vector<int> same(all.size() + 1);  // the last one is the ground
            const int ground = (int)all.size();
            for (size_t i = 0; i < same.size(); i++) same[i] = (int)i;
            auto root = [&](int i) { while (same[i] != i) i = same[i]; return i; };
            for (size_t n = 0; n < slots; n++) if (holdOf[n] >= 0 && lumpAt[n] >= 0) same[root(lumpAt[n])] = root(ground);
            for (const Rest& q : rests) same[root(lumpAt[q.slot])] = root(ground);
            for (const Lean& q : leans) same[root(lumpAt[q.a])] = root(lumpAt[q.b]);
            for (size_t i = 0; i < grabs.size(); i++) {
                auto tie = [&](const Spread& from, int to) { for (const auto& e : from) same[root(lumpAt[e.first])] = root(to); };
                const int to = grabs[i].thread.empty() ? ground : lumpAt[grabs[i].thread[0].first];
                tie(grabs[i].head, to);
                tie(grabs[i].thread, to);
            }
            for (size_t i = 0; i < all.size(); i++) {
                if (root((int)i) != root(ground)) continue;
                any = true;
                for (size_t c : all[i]) keep[c] = 1;
                if (firm[i]) continue;
                const std::vector<size_t> at = cornersOf(all[i], [](size_t) { return true; });
                for (int q = 0; q < 8; q++) {  // the corner that sticks out most in each of eight ways
                    const Vector3 way = {(q & 1) ? 1.0f : -1.0f, (q & 2) ? 1.0f : -1.0f, (q & 4) ? 1.0f : -1.0f};
                    size_t best = at[0];
                    for (size_t n : at) if (Vector3DotProduct(slotPos(n), way) > Vector3DotProduct(slotPos(best), way)) best = n;
                    loose.push_back({best, cellPart[all[i][0]]});
                }
            }
        } else if (s.free) {
            std::vector<size_t> most;
            lumps(false, [&](const std::vector<size_t>& lump) { if (lump.size() > most.size()) most = lump; });
            any = !most.empty();
            for (size_t c : most) keep[c] = 1;
        } else lumps(false, [&](const std::vector<size_t>& lump) {
            const std::vector<size_t> held = cornersOf(lump, [&](size_t n) { return holdOf[n] >= 0; });
            const bool firm = isFirm(held, [&](size_t n) { return holds[holdOf[n]]; });
            if (lump.size() > biggest) { biggest = lump.size(); biggestLoose = !held.empty() && !firm; }
            if (firm) { any = true; for (size_t c : lump) keep[c] = 1; }
        });
        if (biggestLoose) { R.error = "It can still slide or turn: hold another face"; return R; }
        if (!any) { R.error = "The held faces are too small for the grid: try Fine"; return R; }
        int count = 0;
        for (size_t c = 0; c < cellElem.size(); c++) {
            cellElem[c] = keep[c] ? count++ : -1;
            if (!keep[c]) continue;
            R.parts[cellPart[c]].elements++;
            R.elemPart.push_back(cellPart[c]);
        }
        R.elements = count;
        for (const Meeting& m : meetings)  // how far off are the ones that hang loose?
            for (size_t o = 0; o < m.part.size(); o++)
                for (size_t u = 0; u < m.part.size(); u++) {
                    PartAnswer& P = R.parts[m.part[o]];
                    const float g = m.gap[o * m.part.size() + u];
                    if (o != u && !P.elements && R.parts[m.part[u]].elements && g < 1e29f && (P.gap < 0 || g < P.gap)) P.gap = g;
                }
    }

    // --- compact node numbering, element corner lists -----------------------------------------------
    std::vector<int> nodeIdx(slots, -1);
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
                    size_t n = slotOf(nodeId(i + (a & 1), j + ((a >> 1) & 1), k + ((a >> 2) & 1)), cellPart[cellId(i, j, k)]);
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
        R.nodeAt[nodeIdx[n]] = slotPos(n);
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
    // Each part has corners of its own for the stress: the first part at a corner uses the corner itself,
    // the others get one at the end
    R.elemNode = elemNodes;
    R.cornerNode.resize(nn);
    for (int n = 0; n < nn; n++) R.cornerNode[n] = n;
    R.cornerPart.assign(nn, 255);
    std::unordered_map<size_t, int> ownCorner;  // corner x 32 + part
    for (int e = 0; e < R.elements; e++)
        for (int a = 0; a < 8; a++) {
            int& c = R.elemNode[(size_t)e * 8 + a];
            const unsigned char p = R.elemPart[e];
            if (R.cornerPart[c] == 255) R.cornerPart[c] = p;
            if (R.cornerPart[c] == p) continue;
            auto [it, fresh] = ownCorner.try_emplace((size_t)c * 32 + p, (int)R.cornerNode.size());
            if (fresh) { R.cornerNode.push_back(c); R.cornerPart.push_back(p); R.nodeAt.push_back(R.nodeAt[c]); }
            c = it->second;
        }
    const int nc = (int)R.cornerNode.size();
    R.nodeHeld.resize(nc);
    for (int c = nn; c < nc; c++) R.nodeHeld[c] = R.nodeHeld[R.cornerNode[c]];
    auto cornerOf = [&](size_t lat, int part) {  // -1 = that part is not here
        if (!(partsAt[lat] >> part & 1)) return -1;
        const int n = nodeIdx[slotOf(lat, part)];
        if (n < 0 || R.cornerPart[n] == part) return n;
        const auto it = ownCorner.find((size_t)n * 32 + part);
        return it == ownCorner.end() ? -1 : it->second;
    };
    // the joints: every corner that two parts share
    if (many) {
        std::map<std::pair<int, int>, int> which;
        auto jointOf = [&](int a, int b) -> Joint& {
            auto [it, fresh] = which.try_emplace({a, b}, (int)R.joints.size());
            if (fresh) { R.joints.emplace_back(); R.joints.back().a = a; R.joints.back().b = b; }
            return R.joints[it->second];
        };
        for (const Meeting& m : meetings)
            for (size_t o = 0; o < m.part.size(); o++)
                for (size_t u = o + 1; u < m.part.size(); u++) {
                    if (m.slot[o] != m.slot[u]) continue;
                    const int a = cornerOf(m.n, m.part[o]), b = cornerOf(m.n, m.part[u]);
                    if (a < 0 || b < 0) continue;
                    jointOf(m.part[o], m.part[u]).bits.push_back({a, b, m.normal[o]});
                }
        // its size: the sides where two cubes meet, seen square to the surface
        for (size_t c = 0; c < cellElem.size(); c++) {
            if (cellElem[c] < 0) continue;
            const int at[3] = {(int)(c % nx), (int)((c / nx) % ny), (int)(c / ((size_t)nx * ny))}, most[3] = {nx, ny, nz};
            for (int d = 0; d < 3; d++) {
                if (at[d] + 1 >= most[d]) continue;
                const size_t o = cellId(at[0] + (d == 0), at[1] + (d == 1), at[2] + (d == 2));
                if (cellElem[o] < 0 || cellPart[o] == cellPart[c]) continue;
                const int a = std::min(cellPart[c], cellPart[o]), b = std::max(cellPart[c], cellPart[o]);
                Vector3 mean = {0, 0, 0}, middle = {0, 0, 0};
                int shared = 0;
                for (int q = 0; q < 4; q++) {
                    int p[3] = {at[0], at[1], at[2]};
                    p[d]++;
                    p[(d + 1) % 3] += q & 1;
                    p[(d + 2) % 3] += q >> 1;
                    const Meeting& m = meetings[meetingAt.find(nodeId(p[0], p[1], p[2]))->second];
                    const size_t ia = std::lower_bound(m.part.begin(), m.part.end(), a) - m.part.begin(), ib = std::lower_bound(m.part.begin(), m.part.end(), b) - m.part.begin();
                    shared += m.slot[ia] == m.slot[ib];
                    mean = Vector3Add(mean, m.normal[ia]);
                    middle = Vector3Add(middle, Vector3Scale(nodePos(p[0], p[1], p[2]), 0.25f));
                }
                if (!shared) continue;
                mean = Vector3Normalize(mean);
                const float part = h * h * shared / 4 * std::fabs(d == 0 ? mean.x : d == 1 ? mean.y : mean.z);
                Joint& J = jointOf(a, b);
                J.at = Vector3Add(J.at, Vector3Scale(middle, part));
                J.area += part;
            }
        }
        for (Joint& J : R.joints) if (J.area > 0) J.at = Vector3Scale(J.at, 1 / J.area);
    }
    auto locate = [&](Vector3 p, Vector3& in, int part) { return elementAt(R, p, in, part); };

    // --- the infill: how much of each cube is wall, by how deep under the surface it sits ---------------
    // Inside the walls an open pattern is left, and that is softer than its share of plastic says: a
    // lattice loses about the power 1.5. Its bars see the stress of solid plastic stretched just as much.
    std::vector<float> stiff(R.elements, 1.0f), plastic(R.elements, 1.0f);
    auto fillOf = [&](int e) { return std::clamp(parts[R.elemPart[e]].infill, 0.0f, 1.0f); };
    bool hollow = false;
    for (const Part& p : parts) hollow |= p.infill < 0.999f;
    if (hollow) {
        const int reach = std::min(40, (int)std::ceil(s.walls / h) + 1);
        std::vector<int> depth(R.elements, 0);  // squared, in cells, to the nearest air or other part
        for (int e = 0; e < R.elements; e++) {
            if (fillOf(e) >= 0.999f) continue;
            int c = elemCell[e], i = c % nx, j = (c / nx) % ny, k = c / (nx * ny), best = (reach + 1) * (reach + 1);
            for (int q = 1; q * q < best; q++)  // shells round the cell, from the inside out
                for (int dk = -q; dk <= q; dk++)
                    for (int dj = -q; dj <= q; dj++)
                        for (int di = -q; di <= q; di += (std::abs(dk) == q || std::abs(dj) == q) ? 1 : 2 * q) {
                            int d2 = di * di + dj * dj + dk * dk;
                            if (d2 >= best) continue;
                            int a = i + di, b = j + dj, g = k + dk;
                            if (a < 0 || b < 0 || g < 0 || a >= nx || b >= ny || g >= nz || cellElem[cellId(a, b, g)] < 0 || cellPart[cellId(a, b, g)] != R.elemPart[e]) best = d2;
                        }
            depth[e] = best;
        }
        for (int e = 0; e < R.elements; e++) {
            const float fill = fillOf(e), core = std::max(0.005f, std::pow(fill, 1.5f));
            if (fill >= 0.999f) continue;
            float under = (std::sqrt((float)depth[e]) - 1) * h;  // from the surface to the cube's near side
            float wall = std::clamp((s.walls - under) / h, 0.0f, 1.0f);
            stiff[e] = wall + (1 - wall) * core;
            plastic[e] = wall + (1 - wall) * fill;
        }
    }
    R.fill.resize(R.elements);
    std::vector<double> filled(np, 0.0), inside(np, 0.0);
    for (int e = 0; e < R.elements; e++) {
        const float in = R.fill[e] = cellFill[elemCell[e]];
        stiff[e] *= in;
        plastic[e] *= in;
        filled[R.elemPart[e]] += plastic[e];
        inside[R.elemPart[e]] += in;
    }
    R.volume = 0;
    for (int p = 0; p < np; p++) {
        if (!R.parts[p].elements) continue;
        R.parts[p].mass = (float)(partVol[p] * 1e-3 * parts[p].material.density * filled[p] / inside[p]);
        R.mass += R.parts[p].mass;
        R.volume += (float)partVol[p];
    }
    // Corners at the surface that stick out of the real one
    {
        std::vector<char> outer(nc, 0);
        {
            std::vector<unsigned char> cubes(nc, 0);
            for (int n : R.elemNode) cubes[n]++;
            for (int n = 0; n < nc; n++) outer[n] = cubes[n] < 8;
        }
        std::unordered_map<size_t, int> cornerAt;  // place x 32 + part
        for (int e = 0; e < R.elements; e++)
            for (int a = 0; a < 8; a++) {
                const int c = elemCell[e], n = R.elemNode[(size_t)e * 8 + a];
                if (outer[n]) cornerAt[nodeId(c % nx + (a & 1), c / nx % ny + (a >> 1 & 1), c / (nx * ny) + (a >> 2)) * 32 + R.elemPart[e]] = n;
            }
        struct Close { float d = 1e30f, up = 0; Vector3 on{0, 0, 0}, n{0, 0, 0}; };
        std::vector<Close> close(nc);
        for (int part = 0; part < np; part++)
            for (size_t ti = part ? partEnd[part - 1] : 0; ti < partEnd[part]; ti++) {
                const Triangle3& t = s.tris[ti];
                const Vector3 a = Vector3Min(t.a, Vector3Min(t.b, t.c)), b = Vector3Max(t.a, Vector3Max(t.b, t.c));
                for (int k = std::max(0, (int)std::ceil((a.z - org.z) / h - 1.8f)); k <= std::min(nz, (int)std::floor((b.z - org.z) / h + 1.8f)); k++)
                    for (int j = std::max(0, (int)std::ceil((a.y - org.y) / h - 1.8f)); j <= std::min(ny, (int)std::floor((b.y - org.y) / h + 1.8f)); j++)
                        for (int i = std::max(0, (int)std::ceil((a.x - org.x) / h - 1.8f)); i <= std::min(nx, (int)std::floor((b.x - org.x) / h + 1.8f)); i++) {
                            const auto it = cornerAt.find(nodeId(i, j, k) * 32 + part);
                            if (it == cornerAt.end()) continue;
                            Close& q = close[it->second];
                            const Vector3 p = nodePos(i, j, k), on = closestOnTri(p, t);
                            const float d = Vector3Distance(p, on), up = Vector3DotProduct(Vector3Subtract(p, on), t.normal);
                            // on an edge two triangles are as close: the one that is seen the straightest knows in from out
                            if (d < q.d - h * 1e-4f || (d < q.d + h * 1e-4f && std::fabs(up) > std::fabs(q.up))) q = {std::min(d, q.d), up, on, t.normal};
                        }
            }
        for (int n = 0; n < nc; n++) {
            const Close& q = close[n];
            if (!outer[n] || q.d > 1e29f || q.up <= 0 || q.d < h * 0.02f) continue;
            Result::Pull p;
            Vector3 in;
            const int e = locate(q.on, in, R.cornerPart[n]);
            if (e < 0) continue;
            p.corner = n;
            for (int a = 0; a < 8; a++) { p.from[a] = R.elemNode[(size_t)e * 8 + a]; p.w[a] = brickWeight(a, in); }
            R.pulls.push_back(p);
        }
    }
    // The force on every corner from load l at size 1. False (with R.error set) if it cannot work.
    auto cornerWeight = [](int a, Vector3 in) { return brickWeight(a, in); };
    std::vector<double> given(N);  // the forces before the supports take their part
    std::vector<double> pushed(many ? (size_t)nc * 3 : 0);  // ... and on which part's corner they work
    auto loadForces = [&](size_t l, std::vector<double>& f) {
        const Load& L = s.loads[l];
        std::fill(f.begin(), f.end(), 0.0);
        std::fill(pushed.begin(), pushed.end(), 0.0);
        auto push = [&](int e, Vector3 in, Vector3 v) {
            for (int a = 0; a < 8; a++) {
                double w = cornerWeight(a, in);
                double* q = &f[(size_t)elemNodes[(size_t)e * 8 + a] * 3];
                q[0] += w * v.x; q[1] += w * v.y; q[2] += w * v.z;
                if (!many) continue;
                q = &pushed[(size_t)R.elemNode[(size_t)e * 8 + a] * 3];
                q[0] += w * v.x; q[1] += w * v.y; q[2] += w * v.z;
            }
        };
        if (L.kind == LoadKind::Weight) {
            // each part's true weight (N), shared evenly by its cubes
            for (int e = 0; e < R.elements; e++) {
                const int p = R.elemPart[e];
                const float each = (float)(partVol[p] * 1e-6 * parts[p].material.density * 9.81 / inside[p]);
                push(e, {0.5f, 0.5f, 0.5f}, Vector3Scale(L.dir, each * plastic[e]));
            }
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
                    b.elem = locate(Vector3Subtract(b.at, Vector3Scale(b.n, h * 0.25f)), b.in, R.trisPart[ti]);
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
            double onHeld = 0;  // area over corners that are held: a push there never reaches the part
            for (const Bit& b : bits) {
                int near = 0;
                for (int a = 1; a < 8; a++) if (cornerWeight(a, b.in) > cornerWeight(near, b.in)) near = a;
                if (R.nodeHeld[elemNodes[(size_t)b.elem * 8 + near]]) onHeld += b.area;
            }
            if (onHeld > landed * 0.98) { R.error = loadName(l) + " only pushes where the part is held"; return false; }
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

    R.density = parts[0].material.density;
    R.plastic = plastic;
    auto grid = std::make_shared<Grid>();
    grid->nx = nx; grid->ny = ny; grid->nz = nz;
    grid->h = h; grid->E = parts[0].material.E; grid->nu = parts[0].material.nu;
    if (many) {
        for (const Part& p : parts) grid->mix.push_back({p.material.E, p.material.nu});
        grid->elemMix = R.elemPart;
    }
    grid->nodes = nn;
    grid->elemCell = elemCell;
    grid->elemNode = elemNodes;
    grid->nodeLat.resize(nn);
    for (size_t n = 0; n < nodeIdx.size(); n++) if (nodeIdx[n] >= 0) grid->nodeLat[nodeIdx[n]] = (int)latOf(n);
    for (const auto& [n, H] : held) {
        GridHold g;
        g.node = n;
        g.n = H.n;
        for (int i = 0; i < H.n; i++) g.d[i] = H.d[i];
        grid->holds.push_back(g);
    }
    grid->stiff = stiff;
    R.grid = grid;
    R.yield = parts[0].material.yield;

    // --- solve K u = f for each load at size 1 (Grid.h) ------------------------------------------
    GridSolver solver(*grid);
    std::vector<double> u(N), r(N), Ap(N);
    if (touching) {
        // The loads together, at the sizes they have
        std::vector<std::vector<double>> each, eachOn;
        for (size_t l = 0; l < nl; l++) {
            if (!loadForces(l, r)) return R;
            each.push_back(given);
            eachOn.push_back(pushed);
        }
        std::vector<Touch> touches;
        std::vector<float> size;  // mm2 of each
        auto dropped = [&](size_t slot) { return nodeIdx[slot] < 0; };
        std::vector<Lean> used;
        for (const Lean& q : leans) {
            if (dropped(q.a) || dropped(q.b)) continue;
            const double E = std::min(parts[q.pa].material.E, parts[q.pb].material.E);
            touches.push_back({nodeIdx[q.a], nodeIdx[q.b], q.n, q.gap, 10 * E * q.area / h, s.meets(q.pa, q.pb) == Meet::Leans ? s.grip : 0.0});
            size.push_back(q.area);
            used.push_back(q);
        }
        std::vector<Rest> restsUsed;
        for (const Rest& q : rests) {
            if (dropped(q.slot)) continue;
            // as much of the face as the cubes behind it show: a quarter each
            const size_t n = latOf(q.slot);
            const int at[3] = {(int)(n % NX), (int)((n / NX) % NY), (int)(n / ((size_t)NX * NY))};
            int cubes = 0;
            for (int a = 0; a < 8; a++) {
                const int x = at[0] - (a & 1), y = at[1] - ((a >> 1) & 1), z = at[2] - ((a >> 2) & 1);
                cubes += x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz && cellElem[cellId(x, y, z)] >= 0;
            }
            const float area = h * h * std::min(cubes, 4) / 4;
            touches.push_back({nodeIdx[q.slot], -1, q.n, 0, 10 * parts[0].material.E * area / h, s.supports[q.support].grip});
            size.push_back(area);
            restsUsed.push_back(q);
        }
        std::vector<Bolt> bolts;
        std::vector<int> grabbed;
        for (size_t i = 0; i < grabs.size(); i++) {
            const Screw& q = s.screws[i];
            Bolt b;
            auto put = [&](std::vector<Tie::End>& to, const Spread& from, Vector3 way) {
                for (const auto& [slot, share] : from) if (!dropped(slot)) { to.push_back({nodeIdx[slot], Vector3Scale(way, share)}); grabbed.push_back(nodeIdx[slot]); }
            };
            const Vector3 across = Vector3Normalize(Vector3Perpendicular(q.dir)), ways[2] = {across, Vector3CrossProduct(q.dir, across)};
            put(b.along, grabs[i].head, Vector3Negate(q.dir));
            put(b.along, grabs[i].thread, q.dir);
            for (int d = 0; d < 2; d++) {
                put(b.side[d], grabs[i].near, Vector3Negate(ways[d]));
                put(b.side[d], grabs[i].far, ways[d]);
            }
            const double steel = 0.75 * PI * q.radius * q.radius;  // mm2, inside the thread
            b.k = 210000 * steel / (q.length + 2 * q.radius);
            b.kSide = std::min(b.k, 20.0 * parts[q.part].material.E * q.radius);
            b.tight = q.tight;
            b.bothWays = q.bothWays;
            bolts.push_back(b);
        }
        std::vector<Soft> soft;
        float E = parts[0].material.E;
        for (const Part& p : parts) E = std::min(E, p.material.E);
        for (const auto& [slot, part] : loose) if (!dropped(slot)) soft.push_back({nodeIdx[slot], part});

        std::vector<std::vector<float>> sizes = s.cases;  // the ones that are only tried, and then the one that is shown
        sizes.emplace_back();
        for (const Load& L : s.loads) sizes.back().push_back(L.amount);
        std::vector<double> f(N);
        R.whole = true;
        for (size_t c = 0; c < sizes.size(); c++) {
            const bool shown = c + 1 == sizes.size();
            std::fill(f.begin(), f.end(), 0.0);
            std::fill(pushed.begin(), pushed.end(), 0.0);
            for (size_t l = 0; l < nl && l < sizes[c].size(); l++) {
                for (size_t q = 0; q < N; q++) f[q] += sizes[c][l] * each[l][q];
                for (size_t q = 0; q < pushed.size(); q++) pushed[q] += sizes[c][l] * eachOn[l][q];
            }
            const Settled a = settle(solver, touches, bolts, soft, 3e-6 * E * h, f, R.iterations, cancel, [&](float v) { setP(0.05f + 0.93f * ((float)c + v) / sizes.size()); });
            if (stop()) { R.error = "Stopped"; return R; }
            // did it take one of the soft springs to keep a part in place?
            double all = 0;
            for (size_t q = 0; q < N; q += 3) all += std::sqrt(f[q] * f[q] + f[q + 1] * f[q + 1] + f[q + 2] * f[q + 2]);
            for (const Bolt& b : bolts) all += 0.1 * b.tight;
            std::vector<double> hung(np, 0.0);
            for (size_t q = 0; q < a.soft.size(); q++) hung[soft[q].owner] += Vector3Length(a.soft[q]);
            const int worst = (int)(std::max_element(hung.begin(), hung.end()) - hung.begin());
            std::string wrong;
            if (!a.ok) wrong = "Could not work out what presses where: hold the parts better, or try Fine";
            else if (hung[worst] > 0.02 * all) wrong = (many ? parts[worst].name : std::string("It")) + " can slide, turn or tip away: nothing holds it there";
            if (!shown && !wrong.empty()) { R.tried.push_back({}); R.tried.back().safety = 0; R.tried.back().error = wrong; continue; }
            if (!wrong.empty()) { R.error = wrong; return R; }
            Result::Unit unit;
            fillUnit(R, solver, a.u, pushed, {}, unit);
            if (!shown) {
                R.units.assign(1, std::move(unit));
                R.ok = true;
                R.tried.push_back(tryAmounts(R, {1}));
                R.ok = false;
                continue;
            }
            // what the supports push back with: whatever is missing at the held corners, and what leans
            unit.react.assign(s.supports.size(), {0, 0, 0});
            solver.setTies({});
            solver.apply(a.u, Ap, true);
            for (size_t q = 0; q < held.size(); q++) {
                const size_t n = (size_t)held[q].first * 3;
                Vector3& v = unit.react[heldBy[q]];
                v = Vector3Add(v, {(float)(Ap[n] - f[n] - a.outer[n]), (float)(Ap[n + 1] - f[n + 1] - a.outer[n + 1]), (float)(Ap[n + 2] - f[n + 2] - a.outer[n + 2])});
            }
            std::vector<float> spread(s.supports.size(), 0.0f), up(s.supports.size(), 0.0f);
            for (size_t q = 0; q < restsUsed.size(); q++) {
                const size_t t = used.size() + q;
                const int by = restsUsed[q].support;
                unit.react[by] = Vector3Add(unit.react[by], a.force[t]);
                spread[by] += size[t];
                if (a.push[t] <= 0) up[by] += size[t];
            }
            for (size_t q = 0; q < spread.size(); q++) R.lifted.push_back(spread[q] > 0 ? up[q] / spread[q] : 0);
            for (size_t q = 0; q < bolts.size(); q++) {
                ScrewAnswer w;
                w.pull = (float)a.pull[q];
                w.side = a.side[q];
                const int into = s.screws[q].into;
                if (into >= 0 && parts[into].material.layer > 0)
                    w.takes = 0.5f * PI * 2 * s.screws[q].radius * std::min(grabs[q].deep, 6 * s.screws[q].radius) * parts[into].material.yield / std::sqrt(3.0f);
                R.screws.push_back(w);
                R.screwNames.push_back(s.screws[q].name);
                if (into < 0 && s.screws[q].support >= 0) {
                    Vector3& v = unit.react[s.screws[q].support];
                    v = Vector3Add(v, Vector3Add(w.side, Vector3Scale(s.screws[q].dir, w.pull)));
                }
            }
            std::map<std::pair<int, int>, int> which;
            for (size_t q = 0; q < used.size(); q++) {
                auto [it, fresh] = which.try_emplace({used[q].pa, used[q].pb}, (int)R.joints.size());
                if (fresh) { R.joints.emplace_back(); R.joints.back().a = used[q].pa; R.joints.back().b = used[q].pb; R.joints.back().how = s.meets(used[q].pa, used[q].pb); }
                Joint& J = R.joints[it->second];
                J.area += size[q];
                J.at = Vector3Add(J.at, Vector3Scale(slotPos(used[q].a), size[q]));
                J.force = Vector3Add(J.force, a.force[q]);
                if (a.push[q] > 0) J.worst = std::max(J.worst, (float)a.push[q] / size[q]);
                else J.open += size[q];
            }
            for (Joint& J : R.joints) if (J.how != Meet::Glued) { J.at = Vector3Scale(J.at, 1 / J.area); J.open /= J.area; }
            unit.force.assign(f.begin(), f.end());
            R.units.assign(1, std::move(unit));
        }
        for (int n : grabbed)
            for (int k = 0; k < nc; k++) if (R.cornerNode[k] == n) R.nodeHeld[k] = 1;
    } else for (size_t l = 0; l < nl; l++) {
        if (!loadForces(l, r)) return R;
        std::fill(u.begin(), u.end(), 0.0);
        const bool fine = solver.solve(r, u, 1e-6, R.iterations, cancel, [&](float v) { setP(0.05f + 0.93f * ((float)l + v) / nl); });
        if (stop()) { R.error = "Stopped"; return R; }
        if (!fine) { R.error = "Could not work it out: hold the part better, or try Fine"; return R; }

        // the stresses, averaged over the cubes that share each corner
        Result::Unit unit;
        fillUnit(R, solver, u, pushed, {}, unit);
        // what the supports push back with: whatever is left over at the held corners
        solver.apply(u, Ap, true);
        unit.react.assign(s.supports.size(), {0, 0, 0});
        for (size_t q = 0; q < held.size(); q++) {
            const size_t n = (size_t)held[q].first * 3;
            Vector3& v = unit.react[heldBy[q]];
            v = Vector3Add(v, {(float)(Ap[n] - given[n]), (float)(Ap[n + 1] - given[n + 1]), (float)(Ap[n + 2] - given[n + 2])});
        }
        unit.force.assign(given.begin(), given.end());
        unit.everywhere = s.loads[R.units.size()].kind == LoadKind::Weight;
        R.units.push_back(std::move(unit));
    }

    // --- what combine() needs to know about the grid --------------------------------------------------
    R.nodeNext.assign((size_t)nc * 26, -1);
    std::vector<size_t> latAt(nn);
    for (size_t n = 0; n < slots; n++) if (nodeIdx[n] >= 0) latAt[nodeIdx[n]] = latOf(n);
    for (int c = 0; c < nc; c++) {
        const size_t n = latAt[R.cornerNode[c]];
        const int i = (int)(n % NX), j = (int)((n / NX) % NY), k = (int)(n / ((size_t)NX * NY));
        int slot = 0;
        for (int dk = -1; dk <= 1; dk++)
            for (int dj = -1; dj <= 1; dj++)
                for (int di = -1; di <= 1; di++) {
                    if (!di && !dj && !dk) continue;
                    int a = i + di, b = j + dj, e = k + dk;
                    if (a >= 0 && b >= 0 && e >= 0 && a < NX && b < NY && e < NZ) R.nodeNext[(size_t)c * 26 + slot] = cornerOf(nodeId(a, b, e), R.cornerPart[c]);
                    slot++;
                }
    }
    // Right beside a clamp the stress is as unreal as in it: those corners do not count for the weakest spot either
    {
        const std::vector<char> clamped = R.nodeHeld;
        for (int n = 0; n < nc; n++)
            for (int q = 0; q < 26 && !R.nodeHeld[n]; q++) {
                const int o = R.nodeNext[(size_t)n * 26 + q];
                if (o >= 0 && clamped[o]) R.nodeHeld[n] = 1;
            }
    }
    if (Vector3Length(s.layers) > 0.5f) {
        R.layers = Vector3Normalize(s.layers);
        for (const PartAnswer& P : R.parts) if (R.layerYield <= 0) R.layerYield = P.layerYield;  // > 0: some part is printed
    }
    R.ok = true;
    R.skin = cutSkin(R, s.tris, std::vector<int>(R.trisPart.begin(), R.trisPart.begin() + s.tris.size()));
    std::vector<float> amounts;
    for (const Load& L : s.loads) amounts.push_back(L.amount);
    combine(R, amounts);
    setP(1.0f);
    return R;
}

void showShape(Result& R, const std::vector<float>& shape) {
    if (!R.ok || !R.grid || shape.size() != (size_t)R.grid->nodes * 3) return;
    R.nodeDisp = ownCorners(R, shape, 3);
    R.maxDisp = 0;
    for (size_t q = 0; q < shape.size(); q += 3) R.maxDisp = std::max(R.maxDisp, std::sqrt(shape[q] * shape[q] + shape[q + 1] * shape[q + 1] + shape[q + 2] * shape[q + 2]));
    shade(R, R.skin);
}

void combine(Result& R, const std::vector<float>& sizes) {
    const std::vector<float> amounts = R.whole ? std::vector<float>{1} : sizes;
    if (!R.ok || amounts.size() != R.units.size()) return;
    const size_t nn = R.nodeAt.size();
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
    auto useOf = [&](size_t n) { return R.useAt(n); };
    for (PartAnswer& P : R.parts) { P.maxStress = P.maxLayer = P.maxDisp = 0; P.safety = 999; }
    R.maxDisp = R.maxStress = R.maxLayer = 0;
    int top = -1;
    float anywhere = 0, topUse = 0;
    for (size_t n = 0; n < nn; n++) {
        R.nodeStress[n] = vonMises(&sum[n * 6]);
        PartAnswer& P = R.parts[R.cornerPart[n]];
        if (P.layerYield > 0) R.nodeLayer[n] = layerPull(&sum[n * 6], R.layers);
        const float* d = &R.nodeDisp[n * 3];
        P.maxDisp = std::max(P.maxDisp, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        R.maxDisp = std::max(R.maxDisp, P.maxDisp);
        anywhere = std::max(anywhere, R.nodeStress[n]);
        // the held faces themselves are an idealised, infinitely stiff clamp: skip their corners
        if (R.nodeHeld[n]) continue;
        P.maxStress = std::max(P.maxStress, R.nodeStress[n]);
        P.maxLayer = std::max(P.maxLayer, R.nodeLayer[n]);
        const float use = useOf(n);
        if (use * P.safety > 1) P.safety = 1 / use;
        if (use > topUse) { topUse = use; top = (int)n; }
    }
    for (const PartAnswer& P : R.parts) { R.maxStress = std::max(R.maxStress, P.maxStress); R.maxLayer = std::max(R.maxLayer, P.maxLayer); }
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
            s.part = R.cornerPart[n];
            s.byLayers = R.layerYieldAt(n) > 0 && s.layer / R.layerYieldAt(n) > s.stress / R.yieldAt(n);
            s.safety = 1 / std::max(1e-9f, useOf(n));
            float most = 0;
            for (size_t l = 0; l < R.units.size(); l++) {
                float v = std::fabs(amounts[l]) * vonMises(&R.units[l].stress[(size_t)n * 6]);
                if (v > most && !R.whole) { most = v; s.load = (int)l; }
            }
            R.spots.push_back(s);
        }
        R.maxAt = R.nodeAt[top];
    }
    R.safety = topUse > 0 ? std::min(1 / topUse, 999.0f) : 999;

    // what the joints have to hold
    size_t bit = 0;
    for (Joint& J : R.joints) {
        if (J.how != Meet::Glued) continue;  // worked out with the contact
        J.force = {0, 0, 0};
        J.pull = J.worst = 0;
        for (const Joint::Bit& b : J.bits) {
            Vector3 f = {0, 0, 0};
            for (size_t l = 0; l < R.units.size(); l++)
                if (bit < R.units[l].pass.size()) f = Vector3Add(f, Vector3Scale(R.units[l].pass[bit], amounts[l]));
            bit++;
            J.force = Vector3Add(J.force, f);
            J.pull += std::max(0.0f, Vector3DotProduct(f, b.n));
            if (R.nodeHeld[b.a]) continue;
            float q[6];  // the two sides agree on what goes through, but for the size of the cubes
            for (int i = 0; i < 6; i++) q[i] = (sum[(size_t)b.a * 6 + i] + sum[(size_t)b.b * 6 + i]) / 2;
            J.worst = std::max(J.worst, layerPull(q, b.n));
        }
    }
    shade(R, R.skin);
}

Skin paint(const Result& R, const std::vector<Triangle3>& tris, const std::vector<int>& part) {
    Skin k;
    if (!R.ok) return k;
    k = cutSkin(R, tris, part);
    shade(R, k);
    return k;
}

Sample sampleAt(const Result& R, Vector3 p, Vector3 n, int part) {
    Sample out;
    if (!R.ok) return out;
    Vector3 in;
    int e = elementAt(R, Vector3Subtract(p, Vector3Scale(n, R.h * 0.25f)), in, part);
    if (e < 0) return out;
    float use = 0;
    for (int a = 0; a < 8; a++) {
        const float w = brickWeight(a, in);
        const size_t q = (size_t)R.elemNode[(size_t)e * 8 + a];
        out.stress += w * R.nodeStress[q];
        out.layer += w * R.nodeLayer[q];
        out.disp = Vector3Add(out.disp, Vector3Scale(Vector3{R.nodeDisp[q * 3], R.nodeDisp[q * 3 + 1], R.nodeDisp[q * 3 + 2]}, w));
    }
    const PartAnswer& P = R.parts[R.elemPart[e]];
    use = out.stress / P.yield;
    if (P.layerYield > 0) use = std::max(use, out.layer / P.layerYield);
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

float safetyStacked(const Result& R, Vector3 d, const std::vector<Material>& of) {
    float use = 0;
    const bool counted = Vector3Length(d) > 0.5f;
    for (size_t n = 0; n < R.nodeAt.size(); n++) {
        if (R.nodeHeld[n] || R.cornerPart[n] >= of.size()) continue;
        const Material& m = of[R.cornerPart[n]];
        use = std::max(use, R.nodeStress[n] / m.yield);
        if (counted && m.layer > 0) use = std::max(use, layerPull(&R.tensor[n * 6], d) / (m.yield * m.layer));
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

Tried tryAmounts(const Result& R, const std::vector<float>& amounts) {
    Tried out;
    if (!R.ok || amounts.size() != R.units.size()) return out;
    float most = 0;
    int top = -1;
    for (size_t n = 0; n < R.nodeAt.size(); n++) {
        float q[6] = {}, d[3] = {};
        for (size_t l = 0; l < R.units.size(); l++) {
            if (amounts[l] == 0) continue;
            for (int i = 0; i < 6; i++) q[i] += amounts[l] * R.units[l].stress[n * 6 + i];
            for (int i = 0; i < 3; i++) d[i] += amounts[l] * R.units[l].disp[n * 3 + i];
        }
        out.disp = std::max(out.disp, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        if (R.nodeHeld[n]) continue;
        const PartAnswer& P = R.parts[R.cornerPart[n]];
        const float stress = vonMises(q), byStress = stress / P.yield, byLayer = P.layerYield > 0 ? layerPull(q, R.layers) / P.layerYield : 0;
        out.stress = std::max(out.stress, stress);
        if (std::max(byStress, byLayer) <= most) continue;
        most = std::max(byStress, byLayer);
        top = (int)n;
        out.byLayers = byLayer > byStress;
    }
    if (top < 0) return out;
    out.at = R.nodeAt[top];
    out.part = R.cornerPart[top];
    out.safety = std::min(1 / most, 999.0f);
    float share = 0;
    for (size_t l = 0; l < R.units.size(); l++) {
        const float v = std::fabs(amounts[l]) * vonMises(&R.units[l].stress[(size_t)top * 6]);
        if (v > share && !R.whole) { share = v; out.load = (int)l; }
    }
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
        const PartAnswer& P = R.parts[R.elemPart[e]];
        const float use = std::max(stress / P.yield, P.layerYield > 0 ? layer / P.layerYield : 0.0f);
        size_t k = 0;
        while (k < limits.size() && use * limits[k] <= 1) k++;
        out[k] += 1.0f / R.elements;
    }
    return out;
}

float mostAmount(const Result& R, const std::vector<float>& amounts, int l, float target) {
    if (!R.ok || R.whole || l < 0 || l >= (int)R.units.size() || amounts.size() != R.units.size() || target <= 0) return -1;
    const std::vector<float>& one = R.units[l].stress;
    std::vector<float> rest = R.tensor;
    for (size_t q = 0; q < rest.size(); q++) rest[q] -= amounts[l] * one[q];
    const float way = amounts[l] < 0 ? -1.0f : 1.0f;
    auto holds = [&](float k) {
        float q[6];
        for (size_t n = 0; n < R.nodeAt.size(); n++) {
            if (R.nodeHeld[n]) continue;
            for (int i = 0; i < 6; i++) q[i] = rest[n * 6 + i] + way * k * one[n * 6 + i];
            const PartAnswer& P = R.parts[R.cornerPart[n]];
            if (vonMises(q) * target > P.yield) return false;
            if (P.layerYield > 0 && layerPull(q, R.layers) * target > P.layerYield) return false;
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
