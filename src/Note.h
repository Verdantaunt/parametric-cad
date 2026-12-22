#pragma once
// A note in a project's documentation: lines of text with headings, lists, check boxes, bold and italic, and
// models, drawings and pictures shown in between. Saved as Markdown (.md), so any text editor can read it.
// This is the text and the editing; src/AppNotes.cpp draws it and handles the mouse.

#include <cstdint>
#include <string>
#include <vector>

namespace note {

enum class Kind { Text, Heading, Heading2, Bullet, Check, Checked, Model, Drawing, Picture };
inline bool isEmbed(Kind k) { return k >= Kind::Model; }

enum Style : uint8_t { Bold = 1, Italic = 2 };

struct Char {
    int     cp = 0;      // Unicode code point
    uint8_t style = 0;
    bool operator==(const Char& o) const { return cp == o.cp && style == o.style; }
};

struct Line {
    Kind kind = Kind::Text;
    std::vector<Char> text;
    std::string target;  // embeds: the name of the model, or the picture's file name
    bool operator==(const Line& o) const { return kind == o.kind && text == o.text && target == o.target; }
};

struct Pos {
    int line = 0, ch = 0;
    bool operator==(const Pos& o) const { return line == o.line && ch == o.ch; }
    bool operator<(const Pos& o) const { return line != o.line ? line < o.line : ch < o.ch; }
};

std::vector<Line> parse(const std::string& markdown);
std::string       write(const std::vector<Line>& lines);
std::string       toUtf8(const std::vector<Char>& text);
std::vector<int>  codepoints(const std::string& utf8);

class Editor {
public:
    explicit Editor(const std::string& markdown = "");
    std::string markdown() const { return write(m_lines); }
    const std::vector<Line>& lines() const { return m_lines; }

    Pos  caret() const { return m_caret; }
    Pos  anchor() const { return m_anchor; }
    bool selected() const { return !(m_caret == m_anchor); }
    Pos  first() const { return m_caret < m_anchor ? m_caret : m_anchor; }
    Pos  last() const { return m_caret < m_anchor ? m_anchor : m_caret; }
    void place(Pos p, bool select = false);  // move the caret; select = keep the other end of the selection
    void selectAll();
    void selectWord(Pos p);
    Pos  left(Pos p, bool word) const;
    Pos  right(Pos p, bool word) const;

    void        type(const std::string& utf8);  // typed or pasted, may hold line breaks
    void        enter();
    void        erase(bool forward, bool word);
    std::string selectedText() const;

    void setKind(Kind k);        // the lines of the selection; the same kind again turns them back to text
    void toggleStyle(Style s);   // the selection, or what is typed next
    bool styleOn(Style s) const;
    Kind kindHere() const { return m_lines[m_caret.line].kind; }
    void toggleCheck(int line);
    void embed(Kind k, const std::string& target);  // on a line of its own, below the caret

    void undo();
    void redo();
    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }

private:
    struct State { std::vector<Line> lines; Pos caret, anchor; };
    std::vector<Line>  m_lines;
    Pos                m_caret, m_anchor;
    uint8_t            m_typing = 0;       // style of what is typed next
    std::vector<State> m_undo, m_redo;
    int                m_lastEdit = 0;     // typing letters in a row is one undo step
    Pos                m_lastPos;

    void clampPos(Pos& p) const;
    void remember(int edit);
    void deleteSelection();
    void insertChars(const std::vector<int>& cps);
    void autoFormat();
    void pickUpStyle();
};

}  // namespace note
