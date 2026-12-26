// Checks for construction planes, axes and points (Construct.cpp): each is made on a part of one size, the part is changed,
// and it has to be where the new part says.
#include "Check.h"
#include "Parameters.h"
#include "Construct.h"
#include "Modeler.h"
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

bool is(float a, float b, float tol = 3e-3f) { return std::fabs(a - b) < tol; }
bool is(Vector3 a, Vector3 b, float tol = 3e-3f) { return Vector3Distance(a, b) < tol; }
std::string show(Vector3 v) {
    char buf[80];
    std::snprintf(buf, sizeof buf, "(%.3f %.3f %.3f)", v.x, v.y, v.z);
    return buf;
}

ConRef origin(int id) { ConRef r; r.kind = ConRef::Origin; r.id = id; return r; }
ConRef feature(int id) { ConRef r; r.kind = ConRef::Feature; r.id = id; return r; }

// A design made step by step. Every build goes through the quick rebuild too, and both have to agree.
struct Maker {
    Document doc;
    std::shared_ptr<BuildMemory> memory = makeBuildMemory();
    std::string differs;

    BuildResult build() {
        applyParameters(doc);
        updateAttachedPlanes(doc);
        BuildResult full = buildModel(doc), r = buildModel(doc, memory.get());
        auto volume = [](const BuildResult& b) { double v = 0; for (const BodyStats& s : bodyStats(b)) v += s.volume; return v; };
        if (full.errors != r.errors || std::fabs(volume(full) - volume(r)) > 1e-2 || full.construct.size() != r.construct.size()) differs = "the quick rebuild differs";
        for (auto& [id, g] : full.construct)
            if (!r.construct.count(id) || !is(g.plane.origin, r.construct.at(id).plane.origin) || !is(g.plane.n, r.construct.at(id).plane.n)) differs = "the quick rebuild puts one elsewhere";
        rememberPicks(doc, r);
        return r;
    }
    int add(Feature f, FeatureType t, const std::string& name) {
        f.id = doc.nextId++; f.type = t; f.name = name;
        doc.features.push_back(f);
        return f.id;
    }
    Feature& operator[](const char* name) {
        for (Feature& f : doc.features) if (f.name == name) return f;
        static Feature none;
        report(false, name, "no such feature");
        return none;
    }
    int sketch(const char* name, SketchPlane plane, Shape s) {
        Feature f;
        s.id = f.nextShapeId++;
        f.plane = plane; f.planeName = "Top"; f.hidden = true; f.shapes = {s};
        return add(f, FeatureType::Sketch, name);
    }
    int extrude(const char* name, int sketchId, float d, bool cut = false) {
        Feature f;
        f.sketchId = sketchId; f.shapeId = 1; f.distance = d; f.cut = cut;
        return add(f, FeatureType::Extrude, name);
    }
    // A flat (or round) face: the triangle whose middle is nearest to `at`, facing n
    void face(Feature& f, Vector3 at, Vector3 n, ConRef::Kind kind = ConRef::Face) {
        BuildResult r = build();
        float best = 1e30f;
        EdgeRef e;
        for (const Triangle3& t : r.tris) {
            Vector3 m = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3);
            Vector3 q = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a)));
            if (Vector3DotProduct(q, n) < 0.99f || Vector3Distance(m, at) >= best) continue;
            best = Vector3Distance(m, at);
            e = {m, m, q, {}, false};
        }
        pick(f, kind, e);
    }
    // The edge whose middle is nearest to `at` (for a corner: that end first)
    void edge(Feature& f, Vector3 at, ConRef::Kind kind) {
        BuildResult r = build();
        float best = 1e30f;
        EdgeRef e;
        for (size_t k = 0; k < r.edges.size(); k++) {
            auto [a, b] = r.edges[k];
            if (kind == ConRef::Corner && Vector3Distance(b, at) < Vector3Distance(a, at)) std::swap(a, b);
            float d = kind == ConRef::Corner ? Vector3Distance(a, at) : Vector3Distance(Vector3Scale(Vector3Add(a, b), 0.5f), at);
            if (d >= best) continue;
            best = d;
            e = {a, b, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]};
        }
        pick(f, kind, e);
    }
    void pick(Feature& f, ConRef::Kind kind, const EdgeRef& e) {
        ConRef c;
        c.kind = kind; c.body = 1;
        f.edges.resize(f.conRefs.size());
        f.conRefs.push_back(c);
        f.edges.push_back(e);
    }
    int construct(Feature f, ConKind k) {
        f.conKind = k;
        return add(f, FeatureType::Construct, doc.newName(k));
    }
};

