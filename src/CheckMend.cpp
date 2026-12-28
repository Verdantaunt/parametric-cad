// Checks for changes to a finished part that used to go wrong: a rounding taken out of a ring of them or off a hollow part,
// and edges that were lost when the part got smaller and did not come back.
#include "Check.h"
#include "CheckMaker.h"

bool drillsForward(const BuildResult& part, const SketchPlane& p, const Shape& circle);  // AppTools.cpp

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

// The sides of a window in the wall of a box. The faces around one side of it only meet far away, on the other side of
// everything: that isn't closing a gap.
void checkWindow() {
    Maker m;
    m.box(100, 60, 40);
    Feature shell;
    shell.edges = {m.face({0, 40, 0}, kUp)};
    shell.wall = 2;
    m.add(shell, FeatureType::BodyShell);
    const double whole = volume(m.build());
    const size_t lines = m.build().edges.size();
    SketchPlane side = rightPlane();
    const int hole = m.sketch(0, {{8, 15, 12, 11}}, side);
    m.extrude(hole, 100, true);
    const Vector3 u = side.u, v = side.v, n = side.n;
    const double open = volume(m.build());
    auto on = [&](float x, float y, Vector3 facing) { return m.face(Vector3Add(Vector3Scale(n, 49), Vector3Add(Vector3Scale(u, x), Vector3Scale(v, y))), facing); };
    const EdgeRef left = on(2, 15, u), right = on(14, 15, Vector3Negate(u)), low = on(8, 9.5f, v), high = on(8, 20.5f, Vector3Negate(v));
    m.onFaces(FeatureType::DeleteFace, {right, low});  // two sides at a corner: the faces around those only meet when it is closed
    expect("window-two-sides", m, whole);
    m.doc.features.pop_back();
    refuses("window-one-side", m, m.onFaces(FeatureType::DeleteFace, {left}), "don't meet");
    m.doc.features.pop_back();
    for (const auto& [name, two] : {std::pair{"window-left-and-right", std::pair{left, right}}, std::pair{"window-low-and-high", std::pair{high, low}}}) {
        m.onFaces(FeatureType::DeleteFace, {two.first, two.second});  // two that never touch: the whole window goes
        expect(name, m, whole);
        const size_t now = m.build().edges.size();
        report(now == lines, std::string(name) + "-lines", std::to_string(now) + " lines (want " + std::to_string(lines) + ")");
        m.doc.features.pop_back();
    }
    m.onFaces(FeatureType::DeleteFace, {left, right, low, high});
    expect("window-away", m, whole);
    const size_t after = m.build().edges.size();
    report(after == lines && volume(m.build()) > open, "window-lines", std::to_string(after) + " lines (want " + std::to_string(lines) + ")");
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

// Pressing a face with roundings beside it gives the same part as making it that size from the start.
void checkRoundingsFollow() {
    enum { Rim, Everywhere, Pocket, Sides };
    const auto made = [](int kind, float high, float wide) {
        Maker m;
        if (kind == Pocket) {
            m.box(60, 50, 30);
            m.extrude(m.sketch(30, {{0, 0, 40, 30}}), -high, true);
            m.fillet(3, [=](Vector3 p) { return is(p.y, 30 - high) && std::fabs(p.x) < 21; });
            return m;
        }
        m.extrude(m.sketch(0, {{wide / 2 - 20, 0, wide, 30}}), high);
        if (kind == Sides) {
            std::vector<EdgeRef>& edges = m.at(m.fillet(4, [=](Vector3 p) { return (is(p.x, -20) || is(p.x, wide - 20)) && is(std::fabs(p.z), 15); })).edges;
            edges.erase(std::remove_if(edges.begin(), edges.end(), [](const EdgeRef& e) { return is(e.a.y, e.b.y); }), edges.end());  // only the upright ones
        }
        if (kind == Everywhere) m.fillet(3, [](Vector3) { return true; });
        else m.fillet(3, [=](Vector3 p) { return is(p.y, high); });
        return m;
    };
    struct Try { const char* name; int kind; float high, to; };
    for (const Try t : {Try{"rim-pulled", Rim, 20, 27}, Try{"rim-pushed", Rim, 20, 9}, Try{"round-pulled", Everywhere, 20, 26}, Try{"round-pushed", Everywhere, 20, 12},
                        Try{"pocket-deeper", Pocket, 12, 18}, Try{"pocket-shallower", Pocket, 12, 7}, Try{"round-corners", Sides, 20, 24}, Try{"round-corners-in", Sides, 20, 15}}) {
        Maker m = made(t.kind, t.high, 40), fresh = made(t.kind, t.to, 40);
        const float top = t.kind == Pocket ? 30 - t.high : t.high;
        m.onFaces(FeatureType::PressPull, {m.face({0, top, 0}, kUp)}, t.kind == Pocket ? t.high - t.to : t.to - t.high);
        m.doc.features.back().pullRound = true;
        expect(t.name, m, volume(fresh.build()), 2e-4);
        const auto lines = [](Maker& of) {
            double sum = 0;
            for (const auto& [a, b] : of.build().edges) sum += Vector3Distance(a, b);
            return sum;
        };
        const double drawn = lines(m), want = lines(fresh);
        report(std::fabs(drawn - want) < 0.01 * want, std::string(t.name) + "-edges", std::to_string(drawn) + " mm of edges, made that size: " + std::to_string(want));
    }
    {
        Maker m = made(Everywhere, 20, 40), fresh = made(Everywhere, 25, 45);  // two faces at once
        m.onFaces(FeatureType::PressPull, {m.face({0, 20, 0}, kUp), m.face({20, 10, 0}, kX)}, 5);
        m.doc.features.back().pullRound = true;
        expect("two-round-sides", m, volume(fresh.build()), 2e-4);
    }
}

int filmsOf(Maker& m) {  // short pieces don't count: nobody sees them
    const BuildResult r = m.build();
    int count = 0;
    for (size_t k = 0; k < r.edges.size(); k++)
        count += Vector3Distance(r.edges[k].first, r.edges[k].second) > 0.2f && Vector3DotProduct(r.edgeNormals[k].first, r.edgeNormals[k].second) < -0.995f;
    return count;
}

// A knob that gets narrower upwards, with grooves for the fingers and a rounded top: the rounding is made again on the moved top.
void checkTaperedKnob() {
    const auto made = [](float pull, bool rounded) {
        Maker m;
        m.extrude(m.sketch(0, {{0, 0, 30, 0}}), 16);
        m.onFaces(FeatureType::Draft, {m.face({0, 0, 0}, kDown), m.face({15, 8, 0}, kX)}, 4);
        for (const Vector2 p : {Vector2{17, 0}, Vector2{-17, 0}, Vector2{0, 17}, Vector2{0, -17}}) m.extrude(m.sketch(-1, {{p.x, p.y, 8, 0}}), 80, true);
        const auto top = [&](float high) {
            m.onFaces(FeatureType::PressPull, {m.face({0, high, 0}, kUp)}, pull);
            m.doc.features.back().pullRound = true;
        };
        if (!rounded) top(16);  // (first the height, then the rounding)
        const float high = rounded ? 16 : 16 + pull;
        m.fillet(1.5f, [=](Vector3 p) { return is(p.y, high); });
        if (rounded) top(16);
        return m;
    };
    for (const float pull : {-9.0f, -0.4f, 3.0f, 25.0f}) {
        Maker m = made(pull, true), fresh = made(pull, false);
        const std::string name = "knob" + std::to_string((int)std::floor(pull));
        expect(name, m, volume(fresh.build()), 2e-4);
        const int thin = filmsOf(m);
        report(thin == 0, name + "-lines", std::to_string(thin) + " thin lines");
    }
}

// A face pushed in exactly as far as the wall is thick opens the part there.
void checkThroughTheWall() {
    Maker m;
    m.box(50, 40, 20);
    m.extrude(m.sketch(20, {{0, 0, 44, 34}}), -17, true);
    m.onFaces(FeatureType::PressPull, {m.face({0, 0, 0}, kDown)}, -3);
    m.doc.features.back().pullRound = true;
    expect("through-the-floor", m, (50 * 40 - 44 * 34) * 17, 1e-3);
    const int thin = filmsOf(m);
    report(thin == 0, "through-lines", std::to_string(thin) + " thin lines");
}

// A box with rounded corners and walls of 2 mm: bevels as big as the corners are round inside, and a second shell that is exactly
// as thick as half the wall.
void checkThinWalls() {
    const auto box = [] {
        Maker m;
        m.box(60, 40, 20);
        std::vector<EdgeRef>& edges = m.at(m.fillet(5, [](Vector3 p) { return is(std::fabs(p.x), 30) && is(std::fabs(p.z), 20); })).edges;
        edges.erase(std::remove_if(edges.begin(), edges.end(), [](const EdgeRef& e) { return is(e.a.y, e.b.y); }), edges.end());
        const int shell = m.onFaces(FeatureType::BodyShell, {m.face({0, 20, 0}, kUp)});
        m.at(shell).wall = 2;
        return m;
    };
    for (const float size : {2.5f, 3.0f, 4.0f}) {
        Maker m = box();
        m.at(m.fillet(size, [](Vector3 p) { return is(p.y, 2) && std::fabs(p.x) < 28.5f && std::fabs(p.z) < 18.5f; })).edgeChamfer = true;
        const int thin = filmsOf(m);
        const std::string name = "inside-bevel-" + std::to_string(size).substr(0, 3);
        report(thin == 0 && openEdges(m.doc) == 0, name, std::to_string(thin) + " thin lines");
        const std::string said = m.build().errors.back();
        report(said.empty() == (size < 3.5f), name + "-says", said.empty() ? "no message" : said);
    }
    Maker m = box();
    m.at(m.onFaces(FeatureType::BodyShell, {m.face({0, 2, 0}, kUp)})).wall = 1;
    const int thin = filmsOf(m);
    report(thin == 0 && openEdges(m.doc) == 0, "shelled-twice", std::to_string(thin) + " thin lines " + m.build().errors.back());
}

// A hole at a circle goes into the part, wherever its sketch is and whichever way that faces.
void checkDrillsIntoThePart() {
    Maker m;  // a floor of 5 with a thicker roof over it, on a wall
    m.box(60, 40, 5);
    m.extrude(m.sketch(0, {{-28, 0, 4, 40}}), 50);
    m.extrude(m.sketch(30, {{0, 0, 60, 40}}), 20);
    const BuildResult r = m.build();
    Shape c;
    c.type = ShapeType::Circle; c.diameter = 6;
    struct Try { const char* name; float high; bool up; };
    for (const Try t : {Try{"on-the-floor", 5, false}, Try{"under-the-roof", 30, true}, Try{"on-the-roof", 50, false}, Try{"below-it-all", 0, true}, Try{"nearer-the-floor", 8, false},
                        Try{"nearer-the-roof", 26, true}, Try{"high-above", 90, false}, Try{"in-the-roof", 45, false}})
        for (const bool turned : {false, true}) {
            SketchPlane p = topPlane();
            p.origin.y = t.high;
            if (turned) { p.n = Vector3Negate(p.n); p.v = Vector3Negate(p.v); }
            report(drillsForward(r, p, c) == (t.up != turned), std::string("drill-") + t.name + (turned ? "-turned" : ""), t.up ? "should go up" : "should go down");
        }
}

void checkTightCorners() {
    for (const float size : {1.9f, 3.0f}) {  // around corners with a radius of 2
        Maker m;
        m.box(40, 30, 20);
        std::vector<EdgeRef>& edges = m.at(m.fillet(2, [](Vector3 p) { return is(std::fabs(p.x), 20) && is(std::fabs(p.z), 15); })).edges;
        edges.erase(std::remove_if(edges.begin(), edges.end(), [](const EdgeRef& e) { return is(e.a.y, e.b.y); }), edges.end());
        m.fillet(size, [](Vector3 p) { return is(p.y, 20); });
        const std::string said = m.build().errors.back();
        report(said.empty() == (size < 2), size < 2 ? "tight-corner-fits" : "tight-corner-warns", said.empty() ? "no message" : said);
    }
}

void checkThreadsStay() {
    Maker m;  // the wall of a threaded hole is not pushed about
    m.box(30, 30, 20);
    Feature h;
    h.sketchId = m.sketch(20, {{0, 0, 8, 0}}); h.shapeId = 1; h.cut = true; h.distance = 12; h.holeKind = kHoleThread; h.pitch = 1.25f;
    m.add(h, FeatureType::Hole);
    const BuildResult r = m.build();
    EdgeRef flank;
    for (const Triangle3& t : r.tris) {
        const Vector3 mid = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3);
        if (mid.y > 12 && mid.y < 16 && std::hypot(mid.x, mid.z) < 4.5f && std::fabs(t.normal.y) > 0.3f && std::fabs(t.normal.y) < 0.95f) { flank.a = flank.b = mid; flank.n1 = t.normal; break; }
    }
    const int pull = m.onFaces(FeatureType::PressPull, {flank}, 0.4f);
    refuses("thread-not-pulled", m, pull, "That is a thread");
}

