// Self-checks (--check) for the shortcuts that keep large designs quick, and for files that went wrong:
// a shortcut must give exactly what doing it the long way gives.

#include "Check.h"
#include "Parameters.h"
#include "Demos.h"
#include "Document.h"
#include "Expr.h"
#include "Modeler.h"
#include "Pick.h"
#include "TimeLimit.h"
#include "raymath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <random>
#include <string>

namespace {

int report(const char* name, bool ok, const std::string& what) {
    std::printf("%-26s %s (%s)\n", name, ok ? "ok" : "FAILED", what.c_str());
    return ok ? 0 : 1;
}

// Building again from the first change gives the same part as building everything.
int checkBuildMemory() {
    int bad = 0, done = 0;
    std::string where;
    std::mt19937 dice(7);
    for (int demo : {2, 5, 8, 18, 26, 33, 38}) {
        Document doc = makeDemo(demo);
        auto memory = makeBuildMemory();
        for (int step = 0; step < 8; step++) {
            applyParameters(doc);
            updateAttachedPlanes(doc);
            BuildResult quick = buildModel(doc, memory.get()), full = buildModel(doc);
            bool same = quick.errors == full.errors && quick.bodyIds == full.bodyIds && quick.lostEdges.size() == full.lostEdges.size();
            std::vector<BodyStats> a = bodyStats(quick), b = bodyStats(full);
            for (size_t k = 0; same && k < a.size(); k++) same = std::fabs(a[k].volume - b[k].volume) < 1e-4 * std::max(1.0, b[k].volume);
            // the faces, and which step made what, are kept from earlier builds too
            std::map<int, double> madeA, madeB;
            for (const auto& [from, to] : {std::make_pair(&quick, &madeA), std::make_pair(&full, &madeB)})
                for (size_t k = 0; k < from->tris.size(); k++) {
                    const Triangle3& t = from->tris[k];
                    (*to)[from->triFeature[k]] += Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2;
                }
            for (const auto& [id, area] : madeB) same = same && std::fabs(area - madeA[id]) < 1e-3 * std::max(1.0, area);
            const BuildResult picks = buildModelBefore(doc, -1, memory.get()), fresh = buildModelBefore(doc, -1);
            auto faces = [](const BuildResult& r) {
                std::map<int, double> big;
                for (size_t k = 0; k < r.tris.size(); k++) big[r.triFace[k]] += Vector3Length(Vector3CrossProduct(Vector3Subtract(r.tris[k].b, r.tris[k].a), Vector3Subtract(r.tris[k].c, r.tris[k].a))) / 2;
                return std::count_if(big.begin(), big.end(), [](const auto& f) { return f.second > 0.01; });
            };
            same = same && picks.triFace.size() == picks.tris.size() && faces(picks) == faces(fresh);
            done++;
            if (!same) { bad++; where = ", demo " + std::to_string(demo) + " step " + std::to_string(step); }
            rememberPicks(doc, full);
            Feature& f = doc.features[dice() % doc.features.size()];
            switch (dice() % 4) {
            case 0: f.suppressed = !f.suppressed; break;
            case 1: f.distance *= 0.9f; break;
            case 2: f.distance += 1; f.edgeSize *= 0.8f; break;
            case 3: if (!f.shapes.empty()) { f.shapes[0].w *= 1.1f; f.shapes[0].diameter *= 1.1f; } else f.cut = !f.cut; break;
            }
        }
    }
    return report("build-memory", bad == 0, std::to_string(done) + " builds after a change, " + std::to_string(bad) + " differ" + where);
}

// Copies are made in groups: the right number of them, in the right places.
int checkCopies() {
    std::string bad;
    auto volume = [&](int count, int rows, bool circular) {
        Document doc;
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.plane = topPlane();
        Shape s;
        s.id = sk.nextShapeId++; s.type = ShapeType::Rect; s.pos = {circular ? 40.0f : 0.0f, -2}; s.w = 10; s.h = 4;
        sk.shapes.push_back(s);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.sketchId = sk.id; e.shapeId = 1; e.distance = 5;
        Feature p;
        p.id = doc.nextId++; p.type = FeatureType::Pattern; p.sourceId = 0; p.count = count; p.count2 = rows; p.circular = circular; p.angle = 360;
        p.spacing = 7; p.spacing2 = 9; p.direction = circular ? 1 : 0; p.direction2 = 2;
        doc.features = {sk, e, p};
        BuildResult r = buildModel(doc);
        for (const std::string& err : r.errors) if (!err.empty()) bad = err;
        double v = 0;
        for (const BodyStats& b : bodyStats(r)) v += b.volume;
        return v;
    };
    // 10 wide, one every 7: they overlap. The rows (4 wide, one every 9) and the round ones don't.
    for (int n : {2, 3, 7, 13, 64, 200}) {
        double want = (7.0 * (n - 1) + 10) * 4 * 5, got = volume(n, 1, false);
        if (std::fabs(got - want) > 0.01 * n) bad = std::to_string(n) + " in a row: " + std::to_string(got) + " for " + std::to_string(want);
    }
    if (double got = volume(6, 5, false); std::fabs(got - 45 * 4 * 5 * 5) > 0.1) bad = "6 x 5: " + std::to_string(got);
    if (double got = volume(11, 1, true); std::fabs(got - 11 * 200) > 0.1) bad = "11 round: " + std::to_string(got);
    return report("copies", bad.empty(), bad.empty() ? "rows, grids and circles of copies" : bad);
}

// Work that takes too long is broken off, and quick work isn't touched.
int checkTimeLimit() {
    using manifold::Manifold;
    auto heavy = [] {
        std::vector<Manifold> balls;
        for (int i = 0; i < 300; i++) balls.push_back(Manifold::Sphere(10, 128).Translate({i * 0.37, i * 0.11, 0}));
        return Manifold::BatchBoolean(balls, manifold::OpType::Add);
    };
    auto t0 = std::chrono::steady_clock::now();
    bool stopped, kept;
    {
        TimeLimit limit(0.2);
        stopped = limit.settle(heavy()).IsEmpty() && limit.over();
    }
    double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    {
        TimeLimit limit(60);
        kept = std::fabs(limit.settle(Manifold::Cube({2, 3, 4})).Volume() - 24) < 1e-9 && !limit.over();
    }
    return report("time-limit", stopped && kept && took < 5, "broken off after " + std::to_string(took).substr(0, 4) + " s");
}

// A shell that is stopped: the step stays and says so, also after a quick rebuild, and can be let run to the end.
int checkStoppedStep() {
    std::string bad;
    auto want = [&](bool ok, const char* what) { if (!ok) bad += (bad.empty() ? "" : "; ") + std::string(what); };
    Document doc = makeDemo(10);
    applyParameters(doc);
    updateAttachedPlanes(doc);
    Feature shell;
    shell.id = doc.nextId++; shell.type = FeatureType::BodyShell; shell.name = "Shell"; shell.wall = 2; shell.body = 1;
    const double before = g_stepSeconds;
    g_stepSeconds = 0.02;
    doc.features.push_back(shell);
    Feature move;
    move.id = doc.nextId++; move.type = FeatureType::Move; move.name = "Move"; move.body = 1; move.angle = 0; move.move = {5, 0, 0};
    doc.features.push_back(move);
    auto memory = makeBuildMemory();
    BuildResult r = buildModel(doc, memory.get());
    const size_t at = doc.features.size() - 2;
    want(r.timedOut.count(shell.id) && !r.errors[at].empty() && !r.empty && r.errors[at + 1].empty(), "stopped, and the rest is built");
    doc.features.back().move.x = 9;
    r = buildModel(doc, memory.get());
    want(r.timedOut.count(shell.id) && !r.errors[at].empty(), "still marked after a quick rebuild");
    Document back;
    std::string err;
    want(loadDocument(saveDocument(doc), back, err) && back.features.size() == doc.features.size() && !back.features[at].runToEnd, "kept in the file");
    double solid = bodyStats(r)[0].volume;
    back.features[at].runToEnd = true;
    Document again;
    want(loadDocument(saveDocument(back), again, err) && again.features[at].runToEnd, "the choice is saved");
    r = buildModel(again, memory.get());
    want(r.timedOut.empty() && r.errors[at].empty() && bodyStats(r)[0].volume < solid * 0.95, "runs to the end when it may");
    g_stepSeconds = before;
    return report("stopped-step", bad.empty(), bad.empty() ? "stays in the timeline and the file, can run to the end" : "not so: " + bad);
}

// The tree finds the same triangle as trying them all.
int checkPicking() {
    int bad = 0, hits = 0;
    std::mt19937 dice(3);
    std::uniform_real_distribution<float> r(-1, 1);
    for (int demo : {2, 26}) {
        BuildResult b = buildModel(makeDemo(demo));
        Vector3 mid = Vector3Scale(Vector3Add(b.boundsMin, b.boundsMax), 0.5f);
        float size = Vector3Distance(b.boundsMin, b.boundsMax);
        for (int k = 0; k < 400; k++) {
            Vector3 from = Vector3Add(mid, Vector3Scale(Vector3Normalize({r(dice), r(dice), r(dice)}), size * (k % 5 ? 2.0f : 0.1f)));
            Vector3 to = Vector3Add(mid, Vector3Scale({r(dice), r(dice), r(dice)}, size * 0.4f));
            Ray ray = {from, Vector3Normalize(Vector3Subtract(to, from))};
            float best = 1e30f;
            for (const Triangle3& t : b.tris)
                if (RayCollision c = GetRayCollisionTriangle(ray, t.a, t.b, t.c); c.hit) best = std::min(best, c.distance);
            TriangleHit h = hitPart(b, ray);
            if (bool(h) != (best < 1e29f) || (h && std::fabs(h.distance - best) > 1e-3f)) bad++;
            hits += h ? 1 : 0;
        }
    }
    // hidden bodies are looked through; a plate's top is one face with a loop round it and one per hole
    Document d = makeDemo(8);
    BuildResult b = buildModel(d);
    Vector3 mid = Vector3Scale(Vector3Add(b.boundsMin, b.boundsMax), 0.5f);
    Ray down = {{mid.x, b.boundsMax.y + 50, mid.z}, {0, -1, 0}};
    TriangleHit first = hitPart(b, down);
    TriangleHit none = hitPart(b, down, [](int, Vector3) { return false; });
    float area = 0;
    std::vector<int> members;
    bool face = first && !flatFaceLoops(b, first.tri, &area, &members).empty() && area > 0 && std::is_sorted(members.begin(), members.end()) &&
                std::binary_search(members.begin(), members.end(), first.tri);
    bool ok = bad == 0 && hits > 100 && first && !none && face;
    return report("picking", ok, std::to_string(hits) + " hits, " + std::to_string(bad) + " differ");
}

// The coloured area of a shape is as big as the shape without its holes.
int checkFill() {
    Feature sk;
    sk.type = FeatureType::Sketch;
    auto add = [&](int id, ShapeType type, Vector2 pos, float w, float h, float dia) {
        Shape s;
        s.id = id; s.type = type; s.pos = pos; s.w = w; s.h = h; s.diameter = dia;
        sk.shapes.push_back(s);
    };
    add(1, ShapeType::Rect, {0, 0}, 100, 60, 0);
    for (int k = 0; k < 40; k++) add(2 + k, ShapeType::Rect, {5.0f + k % 10 * 9, 5.0f + k / 10 * 12}, 4, 4, 0);
    add(60, ShapeType::Rect, {6, 6}, 1, 1, 0);  // inside a hole: already gone
    Polygon2 outer;
    std::vector<Polygon2> holes;
    bool ok = regionFor(sk, 1, outer, holes) && holes.size() == 40;
    double area = 0;
    std::vector<Vector2> t = fillTriangles(outer, holes);
    for (size_t i = 0; i + 2 < t.size(); i += 3)
        area += std::fabs((t[i + 1].x - t[i].x) * (t[i + 2].y - t[i].y) - (t[i + 2].x - t[i].x) * (t[i + 1].y - t[i].y)) / 2;
    ok = ok && std::fabs(area - (6000 - 40 * 16)) < 0.1;
    size_t before = shapesPrint(sk);
    sk.shapes[3].w += 0.01f;
    ok = ok && shapesPrint(sk) != before;
    return report("shape-fill", ok, std::to_string(holes.size()) + " holes, " + std::to_string((int)std::lround(area)) + " mm2");
}

// Bad numbers and bad text must not stop a design from being saved and opened again.
int checkBrokenFiles() {
    Document d = makeDemo(2);
    d.features.back().distance = INFINITY;
    d.features[0].name = "caf\xE9";  // not UTF-8
    std::string text = saveDocument(d), error;
    Document back;
    bool ok = loadDocument(text, back, error) && back.features.size() == d.features.size() && std::isfinite(back.features.back().distance);
    double v = 0;
    ok = ok && !evalExpr("9999999 * 9999999", {}, v, error) && evalExpr("20 * 2", {}, v, error) && v == 40;
    Document a = makeDemo(2), b = a;
    ok = ok && sameDocument(a, b);
    b.features[0].shapes[0].w += 1;
    ok = ok && !sameDocument(a, b);
    return report("broken-files", ok, "a number and a name that went wrong");
}

}  // namespace

