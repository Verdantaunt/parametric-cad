// Checks of the studies beside plain stress (Studies.h) against answers from textbooks.
#include "Check.h"
#include "Modeler.h"
#include "Studies.h"
#include "StressStudy.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <tuple>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}
bool about(double got, double want, double share) { return std::fabs(got - want) <= std::fabs(want) * share; }

// a bar along X, `high` in Y and `deep` in Z
std::vector<Triangle3> bar(float length, float high, float deep) {
    Document doc;
    Feature s;
    s.id = doc.nextId++; s.type = FeatureType::Sketch; s.name = "Sketch1"; s.plane = topPlane(); s.planeName = "Top";
    Shape r;
    r.id = 1; r.type = ShapeType::Rect; r.w = length; r.h = deep;
    s.shapes = {r};
    doc.features.push_back(s);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s.id; e.shapeId = 1; e.distance = high;
    doc.features.push_back(e);
    return buildModel(doc).tris;
}
std::vector<int> side(const std::vector<Triangle3>& tris, Vector3 n) {
    for (size_t k = 0; k < tris.size(); k++)
        if (Vector3DotProduct(tris[k].normal, n) > 0.99f) return fea::smoothFace(tris, 0, tris.size(), (int)k);
    return {};
}

}  // namespace

int checkStudies() {
    using fea::LoadKind;
    s_failures = 0;
    char buf[256];
    const float E = 3500, rho = 1.24e-9f;  // PLA; t/mm3

    // --- a thin strip bends as it should even when it is only a few cubes thick: 100 x 2 x 20 mm, 1 N ---
    fea::Setup s;
    s.tris = bar(100, 2, 20);
    const std::vector<int> left = side(s.tris, {-1, 0, 0}), right = side(s.tris, {1, 0, 0});
    s.supports = {{left, false}};
    s.loads = {{LoadKind::Force, right, {0, -1, 0}, 1, "Force 1"}};
    s.targetElements = 4000;
    fea::Result r = fea::solve(s);
    const double I = 20 * 8 / 12.0, A = 40, L = 100;
    bool ok = r.ok && about(r.maxDisp, 1e6 / (3 * E * I), 0.04);
    std::snprintf(buf, sizeof buf, "tip %.3f mm (want %.3f), %.1f cubes thick, %d steps %s", r.maxDisp, 1e6 / (3 * E * I), 2 / r.h, r.iterations, r.error.c_str());
    report(ok, "study-thin-strip", buf);

    // --- its own vibration: f = b2 / (2 pi) sqrt(E I / rho A L4), b2 = 3.516, 22.03; sideways I is 100 times bigger ---
    fea::Setup still = s;
    still.loads.clear();
    still.noLoads = true;
    const fea::Result grid = fea::solve(still);
    fea::Modes m = fea::vibration(grid, 4);
    const double k = std::sqrt(E * I / (rho * A * L * L * L * L)) / (2 * PI);
    ok = m.ok && m.modes.size() == 4 && about(m.modes[0].hz, 3.516 * k, 0.03) && about(m.modes[1].hz, 22.03 * k, 0.04) && m.modes[0].share[1] > 0.55f && m.modes[0].share[1] < 0.67f;
    std::snprintf(buf, sizeof buf, "%.1f and %.1f Hz (want %.1f and %.1f), %.0f%% of the weight goes up and down (want 61) %s", m.ok ? m.modes[0].hz : 0, m.ok ? m.modes[1].hz : 0,
                  3.516 * k, 22.03 * k, m.ok ? m.modes[0].share[1] * 100 : 0, m.error.c_str());
    report(ok, "study-vibration", buf);

    // --- pressed from the end it buckles at pi2 E I / 4 L2 ---
    s.loads = {{LoadKind::Force, right, {-1, 0, 0}, 1, "Force 1"}};
    r = fea::solve(s);
    fea::Buckles b = fea::buckling(r, 2);
    const double euler = PI * PI * E * I / (4 * L * L);
    ok = b.ok && b.modes.size() == 2 && about(b.modes[0].factor, euler, 0.03) && about(b.modes[1].factor, euler * 9, 0.05);
    std::snprintf(buf, sizeof buf, "%.2f and %.1f N (want %.2f and %.1f), plain stress says %.0f N %s", b.modes.empty() ? 0 : b.modes[0].factor, b.modes.size() < 2 ? 0 : b.modes[1].factor, euler, euler * 9, r.safety, b.error.c_str());
    report(ok, "study-buckling", buf);
    fea::combine(r, {-1});  // pulled: nothing to buckle
    b = fea::buckling(r, 2);
    ok = b.ok && (b.modes.empty() || b.modes[0].factor > 100 * euler);
    std::snprintf(buf, sizeof buf, "%zu ways to buckle when pulled, first at %.0f %s", b.modes.size(), b.modes.empty() ? 0 : b.modes[0].factor, b.error.c_str());
    report(ok, "study-no-buckling", buf);

    // --- repeated loads: ASA as measured, 58 N^-0.152 MPa of 31.7 ---
    const fea::Wear& asa = fea::wearOf(4);
    const double half = fea::timesItHolds(asa, 0.44f, false), swung = fea::timesItHolds(asa, 0.44f, true);
    ok = about(half, 1e6 * std::pow(0.5, 1 / 0.152), 0.02) && swung < half && fea::timesItHolds(asa, 1, false) == 0 && fea::timesItHolds(fea::wearOf(3), 0.5f, false) == 1e7 &&
         fea::timesText(23456) == "about 20 000 times" && fea::timesText(1e7) == "over 10 million times" && fea::materials().size() == 11;
    std::snprintf(buf, sizeof buf, "ASA at 44%%: %s, pushed both ways: %s", fea::timesText(half).c_str(), fea::timesText(swung).c_str());
    report(ok, "study-repeated-load", buf);

    // --- heat: a bar 100 x 10 x 10, warm at one end, in air: T falls as cosh m(L - x) / cosh m L ---
    fea::Setup hs;
    hs.tris = bar(100, 10, 10);
    hs.targetElements = 6000;
    const std::vector<int> l2 = side(hs.tris, {-1, 0, 0}), r2 = side(hs.tris, {1, 0, 0});
    hs.supports = {{l2, false}};
    hs.noLoads = true;
    fea::Result hg = fea::solve(hs);
    fea::HeatSetup air;
    air.material = {50, 12, 400};
    air.sources = {{l2, true, 100}};
    fea::Heat h = fea::heat(hg, hs.tris, air);
    const double mm = std::sqrt(10.0 * 0.04 / (50 * 1e-4)), hot = 80, Lc = 0.1;  // m
    const double tip = 10 / (mm * 50), end = 20 + hot / (std::cosh(mm * Lc) + tip * std::sinh(mm * Lc));
    const double q = std::sqrt(10.0 * 0.04 * 50 * 1e-4) * hot * (std::sinh(mm * Lc) + tip * std::cosh(mm * Lc)) / (std::cosh(mm * Lc) + tip * std::sinh(mm * Lc));
    ok = h.ok && about(h.lowest - 20, end - 20, 0.02) && about(h.in, q, 0.04) && about(h.toAir, h.in, 0.01) && std::fabs(h.highest - 100) < 0.01f;
    std::snprintf(buf, sizeof buf, "far end %.1f C (want %.1f), %.3f W in (want %.3f), %.3f W out %s", h.lowest, end, h.in, q, h.toAir, h.error.c_str());
    report(ok, "study-heat", buf);
    air.cooling = 0;
    air.sources = {{l2, true, 20}, {r2, false, 5}};  // 5 W through 100 mm of 1 cm2: q L / k A = 100 degrees
    h = fea::heat(hg, hs.tris, air);
    ok = h.ok && about(h.highest, 120, 0.02);
    std::snprintf(buf, sizeof buf, "5 W makes the far end %.1f C (want 120) %s", h.highest, h.error.c_str());
    report(ok, "study-heat-through", buf);

    // --- warmed 50 degrees: free it only grows, between two walls it is squeezed by E a dT ---
    air.sources = {{l2, true, 70}, {r2, true, 70}};
    h = fea::heat(hg, hs.tris, air);
    air.material.grow = 68;
    hs.supports = {{l2, true}, {side(hs.tris, {0, -1, 0}), true}, {side(hs.tris, {0, 0, -1}), true}};
    r = fea::solve(hs);
    ok = fea::addHeatStress(r, h, air);
    fea::combine(r, {1});
    ok = ok && about(r.maxDisp, 68e-6 * 50 * std::sqrt(100.0 * 100 + 200), 0.03) && r.maxStress < 0.05f;
    std::snprintf(buf, sizeof buf, "free: grows %.3f mm (want 0.343), %.3f MPa (want 0)", r.maxDisp, r.maxStress);
    report(ok, "study-heat-free", buf);
    hs.supports.push_back({r2, true});  // both ends between walls it can slide along: the same squeeze everywhere
    r = fea::solve(hs);
    ok = fea::addHeatStress(r, h, air);
    fea::combine(r, {1});
    Vector3 lo = r.nodeAt[0], hi = lo;
    for (Vector3 p : r.nodeAt) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
    const fea::Sample mid = fea::sampleAt(r, {(lo.x + hi.x) / 2, hi.y, (lo.z + hi.z) / 2}, {0, 1, 0});
    ok = ok && mid.ok && about(mid.stress, E * 68e-6 * 50, 0.02);
    std::snprintf(buf, sizeof buf, "clamped: %.2f MPa in the middle (want %.2f)", mid.stress, E * 68e-6 * 50);
    report(ok, "study-heat-clamped", buf);

    // --- the report of each: the numbers in it are those of the study ---
    {
        std::string wrong, pdf;
        study::Report rep;
        rep.part = "Bar";
        rep.modes = &m;
        fea::Buckles press;
        press.ok = true;
        press.modes = {{1.5f, {}}, {13.5f, {}}};
        rep.buckles = &press;
        rep.heat = &h;
        for (int k = 0; k < 11; k++) rep.warmest.push_back(70);
        StressStudy st;
        const StressFace end{{0, 5, 0}, {1, 0, 0}};
        st.holds = {{0, {end}}};
        auto has = [&](const char* what) { if (pdf.find(what) == std::string::npos) wrong += std::string(" no \"") + what + "\""; };
        st.kind = 1;
        wrong += study::reportPdf(rep, st, grid, pdf);
        has(("(" + study::num3(m.modes[0].hz) + " Hz)").c_str());
        has("(Speeds to stay away from)");
        s.loads = {{LoadKind::Force, right, {-1, 0, 0}, 1, "Force 1"}};
        const fea::Result pressed = fea::solve(s);
        st.kind = 2;
        st.loads = {{0, {end}, 1, 0}};
        wrong += study::reportPdf(rep, st, pressed, pdf);
        has("(1.50 x)");
        has("(Close: aim for 3 or more)");
        has("Force 1 may be 1.50 N before it buckles");
        press.modes.clear();
        wrong += study::reportPdf(rep, st, pressed, pdf);
        has("(Not slender enough to buckle)");
        st.kind = 3;
        st.loads.clear();
        st.warm = {{true, {end}, 70}};
        wrong += study::reportPdf(rep, st, r, pdf);
        has("(Too warm: it goes soft)");
        has("(Temp 1: kept at 70.0 \xB0" "C, 1 face)");
        rep.heat = nullptr;
        if (study::reportPdf(rep, st, r, pdf).empty()) wrong += " a report without an answer";
        report(wrong.empty(), "study-reports", wrong.empty() ? "vibration, buckling and heat, with their own numbers" : wrong);
    }

    // --- trust: a plain beam hardly changes with smaller cubes ---
    s.loads = {{LoadKind::Force, right, {0, -1, 0}, 1, "Force 1"}};
    r = fea::solve(s);
    fea::Trust t = fea::trust(s, r);
    ok = t.ok && std::fabs(t.moveChange) < 0.03f && !t.sharp;
    std::snprintf(buf, sizeof buf, "movement changes %.1f%%, stress %.1f%%", t.moveChange * 100, t.stressChange * 100);
    report(ok, "study-trust", buf);

    // --- lighter: half the weight must beat a beam that is half as wide (twice as soft) ---
    fea::Setup ls;
    ls.tris = bar(60, 20, 6);
    ls.supports = {{side(ls.tris, {-1, 0, 0}), false}};
    ls.loads = {{LoadKind::Force, side(ls.tris, {1, 0, 0}), {0, -1, 0}, 20, "Force 1"}};
    ls.targetElements = 4000;
    r = fea::solve(ls);
    fea::Lighter li = fea::lighter(r, {20}, 0.5f);
    ok = li.ok && about(li.share, 0.5, 0.03) && li.softer > 1 && li.softer < 1.7f && li.safety > 0 && li.safety < r.safety * 1.5f;
    std::snprintf(buf, sizeof buf, "%.0f%% left, gives way %.2f times as much (half as wide: 2), safety %.1f, was %.1f, %d rounds %s", li.share * 100, li.softer, li.safety, r.safety, li.rounds, li.error.c_str());
    report(ok, "study-lighter", buf);

    // the solid made of it: closed, inside the old part, and as heavy as promised
    const std::vector<Triangle3> solid = fea::lighterShape(r, li, ls.tris);
    std::map<std::pair<std::tuple<float, float, float>, std::tuple<float, float, float>>, int> edges;
    double volume = 0;
    Vector3 low{1e9f, 1e9f, 1e9f}, top{-1e9f, -1e9f, -1e9f}, oldLow = low, oldTop = top;
    for (const Triangle3& q : solid) {
        const Vector3 at[3] = {q.a, q.b, q.c};
        volume += Vector3DotProduct(q.a, Vector3CrossProduct(q.b, q.c)) / 6.0;
        for (int k = 0; k < 3; k++) {
            const Vector3 u = at[k], w = at[(k + 1) % 3];
            edges[{{u.x, u.y, u.z}, {w.x, w.y, w.z}}]++;
            edges[{{w.x, w.y, w.z}, {u.x, u.y, u.z}}]--;
            low = Vector3Min(low, u); top = Vector3Max(top, u);
        }
    }
    for (const Triangle3& q : ls.tris) for (Vector3 p : {q.a, q.b, q.c}) { oldLow = Vector3Min(oldLow, p); oldTop = Vector3Max(oldTop, p); }
    int open = 0;
    for (const auto& e : edges) open += e.second != 0;
    ok = !solid.empty() && !open && about(volume, 60 * 20 * 6 * 0.5, 0.08) && Vector3Distance(low, oldLow) < 0.01f && Vector3Distance(top, oldTop) < 0.01f;
    std::snprintf(buf, sizeof buf, "%zu triangles, %d open edges, %.0f mm3 (want about 3600), same length and height as before", solid.size(), open, volume);
    report(ok, "study-lighter-solid", buf);

    // its own weight pulls everywhere, and must not make every cube one that has to stay
    ls.loads = {{LoadKind::Weight, {}, {0, -1, 0}, 1, "Weight"}};
    r = fea::solve(ls);
    li = fea::lighter(r, {1}, 0.5f);
    ok = li.ok && about(li.share, 0.5, 0.03);
    std::snprintf(buf, sizeof buf, "%.0f%% left when only its own weight pulls %s", li.share * 100, li.error.c_str());
    report(ok, "study-lighter-weight", buf);
    return s_failures;
}
