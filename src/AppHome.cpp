// The library in the window: home screen, project pages, data panel, preview pictures, and the boxes that ask
// for a name before something is saved, renamed or deleted. The folders themselves are handled by Library.cpp,
// the notes by AppNotes.cpp.
//
// Lists are drawn straight from m_lib, so nothing may change the library while drawing: buttons call later(),
// and the work is done at the start of the next frame (runLater).

#include "App.h"
#include "Parameters.h"
#include "MeshImport.h"
#include "Desktop.h"
#include "Demos.h"
#include "AppFiles.h"
#include "FileDialog.h"
#include "Ui.h"
#include "raymath.h"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>

using namespace ui;

namespace {

constexpr float kNavW = 230, kTopH = 54, kBottomH = 28;
constexpr int   kSearchHome = 1500, kSearchData = 1501, kNameField = 1502, kSaveName = 1503, kSaveProject = 1504;  // text fields

}  // namespace

std::string whenShort(int64_t t) {
    std::time_t now = std::time(nullptr), then = (std::time_t)t;
    int64_t ago = (int64_t)now - t;
    if (ago < 60) return "just now";
    if (ago < 3600) return std::to_string(ago / 60) + " min ago";
    if (ago < 6 * 3600) return std::to_string(ago / 3600) + " h ago";
    std::tm a = *std::localtime(&now), b = *std::localtime(&then);
    char buf[32];
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) {
        std::strftime(buf, sizeof buf, "today %H:%M", &b);
        return buf;
    }
    std::tm y = a;
    y.tm_mday--;
    y.tm_hour = 12;
    std::mktime(&y);
    if (y.tm_year == b.tm_year && y.tm_yday == b.tm_yday) return "yesterday";
    static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    std::string s = std::to_string(b.tm_mday) + " " + months[b.tm_mon];
    return a.tm_year == b.tm_year ? s : s + " " + std::to_string(b.tm_year + 1900);
}

namespace {

std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }


void heading(const char* s, float x, float y) { text(s, x, y, 14, col::subtle, Weight::Bold); }

void dashedBox(Rectangle r, Color c) {
    for (float x = r.x; x < r.x + r.width; x += 8) {
        float w = std::min(5.0f, r.x + r.width - x);
        DrawRectangleRec({x, r.y, w, 1}, c);
        DrawRectangleRec({x, r.y + r.height - 1, w, 1}, c);
    }
    for (float y = r.y; y < r.y + r.height; y += 8) {
        float h = std::min(5.0f, r.y + r.height - y);
        DrawRectangleRec({r.x, y, 1, h}, c);
        DrawRectangleRec({r.x + r.width - 1, y, 1, h}, c);
    }
}

void applyClip(Rectangle r) {
    float k = ui::scale();
    int x0 = (int)std::floor(r.x * k), y0 = (int)std::floor(r.y * k);
    BeginScissorMode(x0, y0, std::max(0, (int)std::ceil((r.x + r.width) * k) - x0), std::max(0, (int)std::ceil((r.y + r.height) * k) - y0));
}

Texture2D smallTexture(const Image& img) {
    Texture2D t = LoadTextureFromImage(img);
    if (t.id) {  // shown at many sizes, mostly smaller than it is
        GenTextureMipmaps(&t);
        SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
        SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
    }
    return t;
}

bool isDemo(const std::string& path) { return path.compare(0, 5, "demo:") == 0; }

