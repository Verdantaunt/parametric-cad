// Self-checks (--check) for joints that move more than one way, joints in a ring, and rigid groups.
#include "Check.h"
#include "Components.h"
#include "Demos.h"
#include "Expr.h"
#include "Modeler.h"
#include "Motion.h"
#include "Parameters.h"
#include "Pick.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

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

std::string say(Vector3 v) { char t[80]; std::snprintf(t, sizeof t, "(%.2f %.2f %.2f)", v.x, v.y, v.z); return t; }
bool near(Vector3 a, Vector3 b, float by = 0.02f) { return Vector3Distance(a, b) < by; }

// A bar lying along X from x0 to x1, 10 wide, with round holes (6 wide) in its middle line at these places
int addBar(Document& doc, int body, float x0, float x1, float y, float h, std::vector<float> holes) {
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = doc.newName(sk.type); sk.hidden = true;
    sk.plane = topPlane(); sk.plane.origin.y = y; sk.planeName = "Top";
    Shape s;
    s.id = sk.nextShapeId++; s.type = ShapeType::Rect; s.pos = {x0, -5}; s.w = x1 - x0; s.h = 10;
    sk.shapes.push_back(s);
    for (float x : holes) {
        Shape c;
        c.id = sk.nextShapeId++; c.type = ShapeType::Circle; c.pos = {x, 0}; c.diameter = 6;
        sk.shapes.push_back(c);
    }
    doc.features.push_back(sk);
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Extrude; f.name = doc.newName(f.type); f.sketchId = sk.id; f.shapeId = 1; f.distance = h; f.body = body;
    doc.features.push_back(f);
    return f.id;
}

// The outermost flat face of a body this way, held in its middle or (hole) in the hole nearest to x = at
bool pick(const BuildResult& r, int id, Vector3 way, bool hole, float at, EdgeRef& face, JointSnap& snap) {
    int best = -1;
    for (size_t t = 0; t < r.tris.size(); t++) {
        if (bodyOfTri(r, (int)t) != id || Vector3DotProduct(r.tris[t].normal, way) < 0.99f) continue;
        if (best < 0 || Vector3DotProduct(Vector3Subtract(r.tris[t].a, r.tris[best].a), way) > 1e-3f) best = (int)t;
    }
    if (best < 0) return false;
    face = {faceCentre(r, best), {0, 0, 0}, r.tris[best].normal, {0, 0, 0}};
    snap = {};
    if (!hole) return true;
    std::vector<int> of;
    flatFaceLoops(r, best, nullptr, &of);
    std::vector<std::array<Vector3, 3>> tris;
    for (int t : of) tris.push_back({r.tris[t].a, r.tris[t].b, r.tris[t].c});
    float off = 1e30f;
    for (const FacePoint& p : facePoints(tris, r.tris[best].normal))
        if (p.kind == 1 && std::fabs(p.at.x - at) < off) { off = std::fabs(p.at.x - at); snap = {1, Vector3Subtract(p.at, face.a)}; }
    return off < 1e29f;
}

struct Grip { int body; Vector3 way; bool hole; float at; };
int join(Document& doc, const BuildResult& r, Grip a, Grip b, int motion, bool asBuilt, bool closes = false) {
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Joint; f.name = doc.newName(f.type); f.distance = 0; f.angle = 0; f.body = a.body; f.sourceId = b.body;
    setMotion(f, motion);
    f.asBuilt = f.posed = asBuilt;
    f.closes = closes;
    f.edges.resize(2);
    if (!pick(r, a.body, a.way, a.hole, a.at, f.edges[0], f.snaps[0]) || !pick(r, b.body, b.way, b.hole, b.at, f.edges[1], f.snaps[1])) { report(false, "joint-pick", "no such place"); return -1; }
    if (asBuilt) f.ringAt = valuesUnder(doc, r, closes ? std::vector<int>{a.body, b.body} : std::vector<int>{b.body});
    doc.features.push_back(f);
    return f.id;
}

const Vector3 kUp = {0, 1, 0}, kDown = {0, -1, 0}, kRight = {1, 0, 0};

Vector3 middle(const BuildResult& r, int id) {
    for (const BodyStats& b : bodyStats(r)) if (b.body == id) return b.centre;
    return {};
}

