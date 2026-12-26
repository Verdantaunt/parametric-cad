// Contact and screws (see Contact.h).
#include "Contact.h"

#include <raymath.h>

#include <algorithm>
#include <cmath>

namespace fea {

namespace {

double feel(const std::vector<Tie::End>& ends, const Vec& u) {
    double e = 0;
    for (const Tie::End& q : ends) { const double* v = &u[(size_t)q.node * 3]; e += q.g.x * v[0] + q.g.y * v[1] + q.g.z * v[2]; }
    return e;
}
void pullOn(const std::vector<Tie::End>& ends, double force, Vec& f) {
    for (const Tie::End& q : ends) { double* v = &f[(size_t)q.node * 3]; v[0] += force * q.g.x; v[1] += force * q.g.y; v[2] += force * q.g.z; }
}

struct State { bool shut = true; double drag = 0; int turns = 0; };   // drag: stiffness along the surface, N/mm

// One go at it: `fixed` = the screws pull with exactly what they are tightened with
bool settleOnce(GridSolver& solver, const std::vector<Touch>& touches, const std::vector<Bolt>& bolts, const std::vector<Soft>& soft, double softness, const Vec& f, bool fixed,
                const std::vector<double>& rest, std::vector<State>& state, std::vector<char>& taut, Settled& out, int& steps, const std::atomic<bool>* cancel, const std::function<void(float)>& watch) {
    const size_t nt = touches.size();
    std::vector<Vector3> t1(nt), t2(nt);
    for (size_t i = 0; i < nt; i++) { t1[i] = Vector3Normalize(Vector3Perpendicular(touches[i].n)); t2[i] = Vector3CrossProduct(touches[i].n, t1[i]); }
    auto apart = [&](const Vec& u, size_t i) {  // how b moved seen from a
        const Touch& t = touches[i];
        double d[3];
        for (int q = 0; q < 3; q++) d[q] = (t.b < 0 ? 0 : u[(size_t)t.b * 3 + q]) - u[(size_t)t.a * 3 + q];
        return Vector3{(float)d[0], (float)d[1], (float)d[2]};
    };
    auto ends = [&](size_t i, Vector3 d) {
        std::vector<Tie::End> e = {{touches[i].a, Vector3Negate(d)}};
        if (touches[i].b >= 0) e.push_back({touches[i].b, d});
        return e;
    };
    std::vector<double> push(nt, 0.0);
    std::vector<State> used;  // what the last answer was worked out with
    double whole = 0;
    for (double v : f) whole += v * v;
    whole = std::sqrt(whole);
    for (const Bolt& b : bolts) whole += b.tight;
    const int most = 70;
    bool last = false;  // it stands still: once more, exactly
    for (int round = 0;; round++) {
        if (round == most) return false;
        if (cancel && cancel->load()) return false;
        std::vector<Tie> ties;
        Vec load = f;
        for (size_t i = 0; i < nt; i++) {
            if (!state[i].shut) continue;
            const Touch& t = touches[i];
            ties.push_back({t.k, ends(i, t.n)});
            if (t.gap != 0) pullOn(ties.back().ends, -t.k * t.gap, load);  // it only presses once the gap is closed
            if (state[i].drag > 0) { ties.push_back({state[i].drag, ends(i, t1[i])}); ties.push_back({state[i].drag, ends(i, t2[i])}); }
        }
        for (size_t i = 0; i < bolts.size(); i++) {
            const Bolt& b = bolts[i];
            for (const auto& s : b.side) ties.push_back({b.kSide, s});
            if (fixed) pullOn(b.along, -b.tight, load);
            else if (taut[i]) { ties.push_back({b.k, b.along}); pullOn(b.along, -(b.tight - b.k * rest[i]), load); }
        }
        for (const Soft& s : soft)
            for (int d = 0; d < 3; d++) ties.push_back({softness, {{s.node, {d == 0 ? 1.0f : 0.0f, d == 1 ? 1.0f : 0.0f, d == 2 ? 1.0f : 0.0f}}}});
        used = state;
        solver.setTies(ties);
        out.outer.assign(f.size(), 0.0);
        for (size_t q = 0; q < f.size(); q++) out.outer[q] = load[q] - f[q];
        solver.project(load);
        if (!solver.solve(load, out.u, last ? 1e-6 : 1e-4, steps, cancel)) return false;
        out.rounds++;
        for (const Tie& t : ties) pullOn(t.ends, -t.k * feel(t.ends, out.u), out.outer);

        int changed = 0;
        double moved = 0, sum = 0;
        for (size_t i = 0; i < nt; i++) {
            const Touch& t = touches[i];
            const Vector3 d = apart(out.u, i);
            const double open = t.gap + Vector3DotProduct(d, t.n);
            State& s = state[i];
            const double was = push[i];
            push[i] = open < 0 ? -open * t.k : 0;
            const bool shut = open < 0;
            if (shut != s.shut && (s.turns < 6 || push[i] > 1e-3 * whole)) {
                changed += s.turns < 6 && (push[i] > 1e-5 * whole || !shut);
                s.shut = shut;
                s.turns++;
                s.drag = shut && t.grip > 0 ? t.k : 0;
            } else if (s.shut && t.grip > 0) {
                const double slid = Vector3Length(Vector3Subtract(d, Vector3Scale(t.n, Vector3DotProduct(d, t.n))));
                const double can = t.grip * push[i], held = s.drag * slid;
                double next = slid * t.k > can ? can / std::max(slid, 1e-12) : t.k;
                moved += std::fabs(next - s.drag) * slid;
                // it slides further every time when nothing stops it: get there faster
                if (round > 12 && held > can) next *= std::pow(can / held, round > 24 ? 6.0 : 2.0);
                s.drag = std::max(next, t.k * 1e-9);
            }
            moved += std::fabs(push[i] - was);
            sum += push[i];
        }
        for (size_t i = 0; i < bolts.size() && !fixed; i++) {
            const bool now = bolts[i].bothWays || bolts[i].tight + bolts[i].k * (feel(bolts[i].along, out.u) - rest[i]) > 0;
            if (now != (taut[i] != 0)) { taut[i] = now; changed++; }
        }
        if (watch) watch(std::min(0.95f, (round + 1) / 12.0f));
        if (last && !changed) break;
        last = !changed && round && moved <= 4e-3 * std::max(sum, 1e-9);
    }
    // what they do now
    out.push.assign(nt, 0.0);
    out.force.assign(nt, {0, 0, 0});
    for (size_t i = 0; i < nt; i++) {
        const Touch& t = touches[i];
        const Vector3 d = apart(out.u, i);
        const float along = Vector3DotProduct(d, t.n);
        if (!used[i].shut) continue;
        out.push[i] = -(t.gap + along) * t.k;  // (a hair under 0 where it is just about to let go)
        out.force[i] = Vector3Add(Vector3Scale(t.n, (float)-out.push[i]), Vector3Scale(Vector3Subtract(d, Vector3Scale(t.n, along)), (float)used[i].drag));
    }
    return true;
}

}  // namespace

Settled settle(GridSolver& solver, const std::vector<Touch>& touches, const std::vector<Bolt>& bolts, const std::vector<Soft>& soft, double softness, const Vec& f, int& steps,
               const std::atomic<bool>* cancel, const std::function<void(float)>& watch) {
    Settled out;
    out.u.assign(solver.size(), 0.0);
    std::vector<State> state(touches.size());
    for (size_t i = 0; i < touches.size(); i++) state[i].drag = touches[i].grip > 0 ? touches[i].k : 0;
    std::vector<char> taut(bolts.size(), 1);
    std::vector<double> rest(bolts.size(), 0.0);  // how long each screw is once it is tightened
    bool tight = false;
    for (const Bolt& b : bolts) tight |= b.tight > 0;
    if (tight) {
        if (!settleOnce(solver, touches, bolts, soft, softness, Vec(f.size(), 0.0), true, rest, state, taut, out, steps, cancel, {})) return out;
        for (size_t i = 0; i < bolts.size(); i++) rest[i] = feel(bolts[i].along, out.u);
        for (State& s : state) s.turns = 0;
    }
    if (!settleOnce(solver, touches, bolts, soft, softness, f, false, rest, state, taut, out, steps, cancel, watch)) return out;
    for (size_t i = 0; i < bolts.size(); i++) {
        const Bolt& b = bolts[i];
        out.pull.push_back(taut[i] ? b.tight + b.k * (feel(b.along, out.u) - rest[i]) : 0);
        Vector3 across = {0, 0, 0};
        for (const auto& s : b.side) {
            Vector3 way = {0, 0, 0};  // on the part under the head, which comes first
            for (const Tie::End& e : s) if (Vector3DotProduct(e.g, s.front().g) > 0) way = Vector3Add(way, e.g);
            across = Vector3Add(across, Vector3Scale(way, (float)(-b.kSide * feel(s, out.u))));
        }
        out.side.push_back(across);
    }
    for (const Soft& s : soft) out.soft.push_back(Vector3Scale({(float)out.u[(size_t)s.node * 3], (float)out.u[(size_t)s.node * 3 + 1], (float)out.u[(size_t)s.node * 3 + 2]}, (float)-softness));
    out.ok = true;
    return out;
}

}  // namespace fea
