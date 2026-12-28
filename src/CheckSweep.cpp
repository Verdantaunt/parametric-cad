// `--check --only sweep [pull|push|delete|round ...] [near:x,y,z] part.pcad demo8 ...`: does the same thing to every face and every edge of finished
// parts, one at a time, and tells where the result has a fault: a leak, thin lines, slivers of faces beside the change, or a size that can't be right.
// Not a part of the normal check (it takes a while and prints what is there to improve); what it finds gets a check of its own in CheckMend.cpp.
#include "Check.h"
#include "CheckMaker.h"

#include <chrono>
#include <cstring>
#include <fstream>
#include <set>

namespace {

constexpr float kFilm = -0.9987f;

struct Seen {
    double volume = 0;
    int    films = 0;    // edges with the part on one side and nothing on the other (a sharp blade of 3 degrees or more is a real edge)
    int    slivers = 0;  // faces so narrow that they only show as a line
    int    open = 0;
    Vector3 film{0, 0, 0}, sliver{0, 0, 0};
};

// What is on this part that was not on `before` at the same place
Seen look(const BuildResult& r, const std::vector<int>& face, const Seen* before, const std::vector<Vector3>* oldSlivers, std::vector<Vector3>* slivers) {
    Seen s;
    s.volume = volume(r);
    for (size_t k = 0; k < r.edges.size(); k++)
        if (Vector3Distance(r.edges[k].first, r.edges[k].second) > 0.2f && Vector3DotProduct(r.edgeNormals[k].first, r.edgeNormals[k].second) < kFilm)
            if (!s.films++) s.film = r.edges[k].first;
    if (before) s.films = std::max(0, s.films - before->films);
    std::map<std::tuple<float, float, float, float, float, float>, int> sides;
    for (const Triangle3& t : r.tris)
        for (auto [a, b] : {std::pair{t.a, t.b}, std::pair{t.b, t.c}, std::pair{t.c, t.a}}) {
            sides[{a.x, a.y, a.z, b.x, b.y, b.z}]++;
            sides[{b.x, b.y, b.z, a.x, a.y, a.z}]--;
        }
    for (const auto& [side, n] : sides) if (n) s.open++;
    s.open /= 2;
    // narrow faces: their area against the length of their border
    struct Face { double area = 0, border = 0; Vector3 at{0, 0, 0}; };
    std::map<int, Face> faces;
    std::map<std::tuple<float, float, float, float, float, float>, int> of;
    for (size_t t = 0; t < r.tris.size() && t < face.size(); t++) {
        const Triangle3& c = r.tris[t];
        for (auto [a, b] : {std::pair{c.a, c.b}, std::pair{c.b, c.c}, std::pair{c.c, c.a}}) of[{a.x, a.y, a.z, b.x, b.y, b.z}] = face[t];
    }
    for (size_t t = 0; t < r.tris.size() && t < face.size(); t++) {
        const Triangle3& c = r.tris[t];
        Face& f = faces[face[t]];
        f.area += Vector3Length(Vector3CrossProduct(Vector3Subtract(c.b, c.a), Vector3Subtract(c.c, c.a))) / 2;
        f.at = c.a;
        for (auto [a, b] : {std::pair{c.a, c.b}, std::pair{c.b, c.c}, std::pair{c.c, c.a}})
            if (auto o = of.find({b.x, b.y, b.z, a.x, a.y, a.z}); o != of.end() && o->second != face[t]) f.border += Vector3Distance(a, b);
    }
    // only the ones that are drawn as lines count
    std::set<std::tuple<float, float, float, float, float, float>> drawn;
    for (const auto& [a, b] : r.edges) { drawn.insert({a.x, a.y, a.z, b.x, b.y, b.z}); drawn.insert({b.x, b.y, b.z, a.x, a.y, a.z}); }
    std::map<int, double> lined;
    for (const auto& [side, id] : of) {
        const auto& [ax, ay, az, bx, by, bz] = side;
        if (auto o = of.find({bx, by, bz, ax, ay, az}); o != of.end() && o->second != id && drawn.count(side)) lined[id] += Vector3Distance({ax, ay, az}, {bx, by, bz});
    }
    for (const auto& [id, f] : faces) {
        if (f.border < 1 || lined[id] < 0.6 * f.border || 2 * f.area > 0.02 * f.border) continue;
        if (slivers) slivers->push_back(f.at);
        if (oldSlivers && std::any_of(oldSlivers->begin(), oldSlivers->end(), [&, at = f.at](Vector3 o) { return Vector3Distance(o, at) < 5; })) continue;
        if (!s.slivers++) s.sliver = f.at;
    }
    return s;
}

struct Spot { double area = 0, big = 0; EdgeRef at; bool flat = true; int body = 1; };

}  // namespace

