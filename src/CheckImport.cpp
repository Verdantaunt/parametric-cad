// Checks for files that come in: broken meshes are repaired, and what is opened can be changed like a part made here.
#include "Check.h"
#include "MeshImport.h"
#include "MeshRepair.h"
#include "Modeler.h"
#include "raymath.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace {

double volumeOf(const BuildResult& r) {
    double v = 0;
    for (const BodyStats& b : bodyStats(r)) v += b.volume;
    return v;
}
double since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

}  // namespace

// One mesh file: opened, and then every bigger face pulled 0.5 mm in and out, and every edge between two flat faces rounded.
int tryMeshFile(const std::string& path) {
    const std::string name = path.substr(path.find_last_of("/\\") + 1);
    ImportedMesh mesh;
    std::string err;
    auto t0 = std::chrono::steady_clock::now();
    if (!readMeshFile(path, mesh, err)) { std::printf("FAIL %-22s %s\n", name.c_str(), err.c_str()); return 1; }
    const double read = since(t0);
    RepairReport repair;
    t0 = std::chrono::steady_clock::now();
    const bool whole = repairMesh(mesh, repair);
    std::printf("     %-22s %.0f ms, %d pieces, %s\n", name.c_str(), since(t0), repair.pieces, !whole ? "can't be repaired" : repair.changed() ? repair.text().c_str() : "nothing to repair");
    t0 = std::chrono::steady_clock::now();
    const bool straight = whole && straightenMesh(mesh);
    std::printf("     %-22s %.0f ms, %s\n", name.c_str(), since(t0), straight ? "straightened" : "straight already");
    if (const char* far = std::getenv("PCAD_REDUCE")) {
        const size_t had = mesh.tris.size() / 3;
        t0 = std::chrono::steady_clock::now();
        reduceMesh(mesh, std::atof(far));
        std::printf("     %-22s %.0f ms, %zu triangles of %zu left\n", name.c_str(), since(t0), mesh.tris.size() / 3, had);
    }
    Document doc;
    Feature f;
    f.id = doc.nextId++; f.type = FeatureType::Import; f.name = "Mesh1"; f.meshFile = name;
    f.meshVerts = std::move(mesh.verts); f.meshTris = std::move(mesh.tris);
    doc.features.push_back(f);
    std::shared_ptr<BuildMemory> memory = makeBuildMemory();
    t0 = std::chrono::steady_clock::now();
    BuildResult r = buildModel(doc, memory.get());
    const double built = since(t0);
    if (!r.errors[0].empty()) { std::printf("FAIL %-22s %zu triangles, read %.0f ms: %s\n", name.c_str(), doc.features[0].meshTris.size() / 3, read, r.errors[0].c_str()); return 1; }
    const double volume = volumeOf(r);

    Feature probe;
    probe.id = doc.nextId++; probe.type = FeatureType::PressPull; probe.name = "Probe";
    doc.features.push_back(probe);
    t0 = std::chrono::steady_clock::now();
    const BuildResult before = buildModelBefore(doc, probe.id, memory.get());
    const double faced = since(t0);
    struct Face { double area = 0, big = 0; EdgeRef at; bool flat = true; };
    std::map<int, Face> faces;
    for (size_t k = 0; k < before.tris.size(); k++) {
        const Triangle3& t = before.tris[k];
        const double a = Vector3Length(Vector3CrossProduct(Vector3Subtract(t.b, t.a), Vector3Subtract(t.c, t.a))) / 2;
        Face& face = faces[before.triFace[k]];
        face.area += a;
        if (a > face.big) { face.big = a; face.at.a = face.at.b = Vector3Scale(Vector3Add(Vector3Add(t.a, t.b), t.c), 1.0f / 3); face.at.n1 = t.normal; }
    }
    for (size_t k = 0; k < before.tris.size(); k++) if (faces[before.triFace[k]].big > 0 && Vector3DotProduct(before.tris[k].normal, faces[before.triFace[k]].at.n1) < 0.999f && faces[before.triFace[k]].area > 1) faces[before.triFace[k]].flat = false;
    std::vector<Face> list;
    double rest = 0;
    for (const auto& [id, face] : faces) if (face.area > 5) list.push_back(face); else rest += face.area;
    std::sort(list.begin(), list.end(), [](const Face& a, const Face& b) { return a.area > b.area; });
    std::printf("     %-22s %zu triangles, %.1f mm3, %zu faces of 5 mm2 and more (%.1f mm2 in %zu small ones), %zu edge pieces, read %.0f, built %.0f, faces %.0f ms\n", name.c_str(), r.tris.size(), volume,
                list.size(), rest, faces.size() - list.size(), r.edges.size(), read, built, faced);
    if (list.size() > 40) list.resize(40);
    int failed = 0, tried = 0;
    std::map<std::string, int> why;
    t0 = std::chrono::steady_clock::now();
    for (const Face& face : list)
        for (float d : {0.5f, -0.5f}) {
            if (since(t0) > 30000) break;
            doc.features[1].edges = {face.at};
            doc.features[1].distance = d;
            const BuildResult p = buildModel(doc, memory.get());
            const double grown = volumeOf(p) - volume, want = face.area * d;
            const bool ok = p.errors[1].empty() && std::fabs(grown - want) < 0.25 * std::fabs(want) + 1;
            tried++;
            if (ok) continue;
            failed++;
            char buf[200];
            std::snprintf(buf, sizeof buf, "pull %s: %s", face.flat ? "flat" : "round", p.errors[1].empty() ? "wrong size" : p.errors[1].c_str());
            if (!why[buf]++) std::printf("       first at %.1f %.1f %.1f, normal %.3f %.3f %.3f, area %.1f, grown %.1f of %.1f: %s\n", face.at.a.x, face.at.a.y, face.at.a.z, face.at.n1.x, face.at.n1.y, face.at.n1.z, face.area, grown, want, buf);
        }
    const double pulled = since(t0);
    // the longest edges, one at a time, with the pieces that carry on from them left to the program
    doc.features[1].type = FeatureType::EdgeFillet;
    doc.features[1].edgeSize = 0.5f;
    std::vector<size_t> edges(r.edges.size());
    for (size_t k = 0; k < edges.size(); k++) edges[k] = k;
    auto length = [&](size_t k) { return Vector3Distance(r.edges[k].first, r.edges[k].second); };
    std::sort(edges.begin(), edges.end(), [&](size_t a, size_t b) { return length(a) > length(b); });
    if (edges.size() > 40) edges.resize(40);
    t0 = std::chrono::steady_clock::now();
    int rounded = 0, notRounded = 0;
    for (size_t k : edges) {
        if (since(t0) > 30000) break;
        doc.features[1].edges = {{r.edges[k].first, r.edges[k].second, r.edgeNormals[k].first, r.edgeNormals[k].second, !r.edgeConvex[k]}};
        const BuildResult p = buildModel(doc, memory.get());
        const double grown = volumeOf(p) - volume;
        const bool ok = p.errors[1].empty() && std::fabs(grown) > 1e-6 && (grown < 0) == (bool)r.edgeConvex[k];
        rounded++;
        if (ok) continue;
        notRounded++;
        const std::string what = "round edge: " + (p.errors[1].empty() ? std::string("wrong size") : p.errors[1]);
        if (!why[what]++) std::printf("       first at %.1f %.1f %.1f, %.1f long: %s\n", r.edges[k].first.x, r.edges[k].first.y, r.edges[k].first.z, length(k), what.c_str());
    }
    for (const auto& [text, n] : why) std::printf("       %d x %s\n", n, text.c_str());
    std::printf("%s %-22s %d of %d pulls and %d of %d roundings failed (%.0f and %.0f ms each)\n", failed + notRounded ? "FAIL" : "ok  ", name.c_str(), failed, tried, notRounded, rounded, pulled / std::max(1, tried), since(t0) / std::max(1, rounded));
    return failed + notRounded ? 1 : 0;
}
