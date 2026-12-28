// Components (see Components.h).

#include "Components.h"
#include "Motion.h"
#include "raymath.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::vector<std::string> g_building;  // files being built right now, to catch a design that holds itself

struct Cached {
    long long     stamp = 0;
    ComponentData data;
};
std::map<std::string, Cached> g_cache;  // built components, by file

std::string norm(const std::string& p) {
    std::error_code ec;
    fs::path a = fs::weakly_canonical(fs::u8path(p), ec);
    return ec ? p : a.u8string();
}

}  // namespace

long long fileStamp(const std::string& file) {
    std::error_code ec;
    auto t = fs::last_write_time(fs::u8path(file), ec);
    if (ec) return 0;
    return (long long)t.time_since_epoch().count();
}

std::string componentRelPath(const std::string& file, const std::string& docPath) {
    if (docPath.empty()) return "";
    std::error_code ec;
    fs::path dir = fs::u8path(docPath).parent_path();
    fs::path rel = fs::relative(fs::u8path(file), dir, ec);
    if (ec || rel.empty()) return "";
    std::string r = rel.generic_u8string();
    if (r.rfind("../../../", 0) == 0) return "";  // far away: keep only the full path
    return r;
}

std::string componentFile(const Feature& f, const std::string& docPath) {
    if (!f.linkRel.empty() && !docPath.empty()) {
        fs::path p = (fs::u8path(docPath).parent_path() / fs::u8path(f.linkRel)).lexically_normal();
        p.make_preferred();  // one kind of slash (Windows: backslashes)
        std::error_code ec;
        if (fs::exists(p, ec)) return p.u8string();
    }
    return f.linkPath;
}

bool componentData(const std::string& file, ComponentData& out, std::string& error, int depth) {
    std::string key = norm(file);
    long long stamp = fileStamp(file);
    if (!stamp) { error = "can't find " + file; return false; }
    auto hit = g_cache.find(key);
    if (hit != g_cache.end() && hit->second.stamp == stamp) {
        out = hit->second.data;
        return true;
    }
    if (depth > 6) { error = "components nested too deep"; return false; }
    if (std::find(g_building.begin(), g_building.end(), key) != g_building.end()) {
        error = "it contains itself (directly or through another component)";
        return false;
    }
    std::ifstream in(fs::u8path(file), std::ios::binary);
    if (!in) { error = "can't open " + file; return false; }
    std::stringstream ss;
    ss << in.rdbuf();
    Document sub;
    if (!loadDocument(ss.str(), sub, error)) return false;
    for (Feature& f : sub.features) f.flatView = false;  // saved while its flat pattern was on the screen: the part is still the folded one
    g_building.push_back(key);
    std::string notes;
    refreshComponents(sub, file, false, notes);  // its own components first
    BuildResult b = buildModel(sub);
    g_building.pop_back();
    if (b.empty || b.tris.empty()) {
        error = notes.empty() ? "that design has no solid bodies yet" : notes;
        return false;
    }
    if (!b.timedOut.empty()) {  // half a part must not slip in unnoticed
        const Feature* f = sub.find(*b.timedOut.begin());
        error = (f ? f->name : std::string("a step")) + " in that design took too long and was stopped. Open the design, right-click that step and let it run to the end";
        return false;
    }
    out = {};
    out.lo = b.boundsMin;
    out.hi = b.boundsMax;
    for (size_t k = 0; k < b.bodyIds.size(); k++) {
        LinkPart part;
        part.source = b.bodyIds[k];
        part.first = (uint32_t)out.tris.size();
        if (auto n = sub.bodyNames.find(part.source); n != sub.bodyNames.end()) part.name = n->second;
        if (const Component* c = sub.componentOf(part.source)) {
            for (const Component* k = c; k && part.path.size() < 32; k = k->parent >= 0 ? sub.component(k->parent) : nullptr) part.path.insert(part.path.begin(), k->name);
            if (const Feature* in = sub.find(c->id); in && c->inserted)  // it may hold components of its own
                for (const LinkPart& p : in->parts)
                    if (p.body == part.source) part.path.insert(part.path.end(), p.path.begin(), p.path.end());
        }
        std::map<std::tuple<float, float, float>, uint32_t> index;  // corners shared by triangles are one vertex
        for (size_t t = b.bodyTris[k].first; t < b.bodyTris[k].second; t++)
            for (Vector3 p : {b.tris[t].a, b.tris[t].b, b.tris[t].c}) {  // our world is Y up, mesh files are Z up
                auto at = std::make_tuple(p.x, -p.z, p.y);
                auto it = index.find(at);
                if (it == index.end()) {
                    it = index.emplace(at, (uint32_t)(out.verts.size() / 3)).first;
                    out.verts.insert(out.verts.end(), {p.x, -p.z, p.y});
                }
                out.tris.push_back(it->second);
            }
        part.end = (uint32_t)out.tris.size();
        out.parts.push_back(part);
        out.colours.push_back(sub.bodyColor(part.source));
    }
    g_cache[key] = {stamp, out};
    return true;
}

