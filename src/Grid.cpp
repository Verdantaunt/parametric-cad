// The equations behind the stress study (see Grid.h).
#include "Grid.h"

#include <functional>
#include <algorithm>
#include <cmath>
#include <random>
#include <thread>
#include <unordered_map>

namespace fea {

namespace {

unsigned threads() {
    static const unsigned n = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    return n;
}

double dot(const Vec& a, const Vec& b) {
    double sum = 0;
    for (size_t i = 0; i < a.size(); i++) sum += a[i] * b[i];
    return sum;
}

// y += K x for one cell; K is symmetric, so its rows serve as columns and the inner loop is plain adding
template <typename T>
inline void cellTimes(const T* K, const double* xe, double* ye) {
    for (int c = 0; c < 24; c++) {
        const T* col = K + c * 24;
        const double v = xe[c];
        for (int r = 0; r < 24; r++) ye[r] += col[r] * v;
    }
}

bool cholesky(int n, Vec& A) {  // lower half, in place
    for (int j = 0; j < n; j++) {
        double* rj = &A[(size_t)j * n];
        double d = rj[j];
        for (int k = 0; k < j; k++) d -= rj[k] * rj[k];
        if (!(d > 0)) return false;
        d = std::sqrt(d);
        rj[j] = d;
        for (int i = j + 1; i < n; i++) {
            double* ri = &A[(size_t)i * n];
            double s = ri[j];
            for (int k = 0; k < j; k++) s -= ri[k] * rj[k];
            ri[j] = s / d;
        }
    }
    return true;
}

bool invert(int n, double* A, double* out) {  // small and symmetric positive
    Vec L(A, A + n * n);
    if (!cholesky(n, L)) return false;
    for (int c = 0; c < n; c++) {
        Vec y(n, 0.0);
        for (int i = 0; i < n; i++) {
            double s = i == c;
            for (int k = 0; k < i; k++) s -= L[i * n + k] * y[k];
            y[i] = s / L[i * n + i];
        }
        for (int i = n - 1; i >= 0; i--) {
            double s = y[i];
            for (int k = i + 1; k < n; k++) s -= L[k * n + i] * y[k];
            y[i] = s / L[i * n + i];
        }
        for (int i = 0; i < n; i++) out[i * n + c] = y[i];
    }
    return true;
}

}  // namespace

void eigenSymmetric(int n, Vec A, Vec& w, Vec& V) {  // Jacobi rotations
    V.assign((size_t)n * n, 0.0);
    for (int i = 0; i < n; i++) V[i * n + i] = 1;
    for (int sweep = 0; sweep < 60; sweep++) {
        double off = 0, all = 0;
        for (int i = 0; i < n; i++)
            for (int j = 0; j < n; j++) { const double q = A[i * n + j] * A[i * n + j]; all += q; if (i != j) off += q; }
        if (off <= 1e-26 * all) break;
        for (int p = 0; p < n; p++)
            for (int q = p + 1; q < n; q++) {
                const double apq = A[p * n + q];
                if (std::fabs(apq) < 1e-300) continue;
                const double th = (A[q * n + q] - A[p * n + p]) / (2 * apq);
                const double t = (th >= 0 ? 1 : -1) / (std::fabs(th) + std::sqrt(th * th + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < n; k++) { double a = A[k * n + p], b = A[k * n + q]; A[k * n + p] = c * a - s * b; A[k * n + q] = s * a + c * b; }
                for (int k = 0; k < n; k++) { double a = A[p * n + k], b = A[q * n + k]; A[p * n + k] = c * a - s * b; A[q * n + k] = s * a + c * b; }
                for (int k = 0; k < n; k++) { double a = V[k * n + p], b = V[k * n + q]; V[k * n + p] = c * a - s * b; V[k * n + q] = s * a + c * b; }
            }
    }
    std::vector<int> order(n);
    for (int i = 0; i < n; i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return A[a * n + a] < A[b * n + b]; });
    Vec W((size_t)n * n);
    w.resize(n);
    for (int i = 0; i < n; i++) {
        w[i] = A[order[i] * n + order[i]];
        for (int k = 0; k < n; k++) W[k * n + i] = V[k * n + order[i]];
    }
    V.swap(W);
}

// ---------------------------------------------------------------------------
// One cube
// ---------------------------------------------------------------------------
Brick::Brick(double E, double nu, double h) {
    const double lam = E * nu / ((1 + nu) * (1 - 2 * nu)), mu = E / (2 * (1 + nu));
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 6; j++) D[i][j] = i == j ? (i < 3 ? lam + 2 * mu : mu) : i < 3 && j < 3 ? lam : 0;

