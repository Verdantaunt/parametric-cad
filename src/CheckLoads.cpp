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

}  // namespace

int checkLoads() {
    s_failures = 0;
    loadCases();
    return s_failures;
}
