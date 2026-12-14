#pragma once
// Reading triangle meshes (STL, binary or text; OBJ) so they can be used as bodies.

#include <cstdint>
#include <string>
#include <vector>

struct ImportedMesh {
    std::vector<float>    verts;  // x, y, z per corner, shared between triangles
    std::vector<uint32_t> tris;   // three corner numbers per triangle
};

// Corners at exactly the same spot are joined. Returns false (with a reason) on a bad file.
bool readMeshFile(const std::string& path, ImportedMesh& out, std::string& error);
// Compact text form for saving in .pcad files (base64 of the raw numbers).
std::string meshToText(const std::vector<float>& v);
std::string meshToText(const std::vector<uint32_t>& v);
bool        meshFromText(const std::string& s, std::vector<float>& v);
bool        meshFromText(const std::string& s, std::vector<uint32_t>& v);