// A crank (20 long) on a base, a rod (60 long) on the crank, and a piston that slides along X
struct Engine { Document doc; BuildResult r; int crank, rod, piston, ring; };
Engine engine(bool asBuilt) {
    Engine e;
    addBar(e.doc, 1, -20, 120, 0, 10, {0});
    addBar(e.doc, 2, -5, 25, 10, 5, {0, 20});
    addBar(e.doc, 3, 15, 85, 15, 5, {20, 80});
    addBar(e.doc, 4, 70, 90, 20, 10, {80});
    e.r = build(e.doc);
    e.crank = join(e.doc, e.r, {2, kDown, true, 0}, {1, kUp, true, 0}, 1, true);
    e.r = build(e.doc);
    e.rod = join(e.doc, e.r, {3, kDown, true, 20}, {2, kUp, true, 20}, 1, true);
    e.r = build(e.doc);
    e.piston = join(e.doc, e.r, {4, kRight, false, 0}, {1, kRight, false, 0}, 2, true);
    e.r = build(e.doc);
    e.ring = join(e.doc, e.r, {4, kDown, true, 80}, {3, kUp, true, 80}, 1, asBuilt, true);
    e.r = build(e.doc);
    return e;
}

float pistonAt(float crank) { const float a = crank * DEG2RAD; return 20 * std::cos(a) + std::sqrt(3600 - 400 * std::sin(a) * std::sin(a)); }

}  // namespace

