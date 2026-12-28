#include "Check.h"
#include "Parameters.h"
#include "AppFiles.h"
#include "FileDialog.h"
#include "Components.h"
#include "Library.h"
#include "Note.h"
#include "Render.h"
#include <set>
#include "ImageTrace.h"
#include "Geometry.h"
#include "SketchEdit.h"
#include "SketchSnap.h"
#include "SketchSolver.h"
#include "DxfIO.h"
#include "TextOutline.h"
#include "Demos.h"
#include "MeshImport.h"
#include "Modeler.h"
#include "Motion.h"
#include "StlExport.h"
#include "VersionStore.h"
#include "Updater.h"
#include "Drawing.h"
#include "StressStudy.h"
#include "SheetMetal.h"
#include "raylib.h"
#include "raymath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace {

struct Stats {
    double volume = 0;
    size_t tris = 0;
    int    bodies = 0;
    int    openEdges = 0;      // edges used by an odd number of triangles (0 = watertight)
    int    touchingEdges = 0;  // edges where two pieces of the solid touch (allowed, but noted)
    std::vector<std::string> errors;
};

Stats measure(Document doc) {
    Stats st;
    std::string perr = applyParameters(doc);
    if (!perr.empty()) st.errors.push_back("parameters: " + perr);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    for (size_t i = 0; i < r.errors.size(); i++)
        if (!r.errors[i].empty()) st.errors.push_back(doc.features[i].name + ": " + r.errors[i]);
    st.tris = r.tris.size();
    st.bodies = (int)r.bodyIds.size();
    // Join corners that sit at exactly the same spot, then count how many triangles use each edge.
    // Bodies are welded separately: two bodies may touch without being one solid.
    for (size_t b = 0; b < r.bodyTris.size(); b++) {
        std::map<std::tuple<float, float, float>, int> ids;
        std::map<std::pair<int, int>, int> edgeUse;
        auto id = [&](Vector3 p) {
            auto key = std::make_tuple(p.x, p.y, p.z);  // the mesh shares corners exactly
            auto it = ids.find(key);
            if (it != ids.end()) return it->second;
            int n = (int)ids.size();
            ids[key] = n;
            return n;
        };
        for (size_t t = r.bodyTris[b].first; t < r.bodyTris[b].second; t++) {
            const Triangle3& tr = r.tris[t];
            Vector3 a = tr.a, c = tr.b, d = tr.c;
            st.volume += (a.x * (c.y * d.z - c.z * d.y) - a.y * (c.x * d.z - c.z * d.x) + a.z * (c.x * d.y - c.y * d.x)) / 6.0;
            int i0 = id(a), i1 = id(c), i2 = id(d);
            for (auto [u, v] : {std::pair{i0, i1}, std::pair{i1, i2}, std::pair{i2, i0}})
                if (u != v) edgeUse[{std::min(u, v), std::max(u, v)}]++;
        }
        for (auto& [e, n] : edgeUse)
            if (n % 2) st.openEdges++;          // a hole in the surface
            else if (n > 2) st.touchingEdges++;  // two pieces touch along an edge: still a closed solid
    }
    return st;
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// A joint must follow its faces when an earlier feature changes size: make the box of demo 8
// taller and wider, and the plug (body 2) must still sit 8 mm into the middle of its top.
int checkJointFollows() {
    Document doc = makeDemo(8);
    doc.features.resize(doc.indexOf(doc.features.back().id) - 1);  // drop Combine and Move
    for (Feature& f : doc.features)
        if (f.name == "Box") f.distance = 35;
    for (Feature& f : doc.features)
        if (f.type == FeatureType::Sketch) f.shapes[0].w = 60;  // box 60 wide instead of 40
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    float minY = 1e9f, minX = 1e9f, maxX = -1e9f;
    for (size_t b = 0; b < r.bodyIds.size(); b++) {
        if (r.bodyIds[b] != 2) continue;
        for (size_t t = r.bodyTris[b].first; t < r.bodyTris[b].second; t++)
            for (Vector3 v : {r.tris[t].a, r.tris[t].b, r.tris[t].c}) {
                minY = std::min(minY, v.y);
                minX = std::min(minX, v.x);
                maxX = std::max(maxX, v.x);
            }
    }
    // box now runs x -20..40, so its top centre is x = 10; the plug is 20 wide
    bool ok = std::fabs(minY - 27) < 0.01f && std::fabs((minX + maxX) / 2 - 10) < 0.01f;
    std::printf("%s %-24s plug bottom at %.2f (want 27), centre x %.2f (want 10)\n", ok ? "ok  " : "FAIL",
                "joint-follows-resize", minY, (minX + maxX) / 2);
    return ok ? 0 : 1;
}

// A sketch on a side face must move with that face: a boss on the +X side of a box stays
// attached (no gap, no overlap) when the box gets wider.
int checkSketchFollows() {
    auto make = [](float width) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1";
        s1.plane = topPlane(); s1.planeName = "Top"; s1.hidden = true;
        s1.shapes.push_back(makeRect(s1.nextShapeId++, {-20, -20}, width, 40, 0));
        doc.features.push_back(s1);
        Feature e1;
        e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Box";
        e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 30;
        doc.features.push_back(e1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({20, 15, 0}, {1, 0, 0}); s2.planeName = "Face"; s2.hidden = true;  // made when 40 wide
        s2.shapes.push_back(makeCircle(s2.nextShapeId++, {0, 0}, 10));
        doc.features.push_back(s2);
        Feature e2 = e1;
        e2.id = doc.nextId++; e2.name = "Boss"; e2.sketchId = s2.id; e2.distance = 10;
        doc.features.push_back(e2);
        return doc;
    };
    Document doc = make(70);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    float maxX = -1e9f;
    for (const Triangle3& tr : r.tris)
        for (Vector3 v : {tr.a, tr.b, tr.c}) maxX = std::max(maxX, v.x);
    bool ok = r.bodyIds.size() == 1 && std::fabs(maxX - 60) < 0.01f;  // box to x = 50, boss 10 more
    std::printf("%s %-24s boss ends at x %.2f (want 60)\n", ok ? "ok  " : "FAIL", "sketch-follows-face", maxX);
    return ok ? 0 : 1;
}

// Playing a joint's motion must put the body where the model would put it at that turn or gap.
int checkJointMotion() {
    Document doc = makeDemo(8);
    doc.features.resize(doc.indexOf(doc.features.back().id) - 1);  // drop Combine and Move
    Feature& j = doc.features.back();
    j.angle = 10;
    j.edges[0].a = {45, 0, 0};  // off-centre, so turning really moves it
    float worst = 0;
    for (int motion : {1, 2}) {
        j.motion = motion;
        float value = motion == 1 ? 55.0f : 3.5f;
        BuildResult at = buildModel(doc);
        Document moved = doc;
        (motion == 1 ? moved.features.back().angle : moved.features.back().distance) = value;
        BuildResult want = buildModel(moved);
        Matrix m = jointMotion(at.jointFaces.count(j.id) ? [&] { Feature g = j; g.edges[1].a = at.jointFaces[j.id].second; return g; }() : j, value);
        for (size_t b = 0; b < at.bodyIds.size(); b++) {
            if (at.bodyIds[b] != 2) continue;
            for (size_t t = at.bodyTris[b].first; t < at.bodyTris[b].second; t++) {
                Vector3 p = Vector3Transform(at.tris[t].a, m), q = want.tris[want.bodyTris[b].first + (t - at.bodyTris[b].first)].a;
                worst = std::max(worst, Vector3Distance(p, q));
            }
        }
    }
    bool ok = worst < 0.01f;
    std::printf("%s %-24s furthest off %.4f mm\n", ok ? "ok  " : "FAIL", "joint-motion", worst);
    return ok ? 0 : 1;
}

// Hinges and the motion study (demo 28: a box, a lid hinged on its back edge, a knob on the lid).
int checkHingeMotion() {
    int fails = 0;
    Document doc = makeDemo(28);
    BuildResult at = buildModel(doc);
    Feature* hinge = nullptr;
    for (Feature& f : doc.features)
        if (f.type == FeatureType::Joint && f.motion == 3) hinge = &f;
    bool built = hinge && at.bodyIds.size() == 3 && std::all_of(at.errors.begin(), at.errors.end(), [](const std::string& e) { return e.empty(); });
    // 1. Swinging the lid on screen must match the model built with the lid opened that far, and the
    //    knob must ride along with the lid.
    float worst = 1e9f, liftY = 0;
    if (built) {
        worst = 0;
        Document open = doc;
        open.find(hinge->id)->hingeAngle = 60;
        BuildResult want = buildModel(open);
        JointValues v = {{hinge->id, 60.0f}};
        for (size_t b = 0; b < at.bodyIds.size() && b < want.bodyIds.size(); b++) {
            Matrix m = bodyMotion(doc, at, at.bodyIds[b], v);
            for (size_t t = at.bodyTris[b].first; t < at.bodyTris[b].second; t++) {
                Vector3 p = Vector3Transform(at.tris[t].a, m), q = want.tris[want.bodyTris[b].first + (t - at.bodyTris[b].first)].a;
                worst = std::max(worst, Vector3Distance(p, q));
                if (at.bodyIds[b] == 2) liftY = std::max(liftY, q.y);
            }
        }
    }
    bool ok1 = built && worst < 0.01f && liftY > 60;  // opened 60 degrees the lid's front edge is up high
    std::printf("%s %-24s furthest off %.4f mm, lid top at %.1f (want over 60)\n", ok1 ? "ok  " : "FAIL", "hinge-motion", worst, liftY);
    fails += ok1 ? 0 : 1;
    // 2. Contact: the lid can't swing down into the box, so its free range starts at 0.
    float lo = 0, hi = 0;
    bool ok2 = false;
    if (built) {
        hinge->motionMin = -30;
        ok2 = freeRange(doc, at, *hinge, lo, hi) && lo > -0.5f && lo <= 0.01f && std::fabs(hi - 110) < 1e-3f;
        hinge->motionMin = 0;
    }
    std::printf("%s %-24s free from %.2f to %.1f deg (want about 0 to 110)\n", ok2 ? "ok  " : "FAIL", "hinge-contact", lo, hi);
    fails += ok2 ? 0 : 1;
    // 3. Gravity: let go at 80 degrees it falls shut; past upright (100) it falls back to its stop.
    float shut = -1, back = -1;
    if (built) {
        std::map<int, std::pair<float, float>> limits = {{hinge->id, {0.0f, 110.0f}}};
        std::vector<GravityJoint> model = prepareGravity(doc, at, limits);
        for (float startAt : {80.0f, 100.0f}) {
            JointValues v = {{hinge->id, startAt}}, w;
            for (int i = 0; i < 240; i++) gravityStep(doc, at, model, v, w, 1 / 60.0f);
            (startAt < 90 ? shut : back) = v[hinge->id];
        }
    }
    bool ok3 = shut >= 0 && shut < 1 && back > 109;
    std::printf("%s %-24s from 80 ends at %.1f, from 100 at %.1f (want 0, 110)\n", ok3 ? "ok  " : "FAIL", "hinge-gravity", shut, back);
    fails += ok3 ? 0 : 1;
    // 4. Motion link: the knob driven by the lid at ratio 2, and hinge settings survive saving.
    bool ok4 = false;
    if (built) {
        Feature* knob = &doc.features.back();
        knob->linkJoint = hinge->id;
        knob->linkRatio = 2;
        float kv = jointValue(doc, *knob, {{hinge->id, 30.0f}});
        Document again;
        std::string err;
        bool saved = loadDocument(saveDocument(doc), again, err) && again.features.back().linkJoint == hinge->id &&
                     again.features.back().linkRatio == 2 && again.find(hinge->id)->motion == 3 &&
                     Vector3Distance(again.find(hinge->id)->hingeB, hinge->hingeB) < 1e-4f;
        ok4 = std::fabs(kv - 60) < 1e-3f && saved;
        std::printf("%s %-24s knob at %.1f deg when the lid is at 30 (want 60), saved %s\n", ok4 ? "ok  " : "FAIL", "motion-link", kv, saved ? "yes" : "no");
    } else {
        std::printf("FAIL %-24s demo 28 didn't build\n", "motion-link");
    }
    fails += ok4 ? 0 : 1;
    return fails;
}

// The motion examples (28-32) build cleanly, their joints move freely where they should, and the
// pendulum swings under gravity.
int checkMotionExamples() {
    int fails = 0;
    for (int d : {28, 29, 30, 31, 32, 33, 34, 35, 36, 21}) {
        Document doc = makeDemo(d);
        BuildResult r = buildModel(doc);
        std::string err;
        for (size_t i = 0; i < r.errors.size(); i++)
            if (!r.errors[i].empty()) err = doc.features[i].name + ": " + r.errors[i];
        std::vector<const Feature*> moving = movingJoints(doc, r);
        std::string ranges;
        bool free = true;
        for (const Feature* j : moving) {
            if (j->linkJoint >= 0) continue;
            float lo, hi;
            bool known = freeRange(doc, r, *j, lo, hi);
            char buf[96];
            std::snprintf(buf, sizeof buf, " %s %.1f..%.1f", known ? "" : "(overlap)", lo, hi);
            ranges += buf;
            // every example can move all the way it is meant to, except into what it rests on
            if (!known || hi < std::max(j->motionMin, j->motionMax) - 0.01f) free = false;
        }
        bool ok = err.empty() && !moving.empty() && free && findOverlaps(r).empty();
        std::printf("%s %-24s %zu moving joint(s),%s%s\n", ok ? "ok  " : "FAIL", ("motion-demo" + std::to_string(d)).c_str(), moving.size(),
                    ranges.c_str(), err.empty() ? "" : ("  " + err).c_str());
        fails += ok ? 0 : 1;
        if (d == 30 && ok) {  // pendulum: let go at 60 degrees, it swings past the middle and slowly settles
            std::vector<GravityJoint> model = prepareGravity(doc, r, {});
            JointValues v = {{moving[0]->id, 60.0f}}, w;
            float lowest = 60;
            for (int i = 0; i < 60; i++) { gravityStep(doc, r, model, v, w, 1 / 60.0f); lowest = std::min(lowest, v[moving[0]->id]); }
            for (int i = 0; i < 600; i++) gravityStep(doc, r, model, v, w, 1 / 60.0f);
            bool swing = lowest < -30 && std::fabs(v[moving[0]->id]) < 5;
            std::printf("%s %-24s swung to %.1f deg in 1 s, %.1f after 11 s (want under -30, near 0)\n", swing ? "ok  " : "FAIL", "pendulum-gravity", lowest, v[moving[0]->id]);
            fails += swing ? 0 : 1;
        }
    }
    return fails;
}

// "As built" joints leave the parts where they were modelled (demo 33's arm is the same with or
// without its joints), and the print-in-place hinge primitive comes with a hinge that lifts leaf B.
int checkAsBuilt() {
    Document doc = makeDemo(33), loose = doc;
    loose.features.erase(std::remove_if(loose.features.begin(), loose.features.end(), [](const Feature& f) { return f.type == FeatureType::Joint; }), loose.features.end());
    BuildResult a = buildModel(doc), b = buildModel(loose);
    float off = a.tris.size() == b.tris.size() ? 0 : 1e9f;
    for (size_t t = 0; t < a.tris.size() && off < 1e9f; t++) off = std::max(off, Vector3Distance(a.tris[t].a, b.tris[t].a));
    bool ok1 = off < 1e-4f;
    std::printf("%s %-24s parts moved %.5f mm by their joints (want 0)\n", ok1 ? "ok  " : "FAIL", "as-built-joints", off);
    Document h;
    addPrimitiveFeatures(h, 7, 1, -1);
    BuildResult hr = buildModel(h);
    std::vector<const Feature*> moving = movingJoints(h, hr);
    float top = -1;
    if (moving.size() == 1) {
        int leafB = moving[0]->body;
        for (size_t i = 0; i < hr.bodyIds.size(); i++)
            if (hr.bodyIds[i] == leafB) {
                Matrix m = bodyMotion(h, hr, leafB, {{moving[0]->id, 90.0f}});
                for (size_t t = hr.bodyTris[i].first; t < hr.bodyTris[i].second; t++) top = std::max(top, Vector3Transform(hr.tris[t].a, m).y);
            }
    }
    bool ok2 = moving.size() == 1 && top > 15;  // opened 90 degrees, the 15 mm leaf stands up
    std::printf("%s %-24s %zu hinge joint(s), leaf B top at %.1f mm when opened 90 deg (want 1, over 15)\n", ok2 ? "ok  " : "FAIL", "hinge-part-joint", moving.size(), top);
    return (ok1 ? 0 : 1) + (ok2 ? 0 : 1);
}

// Interference: the plug of demo 8 sits 8 mm into the box (20 x 20 x 8 = 3200 mm^3 shared), and
// sliding it down from 5 mm above the box must hit the box just below 0.
int checkInterference() {
    Document doc = makeDemo(8);
    doc.features.resize(doc.indexOf(doc.features.back().id) - 1);  // drop Combine and Move
    BuildResult r = buildModel(doc);
    std::vector<Overlap> o = findOverlaps(r);
    bool ok1 = o.size() == 1 && std::fabs(o[0].volume - 3200) < 1 && !o[0].tris.empty();
    std::printf("%s %-24s %zu overlap(s), %.1f mm3 (want 1, 3200)\n", ok1 ? "ok  " : "FAIL", "interference", o.size(), o.empty() ? 0.0 : o[0].volume);
    Feature& j = doc.features.back();
    j.distance = 5; j.motion = 2; j.motionMin = 5; j.motionMax = -5;
    BuildResult r2 = buildModel(doc);
    std::vector<MotionHit> h = findMotionHits(doc, r2);
    bool ok2 = findOverlaps(r2).empty() && h.size() == 1 && h[0].value < 0 && h[0].value > -0.2f;
    std::printf("%s %-24s %zu hit(s), first at %.3f mm (want 1, just below 0)\n", ok2 ? "ok  " : "FAIL", "motion-collision", h.size(), h.empty() ? 0.0f : h[0].value);
    return (ok1 ? 0 : 1) + (ok2 ? 0 : 1);
}

// STL round trip: export a part, insert the file as a mesh body, and the volume must match.
int checkMeshImport() {
    Document src = makeDemo(6);
    updateAttachedPlanes(src);
    BuildResult a = buildModel(src);
    std::string path = "check-mesh.stl";
    bool ok = writeStl(path, a.tris);
    ImportedMesh mesh;
    std::string err;
    ok = ok && readMeshFile(path, mesh, err);
    std::remove(path.c_str());
    double want = measure(src).volume, got = 0;
    if (ok) {
        Document doc;
        Feature f;
        f.id = doc.nextId++; f.type = FeatureType::Import; f.name = "Mesh1";
        f.meshVerts = mesh.verts; f.meshTris = mesh.tris; f.meshFile = "check.stl"; f.meshPlace = false;
        doc.features.push_back(f);
        Stats st = measure(doc);
        Document again;  // and through a saved file
        ok = st.errors.empty() && loadDocument(saveDocument(doc), again, err) && std::fabs(measure(again).volume - st.volume) < 1e-3;
        got = st.volume;
    }
    ok = ok && std::fabs(got - want) < 0.01;
    std::printf("%s %-24s %.1f mm3 back from STL (want %.1f)%s\n", ok ? "ok  " : "FAIL", "mesh-import", got, want,
                err.empty() ? "" : (" - " + err).c_str());
    return ok ? 0 : 1;
}

// STEP files: save a part, open the file, and it is the same part with the same round faces. Opened parts can be cut and
// scaled, go through a .pcad file, and still have their round faces when they are saved as STEP again.
int checkStep() {
    int failures = 0;
    auto size = [](const std::vector<step::Solid>& list) { double v = 0; for (const step::Solid& s : list) v += step::volume(s); return v; };
    auto report = [&](bool ok, const char* what, const std::string& got) {
        std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", what, got.c_str());
        failures += !ok;
    };
    // demo, flat faces, round faces: plate with holes, knob with rounded rims, spur gears, robot arm
    struct Want { int demo, flat, round; };
    for (Want w : {Want{1, 8, 8}, Want{10, 7, 7}, Want{16, 76, 74}, Want{33, 49, 19}}) {
        Document d = makeDemo(w.demo);
        updateAttachedPlanes(d);
        std::vector<step::Solid> parts = stepBodies(d, buildModel(d)), back;
        step::WriteReport wr;
        step::ReadReport rr;
        std::string err, text = step::write(parts, "check", wr, err);
        bool ok = !text.empty() && step::read(text, back, rr, err) && back.size() == parts.size() && wr.planes == w.flat && wr.round == w.round && !wr.facets && !wr.roughBodies;
        double a = size(parts), b = size(back);
        ok = ok && std::fabs(a - b) < 0.012 * a;  // the flat strips of a cylinder hold a little less than the real one
        for (size_t k = 0; ok && k < back.size(); k++) ok = back[k].name == parts[k].name && back[k].color.a == parts[k].color.a && back[k].color.r == parts[k].color.r && back[k].color.b == parts[k].color.b;
        char line[200];
        std::snprintf(line, sizeof line, "demo %d: %d flat, %d round, %d facets, %.0f mm3 back (the part: %.0f) %s", w.demo, wr.planes, wr.round, wr.facets, b, a, err.c_str());
        report(ok, "step-round-trip", line);
    }
    {   // Fusion calls the only body of every component Body1: the component's name is used, and no two get the same
        auto one = [](const char* name, const char* product) { step::Solid s; s.name = name; s.product = product; return s; };
        std::vector<step::Solid> v = {one("Body1", "Bracket"), one("Body1", "Bolt"), one("Body1", "Bolt"), one("Body1", "Box"), one("Lid", "Box"), one("Arm", "Robot"), one("", "")};
        step::nameApart(v, {"Bracket"});
        std::string got;
        for (const step::Solid& s : v) got += (got.empty() ? "" : ", ") + s.name;
        report(got == "Bracket 2, Bolt, Bolt 2, Box Body1, Lid, Arm, ", "step-names", got);
    }
    {   // a cylinder of 20 mm across and 30 high, opened, scaled to twice the size, with a hole across it, saved again
        Document d;
        addPrimitiveFeatures(d, 1, 1);
        d.bodyNames[1] = "R\xC3\xB8r \xC3\xA6\xC3\xA5";
        std::vector<step::Solid> parts = stepBodies(d, buildModel(d)), back;
        step::WriteReport wr;
        step::ReadReport rr;
        std::string err, text = step::write(parts, "check", wr, err);
        bool ok = step::read(text, back, rr, err) && back.size() == 1 && back[0].name == d.bodyNames[1];
        double r = 0, r2 = 0;
        int round = 0, kept = 0;
        if (ok) {
            Document e;
            Feature f = stepFeature(back[0], "check.step");
            f.id = e.nextId++;
            e.features.push_back(f);
            Feature s;
            s.id = e.nextId++; s.type = FeatureType::Scale; s.scale = 2;
            e.features.push_back(s);
            Document saved;
            ok = loadDocument(saveDocument(e), saved, err) && sameDocument(e, saved);
            Document box;  // cuts a corner off, so the round side is not whole any more
            addPrimitiveFeatures(saved, 0, 1);
            saved.features.back().cut = true;
            BuildResult b = buildModel(saved);
            for (const std::string& x : b.errors) if (!x.empty()) err = x;
            std::vector<step::Solid> again = stepBodies(saved, b), last;
            for (const step::Surface& x : again.empty() ? std::vector<step::Surface>() : again[0].surfaces) if (x.type == step::Surface::Cylinder) { round++; r2 = x.r; }
            for (const step::Surface& x : back[0].surfaces) if (x.type == step::Surface::Cylinder) r = x.r;
            text = step::write(again, "check", wr, err);
            ok = ok && err.empty() && step::read(text, last, rr, err) && round == 1 && std::fabs(r2 - 2 * r) < 1e-6 && wr.round == 1 && !wr.facets;
            kept = wr.round;
        }
        char line[200];
        std::snprintf(line, sizeof line, "\"%s\" r %.3f, twice the size r %.3f, %d round face kept after a cut %s", back.empty() ? "" : back[0].name.c_str(), r, r2, kept, err.c_str());
        report(ok, "step-open-and-save", line);
        // the same file with inches in it, and broken files
        std::string inch = text;
        const std::string mm = "(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.))";
        size_t at = inch.find(mm);
        std::vector<step::Solid> small, big;
        std::string e1, e2;
        ok = at != std::string::npos && step::read(text, small, rr, e1);
        if (ok) inch.replace(at, mm.size(), "(CONVERSION_BASED_UNIT('INCH',#900001)LENGTH_UNIT()NAMED_UNIT(*));\n#900001=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(25.4),#900002);\n#900002=" + mm);
        ok = ok && step::read(inch, big, rr, e2);
        double grown = ok ? size(big) / size(small) : 0;
        ok = ok && std::fabs(grown - 25.4 * 25.4 * 25.4) < 30;
        int crashed = 0;
        for (size_t cut = 0; cut < text.size(); cut += text.size() / 40 + 1) {
            std::string part = text.substr(0, cut), swapped = text;
            std::swap(swapped[cut], swapped[(cut * 7 + 13) % swapped.size()]);
            if (step::read(part, small, rr, e1)) crashed++;  // half a file is never a whole part
            step::read(swapped, small, rr, e1);              // any answer will do, as long as there is one
        }
        ok = ok && crashed <= 1;  // (the last bit cut off may be only the closing line)
        std::snprintf(line, sizeof line, "inches: %.0f times the volume (want 16387), %d cut-off files taken for whole %s", grown, crashed, e2.c_str());
        report(ok, "step-units-damaged", line);
    }
    {   // colours: on the body, on its faces, and on one of two copies in an assembly
        Document d;
        addPrimitiveFeatures(d, 0, 1);
        d.color = {20, 160, 60, 255};
        step::WriteReport wr;
        step::ReadReport rr;
        std::string err;
        const std::string text = step::write(stepBodies(d, buildModel(d)), "check", wr, err);
        auto number = [&](const std::string& what, size_t from) {  // of the statement that begins with `what`
            const size_t at = text.find("=" + what + "(", from), line = at == std::string::npos ? at : text.rfind('#', at);
            return line == std::string::npos ? std::string("#0") : text.substr(line, at - line);
        };
        auto with = [&](std::string file, const std::string& more) { return file.insert(file.rfind("ENDSEC;"), more); };
        auto seen = [&](const std::string& file) {
            std::vector<step::Solid> back;
            std::string list;
            if (!step::read(file, back, rr, err)) return "(" + err + ")";
            for (const step::Solid& s : back) list += (list.empty() ? "" : " ") + std::to_string(s.color.r) + "," + std::to_string(s.color.g) + "," + std::to_string(s.color.b);
            return list;
        };
        const std::string solid = number("MANIFOLD_SOLID_BREP", 0), face = number("ADVANCED_FACE", 0), shape = number("ADVANCED_BREP_SHAPE_REPRESENTATION", 0), axes = number("AXIS2_PLACEMENT_3D", text.find("MANIFOLD_SOLID_BREP"));
        const std::string yellow = "#900001=COLOUR_RGB('',1.,1.,0.);\n#900002=FILL_AREA_STYLE_COLOUR('',#900001);\n#900003=FILL_AREA_STYLE('',(#900002));\n#900004=SURFACE_STYLE_FILL_AREA(#900003);\n"
                                   "#900005=SURFACE_SIDE_STYLE('',(#900004));\n#900006=SURFACE_STYLE_USAGE(.BOTH.,#900005);\n#900007=PRESENTATION_STYLE_ASSIGNMENT((#900006));\n";
        // one face painted over: the body keeps its colour. Every face painted over: that is what you see.
        const std::string one = seen(with(text, yellow + "#900010=OVER_RIDING_STYLED_ITEM('',(#900007)," + face + "," + number("STYLED_ITEM", 0) + ");\n"));
        std::string all = yellow;
        int n = 900010;
        for (size_t at = 0; (at = text.find("=ADVANCED_FACE(", at)) != std::string::npos; at++)
            all += "#" + std::to_string(n++) + "=(REPRESENTATION_ITEM('')STYLED_ITEM((#900007)," + text.substr(text.rfind('#', at), at - text.rfind('#', at)) + ")OVER_RIDING_STYLED_ITEM(" + solid + "));\n";
        const std::string every = seen(with(text, all));
        // an assembly with the part in it twice, 100 mm apart, and only the second one yellow
        std::string pair = yellow + "#900020=PRODUCT_DEFINITION('both','',#6,#7);\n#900021=PRODUCT_DEFINITION_SHAPE('','',#900020);\n#900022=CARTESIAN_POINT('',(100.,0.,0.));\n#900023=AXIS2_PLACEMENT_3D('',#900022,$,$);\n"
                                    "#900024=SHAPE_REPRESENTATION('',(" + axes + ",#900023),#14);\n#900025=SHAPE_DEFINITION_REPRESENTATION(#900021,#900024);\n";
        for (int k = 0; k < 2; k++) {
            auto id = [&](int i) { return "#" + std::to_string(900030 + 10 * k + i); };
            pair += id(0) + "=ITEM_DEFINED_TRANSFORMATION('',''," + axes + "," + (k ? "#900023" : axes) + ");\n" + id(1) + "=(REPRESENTATION_RELATIONSHIP('',''," + shape + ",#900024)REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(" + id(0) +
                    ")SHAPE_REPRESENTATION_RELATIONSHIP());\n" + id(2) + "=NEXT_ASSEMBLY_USAGE_OCCURRENCE('" + std::to_string(k) + "','','',#900020,#8,$);\n" + id(3) + "=PRODUCT_DEFINITION_SHAPE('',''," + id(2) + ");\n" + id(4) +
                    "=CONTEXT_DEPENDENT_SHAPE_REPRESENTATION(" + id(1) + "," + id(3) + ");\n";
        }
        pair += "#900050=SHAPE_REPRESENTATION('',(#900023),#14);\n#900051=SHAPE_DEFINITION_REPRESENTATION(#900043,#900050);\n#900052=PRESENTATION_STYLE_BY_CONTEXT((#900006),#900050);\n"
                "#900053=OVER_RIDING_STYLED_ITEM('',(#900052)," + solid + "," + number("STYLED_ITEM", 0) + ");\n";
        const std::string two = seen(with(text, pair));
        report(one == "20,160,60" && every == "255,255,0" && two == "20,160,60 255,255,0", "step-colours", "one face yellow: " + one + ", all faces: " + every + ", one of two copies: " + two);
    }
    return failures;
}

// Split demo 1 at 10 mm up: body 1 keeps the top, body 2 gets the bottom, nothing is lost.
// Then scale body 2 by 2: its volume grows 8 times and it stays on the ground.
int checkSplitScale() {
    Document doc = makeDemo(1);
    double whole = measure(doc).volume;
    Feature s;
    s.id = doc.nextId++; s.type = FeatureType::Split; s.name = "Split1";
    s.body = 1; s.moveAxis = 1; s.distance = 10; s.sourceId = 2; s.combineOp = 0;
    doc.features.push_back(s);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    double vol[3] = {0, 0, 0};
    for (size_t b = 0; b < r.bodyIds.size(); b++) {
        int id = std::clamp(r.bodyIds[b], 0, 2);
        for (size_t t = r.bodyTris[b].first; t < r.bodyTris[b].second; t++) {
            const Triangle3& tr = r.tris[t];
            for (Vector3 v : {tr.a, tr.b, tr.c}) { lo[id] = std::min(lo[id], v.y); hi[id] = std::max(hi[id], v.y); }
            vol[id] += (tr.a.x * (tr.b.y * tr.c.z - tr.b.z * tr.c.y) - tr.a.y * (tr.b.x * tr.c.z - tr.b.z * tr.c.x) + tr.a.z * (tr.b.x * tr.c.y - tr.b.y * tr.c.x)) / 6.0;
        }
    }
    bool ok1 = r.bodyIds.size() == 2 && std::fabs(lo[1] - 10) < 1e-3f && std::fabs(hi[2] - 10) < 1e-3f && std::fabs(vol[1] + vol[2] - whole) < 0.5;
    std::printf("%s %-24s top from %.2f, bottom to %.2f, %.1f + %.1f = %.1f mm3 (want 10, 10, %.1f)\n", ok1 ? "ok  " : "FAIL",
                "split", lo[1], hi[2], vol[1], vol[2], vol[1] + vol[2], whole);
    Feature k;
    k.id = doc.nextId++; k.type = FeatureType::Scale; k.name = "Scale1"; k.body = 2; k.scale = 2;
    doc.features.push_back(k);
    double after = measure(doc).volume;
    bool ok2 = std::fabs(after - (vol[1] + 8 * vol[2])) < 1;
    std::printf("%s %-24s %.1f mm3 (want %.1f)\n", ok2 ? "ok  " : "FAIL", "scale", after, vol[1] + 8 * vol[2]);
    return (ok1 ? 0 : 1) + (ok2 ? 0 : 1);
}

// Overhang: the spool of demo 6 has one face that needs support at 45 degrees, the underside of
// its top flange (a ring 30 mm across with a 16 mm hole); its bottom flange stands on the plate.
int checkOverhang() {
    Document doc = makeDemo(6);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    double got = overhangArea(r, 45), want = PI * (15 * 15 - 8 * 8);
    bool ok = std::fabs(got - want) < want * 0.01;  // the circles are polygons
    std::printf("%s %-24s %.1f mm2 (want about %.1f)\n", ok ? "ok  " : "FAIL", "overhang", got, want);
    return ok ? 0 : 1;
}

// Fillet on a curved edge: round the top rim of a cylinder (30 across, 20 high) with radius 3, using
// every piece of the rim the way a click picks it. The volume taken off must match the formula
// (Pappus), the part must stay watertight, and the top must still be flat at 20 mm.
int checkCurvedFillet() {
    Document doc;
    Feature s;
    s.id = doc.nextId++; s.type = FeatureType::Sketch; s.name = "Sketch1"; s.plane = topPlane(); s.planeName = "Top";
    s.shapes.push_back(makeCircle(s.nextShapeId++, {0, 0}, 30));
    doc.features.push_back(s);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s.id; e.shapeId = 1; e.distance = 20;
    doc.features.push_back(e);
    BuildResult before = buildModel(doc);
    double v0 = measure(doc).volume;
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::EdgeFillet; f.name = "Fillet1"; f.edgeSize = 3;
    for (size_t k = 0; k < before.edges.size(); k++) {
        auto [a, b] = before.edges[k];
        if (std::fabs(a.y - 20) < 1e-3f && std::fabs(b.y - 20) < 1e-3f)
            f.edges.push_back({a, b, before.edgeNormals[k].first, before.edgeNormals[k].second, !before.edgeConvex[k]});
    }
    doc.features.push_back(f);
    Stats st = measure(doc);
    double r = 3, R = 15, area = r * r * (1 - PI / 4), xbar = r * (5.0 / 6 - PI / 4) / (1 - PI / 4);
    double want = 2 * PI * (R - xbar) * area, got = v0 - st.volume;
    BuildResult after = buildModel(doc);
    float top = -1e9f;
    for (const Triangle3& t : after.tris) top = std::max({top, t.a.y, t.b.y, t.c.y});
    bool ok = st.errors.empty() && st.openEdges == 0 && f.edges.size() > 20 && std::fabs(got - want) < want * 0.03 && std::fabs(top - 20) < 1e-3f;
    std::printf("%s %-24s %zu pieces, took off %.1f mm3 (want about %.1f), top at %.2f%s\n", ok ? "ok  " : "FAIL", "curved-fillet",
                f.edges.size(), got, want, top, st.errors.empty() ? "" : (" - " + st.errors[0]).c_str());
    if (!ok) return 1;
    // And an inside (concave) curved edge: where the round boss of demo 1 meets its plate, r = 2.
    Document d1 = makeDemo(1);
    updateAttachedPlanes(d1);
    BuildResult b1 = buildModel(d1);
    double w0 = measure(d1).volume;
    Feature g;
    g.id = d1.nextId++; g.type = FeatureType::EdgeFillet; g.name = "Fillet1"; g.edgeSize = 2;
    for (size_t k = 0; k < b1.edges.size(); k++) {
        auto [a, b] = b1.edges[k];
        float ra = std::sqrt(a.x * a.x + a.z * a.z), rb = std::sqrt(b.x * b.x + b.z * b.z);
        if (std::fabs(a.y - 6) < 1e-3f && std::fabs(b.y - 6) < 1e-3f && ra > 14.5f && ra < 15.5f && rb > 14.5f && rb < 15.5f)
            g.edges.push_back({a, b, b1.edgeNormals[k].first, b1.edgeNormals[k].second, !b1.edgeConvex[k]});
    }
    d1.features.push_back(g);
    Stats s1 = measure(d1);
    double r2 = 2, a2 = r2 * r2 * (1 - PI / 4), x2 = r2 * (5.0 / 6 - PI / 4) / (1 - PI / 4);
    double want2 = 2 * PI * (15 + x2) * a2, got2 = s1.volume - w0;
    bool ok2 = s1.errors.empty() && s1.openEdges == 0 && g.edges.size() > 20 && std::fabs(got2 - want2) < want2 * 0.03;
    std::printf("%s %-24s %zu pieces, added %.1f mm3 (want about %.1f)%s\n", ok2 ? "ok  " : "FAIL", "curved-fillet-inside",
                g.edges.size(), got2, want2, s1.errors.empty() ? "" : (" - " + s1.errors[0]).c_str());
    if (!ok2) return 1;
    // A tangent chain of straight and curved pieces: the whole top outline of demo 10's rounded plate.
    Document d3 = makeDemo(10);
    updateAttachedPlanes(d3);
    BuildResult b3 = buildModel(d3);
    double v3 = measure(d3).volume;
    Feature h;
    h.id = d3.nextId++; h.type = FeatureType::EdgeFillet; h.name = "Fillet3"; h.edgeSize = 1.5f;
    for (size_t k = 0; k < b3.edges.size(); k++) {
        auto [a, b] = b3.edges[k];
        if (std::fabs(a.y - 5) < 1e-3f && std::fabs(b.y - 5) < 1e-3f && std::sqrt(a.x * a.x + a.z * a.z) > 20)
            h.edges.push_back({a, b, b3.edgeNormals[k].first, b3.edgeNormals[k].second, !b3.edgeConvex[k]});
    }
    d3.features.push_back(h);
    Stats s3 = measure(d3);
    // perimeter of a 60 x 60 square with 6 mm round corners, times the fillet's cross-section
    double per = 4 * (60 - 12) + 2 * PI * (6 - 1.5 * (5.0 / 6 - PI / 4) / (1 - PI / 4)), want3 = per * 1.5 * 1.5 * (1 - PI / 4), got3 = v3 - s3.volume;
    bool ok3 = s3.errors.empty() && s3.openEdges == 0 && std::fabs(got3 - want3) < want3 * 0.03;
    std::printf("%s %-24s %zu pieces, took off %.1f mm3 (want about %.1f)%s\n", ok3 ? "ok  " : "FAIL", "tangent-chain-fillet",
                h.edges.size(), got3, want3, s3.errors.empty() ? "" : (" - " + s3.errors[0]).c_str());
    return ok3 ? 0 : 1;
}

// Lay flat: put demo 6 (60 x 60 plate, spool to 34 mm up) on its +X side. Then it is 34 wide in X,
// 60 high, stands on the bed, and keeps its volume.
int checkLayFlat() {
    Document doc = makeDemo(6);
    double v0 = measure(doc).volume;
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::LayFlat; f.name = "LayFlat1"; f.angle = 0;
    f.edges = {{{30, 5, 0}, {}, {1, 0, 0}, {}, false}};
    doc.features.push_back(f);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    Vector3 size = Vector3Subtract(r.boundsMax, r.boundsMin);
    double v1 = measure(doc).volume;
    bool ok = std::fabs(size.x - 34) < 0.01f && std::fabs(size.y - 60) < 0.01f && std::fabs(r.boundsMin.y) < 1e-3f && std::fabs(v1 - v0) < 0.01;
    std::printf("%s %-24s %.1f x %.1f x %.1f, bottom at %.2f (want 34 x 60 x 60, 0)\n", ok ? "ok  " : "FAIL", "lay-flat", size.x, size.y, size.z, r.boundsMin.y);
    return ok ? 0 : 1;
}

// Press pull: pull the -X side of demo 6's plate out 10 mm, then push it in 5 mm. The part grows 10 mm
// in X, and pulling 10 adds twice what pushing 5 takes away.
int checkPressPull() {
    Document base = makeDemo(6);
    double v0 = measure(base).volume;
    BuildResult r0 = buildModel(base);
    auto run = [&](float d, BuildResult* out) {
        Document doc = base;
        Feature f;
        f.id = doc.nextId++; f.type = FeatureType::PressPull; f.name = "PressPull1"; f.distance = d;
        f.edges = {{{r0.boundsMin.x, r0.boundsMin.y + 1, 0}, {}, {-1, 0, 0}, {}, false}};
        doc.features.push_back(f);
        if (out) *out = buildModel(doc);
        return measure(doc);
    };
    BuildResult r1;
    Stats pull = run(10, &r1), push = run(-5, nullptr);
    double added = pull.volume - v0, taken = v0 - push.volume;
    bool ok = added > 1 && std::fabs(added - 2 * taken) < added * 0.01 && std::fabs((r0.boundsMin.x - r1.boundsMin.x) - 10) < 0.01f &&
              pull.errors.empty() && push.errors.empty() && pull.openEdges == 0 && push.openEdges == 0;
    std::printf("%s %-24s added %.1f mm3, took off %.1f mm3, grew %.2f mm (want 2:1, 10)\n", ok ? "ok  " : "FAIL", "press-pull", added, taken,
                r0.boundsMin.x - r1.boundsMin.x);
    return ok ? 0 : 1;
}

// Sketch regions and trim.
int checkRegionsAndTrim() {
    int fails = 0;
    auto line = [](int id, Vector2 a, Vector2 b) { Shape s; s.id = id; s.pts = {a, b}; return s; };
    auto report = [&](bool ok, const char* name, const std::string& what) {
        std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name, what.c_str());
        if (!ok) fails++;
    };
    char buf[200];
    {   // four separate lines make a 20 x 10 box; extrude it 5 mm
        Document doc;
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane(); sk.planeName = "Top";
        sk.shapes = {line(1, {0, 0}, {20, 0}), line(2, {20, 0}, {20, 10}), line(3, {20, 10}, {0, 10}), line(4, {-3, 10}, {0, -3})};
        sk.shapes[3].pts = {{0, 13}, {0, -3}};  // sticks out past both corners
        sk.nextShapeId = 5;
        const auto& regs = sketchRegions(sk);
        float area = regs.size() == 1 ? std::fabs(signedArea(regs[0].shape.pts)) : 0;
        int rid = regs.size() == 1 ? regs[0].shape.id : -1;
        doc.features.push_back(sk);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = sk.id; e.shapeId = rid; e.distance = 5;
        doc.features.push_back(e);
        Stats st = measure(doc);
        std::snprintf(buf, sizeof buf, "%zu region(s), area %.1f, extruded %.1f mm3 (want 1, 200, 1000)", regs.size(), area, st.volume);
        report(regs.size() == 1 && std::fabs(area - 200) < 0.01f && std::fabs(st.volume - 1000) < 0.1 && st.errors.empty() && st.openEdges == 0, "region-from-lines", buf);
    }
    {   // a line across a closed rectangle splits it in two
        Feature sk;
        sk.id = 7; sk.type = FeatureType::Sketch; sk.plane = topPlane();
        sk.shapes = {makeRect(1, {0, 0}, 20, 20), line(2, {10, -5}, {10, 25})};
        const auto& regs = sketchRegions(sk);
        float a0 = regs.size() == 2 ? std::fabs(signedArea(regs[0].shape.pts)) : 0, a1 = regs.size() == 2 ? std::fabs(signedArea(regs[1].shape.pts)) : 0;
        Polygon2 outer; std::vector<Polygon2> holes;
        bool rectOk = regionFor(sk, 1, outer, holes) && holes.empty();
        std::snprintf(buf, sizeof buf, "%zu region(s), %.1f + %.1f, rectangle has %zu hole(s) (want 2, 200 + 200, 0)", regs.size(), a0, a1, holes.size());
        report(regs.size() == 2 && std::fabs(a0 - 200) < 0.01f && std::fabs(a1 - 200) < 0.01f && rectOk, "region-split-rect", buf);
    }
    {   // closed shapes that overlap, or share a side: every area between the lines can be picked
        auto areas = [](std::vector<Shape> shapes) {
            Feature sk;
            sk.id = 60; sk.type = FeatureType::Sketch; sk.plane = topPlane();
            sk.shapes = std::move(shapes);
            std::vector<float> out;
            for (const SketchRegion& r : sketchRegions(sk)) out.push_back(std::fabs(signedArea(r.shape.pts)));
            std::sort(out.begin(), out.end());
            return out;
        };
        // two circles of 20 mm, 10 mm apart: the lens in the middle is 2 r^2 acos(1/2) - 5 sqrt(300) = 122.8
        const std::vector<float> two = areas({makeCircle(1, {0, 0}, 20), makeCircle(2, {10, 0}, 20)});
        const bool lens = two.size() == 3 && std::fabs(two[0] - 122.8f) < 1 && std::fabs(two[1] - 191.3f) < 1 && std::fabs(two[2] - 191.3f) < 1;
        // the opening of a clamp: a rectangle against the right side of a bigger one leaves a C
        const std::vector<float> c = areas({makeRect(1, {0, 0}, 60, 70), makeRect(2, {12, 12}, 48, 46)});
        bool clamp = false;
        for (float a : c) clamp = clamp || std::fabs(a - (60 * 70 - 48 * 46)) < 0.5f;
        std::snprintf(buf, sizeof buf, "%zu areas in two circles (want 3), C shape %s", two.size(), clamp ? "found" : "MISSING");
        report(lens && clamp, "region-overlap", buf);
    }
    {   // a wall along a line takes the lines it is joined to along, and no others
        Feature sk;
        sk.id = 61; sk.type = FeatureType::Sketch; sk.plane = topPlane();
        sk.shapes = {line(1, {0, 0}, {20, 0}), line(2, {20, 0}, {20, 10}), line(3, {20, 0}, {35, 0}), line(4, {50, 0}, {60, 0})};
        std::vector<int> got = linesJoined(sk, 2);
        const bool first = !got.empty() && got[0] == 2;
        std::sort(got.begin(), got.end());
        report(first && got == std::vector<int>({1, 2, 3}), "lines-joined", std::to_string(got.size()) + " lines (want 3)");
    }
    {   // trim the top half off a circle crossed by a line: a half circle region is left
        Feature sk;
        sk.id = 8; sk.type = FeatureType::Sketch; sk.plane = topPlane();
        sk.shapes = {makeCircle(1, {0, 0}, 20), line(2, {-15, 0}, {15, 0})};
        sk.nextShapeId = 3;
        TrimResult t = trimAt(sk, 1, {0, 10});
        bool ok = t.ok && t.keep.size() == 1 && t.keep[0].pts.size() >= 2;
        if (ok) {
            sk.shapes[0] = t.keep[0];
            Vector2 a = t.keep[0].pts.front(), b = t.keep[0].pts.back();
            ok = std::fabs(std::fabs(a.x) - 10) < 0.05f && std::fabs(a.y) < 0.05f && std::fabs(std::fabs(b.x) - 10) < 0.05f && std::fabs(b.y) < 0.05f;
        }
        const auto& regs = sketchRegions(sk);
        float area = regs.size() == 1 ? std::fabs(signedArea(regs[0].shape.pts)) : 0;
        std::snprintf(buf, sizeof buf, "kept %zu piece(s), half circle region %.1f (want 1, 157.1)", t.keep.size(), area);
        report(ok && regs.size() == 1 && std::fabs(area - 157.08f) < 0.5f, "trim-circle", buf);
        // and trim the line ends that stick out
        TrimResult t2 = trimAt(sk, 2, {-13, 0});
        float len = 0;
        for (const Shape& s : t2.keep) len += Vector2Distance(s.pts.front(), s.pts.back());
        std::snprintf(buf, sizeof buf, "kept %zu piece(s), %.2f mm of line (want 1, 25)", t2.keep.size(), len);
        report(t2.ok && t2.keep.size() == 1 && std::fabs(len - 25) < 0.01f, "trim-line-end", buf);
    }
    {   // trim one side off a rectangle with nothing crossing it: three sides stay
        Feature sk;
        sk.id = 9; sk.type = FeatureType::Sketch; sk.plane = topPlane();
        sk.shapes = {makeRect(1, {0, 0}, 20, 10)};
        TrimResult t = trimAt(sk, 1, {10, 0});
        float len = 0;
        if (t.keep.size() == 1)
            for (size_t i = 0; i + 1 < t.keep[0].pts.size(); i++) len += Vector2Distance(t.keep[0].pts[i], t.keep[0].pts[i + 1]);
        std::snprintf(buf, sizeof buf, "kept %zu piece(s), %.1f mm long (want 1, 40)", t.keep.size(), len);
        report(t.ok && t.keep.size() == 1 && !t.keep[0].closed && std::fabs(len - 40) < 0.01f, "trim-rect-side", buf);
    }
    return fails;
}

