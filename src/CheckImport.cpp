// Checks for files that come in: broken meshes are repaired, and what is opened can be changed like a part made here.
#include "Check.h"
#include "MeshImport.h"
#include "MeshRepair.h"
#include "Demos.h"
#include "ThreeMfExport.h"
#include "ThreeMfImport.h"
#include "Modeler.h"
#include "raymath.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <tuple>
#include <vector>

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
    std::vector<MeshBody> parts;
    std::string err, note;
    auto t0 = std::chrono::steady_clock::now();
    if (!readMeshBodies(path, parts, note, err)) { std::printf("FAIL %-22s %s\n", name.c_str(), err.c_str()); return 1; }
    const double read = since(t0);
    if (parts.size() > 1 || !note.empty()) {
        std::printf("     %-22s %zu parts. %s\n", name.c_str(), parts.size(), note.c_str());
        for (const MeshBody& p : parts) std::printf("       %s, %zu triangles, colour %d %d %d %d\n", p.name.c_str(), p.mesh.tris.size() / 3, p.color.r, p.color.g, p.color.b, p.color.a);
    }
    Document doc;
    Feature f;
    t0 = std::chrono::steady_clock::now();
    if (!meshFeature(parts[0], name, f)) { std::printf("FAIL %-22s can't be repaired\n", name.c_str()); return 1; }
    std::printf("     %-22s made ready in %.0f ms: %s\n", name.c_str(), since(t0), f.meshFixed.empty() ? "nothing to repair" : f.meshFixed.c_str());
    if (const char* far = std::getenv("PCAD_REDUCE")) f.meshReduce = (float)std::atof(far);
    f.id = doc.nextId++; f.name = "Mesh1";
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