lib::Model fileModel(const std::string& path) {  // a design that isn't in the library
    lib::Model m;
    m.path = path;
    m.name = lib::stem(path);
    m.time = fileStamp(path) ? 1 : 0;
    std::error_code ec;
    auto t = std::filesystem::last_write_time(std::filesystem::u8path(path), ec);
    if (!ec) m.time = (int64_t)std::time(nullptr) - std::chrono::duration_cast<std::chrono::seconds>(std::filesystem::file_time_type::clock::now() - t).count();
    return m;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Opening and closing the pages

void App::initLibrary(const std::string& given) {
    std::string root = given;
    if (root.empty()) {
        std::string docs = documentsFolder();
        root = docs.empty() ? files::path("Models") : docs + "/ParametricCAD";
    }
    std::filesystem::path p = std::filesystem::u8path(root);
    p.make_preferred();
    m_lib = lib::Library(p.u8string());
    scanLibrary(true);
    if (m_startPage.empty()) return;
    // screenshots
    if (m_startPage == "home") goHome();
    else if (m_startPage == "models") goHome(Page::Models);
    else if (m_startPage == "examples") goHome(Page::Examples);
    else if (m_startPage == "deleted") goHome(Page::Trash);
    else if (m_startPage == "data") { m_dataOpen = true; m_dataProject = openProject(); }
    else if (m_startPage == "save") later([this] { openSaveBox(true); m_saveList = true; });
    else goHome(Page::Project, m_startPage, !m_startDoc.empty());
    if (const lib::Project* pr = m_lib.project(m_project); pr && !m_startDoc.empty())
        for (const lib::Doc& d : pr->docs)
            if (d.name == m_startDoc) { std::string path = d.path; later([this, path] { openDoc(path); }); }
}

void App::scanLibrary(bool now) {
    if (!now && GetTime() - m_libScanned < 3) return;
    m_lib.scan();
    m_libScanned = GetTime();
    if (m_page == Page::Project && !m_project.empty() && !m_lib.project(m_project)) { m_page = Page::Home; m_project.clear(); }
    if (!m_dataProject.empty() && !m_lib.project(m_dataProject)) m_dataProject.clear();
    reloadNote();
}

void App::runLater() {
    m_previewLoads = 0;
    m_clips.clear();
    if (m_menuPick >= 7000 && m_menuPick < 7000 + (int)m_menuActions.size()) {
        std::function<void()> f = m_menuActions[m_menuPick - 7000];
        m_menuPick = -1;
        f();
    }
    if (m_home || m_dataOpen) scanLibrary();
    std::vector<std::function<void()>> todo;
    todo.swap(m_later);  // (one of them may add more, for the next frame)
    for (auto& f : todo) f();
    if (m_noteChanged >= 0 && GetTime() - m_noteChanged > 1.0) flushNote();
}

std::string App::openProject() const { return m_lib.contains(m_path) && m_lib.model(m_path) ? m_lib.model(m_path)->project : ""; }

void App::goHome(Page page, const std::string& project, bool docs) {
    flushNote();
    bool same = m_home && m_page == page && m_project == project && m_projectDocs == docs;
    m_home = true;
    m_page = page;
    m_project = page == Page::Project ? project : "";
    m_projectDocs = docs && page == Page::Project;
    m_historyOpen = false;
    m_keysPanel = false;
    m_cmdOpen = false;
    m_menuOpen = -1;
    m_focusField = -1;
    m_noteFocus = false;
    m_dragModel.clear();
    if (!same) {
        m_libScroll = m_detailScroll = 0;
        m_libQuery.clear();
        m_libSel.clear();
    }
    scanLibrary(true);
    if (m_page == Page::Project && !m_projectDocs && m_libSel.empty())
        if (const lib::Project* p = m_lib.project(m_project)) {
            for (const lib::Model& m : p->models) if (m.path == m_path) m_libSel = m.path;
            if (m_libSel.empty() && !p->models.empty()) m_libSel = sortedModels(p->models)[0].path;
        }
    if (m_projectDocs) {
        const lib::Project* p = m_lib.project(m_project);
        bool there = false;
        if (p) {
            for (const lib::Doc& d : p->docs) there |= d.path == m_docSel;
            for (const lib::Model& m : p->models) there |= m.drawing && "drawing:" + m.path == m_docSel;
            if (!there) openDoc(p->docs.empty() ? "" : p->docs[0].path);
        }
    }
}

void App::leaveHome() {
    flushNote();
    m_home = false;
    m_focusField = -1;
    m_noteFocus = false;
    m_menuOpen = -1;
    m_dragModel.clear();
}

void App::toggleDataPanel() {
    std::string from = m_home ? m_project : "";
    if (m_home) { leaveHome(); m_dataOpen = true; }
    else m_dataOpen = !m_dataOpen;
    if (m_drawingWs || m_renderWs) message(m_dataOpen ? "The data panel shows in the DESIGN workspace" : "Data panel closed");
    if (m_dataOpen) {
        if (!from.empty()) m_dataProject = from;
        else if (m_lib.contains(m_path)) m_dataProject = openProject();
        else if (m_dataProject.empty() && m_lib.loose().empty() && !m_lib.projects().empty()) m_dataProject = m_lib.projects()[0].name;
        scanLibrary(true);
    }
    saveSettings();
}

void App::focusSearch() {
    focusField(m_home ? kSearchHome : kSearchData, m_home ? m_libQuery : m_dataQuery);
    m_noteFocus = false;
}

void App::focusField(int id, const std::string& value) {
    m_focusField = id;
    m_fieldBuf = value;
    m_fieldFresh = !value.empty();
    m_fieldUndoTaken = false;
    m_focusFrame = m_frame;
}

void App::requestOpen(const std::string& path) {
    if (!lib::exists(path)) {
        message("That file is gone: " + lib::fileName(path));
        m_recent.erase(std::remove(m_recent.begin(), m_recent.end(), path), m_recent.end());
        return;
    }
    flushNote();
    openPath(path);
    if (const lib::Model* m = m_lib.model(path)) m_dataProject = m->project;
}

void App::openModel(const std::string& path) {
    if (isDemo(path)) openExample(std::atoi(path.c_str() + 5));
    else requestOpen(path);
}

void App::newModelIn(const std::string& project) {
    flushNote();
    newDocument();
    m_dataProject = project;  // the save box starts with it
}

void App::openDrawingOf(const std::string& path) {
    flushNote();
    openPath(path);
    if (!lib::samePath(path, m_path)) return;  // (it says why)
    leaveHome();
    if (!m_doc.hasDrawing()) {
        m_doc.drawing.made = true;
        m_dirty = true;
        updateTitle();
    }
    enterRender(false);
    enterDrawing(true);
}

// ---------------------------------------------------------------------------------------------
// Changes to the library

bool App::changeLibrary(const std::function<bool(lib::Moved&, std::string&)>& op) {
    flushNote();
    lib::Moved mv;
    std::string error;
    bool ok = op(mv, error);
    if (!ok) message(error.empty() ? "That did not work" : error);
    if (!mv.from.empty()) {
        auto follow = [&](std::string& p) { p = mv.map(p); };
        auto design = [&](std::string& path, Document& doc, std::vector<Document>& undo, std::vector<Document>& redo) {
            std::string old = path;
            follow(path);
            auto links = [&](Document& d) {
                for (Feature& f : d.features) {
                    if (f.type != FeatureType::Import || f.linkPath.empty()) continue;
                    std::string file = mv.map(componentFile(f, old));
                    f.linkPath = file;
                    f.linkRel = componentRelPath(file, path);
                }
            };
            links(doc);
            for (Document& d : undo) links(d);
            for (Document& d : redo) links(d);
        };
        design(m_path, m_doc, m_undo, m_redo);
        for (int i = 0; i < (int)m_tabs.size(); i++)  // and the designs in the other tabs
            if (DocTab& t = m_tabs[i]; i != m_tab) { design(t.path, t.doc, t.undo, t.redo); t.autosaveDue = t.dirty; }
        follow(m_notePath);
        follow(m_libSel);
        if (m_docSel.compare(0, 8, "drawing:") == 0) m_docSel = "drawing:" + mv.map(m_docSel.substr(8));
        else follow(m_docSel);
        bool recent = false;
        for (std::string& r : m_recent) { std::string n = mv.map(r); recent |= n != r; r = n; }
        if (recent) {
            std::string first = m_recent[0];
            rememberRecent(first);
        }
    }
    if (!m_path.empty() && !lib::exists(m_path)) {  // the open design was deleted: it is still here, as a new one
        m_path.clear();
        m_dirty = !m_doc.features.empty();
    }
    for (int i = 0; i < (int)m_tabs.size(); i++)
        if (DocTab& t = m_tabs[i]; i != m_tab && !t.path.empty() && !lib::exists(t.path)) {
            t.path.clear();
            t.dirty = t.autosaveDue = !t.doc.features.empty();
        }
    updateTitle();
    scanLibrary(true);
    return ok;
}

void App::renameModel(const lib::Model& m) {
    askName("Rename model", m.name, [this, path = m.path](const std::string& to) {
        std::string why;
        bool ok = changeLibrary([&](lib::Moved& mv, std::string& e) { bool done = m_lib.renameModel(path, to, mv, e); why = e; return done; });
        return ok ? std::string() : why;
    });
}

void App::deleteModel(const lib::Model& m) {
    std::string path = m.path, name = m.name;
    changeLibrary([&](lib::Moved&, std::string& e) { return m_lib.remove(path, "model", e); }) && (message("Deleted " + name + ". It is in Deleted if you want it back."), true);
    if (m_libSel == path) m_libSel.clear();
}

void App::newProject(std::function<void(const std::string&)> then) {
    askName("New project", "", [this, then](const std::string& name) {
        std::string why;
        if (!changeLibrary([&](lib::Moved&, std::string& e) { bool done = m_lib.createProject(name, e); why = e; return done; })) return why;
        if (then) then(name);
        else goHome(Page::Project, name);
        return std::string();
    });
}

void App::insertFromLibrary(const std::string& path) {
    leaveHome();
    if (m_drawingWs) enterDrawing(false);
    if (m_renderWs) enterRender(false);
    insertComponent(path);
}

void App::addFiles(const std::string& project, const std::vector<std::string>& files) {
    std::string last;
    int n = 0;
    changeLibrary([&](lib::Moved&, std::string& e) {
        for (const std::string& f : files) {
            std::string at = m_lib.addFile(project, f, e);
            if (at.empty()) return false;
            last = at;
            n++;
        }
        return true;
    });
    if (last.empty()) return;
    // a picture dropped on a note goes into the note
    const lib::Project* p = m_lib.project(project);
    bool inNote = m_home && m_projectDocs && !m_notePath.empty() && m_docSel == m_notePath && m_noteFocus;
    if (p && inNote) {
        for (const lib::Doc& d : p->docs)
            if (d.path == last && d.kind == lib::DocKind::Picture) { m_note.embed(note::Kind::Picture, d.name); noteEdited(); return; }
    }
    openDoc(last);
    messageDone(n == 1 ? lib::fileName(last) : std::to_string(n) + " files");
}

void App::takeDroppedFiles() {
    if (!IsFileDropped()) return;
    FilePathList list = LoadDroppedFiles();
    std::vector<std::string> files(list.paths, list.paths + list.count);
    UnloadDroppedFiles(list);
    if (files.empty() || m_modal != Modal::None) return;
    auto design = [](const std::string& f) { return f.size() > 5 && lib::sameName(f.substr(f.size() - 5), ".pcad"); };
    if (m_home && m_page == Page::Project) {
        std::string project = m_project;
        std::vector<std::string> docs;
        for (const std::string& f : files) {
            if (!design(f)) { docs.push_back(f); continue; }
            std::string at;
            if (changeLibrary([&](lib::Moved&, std::string& e) { at = m_lib.copyModel(f, project, e); return !at.empty(); })) {
                m_libSel = at;
                messageDone(lib::stem(at) + " in " + project);
            }
        }
        if (!docs.empty()) {
            if (!m_projectDocs) goHome(Page::Project, project, true);
            addFiles(project, docs);
        }
        return;
    }
    bool any = false;
    for (const std::string& f : files)
        if (design(f)) { requestOpen(f); any = true; }
    if (any) return;
    const bool into = !m_home && !m_drawingWs && !m_renderWs;
    if (step::isStepName(files[0])) {  // onto the open design: into it. Onto the home screen: a new design each
        for (const std::string& f : files) if (step::isStepName(f)) { if (into) importFile(f); else openStep(f); }
        return;
    }
    if (isMeshName(files[0]) && !(m_drawingWs && !m_home)) {
        for (const std::string& f : files) if (isMeshName(f)) { if (into && !m_home) importFile(f); else openMesh(f); }
        return;
    }
    if (m_drawingWs && !m_home) {  // onto a drawing: a picture
        for (const char* end : {".png", ".jpg", ".jpeg", ".bmp"})
            if (files[0].size() > std::strlen(end) && lib::sameName(files[0].substr(files[0].size() - std::strlen(end)), end)) { dwgAddPicture(files[0]); return; }
        message("Only pictures (PNG, JPG or BMP) can be dropped on a drawing");
        return;
    }
    if (m_renderWs && !m_home) {  // onto the RENDER workspace: a decal, or surroundings
        auto ends = [&](const char* end) { return files[0].size() > std::strlen(end) && lib::sameName(files[0].substr(files[0].size() - std::strlen(end)), end); };
        if (ends(".hdr")) { loadSurroundings(files[0]); return; }
        for (const char* end : {".png", ".jpg", ".jpeg", ".bmp"}) if (ends(end)) { addDecal(files[0]); return; }
        message("Here a picture (PNG, JPG or BMP) becomes a decal, and an HDR picture becomes the surroundings");
        return;
    }
    if (into && canImport(files[0])) importFile(files[0]);  // a mesh or a drawing dropped on the open design goes into it
    else message("Drop pictures and files on the DOCUMENTATION tab of a project");
}

// ---------------------------------------------------------------------------------------------
// Menus

void App::clearActions() {
    m_menuItems.clear();
    m_menuActions.clear();
}

void App::addAction(ui::Icon ic, const std::string& label, std::function<void()> f, bool enabled, const std::string& shortcut, bool active, const char* why) {
    m_menuItems.push_back({7000 + (int)m_menuActions.size(), ic, label, shortcut, enabled, active, enabled ? "" : why});
    m_menuActions.push_back(std::move(f));
}

void App::openActions(float x, float y) {
    if (m_menuItems.empty()) return;
    m_menuOpen = 96;
    m_menuRect.x = x;
    m_menuY = y;
    m_mouseUsed = true;  // the click that opened it doesn't close it again
}

void App::moveMenu(const lib::Model& m, float x, float y) {
    clearActions();
    std::string path = m.path, name = m.name;
    auto move = [this, path, name](const std::string& project) {
        if (changeLibrary([&](lib::Moved& mv, std::string& e) { return m_lib.moveModel(path, project, mv, e); }))
            message("Moved " + name + (project.empty() ? " out of its project" : " to " + project));
    };
    addAction(Icon::Body, "No project", [move] { move(""); }, !m.project.empty(), "", m.project.empty(), "It is not in a project now.");
    size_t room = (size_t)std::max(4.0f, (ui::screenH() - kAppBarH - 80) / 30);
    for (const lib::Project& p : m_lib.projects()) {
        if (m_menuItems.size() >= room) break;  // (more than fits: the list on the home screen scrolls)
        addAction(Icon::ProjectFolder, p.name, [move, to = p.name] { move(to); }, p.name != m.project, "", p.name == m.project, "It is in this project already.");
    }
    addAction(Icon::NewProject, "New project...", [this, move] { newProject(move); });
    openActions(x, y);
}

void App::modelMenu(const lib::Model& m) {
    clearActions();
    float x = GetMousePosition().x, y = GetMousePosition().y;
    bool in = m_lib.model(m.path) != nullptr, demo = isDemo(m.path);
    addAction(Icon::Open, "Open", [this, p = m.path] { openModel(p); }, true, "Enter");
    if (!demo) {
        bool self = lib::samePath(m.path, m_path);
        addAction(Icon::Insert, "Insert into " + fit(designName(), 110, 13), [this, p = m.path] { insertFromLibrary(p); }, !self, "", false, "This is the design you have open: a design can't be put into itself.");
        addAction(Icon::History, "Versions", [this, p = m.path] {
            auto show = [this] { leaveHome(); if (!m_historyOpen) toggleHistory(); };
            if (lib::samePath(p, m_path)) show();
            else { flushNote(); openPath(p); show(); }
        });
    }
    if (in) {
        addAction(Icon::Drawing, m.drawing ? "Drawing" : "Make a drawing", [this, p = m.path] { openDrawingOf(p); });
        addAction(Icon::Rename, "Rename...", [this, m] { renameModel(m); }, true, "F2");
        addAction(Icon::ProjectFolder, "Move to project...", [this, m, x, y] { moveMenu(m, x, y); });
        addAction(Icon::Copy, "Make a copy", [this, m] {
            std::string at;
            if (changeLibrary([&](lib::Moved&, std::string& e) { at = m_lib.copyModel(m.path, m.project, e); return !at.empty(); })) {
                m_libSel = at;
                message("Made " + lib::stem(at));
            }
        });
        addAction(Icon::Bin, "Delete", [this, m] { deleteModel(m); }, true, "Del");
    } else if (!demo) {
        addAction(Icon::Copy, "Copy into the library", [this, m] {
            std::string at;
            if (changeLibrary([&](lib::Moved&, std::string& e) { at = m_lib.copyModel(m.path, "", e); return !at.empty(); }))
                message("Copied " + lib::stem(at) + " into the library");
        });
    }
    openActions(x, y);
}

void App::projectMenu(const std::string& name) {
    clearActions();
    addAction(Icon::Open, "Open", [this, name] { goHome(Page::Project, name); });
    addAction(Icon::NewModel, "New model", [this, name] { newModelIn(name); });
    addAction(Icon::Rename, "Rename...", [this, name] {
        askName("Rename project", name, [this, name](const std::string& to) {
            std::string why;
            bool ok = changeLibrary([&](lib::Moved& mv, std::string& e) {
                bool done = m_lib.renameProject(name, to, mv, e);
                why = e;
                if (done) {
                    if (lib::sameName(m_project, name)) m_project = to;
                    if (lib::sameName(m_dataProject, name)) m_dataProject = to;
                }
                return done;
            });
            return ok ? std::string() : why;
        });
    });
    addAction(Icon::OpenOutside, "Show in Explorer", [this, name] { if (const lib::Project* p = m_lib.project(name)) openInSystem(p->path); });
    addAction(Icon::Bin, "Delete", [this, name] {
        const lib::Project* p = m_lib.project(name);
        if (!p) return;
        auto remove = [this, path = p->path, name] {
            if (changeLibrary([&](lib::Moved&, std::string& e) { return m_lib.remove(path, "project", e); }))
                message("Deleted " + name + ". It is in Deleted if you want it back.");
        };
        if (p->models.empty() && p->docs.empty()) remove();
        else askConfirm("Delete project", "Delete " + name + " with " + counted(p->models.size(), "model", "models") + " and " +
                        counted(p->docs.size(), "document", "documents") + "?\nYou can get it back from Deleted.", "Delete", remove);
    });
    openActions(GetMousePosition().x, GetMousePosition().y);
}

// ---------------------------------------------------------------------------------------------
// Clicks, clipping and small widgets

bool App::hot(Rectangle r) const {
    Vector2 m = GetMousePosition();
    if (!CheckCollisionPointRec(m, r)) return false;
    for (const Rectangle& c : m_clips) if (!CheckCollisionPointRec(m, c)) return false;
    if (m_menuOpen >= 0 && CheckCollisionPointRec(m, m_menuRect)) return false;
    if (m_settingsOpen && CheckCollisionPointRec(m, m_settingsRect)) return false;
    return !m_dragLive;
}

bool App::clicked(Rectangle r) {
    if (m_mouseUsed || m_menuOpen >= 0 || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || !hot(r)) return false;
    m_mouseUsed = true;
    return true;
}

void App::pushClip(Rectangle r) {
    if (!m_clips.empty()) r = GetCollisionRec(r, m_clips.back());
    m_clips.push_back(r);
    applyClip(r);
}

void App::popClip() {
    m_clips.pop_back();
    EndScissorMode();
    if (!m_clips.empty()) applyClip(m_clips.back());
}

bool App::homeButton(int id, Rectangle r, Icon ic, const char* tip, bool active, bool enabled) {
    bool over = hot(r), h = enabled && over;
    if (active) { DrawRectangleRec(r, col::accentSoft); DrawRectangleLinesEx(r, 1, col::accent); }
    else if (h) DrawRectangleRec(r, col::hover);
    if (over) hoverOutline(r, enabled);
    float s = std::min(r.width, r.height) >= 34 ? 22 : 18;
    icon(ic, {r.x + (r.width - s) / 2, r.y + (r.height - s) / 2, s, s}, !enabled ? quiet() : active ? col::onAccent : col::text);
    if (h) setTip(id, r, tip, nullptr);
    return enabled && clicked(r);
}

void App::searchField(int id, Rectangle r, std::string& value, const char* hint) {
    if (m_focusField == id && IsKeyPressed(KEY_ESCAPE)) { value.clear(); m_focusField = -1; }
    if (textField(id, r, value, 24)) m_libScroll = m_dataScroll = 0;
    icon(Icon::Search, {r.x + 7, r.y + (r.height - 16) / 2, 16, 16}, col::subtle);
    if (value.empty() && m_focusField != id) text(fit(hint, r.width - 38, 14), r.x + 31, r.y + (r.height - 14) / 2 - 1, 14, quiet());
}

float App::scrollArea(Rectangle r, float& scroll, float contentH) {
    static float* s_dragging = nullptr;
    static float  s_grab = 0;
    float most = std::max(0.0f, contentH - r.height);
    if (hot(r)) scroll -= GetMouseWheelMove() * 60;
    if (most > 0) {
        float barH = std::max(30.0f, r.height * r.height / contentH);
        auto barY = [&] { return r.y + (r.height - barH) * std::clamp(scroll / most, 0.0f, 1.0f); };
        Rectangle zone = {r.x + r.width - 10, r.y, 10, r.height};
        float my = GetMousePosition().y;
        if (clicked(zone)) {
            s_dragging = &scroll;
            s_grab = my >= barY() && my <= barY() + barH ? my - barY() : barH / 2;
        }
        if (s_dragging == &scroll) {
            if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) s_dragging = nullptr;
            else scroll = (my - s_grab - r.y) / std::max(1.0f, r.height - barH) * most;
        }
        scroll = std::clamp(scroll, 0.0f, most);
        DrawRectangleRec({r.x + r.width - 6, barY(), 4, barH}, s_dragging == &scroll ? col::subtle : col::border);
    }
    scroll = std::clamp(scroll, 0.0f, most);
    return scroll;
}