// Coil: square 2 mm wire around a 20 mm circle, 5 turns at 5 mm pitch. By Pappus its volume is
// wire area x circle length x turns = 4 x 62.83 x 5, and it stands 5 x 5 + 2 = 27 mm tall.
int checkCoil() {
    Document doc;
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane(); sk.planeName = "Top";
    sk.shapes = {makeCircle(1, {0, 0}, 20)};
    sk.nextShapeId = 2;
    doc.features.push_back(sk);
    Feature c;
    c.id = doc.nextId++; c.type = FeatureType::Coil; c.name = "Coil1"; c.sketchId = sk.id; c.shapeId = 1;
    c.coilTurns = 5; c.pitch = 5; c.coilWire = 2; c.coilSquare = true;
    doc.features.push_back(c);
    Stats st = measure(doc);
    BuildResult r = buildModel(doc);
    float h = r.boundsMax.y - r.boundsMin.y;
    double want = 4 * 2 * PI * 10 * 5 * std::sin(PI / 72) / (PI / 72);
    bool ok = st.errors.empty() && st.openEdges == 0 && std::fabs(st.volume - want) < want * 0.002 && std::fabs(h - 27) < 0.01f;
    std::printf("%s %-24s %.1f mm3, %.2f mm tall (want %.1f, 27)%s\n", ok ? "ok  " : "FAIL", "coil", st.volume, h, want,
                st.errors.empty() ? "" : (" - " + st.errors[0]).c_str());
    return ok ? 0 : 1;
}

// DXF: demo 11's trimmed sketch out and back in (the loose pieces join into one closed outline with
// its arc), and a small hand-written inch drawing made of separate lines.
int checkDxf() {
    int fails = 0;
    Document d = makeDemo(11);
    const Feature& sk = d.features[0];
    float want = 0;
    for (const SketchRegion& r : sketchRegions(sk)) want = std::max(want, std::fabs(signedArea(r.shape.pts)));
    std::vector<Shape> back;
    std::string err;
    bool ok = readDxf(writeDxf(sk), back, err);
    float got = 0;
    int circles = 0, closed = 0;
    for (const Shape& s : back) {
        if (s.type == ShapeType::Circle) circles++;
        else if (shapeClosed(s)) { closed++; got = std::fabs(signedArea(shapeOutline(s))); }
    }
    ok = ok && circles == 1 && closed == 1 && std::fabs(got - want) < want * 0.002f;
    std::printf("%s %-24s %zu shape(s) back, outline %.1f mm2 (want 2, %.1f)%s\n", ok ? "ok  " : "FAIL", "dxf-round-trip", back.size(), got, want, err.empty() ? "" : (" - " + err).c_str());
    fails += ok ? 0 : 1;
    const char* inch =
        "0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n1\n0\nENDSEC\n0\nSECTION\n2\nENTITIES\n"
        "0\nLINE\n8\n0\n10\n0\n20\n0\n11\n1\n21\n0\n"
        "0\nLINE\n8\n0\n10\n1\n20\n1\n11\n1\n21\n0\n"
        "0\nLINE\n8\n0\n10\n1\n20\n1\n11\n0\n21\n1\n"
        "0\nLINE\n8\n0\n10\n0\n20\n0\n11\n0\n21\n1\n"
        "0\nCIRCLE\n8\n0\n10\n0.5\n20\n0.5\n40\n0.25\n"
        "0\nENDSEC\n0\nEOF\n";
    back.clear();
    ok = readDxf(inch, back, err);
    float area = 0, dia = 0;
    for (const Shape& s : back) {
        if (s.type == ShapeType::Circle) dia = s.diameter;
        else if (shapeClosed(s)) area = std::fabs(signedArea(shapeOutline(s)));
    }
    ok = ok && back.size() == 2 && std::fabs(area - 645.16f) < 0.01f && std::fabs(dia - 12.7f) < 1e-3f;
    std::printf("%s %-24s %zu shape(s), square %.2f mm2, hole %.2f mm (want 2, 645.16, 12.70)\n", ok ? "ok  " : "FAIL", "dxf-inch-lines", back.size(), area, dia);
    fails += ok ? 0 : 1;
    return fails;
}

// Extend a line to a rectangle and to a circle; find where two lines cross (for snapping).
int checkExtend() {
    auto line = [](int id, Vector2 a, Vector2 b) { Shape s; s.id = id; s.pts = {a, b}; return s; };
    Feature sk;
    sk.id = 21; sk.type = FeatureType::Sketch; sk.plane = topPlane();
    sk.shapes = {line(1, {0, 5}, {5, 5}), makeRect(2, {10, 0}, 10, 10), line(3, {0, -10}, {4, -10}), makeCircle(4, {10, -10}, 4)};
    Shape out;
    Vector2 from, to, to2{};
    bool a = extendAt(sk, {5, 5}, 1, out, from, to);
    bool b = extendAt(sk, {4, -10}, 1, out, from, to2);
    Feature x;
    x.id = 22; x.type = FeatureType::Sketch;
    x.shapes = {line(1, {0, 0}, {10, 10}), line(2, {0, 10}, {10, 0})};
    const auto& cr = sketchCrossings(x);
    bool ok = a && b && Vector2Distance(to, {10, 5}) < 1e-3f && Vector2Distance(to2, {8, -10}) < 0.01f && cr.size() == 1 && Vector2Distance(cr[0], {5, 5}) < 1e-3f;
    std::printf("%s %-24s to (%.2f, %.2f) and (%.2f, %.2f), %zu crossing(s) (want (10, 5), (8, -10), 1)\n", ok ? "ok  " : "FAIL", "extend-and-snap",
                to.x, to.y, to2.x, to2.y, cr.size());
    return ok ? 0 : 1;
}

// Honeycomb: fill a 100 x 60 plate with 10 mm cells, extrude it 3 mm; the cells become holes.
int checkHoneycomb() {
    Document doc;
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane(); sk.planeName = "Top";
    sk.shapes = {makeRect(1, {0, 0}, 100, 60)};
    sk.nextShapeId = 2;
    std::string err;
    std::vector<Shape> cells = honeycomb(sk, 1, 10, 2, 3, err);
    for (Shape c : cells) { c.id = sk.nextShapeId++; sk.shapes.push_back(c); }
    doc.features.push_back(sk);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = sk.id; e.shapeId = 1; e.distance = 3;
    doc.features.push_back(e);
    Stats st = measure(doc);
    float R = 8 / std::sqrt(3.0f);
    double want = (6000 - cells.size() * 1.5 * std::sqrt(3.0) * R * R) * 3;
    bool inside = true;
    for (const Shape& c : cells)
        for (Vector2 p : shapeOutline(c))
            if (p.x < 3 - 1e-3f || p.x > 97 + 1e-3f || p.y < 3 - 1e-3f || p.y > 57 + 1e-3f) inside = false;
    bool ok = err.empty() && cells.size() > 30 && inside && std::fabs(st.volume - want) < 1 && st.openEdges == 0;
    std::printf("%s %-24s %zu cells, %.1f mm3 (want %.1f)%s\n", ok ? "ok  " : "FAIL", "honeycomb", cells.size(), st.volume, want, err.empty() ? "" : (" - " + err).c_str());
    return ok ? 0 : 1;
}

// Rib: demo 14's web fills the triangle (4,4) (4,24) (24,4) between its line and the bracket: 200 mm2 x 3 mm.
int checkRib() {
    Document with = makeDemo(14), without = with;
    without.features.pop_back();
    double added = measure(with).volume - measure(without).volume;
    bool ok = std::fabs(added - 600) < 0.5;
    std::printf("%s %-24s added %.1f mm3 (want 600)\n", ok ? "ok  " : "FAIL", "rib", added);
    return ok ? 0 : 1;
}

// Screw presets: an M3 counterbored hole through a 10 mm plate, and an M3 heat-set insert hole.
int checkHolePresets() {
    auto make = [](int kind) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        s1.shapes = {makeRect(1, {-10, -10}, 20, 20)};
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 10;
        doc.features.push_back(e);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2";
        s2.plane = planeFromFace({0, 10, 0}, {0, 1, 0}); s2.planeName = "Face"; s2.attachFeature = e.id;
        s2.shapes = {makeCircle(1, {0, 0}, 6)};
        doc.features.push_back(s2);
        Feature h;
        h.id = doc.nextId++; h.type = FeatureType::Hole; h.name = "Hole1"; h.sketchId = s2.id; h.shapeId = 1; h.cut = true;
        applyHolePreset(h, 2, kind);  // M3
        doc.features.push_back(h);
        return 4000 - measure(doc).volume;
    };
    double bore = make(1), insert = make(3);
    double wantBore = PI * 1.7 * 1.7 * 10 + PI * (3.1 * 3.1 - 1.7 * 1.7) * 3.3, wantInsert = PI * 2 * 2 * 6.2;
    bool ok = std::fabs(bore - wantBore) < wantBore * 0.01 && std::fabs(insert - wantInsert) < wantInsert * 0.01;
    std::printf("%s %-24s M3 c-bore took %.1f mm3, insert %.1f mm3 (want %.1f, %.1f)\n", ok ? "ok  " : "FAIL", "hole-presets", bore, insert, wantBore, wantInsert);
    return ok ? 0 : 1;
}

// Sketch fillet across two separate lines: (10,0)-(0,0) and (10,0)-(10,10) meet at (10,0); join and round r 2.
int checkJoinFillet() {
    Shape a, b, out;
    a.pts = {{0, 0}, {10, 0}};
    b.pts = {{10, 10}, {10, 0}};
    int corner = joinLines(a, 1, b, 1, out);
    std::string err = corner >= 0 ? filletCorner(out, corner, 2) : "no join";
    bool ok = err.empty() && out.pts.size() == 4 && Vector2Distance(out.pts[1], {8, 0}) < 1e-4f && Vector2Distance(out.pts[2], {10, 2}) < 1e-4f &&
              out.bulges.size() == 3 && std::fabs(std::fabs(out.bulges[1]) - std::tan(PI / 8)) < 1e-4f && Vector2Distance(out.pts[3], {10, 10}) < 1e-4f;
    std::printf("%s %-24s %zu points%s\n", ok ? "ok  " : "FAIL", "join-and-fillet", out.pts.size(), err.empty() ? "" : (" - " + err).c_str());
    Shape c;
    c.pts = {{0, 0}, {10, 0}, {10, 10}};
    std::string err2 = filletCorner(c, 1, 2, true);
    bool ok2 = err2.empty() && c.pts.size() == 4 && Vector2Distance(c.pts[1], {8, 0}) < 1e-4f && Vector2Distance(c.pts[2], {10, 2}) < 1e-4f &&
               std::fabs(c.bulges[1]) < 1e-6f;
    std::printf("%s %-24s %zu points%s\n", ok2 ? "ok  " : "FAIL", "sketch-chamfer", c.pts.size(), err2.empty() ? "" : (" - " + err2).c_str());
    return (ok ? 0 : 1) + (ok2 ? 0 : 1);
}

// Canvas pictures survive save and open (base64 inside the .pcad).
// Thin extrude: an L-shaped open line, 2 mm wall, 10 mm high
int checkThinExtrude() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    Shape l;
    l.id = 1; l.type = ShapeType::Polyline; l.pts = {{0, 0}, {20, 0}, {20, 20}}; l.bulges = {0, 0};
    s1.shapes = {l};
    doc.features.push_back(s1);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 10; e.thin = 2;
    doc.features.push_back(e);
    Document back;
    std::string err;
    bool saved = loadDocument(saveDocument(doc), back, err) && back.features[1].thin == 2;
    double v = measure(doc).volume;
    bool ok = saved && std::fabs(v - 797.85) < 3;
    std::printf("%s %-24s %.1f mm3 (want about 797.9)\n", ok ? "ok  " : "FAIL", "thin-extrude", v);
    return ok ? 0 : 1;
}

