// The Parameters window: named numbers, and every other number of the design with the name that formulas can use, like
// "Change Parameters" in Fusion. Also the names that pop up under a number box while a formula is typed.

#include "App.h"
#include "Parameters.h"
#include "Ui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

using namespace ui;

namespace {
constexpr int kParamCell = 980000, kNumberCell = 990000;  // field ids: 8 to a row
constexpr int kFindCell = 9800, kVariantCell = 9810;       // (9810 to 9849: the names of the variants)
constexpr float kRow = 26;

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// A number as it is written in a formula: all of its decimals, but no more than that
std::string exact(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", v);
    return text;
}

bool digitAt(const std::string& s, size_t i) { return i < s.size() && std::isdigit((unsigned char)s[i]); }
}  // namespace

// ---------------------------------------------------------------------------
// Typing formulas
// ---------------------------------------------------------------------------
bool App::keepTyped(const float* number) {
    if (!m_hasPendingExpr) return false;
    m_hasPendingExpr = false;
    std::string key;
    if (auto* slot = exprSlot(m_doc, number, key)) {
        if (m_pendingExpr.empty()) slot->erase(key);
        else (*slot)[key] = m_pendingExpr;
    }
    if (!m_pendingName.empty()) setNumberName(m_doc, number, m_pendingName);
    m_pendingName.clear();
    return true;
}

// A whole number in a dialog, which can have a formula too
bool App::panelCount(int id, const char* label, Feature& f, const char* key, int& value, int most) {
    ui::text(label, m_panelX, m_panelY + 4, 16, col::subtle);
    float tmp = (float)value;
    m_fieldFormulas = &f.exprs;
    m_fieldKey      = key;
    m_numbersShown.push_back({id, nullptr, f.exprs.count(key) ? f.exprs[key] : std::to_string(value)});
    const bool changed = numberField(id, {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24}, tmp);
    m_fieldFormulas = nullptr;
    m_panelY += kRowH;
    if (!changed) return false;
    if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
    value = std::clamp((int)std::lround(tmp), 1, most);
    if (m_hasPendingExpr) {
        if (m_pendingExpr.empty()) f.exprs.erase(key);
        else f.exprs[key] = m_pendingExpr;
        m_hasPendingExpr = false;
    }
    m_dirty = true;
    rebuild();
    return true;
}

// Looks at the word before the cursor and lists the names it could become
void App::formulaHelp(int id, Rectangle r) {
    const std::string& buf = m_fieldBuf;
    const size_t at = buf.size() - std::min<size_t>(m_caretBack, buf.size());
    size_t from = at;
    while (from > 0 && (std::isalnum((unsigned char)buf[from - 1]) || buf[from - 1] == '_' || ((unsigned char)buf[from - 1] >= 0x80 && !(from > 1 && (unsigned char)buf[from - 2] == 0xC2)))) from--;
    const std::string word = lower(buf.substr(from, at - from));
    size_t before = from;
    while (before > 0 && buf[before - 1] == ' ') before--;
    const bool same = m_help.field == id && m_help.frame == m_frame - 1;
    if (word.empty() || digitAt(word, 0) || (before > 0 && digitAt(buf, before - 1))) return;  // (after a number comes a unit)
    std::vector<std::pair<std::string, std::string>> first, rest;
    auto offer = [&](const std::string& name, const std::string& what) {
        const size_t p = lower(name).find(word);
        if (p != std::string::npos) (p == 0 ? first : rest).push_back({name, what});
    };
    for (const Param& p : m_doc.params)
        if (p.error.empty()) offer(p.name, fmt((float)(p.value / unitSize(p.unit))) + (p.unit == "none" ? "" : std::string(p.unit == "deg" ? "" : " ") + unitLabel(p.unit)));
    for (const NumberInfo& n : documentNumbers(m_doc)) {
        if (n.whole ? m_fieldFormulas && m_fieldKey == n.key && &m_doc.features[n.feature].exprs == m_fieldFormulas : ::numberAt(m_doc, n) == m_fieldTarget) continue;  // itself
        offer(n.name, fmt(n.value) + (n.kind == NumberKind::Length ? " mm" : n.kind == NumberKind::Angle ? "\xC2\xB0" : ""));
    }
    first.insert(first.end(), rest.begin(), rest.end());
    if (first.empty() || lower(first[0].first) == word) return;
    if (first.size() > 8) first.resize(8);
    m_help.list  = first;
    m_help.field = id;
    m_help.from  = from;
    m_help.frame = m_frame;
    if (!same) m_help.sel = -1;
    auto pressed = [](int key) { return IsKeyPressed(key) || IsKeyPressedRepeat(key); };
    const int n = (int)first.size();
    if (pressed(KEY_DOWN)) m_help.sel = (m_help.sel + 1) % n;
    if (pressed(KEY_UP)) m_help.sel = m_help.sel <= 0 ? n - 1 : m_help.sel - 1;
    m_help.sel = std::min(m_help.sel, n - 1);
    if (IsKeyPressed(KEY_TAB)) { takeHelp(std::max(0, m_help.sel)); m_help.took = m_frame; return; }
    float w = r.width;
    for (const auto& [name, what] : first) w = std::max(w, textWidth(name, 13) + textWidth(what, 12) + 34);
    const float h = n * 22.0f + 6 + 18;
    m_help.box = {std::max(4.0f, std::min(r.x, ui::screenW() - w - 4)), r.y + r.height + 2, w, h};
    if (m_help.box.y + h > ui::screenH() - 4) m_help.box.y = r.y - h - 2;
}

