// Checks of what a stress study can do beside glued parts and one set of loads: load cases, parts that lean and
// slide (contact), screws, and the drop test. Held up against answers from textbooks.
#include "Check.h"
#include "Document.h"
#include "Studies.h"
#include "StressStudy.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}
bool about(double got, double want, double share) { return std::fabs(got - want) <= std::fabs(want) * share; }

std::vector<Triangle3> box(Vector3 lo, Vector3 hi) {
    std::vector<Triangle3> out;
    const float a[3] = {lo.x, lo.y, lo.z}, b[3] = {hi.x, hi.y, hi.z};
    for (int d = 0; d < 3; d++)
        for (int far = 0; far < 2; far++) {
            const int u = (d + 1) % 3, v = (d + 2) % 3;
            auto at = [&](bool x, bool y) {
                float p[3];
                p[d] = far ? b[d] : a[d];
                p[u] = x ? b[u] : a[u];
                p[v] = y ? b[v] : a[v];
                return Vector3{p[0], p[1], p[2]};
            };
            Vector3 n = {0, 0, 0};
            (d == 0 ? n.x : d == 1 ? n.y : n.z) = far ? 1.0f : -1.0f;
            Vector3 q[4] = {at(0, 0), at(1, 0), at(1, 1), at(0, 1)};
            if (!far) std::swap(q[1], q[3]);
            out.push_back({q[0], q[1], q[2], n});
            out.push_back({q[0], q[2], q[3], n});
        }
    return out;
}

void loadCases() {
    using namespace study;
    char buf[320];
    // a bar held at one end: 10 N down on the other end and 40 N along it
    Document doc;
    const std::vector<Triangle3> tris = box({0, 0, 0}, {100, 10, 10});
    StressStudy& s = doc.stress;
    s.body = 1;
    s.detail = 0;
    s.layers = 0;
    s.holds = {{0, {{{0, 5, 5}, {-1, 0, 0}}}}};
    s.loads = {{0, {{{100, 5, 5}, {1, 0, 0}}}, 10, 2}, {0, {{{100, 5, 5}, {1, 0, 0}}}, 40, 1}};
    addCase(s);
    bool ok = s.cases.size() == 2 && s.caseAt == 1 && s.loads[0].amount == 10;
    s.loads[0].amount = 30;
    s.loads[1].amount = 0;
    s.weight = true;
    addCase(s);
    s.loads[0].amount = 0;
    s.weight = false;
    s = openCase(s, 0);
    ok = ok && s.loads[0].amount == 10 && s.loads[1].amount == 40 && !s.weight && anyWeight(s);
    Document back;
    std::string err;
    ok = ok && loadDocument(saveDocument(doc), back, err) && saveDocument(back) == saveDocument(doc);
    const StressStudy& t = back.stress;
    ok = ok && t.cases.size() == 3 && openCase(t, 1).loads[0].amount == 30 && openCase(t, 1).weight && openCase(t, 2).loads[0].amount == 0;
    std::vector<fea::Tried> tried;
    if (ok) {
        const Found found = findFaces(tris, 0, tris.size(), back.stress);
        fea::Result r = fea::solve(makeSetup(t, found, tris, 0, tris.size()));
        tried = tryCases(t, r);
        for (int c = 0; c < 3 && r.ok; c++) {  // the short answer is the same as opening the case
            fea::combine(r, amounts(openCase(t, c)));
            ok = ok && about(r.maxStress, tried[c].stress, 1e-4) && about(r.safety, tried[c].safety, 1e-4) && about(r.maxDisp, tried[c].disp, 1e-4);
        }
        ok = ok && r.ok && about(tried[0].stress, 6.4, 0.15) && about(tried[1].disp, 3 * 1.143, 0.08) && tried[2].stress < 1e-3f && worstCase(tried) == 1;
    }
    StressStudy fewer = t;
    removeCase(fewer, 0);
    ok = ok && fewer.cases.size() == 2 && fewer.caseAt == 0 && fewer.loads[0].amount == 30 && fewer.weight;
    removeCase(fewer, 1);
    ok = ok && fewer.cases.empty() && fewer.loads[0].amount == 30 && fewer.weight;
    std::snprintf(buf, sizeof buf, "safety %.1f, %.1f and %.0f, the worst is found, saved and taken out again %s", tried.size() > 2 ? tried[0].safety : 0, tried.size() > 2 ? tried[1].safety : 0,
                  tried.size() > 2 ? tried[2].safety : 0, err.c_str());
    report(ok, "loads-cases", buf);
}