// Stress study against textbook answers, on a 100 x 10 x 10 PLA beam and a 20 mm round rod; then the
// saved setup, faces that move with the part, and the report.
int checkStress() {
    int fails = 0;
    auto report = [&](bool ok, const char* name, const std::string& text) {
        std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name, text.c_str());
        if (!ok) fails++;
    };
    auto about = [](float v, double want, double tol) { return std::fabs(v - want) <= std::fabs(want) * tol; };
    char buf[256];
    auto part = [](ShapeType type, float length) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        Shape r;
        r.id = 1; r.type = type; r.pos = {0, 0};
        if (type == ShapeType::Rect) { r.w = length; r.h = 10; }
        else r.diameter = 20;
        s1.shapes = {r};
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1;
        e.distance = type == ShapeType::Rect ? 10 : length;
        doc.features.push_back(e);
        return doc;
    };
    // the whole face whose outward direction is n
    auto faceTo = [](const BuildResult& b, Vector3 n) {
        for (size_t k = 0; k < b.tris.size(); k++)
            if (Vector3DotProduct(b.tris[k].normal, n) > 0.99f) return fea::smoothFace(b.tris, 0, b.tris.size(), (int)k);
        return std::vector<int>{};
    };
    using fea::LoadKind;

    // --- the beam: w = 10, h = 10, I = 833.3 mm4, W = 166.7 mm3, E = 3500 MPa ---
    BuildResult beam = buildModel(part(ShapeType::Rect, 100));
    fea::Setup s;
    s.tris = beam.tris;
    const std::vector<int> left = faceTo(beam, {-1, 0, 0}), right = faceTo(beam, {1, 0, 0}), top = faceTo(beam, {0, 1, 0});
    s.supports = {{left, false}};
    s.loads = {{LoadKind::Force, right, {0, -1, 0}, 10, "Force 1"}, {LoadKind::Pressure, top, {}, 0.01f, "Pressure 1"}, {LoadKind::Weight, {}, {0, -1, 0}, 1, "Weight"}};
    fea::Result r = fea::solve(s);
    auto alone = [&](std::vector<float> k) { fea::combine(r, k); };
    alone({10, 0, 0});  // F L3 / 3 E I and F L / W
    bool ok = r.ok && left.size() == 2 && right.size() == 2 && about(r.maxDisp, 1.143, 0.08) && about(r.maxStress, 6.0, 0.15) && r.maxAt.x < 5;
    std::snprintf(buf, sizeof buf, "tip %.3f mm (want 1.14), %.2f MPa (want 6), %d cubes, %d steps %s", r.maxDisp, r.maxStress, r.elements, r.iterations, r.error.c_str());
    report(ok, "stress-beam", buf);
    alone({0, 0.01f, 0});  // w L4 / 8 E I and w L2 / 2 W
    ok = r.ok && about(r.maxDisp, 0.4286, 0.08) && about(r.maxStress, 3.0, 0.15);
    std::snprintf(buf, sizeof buf, "tip %.3f mm (want 0.43), %.2f MPa (want 3)", r.maxDisp, r.maxStress);
    report(ok, "stress-pressure", buf);
    alone({0, 0, 1});
    ok = r.ok && about(r.maxDisp, 0.005214, 0.08) && about(r.maxStress, 0.03649, 0.15);
    std::snprintf(buf, sizeof buf, "tip %.5f mm (want 0.00521), %.4f MPa (want 0.0365)", r.maxDisp, r.maxStress);
    report(ok, "stress-own-weight", buf);
    alone({10, 0.01f, 0});
    ok = r.ok && about(r.maxStress, 9.0, 0.15) && !r.spots.empty() && r.spots[0].load == 0 && about(r.safety, 45 / r.maxStress, 0.001);
    std::snprintf(buf, sizeof buf, "%.2f MPa (want 9), safety factor %.2f, mostly from load %d", r.maxStress, r.safety, r.spots.empty() ? -1 : r.spots[0].load + 1);
    report(ok, "stress-two-loads", buf);

    // the wall pushes back, the most it can take, and the answer at a point: 50 mm out, on top, half the moment
    alone({10, 0, 0});
    ok = r.ok && r.reactions.size() == 1 && about(r.reactions[0].y, 10, 0.001) && std::fabs(r.reactions[0].x) < 0.01f && std::fabs(r.reactions[0].z) < 0.01f;
    std::snprintf(buf, sizeof buf, "the wall holds %.3f N up (want 10)", r.reactions.empty() ? 0.0f : r.reactions[0].y);
    report(ok, "stress-reaction", buf);
    const float most = fea::mostAmount(r, {10, 0, 0}, 0, 2), before = r.maxStress;
    alone({most, 0, 0});
    ok = about(most, 10 * 45 / before / 2, 0.01) && about(r.safety, 2, 0.01);
    std::snprintf(buf, sizeof buf, "%.1f N leaves safety factor %.3f (want 2)", most, r.safety);
    report(ok, "stress-most-load", buf);
    alone({10, 0, 0});
    const Vector3 half = {(beam.boundsMin.x + beam.boundsMax.x) / 2, beam.boundsMax.y, (beam.boundsMin.z + beam.boundsMax.z) / 2};
    fea::Sample sample = fea::sampleAt(r, half, {0, 1, 0});
    ok = sample.ok && about(sample.stress, 3.0, 0.12) && about(-sample.disp.y, 1.143 * 5 / 16, 0.08);  // x2 (3L - x) / 2 L3
    std::snprintf(buf, sizeof buf, "%.2f MPa (want 3), %.3f mm (want 0.357)", sample.stress, -sample.disp.y);
    report(ok, "stress-at-point", buf);
    // cut open in the middle: the cut face shows calm in its middle, 3 MPa at top and bottom
    SectionCut cut = sectionCut(beam, {}, half, {0, 0, 1}, {0, 1, 0}, {-1, 0, 0});
    fea::Skin inside = fea::paint(r, cut.tris);
    float calm = 1e9f, edge = 0;
    for (size_t k = 0; k < inside.at.size(); k++) {
        const Triangle3& t = inside.tris[k / 3];
        const Vector3 p = k % 3 == 0 ? t.a : k % 3 == 1 ? t.b : t.c;
        if (std::fabs(p.x - half.x) > 0.01f || std::fabs(t.normal.x) < 0.9f) continue;
        calm = std::min(calm, inside.stress[k]);
        edge = std::max(edge, inside.stress[k]);
    }
    ok = calm < 0.4f && about(edge, 3.0, 0.15);
    std::snprintf(buf, sizeof buf, "from %.2f in the middle to %.2f MPa at the edge (want 0 to 3)", calm, edge);
    report(ok, "stress-cut-open", buf);

    // --- a push on a point: a round place 4 mm wide at the free end, then in the middle of the span ---
    {
        std::vector<Triangle3> end = study::spotOn(beam.tris, right, study::faceMiddle(beam.tris, right), {1, 0, 0}, 4);
        float area = 0;
        for (const Triangle3& t : end) area += Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2;
        ok = about(area, PI * 4, 0.03);  // a 24-sided circle
        s.spots = end;
        const size_t atMiddle = end.size();
        std::vector<Triangle3> mid = study::spotOn(beam.tris, top, half, {0, 1, 0}, 4);
        s.spots.insert(s.spots.end(), mid.begin(), mid.end());
        std::vector<int> first, second;
        for (size_t k = 0; k < s.spots.size(); k++) (k < atMiddle ? first : second).push_back((int)(s.tris.size() + k));
        s.supports = {{left, false}};
        s.loads = {{LoadKind::Force, first, {0, -1, 0}, 10, "Force 1"}, {LoadKind::Force, second, {0, -1, 0}, 10, "Force 2"}};
        r = fea::solve(s);
        fea::combine(r, {10, 0});
        const float tip = r.maxDisp;
        fea::combine(r, {0, 10});
        ok = ok && r.ok && about(tip, 1.143, 0.08) && about(r.maxDisp, 1.143 * 5 / 16, 0.1) && about(r.reactions[0].y, 10, 0.001);
        std::snprintf(buf, sizeof buf, "area %.2f mm2 (want 12.6), tip %.3f mm (want 1.14), from the middle %.3f mm (want 0.357) %s", area, tip, r.maxDisp, r.error.c_str());
        report(ok, "stress-at-a-point", buf);
        // held at the same place only: a small hold still carries the lot
        s.supports = {{first, false}};
        s.loads = {{LoadKind::Force, left, {0, -1, 0}, 10, "Force 1"}};
        r = fea::solve(s);
        ok = r.ok && about(r.reactions[0].y, 10, 0.001) && r.maxStress > 6;
        std::snprintf(buf, sizeof buf, "%.1f N held at a point, %.1f MPa there %s", r.ok ? r.reactions[0].y : 0.0f, r.maxStress, r.error.c_str());
        report(ok, "stress-held-point", buf);
        s.spots.clear();
    }

    // --- layers: pulled along X with 10 MPa, the bond between layers stacked along X takes 0.7 x 45 ---
    s.material = fea::materials()[0];
    s.supports = {{left, true}, {faceTo(beam, {0, -1, 0}), true}, {faceTo(beam, {0, 0, -1}), true}};
    s.loads = {{LoadKind::Force, right, {1, 0, 0}, 1000, "Force 1"}};
    s.layers = {1, 0, 0};
    r = fea::solve(s);
    const float across = r.safety, asAsked = fea::safetyWithLayers(r, {0, 1, 0}, 45, 31.5f);
    ok = r.ok && about(across, 31.5 / 10, 0.2) && !r.spots.empty() && r.spots[0].byLayers && about(asAsked, r.yield / r.maxStress, 0.001) && asAsked > across * 1.3f;
    std::snprintf(buf, sizeof buf, "pulled apart: safety %.2f (want 3.15), layers the other way: %.2f (want 4.5)", across, asAsked);
    report(ok, "stress-layers", buf);
    const float pure[6] = {0, 0, 0, 10, 0, 0}, press[6] = {0, -10, 0, 0, 0, 0};
    ok = about(fea::layerPull(pure, {0, 1, 0}), 17.32, 0.001) && fea::layerPull(press, {0, 1, 0}) == 0 && fea::layerPull(pure, {0, 0, 1}) == 0;
    report(ok, "stress-layer-pull", ok ? "sliding counts, pressing together does not" : "wrong pull between layers");
    s.layers = {0, 0, 0};

    // --- infill: 2 mm walls round 20 %: a box beam, I = 833.3 - 108 (1 - 0.2^1.5) ---
    s.supports = {{left, false}};
    s.loads = {{LoadKind::Force, right, {0, -1, 0}, 10, "Force 1"}};
    s.infill = 0.2f;
    s.walls = 2;
    r = fea::solve(s);
    const double boxI = 833.33 - 108 * (1 - std::pow(0.2, 1.5)), boxMass = 12.4 * (1 - 0.8 * 96 * 36 / 10000.0);
    ok = r.ok && about(r.maxDisp, 1e7 / 3 / 3500 / boxI, 0.08) && about(r.mass, boxMass, 0.03);
    std::snprintf(buf, sizeof buf, "tip %.3f mm (want %.3f), %.2f g (want %.2f)", r.maxDisp, 1e7 / 3 / 3500 / boxI, r.mass, boxMass);
    report(ok, "stress-infill", buf);
    s.infill = 1;

    // --- sliding supports: a pull on a beam that may get thinner is the same stress everywhere ---
    s.supports = {{left, true}, {faceTo(beam, {0, -1, 0}), true}, {faceTo(beam, {0, 0, -1}), true}};
    s.loads = {{LoadKind::Force, right, {1, 0, 0}, 1000, "Force 1"}};
    r = fea::solve(s);
    ok = r.ok && about(r.maxStress, 10, 0.2) && about(r.maxDisp, 0.2857, 0.08);  // F / A and F L / E A
    std::snprintf(buf, sizeof buf, "%.2f MPa (want 10), %.3f mm (want 0.286) %s", r.maxStress, r.maxDisp, r.error.c_str());
    report(ok, "stress-slides", buf);
    s.supports = {{left, true}};
    r = fea::solve(s);
    ok = !r.ok && r.error.find("slide or turn") != std::string::npos;
    report(ok, "stress-loose", ok ? "refused: " + r.error : "a part that can slide away was not refused");
    s.supports = {{left, false}};
    s.loads = {{LoadKind::Force, left, {0, -1, 0}, 10, "Force 1"}};
    r = fea::solve(s);
    ok = !r.ok && r.error.find("Force 1") == 0;
    report(ok, "stress-held-load", ok ? "refused: " + r.error : "a load on a held face was not refused");

    // --- the rod: picking the whole wall, its axis, and a twist: G = E / 2(1 + nu), J = pi r4 / 2 ---
    BuildResult rod = buildModel(part(ShapeType::Circle, 60));
    int side = -1;
    size_t total = 0;
    for (size_t k = 0; k < rod.tris.size(); k++) if (std::fabs(rod.tris[k].normal.y) < 0.01f) { side = (int)k; total++; }
    std::vector<int> wall = side >= 0 ? fea::smoothFace(rod.tris, 0, rod.tris.size(), side) : std::vector<int>{};
    Vector3 at{}, dir{};
    float radius = 0;
    ok = !wall.empty() && wall.size() == total && fea::faceAxis(rod.tris, wall, at, dir, radius) && about(radius, 10, 0.01) && dir.y > 0.999f &&
         std::fabs(at.x) < 0.01f && std::fabs(at.z) < 0.01f;
    std::snprintf(buf, sizeof buf, "%zu of %zu side triangles, axis found, radius %.2f (want 10)", wall.size(), total, radius);
    report(ok, "stress-face-pick", buf);
    s = {};
    s.tris = rod.tris;
    s.supports = {{faceTo(rod, {0, -1, 0}), false}};
    s.loads = {{LoadKind::Twist, faceTo(rod, {0, 1, 0}), {}, 1000, "Twist 1"}};
    r = fea::solve(s);
    const double J = PI * 1e4 / 2, G = 3500 / (2 * 1.36);
    ok = r.ok && about(r.maxDisp, 1000 * 60 / (G * J) * 10, 0.2) && about(r.maxStress, std::sqrt(3.0) * 1000 * 10 / J, 0.12);
    std::snprintf(buf, sizeof buf, "edge moves %.4f mm (want %.4f), %.2f MPa (want %.2f) %s", r.maxDisp, 1000 * 60 / (G * J) * 10, r.maxStress, std::sqrt(3.0) * 1000 * 10 / J, r.error.c_str());
    report(ok, "stress-twist", buf);
    s.supports = {{wall, true}};  // in a bearing it can turn
    r = fea::solve(s);
    ok = !r.ok && r.error.find("slide or turn") != std::string::npos;
    report(ok, "stress-bearing-turns", ok ? "refused: " + r.error : "a rod turning in a bearing was not refused");

    // --- the saved setup ---
    Document doc = part(ShapeType::Rect, 100);
    ok = saveDocument(doc).find("\"stress\"") == std::string::npos;  // nothing set up: nothing in the file
    StressStudy& st = doc.stress;
    st.body = beam.bodyIds[0];
    st.holds = {{0, {{{0, 5, 5}, {-1, 0, 0}}}}, {1, {{{20, 0, 5}, {0, -1, 0}}}}};
    st.loads = {{0, {{{100, 5, 5}, {1, 0, 0}}}, 25, 2}, {1, {{{50, 10, 5}, {0, 1, 0}}}, 0.02f, 0}, {2, {{{100, 5, 5}, {1, 0, 0}}}, 1.5f, 1}};
    // points that lie on the beam, wherever the sketch put it
    for (auto* f : {&st.holds[0].faces[0], &st.holds[1].faces[0], &st.loads[0].faces[0], &st.loads[1].faces[0], &st.loads[2].faces[0]})
        for (const Triangle3& t : beam.tris)
            if (Vector3DotProduct(t.normal, f->n) > 0.99f) { f->p = Vector3Scale(Vector3Add(t.a, Vector3Add(t.b, t.c)), 1.0f / 3); break; }
    st.loads.push_back({0, st.loads[0].faces, 5, 8, {1, -2, 0}});
    st.loads[3].faces[0].spot = 5;
    st.probes = {st.loads[1].faces[0]};
    st.layers = 2;
    st.infill = 25;
    st.walls = 0.8f;
    st.weight = true;
    st.material = 3;
    st.detail = 0;
    st.kind = 3;
    st.bothWays = true;
    st.warm = {{true, st.loads[0].faces, 60}, {false, st.loads[1].faces, 2.5f}};
    st.air = 15;
    st.cooling = 25;
    st.keep = 35;
    Document back;
    std::string err;
    ok = ok && loadDocument(saveDocument(doc), back, err);
    const StressStudy& bs = back.stress;
    ok = ok && bs.body == st.body && bs.holds.size() == 2 && bs.loads.size() == 4 && bs.loads[3].dir == 8 && bs.loads[3].way.y == -2 && bs.loads[3].faces[0].spot == 5 && bs.loads[0].faces[0].spot == 0 && bs.probes.size() == 1 && bs.layers == 2 && bs.infill == 25 && bs.walls == 0.8f && bs.holds[1].kind == 1 && bs.loads[1].kind == 1 &&
         bs.loads[1].amount == 0.02f && bs.loads[2].dir == 1 && bs.weight && bs.material == 3 && bs.detail == 0 &&
         bs.kind == 3 && bs.bothWays && bs.warm.size() == 2 && bs.warm[0].fixed && bs.warm[0].amount == 60 && !bs.warm[1].fixed && bs.warm[1].amount == 2.5f && bs.warm[1].faces.size() == 1 && bs.air == 15 && bs.cooling == 25 && bs.keep == 35 &&
         Vector3Distance(bs.loads[0].faces[0].p, st.loads[0].faces[0].p) < 1e-4f && saveDocument(back) == saveDocument(doc);
    report(ok, "stress-saved", ok ? "2 held faces, 4 loads, a point, print settings, heat, kind of study, weight, material and detail come back" : "the setup changed on the way " + err);

    // --- the part grows: the faces are found where they are now ---
    BuildResult longer = buildModel(part(ShapeType::Rect, 140));
    study::Found found = study::findFaces(longer.tris, 0, longer.tris.size(), back.stress);
    ok = !found.lost && found.loads.size() == 4;
    if (ok) {
        std::vector<int> end = faceTo(longer, {1, 0, 0}), got = study::allTris(found.loads[0]);
        std::sort(end.begin(), end.end());
        ok = got == end && std::fabs(back.stress.loads[0].faces[0].p.x - longer.boundsMax.x) < 1e-3f;
    }
    StressStudy slanted = back.stress;
    slanted.loads[0].faces[0].n = Vector3Normalize({1, 1, 0});  // a face the part does not have
    study::Found gone = study::findFaces(longer.tris, 0, longer.tris.size(), slanted);
    ok = ok && gone.lost && gone.firstLost == "Force 1";
    report(ok, "stress-faces-follow", ok ? "end face followed from 100 to 140 mm, a missing face is reported" : "wrong faces after the part changed");

    // --- and the report ---
    back.stress.kind = 0;  // (saved as a heat study above; those reports are in CheckStudies.cpp)
    fea::Result res = fea::solve(study::makeSetup(back.stress, found, longer.tris, 0, longer.tris.size()));
    study::Report rep;
    rep.part = "Bj\xC3\xB8rn (1)";
    rep.date = "2026-01-01";
    std::string pdf;
    err = study::reportPdf(rep, back.stress, res, pdf);
    size_t xref = pdf.rfind("startxref\n");
    ok = err.empty() && res.ok && pdf.compare(0, 5, "%PDF-") == 0 && xref != std::string::npos &&
         pdf.compare((size_t)std::atol(pdf.c_str() + xref + 10), 4, "xref") == 0 && pdf.find("Force 1: 25 N, down, 1 face") != std::string::npos &&
         pdf.find("Bj\xF8rn \\(1\\)") != std::string::npos && pdf.find("The weakest spots") != std::string::npos &&
         pdf.find("Force 2: 5 N, along \\(1, 0, -2\\)") != std::string::npos && pdf.find("Page 2 of") != std::string::npos;
    std::snprintf(buf, sizeof buf, "%zu bytes, safety factor %.1f %s%s", pdf.size(), res.safety, err.c_str(), res.error.c_str());
    report(ok, "stress-report", buf);
    return fails;
}

// Ellipse 40 x 20, tilted 30 degrees, 10 mm tall; kept through save and open
int checkEllipse() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    Shape el;
    el.id = 1; el.type = ShapeType::Ellipse; el.pos = {5, 5}; el.w = 40; el.h = 20; el.rotation = 30;
    s1.shapes = {el};
    doc.features.push_back(s1);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 10;
    doc.features.push_back(e);
    Document back;
    std::string err;
    bool saved = loadDocument(saveDocument(doc), back, err) && back.features[0].shapes[0].type == ShapeType::Ellipse && back.features[0].shapes[0].h == 20;
    double v = measure(back).volume;
    bool ok = saved && std::fabs(v - 6283.2) < 10;
    std::printf("%s %-24s %.1f mm3 (want about 6283)\n", ok ? "ok  " : "FAIL", "ellipse", v);
    return ok ? 0 : 1;
}

// Ready-made solids: box, cylinder, sphere and torus with their default sizes
int checkPrimitives() {
    const double want[4] = {8000, 6283.2, 4188.8, 2*PI*PI*15*9};
    int fails = 0;
    for (int k = 4; k < 6; k++) {  // bolt and nut: build without errors, sensible size
        Document doc;
        addPrimitiveFeatures(doc, k, 1);
        Stats st = measure(doc);
        BuildResult b = buildModel(doc);
        float h = b.boundsMax.y - b.boundsMin.y;
        bool ok = st.errors.empty() && st.volume > 50 && std::fabs(h - (k == 4 ? 19.5f : 4.0f)) < 0.3f;
        std::printf("%s %-24s %s: %.1f mm3, %.1f mm tall%s\n", ok ? "ok  " : "FAIL", "fastener", k == 4 ? "bolt" : "nut", st.volume, h, st.errors.empty() ? "" : (" " + st.errors[0]).c_str());
        fails += ok ? 0 : 1;
    }
    for (int k = 0; k < 4; k++) {
        Document doc;
        addPrimitiveFeatures(doc, k, 1);
        double v = measure(doc).volume;
        bool ok = std::fabs(v - want[k]) < want[k] * 0.01;
        std::printf("%s %-24s kind %d: %.1f mm3 (want about %.1f)\n", ok ? "ok  " : "FAIL", "primitive", k, v, want[k]);
        fails += ok ? 0 : 1;
    }
    return fails;
}

// Pattern along a path: a 2 mm cube copied 4 times along a 30 mm line, then 6 times around a circle
int checkPathPattern() {
    auto make = [](bool circle) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        Shape r; r.id = 1; r.type = ShapeType::Rect; r.pos = {-1, -1}; r.w = 2; r.h = 2;
        s1.shapes = {r};
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 2;
        doc.features.push_back(e);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2"; s2.plane = topPlane(); s2.planeName = "Top";
        Shape l; l.id = 1;
        if (circle) { l.type = ShapeType::Circle; l.pos = {20, 0}; l.diameter = 40; }  // passes through the cube at 0,0
        else { l.type = ShapeType::Polyline; l.pts = {{0, 0}, {30, 0}}; l.bulges = {0}; }
        s2.shapes = {l};
        doc.features.push_back(s2);
        Feature p;
        p.id = doc.nextId++; p.type = FeatureType::Pattern; p.name = "Pattern1"; p.sourceId = e.id; p.alongPath = true;
        p.sketchId2 = s2.id; p.shapeId2 = 1; p.count = circle ? 6 : 4;
        doc.features.push_back(p);
        Document back;
        std::string err;
        loadDocument(saveDocument(doc), back, err);
        BuildResult b = buildModel(back);
        return std::pair<double, double>{measure(back).volume, b.boundsMax.x - b.boundsMin.x};
    };
    auto [v1, x1] = make(false);
    auto [v2, x2] = make(true);
    bool ok = std::fabs(v1 - 32) < 0.1 && std::fabs(x1 - 32) < 0.1 && std::fabs(v2 - 48) < 0.5 && std::fabs(x2 - 42) < 1.5;
    std::printf("%s %-24s line %.1f mm3, %.1f long; circle %.1f mm3, %.1f wide (want 32, 32; 48, about 41.5)\n", ok ? "ok  " : "FAIL", "pattern-along-path", v1, x1, v2, x2);
    return ok ? 0 : 1;
}

// Grid pattern: a 2 mm cube 4 across X and 3 rows along Z (sketch Y on the top plane) = 12 cubes
int checkGridPattern() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    Shape r; r.id = 1; r.type = ShapeType::Rect; r.pos = {0, 0}; r.w = 2; r.h = 2;
    s1.shapes = {r};
    doc.features.push_back(s1);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 2;
    doc.features.push_back(e);
    Feature p;
    p.id = doc.nextId++; p.type = FeatureType::Pattern; p.name = "Pattern1"; p.sourceId = e.id;
    p.count = 4; p.spacing = 5; p.direction = 0; p.count2 = 3; p.spacing2 = 6; p.direction2 = 1;
    doc.features.push_back(p);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    BuildResult b = buildModel(back);
    double v = measure(back).volume;
    Vector3 size = Vector3Subtract(b.boundsMax, b.boundsMin);
    bool ok = std::fabs(v - 96) < 0.1 && std::fabs(size.x - 17) < 0.1 && std::fabs(size.x * size.y * size.z - 17 * 14 * 2) < 1;
    std::printf("%s %-24s %.1f mm3, %.0f x %.0f x %.0f (want 96, 17 x 2 x 14 in some order)\n", ok ? "ok  " : "FAIL", "grid-pattern", v, size.x, size.y, size.z);
    return ok ? 0 : 1;
}

// Box with lid: two bodies; the lid's lip fits inside the box with play; resizing via parameters works
int checkEnclosure() {
    Document doc;
    addPrimitiveFeatures(doc, 6, 1);
    auto fits = [](Document& d, float& gapOut, size_t& nBodies) {
        BuildResult b = buildModel(d);
        std::vector<BodyStats> st = bodyStats(b);
        nBodies = st.size();
        return st;
    };
    float gap = 0;
    size_t n = 0;
    std::vector<BodyStats> st = fits(doc, gap, n);
    for (Param& p : doc.params) if (p.name == "box_w") p.expr = "80";
    applyParameters(doc);
    BuildResult b2 = buildModel(doc);
    float wide = b2.boundsMax.x - b2.boundsMin.x;
    // the box alone: a 60 x 40 x 30 shell with 2 mm walls and an open top
    double boxVol = 60.0 * 40 * 30 - 56.0 * 36 * 28;
    bool ok = n == 2 && std::fabs(st[0].volume - boxVol) < 0.05 * boxVol && wide > 165 && wide < 175 && doc.params.size() == 5;
    std::printf("%s %-24s %d bodies, box %.0f mm3 (about %.0f), %.0f wide at box_w 80\n", ok ? "ok  " : "FAIL", "box-with-lid", (int)n, n ? st[0].volume : 0.0, boxVol, wide);
    return ok ? 0 : 1;
}

// Twisted extrude: twisting keeps the volume (every slice is the same shape, turned), solid or hollow
int checkTwist() {
    auto vol = [](float twist, bool shell) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        Shape r; r.id = 1; r.type = ShapeType::Polygon; r.pos = {30, 10}; r.diameter = 40; r.sides = 5;
        s1.shapes = {r};
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 60;
        e.twist = twist; e.shell = shell; e.wall = 2;
        doc.features.push_back(e);
        Document back;
        std::string err;
        loadDocument(saveDocument(doc), back, err);
        return measure(back).volume;
    };
    double v0 = vol(0, false), v1 = vol(90, false), h0 = vol(0, true), h1 = vol(90, true), h2 = vol(-120, true);
    bool ok = std::fabs(v1 - v0) < 0.005 * v0 && std::fabs(h1 - h0) < 0.005 * h0 && std::fabs(h2 - h0) < 0.005 * h0 && h1 < v1 * 0.5;
    std::printf("%s %-24s solid %.0f / %.0f, hollow %.0f / %.0f / %.0f mm3\n", ok ? "ok  " : "FAIL", "twisted-extrude", v0, v1, h0, h1, h2);
    return ok ? 0 : 1;
}

// End size: a 20 mm square 30 high shrinking to 50% is a frustum (7000 mm3), to 0% a pyramid (4000 mm3)
int checkEndScale() {
    auto vol = [](float endScale, float twist) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        Shape r; r.id = 1; r.type = ShapeType::Rect; r.pos = {5, 5}; r.w = 20; r.h = 20;
        s1.shapes = {r};
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 30;
        e.endScale = endScale; e.twist = twist;
        doc.features.push_back(e);
        Document back;
        std::string err;
        loadDocument(saveDocument(doc), back, err);
        return measure(back).volume;
    };
    double a = vol(50, 0), b = vol(0, 0), c = vol(150, 45);
    bool ok = std::fabs(a - 7000) < 5 && std::fabs(b - 4000) < 5 && c > 15000 && c < 21000;
    std::printf("%s %-24s %.0f and %.0f mm3 (want 7000, 4000), twisted 150%%: %.0f\n", ok ? "ok  " : "FAIL", "extrude-end-size", a, b, c);
    return ok ? 0 : 1;
}

// Wrap: a 10 x 10 plate 1 mm thick bent round a 15 mm cylinder is 100 x 1 x 15.5 / 15 = 103.3 mm3 and
// its far corners come back towards the cylinder
int checkWrap() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = frontPlane(); s1.planeName = "Front";
    s1.plane.origin = {0, 0, 15}; s1.planeOffset = 15;
    Shape r; r.id = 1; r.type = ShapeType::Rect; r.pos = {-5, 10}; r.w = 10; r.h = 10;
    s1.shapes = {r};
    doc.features.push_back(s1);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 1;
    e.wrapRadius = 15;
    doc.features.push_back(e);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    BuildResult b = buildModel(back);
    double v = measure(back).volume;
    float halfW = (b.boundsMax.x - b.boundsMin.x) / 2, zLo = b.boundsMin.z;
    // outside corners at radius 16, angle 1/3 rad: x = 16 sin(1/3) = 5.24; inner corners at z = 15 cos(1/3) = 14.17
    bool ok = std::fabs(v - 103.3) < 1.0 && std::fabs(halfW - 5.24f) < 0.05f && std::fabs(zLo - 14.17f) < 0.05f;
    std::printf("%s %-24s %.1f mm3 (want 103.3), half width %.2f (5.24), lowest z %.2f (14.17)\n", ok ? "ok  " : "FAIL", "wrap-round-cylinder", v, halfW, zLo);
    return ok ? 0 : 1;
}

