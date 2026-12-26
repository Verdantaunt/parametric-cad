// The library folder (see Library.h).

#include "Library.h"
#include "Components.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace lib {

namespace {

const char* kExt     = ".pcad";
const char* kHistory = "-history";
const char* kDocs    = "Documentation";
const char* kTrash   = ".deleted";

fs::path P(const std::string& s) { return fs::u8path(s); }

bool endsWith(const std::string& s, const std::string& end) {
    return s.size() >= end.size() && lower(s.substr(s.size() - end.size())) == lower(end);
}

int64_t unixTime(const fs::path& p) {
    std::error_code ec;
    auto t = fs::last_write_time(p, ec);
    if (ec) return 0;
    auto sys = std::chrono::system_clock::now() +
               std::chrono::duration_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now());
    // the two clocks are read a moment apart: round, so the same file always gives the same second
    return (int64_t)std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch() + std::chrono::milliseconds(500)).count();
}

DocKind kindOf(const std::string& file) {
    if (endsWith(file, ".md")) return DocKind::Note;
    for (const char* e : {".png", ".jpg", ".jpeg", ".bmp", ".gif"})
        if (endsWith(file, e)) return DocKind::Picture;
    return DocKind::File;
}

void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    for (size_t at = 0; !from.empty() && (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
}

// A name like `base` that isn't taken yet: "Box", "Box 2", "Box 3" ...
std::string freeName(const std::string& base, const std::function<bool(const std::string&)>& taken) {
    if (!taken(base)) return base;
    for (int k = 2;; k++) {
        std::string n = base + " " + std::to_string(k);
        if (!taken(n)) return n;
    }
}

bool copyFile(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    return fs::copy_file(from, to, ec) && !ec;
}

}  // namespace

std::string lower(std::string s) {
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 128) s[i] = (char)std::tolower(c);
        else if (c == 0xC3 && i + 1 < s.size()) {  // Æ Ø Å É ... -> æ ø å é
            unsigned char d = (unsigned char)s[i + 1];
            if (d >= 0x80 && d <= 0x9E && d != 0x97) s[i + 1] = (char)(d + 0x20);
            i++;
        }
    }
    return s;
}

std::string cleanFileName(std::string s) {
    for (char& c : s)
        if ((unsigned char)c <= 32 || std::strchr("<>:\"/\\|?*", c)) c = '_';
    return s;
}

// ---------------------------------------------------------------------------------------------
// Names and files

std::string Moved::map(const std::string& path) const {
    if (from.empty() || path.empty()) return path;
    fs::path p = P(path).lexically_normal(), f = P(from).lexically_normal();
    if (samePath(path, from)) return to;
    std::string ps = p.generic_u8string(), fs_ = f.generic_u8string();
    if (ps.size() > fs_.size() + 1 && ps[fs_.size()] == '/' && sameName(ps.substr(0, fs_.size()), fs_)) {
        fs::path out = P(to) / P(ps.substr(fs_.size() + 1));
        out.make_preferred();
        return out.u8string();
    }
    return path;
}

std::string checkName(const std::string& name) {
    if (name.empty()) return "Give it a name";
    if (name.size() > 80) return "That name is too long";
    if (name.front() == ' ' || name.back() == ' ') return "No space at the start or end";
    if (name.front() == '.' || name.back() == '.') return "No dot at the start or end";
    for (unsigned char c : name)
        if (c < 32 || std::strchr("/\\:*?\"<>|[]", c)) return "A name can't have / \\ : * ? \" < > | [ ]";
    if (endsWith(name, kHistory)) return "A name can't end in -history";
    std::string base = lower(name.substr(0, name.find('.')));
    for (const char* r : {"con", "prn", "aux", "nul"})
        if (base == r) return "Windows keeps that name for itself";
    if (base.size() == 4 && (base.compare(0, 3, "com") == 0 || base.compare(0, 3, "lpt") == 0) && base[3] >= '0' && base[3] <= '9')
        return "Windows keeps that name for itself";
    return "";
}

bool sameName(const std::string& a, const std::string& b) { return lower(a) == lower(b); }

bool matches(const std::string& text, const std::string& query) { return lower(text).find(lower(query)) != std::string::npos; }