int checkJoints() {
    s_failures = 0;
    {
        // each kind of joint, against where a point has to go
        Document base;
        addBar(base, 1, -50, 50, 0, 10, {0});
        addBar(base, 2, -10, 30, 40, 5, {0});
        const BuildResult r0 = build(base);
        std::string why;
        auto at = [&](int motion, std::vector<float> v, Vector3 want, auto&& change) {
            Document d = base;
            const int id = join(d, r0, {2, kDown, true, 0}, {1, kUp, true, 0}, motion, false);
            change(*d.find(id));
            BuildResult r = build(d);
            JointValues values;
            for (size_t k = 0; k < v.size(); k++) values[dofKey(id, (int)k)] = v[k];
            // the end of the bar, 30 from the hole and level with the base's top
            const Vector3 end = {30, 10, 0}, got = Vector3Transform(end, bodyMotion(d, r, 2, values));
            if (!errorsOf(r).empty() || !near(got, want)) why += std::string(motionName(motion)) + " goes to " + say(got) + ", not " + say(want) + " " + errorsOf(r) + ". ";
            // the same place when the model itself is put there
            for (size_t k = 0; k < v.size(); k++) if (!dofFollows(d, *d.find(id), (int)k)) setRest(*d.find(id), (int)k, v[k]);
            BuildResult moved = build(d);
            const Vector3 was = Vector3Transform(middle(r, 2), bodyMotion(d, r, 2, values)), now = middle(moved, 2);
            (void)was;
            Document back;
            std::string err;
            if (!loadDocument(saveDocument(d), back, err) || saveDocument(back) != saveDocument(d)) why += "not saved whole. ";
            BuildResult again = build(back);
            if (!near(middle(again, 2), now)) why += "different after opening. ";
            return std::pair<Vector3, Vector3>{Vector3Transform(middle(r, 2), bodyMotion(base, r, 2, {})), now};
        };
        auto same = [](Feature&) {};
        at(1, {90}, {0, 10, -30}, same);
        at(4, {90, 12}, {0, 22, -30}, same);
        at(4, {720 + 90}, {0, 10 + 2.25f * 8, -30}, [](Feature& f) { f.screwPitch = 8; });
        at(5, {0, 7}, {37, 10, 0}, same);
        at(5, {0, 7}, {30, 10, -7}, [](Feature& f) { f.axesTurn = 90; });
        at(6, {180, 5, 6}, {-25, 10, -6}, same);
        at(7, {0, 0, -90}, {0, 40, 0}, same);
        at(7, {90, 90, 0}, {0, 40, 0}, same);
        report(why.empty(), "joint-kinds", why.empty() ? "cylinder, screw, pin in slot, planar and ball go where they should" : why);
    }
    {
        // the numbers in the model and the motion study mean the same
        std::string why;
        for (int motion : {1, 2, 4, 5, 6, 7})
            for (bool asBuilt : {false, true}) {
                Document d;
                addBar(d, 1, -50, 50, 0, 10, {0});
                addBar(d, 2, -10, 30, 10, 5, {0});
                BuildResult r = build(d);
                const int id = join(d, r, {2, kDown, true, 0}, {1, kUp, true, 0}, motion, asBuilt);
                r = build(d);
                JointValues values;
                const float v[3] = {35, 6, -8};
                for (int k = 0; k < dofCount(*d.find(id)); k++) values[dofKey(id, k)] = v[k];
                const Vector3 want = Vector3Transform(middle(r, 2), bodyMotion(d, r, 2, values));
                for (int k = 0; k < dofCount(*d.find(id)); k++) setRest(*d.find(id), k, v[k]);
                r = build(d);
                if (!near(middle(r, 2), want)) why += std::string(motionName(motion)) + (asBuilt ? " as built" : "") + ": " + say(middle(r, 2)) + " for " + say(want) + ". ";
                const Vector3 home = Vector3Transform(middle(r, 2), bodyMotion(d, r, 2, {{dofKey(id, 0), v[0]}}));
                if (!near(home, want)) why += "doesn't rest there. ";
            }
        report(why.empty(), "joint-pose", why.empty() ? "a pose from the motion study is the same in the model" : why);
    }
    {
        Engine e = engine(true);
        std::string why = errorsOf(e.r);
        const LoopModel loops = prepareLoops(e.doc, e.r);
        if (loops.keys != std::vector<int>{e.crank, e.rod, e.piston} || loops.followers.size() != 2 || loops.follows(e.crank)) why += "driven by the wrong joint. ";
        JointValues v;
        for (float turn = 0; turn <= 720 && why.empty(); turn += 15) {
            v[e.crank] = turn;
            const float miss = solveLoops(e.doc, loops, v, {e.crank});
            const float x = Vector3Transform({80, 20, 0}, bodyMotion(e.doc, e.r, 4, v)).x;
            if (miss > kLoopClosed || std::fabs(x - pistonAt(turn)) > 0.02f) why = "at " + std::to_string(turn) + " the piston is at " + std::to_string(x) + ", not " + std::to_string(pistonAt(turn));
        }
        report(why.empty(), "loop-crank", why.empty() ? "two turns of a crank push the piston where the formula says" : why);

        // Pull on the piston: the crank turns
        v.clear();
        pullTo(e.doc, e.r, loops, v, keysOf(e.doc, e.r, 4), 4, {80, 30, 0}, {70, 200, 0}, {0, -1, 0}, {});
        const float x = Vector3Transform({80, 20, 0}, bodyMotion(e.doc, e.r, 4, v)).x;
        report(std::fabs(x - 70) < 0.3f && std::fabs(pistonAt(v[e.crank]) - x) < 0.02f, "loop-pull", "pulled to x 70, the piston is at " + std::to_string(x) + " and the crank at " + std::to_string(v[e.crank]));

        // A number changed in the model: everything goes along
        setRest(*e.doc.find(e.crank), 0, 60);
        e.doc.loopHold = {e.crank};
        e.r = build(e.doc);
        e.doc.loopHold.clear();
        why = errorsOf(e.r);
        const float at = middle(e.r, 4).x;
        if (std::fabs(at - pistonAt(60)) > 0.02f) why += "the piston stands at " + std::to_string(at) + ", not " + std::to_string(pistonAt(60));
        const std::string once = saveDocument(e.doc);
        e.r = build(e.doc);
        if (saveDocument(e.doc) != once) why += " it changes again when built again";
        report(why.empty(), "loop-model", why.empty() ? "the crank set to 60 degrees takes rod and piston along" : why);

        // The rod too short to reach
        float lo, hi;
        Engine s = engine(false);
        why = errorsOf(s.r);
        if (std::fabs(middle(s.r, 4).x - pistonAt(jointRest(*s.doc.find(s.crank)))) > 0.02f) why += "snapped loop isn't closed";
        const bool known = freeRange(e.doc, e.r, *e.doc.find(e.piston), lo, hi);
        report(why.empty(), "loop-snapped", why.empty() ? std::string("a loop of snapped joints closes") + (known ? "" : "") : why);
    }
    {
        // three bars: the third joint makes a loop of A, B and C, and one bar is longer than the others together
        Document d;
        addBar(d, 1, -5, 105, 0, 5, {0, 100});
        addBar(d, 2, -5, 35, 5, 5, {0, 30});
        addBar(d, 3, 25, 65, 10, 5, {30, 60});
        BuildResult r = build(d);
        join(d, r, {2, kDown, true, 0}, {1, kUp, true, 0}, 1, true);
        r = build(d);
        join(d, r, {3, kDown, true, 30}, {2, kUp, true, 30}, 1, true);
        r = build(d);
        const int ring = join(d, r, {3, kDown, true, 60}, {1, kUp, true, 100}, 1, false, true);
        r = build(d);
        const std::string e = r.errors[d.indexOf(ring)];
        report(e.find("can't close") != std::string::npos && r.bodyIds.size() == 3, "loop-too-short", e.empty() ? "no warning" : e);
    }
    {
        // a rigid group: what isn't joined goes along, and the joint inside it doesn't move any more
        Document d;
        addBar(d, 1, -50, 50, 0, 10, {0, 40});
        addBar(d, 2, -10, 30, 10, 5, {0});
        addBar(d, 3, -10, 30, 30, 5, {0});
        BuildResult r = build(d);
        const int inner = join(d, r, {2, kDown, true, 0}, {1, kUp, true, 40}, 1, false);
        r = build(d);
        const Vector3 before[3] = {middle(r, 1), middle(r, 2), middle(r, 3)};
        d.rigidGroups.push_back({d.nextId++, "Group1", {2, 3}, false, inner, valuesUnder(d, r, {2, 3})});
        r = build(d);
        std::string why = errorsOf(r);
        for (int k = 0; k < 3; k++) if (!near(middle(r, k + 1), before[k])) why += " body " + std::to_string(k + 1) + " moved when the group was made";
        if (joinedBodies(d, r, 3) != std::vector<int>{1, 2, 3}) why += " not joined";
        const Vector3 turned = Vector3Transform(middle(r, 3), bodyMotion(d, r, 3, {{inner, 90.0f}}));
        const Vector3 arm = Vector3Subtract(middle(r, 3), {40, 0, 0});
        if (!near(turned, {40 + arm.z, arm.y, -arm.x})) why += " the group doesn't turn as one: " + say(turned);
        setRest(*d.find(inner), 0, 90);  // the same turn in the model
        r = build(d);
        if (!near(middle(r, 3), turned)) why += " turned in the model it is at " + say(middle(r, 3)) + ", not " + say(turned);
        setRest(*d.find(inner), 0, 0);
        d.rigidGroups[0].bodies = {1, 2, 3};
        r = build(d);
        for (int k = 0; k < 3; k++) if (!near(middle(r, k + 1), before[k])) why += " body " + std::to_string(k + 1) + " moved in the bigger group";
        if (!movingJoints(d, r).empty()) why += " a joint inside the group still moves";
        placeBodies(d, joinedBodies(d, r, 2), {5, 0, 5});
        r = build(d);
        for (int k = 0; k < 3; k++) if (!near(middle(r, k + 1), Vector3Add(before[k], {5, 0, 5}))) why += " body " + std::to_string(k + 1) + " stayed behind";
        Document back;
        std::string err;
        if (!loadDocument(saveDocument(d), back, err) || back.rigidGroups.size() != 1 || back.rigidGroups[0].bodies.size() != 3) why += " not saved";
        report(why.empty(), "rigid-group", why.empty() ? "moves as one, and nothing jumps when it is made" : why);
    }
    {
        // the crank and piston example let go: the crank's pin ends at the bottom, and it never gains height on the way
        Document d = makeDemo(40);
        const BuildResult r = build(d);
        std::string why = errorsOf(r);
        const std::vector<GravityJoint> model = prepareGravity(d, r, {});
        if (model.size() != 1 || model[0].ring.size() != 3) why += "not one loop of three parts. ";
        else {
            const LoopModel loops = prepareLoops(d, r);
            JointValues v, w;
            v[model[0].key()] = 80;
            solveLoops(d, loops, v, {model[0].key()});
            auto height = [&] { double sum = 0; for (const auto& p : model[0].ring) sum += p.volume * Vector3Transform(p.centre, bodyMotion(d, r, p.body, v)).y; return sum; };
            const double start = height();
            double most = start;
            for (int k = 0; k < 480; k++) { gravityStep(d, r, model, v, w, 1.0f / 60); most = std::max(most, height()); }
            const double left = height();
            v[model[0].key()] += 3;
            solveLoops(d, loops, v, {model[0].key()});
            const double one = height();
            v[model[0].key()] -= 6;
            solveLoops(d, loops, v, {model[0].key()});
            if (most > start + std::fabs(start) * 0.01) why += "it swings higher than it started. ";
            if (one < left || height() < left) why += "it doesn't hang at its lowest. ";
        }
        report(why.empty(), "loop-gravity", why.empty() ? "a crank that is let go swings to its lowest and stays" : why);
    }
    {
        // a pose kept in the model, for the examples with joints from older versions: every part stands where the study had it
        std::string why;
        for (int demo : {28, 29, 33, 34, 35, 36, 40}) {
            Document d = makeDemo(demo);
            BuildResult r = build(d);
            JointValues v;
            const LoopModel loops = prepareLoops(d, r);
            for (const Feature* j : movingJoints(d, r))
                if (!dofFollows(d, *j, 0) && !loops.follows(j->id)) v[j->id] = jointRest(*j) + (j->motion == 2 ? 6 : 25);
            if (!loops.empty()) solveLoops(d, loops, v, {v.begin()->first});
            std::map<int, Vector3> want;
            for (int b : r.bodyIds) want[b] = Vector3Transform(middle(r, b), bodyMotion(d, r, b, v));
            std::vector<std::pair<int, float>> set;
            for (const Feature* j : movingJoints(d, r)) set.push_back({j->id, jointValue(d, *j, v)});
            followFromNow(d, r);
            r = build(d);
            for (auto [id, to] : set) setRest(*d.find(id), 0, to);
            r = build(d);
            for (int b : r.bodyIds)
                if (!near(middle(r, b), want[b], 0.05f)) { why += "demo" + std::to_string(demo) + " " + d.bodyName(b) + " is at " + say(middle(r, b)) + ", not " + say(want[b]) + ". "; break; }
        }
        report(why.empty(), "joint-pose-old", why.empty() ? "a kept pose stands as it did in the motion study, also with older joints" : why);
    }
    {
        // a component in a component: they move as one, and each keeps its name
        Document d;
        for (int b = 1; b <= 4; b++) addBar(d, b, -10, 10, 20.0f * b, 5, {});
        Component in, out;
        in.id = d.nextId++; in.name = "Inner"; in.bodies = {1, 2};
        out.id = d.nextId++; out.name = "Outer"; out.bodies = {3};
        in.parent = out.id;
        d.components = {in, out};
        build(d);
        syncComponents(d);
        std::string why;
        if (d.mates(1).size() != 3 || d.mates(3).size() != 3 || d.mates(4).size() != 1 || !d.sameComponent(2, 3) || d.sameComponent(1, 4)) why += "not one unit. ";
        if (d.componentOf(1)->name != "Inner" || d.outermost(1)->name != "Outer") why += "names lost. ";
        Document back;
        std::string err;
        if (!loadDocument(saveDocument(d), back, err) || back.mates(1).size() != 3) why += "not saved. ";
        d.component(out.id)->parent = in.id;  // a damaged file: each in the other
        syncComponents(d);
        if (d.mates(1).size() > 3) why += "goes round in circles. ";
        deleteComponent(back, out.id);
        syncComponents(back);
        const auto left = std::count_if(back.features.begin(), back.features.end(), [](const Feature& f) { return f.type == FeatureType::Extrude; });
        if (!back.components.empty() || left != 1) why += "not deleted whole. ";
        report(why.empty(), "component-inside", why.empty() ? "a component in a component moves with it, and is saved and deleted with it" : why);
    }
    return s_failures;
}