std::string problems(const Document& doc, const BuildResult& r) {
    std::string out;
    for (size_t i = 0; i < r.errors.size(); i++)
        if (!r.errors[i].empty()) out += " " + doc.features[i].name + ": " + r.errors[i] + ".";
    return out;
}

Shape rect(float x, float y, float w, float h) {
    Shape s;
    s.type = ShapeType::Rect; s.pos = {x, y}; s.w = w; s.h = h;
    return s;
}
Shape circle(float x, float y, float d) {
    Shape s;
    s.type = ShapeType::Circle; s.pos = {x, y}; s.diameter = d;
    return s;
}

struct Want { Vector3 on, n; };  // a plane or axis through `on` along n; a point at `on`

// `make` builds the design and gives back the construction feature to look at. It is looked at, saved, opened, changed by `change`
// and looked at again.
void follows(const char* name, const std::function<int(Maker&)>& make, Want first, const std::function<void(Maker&)>& change, Want then) {
    Maker m;
    int id = make(m);
    std::string bad;
    auto look = [&](const Want& w, const char* when) {
        BuildResult r = m.build();
        std::string p = problems(m.doc, r) + (m.differs.empty() ? "" : " " + m.differs);
        auto it = r.construct.find(id);
        if (it == r.construct.end()) { bad += std::string(when) + ": not there." + p; return; }
        const SketchPlane& g = it->second.plane;
        Vector3 d = Vector3Subtract(w.on, g.origin);
        float off = it->second.type == ConGeom::Plane ? std::fabs(Vector3DotProduct(d, g.n))
                  : it->second.type == ConGeom::Axis ? Vector3Length(Vector3CrossProduct(d, g.n)) : Vector3Length(d);
        bool square = is(Vector3CrossProduct(g.u, g.v), g.n) && is(Vector3Length(g.n), 1);
        bool ok = off < 5e-3f && square && (it->second.type == ConGeom::Point || is(Vector3Normalize(w.n), g.n, 2e-3f));
        if (!ok || !p.empty()) bad += std::string(when) + ": at " + show(g.origin) + " along " + show(g.n) + ", off by " + std::to_string(off) + "." + p;
    };
    look(first, " first");
    Document again;
    std::string err, text = saveDocument(m.doc);
    if (!loadDocument(text, again, err)) { report(false, name, "could not open its own file: " + err); return; }
    if (saveDocument(again) != text) bad += " Saving changed it.";
    m.doc = again;
    change(m);
    look(then, " changed");
    look(then, " again");
    report(bad.empty(), name, bad.empty() ? "follows the part" : bad);
}

double volume(const BuildResult& r) {
    double v = 0;
    for (const BodyStats& b : bodyStats(r)) v += b.volume;
    return v;
}

}  // namespace