    // strains from the 24 corner movements (B) and from the 9 inner bending shapes (G) at a point, -1..1
    auto strains = [&](const double at[3], double B[6][24], double G[6][9], double (*slopes)[3]) {
        for (int i = 0; i < 6; i++) { std::fill(B[i], B[i] + 24, 0.0); std::fill(G[i], G[i] + 9, 0.0); }
        auto put = [](double (*M)[24], double (*N)[9], int c, const double g[3]) {
            auto set = [&](int row, int col, double v) { if (M) M[row][col] = v; else N[row][col] = v; };
            set(0, c, g[0]); set(1, c + 1, g[1]); set(2, c + 2, g[2]);
            set(3, c, g[1]); set(3, c + 1, g[0]);
            set(4, c + 1, g[2]); set(4, c + 2, g[1]);
            set(5, c, g[2]); set(5, c + 2, g[0]);
        };
        for (int a = 0; a < 8; a++) {
            const double s[3] = {(a & 1) ? 1.0 : -1.0, (a & 2) ? 1.0 : -1.0, (a & 4) ? 1.0 : -1.0};
            double g[3];
            for (int i = 0; i < 3; i++) {
                const int j = (i + 1) % 3, k = (i + 2) % 3;
                g[i] = 0.125 * s[i] * (1 + s[j] * at[j]) * (1 + s[k] * at[k]) * 2 / h;
                if (slopes) slopes[a][i] = g[i];
            }
            put(B, nullptr, 3 * a, g);
        }
        for (int m = 0; m < 3; m++) {  // the shape 1 - x^2, and the same for y and z
            double g[3] = {0, 0, 0};
            g[m] = -2 * at[m] * 2 / h;
            put(nullptr, G, 3 * m, g);
        }
    };
    const double p = 1 / std::sqrt(3.0), vol = h * h * h / 8;
    double Kua[24][9] = {}, Kaa[81] = {}, inv[81];
    for (auto& row : K) std::fill(row, row + 24, 0.0);
    double B[6][24], G[6][9];
    for (int g = 0; g < 8; g++) {
        const double at[3] = {(g & 1) ? p : -p, (g & 2) ? p : -p, (g & 4) ? p : -p};
        strains(at, B, G, slope[g]);
        double DB[6][24] = {}, DG[6][9] = {};
        for (int i = 0; i < 6; i++)
            for (int k = 0; k < 6; k++) {
                for (int j = 0; j < 24; j++) DB[i][j] += D[i][k] * B[k][j];
                for (int j = 0; j < 9; j++) DG[i][j] += D[i][k] * G[k][j];
            }
        for (int k = 0; k < 6; k++) {
            for (int i = 0; i < 24; i++) {
                for (int j = 0; j < 24; j++) K[i][j] += B[k][i] * DB[k][j] * vol;
                for (int j = 0; j < 9; j++) Kua[i][j] += B[k][i] * DG[k][j] * vol;
            }
            for (int i = 0; i < 9; i++)
                for (int j = 0; j < 9; j++) Kaa[i * 9 + j] += G[k][i] * DG[k][j] * vol;
        }
    }
    invert(9, Kaa, inv);
    double inner[9][24] = {};  // what the inner shapes do for given corner movements
    for (int i = 0; i < 9; i++)
        for (int j = 0; j < 24; j++)
            for (int k = 0; k < 9; k++) inner[i][j] -= inv[i * 9 + k] * Kua[j][k];
    for (int i = 0; i < 24; i++)
        for (int j = 0; j < 24; j++)
            for (int k = 0; k < 9; k++) K[i][j] += Kua[i][k] * inner[k][j];
    for (int i = 0; i < 24; i++)
        for (int j = 0; j < i; j++) K[i][j] = K[j][i] = (K[i][j] + K[j][i]) / 2;
    for (int where = 0; where < 2; where++)
        for (int g = 0; g < 8; g++) {
            const double q = where ? p : 1;
            const double at[3] = {(g & 1) ? q : -q, (g & 2) ? q : -q, (g & 4) ? q : -q};
            strains(at, B, G, nullptr);
            for (int i = 0; i < 6; i++)
                for (int j = 0; j < 24; j++) {
                    double v = 0;
                    for (int k = 0; k < 6; k++) {
                        double e = B[k][j];
                        for (int m = 0; m < 9; m++) e += G[k][m] * inner[m][j];
                        v += D[i][k] * e;
                    }
                    (where ? gauss : corner)[g][i][j] = v;
                }
        }
}

// ---------------------------------------------------------------------------
// Levels
// ---------------------------------------------------------------------------
// Whole layers of cells (rising in z) in 2 x threads blocks: a block shares corners only with the two next
// to it, so all the even ones can run at once, and then all the odd ones.
void GridSolver::cutBlocks(Level& L, const std::vector<int>& layerOf) {
    L.blocks.clear();
    std::vector<int> starts;
    for (int c = 0; c < L.cells; c++)
        if (c == 0 || layerOf[c] != layerOf[c - 1]) starts.push_back(c);
    const int layers = (int)starts.size();
    int n = L.cells < 1500 ? 1 : std::min((int)threads() * 2, layers);
    starts.push_back(L.cells);
    int from = 0;
    for (int b = 0; b < n && from < layers; b++) {
        const int want = (int)((long long)L.cells * (b + 1) / n);
        int to = from + 1;
        while (to < layers - (n - 1 - b) && starts[to] < want) to++;
        if (b == n - 1) to = layers;
        L.blocks.push_back({starts[from], starts[to]});
        from = to;
    }
}

void GridSolver::inBlocks(const Level& L, const std::function<void(int, int)>& each) const {
    if (L.blocks.size() < 3) { for (const auto& b : L.blocks) each(b.first, b.second); return; }
    for (size_t odd = 0; odd < 2; odd++) {
        std::vector<std::thread> pool;
        for (size_t b = odd + 2; b < L.blocks.size(); b += 2) pool.emplace_back(each, L.blocks[b].first, L.blocks[b].second);
        if (odd < L.blocks.size()) each(L.blocks[odd].first, L.blocks[odd].second);
        for (auto& th : pool) th.join();
    }
}