void App::takeHelp(int row) {
    if (row < 0 || row >= (int)m_help.list.size()) return;
    const size_t at = m_fieldBuf.size() - std::min<size_t>(m_caretBack, m_fieldBuf.size());
    if (m_help.from > at) return;
    m_fieldBuf = m_fieldBuf.substr(0, m_help.from) + m_help.list[row].first + m_fieldBuf.substr(at);
    m_fieldFresh = false;
    m_help.frame = m_help.sel = -1;
}

void App::drawFormulaHelp() {
    if (m_help.frame != m_frame || m_focusField != m_help.field) return;
    const Rectangle r = m_help.box;
    DrawRectangle((int)r.x + 2, (int)r.y + 3, (int)r.width, (int)r.height, col::shadow);
    DrawRectangleRec(r, col::dialog);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    for (size_t i = 0; i < m_help.list.size(); i++) {
        const Rectangle row = {r.x + 1, r.y + 3 + i * 22.0f, r.width - 2, 22};
        const bool on = (int)i == m_help.sel || CheckCollisionPointRec(GetMousePosition(), row);
        if (on) DrawRectangleRec(row, col::accentSoft);
        const auto& [name, what] = m_help.list[i];
        text(name, row.x + 8, row.y + 4, 13, on ? col::onAccent : col::text);
        text(what, row.x + row.width - textWidth(what, 12) - 8, row.y + 5, 12, on ? col::onAccent : col::subtle);
    }
    text("Tab takes the first one", r.x + 9, r.y + r.height - 18, 11, col::faint);
}

// While a formula waits for its next part ("20 + "), a click on a dimension in the sketch puts its name there.
std::string App::dimensionUnderMouse() {
    if (m_mode != Mode::Sketch || m_hoverRule < 0 || m_focusField < 0 || m_fieldFresh || m_caretBack > 0) return "";
    size_t end = m_fieldBuf.size();
    while (end > 0 && m_fieldBuf[end - 1] == ' ') end--;
    if (end > 0 && std::string("+-*/^(=;").find(m_fieldBuf[end - 1]) == std::string::npos) return "";
    const int at = m_doc.indexOf(m_sketchId);
    for (const NumberInfo& n : documentNumbers(m_doc))
        if (n.feature == at && n.rule == m_hoverRule && m_focusField != 900 + n.rule) return n.name;
    return "";
}

