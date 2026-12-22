// The DOCUMENTATION tab of a project: the list of notes, drawings, pictures and files, and the note editor.
// The text and the editing rules are in Note.cpp; here it is laid out, drawn, and given the mouse and keys.

#include "App.h"
#include "FileDialog.h"
#include "Ui.h"
#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

using namespace ui;

namespace {

constexpr float kListW = 270;
constexpr float kEmbedCaption = 36;

struct Look { int size; float height, before; bool bold; float indent; };
Look lookOf(note::Kind k) {
    switch (k) {
    case note::Kind::Heading:  return {28, 38, 6, true, 0};
    case note::Kind::Heading2: return {20, 30, 12, true, 0};
    case note::Kind::Bullet:   return {17, 27, 0, false, 24};
    case note::Kind::Check:
    case note::Kind::Checked:  return {17, 27, 7, false, 32};
    default:                   return {17, 27, 0, false, 0};
    }
}

// How far one letter moves the pen, the same as DrawTextEx does it
float advance(int cp, int size, bool bold) {
    static std::map<std::pair<int, int>, float> s_seen;  // (size and weight, letter)
    auto key = std::make_pair(size * 2 + bold, cp);
    auto it = s_seen.find(key);
    if (it != s_seen.end()) return it->second;
    const Font& f = ui::font(size, bold ? Weight::Bold : Weight::Regular);
    int g = GetGlyphIndex(f, cp);
    float a = f.glyphs[g].advanceX ? (float)f.glyphs[g].advanceX : f.recs[g].width;
    return s_seen[key] = a * size / f.baseSize;
}

std::string sizeText(uint64_t bytes) {
    if (bytes < 1000) return std::to_string(bytes) + " B";
    char buf[32];
    if (bytes < 1000000) std::snprintf(buf, sizeof buf, "%d KB", (int)std::lround(bytes / 1000.0));
    else std::snprintf(buf, sizeof buf, "%.1f MB", bytes / 1000000.0);
    return buf;
}

std::string shortText(std::string s, float w, int size, Weight weight = Weight::Regular) {
    if (textWidth(s, size, weight) <= w) return s;
    while (!s.empty() && textWidth(s + "...", size, weight) > w) {
        while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    return s + "...";
}

// Which way up a phone held the camera: the Orientation number in a JPEG's EXIF part (1 = as it is).
int jpegTurn(const std::string& d) {
    auto u8 = [&](size_t i) { return i < d.size() ? (unsigned)(unsigned char)d[i] : 0u; };
    if (u8(0) != 0xFF || u8(1) != 0xD8) return 1;
    for (size_t i = 2; i + 4 < d.size() && u8(i) == 0xFF && u8(i + 1) != 0xDA;) {
        size_t len = u8(i + 2) << 8 | u8(i + 3);
        if (u8(i + 1) == 0xE1 && d.compare(i + 4, 4, "Exif") == 0) {
            size_t t = i + 10;
            bool little = u8(t) == 'I';
            auto u16 = [&](size_t k) { return little ? u8(k) | u8(k + 1) << 8 : u8(k) << 8 | u8(k + 1); };
            auto u32 = [&](size_t k) { return little ? u16(k) | u16(k + 2) << 16 : u16(k) << 16 | u16(k + 2); };
            size_t dir = t + u32(t + 4);
            for (unsigned k = 0, n = u16(dir); k < n && k < 100; k++)
                if (u16(dir + 2 + k * 12) == 0x0112) return (int)u16(dir + 2 + k * 12 + 8);
            return 1;
        }
        i += 2 + std::max<size_t>(len, 2);
    }
    return 1;
}

Icon docIcon(lib::DocKind k) { return k == lib::DocKind::Note ? Icon::Note : k == lib::DocKind::Picture ? Icon::Picture : Icon::Clip; }

// The whole texture inside r, as big as it fits
Rectangle inside(Texture2D t, Rectangle r) {
    float k = std::min(r.width / t.width, r.height / t.height), w = t.width * k, h = t.height * k;
    return {r.x + (r.width - w) / 2, r.y + (r.height - h) / 2, w, h};
}
void drawInside(Texture2D t, Rectangle r) { DrawTexturePro(t, {0, 0, (float)t.width, (float)t.height}, inside(t, r), {0, 0}, 0, WHITE); }

}  // namespace

// ---------------------------------------------------------------------------------------------
// Files

void App::openDoc(const std::string& path) {
    if (path != m_notePath) flushNote();
    m_docSel = path;
    m_noteFocus = false;
    m_noteDragging = false;
    m_docScroll = m_docContentH = 0;
    bool isNote = path.size() > 3 && lib::sameName(path.substr(path.size() - 3), ".md");
    if (!isNote) { m_notePath.clear(); return; }
    if (path == m_notePath) return;
    std::string s;
    if (!lib::readFile(path, s)) { m_notePath.clear(); m_docSel.clear(); return; }
    m_notePath = path;
    m_noteSaved = s;
    m_noteChanged = -1;
    m_note = note::Editor(s);
    m_noteScroll = 0;
    m_noteGoalX = -1;
}

void App::noteEdited() {
    m_noteChanged = GetTime();
    m_noteFollow = true;
    m_noteGoalX = -1;
}

void App::flushNote() {
    if (m_noteChanged < 0) return;
    if (m_notePath.empty()) { m_noteChanged = -1; return; }
    std::string s = m_note.markdown();
    if (s != m_noteSaved && !lib::writeFile(m_notePath, s)) {
        message("Could not save the note " + lib::stem(m_notePath));
        m_noteChanged = GetTime() + 5;  // try again in a while
        return;
    }
    m_noteSaved = s;
    m_noteChanged = -1;
}

void App::reloadNote() {
    if (m_notePath.empty() || m_noteChanged >= 0) return;
    std::string s;
    if (!lib::readFile(m_notePath, s)) { m_notePath.clear(); m_docSel.clear(); return; }  // deleted or moved
    if (s == m_noteSaved) return;
    note::Pos at = m_note.caret();
    m_note = note::Editor(s);
    m_note.place(at);
    m_noteSaved = s;
}

void App::newNote(const std::string& project) {
    askName("New note", "", [this, project](const std::string& name) {
        std::string at, why;
        if (!changeLibrary([&](lib::Moved&, std::string& e) { at = m_lib.createNote(project, name, e); why = e; return !at.empty(); })) return why;
        lib::writeFile(at, "# " + name + "\n\n");
        goHome(Page::Project, project, true);
        openDoc(at);
        m_note.place({(int)m_note.lines().size() - 1, 0});
        m_noteFocus = true;
        return std::string();
    });
}

void App::docMenu(const lib::Doc& d) {
    clearActions();
    addAction(Icon::Open, "Open", [this, p = d.path] { openDoc(p); });
    addAction(Icon::OpenOutside, "Open in another program", [this, p = d.path] { flushNote(); openInSystem(p); });
    addAction(Icon::Rename, "Rename...", [this, d] {
        askName("Rename", d.name, [this, d](const std::string& to) {
            std::string why;
            bool ok = changeLibrary([&](lib::Moved& mv, std::string& e) { bool done = m_lib.renameDoc(d, to, mv, e); why = e; return done; });
            return ok ? std::string() : why;
        });
    });
    addAction(Icon::Bin, "Delete", [this, d] {
        if (changeLibrary([&](lib::Moved&, std::string& e) { return m_lib.remove(d.path, "document", e); }))
            message("Deleted " + d.name + ". It is in Deleted if you want it back.");
        if (m_docSel == d.path) openDoc("");
    });
    openActions(GetMousePosition().x, GetMousePosition().y);
}

const Texture2D* App::picture(const std::string& path, int64_t time) {
    Picture& p = m_pictures[path];
    if (p.time == time && (p.tex.id || p.failed)) return p.tex.id ? &p.tex : nullptr;
    if (m_previewLoads >= 4) return p.tex.id ? &p.tex : nullptr;
    m_previewLoads += 4;  // photos are slow: one per frame
    if (p.tex.id) UnloadTexture(p.tex);
    p = Picture{};
    p.time = time;
    std::string data;
    Image img{};
    std::string ext = path.substr(path.find_last_of('.') + 1);
    if (lib::readFile(path, data)) img = LoadImageFromMemory(("." + std::string(TextToLower(ext.c_str()))).c_str(), (const unsigned char*)data.data(), (int)data.size());
    if (!img.data) { p.failed = true; return nullptr; }
    if (int big = std::max(img.width, img.height); big > 1600)
        ImageResize(&img, std::max(1, img.width * 1600 / big), std::max(1, img.height * 1600 / big));
    int turn = jpegTurn(data);
    if (turn == 2 || turn == 4 || turn == 5 || turn == 7) ImageFlipHorizontal(&img);
    if (turn == 3 || turn == 4) { ImageRotateCW(&img); ImageRotateCW(&img); }
    if (turn == 6 || turn == 7) ImageRotateCW(&img);
    if (turn == 5 || turn == 8) ImageRotateCCW(&img);
    p.tex = LoadTextureFromImage(img);
    UnloadImage(img);
    if (!p.tex.id) { p.failed = true; return nullptr; }
    GenTextureMipmaps(&p.tex);
    SetTextureFilter(p.tex, TEXTURE_FILTER_TRILINEAR);
    return &p.tex;
}

std::string App::sheetText(const std::string& path, int64_t time) {
    auto& [t, s] = m_sheetTexts[path];
    if (t == time) return s;
    t = time;
    s.clear();
    std::string data, err;
    Document d;
    if (lib::readFile(path, data) && loadDocument(data, d, err)) s = dwg::paperName(d.drawing.paper);
    return s;
}

// ---------------------------------------------------------------------------------------------
// The page

void App::drawDocsPage(Rectangle r) {
    const lib::Project* p = m_lib.project(m_project);
    if (!p) return;
    // ---- the list
    Rectangle list = {r.x, r.y, std::min(kListW, r.width * 0.34f), r.height};
    DrawRectangleRec(list, col::panel);
    DrawRectangleRec({list.x + list.width - 1, list.y, 1, list.height}, col::border);
    static float s_listScroll = 0, s_listH = 0;
    pushClip(list);
    float x = list.x, w = list.width - 1, y = list.y - scrollArea(list, s_listScroll, s_listH), start = y;
    auto head = [&](const char* s) { text(s, x + 14, y + 14, 14, col::subtle, Weight::Bold); y += 36; };
    auto none = [&](const char* s) { text(s, x + 14, y, 14, quiet()); y += 24; };
    auto row = [&](Icon ic, const std::string& name, const std::string& sub, bool on) {
        Rectangle q = {x, y, w, 50};
        if (on) DrawRectangleRec(q, col::accentSoft);
        else if (hot(q)) DrawRectangleRec(q, col::hover);
        icon(ic, {x + 14, y + 13, 24, 24}, on ? col::onAccent : col::text);
        text(shortText(name, w - 62, 15, Weight::Bold), x + 48, y + 8, 15, on ? col::onAccent : col::text, Weight::Bold);
        text(shortText(sub, w - 62, 13), x + 48, y + 27, 13, on ? col::onAccent : quiet());
        y += 50;
        return q;
    };
    auto shown = [&](const std::string& s) { return m_libQuery.empty() || lib::matches(s, m_libQuery); };
    auto docRow = [&](const lib::Doc& d, const std::string& sub) {
        Rectangle q = row(docIcon(d.kind), d.name, sub, m_docSel == d.path);
        if (hot(q) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) docMenu(d);
        if (clicked(q)) {
            bool twice = m_lastClickPath == d.path && GetTime() - m_lastClickAt < 0.45;
            m_lastClickPath = d.path;
            m_lastClickAt = GetTime();
            later([this, path = d.path, out = twice && d.kind != lib::DocKind::Note] { if (out) openInSystem(path); else openDoc(path); });
        }
    };
    head("NOTES");
    int n = 0;
    for (const lib::Doc& d : p->docs)
        if (d.kind == lib::DocKind::Note && (shown(d.name) || shown(noteText(d.path, d.time)))) { docRow(d, whenShort(d.time)); n++; }
    if (!n) none(m_libQuery.empty() ? "None yet" : "None with that text");
    n = 0;
    for (const lib::Model& m : p->models) {
        if (!m.drawing || !shown(m.name)) continue;
        if (!n++) head("DRAWINGS");
        int v = versionCount(m.path);
        Rectangle q = row(Icon::Drawing, m.name + ", drawing", sheetText(m.path, m.time) + (v ? ", follows v" + std::to_string(v) : ""), m_docSel == "drawing:" + m.path);
        if (clicked(q)) {
            bool twice = m_lastClickPath == "drawing:" + m.path && GetTime() - m_lastClickAt < 0.45;
            m_lastClickPath = "drawing:" + m.path;
            m_lastClickAt = GetTime();
            later([this, path = m.path, twice] { if (twice) openDrawingOf(path); else openDoc("drawing:" + path); });
        }
    }
    n = 0;
    for (const lib::Doc& d : p->docs) {
        if (d.kind == lib::DocKind::Note || !shown(d.name)) continue;
        if (!n++) head("PICTURES AND FILES");
        docRow(d, whenShort(d.time) + ", " + sizeText(d.size));
    }
    y += 16;
    Rectangle drop = {x + 14, y, w - 28, 106};
    for (float dx = 0; dx < drop.width; dx += 8)
        for (float dy : {0.0f, drop.height - 1}) DrawRectangleRec({drop.x + dx, drop.y + dy, std::min(5.0f, drop.width - dx), 1}, quiet());
    for (float dy = 0; dy < drop.height; dy += 8)
        for (float dx : {0.0f, drop.width - 1}) DrawRectangleRec({drop.x + dx, drop.y + dy, 1, std::min(5.0f, drop.height - dy)}, quiet());
    if (hot(drop)) DrawRectangleRec(drop, Fade(col::hover, 0.6f));
    icon(Icon::Clip, {drop.x + drop.width / 2 - 13, drop.y + 24, 26, 26}, col::text);
    textCentered("Drop pictures and files here", {drop.x, drop.y + 62, drop.width, 20}, 15, col::subtle);
    if (clicked(drop)) later([this, project = m_project] {
        std::string f = openFileDialog("Pictures and files", "*");
        if (!f.empty()) addFiles(project, {f});
    });
    y += 122;
    s_listH = y - start;
    popClip();

    // ---- what is picked
    Rectangle page = {r.x + list.width, r.y, r.width - list.width, r.height};
    if (!m_notePath.empty() && m_docSel == m_notePath) { drawNoteEditor(page, *p); return; }
    if (m_docSel.compare(0, 8, "drawing:") == 0)
        if (const lib::Model* m = m_lib.model(m_docSel.substr(8))) { drawDrawingView(page, *m); return; }
    for (const lib::Doc& d : p->docs)
        if (d.path == m_docSel) { drawFileView(page, d); return; }
    Rectangle mid = {page.x, page.y + page.height / 2 - 60, page.width, 24};
    textCentered("Write down how it is printed, put together or used", mid, 18, col::text, Weight::Bold);
    Rectangle b = {page.x + page.width / 2 - 75, mid.y + 42, 150, 30};
    if (button(b, "New note", true)) later([this, project = m_project] { newNote(project); });
}

// A bar with a name and one button, and the picture under it
void App::drawDrawingView(Rectangle r, const lib::Model& m) {
    DrawRectangleRec({r.x, r.y, r.width, 44}, col::panel);
    DrawRectangleRec({r.x, r.y + 43, r.width, 1}, col::border);
    text(shortText(m.name + ", drawing", r.width - 90, 16, Weight::Bold), r.x + 20, r.y + 13, 16, col::text, Weight::Bold);
    if (homeButton(1580, {r.x + r.width - 52, r.y + 4, 36, 36}, Icon::Open, "Open the drawing")) later([this, p = m.path] { openDrawingOf(p); });
    const Preview& pv = preview(m.path, m.time);
    Rectangle a = {r.x + 20, r.y + 64, r.width - 40, r.height - 84};
    if (pv.drawing.id) {
        drawInside(pv.drawing, a);
        DrawRectangleLinesEx(inside(pv.drawing, a), 1, col::border);
    } else textCentered("...", a, 18, quiet());
}

void App::drawFileView(Rectangle r, const lib::Doc& d) {
    DrawRectangleRec({r.x, r.y, r.width, 44}, col::panel);
    DrawRectangleRec({r.x, r.y + 43, r.width, 1}, col::border);
    text(shortText(d.name, r.width - 90, 16, Weight::Bold), r.x + 20, r.y + 13, 16, col::text, Weight::Bold);
    if (homeButton(1581, {r.x + r.width - 52, r.y + 4, 36, 36}, Icon::OpenOutside, "Open in another program")) openInSystem(d.path);
    Rectangle a = {r.x + 20, r.y + 64, r.width - 40, r.height - 84};
    const Texture2D* t = d.kind == lib::DocKind::Picture ? picture(d.path, d.time) : nullptr;
    if (t) { drawInside(*t, a); return; }
    if (d.kind == lib::DocKind::Picture && !m_pictures[d.path].failed) return;  // next frame
    float cx = a.x + a.width / 2, cy = a.y + a.height / 2 - 70;
    icon(docIcon(d.kind), {cx - 32, cy, 64, 64}, col::text);
    textCentered(sizeText(d.size), {a.x, cy + 76, a.width, 20}, 15, col::subtle);
    if (button({cx - 75, cy + 106, 150, 30}, "Open", true)) openInSystem(d.path);
}

// ---------------------------------------------------------------------------------------------
// The note: layout

// Break the lines to the width, and find a place for every card. x and y count from the top of the note.
void App::layoutNote(float x, float w) {
    m_noteRows.clear();
    m_noteEmbeds.clear();
    const std::vector<note::Line>& lines = m_note.lines();
    float y = 0;
    for (int i = 0; i < (int)lines.size(); i++) {
        const note::Line& l = lines[i];
        if (note::isEmbed(l.kind)) {  // cards: two beside each other when there is room
            int per = w >= 520 ? 2 : 1;
            bool pair = per == 2 && i + 1 < (int)lines.size() && note::isEmbed(lines[i + 1].kind);
            float cw = per == 2 ? (w - 16) / 2 : w, ch = std::min(cw * 0.53f, 300.0f) + kEmbedCaption;
            y += 10;
            for (int k = 0; k < (pair ? 2 : 1); k++) {
                m_noteEmbeds[i + k] = {x + k * (cw + 16), y, cw, ch};
                m_noteRows.push_back({i + k, 0, 0, x + k * (cw + 16), y, ch, 17, false});
            }
            y += ch + 10;
            if (pair) i++;
            continue;
        }
        Look k = lookOf(l.kind);
        if (i > 0) y += k.before;
        if (l.kind == note::Kind::Text && l.text.empty()) k.height = 20;  // a gap, not a whole line
        float width = w - k.indent;
        int from = 0, n = (int)l.text.size();
        while (true) {
            float pen = 0;
            int at = from, space = -1;
            while (at < n) {
                float a = advance(l.text[at].cp, k.size, k.bold || (l.text[at].style & note::Bold));
                if (pen + a > width && at > from && l.text[at].cp != ' ') break;
                pen += a;
                if (l.text[at].cp == ' ') space = at;
                at++;
            }
            int to = at;
            if (at < n && space >= from) to = space + 1;  // break after the last space that fits
            m_noteRows.push_back({i, from, to, x + k.indent, y, k.height, k.size, k.bold});
            y += k.height;
            from = to;
            if (from >= n) break;
        }
    }
    m_noteH = y;
}

float App::noteCharX(const NoteRow& row, int ch) const {
    const note::Line& l = m_note.lines()[row.line];
    float x = row.x;
    for (int k = row.from; k < ch && k < row.to; k++) x += advance(l.text[k].cp, row.size, row.bold || (l.text[k].style & note::Bold));
    return x;
}

// The place in the text nearest to a point (in note coordinates)
note::Pos App::noteHit(Vector2 m) const {
    const NoteRow* best = nullptr;
    float bestD = 1e9f;
    for (const NoteRow& r : m_noteRows) {
        float d = m.y < r.y ? r.y - m.y : m.y > r.y + r.h ? m.y - r.y - r.h : 0;
        if (m_noteEmbeds.count(r.line)) {  // cards beside each other: the one under the mouse
            const Rectangle& e = m_noteEmbeds.at(r.line);
            d += (m.x < e.x ? e.x - m.x : m.x > e.x + e.width ? m.x - e.x - e.width : 0) * 0.01f;
        }
        if (d < bestD) { bestD = d; best = &r; }
    }
    if (!best) return {};
    const note::Line& l = m_note.lines()[best->line];
    float x = best->x;
    int ch = best->from;
    while (ch < best->to) {
        float a = advance(l.text[ch].cp, best->size, best->bold || (l.text[ch].style & note::Bold));
        if (m.x < x + a / 2) break;
        x += a;
        ch++;
    }
    if (ch == best->to && ch > best->from && ch < (int)l.text.size()) ch--;  // the end of a wrapped row belongs to the next one
    return {best->line, ch};
}

// ---------------------------------------------------------------------------------------------
// The note: keys

void App::noteKeys(bool ctrl, bool shift) {
    auto pressed = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
    auto go = [&](note::Pos p, bool keepX = false) {
        m_note.place(p, shift);
        if (!keepX) m_noteGoalX = -1;
        m_noteFollow = true;
    };
    std::string before = m_note.markdown();
    note::Pos c = m_note.caret();
    // which wrapped row is the caret on?
    int at = 0;
    for (int i = 0; i < (int)m_noteRows.size(); i++)
        if (m_noteRows[i].line == c.line && c.ch >= m_noteRows[i].from) at = i;
    auto vertical = [&](int dir, float dist) {
        if (m_noteRows.empty()) return;
        const NoteRow& r = m_noteRows[at];
        if (m_noteGoalX < 0) m_noteGoalX = noteCharX(r, c.ch);
        float y = dist > 0 ? r.y + r.h / 2 + dir * dist : 0;
        if (dist <= 0) {
            int next = at + dir;
            while (next >= 0 && next < (int)m_noteRows.size() && m_noteRows[next].y == r.y) next += dir;  // (cards beside each other)
            if (next < 0) { go({0, 0}, true); return; }
            if (next >= (int)m_noteRows.size()) { go({(int)m_note.lines().size() - 1, (int)m_note.lines().back().text.size()}, true); return; }
            y = m_noteRows[next].y + m_noteRows[next].h / 2;
        }
        go(noteHit({m_noteGoalX, y}), true);
    };
    if (IsKeyPressed(KEY_ESCAPE)) { m_noteFocus = false; return; }
    if (ctrl && IsKeyPressed(KEY_A)) m_note.selectAll();
    else if (ctrl && (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_X))) {
        if (m_note.selected()) {
            SetClipboardText(m_note.selectedText().c_str());
            if (IsKeyPressed(KEY_X)) m_note.erase(true, false);
        }
    } else if (ctrl && pressed(KEY_V)) {
        const char* s = GetClipboardText();
        if (s && *s) m_note.type(s);
    } else if (ctrl && pressed(KEY_Z)) { if (shift) m_note.redo(); else m_note.undo(); m_noteFollow = true; }
    else if (ctrl && pressed(KEY_Y)) { m_note.redo(); m_noteFollow = true; }
    else if (ctrl && IsKeyPressed(KEY_B)) m_note.toggleStyle(note::Bold);
    else if (ctrl && IsKeyPressed(KEY_I)) m_note.toggleStyle(note::Italic);
    if (pressed(KEY_LEFT)) go(!shift && !ctrl && m_note.selected() ? m_note.first() : m_note.left(c, ctrl));
    if (pressed(KEY_RIGHT)) go(!shift && !ctrl && m_note.selected() ? m_note.last() : m_note.right(c, ctrl));
    if (pressed(KEY_UP)) vertical(-1, 0);
    if (pressed(KEY_DOWN)) vertical(1, 0);
    if (pressed(KEY_PAGE_UP)) vertical(-1, 400);
    if (pressed(KEY_PAGE_DOWN)) vertical(1, 400);
    if (IsKeyPressed(KEY_HOME)) go(ctrl || m_noteRows.empty() ? note::Pos{0, 0} : note::Pos{c.line, m_noteRows[at].from});
    if (IsKeyPressed(KEY_END)) {
        int len = (int)m_note.lines()[c.line].text.size();
        if (ctrl || m_noteRows.empty()) go({(int)m_note.lines().size() - 1, (int)m_note.lines().back().text.size()});
        else go({c.line, m_noteRows[at].to >= len ? len : m_noteRows[at].to - 1});
    }
    if (pressed(KEY_BACKSPACE)) m_note.erase(false, ctrl);
    if (pressed(KEY_DELETE)) m_note.erase(true, ctrl);
    if (pressed(KEY_ENTER) || pressed(KEY_KP_ENTER)) m_note.enter();
    bool altGr = IsKeyDown(KEY_RIGHT_ALT);  // (Windows says Ctrl is down too: @ and [ on a Norwegian keyboard)
    if (!ctrl || altGr)
        for (int ch : m_chars) {
            if (ch < 32) continue;
            int n = 0;
            const char* s = CodepointToUTF8(ch, &n);
            m_note.type(std::string(s, n));
        }
    if (m_note.markdown() != before) noteEdited();
}

