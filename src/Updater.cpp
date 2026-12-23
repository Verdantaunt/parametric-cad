#include "Updater.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>

// raylib's, declared here because raylib.h and windows.h can't be included together
extern "C" const char* GetApplicationDirectory(void);

#ifndef PCAD_VERSION
#define PCAD_VERSION "dev"
#endif

namespace upd {

static const char* kRepo = "Verdantaunt/parametric-cad";

const char* currentVersion() { return PCAD_VERSION; }

static std::vector<int> versionParts(const std::string& v) {
    std::vector<int> parts;
    size_t i = 0;
    if (i < v.size() && (v[i] == 'v' || v[i] == 'V')) i++;
    if (i >= v.size() || !std::isdigit((unsigned char)v[i])) return parts;  // "dev": no numbers
    while (i < v.size()) {
        int n = 0;
        bool any = false;
        while (i < v.size() && std::isdigit((unsigned char)v[i])) { n = n * 10 + (v[i] - '0'); i++; any = true; }
        if (!any) break;
        parts.push_back(n);
        if (i < v.size() && v[i] == '.') i++;
        else break;
    }
    return parts;
}

int compareVersions(const std::string& a, const std::string& b) {
    std::vector<int> pa = versionParts(a), pb = versionParts(b);
    if (pa.empty() || pb.empty()) return (int)!pa.empty() - (int)!pb.empty();  // "dev" is oldest
    for (size_t i = 0; i < std::max(pa.size(), pb.size()); i++) {
        int x = i < pa.size() ? pa[i] : 0, y = i < pb.size() ? pb[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

bool parseRelease(const std::string& text, Release& out, std::string& error) {
    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) { error = "GitHub sent something that isn't a release"; return false; }
    if (!j.contains("tag_name") || !j["tag_name"].is_string()) {
        error = j.contains("message") && j["message"].is_string() ? "GitHub says: " + j["message"].get<std::string>() : "No release found";
        return false;
    }
    out = Release{};
    out.tag = j["tag_name"].get<std::string>();
    if (j.contains("body") && j["body"].is_string()) out.notes = j["body"].get<std::string>();
    if (j.contains("assets") && j["assets"].is_array()) {
        for (const auto& a : j["assets"]) {
            std::string name = a.value("name", "");
            bool exact = name == "ParametricCAD.exe";
            bool exe = name.size() > 4 && name.substr(name.size() - 4) == ".exe";
            if (!exe || (!out.assetUrl.empty() && !exact)) continue;
            out.assetUrl = a.value("url", "");
            out.size = a.value("size", 0LL);
            if (exact) break;
        }
    }
    if (out.assetUrl.empty()) { error = "Release " + out.tag + " has no ParametricCAD.exe"; return false; }
    return true;
}

std::string plainNotes(const std::string& md) {
    std::string out;
    bool open = false;  // the last line can go on: the text is broken off at a fixed width in the file
    size_t pos = 0;
    while (pos < md.size()) {
        size_t end = md.find('\n', pos);
        if (end == std::string::npos) end = md.size();
        std::string line = md.substr(pos, end - pos), clean;
        pos = end + 1;
        for (char c : line)
            if (c != '\r' && c != '*' && c != '`') clean += c;
        size_t s = clean.find_first_not_of(" \t");
        if (s == std::string::npos) { open = false; continue; }
        const bool heading = clean[s] == '#', bullet = clean[s] == '-' && s + 1 < clean.size() && clean[s + 1] == ' ';
        if (heading) s = clean.find_first_not_of("# ", s);
        if (s == std::string::npos) continue;
        clean = clean.substr(s);
        while (!clean.empty() && clean.back() == ' ') clean.pop_back();
        if (open && !heading && !bullet) { out.back() = ' '; out += clean + "\n"; continue; }
        if (heading && !out.empty()) out += "\n";
        out += clean + "\n";
        open = !heading;
    }
    return out;
}

// ---------------------------------------------------------------------------
// State shared with the background thread. A spin lock is plenty: it is only held
// to copy a few strings.
// ---------------------------------------------------------------------------
struct Updater::Shared {
    std::atomic_flag lock = ATOMIC_FLAG_INIT;
    std::atomic<int> state{(int)State::Idle};
    std::atomic<float> progress{0};
    std::string error;
    Release release;
    std::string token;
    std::string downloaded;  // path of the finished download

    struct Guard {
        Shared& s;
        explicit Guard(Shared& sh) : s(sh) { while (s.lock.test_and_set(std::memory_order_acquire)) {} }
        ~Guard() { s.lock.clear(std::memory_order_release); }
    };
    void fail(const std::string& e) {
        { Guard g(*this); error = e; }
        state = (int)State::Failed;
    }
};

// Kept alive for the whole run on purpose: a download thread may still be using it
// when the window closes.
Updater::Shared& Updater::shared() {
    if (!m_shared) m_shared = new Shared();
    return *m_shared;
}

Updater::~Updater() {}

State Updater::state() const { return m_shared ? (State)m_shared->state.load() : State::Idle; }
float Updater::progress() const { return m_shared ? m_shared->progress.load() : 0.0f; }
std::string Updater::error() const {
    if (!m_shared) return "";
    Shared::Guard g(*m_shared);
    return m_shared->error;
}
Release Updater::release() const {
    if (!m_shared) return {};
    Shared::Guard g(*m_shared);
    return m_shared->release;
}

void Updater::fake(State s, const std::string& tag, const std::string& notes) {
    Shared& sh = shared();
    {
        Shared::Guard g(sh);
        sh.release.tag = tag;
        sh.release.notes = notes;
        sh.release.size = 1500000;
        sh.error = s == State::Failed ? "GitHub says: Not Found (the repository is private: add a token)" : "";
    }
    sh.progress = 0.42f;
    sh.state = (int)s;
}

static std::string tokenPath() { return std::string(GetApplicationDirectory()) + "github-token.txt"; }

void Updater::loadToken() {
    std::ifstream in(tokenPath());
    std::string t;
    in >> t;
    m_token = t;
}

void Updater::setToken(const std::string& t) {
    std::string clean;
    for (char c : t) if (!std::isspace((unsigned char)c)) clean += c;
    m_token = clean;
    if (clean.empty()) std::remove(tokenPath().c_str());
    else {
        std::ofstream out(tokenPath());
        out << clean << "\n";
    }
}

}  // namespace upd

// ===========================================================================
// Windows: WinHTTP for the network, MoveFileEx + CreateProcess for the swap.
// ===========================================================================
#if defined(_WIN32)
#include <windows.h>
#include <winhttp.h>

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

namespace upd {

static std::wstring widen(const std::string& s, UINT cp = CP_UTF8) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::wstring exePath() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    return std::wstring(buf, n);
}

// One HTTPS GET. Follows redirects by hand so the token is only sent to GitHub's own
// API (the exe itself comes from a signed download address that must not get it).
// The answer goes into `body`, or into the file `toFile` if that is given.
static bool httpGet(std::wstring url, const std::string& token, bool binary, std::string* body,
                    HANDLE toFile, long long expected, std::atomic<float>* progress, std::string& error) {
    HINTERNET session = WinHttpOpen(L"ParametricCAD-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)  // before Windows 8.1 there is no automatic proxy
        session = WinHttpOpen(L"ParametricCAD-updater", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { error = "Can't start the network (WinHTTP)"; return false; }
    bool ok = false;
    bool useToken = !token.empty(), refused = false;
    for (int hop = 0; hop < 6; hop++) {
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t host[256] = {}, path[4096] = {};
        uc.lpszHostName = host; uc.dwHostNameLength = 255;
        uc.lpszUrlPath = path; uc.dwUrlPathLength = 4095;
        wchar_t extra[4096] = {};
        uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4095;
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) { error = "Bad download address"; break; }
        std::wstring hostName(host), fullPath = std::wstring(path) + extra;
        bool github = hostName == L"api.github.com";

        HINTERNET conn = WinHttpConnect(session, host, uc.nPort, 0);
        HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                  WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                             : nullptr;
        if (!req) {
            error = "Can't reach " + std::string(hostName.begin(), hostName.end());
            if (conn) WinHttpCloseHandle(conn);
            break;
        }
        DWORD noRedirect = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &noRedirect, sizeof(noRedirect));
        std::wstring headers;
        if (github) {
            headers += binary ? L"Accept: application/octet-stream\r\n" : L"Accept: application/vnd.github+json\r\n";
            headers += L"X-GitHub-Api-Version: 2022-11-28\r\n";
            if (useToken) headers += L"Authorization: Bearer " + widen(token) + L"\r\n";
        }
        bool sent = WinHttpSendRequest(req, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                       headers.empty() ? 0 : (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                    WinHttpReceiveResponse(req, nullptr);
        if (!sent) {
            error = "No connection to GitHub (offline?)";
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            break;
        }
        DWORD status = 0, len = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &len, WINHTTP_NO_HEADER_INDEX);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            wchar_t loc[8192] = {};
            DWORD locLen = sizeof(loc);
            bool have = WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &locLen,
                                            WINHTTP_NO_HEADER_INDEX);
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            if (!have) { error = "GitHub sent a redirect without an address"; break; }
            url = loc;
            continue;
        }
        if (status == 401 && github && useToken) {
            // An old or wrong token is refused even when the repository is public: try without it.
            useToken = false;
            refused = true;
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            continue;
        }
        if (status != 200) {
            std::string answer;
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(req, &avail) && avail && answer.size() < 4096) {
                std::string chunk(avail, '\0');
                DWORD got = 0;
                if (!WinHttpReadData(req, &chunk[0], avail, &got) || !got) break;
                answer.append(chunk.data(), got);
            }
            if (status == 401 || (status == 404 && refused)) error = "GitHub didn't accept the token (wrong, or expired?)";
            else if (status == 404) error = "Not found: the repository is private (add a token) or has no releases yet";
            else if (status == 403) error = "GitHub said no (403): too many checks this hour, or the token lacks access to Contents";
            else error = "GitHub answered " + std::to_string(status);
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            break;
        }
        // 200: read it all
        long long total = 0;
        bool readOk = true;
        std::vector<char> buf(64 * 1024);
        while (true) {
            DWORD got = 0;
            if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &got)) { readOk = false; break; }
            if (!got) break;
            if (toFile) {
                DWORD written = 0;
                if (!WriteFile(toFile, buf.data(), got, &written, nullptr) || written != got) { readOk = false; break; }
            } else body->append(buf.data(), got);
            total += got;
            if (progress && expected > 0) *progress = std::min(1.0f, (float)((double)total / (double)expected));
        }
        WinHttpCloseHandle(req);
        WinHttpCloseHandle(conn);
        if (!readOk) { error = "The download broke off: try again"; break; }
        ok = true;
        break;
    }
    WinHttpCloseHandle(session);
    if (!ok && error.empty()) error = "Too many redirects";
    return ok;
}

