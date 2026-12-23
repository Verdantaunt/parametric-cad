#include "AppFiles.h"
#include "FileDialog.h"
#include "Library.h"

#include <cstdlib>
#include <filesystem>
#include <sstream>

namespace fs = std::filesystem;

namespace files {
namespace {

constexpr int kMaxAutosaves = 99;

std::string in(const std::string& folder, const std::string& name) { return (fs::u8path(folder) / fs::u8path(name)).u8string(); }

std::string autosaveName(int no, const char* end) { return "autosave" + (no > 1 ? "-" + std::to_string(no) : "") + end; }

bool gone(const std::string& path) {
    std::error_code ec;
    return fs::remove(fs::u8path(path), ec);
}

// One whole number between lo and hi and nothing else
bool isNumber(const std::string& text, int lo, int hi) {
    std::istringstream s(text);
    int n = 0;
    std::string rest;
    return (s >> n) && n >= lo && n <= hi && !(s >> rest);
}

bool isTheme(const std::string& t) { return isNumber(t, 0, 50); }
bool isUiSize(const std::string& t) { return isNumber(t, 0, 1000); }

bool isSettings(const std::string& t) {  // "autosave 1", then a name and a number on each line
    std::istringstream s(t);
    std::string line;
    for (int n = 0; std::getline(s, line); n++) {
        std::istringstream l(line);
        std::string key, rest;
        float v;
        if (!(l >> key >> v) || (l >> rest) || (n == 0 && key != "autosave")) return false;
    }
    return !t.empty();
}

bool isDesignPath(std::string line) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    line = lib::lower(line);
    return line.size() > 5 && line.compare(line.size() - 5, 5, ".pcad") == 0;
}

bool isRecent(const std::string& t) {  // a design on each line; empty after "Clear the list"
    std::istringstream s(t);
    std::string line;
    while (std::getline(s, line)) if (!isDesignPath(line)) return false;
    return true;
}

bool isToken(const std::string& t) {
    std::istringstream s(t);
    std::string word, rest;
    return (s >> word) && !(s >> rest) && (word.compare(0, 11, "github_pat_") == 0 || word.compare(0, 4, "ghp_") == 0);
}

// Copied first and removed after, so nothing is lost if it stops halfway (and it may go to another drive).
bool moveFile(const std::string& from, const std::string& data, const std::string& to) {
    std::string back;
    if (!lib::writeFile(to, data) || !lib::readFile(to, back) || back != data) return false;
    gone(from);
    return true;
}

// Unsaved work gets the first free number in the new folder.
int moveAutosaves(const std::string& from, const std::string& to) {
    int moved = 0;
    for (int no = 1; no <= kMaxAutosaves; no++) {
        std::string work = in(from, autosaveName(no, ".pcad")), nameFile = in(from, autosaveName(no, "-name.txt"));
        std::string data, name, path, mark;
        bool hasName = lib::readFile(nameFile, name);
        std::istringstream lines(name);
        std::getline(lines, path);
        std::getline(lines, mark);
        if (hasName && !path.empty() && path != "\r" && !isDesignPath(path)) continue;  // not ours
        if (markRuns(mark)) continue;  // an older version is open and using it: next time
        if (!lib::readFile(work, data)) continue;
        if (data.find("\"features\"") == std::string::npos) continue;  // no design in it
        int free = 0;
        for (int k = 1; !free && k <= kMaxAutosaves; k++)
            if (!lib::exists(in(to, autosaveName(k, ".pcad")))) free = k;
        if (!free) return moved;
        if (hasName && !lib::writeFile(in(to, autosaveName(free, "-name.txt")), name)) return moved;
        if (!hasName) gone(in(to, autosaveName(free, "-name.txt")));  // (one left over from something else)
        if (!moveFile(work, data, in(to, autosaveName(free, ".pcad")))) return moved;
        moved++;
        if (hasName && gone(nameFile)) moved++;
    }
    return moved;
}

}  // namespace

const std::string& folder() {
    static const std::string where = [] {
        std::string base = localDataFolder();
        if (!base.empty()) {
            std::string own = in(base, "ParametricCAD");
            std::error_code ec;
            fs::create_directories(fs::u8path(own), ec);
            if (fs::is_directory(fs::u8path(own), ec)) return own;
        }
        return programFolder();
    }();
    return where;
}

std::string path(const std::string& name) { return in(folder(), name); }

void moveFromProgramFolder() { moveOwnFiles(programFolder(), folder()); }

int moveOwnFiles(const std::string& from, const std::string& to) {
    std::error_code ec;
    if (from.empty() || to.empty() || lib::samePath(from, to) || fs::equivalent(fs::u8path(from), fs::u8path(to), ec)) return 0;
    struct Own { const char* name; bool (*ours)(const std::string&); };
    static const Own own[] = {{"settings.txt", isSettings}, {"theme.txt", isTheme}, {"uisize.txt", isUiSize},
                              {"recent.txt", isRecent}, {"github-token.txt", isToken}};
    int moved = 0;
    for (const Own& o : own) {
        std::string old = in(from, o.name), now = in(to, o.name), data;
        if (!lib::readFile(old, data) || !o.ours(data)) continue;
        if (lib::exists(now) ? gone(old) : moveFile(old, data, now)) moved++;
    }
    return moved + moveAutosaves(from, to);
}

std::string suggest(const std::string& folder, std::string name) {
    for (char& c : name)  // names come from bodies and sketches ("Lid 1/2")
        if ((unsigned char)c < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos) c = '_';
    if (folder.empty()) return name;
    fs::path p = fs::u8path(folder) / fs::u8path(name);
    p.make_preferred();
    return p.u8string();
}

}  // namespace files
