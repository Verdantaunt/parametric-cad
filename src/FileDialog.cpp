// Kept in its own file because windows.h clashes with raylib names (DrawText, Rectangle...).
#include "FileDialog.h"
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

// raylib's window handle (declared here because raylib.h and windows.h can't be included together).
extern "C" void* GetWindowHandle(void);

// Dialogs are owned by the program window, so Windows keeps them on top of it: clicking the
// program while a question is open brings the question to the front instead of hiding it (issue #2).
static HWND ownerWindow() {
    HWND w = (HWND)GetWindowHandle();
    return (w && IsWindow(w)) ? w : GetActiveWindow();
}

static int ask(const char* text) {
    HWND owner = ownerWindow();
    if (owner) SetForegroundWindow(owner);
    return MessageBoxA(owner, text, "ParametricCAD", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
}

static std::string makeFilter(const char* description, const char* extension) {
    std::string f = std::string(description) + " (*." + extension + ")";
    f.push_back('\0');
    f += std::string("*.") + extension;
    f.push_back('\0');
    f.push_back('\0');
    return f;
}

std::string saveFileDialog(const char* description, const char* extension, const std::string& defaultName) {
    char file[MAX_PATH] = {};
    std::strncpy(file, defaultName.c_str(), MAX_PATH - 1);
    std::string filter = makeFilter(description, extension);
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = ownerWindow();
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = extension;
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameA(&ofn)) return file;
    return "";
}

std::string openFileDialog(const char* description, const char* extension) {
    char file[MAX_PATH] = {};
    std::string filter = makeFilter(description, extension);
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = ownerWindow();
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn)) return file;
    return "";
}

bool askRecover() {
    return ask("ParametricCAD was closed without saving last time.\n\nBring back the unsaved work?") == IDYES;
}

static std::string utf8(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return "";
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    s.pop_back();
    return s;
}

std::string documentsFolder() {
    PWSTR w = nullptr;
    std::string s;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &w)) && w) s = utf8(w);
    CoTaskMemFree(w);
    return s;
}

void openInSystem(const std::string& path) {
    int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (n <= 1) return;
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
    ShellExecuteW(ownerWindow(), L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
#else
std::string saveFileDialog(const char*, const char* extension, const std::string&) {
    return std::string("output.") + extension;
}
std::string openFileDialog(const char*, const char* extension) { return std::string("input.") + extension; }
bool askRecover() { return true; }
std::string documentsFolder() {
    const char* home = std::getenv("HOME");
    return std::string(home && *home ? home : ".") + "/Documents";
}
void openInSystem(const std::string&) {}
#endif