GridSolver::GridSolver(const Grid& g) : m_g(g) {
    if (g.mix.empty() || g.elemMix.empty()) { m_bricks.emplace_back(g.E, g.nu, g.h); m_g.elemMix.clear(); }
    else for (const Grid::Mix& m : g.mix) m_bricks.emplace_back(m.E, m.nu, g.h);
    m_eighth.resize(m_bricks.size() * 8);
    m_holdOf.assign(g.nodes, -1);
    for (size_t i = 0; i < g.holds.size(); i++) m_holdOf[g.holds[i].node] = (int)i;

    // K of a small cube seen from the corners of the big one it is an eighth of
    for (int q = 0; q < 8; q++) {
        double P[8][8];
        for (int a = 0; a < 8; a++)
            for (int c = 0; c < 8; c++) {
                double w = 1;
                for (int i = 0; i < 3; i++) {
                    const double at = (((a >> i) & 1) + ((q >> i) & 1)) * 0.5;
                    w *= ((c >> i) & 1) ? at : 1 - at;
                }
                P[a][c] = w;
            }
        for (size_t m = 0; m < m_bricks.size(); m++) {
            std::vector<float>& out = m_eighth[m * 8 + q];
            out.assign(576, 0.0f);
            for (int c = 0; c < 8; c++)
                for (int e = 0; e < 8; e++)
                    for (int i = 0; i < 3; i++)
                        for (int j = 0; j < 3; j++) {
                            double v = 0;
                            for (int a = 0; a < 8; a++)
                                for (int b = 0; b < 8; b++) v += P[a][c] * m_bricks[m].K[3 * a + i][3 * b + j] * P[b][e];
                            out[(3 * c + i) * 24 + 3 * e + j] = (float)v;
                        }
        }
    }

    // the finest level, then ever bigger cubes
    m_levels.emplace_back();
    m_levels[0].nodes = g.nodes;
    m_levels[0].cells = g.elements();
    m_levels[0].cellNode = g.elemNode;
    int nx = g.nx, ny = g.ny, nz = g.nz;
    std::vector<int> cellAt = g.elemCell, latAt = g.nodeLat, layer(g.elements());
    for (int c = 0; c < g.elements(); c++) layer[c] = cellAt[c] / (nx * ny);
    cutBlocks(m_levels[0], layer);
    while (m_levels.back().nodes > 220 && (nx > 1 || ny > 1 || nz > 1)) {
        const int cx = (nx + 1) / 2, cy = (ny + 1) / 2, cz = (nz + 1) / 2;
        const Level& F = m_levels.back();
        Level L;
        std::vector<int> big(F.cells);
        L.eighth.resize(F.cells);
        for (int c = 0; c < F.cells; c++) {
            const int i = cellAt[c] % nx, j = cellAt[c] / nx % ny, k = cellAt[c] / (nx * ny);
            big[c] = i / 2 + cx * (j / 2 + cy * (k / 2));
            L.eighth[c] = (char)((i & 1) | (j & 1) << 1 | (k & 1) << 2);
        }
        // A big cube holds the small ones in it that hang together; bits side by side that do not touch (a slot, a
        // part beside another) get one each, or the big cubes would glue them and the long waves come out wrong.
        std::vector<int> order(F.cells);
        for (int c = 0; c < F.cells; c++) order[c] = c;
        std::stable_sort(order.begin(), order.end(), [&](int p, int q) { return big[p] < big[q]; });
        L.child.resize(F.cells);
        std::vector<int> cells;  // where each big cube sits
        for (size_t from = 0; from < order.size();) {
            size_t to = from;
            while (to < order.size() && big[order[to]] == big[order[from]]) to++;
            std::vector<int> group(to - from);
            for (size_t p = 0; p < group.size(); p++) {
                group[p] = (int)p;
                for (size_t q = 0; q < p; q++) {
                    if (group[q] == group[p]) continue;
                    const int* x = &F.cellNode[(size_t)order[from + p] * 8];
                    const int* y = &F.cellNode[(size_t)order[from + q] * 8];
                    if (std::find_first_of(x, x + 8, y, y + 8) == x + 8) continue;
                    const int old = group[p], now = group[q];
                    for (size_t k = 0; k <= p; k++) if (group[k] == old) group[k] = now;
                }
            }
            for (size_t p = 0; p < group.size(); p++) {
                size_t first = 0;
                while (group[first] != group[p]) first++;
                if (first == p) { L.child[order[from + p]] = (int)cells.size(); cells.push_back(big[order[from]]); }
                else L.child[order[from + p]] = L.child[order[from + first]];
            }
            from = to;
        }
        L.cells = (int)cells.size();
        // big cubes that share a small corner share their own corners there too
        std::vector<int> same((size_t)L.cells * 8);
        for (size_t q = 0; q < same.size(); q++) same[q] = (int)q;
        auto root = [&](int q) { while (same[q] != q) q = same[q] = same[same[q]]; return q; };
        std::vector<int> firstAt(F.nodes, -1);  // of each small corner: a big cube it is in
        std::vector<std::pair<int, int>> pairs;
        {
            std::vector<std::vector<int>> at;  // ... and all of them, where there are more
            std::vector<int> listOf(F.nodes, -1);
            for (int c = 0; c < F.cells; c++)
                for (int a = 0; a < 8; a++) {
                    const int n = F.cellNode[(size_t)c * 8 + a], mine = L.child[c];
                    if (firstAt[n] < 0) { firstAt[n] = mine; continue; }
                    if (firstAt[n] == mine) continue;
                    if (listOf[n] < 0) { listOf[n] = (int)at.size(); at.push_back({firstAt[n]}); }
                    std::vector<int>& list = at[listOf[n]];
                    if (std::find(list.begin(), list.end(), mine) != list.end()) continue;
                    for (int o : list) pairs.push_back({std::min(o, mine), std::max(o, mine)});
                    list.push_back(mine);
                }
        }
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        auto cornerLat = [&](int c, int a) {
            const int i = cells[c] % cx, j = cells[c] / cx % cy, k = cells[c] / (cx * cy);
            return i + (a & 1) + (cx + 1) * (j + ((a >> 1) & 1) + (cy + 1) * (k + ((a >> 2) & 1)));
        };
        for (const auto& [p, q] : pairs)
            for (int a = 0; a < 8; a++)
                for (int e = 0; e < 8; e++)
                    if (cornerLat(p, a) == cornerLat(q, e)) same[root(p * 8 + a)] = root(q * 8 + e);
        std::vector<int> idx(same.size(), -1), lat;
        L.cellNode.resize(same.size());
        layer.resize(L.cells);
        for (int c = 0; c < L.cells; c++) {
            layer[c] = cells[c] / (cx * cy);
            for (int a = 0; a < 8; a++) {
                int& n = idx[root(c * 8 + a)];
                if (n < 0) { n = (int)lat.size(); lat.push_back(cornerLat(c, a)); }
                L.cellNode[(size_t)c * 8 + a] = n;
            }
        }
        L.nodes = (int)lat.size();
        L.parent.assign((size_t)F.nodes * 8, 0);
        L.weight.assign((size_t)F.nodes * 8, 0.0f);
        for (int n = 0; n < F.nodes; n++) {
            const int at[3] = {latAt[n] % (nx + 1), latAt[n] / (nx + 1) % (ny + 1), latAt[n] / ((nx + 1) * (ny + 1))};
            const int home = firstAt[n], cell[3] = {cells[home] % cx, cells[home] / cx % cy, cells[home] / (cx * cy)};
            for (int a = 0; a < 8; a++) {
                float w = 1;
                int corner = 0;
                for (int i = 0; i < 3; i++) {
                    const int side = (a >> i) & 1;
                    corner |= (at[i] / 2 + side - cell[i]) << i;  // 0 or 1 wherever the weight is not 0
                    w *= (at[i] & 1) ? 0.5f : side ? 0.0f : 1.0f;
                }
                if (w == 0) continue;
                L.parent[(size_t)n * 8 + a] = L.cellNode[(size_t)home * 8 + corner];
                L.weight[(size_t)n * 8 + a] = w;
            }
        }
        cutBlocks(L, layer);
        m_levels.push_back(std::move(L));
        cellAt = cells;
        latAt = lat;
        nx = cx; ny = cy; nz = cz;
    }
    for (Level& L : m_levels)
        for (Vec* v : {&L.x, &L.b, &L.r, &L.d, &L.t}) v->assign((size_t)L.nodes * 3, 0.0);
    setStiff(g.stiff);
}

