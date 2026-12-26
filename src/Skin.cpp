#include "Skin.h"

#include "StepMath.h"

#include <algorithm>
#include <cmath>

using step::V3;

namespace {

double sizeOf(const std::vector<V3>& p) {
    double far = 0;
    for (V3 q : p) far = std::max({far, std::fabs(q.x), std::fabs(q.y), std::fabs(q.z)});
    return far;
}

// The fewest points (nearly) that curves through them stay close to all the others with. The same ones for every curve.
std::vector<size_t> enough(const std::vector<std::vector<V3>>& curves, const std::vector<double>& t, double tol) {
    const size_t n = t.size();
    std::vector<size_t> use = {0, n - 1};
    while (use.size() < n) {
        std::vector<double> at;
        for (size_t k : use) at.push_back(t[k]);
        std::vector<double> off(use.size() - 1, tol);
        std::vector<size_t> worst(use.size() - 1, 0);
        for (const auto& c : curves) {
            std::vector<V3> p;
            for (size_t k : use) p.push_back(c[k]);
            step::Spline s;
            s.through(p, at);
            for (size_t g = 0; g + 1 < use.size(); g++)
                for (size_t k = use[g] + 1; k < use[g + 1]; k++)
                    if (double d = linalg::length(s.at(t[k]) - c[k]); d > off[g]) { off[g] = d; worst[g] = k; }
        }
        const size_t before = use.size();
        for (size_t k : worst) if (k) use.push_back(k);
        if (use.size() == before) break;
        std::sort(use.begin(), use.end());
    }
    return use;
}

std::vector<double> knots(const std::vector<double>& t) {
    std::vector<double> k(3, t.front());
    k.insert(k.end(), t.begin(), t.end());
    k.insert(k.end(), 3, t.back());
    return k;
}

bool isFlat(const std::vector<V3>& p, double tol) {
    V3 a = p[0], b = a, n(0.0);
    for (V3 q : p) if (linalg::length2(q - a) > linalg::length2(b - a)) b = q;
    for (V3 q : p) if (V3 c = linalg::cross(b - a, q - a); linalg::length2(c) > linalg::length2(n)) n = c;
    n = step::unit(n);
    for (V3 q : p) if (std::fabs(linalg::dot(q - a, n)) > tol) return false;
    return true;
}

std::vector<double> evenly(size_t n) {
    std::vector<double> t;
    for (size_t k = 0; k < n; k++) t.push_back((double)k);
    return t;
}

}  // namespace

step::Surface Skin::surface(size_t patch) const {
    step::Surface out;
    if (patch >= patches.size()) return out;
    const SkinPatch& s = patches[patch];
    if (s.way == SkinPatch::Known || s.rows < 2 || s.cols < 2 || s.at.size() != (size_t)s.rows * s.cols) return out;
    std::vector<V3> all;
    for (const manifold::vec3& p : s.at) all.push_back({p.x, p.y, p.z});
    const double tol = std::max(1e-4, 1e-6 * sizeOf(all));  // (the corners of a body have 7 digits)
    if (isFlat(all, tol)) return out;
    const std::vector<double> u = s.u.empty() ? evenly(s.cols) : s.u, v = s.v.empty() ? evenly(s.rows) : s.v;

    std::vector<std::vector<V3>> rows(s.rows);
    for (int r = 0; r < s.rows; r++) rows[r].assign(all.begin() + (size_t)r * s.cols, all.begin() + (size_t)(r + 1) * s.cols);
    // Control points of the curve along each row that is used
    const std::vector<size_t> useU = enough(rows, u, tol);
    std::vector<double> atU, atV;
    for (size_t k : useU) atU.push_back(u[k]);
    std::vector<size_t> useV;
    if (s.way == SkinPatch::Fitted) {
        std::vector<std::vector<V3>> cols;
        for (size_t k : useU) {
            cols.push_back({});
            for (auto& r : rows) cols.back().push_back(r[k]);
        }
        useV = enough(cols, v, tol);
    } else for (size_t r = 0; r < rows.size(); r++) useV.push_back(r);
    std::vector<std::vector<V3>> net;
    for (size_t r : useV) {
        atV.push_back(v[r]);
        std::vector<V3> p;
        for (size_t k : useU) p.push_back(rows[r][k]);
        step::Spline line;
        line.through(p, atU);
        net.push_back(line.poles());
    }
    // and then of the curves across, through those
    step::FreeIn f;
    const size_t across = net[0].size();
    std::vector<std::vector<V3>> done;
    if (s.way == SkinPatch::Ruled) {
        done = net;
        f.ku.deg = 1;
        f.ku.k = {atV.front(), atV.front(), atV.back(), atV.back()};
    } else if (s.way == SkinPatch::Fitted) {
        f.ku.k = knots(atV);
        done.assign(net.size() + 2, std::vector<V3>(across));
        for (size_t c = 0; c < across; c++) {
            std::vector<V3> p;
            for (auto& r : net) p.push_back(r[c]);
            step::Spline line;
            line.through(p, atV);
            const std::vector<V3> q = line.poles();
            for (size_t r = 0; r < q.size(); r++) done[r][c] = q[r];
        }
    } else {
        // Between rows b and c, with a before and d after them, the inner control points are b + (c - a) / 6 and c - (d - b) / 6
        const size_t n = net.size();
        f.ku.k.assign(4, 0.0);
        done.push_back(net[0]);
        for (size_t k = 0; k + 1 < n; k++) {
            std::vector<V3> x(across), y(across);
            for (size_t c = 0; c < across; c++) {
                const V3 p1 = net[k][c], p2 = net[k + 1][c], p0 = k > 0 ? net[k - 1][c] : p1 * 2.0 - p2, p3 = k + 2 < n ? net[k + 2][c] : p2 * 2.0 - p1;
                x[c] = p1 + (p2 - p0) / 6.0;
                y[c] = p2 - (p3 - p1) / 6.0;
            }
            done.push_back(x);
            done.push_back(y);
            f.ku.k.insert(f.ku.k.end(), k + 2 < n ? 2 : 4, (double)(k + 1));
        }
        done.push_back(net[n - 1]);
    }
    f.kv.k = knots(atU);
    f.nvp = (int)across;
    for (auto& r : done) f.p.insert(f.p.end(), r.begin(), r.end());
    out.type = step::Surface::Free;
    out.shape = f.pack();
    return out;
}

void wear(manifold::MeshGL& mesh, std::shared_ptr<const Skin> skin, Skins* skins) {
    if (mesh.runOriginalID.empty()) mesh.runOriginalID = {manifold::Manifold::ReserveIDs(1)};
    mesh.runIndex = {0, (uint32_t)mesh.triVerts.size()};
    if (skins) (*skins)[mesh.runOriginalID[0]] = std::move(skin);
}

std::vector<int> ringCuts(const std::vector<char>& marked) {
    const int n = (int)marked.size();
    std::vector<int> cuts;
    for (int k = 0; k < n; k++) if (marked[k]) cuts.push_back(k);
    if (cuts.empty()) cuts.push_back(0);
    if (cuts.size() == 1) cuts.push_back((cuts[0] + n / 2) % n);
    std::sort(cuts.begin(), cuts.end());
    cuts.push_back(cuts[0] + n);
    return cuts;
}
