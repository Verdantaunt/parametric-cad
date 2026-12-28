// Self-checks (--check) for big assemblies: many parts, long chains of joints and many loops at once. What a drag or the
// motion study does with them has to be right, and quick enough to do for every picture.
#include "Check.h"
#include "Components.h"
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

std::string num(double v) { char t[40]; std::snprintf(t, sizeof t, "%.2f", v); return t; }

BuildResult build(Document& doc) {
    applyParameters(doc);
    updateAttachedPlanes(doc);
    BuildResult r = buildModel(doc);
    rememberPicks(doc, r);
    return r;
}

std::string errorsOf(const BuildResult& r) {
    std::string s;
    for (const std::string& e : r.errors) if (!e.empty() && s.size() < 300) s += (s.empty() ? "" : "; ") + e;
    return s;
}

Vector3 middle(const BuildResult& r, int id) {
    for (size_t i = 0; i < r.bodyIds.size(); i++) {
        if (r.bodyIds[i] != id) continue;
        Vector3 lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
        for (size_t t = r.bodyTris[i].first; t < r.bodyTris[i].second; t++)
            for (Vector3 v : {r.tris[t].a, r.tris[t].b, r.tris[t].c}) { lo = Vector3Min(lo, v); hi = Vector3Max(hi, v); }
        return Vector3Scale(Vector3Add(lo, hi), 0.5f);
    }
    return {};
}

// A bar 10 wide lying at height y (h high), along `deg` degrees from `from`, with a hole (6 wide) `hole` along it
void addBar(Document& doc, int body, Vector2 from, float deg, float x0, float x1, float y, float h, std::vector<float> holes) {
    Feature sk;
    sk.id = doc.nextId++; sk.type = FeatureType::Sketch; sk.name = doc.newName(sk.type); sk.hidden = true;
    sk.plane = topPlane(); sk.planeName = "Top";
    const float c = std::cos(deg * DEG2RAD), s = std::sin(deg * DEG2RAD);
    sk.plane.origin = {from.x, y, -from.y};
    sk.plane.u = {c, 0, -s};
    sk.plane.v = {-s, 0, -c};
    Shape r;
    r.id = sk.nextShapeId++; r.type = ShapeType::Rect; r.pos = {x0, -5}; r.w = x1 - x0; r.h = 10;
    sk.shapes.push_back(r);
    for (float at : holes) {
        Shape o;
        o.id = sk.nextShapeId++; o.type = ShapeType::Circle; o.pos = {at, 0}; o.diameter = 6;
        sk.shapes.push_back(o);
    }
    doc.features.push_back(sk);
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Extrude; f.name = doc.newName(f.type); f.sketchId = sk.id; f.shapeId = 1; f.distance = h; f.body = body;
    doc.features.push_back(f);
}

// A joint made as built: body a turns (or slides) on body b about this spot. The faces are real ones, so that they are found again.
int join(Document& doc, const BuildResult& r, int a, int b, int motion, Vector3 at, Vector3 along, bool closes = false) {
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Joint; f.name = doc.newName(f.type); f.distance = 0; f.angle = 0; f.body = a; f.sourceId = b;
    setMotion(f, motion);
    if (motion == 1) f.endless = true;
    if (motion == 2) dofSetLimits(f, 0, -100, 100);
    f.asBuilt = f.posed = true;
    f.closes = closes;
    f.edges.resize(2);
    for (int side = 0; side < 2; side++) {
        const int body = side ? b : a;
        const Vector3 way = side ? along : Vector3Negate(along);
        int best = -1;
        for (size_t t = 0; t < r.tris.size(); t++) {
            if (bodyOfTri(r, (int)t) != body || Vector3DotProduct(r.tris[t].normal, way) < 0.999f) continue;
            if (best < 0 || Vector3DotProduct(Vector3Subtract(r.tris[t].a, r.tris[best].a), way) > 1e-3f) best = (int)t;
        }
        if (best < 0) { report(false, "mechanism-pick", "no such face"); return -1; }
        f.edges[side] = {faceCentre(r, best), {0, 0, 0}, r.tris[best].normal, {0, 0, 0}};
        if (motion == 2) continue;
        std::vector<int> of;
        flatFaceLoops(r, best, nullptr, &of);
        std::vector<std::array<Vector3, 3>> tris;
        for (int t : of) tris.push_back({r.tris[t].a, r.tris[t].b, r.tris[t].c});
        float off = 1e30f;
        for (const FacePoint& p : facePoints(tris, r.tris[best].normal)) {
            const float d = std::hypot(p.at.x - at.x, p.at.z - at.z);
            if (p.kind == 1 && d < off) { off = d; f.snaps[side] = {1, Vector3Subtract(p.at, f.edges[side].a)}; }
        }
    }
    f.ringAt = valuesUnder(doc, r, closes ? std::vector<int>{a, b} : std::vector<int>{b});
    doc.features.push_back(f);
    return f.id;
}

