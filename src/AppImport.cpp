// Mesh files (STL, 3MF, OBJ) on the screen side. They are repaired on the way in (MeshRepair.cpp), and become bodies that can
// be changed like any other.

#include "App.h"
#include "BuildCache.h"
#include "FileDialog.h"
#include "MeshRepair.h"
#include "StepFile.h"
#include "Ui.h"

#include <algorithm>

namespace {

constexpr size_t kMaxParts = 400;   // every part is a line in the timeline
constexpr size_t kMany = 200000;    // triangles: from here on changes take a while

std::string many(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

// "2 parts are left out: ..."
std::string leftOut(size_t n) { return many(n, "part is", "parts are") + " left out: too damaged to be made into a solid."; }

}  // namespace

void App::startImport(const std::string& given) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    std::string path = given.empty() ? openFileDialog("Mesh (STL, 3MF or OBJ)", "stl;*.3mf;*.obj") : given;
    if (path.empty()) return;
    if (step::isStepName(path)) insertStep(path);
    else insertMesh(path);
}

void App::openMesh(const std::string& path) {
    if (!insertMesh(path, true)) return;
    m_suggestName = lib::stem(path);
    updateTitle();
}

bool App::insertMesh(const std::string& path, bool ownTab) {
    std::vector<MeshBody> parts;
    std::string note, error;
    if (!readMeshBodies(path, parts, note, error)) { message(error); return false; }
    const std::string file = lib::fileName(path);
    const size_t found = parts.size();
    if (found > kMaxParts) parts.resize(kMaxParts);
    std::vector<Feature> made(parts.size());
    std::vector<char> good(parts.size(), 0);
    sideBySide(parts.size(), [&](size_t k) { good[k] = meshFeature(parts[k], file, made[k]); });
    const size_t failed = std::count(good.begin(), good.end(), 0);
    if (failed == parts.size()) {
        message(file + " is too damaged: its surface can't be closed, so it can't become a solid");
        return false;
    }
    if (ownTab) { freshTab(); m_home = false; }  // not before now: a file that can't be read leaves no empty tab
    enterModel();
    beginChange();
    if (parts.size() > 1) {  // they keep their places beside each other, with the middle of them all here, on the ground
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const Feature& f : made)
            for (size_t k = 0; k < f.meshVerts.size(); k++) { lo[k % 3] = std::min(lo[k % 3], f.meshVerts.get()[k]); hi[k % 3] = std::max(hi[k % 3], f.meshVerts.get()[k]); }
        const float by[3] = {-(lo[0] + hi[0]) / 2, -(lo[1] + hi[1]) / 2, -lo[2]};
        for (Feature& f : made) {
            std::vector<float> v = f.meshVerts.get();
            for (size_t k = 0; k < v.size(); k++) v[k] += by[k % 3];
            f.meshVerts = std::move(v);
            f.meshPlace = false;
        }
    }
    int body = m_build.empty ? 1 : maxBody(-1) + 1, first = -1;
    size_t triangles = 0;
    std::string fixed;
    std::set<std::string> taken;
    for (int id : m_build.bodyIds) taken.insert(m_doc.bodyName(id));
    for (size_t k = 0; k < parts.size(); k++) {
        if (!good[k]) continue;
        Feature& f = made[k];
        f.id   = m_doc.nextId++;
        f.name = m_doc.newName(f.type);
        f.body = body;
        if (!parts[k].name.empty()) {
            std::string name = parts[k].name;
            if (isMeshName(name)) name = lib::stem(name);  // slicers call a part "lid.stl"
            for (int n = 2; !taken.insert(name).second; n++) name = (isMeshName(parts[k].name) ? lib::stem(parts[k].name) : parts[k].name) + " " + std::to_string(n);
            m_doc.bodyNames[body] = name;
        }
        if (parts[k].color.a) (body == 1 ? m_doc.color : m_doc.bodyColors[body]) = parts[k].color;
        triangles += f.meshTris.size() / 3;
        if (fixed.empty()) fixed = f.meshFixed;
        if (first < 0) first = f.id;
        addFeature(f);
        body++;
    }
    m_selectedFeature = first;
    rebuild();
    if (!m_build.empty) fitView();
    if (made.size() == 1) {
        const float scale = made[0].scale;
        beginEdit(true);
        m_featureId      = first;
        m_fieldUndoTaken = true;
        message("Inserted " + file + ", " + many(triangles, "triangle", "triangles") + (scale == 1 ? "" : scale == 1000 ? " (looked like metres: scaled by 1000)" : " (looked like inches: scaled by 25.4)") +
                (fixed.empty() ? "" : ". Repaired: " + fixed) + (note.empty() ? "" : ". " + note) + (triangles > kMany ? ". That is a lot: Simplify makes changes quicker" : ""));
        return true;
    }
    size_t repaired = 0;
    for (const Feature& f : made) repaired += !f.meshFixed.empty();
    message("Inserted " + file + ": " + many(made.size() - failed, "body", "bodies") + ", " + many(triangles, "triangle", "triangles") + (repaired ? ", " + std::to_string(repaired) + " repaired" : "") + (note.empty() ? "" : ". " + note));
    std::vector<std::string> lines;
    if (failed) lines.push_back(leftOut(failed));
    if (found > parts.size()) lines.push_back("The file has " + std::to_string(found) + " parts. Only the first " + std::to_string(parts.size()) + " are here.");
    if (!lines.empty()) showNote("Some of the file is missing", lines);
    return true;
}

