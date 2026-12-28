// Checks that a finished part can be changed: every number up and back again, every step switched off and on, in one go and
// little by little. What comes back must be the part that was there, and what can't be built must say so.
#include "Check.h"
#include "Parameters.h"
#include "Document.h"
#include "Modeler.h"
#include "raymath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace {

struct Size { double volume = 0; Vector3 middle{0, 0, 0}, lo{0, 0, 0}, hi{0, 0, 0}; };

// A design on screen: every change is built the way the program builds it.
struct Desk {
    Document doc;
    std::shared_ptr<BuildMemory> memory = makeBuildMemory();
    BuildResult now;
    std::string sums;  // what is wrong with the parameters or the constraints
    double seconds = 0;

    void build() {
        const auto t0 = std::chrono::steady_clock::now();
        sums = applyParameters(doc);
        updateAttachedPlanes(doc);
        now = buildModel(doc, memory.get());
        rememberPicks(doc, now);
        seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }
    std::map<int, Size> size() const {
        std::map<int, Size> out;
        for (const BodyStats& b : bodyStats(now)) out[b.body] = {b.volume, b.centre, b.lo, b.hi};
        return out;
    }
    std::map<int, std::string> errors() const {
        std::map<int, std::string> out;
        for (size_t i = 0; i < now.errors.size(); i++) if (!now.errors[i].empty()) out[doc.features[i].id] = now.errors[i];
        return out;
    }
};

// "" when these are the same part.
std::string differs(const std::map<int, Size>& a, const std::map<int, Size>& b) {
    char buf[160];
    for (const auto& [id, s] : a) {
        auto it = b.find(id);
        if (it == b.end()) return "body " + std::to_string(id) + " is gone";
        const Size& t = it->second;
        const float across = std::max(1.0f, Vector3Distance(s.lo, s.hi));
        if (std::fabs(s.volume - t.volume) > std::max(0.02, 6e-5 * std::fabs(s.volume))) {
            std::snprintf(buf, sizeof buf, "body %d has %.2f mm3 instead of %.2f", id, t.volume, s.volume);
            return buf;
        }
        const float off = std::max({Vector3Distance(s.middle, t.middle), Vector3Distance(s.lo, t.lo), Vector3Distance(s.hi, t.hi)});
        if (off > 2e-4f * across + 1e-3f) { std::snprintf(buf, sizeof buf, "body %d is %.4f mm off", id, off); return buf; }
    }
    if (b.size() > a.size()) return "there is a body too many";
    return "";
}

}  // namespace

int sizeOf(const std::string& name, Document doc) {
    Desk d;
    d.doc = std::move(doc);
    d.build();
    std::printf("shape %s", name.c_str());
    for (const auto& [id, z] : d.size()) std::printf(" %d:%.2f", id, z.volume);
    std::printf(" errors %d\n", (int)d.errors().size());
    return 0;
}

