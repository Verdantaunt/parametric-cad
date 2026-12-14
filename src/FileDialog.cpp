// Kept in its own file because windows.h clashes with raylib names (DrawText, Rectangle...).
#include "FileDialog.h"

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>

std::string saveStlDialog() {
    char file[MAX_PATH] = "part.stl";
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = "STL files (*.stl)\0*.stl\0All files\0*.*\0";
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = "stl";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameA(&ofn)) return file;
    return "";
}
#else
std::string saveStlDialog() { return "part.stl"; }
#endif
