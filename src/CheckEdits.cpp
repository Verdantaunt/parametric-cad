// Checks that a finished part can be changed: every number up and back again, every step switched off and on, in one go and
// little by little. What comes back must be the part that was there, and what can't be built must say so.
#include "Check.h"
#include "Document.h"
#include "Modeler.h"
#include "raymath.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>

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
        if (std::fabs(s.volume - t.volume) > std::max(0.02, 2e-5 * std::fabs(s.volume))) {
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
    auto attempt = [&](const std::string& what, const std::function<void(Document&, float)>& change) {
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
            if (!wrong.count(id)) { std::printf("  error %-34s %s: %s\n", what.c_str(), direct.doc.find(id)->name.c_str(), e.c_str()); broke++; }
        {   // the whole thing from the start must be the same as the quick rebuild
            Desk whole;
            whole.doc = direct.doc;
            whole.build();
            const std::string d = differs(there, whole.size());
            if (!d.empty()) say(what, "built again: " + d);
            else if (whole.errors() != errors) say(what, "built again: other errors");
        }
        Desk again;  // through a file
        std::string err;
        if (!loadDocument(saveDocument(direct.doc), again.doc, err)) say(what, "does not open again: " + err);
        else {
            again.build();
            const std::string d = differs(there, again.size());
            if (!d.empty()) say(what, "opened again: " + d);
            change(again.doc, 0);
            again.build();
            const std::string back = differs(was, again.size());
            if (!back.empty()) say(what, "changed back: " + back);
            for (const auto& [id, e] : again.errors())
                if (!wrong.count(id)) say(what, "changed back, still: " + again.doc.find(id)->name + ": " + e);
        }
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

int checkEdits() { return 0; }