void fillComponent(Document& doc, Feature& f, const ComponentData& data, bool isNew) {
    auto colour = [&](int body, Color c) {
        if (!c.a || doc.bodyColor(body).a) return;  // its own colour, unless this body was given one here
        if (body <= 1) doc.color = c;
        else doc.bodyColors[body] = c;
    };
    f.meshVerts = data.verts;
    f.meshTris = data.tris;
    if (f.parts.empty() && !isNew) {
        if (!data.colours.empty()) colour(f.body, data.colours[0]);
        return;
    }
    std::vector<LinkPart> old = std::move(f.parts);
    f.parts.clear();
    bool any = false;
    for (const Feature& o : doc.features) any = any || (o.type != FeatureType::Sketch && o.type != FeatureType::Construct);
    int next = any ? doc.maxBody() : 0;
    for (const LinkPart& p : old) next = std::max(next, p.body);
    for (size_t k = 0; k < data.parts.size(); k++) {
        LinkPart p = data.parts[k];
        auto was = std::find_if(old.begin(), old.end(), [&](const LinkPart& o) { return o.source == p.source; });
        p.body = was != old.end() ? was->body : ++next;
        if (was == old.end()) {
            std::string name = !p.name.empty() ? p.name : data.parts.size() == 1 ? f.name : f.name + " " + std::to_string(p.source);
            doc.bodyNames[p.body] = name;
            if (p.body <= 1) doc.color = {0, 0, 0, 0};
            else doc.bodyColors.erase(p.body);
        }
        colour(p.body, data.colours[k]);
        f.parts.push_back(p);
    }
    if (!f.parts.empty()) f.body = f.parts[0].body;
}

int refreshComponents(Document& doc, const std::string& docPath, bool force, std::string& notes) {
    int updated = 0;
    for (Feature& f : doc.features) {
        if (f.type != FeatureType::Import || f.linkPath.empty()) continue;
        std::string file = componentFile(f, docPath);
        long long stamp = fileStamp(file);
        if (!stamp) {
            if (!notes.empty()) notes += "; ";
            notes += f.name + ": can't find " + file + " (using the last copy)";
            continue;
        }
        if (!force && stamp == f.linkStamp && !f.meshTris.empty()) continue;
        ComponentData data;
        std::string err;
        if (!componentData(file, data, err, 1)) {
            if (!notes.empty()) notes += "; ";
            notes += f.name + ": " + err;
            continue;
        }
        fillComponent(doc, f, data);
        f.linkStamp = stamp;
        updated++;
    }
    if (updated) syncComponents(doc);
    return updated;
}

std::vector<int> joinedBodies(const Document& doc, const BuildResult& r, int body) {
    const StillAssembly still(doc, r);
    // down to the body everything stands on, then up again
    int root = body;
    for (int depth = 0; depth < kLongestChain; depth++) {
        const Feature* j = placingJoint(doc, r, root);
        if (!j || j->sourceId < 1 || doc.sameUnit(j->sourceId, root)) break;
        root = j->sourceId;
    }
    std::vector<int> out = carriedBodies(doc, r, root);
    out.push_back(root);
    std::sort(out.begin(), out.end());
    return out;
}

static bool touches(const Feature& f, const std::set<int>& bodies) {
    if (f.type == FeatureType::Sketch || f.type == FeatureType::Construct) return false;
    if (f.body == 0) return true;  // a cut through everything
    for (const LinkPart& p : f.parts) if (bodies.count(p.body)) return true;
    for (int b : f.moveBodies) if (bodies.count(b)) return true;
    for (int b : f.copyBodies) if (bodies.count(b)) return true;
    if (!f.parts.empty() || !f.moveBodies.empty()) return false;
    if (bodies.count(std::max(1, f.body)) || (f.type == FeatureType::Move && bodies.count(f.copyBody))) return true;
    return (f.type == FeatureType::Joint || f.type == FeatureType::Combine || f.type == FeatureType::Split || f.type == FeatureType::Thicken || f.type == FeatureType::FitGap || (f.type == FeatureType::Bounding && f.sourceId > 0)) && bodies.count(f.sourceId);
}