void GridSolver::setStiff(const std::vector<float>& stiff) {
    m_g.stiff = stiff;
    for (size_t l = 1; l < m_levels.size(); l++) {
        Level& L = m_levels[l];
        const Level& F = m_levels[l - 1];
        L.K.assign((size_t)L.cells * 576, 0.0f);
        // how corner a of a fine cube follows the corners of the big one
        double P[8][8][8];
        for (int q = 0; q < 8; q++)
            for (int a = 0; a < 8; a++)
                for (int c = 0; c < 8; c++) {
                    double w = 1;
                    for (int i = 0; i < 3; i++) {
                        const double at = (((a >> i) & 1) + ((q >> i) & 1)) * 0.5;
                        w *= ((c >> i) & 1) ? at : 1 - at;
                    }
                    P[q][a][c] = w;
                }
        auto add = [&](int c) {
            float* out = &L.K[(size_t)L.child[c] * 576];
            const int q = L.eighth[c];
            bool held = false;
            if (l == 1) {
                for (int a = 0; a < 8; a++) held |= m_holdOf[F.cellNode[(size_t)c * 8 + a]] >= 0;
                if (!held) {
                    const float s = stiff[c];
                    const std::vector<float>& own = m_eighth[(m_g.elemMix.empty() ? 0 : (size_t)m_g.elemMix[c] * 8) + q];
                    for (int i = 0; i < 576; i++) out[i] += s * own[i];
                    return;
                }
            }
            // R = (what the supports leave) x P, 24 x 24, then R^T K R
            double R[24][24] = {}, KR[24][24] = {};
            for (int a = 0; a < 8; a++) {
                double M[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
                const int hold = l == 1 ? m_holdOf[F.cellNode[(size_t)c * 8 + a]] : -1;
                if (hold >= 0) {
                    const GridHold& H = m_g.holds[hold];
                    for (int d = 0; d < H.n; d++) {
                        const double v[3] = {H.d[d].x, H.d[d].y, H.d[d].z};
                        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) M[i][j] -= v[i] * v[j];
                    }
                    if (H.n == 3) for (auto& row : M) for (double& v : row) v = 0;
                }
                for (int e = 0; e < 8; e++)
                    if (P[q][a][e] != 0)
                        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) R[3 * a + i][3 * e + j] = M[i][j] * P[q][a][e];
            }
            for (int i = 0; i < 24; i++)
                for (int k = 0; k < 24; k++) {
                    const double v = l == 1 ? brickOf(c).K[i][k] * stiff[c] : (double)F.K[(size_t)c * 576 + i * 24 + k];
                    for (int j = 0; j < 24; j++) KR[i][j] += v * R[k][j];
                }
            for (int i = 0; i < 24; i++)
                for (int j = 0; j < 24; j++) {
                    double v = 0;
                    for (int k = 0; k < 24; k++) v += R[k][i] * KR[k][j];
                    out[i * 24 + j] += (float)v;
                }
        };
        for (int c = 0; c < F.cells; c++) add(c);
    }
    finish();
}