const fea::Material& pla() { return fea::materials()[0]; }

struct Build {
    fea::Setup s;
    void add(const std::string& name, Vector3 lo, Vector3 hi, const fea::Material& m) {
        const std::vector<Triangle3> t = box(lo, hi);
        s.tris.insert(s.tris.end(), t.begin(), t.end());
        s.parts.push_back({name, m, t.size(), 1});
    }
    std::vector<int> side(int p, Vector3 n) const {  // the flat side of part p that looks along n
        std::vector<int> out;
        size_t from = 0;
        for (int q = 0; q < p; q++) from += s.parts[q].tris;
        for (size_t k = from; k < from + s.parts[p].tris; k++)
            if (Vector3DotProduct(s.tris[k].normal, n) > 0.99f) out.push_back((int)k);
        return out;
    }
    void force(std::vector<int> face, Vector3 dir, float amount) { s.loads.push_back({fea::LoadKind::Force, std::move(face), dir, amount, "Force " + std::to_string(s.loads.size() + 1)}); }
};
fea::Support fixed(std::vector<int> face) { fea::Support q; q.tris = std::move(face); return q; }
fea::Support leans(std::vector<int> face, float grip) { fea::Support q; q.tris = std::move(face); q.lean = true; q.grip = grip; return q; }

const Vector3 L = {-1, 0, 0}, R = {1, 0, 0}, down = {0, -1, 0}, up = {0, 1, 0};

