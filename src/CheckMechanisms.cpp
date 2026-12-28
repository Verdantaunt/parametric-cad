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
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

double msSince(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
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

static void dump(const char* name, const Document& d) { if (const char* to = std::getenv("DUMP")) { FILE* f = std::fopen((std::string(to) + "/" + name + ".pcad").c_str(), "w"); const std::string t = saveDocument(d); std::fwrite(t.data(), 1, t.size(), f); std::fclose(f); } }
int checkMechanisms() {
    s_failures = 0;
    {
        auto t0 = std::chrono::steady_clock::now();
        Radial e = radial(9);
        std::string why = errorsOf(e.r);
        std::printf("made %.0f ms\n", msSince(t0));
        t0 = std::chrono::steady_clock::now();
        const LoopModel loops = prepareLoops(e.doc, e.r);
        std::printf("prepareLoops %.1f ms, keys %zu followers %zu\n", msSince(t0), loops.keys.size(), loops.followers.size());
        if (loops.followers.size() != 18 || loops.follows(e.crank)) why += "driven by the wrong joint. ";
        JointValues v;
        double solve = 0, pose = 0;
        int n = 0;
        for (float turn = 0; turn <= 360 && why.empty(); turn += 6, n++) {
            v[e.crank] = turn;
            t0 = std::chrono::steady_clock::now();
            const float miss = solveLoops(e.doc, loops, v, {e.crank});
            solve += msSince(t0);
            t0 = std::chrono::steady_clock::now();
            bodyMotions(e.doc, e.r, v);
            pose += msSince(t0);
            for (int k = 0; k < e.rods && why.empty(); k++)
                if (const float x = faceOut(e, k, v), want = pistonAt(turn, 360.0f * k / e.rods); miss > kLoopClosed || std::fabs(x - want) > 0.02f)
                    why = "at " + num(turn) + " piston " + std::to_string(k + 1) + " is at " + num(x) + ", not " + num(want) + " (apart " + num(miss) + ")";
        }
        std::printf("solve %.2f ms, pose %.2f ms\n", solve / n, pose / n);
        t0 = std::chrono::steady_clock::now();
        JointValues w;
        pullTo(e.doc, e.r, loops, w, keysOf(e.doc, e.r, 4), 4, {80, 24, 0}, {70, 200, 0}, {0, -1, 0}, {});
        std::printf("pull %.1f ms: %.2f\n", msSince(t0), faceOut(e, 0, w));
        t0 = std::chrono::steady_clock::now();
        build(e.doc);
        std::printf("build %.1f ms\n", msSince(t0));
        for (const Feature* j : movingJoints(e.doc, e.r)) {
            t0 = std::chrono::steady_clock::now();
            float lo, hi;
            if (loops.follows(j->id)) continue;
            const bool ok = freeRange(e.doc, e.r, *j, lo, hi);
            std::printf("contact %d %.2f %.2f %.1f ms\n", ok, lo, hi, msSince(t0));
        }
        dump("radial", e.doc);
        report(why.empty(), "nine-cylinders", why.empty() ? "20 parts in 9 loops go where the formula says" : why);
    }
    {
        // a chain of links, each turning on the one before it
        const int links = 40;
        Document d;
        for (int k = 0; k < links; k++) addBar(d, k + 1, {30.0f * k, 0}, 0, -5, 35, k % 2 ? 5.0f : 0.0f, 5, {0, 30});
        BuildResult r = build(d);
        std::vector<int> joints;
        for (int k = 1; k < links; k++) {
            joints.push_back(join(d, r, k + 1, k, 1, {30.0f * k, 0, 0}, k % 2 ? kUp : Vector3Negate(kUp)));
        }
        r = build(d);
        std::string why = errorsOf(r);
        auto t0 = std::chrono::steady_clock::now();
        const size_t held = joinedBodies(d, r, 20).size();
        std::printf("joined %zu %.1f ms\n", held, msSince(t0));
        JointValues v = {{joints[0], 90}};
        t0 = std::chrono::steady_clock::now();
        bodyMotions(d, r, v);
        std::printf("pose %.1f ms\n", msSince(t0));
        std::map<int, Matrix> all = bodyMotions(d, r, v);
        for (int b : r.bodyIds) {
            const Matrix one = bodyMotion(d, r, b, v);
            for (const Vector3 p : {Vector3{0, 0, 0}, Vector3{100, 30, 50}})
                if (Vector3Distance(Vector3Transform(p, one), Vector3Transform(p, all[b])) > 1e-3f && why.empty()) why = "worked out together they go somewhere else than one by one. ";
        }
        const Vector3 at = Vector3Transform({30.0f * links, 0, 0}, bodyMotion(d, r, links, v)), want = {30, 0, -30.0f * (links - 1)};
        if (held != (size_t)links) why += "only " + std::to_string(held) + " parts hang together. ";
        if (Vector3Distance(at, want) > 0.1f) why += "the last link goes to " + num(at.x) + " " + num(at.y) + " " + num(at.z);
        dump("chain", d);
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
        for (int k = 0; k < parts; k++) join(d, r, 3 + 2 * k, 2, 0, {0, 0, 0}, kUp);
        auto t0 = std::chrono::steady_clock::now();
        r = build(d);
        std::printf("build %.1f ms\n", msSince(t0));
        std::string why = errorsOf(r);
        t0 = std::chrono::steady_clock::now();
        const size_t held = joinedBodies(d, r, 20).size();
        std::printf("joined %zu %.1f ms\n", held, msSince(t0));
        JointValues v = {{slide, 15}};
        t0 = std::chrono::steady_clock::now();
        const std::map<int, Matrix> all = bodyMotions(d, r, v);
        for (int b : r.bodyIds) if (Vector3Transform({0, 0, 0}, all.at(b)).x != (b == 1 ? 0.0f : 15.0f) && why.empty()) why = d.bodyName(b) + " stayed";
        std::printf("pose %.1f ms\n", msSince(t0));
        t0 = std::chrono::steady_clock::now();
        movingJoints(d, r);
        std::printf("moving %.1f ms\n", msSince(t0));
        t0 = std::chrono::steady_clock::now();
        const size_t clash = findOverlaps(r).size();
        std::printf("overlaps %zu %.1f ms\n", clash, msSince(t0));
        t0 = std::chrono::steady_clock::now();
        std::map<int, Matrix> moved = all;
        moved.erase(1);
        const size_t hit = bodiesHit(r, moved).size();
        std::printf("hits %zu %.1f ms\n", hit, msSince(t0));
        t0 = std::chrono::steady_clock::now();
        float lo, hi;
        freeRange(d, r, *d.find(slide), lo, hi);
        std::printf("contact %.2f %.2f %.1f ms\n", lo, hi, msSince(t0));
        if (held != 2 + 2 * (size_t)parts) why += " only " + std::to_string(held) + " parts hang together";
        dump("parts", d);
        report(why.empty(), "many-parts", why.empty() ? std::to_string(parts) + " components ride along" : why);
    }
    return s_failures;
}
