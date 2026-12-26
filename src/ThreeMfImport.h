#pragma once
// Reading 3MF files: what slicers save, and what many download pages offer. A zip archive with the parts as triangles.

#include "MeshImport.h"

#include <string>
#include <vector>

// Every part on the plate as a body of its own, in mm, where the file has it. Also reads what Bambu Studio and OrcaSlicer add:
// names, colours, and parts kept in files of their own. Helper shapes (support, modifiers) are left out and counted.
bool read3mf(const std::string& data, std::vector<MeshBody>& out, int& leftOut, std::string& error);

// One packed file out of a zip archive. "" when it isn't there or is damaged.
std::string unzip(const std::string& zip, const std::string& name);