const Vector3 kUp = {0, 1, 0};

// A radial engine: a crank 20 long, and this many rods (60 long) on its pin, each with a piston that slides on the base
struct Radial { Document doc; BuildResult r; int crank = 0; int rods = 0; };
float pistonAt(float turn, float cylinder) { const float a = (turn - cylinder) * DEG2RAD; return 20 * std::cos(a) + std::sqrt(3600 - 400 * std::sin(a) * std::sin(a)); }

Radial radial(int rods) {
    Radial e;
    e.rods = rods;
    auto wayOf = [&](int k) { return 360.0f * k / rods; };
    for (int k = 0; k < rods; k++) addBar(e.doc, 1, {0, 0}, wayOf(k), 0, 110, 0, 10, {});
    addBar(e.doc, 1, {0, 0}, 0, -5, 5, 10, 2, {0});
    addBar(e.doc, 2, {0, 0}, 0, -5, 25, 12, 5, {0, 20});
    for (int k = 0; k < rods; k++) {
        const float s = pistonAt(0, wayOf(k)), y = 17 + 5.0f * k;
        const Vector2 end = {s * std::cos(wayOf(k) * DEG2RAD), s * std::sin(wayOf(k) * DEG2RAD)};
        addBar(e.doc, 3 + 2 * k, {20, 0}, std::atan2(end.y, end.x - 20) * RAD2DEG, -5, 65, y, 5, {0, 60});
        addBar(e.doc, 4 + 2 * k, end, wayOf(k), -10, 10, y + 5, 5, {0});
    }
    e.r = build(e.doc);
    e.crank = join(e.doc, e.r, 2, 1, 1, {0, 0, 0}, kUp);
    e.r = build(e.doc);
    for (int k = 0; k < rods; k++) {
        const float s = pistonAt(0, wayOf(k));
        const Vector3 out = {std::cos(wayOf(k) * DEG2RAD), 0, -std::sin(wayOf(k) * DEG2RAD)};
        join(e.doc, e.r, 3 + 2 * k, 2, 1, {20, 0, 0}, kUp);
        join(e.doc, e.r, 4 + 2 * k, 1, 2, {0, 0, 0}, out);
        e.r = build(e.doc);
        join(e.doc, e.r, 4 + 2 * k, 3 + 2 * k, 1, Vector3Scale(out, s), kUp, true);
    }
    e.r = build(e.doc);
    return e;
}

float faceOut(const Radial& e, int k, const JointValues& v) {  // how far out piston k is
    const float way = 360.0f * k / e.rods * DEG2RAD, s = pistonAt(0, 360.0f * k / e.rods);
    const Vector3 out = {std::cos(way), 0, -std::sin(way)};
    return Vector3DotProduct(Vector3Transform(Vector3Scale(out, s), bodyMotion(e.doc, e.r, 4 + 2 * k, v)), out);
}

}  // namespace

