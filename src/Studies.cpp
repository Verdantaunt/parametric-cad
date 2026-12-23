// Vibration, buckling, repeated loads, heat, trust and lighter shapes (see Studies.h).
#include "Studies.h"
#include "Carve.h"

#include <raymath.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fea {

namespace {

void set(Progress p, float v) { if (p) p->store(v); }
bool stopped(Cancel c) { return c && c->load(); }

// movement scaled so the farthest corner moves 1
std::vector<float> asShape(const Vec& x) {
    double most = 0;
    for (size_t q = 0; q + 2 < x.size(); q += 3) most = std::max(most, x[q] * x[q] + x[q + 1] * x[q + 1] + x[q + 2] * x[q + 2]);
    most = most > 0 ? 1 / std::sqrt(most) : 0;
    std::vector<float> out(x.size());
    for (size_t q = 0; q < x.size(); q++) out[q] = (float)(x[q] * most);
    return out;
}

// stress in the lattice of each cube (its plastic x how much of it there is) at its 8 inner points, 48 numbers per cube
std::vector<float> innerStress(const GridSolver& s, const std::vector<float>& disp) {
    const Grid& g = s.grid();
    std::vector<float> out((size_t)g.elements() * 48);
    for (int e = 0; e < g.elements(); e++) {
        double ue[24];
        for (int i = 0; i < 24; i++) ue[i] = disp[(size_t)g.elemNode[(size_t)e * 8 + i / 3] * 3 + i % 3];
        for (int p = 0; p < 8; p++)
            for (int i = 0; i < 6; i++) {
                double v = 0;
                for (int j = 0; j < 24; j++) v += s.brick().gauss[p][i][j] * ue[j];
                out[(size_t)e * 48 + p * 6 + i] = (float)(v * g.stiff[e]);
            }
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// Vibration
// ---------------------------------------------------------------------------
Modes vibration(const Result& R, int count, Progress p, Cancel c) {
    Modes out;
    if (!R.grid) { out.error = "Nothing to shake"; return out; }
    set(p, 0.02f);
    const GridSolver solver(*R.grid);
    const Grid& g = solver.grid();
    // each cube gives an eighth of its weight to every corner. t/mm3, so that N, mm and s go together
    Vec mass(solver.size(), 0.0);
    const double cube = R.density * 1e-9 * g.h * g.h * g.h;
    double whole = 0;
    for (int e = 0; e < g.elements(); e++) {
        whole += cube * R.plastic[e];
        for (int a = 0; a < 8; a++)
            for (int d = 0; d < 3; d++) mass[(size_t)g.elemNode[(size_t)e * 8 + a] * 3 + d] += cube * R.plastic[e] / 8;
    }
    ModeProblem q;
    q.n = solver.size();
    q.A = [&](const Vec& x, Vec& y) { solver.apply(x, y); };
    q.B = [&](const Vec& x, Vec& y) { for (size_t i = 0; i < x.size(); i++) y[i] = mass[i] * x[i]; };
    q.T = [&](const Vec& x, Vec& y) { solver.precondition(x, y); };
    q.project = [&](Vec& v) { solver.project(v); };
    Vec values;
    std::vector<Vec> modes;
    const int n = lowestModes(q, count, values, modes, c, [&](float v) { set(p, 0.05f + 0.93f * v); });
    if (stopped(c)) { out.error = "Stopped"; return out; }
    if (n < 0) { out.error = "Could not work it out: hold the part better, or try Fine"; return out; }
    for (int i = 0; i < n; i++) {
        Mode m;
        m.hz = (float)(std::sqrt(std::max(0.0, values[i])) / (2 * PI));
        double along[3] = {0, 0, 0};
        for (size_t k = 0; k < modes[i].size(); k++) along[k % 3] += mass[k] * modes[i][k];
        for (int d = 0; d < 3; d++) m.share[d] = (float)(along[d] * along[d] / whole);
        m.shape = asShape(modes[i]);
        out.modes.push_back(std::move(m));
    }
    out.ok = true;
    set(p, 1);
    return out;
}

// ---------------------------------------------------------------------------
// Buckling
// ---------------------------------------------------------------------------
Buckles buckling(const Result& R, int count, Progress p, Cancel c) {
    Buckles out;
    if (!R.ok || !R.grid || R.nodeDisp.empty()) { out.error = "Needs a load first"; return out; }
    set(p, 0.02f);
    const GridSolver solver(*R.grid);
    const Grid& g = solver.grid();
    const std::vector<float> stress = innerStress(solver, R.nodeDisp);
    const double vol = g.h * g.h * g.h / 8;
    const auto& slope = solver.brick().slope;
    // how stress already in the part helps or hinders a sideways movement: y = G x
    auto G = [&](const Vec& x, Vec& y) {
        std::fill(y.begin(), y.end(), 0.0);
        solver.overCubes([&](int first, int end) {
            for (int e = first; e < end; e++) {
                const int* en = &g.elemNode[(size_t)e * 8];
                double ye[8][3] = {};
                for (int q = 0; q < 8; q++) {
                    const float* s = &stress[(size_t)e * 48 + q * 6];
                    double t[3][3] = {};  // [movement][along]
                    for (int a = 0; a < 8; a++)
                        for (int d = 0; d < 3; d++) {
                            const double v = x[(size_t)en[a] * 3 + d];
                            for (int k = 0; k < 3; k++) t[d][k] += v * slope[q][a][k];
                        }
                    for (int d = 0; d < 3; d++) {
                        const double f[3] = {s[0] * t[d][0] + s[3] * t[d][1] + s[5] * t[d][2],
                                             s[3] * t[d][0] + s[1] * t[d][1] + s[4] * t[d][2],
                                             s[5] * t[d][0] + s[4] * t[d][1] + s[2] * t[d][2]};
                        for (int a = 0; a < 8; a++) ye[a][d] += (f[0] * slope[q][a][0] + f[1] * slope[q][a][1] + f[2] * slope[q][a][2]) * vol;
                    }
                }
                for (int a = 0; a < 8; a++) for (int d = 0; d < 3; d++) y[(size_t)en[a] * 3 + d] += ye[a][d];
            }
        });
        solver.project(y);
    };
    // (K + l G) x = 0  <=>  G x = m K x with m = -1 / l: the most negative m buckles first
    ModeProblem q;
    q.n = solver.size();
    q.A = G;
    q.B = [&](const Vec& x, Vec& y) { solver.apply(x, y); };
    q.T = [&](const Vec& x, Vec& y) { solver.precondition(x, y); };
    q.project = [&](Vec& v) { solver.project(v); };
    q.enough = -1e-3;
    Vec values;
    std::vector<Vec> modes;
    const int n = lowestModes(q, count, values, modes, c, [&](float v) { set(p, 0.05f + 0.93f * v); });
    if (stopped(c)) { out.error = "Stopped"; return out; }
    if (n < 0) { out.error = "Could not work it out: try Fine"; return out; }
    for (int i = 0; i < n; i++) {
        if (values[i] > -1e-3) break;
        out.modes.push_back({(float)(-1 / values[i]), asShape(modes[i])});
    }
    out.ok = true;
    set(p, 1);
    return out;
}

// ---------------------------------------------------------------------------
// Repeated loads
// ---------------------------------------------------------------------------
const Wear& wearOf(int material) {
    // In the order of materials(). ASA, PC and Nylon: measured on printed bars pulled from 0 to full (Polymers 2026,
    // doi 10.3390/polym18020302: 58 N^-0.152, 102 N^-0.247 and 297 N^-0.274 MPa) as shares of the strengths there.
    // PLA: from bent and turned bars (doi 10.1016/j.dib.2022.107846), carefully. The other plastics are guesses
    // from those. Metals: handbook values for a raw surface.
    static const std::vector<Wear> w = {
        {0.15f, -0.20f, 0},     // PLA
        {0.15f, -0.20f, 0},     // PETG
        {0.15f, -0.20f, 0},     // ABS
        {0.85f, -0.08f, 0.85f}, // Steel
        {0.22f, -0.152f, 0},    // ASA
        {0.06f, -0.247f, 0},    // PC
        {0.18f, -0.274f, 0},    // Nylon
        {0.12f, -0.20f, 0},     // PLA-CF
        {0.15f, -0.20f, 0},     // Nylon-CF
        {0.10f, -0.20f, 0},     // Resin
        {0.65f, -0.10f, 0},     // Aluminium
    };
    return w[(size_t)std::clamp(material, 0, (int)w.size() - 1)];
}

double timesItHolds(const Wear& w, float use, bool bothWays) {
    if (use >= 1) return 0;
    if (use <= 0) return 1e7;
    // Both ways is harder: Goodman's line turns it into the load from 0 to full that wears as much
    const double same = bothWays ? 2.0 * use / (1 + use) : use;
    if (w.never > 0 && same <= w.never) return 1e7;
    return std::clamp(1e6 * std::pow(same / w.share, 1.0 / w.slope), 1.0, 1e7);
}

std::string timesText(double times) {
    if (times <= 0) return "breaks the first time";
    if (times >= 9.9e6) return "over 10 million times";
    if (times < 10) return "only a few times";
    const double step = std::pow(10.0, std::floor(std::log10(times)));  // one digit: it is no better known than that
    const long long v = (long long)(std::floor(times / step) * step + 0.5);
    if (v >= 1000000) return "about " + std::to_string(v / 1000000) + " million times";
    std::string s = std::to_string(v);
    if (s.size() > 3) s.insert(s.size() - 3, " ");
    return "about " + s + " times";
}

// ---------------------------------------------------------------------------
// Heat
// ---------------------------------------------------------------------------
const Thermal& thermalOf(int material) {
    // Typical values, in the order of materials(). `soft` is the heat deflection temperature at 0.45 MPa (Polymaker's table).
    static const std::vector<Thermal> t = {
        {0.13f, 68, 55}, {0.20f, 60, 69}, {0.17f, 85, 98}, {50, 12, 400}, {0.17f, 95, 100}, {0.20f, 68, 111},
        {0.25f, 95, 90}, {0.20f, 50, 54}, {0.30f, 40, 130}, {0.20f, 80, 50}, {167, 23, 150}};
    return t[(size_t)std::clamp(material, 0, (int)t.size() - 1)];
}

Heat heat(const Result& R, const std::vector<Triangle3>& tris, const HeatSetup& s, Cancel c) {
    Heat out;
    if (!R.grid) { out.error = "Nothing to heat"; return out; }
    if (s.sources.empty()) { out.error = "Add a warm or cold face first"; return out; }
    const Grid& g = *R.grid;
    const int nn = g.nodes;
    // one cube of conductivity 1 W/mK: the full 8 x 8 matrix from the slopes of its corner shapes
    const Brick b(1, 0, g.h);
    double C[8][8] = {};
    const double vol = g.h * g.h * g.h / 8;
    for (int q = 0; q < 8; q++)
        for (int i = 0; i < 8; i++)
            for (int j = 0; j < 8; j++)
                for (int k = 0; k < 3; k++) C[i][j] += b.slope[q][i][k] * b.slope[q][j][k] * vol * 1e-3;  // W/mm K
    // infill carries heat with its share of plastic; the air in it carries a little too
    std::vector<double> flow(g.elements());
    for (int e = 0; e < g.elements(); e++) flow[e] = s.material.conduct * R.plastic[e] + 0.026 * (1 - R.plastic[e]);

    Vec f(nn, 0.0), leak(nn, 0.0), T(nn, s.air);
    std::vector<char> fixed(nn, 0), taken(tris.size(), 0);
    auto shape = [](int a, Vector3 in) { return (double)((a & 1) ? in.x : 1 - in.x) * ((a & 2) ? in.y : 1 - in.y) * ((a & 4) ? in.z : 1 - in.z); };
    for (const HeatSource& src : s.sources) {
        const std::vector<FaceBit> bits = faceBits(R, tris, src.tris);
        if (bits.empty()) { out.error = "A warm face is not on the part that is held"; return out; }
        if (src.fixed) {
            for (int t : src.tris) if (t >= 0 && t < (int)taken.size()) taken[t] = 1;
            for (const FaceBit& q : bits)
                for (int a = 0; a < 8; a++) {  // the corners of the cube on its outer side
                    const Vector3 at = {(a & 1) ? 1.0f : 0.0f, (a & 2) ? 1.0f : 0.0f, (a & 4) ? 1.0f : 0.0f};
                    if (Vector3DotProduct(Vector3Subtract(at, q.in), q.n) < -0.05f || shape(a, q.in) < 0.02) continue;
                    const int n = g.elemNode[(size_t)q.elem * 8 + a];
                    fixed[n] = 1;
                    T[n] = src.amount;
                }
        } else {
            double area = 0;
            for (const FaceBit& q : bits) area += q.area;
            for (const FaceBit& q : bits)
                for (int a = 0; a < 8; a++) f[g.elemNode[(size_t)q.elem * 8 + a]] += src.amount * q.area / area * shape(a, q.in);
        }
    }
    if (s.cooling > 0) {
        std::vector<int> open;
        for (int t = 0; t < (int)tris.size(); t++) if (!taken[t]) open.push_back(t);
        for (const FaceBit& q : faceBits(R, tris, open))
            for (int a = 0; a < 8; a++) leak[g.elemNode[(size_t)q.elem * 8 + a]] += s.cooling * 1e-6 * q.area * shape(a, q.in);
    } else if (std::find(fixed.begin(), fixed.end(), 1) == fixed.end()) {
        out.error = "The heat has nowhere to go: turn on cooling, or give a face a temperature";
        return out;
    }
    auto times = [&](const Vec& x, Vec& y) {
        for (int n = 0; n < nn; n++) y[n] = leak[n] * x[n];
        for (int e = 0; e < g.elements(); e++) {
            const int* en = &g.elemNode[(size_t)e * 8];
            for (int i = 0; i < 8; i++) {
                double v = 0;
                for (int j = 0; j < 8; j++) v += C[i][j] * x[en[j]];
                y[en[i]] += v * flow[e];
            }
        }
    };
    Vec inv = leak, r(nn), z(nn), d(nn, 0.0), q(nn);
    for (int e = 0; e < g.elements(); e++) for (int i = 0; i < 8; i++) inv[g.elemNode[(size_t)e * 8 + i]] += C[i][i] * flow[e];
    for (int n = 0; n < nn; n++) inv[n] = fixed[n] || inv[n] <= 0 ? 0 : 1 / inv[n];
    times(T, q);
    double rz = 0, start = 0;
    for (int n = 0; n < nn; n++) r[n] = fixed[n] ? 0 : f[n] + leak[n] * s.air - q[n];
    bool there = false;
    for (int it = 0; it < 20000; it++) {
        if (stopped(c)) { out.error = "Stopped"; return out; }
        double now = 0;
        for (int n = 0; n < nn; n++) { z[n] = inv[n] * r[n]; now += z[n] * r[n]; }
        if (it == 0) start = now;
        if (now <= start * 1e-16 || now <= 0) { there = true; break; }
        const double beta = it ? now / rz : 0;
        rz = now;
        for (int n = 0; n < nn; n++) d[n] = z[n] + beta * d[n];
        times(d, q);
        double dq = 0;
        for (int n = 0; n < nn; n++) if (fixed[n]) q[n] = 0; else dq += d[n] * q[n];
        if (!(dq > 0)) break;
        const double a = rz / dq;
        for (int n = 0; n < nn; n++) { T[n] += a * d[n]; r[n] -= a * q[n]; }
    }
    if (!there) { out.error = "Could not work out the heat: try Coarse"; return out; }
    times(T, q);
    for (int n = 0; n < nn; n++) {
        const double air = leak[n] * (T[n] - s.air);
        out.toAir += (float)air;
        out.in += (float)(fixed[n] ? q[n] - leak[n] * s.air : f[n]);
    }
    out.temp.assign(T.begin(), T.end());
    out.lowest = *std::min_element(out.temp.begin(), out.temp.end());
    out.highest = *std::max_element(out.temp.begin(), out.temp.end());
    out.ok = true;
    return out;
}

bool addHeatStress(Result& R, const Heat& h, const HeatSetup& s, Progress p, Cancel c) {
    if (!R.ok || !R.grid || !h.ok) return false;
    const GridSolver solver(*R.grid);
    const Grid& g = solver.grid();
    const Brick& b = solver.brick();
    const double vol = g.h * g.h * g.h / 8;
    std::vector<double> press(g.elements());  // the stress it would take to stop a cube from growing
    Vec f(solver.size(), 0.0), given, u, ku(solver.size());
    const double all = b.D[0][0] + 2 * b.D[0][1];
    for (int e = 0; e < g.elements(); e++) {
        double t = 0;
        for (int a = 0; a < 8; a++) t += h.temp[g.elemNode[(size_t)e * 8 + a]] / 8.0;
        press[e] = all * s.material.grow * 1e-6 * (t - s.start);
        for (int q = 0; q < 8; q++)
            for (int a = 0; a < 8; a++)
                for (int d = 0; d < 3; d++) f[(size_t)g.elemNode[(size_t)e * 8 + a] * 3 + d] += press[e] * g.stiff[e] * b.slope[q][a][d] * vol;
    }
    given = f;
    solver.project(f);
    if (!solver.solve(f, u, 1e-6, R.iterations, c, [&](float v) { set(p, v); })) return false;
    Result::Unit unit;
    unit.disp.assign(u.begin(), u.end());
    unit.force.assign(given.begin(), given.end());
    std::vector<double> sum((size_t)g.nodes * 6, 0.0);
    std::vector<int> cubes(g.nodes, 0);
    for (int e = 0; e < g.elements(); e++) {
        double ue[24];
        for (int i = 0; i < 24; i++) ue[i] = u[(size_t)g.elemNode[(size_t)e * 8 + i / 3] * 3 + i % 3];
        for (int a = 0; a < 8; a++) {
            const int n = g.elemNode[(size_t)e * 8 + a];
            cubes[n]++;
            for (int i = 0; i < 6; i++) {
                double v = i < 3 ? -press[e] : 0;
                for (int j = 0; j < 24; j++) v += b.corner[a][i][j] * ue[j];
                sum[(size_t)n * 6 + i] += v;
            }
        }
    }
    unit.stress.resize(sum.size());
    for (size_t q = 0; q < sum.size(); q++) unit.stress[q] = (float)(sum[q] / cubes[q / 6]);
    // what the supports push back with; which support a corner belongs to is not kept, so all of it goes on the first
    unit.react.assign(R.units.empty() ? 1 : R.units[0].react.size(), {0, 0, 0});
    R.units.push_back(std::move(unit));
    return true;
}

// ---------------------------------------------------------------------------
// Trust
// ---------------------------------------------------------------------------
Trust trust(const Setup& s, const Result& r, Progress p, Cancel c) {
    Trust t;
    if (!r.ok || r.elements <= 0) return t;
    Setup finer = s;
    finer.targetElements = (int)(r.elements * 3.4);  // cubes about two thirds the size
    const Result f = solve(finer, p, c);
    if (!f.ok || f.h > r.h * 0.95f) return t;
    t.ok = true;
    t.move = f.maxDisp;
    t.stress = f.maxStress;
    t.moveChange = r.maxDisp > 0 ? f.maxDisp / r.maxDisp - 1 : 0;
    t.stressChange = r.maxStress > 0 ? f.maxStress / r.maxStress - 1 : 0;
    t.sharp = t.stressChange > 0.10f;
    return t;
}

// ---------------------------------------------------------------------------
// Every cube may be anything from air to solid, and in-between is made to pay badly (stiffness goes with the
// cube of the amount), so the answer ends up as either (SIMP, with the usual filter).
// ---------------------------------------------------------------------------
bool carve(GridSolver& solver, const std::vector<float>& full, const std::vector<int>& cellElem, const Vec& f, const std::vector<char>& stays, double want,
           std::vector<float>& x, Vec& u, int& rounds, std::string& error, Progress p, Cancel c) {
    const Grid& whole = solver.grid();
    const int n = whole.elements();
    int steps = 0;
    std::vector<float> stiff(n), before(n);
    // neighbours within 1.8 cubes, nearer counts more: without it the answer is a chessboard
    struct Near { int di, dj, dk; float w; };
    std::vector<Near> near;
    for (int k = -1; k <= 1; k++) for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) near.push_back({i, j, k, 1.8f - std::sqrt((float)(i * i + j * j + k * k))});
    auto neighbour = [&](int e, const Near& q) {
        const int cell = whole.elemCell[e], i = cell % whole.nx + q.di, j = cell / whole.nx % whole.ny + q.dj, k = cell / (whole.nx * whole.ny) + q.dk;
        if (i < 0 || j < 0 || k < 0 || i >= whole.nx || j >= whole.ny || k >= whole.nz) return -1;
        return cellElem[(size_t)i + (size_t)whole.nx * ((size_t)j + (size_t)whole.ny * k)];
    };
    auto energy = [&](const Vec& v, std::vector<double>& per) {  // u K u of each cube at full stiffness
        per.assign(n, 0.0);
        for (int e = 0; e < n; e++) {
            double ue[24];
            for (int i = 0; i < 24; i++) ue[i] = v[(size_t)whole.elemNode[(size_t)e * 8 + i / 3] * 3 + i % 3];
            for (int i = 0; i < 24; i++) for (int j = 0; j < 24; j++) per[e] += ue[i] * solver.brick().K[i][j] * ue[j];
        }
    };
    std::vector<double> per, gain(n);
    const int most = 45;
    for (int it = 0; it < most; it++) {
        const double power = std::min(3.0, 1 + it * 0.25);  // gently harder
        for (int e = 0; e < n; e++) stiff[e] = full[e] * (float)(1e-3 + (1 - 1e-3) * std::pow(x[e], power));
        solver.setStiff(stiff);
        if (!solver.solve(f, u, 2e-3, steps, c)) { error = stopped(c) ? "Stopped" : "Could not work it out"; return false; }
        energy(u, per);
        for (int e = 0; e < n; e++) {
            double sum = 0, weight = 0;
            for (const Near& q : near) {
                const int o = neighbour(e, q);
                if (o < 0) continue;
                sum += q.w * x[o] * power * std::pow(x[o], power - 1) * full[o] * per[o];
                weight += q.w;
            }
            gain[e] = sum / (weight * std::max(1e-3f, x[e]));
        }
        before = x;
        double lo = 0, hi = 0;
        for (double v : gain) hi = std::max(hi, v);
        hi *= 100;
        lo = hi * 1e-14;
        for (int tries = 0; tries < 80 && hi / lo > 1.0001; tries++) {
            const double mid = std::sqrt(lo * hi);
            double sum = 0;
            for (int e = 0; e < n; e++) {
                if (!stays[e]) x[e] = (float)std::clamp(before[e] * std::sqrt(gain[e] / mid), std::max(0.001, before[e] - 0.2), std::min(1.0, before[e] + 0.2));
                sum += x[e];
            }
            (sum > want ? lo : hi) = mid;
        }
        rounds = it + 1;
        set(p, 0.95f * (it + 1) / most);
        float change = 0;
        for (int e = 0; e < n; e++) change = std::max(change, std::fabs(x[e] - before[e]));
        if (it > 12 && change < 0.02f) break;
    }
    return true;
}

std::vector<char> bestCubes(const std::vector<float>& x, const std::vector<char>& stays, size_t count, std::vector<float>& keep) {
    const size_t n = x.size();
    std::vector<float> order;
    for (size_t e = 0; e < n; e++) if (!stays[e]) order.push_back(x[e]);
    std::vector<char> on(n, 1);
    keep.assign(n, 1);
    if (order.empty()) return on;
    count = std::min(order.size() - 1, count);
    std::nth_element(order.begin(), order.begin() + count, order.end(), std::greater<float>());
    const float edge = std::max(order[count], 0.01f);
    for (size_t e = 0; e < n; e++) {
        if (stays[e]) continue;
        on[e] = x[e] > edge;
        keep[e] = std::clamp(0.5f + 0.5f * (x[e] - edge) / (x[e] > edge ? std::max(1e-3f, 1 - edge) : edge), 0.0f, 1.0f);
    }
    return on;
}

float cubeSafety(const Result& R, const GridSolver& solver, const Vec& u, const std::vector<char>& on, const std::vector<char>& skip) {
    const Grid& g = solver.grid();
    double worst = 0;
    for (int e = 0; e < g.elements(); e++) {
        if (!on[e]) continue;
        bool held = false;
        for (int a = 0; a < 8; a++) held |= skip[g.elemNode[(size_t)e * 8 + a]] != 0;
        if (held) continue;
        float q[6] = {};  // in the middle of the cube: the steps would give false peaks at the corners
        for (int k = 0; k < 8; k++)
            for (int i = 0; i < 6; i++)
                for (int j = 0; j < 24; j++) q[i] += (float)(solver.brick().gauss[k][i][j] * u[(size_t)g.elemNode[(size_t)e * 8 + j / 3] * 3 + j % 3] / 8);
        const double a = q[0] - q[1], b = q[1] - q[2], d = q[2] - q[0];
        double use = std::sqrt(0.5 * (a * a + b * b + d * d) + 3.0 * (q[3] * q[3] + q[4] * q[4] + q[5] * q[5])) / R.yield;
        if (R.layerYield > 0) use = std::max(use, (double)(layerPull(q, R.layers) / R.layerYield));
        worst = std::max(worst, use);
    }
    return worst > 0 ? (float)std::min(1 / worst, 999.0) : 999;
}

Lighter lighter(const Result& R, const std::vector<float>& amounts, float share, Progress p, Cancel c) {
    Lighter out;
    if (!R.ok || !R.grid || amounts.size() != R.units.size() || amounts.empty()) { out.error = "Needs a load first"; return out; }
    const Grid& whole = *R.grid;
    const int n = whole.elements();
    GridSolver solver(whole);
    Vec f(solver.size(), 0.0), onFaces(solver.size(), 0.0), u, u0;
    for (size_t l = 0; l < amounts.size(); l++)
        for (size_t q = 0; q < f.size(); q++) {
            const double v = (double)amounts[l] * R.units[l].force[q];
            f[q] += v;
            if (!R.units[l].everywhere) onFaces[q] += v;
        }
    solver.project(f);
    solver.project(onFaces);
    // cubes that touch a held corner or a push stay
    std::vector<char> stays(n, 0), corner(whole.nodes, 0);
    for (const GridHold& h : whole.holds) corner[h.node] = 1;
    double strongest = 0;
    for (double v : onFaces) strongest = std::max(strongest, std::fabs(v));
    for (size_t q = 0; q < f.size(); q++) if (std::fabs(onFaces[q]) > strongest * 0.02) corner[q / 3] = 1;
    int kept = 0;
    for (int e = 0; e < n; e++) {
        for (int a = 0; a < 8; a++) stays[e] |= corner[whole.elemNode[(size_t)e * 8 + a]];
        kept += stays[e];
    }
    share = std::clamp(share, 0.1f, 0.95f);
    if (kept > share * n) { out.error = "The faces that are held and pushed take more than that: keep more"; return out; }

    int steps = 0;
    auto work = [&](const Vec& v) { double w = 0; for (size_t q = 0; q < v.size(); q++) w += f[q] * v[q]; return w; };
    if (!solver.solve(f, u0, 1e-5, steps, c)) { out.error = stopped(c) ? "Stopped" : "Could not work it out"; return out; }
    const double full = work(u0);
    u = u0;
    std::vector<float> x(n), stiff(n);
    const float start = (share * n - kept) / std::max(1, n - kept);
    for (int e = 0; e < n; e++) x[e] = stays[e] ? 1 : start;
    if (!carve(solver, whole.stiff, R.cellElem, f, stays, share * n, x, u, out.rounds, out.error, p, c)) return out;
    // cut it clean: the best cubes up to the share asked for, and see how that part does
    const std::vector<char> on = bestCubes(x, stays, (size_t)std::max(0.0f, share * n - kept), out.keep);
    int left = 0;
    for (int e = 0; e < n; e++) { left += on[e]; stiff[e] = whole.stiff[e] * (on[e] ? 1.0f : 1e-4f); }
    out.share = (float)left / n;
    solver.setStiff(stiff);
    if (!solver.solve(f, u, 1e-4, steps, c)) { out.error = stopped(c) ? "Stopped" : "Could not work it out"; return out; }
    out.softer = (float)(work(u) / full);
    out.safety = cubeSafety(R, solver, u, on, R.nodeHeld);
    out.ok = true;
    set(p, 1);
    return out;
}

}  // namespace fea