int placeBodies(Document& doc, const std::vector<int>& bodies, Vector3 by, int end) {
    const std::set<int> all(bodies.begin(), bodies.end());
    const int n = end < 0 ? (int)doc.features.size() : std::min(end, (int)doc.features.size());
    auto shift = [&](Feature& f) {
        f.move = Vector3Add(f.move, by);
        if (by.x) f.exprs.erase("moveX");
        if (by.y) f.exprs.erase("moveY");
        if (by.z) f.exprs.erase("moveZ");
        return f.id;
    };
    // Only inserted designs, as they came (joints don't count: they put things where their faces are)
    std::vector<int> placed;
    std::set<int> covered;
    bool asTheyCame = true;
    for (int i = 0; i < n && asTheyCame; i++) {
        const Feature& f = doc.features[i];
        if (f.suppressed || f.type == FeatureType::Joint || !touches(f, all)) continue;
        asTheyCame = f.type == FeatureType::Import && !f.parts.empty() && !f.cut;
        placed.push_back(i);
        for (const LinkPart& p : f.parts) covered.insert(p.body);
    }
    if (asTheyCame && covered == all) {
        for (int i : placed) shift(doc.features[i]);
        for (Feature& f : doc.features) {  // joints among them: the faces they were picked on went along
            if (f.type != FeatureType::Joint || !all.count(f.body) || !all.count(f.sourceId)) continue;
            for (EdgeRef& e : f.edges) e.a = Vector3Add(e.a, by);
            if (Vector3Distance(f.hingeA, f.hingeB) > 1e-4f) { f.hingeA = Vector3Add(f.hingeA, by); f.hingeB = Vector3Add(f.hingeB, by); }
        }
        return doc.features[placed.back()].id;
    }
    for (int i = n - 1; i >= 0; i--) {
        Feature& f = doc.features[i];
        if (f.suppressed || !touches(f, all)) continue;
        if (f.type == FeatureType::Move && !f.copyBody && f.copyBodies.empty() && std::set<int>(f.moveBodies.begin(), f.moveBodies.end()) == all) return shift(f);
        break;
    }
    Feature f;
    f.id = doc.nextId++;
    f.type = FeatureType::Move;
    int count = 1;
    for (const Feature& o : doc.features) count += o.type == FeatureType::Move && !o.moveBodies.empty();
    f.name = "Position" + std::to_string(count);
    f.angle = 0;
    f.body = bodies.empty() ? 1 : bodies[0];
    f.moveBodies = bodies;
    f.move = by;
    doc.features.insert(doc.features.begin() + n, f);
    return f.id;
}

void deleteComponent(Document& doc, int id) {
    const Component* c = doc.component(id);
    if (!c) return;
    const std::vector<int> bodies = doc.inside(*c);
    const std::set<int> all(bodies.begin(), bodies.end());
    std::set<int> gone;
    for (const Component& k : doc.components)
        if (k.id == id || (!k.bodies.empty() && all.count(k.bodies[0]))) gone.insert(k.id);
    std::vector<Feature>& list = doc.features;
    for (Feature& f : list)
        if (f.moveBodies.size() > 1) {  // a move of more than this goes on with the others
            std::vector<int> rest;
            for (int b : f.moveBodies) if (!all.count(b)) rest.push_back(b);
            if (!rest.empty()) { f.moveBodies = rest; f.body = rest[0]; }
        }
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Feature& f) { return gone.count(f.id) || (f.body != 0 && touches(f, all)); }), list.end());
    for (int b : all) {
        doc.bodyNames.erase(b);
        doc.bodyColors.erase(b);
        if (b == 1) doc.color = {0, 0, 0, 0};
    }
    doc.okTouch.erase(std::remove_if(doc.okTouch.begin(), doc.okTouch.end(), [&](const std::pair<int, int>& p) { return all.count(p.first) || all.count(p.second); }), doc.okTouch.end());
    for (RigidGroup& g : doc.rigidGroups) g.bodies.erase(std::remove_if(g.bodies.begin(), g.bodies.end(), [&](int b) { return all.count(b) > 0; }), g.bodies.end());
    doc.components.erase(std::remove_if(doc.components.begin(), doc.components.end(), [&](const Component& k) { return gone.count(k.id) > 0; }), doc.components.end());
}