// ---------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------
void App::openParameters(int step) {
    if (m_mode == Mode::EditFeature) finishFeature(true);
    enterModel();
    m_mode = Mode::Parameters;
    m_paramsScroll = 0;
    m_paramsFind.clear();
    m_cell.id = -1;
    if (const Feature* f = m_doc.find(step)) {  // just that one
        m_paramsFind = f->name;
        m_paramsFolded[step] = false;
    }
}

// A box in the table. What is typed counts when the box is left: with Enter, Tab or a click somewhere else. Esc leaves it as it was.
bool App::paramCell(int id, Rectangle r, const std::string& value, std::string& typed, bool bad) {
    m_cells.push_back(id);
    if (m_cellNext == id) {
        m_cellNext   = -1;
        m_focusField = id;
        m_fieldBuf   = value;
        m_fieldFresh = true;
        m_focusFrame = m_frame;
        if (r.y < m_paramsRect.y + 90) m_paramsScroll -= m_paramsRect.y + 90 - r.y;
        if (const float low = m_paramsRect.y + m_paramsRect.height - 80; r.y > low) m_paramsScroll += r.y - low;
    }
    const bool left = m_cellLeft.id == id, was = m_cell.id == id || left;
    if (m_focusField == id || was || CheckCollisionPointRec(GetMousePosition(), r)) {
        std::string shown = m_focusField == id ? m_fieldBuf : value;
        textField(id, r, shown);
        if (m_focusField == id) {
            if (!was) { m_cellLeft = m_cell; m_cell = {id, value, value}; }  // (the one that was open may be drawn after this one)
            m_cell.text = m_fieldBuf;
            return false;
        }
        if (was) {
            auto& cell = left ? m_cellLeft : m_cell;
            typed = cell.text;
            cell.id = -1;
            return typed != cell.was && !IsKeyPressed(KEY_ESCAPE);
        }
        return false;
    }
    text(fit(value, r.width - 12, 14), r.x + 7, r.y + (r.height - 14) / 2 - 1, 14, bad ? col::error : col::text);  // quiet until it is used, like a table
    return false;
}