// ---------------------------------------------------------------------------------------------
// Previews

// A picture of a design from the home view, fitted, on nothing (so it suits every theme).
Image App::renderModel(const Document& doc, const BuildResult& b, int w, int h) {
    const int aa = 3;
    int W = w * aa, H = h * aa;
    std::vector<unsigned char> out((size_t)w * h * 4, 0);
    Image img = {MemAlloc(w * h * 4), w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    if (!b.tris.empty()) {
        // how far back the camera must be for every corner to be inside the picture
        float yaw = 35 * DEG2RAD, pitch = 30 * DEG2RAD;
        Vector3 back = {std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
        Vector3 right = Vector3Normalize(Vector3CrossProduct({0, 1, 0}, back)), up = Vector3CrossProduct(back, right);
        Vector3 mid = Vector3Scale(Vector3Add(b.boundsMin, b.boundsMax), 0.5f);
        const float fov = 30, ty = std::tan(fov / 2 * DEG2RAD) * 0.86f, tx = ty * w / h;
        float dist = 1;
        for (int pass = 0; pass < 4; pass++) {
            dist = 0.1f;
            for (const Triangle3& t : b.tris)
                for (Vector3 v : {t.a, t.b, t.c}) {
                    Vector3 d = Vector3Subtract(v, mid);
                    dist = std::max(dist, Vector3DotProduct(d, back) + std::max(std::fabs(Vector3DotProduct(d, right)) / tx, std::fabs(Vector3DotProduct(d, up)) / ty));
                }
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
            for (const Triangle3& t : b.tris)
                for (Vector3 v : {t.a, t.b, t.c}) {
                    Vector3 d = Vector3Subtract(v, mid);
                    float z = std::max(0.01f, dist - Vector3DotProduct(d, back)), x = Vector3DotProduct(d, right) / z, y = Vector3DotProduct(d, up) / z;
                    x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
            mid = Vector3Add(mid, Vector3Add(Vector3Scale(right, (x0 + x1) / 2 * dist), Vector3Scale(up, (y0 + y1) / 2 * dist)));
        }
        Camera3D cam{Vector3Add(mid, Vector3Scale(back, dist)), mid, {0, 1, 0}, fov, CAMERA_PERSPECTIVE};
        RenderTexture2D rt = LoadRenderTexture(W, H);
        if (rt.id) {
            std::vector<PartMesh> parts(b.bodyIds.size());
            for (size_t i = 0; i < parts.size(); i++)
                uploadPart(parts[i], {b.tris.begin() + b.bodyTris[i].first, b.tris.begin() + b.bodyTris[i].second}, m_shader);
            int off = 0;
            SetShaderValue(m_shader, m_clipOnLoc, &off, SHADER_UNIFORM_INT);
            SetShaderValue(m_shader, m_viewPosLoc, &cam.position, SHADER_UNIFORM_VEC3);
            BeginTextureMode(rt);
            ClearBackground(BLANK);
            BeginMode3D(cam);
            for (size_t i = 0; i < parts.size(); i++) {
                Color c = doc.bodyColor(b.bodyIds[i]);
                if (parts[i].loaded) DrawModel(parts[i].model, {0, 0, 0}, 1, c.a ? c : col::part);
            }
            auto nudge = [&](Vector3 p) { return Vector3Add(p, Vector3Scale(Vector3Subtract(cam.position, p), 0.002f)); };
            for (const auto& [p, q] : b.edges) DrawLine3D(nudge(p), nudge(q), col::edge);
            EndMode3D();
            EndTextureMode();
            Image big = LoadImageFromTexture(rt.texture);  // (upside down)
            const unsigned char* src = (const unsigned char*)big.data;
            for (int y = 0; src && y < h; y++)
                for (int x = 0; x < w; x++) {
                    int sum[4] = {0, 0, 0, 0};
                    for (int j = 0; j < aa; j++)
                        for (int i = 0; i < aa; i++) {
                            const unsigned char* s = src + 4 * ((size_t)(H - 1 - (y * aa + j)) * W + x * aa + i);
                            for (int k = 0; k < 3; k++) sum[k] += s[k] * s[3];
                            sum[3] += s[3];
                        }
                    unsigned char* d = out.data() + 4 * ((size_t)y * w + x);
                    for (int k = 0; k < 3; k++) d[k] = sum[3] ? (unsigned char)(sum[k] / sum[3]) : 0;
                    d[3] = (unsigned char)(sum[3] / (aa * aa));
                }
            UnloadImage(big);
            UnloadRenderTexture(rt);
            for (PartMesh& p : parts) dropPart(p);
        }
    }
    std::copy(out.begin(), out.end(), (unsigned char*)img.data);
    return img;
}

void App::forgetPreview(const std::string& path) {
    auto it = m_previews.find(path);
    if (it == m_previews.end()) return;
    if (it->second.model.id) UnloadTexture(it->second.model);
    if (it->second.drawing.id) UnloadTexture(it->second.drawing);
    m_previews.erase(it);
}

const App::Preview& App::preview(const std::string& path, int64_t time) {
    Preview& p = m_previews[path];
    if (p.ready && p.time == time) return p;
    if (p.asked && p.time == time) return p;  // it is in the queue
    if (m_previewLoads >= 4) return p;        // the rest at the next frames
    m_previewLoads++;
    p.time = time;
    p.ready = false;
    p.asked = true;
    if (!isDemo(path) && lib::previewFresh(path) && lib::readInfo(path, p.info)) {
        std::string png;
        Image img{};
        if (lib::readFile(lib::previewFile(path, "thumb.png"), png)) img = LoadImageFromMemory(".png", (const unsigned char*)png.data(), (int)png.size());
        if (img.data) {
            if (p.model.id) UnloadTexture(p.model);
            if (p.drawing.id) UnloadTexture(p.drawing);
            p.drawing = Texture2D{};
            p.model = smallTexture(img);
            UnloadImage(img);
            if (lib::readFile(lib::previewFile(path, "drawing.png"), png)) {
                img = LoadImageFromMemory(".png", (const unsigned char*)png.data(), (int)png.size());
                if (img.data) { p.drawing = smallTexture(img); UnloadImage(img); }
            }
            p.ready = true;
            return p;
        }
    }
    if (std::find(m_previewJobs.begin(), m_previewJobs.end(), path) == m_previewJobs.end()) m_previewJobs.push_back(path);
    return p;
}

// One picture per frame, so the window keeps answering while a full library gets its pictures.
void App::runPreviewJob() {
    if (m_previewJobs.empty() || m_frame < 1) return;
    std::string path = m_previewJobs.front();
    m_previewJobs.erase(m_previewJobs.begin());
    Document other;
    BuildResult built;
    const Document* doc = &m_doc;
    const BuildResult* b = &m_build;
    bool open = path == m_path && !m_dirty && m_rollback < 0 && m_mode == Mode::Model;
    if (!open) {
        std::string data, err, notes;
        if (isDemo(path)) other = makeDemo(std::atoi(path.c_str() + 5));
        else if (!lib::readFile(path, data) || !loadDocument(data, other, err)) { m_previews[path].ready = true; return; }
        if (!isDemo(path)) refreshComponents(other, path, false, notes);
        applyParameters(other);
        updateAttachedPlanes(other);
        int keep = g_previewShell;
        g_previewShell = -1;
        built = buildModel(other);
        g_previewShell = keep;
        doc = &other;
        b = &built;
    }
    Preview& p = m_previews[path];
    p.info = lib::Info{};
    if (!b->empty) {
        Vector3 s = Vector3Subtract(b->boundsMax, b->boundsMin);
        p.info.x = s.x; p.info.y = s.z; p.info.z = s.y;
    }
    p.info.bodies = (int)b->bodyIds.size();
    for (const Feature& f : doc->features) p.info.joints += f.type == FeatureType::Joint && !f.suppressed;
    std::error_code ec;
    bool keep = !isDemo(path) && (m_lib.contains(path) || std::filesystem::is_directory(std::filesystem::u8path(vc::Repo::folderFor(path)), ec));
    auto store = [&](const char* file, const Image& img) {
        int n = 0;
        unsigned char* png = ExportImageToMemory(img, ".png", &n);
        if (png) lib::writeFile(lib::previewFile(path, file), std::string((const char*)png, n));
        MemFree(png);
    };
    Image img = renderModel(*doc, *b, 540, 360);
    if (p.model.id) UnloadTexture(p.model);
    if (p.drawing.id) UnloadTexture(p.drawing);
    p.drawing = Texture2D{};
    p.model = smallTexture(img);
    if (keep) store("thumb.png", img);
    UnloadImage(img);
    if (!isDemo(path) && doc->hasDrawing()) {
        img = renderDrawing(*doc, *b, lib::stem(path), 1200);
        if (img.data) {
            p.drawing = smallTexture(img);
            if (keep) store("drawing.png", img);
            UnloadImage(img);
        }
    } else if (keep) {
        std::filesystem::remove(std::filesystem::u8path(lib::previewFile(path, "drawing.png")), ec);
    }
    if (keep) lib::writeInfo(path, p.info);
    p.ready = true;
    p.asked = true;
    if (!isDemo(path))
        if (const lib::Model* m = m_lib.model(path)) p.time = m->time;
}

void App::drawCover(Texture2D t, Rectangle r) {
    if (!t.id || r.width <= 0 || r.height <= 0) return;
    // The pictures have empty space round the model and nothing behind it: show a little closer than all of it,
    // but never so close that the model itself is cut off.
    float k = std::max(r.width / t.width, r.height / t.height);
    k = std::min(k, std::min(r.width / t.width, r.height / t.height) * 1.12f);
    float w = std::min((float)t.width, r.width / k), h = std::min((float)t.height, r.height / k);
    r = {r.x + (r.width - w * k) / 2, r.y + (r.height - h * k) / 2, w * k, h * k};
    DrawTexturePro(t, {(t.width - w) / 2, (t.height - h) / 2, w, h}, r, {0, 0}, 0, WHITE);
}

void App::drawPreview(const std::string& path, int64_t time, Rectangle r) {
    DrawRectangleRec(r, col::bgBottom);
    const Preview& p = preview(path, time);
    if (p.model.id) drawCover(p.model, r);
    else if (r.height > 60) textCentered(p.ready ? "Empty" : "...", r, 14, quiet());
}

const std::vector<vc::Commit>& App::versionsOf(const std::string& path) {
    Versions& v = m_versionCache[path];
    if (v.checked >= m_libScanned) return v.log;
    v.checked = m_libScanned;
    vc::Repo repo(vc::Repo::folderFor(path));
    std::string head = !isDemo(path) && repo.exists() ? repo.headId() : "";
    if (head != v.head) { v.head = head; v.log = head.empty() ? std::vector<vc::Commit>() : repo.log(); }
    return v.log;
}

// ---------------------------------------------------------------------------------------------
// Models in lists

std::vector<lib::Model> App::sortedModels(std::vector<lib::Model> v) const {
    if (m_libByName) std::stable_sort(v.begin(), v.end(), [](const lib::Model& a, const lib::Model& b) { return TextToLower(a.name.c_str()) < std::string(TextToLower(b.name.c_str())); });
    return v;
}

void App::modelInput(const lib::Model& m, Rectangle r) {
    if (!hot(r) || m_menuOpen >= 0) return;
    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        m_libSel = m.path;
        modelMenu(m);
        return;
    }
    if (!clicked(r)) return;
    if (m_lastClickPath == m.path && GetTime() - m_lastClickAt < 0.45) {
        m_lastClickPath.clear();
        m_dragModel.clear();
        later([this, p = m.path] { openModel(p); });
        return;
    }
    if (m_libSel != m.path) m_detailScroll = 0;
    m_libSel = m.path;
    m_lastClickPath = m.path;
    m_lastClickAt = GetTime();
    m_focusField = -1;
    if ((m_home || m_dataOpen) && m_lib.model(m.path)) { m_dragModel = m.path; m_dragStart = GetMousePosition(); }
}

bool App::modelCard(const lib::Model& m, Rectangle r, const std::string& sub) {
    bool sel = m_libSel == m.path, h = hot(r);
    DrawRectangleRec(r, col::panel);
    float textH = sub.empty() ? 36 : 54;
    Rectangle pic = {r.x + 1, r.y + 1, r.width - 2, r.height - textH - 1};
    drawPreview(m.path, m.time, pic);
    text(fit(m.name, r.width - 20, 16, Weight::Bold), r.x + 10, r.y + r.height - textH + 8, 16, col::text, Weight::Bold);
    if (!sub.empty()) text(fit(sub, r.width - 20, 14), r.x + 10, r.y + r.height - 24, 14, col::subtle);
    if (int n = versionCount(m.path)) {
        std::string v = "v" + std::to_string(n);
        float w = textWidth(v, 13, Weight::Bold) + 14;
        DrawRectangleRec({r.x + r.width - w - 1, r.y + 1, w, 21}, col::strip);
        text(v, r.x + r.width - w + 6, r.y + 5, 13, col::text, Weight::Bold);
    }
    DrawRectangleLinesEx(r, sel ? 2.0f : 1.0f, sel ? col::accent : h ? col::subtle : col::border);
    modelInput(m, r);
    return h;
}

// One line of a list. Wide: with project and date in columns. Narrow (data panel): two lines of text.
void App::modelRow(const lib::Model& m, Rectangle r, bool wide) {
    bool open = !wide && m.path == m_path, sel = m_libSel == m.path, h = hot(r);
    bool lit = open || (wide && sel);
    if (lit) DrawRectangleRec(r, col::accentSoft);
    else if (h) DrawRectangleRec(r, col::hover);
    if (sel && !lit) DrawRectangleLinesEx(r, 1, col::accent);
    Color c = lit ? col::onAccent : col::text, c2 = lit ? col::onAccent : col::subtle;
    float ph = r.height - 12, pw = ph * 1.5f;
    Rectangle pic = {r.x + (wide ? 8.0f : 12.0f), r.y + 6, pw, ph};
    drawPreview(m.path, m.time, pic);
    DrawRectangleLinesEx(pic, 1, col::border);
    int n = versionCount(m.path);
    std::string v = n ? "v" + std::to_string(n) : "";
    float x = pic.x + pw + 10, right = r.x + r.width - 14;
    text(v, right - textWidth(v, 13, Weight::Bold), r.y + (r.height - 13) / 2 - 1, 13, c, Weight::Bold);
    if (wide) {
        float cy = r.y + (r.height - 15) / 2 - 1, w = right - x;
        text(fit(m.name, w * 0.48f, 15, Weight::Bold), x, cy, 15, c, Weight::Bold);
        std::string where = m.project.empty() ? "No project" : m.project;
        text(fit(where, w * 0.26f, 14), x + w * 0.5f, cy, 14, c2);
        text(whenShort(m.time), x + w * 0.78f, cy, 14, c2);
        DrawRectangleRec({r.x, r.y + r.height - 1, r.width, 1}, col::border);
    } else {
        text(fit(m.name, right - x - 34, 16, Weight::Bold), x, r.y + r.height / 2 - 18, 16, c, Weight::Bold);
        text(whenShort(m.time), x, r.y + r.height / 2 + 2, 14, c2);
    }
    modelInput(m, r);
}

std::string App::noteText(const std::string& path, int64_t time) {
    auto& [t, s] = m_noteTexts[path];
    if (t != time) { s.clear(); lib::readFile(path, s); t = time; }
    return s;
}

std::vector<lib::Doc> App::docsAbout(const lib::Model& m) {
    std::vector<lib::Doc> out;
    const lib::Project* p = m_lib.project(m.project);
    if (m.project.empty() || !p) return out;
    for (const lib::Doc& d : p->docs) {
        if (d.kind != lib::DocKind::Note) continue;
        std::string s = noteText(d.path, d.time);
        if (lib::matches(s, "[[model:" + m.name + "]]") || lib::matches(s, "[[drawing:" + m.name + "]]")) out.push_back(d);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Home screen

void App::homeKeys(bool ctrl, bool shift) {
    if (m_menuOpen >= 0) return;  // Esc closes it (drawMenu)
    if (m_settingsOpen) { if (IsKeyPressed(KEY_ESCAPE)) m_settingsOpen = false; return; }
    if (ctrl) {
        if (IsKeyPressed(KEY_COMMA)) { m_settingsOpen = true; return; }
        if (IsKeyPressed(KEY_S)) { flushNote(); saveDocument(shift); return; }
        if (IsKeyPressed(KEY_O)) { openDocument(); return; }
        if (IsKeyPressed(KEY_N)) { newModelIn(m_project); return; }
        if (IsKeyPressed(KEY_P)) { toggleDataPanel(); return; }
        if (IsKeyPressed(KEY_K) || IsKeyPressed(KEY_F)) { focusSearch(); return; }
        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD)) { stepUiScale(1); return; }
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) { stepUiScale(-1); return; }
    }
    if (m_projectDocs && m_noteFocus && m_focusField < 0) { noteKeys(ctrl, shift); return; }
    if (m_focusField >= 0) return;
    if (IsKeyPressed(KEY_ESCAPE)) { m_libSel.clear(); return; }
    const lib::Model* sel = m_lib.model(m_libSel);
    if (IsKeyPressed(KEY_ENTER) && !m_libSel.empty()) { openModel(m_libSel); return; }
    if (sel && !m_projectDocs) {
        if (IsKeyPressed(KEY_F2)) renameModel(lib::Model(*sel));
        else if (IsKeyPressed(KEY_DELETE)) deleteModel(lib::Model(*sel));
    }
}

void App::drawNav(Rectangle r) {
    DrawRectangleRec(r, col::panel);
    DrawRectangleRec({r.x + r.width - 1, r.y, 1, r.height}, col::border);
    Vector2 mouse = GetMousePosition();
    auto row = [&](float y, Icon ic, const std::string& name, int count, bool on) {
        Rectangle q = {r.x, y, r.width - 1, 34};
        bool h = hot(q);
        if (on) DrawRectangleRec(q, col::accentSoft);
        else if (h) DrawRectangleRec(q, col::hover);
        icon(ic, {r.x + 14, y + 7, 20, 20}, on ? col::onAccent : col::text);
        std::string n = count >= 0 ? std::to_string(count) : "";
        float nw = textWidth(n, 15);
        text(fit(name, r.width - 70 - nw, 15, on ? Weight::Bold : Weight::Regular), r.x + 44, y + 9, 15, on ? col::onAccent : col::text, on ? Weight::Bold : Weight::Regular);
        text(n, r.x + r.width - 15 - nw, y + 9, 15, on ? col::onAccent : quiet());
        return clicked(q);
    };
    float y = r.y + 10;
    size_t all = m_lib.loose().size();
    for (const lib::Project& p : m_lib.projects()) all += p.models.size();
    if (row(y, Icon::Home, "Home", -1, m_page == Page::Home)) later([this] { goHome(); });
    if (row(y + 34, Icon::Body, "All models", (int)all, m_page == Page::Models)) later([this] { goHome(Page::Models); });
    if (row(y + 68, Icon::Star, "Examples", -1, m_page == Page::Examples)) later([this] { goHome(Page::Examples); });
    y += 118;
    heading("PROJECTS", r.x + 14, y);
    y += 22;
    float bottom = r.y + r.height - 92;
    Rectangle list = {r.x, y, r.width - 1, bottom - y - 4};
    pushClip(list);
    float py = y - scrollArea(list, m_navScroll, m_navContentH);
    if (m_lib.projects().empty()) text("(none yet)", r.x + 44, py + 8, 14, quiet());
    for (const lib::Project& p : m_lib.projects()) {
        Rectangle q = {r.x, py, r.width - 1, 34};
        if (hot(q) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) projectMenu(p.name);
        if (row(py, Icon::ProjectFolder, p.name, (int)p.models.size(), m_page == Page::Project && m_project == p.name))
            later([this, n = p.name] { goHome(Page::Project, n); });
        if (m_dragLive && CheckCollisionPointRec(mouse, q) && CheckCollisionPointRec(mouse, list)) {
            DrawRectangleLinesEx(q, 2, col::accent);
            if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
                later([this, path = m_dragModel, to = p.name] {
                    if (changeLibrary([&](lib::Moved& mv, std::string& e) { return m_lib.moveModel(path, to, mv, e); }))
                        message("Moved " + lib::stem(path) + " to " + to);
                });
        }
        py += 34;
    }
    m_navContentH = m_lib.projects().size() * 34.0f;
    popClip();
    DrawRectangleRec({r.x, bottom, r.width, 1}, col::border);
    if (row(bottom + 6, Icon::Bin, "Deleted", m_lib.trash().empty() ? -1 : (int)m_lib.trash().size(), m_page == Page::Trash)) later([this] { goHome(Page::Trash); });
    Rectangle pc = {r.x, bottom + 42, r.width - 1, 44};
    if (hot(pc)) DrawRectangleRec(pc, col::hover);
    icon(Icon::Computer, {r.x + 14, pc.y + 12, 20, 20}, col::text);
    text("On this PC", r.x + 44, pc.y + 5, 15, col::text);
    std::string where = lib::parentName(m_lib.root()) + "\\" + lib::fileName(m_lib.root());
    text(fit(where, r.width - 56, 13), r.x + 44, pc.y + 24, 13, quiet());
    if (hot(pc)) setTip(1520, pc, "Show the folder", m_lib.root().c_str());
    if (clicked(pc)) {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(m_lib.root()), ec);
        openInSystem(m_lib.root());
    }
}