int sweepPart(const std::string& name, Document doc, const std::string& what) {
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);  // (what it found so far, also when it is stopped)
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
    applyParameters(doc);
    updateAttachedPlanes(doc);
    std::shared_ptr<BuildMemory> memory = makeBuildMemory();
    rememberPicks(doc, buildModel(doc, memory.get()));
    Feature probe;
    probe.id = doc.nextId++; probe.type = FeatureType::PressPull; probe.name = "Probe";
    doc.features.push_back(probe);
    const BuildResult start = buildModelBefore(doc, probe.id, memory.get());
    std::vector<Vector3> oldSlivers;
    const Seen was = look(start, start.triFace, nullptr, nullptr, &oldSlivers);
    std::map<int, Spot> found;
    for (size_t b = 0; b < start.bodyTris.size(); b++)
        for (size_t k = start.bodyTris[b].first; k < start.bodyTris[b].second; k++) {
            const Triangle3& t = start.tris[k];
            const double a = Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2;
            Spot& f = found[start.triFace[k]];
            f.area += a;
            f.body = start.bodyIds[b];
            if (a > f.big) { f.big = a; f.at.a = f.at.b = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3); f.at.n1 = t.normal; }
        }
    for (size_t k = 0; k < start.tris.size(); k++) {
        const Triangle3& t = start.tris[k];
        Spot& f = found[start.triFace[k]];
        if (Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) > 0.02f && Vector3DotProduct(t.normal, f.at.n1) < 0.9999f) f.flat = false;
    }
    std::vector<Spot> spots;
    for (const auto& [id, f] : found) if (f.area > 1) spots.push_back(f);
    std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.area > b.area; });
    Vector3 near;
    const size_t at = what.find("near:");
    const bool one = at != std::string::npos && std::sscanf(what.c_str() + at, "near:%f,%f,%f", &near.x, &near.y, &near.z) == 3;  // (only what is there)
    if (one) spots.erase(std::remove_if(spots.begin(), spots.end(), [&](const Spot& f) { return Vector3Distance(f.at.a, near) > 0.05f; }), spots.end());
    const size_t most = 45;
    std::printf("== %s: %zu triangles, %.0f mm3, %zu faces, %zu edges, %d films, %zu slivers, %d open\n", name.c_str(), start.tris.size(), was.volume, spots.size(), start.edges.size(), was.films, oldSlivers.size(), was.open);
    int faults = 0, tried = 0, refused = 0;
    std::map<std::string, int> said;
    // Try the step that `doc` ends with now. want: how much the part should grow, if that is known.
    const auto attempt = [&](const std::string& label, const EdgeRef& at, double want, double slack) {
        const auto t0 = Clock::now();
        const BuildResult r = buildModel(doc, memory.get());
        const double ms = since(t0);
        tried++;
        const std::string error = r.errors.back();
        if (!error.empty() && !r.warning(r.errors.size() - 1, probe.id)) { refused++; said[label.substr(0, label.find(' ')) + ": " + error]++; return r; }
        // (the faces of the result, as the next step would see them)
        Document next = doc;
        Feature last = probe;
        last.id = next.nextId++;
        next.features.push_back(last);
        const BuildResult after = buildModelBefore(next, last.id, memory.get());
        const Seen s = look(after, after.triFace, &was, &oldSlivers, nullptr);
        const double grown = s.volume - was.volume;
        if (one) std::ofstream("sweep-" + label.substr(0, label.find(' ')) + label.substr(label.find(' ') + 1, 4) + ".pcad", std::ios::binary) << saveDocument(doc);  // (to have a look at it)
        std::string bad;
        char buf[200];
        if (s.open > was.open) bad += " LEAK " + std::to_string(s.open);
        if (s.films) { std::snprintf(buf, sizeof buf, " FILMS %d (%.2f %.2f %.2f)", s.films, s.film.x, s.film.y, s.film.z); bad += buf; }
        if (s.slivers) { std::snprintf(buf, sizeof buf, " SLIVERS %d (%.2f %.2f %.2f)", s.slivers, s.sliver.x, s.sliver.y, s.sliver.z); bad += buf; }
        if (want && (grown / want < 1 - slack || grown / want > 15) && std::fabs(grown - want) > 0.5) { std::snprintf(buf, sizeof buf, " SIZE %.1f, about %.1f", grown, want); bad += buf; }
        if (ms > 4000) { std::snprintf(buf, sizeof buf, " SLOW %.0f ms", ms); bad += buf; }
        if (bad.empty()) return r;
        if (one) {  // where they are, to see what they have in common
            int told = 0;
            for (size_t k = 0; k < after.edges.size() && told < 12; k++) {
                const auto& [a, b] = after.edges[k];
                const Vector3 m1 = after.edgeNormals[k].first, m2 = after.edgeNormals[k].second;
                if (Vector3Distance(a, b) > 0.2f && Vector3DotProduct(m1, m2) < kFilm && ++told)
                    std::printf("      film %.4f %.4f %.4f - %.4f %.4f %.4f  between %.3f %.3f %.3f and %.3f %.3f %.3f\n", a.x, a.y, a.z, b.x, b.y, b.z, m1.x, m1.y, m1.z, m2.x, m2.y, m2.z);
            }
        }
        faults++;
        std::printf("  %-14s at %.2f %.2f %.2f n %.2f %.2f %.2f:%s\n", label.c_str(), at.a.x, at.a.y, at.a.z, at.n1.x, at.n1.y, at.n1.z, bad.c_str());
        return r;
    };
    const auto does = [&](const char* kind) { return what.empty() || what.find(kind) != std::string::npos; };
    const auto onFace = [&](FeatureType t, const Spot& f, float d) {
        Feature& p = doc.features.back();
        p = probe;
        p.type = t; p.body = f.body; p.edges = {f.at}; p.distance = d; p.pullRound = true;
    };
    for (size_t k = 0; k < spots.size() && k < most; k++) {
        const Spot& f = spots[k];
        for (const float d : {0.5f, 3.0f}) if (does("pull")) { onFace(FeatureType::PressPull, f, d); attempt(d < 1 ? "pull 0.5" : "pull 3", f.at, f.area * d, d < 1 ? 0.4 : 2); }
        if (does("push")) {
            for (const float d : {-0.5f, -3.0f}) { onFace(FeatureType::PressPull, f, d); attempt(d > -1 ? "push 0.5" : "push 3", f.at, f.area * d, d > -1 ? 0.4 : 2); }
            // as far as what is straight behind it
            float deep = 1e9f;
            if (f.flat)
                for (const Triangle3& t : start.tris) {
                    if (Vector3DotProduct(t.normal, f.at.n1) > -0.9999f) continue;
                    const float d = Vector3DotProduct(Vector3Subtract(f.at.a, t.a), f.at.n1);
                    const RayCollision hit = GetRayCollisionTriangle({Vector3Subtract(f.at.a, Vector3Scale(f.at.n1, 1e-3f)), Vector3Negate(f.at.n1)}, t.a, t.b, t.c);
                    if (hit.hit && d > 0.01f) deep = std::min(deep, d);
                }
            if (deep < 1e8f) { onFace(FeatureType::PressPull, f, -deep); char label[40]; std::snprintf(label, sizeof label, "push %.4g thru", deep); attempt(label, f.at, 0, 0); }
        }
        if (does("delete")) { onFace(FeatureType::DeleteFace, f, 0); attempt("delete", f.at, 0, 0); }
    }
    if (does("round")) {
        std::set<size_t> done;
        std::vector<size_t> order(start.edges.size());
        for (size_t k = 0; k < order.size(); k++) order[k] = k;
        const auto length = [&](size_t k) { return Vector3Distance(start.edges[k].first, start.edges[k].second); };
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return length(a) > length(b); });
        int count = 0;
        for (size_t k : order) {
            if (done.count(k) || (one && Vector3Distance(start.edges[k].first, near) > 0.05f) || length(k) < 0.3f || count >= (int)most) continue;
            count++;
            const EdgeRef e{start.edges[k].first, start.edges[k].second, start.edgeNormals[k].first, start.edgeNormals[k].second, !start.edgeConvex[k]};
            for (const float size : {0.5f, 2.0f}) {
                Feature& p = doc.features.back();
                p = probe;
                p.type = FeatureType::EdgeFillet; p.body = start.edgeBody[k]; p.edges = {e}; p.edgeSize = size;
                const BuildResult r = attempt(size < 1 ? "round 0.5" : "round 2", e, 0, 0);
                if (auto now = r.foundEdges.find(probe.id); now != r.foundEdges.end())
                    for (const EdgeRef& o : now->second)
                        for (size_t j = 0; j < start.edges.size(); j++)
                            if (Vector3Distance(Vector3Lerp(o.a, o.b, 0.5f), Vector3Lerp(start.edges[j].first, start.edges[j].second, 0.5f)) < 0.01f) done.insert(j);
            }
        }
    }
    for (const auto& [text, n] : said) std::printf("  %d x refused %s\n", n, text.c_str());
    std::printf("== %s: %d tried, %d refused, %d with a fault\n", name.c_str(), tried, refused, faults);
    std::fflush(stdout);
    return faults;
}
