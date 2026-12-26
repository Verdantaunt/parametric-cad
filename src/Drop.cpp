// Drop test (see Studies.h): the part falls on a hard floor, and is followed in tiny steps of time while it squeezes
// together and springs back. Every corner of the cubes carries its share of the weight, the cubes push back as in the
// stress study, and the floor pushes on every corner that is under it and never pulls. Units: N, mm, tonnes, seconds.
#include "Studies.h"

#include <raymath.h>

#include <algorithm>
#include <cmath>

namespace fea {

double speedFrom(double height) { return std::sqrt(2 * 9810.0 * std::max(0.0, height)); }

Vector3 weightMiddle(const Result& R) {
    double sum = 0, at[3] = {0, 0, 0};
    if (!R.grid) return {0, 0, 0};
    for (int e = 0; e < R.grid->elements(); e++) {
        const double m = R.parts[R.elemPart[e]].density * R.plastic[e];
        const Vector3 p = Vector3Lerp(R.nodeAt[R.elemNode[(size_t)e * 8]], R.nodeAt[R.elemNode[(size_t)e * 8 + 7]], 0.5f);
        sum += m;
        at[0] += m * p.x; at[1] += m * p.y; at[2] += m * p.z;
    }
    if (sum <= 0) return {0, 0, 0};
    return {(float)(at[0] / sum), (float)(at[1] / sum), (float)(at[2] / sum)};
}

Drop drop(Result& R, Vector3 way, float height, Progress p, Cancel c) {
    Drop out;
    if (!R.ok || !R.grid) { out.error = "Nothing to drop"; return out; }
    if (height <= 0 || Vector3Length(way) < 1e-6f) { out.error = "Drop it from higher up"; return out; }
    way = Vector3Normalize(way);
    const GridSolver solver(*R.grid);
    const Grid& g = solver.grid();
    const size_t nodes = g.nodes, N = nodes * 3, corners = R.nodeAt.size();
    const double d[3] = {way.x, way.y, way.z}, speed = speedFrom(height);
    out.speed = (float)(speed / 1000);

    // What every corner weighs, how hard the floor pushes back there, and how short the steps have to be: no wave may
    // run through a cube in one step
    Vec mass(nodes, 0.0), floor(nodes, 0.0);
    double whole = 0, fastest = 0;
    std::vector<double> firm;  // per material: the highest eigenvalue of its cube
    for (int m = 0; m < (g.elemMix.empty() ? 1 : (int)g.mix.size()); m++) {
        const Brick b(g.elemMix.empty() ? g.E : g.mix[m].E, g.elemMix.empty() ? g.nu : g.mix[m].nu, g.h);
        Vec w, V;
        eigenSymmetric(24, Vec(&b.K[0][0], &b.K[0][0] + 576), w, V);
        firm.push_back(w.back());
    }
    for (int e = 0; e < g.elements(); e++) {
        const int mix = g.elemMix.empty() ? 0 : g.elemMix[e];
        const double m = R.parts[R.elemPart[e]].density * 1e-9 * g.h * g.h * g.h * R.plastic[e] / 8;
        const double k = (g.elemMix.empty() ? g.E : g.mix[mix].E) * g.stiff[e] * g.h / 2;
        whole += m * 8;
        fastest = std::max(fastest, firm[mix] * g.stiff[e] / m);
        for (int a = 0; a < 8; a++) { mass[g.elemNode[(size_t)e * 8 + a]] += m; floor[g.elemNode[(size_t)e * 8 + a]] += k; }
    }
    double knock = 0;
    for (size_t n = 0; n < nodes; n++) knock = std::max(knock, floor[n] / mass[n]);
    const double top = std::sqrt(fastest + knock), calm = 0.06;  // calm: how much of the shortest, unreal waves is damped away
    const double dt = 0.9 * 2 / top * (std::sqrt(1 + calm * calm) - calm), damp = 2 * calm / top;

    Vec low(nodes);  // how far above the floor each corner starts
    double lowest = -1e300;
    std::vector<Vector3> at(nodes);
    for (size_t k = 0; k < corners; k++) at[R.cornerNode[k]] = R.nodeAt[k];
    for (size_t n = 0; n < nodes; n++) { low[n] = at[n].x * d[0] + at[n].y * d[1] + at[n].z * d[2]; lowest = std::max(lowest, low[n]); }
    for (double& v : low) v = lowest - v;
    for (double& v : low) if (v < g.h * 1e-3) v = 0;

    Vec u(N, 0.0), v(N), x(N), f(N);
    for (size_t q = 0; q < N; q++) v[q] = speed * d[q % 3];
    std::vector<char> touched(nodes, 0);
    Vec cubes(corners, 0.0);
    for (size_t q = 0; q < R.elemNode.size(); q++) cubes[R.elemNode[q]] += R.fill[q / 8];
    std::vector<float> now(corners * 6), worst(corners * 6, 0.0f), use(corners, 0.0f);
    Vec sum(corners * 6);
    std::vector<double> worstU(N, 0.0);
    // the push is counted over the time a wave needs for three cubes: the grid can't tell anything shorter
    const double wave = std::sqrt((g.elemMix.empty() ? g.E : g.mix[0].E) / (R.parts[0].density * 1e-9));
    std::vector<double> lately((size_t)std::max(1.0, std::round(3 * g.h / wave / dt)), 0.0);
    double latelySum = 0;
    double most = 0, mostBend = 0, last = 0, land[3] = {0, 0, 0}, wide = 0;
    const Vector3 middle = weightMiddle(R);

    // the movement without the falling and turning of the part as a whole
    double turn[3][3] = {};  // its inertia about the middle
    for (size_t n = 0; n < nodes; n++) {
        const Vector3 r = Vector3Subtract(at[n], middle);
        const double q[3] = {r.x, r.y, r.z}, l2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) turn[i][j] += mass[n] * ((i == j ? l2 : 0) - q[i] * q[j]);
    }
    auto bendOnly = [&](Vec& w) {
        double go[3] = {}, L[3] = {};
        for (size_t q = 0; q < N; q++) go[q % 3] += mass[q / 3] * w[q] / whole;
        for (size_t n = 0; n < nodes; n++) {
            const Vector3 r = Vector3Subtract(at[n], middle);
            const double m = mass[n], a = w[n * 3] - go[0], b = w[n * 3 + 1] - go[1], e = w[n * 3 + 2] - go[2];
            L[0] += m * (r.y * e - r.z * b); L[1] += m * (r.z * a - r.x * e); L[2] += m * (r.x * b - r.y * a);
        }
        const auto& T = turn;
        auto det = [](double a, double b, double c0, double d0, double e, double f0, double g0, double h, double i) { return a * (e * i - f0 * h) - b * (d0 * i - f0 * g0) + c0 * (d0 * h - e * g0); };
        const double D = det(T[0][0], T[0][1], T[0][2], T[1][0], T[1][1], T[1][2], T[2][0], T[2][1], T[2][2]);
        const double wx = det(L[0], T[0][1], T[0][2], L[1], T[1][1], T[1][2], L[2], T[2][1], T[2][2]) / D;
        const double wy = det(T[0][0], L[0], T[0][2], T[1][0], L[1], T[1][2], T[2][0], L[2], T[2][2]) / D;
        const double wz = det(T[0][0], T[0][1], L[0], T[1][0], T[1][1], L[1], T[2][0], T[2][1], L[2]) / D;
        double far = 0;
        for (size_t n = 0; n < nodes; n++) {
            const Vector3 r = Vector3Subtract(at[n], middle);
            w[n * 3] -= go[0] + wy * r.z - wz * r.y;
            w[n * 3 + 1] -= go[1] + wz * r.x - wx * r.z;
            w[n * 3 + 2] -= go[2] + wx * r.y - wy * r.x;
            far = std::max(far, w[n * 3] * w[n * 3] + w[n * 3 + 1] * w[n * 3 + 1] + w[n * 3 + 2] * w[n * 3 + 2]);
        }
        return std::sqrt(far);
    };
    // the hardest each corner has been strained so far
    auto look = [&] {
        std::fill(sum.begin(), sum.end(), 0.0);
        solver.overCubes([&](int first, int end) {
            for (int e = first; e < end; e++) {
                const int* en = &g.elemNode[(size_t)e * 8];
                const int* ec = &R.elemNode[(size_t)e * 8];
                const Brick& b = solver.brickOf(e);
                double ue[24];
                for (int i = 0; i < 24; i++) ue[i] = u[(size_t)en[i / 3] * 3 + i % 3];
                for (int a = 0; a < 8; a++)
                    for (int i = 0; i < 6; i++) {
                        double s = 0;
                        for (int j = 0; j < 24; j++) s += b.corner[a][i][j] * ue[j];
                        sum[(size_t)ec[a] * 6 + i] += s * R.fill[e];
                    }
            }
        });
        for (size_t q = 0; q < now.size(); q++) now[q] = (float)(sum[q] / cubes[q / 6]);
        pullIn(R, now);
        for (size_t n = 0; n < corners; n++) {
            const float* q = &now[n * 6];
            const PartAnswer& P = R.parts[R.cornerPart[n]];
            const float mises = std::sqrt(std::max(0.0f, 0.5f * ((q[0] - q[1]) * (q[0] - q[1]) + (q[1] - q[2]) * (q[1] - q[2]) + (q[2] - q[0]) * (q[2] - q[0])) + 3 * (q[3] * q[3] + q[4] * q[4] + q[5] * q[5])));
            const float share = std::max(mises / P.yield, P.layerYield > 0 ? layerPull(q, R.layers) / P.layerYield : 0.0f);
            if (share <= use[n]) continue;
            use[n] = share;
            std::copy(q, q + 6, &worst[n * 6]);
        }
    };