void Updater::check() {
    Shared& sh = shared();
    State s = (State)sh.state.load();
    if (s == State::Checking || s == State::Downloading) return;
    { Shared::Guard g(sh); sh.error.clear(); sh.token = m_token; }
    sh.state = (int)State::Checking;
    std::thread([&sh] {
        std::string token;
        { Shared::Guard g(sh); token = sh.token; }
        std::string body, error;
        std::wstring url = L"https://api.github.com/repos/" + widen(kRepo) + L"/releases/latest";
        if (!httpGet(url, token, false, &body, nullptr, 0, nullptr, error)) { sh.fail(error); return; }
        Release r;
        if (!parseRelease(body, r, error)) { sh.fail(error); return; }
        { Shared::Guard g(sh); sh.release = r; }
        sh.state = (int)(compareVersions(r.tag, currentVersion()) > 0 ? State::Available : State::UpToDate);
    }).detach();
}

void Updater::download() {
    Shared& sh = shared();
    if ((State)sh.state.load() != State::Available && (State)sh.state.load() != State::Failed) return;
    Release r = release();
    if (r.assetUrl.empty()) return;
    { Shared::Guard g(sh); sh.error.clear(); sh.token = m_token; }
    sh.progress = 0;
    sh.state = (int)State::Downloading;
    std::thread([&sh, r] {
        std::string token;
        { Shared::Guard g(sh); token = sh.token; }
        std::wstring tmp = exePath() + L".download";
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            sh.fail("Can't write next to the program: move ParametricCAD.exe to a folder you own (like Documents)");
            return;
        }
        std::string error;
        bool ok = httpGet(widen(r.assetUrl), token, true, nullptr, f, r.size, &sh.progress, error);
        LARGE_INTEGER size{};
        GetFileSizeEx(f, &size);
        CloseHandle(f);
        if (ok && r.size > 0 && size.QuadPart != r.size) { ok = false; error = "The download is incomplete: try again"; }
        if (ok) {  // a Windows program starts with "MZ"
            char mz[2] = {};
            std::ifstream in(tmp.c_str(), std::ios::binary);
            in.read(mz, 2);
            if (mz[0] != 'M' || mz[1] != 'Z') { ok = false; error = "What came down isn't a program: not installed"; }
        }
        if (!ok) { DeleteFileW(tmp.c_str()); sh.fail(error); return; }
        sh.progress = 1;
        sh.state = (int)State::Ready;
    }).detach();
}

