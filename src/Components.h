#pragma once
// Components: another design file inserted as a body, linked. When that file changes, the body is built again
// from it, so one bolt or bracket can be used in many designs. Components can hold components.

#include "Document.h"
#include "Modeler.h"
#include <string>

// The file a component points at: its relative path (from this design's folder) if that file exists,
// otherwise the absolute one. `docPath` is this design's own file ("" if not saved yet).
std::string componentFile(const Feature& f, const std::string& docPath);
// linkRel for `file` as seen from the design at `docPath`.
std::string componentRelPath(const std::string& file, const std::string& docPath);
// Build the copies of every component whose file changed since its copy was made (or `force` all).
// Returns how many were updated; problems (missing file, a design that holds itself) go to `notes`.
int  refreshComponents(Document& doc, const std::string& docPath, bool force, std::string& notes);
// A design file built: the mesh of its bodies one after the other (Z up, like a mesh file).
struct ComponentData {
    std::vector<float>    verts;
    std::vector<uint32_t> tris;
    std::vector<LinkPart> parts;       // which triangles belong to which body (`body` is not filled in)
    std::vector<Color>    colours;     // of each of them; alpha 0 = none of its own
    Vector3 lo{0, 0, 0}, hi{0, 0, 0};  // its box in this program's world (Y up)
};
bool componentData(const std::string& file, ComponentData& out, std::string& error, int depth = 0);
// Put that mesh in `f`. Bodies it had before keep their number here, new ones get the next free one, with their
// name and colour. (An older component keeps all its bodies in one.)
// `isNew`: it was just made, so it gets a body for each of the file's.
void fillComponent(Document& doc, Feature& f, const ComponentData& data, bool isNew = false);
// The bodies that go along when `body` is dragged: its component and everything joined to it, on both sides.
std::vector<int> joinedBodies(const Document& doc, const BuildResult& r, int body);
// Shift these bodies (all that joinedBodies gives) by `by`. Inserted designs nothing was done to yet just get a new
// place; otherwise a Move is added at `end` in the timeline (-1 = the end), or the one that is there goes further.
// Returns the feature that holds the place now.
int placeBodies(Document& doc, const std::vector<int>& bodies, Vector3 by, int end = -1);
// Take an inserted design, or the bodies of a component made here, out of the design with what was built on them.
void deleteComponent(Document& doc, int id);
// The file's change time (0 if it can't be read).
long long fileStamp(const std::string& file);