    constexpr int kMost = 80000, kLook = 4;
    int quiet = 0, step = 0;
    double fall = 1;
    for (; step < kMost; step++) {
        if (step % 16 == 0) {
            if (c && c->load()) { out.error = "Stopped"; return out; }
            if (p) p->store((float)std::clamp((1 - fall) / 2, 0.0, 0.98));
        }
        for (size_t q = 0; q < N; q++) x[q] = u[q] + damp * v[q];
        solver.apply(x, f);
        double push = 0, where[3] = {0, 0, 0};
        int down = 0;
        for (size_t n = 0; n < nodes; n++) {
            const double under = u[n * 3] * d[0] + u[n * 3 + 1] * d[1] + u[n * 3 + 2] * d[2] - low[n];
            if (under <= 0) continue;
            const double k = floor[n] * under;
            for (int i = 0; i < 3; i++) f[n * 3 + i] += k * d[i];
            push += k;
            where[0] += k * at[n].x; where[1] += k * at[n].y; where[2] += k * at[n].z;
            touched[n] = 1;
            down++;
        }
        latelySum += push - lately[step % lately.size()];
        lately[step % lately.size()] = push;
        if (const double mean = latelySum / lately.size(); push > 0 && mean > most) {
            most = mean;
            wide = down * g.h * g.h;
            for (int i = 0; i < 3; i++) land[i] = where[i] / push;
        }
        double sink = 0;
        for (size_t q = 0; q < N; q++) {
            v[q] += dt * (9810.0 * d[q % 3] - f[q] / mass[q / 3]);
            u[q] += dt * v[q];
            sink += mass[q / 3] * v[q] * d[q % 3];
        }
        fall = std::min(fall, sink / whole / speed);
        if (step % kLook == kLook - 1) look();
        if (step % (kLook * 8) == 0) {
            Vec w = u;
            if (const double b = bendOnly(w); b > mostBend) { mostBend = b; worstU = std::move(w); }
        }
        // off the floor again, and a while longer: it still shakes
        if (push > 0) { quiet = 0; last = (step + 1) * dt; }
        else if (sink < 0 && ++quiet > 20 && quiet * dt > last * 0.3) break;
    }
    if (!std::isfinite(most) || !std::isfinite(mostBend)) { out.error = "Could not work it out: try other cubes"; return out; }
    out.time = (float)(last * 1000);
    out.force = (float)most;
    out.g = (float)(most / whole / 9810);
    out.at = {(float)land[0], (float)land[1], (float)land[2]};
    out.steps = step;
    out.slow = step >= kMost;

