// Self-checks (--check) for the shortcuts that keep large designs quick, and for files that went wrong:
// a shortcut must give exactly what doing it the long way gives.

#include "Check.h"
#include "Demos.h"
#include "Document.h"
#include "Expr.h"
#include "Modeler.h"
#include "Pick.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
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

int checkSpeed() { return checkBuildMemory() + checkPicking() + checkFill() + checkBrokenFiles(); }