// A design with a long timeline: plates side by side, each with a rounded post, holes and a row of ribs on it. `count` steps or a few more.
Document longTimeline(int count) {
    Document doc;
    auto sketch = [&](float y, std::vector<Shape> shapes) {
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch" + std::to_string(sk.id); sk.plane = topPlane(); sk.plane.origin.y = sk.planeOffset = y;
        for (Shape& s : shapes) { s.id = sk.nextShapeId++; sk.shapes.push_back(s); }
        doc.features.push_back(sk);
        return sk.id;
    };
    auto shape = [](ShapeType type, Vector2 at, float w, float h, float dia) { Shape s; s.type = type; s.pos = at; s.w = w; s.h = h; s.diameter = dia; return s; };
    auto pull = [&](int from, float by, bool cut, int body) {
        Feature f;
        f.id = doc.nextId++; f.type = FeatureType::Extrude; f.name = "Extrude" + std::to_string(f.id); f.sketchId = from; f.shapeId = 1; f.distance = by; f.cut = cut; f.body = body;
        doc.features.push_back(f);
    };
    for (int n = 0; (int)doc.features.size() < count; n++) {
        const float x = 70.0f * (n % 6), y = 50.0f * (n / 6);
        const int body = n + 1;
        pull(sketch(0, {shape(ShapeType::Rect, {x, y}, 60, 40, 0)}), 5, false, body);
        pull(sketch(5, {shape(ShapeType::Circle, {x + 30, y + 20}, 0, 0, 16)}), 12, false, body);
        for (int k = 0; k < 4; k++) pull(sketch(5, {shape(ShapeType::Circle, {x + 6 + 48 * (k % 2), y + 6 + 28.0f * (k / 2)}, 0, 0, 4)}), -6, true, body);
        for (int k = 0; k < 3; k++) pull(sketch(5, {shape(ShapeType::Rect, {x + 12, y + 8 + 11 * k}, 36, 1.5f, 0)}), 6, false, body);
    }
    return doc;
}

