#pragma once
// Drawing templates: the look of a sheet (paper, title block, logo, units) kept under a name, for every design.

#include <map>
#include <string>

namespace dwg {

struct Templates {
    std::string start;                       // new drawings begin with this one, "" = plain
    std::map<std::string, std::string> all;  // name -> sheetLook()
};
Templates readTemplates(const std::string& path);  // nothing there, or not ours: none
bool      writeTemplates(const std::string& path, const Templates& t);

}  // namespace dwg