void App::drawParameters() {
    if (m_mode != Mode::Parameters) { m_paramsRect = {}; m_cell.id = -1; m_paramsDrag = false; return; }
    const Vector2 m = GetMousePosition();
    const bool press = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !m_menuClickTaken;
    const float room = ui::screenW() - kPanelLeft - 24, w = std::min(880.0f, room);
    const float most = ui::screenH() - kToolbarH - kStatusH - 24, h = std::clamp(m_paramsLong + 124, 250.0f, std::min(most, std::max(320.0f, most * 0.72f)));
    if (m_paramsAt.x < 0) m_paramsAt = {(float)kPanelLeft + 12, ui::screenH() - kStatusH - h - 12};
    if (m_paramsDrag) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_paramsAt = {m.x - m_paramsGrab.x, m.y - m_paramsGrab.y};
        else m_paramsDrag = false;
    }
    const Rectangle r = {std::clamp(m_paramsAt.x, 4.0f, std::max(4.0f, ui::screenW() - w - 4)), std::clamp(m_paramsAt.y, kToolbarH + 4.0f, std::max(kToolbarH + 4.0f, ui::screenH() - kStatusH - h - 4)), w, h};
    m_paramsRect = r;
    if (CheckCollisionPointRec(m, r)) m_mouseUsed = m_mouseUsed || press;
    if (IsKeyPressed(KEY_TAB) && m_cell.id >= 0 && m_help.took != m_frame && !(m_help.field == m_focusField && m_help.frame == m_frame - 1))
        if (const auto it = std::find(m_cellsWas.begin(), m_cellsWas.end(), m_cell.id); it != m_cellsWas.end()) {
            const size_t n = m_cellsWas.size(), at = it - m_cellsWas.begin();
            m_cellNext   = m_cellsWas[(IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? at + n - 1 : at + 1) % n];
            m_focusField = -1;
        }
    m_cells.clear();

    DrawRectangle((int)r.x + 3, (int)r.y + 4, (int)r.width, (int)r.height, col::shadow);
    DrawRectangleRec(r, col::dialog);
    DrawRectangleLinesEx(r, 1.0f, col::border);
    titleBar({r.x + 1, r.y + 1, r.width - 2, 26}, "Parameters");
    if (closeButton({r.x + r.width - 26, r.y + 3, 20, 22})) { enterModel(); return; }
    if (press && CheckCollisionPointRec(m, {r.x, r.y, r.width - 30, 26})) { m_paramsDrag = true; m_paramsGrab = {m.x - r.x, m.y - r.y}; }

    std::function<void()> commit, then;  // changes, when everything is drawn: what was typed, and then what was clicked
    std::string typed;

    // the tools over the table
    float x = r.x + 12, y = r.y + 36;
    const bool add = button({x, y, 130, 24}, "+ Parameter");
    const Rectangle find = {r.x + r.width - 212, y, 200, 24};
    if (paramCell(kFindCell, find, m_paramsFind, typed)) m_paramsFind = typed;
    if (m_focusField == kFindCell) m_paramsFind = m_fieldBuf;  // while typing
    else if (m_paramsFind.empty()) { DrawRectangleLinesEx(find, 1.0f, col::border); text("Find a name", find.x + 8, find.y + 5, 13, col::faint); }
    else DrawRectangleLinesEx(find, 1.0f, col::accent);
    const Rectangle only = {x + 146, y + 4, 16, 16};
    const Rectangle onlyAll = {only.x, y, 150, 24};
    tickBox(only, m_paramsOnlyFormulas, CheckCollisionPointRec(m, onlyAll));
    text("Only with a formula", only.x + 23, y + 5, 13, col::text);
    if (press && CheckCollisionPointRec(m, onlyAll)) m_paramsOnlyFormulas = !m_paramsOnlyFormulas;
    y += 32;

    // columns
    const float cw = r.width - 24, nameW = std::floor(cw * 0.24f), unitW = 58, exprW = std::floor(cw * 0.25f), valueW = 104, noteW = cw - nameW - unitW - exprW - valueW - 24;
    const float xUnit = x + nameW, xExpr = xUnit + unitW, xValue = xExpr + exprW, xNote = xValue + valueW, xDel = xNote + noteW;
    DrawRectangleRec({r.x + 1, y, r.width - 2, 22}, col::panelHeader);
    for (const auto& [cx, label] : {std::pair<float, const char*>{x, "Name"}, {xUnit, "Unit"}, {xExpr, "Number or formula"}, {xValue, "Value"}, {xNote, "Comment"}}) text(label, cx + 7, y + 4, 12, col::subtle, Weight::Bold);
    y += 23;

    const Rectangle table = {r.x + 1, y, r.width - 2, r.y + r.height - 48 - y};
    if (CheckCollisionPointRec(m, table)) m_paramsScroll -= GetMouseWheelMove() * 52;
    m_paramsScroll = std::clamp(m_paramsScroll, 0.0f, std::max(0.0f, m_paramsLong - table.height));
    clipPanel(table);
    const Vector2 mt = GetMousePosition();  // (somewhere else when the mouse isn't on the table)
    const float top = y;
    y -= m_paramsScroll;
    auto seen = [&](float at) { return at + kRow > table.y && at < table.y + table.height; };
    const std::string want = lower(m_paramsFind);
    auto fits = [&](const std::string& s) { return want.empty() || lower(s).find(want) != std::string::npos; };
    // a folding line over some rows
    auto heading = [&](const std::string& label, const std::string& more, bool folded, Icon ic, bool can) {
        const Rectangle row = {r.x + 1, y, r.width - 2, kRow};
        const bool hover = can && CheckCollisionPointRec(mt, row);
        DrawRectangleRec(row, hover ? col::hover : col::panel);
        const float ax = x + 2, ay = y + 9;
        if (can && folded) DrawTriangle({ax + 2, ay}, {ax + 2, ay + 9}, {ax + 7, ay + 4.5f}, col::text);
        else if (can) DrawTriangle({ax, ay + 2}, {ax + 4.5f, ay + 7}, {ax + 9, ay + 2}, col::text);
        icon(ic, {x + 15, y + 5, 16, 16}, col::subtle);
        text(label, x + 37, y + 6, 13, col::text, Weight::Bold);
        text(more, x + 45 + textWidth(label, 13, Weight::Bold), y + 7, 12, col::subtle);
        y += kRow;
        return hover && press;
    };
    auto line = [&] { DrawRectangle((int)r.x + 1, (int)(y + kRow - 1), (int)r.width - 2, 1, col::ribbonLine); };

    // ---- named numbers
    heading("Your parameters", m_doc.params.empty() ? "none yet. Make one, and use its name in any number box: width / 2" : std::to_string(m_doc.params.size()), false, Icon::Params, false);
    for (size_t i = 0; i < m_doc.params.size(); i++) {
        const Param p = m_doc.params[i];
        const int id = kParamCell + (int)i * 8;
        const bool plain = isPlainNumber(p.expr);
        if (!(fits(p.name) || fits(p.comment)) || (m_paramsOnlyFormulas && plain)) continue;
        if (!seen(y) && m_cell.id / 8 != id / 8 && m_cellNext / 8 != id / 8) { y += kRow; for (int c = 0; c < 3; c++) m_cells.push_back(id + c); continue; }
        if (!p.error.empty()) DrawRectangleRec({r.x + 1, y, r.width - 2, kRow - 1}, Fade(col::error, 0.16f));
        line();
        if (paramCell(id, {x, y + 1, nameW - 4, 24}, p.name, typed))
            commit = [this, i, typed] {
                if (typed == m_doc.params[i].name) return;
                if (!isValidName(typed)) { message("A name starts with a letter and has only letters, digits and _"); return; }
                if (nameTaken(m_doc, typed)) { message("Something else is called " + typed + " already"); return; }
                beginChange();
                const std::string old = m_doc.params[i].name;
                const bool alone = std::count_if(m_doc.params.begin(), m_doc.params.end(), [&](const Param& o) { return o.name == old; }) == 1;
                m_doc.params[i].name = typed;
                if (alone && isValidName(old)) renameInFormulas(m_doc, old, typed);
                m_dirty = true;
                rebuild();
            };
        std::vector<std::string> units;
        int now = 0;
        for (const UnitInfo& u : kUnits) { if (p.unit == u.id) now = (int)units.size(); units.push_back(u.label); }
        const Rectangle ur = {xUnit, y + 1, unitW - 4, 24};
        if (CheckCollisionPointRec(mt, ur) || (m_menuOpen == 98 && m_dropKey == std::to_string(m_featureId) + "unit" + std::to_string(i)) || (m_menuPick >= 8000 && m_menuPick < 8100)) {
            if (const int pick = dropAt(("unit" + std::to_string(i)).c_str(), ur, units, now); pick != now)
                then = [this, i, pick] {
                    beginChange();
                    m_doc.params[i].unit = kUnits[pick].id;  // the number stays, like in Fusion: 10 mm becomes 10 in
                    m_dirty = true;
                    rebuild();
                };
        } else text(units[now], xUnit + 8, y + 6, 13, col::subtle);
        const Rectangle er = {xExpr, y + 1, exprW - 4, 24};
        if (paramCell(id + 1, er, p.expr, typed, !p.error.empty()))
            commit = [this, i, typed] {
                beginChange();
                m_doc.params[i].expr = typed;
                m_dirty = true;
                rebuild();
                if (!m_doc.params[i].error.empty()) message(m_doc.params[i].name + ": " + m_doc.params[i].error);
            };
        if (m_focusField == id + 1 && !m_fieldFresh) { m_fieldTarget = nullptr; formulaHelp(id + 1, er); }
        const double size = unitSize(p.unit);
        const std::string value = exact(std::round(p.value / size * 1000) / 1000) + (p.unit == "none" ? "" : std::string(p.unit == "deg" ? "" : " ") + unitLabel(p.unit));
        if (!p.error.empty()) {
            text(fit(p.error, valueW + noteW - 12, 12), xValue + 7, y + 7, 12, col::error);
            if (CheckCollisionPointRec(mt, {xValue, y, valueW + noteW, kRow})) setTip(9850, {xValue, y, valueW, kRow}, p.name.c_str(), nullptr, p.error);
        } else {
            text(fit(value, valueW - 10, 13), xValue + 7, y + 5, 13, col::text);
            // a plain number has a slider: drag it and watch the part change
            const Rectangle bar = {xValue + 7, y + 21, valueW - 22, 2}, hit = {bar.x - 5, y + 2, bar.width + 10, kRow - 2};
            const double num = plain ? std::strtod(p.expr.c_str(), nullptr) : 0;
            const bool held = m_sliderParam == (int)i, over = plain && CheckCollisionPointRec(mt, hit);
            if (plain && (over || held)) {
                const float lo = held ? m_sliderLo : num >= 0 ? 0.0f : (float)(2 * num), hi = held ? m_sliderHi : num > 0 ? (float)(2 * num) : num < 0 ? 0.0f : 10.0f;
                const float t = hi > lo ? std::clamp((float)((num - lo) / (hi - lo)), 0.0f, 1.0f) : 0.5f;
                DrawRectangleRec(bar, col::border);
                DrawRectangleRec({bar.x, bar.y, bar.width * t, bar.height}, col::accent);
                DrawRectangleRec({bar.x + bar.width * t - 3, bar.y - 4, 6, 9}, held ? col::accent : col::text);
                if (over && !held) setTip(9851, hit, "Drag sideways", "The part follows while you drag.");
                if (over && press && !held) { m_sliderParam = (int)i; m_sliderLo = lo; m_sliderHi = hi; m_focusField = -1; beginChange(); }
                else if (held && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m_sliderParam = -1;
                else if (held) {
                    const double v0 = lo + std::clamp((m.x - bar.x) / bar.width, 0.0f, 1.0f) * (hi - lo);
                    // a tidy step: 1, 2 or 5 times a power of ten, about 1/100 of the range
                    const double raw = std::max(1e-6, (double)(hi - lo) / 100), p10 = std::pow(10.0, std::floor(std::log10(raw)));
                    const double step = raw / p10 < 2 ? p10 : raw / p10 < 5 ? 2 * p10 : 5 * p10, v = std::round(v0 / step) * step;
                    if (std::fabs(v - num) > step * 0.01) then = [this, i, v] { m_doc.params[i].expr = exact(v); m_dirty = true; rebuild(); };
                }
            }
            if (paramCell(id + 2, {xNote, y + 1, noteW - 4, 24}, p.comment, typed))
                commit = [this, i, typed] { beginChange(); m_doc.params[i].comment = typed; m_dirty = true; };
        }
        const Rectangle del = {xDel + 2, y + 4, 18, 18};
        const bool dh = CheckCollisionPointRec(mt, del);
        if (dh || CheckCollisionPointRec(mt, {r.x, y, r.width, kRow})) icon(Icon::Delete, del, dh ? col::error : col::subtle);
        if (dh) {
            const int uses = usesOf(m_doc, p.name);
            setTip(9852, del, "Delete", uses ? (std::to_string(uses) + (uses > 1 ? " formulas use" : " formula uses") + " it. They become plain numbers.").c_str() : nullptr);
            if (press)
                then = [this, i] {
                    beginChange();
                    const Document before = m_doc;
                    m_doc.params.erase(m_doc.params.begin() + i);
                    dropGoneNumbers(before, m_doc);
                    m_dirty = true;
                    rebuild();
                };
        }
        y += kRow;
    }

    // ---- the numbers of the design
    const std::vector<NumberInfo> numbers = documentNumbers(m_doc);
    size_t shownNumbers = 0;
    for (size_t from = 0; from < numbers.size();) {
        size_t end = from;
        while (end < numbers.size() && numbers[end].feature == numbers[from].feature) end++;
        const Feature& f = m_doc.features[numbers[from].feature];
        const bool whole = fits(f.name);
        std::vector<size_t> rows;
        for (size_t k = from; k < end; k++) if ((whole || fits(numbers[k].name) || fits(numbers[k].label)) && (!m_paramsOnlyFormulas || !numbers[k].expr.empty())) rows.push_back(k);
        from = end;
        if (rows.empty()) continue;
        if (!shownNumbers) heading("Numbers in the design", "", false, Icon::Dimension, false);
        shownNumbers += rows.size();
        const auto fold = m_paramsFolded.find(f.id);
        const bool folded = want.empty() && !m_paramsOnlyFormulas && (fold != m_paramsFolded.end() ? fold->second : numbers.size() > 40);
        const int fid = f.id;
        if (heading(f.name, std::to_string(rows.size()) + (f.suppressed ? ", switched off" : ""), folded, stepIcon(f), true)) then = [this, fid, folded] { m_paramsFolded[fid] = !folded; };
        if (folded) continue;
        for (size_t k : rows) {
            const NumberInfo& n = numbers[k];
            const int id = kNumberCell + (int)k * 8;
            if (!seen(y) && m_cell.id / 8 != id / 8 && m_cellNext / 8 != id / 8) { y += kRow; for (int c = 0; c < 2; c++) m_cells.push_back(id + c); continue; }
            line();
            const char* unit = n.kind == NumberKind::Length ? "mm" : n.kind == NumberKind::Angle ? "\xC2\xB0" : "none";
            if (paramCell(id, {x + 16, y + 1, nameW - 20, 24}, n.name, typed))
                commit = [this, n, typed] {
                    beginChange();
                    const std::string why = nameNumber(m_doc, n, typed);
                    if (!why.empty()) { takeBack(); message(why); return; }
                    m_dirty = true;
                    rebuild();
                };
            text(unit, xUnit + 8, y + 6, 13, col::faint);
            const Rectangle er = {xExpr, y + 1, exprW - 4, 24};
            if (n.measured) text("(measured)", xExpr + 7, y + 6, 13, col::faint);
            else if (paramCell(id + 1, er, n.expr.empty() ? exact(n.value) : n.expr, typed))
                commit = [this, n, typed] {
                    beginChange();
                    const std::string why = setNumber(m_doc, n, typed);
                    if (!why.empty()) { takeBack(); message("Can't use \"" + typed + "\": " + why); return; }
                    m_dirty = true;
                    rebuild();
                    if (!m_paramError.empty()) message(m_paramError);
                };
            if (m_focusField == id + 1 && !m_fieldFresh) { m_fieldTarget = ::numberAt(m_doc, n); formulaHelp(id + 1, er); m_fieldTarget = nullptr; }
            text(exact(std::round(n.value * 1000) / 1000) + (n.kind == NumberKind::Length ? " mm" : n.kind == NumberKind::Angle ? "\xC2\xB0" : ""), xValue + 7, y + 5, 13, n.expr.empty() ? col::text : col::accent);
            text(fit(n.label, noteW - 10, 13), xNote + 7, y + 6, 13, col::subtle);
            y += kRow;
        }
    }

    // ---- variants: each a named set of the parameters' values
    if (!m_doc.params.empty() && want.empty()) {
        const int cur = currentVariant(m_doc);
        heading("Variants", m_doc.variants.empty() ? "save the values as S, change them, save them as M: then switch with one click" : std::to_string(m_doc.variants.size()), false, Icon::PartsList, false);
        for (size_t i = 0; i < m_doc.variants.size() && i < 40; i++) {
            const Variant& v = m_doc.variants[i];
            const bool on = cur == (int)i;
            line();
            if (on) DrawRectangleRec({r.x + 1, y, 3, kRow - 1}, col::accent);
            if (paramCell(kVariantCell + (int)i, {x + 16, y + 1, nameW - 20, 24}, v.name, typed)) commit = [this, i, typed] { beginChange(); m_doc.variants[i].name = typed; m_dirty = true; };
            if (button({xUnit, y + 2, unitW - 4, 22}, on ? "On" : "Use", on)) then = [this, i] { switchVariant((int)i); };
            std::string sum;
            for (const Param& p : m_doc.params) if (auto it = v.values.find(p.name); it != v.values.end()) sum += (sum.empty() ? "" : ",  ") + p.name + " = " + it->second;
            text(fit(sum, exprW + valueW + noteW - 12, 13), xExpr + 7, y + 6, 13, col::subtle);
            const Rectangle del = {xDel + 2, y + 4, 18, 18};
            const bool dh = CheckCollisionPointRec(mt, del);
            icon(Icon::Delete, del, dh ? col::error : col::subtle);
            if (dh) setTip(9853, del, "Delete variant", nullptr);
            if (dh && press)
                then = [this, i] {
                    beginChange();
                    m_doc.variants.erase(m_doc.variants.begin() + i);
                    if (m_lastVariant >= (int)i) m_lastVariant--;
                    m_dirty = true;
                };
            y += kRow;
        }
    }
    m_paramsLong = y + m_paramsScroll - top;
    unclipPanel();
    if (m_paramsLong > table.height) {
        const float bh = table.height * table.height / m_paramsLong;
        DrawRectangleRec({table.x + table.width - 5, table.y + (table.height - bh) * m_paramsScroll / (m_paramsLong - table.height), 3, bh}, col::faint);
    }

    // ---- the buttons
    const float fy = r.y + r.height - 38;
    DrawLine((int)r.x + 1, (int)fy - 9, (int)(r.x + r.width - 1), (int)fy - 9, col::ribbonLine);
    float bx = x;
    if (!m_doc.params.empty()) {
        if (button({bx, fy, 130, 26}, "Save as variant"))
            then = [this] {
                beginChange();
                static const char* sizes[] = {"S", "M", "L", "XL"};
                const size_t n = m_doc.variants.size();
                const std::string name = n < 4 ? sizes[n] : "Variant " + std::to_string(n + 1);
                m_doc.variants.push_back(captureVariant(m_doc, name));
                m_lastVariant = (int)n;
                m_dirty = true;
                message("Saved the parameters as variant " + name + " (click its name to rename it)");
            };
        bx += 138;
        if (currentVariant(m_doc) < 0 && m_lastVariant >= 0 && m_lastVariant < (int)m_doc.variants.size()) {
            const std::string name = m_doc.variants[m_lastVariant].name, up = fit("Update " + name, 130, 14);
            if (button({bx, fy, 146, 26}, up.c_str())) then = [this, name] { beginChange(); m_doc.variants[m_lastVariant] = captureVariant(m_doc, name); m_dirty = true; };
            bx += 154;
        }
        if (m_doc.variants.size() > 1 && button({bx, fy, 170, 26}, "Export STL of each")) then = [this] { exportVariants(); };
    }
    if (!m_paramError.empty() && m_doc.params.empty()) text(fit(m_paramError, r.width - 240, 13), bx, fy + 6, 13, col::error);
    const bool done = button({r.x + r.width - 94, fy, 82, 26}, "Done");
    m_cellsWas = m_cells;
    m_cellLeft.id = -1;
    if (commit) commit();
    if (add) {
        beginChange();
        Param p;
        int n = (int)m_doc.params.size() + 1;
        while (nameTaken(m_doc, "p" + std::to_string(n))) n++;
        p.name = "p" + std::to_string(n);
        p.expr = "10";
        m_doc.params.push_back(p);
        m_dirty = true;
        rebuild();
        m_paramsFind.clear();
        m_cellNext = kParamCell + ((int)m_doc.params.size() - 1) * 8;
        m_paramsScroll = std::max(0.0f, (float)m_doc.params.size() * kRow - table.height + 2 * kRow);
        return;
    }
    if (then) then();
    if (done) enterModel();
}