int checkMechanisms() {
    s_failures = 0;
    {
        Radial e = radial(9);
        std::string why = errorsOf(e.r);
        const LoopModel loops = prepareLoops(e.doc, e.r);
        if (loops.followers.size() != 18 || loops.follows(e.crank)) why += "driven by the wrong joint. ";
        JointValues v;
        for (float turn = 0; turn <= 360 && why.empty(); turn += 6) {
            v[e.crank] = turn;
            const float miss = solveLoops(e.doc, loops, v, {e.crank});
            for (int k = 0; k < e.rods && why.empty(); k++)
                if (const float x = faceOut(e, k, v), want = pistonAt(turn, 360.0f * k / e.rods); miss > kLoopClosed || std::fabs(x - want) > 0.02f)
                    why = "at " + num(turn) + " piston " + std::to_string(k + 1) + " is at " + num(x) + ", not " + num(want) + " (apart " + num(miss) + ")";
        }
        JointValues w;
        pullTo(e.doc, e.r, loops, w, keysOf(e.doc, e.r, 4), 4, {80, 24, 0}, {70, 200, 0}, {0, -1, 0}, {});
        if (const float at = faceOut(e, 0, w); std::fabs(at - 70) > 0.1f) why += "pulled to 70, the piston is at " + num(at) + ". ";
        for (int k = 0; k < e.rods; k++)
            if (std::fabs(faceOut(e, k, w) - pistonAt(w[e.crank], 360.0f * k / e.rods)) > 0.02f && why.empty()) why = "piston " + std::to_string(k + 1) + " doesn't follow the pull. ";
        float lo, hi;
        if (!freeRange(e.doc, e.r, *e.doc.find(e.crank), lo, hi) || hi < kEndless) why += "something is in the way of the crank";
        report(why.empty(), "nine-cylinders", why.empty() ? "20 parts in 9 loops go where the formula says" : why);
    }
    {
        // a chain of links, each turning on the one before it
        const int links = 24;
        Document d;
        for (int k = 0; k < links; k++) addBar(d, k + 1, {30.0f * k, 0}, 0, -5, 35, k % 2 ? 5.0f : 0.0f, 5, {0, 30});
        BuildResult r = build(d);
        std::vector<int> joints;
        for (int k = 1; k < links; k++) {
            joints.push_back(join(d, r, k + 1, k, 1, {30.0f * k, 0, 0}, k % 2 ? kUp : Vector3Negate(kUp)));
            r = build(d);
        }
        std::string why = errorsOf(r);
        const size_t held = joinedBodies(d, r, 20).size();
        JointValues v = {{joints[0], 90}};
        std::map<int, Matrix> all = bodyMotions(d, r, v);
        for (int b : r.bodyIds) {
            const Matrix one = bodyMotion(d, r, b, v);
            for (const Vector3 p : {Vector3{0, 0, 0}, Vector3{100, 30, 50}})
                if (Vector3Distance(Vector3Transform(p, one), Vector3Transform(p, all[b])) > 1e-3f && why.empty()) why = "worked out together they go somewhere else than one by one. ";
        }
        const Vector3 at = Vector3Transform({30.0f * links, 0, 0}, bodyMotion(d, r, links, v)), want = {30, 0, -30.0f * (links - 1)};
        if (held != (size_t)links) why += "only " + std::to_string(held) + " parts hang together. ";
        if (Vector3Distance(at, want) > 0.1f) why += "the last link goes to " + num(at.x) + " " + num(at.y) + " " + num(at.z);
        setRest(*d.find(joints[0]), 0, 90);
        r = build(d);
        const Vector3 last = middle(r, links);
        if (Vector3Distance({last.x, 0, last.z}, {30, 0, -30.0f * (links - 1) + 15}) > 0.1f) why += "in the model the last link is at " + num(last.x) + " " + num(last.z);
        report(why.empty(), "long-chain", why.empty() ? std::to_string(links) + " links all follow the first joint" : why);
    }
    {
        // a plate that slides, with a lot of small parts on it, each one a component with two bodies
        const int parts = 150;
        Document d;
        addBar(d, 1, {0, 0}, 0, -200, 200, 0, 5, {});
        addBar(d, 2, {0, 0}, 0, -180, 180, 5, 5, {});
        for (int k = 0; k < parts; k++) {
            addBar(d, 3 + 2 * k, {-170.0f + 20 * (k % 15), 40.0f + 20 * (k / 15)}, 0, -5, 5, 20, 5, {0});
            addBar(d, 4 + 2 * k, {-170.0f + 20 * (k % 15), 40.0f + 20 * (k / 15)}, 0, -5, 5, 25, 5, {});
            Component c;
            c.id = d.nextId++; c.name = "Part:" + std::to_string(k + 1); c.bodies = {3 + 2 * k, 4 + 2 * k};
            d.components.push_back(c);
        }
        BuildResult r = build(d);
        const int slide = join(d, r, 2, 1, 2, {0, 0, 0}, {1, 0, 0});
        r = build(d);
        for (int k = 0; k < parts; k++) join(d, r, 3 + 2 * k, 2, 0, {0, 0, 0}, kUp);
        r = build(d);
        std::string why = errorsOf(r);
        const size_t held = joinedBodies(d, r, 20).size();
        JointValues v = {{slide, 15}};
        const std::map<int, Matrix> all = bodyMotions(d, r, v);
        for (int b : r.bodyIds) if (Vector3Transform({0, 0, 0}, all.at(b)).x != (b == 1 ? 0.0f : 15.0f) && why.empty()) why = d.bodyName(b) + " stayed";
        if (!findOverlaps(r).empty()) why += " parts that lie on each other are said to overlap. ";
        std::map<int, Matrix> moved = all;
        moved.erase(1);
        if (!bodiesHit(r, moved).empty()) why += " it runs into what it slides on. ";
        float lo, hi;
        if (!freeRange(d, r, *d.find(slide), lo, hi) || lo != -100 || hi != 100) why += " it can't slide all the way. ";
        const Vector3 was = middle(r, 200);
        Document pushed = d;
        setRest(*pushed.find(slide), 0, 15);
        const BuildResult there = build(pushed);
        if (std::fabs(middle(there, 200).x - was.x - 15) > 0.01f) why += "a part stays behind when the slide is moved in the model. ";
        if (held != 2 + 2 * (size_t)parts) why += " only " + std::to_string(held) + " parts hang together";
        report(why.empty(), "many-parts", why.empty() ? std::to_string(parts) + " components ride along" : why);
    }
    {
        // a block pressed 0.1 mm into what it slides on, with a wall 40 mm away: only the wall stops it
        Document d;
        addBar(d, 1, {0, 0}, 0, -50, 50, 0, 10, {});
        addBar(d, 2, {0, 0}, 0, 0, 20, 9.9f, 5, {});
        addBar(d, 3, {0, 0}, 0, 60, 70, 9.9f, 5, {});
        BuildResult r = build(d);
        const int slide = join(d, r, 2, 1, 2, {0, 0, 0}, {1, 0, 0});
        r = build(d);
        float lo, hi;
        const bool clear = freeRange(d, r, *d.find(slide), lo, hi);
        report(!clear && std::fabs(hi - 40) < 0.1f && lo == -100, "contact-pressed-in", "free from " + num(lo) + " to " + num(hi) + " (want -100 to 40)");
    }
    {
        // motion links that go round in circles (a damaged file) are cut when it is opened
        Document d, back;
        for (int k = 0; k < 3; k++) {
            Feature f;
            f.id = d.nextId++; f.type = FeatureType::Joint; f.name = "J" + std::to_string(k); f.linkRatio = 3;
            setMotion(f, 1);
            d.features.push_back(f);
        }
        for (int k = 0; k < 3; k++) d.features[k].linkJoint = d.features[k == 2 ? 1 : k + 1].id;
        std::string err;
        const bool opened = loadDocument(saveDocument(d), back, err);
        int linked = 0;
        for (const Feature& f : back.features) linked += f.linkJoint >= 0;
        report(opened && linked == 2 && std::isfinite(jointValue(back, back.features[0], {})), "links-in-a-ring", std::to_string(linked) + " of 3 links are left " + err);
    }
    return s_failures;
}