// ---------------------------------------------------------------------------------------------
// The note: drawing and mouse

void App::drawNoteEditor(Rectangle r, const lib::Project& p) {
    // ---- tools
    DrawRectangleRec({r.x, r.y, r.width, 44}, col::panel);
    DrawRectangleRec({r.x, r.y + 43, r.width, 1}, col::border);
    float bx = r.x + 20;
    auto edit = [&](const std::function<void()>& f) { f(); noteEdited(); m_noteFocus = true; m_focusField = -1; };
    auto letter = [&](int id, const char* s, const char* tip, bool on, int style) {
        Rectangle q = {bx, r.y + 4, 36, 36};
        bool h = hot(q);
        if (on) { DrawRectangleRec(q, col::accentSoft); DrawRectangleLinesEx(q, 1, col::accent); }
        else if (h) DrawRectangleRec(q, col::hover);
        Color c = on ? col::onAccent : col::text;
        if (style == 1) {  // I, leaning
            Vector2 o = {q.x + 16, q.y + 26};
            DrawLineEx({o.x + 5, o.y - 15}, {o.x + 1, o.y}, 2.2f, c);
            DrawLineEx({o.x + 1, o.y - 15}, {o.x + 9, o.y - 15}, 2, c);
            DrawLineEx({o.x - 3, o.y}, {o.x + 5, o.y}, 2, c);
        } else textCentered(s, q, 18, c, Weight::Bold);
        if (h) setTip(id, q, tip, nullptr);
        bx += 36;
        return clicked(q);
    };
    auto tool = [&](int id, Icon ic, const char* tip, bool on) { bx += 36; return homeButton(id, {bx - 36, r.y + 4, 36, 36}, ic, tip, on); };
    note::Kind kind = m_note.kindHere();
    bool head = kind == note::Kind::Heading || kind == note::Kind::Heading2;
    if (letter(1570, "H", "Heading\nAgain: a smaller one, then plain text", head, 0))
        edit([&] { m_note.setKind(head ? note::Kind::Heading2 : note::Kind::Heading); });  // (the same kind again is plain text)
    if (letter(1571, "B", "Bold  (Ctrl+B)", m_note.styleOn(note::Bold), 0)) edit([&] { m_note.toggleStyle(note::Bold); });
    if (letter(1572, "I", "Italic  (Ctrl+I)", m_note.styleOn(note::Italic), 1)) edit([&] { m_note.toggleStyle(note::Italic); });
    DrawRectangleRec({bx + 8, r.y + 9, 1, 26}, col::border);
    bx += 17;
    bool check = kind == note::Kind::Check || kind == note::Kind::Checked;
    if (tool(1573, Icon::Check, "Check list", check)) edit([&] { m_note.setKind(check ? kind : note::Kind::Check); });
    if (tool(1574, Icon::Bullets, "List with dots", kind == note::Kind::Bullet)) edit([&] { m_note.setKind(note::Kind::Bullet); });
    float menuY = r.y + 44;
    auto embed = [this](note::Kind k, const std::string& target) { m_note.embed(k, target); noteEdited(); m_noteFocus = true; };
    if (tool(1575, Icon::AddPicture, "Picture", false)) {
        clearActions();
        for (const lib::Doc& d : p.docs)
            if (d.kind == lib::DocKind::Picture && m_menuItems.size() < 18) addAction(Icon::Picture, shortText(d.name, 190, 13), [embed, n = d.name] { embed(note::Kind::Picture, n); });
        addAction(Icon::Open, "From this PC...", [this, project = p.name] {
            std::string f = openFileDialog("Pictures", "*");
            if (f.empty()) return;
            m_noteFocus = true;  // addFiles puts it into the note
            addFiles(project, {f});
        });
        openActions(bx - 36, menuY);
    }
    if (tool(1576, Icon::AddModel, "Model\nAlways shows the newest version", false)) {
        clearActions();
        for (const lib::Model& m : p.models)
            if (m_menuItems.size() < 20) addAction(Icon::Body, shortText(m.name, 190, 13), [embed, n = m.name] { embed(note::Kind::Model, n); });
        if (p.models.empty()) addAction(Icon::Body, "No models in this project", [] {}, false, "", false, "Save a model in this project first.");
        openActions(bx - 36, menuY);
    }
    if (tool(1577, Icon::AddDrawing, "Drawing\nAlways shows the newest version", false)) {
        clearActions();
        for (const lib::Model& m : p.models)
            if (m.drawing && m_menuItems.size() < 20) addAction(Icon::Drawing, shortText(m.name, 190, 13), [embed, n = m.name] { embed(note::Kind::Drawing, n); });
        if (m_menuItems.empty()) addAction(Icon::Drawing, "No drawings in this project", [] {}, false, "", false, "Make a drawing of a model in this project first (DRAWING workspace) and save it.");
        openActions(bx - 36, menuY);
    }
    std::string state = m_noteChanged >= 0 ? "..." : "Saved";
    text(state, r.x + r.width - 20 - textWidth(state, 15), r.y + 15, 15, quiet());

    // ---- the text
    Rectangle area = {r.x, r.y + 44, r.width, r.height - 44};
    float x = area.x + 40, w = std::min(area.width - 80, 920.0f);
    layoutNote(x, w);
    float contentH = m_noteH + 22 + 80;
    note::Pos caret = m_note.caret();
    const NoteRow* cr = nullptr;
    for (const NoteRow& q : m_noteRows) if (q.line == caret.line && caret.ch >= q.from) cr = &q;
    if (m_noteFollow && cr) {  // keep the caret in sight
        if (cr->y < m_noteScroll) m_noteScroll = std::max(0.0f, cr->y - 10);
        if (cr->y + cr->h + 40 > m_noteScroll + area.height) m_noteScroll = cr->y + cr->h + 40 - area.height;
    }
    m_noteFollow = false;
    pushClip(area);
    float top = area.y + 22 - scrollArea(area, m_noteScroll, contentH);
    Vector2 mouse = GetMousePosition(), at = {mouse.x, mouse.y - top};
    double blink = std::fmod(GetTime(), 1.0);
    note::Pos a = m_note.first(), b = m_note.last();
    const std::vector<note::Line>& lines = m_note.lines();
    int tick = -1;
    for (const NoteRow& q : m_noteRows) {
        float y = top + q.y;
        if (y + q.h < area.y || y > area.y + area.height) continue;
        const note::Line& l = lines[q.line];
        if (note::isEmbed(l.kind)) {
            Rectangle c = m_noteEmbeds[q.line];
            c.y += top;
            bool picked = m_noteFocus && ((m_note.selected() && !(note::Pos{q.line, 0} < a) && !(b < note::Pos{q.line, 0})) || caret.line == q.line);
            DrawRectangleRec(c, col::panel);
            Rectangle pic = {c.x + 1, c.y + 1, c.width - 2, c.height - kEmbedCaption - 1};
            Icon ic = l.kind == note::Kind::Picture ? Icon::Picture : l.kind == note::Kind::Drawing ? Icon::Drawing : Icon::Body;
            std::string name = l.target, sub = "not found";
            if (l.kind == note::Kind::Picture) {
                DrawRectangleRec(pic, col::bgBottom);
                for (const lib::Doc& d : p.docs)
                    if (lib::sameName(d.name, l.target)) {
                        sub = "";
                        if (const Texture2D* t = picture(d.path, d.time)) drawInside(*t, pic);
                    }
            } else if (const lib::Model* m = m_lib.modelNamed(l.target, p.name)) {
                if (l.kind == note::Kind::Drawing) {
                    const Preview& pv = preview(m->path, m->time);
                    DrawRectangleRec(pic, pv.drawing.id ? Color{252, 252, 250, 255} : col::bgBottom);
                    name += ", drawing";
                    sub = pv.ready && !pv.drawing.id ? "no drawing yet" : sheetText(m->path, m->time);
                    if (pv.drawing.id) drawInside(pv.drawing, pic);
                } else {
                    drawPreview(m->path, m->time, pic);
                    sub = "always the newest version";
                    if (int v = versionCount(m->path)) {
                        std::string s = "v" + std::to_string(v);
                        float vw = textWidth(s, 13, Weight::Bold) + 14;
                        DrawRectangleRec({c.x + c.width - vw - 1, c.y + 1, vw, 21}, col::strip);
                        text(s, c.x + c.width - vw + 6, c.y + 5, 13, col::text, Weight::Bold);
                    }
                }
            } else DrawRectangleRec(pic, col::bgBottom);
            float ty = c.y + c.height - kEmbedCaption + 10;
            icon(ic, {c.x + 10, ty - 1, 18, 18}, col::text);
            name = shortText(name, c.width - 50, 15, Weight::Bold);
            text(name, c.x + 36, ty, 15, col::text, Weight::Bold);
            float nw = textWidth(name, 15, Weight::Bold);
            if (c.width - 60 - nw > 40) text(shortText(sub, c.width - 60 - nw, 15), c.x + 46 + nw, ty, 15, col::subtle);
            DrawRectangleLinesEx(c, picked ? 2.0f : 1.0f, picked ? col::accent : col::border);
            continue;
        }
        bool done = l.kind == note::Kind::Checked;
        Look k = lookOf(l.kind);
        if (q.from == 0 && (l.kind == note::Kind::Check || done)) {
            Rectangle box = {q.x - 32, y + 2, 20, 20};
            bool h = hot(box);
            if (h) DrawRectangleRec(box, col::hover);
            DrawRectangleLinesEx(box, 2, h ? col::accent : col::text);
            if (done) {
                Color g = {52, 199, 89, 255};
                DrawLineEx({box.x + 4, box.y + 10}, {box.x + 9, box.y + 15}, 3, g);
                DrawLineEx({box.x + 8, box.y + 15.5f}, {box.x + 16, box.y + 5}, 3, g);
            }
            if (clicked(box)) tick = q.line;
        }
        if (q.from == 0 && l.kind == note::Kind::Bullet) DrawRectangleRec({q.x - 16, y + 9, 6, 6}, col::subtle);
        // the selection
        if (m_note.selected() && a.line <= q.line && b.line >= q.line) {
            int s0 = a.line == q.line ? std::clamp(a.ch, q.from, q.to) : q.from;
            int s1 = b.line == q.line ? std::clamp(b.ch, q.from, q.to) : q.to;
            float x0 = noteCharX(q, s0), x1 = noteCharX(q, s1);
            if (b.line > q.line && q.to == (int)l.text.size()) x1 += 6;  // the line break
            if (x1 > x0) DrawRectangleRec({x0, y - 1, x1 - x0, q.h - 1}, col::fieldSelect);
        }
        // the letters, a run of one style at a time
        Color c = done ? quiet() : k.bold ? col::text : l.kind == note::Kind::Text ? col::subtle : col::text;
        float pen = q.x, ty = y + (q.h - q.size) / 2 - 2;
        for (int i = q.from; i < q.to;) {
            int e = i;
            float run = 0;
            std::string s;
            while (e < q.to && l.text[e].style == l.text[i].style) {
                int n = 0;
                const char* u = CodepointToUTF8(l.text[e].cp, &n);
                s.append(u, n);
                run += advance(l.text[e].cp, q.size, q.bold || (l.text[e].style & note::Bold));
                e++;
            }
            bool bold = q.bold || (l.text[i].style & note::Bold), italic = l.text[i].style & note::Italic;
            if (italic) {  // lean the letters: x moves with the height above the baseline
                float base = ty + q.size * 0.8f, lean = 0.2f;
                float m[16] = {1, 0, 0, 0, -lean, 1, 0, 0, 0, 0, 1, 0, lean * base, 0, 0, 1};
                rlPushMatrix();
                rlMultMatrixf(m);
            }
            text(s, pen, ty, q.size, bold && !done ? col::text : c, bold ? Weight::Bold : Weight::Regular);
            if (italic) rlPopMatrix();
            pen += run;
            i = e;
        }
    }
    if (lines.size() == 1 && lines[0].text.empty() && lines[0].kind == note::Kind::Text && !m_noteFocus)
        text("Write here", x, top + 4, 17, quiet());
    if (m_noteFocus && m_focusField < 0 && cr && !note::isEmbed(lines[caret.line].kind) && blink < 0.55) {
        float cx = noteCharX(*cr, caret.ch), cy = top + cr->y + 2;
        DrawRectangleRec({std::round(cx), cy, 2, cr->h - 5}, col::text);
    }

    // ---- mouse
    if (tick >= 0) { m_note.toggleCheck(tick); m_noteChanged = GetTime(); }
    if (clicked(area)) {
        m_focusField = -1;
        m_noteFocus = true;
        m_noteGoalX = -1;
        note::Pos hit = noteHit(at);
        bool twice = GetTime() - m_lastClickAt < 0.4 && m_lastClickPath == "note";
        m_lastClickPath = "note";
        m_lastClickAt = GetTime();
        if (at.y > m_noteH + 6 && note::isEmbed(lines.back().kind)) {  // under a card at the end: room to write
            m_note.place({(int)lines.size() - 1, 0});
            m_note.enter();
            noteEdited();
        } else if (twice && m_noteEmbeds.count(hit.line)) {
            const note::Line& l = lines[hit.line];
            const lib::Model* m = m_lib.modelNamed(l.target, p.name);
            if (l.kind == note::Kind::Model && m) later([this, path = m->path] { openModel(path); });
            if (l.kind == note::Kind::Drawing && m) later([this, path = m->path] { openDrawingOf(path); });
            if (l.kind == note::Kind::Picture)
                for (const lib::Doc& d : p.docs) if (lib::sameName(d.name, l.target)) later([this, path = d.path] { openDoc(path); });
        } else if (twice) m_note.selectWord(hit);
        else {
            m_note.place(hit, IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
            m_noteDragging = true;
        }
    }
    if (m_noteDragging) {
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_noteDragging = false;
        else {
            m_note.place(noteHit(at), true);
            if (mouse.y < area.y + 10) m_noteScroll -= 8;
            if (mouse.y > area.y + area.height - 10) m_noteScroll += 8;
        }
    }
    popClip();
}