// Star: 5 points, 40 across, inner points at 50%: area 5 x 20 x 10 x sin 36 = 587.8 mm2
int checkStar() {
    Shape st; st.id = 1; st.type = ShapeType::Polygon; st.sides = 5; st.diameter = 40; st.starInner = 50;
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    s1.shapes = {st};
    doc.features.push_back(s1);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    Polygon2 o = shapeOutline(back.features[0].shapes[0]);
    float a = std::fabs(signedArea(o));
    bool ok = o.size() == 10 && std::fabs(a - 587.8f) < 0.5f;
    std::printf("%s %-24s %d points, %.1f mm2 (want 10, 587.8)\n", ok ? "ok  " : "FAIL", "star", (int)o.size(), a);
    return ok ? 0 : 1;
}

// Revolve around a drawn line: a 10 x 10 square 10..20 from the line gives pi (20^2 - 10^2) 10 = 9424.8 mm3
// whichever side or direction the line has; 5..15 from a flat line below it gives 6283.2 mm3
int checkRevolveLine() {
    auto vol = [](Vector2 a, Vector2 b) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = frontPlane(); s1.planeName = "Front";
        Shape r; r.id = 1; r.type = ShapeType::Rect; r.pos = {10, 0}; r.w = 10; r.h = 10;
        Shape l; l.id = 2; l.type = ShapeType::Polyline; l.pts = {a, b}; l.bulges = {0}; l.construction = true;
        s1.shapes = {r, l};
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Revolve; e.name = "Revolve1"; e.sketchId = s1.id; e.shapeId = 1;
        e.angle = 360; e.axis = 2; e.shapeId2 = 2;
        doc.features.push_back(e);
        Document back;
        std::string err;
        loadDocument(saveDocument(doc), back, err);
        return measure(back).volume;
    };
    double v1 = vol({0, 0}, {0, 10}), v2 = vol({30, 5}, {30, -3}), v3 = vol({0, -5}, {5, -5});
    bool ok = std::fabs(v1 - 9424.8) < 30 && std::fabs(v2 - 9424.8) < 30 && std::fabs(v3 - 6283.2) < 20;
    std::printf("%s %-24s %.0f, %.0f, %.0f mm3 (want 9425, 9425, 6283)\n", ok ? "ok  " : "FAIL", "revolve-around-line", v1, v2, v3);
    return ok ? 0 : 1;
}

// Sweep with end size and twist: a 10 x 10 square swept 40 up a straight line. End size 50% gives a
// frustum of 40/3 (100 + 25 + 50) = 2333.3 mm3; a 90 degree twist keeps 4000 mm3; a bent path still works.
int checkSweepTwist() {
    auto vol = [](float twist, float endScale, bool bent) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        Shape r; r.id = 1; r.type = ShapeType::Rect; r.pos = {-5, -5}; r.w = 10; r.h = 10;
        s1.shapes = {r};
        doc.features.push_back(s1);
        Feature s2;
        s2.id = doc.nextId++; s2.type = FeatureType::Sketch; s2.name = "Sketch2"; s2.plane = frontPlane(); s2.planeName = "Front";
        Shape l; l.id = 1; l.type = ShapeType::Polyline;
        if (bent) { l.pts = {{0, 0}, {0, 20}, {20, 40}}; l.bulges = {0, 0.4f}; }
        else { l.pts = {{0, 0}, {0, 40}}; l.bulges = {0}; }
        s2.shapes = {l};
        doc.features.push_back(s2);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Sweep; e.name = "Sweep1"; e.sketchId = s1.id; e.shapeId = 1;
        e.sketchId2 = s2.id; e.shapeId2 = 1; e.twist = twist; e.endScale = endScale;
        doc.features.push_back(e);
        Document back;
        std::string err;
        loadDocument(saveDocument(doc), back, err);
        return measure(back).volume;
    };
    double a = vol(0, 50, false), b = vol(90, 100, false), c = vol(180, 60, true);
    bool ok = std::fabs(a - 2333.3) < 10 && std::fabs(b - 4000) < 40 && c > 1000;
    std::printf("%s %-24s %.0f and %.0f mm3 (want 2333, 4000), bent: %.0f\n", ok ? "ok  " : "FAIL", "sweep-twist-end-size", a, b, c);
    return ok ? 0 : 1;
}

// Grip pattern on a round extrude: a 20 mm disc, 10 high. Diamonds 0.5 deep take away about a third of the
// 0.5 mm ring (pyramids keep 1/3 of their box); ribs take away half of it. A square refuses politely.
int checkKnurl() {
    auto build = [](bool round, float depth, bool straight, std::string& err) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        s1.shapes = {round ? makeCircle(1, {0, 0}, 20) : makeRect(1, {-10, -10}, 20, 20, 0)};
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1;
        e.distance = 10; e.knurl = depth; e.knurlStraight = straight;
        doc.features.push_back(e);
        Document back;
        loadDocument(saveDocument(doc), back, err);
        BuildResult b = buildModel(back);
        err.clear();
        for (const std::string& x : b.errors) if (!x.empty()) err = x;
        return measure(back).volume;
    };
    std::string e1, e2, e3, e4;
    double plain = build(true, 0, false, e1), dia = build(true, 0.5f, false, e2), rib = build(true, 0.5f, true, e3);
    build(false, 0.5f, false, e4);
    double ring = plain - PI * 9.5 * 9.5 * 10;
    double fd = (plain - dia) / ring, fr = (plain - rib) / ring;
    bool ok = e2.empty() && e3.empty() && fd > 0.55 && fd < 0.8 && fr > 0.4 && fr < 0.6 && !e4.empty();
    std::printf("%s %-24s diamonds take %.2f, ribs %.2f of the ring; square: %s\n", ok ? "ok  " : "FAIL", "grip-pattern", fd, fr, e4.c_str());
    return ok ? 0 : 1;
}

// Loft through three circles: equal ones (r 10 at heights 0, 10, 20) give a plain cylinder of 6283 mm3;
// a bigger middle one (r 20) bulges out to exactly 40 wide at the middle and comes back in.
int checkLoftMany() {
    auto run = [](float midD, double& width, std::string& err) {
        Document doc;
        int ids[3];
        for (int k = 0; k < 3; k++) {
            Feature s;
            s.id = doc.nextId++; s.type = FeatureType::Sketch; s.name = "Sketch" + std::to_string(k + 1);
            s.plane = topPlane(); s.plane.origin = {0, 10.0f * k, 0}; s.planeOffset = 10.0f * k; s.planeName = "Top";
            s.shapes = {makeCircle(1, {0, 0}, k == 1 ? midD : 20)};
            doc.features.push_back(s);
            ids[k] = s.id;
        }
        Feature l;
        l.id = doc.nextId++; l.type = FeatureType::Loft; l.name = "Loft1";
        l.sketchId = ids[0]; l.shapeId = 1; l.sketchId2 = ids[1]; l.shapeId2 = 1; l.loftMore = {{ids[2], 1}};
        doc.features.push_back(l);
        Document back;
        loadDocument(saveDocument(doc), back, err);
        BuildResult b = buildModel(back);
        err.clear();
        for (const std::string& x : b.errors) if (!x.empty()) err = x;
        float lo = 1e9f, hi = -1e9f;
        for (const Triangle3& t : b.tris)
            for (Vector3 v : {t.a, t.b, t.c}) { lo = std::min(lo, v.x); hi = std::max(hi, v.x); }
        width = hi - lo;
        return measure(back).volume;
    };
    std::string e1, e2;
    double w1, w2;
    double v1 = run(20, w1, e1), v2 = run(40, w2, e2);
    bool ok = e1.empty() && e2.empty() && std::fabs(v1 - 6283) < 40 && std::fabs(w2 - 40) < 0.1 && v2 > 1.5 * v1;
    std::printf("%s %-24s %.0f mm3 (want 6283), bulge %.1f wide (want 40), %.0f mm3 %s\n", ok ? "ok  " : "FAIL", "loft-three-shapes", v1, w2, v2, (e1 + e2).c_str());
    return ok ? 0 : 1;
}

// Pipe along a path, no shape sketch: 10 wide along a straight 40 line is pi 25 40 = 3141.6 mm3, with a
// 2 mm wall pi (25 - 9) 40 = 2010.6; round a closed 100 x 60 rounded rectangle it is a closed ring.
int checkPipe() {
    auto run = [](bool loop, float wall, std::string& err) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Path"; s1.plane = frontPlane(); s1.planeName = "Front";
        if (loop) s1.shapes = {makeRect(1, {-50, -30}, 100, 60, 15)};
        else { Shape l; l.id = 1; l.type = ShapeType::Polyline; l.pts = {{0, 0}, {40, 0}}; l.bulges = {0}; s1.shapes = {l}; }
        doc.features.push_back(s1);
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Sweep; e.name = "Pipe1"; e.sketchId = e.sketchId2 = s1.id; e.shapeId = e.shapeId2 = 1;
        e.pipeD = 10; e.pipeWall = wall;
        doc.features.push_back(e);
        Document back;
        loadDocument(saveDocument(doc), back, err);
        Stats st = measure(back);
        err = st.errors.empty() ? "" : st.errors[0];
        if (st.openEdges) err += " open edges";
        return st.volume;
    };
    std::string e1, e2, e3;
    double a = run(false, 0, e1), b = run(false, 2, e2), c = run(true, 2, e3);
    bool ok = e1.empty() && e2.empty() && e3.empty() && std::fabs(a - 3141.6) < 30 && std::fabs(b - 2010.6) < 25 && c > 10000;
    std::printf("%s %-24s %.0f and %.0f mm3 (want 3142, 2011), ring %.0f %s\n", ok ? "ok  " : "FAIL", "pipe-along-path", a, b, c, (e1 + e2 + e3).c_str());
    return ok ? 0 : 1;
}

// Snap-fit hook: beam 1.6 x 13.8 plus a 1 x 1.8 catch triangle, on a 7.6 x 3 base, 6 wide = 274.7 mm3;
// snap_l 20 makes the beam 8 longer: + 1.6 * 8 * 6 = 351.5 mm3.
int checkSnapHook() {
    Document doc;
    addPrimitiveFeatures(doc, 9, 1, -1);
    Stats a = measure(doc);
    for (Param& p : doc.params) if (p.name == "snap_l") p.expr = "20";
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    Stats b = measure(back);
    bool ok = a.errors.empty() && b.errors.empty() && a.bodies == 1 && std::fabs(a.volume - 274.7) < 1 && std::fabs(b.volume - 351.5) < 1;
    std::printf("%s %-24s %.1f mm3, longer %.1f mm3 (want 274.7, 351.5)\n", ok ? "ok  " : "FAIL", "snap-fit-hook", a.volume, b.volume);
    return ok ? 0 : 1;
}

// Print layout: the box with lid (lid sits above the box in the design) comes out as two bodies on the
// ground, side by side, not overlapping, with the same volume.
int checkPrintLayout() {
    Document doc = makeDemo(18);
    applyParameters(doc);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    std::vector<Triangle3> t = layoutForPrint(r);
    float lowest = 1e9f;
    double vol = 0, want = 0;
    for (const Triangle3& x : t) {
        for (Vector3 v : {x.a, x.b, x.c}) lowest = std::min(lowest, v.y);
        vol += Vector3DotProduct(x.a, Vector3CrossProduct(x.b, x.c)) / 6.0;
    }
    for (const Triangle3& x : r.tris) want += Vector3DotProduct(x.a, Vector3CrossProduct(x.b, x.c)) / 6.0;
    // each body's own lowest point is on the ground: check the second body too
    float lowB = 1e9f, maxXA = -1e9f, minXB = 1e9f;
    if (r.bodyTris.size() == 2) {
        size_t na = r.bodyTris[0].second - r.bodyTris[0].first;
        for (size_t i = 0; i < t.size(); i++)
            for (Vector3 v : {t[i].a, t[i].b, t[i].c}) {
                if (i < na) maxXA = std::max(maxXA, v.x);
                else { lowB = std::min(lowB, v.y); minXB = std::min(minXB, v.x); }
            }
    }
    bool ok = t.size() == r.tris.size() && std::fabs(lowest) < 1e-3f && std::fabs(lowB) < 1e-3f && minXB - maxXA > 4.9f && std::fabs(vol - want) < 1;
    std::printf("%s %-24s %d bodies, ground %.2f / %.2f, gap %.1f, %.0f of %.0f mm3\n", ok ? "ok  " : "FAIL", "print-layout",
                (int)r.bodyTris.size(), lowest, lowB, minXB - maxXA, vol, want);
    return ok ? 0 : 1;
}

// Hull of two bodies: two 10 mm cubes 20 apart (x 0..10 and 20..30) wrap into one 30 x 10 x 10 block = 3000 mm3.
int checkHull() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    s1.shapes = {makeRect(1, {0, 0}, 10, 10, 0), makeRect(2, {20, 0}, 10, 10, 0)};
    doc.features.push_back(s1);
    for (int k = 0; k < 2; k++) {
        Feature e;
        e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Cube" + std::to_string(k + 1);
        e.sketchId = s1.id; e.shapeId = k + 1; e.distance = 10; e.body = k + 1;
        doc.features.push_back(e);
    }
    Feature c;
    c.id = doc.nextId++; c.type = FeatureType::Combine; c.name = "Hull1"; c.body = 1; c.sourceId = 2; c.combineOp = 3;
    doc.features.push_back(c);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    Stats st = measure(back);
    bool ok = st.errors.empty() && st.bodies == 1 && std::fabs(st.volume - 3000) < 1;
    std::printf("%s %-24s %d body, %.0f mm3 (want 1, 3000)\n", ok ? "ok  " : "FAIL", "hull-bodies", st.bodies, st.volume);
    return ok ? 0 : 1;
}

// Picture tracing: a white 200 x 100 picture with a black 100 x 50 block that has a 20 x 20 white hole.
// Traced 100 mm wide (the block's own width), it gives two outlines: 100 x 50 = 5000 mm2 and the
// hole 20 x 20 = 400 mm2, so the solid part is 4600 mm2.
int checkTrace() {
    Image img = GenImageColor(200, 100, WHITE);
    ImageDrawRectangle(&img, 50, 25, 100, 50, BLACK);
    ImageDrawRectangle(&img, 90, 40, 20, 20, WHITE);
    float used = 0;
    std::vector<Polygon2> loops = traceImage(img, -1, 100, &used);
    UnloadImage(img);
    double big = 0, small = 1e9;
    for (const Polygon2& l : loops) {
        double a = std::fabs(signedArea(l));
        big = std::max(big, a);
        small = std::min(small, a);
    }
    bool ok = loops.size() == 2 && std::fabs(big - 5000) < 60 && std::fabs(small - 400) < 30 && used > 0.2f && used < 0.8f;
    std::printf("%s %-24s %d outlines, %.0f and %.0f mm2 (want 2, 5000, 400), split at %.2f\n", ok ? "ok  " : "FAIL", "trace-picture",
                (int)loops.size(), big, small, used);
    return ok ? 0 : 1;
}

// Best way up: a T standing on its stem (a 40 x 40 x 5 plate on a 10 x 10 x 20 stem) needs 1500 mm2 of
// support under the plate; upside down, plate on the bed, it needs none.
int checkBestWayUp() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Stem"; s1.plane = topPlane(); s1.planeName = "Top";
    s1.shapes = {makeRect(1, {-5, -5}, 10, 10, 0)};
    doc.features.push_back(s1);
    Feature e1;
    e1.id = doc.nextId++; e1.type = FeatureType::Extrude; e1.name = "Stem"; e1.sketchId = s1.id; e1.shapeId = 1; e1.distance = 20;
    doc.features.push_back(e1);
    Feature s2 = s1;
    s2.id = doc.nextId++; s2.name = "Plate"; s2.plane.origin = {0, 20, 0}; s2.planeOffset = 20;
    s2.shapes = {makeRect(1, {-20, -20}, 40, 40, 0)};
    doc.features.push_back(s2);
    Feature e2 = e1;
    e2.id = doc.nextId++; e2.name = "Plate"; e2.sketchId = s2.id; e2.distance = 5;
    doc.features.push_back(e2);
    BuildResult r = buildModel(doc);
    double now = 0, best = 0;
    Vector3 down = bestWayDown(r, 1, 45, now, best);
    Feature lf;
    lf.id = doc.nextId++; lf.type = FeatureType::LayFlat; lf.name = "Best way up"; lf.body = 1;
    lf.edges = {{{0, 0, 0}, {0, 0, 0}, down, {0, 0, 0}, false}};
    doc.features.push_back(lf);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    BuildResult r2 = buildModel(back);
    double after = overhangArea(r2, 45);
    bool ok = std::fabs(now - 1500) < 5 && best < 1 && down.y > 0.99f && after < 1;
    std::printf("%s %-24s support %.0f -> %.0f mm2 (want 1500 -> 0), down (%.2f, %.2f, %.2f), rebuilt %.0f\n", ok ? "ok  " : "FAIL",
                "best-way-up", now, best, down.x, down.y, down.z, after);
    return ok ? 0 : 1;
}

// Wall round an open line: an L (40 then 30) given a 2 mm wall is 80 + 60 - 1 + pi/4 = 139.8 mm2, so
// extruded 10 it is 1397.9 mm3; the line itself turns into a construction line.
int checkLineWall() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    Shape l; l.id = 1; l.type = ShapeType::Polyline; l.pts = {{0, 0}, {40, 0}, {40, 30}}; l.bulges = {0, 0}; l.construction = true;
    Shape o; o.id = 2; o.type = ShapeType::Offset; o.sourceShape = 1; o.w = 2;
    s1.shapes = {l, o};
    doc.features.push_back(s1);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Wall"; e.sketchId = s1.id; e.shapeId = 2; e.distance = 10;
    doc.features.push_back(e);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    Stats st = measure(back);
    bool ok = st.errors.empty() && std::fabs(st.volume - 1397.9) < 3;
    std::printf("%s %-24s %.1f mm3 (want 1397.9) %s\n", ok ? "ok  " : "FAIL", "wall-round-line", st.volume, st.errors.empty() ? "" : st.errors[0].c_str());
    return ok ? 0 : 1;
}

// Gear shape: stays a gear after saving; its outline is the same as the gear tool's, moved and turned
int checkGearShape() {
    Document doc;
    Feature s1;
    s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    Shape g; g.id = 1; g.type = ShapeType::Gear; g.pos = {10, 5}; g.sides = 18; g.w = 1.5f; g.h = 0.2f; g.rotation = 7;
    s1.shapes = {g};
    doc.features.push_back(s1);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    const Shape& b = back.features[0].shapes[0];
    float a1 = std::fabs(signedArea(shapeOutline(b))), a2 = std::fabs(signedArea(gearShapes({0, 0}, 18, 1.5f, 0, 0.2f)[0].pts));
    Polygon2 o = shapeOutline(b);
    float rmax = 0;
    for (Vector2 p : o) rmax = std::max(rmax, Vector2Distance(p, {10, 5}));
    bool ok = b.type == ShapeType::Gear && b.sides == 18 && std::fabs(a1 - a2) < 0.01f && std::fabs(rmax - 15) < 0.05f;
    std::printf("%s %-24s %.1f mm2 (tool %.1f), outside r %.2f (want 15)\n", ok ? "ok  " : "FAIL", "gear-shape", a1, a2, rmax);
    return ok ? 0 : 1;
}

// Move as a copy: a 20 mm box copied 30 mm along X gives two bodies, 16000 mm3, 50 mm wide
// Print-in-place hinge: two bodies that don't overlap anywhere, the closest gap is the play (0.4 mm),
// and making it longer through its parameter works
int checkHinge() {
    Document doc;
    addPrimitiveFeatures(doc, 7, 1);
    BuildResult r = buildModel(doc);
    std::vector<Overlap> o = findOverlaps(r);
    std::vector<Gap> g = findGaps(r, 2.0);
    double gap = g.empty() ? -1 : g[0].gap;
    for (Param& p : doc.params) if (p.name == "hinge_l") p.expr = "60";
    applyParameters(doc);
    BuildResult r2 = buildModel(doc);
    float len = r2.boundsMax.x - r2.boundsMin.x;
    bool ok = r.bodyIds.size() == 2 && o.empty() && std::fabs(gap - 0.4) < 0.02 && std::fabs(len - 60) < 0.01f && findOverlaps(r2).empty();
    std::printf("%s %-24s %d bodies, %d overlaps, gap %.2f mm (want 0.4), %.0f long at hinge_l 60\n", ok ? "ok  " : "FAIL", "hinge",
                (int)r.bodyIds.size(), (int)o.size(), gap, len);
    return ok ? 0 : 1;
}

// Wall thickness: the box with lid has 2 mm walls and a 1.5 mm lip; nothing is thinner than 1.5 mm
// and the walls read 2 mm
int checkWallThickness() {
    Document doc;
    addPrimitiveFeatures(doc, 6, 1);
    BuildResult r = buildModel(doc);
    std::vector<float> th = wallThickness(r, 5.0f);
    float lo = 99;
    double at2 = 0, total = 0;
    for (size_t i = 0; i < th.size(); i++) {
        lo = std::min(lo, th[i]);
        const Triangle3& t = r.tris[i];
        double a = Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2;
        total += a;
        if (std::fabs(th[i] - 2) < 0.01f) at2 += a;
    }
    bool ok = th.size() == r.tris.size() && lo > 1.45f && at2 > 0.3 * total;
    std::printf("%s %-24s thinnest %.2f mm (want 1.5), %.0f%% of the surface on 2 mm walls\n", ok ? "ok  " : "FAIL", "wall-thickness", lo, 100 * at2 / total);
    return ok ? 0 : 1;
}

// Voronoi fill: a 100 x 60 plate with 10 mm cells gets dozens of cells, all inside the margin, none
// touching another (2 mm walls), and the same seed gives the same cells
int checkVoronoi() {
    Feature sk;
    sk.id = 1; sk.type = FeatureType::Sketch; sk.plane = topPlane();
    sk.shapes = {makeRect(1, {0, 0}, 100, 60)};
    std::string err;
    auto t0 = std::chrono::steady_clock::now();
    std::vector<Shape> a = honeycomb(sk, 1, 10, 2, 3, err, 1, 7);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::vector<Shape> b = honeycomb(sk, 1, 10, 2, 3, err, 1, 7);
    bool inside = true;
    for (const Shape& c : a)
        for (Vector2 p : c.pts) inside &= p.x > 2.99f && p.x < 97.01f && p.y > 2.99f && p.y < 57.01f;
    // walls: points of different cells at least about 2 mm apart (checked on corners)
    float closest = 1e9f;
    for (size_t i = 0; i < a.size(); i++)
        for (size_t j = i + 1; j < a.size(); j++)
            for (Vector2 p : a[i].pts)
                for (size_t k = 0; k < a[j].pts.size(); k++) {
                    Vector2 q0 = a[j].pts[k], q1 = a[j].pts[(k + 1) % a[j].pts.size()], d = Vector2Subtract(q1, q0);
                    float t = std::clamp(Vector2DotProduct(Vector2Subtract(p, q0), d) / std::max(1e-9f, Vector2DotProduct(d, d)), 0.0f, 1.0f);
                    closest = std::min(closest, Vector2Distance(p, Vector2Add(q0, Vector2Scale(d, t))));
                }
    bool same = a.size() == b.size() && !a.empty() && a[0].pts.size() == b[0].pts.size();
    bool ok = err.empty() && a.size() > 30 && a.size() < 80 && inside && closest > 1.95f && same;
    std::printf("%s %-24s %d cells in %.0f ms, closest walls %.2f mm (want over 1.95)\n", ok ? "ok  " : "FAIL", "voronoi-fill", (int)a.size(), ms, closest);
    return ok ? 0 : 1;
}

// Tube: a 20 mm cylinder 20 high with 2 mm walls and both ends open is pi (10^2 - 8^2) 20 = 2261.9 mm3
int checkTube() {
    Document doc;
    addPrimitiveFeatures(doc, 8, 1);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    double v = measure(back).volume;
    bool ok = std::fabs(v - 2261.9) < 15;
    std::printf("%s %-24s %.1f mm3 (want about 2261.9)\n", ok ? "ok  " : "FAIL", "tube-open-both-ends", v);
    return ok ? 0 : 1;
}

int checkMoveCopy() {
    Document doc;
    addPrimitiveFeatures(doc, 0, 1);
    Feature mv;
    mv.id = doc.nextId++; mv.type = FeatureType::Move; mv.name = "Move1"; mv.body = 1; mv.move = {30, 0, 0}; mv.copyBody = 2;
    doc.features.push_back(mv);
    Document back;
    std::string err;
    loadDocument(saveDocument(doc), back, err);
    BuildResult b = buildModel(back);
    double v = measure(back).volume;
    float w = b.boundsMax.x - b.boundsMin.x;
    bool ok = b.bodyIds.size() == 2 && std::fabs(v - 16000) < 1 && std::fabs(w - 50) < 0.01f;
    std::printf("%s %-24s %d bodies, %.0f mm3, %.1f wide (want 2, 16000, 50)\n", ok ? "ok  " : "FAIL", "move-copy", (int)b.bodyIds.size(), v, w);
    return ok ? 0 : 1;
}

// Angle rule: a corner locked at 45 and 120 degrees, saved and loaded, solves to those angles
int checkAngleRule() {
    auto corner = [](float want, int formula) {
        Document doc;
        Feature s1;
        s1.id = doc.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
        Shape l; l.id = 1; l.type = ShapeType::Polyline; l.pts = {{0, 0}, {20, 0}, {20, 20}}; l.bulges = {0, 0};
        l.cons = {{ConstraintType::Length, 0, 20}, {ConstraintType::Angle, 1, formula ? 90.0f : want}};
        if (formula) { doc.params.push_back({"a", std::to_string(want), 0, ""}); l.exprs["ang1"] = "a"; }
        s1.shapes = {l};
        doc.features.push_back(s1);
        Document back;
        std::string err;
        loadDocument(saveDocument(doc), back, err);
        applyParameters(back);
        Shape s = back.features[0].shapes[0];
        solveConstraints(s);
        Vector2 u = Vector2Subtract(s.pts[0], s.pts[1]), v = Vector2Subtract(s.pts[2], s.pts[1]);
        return std::acos(Vector2DotProduct(u, v) / (Vector2Length(u) * Vector2Length(v))) * RAD2DEG;
    };
    float a1 = corner(45, 0), a2 = corner(120, 1);
    bool ok = std::fabs(a1 - 45) < 0.1f && std::fabs(a2 - 120) < 0.1f;
    std::printf("%s %-24s %.2f and %.2f degrees (want 45, 120 from a parameter)\n", ok ? "ok  " : "FAIL", "angle-rule", a1, a2);
    return ok ? 0 : 1;
}

// Scale and turn a sketch shape about its middle
int checkScaleShape() {
    Shape r; r.id = 1; r.type = ShapeType::Rect; r.pos = {0, 0}; r.w = 10; r.h = 4; r.radius = 1;
    std::string err;
    Shape big = scaleShape(r, {5, 2}, 2, err);
    Shape turned = rotateShape(r, {5, 2}, 90, err);
    bool ok = err.empty() && std::fabs(big.w - 20) < 1e-4f && std::fabs(big.pos.x + 5) < 1e-4f && std::fabs(big.radius - 2) < 1e-4f &&
              std::fabs(turned.w - 4) < 1e-3f && std::fabs(turned.h - 10) < 1e-3f;
    std::printf("%s %-24s scaled %.1f x %.1f, turned %.1f x %.1f (want 20 x 8, 4 x 10)\n", ok ? "ok  " : "FAIL", "scale-turn-shape", big.w, big.h, turned.w, turned.h);
    return ok ? 0 : 1;
}

// Section outline: a 20 mm box cut across Y (half way up) and across X (through the middle); a torus cut through its middle
int checkSectionLoops() {
    Document box;
    addPrimitiveFeatures(box, 0, 1);
    BuildResult b = buildModel(box);
    auto area = [](const std::vector<Polygon2>& loops) { double a = 0; for (const Polygon2& l : loops) a += signedArea(l); return std::fabs(a); };
    double ay = area(sectionLoops(b, 1, 10)), ax = area(sectionLoops(b, 0, 0));
    Document torus;
    addPrimitiveFeatures(torus, 3, 1);
    std::vector<Polygon2> t = sectionLoops(buildModel(torus), 2, 0);
    bool ok = std::fabs(ay - 400) < 0.5 && std::fabs(ax - 400) < 0.5 && t.size() == 2 && sectionLoops(b, 1, 30).empty();
    std::printf("%s %-24s box %.1f / %.1f mm2, torus %d loops (want 400 / 400, 2)\n", ok ? "ok  " : "FAIL", "section-outline", ay, ax, (int)t.size());
    return ok ? 0 : 1;
}

int checkBodyNames() {
    Document d = makeDemo(1);
    d.bodyNames[1] = "Base plate";
    Document back;
    std::string err;
    bool ok = loadDocument(saveDocument(d), back, err) && back.bodyName(1) == "Base plate" && back.bodyName(2) == "Body2";
    std::printf("%s %-24s %s / %s\n", ok ? "ok  " : "FAIL", "body-names", back.bodyName(1).c_str(), back.bodyName(2).c_str());
    return ok ? 0 : 1;
}

// Clearance between two boxes 0.5 mm apart (and none reported for boxes far apart)
int checkGaps() {
    auto make = [](float x) {
        Document d;
        addPrimitiveFeatures(d, 0, 1);
        addPrimitiveFeatures(d, 0, 2);
        d.features[2].shapes[0].pos.x = x;
        return findGaps(buildModel(d));
    };
    std::vector<Gap> near = make(10.5f), far = make(40);
    bool ok = near.size() == 1 && std::fabs(near[0].gap - 0.5) < 1e-3 && far.empty();
    std::printf("%s %-24s %.3f mm, far pairs %d (want 0.5, 0)\n", ok ? "ok  " : "FAIL", "clearance", near.empty() ? -1.0 : near[0].gap, (int)far.size());
    return ok ? 0 : 1;
}

