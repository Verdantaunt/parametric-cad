// Self-checks (--check) for putting parts together: inserted designs with several bodies, placing them, joints between
// them, and finding what runs into what.
#include "Check.h"
#include "Parameters.h"
#include "Components.h"
#include "Expr.h"
#include "Modeler.h"
#include "Motion.h"
#include "Pick.h"
#include "raymath.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

BuildResult build(Document& doc) {
    applyParameters(doc);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    rememberPicks(doc, r);
    return r;
}

std::string errorsOf(const BuildResult& r) {
    std::string s;
    for (const std::string& e : r.errors) if (!e.empty()) s += (s.empty() ? "" : "; ") + e;
    return s;
}

// A block standing on the ground (or at height y), with a round hole through it when hole > 0
int addBlock(Document& doc, int body, Rectangle on, float y, float h, float hole = 0, Vector2 holeAt = {0, 0}) {
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = doc.newName(sk.type); sk.hidden = true;
    sk.plane = topPlane(); sk.plane.origin.y = y; sk.planeName = "Top";
    Shape s;
    s.id = sk.nextShapeId++; s.type = ShapeType::Rect; s.pos = {on.x, on.y}; s.w = on.width; s.h = on.height;
    sk.shapes.push_back(s);
    if (hole > 0) {
        Shape c;
        c.id = sk.nextShapeId++; c.type = ShapeType::Circle; c.pos = holeAt; c.diameter = hole;
        sk.shapes.push_back(c);
    }
    doc.features.push_back(sk);
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Extrude; f.name = doc.newName(f.type); f.sketchId = sk.id; f.shapeId = 1; f.distance = h; f.body = body;
    doc.features.push_back(f);
    return f.id;
}

int addPin(Document& doc, int body, float d, float h) {
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = doc.newName(sk.type); sk.hidden = true;
    sk.plane = topPlane(); sk.planeName = "Top";
    Shape c;
    c.id = sk.nextShapeId++; c.type = ShapeType::Circle; c.diameter = d;
    sk.shapes.push_back(c);
    doc.features.push_back(sk);
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Extrude; f.name = doc.newName(f.type); f.sketchId = sk.id; f.shapeId = 1; f.distance = h; f.body = body;
    doc.features.push_back(f);
    return f.id;
}

void write(const std::string& file, const Document& d) { std::ofstream(fs::u8path(file), std::ios::binary) << saveDocument(d); }

int insert(Document& doc, const std::string& file, const std::string& name, Vector3 at = {0, 0, 0}) {
    ComponentData data;
    std::string err;
    if (!componentData(file, data, err)) { report(false, "insert " + name, err); return -1; }
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Import; f.name = name; f.meshPlace = false; f.angle = 0; f.linkPath = file; f.linkStamp = fileStamp(file); f.move = at;
    fillComponent(doc, f, data, true);
    doc.features.push_back(f);
    syncComponents(doc);
    return f.id;
}

BodyStats body(const BuildResult& r, int id) {
    for (const BodyStats& b : bodyStats(r)) if (b.body == id) return b;
    return {};
}

bool near(Vector3 a, Vector3 b, float by = 0.02f) { return Vector3Distance(a, b) < by; }
std::string say(Vector3 v) { char t[80]; std::snprintf(t, sizeof t, "(%.2f %.2f %.2f)", v.x, v.y, v.z); return t; }

// Pick the highest (or lowest) flat face of a body, holding on to its middle (kind 0) or its first hole, corner...
bool pick(const BuildResult& r, int id, bool top, int kind, EdgeRef& face, JointSnap& snap) {
    int best = -1;
    for (size_t t = 0; t < r.tris.size(); t++) {
        if (bodyOfTri(r, (int)t) != id || r.tris[t].normal.y * (top ? 1 : -1) < 0.99f) continue;
        if (best < 0 || (r.tris[t].a.y - r.tris[best].a.y) * (top ? 1 : -1) > 1e-3f) best = (int)t;
    }
    if (best < 0) return false;
    face = {faceCentre(r, best), {0, 0, 0}, r.tris[best].normal, {0, 0, 0}};
    snap = {};
    if (!kind) return true;
    std::vector<int> of;
    flatFaceLoops(r, best, nullptr, &of);
    std::vector<std::array<Vector3, 3>> tris;
    for (int t : of) tris.push_back({r.tris[t].a, r.tris[t].b, r.tris[t].c});
    for (const FacePoint& p : facePoints(tris, r.tris[best].normal))
        if (p.kind == kind) { snap = {kind, Vector3Subtract(p.at, face.a)}; return true; }
    return false;
}