int checkEditsOf(const std::string& name, Document doc) {
    Desk start;
    start.doc = std::move(doc);
    start.build();
    start.build();
    const auto was = start.size();
    const auto wrong = start.errors();
    int changes = 0, bad = 0, broke = 0;
    double slowest = 0;
    std::string slow;
    auto say = [&](const std::string& what, const std::string& problem) { std::printf("  BAD   %-34s %s\n", what.c_str(), problem.c_str()); bad++; };
    // `change` with how far to go (1 = all the way), then back
    auto attempt = [&](const std::string& what, const std::function<void(Document&, float)>& change, bool gradual = true) {
        static const char* only = std::getenv("PCAD_CHANGE");  // just the changes with this in their name
        if (only && what.find(only) == std::string::npos) return;
        changes++;
        Desk direct;
        direct.doc = start.doc;
        direct.memory = copyBuildMemory(*start.memory);
        change(direct.doc, 1);
        direct.build();
        if (direct.seconds > slowest) { slowest = direct.seconds; slow = what; }
        const auto there = direct.size();
        const auto errors = direct.errors();
        if (!direct.sums.empty() && start.sums.empty()) std::printf("  sums  %-34s %s\n", what.c_str(), direct.sums.c_str());
        for (const auto& [id, e] : errors)
            if (!wrong.count(id)) { std::printf("  %s %-34s %s: %s\n", direct.now.warning(direct.doc.indexOf(id), id) ? "warn " : "error", what.c_str(), direct.doc.find(id)->name.c_str(), e.c_str()); broke++; }
        {   // the whole thing from the start must be the same as the quick rebuild
            Desk whole;
            whole.doc = direct.doc;
            whole.build();
            const std::string d = differs(there, whole.size());
            if (!d.empty()) say(what, "built again: " + d);
            else if (const auto again = whole.errors(); again != errors) {
                say(what, "built again: other errors");
                for (const auto& [list, when] : {std::pair{&errors, "quick"}, std::pair{&again, "whole"}})
                    for (const auto& [id, e] : *list) std::printf("        %s: %s: %s\n", when, direct.doc.find(id)->name.c_str(), e.c_str());
            }
        }
        Desk again;  // through a file
        std::string err;
        if (!loadDocument(saveDocument(direct.doc), again.doc, err)) say(what, "does not open again: " + err);
        else {
            again.build();
            const std::string d = differs(there, again.size());
            if (!d.empty()) say(what, "opened again: " + d);
            if (gradual) { change(again.doc, 0); again.build(); }
            const std::string back = gradual ? differs(was, again.size()) : "";
            if (!back.empty()) say(what, "changed back: " + back);
            for (const auto& [id, e] : again.errors())
                if (gradual && !wrong.count(id)) say(what, "changed back, still: " + again.doc.find(id)->name + ": " + e);
        }
        {   // Ctrl+Z, with what is remembered of both
            Desk back;
            back.doc = start.doc;
            back.memory = copyBuildMemory(*direct.memory);
            back.build();
            const std::string d = differs(was, back.size());
            if (!d.empty()) say(what, "undone: " + d);
            else if (back.errors() != wrong) say(what, "undone: other errors");
        }
        if (!gradual) return;
        Desk little;
        little.doc = start.doc;
        little.memory = copyBuildMemory(*start.memory);
        for (float k : {0.25f, 0.5f, 0.75f, 1.0f}) { change(little.doc, k); little.build(); }
        const std::string d = differs(there, little.size());
        if (!d.empty()) say(what, "little by little: " + d);
    };
    for (size_t i = 0; i < start.doc.features.size(); i++) {
        const Feature f = start.doc.features[i];
        attempt(f.name + " off", [i, f](Document& d, float k) { d.features[i].suppressed = k > 0.9f ? !f.suppressed : f.suppressed; });
        Feature copy = f;
        std::map<std::string, float> seen;
        const Feature plain;
        Feature fresh = plain;
        std::map<std::string, float> usual;
        visitNumbers(fresh, [&](const std::string& k, float& v) { usual[k] = v; });
        visitNumbers(copy, [&](const std::string& key, float& v) {
            const float old = v;
            if (f.exprs.count(key) || old == 0 || (usual.count(key) && usual[key] == old)) return;
            for (float by : {1.3f, 0.75f})
                attempt(f.name + "." + key + (by > 1 ? " bigger" : " smaller"), [i, key, old, by](Document& d, float k) {
                    Feature& g = d.features[i];
                    const float offset = g.planeOffset;
                    visitNumbers(g, [&](const std::string& q, float& x) { if (q == key) x = old * (1 + (by - 1) * k); });
                    if (g.planeOffset != offset) g.plane.origin = Vector3Add(g.plane.origin, Vector3Scale(g.plane.n, g.planeOffset - offset));
                });
        });
        for (size_t s = 0; s < f.shapes.size(); s++) {
            Shape shape = f.shapes[s];
            if (!shape.link.empty()) continue;
            int points = 0;
            visitNumbers(shape, [&](const std::string& key, float& v) {
                const float old = v;
                if (shape.exprs.count(key)) return;
                const bool place = key[0] == 'p' || key == "x" || key == "y" || key == "x2" || key == "y2";
                if (place && (shape.type == ShapeType::Polyline) != (key[0] == 'p')) return;
                if (!place && old == 0) return;
                if (key[0] == 'p' && ++points > 8) return;
                if ((key == "x2" || key == "y2") && shape.type != ShapeType::Slot) return;
                if (!f.rules.empty() && !place) return;
                for (float by : {1.25f, 0.8f}) {
                    const float to = place ? old + (by > 1 ? 2.5f : -1.5f) : old * by;
                    attempt(f.name + ".shape" + std::to_string(shape.id) + "." + key + (by > 1 ? " bigger" : " smaller"), [i, s, key, old, to](Document& d, float k) {
                        Shape& q = d.features[i].shapes[s];
                        const float w = q.w, h = q.h, dia = q.diameter;
                        visitNumbers(q, [&](const std::string& n, float& x) { if (n == key) x = k == 0 ? old : old + (to - old) * k; });
                        sizeChanged(q, w, h, dia);
                    });
                }
            });
        }
        for (size_t s = 0; s < f.rules.size(); s++) {
            const float old = f.rules[s].value;
            if (old == 0 || f.rules[s].driven || !f.rules[s].exprs.empty()) continue;
            for (float by : {1.2f, 0.8f})
                attempt(f.name + ".rule" + std::to_string(s) + (by > 1 ? " bigger" : " smaller"), [i, s, old, by](Document& d, float k) { d.features[i].rules[s].value = old * (1 + (by - 1) * k); });
        }
    }
    for (size_t i = 0; i < start.doc.features.size(); i++) {
        const int id = start.doc.features[i].id;
        attempt("delete " + start.doc.features[i].name, [id](Document& d, float) { deleteStep(d, id); }, false);
        for (size_t to = 0; to < start.doc.features.size(); to++) {  // to every place where it can go
            Document probe = start.doc;
            if (to == i || !moveStep(probe, id, (int)to).empty() || probe.indexOf(id) != (int)to) continue;
            attempt("move " + start.doc.features[i].name + " to " + std::to_string(to), [id, to](Document& d, float) { moveStep(d, id, (int)to); }, false);
        }
    }
    for (size_t p = 0; p < start.doc.params.size(); p++) {
        const std::string expr = start.doc.params[p].expr;
        for (float by : {1.25f, 0.8f})
            attempt("parameter " + start.doc.params[p].name + (by > 1 ? " bigger" : " smaller"), [p, expr, by](Document& d, float k) {
                d.params[p].expr = k == 0 ? expr : "(" + expr + ") * " + std::to_string(1 + (by - 1) * k);
            });
    }
    std::printf("%-20s %d changes, %d bad, %d broken steps, slowest %.2f s (%s)\n", name.c_str(), changes, bad, broke, slowest, slow.c_str());
    return bad;
}