void contact() {
    char buf[320];
    // --- a block that only stands on another: pressed it is as if they were glued, pulled it lets go ---
    Build b;
    b.add("Base", {0, 0, 0}, {40, 10, 40}, pla());
    b.add("Block", {10, 10, 10}, {30, 40, 30}, pla());
    b.s.supports = {fixed(b.side(0, down))};
    b.s.targetElements = 6000;
    b.force(b.side(1, up), down, 400);
    b.s.meet = fea::Meet::Slides;
    fea::Result r = fea::solve(b.s);
    const std::string wrong = r.error;
    const float press = r.joints.empty() ? 0 : r.joints[0].force.y, area = r.joints.empty() ? 0 : r.joints[0].area;
    fea::Setup glued = b.s;
    glued.meet = fea::Meet::Glued;
    const fea::Result g = fea::solve(glued);
    bool ok = r.ok && g.ok && about(press, -400, 0.002) && about(area, 400, 0.02) && r.joints[0].open < 0.01f && about(r.maxDisp, g.maxDisp, 0.05) && about(r.reactions[0].y, 400, 0.002);
    std::snprintf(buf, sizeof buf, "%.1f N goes through %.0f mm2 (want -400, 400), moves %.4f mm (glued %.4f), %d steps %s", press, area, r.maxDisp, g.maxDisp, r.iterations, wrong.c_str());
    report(ok, "contact-press", buf);
    b.s.loads[0].dir = up;
    r = fea::solve(b.s);
    report(!r.ok && r.error.find("Block can slide") == 0, "contact-lets-go", r.ok ? "a block that is lifted off was not noticed" : "refused: " + r.error);

    // --- friction: 400 N down and 0.3 hold a push of 100 N sideways, but not one of 140 N ---
    b.s.meet = fea::Meet::Leans;
    b.s.loads[0].dir = down;
    b.force(b.side(1, R), R, 100);
    b.s.loads[1].tris = b.side(1, down);  // (low down, so it does not tip)
    r = fea::solve(b.s);
    ok = r.ok && about(r.joints[0].force.x, 100, 0.01) && about(r.reactions[0].x, -100, 0.01);
    const std::string held = r.ok ? "(" + std::to_string(r.joints[0].force.x) + ", " + std::to_string(r.reactions[0].x) + ")" : r.error;
    b.s.loads[1].amount = 140;
    r = fea::solve(b.s);
    ok = ok && !r.ok && r.error.find("Block can slide") == 0;
    std::snprintf(buf, sizeof buf, "100 N stays put, 140 N: %s %s", r.ok ? "stays too" : r.error.c_str(), held.c_str());
    report(ok, "contact-friction", buf);

    // --- two strips on top of each other, pushed on the upper one: they share the load and slide along each other ---
    Build q;
    q.add("Lower", {0, 0, 0}, {100, 3, 12}, pla());
    q.add("Upper", {0, 3, 0}, {100, 6, 12}, pla());
    std::vector<int> ends = q.side(0, L), two = q.side(1, L);
    ends.insert(ends.end(), two.begin(), two.end());
    q.s.supports = {fixed(ends)};
    q.force(q.side(1, R), down, 1);
    q.s.targetElements = 5000;
    q.s.meet = fea::Meet::Slides;
    r = fea::solve(q.s);
    const double one = 1e6 / (3 * 3500 * (12 * 27 / 12.0));
    ok = r.ok && about(r.maxDisp, one / 2, 0.06);
    std::snprintf(buf, sizeof buf, "tip %.3f mm (want %.3f, one strip %.3f, glued %.3f), %d steps %s", r.maxDisp, one / 2, one, one / 8, r.iterations, r.error.c_str());
    report(ok, "contact-strips-slide", buf);

    // --- a gap that has to close first: a strip 0.4 mm above a stop under its end ---
    Build w;
    w.add("Strip", {0, 0, 0}, {100, 4, 12}, pla());
    w.add("Stop", {90, -10.4f, 0}, {100, -0.4f, 12}, pla());
    w.s.supports = {fixed(w.side(0, L)), fixed(w.side(1, down))};
    w.force(w.side(0, R), down, 5);
    w.s.targetElements = 5000;
    w.s.meet = fea::Meet::Slides;
    r = fea::solve(w.s);
    const double free1 = 5e6 / (3 * 3500 * (12 * 64 / 12.0));
    const float carries = r.ok && r.reactions.size() > 1 ? r.reactions[1].y : 0;
    std::snprintf(buf, sizeof buf, "free it bends %.2f mm; with the stop the tip goes %.2f mm and the stop carries %.2f N (want about %.2f) %s", free1, r.maxDisp, carries, 5 - 2 / free1, r.error.c_str());
    ok = r.ok && r.maxDisp < 0.5f && r.maxDisp > 0.38f && about(carries, 5 - 2 / free1, 0.1);
    report(ok, "contact-gap", buf);

    // --- a tall block that leans on the ground, pushed down off its middle by a third of its width: half of it lifts ---
    Build t;
    t.add("Block", {0, 0, 0}, {60, 60, 20}, pla());
    t.s.supports = {leans(t.side(0, down), 0.5f)};
    t.force(t.side(0, up), down, 300);
    t.force(t.side(0, up), R, 100);  // 300 N down and a tilting moment of 100 x 60 Nmm: 20 mm off the middle
    t.s.targetElements = 5000;
    r = fea::solve(t.s);
    const float lift = r.ok && r.lifted.size() ? r.lifted[0] : 0;
    ok = r.ok && lift > 0.3f && lift < 0.6f && about(r.reactions[0].y, 300, 0.005) && about(r.reactions[0].x, -100, 0.02);
    std::snprintf(buf, sizeof buf, "%.0f%% lifts off (want about 50), pushes back %.1f and %.1f N, %d steps %s", lift * 100, r.ok ? r.reactions[0].y : 0, r.ok ? r.reactions[0].x : 0, r.iterations, r.error.c_str());
    report(ok, "contact-lifts", buf);
}