// How long one design takes to build, whole and after a change to a step, and how much there was of all parts made: two versions
// of the program that make the same parts print the same second line. (--check --only time part.pcad)
int timeEdits(const std::string& name, Document doc) {
    using Clock = std::chrono::steady_clock;
    double volume = 0, area = 0;  // of all parts that were made
    uint64_t print = 1469598103934665603ull;
    auto add = [&](const void* data, size_t bytes) {
        for (size_t i = 0; i < bytes; i++) print = (print ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
    };
    auto build = [&](Document& d, BuildMemory* memory, BuildResult& r) {
        applyParameters(d);
        updateAttachedPlanes(d);
        const auto t0 = Clock::now();
        r = buildModel(d, memory);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        rememberPicks(d, r);
        for (const BodyStats& b : bodyStats(r)) { volume += b.volume; area += b.area; add(&b.body, sizeof b.body); }
        for (const std::string& e : r.errors) add(e.data(), e.size() + 1);
        return ms;
    };
    auto memory = makeBuildMemory();
    BuildResult r;
    const double whole = build(doc, memory.get(), r);
    build(doc, memory.get(), r);
    std::vector<std::pair<double, std::string>> took;
    double again = 0;
    std::vector<size_t> steps;
    for (size_t i = 0; i < doc.features.size(); i++)
        if (const FeatureType t = doc.features[i].type; t == FeatureType::Extrude || t == FeatureType::Revolve || t == FeatureType::EdgeFillet) steps.push_back(i);
    const size_t apart = std::max<size_t>(1, (steps.size() + 11) / 12);  // a dozen of them, all through the timeline
    for (size_t n = 0; n < steps.size(); n += apart) {
        const size_t i = steps[n];
        const FeatureType type = doc.features[i].type;
        double ms = 0;
        for (int k = 0; k < 3; k++) {  // as the arrow is pulled
            Feature& f = doc.features[i];  // (never back to a size it had: that would be known already)
            float& size = type == FeatureType::EdgeFillet ? f.edgeSize : type == FeatureType::Revolve ? f.angle : f.distance;
            size *= 0.99f;
            const double one = build(doc, memory.get(), r);
            if (k) ms += one / 2;
        }
        took.push_back({ms, doc.features[i].name});
        again += ms;
    }
    std::sort(took.rbegin(), took.rend());
    std::printf("%-18s %6zu triangles, whole %5.0f ms, change", name.c_str(), r.tris.size(), whole);
    if (!took.empty()) std::printf(" %4.0f ms on average, %4.0f at most (%s)", again / took.size(), took[0].first, took[0].second.c_str());
    std::printf("\n%-18s in all %.9g mm3, %.9g mm2, bodies and messages %016llx\n", "", volume, area, (unsigned long long)print);
    return 0;
}

int checkSpeed() { return checkBuildMemory() + checkCopies() + checkTimeLimit() + checkStoppedStep() + checkPicking() + checkFill() + checkBrokenFiles(); }