// Two inside roundings that meet at an outside corner run on until they meet, all the way round the foot of a post.
void checkFootOfAPost() {
    const float r = 4;
    const auto post = [&](bool bevel, float plate) {
        Maker m;
        m.box(plate, plate, 10);
        m.extrude(m.sketch(10, {{0, 0, 30, 20}}), 30);
        m.at(m.fillet(r, [](Vector3 p) { return is(p.y, 10) && std::fabs(p.x) < 15.1f && std::fabs(p.z) < 10.1f; })).edgeChamfer = bevel;
        return m;
    };
    for (const bool bevel : {false, true}) {
        Maker m = post(bevel, 80);
        // the profile beside each side, and in each corner a square with the lower of the two: that is the profile's area for each
        // bit of height, squared: height h over the plate is there from the corner to where the profile is that high
        double corner = 0;
        const int steps = 20000;
        const float side = r * (bevel ? 0.5f : 1 - PI / 4) * r;
        for (int k = 0; k < steps; k++) {
            const double h = r * (k + 0.5) / steps, wide = bevel ? r - h : r - std::sqrt(r * r - (r - h) * (r - h));
            corner += wide * wide * r / steps;
        }
        const double want = 80 * 80 * 10 + 30 * 20 * 30 + 2 * (30 + 20) * side + 4 * corner;
        expect(bevel ? "foot-of-post-bevel" : "foot-of-post", m, want, 1e-4);
        const int thin = filmsOf(m);
        report(thin == 0, bevel ? "foot-of-post-bevel-lines" : "foot-of-post-lines", std::to_string(thin) + " thin lines");
    }
}

}  // namespace

int checkMend() {
    s_failures = 0;
    checkDrillsIntoThePart();
    checkThreadsStay();
    checkTightCorners();
    checkFootOfAPost();
    checkRoundingsFollow();
    checkTaperedKnob();
    checkThroughTheWall();
    checkThinWalls();
    checkOneOfARing();
    checkWindow();
    checkEdgeComesBack();
    return s_failures;
}