namespace {

int s_failures = 0;

void report(bool ok, const std::string& name, const std::string& what) {
    std::printf("%s %-24s %s\n", ok ? "ok  " : "FAIL", name.c_str(), what.c_str());
    if (!ok) s_failures++;
}

using Soup = std::vector<std::array<Vector3, 3>>;  // triangles with corners of their own, as in an STL

Soup soupOf(const BuildResult& r) {
    Soup s;
    for (const Triangle3& t : r.tris) s.push_back({Vector3{t.a.x, -t.a.z, t.a.y}, Vector3{t.b.x, -t.b.z, t.b.y}, Vector3{t.c.x, -t.c.z, t.c.y}});
    return s;
}
ImportedMesh meshOf(const Soup& s) {  // corners in exactly the same spot are joined, as when a file is read
    ImportedMesh m;
    std::map<std::tuple<float, float, float>, uint32_t> at;
    for (const auto& t : s) {
        uint32_t v[3];
        for (int k = 0; k < 3; k++) {
            auto [it, fresh] = at.insert({{t[k].x, t[k].y, t[k].z}, (uint32_t)(m.verts.size() / 3)});
            if (fresh) m.verts.insert(m.verts.end(), {t[k].x, t[k].y, t[k].z});
            v[k] = it->second;
        }
        if (v[0] != v[1] && v[1] != v[2] && v[2] != v[0]) m.tris.insert(m.tris.end(), v, v + 3);
    }
    return m;
}
Soup boxSoup(Vector3 lo, Vector3 hi, bool inwards = false) {
    static const int side[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    Soup s;
    for (const auto& q : side) {
        Vector3 p[4];
        for (int k = 0; k < 4; k++) p[k] = {q[k] & 1 ? hi.x : lo.x, q[k] & 2 ? hi.y : lo.y, q[k] & 4 ? hi.z : lo.z};
        for (std::array<Vector3, 3> t : {std::array<Vector3, 3>{p[0], p[1], p[2]}, std::array<Vector3, 3>{p[0], p[2], p[3]}}) {
            if (inwards) std::swap(t[1], t[2]);
            s.push_back(t);
        }
    }
    return s;
}
Soup operator+(Soup a, const Soup& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

// The part as the app would open it from an STL of these triangles
bool opened(const Soup& s, Document& doc, double& volume, std::string& said) {
    Feature f;
    if (!meshFeature({"", {0, 0, 0, 0}, meshOf(s)}, "check.stl", f)) { said = "can't be repaired"; return false; }
    said = f.meshFixed.empty() ? "nothing to repair" : f.meshFixed;
    doc = {};
    f.id = doc.nextId++; f.name = "Mesh1";
    doc.features.push_back(f);
    const BuildResult r = buildModel(doc);
    if (!r.errors[0].empty()) { said += ", but: " + r.errors[0]; return false; }
    volume = volumeOf(r);
    return true;
}

void repairs(const std::string& name, const Soup& s, double want, const std::string& words, double slack = 1e-5) {
    Document d;
    double got = 0;
    std::string said;
    const bool ok = opened(s, d, got, said);
    char buf[80];
    std::snprintf(buf, sizeof buf, "%.2f mm3 (want %.2f): ", got, want);
    report(ok && std::fabs(got - want) <= slack * want && said.find(words) != std::string::npos, name, buf + said);
}

// Whole numbers from 0 to n, the same every time on every machine
struct Dice {
    uint32_t x = 1;
    uint32_t operator()(uint32_t n) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x % n; }
    float jitter(float by) { return by * ((int)(*this)(2001) - 1000) / 1000.0f; }
};

}  // namespace

int checkImport() {
    s_failures = 0;
    Document plate = makeDemo(6);
    updateAttachedPlanes(plate);
    const BuildResult made = buildModel(plate);
    const Soup part = soupOf(made);
    const double full = volumeOf(made);

    repairs("repair-nothing", part, full, "nothing to repair");
    {
        Soup s = part;
        for (auto& t : s) std::swap(t[1], t[2]);
        repairs("repair-inside-out", s, full, "the right way round");
    }
    {
        Soup s;
        for (const auto& t : part) if (t[0].z > 1e-4f || t[1].z > 1e-4f || t[2].z > 1e-4f) s.push_back(t);
        repairs("repair-no-floor", s, full, "covered");
    }
    repairs("repair-twice-there", part + Soup(part.begin(), part.begin() + part.size() / 3), full, "extra triangles");
    {
        Dice dice;
        Soup s = part;
        for (auto& t : s) for (Vector3& p : t) p = {p.x + dice.jitter(1e-4f), p.y + dice.jitter(1e-4f), p.z + dice.jitter(1e-4f)};
        repairs("repair-cracks", s, full, "small gaps");
    }
    {   // a corner of one triangle halfway along the edge of another
        Soup s;
        for (size_t k = 0; k < part.size(); k++) {
            const auto& t = part[k];
            if (k % 5 || Vector3Distance(t[0], t[1]) < 1) { s.push_back(t); continue; }
            const Vector3 mid = Vector3Scale(Vector3Add(t[0], t[1]), 0.5f);
            s.push_back({t[0], mid, t[2]});
            s.push_back({mid, t[1], t[2]});
        }
        repairs("repair-half-edges", s, full, "small gap");
    }
    const Soup a = boxSoup({0, 0, 0}, {20, 20, 20});
    repairs("repair-overlap", a + boxSoup({10, 5, 5}, {30, 15, 15}), 8000 + 1000, "melted 2 pieces");
    repairs("repair-hollow", a + boxSoup({5, 5, 5}, {15, 15, 15}, true), 7000, "nothing to repair");
    {
        Soup s = a + boxSoup({5, 5, 5}, {15, 15, 15}, true);
        for (auto& t : s) std::swap(t[1], t[2]);
        repairs("repair-hollow-inside-out", s, 7000, "the right way round");
    }
    repairs("repair-scrap", a + Soup{{Vector3{40, 0, 0}, Vector3{41, 0, 0}, Vector3{40, 1, 0}}}, 8000, "loose scrap");
    {   // damaged at random, a little of everything: always a closed solid of about the right size
        int bad = 0;
        double worst = 0;
        for (uint32_t seed = 1; seed <= 40; seed++) {
            Dice dice{seed * 7919};
            Soup s;
            for (auto t : part) {
                const uint32_t what = dice(60);
                if (what == 0) continue;
                if (what == 1) std::swap(t[1], t[2]);
                if (what == 2) s.push_back(t);
                if (what == 3) t[dice(3)].x += dice.jitter(5e-4f);
                s.push_back(t);
            }
            Document d;
            double got = 0;
            std::string said;
            if (!opened(s, d, got, said) || std::fabs(got - full) > 0.02 * full) { bad++; std::printf("       seed %u: %.1f, %s\n", seed, got, said.c_str()); }
            else worst = std::max(worst, std::fabs(got - full) / full);
        }
        char buf[120];
        std::snprintf(buf, sizeof buf, "%d of 40 went wrong, the others at most %.3f %% off", bad, 100 * worst);
        report(!bad, "repair-random", buf);
    }
    {
        const std::vector<ImportedMesh> p = loosePieces(meshOf(boxSoup({50, 0, 0}, {60, 10, 10}) + a + boxSoup({5, 5, 5}, {15, 15, 15}, true)));
        report(p.size() == 2 && p[0].tris.size() == 72 && p[1].tris.size() == 36, "loose-pieces", std::to_string(p.size()) + " pieces (want 2, the hollow in the first)");
    }
    {   // a tilted box with rounded numbers: its sides are flat again
        ImportedMesh m = meshOf(part);
        const Vector3 axis = Vector3Normalize({1, 2, 3});
        for (size_t k = 0; k < m.verts.size(); k += 3) {
            const Vector3 p = Vector3RotateByAxisAngle({m.verts[k], m.verts[k + 1], m.verts[k + 2]}, axis, 0.7f);
            const float v[3] = {p.x, p.y, p.z};
            for (int c = 0; c < 3; c++) m.verts[k + c] = std::round(v[c] * 1000) / 1000;
        }
        auto unevenness = [&](const ImportedMesh& x) {  // how far the big triangles beside each other are from lying in one plane
            double most = 0;
            auto at = [&](uint32_t v) { return Vector3{x.verts[3 * v], x.verts[3 * v + 1], x.verts[3 * v + 2]}; };
            struct Big { Vector3 p[3], n; };
            std::vector<Big> big;
            for (size_t i = 0; i < x.tris.size(); i += 3) {
                const Vector3 p = at(x.tris[i]), q = at(x.tris[i + 1]), r = at(x.tris[i + 2]), c = Vector3CrossProduct(Vector3Subtract(q, p), Vector3Subtract(r, p));
                if (Vector3Length(c) > 10) big.push_back({{p, q, r}, Vector3Normalize(c)});
            }
            for (const Big& a : big)
                for (const Big& b : big) {
                    if (Vector3DotProduct(a.n, b.n) < 0.99999f || std::fabs(Vector3DotProduct(a.n, Vector3Subtract(b.p[0], a.p[0]))) > 0.05f) continue;
                    for (Vector3 v : b.p) most = std::max(most, (double)std::fabs(Vector3DotProduct(a.n, Vector3Subtract(v, a.p[0]))));
                }
            return most;
        };
        const double before = unevenness(m);
        straightenMesh(m);
        const double after = unevenness(m);
        char buf[120];
        std::snprintf(buf, sizeof buf, "%.5f mm uneven, %.5f after", before, after);
        report(before > 4e-4 && after < before / 4, "straight-sides", buf);
    }
    {   // a finely divided ball: far fewer triangles, and still the ball
        ImportedMesh m;
        const int n = 60;
        for (int i = 0; i <= n; i++)
            for (int k = 0; k < (i % n ? 2 * n : 1); k++) {
                const double u = PI * i / n, v = PI * k / n;
                m.verts.insert(m.verts.end(), {(float)(20 * std::sin(u) * std::cos(v)), (float)(20 * std::sin(u) * std::sin(v)), (float)(20 * std::cos(u))});
            }
        auto id = [&](int i, int k) { return (uint32_t)(i == 0 ? 0 : i == n ? 1 + (n - 1) * 2 * n : 1 + (i - 1) * 2 * n + k % (2 * n)); };
        for (int i = 0; i < n; i++)
            for (int k = 0; k < 2 * n; k++) {
                if (i) m.tris.insert(m.tris.end(), {id(i, k), id(i + 1, k), id(i, k + 1)});
                if (i < n - 1) m.tris.insert(m.tris.end(), {id(i, k + 1), id(i + 1, k), id(i + 1, k + 1)});
            }
        const size_t had = m.tris.size() / 3;
        Document d;
        Feature f;
        const bool ok = meshFeature({"", {0, 0, 0, 0}, m}, "ball.stl", f);
        f.id = d.nextId++; f.name = "Mesh1"; f.meshReduce = 0.05f;
        d.features.push_back(f);
        const BuildResult r = buildModel(d);
        double most = 0;
        for (const Triangle3& t : r.tris) for (Vector3 p : {t.a, t.b, t.c}) most = std::max(most, std::fabs((double)Vector3Length({p.x, p.y - 20, p.z}) - 20));
        Document back;
        std::string err;
        const bool same = loadDocument(saveDocument(d), back, err) && buildModel(back).tris.size() == r.tris.size();
        char buf[140];
        std::snprintf(buf, sizeof buf, "%zu triangles of %zu left, at most %.3f mm away, %s from a file", r.tris.size(), had, most, same ? "the same" : "NOT the same");
        report(ok && r.errors[0].empty() && r.tris.size() * 4 < had && most < 0.1 && same, "fewer-triangles", buf);
    }
    {   // 3MF: out and in again, with names and colours
        const std::string path = "check-import.3mf";
        std::vector<Triangle3> one, two;
        for (const Triangle3& t : made.tris) { one.push_back(t); Triangle3 u = t; for (Vector3* p : {&u.a, &u.b, &u.c}) p->x += 100; two.push_back(u); }
        std::vector<MeshBody> back;
        std::string note, err;
        const bool ok = write3mf(path, std::vector<MfBody>{{"Lid", one, {200, 30, 40, 255}}, {"Box", two, {10, 20, 30, 255}}}) && readMeshBodies(path, back, note, err);
        std::remove(path.c_str());
        double v = 0;
        for (const MeshBody& b : back) { Feature f; Document d; if (meshFeature(b, path, f)) { f.id = 1; d.features.push_back(f); v += volumeOf(buildModel(d)); } }
        report(ok && back.size() == 2 && back[0].name == "Lid" && back[0].color.r == 200 && back[1].name == "Box" && back[1].color.b == 30 && std::fabs(v - 2 * full) < 1e-3 * full, "3mf-round-trip",
               std::to_string(back.size()) + " parts, " + std::to_string(v) + " mm3 " + err);
    }
    {   // the way Bambu Studio writes it: packed, in inches here, the part in a file of its own, turned, with a support blocker beside it
        std::string verts, tris;
        const ImportedMesh box = meshOf(boxSoup({0, 0, 0}, {1, 2, 3}));
        for (size_t k = 0; k < box.verts.size(); k += 3) verts += "<vertex x=\"" + std::to_string(box.verts[k]) + "\" y=\"" + std::to_string(box.verts[k + 1]) + "\" z=\"" + std::to_string(box.verts[k + 2]) + "\"/>";
        for (size_t k = 0; k < box.tris.size(); k += 3) tris += "<triangle v1=\"" + std::to_string(box.tris[k]) + "\" v2=\"" + std::to_string(box.tris[k + 1]) + "\" v3=\"" + std::to_string(box.tris[k + 2]) + "\"/>\n";
        const std::string mesh = "<mesh><vertices>" + verts + "</vertices><triangles>" + tris + "</triangles></mesh>";
        const std::vector<std::pair<std::string, std::string>> files = {
            {"_rels/.rels", "<Relationships><Relationship Target=\"/3D/3dmodel.model\" Id=\"r\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>"},
            {"3D/3dmodel.model", "<?xml version=\"1.0\"?><!-- <object id=\"9\"> --><model unit=\"inch\" xmlns:p=\"x\"><resources><object id=\"3\" type=\"model\"><components><component p:path=\"/3D/Objects/a.model\" objectid=\"1\"/>"
                                 "<component p:path=\"/3D/Objects/a.model\" objectid=\"2\"/></components></object></resources><build><item objectid=\"3\" transform=\"0 1 0 -1 0 0 0 0 1 10 0 0\"/></build></model>"},
            {"3D/Objects/a.model", "<model unit=\"inch\"><resources><object id=\"1\">" + mesh + "</object><object id=\"2\">" + mesh + "</object></resources><build/></model>"},
            {"Metadata/model_settings.config", "<config><object id=\"3\"><metadata key=\"name\" value=\"Hook\"/><metadata key=\"extruder\" value=\"2\"/><part id=\"1\" subtype=\"normal_part\"><metadata key=\"name\" value=\"Hook &amp; eye.stl\"/></part>"
                                               "<part id=\"2\" subtype=\"support_blocker\"><metadata key=\"name\" value=\"no\"/></part></object></config>"},
            {"Metadata/project_settings.config", "{\"filament_colour\": [\"#000000\", \"#FF8000\"]}"}};
        std::string zip, list;
        auto put = [](std::string& s, uint32_t v, int n) { for (int k = 0; k < n; k++) s += (char)(v >> 8 * k & 255); };
        for (const auto& [name, text] : files) {
            int size = 0;
            unsigned char* packed = CompressData((const unsigned char*)text.data(), (int)text.size(), &size);
            const uint32_t at = (uint32_t)zip.size();
            for (std::string* s : {&zip, &list}) {
                put(*s, s == &zip ? 0x04034b50 : 0x02014b50, 4);
                if (s == &list) put(*s, 20, 2);
                put(*s, 20, 2); put(*s, 0, 2); put(*s, 8, 2); put(*s, 0, 4); put(*s, 0, 4); put(*s, size, 4); put(*s, (uint32_t)text.size(), 4); put(*s, (uint32_t)name.size(), 2); put(*s, 0, 2);
                if (s == &list) { put(*s, 0, 2); put(*s, 0, 2); put(*s, 0, 2); put(*s, 0, 4); put(*s, at, 4); }
                *s += name;
            }
            zip.append((const char*)packed, size);
            MemFree(packed);
        }
        const uint32_t at = (uint32_t)zip.size();
        zip += list;
        put(zip, 0x06054b50, 4); put(zip, 0, 4); put(zip, (uint32_t)files.size(), 2); put(zip, (uint32_t)files.size(), 2); put(zip, (uint32_t)list.size(), 4); put(zip, at, 4); put(zip, 0, 2);
        std::vector<MeshBody> back;
        int helpers = 0;
        std::string err;
        bool ok = read3mf(zip, back, helpers, err) && back.size() == 1 && helpers == 1 && back[0].name == "Hook & eye.stl" && back[0].color.r == 255 && back[0].color.g == 128;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        if (!back.empty()) for (size_t k = 0; k < back[0].mesh.verts.size(); k++) { lo[k % 3] = std::min(lo[k % 3], back[0].mesh.verts[k]); hi[k % 3] = std::max(hi[k % 3], back[0].mesh.verts[k]); }
        ok = ok && std::fabs(lo[0] - 8 * 25.4f) < 1e-3f && std::fabs(hi[0] - 254) < 1e-3f && std::fabs(hi[1] - 25.4f) < 1e-3f && std::fabs(hi[2] - 76.2f) < 1e-3f;
        char buf[160];
        std::snprintf(buf, sizeof buf, "%zu part, %d helper left out, x %.1f to %.1f, y to %.1f, z to %.1f %s", back.size(), helpers, lo[0], hi[0], hi[1], hi[2], err.c_str());
        report(ok, "3mf-from-a-slicer", buf);
        Dice dice;  // broken anywhere: read or refused, never a crash
        int read = 0;
        for (int k = 0; k < 400; k++) {
            std::string bad = zip;
            for (uint32_t n = dice(4) + 1; n--;) bad[dice((uint32_t)bad.size())] = (char)dice(256);
            if (dice(4) == 0) bad.resize(dice((uint32_t)bad.size()));
            read += read3mf(bad, back, helpers, err);
        }
        report(true, "3mf-damaged", "400 damaged files, " + std::to_string(read) + " could still be read");
    }
    return s_failures;
}
