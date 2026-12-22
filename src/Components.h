#pragma once
// Components: another design file inserted as a body, linked. When that file changes, the body is built again
// from it, so one bolt or bracket can be used in many designs. Components can hold components.

#include "Document.h"
#include <string>

// The file a component points at: its relative path (from this design's folder) if that file exists,
// otherwise the absolute one. `docPath` is this design's own file ("" if not saved yet).
std::string componentFile(const Feature& f, const std::string& docPath);
// linkRel for `file` as seen from the design at `docPath`.
std::string componentRelPath(const std::string& file, const std::string& docPath);
// Build the copies of every component whose file changed since its copy was made (or `force` all).
// Returns how many were updated; problems (missing file, a design that holds itself) go to `notes`.
int  refreshComponents(Document& doc, const std::string& docPath, bool force, std::string& notes);
// Read a design file and make the mesh of all its bodies (Z up, like a mesh file), for a component.
bool componentMesh(const std::string& file, std::vector<float>& verts, std::vector<uint32_t>& tris, Color& colour,
                   std::string& error, int depth = 0);
// The file's change time (0 if it can't be read).
long long fileStamp(const std::string& file);