bool Updater::installAndRestart(const std::vector<std::string>& openFiles) {
    if (state() != State::Ready) return false;
    std::wstring exe = exePath(), tmp = exe + L".download", old = exe + L".old";
    DeleteFileW(old.c_str());
    // A running exe can't be overwritten, but it can be renamed out of the way.
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        shared().fail("Couldn't move the running program aside (error " + std::to_string(GetLastError()) + ")");
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);  // put the old one back
        shared().fail("Couldn't put the new program in place (error " + std::to_string(GetLastError()) + ")");
        return false;
    }
    std::wstring cmd = L"\"" + exe + L"\"";
    for (const std::string& openFile : openFiles) cmd += L" \"" + widen(openFile, CP_ACP) + L"\"";
    std::wstring dir = exe.substr(0, exe.find_last_of(L"\\/"));
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        // the new version is in place anyway: it runs next time
        shared().fail("Updated, but couldn't restart: close and open ParametricCAD again");
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool Updater::cleanUpAfterUpdate() {
    std::wstring old = exePath() + L".old";
    if (GetFileAttributesW(old.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    // the old program may still be closing: give it a moment
    for (int i = 0; i < 20 && !DeleteFileW(old.c_str()); i++) Sleep(100);
    return true;
}

}  // namespace upd

#else
// ===========================================================================
// Other systems: releases are Windows-only, so there is nothing to update to.
// ===========================================================================
namespace upd {
void Updater::check() { shared().fail("Updates only work in the Windows version"); }
void Updater::download() {}
bool Updater::installAndRestart(const std::vector<std::string>&) { return false; }
bool Updater::cleanUpAfterUpdate() { return false; }
}  // namespace upd
#endif