// Lithophane: an all-black picture gives the thickest plate, all white the thinnest
int checkLithophane() {
    auto make = [](Color c) {
        Image img = GenImageColor(20, 10, c);
        int size = 0;
        unsigned char* png = ExportImageToMemory(img, ".png", &size);
        std::string bytes((const char*)png, size);
        MemFree(png);
        UnloadImage(img);
        Document d;
        Feature f;
        f.id = d.nextId++; f.type = FeatureType::Import; f.name = "Lithophane1";
        f.canvasData = toBase64(bytes); f.canvasExt = ".png"; f.canvasWidth = 100; f.thin = 0.8f; f.distance = 3;
        d.features.push_back(f);
        Document back;
        std::string err;
        loadDocument(saveDocument(d), back, err);
        return measure(back).volume;
    };
    double black = make(BLACK), white = make(WHITE);
    bool ok = std::fabs(black - 15000) < 1 && std::fabs(white - 4000) < 1;
    std::printf("%s %-24s black %.1f, white %.1f mm3 (want 15000, 4000)\n", ok ? "ok  " : "FAIL", "lithophane", black, white);
    return ok ? 0 : 1;
}

// Gear: 20 teeth, module 2: outside diameter 44, area close to the pitch circle's, a clean outline
int checkGear() {
    std::vector<Shape> g = gearShapes({0, 0}, 20, 2, 5);
    float rmax = 0;
    for (Vector2 p : g[0].pts) rmax = std::max(rmax, Vector2Length(p));
    Document d;
    Feature s1;
    s1.id = d.nextId++; s1.type = FeatureType::Sketch; s1.name = "Sketch1"; s1.plane = topPlane(); s1.planeName = "Top";
    for (Shape s : g) { s.id = s1.nextShapeId++; s1.shapes.push_back(s); }
    d.features.push_back(s1);
    Feature e;
    e.id = d.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = s1.id; e.shapeId = 1; e.distance = 1;
    d.features.push_back(e);
    Stats st = measure(d);
    double pitch = PI * 20 * 20 - PI * 2.5 * 2.5;
    bool ok = g.size() == 2 && std::fabs(rmax - 22) < 0.01f && st.errors.empty() && st.openEdges == 0 && st.volume > pitch * 0.9 && st.volume < pitch * 1.05;
    std::printf("%s %-24s outside r %.2f, %.1f mm3 for 1 mm (pitch circle %.1f)\n", ok ? "ok  " : "FAIL", "gear", rmax, st.volume, pitch);
    return ok ? 0 : 1;
}

// Centre of mass: a 20 mm box standing on the origin has it 10 mm up; the L bracket demo leans to the corner
int checkCentreOfMass() {
    Document box;
    addPrimitiveFeatures(box, 0, 1);
    Vector3 c = bodyStats(buildModel(box))[0].centre;
    Vector3 l = bodyStats(buildModel(makeDemo(14)))[0].centre;
    bool ok = Vector3Length(Vector3Subtract(c, {0, 10, 0})) < 1e-3f && l.x < 20 && l.y < 20 && std::fabs(l.x - l.y) < 0.5f;
    std::printf("%s %-24s box %.2f %.2f %.2f, bracket %.2f %.2f %.2f\n", ok ? "ok  " : "FAIL", "centre-of-mass", c.x, c.y, c.z, l.x, l.y, l.z);
    return ok ? 0 : 1;
}

// Text on a curve: letters on a 40 mm circle stand on the outside (radius 20..20+height), and flipped they hang inside
int checkTextOnCurve() {
    Shape ring; ring.id = 1; ring.type = ShapeType::Circle; ring.diameter = 40;
    Shape t; t.id = 2; t.type = ShapeType::Text; t.text = "ROUND"; t.h = 6; t.sourceShape = 1;
    std::vector<Shape> all{ring, t};
    auto range = [&](const Shape& s, float& lo, float& hi) {
        lo = 1e9f; hi = 0;
        std::vector<Polygon2> loops = shapeLoops(s, all);
        for (const Polygon2& l : loops)
            for (Vector2 p : l) { float r = Vector2Length(p); lo = std::min(lo, r); hi = std::max(hi, r); }
        return loops.size();
    };
    float lo, hi, lo2, hi2;
    size_t n = range(t, lo, hi);
    t.closed = true;
    all[1] = t;
    range(t, lo2, hi2);
    bool ok = n >= 5 && lo > 18.5f && hi < 26.5f && hi > 22 && hi2 < 21.5f && lo2 > 13;
    std::printf("%s %-24s %d loops, outside r %.1f..%.1f, inside r %.1f..%.1f\n", ok ? "ok  " : "FAIL", "text-on-curve", (int)n, lo, hi, lo2, hi2);
    return ok ? 0 : 1;
}

int checkCircle3() {
    Vector2 c;
    float r;
    bool ok = circleThrough3({0, 0}, {10, 0}, {0, 10}, c, r) && std::fabs(c.x - 5) < 1e-4f && std::fabs(c.y - 5) < 1e-4f && std::fabs(r - 7.0711f) < 1e-3f &&
              !circleThrough3({0, 0}, {5, 5}, {10, 10}, c, r);
    std::printf("%s %-24s centre %.2f,%.2f radius %.3f (want 5,5 7.071)\n", ok ? "ok  " : "FAIL", "circle-3-points", c.x, c.y, r);
    return ok ? 0 : 1;
}

int checkCanvas() {
    std::string bytes;
    for (int i = 0; i < 1000; i++) bytes.push_back((char)(i * 37 % 256));
    Document doc = makeDemo(1);
    doc.features[0].canvasData = toBase64(bytes);
    doc.features[0].canvasExt = ".png";
    doc.features[0].canvasWidth = 42;
    Document back;
    std::string err;
    bool ok = loadDocument(saveDocument(doc), back, err) && fromBase64(back.features[0].canvasData) == bytes && back.features[0].canvasWidth == 42 &&
              fromBase64(toBase64("ab")) == "ab" && fromBase64(toBase64("abc")) == "abc";
    std::printf("%s %-24s picture kept through save and open\n", ok ? "ok  " : "FAIL", "canvas");
    return ok ? 0 : 1;
}

// Tilted sketch: a 10 x 10 square on the Top plane tipped 30 degrees and extruded 10 mm. Same volume,
// but it now leans: its height is 10 cos 30 + 10 sin 30 = 13.66 mm.
int checkTilt() {
    Document doc;
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane(); sk.planeName = "Top";
    sk.shapes = {makeRect(1, {-5, 0}, 10, 10)};
    tiltPlane(sk.plane, 30);
    sk.planeTilt = 30;
    doc.features.push_back(sk);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = sk.id; e.shapeId = 1; e.distance = 10;
    doc.features.push_back(e);
    Stats st = measure(doc);
    BuildResult r = buildModel(doc);
    float h = r.boundsMax.y - r.boundsMin.y;
    Document back;
    std::string err;
    bool saved = loadDocument(saveDocument(doc), back, err) && std::fabs(measure(back).volume - st.volume) < 1e-3 && back.features[0].planeTilt == 30;
    bool ok = std::fabs(st.volume - 1000) < 0.1 && std::fabs(h - 13.660f) < 0.01f && saved;
    std::printf("%s %-24s %.1f mm3, %.2f mm tall (want 1000, 13.66)\n", ok ? "ok  " : "FAIL", "tilted-sketch", st.volume, h);
    return ok ? 0 : 1;
}

// Fonts: a system font (if this machine has one) gives other letter shapes than the built-in one, and
// travels inside the saved file.
int checkFonts() {
    const char* candidates[] = {"/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                "C:/Windows/Fonts/arial.ttf"};
    std::string bytes;
    for (const char* c : candidates)
        if (readFile(c, bytes) && !bytes.empty()) break;
    if (bytes.empty()) { std::printf("skip %-24s no system font found\n", "fonts"); return 0; }
    bool reg = registerFont("TestFont", bytes) && !registerFont("Junk", "not a font at all");
    auto area = [](const std::vector<Polygon2>& loops) { double a = 0; for (const Polygon2& l : loops) a += signedArea(l); return std::fabs(a); };
    double builtIn = area(textOutline("Hg", 10)), custom = area(textOutline("Hg", 10, "TestFont")), unknown = area(textOutline("Hg", 10, "Nope"));
    Document doc;
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane();
    Shape t;
    t.id = 1; t.type = ShapeType::Text; t.text = "Hg"; t.h = 10; t.font = "TestFont";
    sk.shapes = {t};
    doc.features.push_back(sk);
    doc.fonts["TestFont"] = toBase64(bytes);
    Document back;
    std::string err;
    bool saved = loadDocument(saveDocument(doc), back, err) && back.fonts.count("TestFont") && back.features[0].shapes[0].font == "TestFont";
    bool ok = reg && std::fabs(custom - builtIn) > 1 && std::fabs(unknown - builtIn) < 1e-6 && saved;
    std::printf("%s %-24s built-in %.1f mm2, other font %.1f mm2\n", ok ? "ok  " : "FAIL", "fonts", builtIn, custom);
    return ok ? 0 : 1;
}

// Suppress: switching a feature off builds the part as if it weren't there, and survives save and open.
int checkSuppress() {
    Document doc = makeDemo(6), without = doc;
    size_t k = 0;
    for (size_t i = 0; i < doc.features.size(); i++)
        if (doc.features[i].type == FeatureType::Hole) k = i;
    doc.features[k].suppressed = true;
    without.features.erase(without.features.begin() + k);
    Document back;
    std::string err;
    double a = measure(doc).volume, b = measure(without).volume;
    bool ok = std::fabs(a - b) < 1e-3 && loadDocument(saveDocument(doc), back, err) && back.features[k].suppressed && std::fabs(measure(back).volume - a) < 1e-3 &&
              std::fabs(a - measure(makeDemo(6)).volume) > 1;
    std::printf("%s %-24s %.1f mm3 with the hole switched off (want %.1f)\n", ok ? "ok  " : "FAIL", "suppress", a, b);
    return ok ? 0 : 1;
}

// "All edges": round every edge of a 20 mm cube with r 1, like the button does. A perfectly rounded
// cube would be 7949.8 mm3; the corners are blended a little differently, so allow 0.3 %.
int checkAllEdges() {
    Document doc;
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane(); sk.planeName = "Top";
    sk.shapes = {makeRect(1, {-10, -10}, 20, 20)};
    doc.features.push_back(sk);
    Feature e;
    e.id = doc.nextId++; e.type = FeatureType::Extrude; e.name = "Extrude1"; e.sketchId = sk.id; e.shapeId = 1; e.distance = 20;
    doc.features.push_back(e);
    BuildResult b = buildModel(doc);
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::EdgeFillet; f.name = "Fillet1"; f.edgeSize = 1;
    for (size_t k = 0; k < b.edges.size(); k++)
        f.edges.push_back({b.edges[k].first, b.edges[k].second, b.edgeNormals[k].first, b.edgeNormals[k].second, !b.edgeConvex[k]});
    doc.features.push_back(f);
    Stats st = measure(doc);
    bool ok = b.edges.size() == 12 && st.errors.empty() && st.openEdges == 0 && std::fabs(st.volume - 7949.8) < 7949.8 * 0.003;
    std::printf("%s %-24s %zu edges, %.1f mm3 (want 12, about 7949.8)%s\n", ok ? "ok  " : "FAIL", "fillet-all-edges", b.edges.size(), st.volume,
                st.errors.empty() ? "" : (" - " + st.errors[0]).c_str());
    return ok ? 0 : 1;
}

// Updates: version order and reading GitHub's release answer (no network here)
int checkUpdater() {
    std::vector<std::string> bad;
    auto want = [&](bool ok, const char* what) { if (!ok) bad.push_back(what); };
    want(upd::compareVersions("v1.15.0", "v1.14.2") > 0, "1.15 > 1.14.2");
    want(upd::compareVersions("v1.9.0", "v1.10.0") < 0, "1.9 < 1.10");
    want(upd::compareVersions("v2.0", "2.0.0") == 0, "v2.0 == 2.0.0");
    want(upd::compareVersions("v0.1.0", "dev") > 0, "any release > dev");
    want(upd::compareVersions("dev", "dev") == 0, "dev == dev");
    upd::Release r;
    std::string err;
    std::string json = R"({"tag_name":"v1.15.0","body":"## Hi\n- **Motion** study\n  - nested\n- Logo",
        "assets":[{"name":"notes.txt","url":"x","size":3},{"name":"ParametricCAD.exe","url":"https://api.github.com/repos/a/b/releases/assets/7","size":1234}]})";
    want(upd::parseRelease(json, r, err) && r.tag == "v1.15.0" && r.size == 1234 && r.assetUrl.find("/assets/7") != std::string::npos, "parse release");
    want(upd::plainNotes(r.notes + "\n  that goes on\n\n### More\nText") == "Hi\n- Motion study\n- nested\n- Logo that goes on\n\nMore\nText\n", "release notes as plain text");
    want(!upd::parseRelease(R"({"message":"Not Found"})", r, err) && err.find("Not Found") != std::string::npos, "404 answer");
    want(!upd::parseRelease(R"({"tag_name":"v1","assets":[]})", r, err), "release without exe");
    want(!upd::parseRelease("<html>", r, err), "not json");
    bool ok = bad.empty();
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "updater", ok ? "versions, release answer" : bad[0].c_str());
    return ok ? 0 : 1;
}

// Technical drawing: views with hidden lines, holes found as circles, layout, dimensions, PDF and DXF files
int checkDrawing() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    Document doc = makeDemo(1);  // plate 90 x 60 x 5 with a boss (hole 16) and two 6 mm holes
    BuildResult b = buildModel(doc);
    std::vector<dwg::ViewGeom> g;
    for (int v = 0; v < 4; v++) g.push_back(dwg::projectView(b.tris, v));
    Vector2 fs0 = Vector2Subtract(g[dwg::Front].hi, g[dwg::Front].lo), ts = Vector2Subtract(g[dwg::Top].hi, g[dwg::Top].lo);
    want(std::fabs(fs0.x - 90) < 0.01f && std::fabs(fs0.y - 20) < 0.01f, "front view 90 x 20");
    want(std::fabs(ts.x - 90) < 0.01f && std::fabs(ts.y - 60) < 0.01f, "top view 90 x 60");
    want(!g[dwg::Front].visible.empty() && !g[dwg::Front].hidden.empty(), "front view has hidden lines (the holes)");
    int nearCorner = 0;  // snap points on the boss's top edge: only its two ends, not every facet
    for (Vector2 p : g[dwg::Front].points) if (p.x < -13 && p.x > -16 && std::fabs(p.y - 20) < 0.01f) nearCorner++;
    want(nearCorner == 1, "one snap point at the boss corner, found " + std::to_string(nearCorner));
    int round = 0;
    for (const dwg::Circle& c : g[dwg::Top].circles) if (!c.hidden) round++;
    want(round == 4, "top view: 4 circles (boss, bore, 2 holes), found " + std::to_string(round));
    want(g[dwg::Front].circles.empty(), "front view: no circles");
    DrawingSheet sheet;
    dwg::Layout l = dwg::layoutSheet(sheet, g);
    want(l.scale == 1.0f, "A4 fits 1:1");
    bool inside = true;
    for (int v = 0; v < 4; v++)
        if (l.shown[v]) {
            Rectangle r = l.box[v];
            if (r.x < l.frame.x || r.y < l.frame.y || r.x + r.width > l.frame.x + l.frame.width || r.y + r.height > l.titleBlock.y) inside = false;
        }
    want(inside, "views inside the frame, above the title block");
    want(l.box[dwg::Top].y > l.box[dwg::Front].y && l.box[dwg::Side].x < l.box[dwg::Front].x, "first angle: top below, side left");
    sheet.projection = 1;
    dwg::Layout l3 = dwg::layoutSheet(sheet, g);
    want(l3.box[dwg::Top].y < l3.box[dwg::Front].y && l3.box[dwg::Side].x > l3.box[dwg::Front].x, "third angle: top above, side right");
    sheet.projection = 0;
    std::vector<DrawingDim> dims = dwg::autoDimensions(sheet, g);
    std::string texts;
    for (const DrawingDim& d : dims) texts += dwg::dimText(d) + ";";
    want(texts.find("90;") != std::string::npos && texts.find("20;") != std::string::npos && texts.find("60;") != std::string::npos, "overall sizes: " + texts);
    want(texts.find("\xC3\x97 \xC3\x98" "6;") != std::string::npos && texts.find("\xC3\x98" "16;") != std::string::npos, "hole diameters: " + texts);
    DrawingDim manual;
    manual.view = dwg::Top; manual.kind = 2; manual.a = {0, 0}; manual.b = {3, 4};
    want(dwg::dimText(manual) == "5", "aligned dimension 3-4-5");
    // saved with the design
    sheet.title = "Bracket"; sheet.dims.push_back(manual);
    doc.drawing = sheet;
    Document back;
    std::string err;
    want(loadDocument(saveDocument(doc), back, err) && back.drawing.title == "Bracket" && back.drawing.dims.size() == 1 &&
         back.drawing.dims[0].kind == 2, "drawing saved in the design");
    // files
    fs::path dir = fs::temp_directory_path();
    std::string pdf = (dir / "pcad-check-drawing.pdf").string(), dxf = (dir / "pcad-check-drawing.dxf").string();
    dwg::Model model;
    dwg::buildViews(model, b, {}, false);
    dwg::Scene scene = dwg::makeScene(doc, model, "Bracket");
    want(dwg::writePdf(pdf, {scene}).empty(), "write PDF");
    want(dwg::writeDxf(dxf, scene).empty(), "write DXF");
    std::string pdfText, dxfText;
    want(readFile(pdf, pdfText) && pdfText.rfind("%PDF-1.4", 0) == 0 && pdfText.find("%%EOF") != std::string::npos &&
         pdfText.find("/Helvetica") != std::string::npos, "PDF looks like a PDF");
    want(readFile(dxf, dxfText) && dxfText.find("HIDDEN") != std::string::npos && dxfText.find("%%c16") != std::string::npos &&
         dxfText.find("EOF") != std::string::npos, "DXF has hidden layer and diameters");
    // round edges are real circles, at the right size: a hole must not come out as a hundred short lines
    int rings = 0;
    for (size_t at = 0; (at = dxfText.find("\nCIRCLE\n8\nVISIBLE\n", at)) != std::string::npos; at++) {
        const size_t size = dxfText.find("\n40\n", at);
        const float d = 2 * (float)std::atof(dxfText.c_str() + size + 4) / scene.l.viewScale(dwg::Top);
        rings += std::fabs(d - 6) < 0.01f || std::fabs(d - 16) < 0.01f;
    }
    want(rings >= 2, "DXF has the holes as circles: " + std::to_string(rings));
    bool ok = bad.empty();
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "drawing", ok ? "views, hidden lines, holes, layout, PDF, DXF" : bad[0].c_str());
    return ok ? 0 : 1;
}

// The rest of the DRAWING workspace: views added by hand, every kind of dimension, signs, tables, several sheets, and that
// what is on a view follows the part
int checkDrawingTools() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    // A plate 100 x 60 x 10 with round corners and a ring of four holes
    auto plate = [](float w, float hole) {
        Document d;
        Feature sk;
        sk.id = d.nextId++;
        sk.type = FeatureType::Sketch;
        sk.plane = topPlane();
        Shape r;
        r.id = 1; r.type = ShapeType::Polyline; r.closed = true;
        const float x = w / 2, y = 30, c = 8;
        const Vector2 mid[4] = {{x - c, y - c}, {-x + c, y - c}, {-x + c, -y + c}, {x - c, -y + c}};
        for (int k = 0; k < 4; k++)
            for (int i = 0; i <= 12; i++) { float a = (k * 90 + i * 7.5f) * DEG2RAD; r.pts.push_back({mid[k].x + c * std::cos(a), mid[k].y + c * std::sin(a)}); }
        sk.shapes.push_back(r);
        for (int k = 0; k < 4; k++) {
            Shape h;
            h.id = 2 + k; h.type = ShapeType::Circle; h.pos = {k & 1 ? 15.0f : -15.0f, k & 2 ? 15.0f : -15.0f}; h.diameter = hole;
            sk.shapes.push_back(h);
        }
        sk.nextShapeId = 6;
        d.features.push_back(sk);
        Feature ex;
        ex.id = d.nextId++;
        ex.type = FeatureType::Extrude;
        ex.sketchId = sk.id; ex.shapeId = 1; ex.distance = 10;
        d.features.push_back(ex);
        return d;
    };
    Document doc = plate(100, 6);
    BuildResult b = buildModel(doc);
    DrawingSheet& sh = doc.drawing;
    dwg::Model m;
    dwg::refresh(m, b, {}, sh, true);
    const dwg::ViewGeom top = m.views[dwg::Top];
    want(top.arcs.size() == 4 && !top.arcs.empty() && std::fabs(top.arcs[0].r - 8) < 0.02f, "four round corners R8, found " + std::to_string(top.arcs.size()));
    want(top.straight.size() == 4, "four straight edges, found " + std::to_string(top.straight.size()));
    // The rims over each other are never quite in the same place, and how much depends on the machine and the compiler
    for (int seed = 0; seed < 100; seed++) {
        auto tris = b.tris;
        auto off = [&](float x, float y, float z, int k) {
            unsigned h = (unsigned)(std::lround(x * 50) * 73856093 ^ std::lround(y * 50) * 19349663 ^ std::lround(z * 50) * 83492791 ^ (seed * 4 + k + 1) * 2654435761u);
            h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
            return ((h & 1023) / 1023.0f - 0.5f) * 4e-4f;
        };
        for (Triangle3& t : tris) for (Vector3* p : {&t.a, &t.b, &t.c}) { Vector3& v = *p; const Vector3 w = v; v.x += off(w.x, w.y, w.z, 0); v.z += off(w.x, w.y, w.z, 1); }
        dwg::ViewGeom g = dwg::projectView(tris, dwg::Top);
        if (g.arcs.size() == 4 && g.straight.size() == 4 && g.circles.size() == 4 && g.points.size() == top.points.size()) continue;
        want(false, "the same view with a little noise (" + std::to_string(seed) + "): " + std::to_string(g.arcs.size()) + " arcs, " + std::to_string(g.straight.size()) + " straight, " +
                    std::to_string(g.circles.size()) + " circles, " + std::to_string(g.points.size()) + " points");
        break;
    }
    // Hole table
    std::vector<dwg::HoleRow> holes = dwg::holeRows(top);
    want(holes.size() == 4 && holes[0].tag == "A1" && std::fabs(holes[0].d - 6) < 0.02f && std::fabs(holes[0].x - 35) < 0.02f && std::fabs(holes[0].y - 15) < 0.02f,
         "hole table: " + std::to_string(holes.size()) + (holes.empty() ? "" : " " + holes[0].tag + " " + std::to_string(holes[0].x) + " " + std::to_string(holes[0].y)));
    int bosses = 0;
    for (const dwg::Circle& c : dwg::projectView(buildModel(makeDemo(1)).tris, dwg::Top).circles) bosses += !c.hidden && !c.hole;
    want(bosses == 1, "a boss is not a hole, found " + std::to_string(bosses));
    Vector2 ringMid{};
    float ringR = 0;
    want(!holes.empty() && dwg::holeCircle(top, top.circles[0], ringMid, ringR) && std::fabs(ringR - 15 * std::sqrt(2.0f)) < 0.02f && Vector2Length(ringMid) < 0.02f, "ring through the holes");
    // Every way a base view can look: right-handed axes, and the sides show what they should
    for (int o = 0; o < 10; o++) {
        dwg::Axes a = dwg::orientAxes(o);
        want(Vector3Distance(Vector3CrossProduct(a.dir, a.v), a.u) < 1e-4f && std::fabs(Vector3DotProduct(a.dir, a.v)) < 1e-4f, std::string("axes of ") + dwg::kOrientNames[o]);
    }
    dwg::Axes front = dwg::orientAxes(0), below = dwg::projectedAxes(front, {0, -1}, true), corner = dwg::projectedAxes(front, {1, 1}, false);
    want(Vector3Distance(below.dir, {0, -1, 0}) < 1e-4f && Vector3Distance(below.v, {0, 0, -1}) < 1e-4f, "first angle: below the front view you see it from above");
    want(Vector3Distance(dwg::projectedAxes(front, {1, 0}, false).dir, {-1, 0, 0}) < 1e-4f, "third angle: on the right you see it from the right");
    want(Vector3Distance(corner.dir, dwg::orientAxes(6).dir) < 1e-4f && Vector3Distance(corner.u, dwg::orientAxes(6).u) < 1e-4f, "from the corner: the isometric view");
    // Dimensions
    auto dim = [](int kind, Vector2 a, Vector2 q, Vector2 c = {}) { DrawingDim d; d.view = dwg::Top; d.kind = kind; d.a = a; d.b = q; d.c = c; return d; };
    want(dwg::dimText(dim(4, {}, {8, 5})) == "R8", "radius text");
    want(dwg::dimText(dim(5, {}, {10, 0}, {0, 5})) == "90\xC2\xB0", "angle text: " + dwg::dimText(dim(5, {}, {10, 0}, {0, 5})));
    want(dwg::dimText(dim(6, {-15, 15}, {-50, -30})) == "35" && dwg::dimText(dim(7, {-15, 15}, {-50, -30})) == "45", "ordinates");
    // What is on a view follows the part: wider, and bigger holes
    sh.dims = {dim(0, {-50, -22}, {50, -22}), dim(3, {-15, 15}, {3, 8}), dim(4, top.arcs.empty() ? Vector2{} : top.arcs[0].c, {8, 8}), dim(6, {15, 15}, {-50, -22})};
    DrawingView cut;
    cut.parent = dwg::Top; cut.a = {-15, -40}; cut.b = {-15, 40}; cut.letter = "A"; cut.pos = {90, 0};
    sh.views.push_back(cut);
    sh.holeView = dwg::Top;
    dwg::remember(sh, m);
    dwg::refresh(m, b, {}, sh, false);
    dwg::Scene sc = dwg::makeScene(doc, m, "Plate");
    want(std::count(sc.loose.begin(), sc.loose.end(), 1) == 0, "nothing is loose at first");
    Document wide = plate(140, 9);
    wide.drawing = sh;
    BuildResult wb = buildModel(wide);
    dwg::Model wm;
    dwg::refresh(wm, wb, {}, wide.drawing, true);
    std::string texts;
    for (const DrawingDim& d : wide.drawing.dims) texts += dwg::dimText(d) + ";";
    want(texts == "140;\xC3\x98" "9;R8;85;", "dimensions follow the part: " + texts);
    want(std::fabs(wide.drawing.views[0].a.x + 15) < 0.02f, "the section still goes through the holes");
    dwg::Scene ws = dwg::makeScene(wide, wm, "Plate");
    want(std::count(ws.loose.begin(), ws.loose.end(), 1) == 0, "nothing loose after the change");
    wide.drawing.dims[0].a.x += 3;
    ws = dwg::makeScene(wide, wm, "Plate");
    want(ws.loose[ws.autoCount] == 1, "a dimension beside the part is marked");
    // Turning a view takes what is on it along
    DrawingView base;
    base.kind = 2; base.parent = -1; base.orient = 2; base.pos = {100, 100};
    DrawingSheet turned;
    turned.views.push_back(base);
    DrawingDim on = dim(0, {-50, -22}, {50, -22});
    on.view = dwg::FirstExtra;
    turned.dims.push_back(on);
    dwg::turnView(turned, dwg::FirstExtra);
    dwg::Model tm;
    dwg::refresh(tm, b, {}, turned, true);
    Vector2 size = Vector2Subtract(tm.views[4].hi, tm.views[4].lo);
    want(std::fabs(size.x - 60) < 0.02f && std::fabs(size.y - 100) < 0.02f, "a quarter turn");
    Document td = doc;
    td.drawing = turned;
    dwg::Scene ts = dwg::makeScene(td, tm, "");
    want(turned.dims[0].kind == 1 && dwg::dimText(turned.dims[0]) == "100" && !ts.loose.back(), "its dimension turned with it");
    // Rows of dimensions: the longest furthest out, none on top of another
    DrawingSheet rows;
    rows.autoDims = false;
    rows.dims = {dim(0, {-42, -30}, {42, -30}), dim(0, {-42, -30}, {-15, -15}), dim(0, {-15, -15}, {15, -15})};
    for (DrawingDim& d : rows.dims) d.offset = 12;
    td.drawing = rows;
    dwg::arrangeDims(td.drawing, dwg::makeScene(td, m, ""), -1);
    dwg::Scene rs = dwg::makeScene(td, m, "");
    auto line = [&](int i) { const DrawingDim& d = td.drawing.dims[i]; return rs.l.toSheet(d.view, d.a).y + d.offset; };
    want(std::fabs(line(1) - line(2)) < 0.01f && std::fabs(line(0) - line(1) - 8) < 0.01f, "arranged in two rows");
    // A shaded view: something in the middle, nothing in the holes
    auto shade = dwg::shadeView(top, 4, {});
    auto alpha = [&](Vector2 p) { int x = (int)((p.x - top.lo.x) * 4), y = (int)((top.hi.y - p.y) * 4); return shade ? shade->rgba[((size_t)y * shade->w + x) * 4 + 3] : 0; };
    want(shade && shade->w == 400 && alpha({0, 0}) == 255 && alpha({15, 15}) == 0, "shaded picture");
    // Signs, marks, revisions and a second sheet: kept in the file, on paper and in the CSV
    for (int k = 0; k < 14; k++) sh.symbols.push_back({1, dwg::Top, {0, 30}, {k * 5.0f, -10}, k, "0.1", k % 2 == 0, k % 3, "A B"});
    sh.symbols.push_back({0, dwg::Top, {0, 30}, {}, 2, "Ra 1.6", false, 0, ""});
    sh.symbols.push_back({2, dwg::Top, {0, -30}, {0, 12}, 0, "A", false, 0, ""});
    for (int k = 0; k < 4; k++) sh.marks.push_back({k, dwg::Top, {-15, 15}, {k == 2 ? 21.2f : 15, 3}, {0, 0}});
    sh.revisions.push_back({"A", "First \"real\" one", "2026-12-24", "LE"});
    sh.style[dwg::Iso] = dwg::Shaded;
    const int first = doc.sheetAt;
    doc.addSheet();
    want(doc.sheetCount() == 2 && doc.sheetAt == 1 && doc.drawing.off[0], "a second, blank sheet");
    doc.drawing.views.push_back(base);
    doc.drawing.portrait = true;
    doc.drawing.paper = 1;
    Document back;
    std::string err;
    want(loadDocument(saveDocument(doc), back, err) && saveDocument(back) == saveDocument(doc) && back.sheetCount() == 2 && back.sheet(0).symbols.size() == 16 &&
         back.sheet(0).revisions.size() == 1 && back.drawing.views.size() == 1, "sheets kept in the file " + err);
    doc.openSheet(first);
    auto one = dwg::workOut(doc, 0, b, {}, "Plate"), two = dwg::workOut(doc, 1, b, {}, "Plate", &one->model);
    want(two->scene.l.paper.x == 297 && two->scene.l.paper.y == 420 && two->scene.l.has(4) && !two->scene.l.has(0) && two->scene.sheetNo == 2, "second sheet worked out");
    fs::path dir = fs::temp_directory_path();
    std::string pdf = (dir / "pcad-check-sheets.pdf").string(), dxf = (dir / "pcad-check-sheets.dxf").string(), csv = (dir / "pcad-check-sheets.csv").string(), text;
    want(dwg::writePdf(pdf, {one->scene, two->scene}).empty() && readFile(pdf, text) && text.find("/Count 2") != std::string::npos && text.find("/Subtype /Image") != std::string::npos, "PDF with two pages and a shaded view");
    size_t xref = text.rfind("startxref\n");  // every object lies where the table says
    want(xref != std::string::npos, "PDF table");
    if (xref != std::string::npos) {
        size_t at = std::stoul(text.substr(xref + 10));
        int n = std::atoi(text.c_str() + at + 7);
        const char* p = text.c_str() + text.find('\n', at + 5) + 21;
        bool right = n > 6;
        for (int i = 1; i < n; i++, p += 20) right &= text.compare(std::stoul(std::string(p, 10)), std::to_string(i).size() + 6, std::to_string(i) + " 0 obj") == 0;
        want(right, "PDF objects are where the table says");
    }
    want(dwg::writeDxf(dxf, one->scene).empty(), "DXF");
    want(dwg::writeCsv(csv, one->scene).empty() && readFile(csv, text) && text.find("\"A4\",\"65\",\"45\",\"6\"") != std::string::npos && text.find("\"First \"\"real\"\" one\"") != std::string::npos, "CSV: " + text);
    want(!dwg::writeCsv(csv, two->scene).empty(), "no table, no CSV");
    doc.removeSheet(0);
    want(doc.sheetCount() == 1 && doc.sheetAt == 0 && doc.drawing.portrait, "sheet removed");
    for (const std::string& f : {pdf, dxf, csv}) { std::error_code ec; fs::remove(f, ec); }
    bool ok = bad.empty();
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "drawing-tools", ok ? "views, dimensions, signs, tables, sheets; dimensions follow the part" : bad[0].c_str());
    for (size_t i = 1; i < bad.size(); i++) std::printf("     also: %s\n", bad[i].c_str());
    return ok ? 0 : 1;
}