    // Where it lands the plastic is squeezed flat, which takes the sting out of a sharp corner: about as much of it as it
    // takes to swallow the fall. That dent, as much again round it, and what touches the floor do not count for the weakest spot.
    float weak = 1e30f;
    for (const PartAnswer& P : R.parts) if (P.elements) weak = std::min(weak, P.yield);
    const double crushed = 0.5 * whole * speed * speed / weak;
    const double corner = std::cbrt(3 * crushed);  // a corner is squeezed this far, something flat much less
    out.dent = most / std::max(1e-9, wide) < weak ? 0.0f : (float)(wide < 2 * corner * corner ? corner : crushed / wide);
    const std::vector<char> ring = [&] {
        std::vector<char> on(corners, 0);
        for (size_t n = 0; n < corners; n++) on[n] = touched[R.cornerNode[n]];
        return on;
    }();
    std::vector<Vector3> base;
    if (out.dent * 2 > g.h) for (size_t n = 0; n < nodes; n++) if (touched[n]) base.push_back(at[n]);
    for (size_t n = 0; n < corners; n++) {
        bool in = ring[n];
        for (int q = 0; q < 26 && !in; q++) if (const int o = R.nodeNext[n * 26 + q]; o >= 0) in = ring[o];
        for (size_t q = 0; q < base.size() && !in; q++) in = Vector3Distance(base[q], R.nodeAt[n]) < out.dent * 2;
        R.nodeHeld[n] = in;
    }
    Result::Unit unit;
    unit.stress = std::move(worst);
    unit.disp.resize(corners * 3);
    for (size_t n = 0; n < corners; n++) for (int i = 0; i < 3; i++) unit.disp[n * 3 + i] = (float)worstU[(size_t)R.cornerNode[n] * 3 + i];
    R.units.assign(1, std::move(unit));
    R.whole = true;
    combine(R, {1});
    out.ok = true;
    if (p) p->store(1);
    return out;
}

}  // namespace fea