// ---------------------------------------------------------------------------
// The same part made at other sizes: the picks of one, the numbers of the other
// ---------------------------------------------------------------------------
namespace {

using Sizes = std::vector<float>;

// Makes a design step by step and picks edges and faces on it like the program does. Steps that are left out keep their
// numbers free, so a step has the same id in every version.
struct Maker {
    Desk desk;
    std::map<std::string, int> ids;

    BuildResult& build() { desk.build(); return desk.now; }
    int id(const std::string& name) {
        auto it = ids.find(name);
        return it != ids.end() ? it->second : (ids[name] = desk.doc.nextId++);
    }
    Feature& at(const std::string& name) { return *desk.doc.find(ids.at(name)); }
    int add(Feature f, FeatureType t, const std::string& name) {
        f.id = id(name); f.type = t; f.name = name;
        desk.doc.features.push_back(f);
        return f.id;
    }
    int sketch(const std::string& name, const SketchPlane& plane, const char* on, const std::vector<Shape>& shapes) {
        Feature f;
        f.plane = plane; f.planeName = on; f.hidden = true;
        for (Shape s : shapes) { s.id = f.nextShapeId++; f.shapes.push_back(s); }
        return add(f, FeatureType::Sketch, name);
    }
    // On the flat face at `point`. The shapes are drawn at places in 3D: `draw` gets the plane.
    int onFace(const std::string& name, Vector3 point, Vector3 n, const std::function<std::vector<Shape>(const SketchPlane&)>& draw) {
        const BuildResult& r = build();
        int cap = 1, owner = -1;
        float best = 1e30f;
        for (size_t t = 0; t < r.tris.size(); t++) {
            const Triangle3& q = r.tris[t];
            if (Vector3DotProduct(q.normal, n) < 0.9999f || std::fabs(Vector3DotProduct(Vector3Subtract(q.a, point), n)) > 1e-2f) continue;
            Vector3 b;
            b = Vector3Barycenter(point, q.a, q.b, q.c);
            const float out = std::max({0.0f, -b.x, -b.y, -b.z});
            if (out < best) { best = out; owner = r.triFeature[t]; }
        }
        Feature f;
        f.plane = planeFromFace(point, n); f.planeName = "Face"; f.hidden = true;
        f.attachFeature = owner >= 0 ? findCapFace(desk.doc, point, n, cap, owner) : -1;
        f.attachCap = cap;
        f.edges = {{point, point, n, {0, 0, 0}, false}};
        if (owner < 0) std::printf("  (no face for %s)\n", name.c_str());
        for (Shape s : draw(f.plane)) { s.id = f.nextShapeId++; f.shapes.push_back(s); }
        const int made = add(f, FeatureType::Sketch, name);
        return made;
    }
    int extrude(const std::string& name, int sketchId, float d, bool cut = false, int body = 1, bool symmetric = false, int shape = 1) {
        Feature f;
        f.sketchId = sketchId; f.shapeId = shape; f.distance = d; f.cut = cut; f.body = body; f.symmetric = symmetric;
        return add(f, FeatureType::Extrude, name);
    }
    int through(const std::string& name, int sketchId, int body = 1) {  // cut against the sketch, all the way
        Feature f;
        f.sketchId = sketchId; f.shapeId = 1; f.distance = -10; f.cut = true; f.body = body; f.extent = 1;
        return add(f, FeatureType::Extrude, name);
    }
    int round(const std::string& name, float size, const std::function<bool(Vector3)>& on, bool chamfer = false, bool mid = true, int body = 1) {
        const BuildResult& r = build();
        Feature f;
        f.edgeSize = size; f.body = body; f.edgeChamfer = chamfer;
        for (size_t k = 0; k < r.edges.size(); k++)
            if (r.edgeBody[k] == body && on(r.edges[k].first) && on(r.edges[k].second) && (!mid || on(Vector3Lerp(r.edges[k].first, r.edges[k].second, 0.5f))))
                f.edges.push_back({r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]});
        if (f.edges.empty()) std::printf("  (no edges for %s)\n", name.c_str());
        return add(f, FeatureType::EdgeFillet, name);
    }
    int pattern(const std::string& name, int source, int count, float spacing, int direction, int body = 1) {
        Feature f;
        f.sourceId = source; f.count = count; f.spacing = spacing; f.direction = direction; f.body = body;
        return add(f, FeatureType::Pattern, name);
    }
};