// Broken views, inches, lines drawn by hand, dimensions that give way, and pictures
int checkDrawingMore() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    auto near = [](float a, float b) { return std::fabs(a - b) < 0.02f; };
    // A long bar with a hole near each end
    Document doc;
    {
        Feature sk;
        sk.id = doc.nextId++;
        sk.type = FeatureType::Sketch;
        sk.plane = topPlane();
        Shape r;
        r.id = 1; r.type = ShapeType::Rect; r.pos = {-200, -10}; r.w = 400; r.h = 20;
        sk.shapes.push_back(r);
        for (int k = 0; k < 2; k++) { Shape c; c.id = 2 + k; c.type = ShapeType::Circle; c.pos = {k ? 180.0f : -180.0f, 0}; c.diameter = 8; sk.shapes.push_back(c); }
        sk.nextShapeId = 4;
        doc.features.push_back(sk);
        Feature ex;
        ex.id = doc.nextId++;
        ex.type = FeatureType::Extrude;
        ex.sketchId = sk.id; ex.shapeId = 1; ex.distance = 10;
        doc.features.push_back(ex);
    }
    BuildResult b = buildModel(doc);
    DrawingSheet& sh = doc.drawing;
    dwg::Model m;
    dwg::refresh(m, b, {}, sh, true);
    const dwg::Layout whole = dwg::makeScene(doc, m, "Bar").l;
    sh.breaks.push_back({dwg::Front, false, {-120, 0}, {120, 0}, 4, 0, true});
    dwg::Layout l = dwg::makeScene(doc, m, "Bar").l;
    want(l.scale > whole.scale, "a broken view leaves room for a bigger scale");
    want(l.broken(dwg::Front) && l.broken(dwg::Top) && !l.broken(dwg::Side) && !l.broken(dwg::Iso), "the view in line is broken too, the others are not");
    want(near(l.box[dwg::Front].width, 160 * l.scale + 4), "160 mm left and the gap: " + std::to_string(l.box[dwg::Front].width));
    bool back = true;
    for (int v : {(int)dwg::Front, (int)dwg::Top}) for (float x = -230; x <= 230; x += 7) for (float y : {-3.0f, 4.0f}) back &= Vector2Distance(l.toView(v, l.toSheet(v, {x, y})), {x, y}) < 0.02f;
    want(back, "from the view to the sheet and back");
    want(l.gone(dwg::Top, {0, 0}) && !l.gone(dwg::Top, {180, 0}) && near(l.toSheet(dwg::Top, {180, 0}).x, l.toSheet(dwg::Front, {180, 0}).x), "the views stay lined up");
    const auto two = l.trim(dwg::Front, {{-200, 0}, {200, 0}});
    want(two.size() == 2 && near(two[1][0].x - two[0][1].x, 4), "an edge across the break becomes two pieces");
    want(l.pieces(dwg::Top, m.views[dwg::Top].lo, m.views[dwg::Top].hi).size() == 2, "two pieces");
    sh.breaks[0].along = false;
    want(!dwg::makeScene(doc, m, "").l.broken(dwg::Top), "only this view");
    sh.breaks[0].along = true;
    sh.breaks.push_back({dwg::Top, false, {100, 0}, {150, 0}, 4, 1, true});  // over the first one
    l = dwg::makeScene(doc, m, "").l;
    want(l.cuts[dwg::Front].size() == 2 && l.cuts[dwg::Front][0].to < l.cuts[dwg::Front][1].from, "breaks over each other are kept apart");
    sh.breaks.pop_back();
    DrawingSheet off = sh;  // a break past the end of the part, and one bigger than all of it
    off.breaks = {{dwg::Front, false, {500, 0}, {600, 0}, 4, 0, true}, {dwg::Front, true, {0, -500}, {0, 500}, 4, 0, true}};
    dwg::Layout odd = dwg::layoutSheet(off, m.views);
    want(odd.cuts[dwg::Front].size() == 1 && odd.box[dwg::Front].height > 0, "breaks beside the part do no harm");
    // It follows the part, turns with its view, and goes when the view does
    dwg::remember(sh, m);
    Document wide = doc;
    wide.features[0].shapes[0].pos.x = -300;
    wide.features[0].shapes[0].w = 600;
    BuildResult wb = buildModel(wide);
    dwg::Model wm;
    dwg::refresh(wm, wb, {}, wide.drawing, true);
    want(dwg::makeScene(wide, wm, "").l.broken(dwg::Front), "still broken when the part is longer");
    DrawingSheet turned;
    DrawingView base;
    base.kind = 2; base.parent = -1; base.orient = 0; base.pos = {150, 100};
    turned.views.push_back(base);
    turned.breaks.push_back({dwg::FirstExtra, false, {-120, 0}, {120, 0}, 4, 0, true});
    turned.shapes.push_back({1, dwg::FirstExtra, {{-10, 0}, {10, 5}}, 0, false});
    dwg::turnView(turned, dwg::FirstExtra);
    dwg::Model tm;
    dwg::refresh(tm, b, {}, turned, true);
    l = dwg::layoutSheet(turned, tm.views);
    want(l.cuts[dwg::FirstExtra].size() == 1 && l.cuts[dwg::FirstExtra][0].level && l.box[dwg::FirstExtra].height < 200 * l.viewScale(dwg::FirstExtra), "a break turns with its view");
    dwg::removeView(turned, dwg::FirstExtra);
    want(turned.breaks.empty() && turned.shapes.empty(), "taken away with its view");
    // Units
    DrawingDim d;
    d.b = {25, 0};
    want(dwg::dimText(d) == "25" && dwg::dimText(d, {1, -1}) == ".984" && dwg::dimText(d, {2, -1}) == "25 [.984]" && dwg::dimText(d, {3, -1}) == ".984 [25]", "units: " + dwg::dimText(d, {1, -1}) + " " + dwg::dimText(d, {2, -1}) + " " + dwg::dimText(d, {3, -1}));
    d.b.x = 50.8f;
    d.tol = 1;
    d.tolUp = 0.127f;
    want(dwg::dimText(d, {1, 2}) == "2.00 \xC2\xB1.005" && dwg::dimText(d, {0, 0}) == "51 \xC2\xB1" "0.127", "decimals: " + dwg::dimText(d, {1, 2}) + " " + dwg::dimText(d, {0, 0}));
    want(dwg::lengthText(0, {1, -1}) == "0" && dwg::lengthText(-12.7f, {1, -1}) == "-.500", "inches below one");
    d = {};
    d.view = dwg::Side; d.a = {-10, 0}; d.b = {10, 0}; d.offset = 8;
    const dwg::Measure plain = [](const std::string& s, float h) { return h > 3 ? (float)s.size() : 0.0f; };
    const float inside = dwg::dimShape(d, whole, plain).texts[0].at.x;
    d.prefix = std::string(20, 'x');
    const float beside = dwg::dimShape(d, whole, plain).texts[0].at.x, edge = whole.toSheet(dwg::Side, {10, 0}).x, other0 = whole.toSheet(dwg::Side, {-10, 0}).x;
    want(inside < std::max(edge, other0) && beside > std::max(edge, other0), "a number too long for its dimension stands beside it");
    d = {};
    d.kind = 5; d.a = {}; d.b = {10, 0}; d.c = {0, 5};
    want(dwg::dimText(d, {1, -1}) == "90\xC2\xB0", "an angle is an angle in inches too");
    // Lines by hand
    Vector2 c{};
    float r = 0, from = 0, to = 0;
    want(dwg::arcThrough({10, 0}, {-10, 0}, {0, 10}, c, r, from, to) && near(r, 10) && near(to - from, PI), "arc over the top");
    want(dwg::arcThrough({10, 0}, {-10, 0}, {0, -10}, c, r, from, to) && near(to - from, -PI), "arc underneath");
    want(!dwg::arcThrough({0, 0}, {10, 0}, {5, 0}, c, r, from, to), "no arc through a straight line");
    sh.shapes = {{0, -1, {{30, 30}, {60, 30}, {60, 50}}, 0, true}, {1, dwg::Top, {{150, -5}, {170, 5}}, 1, false}, {2, dwg::Top, {{-150, 0}, {-145, 0}}, 2, false}, {3, dwg::Front, {{-190, 2}, {-170, 2}, {-180, 8}}, 3, false}};
    l = dwg::makeScene(doc, m, "").l;
    want(dwg::shapeLines(sh.shapes[0], l)[0].size() == 4 && dwg::shapeEdges(sh, dwg::Top).size() == 4 && dwg::shapeCircles(sh, dwg::Top).size() == 1, "lines, rectangle and circle");
    DrawingDim onIt;
    onIt.view = dwg::Top; onIt.kind = 0; onIt.a = {150, -5}; onIt.b = {170, 5};
    DrawingDim round = onIt;
    round.kind = 3; round.a = {-150, 0}; round.b = {5, 8};
    sh.dims = {onIt, round};
    dwg::Scene sc = dwg::makeScene(doc, m, "Bar");
    want(!sc.loose[sc.autoCount] && !sc.loose[sc.autoCount + 1], "dimensions hold on to lines drawn by hand");
    // Dimensions that give way
    dwg::DimShape cut, other;
    cut.lines = {{{0, 0}, {20, 0}}};
    other.lines = {{{10, -5}, {10, 5}}, {{20, -5}, {20, 5}}, {{0, 0}, {0, 9}}};
    dwg::giveWay(cut, {&other});
    want(cut.lines.size() == 2 && near(cut.lines[0].second.x, 8.8f) && near(cut.lines[1].first.x, 11.2f) && near(cut.lines[1].second.x, 20), "a gap where a line crosses, none where it only touches");
    cut.lines = {{{0, 0}, {20, 0}}};
    other = {};
    other.texts.push_back({"25", {8, 1}, 3.5f, 0, 4, 0});
    dwg::giveWay(cut, {&other});
    want(cut.lines.size() == 2 && near(cut.lines[0].second.x, 7.4f) && near(cut.lines[1].first.x, 12.6f), "a gap round a number");
    sh.dims[0].gaps = true;
    // A picture
    Image img = GenImageColor(40, 20, RED);
    int size = 0;
    unsigned char* png = ExportImageToMemory(img, ".png", &size);
    DrawingPicture pic;
    if (png) pic.data = toBase64(std::string((const char*)png, size));
    MemFree(png);
    UnloadImage(img);
    pic.ext = ".png"; pic.pos = {30, 60}; pic.width = 50; pic.ratio = 0.5f; pic.frame = true;
    auto shade = dwg::pictureShade(pic);
    want(shade && shade->w == 40 && shade->h == 20 && shade->rgba[0] == RED.r, "a picture is read");
    want(dwg::pictureShade(pic) == shade, "...once");
    DrawingPicture broken = pic;
    broken.data = std::string("bm90IGEgcGljdHVyZQ==");
    want(!dwg::pictureShade(broken), "a broken picture is no picture");
    sh.pictures = {pic, pic, broken};
    sh.style[dwg::Front] = dwg::Shaded;
    sh.units = 2;
    sh.paper = 6;
    // All of it kept in the file, and on paper
    Document again;
    std::string err;
    want(loadDocument(saveDocument(doc), again, err) && saveDocument(again) == saveDocument(doc) && again.drawing.shapes.size() == 4 && again.drawing.breaks.size() == 1 && again.drawing.pictures.size() == 3, "kept in the file " + err);
    want(sameDocument(doc, again), "the same after opening it");
    again.drawing.pictures[1].data = std::string("AAAA");
    want(!sameDocument(doc, again), "another picture is a change");
    sc = dwg::makeScene(doc, m, "Bar");
    want(sc.l.paper.x > 431 && sc.l.paper.x < 432, "ANSI B");
    const fs::path dir = fs::temp_directory_path();
    const std::string pdf = (dir / "pcad-check-more.pdf").string(), dxf = (dir / "pcad-check-more.dxf").string();
    std::string text;
    want(dwg::writePdf(pdf, {sc}).empty() && readFile(pdf, text), "PDF");
    size_t images = 0, clips = 0;
    for (size_t at = 0; (at = text.find("/Subtype /Image", at)) != std::string::npos; at++) images++;
    for (size_t at = 0; (at = text.find(" re W n", at)) != std::string::npos; at++) clips++;
    want(images == 2 && clips == 2, "PDF: the picture once, the shaded view once in two pieces: " + std::to_string(images) + " " + std::to_string(clips));
    want(dwg::writeDxf(dxf, sc).empty() && readFile(dxf, text) && text.find("\nSKETCH\n") != std::string::npos, "DXF");
    for (const std::string& f : {pdf, dxf}) { std::error_code ec; fs::remove(f, ec); }
    const bool ok = bad.empty();
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "drawing-more", ok ? "broken views, inches, lines by hand, dimension breaks, pictures" : bad[0].c_str());
    for (size_t i = 1; i < bad.size(); i++) std::printf("     also: %s\n", bad[i].c_str());
    return ok ? 0 : 1;
}

// Drawings of assemblies: section and detail views, the parts list, balloons, tolerances and notes
int checkAssemblyDrawing() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    auto same = [](Vector3 a, Vector3 b) { return Vector3Distance(a, b) < 1e-4f; };
    auto areaOf = [](const std::vector<Polygon2>& loops) { double a = 0; for (const Polygon2& l : loops) a += signedArea(l); return std::fabs(a); };
    // Sections: the plate with the boss, cut upright through its middle
    Document doc = makeDemo(1);
    BuildResult b = buildModel(doc);
    DrawingSheet& sheet = doc.drawing;
    DrawingView cut;
    cut.parent = dwg::Top;
    cut.a = {0, -30};
    cut.b = {0, 30};
    cut.letter = dwg::nextLetter(sheet);
    sheet.views.push_back(cut);
    DrawingView detail;
    detail.kind = 1;
    detail.parent = dwg::FirstExtra;
    detail.b = {8, 0};
    detail.letter = dwg::nextLetter(sheet);
    dwg::Model m;
    dwg::buildViews(m, b, {}, false);
    dwg::buildExtraViews(m, b, {}, sheet);
    const dwg::ViewGeom sec = m.views[4];
    want(cut.letter == "A" && detail.letter == "B", "letters A and B");
    Vector2 size = Vector2Subtract(sec.hi, sec.lo);
    want(std::fabs(std::min(size.x, size.y) - 20) < 0.01f && std::fabs(std::max(size.x, size.y) - 60) < 0.01f, "section 60 x 20");
    double cutArea = sec.cut.size() == 1 ? areaOf(sec.cut[0].loops) : 0, plane = areaOf(sectionLoops(b, 0, 0));
    want(plane > 100 && std::fabs(cutArea - plane) < 0.01 * plane, "cut face " + std::to_string(cutArea) + " mm2, want " + std::to_string(plane));
    // looking down from the front view gives the top view the same way up; looking sideways keeps up as up
    dwg::Axes front, top, look;
    dwg::viewAxes(dwg::Front, front.u, front.v, front.dir);
    dwg::viewAxes(dwg::Top, top.u, top.v, top.dir);
    DrawingView down;
    down.a = {-10, 3};
    down.b = {10, 3};
    look = dwg::sectionAxes(front, down);
    want(same(look.u, top.u) && same(look.v, top.v) && same(look.dir, top.dir), "a section looking down is turned like the top view");
    DrawingView across;
    across.a = {0, 0};
    across.b = {0, 10};
    look = dwg::sectionAxes(front, across);
    want(same(look.v, {0, 1, 0}) && same(look.dir, {1, 0, 0}), "looking right, up stays up");
    across.flip = true;
    want(same(dwg::sectionAxes(front, across).dir, {-1, 0, 0}), "flipped: looking left");
    cut.a.x = cut.b.x = 500;  // past the part
    sheet.views[0] = cut;
    dwg::buildExtraViews(m, b, {}, sheet);
    want(m.views[4].empty && !dwg::makeScene(doc, m, "").l.has(4), "a cut that misses shows nothing");
    // Details: only what is inside the circle, twice the size
    cut.a.x = cut.b.x = 0;
    sheet.views[0] = cut;
    detail.a = Vector2Scale(Vector2Add(sec.lo, sec.hi), 0.5f);
    sheet.views.push_back(detail);
    dwg::buildExtraViews(m, b, {}, sheet);
    bool inside = !m.views[5].visible.empty();
    for (const auto& line : m.views[5].visible) for (Vector2 p : line) inside &= Vector2Distance(p, detail.a) < 8.001f;
    want(inside, "detail trimmed to its circle");
    dwg::Scene sc = dwg::makeScene(doc, m, "Plate");
    want(sc.l.has(5) && std::fabs(sc.l.viewScale(5) - 2 * sc.l.viewScale(4)) < 1e-4f, "detail twice as big");
    // Taking the section away takes its detail along, and leaves the rest pointing at the right views
    DrawingSheet gone = sheet;
    gone.views.push_back(cut);
    DrawingDim on6;
    on6.view = 6;
    gone.dims.push_back(on6);
    on6.view = 5;
    gone.dims.push_back(on6);
    dwg::removeView(gone, 4);
    want(gone.views.size() == 1 && gone.dims.size() == 1 && gone.dims[0].view == 4, "remove a view with what sits on it");
    // Tolerances
    DrawingDim d;
    d.b = {20, 0};
    d.tol = 1;
    d.tolUp = 0.05f;
    want(dwg::dimText(d) == "20 \xC2\xB1" "0.05", "plus-minus: " + dwg::dimText(d));
    d.tol = 2;
    d.tolUp = 0.021f;
    d.tolLo = 0;
    want(dwg::dimText(d) == "20 +0.021 / 0", "deviations: " + dwg::dimText(d));
    d.tol = 3;
    d.tolLo = -0.1f;
    want(dwg::dimText(d) == "20.021 / 19.9", "limits: " + dwg::dimText(d));
    // A tolerance on an automatic dimension stays on it when the part changes size
    DrawingDim edit;
    edit.key = "Front width";
    edit.tol = 1;
    sheet.autoEdits.push_back(edit);
    std::vector<dwg::ViewGeom> wide = m.views;
    wide[0].hi.x += 7;
    std::string texts;
    for (const DrawingDim& x : dwg::autoDimensions(sheet, wide)) texts += dwg::dimText(x) + ";";
    want(texts.find("97 \xC2\xB1" "0.1;") != std::string::npos, "tolerance follows the size: " + texts);

    // Equal parts: turned and moved is the same part, mirrored is not
    auto boxes = [](Matrix t, bool mirrored) {
        std::vector<Triangle3> out;
        const float at[3][6] = {{0, 0, 0, 30, 6, 5}, {0, 6, 0, 5, 12, 4}, {22, 0, 5, 4, 3, 9}};
        for (const float* q : at) {
            Vector3 c[8];
            for (int i = 0; i < 8; i++) {
                c[i] = {q[0] + (i & 1 ? q[3] : 0), q[1] + (i & 2 ? q[4] : 0), q[2] + (i & 4 ? q[5] : 0)};
                if (mirrored) c[i].x = -c[i].x;
                c[i] = Vector3Transform(c[i], t);
            }
            const int f[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4}, {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
            for (const int* k : f) out.push_back(mirrored ? Triangle3{c[k[0]], c[k[2]], c[k[1]], {}} : Triangle3{c[k[0]], c[k[1]], c[k[2]], {}});
        }
        return out;
    };
    Matrix turned = MatrixMultiply(MatrixRotateXYZ({0.7f, 1.9f, -0.4f}), MatrixTranslate(120, -40, 15));
    dwg::BodyShape one = dwg::bodyShape(1, boxes(MatrixIdentity(), false)), two = dwg::bodyShape(2, boxes(turned, false)), other = dwg::bodyShape(3, boxes(turned, true));
    want(std::fabs(one.volume - (30 * 6 * 5 + 5 * 12 * 4 + 4 * 3 * 9)) < 0.01, "volume of a body");
    want(dwg::sameShape(one, two), "a turned part is the same part");
    want(one.hand != 0 && !dwg::sameShape(one, other), "a mirrored part is another part");
    Document names;
    names.bodyNames = {{1, "Bolt 1"}, {2, "Bolt 2"}, {3, "Left arm"}};
    std::vector<dwg::PartItem> items = dwg::partItems(names, {one, two, other});
    want(items.size() == 2 && items[0].bodies.size() == 2 && items[0].name == "Bolt" && items[1].name == "Left arm", "parts list counts equal parts");

    // Nothing may be drawn across a cut face but its hatching, also with threads and knurls cut open
    BuildResult gb = buildModel(makeDemo(26));
    DrawingSheet gears;
    cut.parent = dwg::Top;
    gears.views.push_back(cut);
    dwg::Model gm;
    dwg::buildViews(gm, gb, {}, false);
    int stray = 0;
    size_t parts = 0;
    for (float y : {4.0f, 3.3f, 1.7f, 0.0f, -2.9f, 5.1f}) {
        gears.views[0].a = {-60, y};
        gears.views[0].b = {60, y};
        dwg::buildExtraViews(gm, gb, {}, gears);
        parts = std::max(parts, gm.views[4].cut.size());
        for (const auto& line : gm.views[4].visible)
            for (size_t i = 0; i + 1 < line.size(); i++) {
                Vector2 p = Vector2Lerp(line[i], line[i + 1], 0.5f);
                bool in = false;
                float edge = 1e9f;  // to the nearest outline of any part (the stud's thread reaches into the nut's)
                for (const dwg::CutFace& f : gm.views[4].cut) {
                    bool inThis = false;
                    for (const Polygon2& q : f.loops) {
                        if (pointInPolygon(p, q)) inThis = !inThis;
                        for (size_t k = 0; k < q.size(); k++) {
                            Vector2 a = q[k], ab = Vector2Subtract(q[(k + 1) % q.size()], a);
                            float t = std::clamp(Vector2DotProduct(Vector2Subtract(p, a), ab) / std::max(Vector2DotProduct(ab, ab), 1e-12f), 0.0f, 1.0f);
                            edge = std::min(edge, Vector2Distance(p, Vector2Add(a, Vector2Scale(ab, t))));
                        }
                    }
                    in |= inThis;
                }
                stray += in && edge > 0.05f;
            }
    }
    want(parts == 5 && stray == 0, "gearbox section: " + std::to_string(parts) + " cut parts (want 5), " + std::to_string(stray) + " stray lines on them");

    // A whole assembly: a line and a balloon for each part, nothing on top of each other
    Document arm = makeDemo(33);
    BuildResult ab = buildModel(arm);
    arm.drawing.partsList = arm.drawing.autoBalloons = arm.drawing.exploded = true;
    arm.drawing.partMaterials[2] = "PETG";
    arm.drawing.generalTol = 2;
    DrawingBalloon hand;
    hand.body = 3;
    hand.view = dwg::Front;
    hand.pos = {-40, -30};
    arm.drawing.balloons.push_back(hand);
    arm.drawing.notes.push_back({"Print flat|no support", dwg::Front, {0, 0}, {30, 30}});
    cut.parent = dwg::Front;
    cut.a = {-10, 20};
    cut.b = {10, 20};
    arm.drawing.views.push_back(cut);
    dwg::Model am;
    dwg::buildViews(am, ab, {}, true);
    dwg::buildExtraViews(am, ab, {}, arm.drawing);
    dwg::Scene as = dwg::makeScene(arm, am, "Robot arm");
    want(as.items.size() == 5 && as.items[0].name == "Base" && as.items[1].material == "PETG", "robot arm: 5 items");
    want(as.balloons.size() == 5, "a balloon on every item, found " + std::to_string(as.balloons.size()));
    int byHand = 0;
    for (size_t i = 0; i < as.balloons.size(); i++) {
        const dwg::Balloon& x = as.balloons[i];
        byHand += x.hand >= 0;
        want(CheckCollisionPointRec(x.centre, as.l.frame), "balloon on the sheet");
        for (size_t k = 0; k < i; k++) want(Vector2Distance(x.centre, as.balloons[k].centre) > 2 * dwg::kBalloonR, "balloons apart");
    }
    want(byHand == 1, "one balloon placed by hand");
    want(as.l.parts.y > as.l.frame.y && std::fabs(as.l.parts.y + as.l.parts.height - as.l.titleBlock.y) < 0.01f, "parts list stands on the title block");
    for (int v = 0; v < 4; v++) want(!CheckCollisionRecs(as.l.box[v], as.l.parts), "views clear of the parts list");
    want(am.views[4].cut.size() >= 1, "the arm is cut");
    dwg::buildViews(am, ab, {5}, false);
    want(dwg::partItems(arm, am.bodies).size() == 4, "a hidden body is not in the list");
    dwg::buildViews(am, ab, {}, true);
    dwg::buildExtraViews(am, ab, {}, arm.drawing);
    // saved and read back the same
    arm.drawing.dims.push_back(d);
    arm.drawing.autoEdits.push_back(edit);
    Document back;
    std::string err, text = saveDocument(arm);
    want(loadDocument(text, back, err) && saveDocument(back) == text, "saved and opened the same " + err);
    want(back.drawing.views.size() == 1 && back.drawing.notes.size() == 1 && back.drawing.balloons.size() == 1 && back.drawing.partsList, "views, notes and balloons kept");
    as = dwg::makeScene(arm, am, "Robot arm");
    std::string pdf = (fs::temp_directory_path() / "pcad-check-assembly.pdf").string(), dxf = (fs::temp_directory_path() / "pcad-check-assembly.dxf").string(), pt, dt;
    want(dwg::writePdf(pdf, {as}).empty() && dwg::writeDxf(dxf, as).empty() && readFile(pdf, pt) && readFile(dxf, dt), "write the files");
    for (const char* t : {"A-A", "Turntable", "PETG", "Print flat", "no support", "ISO 2768-m"})
        want(pt.find(t) != std::string::npos && dt.find(t) != std::string::npos, std::string(t) + " in PDF and DXF");
    want(dt.find("LINE\n8\nHATCH") != std::string::npos && dt.find("LINE\n8\nBALLOONS") != std::string::npos, "hatching and balloons on their own DXF layers");
    bool ok = bad.empty();
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "drawing-assembly", ok ? "sections, details, parts list, balloons, tolerances, notes" : bad[0].c_str());
    return ok ? 0 : 1;
}

