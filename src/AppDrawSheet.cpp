// DRAWING workspace: the settings of the sheet, its title block, and the templates new drawings can start from.

#include "App.h"
#include "AppFiles.h"
#include "Drawing.h"
#include "FileDialog.h"
#include "Library.h"
#include "Ui.h"

#include <algorithm>
#include <cmath>

using namespace ui;

void App::drawDwgSheetSettings(const dwg::Scene& sc) {
    const dwg::Layout& l = sc.l;
    DrawingSheet& sh = m_doc.drawing;
    // (panelChoice builds the part again, which a sheet does not need)
    auto choice = [&](const char* label, const std::vector<std::string>& names, int now) {
        int v = panelDrop(label, names, now);
        if (v == now) return -1;
        beginChange();
        m_dirty = true;
        return v;
    };
    auto onOff = [&](const char* label, bool& v) { if (bool now = v; panelCheck(label, now)) { beginChange(); v = now; m_dirty = true; } };
    {
        const float w = (m_panelW - 4) / 2;
        if (button({m_panelX, m_panelY, w, 24}, "Sheet", !m_dwgTitleTab)) m_dwgTitleTab = false;
        if (button({m_panelX + w + 4, m_panelY, w, 24}, "Title block", m_dwgTitleTab)) m_dwgTitleTab = true;
        m_panelY += 34;
    }
    if (m_dwgTitleTab) { drawDwgTitleSettings(sc); return; }
    dwgText(1810, "Name", sh.name, "Sheet" + std::to_string(m_doc.sheetAt + 1));
    std::vector<std::string> papers;
    for (int i = 0; i < dwg::kPaperCount; i++) papers.push_back(dwg::paperName(i));
    if (int v = choice("Paper", papers, sh.paper); v >= 0) { sh.paper = v; m_dwgZoom = 0; }
    if (int v = choice("Orientation", {"Landscape", "Portrait"}, sh.portrait); v >= 0) { sh.portrait = v == 1; m_dwgZoom = 0; }
    {
        text("Scale", m_panelX, m_panelY + 5, 13, col::subtle);
        float bx = m_panelX + m_panelW - kFieldW;
        int cur = 0;
        for (int i = 0; i < dwg::kScaleCount; i++)
            if (std::fabs(dwg::kScales[i] - l.scale) < 1e-6f) cur = i;
        if (button({bx, m_panelY, 26, 24}, "-", false, cur < dwg::kScaleCount - 1)) { beginChange(); sh.scaleIndex = cur + 1; m_dirty = true; }
        textCentered(dwg::scaleText(l.scale), {bx + 27, m_panelY, 46, 24}, 14, col::text, Weight::Bold);
        if (button({bx + 74, m_panelY, 26, 24}, "+", false, cur > 0)) { beginChange(); sh.scaleIndex = cur - 1; m_dirty = true; }
        if (button({bx + 104, m_panelY, 46, 24}, "Auto", sh.scaleIndex < 0)) { beginChange(); sh.scaleIndex = -1; m_dirty = true; }
        m_panelY += kRowH;
    }
    if (int v = choice("Projection", {"1st angle (ISO)", "3rd angle (US)"}, sh.projection); v >= 0) sh.projection = v;
    if (int v = choice("Units", {"mm", "inches", "mm [inches]", "inches [mm]"}, sh.units); v >= 0) sh.units = v;
    if (int v = choice("Decimals", {"Automatic", "0", "1", "2", "3", "4"}, sh.decimals + 1); v >= 0) sh.decimals = v - 1;
    onOff("Hidden lines", sh.hidden);
    onOff("Centre marks", sh.centreLines);
    onOff("Automatic dimensions", sh.autoDims);
    onOff("Sizes of turned parts", sh.turned);
    onOff("Full hole notes", sh.holeNotes);
    onOff("Views fill the sheet", sh.fill);
    onOff("Centre lines", sh.axes);
    if (int v = choice("Threads", {"Thin lines", "Every turn"}, sh.threads); v >= 0) sh.threads = v;
    onOff("Zones on the edge", sh.zones);
    bool moved = false;
    for (Vector2 m : sh.move) moved |= m.x != 0 || m.y != 0;
    if (moved && panelButton("Put views back in place")) {
        beginChange();
        for (Vector2& m : sh.move) m = {0, 0};
        m_dirty = true;
    }
    int hidden = 0;
    for (const DrawingDim& e : sh.autoEdits) hidden += e.hide;
    for (const DrawingBalloon& b : sh.balloons) hidden += b.hide;
    if (hidden && panelButton(("Show " + std::to_string(hidden) + " hidden again").c_str())) {
        beginChange();
        m_dirty = true;
        for (DrawingDim& e : sh.autoEdits) e.hide = false;
        sh.balloons.erase(std::remove_if(sh.balloons.begin(), sh.balloons.end(), [](const DrawingBalloon& b) { return b.hide; }), sh.balloons.end());
    }
}

