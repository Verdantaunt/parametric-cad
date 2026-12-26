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

// Which way a screw goes, found from the hole that was clicked; and that everything new survives being saved.
void clicked() {
    char buf[320];
    // an L: a plate against a wall with a hole through it, and a shelf that sticks out the other way
    std::vector<Triangle3> tris;
    auto add = [&](const std::vector<Triangle3>& t) { tris.insert(tris.end(), t.begin(), t.end()); };
    auto tube = [&](float r, float z0, float z1, bool inside) {
        std::vector<Triangle3> out;
        for (int k = 0; k < 32; k++) {
            const float a = k * 2 * PI / 32, b = (k + 1) * 2 * PI / 32, m = (a + b) / 2, way = inside ? -1.0f : 1.0f;
            auto at = [&](float v, float z) { return Vector3{r * std::cos(v), r * std::sin(v), z}; };
            const Vector3 n = {way * std::cos(m), way * std::sin(m), 0};
            out.push_back({at(a, z0), at(b, z0), at(b, z1), n});
            out.push_back({at(a, z0), at(b, z1), at(a, z1), n});
        }
        return out;
    };
    add(tube(2, 0, 6, true));
    const std::vector<int> hole = [] { std::vector<int> all; for (int k = 0; k < 64; k++) all.push_back(k); return all; }();
    add(box({-10, 10, 0}, {10, 16, 50}));  // (the shelf reaches out along +z)
    const size_t mine = tris.size();
    StressHold h;
    h.kind = 3;
    h.tight = 100;
    fea::Screw q;
    std::string wrong = study::findScrew(tris, {{1, "L", 0, 0, mine}}, 0, hole, h, q);
    bool ok = wrong.empty() && q.dir.z < -0.99f && about(q.head.z, 6, 0.01) && about(q.length, 6, 0.01) && about(q.radius, 2, 0.03) && q.into < 0 && q.tight == 100;
    h.turned = true;
    ok = ok && study::findScrew(tris, {{1, "L", 0, 0, mine}}, 0, hole, h, q).empty() && q.dir.z > 0.99f && std::fabs(q.head.z) < 0.01f;
    h.turned = false;
    // a block behind it at the other end: that is what the screw goes into
    add(box({-10, -10, 6}, {10, 9, 20}));
    ok = ok && study::findScrew(tris, {{1, "L", 0, 0, mine}, {2, "Block", 0, mine, tris.size()}}, 0, hole, h, q).empty() && q.dir.z > 0.99f && q.into == 1;
    const std::vector<Triangle3> shaft = tube(2, 0, 6, false);
    wrong = study::findScrew(shaft, {{1, "Pin", 0, 0, shaft.size()}}, 0, hole, h, q);
    const std::vector<Triangle3> flat = box({0, 0, 0}, {5, 5, 5});
    const std::string flatWrong = study::findScrew(flat, {{1, "Box", 0, 0, flat.size()}}, 0, {0, 1}, h, q);
    ok = ok && !wrong.empty() && !flatWrong.empty();
    std::snprintf(buf, sizeof buf, "on a shaft: %s; on a flat face: %s", wrong.c_str(), flatWrong.c_str());
    report(ok, "screw-found", buf);

    Document doc, back;
    StressStudy& s = doc.stress;
    s.body = 1;
    s.kind = 5;
    s.touch = 1;
    s.grip = 0.45f;
    s.touches = {{1, 2, 2}};
    s.holds = {{3, {{{1, 2, 3}, {0, 0, 1}}}}, {2, {{{4, 5, 6}, {0, 1, 0}}}}};
    s.holds[0].tight = 250;
    s.holds[0].turned = true;
    s.dropHigh = 1500;
    s.dropOn = 6;
    s.dropSpot = {{7, 8, 9}, {0, 0, -1}, 1, 3};
    std::string err;
    ok = loadDocument(saveDocument(doc), back, err);
    const StressStudy& b = back.stress;
    ok = ok && b.kind == 5 && b.touch == 1 && b.grip == 0.45f && b.touches.size() == 1 && b.touches[0].how == 2 && b.holds.size() == 2 && b.holds[0].kind == 3 && b.holds[0].tight == 250 && b.holds[0].turned &&
         b.holds[1].kind == 2 && !b.holds[1].turned && b.dropHigh == 1500 && b.dropOn == 6 && b.dropSpot.p.y == 8 && b.dropSpot.body == 3;
    Document plain;  // and a design without a study says nothing about it
    ok = ok && saveDocument(plain).find("\"drop\"") == std::string::npos && saveDocument(plain).find("\"stress\"") == std::string::npos;
    report(ok, "loads-saved", err);
}