int join(Document& doc, const BuildResult& r, int moves, bool top, int stays, int kind, int motion = 0) {
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Joint; f.name = doc.newName(f.type); f.distance = 0; f.angle = 0; f.body = moves; f.sourceId = stays; f.motion = motion;
    f.motionMin = 0; f.motionMax = 90;
    f.edges.resize(2);
    if (!pick(r, moves, top, 0, f.edges[0], f.snaps[0]) || !pick(r, stays, true, kind, f.edges[1], f.snaps[1])) { report(false, "assembly-pick", "no such place on body " + std::to_string(stays)); return -1; }
    doc.features.push_back(f);
    return f.id;
}

}  // namespace

int checkAssembly() {
    s_failures = 0;
    std::error_code ec;
    {   // a hole whose corners are double, next to nothing apart and on each side of where they would be rounded, is still a hole
        std::vector<std::array<Vector3, 3>> face;
        const int n = 48;
        auto rim = [&](int k, float r, float off) { const float t = 2 * PI * k / n; return Vector3{r * std::cos(t) + off, 0, r * std::sin(t)}; };
        for (int k = 0; k < n; k++) {
            const float off = 4e-5f;
            const Vector3 a = rim(k, 4, 0), b = rim(k + 1, 4, 0), a2 = rim(k, 4, off), c = rim(k, 9, 0), d = rim(k + 1, 9, 0);
            face.push_back({a, b, c});
            face.push_back({a2, c, a});  // nearly nothing
            face.push_back({b, d, c});
        }
        int holes = 0;
        for (const FacePoint& p : facePoints(face, {0, 1, 0})) holes += p.kind == 1 && near(p.at, {0, 0, 0});
        report(holes == 2 && facePoints(face, {0, 1, 0}).size() == 2, "double corners", std::to_string(holes) + " round edges (want 2)");
    }
    fs::path dir = fs::temp_directory_path(ec) / "pcad-assembly-check";
    fs::create_directories(dir, ec);
    const std::string baseFile = (dir / "base.pcad").u8string(), pinFile = (dir / "pin.pcad").u8string(), halfFile = (dir / "half.pcad").u8string();

    // base: a plate with a hole at (20, 10) -> world (20, y, -10), and a post beside it
    Document base;
    const int plate = addBlock(base, 1, {-30, -20, 60, 40}, 0, 10, 10, {20, 10});
    addBlock(base, 2, {-80, -5, 10, 10}, 0, 30);
    base.bodyNames[1] = "Plate";
    base.bodyNames[2] = "Post";
    base.bodyColors[2] = {200, 40, 40, 255};
    write(baseFile, base);
    Document pin;
    addPin(pin, 1, 8, 20);
    write(pinFile, pin);

    Document doc;
    const int baseId = insert(doc, baseFile, "base:1"), pinId = insert(doc, pinFile, "pin:1", {60, 0, 0});
    BuildResult r = build(doc);
    {
        const Component* c = doc.component(baseId);
        bool ok = r.bodyIds == std::vector<int>{1, 2, 3} && errorsOf(r).empty() && c && c->bodies == std::vector<int>{1, 2} && doc.bodyName(1) == "Plate" && doc.bodyName(2) == "Post" &&
                  doc.bodyName(3) == "pin:1" && doc.bodyColor(2).r == 200 && std::fabs(body(r, 2).volume - 3000) < 1 && doc.sameUnit(1, 2) && !doc.sameUnit(1, 3);
        report(ok, "assembly-insert", ok ? "every body kept apart, with its name and colour" : "bodies " + std::to_string(r.bodyIds.size()) + " " + errorsOf(r) + " " + doc.bodyName(1) + ", " + doc.bodyName(3));
    }
    {
        doc.component(pinId)->fixed = true;
        doc.okTouch = {{1, 3}};
        Document back;
        std::string err;
        bool ok = loadDocument(saveDocument(doc), back, err) && back.components.size() == 2 && back.component(pinId) && back.component(pinId)->fixed && back.okTouch == doc.okTouch;
        BuildResult again = build(back);
        ok = ok && again.bodyIds == r.bodyIds && near(body(again, 3).centre, body(r, 3).centre) && saveDocument(back) == saveDocument(doc);
        report(ok, "assembly-save", ok ? "components, locks and places come back" : "lost something " + err);
        doc.component(pinId)->fixed = false;
        doc.okTouch.clear();
    }
    {
        size_t n = doc.features.size();
        placeBodies(doc, joinedBodies(doc, r, 3), {40, 0, 5});
        r = build(doc);
        bool ok = doc.features.size() == n && near(body(r, 3).centre, {100, 10, 5});
        report(ok, "assembly-drag", ok ? "a part put down somewhere else" : "pin at " + say(body(r, 3).centre) + ", " + std::to_string(doc.features.size() - n) + " new features");
    }
    // the pin into the hole of the plate, standing on it
    const int joint = join(doc, r, 3, false, 1, 1, 1);
    r = build(doc);
    {
        bool ok = errorsOf(r).empty() && near(body(r, 3).centre, {20, 20, -10});
        report(ok, "joint-hole", ok ? "the pin sits over the hole" : "pin at " + say(body(r, 3).centre) + " " + errorsOf(r));
    }
    {
        Document d = doc;
        Feature& j = *d.find(joint);
        j.jointFlip = true;
        BuildResult b = build(d);
        bool ok = near(body(b, 3).centre, {20, 0, -10});
        j = *doc.find(joint);
        j.offX = 3; j.offY = 4; j.distance = 2;
        b = build(d);
        Vector3 at = body(b, 3).centre;
        ok = ok && std::fabs(at.y - 22) < 0.02f && std::fabs(Vector2Distance({at.x, at.z}, {20, -10}) - 5) < 0.02f;
        report(ok, "joint-offset", ok ? "flip, gap and offset" : "pin at " + say(at));
    }
    {
        // everything joined goes along, both as inserted and once something was done to it
        std::string why;
        for (int fillet = 0; fillet < 2; fillet++) {
            Document d = doc;
            if (fillet) addBlock(d, 3, {-2, -2, 4, 4}, 60, 1);  // (a lump on the pin's body)
            BuildResult b = build(d);
            Vector3 before[3] = {body(b, 1).centre, body(b, 2).centre, body(b, 3).centre};
            std::vector<int> all = joinedBodies(d, b, 3);
            if (all != std::vector<int>{1, 2, 3}) why = "joined: " + std::to_string(all.size());
            for (int step = 1; step <= 3; step++) {
                placeBodies(d, all, {7, 3, -4});
                b = build(d);
                Vector3 by = Vector3Scale({7, 3, -4}, (float)step);
                for (int k = 0; k < 3; k++)
                    if (!near(body(b, k + 1).centre, Vector3Add(before[k], by))) why = "body " + std::to_string(k + 1) + " at " + say(body(b, k + 1).centre) + " for " + say(Vector3Add(before[k], by));
                // it still turns about its own axis
                Vector3 axis = Vector3Add({20, 15, -10}, by), turned = Vector3Transform(axis, bodyMotion(d, b, 3, {{joint, 70.0f}}));
                Vector3 side = Vector3Transform(Vector3Add(axis, {3, 0, 0}), bodyMotion(d, b, 3, {{joint, 70.0f}}));
                if (!near(turned, axis)) why = "axis at " + say(turned) + " for " + say(axis);
                if (near(side, Vector3Add(axis, {3, 0, 0}), 1)) why = "doesn't turn";
            }
            size_t moves = 0;
            for (const Feature& f : d.features) moves += f.type == FeatureType::Move;
            if (moves != (size_t)fillet) why = std::to_string(moves) + " moves in the timeline";
        }
        report(why.empty(), "assembly-drag-joined", why.empty() ? "joined parts go along, joints keep their axis" : why);
    }
    {
        // joining the other way: the base has two bodies, both come
        Document d = doc;
        d.features.pop_back();
        BuildResult b = build(d);
        Feature f = *doc.find(joint);
        f.id = d.nextId++;
        f.body = 1;
        f.sourceId = 3;
        pick(b, 1, false, 0, f.edges[0], f.snaps[0]);
        pick(b, 3, true, 0, f.edges[1], f.snaps[1]);
        Vector3 apart = Vector3Subtract(body(b, 2).lo, body(b, 1).lo);
        d.features.push_back(f);
        b = build(d);
        Vector3 now = Vector3Subtract(body(b, 2).lo, body(b, 1).lo);
        bool ok = std::fabs(body(b, 1).lo.y - 20) < 0.02f && std::fabs(body(b, 2).lo.y - 20) < 0.02f && std::fabs(Vector3Length(now) - Vector3Length(apart)) < 0.02f;
        report(ok, "joint-component", ok ? "a component is joined in one piece" : "post " + say(now) + " from the plate, was " + say(apart));
    }
    {
        // the base's file changes: a thicker plate and one body more
        base.find(plate)->distance = 16;
        addBlock(base, 3, {-80, 30, 10, 10}, 0, 5);
        write(baseFile, base);
        fs::last_write_time(fs::u8path(baseFile), fs::last_write_time(fs::u8path(baseFile), ec) + std::chrono::seconds(5), ec);
        std::string notes;
        int n = refreshComponents(doc, "", false, notes);
        r = build(doc);
        bool ok = n == 1 && notes.empty() && errorsOf(r).empty() && doc.component(baseId)->bodies == std::vector<int>{1, 2, 4} && near(body(r, 3).centre, {20, 26, -10});
        report(ok, "assembly-update", ok ? "bodies keep their numbers, a new one gets the next, the pin follows" : notes + errorsOf(r) + " pin at " + say(body(r, 3).centre));
    }
    {
        // an assembly inside another
        doc.components[0].name = "base:1";
        write(halfFile, doc);
        Document outer;
        int a = insert(outer, halfFile, "half:1"), b = insert(outer, halfFile, "half:2", {0, 0, 200});
        BuildResult o = build(outer);
        const Feature* f = outer.find(a);
        bool ok = o.bodyIds.size() == 8 && f->parts.size() == 4 && f->parts[0].path == std::vector<std::string>{"base:1"} && outer.component(b)->bodies.front() == 5 && outer.component(b)->bodies.size() == 4;
        report(ok, "assembly-nested", ok ? "components inside a component keep their place" : std::to_string(o.bodyIds.size()) + " bodies");
    }
    {
        // a bar lies on a plate and runs into the wall on it: only what is in the wall is shown, not the side that touches
        Document d;
        addBlock(d, 1, {0, 0, 40, 40}, 0, 10);
        addBlock(d, 1, {30, 0, 10, 40}, 0, 30);
        addBlock(d, 2, {2, 10, 32, 20}, 9.99995f, 6);
        const std::vector<Overlap> o = findOverlaps(build(d));
        float from = 1e9f, to = -1e9f;
        if (o.size() == 1) for (const Triangle3& t : o[0].tris) for (Vector3 v : {t.a, t.b, t.c}) { from = std::min(from, v.x); to = std::max(to, v.x); }
        report(o.size() == 1 && std::fabs(from - 30) < 0.02f && std::fabs(to - 34) < 0.02f, "assembly-overlap", std::to_string(o.size()) + " overlap from " + std::to_string(from) + " to " + std::to_string(to) + " (want 1, 30 to 34)");
    }
    {
        // the pin (d 8) stands on the plate over the hole (d 10): straight down it goes in, a bit aside it doesn't
        auto down = [&](float x) { return bodiesHit(r, {3}, MatrixTranslate(x, -10, 0)); };
        bool ok = bodiesHit(r, {3}, MatrixIdentity()).empty() && down(0).empty() && down(4) == std::vector<int>{1} && findOverlaps(r).empty();
        report(ok, "assembly-collide", ok ? "touching is fine, running into is found" : "rest " + std::to_string(bodiesHit(r, {3}, MatrixIdentity()).size()) + ", down " + std::to_string(down(0).size()) + ", aside " + std::to_string(down(4).size()));
    }
    {
        Document d = doc;
        deleteComponent(d, pinId);
        BuildResult b = build(d);
        bool ok = b.bodyIds == std::vector<int>{1, 2, 4} && !d.find(joint) && !d.component(pinId) && errorsOf(b).empty();
        d = doc;
        deleteComponent(d, baseId);
        b = build(d);
        ok = ok && b.bodyIds == std::vector<int>{3} && d.features.size() == 1;
        report(ok, "assembly-delete", ok ? "a component goes with its joints, nothing else does" : std::to_string(b.bodyIds.size()) + " bodies left " + errorsOf(b));
    }
    {
        // Delete on a body: a step that takes it away, and gives it back when the step goes
        Document d;
        addBlock(d, 1, {0, 0, 20, 20}, 0, 10);
        addBlock(d, 2, {50, 0, 20, 20}, 0, 10);
        Feature f;
        f.id = d.nextId++; f.type = FeatureType::Remove; f.name = d.newName(f.type); f.body = 1; f.moveBodies = {1};
        d.features.push_back(f);
        BuildResult b = build(d);
        bool ok = b.bodyIds == std::vector<int>{2} && errorsOf(b).empty() && f.name == "Remove1";
        Document back;
        std::string err;
        ok = ok && loadDocument(saveDocument(d), back, err) && back.find(f.id) && back.find(f.id)->type == FeatureType::Remove && build(back).bodyIds == b.bodyIds;
        addBlock(back, 1, {0, 0, 10, 10}, 0, 5);  // the number can be used again after it
        ok = ok && build(back).bodyIds == std::vector<int>{1, 2};
        d.find(f.id)->moveBodies = {1, 2};
        ok = ok && build(d).empty;
        d.features.pop_back();
        ok = ok && build(d).bodyIds == std::vector<int>{1, 2};
        report(ok, "body-delete", ok ? "gone from that step on, saved, and back without the step" : std::to_string(b.bodyIds.size()) + " bodies left " + errorsOf(b) + err);
    }
    fs::remove_all(dir, ec);
    return s_failures;
}
