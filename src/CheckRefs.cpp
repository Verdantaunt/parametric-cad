// Checks for features that follow the part (FaceRefs.cpp): pick a face or edge at one size, change something earlier,
// and compare with the same part made at the new size from the start.
#include "Check.h"
#include "Parameters.h"
#include "Modeler.h"
#include "PartEdges.h"
#include "Pick.h"
#include "SketchSnap.h"
#include "SketchSolver.h"
#include "SketchEdit.h"
#include "raymath.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

Shape rect(Feature& sk, float x, float y, float w, float h, float r = 0) {
    Shape s;
    s.id = sk.nextShapeId++; s.type = ShapeType::Rect; s.pos = {x, y}; s.w = w; s.h = h; s.radius = r;
    return s;
}

Shape circle(Feature& sk, float x, float y, float d) {
    Shape s;
    s.id = sk.nextShapeId++; s.type = ShapeType::Circle; s.pos = {x, y}; s.diameter = d;
    return s;
}

Shape lines(Feature& sk, std::vector<Vector2> pts) {
    Shape s;
    s.id = sk.nextShapeId++; s.type = ShapeType::Polyline; s.pts = std::move(pts); s.closed = true;
    return s;
}

// A design made step by step, building after every pick like the program does.
struct Maker {
    Document doc;

    BuildResult build() {
        applyParameters(doc);
        updateAttachedPlanes(doc);
        BuildResult r = buildModel(doc);
        rememberPicks(doc, r);
        return r;
    }
    int add(Feature f, FeatureType t, const char* name) {
        f.id = doc.nextId++; f.type = t; f.name = name;
        doc.features.push_back(f);
        return f.id;
    }
    Feature& operator[](const char* name) {
        for (Feature& f : doc.features) if (f.name == name) return f;
        static Feature none;
        std::printf("FAIL no feature %s\n", name);
        s_failures++;
        return none;
    }
    int sketch(const char* name, SketchPlane plane, const std::function<void(Feature&)>& draw, const char* on = "Top") {
        Feature f;
        f.plane = plane; f.planeName = on; f.hidden = true;
        draw(f);
        return add(f, FeatureType::Sketch, name);
    }
    int extrude(const char* name, int sketchId, float d, bool cut = false, int body = 1) {
        Feature f;
        f.sketchId = sketchId; f.shapeId = 1; f.distance = d; f.cut = cut; f.body = body;
        return add(f, FeatureType::Extrude, name);
    }
    // Fillet every sharp edge piece whose two ends pass the test.
    int fillet(const char* name, float size, const std::function<bool(Vector3)>& at, int body = 1) {
        BuildResult r = build();
        Feature f;
        f.edgeSize = size; f.body = body;
        for (size_t k = 0; k < r.edges.size(); k++)
            if (r.edgeBody[k] == body && at(r.edges[k].first) && at(r.edges[k].second))
                f.edges.push_back({r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]});
        int id = add(f, FeatureType::EdgeFillet, name);
        build();
        return id;
    }
};

bool is(float a, float b) { return std::fabs(a - b) < 2e-3f; }

double volume(const BuildResult& r) {
    double v = 0;
    for (const BodyStats& b : bodyStats(r)) v += b.volume;
    return v;
}

Vector3 centre(const BuildResult& r) {
    Vector3 c{0, 0, 0};
    double v = 0;
    for (const BodyStats& b : bodyStats(r)) { c = Vector3Add(c, Vector3Scale(b.centre, (float)b.volume)); v += b.volume; }
    return v > 0 ? Vector3Scale(c, (float)(1 / v)) : c;
}

std::string problems(const Document& doc, const BuildResult& r) {
    std::string out;
    for (size_t i = 0; i < r.errors.size(); i++)
        if (!r.errors[i].empty()) out += (out.empty() ? "" : "; ") + doc.features[i].name + ": " + r.errors[i];
    return out;
}

// `make(size)` builds the design with its picks made at that size; `change` turns the first size into the second.
void compare(const char* name, const std::function<Maker()>& before, const std::function<void(Maker&)>& change, const std::function<Maker()>& after) {
    Maker m = before();
    double v0 = volume(m.build());
    // through a file, as after opening it again
    Document again;
    std::string err;
    if (!loadDocument(saveDocument(m.doc), again, err)) { report(false, name, "could not open its own file: " + err); return; }
    m.doc = again;
    change(m);
    BuildResult r = m.build();
    double got = volume(r);
    double twice = volume(m.build());  // building again must not drift
    Maker fresh = after();
    BuildResult rf = fresh.build();
    double want = volume(rf);
    std::string bad = problems(m.doc, r) + problems(fresh.doc, rf);
    bool ok = bad.empty() && std::fabs(got - want) < 1e-3 * want && std::fabs(twice - got) < 1e-3 && std::fabs(v0 - want) > 1 &&
              Vector3Distance(centre(r), centre(rf)) < 0.005f;  // the same volume on the wrong hole is wrong
    char buf[200];
    std::snprintf(buf, sizeof buf, "%.1f mm3 (want %.1f, was %.1f) %s", got, want, v0, bad.c_str());
    report(ok, name, buf);
}

}  // namespace