void App::drawHome() {
    BeginDrawing();
    ui::beginUiSpace();
    ClearBackground(col::bgBottom);
    float W = ui::screenW(), H = ui::screenH();
    float x = kNavW, y = kAppBarH;
    if (!m_dragModel.empty()) {  // a card being dragged to a project
        if (!m_dragLive && IsMouseButtonDown(MOUSE_BUTTON_LEFT) && Vector2Distance(GetMousePosition(), m_dragStart) > 6) m_dragLive = true;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) { m_dragModel.clear(); m_dragLive = false; }
    }
    const lib::Project* p = m_page == Page::Project ? m_lib.project(m_project) : nullptr;
    drawToolbar();
    drawNav({0, y, kNavW, H - y - kBottomH});

    // ---- top bar: title or project tabs, search, buttons
    DrawRectangleRec({x, y, W - x, kTopH}, col::ribbon);
    DrawRectangleRec({x, y + kTopH - 1, W - x, 1}, col::border);
    float bx = W - 20, by = y + 9;
    auto btn = [&](int id, Icon ic, const char* tip, bool on = false) { bx -= 38; return homeButton(id, {bx, by, 36, 36}, ic, tip, on); };
    auto sep = [&] { bx -= 9; DrawRectangleRec({bx + 4, by + 5, 1, 26}, col::border); bx -= 7; };
    bool models = m_page != Page::Trash && !(p && m_projectDocs);
    if (models) {
        if (btn(1521, Icon::List, "List", m_libList) && !m_libList) { m_libList = true; saveSettings(); }
        if (btn(1522, Icon::Data, "Pictures", !m_libList) && m_libList) { m_libList = false; saveSettings(); }
        if (m_page != Page::Examples) {
            if (btn(1523, Icon::Sort, m_libByName ? "Sorted by name\nClick: newest first" : "Newest first\nClick: sort by name")) { m_libByName = !m_libByName; saveSettings(); }
            sep();
            if (btn(1524, Icon::Open, "Open a file  (Ctrl+O)")) later([this] { openDocument(); });
            if (!p && btn(1525, Icon::NewProject, "New project")) later([this] { newProject(); });
            if (btn(1526, Icon::NewModel, "New model  (Ctrl+N)")) later([this, n = m_project] { newModelIn(n); });
        }
    } else if (p) {
        if (btn(1527, Icon::Clip, "Add a picture or file")) later([this, n = m_project] {
            std::string f = openFileDialog("Pictures and files", "*");
            if (!f.empty()) addFiles(n, {f});
        });
        if (btn(1528, Icon::NewNote, "New note")) later([this, n = m_project] { newNote(n); });
    }
    float tx = x + 20;
    if (p) {
        icon(Icon::ProjectFolder, {tx, y + 15, 24, 24}, col::text);
        std::string name = fit(p->name, std::max(90.0f, W - x - 860), 20, Weight::Bold);
        text(name, tx + 32, y + 16, 20, col::text, Weight::Bold);
        Rectangle title = {tx, y + 8, 40 + textWidth(name, 20, Weight::Bold), 38};
        if (hot(title) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) projectMenu(p->name);
        tx += 32 + textWidth(name, 20, Weight::Bold) + 24;
        size_t docs = p->docs.size();
        for (const lib::Model& m : p->models) docs += m.drawing;
        auto tab = [&](Icon ic, const char* label, size_t n, bool on) {
            std::string c = std::to_string(n);
            float lw = textWidth(label, 15, Weight::Bold), w = 16 + 20 + 8 + lw + 8 + textWidth(c, 15, Weight::Bold) + 16;
            Rectangle r = {tx, y, w, kTopH};
            if (!on && hot(r)) DrawRectangleRec({r.x, r.y, r.width, r.height - 1}, col::hover);
            icon(ic, {tx + 16, y + 17, 20, 20}, col::text);
            text(label, tx + 44, y + 18, 15, on ? col::accent : col::subtle, Weight::Bold);
            text(c, tx + 52 + lw, y + 18, 15, quiet(), Weight::Bold);
            if (on) DrawRectangleRec({tx, y + kTopH - 3, w, 3}, col::accent);
            tx += w;
            return clicked(r) && !on;
        };
        if (tab(Icon::Body, "MODELS", p->models.size(), !m_projectDocs)) later([this, n = m_project] { goHome(Page::Project, n); });
        if (tab(Icon::Docs, "DOCUMENTATION", docs, m_projectDocs)) later([this, n = m_project] { goHome(Page::Project, n, true); });
    } else {
        const char* title = m_page == Page::Models ? "All models" : m_page == Page::Examples ? "Examples" : m_page == Page::Trash ? "Deleted" : "Home";
        text(title, tx, y + 16, 20, col::text, Weight::Bold);
        tx += textWidth(title, 20, Weight::Bold) + 20;
    }
    if (m_page != Page::Trash) {
        float w = std::clamp(bx - 10 - tx - 10, 90.0f, 270.0f);
        searchField(kSearchHome, {bx - 10 - w, y + 11, w, 32}, m_libQuery, p ? "Search in project" : m_page == Page::Examples ? "Search examples" : "Search models and notes");
    }

    // ---- the page
    Rectangle area = {x, y + kTopH, W - x, H - y - kTopH - kBottomH};
    if (p && m_projectDocs) drawDocsPage(area);
    else drawModelPages(area);

    // ---- status line
    DrawRectangleRec({0, H - kBottomH, W, kBottomH}, col::strip);
    DrawRectangleRec({0, H - kBottomH, W, 1}, col::ribbonLine);
    std::string hint = m_page == Page::Trash ? "Restore puts it back where it was"
                     : m_page == Page::Examples ? "Double-click opens an example as a new model"
                     : p && m_projectDocs ? "Notes save by themselves  |  Drop pictures and files on this page"
                     : p ? "Double-click opens  |  Drag a model onto a project on the left to move it"
                         : "Double-click opens a model  |  Right-click: rename, move to project, copy, versions, delete";
    text(hint, 12, H - kBottomH + 7, 13, col::subtle);
    std::string sum;
    if (p) {
        size_t docs = p->docs.size();
        for (const lib::Model& m : p->models) docs += m.drawing;
        sum = counted(p->models.size(), "model", "models") + ", " + counted(docs, "document", "documents");
    } else {
        size_t all = m_lib.loose().size();
        for (const lib::Project& q : m_lib.projects()) all += q.models.size();
        sum = counted(all, "model", "models") + ", " + counted(m_lib.projects().size(), "project", "projects");
    }
    text(sum, W - 12 - textWidth(sum, 13), H - kBottomH + 7, 13, col::subtle);

    if (m_dragLive) {
        Vector2 m = GetMousePosition();
        std::string s = lib::stem(m_dragModel);
        Rectangle r = {m.x + 12, m.y + 8, textWidth(s, 14, Weight::Bold) + 42, 28};
        DrawRectangleRec(r, col::panel);
        DrawRectangleLinesEx(r, 1, col::accent);
        icon(Icon::Body, {r.x + 6, r.y + 5, 18, 18}, col::text);
        text(s, r.x + 32, r.y + 6, 14, col::text, Weight::Bold);
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) { m_dragModel.clear(); m_dragLive = false; }
    }
    drawKeysPanel();
    drawSettingsPanel();
    drawMessage();
    drawMenu();
    drawTooltip();
    drawModal();
    desk::endFrame();
}