bool samePath(const std::string& a, const std::string& b) {
    if (a == b) return true;
    if (a.empty() || b.empty()) return false;
    std::error_code ec;
    if (fs::equivalent(P(a), P(b), ec) && !ec) return true;
    std::string x = P(a).lexically_normal().generic_u8string(), y = P(b).lexically_normal().generic_u8string();
#ifdef _WIN32
    return sameName(x, y);
#else
    return x == y;
#endif
}

bool exists(const std::string& path) {
    std::error_code ec;
    return !path.empty() && fs::exists(P(path), ec);
}

bool readFile(const std::string& path, std::string& data) {
    std::ifstream in(P(path), std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    data = ss.str();
    return true;
}

// Puts a file in place whole or not at all: a full disk, a crash or a power cut halfway leaves the old one as it was.
bool writeFile(const std::string& path, const std::string& data) {
    std::error_code ec;
    fs::path p = P(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += ".tmp";
#ifdef _WIN32
    std::FILE* f = _wfopen(tmp.c_str(), L"wb");
#else
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
#endif
    if (f) {
        bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size() && std::fflush(f) == 0;
        // on the disk itself before it takes the old one's place, or a power cut can leave an empty file under the right name
#ifdef _WIN32
        if (ok) _commit(_fileno(f));
#else
        if (ok) fsync(fileno(f));
#endif
        ok = std::fclose(f) == 0 && ok;
        if (!ok) { fs::remove(tmp, ec); return false; }  // the disk is full: writing into the old file would only destroy that too
        fs::rename(tmp, p, ec);
        if (!ec) return true;
        fs::remove(tmp, ec);
    }
    // the folder doesn't allow new files, or the file is held by a sync program: write into it instead
    std::ofstream out(p, std::ios::binary);
    if (!out) return false;
    out << data;
    out.close();
    return (bool)out;
}

std::string fileName(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string stem(const std::string& path) {
    std::string n = fileName(path);
    size_t dot = n.rfind('.');
    return dot == std::string::npos || dot == 0 ? n : n.substr(0, dot);
}

std::string parentName(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? "" : fileName(path.substr(0, slash));
}

// ---------------------------------------------------------------------------------------------
// Previews

std::string previewFile(const std::string& modelPath, const char* file) {
    return (P(modelPath + kHistory) / file).u8string();
}

bool previewFresh(const std::string& modelPath) {
    std::error_code a, b;
    auto made = fs::last_write_time(P(previewFile(modelPath, "info.json")), a);
    auto model = fs::last_write_time(P(modelPath), b);
    return !a && !b && made >= model;
}

void writeInfo(const std::string& modelPath, const Info& i) {
    json j = {{"size", {i.x, i.y, i.z}}, {"bodies", i.bodies}, {"joints", i.joints}};
    writeFile(previewFile(modelPath, "info.json"), j.dump());
}

bool readInfo(const std::string& modelPath, Info& i) {
    std::string s;
    if (!readFile(previewFile(modelPath, "info.json"), s)) return false;
    json j = json::parse(s, nullptr, false);
    if (!j.is_object() || !j.contains("size") || !j["size"].is_array() || j["size"].size() != 3) return false;
    for (const json& v : j["size"]) if (!v.is_number()) return false;
    i.x = j["size"][0].get<float>();
    i.y = j["size"][1].get<float>();
    i.z = j["size"][2].get<float>();
    if (j.contains("bodies") && j["bodies"].is_number()) i.bodies = j["bodies"].get<int>();
    if (j.contains("joints") && j["joints"].is_number()) i.joints = j["joints"].get<int>();
    return true;
}

// ---------------------------------------------------------------------------------------------
// Reading the folders

// Does it have a drawing, and which other designs does it hold? Read from the file when it has changed.
const Library::Meta& Library::meta(const std::string& path) {
    std::error_code ec;
    int64_t stamp = fileStamp(path);
    uint64_t size = (uint64_t)fs::file_size(P(path), ec);
    Meta& m = m_meta[path];
    if (m.stamp == stamp && m.size == size && stamp) return m;
    m = {stamp, size, false, {}};
    std::string text;
    if (!readFile(path, text)) return m;
    bool maybeLinks = text.find("\"linkPath\"") != std::string::npos;
    if (!maybeLinks && text.find("\"drawing\"") == std::string::npos) return m;  // the usual case: no need to parse it
    json j = json::parse(text, nullptr, false);
    if (!j.is_object()) return m;
    m.drawing = j.contains("drawing");
    if (j.contains("features") && j["features"].is_array())
        for (const json& f : j["features"])
            if (f.is_object() && f.contains("linkPath") && f["linkPath"].is_string() && f.contains("id") && f["id"].is_number())
                m.links.push_back({f["id"].get<int>(), f["linkPath"].get<std::string>(),
                                   f.contains("linkRel") && f["linkRel"].is_string() ? f["linkRel"].get<std::string>() : ""});
    return m;
}

void Library::scan() {
    m_projects.clear();
    m_loose.clear();
    m_trash.clear();
    std::error_code ec;
    if (m_root.empty() || !fs::is_directory(P(m_root), ec)) return;
    auto isModel = [&](const fs::directory_entry& e) {
        std::error_code err;
        return e.is_regular_file(err) && endsWith(e.path().u8string(), kExt);
    };
    auto readModel = [&](const fs::path& p, const std::string& project) {
        Model m;
        m.path = p.u8string();
        m.name = stem(m.path);
        m.project = project;
        m.time = unixTime(p);
        m.drawing = meta(m.path).drawing;
        return m;
    };
    auto newest = [](const Model& a, const Model& b) { return a.time != b.time ? a.time > b.time : lower(a.name) < lower(b.name); };
    for (auto it = fs::directory_iterator(P(m_root), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::string name = it->path().filename().u8string();
        if (isModel(*it)) { m_loose.push_back(readModel(it->path(), "")); continue; }
        std::error_code err;
        if (!it->is_directory(err) || name[0] == '.' || endsWith(name, kHistory)) continue;
        Project pr;
        pr.name = name;
        pr.path = it->path().u8string();
        for (auto in = fs::directory_iterator(it->path(), err); !err && in != fs::directory_iterator(); in.increment(err))
            if (isModel(*in)) pr.models.push_back(readModel(in->path(), name));
        std::error_code derr;
        for (auto in = fs::directory_iterator(it->path() / kDocs, derr); !derr && in != fs::directory_iterator(); in.increment(derr)) {
            std::error_code e2;
            std::string file = in->path().filename().u8string();
            if (!in->is_regular_file(e2) || file[0] == '.' || endsWith(file, ".tmp")) continue;
            Doc d;
            d.path = in->path().u8string();
            d.kind = kindOf(file);
            d.name = d.kind == DocKind::Note ? stem(file) : file;
            d.project = name;
            d.time = unixTime(in->path());
            d.size = (uint64_t)in->file_size(e2);
            pr.docs.push_back(d);
        }
        std::sort(pr.models.begin(), pr.models.end(), newest);
        std::sort(pr.docs.begin(), pr.docs.end(), [](const Doc& a, const Doc& b) {
            return a.kind != b.kind ? a.kind < b.kind : lower(a.name) < lower(b.name);
        });
        m_projects.push_back(std::move(pr));
    }
    std::sort(m_loose.begin(), m_loose.end(), newest);
    std::sort(m_projects.begin(), m_projects.end(), [](const Project& a, const Project& b) { return lower(a.name) < lower(b.name); });
    std::error_code terr;
    for (auto it = fs::directory_iterator(P(m_root) / kTrash, terr); !terr && it != fs::directory_iterator(); it.increment(terr)) {
        std::string s;
        if (!readFile((it->path() / "what.json").u8string(), s)) continue;
        json j = json::parse(s, nullptr, false);
        if (!j.is_object()) continue;
        try {
            m_trash.push_back({it->path().filename().u8string(), j.value("kind", ""), j.value("name", ""), j.value("project", ""), j.value("time", (int64_t)0)});
        } catch (const json::exception&) {}  // not ours: leave it alone
    }
    std::sort(m_trash.begin(), m_trash.end(), [](const Trashed& a, const Trashed& b) { return a.time != b.time ? a.time > b.time : a.id > b.id; });
}

std::vector<Model> Library::models() const {
    std::vector<Model> all = m_loose;
    for (const Project& p : m_projects) all.insert(all.end(), p.models.begin(), p.models.end());
    std::stable_sort(all.begin(), all.end(), [](const Model& a, const Model& b) { return a.time > b.time; });
    return all;
}

const Project* Library::project(const std::string& name) const {
    for (const Project& p : m_projects)
        if (sameName(p.name, name)) return &p;
    return nullptr;
}

const Model* Library::model(const std::string& path) const {
    for (const Model& m : m_loose) if (m.path == path) return &m;
    for (const Project& p : m_projects)
        for (const Model& m : p.models) if (m.path == path) return &m;
    return nullptr;
}

const Model* Library::modelNamed(const std::string& name, const std::string& in) const {
    if (const Project* p = in.empty() ? nullptr : project(in))
        for (const Model& m : p->models) if (sameName(m.name, name)) return &m;
    for (const Model& m : m_loose) if (sameName(m.name, name)) return &m;
    for (const Project& p : m_projects)
        for (const Model& m : p.models) if (sameName(m.name, name)) return &m;
    return nullptr;
}

bool Library::contains(const std::string& path) const {
    if (m_root.empty() || path.empty()) return false;
    std::string r = P(m_root).lexically_normal().generic_u8string() + "/", p = P(path).lexically_normal().generic_u8string();
    return p.size() > r.size() && sameName(p.substr(0, r.size()), r);
}

std::string Library::folder(const std::string& name) const {
    return name.empty() ? m_root : (P(m_root) / P(name)).u8string();
}

std::string Library::modelPath(const std::string& name, const std::string& project) const {
    return (P(folder(project)) / P(name + kExt)).u8string();
}

std::string Library::freeModelName(const std::string& name, const std::string& project) const {
    return freeName(name, [&](const std::string& n) { return exists(modelPath(n, project)); });
}

// ---------------------------------------------------------------------------------------------
// Links between models (components) follow when files move

std::vector<Library::Resolved> Library::links() {
    std::vector<Resolved> out;
    for (const Model& m : models())
        for (const Link& l : meta(m.path).links) {
            Feature f;
            f.linkPath = l.path;
            f.linkRel = l.rel;
            out.push_back({m.path, l.feature, componentFile(f, m.path)});
        }
    return out;
}

void Library::relink(const std::vector<Resolved>& before, const Moved& moved) {
    std::map<std::string, std::vector<Resolved>> todo;  // by the model file as it is called now
    for (const Resolved& r : before) {
        std::string model = moved.map(r.model), file = moved.map(r.file);
        if (model != r.model || file != r.file) todo[model].push_back({model, r.feature, file});
    }
    for (const auto& [model, list] : todo) {
        std::string text;
        if (!readFile(model, text)) continue;
        json j = json::parse(text, nullptr, false);
        if (!j.is_object() || !j.contains("features") || !j["features"].is_array()) continue;
        for (json& f : j["features"])
            for (const Resolved& r : list)
                if (f.is_object() && f.contains("id") && f["id"] == r.feature) {
                    f["linkPath"] = r.file;
                    f["linkRel"] = componentRelPath(r.file, model);
                }
        std::error_code ec;
        auto when = fs::last_write_time(P(model), ec);
        // the design itself didn't change: keep its time, so it doesn't jump to the top of the lists
        if (writeFile(model, j.dump(2)) && !ec) fs::last_write_time(P(model), when, ec);
    }
}

// ---------------------------------------------------------------------------------------------
// Changes

// Move a model file with its history folder. If the second half fails, the first is undone.
bool Library::movePair(const std::string& from, const std::string& to, std::string& error) {
    std::error_code ec;
    fs::create_directories(P(to).parent_path(), ec);
    fs::rename(P(from), P(to), ec);
    if (ec) { error = "Could not move " + fileName(from) + " (is it open in another program?)"; return false; }
    if (exists(from + kHistory)) {
        fs::rename(P(from + kHistory), P(to + kHistory), ec);
        if (ec) {
            std::error_code back;
            fs::rename(P(to), P(from), back);
            error = "Could not move the versions of " + fileName(from) + " (are they open in another program?)";
            return false;
        }
    }
    return true;
}

bool Library::createProject(const std::string& name, std::string& error) {
    error = checkName(name);
    if (!error.empty()) return false;
    std::error_code ec;
    scan();
    if (project(name) || exists(folder(name))) { error = "There is already a project called " + name; return false; }
    fs::create_directories(P(folder(name)) / kDocs, ec);
    if (ec) { error = "Could not make a folder in " + m_root; return false; }
    scan();
    return true;
}

bool Library::renameProject(const std::string& name, const std::string& to, Moved& moved, std::string& error) {
    error = checkName(to);
    if (!error.empty()) return false;
    if (!sameName(name, to) && exists(folder(to))) { error = "There is already a project called " + to; return false; }
    scan();
    std::vector<Resolved> before = links();
    std::error_code ec;
    fs::rename(P(folder(name)), P(folder(to)), ec);
    if (ec) { error = "Could not rename the project (is a file in it open in another program?)"; return false; }
    moved = {folder(name), folder(to)};
    relink(before, moved);
    scan();
    return true;
}

bool Library::moveModel(const std::string& path, const std::string& project, Moved& moved, std::string& error) {
    std::string to = modelPath(freeModelName(stem(path), project), project);
    if (samePath(P(path).parent_path().u8string(), folder(project))) { error = "It is already there"; return false; }
    scan();
    std::vector<Resolved> before = links();
    if (!movePair(path, to, error)) return false;
    moved = {path, to};
    relink(before, moved);
    scan();
    return true;
}

bool Library::renameModel(const std::string& path, const std::string& to, Moved& moved, std::string& error) {
    error = checkName(to);
    if (!error.empty()) return false;
    scan();
    const Model* m = model(path);
    std::string project = m ? m->project : "", old = stem(path);
    std::string target = modelPath(to, project);
    if (!sameName(old, to) && exists(target)) { error = "There is already a model called " + to + " there"; return false; }
    std::vector<Resolved> before = links();
    if (!movePair(path, target, error)) return false;
    moved = {path, target};
    relink(before, moved);
    // notes in the same project that show this model
    if (const lib::Project* p = project.empty() ? nullptr : this->project(project))
        for (const Doc& d : p->docs) {
            std::string text;
            if (d.kind != DocKind::Note || !readFile(d.path, text)) continue;
            std::string was = text;
            replaceAll(text, "[[model:" + old + "]]", "[[model:" + to + "]]");
            replaceAll(text, "[[drawing:" + old + "]]", "[[drawing:" + to + "]]");
            if (text != was) writeFile(d.path, text);
        }
    scan();
    return true;
}

std::string Library::copyModel(const std::string& path, const std::string& project, std::string& error) {
    std::string to = modelPath(freeModelName(stem(path), project), project);
    std::error_code ec;
    fs::create_directories(P(to).parent_path(), ec);
    std::string text;
    if (!readFile(path, text) || !writeFile(to, text)) { error = "Could not copy " + fileName(path); return ""; }
    if (exists(path + kHistory)) {
        fs::copy(P(path + kHistory), P(to + kHistory), fs::copy_options::recursive, ec);
        if (ec) fs::remove_all(P(to + kHistory), ec);  // half a history is worse than none: start a new one
    }
    // its components: the relative paths are different from here
    Meta m = meta(path);
    std::vector<Resolved> was;
    for (const Link& l : m.links) {
        Feature f;
        f.linkPath = l.path;
        f.linkRel = l.rel;
        was.push_back({path, l.feature, componentFile(f, path)});
    }
    relink(was, {path, to});
    scan();
    return to;
}

std::string Library::createNote(const std::string& project, const std::string& name, std::string& error) {
    error = checkName(name);
    if (!error.empty()) return "";
    fs::path dir = P(folder(project)) / kDocs;
    std::string free = freeName(name, [&](const std::string& n) { return exists((dir / P(n + ".md")).u8string()); });
    std::string path = (dir / P(free + ".md")).u8string();
    if (!writeFile(path, "")) { error = "Could not write to " + dir.u8string(); return ""; }
    scan();
    return path;
}

std::string Library::addFile(const std::string& project, const std::string& source, std::string& error) {
    std::error_code ec;
    if (!fs::is_regular_file(P(source), ec)) { error = fileName(source) + " is not a file"; return ""; }
    fs::path dir = P(folder(project)) / kDocs;
    fs::create_directories(dir, ec);
    std::string file = fileName(source), base = stem(source), ext = file.substr(base.size());
    std::string free = freeName(base, [&](const std::string& n) { return exists((dir / P(n + ext)).u8string()); });
    std::string path = (dir / P(free + ext)).u8string();
    if (!copyFile(P(source), P(path))) { error = "Could not copy " + file; return ""; }
    scan();
    return path;
}

bool Library::renameDoc(const Doc& d, const std::string& name, Moved& moved, std::string& error) {
    error = checkName(name);
    if (!error.empty()) return false;
    // the ending stays: "photo.jpg" renamed to "First print" is "First print.jpg"
    std::string ext = d.kind == DocKind::Note ? ".md" : d.name.substr(stem(d.name).size());
    std::string file = name + (endsWith(name, ext) ? "" : ext);
    std::string to = (P(d.path).parent_path() / P(file)).u8string();
    if (!sameName(fileName(d.path), file) && exists(to)) { error = "There is already a file called " + file; return false; }
    std::error_code ec;
    fs::rename(P(d.path), P(to), ec);
    if (ec) { error = "Could not rename " + d.name + " (is it open in another program?)"; return false; }
    moved = {d.path, to};
    if (d.kind == DocKind::Picture)
        if (const Project* p = project(d.project))
            for (const Doc& n : p->docs) {
                std::string text;
                if (n.kind != DocKind::Note || !readFile(n.path, text)) continue;
                std::string was = text;
                replaceAll(text, "![](<" + d.name + ">)", "![](<" + file + ">)");
                if (text != was) writeFile(n.path, text);
            }
    scan();
    return true;
}

// ---------------------------------------------------------------------------------------------
// Deleted things

bool Library::remove(const std::string& path, const char* kind, std::string& error) {
    if (!contains(path) || !exists(path)) { error = "That is not in the library"; return false; }
    std::string k = kind;
    json j = {{"kind", k}, {"file", fileName(path)}, {"time", (int64_t)std::time(nullptr)}};
    j["name"] = k == "model" ? stem(path) : k == "document" && kindOf(path) == DocKind::Note ? stem(path) : fileName(path);
    fs::path rel = P(path).parent_path().lexically_relative(P(m_root));  // "." or "Robot arm" or "Robot arm/Documentation"
    j["project"] = rel == "." || rel.empty() ? "" : rel.begin()->u8string();
    fs::path dir;
    std::string base = std::to_string((int64_t)std::time(nullptr));
    base = freeName(base, [&](const std::string& n) { return exists((P(m_root) / kTrash / n).u8string()); });
    dir = P(m_root) / kTrash / base;
    if (!writeFile((dir / "what.json").u8string(), j.dump(1))) { error = "Could not write to " + m_root; return false; }
    if (!movePair(path, (dir / "content" / P(fileName(path))).u8string(), error)) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        return false;
    }
    scan();
    return true;
}

bool Library::restore(const std::string& id, std::string& error) {
    fs::path dir = P(m_root) / kTrash / P(id);
    std::string s;
    json j;
    if (id.empty() || !readFile((dir / "what.json").u8string(), s) || !(j = json::parse(s, nullptr, false)).is_object()) { error = "It isn't there any more"; return false; }
    std::string kind, project, file;
    try {
        kind = j.value("kind", "");
        project = j.value("project", "");
        file = j.value("file", "");
    } catch (const json::exception&) {}
    // only plain names from the file: nothing may point outside the library
    if (file.empty() || fileName(file) != file || (!project.empty() && !checkName(project).empty())) { error = "It can't be restored"; return false; }
    fs::path to = P(folder(project));
    if (kind == "document") to /= kDocs;
    std::string base = kind == "project" ? file : stem(file), ext = file.substr(base.size());
    base = freeName(base, [&](const std::string& n) { return exists((to / P(n + ext)).u8string()); });
    if (!movePair((dir / "content" / P(file)).u8string(), (to / P(base + ext)).u8string(), error)) return false;
    std::error_code ec;
    fs::remove_all(dir, ec);
    scan();
    return true;
}

bool Library::removeForGood(const std::string& id, std::string& error) {
    if (id.empty() || fileName(id) != id || id[0] == '.') { error = "It isn't there any more"; return false; }
    fs::path dir = P(m_root) / kTrash / P(id);
    std::error_code ec;
    if (!exists((dir / "what.json").u8string())) { error = "It isn't there any more"; return false; }
    fs::remove_all(dir, ec);
    if (ec) error = "Could not delete everything (is a file open in another program?)";
    scan();
    return !ec;
}

}  // namespace lib
