#pragma once
// Updates from GitHub: looks up the newest release of the program, downloads its
// ParametricCAD.exe next to the running one and swaps them, so the next start (or a
// restart straight away) runs the new version. Network work runs on its own thread,
// so the window never freezes; the UI just reads state() every frame.
//
// The repository may be private: then GitHub only answers with a token (a
// fine-grained "personal access token" with read-only access to Contents).
// The token is kept in github-token.txt in the program's own folder (AppFiles.h).
#include <string>
#include <vector>

namespace upd {

// Version this program was built as ("v1.15.0"), or "dev" for a build made by hand.
const char* currentVersion();

// Compares "v1.2.3"-style versions: < 0 if a is older than b, 0 if the same, > 0 if newer.
// A leading "v" is optional; missing parts count as 0. "dev" is older than everything.
int compareVersions(const std::string& a, const std::string& b);

struct Release {
    std::string tag;       // "v1.15.0"
    std::string notes;     // release text (Markdown)
    std::string assetUrl;  // API address of ParametricCAD.exe (works for private repos with a token)
    long long size = 0;    // bytes of ParametricCAD.exe
};

// Reads GitHub's answer for /releases/latest. False (and a reason) if it has no exe.
bool parseRelease(const std::string& json, Release& out, std::string& error);

// Release notes as plain text (no ** or # marks), a line for each point or paragraph, for the UI.
std::string plainNotes(const std::string& markdown);

enum class State { Idle, Checking, UpToDate, Available, Downloading, Ready, Failed };

// One per program. All calls are from the UI thread.
class Updater {
public:
    void check();            // look for a newer release (in the background)
    void download();         // fetch the exe of the release found by check()
    // Swap the downloaded exe in and start it (with `openFile` if not empty).
    // True if the new program is starting: the caller should close now.
    bool installAndRestart(const std::vector<std::string>& openFiles);

    State state() const;
    std::string error() const;
    Release release() const;
    float progress() const;  // 0..1 while downloading

    // Token for a private repository ("" = none). Saved with the settings.
    std::string token() const { return m_token; }
    void setToken(const std::string& t);
    void loadToken();

    // True once after a start that follows an update (the old exe was still there).
    // Also removes the old exe.
    static bool cleanUpAfterUpdate();

    // Screenshots and tests: pretend a release was found.
    void fake(State s, const std::string& tag, const std::string& notes);

    ~Updater();

private:
    std::string m_token;
    struct Shared;
    Shared* m_shared = nullptr;
    Shared& shared();
};

}  // namespace upd
