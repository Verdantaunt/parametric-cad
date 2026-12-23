// Kept in its own file because windows.h clashes with raylib names (DrawText, Rectangle...).
#include "FileDialog.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

#ifndef _WIN32
#include <fstream>
#include <iterator>
#include <sstream>
#include <unistd.h>
#endif
#ifdef _WIN32
#define NOMINMAX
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

static std::string utf8(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return "";
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    s.pop_back();
    return s;
}

static std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    w.pop_back();
    return w;
}

// "Mesh", "stl;*.obj" -> "Mesh (*.stl;*.obj)", with zeros between the parts as Windows wants it. The list in the
// Open window is narrow: a line that would be cut off there goes without the endings.
static std::wstring makeFilter(const char* description, const char* extension) {
    std::wstring ext = L"*." + wide(extension), f = wide(description);
    if (f.size() + ext.size() < 28) f += L" (" + ext + L")";
    f.push_back(L'\0');
    f += ext;
    f.push_back(L'\0');
    f.push_back(L'\0');
    return f;
}

// Shows the dialog with room for long paths. Windows gives up without a word when it doesn't like the
// suggested name, so then it is asked again without one.
static std::wstring runDialog(OPENFILENAMEW& ofn, const std::wstring& name, BOOL(WINAPI* show)(LPOPENFILENAMEW)) {
    for (const std::wstring& start : {name, std::wstring()}) {
        std::vector<wchar_t> file(4096, L'\0');
        std::copy_n(start.begin(), std::min(start.size(), file.size() - 1), file.begin());
        ofn.lpstrFile = file.data();
        ofn.nMaxFile  = (DWORD)file.size();
        if (show(&ofn)) return file.data();
        if (CommDlgExtendedError() == 0) return L"";  // cancelled
    }
    MessageBoxW(ownerWindow(), L"Windows could not show the file dialog.", L"ParametricCAD", MB_OK | MB_ICONWARNING);
    return L"";
}

std::string saveFileDialog(const char* description, const char* extension, const std::string& defaultName) {
    // Names come from bodies and sketches ("Lid 1/2"), and those can hold characters a file can't
    std::wstring name = wide(defaultName);
    bool path = name.size() > 2 && (name[1] == L':' || (name[0] == L'\\' && name[1] == L'\\'));
    for (size_t i = path ? name.find_last_of(L"/\\") + 1 : 0; i < name.size(); i++)
        if (name[i] < 32 || std::wcschr(L"<>:\"/\\|?*", name[i])) name[i] = L'_';
    std::wstring filter = makeFilter(description, extension), dot = L"." + wide(extension);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = ownerWindow();
    ofn.lpstrFilter = filter.c_str();
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    for (;;) {
        std::wstring file = runDialog(ofn, name, GetSaveFileNameW);
        if (file.empty()) return "";
        // The ending is added here: Windows only promises to add three letters, and ".pcad" has four
        if (file.size() >= dot.size() && _wcsicmp(file.c_str() + file.size() - dot.size(), dot.c_str()) == 0) return utf8(file.c_str());
        file += dot;
        if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return utf8(file.c_str());
        std::wstring q = file.substr(file.find_last_of(L"/\\") + 1) + L" is there already.\n\nReplace it?";
        if (MessageBoxW(ownerWindow(), q.c_str(), L"ParametricCAD", MB_YESNO | MB_ICONWARNING) == IDYES) return utf8(file.c_str());
        name = file;
    }
}

std::string openFileDialog(const char* description, const char* extension) {
    std::wstring filter = makeFilter(description, extension);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = ownerWindow();
    ofn.lpstrFilter = filter.c_str();
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    return utf8(runDialog(ofn, L"", GetOpenFileNameW).c_str());
}

bool askRecover() {
    return ask("ParametricCAD was closed without saving last time.\n\nBring back the unsaved work?") == IDYES;
}

static std::string knownFolder(REFKNOWNFOLDERID id) {
    PWSTR w = nullptr;
    std::string s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &w)) && w) s = utf8(w);
    CoTaskMemFree(w);
    return s;
}

std::string documentsFolder() { return knownFolder(FOLDERID_Documents); }
std::string localDataFolder() { return knownFolder(FOLDERID_LocalAppData); }

std::string programFolder() {
    std::vector<wchar_t> file(32768, L'\0');
    if (!GetModuleFileNameW(nullptr, file.data(), (DWORD)file.size())) return "";
    std::wstring w = file.data();
    size_t slash = w.find_last_of(L"\\/");
    return slash == std::wstring::npos ? "" : utf8(w.substr(0, slash + 1).c_str());
}

void openInSystem(const std::string& path) {
    if (path.empty()) return;
    ShellExecuteW(ownerWindow(), L"open", wide(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// When a process started: with its number that points out one process, also after the number is used again.
static std::string startOf(HANDLE p) {
    FILETIME made{}, a, b, c;
    if (!p || !GetProcessTimes(p, &made, &a, &b, &c)) return "";
    return std::to_string(((unsigned long long)made.dwHighDateTime << 32) | made.dwLowDateTime);
}

std::string runningMark() { return std::to_string(GetCurrentProcessId()) + " " + startOf(GetCurrentProcess()); }

bool markRuns(const std::string& mark) {
    size_t gap = mark.find(' ');
    if (gap == std::string::npos || mark == runningMark()) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)std::strtoul(mark.c_str(), nullptr, 10));
    if (!p) return false;
    DWORD code = 0;
    bool runs = GetExitCodeProcess(p, &code) && code == STILL_ACTIVE && startOf(p) == mark.substr(gap + 1);
    CloseHandle(p);
    return runs;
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
std::string localDataFolder() {
    const char *data = std::getenv("XDG_DATA_HOME"), *home = std::getenv("HOME");
    if (data && *data) return data;
    return home && *home ? std::string(home) + "/.local/share" : "";
}
std::string programFolder() {
    char file[4096];
    ssize_t n = readlink("/proc/self/exe", file, sizeof file);
    std::string s(file, n > 0 ? (size_t)n : 0);
    return s.substr(0, s.find_last_of('/') + 1);
}
void openInSystem(const std::string&) {}

static std::string startOf(const std::string& pid) {
    std::ifstream in("/proc/" + pid + "/stat");
    std::string all((std::istreambuf_iterator<char>(in)), {}), word;
    size_t end = all.rfind(')');  // the program's name can hold spaces
    if (end == std::string::npos) return "";
    std::istringstream rest(all.substr(end + 1));
    for (int k = 3; k <= 22 && rest >> word; k++) {}
    return word;
}
std::string runningMark() { std::string pid = std::to_string(getpid()); return pid + " " + startOf(pid); }
bool markRuns(const std::string& mark) {
    size_t gap = mark.find(' ');
    if (gap == std::string::npos || mark == runningMark()) return false;
    std::string start = startOf(mark.substr(0, gap));
    return !start.empty() && start == mark.substr(gap + 1);
}
#endif
