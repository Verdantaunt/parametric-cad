#include "VersionStore.h"

#include "raylib.h"  // CompressData / DecompressData
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace vc {

// ---------------------------------------------------------------------------------------------
// SHA-256 (FIPS 180-4)

namespace {
const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void block(uint32_t h[8], const unsigned char* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}
}  // namespace

std::string sha256(const std::string& data) {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    size_t n = data.size(), full = n / 64 * 64;
    const unsigned char* p = (const unsigned char*)data.data();
    for (size_t i = 0; i < full; i += 64) block(h, p + i);
    unsigned char tail[128] = {};
    size_t rest = n - full;
    std::memcpy(tail, p + full, rest);
    tail[rest] = 0x80;
    size_t tlen = rest < 56 ? 64 : 128;
    uint64_t bits = (uint64_t)n * 8;
    for (int i = 0; i < 8; i++) tail[tlen - 1 - i] = (unsigned char)(bits >> (8 * i));
    block(h, tail);
    if (tlen == 128) block(h, tail + 64);
    char out[65];
    for (int i = 0; i < 8; i++) std::snprintf(out + i * 8, 9, "%08x", h[i]);
    return std::string(out, 64);
}

// ---------------------------------------------------------------------------------------------
// Files

namespace {
bool readFile(const fs::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// Write to a temporary file first, then rename: a crash never leaves half a file behind
bool writeFileSafe(const fs::path& p, const std::string& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary);
        if (!out) return false;
        out << data;
        if (!out.good()) return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) { fs::remove(tmp, ec); return false; }
    return true;
}

bool validId(const std::string& id) {
    if (id.size() != 64) return false;
    for (char c : id) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

// Ref names become file names: anything other than plain letters, digits and - _ . is written as %XX
// (so "Ny idé" works on every system), and "/" separates folders ("heads/main").
std::string refToFile(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (std::isalnum(c) && c < 128) out += (char)c;
        else if (c == '-' || c == '_' || c == '.' || c == '/') out += (char)c;
        else { char b[4]; std::snprintf(b, 4, "%%%02X", c); out += b; }
    }
    return out;
}
std::string fileToRef(const std::string& file) {
    std::string out;
    for (size_t i = 0; i < file.size(); i++) {
        if (file[i] == '%' && i + 2 < file.size()) { out += (char)std::strtol(file.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else out += file[i];
    }
    return out;
}

const char kMagic[] = "PCADOBJ1";   // old file header: then the deflated object
const char kMagic2[] = "PCADOBJ2";  // header, sha256 of the deflated bytes (64 hex), then those bytes

// raylib's (de)compress prints a line every time: keep the log quiet while it works
struct QuietLog {
    QuietLog() { SetTraceLogLevel(LOG_WARNING); }
    ~QuietLog() { SetTraceLogLevel(LOG_INFO); }
};
}  // namespace

FolderStore::FolderStore(std::string folder) : m_folder(std::move(folder)) {}

bool FolderStore::exists() const {
    std::error_code ec;
    return fs::is_regular_file(fs::path(m_folder) / "HEAD", ec);
}

std::string FolderStore::objectPath(const std::string& id) const {
    return (fs::path(m_folder) / "objects" / id.substr(0, 2) / id.substr(2)).string();
}

bool FolderStore::hasObject(const std::string& id) {
    if (!validId(id)) return false;
    std::error_code ec;
    return fs::is_regular_file(objectPath(id), ec);
}

bool FolderStore::readObject(const std::string& id, std::string& data) {
    if (!validId(id)) return false;
    std::string file;
    if (!readFile(objectPath(id), file)) return false;
    size_t start = 8;
    if (file.compare(0, 8, kMagic2) == 0) {
        // Check the packed bytes before unpacking them: raylib's inflate has no bounds checks
        // and overruns its stack on a damaged stream, so it must only ever see intact data.
        if (file.size() < 8 + 64 || sha256(file.substr(8 + 64)) != file.substr(8, 64)) return false;
        start = 8 + 64;
    } else if (file.compare(0, 8, kMagic) != 0) {
        return false;
    }
    int size = 0;
    QuietLog quiet;
    unsigned char* raw = DecompressData((const unsigned char*)file.data() + start, (int)(file.size() - start), &size);
    if (!raw) return false;
    data.assign((const char*)raw, size);
    MemFree(raw);
    return sha256(data) == id;  // a damaged file is treated as missing
}

bool FolderStore::writeObject(const std::string& id, const std::string& data) {
    if (!validId(id)) return false;
    if (hasObject(id)) return true;  // same id = same contents
    int size = 0;
    QuietLog quiet;
    unsigned char* packed = CompressData((const unsigned char*)data.data(), (int)data.size(), &size);
    if (!packed) return false;
    std::string body((const char*)packed, size);
    std::string file(kMagic2, 8);
    file += sha256(body) + body;
    MemFree(packed);
    return writeFileSafe(objectPath(id), file);
}

std::string FolderStore::readRef(const std::string& name) {
    std::string s;
    if (!readFile(fs::path(m_folder) / "refs" / refToFile(name), s)) return "";
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return validId(s) ? s : "";
}

bool FolderStore::updateRef(const std::string& name, const std::string& value, const std::string& expected) {
    if (readRef(name) != expected) return false;
    return writeFileSafe(fs::path(m_folder) / "refs" / refToFile(name), value + "\n");
}

bool FolderStore::deleteRef(const std::string& name) {
    std::error_code ec;
    return fs::remove(fs::path(m_folder) / "refs" / refToFile(name), ec);
}

std::vector<std::string> FolderStore::listRefs(const std::string& prefix) {
    std::vector<std::string> out;
    fs::path root = fs::path(m_folder) / "refs";
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return out;
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file()) continue;
        std::string rel = fs::relative(it->path(), root, ec).generic_string();
        if (rel.size() > 4 && rel.compare(rel.size() - 4, 4, ".tmp") == 0) continue;
        std::string name = fileToRef(rel);
        if (name.compare(0, prefix.size(), prefix) == 0) out.push_back(name);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string FolderStore::readHead() {
    std::string s;
    if (!readFile(fs::path(m_folder) / "HEAD", s)) return "";
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    if (s.compare(0, 11, "ref: heads/") == 0) return fileToRef(s.substr(11));
    return "";
}

bool FolderStore::writeHead(const std::string& branch) {
    return writeFileSafe(fs::path(m_folder) / "HEAD", "ref: heads/" + refToFile(branch) + "\n");
}

// ---------------------------------------------------------------------------------------------
// Objects: "design\n<the .pcad text>" and "commit\n<json>"

namespace {
std::string put(Store& s, const std::string& type, const std::string& body) {
    std::string raw = type + "\n" + body;
    std::string id = sha256(raw);
    return s.writeObject(id, raw) ? id : "";
}

bool get(Store& s, const std::string& id, const std::string& type, std::string& body) {
    std::string raw;
    if (!s.readObject(id, raw)) return false;
    if (raw.compare(0, type.size() + 1, type + "\n") != 0) return false;
    body = raw.substr(type.size() + 1);
    return true;
}

bool readCommitFrom(Store& s, const std::string& id, Commit& c) {
    std::string body;
    if (!get(s, id, "commit", body)) return false;
    json j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    c.id = id;
    c.design  = j.value("design", "");
    c.parents = j.value("parents", std::vector<std::string>{});
    c.message = j.value("message", "");
    c.author  = j.value("author", "");
    c.time    = j.value("time", (int64_t)0);
    c.changes = j.value("changes", "");
    return true;
}

// Is `ancestor` the same as or an older version of `id`? (Walks the versions in `s`.)
bool isAncestor(Store& s, const std::string& ancestor, const std::string& id) {
    if (ancestor.empty()) return true;
    std::vector<std::string> todo = {id};
    std::set<std::string> seen;
    while (!todo.empty()) {
        std::string c = todo.back();
        todo.pop_back();
        if (c == ancestor) return true;
        if (!seen.insert(c).second) continue;
        Commit cm;
        if (readCommitFrom(s, c, cm)) for (auto& p : cm.parents) todo.push_back(p);
    }
    return false;
}

// Copy version `id`, its design and all older versions `to` is missing. Stops at versions `to`
// already has: a store always has everything older than what it has.
bool copyHistory(Store& from, Store& to, const std::string& id) {
    std::vector<std::string> todo = {id};
    std::set<std::string> seen;
    while (!todo.empty()) {
        std::string c = todo.back();
        todo.pop_back();
        if (c.empty() || !seen.insert(c).second || to.hasObject(c)) continue;
        Commit cm;
        std::string raw, draw;
        if (!readCommitFrom(from, c, cm) || !from.readObject(c, raw)) return false;
        if (!to.hasObject(cm.design)) {
            if (!from.readObject(cm.design, draw) || !to.writeObject(cm.design, draw)) return false;
        }
        for (auto& p : cm.parents) todo.push_back(p);
        // the version itself last, after everything it needs is there
        if (!to.writeObject(c, raw)) return false;
    }
    return true;
}
}  // namespace

// ---------------------------------------------------------------------------------------------
// Diff

std::string DesignDiff::text() const {
    std::string s;
    auto list = [&](const char* what, const std::vector<std::string>& v) {
        if (v.empty()) return;
        if (!s.empty()) s += ", ";
        s += what;
        for (size_t i = 0; i < v.size() && i < 3; i++) s += (i ? ", " : " ") + v[i];
        if (v.size() > 3) s += " +" + std::to_string(v.size() - 3) + " more";
    };
    list("added", added);
    list("changed", changed);
    list("removed", removed);
    if (otherChanges) s += s.empty() ? "settings changed" : ", settings";
    return s.empty() ? "no changes" : s;
}

DesignDiff diffDesigns(const std::string& oldText, const std::string& newText) {
    DesignDiff d;
    json a = json::parse(oldText.empty() ? "{}" : oldText, nullptr, false);
    json b = json::parse(newText, nullptr, false);
    if (a.is_discarded() || b.is_discarded() || !a.is_object() || !b.is_object()) { d.otherChanges = oldText != newText; return d; }
    struct F { std::string name, dump; };
    auto feats = [](json& root) {
        std::vector<std::pair<int, F>> out;
        if (root.contains("features") && root["features"].is_array())
            for (auto& f : root["features"]) out.push_back({f.value("id", 0), {f.value("name", std::string("?")), f.dump()}});
        root.erase("features");
        root.erase("nextId");
        return out;
    };
    auto fa = feats(a), fb = feats(b);
    std::map<int, F> oldById(fa.begin(), fa.end()), newById(fb.begin(), fb.end());
    for (auto& [id, f] : fb) {
        auto it = oldById.find(id);
        if (it == oldById.end()) d.added.push_back(f.name);
        else if (it->second.dump != f.dump) d.changed.push_back(f.name);
    }
    for (auto& [id, f] : fa) if (!newById.count(id)) d.removed.push_back(f.name);
    d.otherChanges = a != b;
    return d;
}

// ---------------------------------------------------------------------------------------------
// Repo

std::string Repo::folderFor(const std::string& designPath) { return designPath + "-history"; }

Repo::Repo(const std::string& folder) : m_store(folder) {}

bool Repo::init() {
    if (exists()) return true;
    std::error_code ec;
    fs::create_directories(fs::path(m_store.folder()) / "objects", ec);
    fs::create_directories(fs::path(m_store.folder()) / "refs" / "heads", ec);
    // a note for anyone who finds the folder
    std::ofstream(fs::path(m_store.folder()) / "README.txt")
        << "Version history of the design next to this folder (ParametricCAD).\n"
           "Open the design and use Version history (clock button) to see or restore versions.\n"
           "Keep this folder together with the .pcad file. Deleting it deletes the history, not the design.\n";
    std::ofstream(fs::path(m_store.folder()) / "format") << "1\n";
    return m_store.writeHead("main");
}

std::string Repo::branch() {
    std::string b = m_store.readHead();
    return b.empty() ? "main" : b;
}

std::string Repo::headId() { return m_store.readRef("heads/" + branch()); }
std::string Repo::branchId(const std::string& name) { return m_store.readRef("heads/" + name); }

std::vector<std::string> Repo::branches() {
    std::vector<std::string> out;
    for (auto& r : m_store.listRefs("heads/")) out.push_back(r.substr(6));
    std::string cur = branch();
    if (std::find(out.begin(), out.end(), cur) == out.end()) out.push_back(cur);  // a new history: main before its first version
    std::sort(out.begin(), out.end(), [](const std::string& x, const std::string& y) {
        if ((x == "main") != (y == "main")) return x == "main";
        return x < y;
    });
    return out;
}

std::string Repo::commit(const std::string& designText, const std::string& message, const std::string& author,
                         std::string& error, bool* unchanged) {
    if (unchanged) *unchanged = false;
    if (!init()) { error = "Could not create the history folder " + m_store.folder(); return ""; }
    std::string parent = headId();
    std::string design = put(m_store, "design", designText);
    if (design.empty()) { error = "Could not write to " + m_store.folder(); return ""; }
    std::string oldText;
    if (!parent.empty()) {
        Commit p;
        if (readCommitFrom(m_store, parent, p)) {
            if (p.design == design) { if (unchanged) *unchanged = true; return parent; }
            get(m_store, p.design, "design", oldText);
        }
    }
    json j;
    j["design"]  = design;
    j["parents"] = parent.empty() ? std::vector<std::string>{} : std::vector<std::string>{parent};
    j["message"] = message;
    j["author"]  = author;
    j["time"]    = (int64_t)std::time(nullptr);
    j["changes"] = parent.empty() ? std::string("first version") : diffDesigns(oldText, designText).text();
    std::string id = put(m_store, "commit", j.dump(1));
    if (id.empty()) { error = "Could not write to " + m_store.folder(); return ""; }
    if (!m_store.updateRef("heads/" + branch(), id, parent)) { error = "The branch moved while saving. Try again."; return ""; }
    return id;
}

bool Repo::readCommit(const std::string& id, Commit& out) { return readCommitFrom(m_store, id, out); }

bool Repo::readDesign(const std::string& commitId, std::string& designText) {
    Commit c;
    return readCommit(commitId, c) && get(m_store, c.design, "design", designText);
}

std::vector<Commit> Repo::log(const std::string& from, size_t max) {
    std::vector<Commit> out;
    std::string start = from.empty() ? headId() : from;
    std::vector<std::string> todo = {start};
    std::set<std::string> seen;
    while (!todo.empty() && out.size() < max) {
        std::string id = todo.back();
        todo.pop_back();
        if (id.empty() || !seen.insert(id).second) continue;
        Commit c;
        if (!readCommit(id, c)) continue;
        out.push_back(c);
        for (auto& p : c.parents) todo.push_back(p);
    }
    std::stable_sort(out.begin(), out.end(), [](const Commit& a, const Commit& b) { return a.time > b.time; });
    return out;
}

std::string Repo::checkBranchName(const std::string& name) {
    if (name.empty()) return "Give the branch a name";
    if (name.size() > 60) return "That name is too long";
    if (name.front() == ' ' || name.back() == ' ' || name.front() == '.') return "No space or dot at the start or end";
    for (unsigned char c : name)
        if (c < 32 || std::strchr("/\\:*?\"<>|", c)) return "A branch name can't have / \\ : * ? \" < > |";
    return "";
}

std::string Repo::createBranch(const std::string& name, const std::string& atCommit) {
    std::string bad = checkBranchName(name);
    if (!bad.empty()) return bad;
    for (auto& b : branches()) {
        std::string x = b, y = name;
        std::transform(x.begin(), x.end(), x.begin(), ::tolower);
        std::transform(y.begin(), y.end(), y.begin(), ::tolower);
        if (x == y) return "There is already a branch called " + b;
    }
    if (!m_store.hasObject(atCommit)) return "Save a version first";
    if (!m_store.updateRef("heads/" + name, atCommit, "")) return "Could not create the branch";
    return "";
}

std::string Repo::switchBranch(const std::string& name) {
    if (branchId(name).empty() && name != branch()) return "No branch called " + name;
    return m_store.writeHead(name) ? "" : "Could not switch branch";
}

std::string Repo::deleteBranch(const std::string& name) {
    if (name == branch()) return "Switch to another branch before deleting this one";
    if (branchId(name).empty()) return "No branch called " + name;
    return m_store.deleteRef("heads/" + name) ? "" : "Could not delete the branch";
}

std::string Repo::renameBranch(const std::string& from, const std::string& to) {
    std::string id = branchId(from);
    if (id.empty()) return "No branch called " + from;
    std::string err = createBranch(to, id);
    if (!err.empty()) return err;
    bool current = from == branch();
    m_store.deleteRef("heads/" + from);
    if (current) m_store.writeHead(to);
    return "";
}

// ---------------------------------------------------------------------------------------------
// Sync

SyncResult push(Repo& local, Store& remote, const std::string& branch) {
    std::string mine = local.branchId(branch);
    if (mine.empty()) return SyncResult::Missing;
    std::string theirs = remote.readRef("heads/" + branch);
    if (theirs == mine) return SyncResult::UpToDate;
    if (!theirs.empty() && !isAncestor(local.store(), theirs, mine)) return SyncResult::Diverged;
    if (!copyHistory(local.store(), remote, mine)) return SyncResult::Failed;
    return remote.updateRef("heads/" + branch, mine, theirs) ? SyncResult::Done : SyncResult::Diverged;
}

SyncResult pull(Repo& local, Store& remote, const std::string& branch) {
    std::string theirs = remote.readRef("heads/" + branch);
    if (theirs.empty()) return SyncResult::Missing;
    std::string mine = local.branchId(branch);
    if (theirs == mine) return SyncResult::UpToDate;
    if (!local.init()) return SyncResult::Failed;
    if (!copyHistory(remote, local.store(), theirs)) return SyncResult::Failed;
    if (!isAncestor(local.store(), mine, theirs)) return SyncResult::Diverged;
    return local.store().updateRef("heads/" + branch, theirs, mine) ? SyncResult::Done : SyncResult::Diverged;
}

const char* syncResultText(SyncResult r) {
    switch (r) {
    case SyncResult::UpToDate: return "already up to date";
    case SyncResult::Done:     return "done";
    case SyncResult::Diverged: return "both sides have new versions";
    case SyncResult::Missing:  return "no such branch";
    default:                   return "failed";
    }
}

std::string defaultAuthor() {
    const char* u = std::getenv("USERNAME");
    if (!u || !*u) u = std::getenv("USER");
    return (u && *u) ? u : "me";
}

}  // namespace vc