// RENDER workspace: the material library and the scene saved in the design (the pictures need a window)
int checkRender() {
    std::vector<std::string> bad;
    auto want = [&](bool c, const char* what) { if (!c) bad.push_back(what); };
    std::set<std::string> names;
    for (int i = 0; i < rnd::kMaterialCount; i++) {
        const rnd::Material& m = rnd::kMaterials[i];
        names.insert(m.name);
        want(m.rough >= 0 && m.rough <= 1 && m.metal >= 0 && m.metal <= 1 && m.coat >= 0 && m.coat <= 1, "material values 0..1");
        want(rnd::findMaterial(m.name) == i, "find material by name");
    }
    want((int)names.size() == rnd::kMaterialCount, "material names unique");
    want(&rnd::material(-1) == &rnd::material(rnd::kDefaultMaterial) && &rnd::material(999) == &rnd::material(rnd::kDefaultMaterial), "unknown material = default");
    Color grey = {200, 200, 200, 255}, red = {200, 20, 20, 255};
    want(ColorIsEqual(rnd::shownColour(rnd::material(0), red, grey), red), "plastic takes the body colour");
    want(ColorIsEqual(rnd::shownColour(rnd::material(0), Color{0, 0, 0, 0}, grey), grey), "plastic without colour = grey");
    int chrome = rnd::findMaterial("Chrome");
    want(chrome >= 0 && ColorIsEqual(rnd::shownColour(rnd::material(chrome), red, grey), rnd::material(chrome).base), "metal keeps its colour");
    int w, h;
    rnd::sizeOf(4, 800, 600, w, h);
    want(w == 3840 && h == 2160, "4K size");
    rnd::sizeOf(0, 800, 600, w, h);
    want(w == 1600 && h == 1200, "view x2 size");
    want(rnd::samplesFor(0) < rnd::samplesFor(1) && rnd::samplesFor(1) < rnd::samplesFor(2), "quality steps");
    // saved in the design, materials by name
    Document doc = makeDemo(26), back;
    want(!doc.render.used(), "defaults not saved");
    doc.render.env = 2;
    doc.render.reflect = 2;
    doc.render.lightTurn = 123;
    doc.render.materials[1] = chrome;
    doc.render.materials[3] = rnd::findMaterial("Wood, oak");
    std::string err;
    want(loadDocument(saveDocument(doc), back, err), "load design with render settings");
    want(back.render.env == 2 && back.render.reflect == 2 && back.render.lightTurn == 123 && back.render.materials.size() == 2 &&
         back.render.materials[1] == chrome && back.render.materials[3] == rnd::findMaterial("Wood, oak"), "render settings saved");
    bool ok = bad.empty();
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "render", ok ? "materials, sizes, saved scene" : bad[0].c_str());
    return ok ? 0 : 1;
}

// The library folder: saving, projects, moving, deleting, and that links between files follow along
int checkLibrary() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const char* what) { if (!ok) bad.push_back(what); };
    fs::path dir = fs::temp_directory_path() / fs::u8path("pcad-check-bibliotek-\xC3\xA6\xC3\xB8\xC3\xA5");
    std::error_code ec;
    fs::remove_all(dir, ec);
    lib::Library l(dir.u8string());
    std::string err;
    lib::Moved mv;
    l.scan();
    want(l.models().empty() && l.projects().empty(), "a library that doesn't exist yet is empty");
    want(lib::checkName("Hj\xC3\xB8rne 2").empty() && !lib::checkName("a/b").empty() && !lib::checkName("con").empty() && !lib::checkName("").empty() && !lib::checkName("x.").empty(), "names");
    want(lib::sameName("\xC3\x86RLIG", "\xC3\xA6rlig") && lib::matches("Bl\xC3\x85 boks", "bl\xC3\xA5"), "capitals of ae oe aa");

    // a part, and an assembly that holds it as a component, both with a version
    want(l.createProject("Robot", err) && !l.createProject("robot", err), "project, same name refused");
    Document part = makeDemo(1);
    std::string partPath = l.modelPath("Hj\xC3\xB8rne", "Robot"), asmPath = l.modelPath("Arm", "Robot");
    want(lib::writeFile(partPath, saveDocument(part)), "save a model");
    Document whole;
    Feature f;
    f.id = whole.nextId++;
    f.type = FeatureType::Import;
    f.linkPath = partPath;
    f.linkRel = componentRelPath(partPath, asmPath);
    whole.features.push_back(f);
    whole.drawing.made = true;
    lib::writeFile(asmPath, saveDocument(whole));
    vc::Repo repo(vc::Repo::folderFor(partPath));
    repo.commit(saveDocument(part), "first", "tester", err);
    l.scan();
    want(l.projects().size() == 1 && l.projects()[0].models.size() == 2, "models in the project");
    want(l.model(asmPath) && l.model(asmPath)->drawing && l.model(partPath) && !l.model(partPath)->drawing, "which model has a drawing");
    std::string note = l.createNote("Robot", "Steps", err);
    lib::writeFile(note, "[[model:Hj\xC3\xB8rne]]\n![](<a.png>)\n");
    auto linkOf = [&](const std::string& p) {
        std::string s, e;
        Document d;
        if (!lib::readFile(p, s) || !loadDocument(s, d, e) || d.features.empty()) return std::string("?");
        return componentFile(d.features[0], p);
    };

    // rename: versions, the note and the assembly follow
    want(l.renameModel(partPath, "Kl\xC3\xB8r", mv, err) && mv.map(partPath) != partPath && lib::exists(mv.map(partPath)), "rename a model");
    partPath = mv.map(partPath);
    want(vc::Repo(vc::Repo::folderFor(partPath)).log().size() == 1, "versions follow a rename");
    std::string s;
    want(lib::readFile(note, s) && s.find("[[model:Kl\xC3\xB8r]]") != std::string::npos, "notes follow a rename");
    want(lib::samePath(linkOf(asmPath), partPath), "components follow a rename");
    want(!l.renameModel(partPath, "Arm", mv, err) && lib::exists(partPath), "a taken name is refused");
    // move out of the project, and rename the project
    want(l.moveModel(partPath, "", mv, err), "move a model");
    partPath = mv.map(partPath);
    want(l.loose().size() == 1 && lib::samePath(linkOf(asmPath), partPath), "components follow a move");
    want(l.renameProject("Robot", "Robotarm", mv, err), "rename a project");
    asmPath = mv.map(asmPath);
    want(l.project("Robotarm") && l.project("Robotarm")->docs.size() == 1 && lib::samePath(linkOf(asmPath), partPath), "components follow a project");
    if (!l.project("Robotarm")) {  // the rest needs it
        std::printf("%-26s FAILED:", "library");
        for (const std::string& b : bad) std::printf(" [%s]", b.c_str());
        std::printf(" (%s)\n", err.c_str());
        return (int)bad.size();
    }
    // copies get a free name and their own versions
    std::string copy = l.copyModel(partPath, "", err);
    want(lib::stem(copy) == "Kl\xC3\xB8r 2" && vc::Repo(vc::Repo::folderFor(copy)).log().size() == 1, "copy");
    // files: a second one with the same name gets a new one; renaming a picture changes the notes
    lib::writeFile((dir / "a.png").u8string(), "x");
    std::string pic = l.addFile("Robotarm", (dir / "a.png").u8string(), err), pic2 = l.addFile("Robotarm", (dir / "a.png").u8string(), err);
    want(lib::fileName(pic) == "a.png" && lib::fileName(pic2) == "a 2.png", "add files");
    for (const lib::Doc& d : std::vector<lib::Doc>(l.project("Robotarm")->docs))
        if (d.path == pic) want(l.renameDoc(d, "First print", mv, err), "rename a picture");
    want(lib::readFile(l.project("Robotarm")->docs[0].path, s) && s.find("![](<First print.png>)") != std::string::npos, "notes follow a renamed picture");

    // delete and restore, also when the name was taken meanwhile
    want(l.remove(partPath, "model", err) && !lib::exists(partPath) && l.trash().size() == 1, "delete a model");
    lib::writeFile(partPath, saveDocument(part));
    want(l.restore(l.trash()[0].id, err) && l.trash().empty() && l.loose().size() == 3, "restore under a free name");
    want(l.remove(l.project("Robotarm")->path, "project", err) && l.projects().empty(), "delete a project");
    want(l.restore(l.trash()[0].id, err) && l.project("Robotarm") && l.project("Robotarm")->docs.size() == 3, "restore a project");
    want(!l.remove(fs::temp_directory_path().u8string(), "project", err) && !l.removeForGood("..", err) && !l.restore("../..", err), "nothing outside the library");
    want(l.remove(partPath, "model", err) && l.removeForGood(l.trash()[0].id, err) && l.trash().empty(), "delete for good");
    // preview marks
    want(!lib::previewFresh(copy), "no preview yet");
    lib::writeInfo(copy, {10, 20, 30, 2, 1});
    lib::Info in;
    want(lib::previewFresh(copy) && lib::readInfo(copy, in) && in.y == 20 && in.bodies == 2 && in.joints == 1, "preview info");
    fs::remove_all(dir, ec);
    std::printf("%-26s %s", "library", bad.empty() ? "ok (save, move, rename, delete, restore, links)\n" : "FAILED:");
    for (const std::string& b : bad) std::printf(" [%s]", b.c_str());
    if (!bad.empty()) std::printf("\n");
    return (int)bad.size();
}

// Notes: Markdown there and back, and the editor
int checkNotes() {
    std::vector<std::string> bad;
    auto want = [&](bool ok, const char* what) { if (!ok) bad.push_back(what); };
    std::string md = "# Assembly\n\nPrint **all** *parts* and ***both***, 2 \\* 3\n- [x] Base\n- [ ] Arm\n- Bl\xC3\xA5 dot\n[[model:Robot arm]]\n[[drawing:Robot arm]]\n![](<First print.jpg>)\n## End\n";
    std::vector<note::Line> lines = note::parse(md);
    want(note::write(lines) == md, "Markdown there and back");
    want(lines.size() == 10 && lines[3].kind == note::Kind::Checked && lines[6].target == "Robot arm" && lines[8].kind == note::Kind::Picture, "kinds of lines");
    want(note::parse(note::write(note::parse("a * b\n\\# no heading\n** x"))) == note::parse("a * b\n\\# no heading\n** x"), "stars that mean nothing");
    // typing, with the shortcuts at the start of a line
    note::Editor e;
    for (const char* k : {"#", " ", "T", "i", "t", "l", "e"}) e.type(k);
    e.enter();
    for (const char* k : {"-", " ", "o", "n", "e"}) e.type(k);
    e.enter();
    e.type("two");
    e.enter();
    e.enter();  // an empty item ends the list
    e.type("bl\xC3\xA5");
    want(e.markdown() == "# Title\n- one\n- two\nbl\xC3\xA5\n", "typing a heading and a list");
    e.erase(false, false);
    want(e.markdown() == "# Title\n- one\n- two\nbl\n", "one letter is erased, not one byte");
    e.undo();
    e.undo();
    e.redo();
    want(e.markdown().find("two") != std::string::npos, "undo and redo");
    // bold with a space at its end is written so that Markdown understands it
    note::Editor b("one two three");
    b.place({0, 4});
    b.place({0, 8}, true);
    b.toggleStyle(note::Bold);
    want(b.markdown() == "one **two** three\n", "bold ends at a letter");
    b.selectAll();
    b.erase(true, false);
    want(b.markdown().empty(), "erase all");
    b.undo();
    want(b.markdown() == "one **two** three\n", "undo erase");
    note::Editor c("- [ ] a\nb");
    c.toggleCheck(0);
    c.place({1, 1});
    c.embed(note::Kind::Model, "Arm");
    want(c.markdown().rfind("- [x] a\nb\n[[model:Arm]]\n", 0) == 0, "tick and card");
    std::printf("%-26s %s", "notes", bad.empty() ? "ok (Markdown, typing, styles, undo)\n" : "FAILED:");
    for (const std::string& x : bad) std::printf(" [%s]", x.c_str());
    if (!bad.empty()) std::printf("\n");
    return (int)bad.size();
}

// Version history: save versions, branches, restore, and sync to a second folder (a stand-in for a server)
int checkVersionHistory() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const char* what) { if (!ok) bad.push_back(what); };
    want(vc::sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
    want(vc::sha256(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3", "sha256 1000a");
    fs::path dir = fs::temp_directory_path() / "pcad-check-history";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    std::string designPath = (dir / "part.pcad").string();
    vc::Repo repo(vc::Repo::folderFor(designPath));
    want(!repo.exists(), "no history yet");
    Document doc = makeDemo(1);
    std::string t1 = saveDocument(doc), err;
    std::string c1 = repo.commit(t1, "first", "tester", err);
    want(!c1.empty() && repo.exists() && repo.branch() == "main", "first version");
    bool same = false;
    want(repo.commit(t1, "again", "tester", err, &same) == c1 && same, "no version without changes");
    Document doc2 = doc;
    doc2.features.back().name = "Renamed";
    std::string t2 = saveDocument(doc2);
    std::string c2 = repo.commit(t2, "second", "tester", err);
    vc::Commit cm;
    want(repo.readCommit(c2, cm) && cm.parents.size() == 1 && cm.parents[0] == c1 && cm.changes.find("changed Renamed") != std::string::npos, "second version + changes");
    // a branch from the first version, with its own change
    want(repo.createBranch("Ny idé", c1).empty() && repo.switchBranch("Ny idé").empty(), "branch");
    want(repo.createBranch("ny IDé", c1).empty() == false, "same name refused");
    want(!repo.createBranch("a/b", c1).empty(), "bad name refused");
    Document doc3 = doc;
    doc3.features.pop_back();
    std::string c3 = repo.commit(saveDocument(doc3), "", "tester", err);
    want(repo.readCommit(c3, cm) && cm.parents[0] == c1 && cm.changes.find("removed") != std::string::npos, "version on branch");
    want(repo.log().size() == 2 && repo.log(repo.branchId("main")).size() == 2, "log per branch");
    want(repo.branches().size() == 2 && repo.branches()[0] == "main", "branch list");
    std::string back;
    Document loaded;
    want(repo.readDesign(c2, back) && back == t2 && loadDocument(back, loaded, err), "restore old version");
    // sync main to another folder, then into a fresh copy
    vc::FolderStore remote((dir / "remote").string());
    want(vc::push(repo, remote, "main") == vc::SyncResult::Done, "push");
    want(vc::push(repo, remote, "main") == vc::SyncResult::UpToDate, "push again");
    vc::Repo other((dir / "other-history").string());
    want(vc::pull(other, remote, "main") == vc::SyncResult::Done && other.headId() == c2 && other.readDesign(c1, back) && back == t1, "pull");
    other.commit(t1, "other side", "tester", err);  // both sides move on: refused, nothing lost
    repo.switchBranch("main");
    repo.commit(saveDocument(doc3), "this side", "tester", err);
    want(vc::push(repo, remote, "main") == vc::SyncResult::Done, "push 2");
    want(vc::push(other, remote, "main") == vc::SyncResult::Diverged, "diverged");
    want(repo.deleteBranch("main") != "" && repo.deleteBranch("Ny idé").empty() && repo.branches().size() == 1, "delete branch");
    // a damaged object reads as missing
    std::string obj = (fs::path(repo.store().folder()) / "objects" / c1.substr(0, 2) / c1.substr(2)).string();
    {
        std::fstream f(obj, std::ios::binary | std::ios::in | std::ios::out);
        f.seekg(20);
        char b = (char)f.get();
        f.seekp(20);
        f.put((char)(b ^ 0xFF));
    }
    want(!repo.readCommit(c1, cm), "damaged object noticed");
    fs::remove_all(dir, ec);
    std::printf("%s %-24s %s\n", bad.empty() ? "ok  " : "FAIL", "version-history", bad.empty() ? "" : bad[0].c_str());
    return bad.empty() ? 0 : 1;
}

}  // namespace

// Help while sketching: snapping, rules made while drawing, dimensions that only show, dragging several things, trims
int checkSketchAids() {
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    auto near2 = [](Vector2 a, Vector2 b) { return Vector2Distance(a, b) < 1e-2f; };
    auto line = [](int id, std::vector<Vector2> p) {
        Shape l; l.id = id; l.type = ShapeType::Polyline; l.pts = p; l.bulges.assign(p.size(), 0);
        return l;
    };
    auto rule = [](RuleType t, std::vector<SketchRef> refs, float v = 0) {
        SketchRule r; r.type = t; r.refs = refs; r.value = v;
        return r;
    };
    auto kind = [](const LineAim& a, RuleType t) {
        for (const SketchRule& r : a.rules) if (r.type == t) return true;
        return false;
    };
    Shape c; c.id = 2; c.type = ShapeType::Circle; c.pos = {50, 20}; c.diameter = 20;
    Feature sk; sk.type = FeatureType::Sketch; sk.plane = topPlane();
    sk.shapes = {line(1, {{0, 0}, {40, 0}}), c};
    // what the mouse snaps to
    want(snapToSketch(sk, {39.6f, 0.3f}, 1).kind == SnapHit::Point, "an end wins over the line");
    want(snapToSketch(sk, {20.3f, 0.3f}, 1).kind == SnapHit::Middle, "the middle of a line");
    want(snapToSketch(sk, {49.7f, 20.2f}, 1).kind == SnapHit::Centre || snapToSketch(sk, {49.7f, 20.2f}, 1).kind == SnapHit::Point, "the centre of a circle");
    SnapHit h = snapToSketch(sk, {50 + 7.3f, 20 + 7.0f}, 1);
    want(h.kind == SnapHit::Curve && std::fabs(Vector2Distance(h.pos, c.pos) - 10) < 1e-3f, "anywhere on a circle");
    want(snapToSketch(sk, {20, 10}, 1).kind == SnapHit::None, "nothing in empty space");
    {   // straight above the middle of a circle: it stays there when the circle moves
        Feature f = sk;
        Shape small = c; small.id = 3; small.pos = {50, 30}; small.diameter = 4;
        SnapHit top = snapToSketch(sk, {50.2f, 30.2f}, 1);
        f.shapes.push_back(small);
        want(top.kind == SnapHit::Quarter && joinShape(f, 3, {top}, {}) == 2, "tied to the top of a circle, two ways");
        // corners of the flat pieces that a round edge of the part is made of don't take over from the edge
        Feature part;
        part.type = FeatureType::Sketch; part.plane = topPlane();
        part.shapes = {c};
        part.shapes[0].id = kPartShape;
        part.shapes[0].link = {EdgeRef{}};
        SnapOptions o;
        for (int k = 0; k < 64; k++) o.corners.push_back({50 + 10 * std::cos(k * PI / 32), 20 + 10 * std::sin(k * PI / 32)});
        SnapHit on = snapToSketch(part, {50.1f, 30.1f}, 1, o);
        want(on.hasRef && on.kind == SnapHit::Quarter, "a round edge of the part holds on, not a corner in it");
    }
    // what a new line lines up with
    LineAim a = aimLine(sk, {{100, 100}}, {}, {130, 100.4f}, 1, 0, {});
    want(kind(a, RuleType::Horizontal) && std::fabs(a.to.y - 100) < 1e-4f, "a nearly flat line becomes flat");
    a = aimLine(sk, {{100, 100}, {120, 110}}, {0}, {115.1f, 120}, 1, 0, {});
    want(kind(a, RuleType::Perpendicular), "square to the line before it");
    // still short, with a grid of 1 mm: straight up from a start that isn't on the grid (10 pixels are 2.25 mm)
    a = aimLine(sk, {{100.4f, 100}}, {}, {100.85f, 105}, 2.25f, 1, {});
    want(kind(a, RuleType::Vertical) && std::fabs(a.to.x - 100.4f) < 1e-4f && std::fabs(a.to.y - 105) < 1e-4f, "a short line goes straight up, not to the next grid line");
    a = aimLine(sk, {{100.4f, 100}}, {}, {103, 100.4f}, 2.25f, 1, {});
    want(kind(a, RuleType::Horizontal) && std::fabs(a.to.y - 100) < 1e-4f, "a short line goes flat");
    a = aimLine(sk, {{100, 100}}, {}, {105, 101}, 2.25f, 1, {});
    want(a.rules.empty() && near2(a.to, {105, 101}), "one step up on purpose is not flat");
    // a line that starts at the end of another holds on to it
    {
        Feature f = sk;
        f.shapes.push_back(line(3, {{40, 0}, {40, 30}}));
        SnapHit at = snapToSketch(sk, {40, 0}, 1);
        want(joinShape(f, 3, {at}, {rule(RuleType::Vertical, {{kNewShape, RefKind::Line, 0}})}) == 2 && f.rules.size() == 2, "joined and upright");
        for (const SketchRule& r : f.rules) for (const SketchRef& e : r.refs) want(e.shape != kNewShape, "the new shape's number is filled in");
        want(connectedShapes(f, 1).size() == 2, "the two are one chain");
        solveSketchRules(f, 1, 1, {60, 5});
        want(near2(f.shapes[0].pts[1], f.shapes[2].pts[0]), "dragging one end takes the other along");
        // a rule that is so already, and one that can't be
        want(addSketchRule(f, rule(RuleType::Vertical, {{3, RefKind::Line, 0}})) == RuleFit::Redundant, "the same rule twice is seen");
        want(addSketchRule(f, rule(RuleType::Distance, {{3, RefKind::Line, 0}}, 30)) == RuleFit::Good, "a length is new");
        want(addSketchRule(f, rule(RuleType::Distance, {{3, RefKind::Line, 0}}, 35)) != RuleFit::Good, "a second length is not taken");
        // a dimension that only shows
        SketchRule d = rule(RuleType::Distance, {{1, RefKind::Line, 0}});
        d.driven = true;
        f.rules.push_back(d);
        Document doc;
        f.id = doc.nextId++;
        f.shapes[0].pts[0] = {f.shapes[0].pts[1].x - 24, f.shapes[0].pts[1].y};
        doc.features = {f};
        Document back;
        std::string err;
        want(loadDocument(saveDocument(doc), back, err) && back.features[0].rules.back().driven, "saved and opened again");
        applyParameters(back);
        want(std::fabs(back.features[0].rules.back().value - 24) < 1e-2f, "it measures, and doesn't steer");
    }
    // two lines on one line
    {
        Feature f = sk;
        f.shapes = {line(1, {{0, 0}, {40, 0}}), line(2, {{50, 4}, {80, 9}})};
        f.rules = {rule(RuleType::Fix, {{1, RefKind::Point, 0}}), rule(RuleType::Horizontal, {{1, RefKind::Line, 0}})};
        want(addSketchRule(f, rule(RuleType::Collinear, {{1, RefKind::Line, 0}, {2, RefKind::Line, 0}})) == RuleFit::Good, "collinear can be added");
        want(std::fabs(f.shapes[1].pts[0].y - f.shapes[0].pts[0].y) < 1e-3f && std::fabs(f.shapes[1].pts[1].y - f.shapes[0].pts[0].y) < 1e-3f, "collinear holds");
    }
    // where the number is put decides what is measured
    {
        Feature f = sk;
        f.shapes = {line(1, {{0, 0}, {30, 40}})};
        SketchRule r = rule(RuleType::Distance, {{1, RefKind::Point, 0}, {1, RefKind::Point, 1}});
        SketchRule flat = r, up = r, across = r;
        placeDimension(f, flat, {15, 60});
        placeDimension(f, up, {55, 20});
        placeDimension(f, across, {7, 28});
        want(std::fabs(ruleShown(f, flat) - 30) < 1e-3f, "number above: the width");
        want(std::fabs(ruleShown(f, up) - 40) < 1e-3f, "number beside: the height");
        want(std::fabs(ruleShown(f, across) - 50) < 1e-3f, "number next to the line: straight across");
        want(pictureOf(f, flat, 5).ok && near2(pictureOf(f, flat, 5).label, {15, 60}), "the number stays where it was put");
    }
    // dragging a side of a rectangle: only that side moves
    {
        Feature f = sk;
        f.shapes = {line(1, {{0, 0}, {40, 0}, {40, 20}, {0, 20}})};
        f.shapes[0].closed = true;
        auto L = [](int i) { return SketchRef{1, RefKind::Line, i}; };
        f.rules = {rule(RuleType::Horizontal, {L(0)}), rule(RuleType::Vertical, {L(1)}), rule(RuleType::Horizontal, {L(2)}), rule(RuleType::Vertical, {L(3)})};
        std::vector<SketchPull> pulls = {{{1, RefKind::Point, 1}, {55, 0}}, {{1, RefKind::Point, 2}, {55, 20}}, {{1, RefKind::Point, 0}, {0, 0}, true}, {{1, RefKind::Point, 3}, {0, 20}, true}};
        solveSketchRules(f, pulls);
        want(near2(f.shapes[0].pts[1], {55, 0}) && near2(f.shapes[0].pts[2], {55, 20}) && near2(f.shapes[0].pts[0], {0, 0}), "the side follows, the rest stays");
    }
    std::printf("%s %-24s", bad.empty() ? "ok  " : "FAIL", "sketch-aids");
    if (bad.empty()) std::printf(" snapping, rules while drawing, dimensions, dragging\n");
    else { std::printf("\n"); for (const std::string& b : bad) std::printf("       - %s\n", b.c_str()); }
    return bad.empty() ? 0 : 1;
}

// Sketch solver: rules between shapes (coincident, perpendicular, tangent, distances with formulas),
// dragging, degrees of freedom, conflicts, saving
int checkSketchSolver() {
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    auto line = [](int id, Vector2 a, Vector2 b) {
        Shape l; l.id = id; l.type = ShapeType::Polyline; l.pts = {a, b}; l.bulges = {0};
        return l;
    };
    auto P = [](int shape, int i) { return SketchRef{shape, RefKind::Point, i}; };
    auto L = [](int shape, int i) { return SketchRef{shape, RefKind::Line, i}; };
    auto rule = [](RuleType t, std::vector<SketchRef> refs, float v = 0, int flag = 0) {
        SketchRule r; r.type = t; r.refs = refs; r.value = v; r.flag = flag;
        return r;
    };
    // 1) a right triangle from three separate lines, drawn crooked
    {
        Document doc;
        Feature sk; sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane();
        sk.shapes = {line(1, {1, 2}, {28, 5}), line(2, {29, 4}, {33, 38}), line(3, {31, 41}, {-2, 1})};
        sk.rules = {rule(RuleType::Coincident, {P(1, 0), {0, RefKind::Origin, 0}}),
                    rule(RuleType::Coincident, {P(1, 1), P(2, 0)}), rule(RuleType::Coincident, {P(2, 1), P(3, 0)}),
                    rule(RuleType::Coincident, {P(3, 1), P(1, 0)}), rule(RuleType::Horizontal, {L(1, 0)}),
                    rule(RuleType::Perpendicular, {L(1, 0), L(2, 0)}), rule(RuleType::Distance, {L(1, 0)}, 30),
                    rule(RuleType::Distance, {L(2, 0)}, 40)};
        doc.params.push_back({"leg", "40", 0, ""});
        sk.rules.back().exprs["value"] = "leg";
        doc.features.push_back(sk);
        Document back;
        std::string err;
        want(loadDocument(saveDocument(doc), back, err) && back.features[0].rules.size() == 8 &&
             back.features[0].rules.back().exprs.count("value"), "rules saved and opened again");
        back.params[0].expr = "45";
        std::string perr = applyParameters(back);
        const Feature& f = back.features[0];
        float hyp = Vector2Distance(f.shapes[2].pts[0], f.shapes[2].pts[1]);
        want(perr.empty(), "triangle solves (" + perr + ")");
        want(std::fabs(hyp - std::sqrt(30.0f * 30 + 45 * 45)) < 0.01f, "hypotenuse " + std::to_string(hyp) + " (want 54.08)");
        want(Vector2Length(f.shapes[0].pts[0]) < 1e-3f, "first corner on the origin");
        SketchFreedom fr = sketchFreedom(f);
        want(fr.valid && fr.dof == 0 && fr.shapeFixed(1) && fr.shapeFixed(2) && fr.shapeFixed(3),
             "triangle fully constrained (dof " + std::to_string(fr.dof) + ")");
        // take the length off one leg: one degree of freedom comes back and those lines are free again
        Feature g = f;
        g.rules.pop_back();
        SketchFreedom fg = sketchFreedom(g);
        want(fg.dof == 1 && fg.shapeFixed(1) && !fg.shapeFixed(2), "one dof after removing a length (dof " + std::to_string(fg.dof) + ")");
    }
    // 2) a circle tangent to the X axis and to a vertical line, diameter from a formula
    {
        Document doc;
        doc.params.push_back({"d", "20", 0, ""});
        Feature sk; sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane();
        Shape c; c.id = 1; c.type = ShapeType::Circle; c.pos = {13, 7}; c.diameter = 9;
        sk.shapes = {c, line(2, {50, -10}, {50, 40})};
        sk.rules = {rule(RuleType::Tangent, {{0, RefKind::AxisX, 0}, {1, RefKind::Circle, 0}}, 0, 1),
                    rule(RuleType::Tangent, {L(2, 0), {1, RefKind::Circle, 0}}, 0, 1), rule(RuleType::Vertical, {L(2, 0)}),
                    rule(RuleType::Diameter, {{1, RefKind::Circle, 0}}, 9)};
        sk.rules.back().exprs["value"] = "d";
        doc.features.push_back(sk);
        applyParameters(doc);
        const Shape& r = doc.features[0].shapes[0];
        const Shape& l = doc.features[0].shapes[1];
        want(std::fabs(r.diameter - 20) < 1e-3f && std::fabs(r.pos.y - 10) < 1e-3f && std::fabs(std::fabs(l.pts[0].x - r.pos.x) - 10) < 1e-3f,
             "tangent circle at y " + std::to_string(r.pos.y) + ", d " + std::to_string(r.diameter));
    }
    // 3) a rectangle on the origin with two lengths: fully constrained, size follows the formula
    {
        Document doc;
        doc.params.push_back({"w", "40", 0, ""});
        Feature sk; sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane();
        Shape rc; rc.id = 1; rc.type = ShapeType::Rect; rc.pos = {3, 4}; rc.w = 10; rc.h = 10;
        sk.shapes = {rc};
        sk.rules = {rule(RuleType::Coincident, {P(1, 0), {0, RefKind::Origin, 0}}), rule(RuleType::Distance, {L(1, 0)}, 10),
                    rule(RuleType::Distance, {L(1, 1)}, 25)};
        sk.rules[1].exprs["value"] = "w";
        doc.features.push_back(sk);
        applyParameters(doc);
        const Shape& r = doc.features[0].shapes[0];
        SketchFreedom fr = sketchFreedom(doc.features[0]);
        want(std::fabs(r.w - 40) < 1e-3f && std::fabs(r.h - 25) < 1e-3f && Vector2Length(r.pos) < 1e-3f, "rectangle sized by rules");
        want(fr.dof == 0 && fr.shapeFixed(1), "rectangle fully constrained");
    }
    // 4) drag: a line hinged on the origin with a fixed length swings round to the mouse
    {
        Feature sk; sk.type = FeatureType::Sketch; sk.plane = topPlane();
        sk.shapes = {line(1, {0, 0}, {30, 0})};
        sk.rules = {rule(RuleType::Coincident, {P(1, 0), {0, RefKind::Origin, 0}}), rule(RuleType::Distance, {L(1, 0)}, 30)};
        solveSketchRules(sk, 1, 1, {0, 50});
        Vector2 e = sk.shapes[0].pts[1];
        want(std::fabs(Vector2Length(e) - 30) < 1e-3f && std::fabs(e.x) < 0.5f && e.y > 29, "drag swings the line (" + std::to_string(e.x) + ", " + std::to_string(e.y) + ")");
    }
    // 5) two lengths on one line can't both hold
    {
        Feature sk; sk.type = FeatureType::Sketch; sk.plane = topPlane();
        sk.shapes = {line(1, {0, 0}, {30, 0})};
        sk.rules = {rule(RuleType::Distance, {L(1, 0)}, 10), rule(RuleType::Distance, {L(1, 0)}, 20)};
        want(!solveSketchRules(sk), "conflicting lengths are reported");
    }
    std::printf("%s %-24s", bad.empty() ? "ok  " : "FAIL", "sketch-solver");
    if (bad.empty()) std::printf(" triangle, tangent circle, rectangle, drag, conflict\n");
    else { std::printf("\n"); for (const std::string& b : bad) std::printf("       - %s\n", b.c_str()); }
    return bad.empty() ? 0 : 1;
}

// Components: a design inserted into another one, linked. Same volume as the part itself; when the part's
// Variants (design table): switching sets the parameters and the part follows; saved with the design;
// the current variant is recognised; renaming a parameter renames its column.
int checkVariants() {
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    auto volumeOf = [](Document d) {
        applyParameters(d);
        double v = 0;
        for (const BodyStats& b : bodyStats(buildModel(d))) v += b.volume;
        return v;
    };
    Document doc = makeDemo(39);
    want(doc.variants.size() == 3 && currentVariant(doc) == 1, "demo 39 starts on variant M");
    double vm = volumeOf(doc);
    Document s = doc, l = doc;
    useVariant(s, 0);
    useVariant(l, 2);
    double vs = volumeOf(s), vl = volumeOf(l);
    want(currentVariant(s) == 0 && currentVariant(l) == 2, "switched variant recognised");
    want(vs > 1 && vs < vm && vm < vl, "S < M < L: " + std::to_string(vs) + " " + std::to_string(vm) + " " + std::to_string(vl));
    {
        Document t = s;
        std::string err = applyParameters(t);
        want(err.empty(), "variant S solves (" + err + ")");
    }
    Document back;
    std::string err;
    want(loadDocument(saveDocument(l), back, err) && back.variants.size() == 3 && back.variants[2].name == "L" &&
         back.variants[2].values.at("length") == "100" && currentVariant(back) == 2, "variants saved and opened again");
    // a parameter changed by hand: no variant matches until it is saved again
    back.params[0].expr = "77";
    want(currentVariant(back) == -1, "changed value matches no variant");
    back.variants.push_back(captureVariant(back, "Custom"));
    want(currentVariant(back) == 3 && back.variants[3].values.at("length") == "77", "captured variant");
    // a variant that leaves a parameter out keeps that parameter as it is
    Document part = doc;
    part.variants.push_back({"long", {{"length", "90"}}});
    useVariant(part, 3);
    want(part.params[0].expr == "90" && part.params[1].expr == "45", "partial variant only sets its own values");
    bool ok = bad.empty();
    std::string why;
    for (const std::string& b : bad) why += (why.empty() ? "" : "; ") + b;
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "variants", ok ? "S/M/L switch, save, match, capture, partial" : why.c_str());
    return ok ? 0 : 1;
}

