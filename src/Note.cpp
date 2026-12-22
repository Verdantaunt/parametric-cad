// Notes: Markdown in and out, and editing (see Note.h).

#include "Note.h"

#include <algorithm>

namespace note {

std::vector<int> codepoints(const std::string& s) {
    std::vector<int> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (!n || i + n > s.size()) { out.push_back('?'); i++; continue; }  // not UTF-8
        int cp = n == 1 ? c : c & (0xFF >> (n + 1));
        bool ok = true;
        for (int k = 1; k < n; k++) {
            unsigned char d = (unsigned char)s[i + k];
            if ((d & 0xC0) != 0x80) ok = false;
            cp = (cp << 6) | (d & 0x3F);
        }
        if (!ok) { out.push_back('?'); i++; continue; }
        out.push_back(cp);
        i += n;
    }
    return out;
}

static void put(std::string& s, int cp) {
    if (cp < 0x80) s += (char)cp;
    else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
    else { s += (char)(0xF0 | (cp >> 18)); s += (char)(0x80 | ((cp >> 12) & 0x3F)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
}

std::string toUtf8(const std::vector<Char>& t) {
    std::string s;
    for (const Char& c : t) put(s, c.cp);
    return s;
}

// ---------------------------------------------------------------------------------------------
// Markdown

// Text with **bold** and *italic*; a backslash makes the next character plain.
static std::vector<Char> parseText(const std::string& s) {
    std::vector<int> cps = codepoints(s);
    std::vector<Char> out;
    uint8_t style = 0;
    // a star only means something if there is another one to end it
    auto closes = [&](size_t from, size_t stars) {
        for (size_t i = from; i < cps.size(); i++) {
            if (cps[i] == '\\') { i++; continue; }
            if (cps[i] != '*') continue;
            size_t n = 0;
            while (i + n < cps.size() && cps[i + n] == '*') n++;
            if (n >= stars) return true;
            i += n - 1;
        }
        return false;
    };
    for (size_t i = 0; i < cps.size(); i++) {
        if (cps[i] == '\\' && i + 1 < cps.size() && cps[i + 1] < 128 && !((cps[i + 1] | 32) >= 'a' && (cps[i + 1] | 32) <= 'z') && !(cps[i + 1] >= '0' && cps[i + 1] <= '9') && cps[i + 1] != ' ') {
            out.push_back({cps[++i], style});
            continue;
        }
        if (cps[i] == '*') {
            bool two = i + 1 < cps.size() && cps[i + 1] == '*';
            if (two && ((style & Bold) || closes(i + 2, 2))) { style ^= Bold; i++; continue; }
            if ((style & Italic) || closes(i + 1, 1)) { style ^= Italic; continue; }
        }
        out.push_back({cps[i], style});
    }
    return out;
}

static std::string writeText(const std::vector<Char>& t) {
    std::string s;
    uint8_t on = 0;
    auto change = [&](uint8_t to) {
        // the inner one (italic) closes before and opens after the outer one (bold)
        if ((on & Italic) && (!(to & Italic) || (on & Bold) != (to & Bold))) { s += '*'; on &= ~Italic; }
        if ((on & Bold) != (to & Bold)) { s += "**"; on ^= Bold; }
        if ((to & Italic) && !(on & Italic)) { s += '*'; on |= Italic; }
    };
    for (const Char& c : t) {
        change(c.style);
        if (c.cp == '*' || c.cp == '\\') s += '\\';
        put(s, c.cp);
    }
    change(0);
    return s;
}

std::vector<Line> parse(const std::string& md) {
    std::vector<Line> out;
    size_t at = 0;
    while (at < md.size()) {
        size_t end = md.find('\n', at);
        std::string s = md.substr(at, end == std::string::npos ? std::string::npos : end - at);
        at = end == std::string::npos ? md.size() : end + 1;
        if (!s.empty() && s.back() == '\r') s.pop_back();
        for (char& c : s) if (c == '\t') c = ' ';
        Line l;
        auto starts = [&](const char* p) { return s.rfind(p, 0) == 0; };
        auto ends = [&](const std::string& p) { return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0; };
        size_t skip = 0;
        if (starts("[[model:") && ends("]]")) { l.kind = Kind::Model; l.target = s.substr(8, s.size() - 10); }
        else if (starts("[[drawing:") && ends("]]")) { l.kind = Kind::Drawing; l.target = s.substr(10, s.size() - 12); }
        else if (starts("![](<") && ends(">)")) { l.kind = Kind::Picture; l.target = s.substr(5, s.size() - 7); }
        else if (starts("# ")) { l.kind = Kind::Heading; skip = 2; }
        else if (starts("## ")) { l.kind = Kind::Heading2; skip = 3; }
        else if (starts("- [ ] ") || s == "- [ ]") { l.kind = Kind::Check; skip = 6; }
        else if (starts("- [x] ") || starts("- [X] ") || s == "- [x]") { l.kind = Kind::Checked; skip = 6; }
        else if (starts("- ")) { l.kind = Kind::Bullet; skip = 2; }
        if (!isEmbed(l.kind) && skip <= s.size()) l.text = parseText(s.substr(skip));
        out.push_back(std::move(l));
    }
    if (out.empty()) out.push_back({});
    return out;
}

std::string write(const std::vector<Line>& lines) {
    std::string s;
    for (const Line& l : lines) {
        switch (l.kind) {
        case Kind::Model:    s += "[[model:" + l.target + "]]"; break;
        case Kind::Drawing:  s += "[[drawing:" + l.target + "]]"; break;
        case Kind::Picture:  s += "![](<" + l.target + ">)"; break;
        case Kind::Heading:  s += "# "; break;
        case Kind::Heading2: s += "## "; break;
        case Kind::Bullet:   s += "- "; break;
        case Kind::Check:    s += "- [ ] "; break;
        case Kind::Checked:  s += "- [x] "; break;
        case Kind::Text:
            // plain text that would read as something else
            if (!l.text.empty() && !l.text[0].style && (l.text[0].cp == '#' || l.text[0].cp == '-' || l.text[0].cp == '[' || l.text[0].cp == '!')) s += '\\';
            break;
        }
        if (!isEmbed(l.kind)) {
            std::vector<Char> t = l.text;
            // Markdown wants bold and italic to start and end at a letter, and a heading is bold as it is
            for (size_t i = 0; i < t.size(); i++) {
                if (l.kind == Kind::Heading || l.kind == Kind::Heading2) t[i].style &= ~Bold;
                if (t[i].cp != ' ') continue;
                size_t e = i;
                while (e < t.size() && t[e].cp == ' ') e++;
                t[i].style &= (i ? t[i - 1].style : 0) & (e < t.size() ? t[e].style : 0);
            }
            s += writeText(t);
        }
        s += '\n';
    }
    if (s == "\n") s.clear();
    return s;
}

// ---------------------------------------------------------------------------------------------
// Editing

enum { EditOther = 0, EditTyping = 1, EditErasing = 2 };

Editor::Editor(const std::string& md) : m_lines(parse(md)) {}

void Editor::clampPos(Pos& p) const {
    p.line = std::clamp(p.line, 0, (int)m_lines.size() - 1);
    p.ch = std::clamp(p.ch, 0, (int)m_lines[p.line].text.size());
}

void Editor::pickUpStyle() {
    const auto& t = m_lines[m_caret.line].text;
    m_typing = m_caret.ch > 0 ? t[m_caret.ch - 1].style : !t.empty() ? t[0].style : 0;
}

void Editor::place(Pos p, bool select) {
    clampPos(p);
    m_caret = p;
    if (!select) m_anchor = p;
    m_lastEdit = EditOther;
    pickUpStyle();
}

void Editor::selectAll() {
    m_anchor = {0, 0};
    m_caret = {(int)m_lines.size() - 1, (int)m_lines.back().text.size()};
    m_lastEdit = EditOther;
}

static bool wordChar(int c) { return c > 127 || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '_'; }

void Editor::selectWord(Pos p) {
    clampPos(p);
    const auto& t = m_lines[p.line].text;
    int a = p.ch, b = p.ch;
    while (a > 0 && wordChar(t[a - 1].cp)) a--;
    while (b < (int)t.size() && wordChar(t[b].cp)) b++;
    m_anchor = {p.line, a};
    m_caret = {p.line, b};
    m_lastEdit = EditOther;
}

Pos Editor::left(Pos p, bool word) const {
    if (p.ch == 0) return p.line > 0 ? Pos{p.line - 1, (int)m_lines[p.line - 1].text.size()} : p;
    const auto& t = m_lines[p.line].text;
    p.ch--;
    if (word) {
        while (p.ch > 0 && !wordChar(t[p.ch].cp)) p.ch--;
        while (p.ch > 0 && wordChar(t[p.ch - 1].cp)) p.ch--;
    }
    return p;
}

Pos Editor::right(Pos p, bool word) const {
    const auto& t = m_lines[p.line].text;
    int n = (int)t.size();
    if (p.ch >= n) return p.line + 1 < (int)m_lines.size() ? Pos{p.line + 1, 0} : p;
    p.ch++;
    if (word) {
        while (p.ch < n && wordChar(t[p.ch].cp)) p.ch++;
        while (p.ch < n && !wordChar(t[p.ch].cp)) p.ch++;
    }
    return p;
}

void Editor::remember(int edit) {
    if (edit == EditOther || edit != m_lastEdit || !(m_lastPos == m_caret)) {
        m_undo.push_back({m_lines, m_caret, m_anchor});
        if (m_undo.size() > 200) m_undo.erase(m_undo.begin());
    }
    m_redo.clear();
    m_lastEdit = edit;
}

void Editor::undo() {
    if (m_undo.empty()) return;
    m_redo.push_back({m_lines, m_caret, m_anchor});
    State s = m_undo.back();
    m_undo.pop_back();
    m_lines = s.lines; m_caret = s.caret; m_anchor = s.anchor;
    m_lastEdit = EditOther;
}

void Editor::redo() {
    if (m_redo.empty()) return;
    m_undo.push_back({m_lines, m_caret, m_anchor});
    State s = m_redo.back();
    m_redo.pop_back();
    m_lines = s.lines; m_caret = s.caret; m_anchor = s.anchor;
    m_lastEdit = EditOther;
}

void Editor::deleteSelection() {
    if (!selected()) return;
    Pos a = first(), b = last();
    if (a.line == b.line) {
        auto& t = m_lines[a.line].text;
        t.erase(t.begin() + a.ch, t.begin() + b.ch);
    } else {
        Line& la = m_lines[a.line];
        Line& lb = m_lines[b.line];
        if (isEmbed(la.kind)) {  // starts on a picture: it goes too
            la = lb;
            if (!isEmbed(la.kind)) la.text.erase(la.text.begin(), la.text.begin() + b.ch);
            else la = {};
        } else {
            la.text.erase(la.text.begin() + a.ch, la.text.end());
            if (!isEmbed(lb.kind)) la.text.insert(la.text.end(), lb.text.begin() + b.ch, lb.text.end());
        }
        m_lines.erase(m_lines.begin() + a.line + 1, m_lines.begin() + b.line + 1);
    }
    m_caret = m_anchor = a;
}

void Editor::insertChars(const std::vector<int>& cps) {
    if (isEmbed(m_lines[m_caret.line].kind)) {  // typing on a picture starts a line below it
        m_lines.insert(m_lines.begin() + m_caret.line + 1, Line{});
        m_caret = {m_caret.line + 1, 0};
    }
    std::vector<Char> in;
    for (int c : cps) in.push_back({c, m_typing});
    auto& t = m_lines[m_caret.line].text;
    t.insert(t.begin() + m_caret.ch, in.begin(), in.end());
    m_caret.ch += (int)in.size();
    m_anchor = m_caret;
}

// "# " at the start of a line makes a heading, "- " a list, "[] " a check box
void Editor::autoFormat() {
    Line& l = m_lines[m_caret.line];
    if (l.kind != Kind::Text && l.kind != Kind::Bullet) return;
    std::string head;
    for (int i = 0; i < m_caret.ch && i < 5; i++) head += l.text[i].cp < 128 ? (char)l.text[i].cp : '?';
    if ((int)head.size() != m_caret.ch) return;
    Kind k = l.kind;
    if (head == "[] " || head == "[ ] ") k = Kind::Check;
    else if (l.kind == Kind::Text && head == "# ") k = Kind::Heading;
    else if (l.kind == Kind::Text && head == "## ") k = Kind::Heading2;
    else if (l.kind == Kind::Text && (head == "- " || head == "* ")) k = Kind::Bullet;
    if (k == l.kind) return;
    m_undo.push_back({m_lines, m_caret, m_anchor});  // Ctrl+Z gives the typed characters back
    l.kind = k;
    l.text.erase(l.text.begin(), l.text.begin() + m_caret.ch);
    m_caret.ch = 0;
    m_anchor = m_caret;
}

void Editor::type(const std::string& s) {
    std::vector<int> cps = codepoints(s), run;
    if (cps.empty()) return;
    bool single = cps.size() == 1;
    uint8_t style = m_typing;
    remember(single && !selected() ? EditTyping : EditOther);
    deleteSelection();
    m_typing = style;
    for (int c : cps) {
        if (c == '\r') continue;
        if (c == '\n') {
            insertChars(run);
            run.clear();
            Line rest;
            auto& t = m_lines[m_caret.line].text;
            rest.text.assign(t.begin() + m_caret.ch, t.end());
            t.erase(t.begin() + m_caret.ch, t.end());
            m_lines.insert(m_lines.begin() + m_caret.line + 1, rest);
            m_caret = m_anchor = {m_caret.line + 1, 0};
        } else if (c == '\t') {
            run.push_back(' ');
        } else if (c >= 32 && c != 127) {
            run.push_back(c);
        }
    }
    if (!run.empty()) insertChars(run);
    if (single && cps[0] == ' ') autoFormat();
    m_lastPos = m_caret;
    if (!single) m_lastEdit = EditOther;
}

void Editor::enter() {
    remember(EditOther);
    deleteSelection();
    Line& l = m_lines[m_caret.line];
    bool list = l.kind == Kind::Bullet || l.kind == Kind::Check || l.kind == Kind::Checked;
    if (list && l.text.empty()) { l.kind = Kind::Text; return; }  // Enter on an empty item ends the list
    Line rest;
    if (list) rest.kind = l.kind == Kind::Bullet ? Kind::Bullet : Kind::Check;
    if (!isEmbed(l.kind)) {
        rest.text.assign(l.text.begin() + m_caret.ch, l.text.end());
        if (m_caret.ch == 0 && !l.text.empty()) {  // at the start: pushes the line down, a heading stays a heading
            rest.kind = l.kind;
            if (!list) l.kind = Kind::Text;
        }
        l.text.erase(l.text.begin() + m_caret.ch, l.text.end());
    }
    m_lines.insert(m_lines.begin() + m_caret.line + 1, rest);
    m_caret = m_anchor = {m_caret.line + 1, 0};
}

void Editor::erase(bool forward, bool word) {
    if (selected()) { remember(EditOther); deleteSelection(); return; }
    Line& l = m_lines[m_caret.line];
    if (isEmbed(l.kind)) {  // the picture itself
        remember(EditOther);
        l = {};
        return;
    }
    if (!forward && m_caret.ch == 0 && l.kind != Kind::Text) {  // back to plain text first
        remember(EditOther);
        l.kind = Kind::Text;
        return;
    }
    Pos to = forward ? right(m_caret, word) : left(m_caret, word);
    if (to == m_caret) return;
    if (to.line != m_caret.line && isEmbed(m_lines[to.line].kind)) {
        // next to a picture: an empty line goes away, otherwise the picture is picked (once more deletes it)
        if (l.text.empty() && m_lines.size() > 1) {
            remember(EditOther);
            m_lines.erase(m_lines.begin() + m_caret.line);
            if (forward) to.line--;
        }
        m_caret = m_anchor = to;
        m_lastEdit = EditOther;
        return;
    }
    remember(word || to.line != m_caret.line ? EditOther : EditErasing);
    m_anchor = to;
    deleteSelection();
    m_lastPos = m_caret;
}

std::string Editor::selectedText() const {
    std::string s;
    if (!selected()) return s;
    Pos a = first(), b = last();
    for (int i = a.line; i <= b.line; i++) {
        const auto& t = m_lines[i].text;
        int from = i == a.line ? a.ch : 0, to = i == b.line ? b.ch : (int)t.size();
        s += toUtf8(std::vector<Char>(t.begin() + from, t.begin() + to));
        if (i < b.line) s += '\n';
    }
    return s;
}

void Editor::setKind(Kind k) {
    remember(EditOther);
    bool all = true;
    for (int i = first().line; i <= last().line; i++) {
        Kind have = m_lines[i].kind;
        if (!isEmbed(have) && have != k && !(k == Kind::Check && have == Kind::Checked)) all = false;
    }
    for (int i = first().line; i <= last().line; i++)
        if (!isEmbed(m_lines[i].kind)) m_lines[i].kind = all ? Kind::Text : k;
}

bool Editor::styleOn(Style s) const {
    if (!selected()) return m_typing & s;
    bool any = false;
    for (int i = first().line; i <= last().line; i++)
        for (int c = i == first().line ? first().ch : 0; c < (i == last().line ? last().ch : (int)m_lines[i].text.size()); c++) {
            if (!(m_lines[i].text[c].style & s)) return false;
            any = true;
        }
    return any;
}

void Editor::toggleStyle(Style s) {
    if (!selected()) { m_typing ^= s; return; }
    bool on = styleOn(s);
    remember(EditOther);
    for (int i = first().line; i <= last().line; i++)
        for (int c = i == first().line ? first().ch : 0; c < (i == last().line ? last().ch : (int)m_lines[i].text.size()); c++) {
            uint8_t& st = m_lines[i].text[c].style;
            st = on ? st & ~s : st | s;
        }
}

void Editor::toggleCheck(int line) {
    if (line < 0 || line >= (int)m_lines.size()) return;
    Kind& k = m_lines[line].kind;
    if (k != Kind::Check && k != Kind::Checked) return;
    remember(EditOther);
    k = k == Kind::Check ? Kind::Checked : Kind::Check;
}

void Editor::embed(Kind k, const std::string& target) {
    remember(EditOther);
    m_anchor = m_caret;
    Line e;
    e.kind = k;
    e.target = target;
    Line& here = m_lines[m_caret.line];
    int at = m_caret.line;
    if (here.kind == Kind::Text && here.text.empty()) here = e;
    else m_lines.insert(m_lines.begin() + ++at, e);
    if (at + 1 == (int)m_lines.size()) m_lines.push_back({});  // somewhere to go on writing
    m_caret = m_anchor = {at + 1, 0};
}

}  // namespace note