int checkFaceRefs() {
    s_failures = 0;
    SketchPlane top = topPlane();

    // The top rim of a box, and one upright edge.
    auto box = [&](float w, float d, float h, float corner) {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) { f.shapes.push_back(rect(f, 0, 0, w, d, corner)); });
        m.extrude("Box", s, h);
        return m;
    };
    auto rim = [&](float w, float d, float h, float corner = 0) {
        Maker m = box(w, d, h, corner);
        m.fillet("Fillet", 2, [=](Vector3 p) { return is(p.y, h); });
        return m;
    };
    compare("refs-rim", [&] { return rim(40, 30, 10); }, [](Maker& m) { m["S"].shapes[0].w = 70; m["S"].shapes[0].h = 50; m["Box"].distance = 25; }, [&] { return rim(70, 50, 25); });
    compare("refs-round-corners", [&] { return rim(40, 30, 10, 5); }, [](Maker& m) { m["S"].shapes[0].w = 70; m["S"].shapes[0].radius = 9; }, [&] { return rim(70, 30, 10, 9); });
    compare("refs-corners-added", [&] { return rim(40, 30, 10); }, [](Maker& m) { m["S"].shapes[0].radius = 8; }, [&] { return rim(40, 30, 10, 8); });
    auto post = [&](float w, float h) {
        Maker m = box(w, 30, h, 0);
        m.fillet("Fillet", 4, [=](Vector3 p) { return is(p.x, w) && is(p.z, 0); });
        return m;
    };
    compare("refs-upright-edge", [&] { return post(40, 10); }, [](Maker& m) { m["S"].shapes[0].w = 25; m["Box"].distance = 33; }, [&] { return post(25, 33); });

    // A hole in a plate: its rim, when the hole grows and moves and the plate gets thicker.
    auto hole = [&](float x, float dia, float h) {
        Maker m = box(80, 40, h, 0);
        int s = m.sketch("HoleSketch", top, [&](Feature& f) { f.shapes.push_back(circle(f, x, 20, dia)); });
        m.extrude("Cut", s, 100, true);
        m.fillet("Fillet", 1.5f, [=](Vector3 p) { return is(p.y, h) && std::fabs(std::hypot(p.x - x, p.z + 20) - dia / 2) < 0.01f; });
        return m;
    };
    compare("refs-hole-rim", [&] { return hole(20, 10, 8); }, [](Maker& m) { m["HoleSketch"].shapes[0].pos.x = 55; m["HoleSketch"].shapes[0].diameter = 24; m["Box"].distance = 14; }, [&] { return hole(55, 24, 14); });

    // An edge cut in two by a slot made earlier in the timeline later on, and joined again.
    auto slotted = [&](float slot) {
        Maker m = box(60, 30, 10, 0);
        int s = m.sketch("SlotSketch", top, [&](Feature& f) { f.shapes.push_back(rect(f, 20, -5, slot, 15)); });
        m.extrude("Slot", s, 50, true);
        m.fillet("Fillet", 2, [](Vector3 p) { return is(p.y, 10) && is(p.z, 0); });
        return m;
    };
    compare("refs-edge-split", [&] { Maker m = slotted(10); m["Slot"].suppressed = true; m["Fillet"].edges.clear(); BuildResult r = buildModelBefore(m.doc, m["Fillet"].id);
                                    for (size_t k = 0; k < r.edges.size(); k++) if (is(r.edges[k].first.y, 10) && is(r.edges[k].second.y, 10) && is(r.edges[k].first.z, 0) && is(r.edges[k].second.z, 0))
                                        m["Fillet"].edges.push_back({r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, false});
                                    m.build(); return m; },
            [](Maker& m) { m["Slot"].suppressed = false; }, [&] { return slotted(10); });
    // Only the left part picked: the right part must stay sharp when the slot gets wider.
    auto half = [&](float slot) {
        Maker m = slotted(slot);
        m["Fillet"].edges.clear();
        m.doc.features.pop_back();
        m.fillet("Fillet", 2, [](Vector3 p) { return is(p.y, 10) && is(p.z, 0) && p.x < 20.01f; });
        return m;
    };
    compare("refs-one-of-two", [&] { return half(10); }, [](Maker& m) { m["SlotSketch"].shapes[0].w = 28; }, [&] { return half(28); });

    // Turned parts: the rim of a cylinder made by revolving.
    auto turned = [&](float r1, float h) {
        Maker m;
        int s = m.sketch("S", frontPlane(), [&](Feature& f) { f.shapes.push_back(lines(f, {{0, 0}, {r1, 0}, {r1, h}, {5, h}, {5, h + 6}, {0, h + 6}})); }, "Front");
        Feature f;
        f.sketchId = s; f.shapeId = 1; f.axis = 1; f.angle = 360;
        m.add(f, FeatureType::Revolve, "Turn");
        m.fillet("Fillet", 1.5f, [=](Vector3 p) { return is(p.y, h) && std::hypot(p.x, p.z) > r1 - 0.1f; });
        return m;
    };
    compare("refs-revolve", [&] { return turned(12, 10); }, [](Maker& m) { auto& p = m["S"].shapes[0].pts; p[1].x = p[2].x = 20; p[2].y = p[3].y = 15; p[4].y = p[5].y = 21; }, [&] { return turned(20, 15); });

    // The holes of a pattern keep their own fillets when the spacing changes.
    auto pattern = [&](float gap, int which) {
        Maker m = box(120, 40, 8, 0);
        int s = m.sketch("HoleSketch", top, [&](Feature& f) { f.shapes.push_back(circle(f, 15, 20, 8)); });
        int cut = m.extrude("Cut", s, 100, true);
        Feature f;
        f.sourceId = cut; f.count = 3; f.spacing = gap; f.direction = 0;
        m.add(f, FeatureType::Pattern, "Pattern");
        m.fillet("Fillet", 1.5f, [=](Vector3 p) { return is(p.y, 8) && std::fabs(std::hypot(p.x - 15 - gap * which, p.z + 20) - 4) < 0.01f; });
        return m;
    };
    for (int which : {1, 2})
        compare(which == 1 ? "refs-pattern-middle" : "refs-pattern-last", [&] { return pattern(20, which); }, [](Maker& m) { m["Pattern"].spacing = 34; m["Box"].distance = 8; m["HoleSketch"].shapes[0].diameter = 8; m["S"].shapes[0].w = 121; },
                [&] { Maker m = pattern(34, which); m["S"].shapes[0].w = 121; return m; });

    // After a Move the names still hold.
    auto movedBox = [&](float w, float up, float deg) {
        Maker m = box(w, 30, 10, 0);
        Feature f;
        f.move = {0, up, 0}; f.angle = deg; f.moveAxis = 1;
        m.add(f, FeatureType::Move, "Move");
        m.fillet("Fillet", 2, [=](Vector3 p) { return is(p.y, 10 + up); });
        return m;
    };
    compare("refs-moved-body", [&] { return movedBox(40, 5, 30); }, [](Maker& m) { m["Move"].move.y = 12; m["Move"].angle = 75; m["S"].shapes[0].w = 55; }, [&] { return movedBox(55, 12, 75); });

    // A point added to the outline renumbers its lines: the picked edge is still the same one.
    auto outline = [&](bool extra, float w) {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) {
            std::vector<Vector2> p = {{0, 0}, {w, 0}, {w, 30}, {0, 30}};
            if (extra) p.insert(p.begin() + 1, Vector2{20, -6});
            f.shapes.push_back(lines(f, p));
        });
        m.extrude("Box", s, 10);
        m.fillet("Fillet", 2, [=](Vector3 p) { return is(p.y, 10) && is(p.z, -30); });
        return m;
    };
    compare("refs-point-added", [&] { return outline(false, 40); }, [](Maker& m) { auto& p = m["S"].shapes[0].pts; p.insert(p.begin() + 1, Vector2{20, -6}); }, [&] { return outline(true, 40); });
    compare("refs-point-and-size", [&] { return outline(false, 40); }, [](Maker& m) { auto& p = m["S"].shapes[0].pts; p[1].x = p[2].x = 48; p.insert(p.begin() + 1, Vector2{20, -6}); }, [&] { return outline(true, 48); });

    // A sketch on a side that starts to lean: the boss stands square on it. Two pillars of the same height: a boss on the
    // second one follows that one, not the first.
    auto leaning = [&](float lean) {
        Maker m;
        int s = m.sketch("S", frontPlane(), [&](Feature& f) { f.shapes.push_back(lines(f, {{0, 0}, {40, 0}, {40 + lean, 30}, {0, 30}})); }, "Front");
        m.extrude("Box", s, 40);
        Vector3 n = Vector3Normalize({30, -lean, 0});
        int s2 = m.sketch("Side", planeFromFace({40 + lean / 2, 15, 20}, n), [&](Feature& f) { f.shapes.push_back(circle(f, -20, 0, 10)); }, "Face");
        Feature& sk = m["Side"];
        sk.shapes[0].pos = sk.plane.to2D({40 + lean / 2, 15, 20});
        m.extrude("Boss", s2, 12);
        return m;
    };
    compare("refs-leaning-face", [&] { return leaning(0); }, [](Maker& m) { m["S"].shapes[0].pts[2].x = 52; }, [&] { return leaning(12); });
    auto pillars = [&](float second) {
        Maker m = box(20, 20, 30, 0);
        int s = m.sketch("S2", top, [&](Feature& f) { f.shapes.push_back(rect(f, 50, 0, 20, 20)); });
        m.extrude("Second", s, second);
        BuildResult r = m.build();
        int cap = 0, owner = -1;
        for (size_t t = 0; t < r.tris.size(); t++)
            if (r.tris[t].normal.y > 0.9f && r.tris[t].a.x > 45) owner = r.triFeature[t];
        int s2 = m.sketch("OnTop", planeFromFace({60, second, -10}, {0, 1, 0}), [&](Feature& f) { f.shapes.push_back(circle(f, 60, 10, 10)); }, "Face");
        m["OnTop"].attachFeature = findCapFace(m.doc, {60, second, -10}, {0, 1, 0}, cap, owner);
        m["OnTop"].attachCap = cap;
        m.extrude("Boss", s2, 5);
        return m;
    };
    compare("refs-right-pillar", [&] { return pillars(30); }, [](Maker& m) { m["Second"].distance = 18; }, [&] { return pillars(18); });

    // Press pull on a side face, and a shell open to the top of a box that turns out to be higher.
    auto pulled = [&](float w) {
        Maker m = box(w, 30, 20, 0);
        Feature f;
        f.distance = 7; f.edges = {{{w, 10, -15}, {}, {1, 0, 0}, {}, false}};
        m.add(f, FeatureType::PressPull, "Pull");
        m.build();
        return m;
    };
    compare("refs-press-pull", [&] { return pulled(40); }, [](Maker& m) { m["S"].shapes[0].w = 66; }, [&] { return pulled(66); });
    auto shelled = [&](float h) {
        Maker m = box(40, 30, h, 0);
        Feature f;
        f.wall = 2; f.edges = {{{0, h, 0}, {0, h, 0}, {0, 1, 0}, {}, false}};
        m.add(f, FeatureType::BodyShell, "Shell");
        m.build();
        return m;
    };
    compare("refs-shell", [&] { return shelled(20); }, [](Maker& m) { m["Box"].distance = 31; }, [&] { return shelled(31); });

    // A lid jointed onto a box, on a hinge: both follow, also when it is built twice.
    {
        Maker m = box(40, 30, 20, 0);
        int s = m.sketch("LidSketch", top, [&](Feature& f) { f.shapes.push_back(rect(f, 100, 0, 40, 30)); });
        m.extrude("Lid", s, 3, false, 2);
        Feature j;
        j.body = 2; j.sourceId = 1; j.distance = 0; j.angle = 0; j.motion = 3;
        j.edges = {{{120, 0, -15}, {}, {0, -1, 0}, {}, false}, {{20, 20, -15}, {}, {0, 1, 0}, {}, false}};
        j.hingeA = {0, 20, 0}; j.hingeB = {0, 20, -30};
        m.add(j, FeatureType::Joint, "Joint");
        m.build();
        m["Box"].distance = 45;
        m.build();
        BuildResult r = m.build();
        int id = m["Joint"].id;
        float y = r.jointHinges.count(id) ? r.jointHinges[id].a.y : -1, lid = r.jointFaces.count(id) ? r.jointFaces[id].second.y : -1;
        report(is(y, 45) && is(lid, 45), "refs-hinge", "hinge at " + std::to_string(y) + ", lid at " + std::to_string(lid) + " (want 45)");
    }

    // What is really gone is reported on the right feature, the rest is still built, and it comes back by itself.
    {
        Maker m = hole(20, 10, 8);
        double whole = volume(m.build());
        BuildResult r0 = buildModelBefore(m.doc, m["Fillet"].id);
        for (size_t k = 0; k < r0.edges.size(); k++)
            if (is(r0.edges[k].first.y, 8) && is(r0.edges[k].second.y, 8) && is(r0.edges[k].first.x, 80) && is(r0.edges[k].second.x, 80))
                m["Fillet"].edges.push_back({r0.edges[k].first, r0.edges[k].second, r0.edgeNormals[k].first, r0.edgeNormals[k].second, false});
        double both = volume(m.build());
        m["Cut"].suppressed = true;
        BuildResult r = m.build();
        size_t at = m.doc.indexOf(m["Fillet"].id);
        bool told = r.errors[at].find("Cut is switched off") != std::string::npos && r.lostEdges.count(m["Fillet"].id) && !r.foundEdges[m["Fillet"].id].empty();
        double plate = 80 * 40 * 8;
        bool rest = volume(r) < plate - 1 && volume(r) > plate - 40;  // the other edge is rounded still
        m["Cut"].suppressed = false;
        bool back = std::fabs(volume(m.build()) - both) < 1e-3 && problems(m.doc, m.build()).empty() && both < whole;
        report(told && rest && back, "refs-lost-edge", r.errors[at]);
    }
    {
        Maker m = leaning(0);
        m.build();
        m.doc.features.erase(m.doc.features.begin(), m.doc.features.begin() + 2);
        BuildResult r = m.build();
        report(r.errors[0].find("deleted") != std::string::npos, "refs-lost-face", r.errors[0]);
    }
    // A file from before names: opens to the same part, and follows from then on.
    {
        Maker m = rim(40, 30, 10);
        double v = volume(m.build());
        for (Feature& f : m.doc.features)
            for (EdgeRef& e : f.edges) e.names.clear();
        Document old;
        std::string err;
        bool opened = loadDocument(saveDocument(m.doc), old, err);
        Maker o;
        o.doc = old;
        double v1 = volume(o.build());
        o["Box"].distance = 25;
        BuildResult r = o.build();
        double want = volume(rim(40, 30, 25).build());
        bool ok = opened && std::fabs(v - v1) < 1e-3 && std::fabs(volume(r) - want) < 1e-3 * want && problems(o.doc, r).empty();
        report(ok, "refs-old-file", "same part when opened, and its fillet follows");
    }
    // Sketches drawn onto edges of the part follow them. A plate with a hole, and on top of it a wall along the back edge.
    auto plate = [&](float w, float d, float h, float hole) {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) { f.shapes.push_back(rect(f, 0, 0, w, d)); f.shapes.push_back(circle(f, 15, 12, hole)); });
        m.extrude("Plate", s, h);
        return m;
    };
    auto onTop = [&](Maker& m, const char* name, const std::function<void(Feature&, const std::vector<PartEdge>&)>& draw) {
        BuildResult r = m.build();
        Feature f;
        f.plane = m["S"].plane;
        f.plane.origin.y = m["Plate"].distance;
        f.planeName = "Face"; f.hidden = true; f.attachFeature = m["Plate"].id; f.attachCap = 1;
        draw(f, edgesIn(r, f.plane));
        return m.add(f, FeatureType::Sketch, name);
    };
    auto wall = [&](float w, float d, float h, float hole) {
        Maker m = plate(w, d, h, hole);
        int s = onTop(m, "Wall S", [&](Feature& f, const std::vector<PartEdge>& edges) {
            f.shapes.push_back(rect(f, 0, d - 4, w, 4));
            std::vector<SnapHit> hits;
            for (const PartEdge& e : edges) {  // the back edge, which its two back corners were drawn on
                Shape t;
                if (e.round || !tiedShape(e, f.plane, t) || !is(t.pts[0].y, d) || !is(t.pts[1].y, d)) continue;
                t.id = f.nextShapeId++;
                t.borrowed = true;
                f.shapes.push_back(t);
            }
            joinShape(f, 1, hits, {});
            SketchRule four;
            four.type = RuleType::Distance; four.refs = {{1, RefKind::Line, 1}}; four.value = 4;
            addSketchRule(f, four);
        });
        m.extrude("Wall", s, 30);
        return m;
    };
    compare("tied-wall", [&] { return wall(80, 40, 5, 6); }, [](Maker& m) { m["S"].shapes[0].w = 100; m["S"].shapes[0].h = 60; m["Plate"].distance = 8; },
            [&] { return wall(100, 60, 8, 6); });
    // A pin in the hole: tied to the whole circle. And a lid: the outline of the plate.
    auto pin = [&](float hole, Vector2 at) {
        Maker m = plate(80, 40, 5, hole);
        m["S"].shapes[1].pos = at;
        int s = onTop(m, "Pin S", [&](Feature& f, const std::vector<PartEdge>& edges) {
            for (const PartEdge& e : edges) {
                Shape t;
                if (!e.round || !tiedShape(e, f.plane, t)) continue;
                t.id = f.nextShapeId++;
                t.construction = false;
                f.shapes.push_back(t);
            }
        });
        m.extrude("Pin", s, 12);
        return m;
    };
    compare("tied-circle", [&] { return pin(6, {15, 12}); }, [](Maker& m) { m["S"].shapes[1].diameter = 11; m["S"].shapes[1].pos = {30, 20}; },
            [&] { return pin(11, {30, 20}); });
    auto lid = [&](float w) {
        Maker m = plate(w, 40, 5, 6);
        int s = onTop(m, "Lid S", [&](Feature& f, const std::vector<PartEdge>& edges) {
            Shape t;
            if (tiedOutline({{0, 5, 0}, {w, 5, 0}, {w, 5, -40}, {0, 5, -40}}, edges, f.plane, t)) { t.id = f.nextShapeId++; f.shapes.push_back(t); }
        });
        m.extrude("Lid", s, 3);
        return m;
    };
    compare("tied-outline", [&] { return lid(80); }, [](Maker& m) { m["S"].shapes[0].w = 55; }, [&] { return lid(55); });
    // Rounded corners: the outline of a rounded plate (corners in the sketch, or a fillet on the upright edges), and a post
    // round the middle of one of its corners.
    auto cover = [&](float w, float d, float r, bool filleted) {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) { f.shapes.push_back(rect(f, 0, 0, w, d, filleted ? 0 : r)); });
        m.extrude("Plate", s, 5);
        if (filleted) m.fillet("Fillet", r, [](Vector3) { return true; });
        if (filleted) {  // only the upright ones
            auto& e = m["Fillet"].edges;
            std::vector<EdgeRef> up;
            for (const EdgeRef& x : e) if (std::fabs(x.a.y - x.b.y) > 1) up.push_back(x);
            e = up;
        }
        BuildResult r0 = m.build();
        std::vector<std::vector<Vector3>> loops;
        for (size_t t = 0; t < r0.tris.size() && loops.empty(); t++)
            if (r0.tris[t].normal.y > 0.999f) loops = flatFaceLoops(r0, (int)t);
        int c = onTop(m, "Cover S", [&](Feature& f, const std::vector<PartEdge>& edges) {
            Shape t;
            if (loops.size() == 1 && tiedOutline(loops[0], edges, f.plane, t)) { t.id = f.nextShapeId++; f.shapes.push_back(t); }
            for (const PartEdge& e : edges) {  // the corner nearest to the origin
                Shape a;
                if (!e.arc || e.centre.x > w / 2 || e.centre.z < -d / 2 || !tiedShape(e, f.plane, a)) continue;
                a.id = f.nextShapeId++;
                f.shapes.push_back(a);
                Shape post = circle(f, a.pts[0].x, a.pts[0].y, 3);
                post.pos = f.plane.to2D(e.centre);
                f.shapes.push_back(post);
                SketchRule same;
                same.type = RuleType::Concentric; same.refs = {{post.id, RefKind::Circle, 0}, {a.id, RefKind::Circle, 0}};
                addSketchRule(f, same);
            }
        });
        m.extrude("Cover", c, 3);  // the post is a hole in it
        return m;
    };
    for (bool filleted : {false, true})
        compare(filleted ? "tied-fillet" : "tied-rounded", [&] { return cover(60, 40, 6, filleted); },
                [&](Maker& m) { m["S"].shapes[0].w = 85; m["S"].shapes[0].h = 50; if (filleted) m["Fillet"].edgeSize = 9; else m["S"].shapes[0].radius = 9; },
                [&] { return cover(85, 50, 9, filleted); });
    // A cover made from the whole outline of the top face: the rim of a hollow box, and a plate with a threaded hole.
    auto topped = [&](float w, float r, bool box, float holeX) {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) { f.shapes.push_back(rect(f, 0, 0, w, 40, box ? r : 0)); });
        m.extrude("Plate", s, box ? 20.0f : 8.0f);
        Feature f;
        if (box) {
            f.wall = 2;
            f.edges.push_back({{w / 2, 20, -20}, {w / 2, 20, -20}, {0, 1, 0}, {0, 0, 0}, false});
            m.add(f, FeatureType::BodyShell, "Shell");
        } else {
            f.sketchId = onTop(m, "Hole S", [&](Feature& h, const std::vector<PartEdge>&) { h.shapes.push_back(circle(h, holeX, 15, 5)); });
            f.shapeId = 1; f.cut = true; f.holeThrough = true; f.holeKind = kHoleThread; f.pitch = 0.8f; f.clearance = 0.15f;
            m.add(f, FeatureType::Hole, "Hole");
        }
        BuildResult r0 = m.build();
        std::vector<std::vector<Vector3>> loops;
        for (size_t t = 0; t < r0.tris.size() && loops.empty(); t++)
            if (r0.tris[t].normal.y > 0.999f && r0.tris[t].a.y > m["Plate"].distance - 0.01f) loops = flatFaceLoops(r0, (int)t);
        int c = onTop(m, "Cover S", [&](Feature& f, const std::vector<PartEdge>& edges) {
            for (const auto& loop : loops) {
                Shape t;
                if (tiedOutline(loop, edges, f.plane, t)) { t.id = f.nextShapeId++; f.shapes.push_back(t); }
            }
        });
        m.extrude("Cover", c, 3, false, 2);
        if (loops.size() != 2 || m["Cover S"].shapes.size() != 2) report(false, box ? "tied-rim" : "tied-thread", "the outline isn't tied to the part");
        return m;
    };
    compare("tied-rim", [&] { return topped(70, 8, true, 0); }, [](Maker& m) { m["S"].shapes[0].w = 90; m["S"].shapes[0].radius = 5; }, [&] { return topped(90, 5, true, 0); });
    compare("tied-thread", [&] { return topped(60, 0, false, 10); }, [](Maker& m) { m["S"].shapes[0].w = 80; m["Hole S"].shapes[0].pos.x = 14; },
            [&] { return topped(80, 0, false, 14); });
    {   // the quick rebuild after a change gives the same, and an edge that is gone is told on the sketch
        Maker m = wall(80, 40, 5, 6);
        auto memory = makeBuildMemory();
        auto quick = [&] {
            updateAttachedPlanes(m.doc);
            BuildResult r = buildModel(m.doc, memory.get());
            rememberPicks(m.doc, r);
            return volume(r);
        };
        quick();
        m["S"].shapes[0].h = 70;
        const double q = quick(), full = volume(buildModel(m.doc)), want = volume(wall(80, 70, 5, 6).build());
        m["Wall"].distance = 31;  // only the last step: the sketch comes out of the memory
        const double q2 = quick();
        m["S"].shapes[0].type = ShapeType::Circle;
        m["S"].shapes[0].pos = {40, 20};
        m["S"].shapes[0].diameter = 70;
        BuildResult r = m.build();
        const std::string told = r.errors[m.doc.indexOf(m["Wall S"].id)];
        report(std::fabs(q - full) < 1e-3 && std::fabs(q - want) < 1e-2 && std::fabs(q2 - q - 320) < 0.01 && !told.empty(), "tied-rebuild", told);
    }
    // A sketch through the middle of the part: tied to where its plane cuts it. Flat through a rounded plate with a hole (an
    // outline with arcs, and a circle), and upright through the middle of the hole (two pieces, one line on each round wall).
    auto section = [&](float w, float h, float r, float hole, bool upright) {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) { f.shapes.push_back(rect(f, 0, 0, w, 40, r)); f.shapes.push_back(circle(f, 15, 12, hole)); });
        m.extrude("Plate", s, h);
        SketchPlane p = upright ? frontPlane() : top;
        p.origin = upright ? Vector3{0, 0, -12} : Vector3{0, 4, 0};
        const BuildResult half = halfModel(m.build(), p);
        const std::vector<PartEdge> cut = sectionEdges(half, p);
        std::set<int> seen;
        int c = m.sketch("Cut S", p, [&](Feature& f) {
            std::vector<std::vector<std::vector<Vector3>>> done;
            for (size_t t = 0; t < half.tris.size(); t++) {
                if (Vector3DotProduct(half.tris[t].normal, p.n) < 0.9999f || std::fabs(Vector3DotProduct(Vector3Subtract(half.tris[t].a, p.origin), p.n)) > 1e-3f || seen.count((int)t)) continue;
                std::vector<int> members;
                for (const auto& loop : flatFaceLoops(half, (int)t, nullptr, &members)) {
                    Shape o;
                    if (tiedOutline(loop, cut, p, o)) { o.id = f.nextShapeId++; f.shapes.push_back(o); }
                }
                seen.insert(members.begin(), members.end());
            }
        }, upright ? "Front" : "Top");
        if (m["Cut S"].shapes.size() != 2) report(false, "section", std::to_string(m["Cut S"].shapes.size()) + " outlines are tied (want 2)");
        m.extrude("New", c, 25, false, 2);
        if (upright) m["New"].moreShapes = {2};
        return m;
    };
    for (bool upright : {false, true})
        compare(upright ? "section-upright" : "section-flat", [&] { return section(80, 10, 5, 6, upright); },
                [&](Maker& m) { m["S"].shapes[0].w = 100; m["S"].shapes[0].radius = 8; m["S"].shapes[1].diameter = 9; m["Plate"].distance = 14; },
                [&] { return section(100, 14, 8, 9, upright); });
    {   // the plate gets too thin to be cut: that is told, and it is all there again afterwards
        Maker m = section(80, 10, 5, 6, false);
        const double v = volume(m.build());
        m["Plate"].distance = 3;
        const std::string told = problems(m.doc, m.build());
        m["Plate"].distance = 10;
        Document again;
        std::string err;
        loadDocument(saveDocument(m.doc), again, err);
        const BuildResult r = buildModel(again);
        report(!told.empty() && problems(again, r).empty() && std::fabs(volume(r) - v) < 1e-3, "section-gone", told);
    }
    // Several areas of one sketch in one extrude: a frame and what is inside it, side by side, overlapping, and one that is gone.
    {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) {
            f.shapes.push_back(rect(f, 0, 0, 60, 40));
            f.shapes.push_back(rect(f, 2, 2, 56, 36));
            f.shapes.push_back(rect(f, 60, 0, 10, 40));
            f.shapes.push_back(rect(f, 65, 10, 10, 10));
            f.shapes.push_back(rect(f, 100, 0, 5, 5));
        });
        m.extrude("E", s, 3);
        const double frame = volume(m.build());
        m["E"].moreShapes = {2};
        const double plain = volume(m.build());
        const size_t tris = m.build().tris.size();
        m["E"].moreShapes = {2, 3, 4, 5};
        Document again;
        std::string err;
        loadDocument(saveDocument(m.doc), again, err);
        BuildResult r = buildModel(again);
        const double all = volume(r);
        const float area = featureArea(again.features[1], again.features[0]);
        m["E"].moreShapes = {2, 99};
        const std::string gone = problems(m.doc, m.build());
        report(std::fabs(frame - 1152) < 0.01 && std::fabs(plain - 7200) < 0.01 && tris == 12 && std::fabs(all - 8625) < 0.01 && std::fabs(area - 2875) < 0.01f && !gone.empty(),
               "extrude-areas", std::to_string(frame) + ", " + std::to_string(plain) + ", " + std::to_string(all) + " mm3 (want 1152, 7200, 8625)");
    }
    // Something new drawn inside an extruded shape doesn't cut a hole in it. Another one like a hole it has does.
    {
        Maker m;
        int s = m.sketch("S", top, [&](Feature& f) {
            f.shapes.push_back(rect(f, 0, 0, 60, 40));
            f.shapes.push_back(rect(f, 5, 5, 4, 4));
            f.shapes.push_back(rect(f, 100, 0, 10, 10));
        });
        m.extrude("E", s, 1);
        auto change = [&](const std::function<void(Feature&)>& edit) {  // the volume after it
            const Feature was = m["S"];
            edit(m["S"]);
            std::vector<int> kept;
            keepAreas(m["E"], was, m["S"], kept);
            return volume(m.build());
        };
        const double added = change([&](Feature& f) { f.shapes.push_back(rect(f, 20, 10, 20, 20)); });
        const double nested = change([&](Feature& f) { f.shapes.push_back(rect(f, 25, 15, 5, 5)); });
        const double twin = change([&](Feature& f) { f.shapes.push_back(rect(f, 5, 30, 4, 4)); });
        const double moved = change([&](Feature& f) { f.shapes[2].pos = {45, 25}; });
        const double hole = change([&](Feature& f) { f.shapes[1].pos = {50, 5}; });
        const double out = change([&](Feature& f) { f.shapes[2].pos = {100, 0}; });
        const double gone = change([&](Feature& f) { f.shapes.erase(f.shapes.begin() + 4); });
        const double want[] = {2384, 2384, 2368, 2368, 2368, 2368, 2368}, got[] = {added, nested, twin, moved, hole, out, gone};
        bool ok = true;
        std::string text;
        for (int k = 0; k < 7; k++) { ok = ok && std::fabs(got[k] - want[k]) < 0.01; text += std::to_string((int)std::lround(got[k])) + " "; }
        report(ok, "keep-solid", text + "mm3 (want 2384 2384 2368 ...)");
    }
    // A line across an area between lines: both halves are still in the extrude.
    {
        Maker m;
        auto open = [&](Feature& f, std::vector<Vector2> p) { Shape one = lines(f, std::move(p)); one.closed = false; f.shapes.push_back(one); };
        int s = m.sketch("S", top, [&](Feature& f) { open(f, {{0, 0}, {30, 0}, {30, 20}}); open(f, {{30, 20}, {0, 20}, {0, 0}}); });
        const std::vector<SketchRegion> one = sketchRegions(m["S"]);
        m.extrude("E", s, 1);
        m["E"].shapeId = one.empty() ? -1 : one[0].shape.id;
        const double whole = volume(m.build());
        const Feature was = m["S"];
        open(m["S"], {{10, 0}, {10, 20}});
        std::vector<int> kept;
        keepAreas(m["E"], was, m["S"], kept);
        const double split = volume(m.build());
        const Feature halves = m["S"];
        m["S"].shapes.pop_back();
        keepAreas(m["E"], halves, m["S"], kept);
        const double back = volume(m.build());
        const Feature closed = m["S"];
        m["S"].shapes.pop_back();  // nothing closed any more: said, not left out quietly
        const std::vector<int> had{m["E"].shapeId};
        keepAreas(m["E"], closed, m["S"], kept);
        const bool said = !problems(m.doc, m.build()).empty() && m["E"].shapeId == had[0];
        report(std::fabs(whole - 600) < 0.01 && std::fabs(split - 600) < 0.01 && std::fabs(back - 600) < 0.01 && said, "keep-split-area", std::to_string(whole) + ", " + std::to_string(split) + " mm3 (want 600 twice)");
    }
    // A bearing block: a boss with a hole, two slanted lines down to the plate. The boss is lowered into the plate and lifted again.
    {
        Maker m;
        auto open = [&](Feature& f, std::vector<Vector2> p) { Shape one = lines(f, std::move(p)); one.closed = false; f.shapes.push_back(one); };
        int s = m.sketch("S", top, [&](Feature& f) {
            f.shapes.push_back(rect(f, -55, 0, 110, 14));
            Shape boss = rect(f, 0, 0, 1, 1);
            boss.type = ShapeType::Circle; boss.pos = {0, 45}; boss.diameter = 60;
            f.shapes.push_back(boss);
            open(f, {{-40, 14}, {-30, 45}});
            open(f, {{40, 14}, {30, 45}});
        });
        const std::vector<SketchRegion> one = sketchRegions(m["S"]);
        m.extrude("E", s, 1);
        m["E"].shapeId = m["S"].shapes[1].id;
        if (one.size() == 1) m["E"].moreShapes = {one[0].shape.id};
        const double first = volume(m.build());
        double low = 0, last = 0;
        std::string wrong;
        for (float high : {35.0f, 45.0f}) {
            const Feature was = m["S"];
            Feature& f = m["S"];
            f.shapes[1].pos.y = high;
            f.shapes[2].pts[1].y = f.shapes[3].pts[1].y = high;
            std::vector<int> kept;
            keepAreas(m["E"], was, m["S"], kept);
            const BuildResult r = m.build();
            wrong += problems(m.doc, r);
            (high < 40 ? low : last) = volume(r);
        }
        report(one.size() == 1 && wrong.empty() && std::fabs(first - last) < 0.01 && low < first && low > 0.7 * first, "keep-area-around-boss", std::to_string(first) + ", " + std::to_string(low) + ", " + std::to_string(last) + " mm3 " + wrong);
    }
    // A rib fills the corner, also when the line runs close to the outside of the part.
    {
        Maker m;
        int s = m.sketch("S", frontPlane(), [&](Feature& f) { f.shapes.push_back(lines(f, {{0, 0}, {40, 0}, {40, 4}, {4, 4}, {4, 40}, {0, 40}})); }, "Front");
        m.extrude("L", s, 30);
        const double plain = volume(m.build());
        SketchPlane middle = frontPlane();
        middle.origin = Vector3Add(middle.origin, Vector3Scale(middle.n, 15));
        int l = m.sketch("Line", middle, [&](Feature& f) { Shape one = lines(f, {{4, 30}, {30, 4}}); one.closed = false; f.shapes.push_back(one); }, "Front");
        Feature f;
        f.sketchId = l; f.shapeId = 1; f.distance = 4;
        m.add(f, FeatureType::Rib, "Rib");
        const double rib = volume(m.build()) - plain;
        report(std::fabs(rib - 26 * 26 * 2) < 0.5, "rib-near-edge", std::to_string(rib) + " mm3 (want 1352)");
    }
    return s_failures;
}