// The springs as every level sees them: each corner follows the corners of the big cube it is in.
void GridSolver::setTies(const std::vector<Tie>& ties) {
    m_levels[0].ties = ties;
    for (size_t l = 1; l < m_levels.size(); l++) {
        Level& L = m_levels[l];
        const std::vector<Tie>& fine = m_levels[l - 1].ties;
        L.ties.assign(fine.size(), {});
        for (size_t t = 0; t < fine.size(); t++) {
            Tie& out = L.ties[t];
            out.k = fine[t].k;
            for (Tie::End e : fine[t].ends) {
                if (const int hold = l == 1 ? m_holdOf[e.node] : -1; hold >= 0) {  // only what the supports leave
                    const GridHold& H = m_g.holds[hold];
                    if (H.n == 3) continue;
                    for (int d = 0; d < H.n; d++) {
                        const float along = e.g.x * H.d[d].x + e.g.y * H.d[d].y + e.g.z * H.d[d].z;
                        e.g = {e.g.x - along * H.d[d].x, e.g.y - along * H.d[d].y, e.g.z - along * H.d[d].z};
                    }
                }
                for (int a = 0; a < 8; a++)
                    if (const float w = L.weight[(size_t)e.node * 8 + a]; w != 0) out.ends.push_back({L.parent[(size_t)e.node * 8 + a], {e.g.x * w, e.g.y * w, e.g.z * w}});
            }
            std::sort(out.ends.begin(), out.ends.end(), [](const Tie::End& p, const Tie::End& q) { return p.node < q.node; });
            size_t n = 0;
            for (const Tie::End& e : out.ends) {
                if (n && out.ends[n - 1].node == e.node) { Vector3& g = out.ends[n - 1].g; g = {g.x + e.g.x, g.y + e.g.y, g.z + e.g.z}; }
                else out.ends[n++] = e;
            }
            out.ends.resize(n);
        }
    }
    finish();
}

void GridSolver::pullTies(const Level& L, const Vec& x, Vec& y) {
    for (const Tie& t : L.ties) {
        double e = 0;
        for (const Tie::End& q : t.ends) { const double* v = &x[(size_t)q.node * 3]; e += q.g.x * v[0] + q.g.y * v[1] + q.g.z * v[2]; }
        e *= t.k;
        for (const Tie::End& q : t.ends) { double* v = &y[(size_t)q.node * 3]; v[0] += e * q.g.x; v[1] += e * q.g.y; v[2] += e * q.g.z; }
    }
}

void GridSolver::finish() {
    for (size_t l = 0; l < m_levels.size(); l++) {
        Level& L = m_levels[l];
        L.inv.assign((size_t)L.nodes * 3, 0.0);
        for (int c = 0; c < L.cells; c++)
            for (int a = 0; a < 8; a++)
                for (int d = 0; d < 3; d++) {
                    const int i = 3 * a + d;
                    L.inv[(size_t)L.cellNode[(size_t)c * 8 + a] * 3 + d] += l ? L.K[(size_t)c * 576 + i * 25] : brickOf(c).K[i][i] * m_g.stiff[c];
                }
        for (const Tie& t : L.ties)
            for (const Tie::End& q : t.ends) {
                double* v = &L.inv[(size_t)q.node * 3];
                v[0] += t.k * q.g.x * q.g.x; v[1] += t.k * q.g.y * q.g.y; v[2] += t.k * q.g.z * q.g.z;
            }
        double most = 0;
        for (double v : L.inv) most = std::max(most, v);
        for (double& v : L.inv) v = v > most * 1e-9 ? 1 / v : 0;
        // highest eigenvalue of inv K: a few rounds of the power method, and a bit on top
        std::mt19937 rng(7);
        for (double& v : L.x) v = (double)rng() / 4294967296.0 - 0.5;
        if (l == 0) project(L.x);
        double top = 1;
        for (int it = 0; it < 12; it++) {
            const double len = std::sqrt(dot(L.x, L.x));
            if (len <= 0) break;
            for (double& v : L.x) v /= len;
            applyLevel((int)l, L.x, L.t);
            for (size_t q = 0; q < L.t.size(); q++) L.x[q] = L.inv[q] * L.t[q];
            top = std::sqrt(dot(L.x, L.x));
        }
        L.top = std::max(top, 1e-9) * 1.15;
    }
    // the coarsest level is solved outright
    const Level& C = m_levels.back();
    const int n = C.nodes * 3;
    m_direct.assign((size_t)n * n, 0.0);
    for (int c = 0; c < C.cells; c++)
        for (int i = 0; i < 24; i++)
            for (int j = 0; j < 24; j++) {
                const double v = m_levels.size() > 1 ? (double)C.K[(size_t)c * 576 + i * 24 + j] : brickOf(c).K[i][j] * m_g.stiff[c];
                m_direct[(size_t)(C.cellNode[(size_t)c * 8 + i / 3] * 3 + i % 3) * n + C.cellNode[(size_t)c * 8 + j / 3] * 3 + j % 3] += v;
            }
    for (const Tie& t : C.ties)
        for (const Tie::End& p : t.ends)
            for (const Tie::End& q : t.ends) {
                const double gp[3] = {p.g.x, p.g.y, p.g.z}, gq[3] = {q.g.x, q.g.y, q.g.z};
                for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) m_direct[(size_t)(p.node * 3 + i) * n + q.node * 3 + j] += t.k * gp[i] * gq[j];
            }
    double most = 0;
    for (int i = 0; i < n; i++) most = std::max(most, m_direct[(size_t)i * n + i]);
    for (int i = 0; i < n; i++) m_direct[(size_t)i * n + i] += most * 1e-6;
    if (m_levels.size() == 1 || !cholesky(n, m_direct)) m_direct.clear();
}