Shape box(float x, float y, float w, float h, float r = 0) { Shape s; s.type = ShapeType::Rect; s.pos = {x, y}; s.w = w; s.h = h; s.radius = r; return s; }
Shape ring(Vector2 c, float d) { Shape s; s.type = ShapeType::Circle; s.pos = c; s.diameter = d; return s; }
Shape outline(std::vector<Vector2> pts) { Shape s; s.type = ShapeType::Polyline; s.pts = std::move(pts); s.closed = true; return s; }
bool same(float a, float b) { return std::fabs(a - b) < 2e-3f; }
bool round(Vector3 p, float x, float z, float d) { return std::fabs(std::hypot(p.x - x, p.z - z) - d / 2) < 0.02f; }  // on an upright cylinder

struct Range { const char* name; float usual, lo, hi; };
struct Part {
    const char* name;
    std::vector<Range> sizes;
    std::vector<const char*> optional;  // steps that can be put in or left out (the sketch goes with it)
    std::function<Maker(const Sizes&, const std::map<std::string, bool>&)> make;
};

// Everything the user can change without picking anything again goes from one design to the other.
void takeNumbers(Document& to, const Document& from) {
    for (const Feature& g : from.features) {
        Feature* f = to.find(g.id);
        if (!f) continue;
        std::map<std::string, float> value;
        Feature copy = g;
        visitNumbers(copy, [&](const std::string& k, float& v) { value[k] = v; });
        const float offset = f->planeOffset;
        visitNumbers(*f, [&](const std::string& k, float& v) { v = value[k]; });
        f->plane.origin = Vector3Add(f->plane.origin, Vector3Scale(f->plane.n, f->planeOffset - offset));
        f->count = g.count;
        if (f->type != FeatureType::Sketch) continue;
        std::vector<Shape> shapes = g.shapes;
        if (g.planeName == "Face")  // the drawing is the same, seen from where each of the planes has its origin
            for (Shape& s : shapes) {
                const Vector2 off = Vector2Subtract(f->plane.to2D(g.plane.to3D({0, 0})), Vector2{0, 0});
                translateShape(s, off);
            }
        f->shapes = shapes;
    }
}