void screws() {
    char buf[320];
    // --- a plate on a wall with one screw in the middle, pulled out at its top edge: it turns about its lower edge ---
    Build b;
    b.add("Plate", {0, 0, 0}, {10, 60, 20}, pla());
    b.s.spots = {{{0, 0, 0}, {0, 0, 20}, {0, 4, 20}, L}, {{0, 0, 0}, {0, 4, 20}, {0, 4, 0}, L}};  // it only touches the wall with a foot, 4 mm high
    b.s.supports = {leans({(int)b.s.tris.size(), (int)b.s.tris.size() + 1}, 0.3f)};
    b.force(b.side(0, up), R, 50);
    b.s.targetElements = 5000;
    fea::Screw q;
    q.name = "Screw 1";
    q.head = {10, 30, 10};
    q.dir = L;
    q.length = 10;
    q.radius = 2;
    q.support = 0;
    b.s.screws = {q};
    fea::Result r = fea::solve(b.s);
    // about the foot: 50 N x 58 mm = pull x 28 mm, a bit more or less with where on it the pressure is
    bool ok = r.ok && about(r.screws[0].pull, 103.6, 0.08) && about(r.reactions[0].x, -50, 0.02);
    std::snprintf(buf, sizeof buf, "the screw is pulled by %.1f N (want about 104), %.0f%% of the foot lifts, %d steps %s", r.ok ? r.screws[0].pull : 0, r.ok ? r.lifted[0] * 100 : 0, r.iterations, r.error.c_str());
    report(ok, "screw-prying", buf);
    // tightened harder than the pull: the screw hardly notices
    b.s.supports = {leans(b.side(0, L), 0.3f)};
    b.s.screws[0].tight = 800;
    r = fea::solve(b.s);
    ok = r.ok && r.screws[0].pull > 785 && r.screws[0].pull < 840 && about(r.reactions[0].x, -50, 0.03);
    std::snprintf(buf, sizeof buf, "tightened with 800 N it is pulled by %.0f N, pushes back %.1f, %.0f%% lifts %s", r.ok ? r.screws[0].pull : 0, r.ok ? r.reactions[0].x : 0, r.ok ? r.lifted[0] * 100 : 0, r.error.c_str());
    report(ok, "screw-tight", buf);
    // --- two strips on one screw, pulled apart lengthwise: the screw takes it sideways, or friction does ---
    Build d;
    d.add("Under", {0, 0, 0}, {60, 6, 20}, pla());
    d.add("Over", {40, 6, 0}, {100, 12, 20}, pla());
    d.s.supports = {fixed(d.side(0, L))};
    d.force(d.side(1, R), R, 60);
    d.s.targetElements = 5000;
    d.s.meet = fea::Meet::Slides;
    q.head = {50, 12, 10};
    q.dir = down;
    q.length = 6;
    q.into = 0;
    q.part = 1;
    q.support = -1;
    d.s.screws = {q};
    r = fea::solve(d.s);
    ok = r.ok && about(r.screws[0].side.x, -60, 0.03) && about(r.reactions[0].x, -60, 0.01) && r.screws[0].takes > 100;
    std::snprintf(buf, sizeof buf, "pushed sideways with %.1f N (want -60), pulled by %.1f N, thread takes about %.0f N, %d steps %s", r.ok ? r.screws[0].side.x : 0, r.ok ? r.screws[0].pull : 0, r.ok ? r.screws[0].takes : 0, r.iterations, r.error.c_str());
    report(ok, "screw-shear", buf);
    d.s.loads[0].dir = {0, 0, 1};  // sideways on the end: one screw without friction is a hinge
    r = fea::solve(d.s);
    const std::string turns = r.error;
    ok = !r.ok && turns.find("Over can slide") == 0;
    d.s.meet = fea::Meet::Leans;  // ... and with friction and a tight screw it holds
    d.s.screws[0].tight = 1000;
    d.s.loads[0].amount = 15;
    r = fea::solve(d.s);
    ok = ok && r.ok && about(r.reactions[0].z, -15, 0.02);
    report(ok, "screw-turns", "loose: " + (turns.empty() ? "holds" : turns) + ". Tightened: " + (r.ok ? "holds" : r.error));
}

}  // namespace

int checkLoads() {
    s_failures = 0;
    loadCases();
    contact();
    screws();
    return s_failures;
}
