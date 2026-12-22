// Version history window (clock button in the app bar, Ctrl+H).
// Every save can be a version; versions live in "<design>.pcad-history" next to the design (see VersionStore.h).
// Branches let you try an idea without losing the main line. Old versions are never changed or deleted:
// opening one brings it back as unsaved work, and saving makes it the newest version.

#include "App.h"
#include "Ui.h"

#include <algorithm>
#include <ctime>
#include <fstream>

using namespace ui;

namespace {
std::string shortId(const std::string& id) { return id.substr(0, 7); }

std::string whenText(int64_t t) {
    int64_t ago = (int64_t)std::time(nullptr) - t;
    if (ago < 60) return "just now";
    if (ago < 3600) return std::to_string(ago / 60) + " min ago";
    if (ago < 6 * 3600) return std::to_string(ago / 3600) + " h ago";
    std::time_t tt = (std::time_t)t;
    std::tm* lt = std::localtime(&tt);
    char buf[32];
    std::strftime(buf, sizeof buf, "%d %b %Y  %H:%M", lt);
    return buf;
}

std::string fileName(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
}  // namespace

void App::refreshHistory() {
    m_historyFor = m_path;
    m_historyLog.clear();
    m_historyBranches.clear();
    m_historyBranch.clear();
    if (m_path.empty()) return;
    vc::Repo repo(vc::Repo::folderFor(m_path));
    if (!repo.exists()) { m_historyBranch = "main"; m_historyBranches = {"main"}; return; }
    m_historyBranch   = repo.branch();
    m_historyBranches = repo.branches();
    m_historyLog      = repo.log();
    if (!m_historySel.empty() && std::none_of(m_historyLog.begin(), m_historyLog.end(), [&](const vc::Commit& c) { return c.id == m_historySel; }))
        m_historySel.clear();
}

void App::toggleHistory() {
    m_historyOpen = !m_historyOpen;
    m_settingsOpen = false;
    m_branchNaming = false;
    refreshHistory();
    if (m_historyOpen && !m_path.empty()) {
        // ready to type a description: type, Enter = save a version
        m_focusField = 855;
        m_fieldBuf = m_versionMsg;
        m_fieldFresh = false;
    } else if (m_focusField == 855 || m_focusField == 856) {
        m_focusField = -1;
    }
}

bool App::saveVersion(const std::string& msg, bool quiet) {
    if (m_path.empty()) return false;
    vc::Repo repo(vc::Repo::folderFor(m_path));
    std::string err;
    bool same = false;
    std::string id = repo.commit(::saveDocument(m_doc), msg, vc::defaultAuthor(), err, &same);
    refreshHistory();
    if (id.empty()) { message("Version not saved: " + err); return false; }
    if (!quiet) message(same ? "No changes since the last version" : "Saved version " + std::to_string(m_historyLog.size()) + " on " + repo.branch());
    return !same;
}

void App::restoreVersion(std::string id) {
    vc::Repo repo(vc::Repo::folderFor(m_path));
    std::string text, err;
    Document d;
    if (!repo.readDesign(id, text) || !loadDocument(text, d, err)) { message("Could not read that version" + (err.empty() ? "" : ": " + err)); return; }
    beginChange();  // Ctrl+Z goes back to what you had
    m_doc = d;
    m_rollback = -1;
    m_selectedFeature = -1;
    m_dirty = true;
    enterModel();
    rebuild();
    updateTitle();
    message("Opened version " + shortId(id) + ". Save (Ctrl+S) to make it the newest version, or Ctrl+Z to go back.");
}

void App::switchBranch(std::string name) {
    if (m_path.empty()) return;
    vc::Repo repo(vc::Repo::folderFor(m_path));
    if (name == repo.branch()) return;
    // unsaved work goes into a version on the branch you leave, so nothing is lost
    if (m_dirty) {
        std::ofstream out(m_path, std::ios::binary);
        if (!out) { message("Could not save " + m_path); return; }
        out << ::saveDocument(m_doc);
        out.close();
        saveVersion("Unsaved work before switching to " + name, true);
    }
    std::string err = repo.switchBranch(name);
    if (!err.empty()) { message(err); return; }
    std::string text;
    Document d;
    if (!repo.readDesign(repo.headId(), text) || !loadDocument(text, d, err)) { message("Could not read branch " + name); refreshHistory(); return; }
    std::ofstream out(m_path, std::ios::binary);  // the design file always shows the branch you are on
    out << text;
    out.close();
    beginChange();
    m_doc = d;
    m_rollback = -1;
    m_selectedFeature = -1;
    m_dirty = false;
    enterModel();
    rebuild();
    updateTitle();
    m_historySel.clear();
    m_historyScroll = 0;
    refreshHistory();
    message("On branch " + name);
}

void App::createBranch(std::string name, std::string from) {
    vc::Repo repo(vc::Repo::folderFor(m_path));
    std::string start = from;
    if (start.empty()) {
        saveVersion("", true);  // a branch starts from a version: make one if there is none yet
        start = repo.headId();
    }
    std::string err = repo.createBranch(name, start);
    if (!err.empty()) { message(err); return; }
    m_branchNaming = false;
    m_branchName.clear();
    // From the newest version: just carry on there (keeps unsaved work). From an older one: open it.
    if (start == repo.headId() && repo.switchBranch(name).empty()) {
        refreshHistory();
        updateTitle();
        message("New branch " + name + ". Versions you save now go there; main stays as it was.");
    } else {
        switchBranch(name);
    }
}

void App::drawHistoryPanel() {
    if (!m_historyOpen) {
        m_historyRect = {};
        if (m_focusField == 855 || m_focusField == 856) m_focusField = -1;
        return;
    }
    if (m_historyFor != m_path) refreshHistory();
    const float w = 760;
    float h = std::min(580.0f, ui::screenH() - kToolbarH - kStatusH - 16.0f);
    float x = kViewLeft + (ui::screenW() - kViewLeft - w) / 2;
    float y = std::max((float)kToolbarH + 8, (ui::screenH() - kStatusH - h + kToolbarH) / 2);
    Rectangle r = {x, y, w, h};
    m_historyRect = r;
    Vector2 mouse = GetMousePosition();
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    DrawRectangleRec(r, col::panel);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    titleBar({x + 1, y + 1, w - 2, 30}, m_path.empty() ? "Version history" : "Version history  -  " + fileName(m_path));
    if (CheckCollisionPointRec(mouse, r)) m_mouseUsed = true;
    if (button({x + w - 26, y + 5, 20, 22}, "x", false, true)) { m_historyOpen = false; return; }

    if (m_path.empty()) {
        text("This design has not been saved yet.", x + 24, y + 56, 15, col::text);
        text("Save it once and every save after that is kept as a version you can go back to.", x + 24, y + 80, 13, col::subtle);
        text("The versions are kept in a folder next to the design (name.pcad-history).", x + 24, y + 98, 13, col::subtle);
        if (button({x + 24, y + 126, 160, 28}, "Save design...")) saveDocument(false);
        return;
    }

    // ---- left: branches
    const float leftW = 200, top = y + 42;
    float lx = x + 10, ly = top;
    text("BRANCHES", lx + 2, ly, 11, col::subtle, Weight::Bold);
    ly += 18;
    static std::string s_deleteAsk;  // a branch waiting for "delete? yes / no"
    for (const std::string& b : m_historyBranches) {
        Rectangle br = {lx, ly, leftW, 26};
        bool cur = b == m_historyBranch;
        bool hover = CheckCollisionPointRec(mouse, br);
        if (cur) DrawRectangleRec(br, Fade(col::accent, 0.28f));
        else if (hover) DrawRectangleRec(br, col::hover);
        if (cur) DrawRectangle((int)br.x, (int)br.y, 3, (int)br.height, col::accent);
        if (s_deleteAsk == b) {
            text("Delete " + b + "?", br.x + 10, br.y + 6, 13, col::text);
            if (button({br.x + leftW - 84, br.y + 2, 40, 22}, "Yes")) {
                vc::Repo repo(vc::Repo::folderFor(m_path));
                std::string err = repo.deleteBranch(b);
                message(err.empty() ? "Deleted branch " + b : err);
                s_deleteAsk.clear();
                refreshHistory();
                return;  // the list changed: draw it again next frame
            }
            if (button({br.x + leftW - 42, br.y + 2, 40, 22}, "No")) s_deleteAsk.clear();
        } else {
            text(b, br.x + 12, br.y + 6, 14, col::text, cur ? Weight::Bold : Weight::Regular);
            if (!cur && hover) {
                Rectangle del = {br.x + leftW - 24, br.y + 3, 20, 20};
                if (button(del, "x")) s_deleteAsk = b;
                else if (click && !CheckCollisionPointRec(mouse, del)) { switchBranch(b); return; }
            }
        }
        ly += 28;
    }
    ly += 6;
    if (m_branchNaming) {
        text(m_branchFrom.empty() ? "New branch from the newest version:" : "New branch from version " + shortId(m_branchFrom) + ":",
             lx + 2, ly, 12, col::subtle);
        ly += 18;
        textField(856, {lx, ly, leftW, 26}, m_branchName);
        if (m_branchName.empty() && (m_focusField != 856 || m_fieldBuf.empty())) text("name, e.g. lighter-lid", lx + 7, ly + 6, 13, col::faint);
        ly += 32;
        if (button({lx, ly, 98, 26}, "Create", false, !m_branchName.empty())) createBranch(m_branchName, m_branchFrom);
        if (button({lx + 102, ly, 98, 26}, "Cancel")) { m_branchNaming = false; m_branchName.clear(); }
    } else if (button({lx, ly, leftW, 26}, "New branch...")) {
        m_branchNaming = true;
        m_branchFrom.clear();
        m_branchName.clear();
        m_focusField = 856;
        m_fieldBuf.clear();
        m_fieldFresh = false;
    }

    // ---- right: save a version, then the list
    float rx = x + leftW + 24, rw = w - leftW - 34;
    DrawLine((int)rx - 8, (int)top - 4, (int)rx - 8, (int)(y + h - 50), col::border);
    float ry = top;
    textField(855, {rx, ry, rw - 136, 28}, m_versionMsg);
    if (m_versionMsg.empty() && (m_focusField != 855 || m_fieldBuf.empty())) text("Describe this version (optional)", rx + 7, ry + 7, 13, col::faint);
    if (button({rx + rw - 130, ry, 130, 28}, "Save version")) {
        std::ofstream out(m_path, std::ios::binary);
        if (out) {
            out << ::saveDocument(m_doc);
            out.close();
            m_dirty = false;
            updateTitle();
        }
        if (saveVersion(m_versionMsg, false) || m_versionMsg.empty()) m_versionMsg.clear();
    }
    ry += 34;
    std::string hint = m_versionOnSave ? "Ctrl+S also saves a version." : "Ctrl+S only saves the file (Settings > Files).";
    text(hint + "  On branch " + m_historyBranch + ", " + std::to_string(m_historyLog.size()) + " versions.", rx, ry, 12, col::subtle);
    ry += 20;

    float listTop = ry, listBottom = y + h - 50, rowH = 46;
    Rectangle listR = {rx, listTop, rw, listBottom - listTop};
    DrawRectangleRec(listR, col::field);
    DrawRectangleLinesEx(listR, 1.0f, col::border);
    int visible = std::max(1, (int)((listR.height - 2) / rowH));
    int maxScroll = std::max(0, (int)m_historyLog.size() - visible);
    if (CheckCollisionPointRec(mouse, listR)) m_historyScroll -= GetMouseWheelMove() * 2;
    m_historyScroll = std::clamp(m_historyScroll, 0.0f, (float)maxScroll);
    int first = (int)m_historyScroll;
    if (m_historyLog.empty())
        text("No versions yet. Save one with the button above or Ctrl+S.", rx + 12, listTop + 14, 13, col::subtle);
    // which branches point at which version (shown as tags)
    std::vector<std::pair<std::string, std::string>> heads;
    {
        vc::Repo repo(vc::Repo::folderFor(m_path));
        for (const std::string& b : m_historyBranches) heads.push_back({b, repo.branchId(b)});
    }
    for (int i = first; i < (int)m_historyLog.size() && i < first + visible; i++) {
        const vc::Commit& c = m_historyLog[i];
        Rectangle row = {rx + 1, listTop + 1 + (i - first) * rowH, rw - 2, rowH};
        bool sel = c.id == m_historySel;
        bool hover = CheckCollisionPointRec(mouse, row);
        if (sel) DrawRectangleRec(row, Fade(col::accent, 0.28f));
        else if (hover) DrawRectangleRec(row, col::hover);
        DrawLine((int)row.x, (int)(row.y + row.height - 1), (int)(row.x + row.width), (int)(row.y + row.height - 1), col::ribbonLine);
        if (hover && click) m_historySel = sel ? "" : c.id;
        // version number, a dot on a line, like a git graph
        int number = (int)m_historyLog.size() - i;
        float gx = row.x + 16;
        if (i > 0) DrawLine((int)gx, (int)row.y, (int)gx, (int)(row.y + 14), col::subtle);
        if (i + 1 < (int)m_historyLog.size()) DrawLine((int)gx, (int)(row.y + 22), (int)gx, (int)(row.y + row.height), col::subtle);
        DrawCircle((int)gx, (int)row.y + 18, 4.5f, i == 0 ? col::accent : col::subtle);
        std::string title = "v" + std::to_string(number) + "  " + (c.message.empty() ? std::string("Saved") : c.message);
        float tx = row.x + 32;
        text(title, tx, row.y + 8, 14, col::text, Weight::Bold);
        float tagX = tx + textWidth(title, 14, Weight::Bold) + 10;
        for (auto& [b, id] : heads) {
            if (id != c.id) continue;
            float tw = textWidth(b, 11, Weight::Bold) + 12;
            Rectangle tag = {tagX, row.y + 8, tw, 17};
            DrawRectangleRec(tag, b == m_historyBranch ? col::accent : col::chip);
            textCentered(b, tag, 11, b == m_historyBranch ? WHITE : col::text, Weight::Bold);
            tagX += tw + 4;
        }
        std::string when = whenText(c.time);
        text(when, row.x + row.width - textWidth(when, 12) - 10, row.y + 9, 12, col::subtle);
        std::string sub = c.changes + "   " + shortId(c.id) + (c.author.empty() ? "" : "  " + c.author);
        if (textWidth(sub, 12) > row.width - 44) sub = c.changes.substr(0, 70) + "...";
        text(sub, tx, row.y + 27, 12, col::subtle);
    }
    if (maxScroll > 0) {  // a thin scroll bar
        float bh = listR.height * visible / m_historyLog.size();
        float by = listR.y + (listR.height - bh) * (m_historyScroll / maxScroll);
        DrawRectangle((int)(listR.x + listR.width - 5), (int)by, 4, (int)bh, col::subtle);
    }

    // ---- footer
    float fy = y + h - 40;
    DrawLine((int)x + 1, (int)fy - 6, (int)(x + w - 1), (int)fy - 6, col::border);
    bool picked = !m_historySel.empty();
    if (button({rx, fy, 160, 28}, "Open this version", false, picked)) restoreVersion(m_historySel);
    if (button({rx + 166, fy, 170, 28}, "New branch from here", false, picked)) {
        m_branchNaming = true;
        m_branchFrom = m_historySel;
        m_branchName.clear();
        m_focusField = 856;
        m_fieldBuf.clear();
        m_fieldFresh = false;
    }
    if (button({x + w - 102, fy, 90, 28}, "Close")) m_historyOpen = false;
}