std::vector<Part> parts() {
    std::vector<Part> out;
    // A wall bracket: an L with a rounded inside corner, holes in both legs with bevelled rims, a rib, rounded corners.
    out.push_back({"bracket",
        {{"foot", 60, 45, 90}, {"wall", 50, 40, 80}, {"thick", 6, 4, 9}, {"wide", 40, 30, 60}, {"in", 5, 2, 8}, {"corner", 6, 3, 9}, {"hole", 6, 4, 8}, {"rim", 1, 0.5f, 1.5f}, {"slot", 14, 8, 18}},
        {"Slot", "Corners", "Rib"},
        [](const Sizes& s, const std::map<std::string, bool>& with) {
            const float L = s[0], H = s[1], T = s[2], W = s[3], hole = s[6];
            Maker m;
            const int base = m.sketch("Profile", frontPlane(), "Front", {outline({{0, 0}, {L, 0}, {L, T}, {T, T}, {T, H}, {0, H}})});
            m.extrude("L", base, W);
            m.round("Inside", s[4], [&](Vector3 p) { return same(p.x, T) && same(p.y, T); });
            m.id("Foot corners"); m.id("Slot sketch"); m.id("Slot"); m.id("Rib sketch"); m.id("Rib");
            const int hs = m.onFace("Hole sketch", {L - 12, T, W / 2}, {0, 1, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({L - 12, T, 9}), hole)}; });
            const int cut = m.through("Hole", hs);
            m.pattern("Holes", cut, 2, -(W - 18), 1);
            m.at("Holes").direction = 1;
            if (with.at("Slot")) {
                const int ss = m.onFace("Slot sketch", {T, H - 14, W / 2}, {1, 0, 0}, [&](const SketchPlane& p) {
                    const Vector2 c = p.to2D({T, H - 14, W / 2});
                    const Vector2 u = Vector2Subtract(p.to2D({T, H - 14, W / 2 + 1}), c);
                    Shape q; q.type = ShapeType::Slot; q.pos = Vector2Subtract(c, Vector2Scale(u, s[8] / 2)); q.pos2 = Vector2Add(c, Vector2Scale(u, s[8] / 2)); q.diameter = 5;
                    return std::vector<Shape>{q};
                });
                m.through("Slot", ss);
            }
            if (with.at("Rib")) {
                SketchPlane mid = frontPlane();
                mid.origin.z = W / 2;
                Shape l = outline({{T, H * 0.6f}, {L * 0.6f, T}});
                l.closed = false;
                Feature f;
                f.sketchId = m.sketch("Rib sketch", mid, "Front", {l}); f.shapeId = 1; f.distance = 4;
                m.at("Rib sketch").planeOffset = W / 2;
                m.add(f, FeatureType::Rib, "Rib");
            }
            m.round("Rims", s[7], [&](Vector3 p) { return same(p.y, T) && (round(p, L - 12, 9, hole) || round(p, L - 12, W - 9, hole)); }, true);
            m.id("Corners");
            if (with.at("Corners")) m.round("Corners", s[5], [&](Vector3 p) { return same(p.x, L) && (same(p.z, 0) || same(p.z, W)) ; });
            m.round("Bottom", 1, [&](Vector3 p) { return same(p.y, 0); }, true, false);
            return m;
        }});
    // A box: rounded corners, hollow, four posts on the floor inside with a hole in each, a row of vents, a rounded foot.
    out.push_back({"housing",
        {{"wide", 80, 60, 120}, {"deep", 50, 45, 80}, {"high", 30, 20, 45}, {"corner", 6, 4, 9}, {"wall", 2, 1.5f, 3}, {"post", 7, 6, 9}, {"screw", 3, 2.5f, 4}, {"foot", 1, 0.5f, 1.4f}, {"tall", 12, 8, 15}},
        {"Vent", "Foot", "Lip"},
        [](const Sizes& s, const std::map<std::string, bool>& with) {
            const float W = s[0], D = s[1], H = s[2], t = s[4], post = s[5], in = 9;
            Maker m;
            m.extrude("Block", m.sketch("Outline", topPlane(), "Top", {box(0, 0, W, D, s[3])}), H);
            m.id("Foot"); m.id("Vent sketch"); m.id("Vent"); m.id("Vents");
            if (with.at("Foot")) m.round("Foot", s[7], [&](Vector3 p) { return same(p.y, 0); });
            m.build();
            Feature sh;
            sh.wall = t; sh.edges = {{{W / 2, H, -D / 2}, {W / 2, H, -D / 2}, {0, 1, 0}, {0, 0, 0}, false}};
            m.add(sh, FeatureType::BodyShell, "Hollow");
            const int ps = m.onFace("Post sketch", {W / 2, t, -D / 2}, {0, 1, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({in, t, -in}), post)}; });
            const int one = m.extrude("Post", ps, s[8]);
            m.pattern("Posts", one, 2, W - 2 * in, 0);
            m.at("Posts").count2 = 2; m.at("Posts").spacing2 = D - 2 * in; m.at("Posts").direction2 = 1;
            m.build();
            const int hs = m.onFace("Screw sketch", {in, t + s[8], -in}, {0, 1, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({in, t + s[8], -in}), s[6])}; });
            Feature h;
            h.sketchId = hs; h.shapeId = 1; h.cut = true; h.holeThrough = false; h.distance = 6;
            const int hole = m.add(h, FeatureType::Hole, "Screw");
            m.pattern("Screws", hole, 2, W - 2 * in, 0);
            m.at("Screws").count2 = 2; m.at("Screws").spacing2 = D - 2 * in; m.at("Screws").direction2 = 1;
            if (with.at("Vent")) {
                const int vs = m.onFace("Vent sketch", {W / 2, H / 2, 0}, {0, 0, 1}, [&](const SketchPlane& p) {
                    const Vector2 c = p.to2D({W / 2 - 10, H - 9, 0});
                    return std::vector<Shape>{box(c.x, c.y - 3, 3, 6)};
                });
                const int vent = m.extrude("Vent", vs, -(t + 1), true);
                m.pattern("Vents", vent, 4, 6, 0);
            }
            m.round("Post feet", 1, [&](Vector3 p) { return same(p.y, t) && (round(p, in, -in, post) || round(p, W - in, -in, post) || round(p, in, -(D - in), post) || round(p, W - in, -(D - in), post)); });
            m.id("Lip");
            if (with.at("Lip")) m.round("Lip", 0.6f, [&](Vector3 p) { return same(p.y, H) && (same(p.x, 0) || same(p.x, W) || same(p.z, 0) || same(p.z, -D) || (std::min(p.x, W - p.x) < s[3] && std::min(-p.z, D + p.z) < s[3] && std::hypot(std::min(p.x, W - p.x) - s[3], std::min(-p.z, D + p.z) - s[3]) > s[3] - 0.05f)); }, true);
            return m;
        }});
    // A pulley: turned, with a bolt circle, a keyway, rounded and bevelled edges.
    out.push_back({"pulley",
        {{"hub", 12, 9, 15}, {"rim", 30, 26, 45}, {"thick", 8, 5, 12}, {"tall", 16, 14, 25}, {"bore", 5, 4, 6}, {"bolt", 5, 3, 6}, {"round", 1.5f, 0.5f, 2.5f}, {"key", 3, 2, 4}},
        {"Key", "Hub round"},
        [](const Sizes& s, const std::map<std::string, bool>& with) {
            const float R = s[1], r = s[0], T = s[2], H = s[3], b = s[4], at = (s[0] + s[1]) / 2;
            Maker m;
            Feature t;
            t.sketchId = m.sketch("Profile", frontPlane(), "Front", {outline({{b, 0}, {R, 0}, {R, T}, {r, T}, {r, H}, {b, H}})});
            t.shapeId = 1; t.axis = 1; t.angle = 360;
            m.add(t, FeatureType::Revolve, "Turn");
            m.id("Hub round"); m.id("Key sketch"); m.id("Key");
            if (with.at("Hub round")) m.round("Hub round", s[6], [&](Vector3 p) { return same(p.y, T) && round(p, 0, 0, 2 * r); });
            const int hs = m.onFace("Bolt sketch", {(r + R) / 2 + 2, T, 0}, {0, 1, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({at, T, 0}), s[5])}; });
            const int cut = m.through("Bolt", hs);
            m.pattern("Bolts", cut, 6, 0, 2);
            m.at("Bolts").circular = true; m.at("Bolts").angle = 360;
            if (with.at("Key")) {
                const int ks = m.onFace("Key sketch", {(b + r) / 2, H, 0}, {0, 1, 0}, [&](const SketchPlane& p) { const Vector2 c = p.to2D({0, H, 0}); return std::vector<Shape>{box(c.x, c.y - s[7] / 2, b + 2, s[7])}; });
                m.through("Key", ks);
            }
            m.round("Rim", 1, [&](Vector3 p) { return round(p, 0, 0, 2 * R) && (same(p.y, 0) || same(p.y, T)); }, true, false);
            m.round("Bolt rims", 0.6f, [&](Vector3 p) { return same(p.y, T) && std::fabs(std::hypot(p.x, p.z) - at) < s[5] / 2 + 0.01f && std::hypot(p.x, p.z) < R - 1.01f && std::hypot(p.x, p.z) > r + 0.01f && std::hypot(p.x, p.z) != at; }, true);
            m.round("Hub top", 0.8f, [&](Vector3 p) { return same(p.y, H) && round(p, 0, 0, 2 * r); });
            return m;
        }});
    // Sketch on a face on a face on a face: a block, an arm out of its side, a pin on the end of it, a hole in the pin, moved.
    out.push_back({"arm",
        {{"wide", 40, 30, 60}, {"deep", 30, 24, 40}, {"high", 25, 20, 40}, {"arm", 20, 12, 40}, {"pin", 10, 6, 18}, {"dia", 8, 6, 11}, {"hole", 3, 2, 4}, {"lift", 5, 1, 15}, {"round", 2, 1, 3}, {"cap", 4, 2, 6}},
        {"Lift", "Round", "Side cut"},
        [](const Sizes& s, const std::map<std::string, bool>& with) {
            const float W = s[0], D = s[1], H = s[2], up = with.at("Lift") ? s[7] : 0, y = H / 2 + up, z = -D / 2;
            Maker m;
            m.extrude("Block", m.sketch("Base", topPlane(), "Top", {box(0, 0, W, D)}), H);
            m.id("Side cut sketch"); m.id("Side cut"); m.id("Lift"); m.id("Round");
            if (with.at("Side cut")) m.extrude("Side cut", m.sketch("Side cut sketch", topPlane(), "Top", {box(-1, -1, 9, 7)}), 100, true);
            if (with.at("Lift")) { Feature f; f.move = {0, up, 0}; m.add(f, FeatureType::Move, "Lift"); }
            m.extrude("Arm", m.onFace("Arm sketch", {W, y, z}, {1, 0, 0}, [&](const SketchPlane& p) { const Vector2 c = p.to2D({W, y, z}); return std::vector<Shape>{box(c.x - 7, c.y - 7, 14, 14)}; }), s[3]);
            m.extrude("Pin", m.onFace("Pin sketch", {W + s[3], y, z}, {1, 0, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({W + s[3], y, z}), s[5])}; }), s[4]);
            const float end = W + s[3] + s[4];
            m.extrude("Cap", m.onFace("Cap sketch", {end, y, z}, {1, 0, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({end, y, z}), s[5] + 4)}; }), s[9]);
            m.extrude("Hole", m.onFace("Hole sketch", {end + s[9], y, z}, {1, 0, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({end + s[9], y, z}), s[6])}; }), -(s[9] + s[4]), true);
            if (with.at("Round")) m.round("Round", s[8], [&](Vector3 p) { return same(p.x, W) && std::fabs(std::max(std::fabs(p.y - y), std::fabs(p.z - z)) - 7) < 2e-3f; });
            m.round("Pin foot", 0.7f, [&](Vector3 p) { return same(p.x, W + s[3]) && std::fabs(std::hypot(p.y - y, p.z - z) - s[5] / 2) < 0.02f; });
            m.round("Block top", 1.5f, [&](Vector3 p) { return same(p.y, H + up) && (same(p.z, 0) || same(p.z, -D)); });
            return m;
        }});
    // Roundings on roundings: upright corners first, then the whole top rim that runs over them, a step cut into the side.
    out.push_back({"cover",
        {{"wide", 60, 45, 90}, {"deep", 40, 32, 60}, {"high", 15, 12, 25}, {"corner", 8, 5, 11}, {"rim", 2, 1, 3}, {"boss", 14, 10, 18}, {"tall", 6, 3, 12}, {"bore", 6, 4, 8}, {"lean", 3, 1, 8}},
        {"Boss", "Under", "Pull"},
        [](const Sizes& s, const std::map<std::string, bool>& with) {
            const float W = s[0], D = s[1], c = s[3];
            float H = s[2];
            Maker m;
            m.extrude("Block", m.sketch("Base", topPlane(), "Top", {box(0, 0, W, D)}), H);
            m.id("Pull"); m.id("Boss sketch"); m.id("Boss"); m.id("Bore sketch"); m.id("Bore"); m.id("Boss foot"); m.id("Under");
            if (with.at("Pull")) {
                m.build();
                Feature f;
                f.distance = 4; f.edges = {{{W / 2, H, -D / 2}, {W / 2, H, -D / 2}, {0, 1, 0}, {0, 0, 0}, false}};
                m.add(f, FeatureType::PressPull, "Pull");
                H += 4;
            }
            m.round("Corners", c, [&](Vector3 p) { return (same(p.x, 0) || same(p.x, W)) && (same(p.z, 0) || same(p.z, -D)); });
            auto rim = [&](Vector3 p) {
                const float x = std::min(p.x, W - p.x), z = std::min(-p.z, D + p.z);
                return std::fabs(x) < 2e-3f || std::fabs(z) < 2e-3f || (x < c && z < c && std::hypot(x - c, z - c) > c - 0.1f);
            };
            m.round("Rim", s[4], [&](Vector3 p) { return same(p.y, H) && rim(p); });
            if (with.at("Boss")) {
                m.extrude("Boss", m.onFace("Boss sketch", {W / 2, H, -D / 2}, {0, 1, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({W / 2, H, -D / 2}), s[5])}; }), s[6]);
                m.extrude("Bore", m.onFace("Bore sketch", {W / 2, H + s[6], -D / 2}, {0, 1, 0}, [&](const SketchPlane& p) { return std::vector<Shape>{ring(p.to2D({W / 2, H + s[6], -D / 2}), s[7])}; }), -(s[6] + 5), true);
                m.round("Boss foot", 1.5f, [&](Vector3 p) { return same(p.y, H) && round(p, W / 2, -D / 2, s[5]); });
            }
            if (with.at("Under")) m.round("Under", 0.8f, [&](Vector3 p) { return same(p.y, 0) && rim(p); }, true);
            return m;
        }});
    return out;
}

}  // namespace