// Falls on a hard floor.
void drops() {
    char buf[320];
    const Vector3 down = {0, -1, 0};
    // A rod on its end: a wave of stress runs up and back down again, sqrt(E x density) times the speed. Then it's off.
    {
        fea::Setup s;
        s.tris = box({0, 0, 0}, {10, 100, 10});
        s.material.nu = 0;  // the textbook's rod doesn't get thicker when it's pressed
        s.free = true;
        s.targetElements = 5000;
        fea::Result r = fea::solve(s);
        const fea::Drop d = fea::drop(r, down, 1000);
        const double E = 3500, rho = 1.24e-9, v = fea::speedFrom(1000), want = std::sqrt(E * rho) * v, ms = 2 * 100 / std::sqrt(E / rho) * 1000;
        const float mid = r.ok ? fea::sampleAt(r, {10, 50, 5}, {1, 0, 0}).stress : 0;
        const bool ok = d.ok && about(v, 4429, 0.001) && about(mid, want, 0.12) && about(d.time, ms, 0.08) && about(d.force, want * 100, 0.12);
        std::snprintf(buf, sizeof buf, "%.2f MPa halfway up (want %.2f), %.3f ms on the floor (want %.3f), %.0f N (want %.0f), %.0f g, %d steps %s", mid, want, d.time, ms, d.force, want * 100, d.g, d.steps, (r.error + d.error).c_str());
        report(ok, "drop-rod", buf);
        fea::Result r4 = fea::solve(s);
        const fea::Drop d4 = fea::drop(r4, down, 4000);
        std::snprintf(buf, sizeof buf, "four times as high: %.3f times the stress (want 2)", r4.maxStress / std::max(1e-6f, r.maxStress));
        report(d4.ok && about(r4.maxStress, 2 * r.maxStress, 0.01), "drop-higher", buf);
    }
    // A heavy block on a slender leg: a weight on a spring, F = speed x sqrt(k m). The wave in the leg may come on top.
    {
        fea::Setup s;
        std::vector<Triangle3> leg = box({11, 0, 11}, {19, 40, 19}), block = box({0, 40, 0}, {30, 70, 30});
        s.tris = leg;
        s.tris.insert(s.tris.end(), block.begin(), block.end());
        const fea::Material pla = {"PLA", 3500, 0.36f, 45, 1.24f}, steel = {"Steel", 210000, 0.3f, 235, 7.85f};
        s.parts = {{"Leg", pla, leg.size(), 1, 0}, {"Block", steel, block.size(), 1, 0}};
        s.free = true;
        s.targetElements = 5000;
        fea::Result r = fea::solve(s);
        const fea::Drop d = fea::drop(r, down, 100);
        const double k = 3500.0 * 64 / 40, m = 27000 * 7.85e-9 + 2560 * 1.24e-9 / 3, F = fea::speedFrom(100) * std::sqrt(k * m), wave = fea::speedFrom(100) * std::sqrt(3500 * 1.24e-9) * 64, ms = PI * std::sqrt(m / k) * 1000;
        const bool ok = d.ok && d.force > F * 0.97 && d.force < (F + wave) * 1.05 && about(d.time, ms, 0.08) && r.parts.size() == 2 && r.parts[0].safety < r.parts[1].safety;
        std::snprintf(buf, sizeof buf, "the floor pushes with %.0f N (want %.0f to %.0f) for %.3f ms (want about %.3f), leg safety %.2f, block %.1f, %d steps %s", d.force, F, F + wave, d.time, ms, r.ok ? r.parts[0].safety : 0, r.ok ? r.parts[1].safety : 0, d.steps, (r.error + d.error).c_str());
        report(ok, "drop-block-on-leg", buf);
    }
    // A cube on its corner: it dents there, and the rest hardly notices
    {
        fea::Setup s;
        s.tris = box({0, 0, 0}, {20, 20, 20});
        s.free = true;
        s.targetElements = 5000;
        fea::Result r = fea::solve(s);
        const Vector3 middle = fea::weightMiddle(r);
        const fea::Drop d = fea::drop(r, Vector3Subtract({0, 0, 0}, middle), 1000);
        const float near = r.ok ? fea::sampleAt(r, {5, 0, 5}, {0, -1, 0}).stress : 0, far = r.ok ? fea::sampleAt(r, {15, 20, 15}, {0, 1, 0}).stress : 0;
        const bool ok = d.ok && Vector3Distance(middle, {10, 10, 10}) < 0.01f && Vector3Length(d.at) < 1.5f && d.dent > 0.5f && d.dent < 5 && near > 2 * far && d.time > 0.03f;
        std::snprintf(buf, sizeof buf, "lands at %.1f %.1f %.1f, dent %.1f mm, %.0f N, %.3f ms, stress %.1f near and %.1f far off, safety %.2f, %d steps %s", d.at.x, d.at.y, d.at.z, d.dent, d.force, d.time, near, far, r.safety, d.steps, (r.error + d.error).c_str());
        report(ok, "drop-corner", buf);
    }
}