// file changes the copy follows; a design that holds itself gives an error instead of looping.
int checkComponents() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    auto volumeOf = [](const Document& d) {
        double v = 0;
        for (const BodyStats& b : bodyStats(buildModel(d))) v += b.volume;
        return v;
    };
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / "pcad-component-check";
    fs::create_directories(dir / "parts", ec);
    std::string partFile = (dir / "parts" / "bracket.pcad").u8string();
    std::string asmFile = (dir / "assembly.pcad").u8string();
    auto write = [](const std::string& file, const Document& d) {
        std::ofstream(fs::u8path(file), std::ios::binary) << saveDocument(d);
    };
    Document part = makeDemo(1);
    applyParameters(part);
    double partVol = volumeOf(part);
    write(partFile, part);

    Document assy;
    Feature f;
    f.id = assy.nextId++; f.type = FeatureType::Import; f.name = "bracket"; f.meshPlace = false; f.body = 1;
    f.linkPath = partFile;
    f.linkRel = componentRelPath(partFile, asmFile);
    assy.features.push_back(f);
    std::string notes;
    int n = refreshComponents(assy, asmFile, false, notes);
    double v1 = volumeOf(assy);
    want(n == 1 && notes.empty(), "component built (" + notes + ")");
    want(f.linkRel == "parts/bracket.pcad", "relative path " + f.linkRel);
    want(std::fabs(v1 - partVol) < partVol * 1e-4, "same volume as the part: " + std::to_string(v1) + " vs " + std::to_string(partVol));

    // saved and opened again: the copy and the link come back
    Document back;
    std::string err;
    want(loadDocument(saveDocument(assy), back, err) && back.features[0].linkRel == f.linkRel &&
         std::fabs(volumeOf(back) - partVol) < partVol * 1e-4, "saved with its link and copy");
    n = refreshComponents(back, asmFile, false, notes);
    want(n == 0, "nothing to update when the file didn't change");

    // the part gets thicker: the assembly follows
    for (Feature& pf : part.features)
        if (pf.type == FeatureType::Extrude && !pf.cut) { pf.distance *= 2; break; }
    double partVol2 = volumeOf(part);
    write(partFile, part);
    fs::last_write_time(fs::u8path(partFile), fs::last_write_time(fs::u8path(partFile), ec) + std::chrono::seconds(5), ec);
    n = refreshComponents(back, asmFile, false, notes);
    double v2 = volumeOf(back);
    want(n == 1 && std::fabs(v2 - partVol2) < partVol2 * 1e-4 && std::fabs(partVol2 - partVol) > 1,
         "follows the changed part: " + std::to_string(v2) + " vs " + std::to_string(partVol2));

    // the folder moved: found again by the relative path
    fs::path moved = dir / "moved";
    fs::remove_all(moved, ec);
    fs::create_directories(moved / "parts", ec);
    fs::copy_file(fs::u8path(partFile), moved / "parts" / "bracket.pcad", ec);
    Document movedAsm = back;
    movedAsm.features[0].linkPath = "/nowhere/bracket.pcad";
    std::string found = componentFile(movedAsm.features[0], (moved / "assembly.pcad").u8string());
    want(fs::equivalent(fs::u8path(found), moved / "parts" / "bracket.pcad", ec) && found.find("/nowhere") == std::string::npos,
         "found by its relative path after the folder moved (" + found + ")");

    // a design that holds itself (through another one): an error, no endless loop
    Document loopA, loopB;
    Feature la = f; la.linkPath = (dir / "loopB.pcad").u8string(); la.linkRel = ""; loopA.features = {la};
    Feature lb = f; lb.linkPath = (dir / "loopA.pcad").u8string(); lb.linkRel = ""; loopB.features = {lb};
    write(la.linkPath, loopB);
    write(lb.linkPath, loopA);
    notes.clear();
    n = refreshComponents(loopA, lb.linkPath, true, notes);
    want(n == 0 && notes.find("itself") != std::string::npos, "design holding itself refused (" + notes + ")");

    // missing file: keeps the last copy and says so
    Document gone = back;
    gone.features[0].linkPath = (dir / "nothere.pcad").u8string();
    gone.features[0].linkRel = "";
    notes.clear();
    refreshComponents(gone, asmFile, true, notes);
    want(notes.find("can't find") != std::string::npos && !gone.features[0].meshTris.empty(), "missing file keeps the copy");
    fs::remove_all(dir, ec);

    bool ok = bad.empty();
    std::string why;
    for (const std::string& b : bad) why += (why.empty() ? "" : "; ") + b;
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", "components", ok ? "linked part, update, moved folder, loop, missing" : why.c_str());
    return ok ? 0 : 1;
}

void attachParentConsole();  // Console.cpp


// Sheet metal: with K-factor 0.5 bending keeps the volume, so a folded part weighs what its flat
// pattern does (area x thickness). Checks a flange, a bend along a line, a four-sided tray, the flat
// view and the flat-pattern DXF.
int checkSheetMetal() {
    int fails = 0;
    const float t = 2, R = 2;
    auto makeDoc = [&](float w, float h) {
        Document doc;
        Feature sk;
        sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = "Sketch1"; sk.plane = topPlane(); sk.planeName = "Top";
        sk.shapes = {makeRect(1, {0, 0}, w, h)};
        sk.nextShapeId = 2;
        doc.features.push_back(sk);
        Feature sm;
        sm.id = doc.nextId++; sm.type = FeatureType::SheetMetal; sm.name = "Sheet1"; sm.sketchId = sk.id; sm.shapeId = 1;
        sm.sheetThickness = t; sm.bendRadius = R; sm.kFactor = 0.5f;
        doc.features.push_back(sm);
        return doc;
    };
    // the outline segment whose middle is nearest p
    auto edgeNear = [](const Document& doc, int sheetId, Vector2 p) {
        sheet::Layout L;
        std::string err;
        int best = -1;
        float bd = 1e9f;
        if (!sheet::layout(doc, sheetId, L, err)) return -1;
        for (const sheet::Edge& e : L.edges) {
            float d = Vector2Distance(Vector2Scale(Vector2Add(e.a, e.b), 0.5f), p);
            if (e.owner == 0 && d < bd) { bd = d; best = e.seg; }
        }
        return best;
    };
    auto flange = [&](Document& doc, int sheetId, int seg, float length) {
        Feature f;
        f.id = doc.nextId++; f.type = FeatureType::Flange; f.name = "Flange" + std::to_string(f.id); f.sourceId = sheetId;
        f.edgeOwner = 0; f.edgeSeg = seg; f.distance = length; f.angle = 90;
        doc.features.push_back(f);
    };
    auto report = [&](bool ok, const char* name, const std::string& text, const Stats& st) {
        std::printf("%s %-24s %s%s\n", ok ? "ok  " : "FAIL", name, text.c_str(), st.errors.empty() ? "" : (" - " + st.errors[0]).c_str());
        fails += ok ? 0 : 1;
    };
    char buf[200];
    float W = sheet::bendAllowance(90, R, 0.5f, t);
    {   // one flange, 20 long, on the long side at y = 0 of a 60 x 40 plate
        Document doc = makeDoc(60, 40);
        int sheetId = doc.features[1].id;
        flange(doc, sheetId, edgeNear(doc, sheetId, {30, 0}), 20);
        Stats st = measure(doc);
        BuildResult r = buildModel(doc);
        double want = (60 * 40 + 60 * (W + 20)) * t;
        float hgt = r.boundsMax.y - r.boundsMin.y;
        bool ok = st.errors.empty() && st.openEdges == 0 && std::fabs(st.volume - want) < want * 0.003 && std::fabs(hgt - (t + R + 20)) < 0.01f;
        std::snprintf(buf, sizeof buf, "%.1f mm3, %.2f mm tall (want %.1f, %.2f)", st.volume, hgt, want, t + R + 20);
        report(ok, "sheet-flange", buf, st);
        // flat view: the flat pattern, area x thickness, flat on the ground
        doc.features[1].sheetFlat = true;
        Stats fl = measure(doc);
        BuildResult rf = buildModel(doc);
        float fh = rf.boundsMax.y - rf.boundsMin.y;
        ok = fl.errors.empty() && fl.openEdges == 0 && std::fabs(fl.volume - want) < want * 1e-4 && std::fabs(fh - t) < 1e-3f;
        std::snprintf(buf, sizeof buf, "%.1f mm3, %.2f mm tall (want %.1f, %.1f)", fl.volume, fh, want, t);
        report(ok, "sheet-unfold", buf, fl);
        // the flat-pattern DXF reads back as one closed outline of the same area
        sheet::Layout L;
        std::string err;
        sheet::layout(doc, sheetId, L, err);
        std::string dxf = sheet::flatDxf(L);
        std::vector<Shape> back;
        bool read = readDxf(dxf, back, err);
        float area = 0;
        int closed = 0;
        for (const Shape& s : back)
            if (shapeClosed(s)) { closed++; area += std::fabs(signedArea(shapeOutline(s))); }
        double wantA = 60 * 40 + 60 * (W + 20);
        ok = read && closed == 1 && std::fabs(area - wantA) < wantA * 1e-4 && L.bendLines.size() == 1 && dxf.find("UP 90 R2") != std::string::npos;
        std::snprintf(buf, sizeof buf, "%d outline(s), %.1f mm2, %zu bend line(s) (want 1, %.1f, 1)", closed, area, L.bendLines.size(), wantA);
        report(ok, "sheet-flat-dxf", buf, Stats{});
    }
    {   // a bend along a line 30 mm from the end of a 100 x 40 plate: the short end folds up
        Document doc = makeDoc(100, 40);
        int sheetId = doc.features[1].id;
        Shape ln;
        ln.id = doc.features[0].nextShapeId++; ln.pts = {{30, -5}, {30, 45}};
        doc.features[0].shapes.push_back(ln);
        Feature b;
        b.id = doc.nextId++; b.type = FeatureType::Bend; b.name = "Bend1"; b.sourceId = sheetId; b.sketchId = doc.features[0].id; b.shapeId = ln.id; b.angle = 90;
        doc.features.push_back(b);
        Stats st = measure(doc);
        BuildResult r = buildModel(doc);
        double want = 100 * 40 * t;
        float hgt = r.boundsMax.y - r.boundsMin.y, wid = r.boundsMax.x - r.boundsMin.x;
        float wantH = t + R + 30 - W / 2, wantW = 100 - 30 - W / 2 + R + t;
        bool ok = st.errors.empty() && st.openEdges == 0 && std::fabs(st.volume - want) < want * 0.003 && std::fabs(hgt - wantH) < 0.01f && std::fabs(wid - wantW) < 0.01f;
        std::snprintf(buf, sizeof buf, "%.1f mm3, %.2f x %.2f mm (want %.1f, %.2f x %.2f)", st.volume, wid, hgt, want, wantW, wantH);
        report(ok, "sheet-bend-line", buf, st);
    }
    {   // a tray: flanges on all four sides of a 50 x 50 plate, then a lip on one flange's tip
        Document doc = makeDoc(50, 50);
        int sheetId = doc.features[1].id;
        for (Vector2 p : {Vector2{25, 0}, Vector2{50, 25}, Vector2{25, 50}, Vector2{0, 25}}) flange(doc, sheetId, edgeNear(doc, sheetId, p), 15);
        Feature lip;
        lip.id = doc.nextId++; lip.type = FeatureType::Flange; lip.name = "Lip"; lip.sourceId = sheetId;
        lip.edgeOwner = doc.features[2].id; lip.edgeSeg = 0; lip.distance = 8; lip.angle = 90;
        doc.features.push_back(lip);
        Stats st = measure(doc);
        double want = (50 * 50 + 4 * 50 * (W + 15) + 50 * (W + 8)) * t;
        bool ok = st.errors.empty() && st.openEdges == 0 && st.bodies == 1 && std::fabs(st.volume - want) < want * 0.003;
        std::snprintf(buf, sizeof buf, "%.1f mm3 (want %.1f)", st.volume, want);
        report(ok, "sheet-tray", buf, st);
        // saved and opened again it is the same part
        Document back;
        std::string lerr;
        bool loaded = loadDocument(saveDocument(doc), back, lerr);
        Stats sb = loaded ? measure(back) : Stats{};
        ok = loaded && std::fabs(sb.volume - st.volume) < 1e-3;
        std::snprintf(buf, sizeof buf, "%.1f mm3 after save + open (want %.1f)", sb.volume, st.volume);
        report(ok, "sheet-save-open", buf, sb);
        // a fifth flange on an edge that has one already is refused
        flange(doc, sheetId, edgeNear(doc, sheetId, {25, 0}), 10);
        BuildResult r = buildModel(doc);
        ok = !r.errors.back().empty();
        report(ok, "sheet-edge-taken", ok ? "refused: " + r.errors.back() : std::string("not refused"), Stats{});
    }
    return fails;
}

// The program's own files move out of the folder the exe is in (often Downloads), and nobody else's do.
int checkOwnFiles() {
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    auto want = [&](bool ok, const std::string& what) { if (!ok) bad.push_back(what); };
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / fs::u8path("pcad-own-files \xC3\xA6\xC3\xB8");  // æø, as in a user name
    fs::remove_all(dir, ec);
    auto put = [&](const char* folder, const char* name, const std::string& text) { lib::writeFile((dir / folder / name).u8string(), text); };
    auto get = [&](const char* folder, const char* name) {
        std::string s;
        return lib::readFile((dir / folder / name).u8string(), s) ? s : std::string("(none)");
    };
    std::string from = (dir / "old").u8string(), to = (dir / "new").u8string();
    const std::string design = saveDocument(makeDemo(1)), dead = "C:/a/Box.pcad\n999999999 1\n";

    // what an older version left behind
    put("old", "settings.txt", "autosave 2\ngrid 1\norbit 1.5\n");
    put("old", "theme.txt", "1\n");
    put("old", "uisize.txt", "125\n");
    put("old", "recent.txt", "C:/a/Box.pcad\nC:/b/Lid 2.PCAD\n");
    put("old", "autosave.pcad", design);
    put("old", "autosave-name.txt", dead);
    put("old", "autosave-2.pcad", design + " ");
    put("old", "autosave-2-name.txt", "\n" + runningMark() + "x\n");
    put("old", "skiltgreie.stl", "solid");
    put("new", "autosave.pcad", "unsaved work of this version");
    files::moveOwnFiles(from, to);
    want(get("new", "settings.txt") == "autosave 2\ngrid 1\norbit 1.5\n" && get("new", "theme.txt") == "1\n" && get("new", "uisize.txt") == "125\n", "settings moved");
    want(get("new", "recent.txt").find("Lid 2") != std::string::npos, "recent list moved");
    want(get("new", "autosave.pcad") == "unsaved work of this version", "an autosave there already is kept");
    want(get("new", "autosave-2.pcad") == design && get("new", "autosave-2-name.txt") == dead, "autosave moved with its name");
    want(get("new", "autosave-3.pcad") == design + " ", "second autosave moved");
    int left = 0;
    for (auto it = fs::directory_iterator(dir / "old", ec); !ec && it != fs::directory_iterator(); it.increment(ec)) left++;
    want(left == 1 && get("old", "skiltgreie.stl") == "solid", "only the export is left: " + std::to_string(left));

    // other people's files with the same names stay, and settings here already win
    put("old", "settings.txt", "volume=11\n");
    put("old", "recent.txt", "milk\nbread\n");
    put("old", "theme.txt", "dark\n");
    put("old", "github-token.txt", "my notes\n");
    put("old", "autosave.pcad", "something else");
    put("old", "uisize.txt", "200\n");
    files::moveOwnFiles(from, to);
    want(get("old", "settings.txt") == "volume=11\n" && get("old", "recent.txt") == "milk\nbread\n" && get("old", "theme.txt") == "dark\n" &&
         get("old", "github-token.txt") == "my notes\n" && get("old", "autosave.pcad") == "something else", "other files stay");
    want(get("new", "uisize.txt") == "125\n" && get("old", "uisize.txt") == "(none)", "the newer setting wins");
    want(files::moveOwnFiles(to, to) == 0 && get("new", "theme.txt") == "1\n", "same folder: nothing happens");

    // suggested file names
    std::string s = files::suggest(to, "Lid 1/2: a?.stl");
    want(fs::u8path(s).filename().u8string() == "Lid 1_2_ a_.stl" && lib::samePath(fs::u8path(s).parent_path().u8string(), to), "suggested name " + s);
    fs::remove_all(dir, ec);
    std::printf("%s own-files\n", bad.empty() ? "ok  " : "FAIL");
    for (const std::string& b : bad) std::printf("       - %s\n", b.c_str());
    return bad.empty() ? 0 : 1;
}

int runCheck(int argc, char** argv) {
    bool check = false, update = false;
    std::string expectedPath = "tests/expected.txt", only;
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--check")) check = true;
        else if (!std::strcmp(argv[i], "--update")) update = true;
        else if (!std::strcmp(argv[i], "--expected") && i + 1 < argc) expectedPath = argv[++i];
        else if (!std::strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else if (argv[i][0] != '-') files.push_back(argv[i]);
    }
    if (!check) return -1;
    attachParentConsole();
    for (int i = 1; i + 2 < argc; i++)
        if (!std::strcmp(argv[i], "--fuzz")) return checkDamagedFiles((unsigned)std::atoi(argv[i + 1]), std::atoi(argv[i + 2]), true);
    if ((only == "edits" || only == "time" || only == "size") && !files.empty()) {  // every change there is to these designs (demo12 = a built-in one)
        int failed = 0;
        for (const std::string& f : files) {
            std::string text, err;
            Document d;
            if (f.rfind("demo", 0) == 0) d = makeDemo(std::atoi(f.c_str() + 4));
            else if (f.rfind("steps", 0) == 0) d = longTimeline(std::atoi(f.c_str() + 5));  // a made-up one with that many
            else if (!readFile(f, text) || !loadDocument(text, d, err)) { std::printf("could not open %s: %s\n", f.c_str(), err.c_str()); failed++; continue; }
            failed += (only == "time" ? timeEdits : only == "size" ? sizeOf : checkEditsOf)(f.substr(f.find_last_of("/\\") + 1), d);
        }
        return failed ? 1 : 0;
    }
    if (only == "sweep") {  // pull, push, delete or round everything on these designs, one at a time
        std::string what;
        int failed = 0;
        for (const std::string& f : files) {
            if (f == "pull" || f == "push" || f == "delete" || f == "round" || f.rfind("near:", 0) == 0) { what += f + " "; continue; }
            std::string text, err;
            Document d;
            if (f.rfind("demo", 0) == 0) d = makeDemo(std::atoi(f.c_str() + 4));
            else if (!readFile(f, text) || !loadDocument(text, d, err)) { std::printf("could not open %s: %s\n", f.c_str(), err.c_str()); failed++; continue; }
            failed += sweepPart(f.substr(f.find_last_of("/\\") + 1), d, what);
        }
        return failed ? 1 : 0;
    }
    if (only == "import" && !files.empty()) {  // these mesh files: how well can they be changed?
        int failed = 0;
        for (const std::string& f : files) failed += tryMeshFile(f);
        return failed ? 1 : 0;
    }
    if (!only.empty()) {  // one group of checks, while working on what it is about
        const std::map<std::string, int (*)()> groups = {{"refs", checkFaceRefs}, {"edits", checkEdits}, {"faces", checkFaces}, {"mend", checkMend}, {"together", checkTogether}, {"solids", checkSolids}, {"construct", checkConstruct}, {"tools", checkTools}, {"print", checkPrint},
                                                         {"assembly", checkAssembly}, {"joints", checkJoints}, {"mechanisms", checkMechanisms}, {"studies", checkStudies}, {"parts", checkParts}, {"loads", checkLoads}, {"render", checkRenderScene}, {"speed", checkSpeed},
                                                         {"sketch", [] { return checkSketchSolver() + checkSketchAids() + checkSketchLines() + checkSketchAuto(); }}, {"drawing", [] { return checkWorkshop() + checkDrawn(); }}, {"sheet", checkSheet}, {"params", checkParams}, {"import", checkImport}, {"skin", checkSkin}, {"damaged", [] { return checkDamagedFiles(); }}};
        auto it = groups.find(only);
        if (it == groups.end()) { std::printf("--only: refs, edits, faces, mend, together, solids, construct, tools, print, assembly, joints, mechanisms, studies, parts, loads, render, speed, sketch, drawing, sheet, params, import, skin or damaged\n"); return 1; }
        const int failed = it->second();
        std::printf("%d failed\n", failed);
        return failed ? 1 : 0;
    }

    // expected.txt: one "name volume" per line; '#' starts a comment
    std::map<std::string, double> expected;
    {
        std::string text;
        if (readFile(expectedPath, text)) {
            std::istringstream in(text);
            std::string line;
            while (std::getline(in, line)) {
                if (line.empty() || line[0] == '#') continue;
                std::istringstream ls(line);
                std::string name;
                double v;
                if (ls >> name >> v) expected[name] = v;
            }
        } else if (!update) {
            std::printf("note: %s not found, volumes are not compared\n", expectedPath.c_str());
        }
    }

    std::vector<std::pair<std::string, Document>> parts;
    for (int n = 1; n <= kDemoCount; n++) parts.push_back({"demo" + std::to_string(n), makeDemo(n)});
    int failures = 0;
    for (const std::string& f : files) {
        std::string text, err;
        Document d;
        std::string name = f.substr(f.find_last_of("/\\") + 1);
        if (!readFile(f, text) || !loadDocument(text, d, err)) {
            std::printf("FAIL %-24s could not open: %s\n", name.c_str(), err.empty() ? "no such file" : err.c_str());
            failures++;
            continue;
        }
        parts.push_back({name, d});
    }

    std::ostringstream newExpected;
    newExpected << "# Volumes (mm^3) of the parts checked by `ParametricCAD --check`.\n"
                   "# Made by `ParametricCAD --check --update`; re-run that when a change is meant to alter a part.\n";
    for (auto& [name, doc] : parts) {
        Stats st = measure(doc);
        std::vector<std::string> problems = st.errors;
        if (st.tris == 0) problems.push_back("the part is empty");
        if (st.openEdges) problems.push_back(std::to_string(st.openEdges) + " open edges (not watertight)");
        {  // save and open again: the file must give the same part
            Document again;
            std::string err;
            if (!loadDocument(saveDocument(doc), again, err)) problems.push_back("could not open its own saved file: " + err);
            else if (std::fabs(measure(again).volume - st.volume) > 1e-3 * std::max(1.0, std::fabs(st.volume)))
                problems.push_back("saving and opening again changes the part");
        }
        auto it = expected.find(name);
        if (!update && it != expected.end()) {
            double tol = std::max(0.5, std::fabs(it->second) * 0.005);
            if (std::fabs(st.volume - it->second) > tol) {
                char buf[128];
                std::snprintf(buf, sizeof buf, "volume %.1f, expected %.1f", st.volume, it->second);
                problems.push_back(buf);
            }
        }
        std::printf("%s %-24s %2d bodies %8zu triangles %12.1f mm3\n", problems.empty() ? "ok  " : "FAIL",
                    name.c_str(), st.bodies, st.tris, st.volume);
        for (const std::string& p : problems) std::printf("       - %s\n", p.c_str());
        if (st.touchingEdges) std::printf("       note: %d edges where two pieces touch\n", st.touchingEdges);
        if (!problems.empty()) failures++;
        char line[160];
        std::snprintf(line, sizeof line, "%s %.2f\n", name.c_str(), st.volume);
        newExpected << line;
    }
    if (update) {
        std::ofstream out(expectedPath, std::ios::binary);
        out << newExpected.str();
        std::printf("wrote %s\n", expectedPath.c_str());
    }
    failures += checkOwnFiles();
    failures += checkJointFollows();
    failures += checkFaceRefs();
    failures += checkEdits();
    failures += checkFaces();
    failures += checkSolids();
    failures += checkImport();
    failures += checkSkin();
    failures += checkMend();
    failures += checkTogether();
    failures += checkWorkshop();
    failures += checkDrawn();
    failures += checkStress();
    failures += checkSketchFollows();
    failures += checkJointMotion();
    failures += checkHingeMotion();
    failures += checkMotionExamples();
    failures += checkAsBuilt();
    failures += checkInterference();
    failures += checkMeshImport();
    failures += checkStep();
    failures += checkSplitScale();
    failures += checkOverhang();
    failures += checkCurvedFillet();
    failures += checkLayFlat();
    failures += checkPressPull();
    failures += checkRegionsAndTrim();
    failures += checkCoil();
    failures += checkDxf();
    failures += checkExtend();
    failures += checkHoneycomb();
    failures += checkRib();
    failures += checkHolePresets();
    failures += checkJoinFillet();
    failures += checkCanvas();
    failures += checkCircle3();
    failures += checkThinExtrude();
    failures += checkEllipse();
    failures += checkPrimitives();
    failures += checkPathPattern();
    failures += checkScaleShape();
    failures += checkSectionLoops();
    failures += checkBodyNames();
    failures += checkGaps();
    failures += checkLithophane();
    failures += checkGear();
    failures += checkCentreOfMass();
    failures += checkTextOnCurve();
    failures += checkGridPattern();
    failures += checkEnclosure();
    failures += checkTwist();
    failures += checkAngleRule();
    failures += checkSketchSolver();
    failures += checkSketchAids();
    failures += checkSketchLines();
    failures += checkSketchAuto();
    failures += checkComponents();
    failures += checkVariants();
    failures += checkEndScale();
    failures += checkWrap();
    failures += checkStar();
    failures += checkRevolveLine();
    failures += checkSweepTwist();
    failures += checkKnurl();
    failures += checkLoftMany();
    failures += checkPipe();
    failures += checkSnapHook();
    failures += checkPrintLayout();
    failures += checkHull();
    failures += checkTrace();
    failures += checkBestWayUp();
    failures += checkLineWall();
    failures += checkGearShape();
    failures += checkMoveCopy();
    failures += checkHinge();
    failures += checkWallThickness();
    failures += checkVoronoi();
    failures += checkTube();
    failures += checkTilt();
    failures += checkFonts();
    failures += checkSuppress();
    failures += checkAllEdges();
    failures += checkVersionHistory();
    failures += checkLibrary();
    failures += checkNotes();
    failures += checkUpdater();
    failures += checkDrawing();
    failures += checkAssemblyDrawing();
    failures += checkDrawingTools();
    failures += checkDrawingMore();
    failures += checkRender();
    failures += checkRenderScene();
    failures += checkSheetMetal();
    failures += checkSpeed();
    failures += checkAssembly();
    failures += checkJoints();
    failures += checkMechanisms();
    failures += checkConstruct();
    failures += checkTools();
    failures += checkSheet();
    failures += checkParams();
    failures += checkPrint();
    failures += checkStudies();
    failures += checkParts();
    failures += checkDamagedFiles();
    failures += checkLoads();
    std::printf("%d of %zu parts failed\n", failures, parts.size());
    return failures ? 1 : 0;
}