int checkEdits() {
    int failures = 0;
    std::mt19937 dice(11);
    const bool all = std::getenv("PCAD_EDITS") != nullptr;  // many more, and every one that goes wrong is told
    const int tries = all ? std::atoi(std::getenv("PCAD_EDITS")) : 12;
    const char* one = std::getenv("PCAD_PART");
    for (const Part& part : parts()) {
        if (one && std::string(one) != part.name) continue;
        int bad = 0;
        std::string first;
        for (int n = 0; n < tries; n++) {
            Sizes a, b;
            std::string what;
            std::map<std::string, bool> withA, withB;
            for (const Range& r : part.sizes) { a.push_back(r.usual); b.push_back(r.usual); }
            for (const char* o : part.optional) withA[o] = withB[o] = true;
            char buf[80];
            const int kind = n % 3;  // one number, all of them, a step put in
            if (kind == 0) {
                const size_t k = n / 3 % part.sizes.size();
                b[k] = n / 3 / part.sizes.size() % 2 ? part.sizes[k].lo : part.sizes[k].hi;
                std::snprintf(buf, sizeof buf, "%s %g to %g", part.sizes[k].name, a[k], b[k]);
                what = buf;
            } else if (kind == 1) {
                for (size_t k = 0; k < b.size(); k++) {
                    b[k] = std::round((part.sizes[k].lo + (part.sizes[k].hi - part.sizes[k].lo) * (dice() % 1000) / 1000.0f) * 10) / 10;
                    std::snprintf(buf, sizeof buf, "%s%s %g", k ? ", " : "", part.sizes[k].name, b[k]);
                    what += buf;
                }
            } else {
                const char* o = part.optional[n / 3 % part.optional.size()];
                (n / 3 / part.optional.size() % 2 ? withB : withA)[o] = false;
                what = std::string(withA[o] ? "take out " : "put in ") + o;
            }
            Maker from = part.make(a, withA), to = part.make(b, withB);
            from.build(); from.build();
            to.build(); to.build();
            std::string wrong;
            for (const Maker* m : {&from, &to})
                for (const auto& [id, e] : m->desk.errors()) wrong += "made at the new size: " + m->desk.doc.find(id)->name + ": " + e + "; ";
            Document& d = from.desk.doc;
            takeNumbers(d, to.desk.doc);
            // steps that only one of them has
            for (size_t i = 0; i < d.features.size();)
                if (!to.desk.doc.find(d.features[i].id)) d.features.erase(d.features.begin() + i);
                else i++;
            for (size_t i = 0; i < to.desk.doc.features.size(); i++)
                if (!d.find(to.desk.doc.features[i].id)) d.features.insert(d.features.begin() + i, to.desk.doc.features[i]);
            from.build();
            for (const auto& [id, e] : from.desk.errors()) wrong += d.find(id)->name + ": " + e + "; ";
            const std::string off = differs(to.desk.size(), from.desk.size());
            if (!off.empty()) wrong += off;
            else {
                from.build();
                const std::string later = differs(to.desk.size(), from.desk.size());
                if (!later.empty()) wrong += "the second time " + later;
            }
            if (wrong.empty()) continue;
            bad++;
            if (all && !off.empty())  // which step is the first that comes out differently?
                for (size_t k = 1; k <= d.features.size(); k++) {
                    Desk x, y;
                    x.doc = d; y.doc = to.desk.doc;
                    for (size_t j = k; j < d.features.size(); j++) x.doc.features[j].suppressed = y.doc.features[j].suppressed = true;
                    x.build(); y.build();
                    const std::string here = differs(y.size(), x.size());
                    if (here.empty()) continue;
                    wrong += " (from " + d.features[k - 1].name + ": " + here + ")";
                    if (std::getenv("PCAD_PICKS")) {  // where its edges are, and where they should be
                        const int id = d.features[k - 1].id;
                        auto list = [](const char* what, const std::vector<EdgeRef>& edges) {
                            for (const EdgeRef& e : edges) {
                                std::printf("      %-7s %.2f %.2f %.2f to %.2f %.2f %.2f ", what, e.a.x, e.a.y, e.a.z, e.b.x, e.b.y, e.b.z);
                                for (const auto& [p, q] : e.names) std::printf(" [%d/%d %s, %d/%d %s]", p.feature, p.source, p.role.c_str(), q.feature, q.source, q.role.c_str());
                                std::printf("\n");
                            }
                        };
                        list("picked", d.find(id)->edges);
                        list("found", x.now.foundEdges[id]);
                        list("lost", x.now.lostEdges[id]);
                        list("want", y.now.foundEdges[id]);
                    }
                    break;
                }
            if (first.empty()) first = what + ": " + wrong;
            if (all) std::printf("  %s %d: %s: %s\n", part.name, n, what.c_str(), wrong.c_str());
        }
        failures += bad > 0;
        std::printf("%s edits-%-18s %d changes, %d wrong %s\n", bad ? "FAIL" : "ok  ", part.name, tries, bad, first.c_str());
    }
    if (!one) {  // what is said when something can't be as it was
        std::string bad;
        auto want = [&](bool ok, const char* what) { if (!ok) bad += std::string(bad.empty() ? "" : ", ") + what; };
        for (const Part& part : parts()) {
            if (part.name != std::string("cover")) continue;
            Sizes usual;
            std::map<std::string, bool> with;
            for (const Range& r : part.sizes) usual.push_back(r.usual);
            for (const char* o : part.optional) with[o] = true;
            Maker m = part.make(usual, with);
            m.build(); m.build();
            const Document& doc = m.desk.doc;
            auto id = [&](const char* name) { for (const Feature& f : doc.features) if (f.name == name) return f.id; return -1; };
            auto after = [&](const std::function<void(Document&)>& change, const char* step, bool warning, const char* says) {
                Desk d;
                d.doc = doc;
                change(d.doc);
                d.build();
                const int at = d.doc.indexOf(id(step));
                return at >= 0 && d.now.errors[at].find(says) != std::string::npos && d.now.warning(at, id(step)) == warning;
            };
            want(m.desk.errors().empty(), "fine to begin with");
            want(after([&](Document& d) { d.find(id("Corners"))->edgeSize = 25; }, "Corners", true, "room for"), "a rounding that is too big");
            want(after([&](Document& d) { d.find(id("Block"))->suppressed = true; }, "Pull", false, "Block, which makes it, is switched off"), "a body that isn't there");
            want(after([&](Document& d) { deleteStep(d, id("Block")); }, "Boss sketch", true, "stays where it was"), "a sketch without its face");
            Document moved = doc;
            const int boss = doc.indexOf(id("Boss"));
            want(!moveStep(moved, id("Boss"), 0).empty() && moved.indexOf(id("Boss")) == boss, "a step before what it is made from");
            want(moveStep(moved, id("Under"), doc.indexOf(id("Boss sketch"))).empty() && moved.indexOf(id("Under")) < moved.indexOf(id("Boss sketch")), "a step moved");
            Desk d;
            d.doc = moved;
            d.build();
            want(differs(m.desk.size(), d.size()).empty() && d.errors().empty(), "the same part after moving a step");
        }
        failures += !bad.empty();
        std::printf("%s edits-%-18s %s\n", bad.empty() ? "ok  " : "FAIL", "told", bad.empty() ? "warnings, problems and moved steps" : bad.c_str());
    }
    return failures;
}