int checkConstruct() {
    s_failures = 0;
    const SketchPlane top = topPlane();
    // 40 x 30 x 10 with a corner at the origin (sketch Y is world -Z), and a round post or hole
    auto box = [&](Maker& m) { m.extrude("Box", m.sketch("S", top, rect(0, 0, 40, 30)), 10); };
    auto bigger = [](Maker& m) { m["S"].shapes[0].w = 60; m["S"].shapes[0].h = 50; m["Box"].distance = 25; };
    auto post = [&](Maker& m) { m.extrude("Post", m.sketch("C", top, circle(20, 15, 12)), 30); };
    auto postMoved = [](Maker& m) { m["C"].shapes[0].pos = {33, 18}; m["C"].shapes[0].diameter = 20; };

    follows("con-offset-origin", [&](Maker& m) { Feature f; f.conRefs = {origin(0)}; f.edges.resize(1); f.distance = 12; return m.construct(f, ConKind::OffsetPlane); },
            {{0, 12, 0}, {0, 1, 0}}, [](Maker& m) { m["Plane1"].distance = -7; }, {{0, -7, 0}, {0, 1, 0}});
    follows("con-offset-face", [&](Maker& m) { box(m); Feature f; m.face(f, {40, 5, -15}, {1, 0, 0}); f.distance = 8; return m.construct(f, ConKind::OffsetPlane); },
            {{48, 0, 0}, {1, 0, 0}}, bigger, {{68, 0, 0}, {1, 0, 0}});
    follows("con-offset-plane", [&](Maker& m) { box(m); Feature f; m.face(f, {20, 10, -15}, {0, 1, 0}); f.distance = 5; int a = m.construct(f, ConKind::OffsetPlane);
                                                Feature g; g.conRefs = {feature(a)}; g.edges.resize(1); g.distance = 4; return m.construct(g, ConKind::OffsetPlane); },
            {{0, 19, 0}, {0, 1, 0}}, bigger, {{0, 34, 0}, {0, 1, 0}});
    follows("con-angle-edge", [&](Maker& m) { box(m); Feature f; m.edge(f, {20, 10, 0}, ConRef::Edge); f.angle = 45; return m.construct(f, ConKind::AnglePlane); },
            {{5, 10, 0}, {0, 1, 1}}, bigger, {{5, 25, 0}, {0, 1, 1}});
    follows("con-angle-axis", [&](Maker& m) { Feature f; f.conRefs = {origin(5)}; f.edges.resize(1); f.angle = 90; return m.construct(f, ConKind::AnglePlane); },
            {{0, 0, 0}, {1, 0, 0}}, [](Maker& m) { m["Plane1"].angle = 0; }, {{0, 5, 0}, {0, 0, 1}});
    follows("con-mid-faces", [&](Maker& m) { box(m); Feature f; m.face(f, {40, 5, -15}, {1, 0, 0}); m.face(f, {0, 5, -15}, {-1, 0, 0}); return m.construct(f, ConKind::MidPlane); },
            {{20, 0, 0}, {1, 0, 0}}, bigger, {{30, 0, 0}, {1, 0, 0}});
    follows("con-mid-corner", [&](Maker& m) { box(m); Feature f; m.face(f, {40, 5, -15}, {1, 0, 0}); m.face(f, {20, 10, -15}, {0, 1, 0}); return m.construct(f, ConKind::MidPlane); },
            {{40, 10, 0}, {1, -1, 0}}, bigger, {{60, 25, 0}, {1, -1, 0}});
    follows("con-three-corners", [&](Maker& m) { box(m); Feature f; m.edge(f, {0, 10, 0}, ConRef::Corner); m.edge(f, {40, 0, 0}, ConRef::Corner); m.edge(f, {40, 0, -30}, ConRef::Corner);
                                                 return m.construct(f, ConKind::PointsPlane); },
            {{40, 0, 0}, {10, 40, 0}}, bigger, {{60, 0, 0}, {25, 60, 0}});
    follows("con-tangent", [&](Maker& m) { post(m); Feature f; m.face(f, {26, 15, -15}, {1, 0, 0}, ConRef::Round); f.angle = 90; return m.construct(f, ConKind::TangentPlane); },
            {{20, 0, -21}, {0, 0, -1}}, postMoved, {{33, 0, -28}, {0, 0, -1}});
    follows("con-cylinder-axis", [&](Maker& m) { box(m); m.extrude("Hole", m.sketch("C", top, circle(20, 15, 12)), 60, true); Feature f; m.face(f, {14, 5, -15}, {1, 0, 0}, ConRef::Round);
                                                 return m.construct(f, ConKind::CylinderAxis); },
            {{20, 0, -15}, {0, 1, 0}}, postMoved, {{33, 0, -18}, {0, 1, 0}});
    follows("con-rounding-axis", [&](Maker& m) { m.extrude("Box", m.sketch("S", top, [] { Shape s = rect(0, 0, 40, 30); s.radius = 6; return s; }()), 10); Feature f;
                                                 m.face(f, {40 - 6 + 4.243f, 5, -(30 - 6 + 4.243f)}, Vector3Normalize({1, 0, -1}), ConRef::Round); return m.construct(f, ConKind::CylinderAxis); },
            {{34, 0, -24}, {0, 1, 0}}, bigger, {{54, 0, -44}, {0, 1, 0}});
    // which faces count as round: every strip of a post and of a rounding, and no flat side between two roundings
    for (float rounding : {0.5f, 2.0f, 6.0f, 12.0f}) {
        Maker m;
        Shape plate = rect(0, 0, 40, 30);
        plate.radius = rounding;
        m.extrude("Box", m.sketch("S", top, plate), 10);
        m.extrude("Hole", m.sketch("C", top, circle(20, 15, 8)), 10, true);
        BuildResult r = m.build();
        std::vector<con::Tri> tris;
        for (const Triangle3& t : r.tris) tris.push_back({t.a, t.b, t.c});
        const auto next = con::neighbours(tris);
        int wrong = 0;
        for (size_t t = 0; t < tris.size(); t++) {
            Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(tris[t][1], tris[t][0]), Vector3Subtract(tris[t][2], tris[t][0])));
            Vector3 c = Vector3Scale(Vector3Add(Vector3Add(tris[t][0], tris[t][1]), tris[t][2]), 1.0f / 3);
            const bool inHole = std::hypot(c.x - 20, c.z + 15) < 4.1f;
            const bool flat = std::fabs(n.y) > 0.9f || (!inHole && std::max(std::fabs(n.x), std::fabs(n.z)) > 0.99999f);
            con::Round found;
            const bool round = con::roundAt(tris, next, (int)t, found);
            if (round == flat || (round && !is(found.radius, inHole ? 4 : rounding, 0.02f))) wrong++;
        }
        report(wrong == 0, "con-what-is-round", wrong ? std::to_string(wrong) + " of " + std::to_string(tris.size()) + " triangles wrong at rounding " + std::to_string(rounding) : "roundings of " + std::to_string((int)(rounding * 10)) + "/10 mm");
    }
    follows("con-axis-points", [&](Maker& m) { box(m); Feature f; m.edge(f, {0, 0, 0}, ConRef::Corner); m.edge(f, {40, 10, -30}, ConRef::Corner); return m.construct(f, ConKind::PointsAxis); },
            {{0, 0, 0}, {40, 10, -30}}, bigger, {{0, 0, 0}, {60, 25, -50}});
    follows("con-axis-edge", [&](Maker& m) { box(m); Feature f; m.edge(f, {40, 10, -15}, ConRef::Edge); return m.construct(f, ConKind::EdgeAxis); },
            {{40, 10, 0}, {0, 0, -1}}, bigger, {{60, 25, 0}, {0, 0, -1}});
    follows("con-corner", [&](Maker& m) { box(m); Feature f; m.edge(f, {40, 10, -30}, ConRef::Corner); return m.construct(f, ConKind::VertexPoint); },
            {{40, 10, -30}, {0, 1, 0}}, bigger, {{60, 25, -50}, {0, 1, 0}});
    follows("con-circle-centre", [&](Maker& m) { post(m); Feature f; m.edge(f, {26, 30, -15}, ConRef::Circle); return m.construct(f, ConKind::CentrePoint); },
            {{20, 30, -15}, {0, 1, 0}}, postMoved, {{33, 30, -18}, {0, 1, 0}});
    follows("con-sketch-line", [&](Maker& m) { box(m); ConRef r; r.kind = ConRef::SketchLine; r.id = m["S"].id; r.shape = 1; r.index = 1; Feature f; f.conRefs = {r}; f.edges.resize(1);
                                               return m.construct(f, ConKind::EdgeAxis); },
            {{40, 0, 0}, {0, 0, -1}}, bigger, {{60, 0, 0}, {0, 0, -1}});

    // What uses them, against the same made with plain numbers
    auto uses = [&](const char* name, const std::function<void(Maker&, bool)>& make, const std::function<void(Maker&)>& change) {
        Maker a, b;
        make(a, true); make(b, false);
        std::string bad;
        for (int step = 0; step < 2; step++) {
            BuildResult ra = a.build(), rb = b.build();
            std::vector<BodyStats> sa = bodyStats(ra), sb = bodyStats(rb);
            bool same = sa.size() == sb.size() && !sa.empty();
            for (size_t k = 0; same && k < sa.size(); k++) same = std::fabs(sa[k].volume - sb[k].volume) < 1e-3 * sb[k].volume && Vector3Distance(sa[k].centre, sb[k].centre) < 0.01f;
            bad += problems(a.doc, ra) + problems(b.doc, rb) + (a.differs.empty() ? "" : " " + a.differs);
            if (!same) bad += (step ? " Changed: " : " First: ") + std::to_string(volume(ra)) + " mm3, wants " + std::to_string(volume(rb));
            if (step == 0) { change(a); change(b); }
        }
        report(bad.empty(), name, bad.empty() ? "the same part as with numbers" : bad);
    };
    auto side = [&](Maker& m) { Feature f; m.face(f, {m["S"].shapes[0].w, 5, -15}, {1, 0, 0}); f.distance = 5; return m.construct(f, ConKind::OffsetPlane); };
    // the plane is 5 mm outside the box's right side; `by` says where that is without one
    uses("con-use-sketch", [&](Maker& m, bool con) {
        box(m);
        SketchPlane p = planeFromFace({45, 0, 0}, {1, 0, 0});
        int id = con ? side(m) : -1;
        m.sketch("P", con ? topPlane() : p, rect(5, 2, 10, 5));
        m["P"].conId = id;
        m.extrude("Boss", m["P"].id, -5);
    }, [](Maker& m) { m["S"].shapes[0].w = 60; if (m["P"].conId < 0) m["P"].plane = planeFromFace({65, 0, 0}, {1, 0, 0}); });
    uses("con-use-mirror", [&](Maker& m, bool con) {
        box(m);
        Feature f;
        f.sourceId = 0;
        if (con) { f.conId = side(m); m.add(f, FeatureType::Mirror, "Mirror"); }
        else m.extrude("Copy", m.sketch("S2", top, rect(50, 0, 40, 30)), 10);
    }, [](Maker& m) { m["S"].shapes[0].w = 60; for (Feature& f : m.doc.features) if (f.name == "S2") { f.shapes[0].pos.x = 70; f.shapes[0].w = 60; } });
    uses("con-use-split", [&](Maker& m, bool con) {
        box(m);
        Feature f, s;
        s.moveAxis = 0; s.combineOp = 1; s.distance = 20; s.holeFlip = true;
        if (con) {
            m.face(f, {40, 5, -15}, {1, 0, 0}); m.face(f, {0, 5, -15}, {-1, 0, 0});
            s.conId = m.construct(f, ConKind::MidPlane);
            s.distance = 0;
        }
        m.add(s, FeatureType::Split, "Split");
    }, [](Maker& m) { m["S"].shapes[0].w = 60; if (m["Split"].conId < 0) m["Split"].distance = 30; });
    uses("con-use-revolve", [&](Maker& m, bool con) {
        box(m);
        Feature f, v;
        if (con) { m.edge(f, {40, 10, 0}, ConRef::Corner); m.edge(f, {40, 0, 0}, ConRef::Corner); v.conId = m.construct(f, ConKind::PointsAxis); v.axis = 3; }
        else {
            Shape s;
            s.id = 2; s.pts = {{40, 10}, {40, 0}}; s.construction = true;
            v.axis = 2; v.shapeId2 = 2;
            m.sketch("P", frontPlane(), rect(44, 2, 3, 4));
            m["P"].shapes.push_back(s);
        }
        v.sketchId = con ? m.sketch("P", frontPlane(), rect(44, 2, 3, 4)) : m["P"].id;
        v.shapeId = 1; v.angle = 360;
        m.add(v, FeatureType::Revolve, "Ring");
    }, [](Maker& m) { m["S"].shapes[0].w = 42; if (m["Ring"].conId < 0) m["P"].shapes[1].pts = {{42, 10}, {42, 0}}; });
    uses("con-use-pattern", [&](Maker& m, bool con) {
        box(m);
        m.extrude("Post", m.sketch("C", top, circle(20, 15, 6)), 30);
        int pin = m.extrude("Pin", m.sketch("D", top, circle(30, 15, 3)), 20);
        if (con) {
            Feature f, p;
            m.face(f, {23, 20, -15}, {1, 0, 0}, ConRef::Round);
            p.conId = m.construct(f, ConKind::CylinderAxis);
            p.sourceId = pin; p.circular = true; p.count = 4; p.angle = 360;
            m.add(p, FeatureType::Pattern, "Round");
        } else {
            m.extrude("P2", m.sketch("D2", top, circle(20, 25, 3)), 20);
            m.extrude("P3", m.sketch("D3", top, circle(10, 15, 3)), 20);
            m.extrude("P4", m.sketch("D4", top, circle(20, 5, 3)), 20);
        }
    }, [](Maker& m) {
        m["C"].shapes[0].pos.x = 21;
        for (Feature& f : m.doc.features) { if (f.name == "D2" || f.name == "D4") f.shapes[0].pos.x = 21; if (f.name == "D2") f.shapes[0].pos.y = 24; if (f.name == "D3") f.shapes[0].pos.x = 12; if (f.name == "D4") f.shapes[0].pos.y = 6; }
    });
    uses("con-use-line-pattern", [&](Maker& m, bool con) {
        box(m);
        int pin = m.extrude("Pin", m.sketch("D", top, circle(5, 5, 3)), 20);
        Feature f, g, p;
        p.sourceId = pin; p.count = 3; p.spacing = 9; p.count2 = 2; p.spacing2 = 11; p.direction = 0; p.direction2 = 1;
        if (con) {
            m.edge(f, {20, 10, 0}, ConRef::Edge); p.conId = m.construct(f, ConKind::EdgeAxis);
            m.edge(g, {40, 10, -15}, ConRef::Edge); p.conId2 = m.construct(g, ConKind::EdgeAxis);
        }
        m.add(p, FeatureType::Pattern, "Grid");
    }, [](Maker& m) { m["S"].shapes[0].w = 60; });

    // Something is taken away: it says what is wrong, and the rest stays
    {
        Maker m;
        box(m);
        int id = side(m);
        m.sketch("P", topPlane(), rect(5, 2, 10, 5));
        m["P"].conId = id;
        m.build();
        SketchPlane was = m["P"].plane;
        m["Plane1"].suppressed = true;
        BuildResult off = m.build();
        bool a = off.errors[m.doc.indexOf(m["P"].id)].find("Plane1 is switched off") != std::string::npos && is(m["P"].plane.origin, was.origin);
        m["Plane1"].suppressed = false;
        m["Box"].suppressed = true;
        BuildResult gone = m.build();
        const std::string& why = gone.errors[m.doc.indexOf(id)];
        bool b = why.find("Box is switched off") != std::string::npos && gone.lostEdges.count(id) && is(m["P"].plane.origin, was.origin);
        m["Box"].suppressed = false;
        BuildResult back = m.build();
        bool c = problems(m.doc, back).empty() && m.differs.empty();
        report(a && b && c, "con-lost", a && b && c ? "says what is gone, and comes back" : off.errors[m.doc.indexOf(m["P"].id)] + " / " + why + " / " + problems(m.doc, back) + m.differs);
    }
    // An axis that isn't in the sketch
    {
        Maker m;
        Feature f, v;
        f.conRefs = {origin(5)}; f.edges.resize(1);
        v.conId = m.construct(f, ConKind::AnglePlane);
        v.sketchId = m.sketch("P", topPlane(), rect(5, 2, 10, 5));
        v.shapeId = 1; v.axis = 3;
        m.add(v, FeatureType::Revolve, "Ring");
        std::string one = m.build().errors.back();
        m["Plane1"].conKind = ConKind::EdgeAxis;
        std::string two = m.build().errors.back();
        bool ok = one.find("isn't an axis") != std::string::npos && two.find("doesn't lie in the plane") != std::string::npos;
        report(ok, "con-wrong-axis", ok ? "says so" : one + " / " + two);
    }
    return s_failures;
}
