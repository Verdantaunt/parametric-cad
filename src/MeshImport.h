#pragma once
// Reading triangle meshes (STL, binary or text; OBJ; 3MF) so they can be used as bodies.

#include "raylib.h"

#include <cstdint>
#include <string>
#include <vector>

struct ImportedMesh {
    std::vector<float>    verts;  // x, y, z per corner, shared between triangles
    std::vector<uint32_t> tris;   // three corner numbers per triangle
};

// Corners at exactly the same spot are joined. Returns false (with a reason) on a bad file.
bool readMeshFile(const std::string& path, ImportedMesh& out, std::string& error);
// A part in a file that can have several
struct MeshBody {
    std::string  name;
    Color        color{0, 0, 0, 0};  // a = 0: the file doesn't say
    ImportedMesh mesh;
};
bool isMeshName(const std::string& path);  // ends in .stl, .obj or .3mf
// Any mesh file, 3MF too. An STL or OBJ is one part without a name. note: something to tell about a file that could be read.
bool readMeshBodies(const std::string& path, std::vector<MeshBody>& out, std::string& note, std::string& error);
// A lithophane: a plate whose thickness follows the picture (dark = thick, so it shows when lit from
// behind). `width` mm across, thickness from minT to maxT; invert makes light parts thick. Z up, like a file.
bool lithophaneMesh(const std::string& bytes, const std::string& ext, float width, float minT, float maxT, bool invert,
                    ImportedMesh& out, std::string& error);
// Compact text form for saving in .pcad files (base64 of the raw numbers).
std::string meshToText(const std::vector<float>& v);
std::string meshToText(const std::vector<uint32_t>& v);
std::string meshToText(const std::vector<double>& v);
bool        meshFromText(const std::string& s, std::vector<float>& v);
bool        meshFromText(const std::string& s, std::vector<uint32_t>& v);
bool        meshFromText(const std::string& s, std::vector<double>& v);
