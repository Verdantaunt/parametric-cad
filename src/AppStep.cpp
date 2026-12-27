// STEP files on the screen side: open one, insert one, save bodies as one, and say plainly what got lost on the way.
// The files themselves are read and written in StepRead.cpp and StepWrite.cpp.

#include "App.h"
#include "FileDialog.h"
#include "StepFile.h"

#include <algorithm>
#include <fstream>

namespace {

std::string many(int n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

constexpr size_t kMaxSolids = 400;  // every solid is a line in the timeline

}  // namespace

// Small windows that say what became of a file.
void App::showNote(const std::string& title, const std::vector<std::string>& lines) {
    m_modal = Modal::Note;
    m_modalTitle = title;
    m_modalLines = lines;
    m_menuOpen = -1;
    m_focusField = -1;
    m_focusFrame = m_frame;
}

// Puts every solid of a STEP file into the open design (or a new one in its own tab), each as a body of its own, where
// the file has it.
bool App::insertStep(const std::string& path, bool ownTab) {
    std::string data;
    if (!lib::readFile(path, data)) { message("Could not open " + path); return false; }
    std::vector<step::Solid> solids;
    step::ReadReport rep;
    std::string error;
    if (!step::read(data, solids, rep, error)) { message(error); return false; }
    if (ownTab) { freshTab(); m_home = false; }  // not before now: a file that can't be read leaves no empty tab
    const size_t found = solids.size();
    if (found > kMaxSolids) solids.resize(kMaxSolids);
    const std::string file = lib::fileName(path);
    enterModel();
    beginChange();
    int body = m_build.empty ? 1 : maxBody(-1) + 1, first = -1;
    std::set<std::string> taken;
    for (int id : m_build.bodyIds) taken.insert(m_doc.bodyName(id));
    step::nameApart(solids, taken);
    for (const step::Solid& s : solids) {
        Feature f = stepFeature(s, file);
        f.id   = m_doc.nextId++;
        f.name = "STEP" + m_doc.newName(f.type).substr(4);  // "Mesh3" -> "STEP3"
        f.body = body;
        if (!s.name.empty()) m_doc.bodyNames[body] = s.name;
        if (s.color.a) (body == 1 ? m_doc.color : m_doc.bodyColors[body]) = s.color;
        if (first < 0) first = f.id;
        addFeature(f);
        body++;
    }
    m_selectedFeature = first;
    rebuild();
    fitView();
    std::string what = file + ": " + many((int)solids.size(), "body", "bodies") + ", " + many(rep.faces, "face", "faces");
    std::vector<std::string> notes;
    if (found > solids.size())
        notes.push_back("The file has " + std::to_string(found) + " solids. Only the first " + std::to_string(solids.size()) + " are here.");
    if (rep.badSolids)
        notes.push_back(many(rep.badSolids, "solid is", "solids are") + " left out: this program could not work out all of its faces.");
    if (rep.openShells)
        notes.push_back(many(rep.openShells, "surface is", "surfaces are") + " left out: a loose surface that doesn't close can't be a body.");
    if (!notes.empty()) {
        notes.insert(notes.begin(), "Opened " + what + ".");
        showNote("Some of the file is missing", notes);
    }
    message("Opened " + what + ". Round faces are shown as fine flat triangles.");
    return true;
}

// The toolbar button, or a file dropped on the open design
void App::startStep(const std::string& given) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    std::string path = given.empty() ? openFileDialog("STEP file", "step;*.stp") : given;
    if (!path.empty()) insertStep(path);
}

// Ctrl+O, a double-click or a file dropped on the home screen: a new design in its own tab
void App::openStep(const std::string& path) {
    if (!insertStep(path, true)) return;
    m_suggestName = lib::stem(path);
    updateTitle();
}

bool App::writeStep(const std::string& path, const std::set<int>& bodies, step::WriteReport& rep, std::string& error) {
    std::string data = step::write(stepBodies(m_doc, m_build, bodies), lib::stem(path), rep, error);
    if (data.empty()) return false;
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    if (!out) { error = "Could not write " + path; return false; }
    return true;
}

// (openExportDialog has already asked about steps that are missing from the part, see missingSteps)
void App::exportStep(const std::string& path, const std::set<int>& bodies) {
    step::WriteReport rep;
    std::string error;
    if (!writeStep(path, bodies, rep, error)) { message(error); return; }
    std::string what = "Saved " + many((int)bodies.size(), "body", "bodies") + " to " + lib::fileName(path);
    if (!rep.facets && !rep.roughBodies && !rep.curved) {
        message(what + ": every flat and round face is exact.");
        return;
    }
    message(what);
    std::vector<std::string> lines = {what + "."};
    if (rep.planes + rep.round - rep.facets > 0)
        lines.push_back("Exact: " + many(rep.planes - rep.facets, "flat face", "flat faces") + " and " + many(rep.round, "round face", "round faces") +
                        " (holes, cylinders, cones, balls and rings).");
    if (rep.curved)
        lines.push_back("Very close: " + many(rep.curved, "other curved face", "other curved faces") + ", as smooth free shapes.");
    if (rep.facets)
        lines.push_back("Not smooth: " + many(rep.facets, "small flat piece stands", "small flat pieces stand") +
                        " in for curves it couldn't make smooth, such as those of a mesh. They look right, but other programs can't treat them as one curved face.");
    if (rep.roughBodies)
        lines.push_back(many(rep.roughBodies, "body has", "bodies have") + " only flat faces, because the round version did not come out right.");
    if (rep.facets > 3000) lines.push_back("That many small faces can make Fusion slow when it opens the file.");
    showNote("What became of the shapes", lines);
}