void App::drawDwgTitleSettings(const dwg::Scene& sc) {
    DrawingSheet& sh = m_doc.drawing;
    auto section = [&](const char* t) {
        m_panelY += 6;
        text(t, m_panelX, m_panelY + 2, 12, col::subtle, Weight::Bold);
        m_panelY += 20;
    };
    if (const int v = panelDrop("Title block", {"Small", "Big"}, sh.titleStyle); v != sh.titleStyle) { beginChange(); sh.titleStyle = v; m_dirty = true; }
    dwgText(860, "Title", sh.title, drawingFileTitle());
    dwgText(861, "Part number", sh.partNo);
    dwgText(862, "Material", sh.material);
    dwgText(863, "Drawn by", sh.drawnBy);
    dwgText(864, "Date", sh.date, "today");
    {
        text("General tolerance", m_panelX, m_panelY + 5, 13, col::subtle);
        static const char* names[5] = {"Off", "f", "m", "c", "v"};
        float bx = m_panelX + m_panelW - kFieldW;
        for (int i = 0; i < 5; i++) {
            Rectangle b = {bx + i * 30.5f, m_panelY, 28, 24};
            if (button(b, names[i], sh.generalTol == i) && sh.generalTol != i) { beginChange(); sh.generalTol = i; m_dirty = true; }
            if (CheckCollisionPointRec(GetMousePosition(), b)) setTip(1850 + i, b, "General tolerance", "Goes in the title block and counts for every size\nwithout a tolerance of its own (ISO 2768-1):\nf fine, m medium, c coarse, v very coarse.");
        }
        m_panelY += kRowH;
    }
    if (sh.titleStyle) {
        dwgText(10205, "Checked by", sh.checkedBy);
        dwgText(10206, "Approved by", sh.approvedBy);
        dwgText(10207, "Company", sh.company);
        dwgText(10208, "Surface finish", sh.surface, "like Ra 3.2");
        const std::string weight = dwg::weightText(sh, sc.items, sc.model->bodies);
        dwgText(10209, "Weight", sh.weight, weight.empty() ? "needs a material" : weight);
        if (sh.logo.data.empty() ? panelButton("Add a logo...") : panelButton("Take the logo away")) {
            if (!sh.logo.data.empty()) { beginChange(); sh.logo = {}; m_dirty = true; }
            else dwgAddLogo();
        }
        // Boxes of one's own: the name on the left, what is in it on the right
        const int typing = m_focusField;
        for (int i = 0; i < (int)sh.fields.size(); i++)
            for (int k = 0; k < 2; k++) {
                std::string& value = k ? sh.fields[i].second : sh.fields[i].first;
                const float left = m_panelW - kFieldW - 8;
                const Rectangle r = {k ? m_panelX + m_panelW - kFieldW : m_panelX, m_panelY, k ? kFieldW : left, 24};
                std::string now = value;
                const int id = 10210 + i * 2 + k;
                if (textField(id, r, now)) {
                    if (!m_fieldUndoTaken) { beginChange(); m_fieldUndoTaken = true; }
                    m_dirty = true;
                    value = now;
                }
                m_dwgTexts.push_back({id, now});
                if (now.empty() && m_focusField != id) text(k ? "text" : "name", r.x + 6, r.y + 4, 13, col::faint);
                if (k) m_panelY += kRowH;
            }
        for (int i = 0; i < (int)sh.fields.size(); i++)  // one without a name goes away
            if (sh.fields[i].first.empty() && sh.fields[i].second.empty() && typing != 10210 + i * 2 && typing != 10211 + i * 2 && m_focusField != 10210 + i * 2 && m_focusField != 10211 + i * 2) {
                sh.fields.erase(sh.fields.begin() + i);
                break;
            }
        if (sh.fields.size() < 8 && panelButton("Add a box of your own")) {
            beginChange();
            sh.fields.push_back({"", ""});
            m_dirty = true;
            dwgFocus(10210 + ((int)sh.fields.size() - 1) * 2, "");
        }
    }

    section("TEMPLATES");
    dwg::Templates& t = dwgTemplates();
    auto save = [&] { if (!dwg::writeTemplates(files::path("drawing-templates.json"), t)) message("Could not save the templates"); };
    std::vector<std::string> names = {t.all.empty() ? "None saved yet" : "Choose..."};
    for (const auto& [name, look] : t.all) names.push_back(name);
    if (!t.all.empty()) {
        if (const int v = panelDrop("Use a template", names, 0); v > 0) {
            beginChange();
            if (applyLook(sh, t.all[names[v]])) { m_dwgTemplateName = names[v]; m_dirty = true; m_dwgZoom = 0; message("This sheet looks like \"" + names[v] + "\" now"); }
            else message("Could not read that template");
        }
        names[0] = "Plain";
        const auto at = std::find(names.begin() + 1, names.end(), t.start);
        const int now = at == names.end() ? 0 : (int)(at - names.begin());
        if (const int v = panelDrop("New drawings", names, now); v != now) { t.start = v ? names[v] : ""; save(); }
    }
    {
        text("Save as", m_panelX, m_panelY + 5, 13, col::subtle);
        textField(10230, {m_panelX + m_panelW - kFieldW, m_panelY, kFieldW, 24}, m_dwgTemplateName);
        m_dwgTexts.push_back({10230, m_dwgTemplateName});
        if (m_dwgTemplateName.empty() && m_focusField != 10230) text("name", m_panelX + m_panelW - kFieldW + 6, m_panelY + 4, 13, col::faint);
        m_panelY += kRowH;
    }
    const bool there = t.all.count(m_dwgTemplateName) > 0;
    if (panelButton(there ? "Save over this template" : "Save as a template", m_dwgTemplateName.empty() ? "Give it a name first." : "")) {
        t.all[m_dwgTemplateName] = sheetLook(sh);
        save();
        message("Saved: paper, units, title block and logo of this sheet");
    }
    if (there && panelButton("Delete this template")) {
        t.all.erase(m_dwgTemplateName);
        if (t.start == m_dwgTemplateName) t.start.clear();
        m_dwgTemplateName.clear();
        save();
    }
    panelText("A template keeps the paper, the units, the title block and the logo. The title, the material and what is on the sheet stay out of it.", col::subtle);
}

dwg::Templates& App::dwgTemplates() {
    if (!m_dwgTemplatesRead) { m_dwgTemplates = dwg::readTemplates(files::path("drawing-templates.json")); m_dwgTemplatesRead = true; }
    return m_dwgTemplates;
}

// The first drawing of a design begins like the template that was chosen for it
void App::dwgStartFromTemplate() {
    if (m_doc.hasDrawing()) return;
    const dwg::Templates& t = dwgTemplates();
    const auto it = t.all.find(t.start);
    if (it != t.all.end()) applyLook(m_doc.drawing, it->second);
}

void App::dwgAddLogo(const std::string& given) {
    DrawingPicture p;
    if (!dwgReadPicture(given, p)) return;
    beginChange();
    m_doc.drawing.logo = p;
    m_doc.drawing.titleStyle = 1;
    m_dirty = true;
}