// Home, All models, Examples, Deleted, and the MODELS tab of a project
void App::drawModelPages(Rectangle r) {
    const lib::Project* p = m_page == Page::Project ? m_lib.project(m_project) : nullptr;
    const lib::Model* sel = p ? m_lib.model(m_libSel) : nullptr;
    if (sel && sel->project == p->name) {
        float dw = r.width < 960 ? 270 : 330;
        drawModelDetails({r.x + r.width - dw, r.y, dw, r.height}, *sel);
        r.width -= dw;
    }
    pushClip(r);
    float top = r.y + 14, y = top - scrollArea(r, m_libScroll, m_libContentH), start = y;
    float x = r.x + 20, w = r.width - 40;
    const float gap = 14;
    bool searching = !m_libQuery.empty();
    auto keep = [&](std::vector<lib::Model> v) {
        if (searching) v.erase(std::remove_if(v.begin(), v.end(), [&](const lib::Model& m) { return !lib::matches(m.name, m_libQuery) && (p || !lib::matches(m.project, m_libQuery)); }), v.end());
        return v;
    };
    auto visible = [&](float at, float h) { return at + h > r.y && at < r.y + r.height; };
    // subs: 0 = "project, time", 1 = time, 2 = nothing
    auto grid = [&](const std::vector<lib::Model>& v, float want, int subs) {
        if (m_libList) {
            for (const lib::Model& m : v) {
                if (visible(y, 48)) modelRow(m, {x, y, w, 48}, true);
                y += 48;
            }
            return;
        }
        int cols = std::max(2, (int)std::lround((w + gap) / (want + gap)));
        float cw = (w - gap * (cols - 1)) / cols, ch = (cw - 2) / 1.6f + (subs == 2 ? 37 : 55);
        for (size_t i = 0; i < v.size(); i++) {
            const lib::Model& m = v[i];
            Rectangle c = {x + (i % cols) * (cw + gap), y, cw, ch};
            std::string when = whenShort(m.time);
            if (visible(y, ch)) modelCard(m, c, subs == 2 ? "" : subs == 1 ? when : (m.project.empty() ? (m_lib.contains(m.path) ? "No project" : lib::parentName(m.path)) : m.project) + ", " + when);
            if (i % cols == (size_t)cols - 1 || i + 1 == v.size()) y += ch + gap;
        }
        y -= v.empty() ? 0 : gap;
    };
    auto nothing = [&](const std::string& a, const std::string& b) {
        text(a, x, y + 6, 17, col::text, Weight::Bold);
        text(b, x, y + 32, 15, col::subtle);
        y += 60;
    };

    if (m_page == Page::Trash) {
        if (m_lib.trash().empty()) nothing("Nothing deleted", "Models, projects and documents you delete end up here first.");
        for (const lib::Trashed& t : m_lib.trash()) {
            Rectangle q = {x, y, w, 50};
            if (hot(q)) DrawRectangleRec(q, col::hover);
            DrawRectangleRec({x, y + 49, w, 1}, col::border);
            icon(t.kind == "project" ? Icon::ProjectFolder : t.kind == "model" ? Icon::Body : Icon::Note, {x + 10, y + 13, 24, 24}, col::text);
            text(fit(t.name, w - 200, 16, Weight::Bold), x + 46, y + 7, 16, col::text, Weight::Bold);
            std::string from = t.kind == "project" ? "project" : t.project.empty() ? "no project" : "from " + t.project;
            text(from + ", deleted " + whenShort(t.time), x + 46, y + 27, 14, col::subtle);
            if (homeButton(1530, {x + w - 84, y + 7, 36, 36}, Icon::Restore, "Restore"))
                later([this, id = t.id, n = t.name] { if (changeLibrary([&](lib::Moved&, std::string& e) { return m_lib.restore(id, e); })) message("Restored " + n); });
            if (homeButton(1531, {x + w - 44, y + 7, 36, 36}, Icon::Bin, "Delete for good"))
                later([this, id = t.id, n = t.name] {
                    askConfirm("Delete for good", "Delete " + n + " for good, with all its versions?\nThis can't be undone.", "Delete for good",
                               [this, id] { changeLibrary([&](lib::Moved&, std::string& e) { return m_lib.removeForGood(id, e); }); });
                });
            y += 50;
        }
    } else if (m_page == Page::Examples) {
        std::vector<lib::Model> v;
        for (int k : listedDemos()) {
            lib::Model m;
            m.path = "demo:" + std::to_string(k);
            m.name = demoName(k);
            v.push_back(m);
        }
        v = keep(v);
        if (m_libList) {
            for (const lib::Model& m : v) {  // (no project or date to show)
                Rectangle q = {x, y, w, 48};
                if (visible(y, 48)) {
                    bool on = m_libSel == m.path;
                    if (on || hot(q)) DrawRectangleRec(q, on ? col::accentSoft : col::hover);
                    drawPreview(m.path, 0, {x + 8, y + 6, 54, 36});
                    text(m.name, x + 74, y + 15, 15, on ? col::onAccent : col::text, Weight::Bold);
                    DrawRectangleRec({x, y + 47, w, 1}, col::border);
                    modelInput(m, q);
                }
                y += 48;
            }
        } else grid(v, 235, 2);
        if (v.empty()) nothing("No example with that name", "");
    } else if (p) {
        std::vector<lib::Model> v = sortedModels(keep(p->models));
        grid(v, 290, 1);
        if (v.empty() && searching) nothing("No model with that name in " + p->name, "");
        else if (v.empty()) nothing("No models in " + p->name + " yet", "Make a new one with the button above, or drag one here from another page.");
    } else if (m_page == Page::Models || searching) {
        std::vector<lib::Model> v = sortedModels(keep(m_lib.models()));
        if (searching && m_page == Page::Home) { heading("MODELS", x, y); y += 24; }
        grid(v, 235, 0);
        if (v.empty()) nothing(searching ? "No model with that name" : "No models yet", searching ? "" : "Save one with Ctrl+S and it shows up here.");
        if (searching) {
            // notes with the words in them
            bool first = true;
            for (const lib::Project& q : m_lib.projects())
                for (const lib::Doc& d : q.docs) {
                    bool hit = lib::matches(d.name, m_libQuery) || (d.kind == lib::DocKind::Note && lib::matches(noteText(d.path, d.time), m_libQuery));
                    if (!hit) continue;
                    if (first) { y += 20; heading("DOCUMENTATION", x, y); y += 24; first = false; }
                    Rectangle row = {x, y, w, 40};
                    if (hot(row)) DrawRectangleRec(row, col::hover);
                    icon(d.kind == lib::DocKind::Note ? Icon::Note : d.kind == lib::DocKind::Picture ? Icon::Picture : Icon::Clip, {x + 10, y + 10, 20, 20}, col::text);
                    text(fit(d.name, w * 0.5f, 15, Weight::Bold), x + 42, y + 11, 15, col::text, Weight::Bold);
                    text(fit(q.name, w * 0.3f, 14), x + w * 0.6f, y + 12, 14, col::subtle);
                    if (clicked(row)) later([this, n = q.name, path = d.path] { goHome(Page::Project, n, true); openDoc(path); });
                    y += 40;
                }
        }
    } else {
        // Home: recent, projects, models without a project
        if (m_lib.models().empty() && m_lib.projects().empty() && m_recent.empty()) {
            nothing("Welcome", "Make a new model and press Ctrl+S: it is saved here. Or start from an example.");
            if (button({x, y, 150, 30}, "New model", true)) later([this] { newModelIn(""); });
            if (button({x + 160, y, 150, 30}, "Robot arm example")) later([this] { openExample(33); });
            y += 50;
        }
        std::vector<lib::Model> recent;
        int cols = m_libList ? 5 : std::max(2, (int)std::lround((w + gap) / (235 + gap)));
        for (const std::string& f : m_recent) {
            if ((int)recent.size() >= cols) break;
            if (const lib::Model* m = m_lib.model(f)) recent.push_back(*m);
            else if (!m_lib.contains(f)) {  // a file somewhere else; checked now and then, not every frame
                static std::map<std::string, std::pair<double, lib::Model>> s_files;
                auto& [at, m2] = s_files[f];
                if (m2.path.empty() || at != m_libScanned) { m2 = fileModel(f); at = m_libScanned; }
                if (m2.time) recent.push_back(m2);
            }
        }
        // Not when the same models stand in the list below anyway, all in one row
        int loose = 0;
        bool below = true;
        for (const lib::Model& m : m_lib.models()) loose += m.project.empty();
        for (const lib::Model& m : recent) { const lib::Model* k = m_lib.model(m.path); below = below && k && k->project.empty(); }
        if (!recent.empty() && !(below && loose <= cols)) {
            heading("RECENT", x, y);
            y += 24;
            grid(recent, 235, 0);
            y += 20;
        }
        heading("PROJECTS", x, y);
        y += 24;
        const std::vector<lib::Project>& ps = m_lib.projects();
        int pc = std::max(2, (int)std::lround((w + gap) / (298 + gap)));
        float cw = (w - gap * (pc - 1)) / pc, picH = std::round(cw * 0.46f), ch = picH + 64;
        if (m_libList) {
            for (const lib::Project& q : ps) {
                Rectangle row = {x, y, w, 40};
                if (hot(row)) DrawRectangleRec(row, col::hover);
                DrawRectangleRec({x, y + 39, w, 1}, col::border);
                icon(Icon::ProjectFolder, {x + 10, y + 10, 20, 20}, col::text);
                text(fit(q.name, w * 0.5f, 15, Weight::Bold), x + 42, y + 11, 15, col::text, Weight::Bold);
                text(counted(q.models.size(), "model", "models") + ", " + counted(q.docs.size(), "document", "documents"), x + w * 0.6f, y + 12, 14, col::subtle);
                if (hot(row) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) projectMenu(q.name);
                if (clicked(row)) later([this, n = q.name] { goHome(Page::Project, n); });
                y += 40;
            }
            y += 20;
        } else {
            for (size_t i = 0; i <= ps.size(); i++) {
                bool last = i == ps.size(), alone = last && i % pc == 0 && i > 0;  // (on a row of its own it is a low strip)
                Rectangle c = {x + (i % pc) * (cw + gap), y, cw, alone ? 58 : ch};
                bool h = hot(c);
                if (last) {  // the empty place at the end: a new project
                    if (h) DrawRectangleRec(c, col::hover);
                    dashedBox(c, h ? col::accent : quiet());
                    const float is = alone ? 30.0f : 44.0f, up = c.height > 90 ? 12.0f : 0.0f;
                    icon(Icon::NewProject, {c.x + (cw - is) / 2, c.y + (c.height - is) / 2 - up, is, is}, col::text);
                    if (up > 0) textCentered("New project", {c.x, c.y + (c.height + is) / 2 - 4, cw, 20}, 14, h ? col::text : quiet());
                    if (h) setTip(1532, c, "New project", nullptr);
                    if (clicked(c)) later([this] { newProject(); });
                } else if (visible(y, ch)) {
                    const lib::Project& q = ps[i];
                    DrawRectangleRec(c, col::panel);
                    DrawRectangleRec({c.x + 1, c.y + 1, cw - 2, picH}, q.models.size() > 1 ? col::border : col::bgBottom);
                    float big = q.models.size() > 1 ? std::round((cw - 2) * 2 / 3) : cw - 2, small = cw - 2 - big - 1;
                    if (q.models.empty()) icon(Icon::ProjectFolder, {c.x + cw / 2 - 20, c.y + picH / 2 - 20, 40, 40}, col::text);
                    else drawPreview(q.models[0].path, q.models[0].time, {c.x + 1, c.y + 1, big, picH});
                    if (q.models.size() == 2) drawPreview(q.models[1].path, q.models[1].time, {c.x + 2 + big, c.y + 1, small, picH});
                    if (q.models.size() > 2) {
                        float hh = std::floor((picH - 1) / 2);
                        drawPreview(q.models[1].path, q.models[1].time, {c.x + 2 + big, c.y + 1, small, hh});
                        drawPreview(q.models[2].path, q.models[2].time, {c.x + 2 + big, c.y + 2 + hh, small, picH - 1 - hh});
                    }
                    icon(Icon::ProjectFolder, {c.x + 10, c.y + picH + 10, 18, 18}, col::text);
                    text(fit(q.name, cw - 46, 16, Weight::Bold), c.x + 36, c.y + picH + 10, 16, col::text, Weight::Bold);
                    size_t docs = q.docs.size();
                    for (const lib::Model& m : q.models) docs += m.drawing;
                    std::string a = std::to_string(q.models.size());
                    icon(Icon::Body, {c.x + 11, c.y + picH + 38, 14, 14}, col::text);
                    text(a, c.x + 32, c.y + picH + 37, 14, col::subtle);
                    icon(Icon::Note, {c.x + 52 + textWidth(a, 14), c.y + picH + 38, 14, 14}, col::text);
                    text(std::to_string(docs), c.x + 73 + textWidth(a, 14), c.y + picH + 37, 14, col::subtle);
                    DrawRectangleLinesEx(c, 1, h ? col::accent : col::border);
                    if (h && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) projectMenu(q.name);
                    if (clicked(c)) later([this, n = q.name] { goHome(Page::Project, n); });
                }
                if (i % pc == (size_t)pc - 1 || last) y += c.height + gap;
            }
            y += 20 - gap;
        }
        if (!m_lib.loose().empty()) {
            heading("MODELS WITHOUT A PROJECT", x, y);
            y += 24;
            grid(sortedModels(m_lib.loose()), 235, 1);
        }
    }
    m_libContentH = y - start + 34;
    // a click on empty space lets go of the picked model
    if (!m_mouseUsed && hot(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && m_menuOpen < 0) { m_libSel.clear(); m_focusField = m_focusField == kSearchHome ? -1 : m_focusField; }
    popClip();
}

void App::drawModelDetails(Rectangle r, const lib::Model& m) {
    DrawRectangleRec(r, col::panel);
    DrawRectangleRec({r.x, r.y, 1, r.height}, col::border);
    pushClip(r);
    float y = r.y - scrollArea(r, m_detailScroll, m_detailContentH), start = y;
    float x = r.x + 14, w = r.width - 28, picH = std::round(r.width / 1.5f);
    drawPreview(m.path, m.time, {r.x + 1, y, r.width - 1, picH});
    y += picH + 12;
    text(fit(m.name, w, 19, Weight::Bold), x, y, 19, col::text, Weight::Bold);
    y += 27;
    const Preview& pv = preview(m.path, m.time);
    if (pv.ready && pv.info.bodies) {
        char size[96];
        std::snprintf(size, sizeof size, "%.4g x %.4g x %.4g mm", std::round(pv.info.x * 10) / 10, std::round(pv.info.y * 10) / 10, std::round(pv.info.z * 10) / 10);
        std::string s = std::string(size) + ", " + counted(pv.info.bodies, "body", "bodies") + (pv.info.joints ? ", " + counted(pv.info.joints, "joint", "joints") : "");
        text(fit(s, w, 15), x, y, 15, col::subtle);
        y += 22;
    }
    text("Last saved " + whenShort(m.time), x, y, 15, col::subtle);
    y += 28;
    float bx = r.x + 8;
    auto btn = [&](int id, Icon ic, const char* tip, bool on = false) { bx += 42; return homeButton(id, {bx - 42, y, 38, 38}, ic, tip, on); };
    if (btn(1540, Icon::Open, "Open  (Enter)", true)) later([this, p = m.path] { openModel(p); });
    if (btn(1541, Icon::ProjectFolder, "Move to another project")) moveMenu(m, bx - 42, y + 40);
    if (btn(1542, Icon::Rename, "Rename  (F2)")) later([this, m] { renameModel(m); });
    if (btn(1543, Icon::Drawing, m.drawing ? "Open its drawing" : "Make a drawing")) later([this, p = m.path] { openDrawingOf(p); });
    if (btn(1544, Icon::Bin, "Delete  (Del)")) later([this, m] { deleteModel(m); });
    y += 48;
    DrawRectangleRec({r.x, y, r.width, 1}, col::border);
    y += 14;
    heading("VERSIONS", x, y);
    y += 24;
    const std::vector<vc::Commit>& log = versionsOf(m.path);
    if (log.empty()) { text("No versions saved", x, y, 14, quiet()); y += 26; }
    static std::string s_allFor;  // the model whose whole list is unfolded
    size_t show = s_allFor == m.path ? log.size() : std::min<size_t>(log.size(), log.size() == 7 ? 7 : 6);
    for (size_t i = 0; i < show; i++) {
        Rectangle row = {r.x + 1, y, r.width - 1, 46};
        bool h = hot(row);
        if (i == 0) DrawRectangleRec(row, col::ribbon);
        if (h) DrawRectangleRec(row, col::hover);
        DrawRectangleRec({x, y + 18, 10, 10}, i == 0 ? col::accent : quiet());
        std::string n = "v" + std::to_string(log.size() - i);
        text(n, x + 22, y + 15, 15, col::text, Weight::Bold);
        std::string what = !log[i].message.empty() ? log[i].message : !log[i].changes.empty() ? log[i].changes : "Saved";
        text(fit(what, w - 68, 15), x + 68, y + 5, 15, col::text);
        text(whenShort(log[i].time), x + 68, y + 24, 13, quiet());
        if (h) setTip(1550 + (int)std::min<size_t>(i, 40), row, ("Version " + std::to_string(log.size() - i)).c_str(), "Double-click to open it");
        if (clicked(row)) {
            if (m_lastClickPath == log[i].id && GetTime() - m_lastClickAt < 0.45)
                later([this, p = m.path, id = log[i].id, newest = i == 0] {
                    flushNote();
                    openPath(p);
                    if (!newest && lib::samePath(p, m_path)) restoreVersion(id);
                });
            m_lastClickPath = log[i].id;
            m_lastClickAt = GetTime();
        }
        y += 46;
    }
    if (show < log.size()) {
        Rectangle more = {r.x + 1, y, r.width - 1, 30};
        if (hot(more)) DrawRectangleRec(more, col::hover);
        text("Show all " + std::to_string(log.size()), x + 68, y + 7, 14, col::accent);
        if (clicked(more)) s_allFor = m.path;
        y += 30;
    }
    std::vector<lib::Doc> docs = docsAbout(m);
    if (!docs.empty() || m.drawing) {
        y += 12;
        heading("MENTIONED IN", x, y);
        y += 22;
        auto row = [&](Icon ic, const std::string& name) {
            Rectangle q = {r.x + 1, y, r.width - 1, 30};
            if (hot(q)) DrawRectangleRec(q, col::hover);
            icon(ic, {x, y + 6, 18, 18}, col::text);
            text(fit(name, w - 28, 15), x + 28, y + 7, 15, col::text);
            y += 30;
            return clicked(q);
        };
        for (const lib::Doc& d : docs)
            if (row(Icon::Note, d.name)) later([this, n = m.project, p = d.path] { goHome(Page::Project, n, true); openDoc(p); });
        if (m.drawing && row(Icon::Drawing, m.name + ", drawing")) later([this, n = m.project, p = "drawing:" + m.path] { goHome(Page::Project, n, true); openDoc(p); });
    }
    m_detailContentH = y - start + 16;
    popClip();
}

// ---------------------------------------------------------------------------------------------
// Data panel: one project beside the 3D view

void App::drawDataPanel() {
    if (!m_dataOpen || kDataW <= 0) return;
    const float w = (float)kDataW, top = (float)kToolbarH, bottom = ui::screenH() - kStatusH;
    Rectangle r = {0, top, w, bottom - top};
    DrawRectangleRec(r, col::panel);
    DrawRectangleRec({w - 1, top, 1, r.height}, col::border);
    const lib::Project* p = m_lib.project(m_dataProject);
    // header: which project (a list to choose from), new model, new note
    DrawRectangleRec({0, top, w - 1, 44}, col::ribbon);
    DrawRectangleRec({0, top + 43, w - 1, 1}, col::border);
    Rectangle pick = {0, top, w - (p ? 82 : 44), 43};
    if (hot(pick)) DrawRectangleRec(pick, col::hover);
    icon(p ? Icon::ProjectFolder : Icon::Body, {12, top + 12, 20, 20}, col::text);
    std::string name = fit(p ? p->name : "No project", pick.width - 66, 17, Weight::Bold);
    text(name, 40, top + 12, 17, col::text, Weight::Bold);
    float ax = 48 + textWidth(name, 17, Weight::Bold);
    DrawTriangle({ax, top + 19}, {ax + 5, top + 26}, {ax + 10, top + 19}, col::subtle);
    if (clicked(pick)) {
        clearActions();
        addAction(Icon::Body, "No project", [this] { m_dataProject.clear(); m_dataScroll = 0; }, true, "", !p);
        size_t room = (size_t)std::max(4.0f, (ui::screenH() - top - 130) / 30);
        for (const lib::Project& q : m_lib.projects()) {
            if (m_menuItems.size() >= room) break;
            addAction(Icon::ProjectFolder, q.name, [this, n = q.name] { m_dataProject = n; m_dataScroll = 0; }, true, "", p == &q);
        }
        addAction(Icon::NewProject, "New project...", [this] { newProject([this](const std::string& n) { m_dataProject = n; }); });
        addAction(Icon::Home, "All projects", [this] { goHome(); });
        openActions(8, top + 44);
    }
    if (p && homeButton(1561, {w - 41, top + 4, 36, 36}, Icon::NewNote, "New note")) later([this, n = p->name] { newNote(n); });
    if (homeButton(1560, {w - (p ? 79 : 41), top + 4, 36, 36}, Icon::NewModel, "New model  (Ctrl+N)")) later([this, n = p ? p->name : std::string()] { newModelIn(n); });
    searchField(kSearchData, {12, top + 54, w - 25, 32}, m_dataQuery, p ? "Search in project" : "Search");

    float y = top + 96;
    auto keep = [&](const std::string& s) { return m_dataQuery.empty() || lib::matches(s, m_dataQuery); };
    // documentation at the bottom, the models get the rest
    struct Row { Icon ic; std::string name, open; };
    std::vector<Row> docs;
    if (p) {
        for (const lib::Doc& d : p->docs) if (d.kind == lib::DocKind::Note && keep(d.name)) docs.push_back({Icon::Note, d.name, d.path});
        for (const lib::Model& m : p->models) if (m.drawing && keep(m.name)) docs.push_back({Icon::Drawing, m.name + ", drawing", "drawing:" + m.path});
        for (const lib::Doc& d : p->docs) if (d.kind != lib::DocKind::Note && keep(d.name)) docs.push_back({d.kind == lib::DocKind::Picture ? Icon::Picture : Icon::Clip, d.name, d.path});
    }
    std::vector<lib::Model> models;
    for (const lib::Model& m : p ? p->models : m_lib.loose()) if (keep(m.name)) models.push_back(m);

    Rectangle list = {0, y, w - 1, bottom - y};
    pushClip(list);
    float cy = y - scrollArea(list, m_dataScroll, m_dataContentH), start = cy;
    heading("MODELS", 12, cy);
    cy += 22;
    if (models.empty()) { text(m_dataQuery.empty() ? "None yet. Ctrl+S saves the open one here." : "None with that name", 12, cy + 4, 14, quiet()); cy += 32; }
    for (const lib::Model& m : models) {
        Rectangle q = {0, cy, w - 1, 66};
        if (cy + 66 > y && cy < bottom) modelRow(m, q, false);
        cy += 66;
    }
    if (p) {
        cy += 8;
        DrawRectangleRec({0, cy, w - 1, 1}, col::border);
        cy += 12;
        heading("DOCUMENTATION", 12, cy);
        cy += 22;
        if (docs.empty()) { text("None yet", 12, cy + 4, 14, quiet()); cy += 30; }
        for (const Row& d : docs) {
            Rectangle q = {0, cy, w - 1, 30};
            if (hot(q)) DrawRectangleRec(q, col::hover);
            icon(d.ic, {14, cy + 6, 18, 18}, col::text);
            text(fit(d.name, w - 60, 15), 42, cy + 7, 15, col::text);
            if (clicked(q)) later([this, n = p->name, path = d.open] { goHome(Page::Project, n, true); openDoc(path); });
            cy += 30;
        }
    }
    m_dataContentH = cy - start + 12;
    popClip();
    dragFromPanel();
    if (CheckCollisionPointRec(GetMousePosition(), r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) m_mouseUsed = true;
}

// ---------------------------------------------------------------------------------------------
// Messages and questions

void App::drawMessage() {
    const std::vector<Rectangle> taken = std::move(m_valueBoxes);
    m_valueBoxes.clear();
    auto clear = [&](Rectangle r) {  // under the number boxes in the view, never over the number you are typing
        for (size_t tries = 0; tries <= taken.size(); tries++)
            for (const Rectangle& b : taken)
                if (CheckCollisionRecs({r.x - 6, r.y - 6, r.width + 12, r.height + 12}, b)) r.y = b.y + b.height + 8;
        return r;
    };
    if (GetTime() - m_messageTime >= 4.0) return;
    // in the middle of the free part of the view: between the browser and an open dialog or the view cube
    const float y = m_home ? ui::screenH() - kBottomH - 62 : kToolbarH + 14.0f;
    float left = m_home ? kNavW : (float)kPanelLeft, right = ui::screenW();
    if (!m_home && !m_drawingWs && !m_renderWs) right = cubeRect().x;
    const float cx = left + (right - left) / 2, room = std::max(200.0f, right - left - 24);
    if (m_messageDone) {
        float a = textWidth("Saved", 16, Weight::Bold), w = 50 + a + 12 + textWidth(m_message, 16) + 16;
        const Rectangle r = clear({std::round(cx - w / 2), y, w, 46});
        DrawRectangleRec(r, col::strip);
        DrawRectangleLinesEx(r, 1, Color{52, 199, 89, 255});
        DrawLineEx({r.x + 17, r.y + 24}, {r.x + 24, r.y + 31}, 3.5f, Color{52, 199, 89, 255});
        DrawLineEx({r.x + 23, r.y + 32}, {r.x + 37, r.y + 15}, 3.5f, Color{52, 199, 89, 255});
        text("Saved", r.x + 50, r.y + 14, 16, col::text, Weight::Bold);
        text(m_message, r.x + 62 + a, r.y + 14, 16, col::subtle);
        return;
    }
    std::string one = m_message, two;  // a long one takes two lines
    while (textWidth(one, 14) > room - 28 && one.find(' ') != std::string::npos) {
        const size_t cut = one.rfind(' ');
        two = one.substr(cut + 1) + (two.empty() ? "" : " " + two);
        one.resize(cut);
    }
    one = fit(one, room - 28, 14);
    two = fit(two, room - 28, 14);
    const float w = std::round(std::max(textWidth(one, 14), textWidth(two, 14))) + 28, h = two.empty() ? 32 : 50;
    const Rectangle r = clear({std::round(cx - w / 2), y, w, h});
    DrawRectangleRec(r, col::strip);
    DrawRectangleLinesEx(r, 1, col::subtle);
    text(one, r.x + 14, r.y + 9, 14, col::text);
    if (!two.empty()) text(two, r.x + 14, r.y + 27, 14, col::text);
}

void App::guardUnsaved(std::function<void()> then) {
    if (!m_dirty || (m_path.empty() && m_doc.features.empty())) { then(); return; }
    m_modal = Modal::Unsaved;
    m_modalDo = std::move(then);
    m_menuOpen = -1;
    m_focusField = -1;
    m_focusFrame = m_frame;
}

void App::openSaveBox(bool copy) {
    if (m_mode != Mode::Model) enterModel();
    m_modal = Modal::Save;
    m_saveCopy = copy && !m_path.empty();
    m_saveNaming = m_saveList = false;
    m_saveScroll = 0;
    m_modalError.clear();
    m_saveNewProject.clear();
    m_saveProject = m_saveCopy ? openProject() : m_dataProject;
    if (m_home && m_page == Page::Project) m_saveProject = m_project;
    if (!m_lib.project(m_saveProject)) m_saveProject.clear();
    std::string from = m_suggestName.substr(0, m_suggestName.find(" ("));  // "Robot arm (4 joints)" -> "Robot arm"
    m_saveName = m_lib.freeModelName(!m_path.empty() ? designName() : from.empty() ? "Model" : from, m_saveProject);
    m_menuOpen = -1;
    if (m_savePicture.id) UnloadTexture(m_savePicture);
    Image img = renderModel(m_doc, m_build, 450, 300);
    m_savePicture = smallTexture(img);
    UnloadImage(img);
    focusField(kSaveName, m_saveName);
}

void App::askName(const std::string& title, const std::string& value, std::function<std::string(const std::string&)> f) {
    m_modal = Modal::Name;
    m_modalTitle = title;
    m_modalValue = value;
    m_modalName = std::move(f);
    m_modalError.clear();
    m_menuOpen = -1;
    focusField(kNameField, value);
}

void App::askConfirm(const std::string& title, const std::string& what, const std::string& button, std::function<void()> f) {
    m_modal = Modal::Confirm;
    m_modalTitle = title;
    m_modalText = what;
    m_modalButton = button;
    m_modalDo = std::move(f);
    m_menuOpen = -1;
    m_focusField = -1;
    m_focusFrame = m_frame;
}

void App::closeModal() {
    if (m_modal == Modal::Save && m_saveList) { m_saveList = false; return; }  // Esc: first the list, then the box
    m_modal = Modal::None;
    m_afterSave = nullptr;
    m_modalDo = nullptr;
    m_modalName = nullptr;
    m_focusField = -1;
}

void App::confirmModal() {
    if (m_modal == Modal::Note) {
        closeModal();
    } else if (m_modal == Modal::Unsaved) {
        std::function<void()> then = m_modalDo;
        closeModal();
        if (m_path.empty()) { openSaveBox(false); m_afterSave = then; }
        else if (saveTo(m_path)) then();
    } else if (m_modal == Modal::Confirm) {
        std::function<void()> then = m_modalDo;
        closeModal();
        if (then) then();
    } else if (m_modal == Modal::Name) {
        m_modalError = lib::checkName(m_modalValue);
        if (!m_modalError.empty()) return;
        auto f = m_modalName;
        std::string value = m_modalValue;
        closeModal();  // (what comes next may ask something of its own)
        std::string title = m_modalTitle, why = f(value);
        if (!why.empty()) {
            askName(title, value, f);
            m_modalError = why;
            m_messageTime = -100;  // it says so in the box
        }
    } else if (m_modal == Modal::Save) {
        m_saveList = false;
        std::string project = m_saveProject;
        m_modalError = lib::checkName(m_saveName);
        if (m_modalError.empty() && m_saveNaming) {
            m_modalError = lib::checkName(m_saveNewProject);
            project = m_saveNewProject;
        }
        if (!m_modalError.empty()) return;
        std::string path = m_lib.modelPath(m_saveName, project);
        if (lib::exists(path)) {
            m_modalError = "There is already a " + m_saveName + (project.empty() ? " here" : " in " + project);
            return;
        }
        if (m_saveNaming && !m_lib.project(project) && !m_lib.createProject(project, m_modalError)) return;
        if (!saveTo(path)) { m_modalError = m_message; return; }
        m_dataProject = project;
        m_libSel = path;
        std::function<void()> then = m_afterSave;
        closeModal();
        if (then) then();
    }
}

void App::drawModal() {
    if (m_modal == Modal::None) return;
    ui::hideMouse(false);
    float W = ui::screenW(), H = ui::screenH();
    DrawRectangleRec({0, 0, W, H}, Color{0, 0, 0, 130});
    bool fresh = m_frame == m_focusFrame;  // the click that opened it doesn't count
    Vector2 mouse = GetMousePosition();
    auto press = [&](Rectangle r) { return !fresh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, r); };
    auto btn = [&](Rectangle r, const std::string& label, bool main) {
        bool h = CheckCollisionPointRec(mouse, r) && !m_saveList;
        DrawRectangleRec(r, main ? col::accentSoft : h ? col::hover : col::panel);
        DrawRectangleLinesEx(r, 1, main ? (h ? col::text : col::accentSoft) : col::subtle);
        textCentered(label, r, 16, main ? col::onAccent : col::text, Weight::Bold);
        return !m_saveList && press(r);
    };
    auto frame = [&](float w, float h, const std::string& title) {
        Rectangle r = {std::round((W - w) / 2), std::round((H - h) / 2 - 20), w, h};
        DrawRectangleRec(r, col::panel);
        DrawRectangleRec({r.x, r.y, w, 36}, col::ribbon);
        DrawRectangleRec({r.x, r.y + 36, w, 1}, col::border);
        DrawRectangleLinesEx(r, 1, col::subtle);
        text(title, r.x + 15, r.y + 10, 16, col::text, Weight::Bold);
        return r;
    };
    m_mouseUsed = true;
    if (m_modal == Modal::Unsaved) {
        Rectangle r = frame(480, 162, "Not saved");
        text(fit(designName(), 300, 17, Weight::Bold), r.x + 20, r.y + 56, 17, col::text, Weight::Bold);
        text("has changes that are not saved.", r.x + 20, r.y + 78, 15, col::subtle);
        float y = r.y + r.height - 50;
        if (btn({r.x + 16, y, 120, 34}, "Don't save", false)) later([this] { auto f = m_modalDo; closeModal(); f(); });
        if (btn({r.x + r.width - 120, y, 104, 34}, "Cancel", false)) later([this] { closeModal(); });
        if (btn({r.x + r.width - 232, y, 104, 34}, "Save", true)) later([this] { confirmModal(); });
        return;
    }
    if (m_modal == Modal::Confirm) {
        Rectangle r = frame(480, 162, m_modalTitle);
        size_t nl = m_modalText.find('\n');
        text(fit(m_modalText.substr(0, nl), 444, 16), r.x + 20, r.y + 54, 16, col::text);
        if (nl != std::string::npos) text(m_modalText.substr(nl + 1), r.x + 20, r.y + 77, 15, col::subtle);
        float y = r.y + r.height - 50, bw = std::max(104.0f, textWidth(m_modalButton, 16, Weight::Bold) + 32);
        if (btn({r.x + r.width - 120, y, 104, 34}, "Cancel", false)) later([this] { closeModal(); });
        if (btn({r.x + r.width - bw - 128, y, bw, 34}, m_modalButton, true)) later([this] { confirmModal(); });
        return;
    }
    if (m_modal == Modal::Note) {
        const float w = 520;
        auto wrapText = [](const std::string& s, float room, int size) {
            std::vector<std::string> out;
            std::string line;
            std::istringstream words(s);
            for (std::string word; words >> word;) {
                if (!line.empty() && textWidth(line + " " + word, size) > room) { out.push_back(line); line.clear(); }
                line += (line.empty() ? "" : " ") + word;
            }
            out.push_back(fit(line, room, size));
            return out;
        };
        std::vector<std::vector<std::string>> parts;
        float h = 56;
        for (const std::string& line : m_modalLines) { parts.push_back(wrapText(line, w - 40, 15)); h += parts.back().size() * 20 + 10; }
        Rectangle r = frame(w, h + 54, m_modalTitle);
        float y = r.y + 54;
        for (size_t k = 0; k < parts.size(); k++) {
            for (const std::string& s : parts[k]) { text(s, r.x + 20, y, 15, k ? col::subtle : col::text); y += 20; }
            y += 10;
        }
        if (btn({r.x + r.width - 120, r.y + r.height - 50, 104, 34}, "OK", true)) later([this] { closeModal(); });
        return;
    }
    if (m_modal == Modal::Name) {
        Rectangle r = frame(440, 172, m_modalTitle);
        text("Name", r.x + 20, r.y + 62, 15, col::subtle);
        textField(kNameField, {r.x + 90, r.y + 54, r.width - 110, 34}, m_modalValue);
        text(fit(m_modalError, r.width - 110, 14), r.x + 90, r.y + 96, 14, col::error);
        float y = r.y + r.height - 50;
        if (btn({r.x + r.width - 120, y, 104, 34}, "Cancel", false)) later([this] { closeModal(); });
        if (btn({r.x + r.width - 232, y, 104, 34}, "OK", true)) later([this] { confirmModal(); });
        return;
    }
    // ---- Save
    Rectangle r = frame(560, m_saveNaming ? 284 : 246, m_saveCopy ? "Save a copy" : "Save model");
    Rectangle pic = {r.x + 16, r.y + 54, 150, 100};
    DrawRectangleRec(pic, col::bgBottom);
    drawCover(m_savePicture, pic);
    DrawRectangleLinesEx(pic, 1, col::border);
    float lx = r.x + 184, fx = r.x + 274, fw = r.width - 274 - 16, y = r.y + 54;
    text("Name", lx, y + 9, 15, col::subtle);
    if (m_saveList) {  // the list below may lie over other fields: it gets the clicks
        ui::hideMouse(true);
        textField(kSaveName, {fx, y, fw, 34}, m_saveName);
        ui::hideMouse(false);
    } else {
        textField(kSaveName, {fx, y, fw, 34}, m_saveName);
    }
    y += 46;
    text("Project", lx, y + 9, 15, col::subtle);
    Rectangle drop = {fx, y, fw, 34};
    bool h = CheckCollisionPointRec(mouse, drop);
    DrawRectangleRec(drop, col::field);
    DrawRectangleLinesEx(drop, 1, m_saveList ? col::accent : h ? col::subtle : col::border);
    Icon di = m_saveNaming ? Icon::NewProject : m_saveProject.empty() ? Icon::Body : Icon::ProjectFolder;
    icon(di, {fx + 10, y + 8, 18, 18}, col::text);
    text(fit(m_saveNaming ? "New project" : m_saveProject.empty() ? "No project" : m_saveProject, fw - 70, 15), fx + 38, y + 9, 15, col::text);
    DrawTriangle({fx + fw - 22, y + 14}, {fx + fw - 17, y + 21}, {fx + fw - 12, y + 14}, col::text);
    bool toggled = press(drop);
    float listY = y + 34;
    y += 46;
    if (m_saveNaming) {
        text("Its name", lx, y + 9, 15, col::subtle);
        if (m_saveList) ui::hideMouse(true);
        textField(kSaveProject, {fx, y, fw, 34}, m_saveNewProject);
        ui::hideMouse(false);
        y += 38;
    }
    text(fit(m_modalError, fw + 90, 14), lx, y + 2, 14, col::error);
    float by = r.y + r.height - 50;
    if (btn({r.x + 16, by, 134, 34}, "Other folder...", false))
        later([this] {
            std::string path = saveFileDialog("ParametricCAD design", "pcad", files::suggest(
                m_path.empty() ? m_lib.root() : std::filesystem::u8path(m_path).parent_path().u8string(), m_saveName + ".pcad"));
            if (path.empty()) return;
            if (!saveTo(path)) { m_modalError = m_message; return; }
            std::function<void()> then = m_afterSave;
            closeModal();
            if (then) then();
        });
    if (btn({r.x + r.width - 120, by, 104, 34}, "Cancel", false)) later([this] { closeModal(); });
    if (btn({r.x + r.width - 232, by, 104, 34}, "Save", true)) later([this] { confirmModal(); });

    if (m_saveList) {
        int n = (int)m_lib.projects().size() + 2, shown = std::min(n, 8);
        Rectangle list = {fx, listY, fw, shown * 32.0f + 2};
        DrawRectangleRec(list, col::field);
        if (CheckCollisionPointRec(mouse, list)) m_saveScroll -= GetMouseWheelMove() * 2;
        m_saveScroll = std::clamp(m_saveScroll, 0.0f, (float)(n - shown));
        for (int k = 0; k < shown; k++) {
            int i = k + (int)m_saveScroll;
            bool none = i == 0, fresh2 = i == n - 1;
            std::string name = none ? "No project" : fresh2 ? "New project..." : m_lib.projects()[i - 1].name;
            Rectangle q = {fx + 1, listY + 1 + k * 32.0f, fw - 2, 32};
            bool on = !m_saveNaming && (none ? m_saveProject.empty() : !fresh2 && name == m_saveProject), over = CheckCollisionPointRec(mouse, q);
            if (on || over) DrawRectangleRec(q, on ? col::accentSoft : col::hover);
            icon(none ? Icon::Body : fresh2 ? Icon::NewProject : Icon::ProjectFolder, {q.x + 9, q.y + 7, 18, 18}, on ? col::onAccent : col::text);
            text(fit(name, fw - 54, 15), q.x + 37, q.y + 8, 15, on ? col::onAccent : col::text);
            if (press(q)) {
                m_saveNaming = fresh2;
                if (!fresh2) m_saveProject = none ? "" : name;
                m_saveList = false;
                m_modalError.clear();
                if (fresh2) focusField(kSaveProject, m_saveNewProject);
            }
        }
        DrawRectangleLinesEx(list, 1, col::accent);
        if (n > shown) DrawRectangleRec({list.x + fw - 5, list.y + 1 + (list.height - 2) * m_saveScroll / n, 3, (list.height - 2) * shown / n}, col::subtle);
        if (m_saveList && !toggled && !fresh && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(mouse, list)) m_saveList = false;
    }
    if (toggled) m_saveList = !m_saveList;
}
