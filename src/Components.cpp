// Components (see Components.h).

#include "Components.h"
#include "Modeler.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::vector<std::string> g_building;  // files being built right now, to catch a design that holds itself

struct Cached {
    long long stamp = 0;
    std::vector<float> verts;
    std::vector<uint32_t> tris;
    Color colour{0, 0, 0, 0};
};
std::map<std::string, Cached> g_cache;  // built component meshes, by file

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

bool componentMesh(const std::string& file, std::vector<float>& verts, std::vector<uint32_t>& tris, Color& colour,
                   std::string& error, int depth) {
    std::string key = norm(file);
    long long stamp = fileStamp(file);
    if (!stamp) { error = "can't find " + file; return false; }
    auto hit = g_cache.find(key);
    if (hit != g_cache.end() && hit->second.stamp == stamp) {
        verts = hit->second.verts;
        tris = hit->second.tris;
        colour = hit->second.colour;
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
    g_building.push_back(key);
    std::string notes;
    refreshComponents(sub, file, false, notes);  // its own components first
    BuildResult b = buildModel(sub);
    g_building.pop_back();
    if (b.empty || b.tris.empty()) {
        error = notes.empty() ? "that design has no solid bodies yet" : notes;
        return false;
    }
    verts.clear();
    tris.clear();
    std::map<std::tuple<float, float, float>, uint32_t> index;  // corners shared by triangles are one vertex
    for (const Triangle3& t : b.tris)
        for (Vector3 p : {t.a, t.b, t.c}) {  // our world is Y up, mesh files are Z up
            auto k = std::make_tuple(p.x, -p.z, p.y);
            auto it = index.find(k);
            if (it == index.end()) {
                it = index.emplace(k, (uint32_t)(verts.size() / 3)).first;
                verts.push_back(p.x);
                verts.push_back(-p.z);
                verts.push_back(p.y);
            }
            tris.push_back(it->second);
        }
    colour = sub.color;
    g_cache[key] = {stamp, verts, tris, colour};
    return true;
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
        std::vector<float> verts;
        std::vector<uint32_t> tris;
        Color c{0, 0, 0, 0};
        std::string err;
        if (!componentMesh(file, verts, tris, c, err, 1)) {
            if (!notes.empty()) notes += "; ";
            notes += f.name + ": " + err;
            continue;
        }
        f.meshVerts = std::move(verts);
        f.meshTris = std::move(tris);
        f.linkStamp = stamp;
        if (c.a && !doc.bodyColor(f.body).a) {  // the component's own colour, unless this body has one
            if (f.body <= 1) doc.color = c;
            else doc.bodyColors[f.body] = c;
        }
        updated++;
    }
    return updated;
}