// A round rod along `dir` (any way), with or without a hole through it.
std::vector<Triangle3> rod(Vector3 dir, float len, float r, float hole = 0) {
    std::vector<Triangle3> out;
    dir = Vector3Normalize(dir);
    const Vector3 u = Vector3Normalize(Vector3Perpendicular(dir)), v = Vector3CrossProduct(dir, u);
    const int n = 72;
    auto at = [&](float rad, float a, float z) { return Vector3Add(Vector3Scale(dir, z), Vector3Add(Vector3Scale(u, rad * std::cos(a)), Vector3Scale(v, rad * std::sin(a)))); };
    for (int k = 0; k < n; k++) {
        const float a = k * 2 * PI / n, b = (k + 1) * 2 * PI / n;
        const Vector3 m = Vector3Add(Vector3Scale(u, std::cos((a + b) / 2)), Vector3Scale(v, std::sin((a + b) / 2)));
        out.push_back({at(r, a, 0), at(r, b, 0), at(r, b, len), m});
        out.push_back({at(r, a, 0), at(r, b, len), at(r, a, len), m});
        for (int end = 0; end < 2; end++) {
            const float z = end ? len : 0;
            const Vector3 way = Vector3Scale(dir, end ? 1.0f : -1.0f);
            auto add = [&](Vector3 p, Vector3 q, Vector3 w) { out.push_back(end ? Triangle3{p, q, w, way} : Triangle3{p, w, q, way}); };
            add(at(hole, a, z), at(r, a, z), at(r, b, z));
            if (hole > 0) add(at(hole, a, z), at(r, b, z), at(hole, b, z));
        }
        if (hole > 0) {
            out.push_back({at(hole, b, 0), at(hole, a, 0), at(hole, a, len), Vector3Negate(m)});
            out.push_back({at(hole, b, 0), at(hole, a, len), at(hole, b, len), Vector3Negate(m)});
        }
    }
    return out;
}

// A round or slanted surface is a staircase of cubes: the twist and the bend it shows should be those of the real rod.
void rounds() {
    char buf[320];
    for (const Vector3 dir : {Vector3{0, 1, 0}, Vector3{1, 2, 3}})
        for (const float hole : {0.0f, 6.0f})
            for (const int cubes : {5000, 15000}) {
                fea::Setup s;
                s.tris = rod(dir, 80, 10, hole);
                const Vector3 d = Vector3Normalize(dir);
                std::vector<int> a, b;
                for (int k = 0; k < (int)s.tris.size(); k++) { const float q = Vector3DotProduct(s.tris[k].normal, d); if (q < -0.99f) a.push_back(k); if (q > 0.99f) b.push_back(k); }
                s.supports = {{a}};
                s.targetElements = cubes;
                s.loads = {{fea::LoadKind::Twist, b, {}, 1000, "Twist 1"}, {fea::LoadKind::Force, b, Vector3Normalize(Vector3Perpendicular(d)), 0, "Force 1"}};
                fea::Result r = fea::solve(s);
                if (!r.ok) { report(false, "round", r.error); continue; }
                const double J = PI * (1e4 - std::pow(hole, 4)) / 2, G = 3500 / 2.72, I = J / 2;
                const double ts = std::sqrt(3.0) * 1000 * 10 / J, tw = 1000 * 80 / (G * J) * 10;
                const float t1 = r.maxStress, m1 = r.maxDisp;
                fea::combine(r, {0, 10});
                const double bs = 800 * 10 / I;
                const bool ok = t1 > ts * 0.97 && t1 < ts * 1.18 && about(m1, tw, 0.2) && about(r.maxStress, bs, 0.13);
                std::snprintf(buf, sizeof buf, "%s%s, %d cubes: twisted %.3f MPa (want %.3f), bent %.3f MPa (want %.3f)", dir.x > 0 ? "slanted" : "upright", hole > 0 ? " tube" : " rod", r.elements, t1, ts, r.maxStress, bs);
                report(ok, "round", buf);
            }
}

}  // namespace

int checkLoads() {
    s_failures = 0;
    loadCases();
    contact();
    screws();
    clicked();
    drops();
    rounds();
    return s_failures;
}