void GridSolver::project(Vec& v) const {
    for (const GridHold& H : m_g.holds) {
        double* q = &v[(size_t)H.node * 3];
        if (H.n == 3) { q[0] = q[1] = q[2] = 0; continue; }
        for (int i = 0; i < H.n; i++) {
            const double d = q[0] * H.d[i].x + q[1] * H.d[i].y + q[2] * H.d[i].z;
            q[0] -= d * H.d[i].x; q[1] -= d * H.d[i].y; q[2] -= d * H.d[i].z;
        }
    }
}

void GridSolver::applyLevel(int l, const Vec& x, Vec& y) const {
    const Level& L = m_levels[l];
    std::fill(y.begin(), y.end(), 0.0);
    inBlocks(L, [&](int first, int end) {
        for (int c = first; c < end; c++) {
            const int* cn = &L.cellNode[(size_t)c * 8];
            double xe[24], ye[24] = {};
            for (int a = 0; a < 8; a++)
                for (int d = 0; d < 3; d++) xe[3 * a + d] = x[(size_t)cn[a] * 3 + d];
            double s = 1;
            if (l) cellTimes(&L.K[(size_t)c * 576], xe, ye);
            else { cellTimes(&brickOf(c).K[0][0], xe, ye); s = m_g.stiff[c]; }
            for (int a = 0; a < 8; a++)
                for (int d = 0; d < 3; d++) y[(size_t)cn[a] * 3 + d] += s * ye[3 * a + d];
        }
    });
    pullTies(L, x, y);
    if (l == 0) project(y);
}

void GridSolver::apply(const Vec& x, Vec& y, bool free) const {
    if (!free) { applyLevel(0, x, y); return; }
    std::fill(y.begin(), y.end(), 0.0);
    for (int c = 0; c < m_g.elements(); c++) {
        const int* cn = &m_g.elemNode[(size_t)c * 8];
        double xe[24], ye[24] = {};
        for (int i = 0; i < 24; i++) xe[i] = x[(size_t)cn[i / 3] * 3 + i % 3];
        cellTimes(&brickOf(c).K[0][0], xe, ye);
        for (int i = 0; i < 24; i++) y[(size_t)cn[i / 3] * 3 + i % 3] += m_g.stiff[c] * ye[i];
    }
    pullTies(m_levels[0], x, y);
}

// Three steps of Chebyshev: takes away the short waves of the error, the long ones are left to the next level
void GridSolver::smooth(int l, const Vec& b, Vec& x, bool fromZero) const {
    const Level& L = m_levels[l];
    const double hi = L.top, lo = L.top / 10, mid = (hi + lo) / 2, half = (hi - lo) / 2, sigma = mid / half;
    double rho = 1 / sigma;
    const size_t n = b.size();
    if (fromZero) { std::fill(x.begin(), x.end(), 0.0); L.r = b; }
    else {
        applyLevel(l, x, L.t);
        for (size_t q = 0; q < n; q++) L.r[q] = b[q] - L.t[q];
    }
    for (size_t q = 0; q < n; q++) L.d[q] = L.inv[q] * L.r[q] / mid;
    for (int step = 0;; step++) {
        for (size_t q = 0; q < n; q++) x[q] += L.d[q];
        if (step == 2) break;
        applyLevel(l, L.d, L.t);
        const double next = 1 / (2 * sigma - rho), a = next * rho, c = 2 * next / half;
        for (size_t q = 0; q < n; q++) {
            L.r[q] -= L.t[q];
            L.d[q] = a * L.d[q] + c * L.inv[q] * L.r[q];
        }
        rho = next;
    }
}

