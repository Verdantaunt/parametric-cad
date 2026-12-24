// Checks of a stress study with several parts at once (fea::Setup::parts) against answers from textbooks.
#include "Check.h"
#include "Document.h"
#include "Studies.h"
#include "StressStudy.h"
#include "raymath.h"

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

const fea::Material& pla() { return fea::materials()[0]; }
const fea::Material& steel() { return fea::materials()[3]; }

struct Build {
    fea::Setup s;
    void add(const std::string& name, Vector3 lo, Vector3 hi, const fea::Material& m) {
        const std::vector<Triangle3> t = box(lo, hi);
        s.tris.insert(s.tris.end(), t.begin(), t.end());
        s.parts.push_back({name, m, t.size(), 1});
    }
    // the flat side of part p that looks along n
    std::vector<int> side(int p, Vector3 n) const {
        std::vector<int> out;
        size_t from = 0;
        for (int q = 0; q < p; q++) from += s.parts[q].tris;
        for (size_t k = from; k < from + s.parts[p].tris; k++)
            if (Vector3DotProduct(s.tris[k].normal, n) > 0.99f) out.push_back((int)k);
        return out;
    }
};

}  // namespace

int checkParts() {
    using fea::LoadKind;
    s_failures = 0;
    char buf[320];
    const Vector3 L = {-1, 0, 0}, R = {1, 0, 0}, down = {0, -1, 0};

    // --- a bar cut in two, glued: as if it was never cut ---
    Build b;
    b.add("Left", {0, 0, 0}, {47, 10, 10}, pla());
    b.add("Right", {47, 0, 0}, {100, 10, 10}, pla());
    b.s.supports = {{b.side(0, L), false}};
    b.s.loads = {{LoadKind::Force, b.side(1, R), down, 10, "Force 1"}};
    b.s.targetElements = 6000;
    fea::Result r = fea::solve(b.s);
    const double I = 10000 / 12.0, want = 10 * 1e6 / (3 * 3500 * I);
    // at the joint: 10 N across it, and a moment of 10 x 53 Nmm that pulls the upper half apart with M / (2/3 d)
    const fea::Joint none;
    const fea::Joint& cutJoint = r.joints.empty() ? none : r.joints[0];
    bool ok = r.ok && r.joints.size() == 1 && about(r.maxDisp, want, 0.03) && about(cutJoint.area, 100, 0.02) && about(cutJoint.force.y, -10, 0.01) &&
              about(cutJoint.pull, 530 / (10 * 2 / 3.0), 0.12) && about(cutJoint.worst, 530 * 5 / I, 0.12);
    std::snprintf(buf, sizeof buf, "tip %.3f mm (want %.3f), joint %.0f mm2 carries %.2f N, pulled by %.1f N (want 79.5), %.2f MPa (want 3.18) %s", r.maxDisp, want,
                  cutJoint.area, cutJoint.force.y, cutJoint.pull, cutJoint.worst, r.error.c_str());
    report(ok, "parts-cut-bar", buf);

    // --- PLA and steel end to end, pulled: each stretches as its own material ---
    b.s.parts[1].material = steel();
    b.s.loads = {{LoadKind::Force, b.side(1, R), R, 1000, "Force 1"}};
    b.s.supports = {{b.side(0, L), true}, {b.side(0, down), true}, {b.side(0, {0, 0, -1}), true}};
    r = fea::solve(b.s);
    const double stretch = 1000 / 100.0 * (47 / 3500.0 + 53 / 210000.0);
    float end = 0;
    int count = 0;
    for (size_t n = 0; n < r.nodeAt.size(); n++) if (r.nodeAt[n].x > 99.9f) { end += r.nodeDisp[n * 3]; count++; }
    end /= std::max(1, count);
    ok = r.ok && r.joints.size() == 1 && about(end, stretch, 0.025) && about(r.joints[0].force.x, 1000, 0.01) && about(r.joints[0].pull, 1000, 0.02) &&
         r.spots.size() && r.spots[0].part == 0 && r.parts[1].safety > r.parts[0].safety && about(r.mass, 47 * 0.1 * 1.24 + 53 * 0.1 * 7.85, 0.01);
    std::snprintf(buf, sizeof buf, "%.4f mm longer (want %.4f), safety %.1f PLA, %.1f steel, %.1f g, %d steps %s", end, stretch,
                  r.parts[0].safety, r.parts.size() > 1 ? r.parts[1].safety : 0, r.mass, r.iterations, r.error.c_str());
    report(ok, "parts-two-materials", buf);

    // --- two strips on top of each other: glued they bend as one, with a gap as two ---
    auto strips = [&](float gap, const fea::Material& top, float height) {
        Build q;
        q.add("Lower", {0, 0, 0}, {100, 3, 12}, pla());
        q.add("Upper", {0, 3 + gap, 0}, {100, 3 + gap + height, 12}, top);
        std::vector<int> held = q.side(0, L), other = q.side(1, L), ends = q.side(0, R), other2 = q.side(1, R);
        held.insert(held.end(), other.begin(), other.end());
        ends.insert(ends.end(), other2.begin(), other2.end());
        q.s.supports = {{held, false}};
        q.s.loads = {{LoadKind::Pressure, ends, {0, 0, 0}, 0.001f, "Pressure 1"}, {LoadKind::Force, ends, down, 1, "Force 1"}};
        q.s.targetElements = 9000;
        return fea::solve(q.s);
    };
    r = strips(0, pla(), 3);
    const double one = 1e6 / (3 * 3500 * (12 * 27 / 12.0));
    const float glued = r.ok ? fea::loadAlone(r, 1, 1).disp : 0;
    const std::string wrong = r.error;
    const fea::Result apart = strips(0.2f, pla(), 3);
    const float loose = apart.ok ? fea::loadAlone(apart, 1, 1).disp : 0;
    ok = about(glued, one / 8, 0.04) && about(loose, one / 2, 0.05) && apart.joints.empty();
    std::snprintf(buf, sizeof buf, "glued %.3f mm (want %.3f), 0.2 mm apart %.3f (want %.3f), %d and %d steps %s%s", glued, one / 8, loose, one / 2, r.iterations, apart.iterations, wrong.c_str(), apart.error.c_str());
    report(ok, "parts-glued-or-not", buf);

    // --- a steel strip on a plastic one: the stiffness of a beam of two materials ---
    r = strips(0, steel(), 1);
    const double Ea = 3500, Eb = 210000, axis = (Ea * 3 * 1.5 + Eb * 1 * 3.5) / (Ea * 3 + Eb);
    const double EI = 12 * (Ea * (27 / 12.0 + 3 * (axis - 1.5) * (axis - 1.5)) + Eb * (1 / 12.0 + (axis - 3.5) * (axis - 3.5)));
    const float mixed = r.ok ? fea::loadAlone(r, 1, 1).disp : 0;
    ok = about(mixed, 1e6 / (3 * EI), 0.05);
    std::snprintf(buf, sizeof buf, "tip %.4f mm (want %.4f), %d steps %s", mixed, 1e6 / (3 * EI), r.iterations, r.error.c_str());
    report(ok, "parts-steel-on-plastic", buf);

    // --- warmed by 50 degrees the same strip curls: Timoshenko's bimetal, k = da dT 6 (1+m)^2 / t (...) ---
    {
        Build q;
        q.add("Lower", {0, 0, 0}, {100, 3, 12}, pla());
        q.add("Upper", {0, 3, 0}, {100, 5, 12}, fea::materials()[10]);
        q.s.supports = {{q.side(0, L), false}};
        q.s.noLoads = true;
        q.s.targetElements = 9000;
        r = fea::solve(q.s);
        fea::HeatSetup warm;
        warm.parts = {fea::thermalOf(0), fea::thermalOf(10)};
        warm.cooling = 0;
        warm.sources = {{q.side(0, L), true, 70}};
        fea::Heat h = r.ok ? fea::heat(r, q.s.tris, warm) : fea::Heat{};
        ok = r.ok && h.ok && fea::addHeatStress(r, h, warm);
        if (ok) fea::combine(r, {1});
        const double m = 2 / 3.0, n = 69000 / 3500.0, t = 5, da = (68 - 23) * 1e-6 * 50;
        const double curl = 6 * da * (1 + m) * (1 + m) / (t * (3 * (1 + m) * (1 + m) + (1 + m * n) * (m * m + 1 / (m * n))));
        float y[3] = {0, 0, 0};  // of the bottom a fifth, a half and four fifths along: away from the clamp and the free end
        for (size_t c = 0; c < r.nodeAt.size() && ok; c++)
            for (int k = 0; k < 3; k++)
                if (Vector3Distance(r.nodeAt[c], {20.0f + 30 * k, 0, 6}) < 0.01f) y[k] = r.nodeDisp[c * 3 + 1];
        const double got = std::fabs(y[0] - 2 * y[1] + y[2]) / 900;
        ok = ok && about(got, curl, 0.05);
        std::snprintf(buf, sizeof buf, "curls %.5f per mm (want %.5f) %s%s", got, curl, r.error.c_str(), h.error.c_str());
        report(ok, "parts-bimetal", buf);
    }

    // --- what is not joined is left out and said so; three parts at one corner; own weight ---
    {
        Build q;
        q.add("Base", {0, 0, 0}, {40, 10, 20}, pla());
        q.add("Post", {0, 10, 0}, {10, 40, 20}, steel());
        q.add("Block", {10, 10, 0}, {25, 25, 20}, pla());
        q.add("Lid", {0, 40.3f, 0}, {40, 45, 20}, pla());
        q.s.supports = {{q.side(0, down), false}};
        q.s.loads = {{LoadKind::Weight, {}, down, 1, "Own weight"}};
        r = fea::solve(q.s);
        const double post = 10 * 30 * 20 * 7.85e-6 * 9.81, block = 15 * 15 * 20 * 1.24e-6 * 9.81;
        double onBase = 0;
        for (const fea::Joint& j : r.joints) if (j.a == 0) onBase -= j.force.y;
        ok = r.ok && r.joints.size() == 3 && r.parts[3].elements == 0 && about(r.parts[3].gap, 0.3, 0.02) && about(onBase, post + block, 0.01) &&
             about(r.reactions[0].y, post + block + 40 * 10 * 20 * 1.24e-6 * 9.81, 0.01);
        std::snprintf(buf, sizeof buf, "%zu joints (want 3), base carries %.4f N (want %.4f), lid %.2f mm off (want 0.30) %s", r.joints.size(), onBase, post + block,
                      r.parts.size() > 3 ? r.parts[3].gap : 0, r.error.c_str());
        report(ok, "parts-left-out", buf);
        fea::Modes shake = fea::vibration(r, 2);
        fea::Buckles press = fea::buckling(r, 1);
        ok = shake.ok && shake.modes.size() == 2 && press.ok;
        std::snprintf(buf, sizeof buf, "%.0f Hz %s%s", shake.modes.empty() ? 0 : shake.modes[0].hz, shake.error.c_str(), press.error.c_str());
        report(ok, "parts-shake-buckle", buf);
    }
    // --- from the saved study to the answer: faces on two bodies, each with its own material, after the design was saved ---
    {
        std::vector<Triangle3> tris = box({500, 0, 0}, {510, 10, 10});  // a body that is not in the study
        const std::vector<Triangle3> one = box({0, 0, 0}, {47, 10, 10}), two = box({47, 0, 0}, {100, 10, 10});
        tris.insert(tris.end(), two.begin(), two.end());  // (the second part comes first in the design)
        tris.insert(tris.end(), one.begin(), one.end());
        Document doc;
        StressStudy& st = doc.stress;
        st.body = 7;
        st.material = 0;
        st.more = {{9, 3}};
        st.join = 0.02f;
        st.holds = {{0, {{{0, 5, 5}, {-1, 0, 0}}}}};
        st.loads = {{0, {{{100, 5, 5}, {1, 0, 0}, 0, 9}}, 10, 2}, {0, {{{80, 10, 5}, {0, 1, 0}, 4, 9}}, 10, 2}};
        Document back;
        std::string failed;
        ok = loadDocument(saveDocument(doc), back, failed) && back.stress.more.size() == 1 && back.stress.more[0].body == 9 && back.stress.more[0].material == 3 &&
             back.stress.join == 0.02f && back.stress.loads.size() == 2 && back.stress.loads[0].faces[0].body == 9 && back.stress.loads[1].faces[0].spot == 4 && back.stress.holds[0].faces[0].body == -1;
        const study::Bodies bodies = {{7, "Bar", 0, 24, 36}, {9, "End", 3, 12, 24}};
        const study::Found found = study::findFaces(tris, bodies, back.stress);
        r = fea::solve(study::makeSetup(back.stress, found, tris, bodies));
        ok = ok && !found.lost && r.ok && r.parts.size() == 2 && r.parts[1].name == "End" && r.parts[1].yield == steel().yield && about(r.reactions[0].y, 20, 0.01) && r.joints.size() == 1;
        const float inside = r.ok ? fea::sampleAt(r, {80, 10, 5}, {0, 1, 0}, 1).safety : 0;
        std::snprintf(buf, sizeof buf, "holds %.2f N (want 20), safety at the point %.0f, %s %s", r.ok ? r.reactions[0].y : 0, inside, r.joints.empty() ? "" : study::jointText(r.joints[0]).c_str(), r.error.c_str());
        report(ok, "parts-saved", buf);
        study::Report page;
        page.part = "Bar and end";
        std::string pdf, err = study::reportPdf(page, back.stress, r, pdf);
        ok = err.empty() && pdf.size() > 5000;
        std::snprintf(buf, sizeof buf, "%zu bytes %s", pdf.size(), err.c_str());
        report(ok, "parts-report", buf);
        // a body that is gone takes its faces with it
        const study::Found gone = study::findFaces(tris, {{7, "Bar", 0, 24, 36}}, back.stress);
        report(gone.lost && gone.firstLost == "Force 1", "parts-body-gone", "missed: " + gone.firstLost);
    }
    return s_failures;
}