void App::meshPanel(Feature& f) {
    panelNumber(10100, "Simplify (mm, 0 = off)", f.meshReduce);
    size_t now = 0;
    for (size_t b = 0; b < m_build.bodyIds.size() && b < m_build.bodyTris.size(); b++) if (m_build.bodyIds[b] == f.body) now = m_build.bodyTris[b].second - m_build.bodyTris[b].first;
    if (f.meshReduce > 0 && now) panelText((m_doc.bodyName(f.body) + " now has " + many(now, "triangle", "triangles") + ". The surface moves about this far at most.").c_str(), ui::col::subtle);
    else if (f.meshTris.size() / 3 > kMany) panelText("That many triangles make every change slow. Try 0.05 mm: you can't see it, and a printer can't make it.", ui::col::subtle);
    if (!f.meshFixed.empty()) panelText(("Repaired: " + f.meshFixed + ".").c_str(), ui::col::subtle);
    const int loose = f.cut ? 1 : looseIn(f);
    if (loose > 1) {
        panelText(("The file has " + std::to_string(loose) + " separate pieces in one body.").c_str(), ui::col::subtle);
        if (panelButton("Make each a body", loose > (int)kMaxParts ? "There are too many pieces for that" : "")) later([this, id = f.id] { separatePieces(id); });
    }
    panelText("This is a solid now: sketch on its faces, cut, round its edges, pull its faces, or delete a hole.", ui::col::subtle);
}

int App::looseIn(const Feature& f) {
    if (&m_looseOf.get() == &f.meshTris.get()) return m_loose;
    m_looseOf = f.meshTris;
    m_loose = 1;
    if (f.meshTris.size() / 3 < 1000000 && f.meshSurfaces.empty()) m_loose = std::max<int>(1, (int)loosePieces({f.meshVerts.get(), f.meshTris.get()}).size());
    return m_loose;
}

void App::separatePieces(int featureId) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    const int at = m_doc.indexOf(featureId);
    if (at < 0) return;
    const Feature was = m_doc.features[at];
    std::vector<ImportedMesh> pieces = loosePieces({was.meshVerts.get(), was.meshTris.get()});
    if (pieces.size() < 2) return;
    beginChange();
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t k = 0; k < was.meshVerts.size(); k++) { lo[k % 3] = std::min(lo[k % 3], was.meshVerts.get()[k]); hi[k % 3] = std::max(hi[k % 3], was.meshVerts.get()[k]); }
    const float by[3] = {was.meshPlace ? -(lo[0] + hi[0]) / 2 : 0, was.meshPlace ? -(lo[1] + hi[1]) / 2 : 0, was.meshPlace ? -lo[2] : 0};
    int body = maxBody(-1) + 1;
    for (size_t k = 0; k < pieces.size(); k++) {
        for (size_t v = 0; v < pieces[k].verts.size(); v++) pieces[k].verts[v] += by[v % 3];
        Feature f = was;  // (the biggest one stays what later steps work on)
        if (k) {
            f.id   = m_doc.nextId++;
            f.name = m_doc.newName(f.type);
            f.body = body++;
            m_doc.bodyColors[f.body] = m_doc.bodyColor(was.body);
        }
        f.meshPlace = false;
        f.meshVerts = std::move(pieces[k].verts);
        f.meshTris  = std::move(pieces[k].tris);
        if (!k) m_doc.features[at] = f;
        else {
            m_doc.features.insert(m_doc.features.begin() + at + k, f);
            if (m_rollback >= 0) m_rollback++;
        }
    }
    m_dirty = true;
    rebuild();
    message(was.meshFile + " is now " + std::to_string(pieces.size()) + " bodies");
}