// Answers level l's x from its b
void GridSolver::cycle(int l) const {
    const Level& L = m_levels[l];
    if (l + 1 == (int)m_levels.size()) {
        if (m_direct.empty()) { smooth(l, L.b, L.x, true); return; }
        const int n = L.nodes * 3;
        for (int i = 0; i < n; i++) {
            const double* row = &m_direct[(size_t)i * n];
            double s = L.b[i];
            for (int k = 0; k < i; k++) s -= row[k] * L.x[k];
            L.x[i] = s / row[i];
        }
        for (int i = n - 1; i >= 0; i--) {
            const double* row = &m_direct[(size_t)i * n];
            const double v = L.x[i] /= row[i];
            for (int k = 0; k < i; k++) L.x[k] -= row[k] * v;
        }
        return;
    }
    smooth(l, L.b, L.x, true);
    applyLevel(l, L.x, L.t);
    const Level& C = m_levels[l + 1];
    std::fill(C.b.begin(), C.b.end(), 0.0);
    for (int n = 0; n < L.nodes; n++)
        for (int a = 0; a < 8; a++) {
            const double w = C.weight[(size_t)n * 8 + a];
            if (w == 0) continue;
            double* q = &C.b[(size_t)C.parent[(size_t)n * 8 + a] * 3];
            for (int d = 0; d < 3; d++) q[d] += w * (L.b[(size_t)n * 3 + d] - L.t[(size_t)n * 3 + d]);
        }
    cycle(l + 1);
    std::fill(L.r.begin(), L.r.end(), 0.0);
    for (int n = 0; n < L.nodes; n++)
        for (int a = 0; a < 8; a++) {
            const double w = C.weight[(size_t)n * 8 + a];
            if (w == 0) continue;
            const double* q = &C.x[(size_t)C.parent[(size_t)n * 8 + a] * 3];
            for (int d = 0; d < 3; d++) L.r[(size_t)n * 3 + d] += w * q[d];
        }
    if (l == 0) project(L.r);
    for (size_t q = 0; q < L.x.size(); q++) L.x[q] += L.r[q];
    smooth(l, L.b, L.x, false);
}

void GridSolver::precondition(const Vec& r, Vec& z) const {
    const Level& L = m_levels[0];
    L.b = r;
    cycle(0);
    z = L.x;
    project(z);
}

bool GridSolver::solve(const Vec& f, Vec& u, double tol, int& steps, const std::atomic<bool>* cancel, const std::function<void(float)>& watch) const {
    const size_t n = size();
    Vec r(n), z(n), p(n), q(n);
    const double whole = std::sqrt(dot(f, f));
    if (u.size() != n) u.assign(n, 0.0);
    if (whole <= 0) { u.assign(n, 0.0); return true; }
    apply(u, q);
    for (size_t i = 0; i < n; i++) r[i] = f[i] - q[i];
    double rz = 0, rel = std::sqrt(dot(r, r)) / whole;
    for (int it = 0; it < 600 && rel > tol; it++) {
        if (cancel && cancel->load()) return false;
        precondition(r, z);
        const double now = dot(r, z), beta = it ? now / rz : 0;
        rz = now;
        for (size_t i = 0; i < n; i++) p[i] = z[i] + beta * p[i];
        apply(p, q);
        const double pq = dot(p, q);
        if (!(pq > 0)) break;
        const double a = rz / pq;
        for (size_t i = 0; i < n; i++) { u[i] += a * p[i]; r[i] -= a * q[i]; }
        rel = std::sqrt(dot(r, r)) / whole;
        steps++;
        if (watch) watch((float)std::clamp(std::log(rel) / std::log(tol), 0.0, 1.0));
    }
    return rel < std::max(tol, 1e-3);
}

