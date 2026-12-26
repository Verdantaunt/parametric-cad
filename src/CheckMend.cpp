// Checks for changes to a finished part that used to go wrong: a rounding taken out of a ring of them or off a hollow part,
// and edges that were lost when the part got smaller and did not come back.
#include "Check.h"
#include "CheckMaker.h"

namespace {

void checkOneOfARing() {
    {
        Maker m;  // the top of a round knob with a grip pressed into it: four roundings that end at each other
        m.extrude(m.sketch(0, {{0, 0, 30, 0}}), 16);
        m.extrude(m.sketch(16, {{17, 0, 8, 0}}), -20, true);
        m.extrude(m.sketch(16, {{-17, 0, 8, 0}}), -20, true);
        const double sharp = volume(m.build());
        m.fillet(1.5f, [](Vector3 p) { return is(p.y, 16); });
        const double ring = volume(m.build());
        const float k = 1.5f * 0.29f;
        const EdgeRef outside = m.face({0, 16 - k, 15 - k}, Vector3Normalize({0, 1, 1})), grip = m.face({13 - k, 16 - k, 0}, Vector3Normalize({1, 1, 0}));
        const EdgeRef other = m.face({0, 16 - k, -15 + k}, Vector3Normalize({0, 1, -1})), grip2 = m.face({-13 + k, 16 - k, 0}, Vector3Normalize({-1, 1, 0}));
        double back = 0;
        for (const auto& [name, pick] : {std::pair{"outside", outside}, std::pair{"grip", grip}}) {
            m.onFaces(FeatureType::DeleteFace, {pick});
            const BuildResult r = m.build();
            const double more = volume(r) - ring;
            back += 2 * more;
            report(r.errors.back().empty() && more > 1 && openEdges(m.doc) == 0, std::string("one-of-ring-") + name, r.errors.back() + "+" + std::to_string(more) + " mm3");
            m.doc.features.pop_back();
        }
        report(std::fabs(back - (sharp - ring)) < 0.1 * (sharp - ring), "one-of-ring-together", "all of them " + std::to_string(back) + " mm3, the whole ring " + std::to_string(sharp - ring));
        m.onFaces(FeatureType::DeleteFace, {outside, grip, other, grip2});
        expect("whole-ring", m, sharp);
    }
    {
        Maker m;  // a rounding on the outside of a box with thin walls: the hollow stays as it is
        m.box(40, 30, 25);
        m.fillet(5, [](Vector3 p) { return is(p.x, 20) && is(p.z, 15); });
        Feature shell;
        shell.edges = {m.face({0, 25, 0}, kUp)};
        shell.wall = 2;
        m.add(shell, FeatureType::BodyShell);
        const double was = volume(m.build());
        const float k = 5 * 0.29f;
        m.onFaces(FeatureType::DeleteFace, {m.face({20 - k, 12, 15 - k}, Vector3Normalize({1, 0, 1}))});
        expect("rounding-off-hollow-part", m, was + (25 - round(10) / 4) * 25);
    }
}

// Two edges have the same names here: the rod comes out of the post on both sides.
void checkEdgeComesBack() {
    Maker m;
    const int post = m.sketch(0, {{0, 0, 30, 0}});
    m.extrude(post, 40);
    SketchPlane side = rightPlane();
    Feature rod;
    rod.sketchId = m.sketch(0, {{0, 20, 10, 0}}, side); rod.shapeId = 1; rod.distance = 30; rod.symmetric = true;
    m.add(rod, FeatureType::Extrude);
    const int round = m.fillet(2, [](Vector3 p) { return p.x > 10 && p.x < 15.5f && p.y > 14 && p.y < 26 && std::fabs(p.z) < 5.1f; });
    m.build();
    // as if an older version, that made the rod longer, had measured where the edge is
    for (EdgeRef& e : m.at(round).edges) { e.relA.x *= 0.3f; e.relB.x *= 0.3f; }
    const double was = volume(m.build());
    int wrong = 0;
    for (const float d : {24.0f, 36.0f, 30.0f}) {
        m.at(post).shapes[0].diameter = d;
        const BuildResult r = m.build();
        const auto now = r.foundEdges.find(round);
        if (now == r.foundEdges.end() || now->second.empty() || r.lostEdges.count(round)) wrong++;
        else for (const EdgeRef& e : now->second) if (e.a.x < 0) { wrong++; break; }
    }
    report(wrong == 0, "edge-stays-on-its-side", std::to_string(wrong) + " of 3 sizes had the rounding on the wrong side");
    expect("edge-comes-back", m, was, 1e-6);
}

}  // namespace

int checkMend() {
    s_failures = 0;
    checkOneOfARing();
    checkEdgeComesBack();
    return s_failures;
}