// ---------------------------------------------------------------------------
// The lowest modes (LOBPCG): improves a handful of guesses at once. Each round looks for the best mix of the
// guesses, what they are off by, and the way they moved last time.
// ---------------------------------------------------------------------------
int lowestModes(const ModeProblem& p, int want, Vec& values, std::vector<Vec>& modes, const std::atomic<bool>* cancel, const std::function<void(float)>& watch) {
    const int m = want + 3;  // a few to spare: the last ones settle slowly
    const size_t n = p.n;
    std::vector<Vec> X, AX, BX, P, AP, BP;
    std::mt19937 rng(11);
    for (int i = 0; i < m; i++) {
        Vec v(n), x(n);
        for (double& q : v) q = (double)rng() / 4294967296.0 - 0.5;
        p.project(v);
        p.T(v, x);  // smooth to begin with
        X.push_back(std::move(x));
    }
    auto times = [&](const std::function<void(const Vec&, Vec&)>& M, const std::vector<Vec>& V, std::vector<Vec>& out) {
        out.resize(V.size());
        for (size_t i = 0; i < V.size(); i++) { out[i].resize(n); M(V[i], out[i]); }
    };
    times(p.A, X, AX);
    times(p.B, X, BX);
    Vec lam;
    double first = -1;
    // the best mixes of everything in S; W and P sit after the first `keep` columns
    auto ritz = [&](std::vector<const Vec*> S, std::vector<const Vec*> AS, std::vector<const Vec*> BS, int keep) {
        const int s = (int)S.size();
        Vec GA((size_t)s * s), GB((size_t)s * s), scale(s);
        std::vector<std::thread> pool;
        std::atomic<int> next{0};
        auto work = [&] {
            for (int i; (i = next++) < s;)
                for (int j = 0; j <= i; j++) {
                    GA[(size_t)i * s + j] = GA[(size_t)j * s + i] = dot(*S[i], *AS[j]);
                    GB[(size_t)i * s + j] = GB[(size_t)j * s + i] = dot(*S[i], *BS[j]);
                }
        };
        for (unsigned t = 1; t < threads(); t++) pool.emplace_back(work);
        work();
        for (auto& th : pool) th.join();
        for (int i = 0; i < s; i++) scale[i] = GB[(size_t)i * s + i] > 0 ? 1 / std::sqrt(GB[(size_t)i * s + i]) : 0;
        for (int i = 0; i < s; i++)
            for (int j = 0; j < s; j++) { GA[(size_t)i * s + j] *= scale[i] * scale[j]; GB[(size_t)i * s + j] *= scale[i] * scale[j]; }
        Vec w, V;
        eigenSymmetric(s, GB, w, V);
        std::vector<int> good;
        for (int i = 0; i < s; i++) if (w[i] > 1e-9 * w[s - 1]) good.push_back(i);  // not almost the same as others
        const int g = (int)good.size();
        Vec C((size_t)s * g), H((size_t)g * g), T((size_t)s * g);
        for (int i = 0; i < s; i++) for (int j = 0; j < g; j++) C[(size_t)i * g + j] = V[(size_t)i * s + good[j]] / std::sqrt(w[good[j]]);
        for (int i = 0; i < s; i++) for (int k = 0; k < s; k++) for (int j = 0; j < g; j++) T[(size_t)i * g + j] += GA[(size_t)i * s + k] * C[(size_t)k * g + j];
        for (int k = 0; k < s; k++) for (int i = 0; i < g; i++) for (int j = 0; j < g; j++) H[(size_t)i * g + j] += C[(size_t)k * g + i] * T[(size_t)k * g + j];
        for (int i = 0; i < g; i++) for (int j = 0; j < i; j++) H[(size_t)i * g + j] = H[(size_t)j * g + i] = (H[(size_t)i * g + j] + H[(size_t)j * g + i]) / 2;
        Vec y;
        eigenSymmetric(g, H, lam, y);
        const int out = std::min(m, g);
        lam.resize(out);
        Vec Y((size_t)s * out, 0.0);
        for (int i = 0; i < s; i++) for (int k = 0; k < g; k++) for (int j = 0; j < out; j++) Y[(size_t)i * out + j] += scale[i] * C[(size_t)i * g + k] * y[(size_t)k * g + j];
        auto mix = [&](const std::vector<const Vec*>& from, std::vector<Vec>& whole, std::vector<Vec>& moved) {
            std::vector<Vec> a(out), b(out);
            std::vector<std::thread> crew;
            std::atomic<int> at{0};
            auto job = [&] {
                for (int j; (j = at++) < out;) {
                    a[j].assign(n, 0.0);
                    for (int i = keep; i < s; i++) { const double c = Y[(size_t)i * out + j]; const Vec& v = *from[i]; for (size_t q = 0; q < n; q++) a[j][q] += c * v[q]; }
                    b[j] = a[j];
                    for (int i = 0; i < keep; i++) { const double c = Y[(size_t)i * out + j]; const Vec& v = *from[i]; for (size_t q = 0; q < n; q++) b[j][q] += c * v[q]; }
                }
            };
            for (unsigned t = 1; t < threads(); t++) crew.emplace_back(job);
            job();
            for (auto& th : crew) th.join();
            moved.swap(a);
            whole.swap(b);
        };
        mix(S, X, P);
        mix(AS, AX, AP);
        mix(BS, BX, BP);
    };
    auto pointers = [](std::initializer_list<const std::vector<Vec>*> lists) {
        std::vector<const Vec*> out;
        for (const auto* l : lists) for (const Vec& v : *l) out.push_back(&v);
        return out;
    };
    ritz(pointers({&X}), pointers({&AX}), pointers({&BX}), (int)X.size());
    P.clear(); AP.clear(); BP.clear();
    bool there = false;
    for (int it = 0; it < 150; it++) {
        if (cancel && cancel->load()) return -1;
        std::vector<Vec> W, AW, BW;
        double worst = 0;
        Vec r(n), z(n);
        for (int i = 0; i < (int)X.size(); i++) {
            double rr = 0, aa = 0;
            for (size_t q = 0; q < n; q++) { r[q] = AX[i][q] - lam[i] * BX[i][q]; rr += r[q] * r[q]; aa += AX[i][q] * AX[i][q]; }
            const double off = aa > 0 ? std::sqrt(rr / aa) : 0;
            if (i < want && lam[i] < p.enough) worst = std::max(worst, off);
            if (off < 1e-5) continue;  // this one is done
            p.T(r, z);
            W.push_back(z);
        }
        if (first < 0) first = std::max(worst, 1e-2);
        const double goal = 2e-3;  // the values are off by about the square of this
        if (watch && worst > 0) watch((float)std::clamp(std::log(worst / first) / std::log(goal / first), 0.0, 1.0));
        if (it > 14 && lam[0] >= p.enough) return 0;
        if (it > 5 && worst < goal) { there = true; break; }
        times(p.A, W, AW);
        times(p.B, W, BW);
        const std::vector<Vec> X0 = std::move(X), AX0 = std::move(AX), BX0 = std::move(BX), P0 = std::move(P), AP0 = std::move(AP), BP0 = std::move(BP);
        ritz(pointers({&X0, &W, &P0}), pointers({&AX0, &AW, &AP0}), pointers({&BX0, &BW, &BP0}), (int)X0.size());
    }
    if (!there) return -1;
    const int found = std::min(want, (int)X.size());
    values.assign(lam.begin(), lam.begin() + found);
    X.resize(found);
    modes = std::move(X);
    return found;
}

}  // namespace fea
