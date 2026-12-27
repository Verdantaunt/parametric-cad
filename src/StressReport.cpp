// The PDF report of a stress study, and of the vibration, buckling and heat studies (see StressStudy.h).
#include "StressStudy.h"
#include "Drawing.h"

#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace study {

namespace {

constexpr float kPageW = 210, kPageH = 297;  // mm
const Color kInk = {30, 32, 36, 255}, kGrey = {105, 110, 118, 255}, kRule = {190, 194, 200, 255};

// UTF-8 to the letters a standard PDF font has (others become '?')
std::string latin1(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        unsigned cp = c < 0x80 ? c : 0x3F;
        if (len == 2 && i + 1 < s.size()) cp = ((c & 0x1Fu) << 6) | ((unsigned char)s[i + 1] & 0x3Fu);
        out.push_back((char)(cp < 256 ? cp : '?'));
        i += len;
    }
    return out;
}
std::string escaped(const std::string& s) {
    std::string out;
    for (char ch : latin1(s)) {
        if (ch == '(' || ch == ')' || ch == '\\') out.push_back('\\');
        if ((unsigned char)ch >= 32) out.push_back(ch);
    }
    return out;
}

// Draws on the page in mm, y down from the top.
struct Page {
    std::ostringstream out;
    Page() { out.setf(std::ios::fixed); out.precision(3); }
    static float pt(float mm) { return mm * 72 / 25.4f; }
    void colour(Color c, const char* op) { out << c.r / 255.0f << " " << c.g / 255.0f << " " << c.b / 255.0f << " " << op << " "; }
    static float width(const std::string& s, float h, bool bold) { return dwg::helveticaWidth(s, h) * (bold ? 1.07f : 1.0f); }
    void text(const std::string& s, float x, float y, float h, Color c = kInk, bool bold = false, int align = 0) {
        if (align) x -= width(s, h, bold) * (align == 1 ? 0.5f : 1.0f);
        colour(c, "rg");
        out << "BT /F" << (bold ? 2 : 1) << " " << pt(h) << " Tf " << pt(x) << " " << pt(kPageH - y) << " Td (" << escaped(s) << ") Tj ET\n";
    }
    void rect(float x, float y, float w, float h, Color c) {
        colour(c, "rg");
        out << pt(x) << " " << pt(kPageH - y - h) << " " << pt(w) << " " << pt(h) << " re f\n";
    }
    void line(float x0, float y0, float x1, float y1, Color c, float w = 0.2f) {
        colour(c, "RG");
        out << pt(w) << " w " << pt(x0) << " " << pt(kPageH - y0) << " m " << pt(x1) << " " << pt(kPageH - y1) << " l S\n";
    }
    void image(const char* name, float x, float y, float w, float h) {
        out << "q " << pt(w) << " 0 0 " << pt(h) << " " << pt(x) << " " << pt(kPageH - y - h) << " cm /" << name << " Do Q\n";
    }
};

std::string shortened(std::string s, float h, float maxW) {
    if (dwg::helveticaWidth(s, h) <= maxW) return s;
    while (!s.empty() && dwg::helveticaWidth(s + "...", h) > maxW) {
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    return s + "...";
}

}  // namespace

namespace {

Color safetyInk(float sf) { return sf >= 2 ? Color{40, 145, 70, 255} : sf >= 1 ? Color{205, 110, 20, 255} : Color{200, 45, 40, 255}; }
constexpr float kLeft = 16, kWide = kPageW - 2 * kLeft, kGap = 6, kHalf = (kWide - kGap) / 2;
constexpr float kText = 3.5f, kSmall = 3.1f, kRow = 5.6f, kBottom = kPageH - 18;

// The pages, the pictures on them, and the things every page has.
struct Book {
    std::vector<Page> pages;
    std::vector<const Picture*> pics;
    std::string part, date;
    float y = 0;  // where the next thing goes

    Page& p() { return pages.back(); }
    void page(const std::string& title, const std::string& under = "") {
        pages.emplace_back();
        p().text(title, kLeft, 24, 6.4f, kInk, true);
        p().text(shortened(part, kText, 80), kLeft + kWide, 24, kText, kGrey, false, 2);
        p().line(kLeft, 28, kLeft + kWide, 28, kRule, 0.3f);
        y = 34;
        if (!under.empty()) { words(under, kLeft, kWide, kText, kGrey); y += 2; }
    }
    // Text broken over lines at `wide` mm.
    void words(const std::string& s, float x, float wide, float h, Color c = kInk) {
        std::istringstream in(s);
        std::string word, line;
        auto flush = [&] { p().text(line, x, y, h, c); y += h * 1.42f; };
        while (in >> word) {
            std::string longer = line.empty() ? word : line + " " + word;
            if (!line.empty() && Page::width(longer, h, false) > wide) { flush(); line = word; }
            else line = longer;
        }
        if (!line.empty()) flush();
    }
    void heading(const std::string& t, float x, float wide) {
        p().text(t, x, y, 4.2f, kInk, true);
        p().line(x, y + 1.8f, x + wide, y + 1.8f, kRule);
        y += 7;
    }
    // A picture in a thin frame, as wide as asked; the caption stands above it. Returns its height with the caption.
    float picture(const Picture& pic, float x, float top, float w, const std::string& caption) {
        const float h = pic.w > 0 ? w * pic.h / pic.w : w * 0.7f, py = top + 4.6f;
        p().text(shortened(caption, 3.4f, w), x, top + 3, 3.4f, kGrey);
        if (pic.w > 0) {
            size_t at = std::find(pics.begin(), pics.end(), &pic) - pics.begin();  // on two pages: one copy in the file
            if (at == pics.size()) pics.push_back(&pic);
            p().image(("Im" + std::to_string(at + 1)).c_str(), x, py, w, h);
        }
        p().line(x, py, x + w, py, kRule); p().line(x, py + h, x + w, py + h, kRule);
        p().line(x, py, x, py + h, kRule); p().line(x + w, py, x + w, py + h, kRule);
        for (size_t i = 0; i < pic.marks.size(); i++) {
            Vector2 m = pic.marks[i];
            if (m.x < 0 || m.x > 1 || m.y < 0 || m.y > 1) continue;
            const float mx = x + m.x * w, my = py + m.y * h;
            const float bx = std::clamp(mx + 5, x + 1, x + w - 6), by = std::clamp(my - 9, py + 1, py + h - 6);
            p().line(mx, my, bx + 2.5f, by + 2.5f, kInk, 0.3f);
            number((int)i + 1, bx, by);
        }
        return h + 4.6f;
    }
    void number(int n, float x, float top) {
        p().rect(x, top, 5, 5, kInk);
        p().text(std::to_string(n), x + 2.5f, top + 3.7f, 3.4f, WHITE, true, 1);
    }
    template <typename Fn>
    void scale(float x, float top, float w, Fn&& colour, const std::string& from, const std::string& mid, const std::string& to) {
        const int n = 72;
        for (int i = 0; i < n; i++) p().rect(x + w * i / n, top, w / n + 0.05f, 2.6f, colour((float)i / (n - 1)));
        p().text(from, x, top + 6, 3, kGrey);
        if (!mid.empty()) p().text(mid, x + w / 2, top + 6, 3, kGrey, false, 1);
        p().text(to, x + w, top + 6, 3, kGrey, false, 2);
    }
    // A table: the first column left, the others right-aligned at the given right edges.
    void row(const std::vector<std::string>& cells, const std::vector<float>& ends, float x, bool head = false, Color c = kInk, bool strong = false) {
        const float h = head ? kSmall : kText;
        for (size_t i = 0; i < cells.size(); i++) {
            if (i == 0) p().text(shortened(cells[0], h, ends[0]), x, y, h, head ? kGrey : kInk, strong && !head);
            else p().text(cells[i], x + ends[i], y, h, head ? kGrey : c, strong && !head, 2);
        }
        y += head ? 2 : kRow;
        if (head) { p().line(x, y, x + ends.back(), y, kRule); y += 4.6f; }
    }
    void room(float need, const std::string& title) { if (y + need > kBottom) page(title); }

    std::string file(const std::string& title);
};

std::string Book::file(const std::string& title) {
    std::ostringstream f;
    std::vector<size_t> offs;
    f << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    auto obj = [&](const std::string& body) {
        offs.push_back((size_t)f.tellp());
        f << offs.size() << " 0 obj\n" << body << "\nendobj\n";
    };
    // 1 catalog, 2 pages, 3-4 fonts, 5 what the pages use, then the pictures, then page + content in turn
    const size_t firstPage = 6 + pics.size();
    std::string kids, images;
    for (size_t i = 0; i < pages.size(); i++) kids += std::to_string(firstPage + i * 2) + " 0 R ";
    for (size_t i = 0; i < pics.size(); i++) images += "/Im" + std::to_string(i + 1) + " " + std::to_string(6 + i) + " 0 R ";
    obj("<< /Type /Catalog /Pages 2 0 R >>");
    obj("<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages.size()) + " >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
    obj("<< /Font << /F1 3 0 R /F2 4 0 R >> /XObject << " + images + ">> >>");
    for (const Picture* pic : pics) {
        std::string data = dwg::deflated(pic->rgb);
        obj("<< /Type /XObject /Subtype /Image /Width " + std::to_string(pic->w) + " /Height " + std::to_string(pic->h) +
            " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream");
    }
    char box[64];
    std::snprintf(box, sizeof box, "/MediaBox [0 0 %.2f %.2f]", Page::pt(kPageW), Page::pt(kPageH));
    for (size_t i = 0; i < pages.size(); i++) {
        pages[i].text("ParametricCAD, " + date, kLeft, kPageH - 10, 3, kGrey);
        pages[i].text("Page " + std::to_string(i + 1) + " of " + std::to_string(pages.size()), kLeft + kWide, kPageH - 10, 3, kGrey, false, 2);
        const std::string content = pages[i].out.str();
        obj(std::string("<< /Type /Page /Parent 2 0 R ") + box + " /Resources 5 0 R /Contents " + std::to_string(firstPage + i * 2 + 1) + " 0 R >>");
        obj("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
    }
    obj("<< /Title (" + escaped(title) + ") /Producer (ParametricCAD) >>");
    const size_t xref = (size_t)f.tellp();
    f << "xref\n0 " << offs.size() + 1 << "\n0000000000 65535 f \n";
    char line[32];
    for (size_t o : offs) {
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", o);
        f << line;
    }
    f << "trailer\n<< /Size " << offs.size() + 1 << " /Root 1 0 R /Info " << offs.size() << " 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    return f.str();
}

}  // namespace

namespace {

const Color kBlue = {40, 95, 165, 255};
constexpr float R2 = kLeft + kHalf + kGap;  // where the right half begins
constexpr float kApart = 0.2f;              // how far machines should stay from a speed the part shakes at

std::string degrees(float t) { return num3(std::fabs(t) < 0.05f ? 0.0f : t) + " \xC2\xB0""C"; }
std::string whole(float v) {  // a speed: 2540, 12 300 (never broken over two lines)
    char b[32];
    const float step = v >= 10000 ? 100.0f : v >= 100 ? 10.0f : 1.0f;
    const long n = std::lround(v / step) * (long)step;
    if (n >= 1000000) std::snprintf(b, sizeof b, "%ld\xC2\xA0%03ld\xC2\xA0%03ld", n / 1000000, n / 1000 % 1000, n % 1000);
    else if (n >= 10000) std::snprintf(b, sizeof b, "%ld\xC2\xA0%03ld", n / 1000, n % 1000);
    else std::snprintf(b, sizeof b, "%ld", n);
    return b;
}
std::string timesText(float f) { return f <= 0 || f >= 999 ? "never" : num3(f) + " x"; }  // a buckling factor

// One report being written: the sections that the kinds of study put together in their own way.
struct Writer {
    const Report& r;
    const StressStudy& s;
    const fea::Result& res;
    const fea::Material& mat;
    const bool many, printed, layered;
    const std::vector<float> size;
    Book b;
    char buf[320];

    Writer(const Report& r, const StressStudy& s, const fea::Result& res)
        : r(r), s(s), res(res), mat(fea::materials()[std::clamp(s.material, 0, (int)fea::materials().size() - 1)]), many(res.parts.size() > 1), printed(anyPrinted(res)),
          layered(res.layerYield > 0), size(amounts(s)) {
        b.part = r.part + (r.body.empty() ? "" : ", " + r.body);
        b.date = r.date;
    }

    static bool anyPrinted(const fea::Result& res) {
        for (const fea::PartAnswer& p : res.parts) if (fea::materials()[p.material].layer > 0) return true;
        return false;
    }
    std::vector<fea::Material> materialsNow() const {
        std::vector<fea::Material> out;
        for (const fea::PartAnswer& p : res.parts) out.push_back(fea::materials()[p.material]);
        return out;
    }
    std::string partText(int p) const { return res.parts[p].name + " (" + fea::materials()[res.parts[p].material].name + ")"; }

    // --- small things ---
    void stressScale(float x, float y, float w) {
        b.scale(x, y, w, [](float f) { return fea::stressColor(f, 1); }, "0", "Stress", num3(res.maxStress) + " MPa");
    }
    void bars(float x, float factor) {  // a bar for a safety factor, 0 to 5
        const float w = 50;
        b.p().rect(x, b.y - 2.9f, w * std::min(factor, 5.0f) / 5, 3.4f, safetyInk(factor));
        b.p().line(x + w * 2 / 5, b.y - 3.6f, x + w * 2 / 5, b.y + 1.2f, kGrey, 0.25f);
    }
    // The other materials that can be compared: a metal has no infill, so not beside a print that does.
    bool fair(const fea::Material& o) const { return o.layer > 0 || !printed || s.infill >= 99.9f; }
    template <typename Fn>
    void eachMaterial(Fn&& fn) {  // the plastics first
        for (int metal = 0; metal < 2; metal++)
            for (size_t m = 0; m < fea::materials().size(); m++) {
                const fea::Material& o = fea::materials()[m];
                if ((o.layer <= 0) == (metal == 1) && fair(o)) fn(m, o, std::string(o.name) + ((int)m == s.material ? "  (now)" : ""));
            }
    }
    std::string noMetals() const { return printed && s.infill < 99.9f ? " The metals are left out, as they are not printed with infill." : ""; }

    // --- the first page ---
    void front(const std::string& title) {
        b.pages.emplace_back();
        b.p().text(title, kLeft, 24, 8, kInk, true);
        b.p().text(r.date, kLeft + kWide, 24, 3.6f, kGrey, false, 2);
        b.p().text(shortened(b.part, 4.6f, kWide), kLeft, 31, 4.6f, kGrey);
        b.p().line(kLeft, 35, kLeft + kWide, 35, kRule, 0.3f);
    }
    // The answer in big letters, and what it means beside it.
    void answer(const std::string& what, const std::string& value, Color c, const std::string& verdict, const std::string& say) {
        const float x = kLeft + std::max(40.0f, 6 + Page::width(value, 10.5f, true) + 9);
        b.p().rect(kLeft, 40, 2, 17, c);
        b.p().text(what, kLeft + 6, 45, 3.6f, kGrey);
        b.p().text(value, kLeft + 6, 56, 10.5f, c, true);
        b.p().text(verdict, x, 45.5f, 5.4f, c, true);
        b.y = 51.5f;
        b.words(say, x, kLeft + kWide - x, 3.6f);
        b.y = std::max(b.y, 60.0f) + 3;
    }
    void figures(const std::vector<std::pair<std::string, std::string>>& cells) {
        const float w = kWide / cells.size();
        for (size_t i = 0; i < cells.size(); i++) {
            b.p().text(cells[i].first, kLeft + w * i, b.y, kSmall, kGrey);
            b.p().text(cells[i].second, kLeft + w * i, b.y + 6, 5, kInk, true);
        }
        b.y += 15;
    }
    void inShort(const std::vector<std::string>& points) {
        b.heading("In short", kLeft, kWide);
        for (const std::string& t : points) { b.p().rect(kLeft, b.y - 1.9f, 1.2f, 1.2f, kInk); b.words(t, kLeft + 4, kWide - 4, kText); b.y += 1; }
    }

    // --- what holds and what pushes ---
    void setup(const std::string& title, const std::string& caption) {
        b.page(title);
        b.picture(r.setupBack, R2, b.y, kHalf, "The same from behind");
        b.y += b.picture(r.setup, kLeft, b.y, kHalf, caption) + 8;
    }
    void held() {
    b.heading("Held", kLeft, kWide);
    {
        const std::vector<float> ends = {80, 104, 128, 152, kWide};
        b.row({"What", "Along X", "Along Y", "Up (Z)", "It holds back"}, ends, kLeft, true);
        auto n = [](float f) { return num3(std::fabs(f) < 5e-4f ? 0.0f : f); };
        for (size_t i = 0; i < s.holds.size() && i < res.reactions.size(); i++) {
            const Vector3 q = toUser(res.reactions[i]);
            const float up = i < res.lifted.size() ? res.lifted[i] : 0;
            b.row({holdText(s, (int)i) + (up > 0.005f ? ", " + std::to_string((int)std::lround(up * 100)) + "% lifts off" : ""), n(q.x), n(q.y), n(q.z), num3(Vector3Length(q)) + " N"}, ends, kLeft);
        }
        if (!res.screws.empty()) {
            b.y += 5;
            b.room(20 + kRow * res.screws.size(), "Screws");
            b.heading("Screws", kLeft, kWide);
            const std::vector<float> to = {80, 110, 140, kWide};
            b.row({"Screw", "Pulled by", "Sideways", "Thread is torn out at"}, to, kLeft, true);
            for (size_t i = 0; i < res.screws.size(); i++) {
                const fea::ScrewAnswer& q = res.screws[i];
                b.row({i < res.screwNames.size() ? res.screwNames[i] : "", num3(q.pull) + " N", num3(Vector3Length(q.side)) + " N", q.takes > 0 ? "about " + shortNum(q.takes) + " N" : "not known here"}, to, kLeft,
                      false, q.takes > 0 ? safetyInk(q.takes / std::max(1.0f, q.pull)) : kInk);
            }
            b.words("With the tightening counted in. Where the thread is torn out is a rough guess for a screw in plastic. The strength of the screw itself is not checked.", kLeft, kWide, kSmall, kGrey);
        }
    }
    }
    void heldOnly() {  // nothing pushes, so nothing is held back
        b.heading("Held", kLeft, kWide);
        for (size_t i = 0; i < s.holds.size(); i++) { b.p().text(shortened(holdText(s, (int)i), kText, kWide), kLeft, b.y, kText); b.y += kRow; }
    }
    void loads() {
    b.heading("Loads", kLeft, kWide);
    {
        const std::vector<float> ends = {80, 104, 126, 152, kWide};
        if (res.whole) {  // they can't be taken apart
            for (int i = 0; i < (int)s.loads.size(); i++) if (s.loads[i].amount != 0 || s.cases.empty()) { b.p().text(shortened(loadText(s, i), kText, kWide), kLeft, b.y, kText); b.y += kRow; }
            if (s.weight) { b.p().text("Own weight: pulls down", kLeft, b.y, kText); b.y += kRow; }
            b.words("All together, as what presses where depends on all of them. Twice the loads is not always twice the stress here.", kLeft, kWide, kSmall, kGrey);
            return;
        }
        b.row({"What", "Stress alone", "Moves", "Safe up to (2)", "Gives way at (1)"}, ends, kLeft, true);
        for (size_t i = 0; i < res.units.size(); i++) {
            const fea::Alone one = fea::loadAlone(res, (int)i, size[i]);
            const bool own = i >= s.loads.size();
            b.row({!own ? loadText(s, (int)i) : solvedName(s, (int)i) == "the heat" ? "The heat: makes it grow" : "Own weight: pulls down", num3(one.stress) + " MPa", num3(one.disp) + " mm", own ? "" : mostText(s, res, (int)i, 2), own ? "" : mostText(s, res, (int)i, 1)}, ends, kLeft);
        }
        b.y += 0.5f;
        b.words("The last two columns: how big that load may get while the others stay as they are.", kLeft, kWide, kSmall, kGrey);
    }
    }
    void caseTable() {
        if (s.cases.empty() || res.units.empty()) return;
        const std::vector<fea::Tried> tried = tryCases(s, res);
        const int worst = worstCase(tried);
        b.room(20 + kRow * tried.size(), "Load cases");
        b.heading("Load cases", kLeft, kWide);
        const std::vector<float> ends = {74, 100, 124, 148, kWide};
        b.row({"Case", "Stress", "Moves", "Safety factor", res.whole ? "" : "Mostly from"}, ends, kLeft, true);
        for (int c = 0; c < (int)tried.size(); c++)
            b.row({shortened(s.cases[c].name + (c == s.caseAt ? "  (this report)" : ""), kText, 58), num3(tried[c].stress) + " MPa", num3(tried[c].disp) + " mm", factorText(tried[c].safety),
                   tried[c].load >= 0 ? solvedName(s, tried[c].load) : ""}, ends, kLeft, false, safetyInk(tried[c].safety), c == worst);
        // what is in each of them
        b.y += 1;
        for (int c = 0; c < (int)tried.size(); c++) {
            const StressStudy q = openCase(s, c);
            std::string in;
            for (int l = 0; l < (int)q.loads.size(); l++)
                if (q.loads[l].amount != 0) in += (in.empty() ? "" : ", ") + loadName(q, l) + " " + shortNum(q.loads[l].amount) + " " + unitName(q.loads[l].kind);
            if (q.weight) in += in.empty() ? "own weight" : ", own weight";
            b.words(q.cases[c].name + ": " + (in.empty() ? "nothing" : in) + ".", kLeft, kWide, kSmall, kGrey);
        }
        b.y += 3;
    }
    void material() {
    b.room(45, "Material");
    b.heading("Material and print", kLeft, kWide);
    {
        auto pair = [&](const char* name, const std::string& value) { b.p().text(name, kLeft, b.y, kText, kGrey); b.p().text(value, kLeft + 48, b.y, kText); b.y += kRow; };
        std::snprintf(buf, sizeof buf, "%s, gives way at %.0f MPa, stiffness %.0f MPa, %.2f g/cm3", mat.name, mat.yield, mat.E, mat.density);
        if (!many) pair("Material", buf);
        else pair("Material", "each part has its own, see the list of parts");
        if (layered && many) pair("Layers", layerText(s.layers) + " in every printed part");
        else if (layered) {
            std::snprintf(buf, sizeof buf, "%s, the bond takes %.0f MPa (%.0f%%)", layerText(s.layers).c_str(), res.layerYield, mat.layer * 100);
            pair("Layers", buf);
        } else if (printed) pair("Layers", "not counted: as strong between the layers as along them");
        if (printed) {
            if (s.infill < 99.9f) std::snprintf(buf, sizeof buf, "%.0f%% infill inside %.2g mm walls", s.infill, s.walls);
            else std::snprintf(buf, sizeof buf, "solid all through");
            pair("Inside", buf);
        }
    }
    }

    // --- several parts: how each of them does, and what the joints have to hold ---
    void parts() {
        if (!many) return;
        b.page("The parts and their joints", res.whole ? "How each part does, and what they do to each other where they touch." : "Parts that touch are worked out as if they were glued to each other.");
        b.heading("Parts", kLeft, kWide);
        const bool strained = s.kind != 1;
        const std::vector<float> ends = {58, 82, 104, 132, 156, kWide};
        b.row({"Part", "Material", "Weight", strained ? "Stress" : "", strained ? "Takes" : "", strained ? "Safety factor" : ""}, ends, kLeft, true);
        std::string loose;
        for (const fea::PartAnswer& p : res.parts) {
            b.room(kRow * 2, "The parts and their joints");
            const std::string name = shortened(p.name, kText, 40), of = fea::materials()[p.material].name;
            if (!p.elements) {
                loose += (loose.empty() ? "" : ", ") + p.name + (p.gap >= 0 ? " (" + shortNum(p.gap) + " mm off)" : "");
                b.row({name, of, "left out"}, ends, kLeft, false, kGrey);
            } else if (strained) b.row({name, of, num3(p.mass) + " g", num3(p.maxStress) + " MPa", num3(p.yield) + " MPa", factorText(p.safety)}, ends, kLeft, false, safetyInk(p.safety));
            else b.row({name, of, num3(p.mass) + " g"}, ends, kLeft);
        }
        if (!loose.empty()) { b.y += 1; b.words("Left out, as they touch nothing that is held: " + loose + ".", kLeft, kWide, kText); }
        b.y += 5;
        if (res.joints.empty()) return;
        b.room(40, "Joints");
        b.heading("Joints", kLeft, kWide);
        const std::vector<float> to = strained ? std::vector<float>{74, 98, 122, 150, kWide} : std::vector<float>{74, 98};
        if (strained) b.row({"Between", "Size", "Carries", "Pulls apart", "Worst place"}, to, kLeft, true);
        else b.row({"Between", "Size"}, to, kLeft, true);
        std::vector<const fea::Joint*> hard;
        for (const fea::Joint& j : res.joints) hard.push_back(&j);
        std::stable_sort(hard.begin(), hard.end(), [](const fea::Joint* p, const fea::Joint* q) { return p->worst > q->worst; });
        for (const fea::Joint* j : hard) {
            b.room(kRow * 2, "Joints");
            const std::string name = shortened(jointName(res, *j), kText, 58);
            if (strained && j->how != fea::Meet::Glued)
                b.row({name + (j->how == fea::Meet::Leans ? " (leans)" : " (slides)"), num3(j->area) + " mm2", shortNum(Vector3Length(j->force)) + " N", std::to_string((int)std::lround(j->open * 100)) + "% open", num3(j->worst) + " MPa"}, to, kLeft);
            else if (strained) b.row({name, num3(j->area) + " mm2", shortNum(Vector3Length(j->force)) + " N", shortNum(j->pull) + " N", num3(j->worst) + " MPa"}, to, kLeft);
            else b.row({name, num3(j->area) + " mm2"}, to, kLeft);
        }
        if (strained)
            b.words("Carries: the whole force that goes through. Pulls apart: how hard the joint is pulled open, where it is pulled; screws have to hold at least this. "
                    "Worst place: the hardest pull and slide at one point, which glue has to take. At the edge of a joint between two materials that number has no real limit "
                    "and grows with smaller cubes, so use it to compare joints." + std::string(res.whole ? " For parts that lean or slide: how much of the joint has come apart, and the highest pressure." : ""), kLeft, kWide, kSmall, kGrey);
        b.y += 3;
    }

    // --- pages about stress ---
    void allRound() {
    b.page("Stress from all sides", "The same colours in all four pictures: blue is relaxed, red is the highest stress in the part.");
    {
        float h = 0;
        for (size_t i = 0; i < r.sides.size(); i++) {
            h = b.picture(r.sides[i].second, i % 2 ? R2 : kLeft, b.y, kHalf, r.sides[i].first);
            if (i % 2 || i + 1 == r.sides.size()) b.y += h + 5;
        }
        stressScale(kLeft, b.y, kWide);
        b.y += 14;
        // how much of the part works how hard
        b.heading("How much of the part works hard", kLeft, kWide);
        const std::vector<float> share = fea::useShares(res, {1, 2, 4});
        static const char* names[] = {"gives way (under 1)", "1 to 2", "2 to 4", "over 4"};
        const Color tint[] = {fea::safetyColor(1), fea::safetyColor(1.5f), fea::safetyColor(2.6f), fea::safetyColor(8)};
        float x = kLeft;
        for (int i = 0; i < 4; i++) { b.p().rect(x, b.y - 2, kWide * share[i], 7, tint[i]); x += kWide * share[i]; }
        b.y += 11;
        for (int i = 0; i < 4; i++) {
            const float cx = kLeft + kWide / 4 * i;
            b.p().rect(cx, b.y - 2.6f, 3, 3, tint[i]);
            std::snprintf(buf, sizeof buf, share[i] > 0 && share[i] < 0.001f ? "%s: under 0.1%%" : "%s: %.1f%%", names[i], share[i] * 100);
            b.p().text(buf, cx + 4.5f, b.y, kSmall);
        }
        b.y += 6;
        b.words("Shares of the material by safety factor. Where it is far over 4 there is plastic to save.", kLeft, kWide, kSmall, kGrey);
    }
    }
    void safetyAndMovement() {
    b.page("Safety and movement");
    {
        float h = b.picture(r.safety, kLeft, b.y, kHalf, "Safety factor");
        b.picture(r.layers.w > 0 ? r.layers : r.bent, R2, b.y, kHalf, r.layers.w > 0 ? "Pull between the layers" : "The bent shape");
        b.y += h + 3;
        b.scale(kLeft, b.y, kHalf, [](float f) { return fea::safetyColor(f * 8); }, "0: breaks", "4", "8 and up");
        if (r.layers.w > 0) b.scale(R2, b.y, kHalf, [](float f) { return fea::stressColor(f, 1); }, "0", "", num3(res.maxLayer) + " MPa");
        b.y += 13;
        h = b.picture(r.move, kLeft, b.y, kHalf, "How far it moves");
        if (r.bend < 1) std::snprintf(buf, sizeof buf, "The bent shape, drawn with %.0f%% of the movement", r.bend * 100);
        else std::snprintf(buf, sizeof buf, "The bent shape, drawn %s times bigger than it is", num3(r.bend).c_str());
        if (r.layers.w > 0) b.picture(r.bent, R2, b.y, kHalf, buf);
        b.y += h + 3;
        b.scale(kLeft, b.y, kHalf, [](float f) { return fea::stressColor(f, 1); }, "0", "", num3(res.maxDisp) + " mm");
        b.y += 14;
        b.heading("Movement", kLeft, kWide);
        Vector3 most = {0, 0, 0};
        for (size_t n = 0; n * 3 + 2 < res.nodeDisp.size(); n++) {
            const float* d = &res.nodeDisp[n * 3];
            if (std::fabs(d[0]) > std::fabs(most.x)) most.x = d[0];
            if (std::fabs(d[1]) > std::fabs(most.y)) most.y = d[1];
            if (std::fabs(d[2]) > std::fabs(most.z)) most.z = d[2];
        }
        most = toUser(most);
        const std::vector<float> ends = {60, 90, 120, 150, kWide};
        b.row({"", "Along X", "Along Y", "Up (Z)", "In all"}, ends, kLeft, true);
        b.row({"The most anywhere, mm", num3(most.x), num3(most.y), num3(most.z), num3(res.maxDisp)}, ends, kLeft);
    }
    }
    void inside() {
    if (!r.cuts.empty()) {
        b.page("Inside the part", "The part cut open through the weakest spot, in three directions. Same colours as before.");
        float h = 0;
        for (size_t i = 0; i < r.cuts.size(); i++) {
            h = b.picture(r.cuts[i].second, i % 2 ? R2 : kLeft, b.y, kHalf, r.cuts[i].first);
            if (i % 2 || i + 1 == r.cuts.size()) b.y += h + 5;
        }
        stressScale(kLeft, b.y, kWide);
        b.y += 12;
    }
    }
    void weakest() {
    if (r.cuts.empty() || b.y + 75 > kBottom) b.page("The weakest spots");
    else { b.y += 4; b.heading("The weakest spots", kLeft, kWide); }
    for (size_t i = 0; i < res.spots.size(); i++) {
        const fea::HotSpot& h = res.spots[i];
        b.room(78, "The weakest spots");
        const float top = b.y;
        float tall = 45;
        if (i < r.spots.size()) tall = b.picture(r.spots[i], kLeft, top, kHalf, "Spot " + std::to_string(i + 1) + ", close up");
        b.y = top + 8;
        b.number((int)i + 1, R2, b.y - 3.7f);
        b.p().text("Safety factor " + factorText(h.safety), R2 + 7.5f, b.y, 4.6f, safetyInk(h.safety), true);
        b.y += 8;
        auto pair = [&](const char* name, const std::string& value) { b.p().text(name, R2, b.y, kText, kGrey); b.p().text(value, R2 + kHalf, b.y, kText, kInk, false, 2); b.y += kRow; };
        const fea::PartAnswer& P = res.parts[h.part];
        if (many) pair("In", shortened(partText(h.part), kText, 60));
        pair("Stress", num3(h.stress) + " of " + num3(P.yield) + " MPa");
        if (P.layerYield > 0) pair("Pull between layers", num3(h.layer) + " of " + num3(P.layerYield) + " MPa");
        const Vector3 at = toUser(h.at);
        std::snprintf(buf, sizeof buf, "X %.1f, Y %.1f, Z %.1f mm", at.x, at.y, at.z);
        pair("Where", buf);
        if (res.units.size() > 1 && h.load >= 0) pair("Mostly from", solvedName(s, h.load));
        b.y += 1.5f;
        bool byHold = false;
        for (size_t n = 0; n < res.nodeAt.size() && !byHold; n++) byHold = res.nodeHeld[n] && Vector3Distance(res.nodeAt[n], h.at) < res.h * 2.6f;
        std::string say = h.byLayers ? "The layers let go first here. Print the part so that the pull runs along the layers, or make it thicker here."
                                     : "The material itself gives way first here. A rounded inside corner or more material here helps the most.";
        bool byJoint = false;
        for (const fea::Joint& j : res.joints)
            for (const fea::Joint::Bit& q : j.bits) byJoint |= Vector3Distance(res.nodeAt[q.a], h.at) < res.h * 1.6f;
        if (byJoint) say += " It is at a joint: the edge of one is sharp here, and glue or a rounded edge takes some of that away.";
        if (byHold) say += s.kind == 5 ? " It is close to where the part lands: a bigger rounding there helps, and the numbers are least certain." : " It is right beside a held face, where the numbers are least certain.";
        bool byPoint = false;
        auto close = [&](const std::vector<StressFace>& faces) { for (const StressFace& f : faces) byPoint |= f.spot > 0 && Vector3Distance(f.p, h.at) < f.spot / 2 + res.h * 2; };
        for (const StressHold& q : s.holds) close(q.faces);
        for (const StressLoad& q : s.loads) close(q.faces);
        if (byPoint) say += " It is right at a point you picked: the stress there depends a lot on how wide that point is.";
        b.words(say, R2, kHalf, kSmall, kGrey);
        b.y = std::max(b.y, top + tall) + 6;
    }
    }
    void otherWays() {
    b.page("Other ways to make it", "The same shape and the same " + std::string(s.kind == 5 ? "fall" : "loads") + ", worked out for other print directions" + (many ? "." : " and materials."));
    if (printed) {
        b.heading("Print direction", kLeft, kWide);
        const std::vector<float> ends = {84, 104};
        b.row({many ? "Every printed part" : "The part is printed", "Safety factor"}, ends, kLeft, true);
        for (int k = 1; k <= 3; k++) {
            const float q = fea::safetyStacked(res, layerDir(k), materialsNow());
            bars(kLeft + 112, q);
            b.row({layerText(k) + (k == s.layers ? "  (now)" : ""), factorText(q)}, ends, kLeft, false, safetyInk(q), k == s.layers);
        }
        b.y += 5;
    }
    if (many) {
        b.words("Other materials are not compared when several parts are tested: change one in the panel and look again.", kLeft, kWide, kText);
        return;
    }
    b.heading("Material", kLeft, kWide);
    {
        const std::vector<float> ends = {50, 72, 90, 104};
        b.row({"", "Moves", "Weight", "Safety"}, ends, kLeft, true);
        for (int metal = 0; metal < 2; metal++)
            for (size_t m = 0; m < fea::materials().size(); m++) {
                const fea::Material& o = fea::materials()[m];
                if ((o.layer <= 0) != (metal == 1)) continue;
                const float bond = o.layer > 0 && (layered || !printed) && s.layers ? o.yield * o.layer : 0;
                // in a fall a stiff or heavy material is hit harder: the stress follows the root of both
                const float hit = s.kind == 5 ? std::sqrt(o.E * o.density / (mat.E * mat.density)) : 1, bend = s.kind == 5 ? std::sqrt(mat.E * o.density / (o.E * mat.density)) : mat.E / o.E;
                const float q = fea::safetyWithLayers(res, layerDir(s.layers), o.yield / hit, bond / hit);
                bars(kLeft + 112, q);
                b.row({std::string(o.name) + ((int)m == s.material ? "  (now)" : ""), num3(res.maxDisp * bend) + " mm", num3(res.mass * o.density / mat.density) + " g", factorText(q)},
                      ends, kLeft, false, kInk, (int)m == s.material);
            }
        b.y += 1;
        b.words(std::string("Bars show the safety factor from 0 to 5, the thin line is at 2. The other materials are close estimates: ") + (s.kind == 5 ? "stiff and heavy ones are hit harder by the same fall." : "the same stress held up against their strength."), kLeft, kWide, kSmall, kGrey);
    }
    }
    void points() {
    if (!s.probes.empty()) {
        b.y += 5;
        b.room(20 + kRow * s.probes.size(), "Points");
        b.heading("Points", kLeft, kWide);
        const std::vector<float> ends = {70, 100, 130, kWide};
        b.row({"Where", "Stress", "Movement", "Safety factor"}, ends, kLeft, true);
        for (size_t i = 0; i < s.probes.size(); i++) {
            const fea::Sample q = fea::sampleAt(res, s.probes[i].p, s.probes[i].n);
            const Vector3 at = toUser(s.probes[i].p);
            std::snprintf(buf, sizeof buf, "%c: X %.1f, Y %.1f, Z %.1f", (char)('A' + i), at.x, at.y, at.z);
            b.row({buf, num3(q.stress) + " MPa", num3(Vector3Length(q.disp)) + " mm", factorText(q.safety)}, ends, kLeft);
        }
    }
    }
    void how(const std::string& worked, const std::string& counted) {
        b.y += 5;
        if (b.y + 48 > kBottom) b.page("How it was worked out");
        else b.heading("How it was worked out", kLeft, kWide);
        std::snprintf(buf, sizeof buf, many ? "The parts were filled with %d cubes of %s mm, and " : "The part was filled with %d cubes of %s mm, and ", res.elements, num3(res.h).c_str());
        b.words(buf + worked, kLeft, kWide, kText);
        b.y += 1;
        b.words(counted, kLeft, kWide, kText);
        b.y += 1;
        if (many && res.whole) {
            b.words("Parts closer than " + shortNum(s.join) + " mm touch. Glued ones never let go. The others only press on each other, with a friction of " + shortNum(s.grip) +
                    " where they lean. That holds for small movements: how far they slide along each other is not followed.", kLeft, kWide, kText);
            b.y += 1;
        } else if (many) {
            b.words("Parts closer than " + shortNum(s.join) + " mm are joined as if they were glued all over, and the glue never lets go. Other parts can move freely, even through each other.", kLeft, kWide, kText);
            b.y += 1;
        }
        if (printed && s.kind != 1) {
            b.words("The strengths are typical numbers from makers of filament. Your own printer, temperature and settings can be well off them, so aim for a safety factor of 2 or more.", kLeft, kWide, kText);
            b.y += 1;
        }
        b.words("This is an estimate and not a certified analysis. Do not use it where somebody can get hurt if the part breaks.", kLeft, kWide, kText);
    }

    // The ways of shaking or buckling, two pictures beside each other.
    void shapes(const std::vector<std::string>& captions) {
        float h = 0;
        for (size_t i = 0; i < r.shapes.size() && i < captions.size(); i++) {
            if (i % 2 == 0) b.room(62, "More shapes");
            h = b.picture(r.shapes[i], i % 2 ? R2 : kLeft, b.y, kHalf, captions[i]);
            if (i % 2 || i + 1 == r.shapes.size()) b.y += h + 4;
        }
    }
    void moveScale() { b.scale(kLeft, b.y, kWide, [](float f) { return fea::stressColor(f, 1); }, "stands still", "", "moves the most"); b.y += 13; }

    void stress();
    void vibration();
    void buckling();
    void heat();
    void drop();
};

void Writer::stress() {
    front("Stress study");
    const float sf = res.safety;
    const Color sc = safetyInk(sf);
    const std::string big = factorText(sf);
    b.p().rect(kLeft, 40, 2, 17, sc);
    b.p().text("Safety factor", kLeft + 6, 45, 3.6f, kGrey);
    b.p().text(big, kLeft + 6, 56, 10.5f, sc, true);
    std::string v = verdict(sf);
    v[0] = (char)(v[0] - 'a' + 'A');
    b.p().text(v, kLeft + 40, 45.5f, 5.4f, sc, true);
    if (sf >= 100) std::snprintf(buf, sizeof buf, "The part takes more than 100 times these loads before it gives way.");
    else if (sf >= 1) std::snprintf(buf, sizeof buf, "The part takes about %s times these loads before it gives way at the weakest spot.", big.c_str());
    else std::snprintf(buf, sizeof buf, "The weakest spot gives way at about %.0f%% of these loads.", sf * 100);
    b.p().text(buf, kLeft + 40, 51.5f, 3.6f);
    if (layered && !res.spots.empty())
        b.p().text(res.spots[0].byLayers ? "The layers come apart there before the plastic itself gives way." : "There the material itself gives way, not the bond between the layers.", kLeft + 40, 56.5f, 3.6f);
    b.y = 63;
    b.y += b.picture(r.stress, kLeft, b.y, kWide, "Stress, seen from the weakest spot. The numbers are the weakest spots, orange is what pushes.") + 3;
    stressScale(kLeft, b.y, kWide);
    b.y += 13;
    std::vector<std::pair<std::string, std::string>> cells = {{"Highest stress", num3(res.maxStress) + " MPa"}, {"Most movement", num3(res.maxDisp) + " mm"},
                                                              {many ? "Weight of the parts" : "Weight of the part", num3(res.mass) + " g"}};
    if (layered) cells.insert(cells.begin() + 1, {"Pull between layers", num3(res.maxLayer) + " MPa"});
    figures(cells);
    {
        std::vector<std::string> points;
        if (!res.spots.empty()) {
            const fea::HotSpot& h = res.spots[0];
            const Vector3 at = toUser(h.at);
            std::snprintf(buf, sizeof buf, "The weakest spot is at X %.1f, Y %.1f, Z %.1f (up) mm", at.x, at.y, at.z);
            points.push_back(std::string(buf) + (many ? ", in " + partText(h.part) : "") + (res.units.size() > 1 && h.load >= 0 ? ", mostly because of " + solvedName(s, h.load) + "." : "."));
        }
        if (!s.cases.empty()) {
            const std::vector<fea::Tried> tried = tryCases(s, res);
            const int worst = worstCase(tried);
            points.push_back("This report is about the load case " + s.cases[s.caseAt].name + (worst == s.caseAt ? ", the hardest of the " + std::to_string(tried.size()) + "."
                             : ". The hardest one is " + s.cases[worst].name + ", with a safety factor of " + factorText(tried[worst].safety) + "."));
        }
        if (s.loads.size() == 1 && !res.whole) points.push_back("It takes " + mostText(s, res, 0, 2) + " with a safety factor of 2, and gives way at about " + mostText(s, res, 0, 1) + ".");
        if (layered) {
            int best = 1;
            float bestSf = 0;
            for (int k = 1; k <= 3; k++) {
                float q = fea::safetyStacked(res, layerDir(k), materialsNow());
                if (q > bestSf * 1.03f) { bestSf = q; best = k; }
            }
            if (best != s.layers && bestSf > sf * 1.03f) points.push_back("Printed " + layerText(best) + " the safety factor would be " + factorText(bestSf) + " instead of " + big + ".");
            else points.push_back("It is printed the way that makes it strongest.");
        }
        if (!res.joints.empty()) {
            const fea::Joint* j = &res.joints[0];
            for (const fea::Joint& q : res.joints) if (q.worst > j->worst) j = &q;
            points.push_back("The joint that works hardest is " + jointName(res, *j) + ". It carries " + jointText(*j) + ".");
        }
        inShort(points);
    }
    setup("What holds and what pushes", "Blue: held still. Turquoise: slides. Orange: loads.");
    held();
    b.y += 5;
    loads();
    b.y += 5;
    caseTable();
    material();
    parts();
    allRound();
    safetyAndMovement();
    inside();
    weakest();
    otherWays();
    points();
    how("the movement of every cube corner was solved from the loads.",
        "Counted: springy material that goes back when the load is gone, and small movements. Not counted: bending for good, wear, heat, shocks, "
        "loads that come and go many times, and parts that buckle.");
}

// ---------------------------------------------------------------------------
// Vibration
// ---------------------------------------------------------------------------
void Writer::vibration() {
    const std::vector<fea::Mode>& modes = r.modes->modes;
    const float slow = modes[0].hz, calm = 60 * slow * (1 - kApart);
    // the speeds that are too close to one of the ways it shakes, put together where they overlap
    std::vector<Vector2> bad;
    for (const fea::Mode& m : modes) {
        const Vector2 q = {60 * m.hz * (1 - kApart), 60 * m.hz * (1 + kApart)};
        if (!bad.empty() && q.x <= bad.back().y) bad.back().y = std::max(bad.back().y, q.y);
        else bad.push_back(q);
    }
    front("Vibration study");
    answer("Slowest vibration", num3(slow) + " Hz", kBlue, "Shakes at " + whole(slow * 60) + " rpm",
           "Everything has speeds where it starts to shake by itself. A motor or fan that turns close to this one makes the part shake hard. Slower than " + whole(calm) + " rpm is calm.");
    b.y += b.picture(r.shapes.empty() ? r.setup : r.shapes[0], kLeft, b.y, kWide, "How it shakes at " + num3(slow) + " Hz, drawn much bigger than it is") + 3;
    moveScale();
    figures({{"Slowest", num3(slow) + " Hz"}, {"As turns", whole(slow * 60) + " rpm"}, {"It", swayText(modes[0])}, {many ? "Weight of the parts" : "Weight of the part", num3(res.mass) + " g"}});

    b.heading("Speeds to stay away from", kLeft, kWide);
    const float top = bad.back().y * 1.03f;
    b.p().rect(kLeft, b.y - 2, kWide, 7, {120, 190, 135, 255});
    for (const Vector2& q : bad) b.p().rect(kLeft + kWide * q.x / top, b.y - 2, std::max(0.7f, kWide * (q.y - q.x) / top), 7, {215, 80, 70, 255});
    b.y += 9.5f;
    b.p().text("0", kLeft, b.y, kSmall, kGrey);
    b.p().text("green is calm, red is too close", kLeft + kWide / 2, b.y, kSmall, kGrey, false, 1);
    b.p().text(whole(top) + " rpm", kLeft + kWide, b.y, kSmall, kGrey, false, 2);
    b.y += 6;
    std::string gaps = "Calm: under " + whole(bad[0].x) + " rpm";
    for (size_t i = 1; i < bad.size(); i++) if (bad[i].x > bad[i - 1].y * 1.02f) gaps += ", " + whole(bad[i - 1].y) + " to " + whole(bad[i].x) + " rpm";
    b.words(gaps + ". Faster than " + whole(bad.back().y) + " rpm was not looked at.", kLeft, kWide, kText);

    b.page("The ways it shakes", "From the slowest up. Stay 20% away from each of them. The shapes are drawn much bigger than they are.");
    {
        const std::vector<float> ends = {8, 36, 64, 104, 126, 150, kWide};
        b.row({"", "Speed", "Turns", "Stay away from", "Along X", "Along Y", "Up (Z)"}, ends, kLeft, true);
        auto share = [&](float f) { std::snprintf(buf, sizeof buf, "%.0f%%", f * 100); return std::string(buf); };
        for (size_t i = 0; i < modes.size(); i++) {
            const float rpm = modes[i].hz * 60;
            b.row({std::to_string(i + 1), num3(modes[i].hz) + " Hz", whole(rpm) + " rpm", whole(rpm * (1 - kApart)) + " - " + whole(rpm * (1 + kApart)) + " rpm",
                   share(modes[i].share[0]), share(modes[i].share[2]), share(modes[i].share[1])}, ends, kLeft);
        }
        b.words("The last three columns: how much of the part's weight swings that way. Little in all three means that it twists or ripples.", kLeft, kWide, kSmall, kGrey);
        b.y += 3;
    }
    std::vector<std::string> captions;
    for (size_t i = 0; i < modes.size(); i++) captions.push_back(std::to_string(i + 1) + ": " + num3(modes[i].hz) + " Hz, " + swayText(modes[i]));
    shapes(captions);

    setup(many ? "What holds" : "What holds, and other materials", "Blue: held still. Turquoise: slides.");
    heldOnly();
    b.y += 5;
    material();
    b.y += 5;
    if (many) parts();
    else {
        b.room(75 + kRow * fea::materials().size(), "Other materials");  // with how it was worked out below it
        b.heading("The slowest vibration in other materials", kLeft, kWide);
        {
            // the same shape: the speed follows the root of stiffness over weight
            auto speed = [&](const fea::Material& o) { return slow * std::sqrt(o.E / o.density / (mat.E / mat.density)); };
            float most = 0;
            eachMaterial([&](size_t, const fea::Material& o, const std::string&) { most = std::max(most, speed(o)); });
            const std::vector<float> ends = {50, 76, 104};
            b.row({"", "Speed", "Turns"}, ends, kLeft, true);
            eachMaterial([&](size_t m, const fea::Material& o, const std::string& name) {
                b.p().rect(kLeft + 112, b.y - 2.9f, 50 * speed(o) / most, 3.4f, kBlue);
                b.row({name, num3(speed(o)) + " Hz", whole(speed(o) * 60) + " rpm"}, ends, kLeft, false, kInk, (int)m == s.material);
            });
            b.y += 1;
            b.words("Higher is usually better, as the part then stays calm up to a higher speed. Thicker or shorter does more than another material: a leg that is twice as thick shakes about twice as fast." + noMetals(),
                    kLeft, kWide, kSmall, kGrey);
        }
    }
    how("the slowest ways it can shake were worked out from its own weight and stiffness.",
        "Counted: the part as it is held here. Not counted: the loads, the weight of things that are screwed on (they make the real speeds lower), how hard it shakes, and how fast it calms down.");
}

// ---------------------------------------------------------------------------
// Buckling
// ---------------------------------------------------------------------------
void Writer::buckling() {
    const std::vector<fea::Buckle>& modes = r.buckles->modes;
    const float f = modes.empty() ? 0 : modes[0].factor, sf = res.safety;
    const bool never = f <= 0 || f >= 999, first = !never && f < sf;
    const Color c = never || f >= 3 ? safetyInk(9) : safetyInk(f < 1 ? 0.0f : 1.0f);
    front("Buckling study");
    answer("Buckles at", never ? "never" : f < 10 ? (std::snprintf(buf, sizeof buf, "%.2f x", f), buf) : whole(f) + " x", c,
           never ? "Not slender enough to buckle" : f < 1 ? "It buckles now" : f < 3 ? "Close: aim for 3 or more" : "Holds",
           never ? "Nothing in the part is pressed so hard along its length that it would jump out to the side."
                 : "A thin leg or plate that is pressed together jumps out to the side. Here that happens at " + num3(f) + " times these loads.");
    if (!never && !r.shapes.empty()) {
        b.y += b.picture(r.shapes[0], kLeft, b.y, kWide, "How it gives way, drawn much bigger than it is") + 3;
        moveScale();
    } else {
        b.y += b.picture(r.stress, kLeft, b.y, kWide, "Stress. The numbers are the weakest spots, orange is what pushes.") + 3;
        stressScale(kLeft, b.y, kWide);
        b.y += 13;
    }
    figures({{"Buckles at", timesText(never ? 0 : f)}, {"The material gives way at", factorText(sf) + " x"}, {"Highest stress", num3(res.maxStress) + " MPa"}, {many ? "Weight of the parts" : "Weight of the part", num3(res.mass) + " g"}});
    {
        std::vector<std::string> say;
        say.push_back(first ? "It buckles before the material gives way, so buckling decides how much the part takes."
                            : "The material gives way before the part buckles, so the ordinary stress study decides how much it takes.");
        if (!never && s.loads.size() == 1 && !anyWeight(s)) {
            const std::string unit = std::string(" ") + unitName(s.loads[0].kind);
            say.push_back(loadName(s, 0) + " may be " + num3(s.loads[0].amount * f) + unit + " before it buckles. With the margin of 3 that is " + num3(s.loads[0].amount * f / 3) + unit + ".");
        }
        if (!never) say.push_back("Real parts are never quite straight, so they buckle a bit sooner than this. That is why the margin should be 3 or more.");
        if (first && f < 3) say.push_back("A thicker or shorter leg helps the most: twice as thick takes about eight times as much. A rib along it or something that holds it in the middle helps too.");
        inShort(say);
    }

    if (!never) {
        b.page("The ways it gives way", "The first one is what happens. The others show where it is nearly as slender.");
        std::vector<float> ends = {8, 40, 74};
        std::vector<std::string> head = {"", "Times the loads", "Margin"};
        const size_t shown = std::min<size_t>(s.loads.size(), 4);
        for (size_t l = 0; l < shown; l++) { head.push_back(loadName(s, (int)l)); ends.push_back(74 + (kWide - 74) * (l + 1) / shown); }
        b.row(head, ends, kLeft, true);
        std::vector<std::string> captions;
        for (size_t i = 0; i < modes.size(); i++) {
            std::vector<std::string> row = {std::to_string(i + 1), timesText(modes[i].factor), modes[i].factor >= 3 ? "fine" : modes[i].factor >= 1 ? "close" : "buckles"};
            for (size_t l = 0; l < shown; l++) row.push_back(num3(s.loads[l].amount * modes[i].factor) + " " + unitName(s.loads[l].kind));
            b.row(row, ends, kLeft, false, safetyInk(modes[i].factor >= 3 ? 9.0f : modes[i].factor >= 1 ? 1.0f : 0.0f));
            captions.push_back(std::to_string(i + 1) + ": at " + timesText(modes[i].factor) + " the loads");
        }
        if (shown) b.words("The last columns: how big the loads are when that happens, if all of them grow together.", kLeft, kWide, kSmall, kGrey);
        b.y += 3;
        shapes(captions);
        b.y += 4;
        if (b.y + 88 > kBottom) b.page("Stress before it buckles");
        else b.heading("Stress before it buckles", kLeft, kWide);
        const float top = b.y;
        const float h1 = b.picture(r.stress, kLeft, top, kHalf, "Stress with the loads as they are"), h2 = b.picture(r.safety, R2, top, kHalf, "Safety factor of the material");
        b.y += std::max(h1, h2) + 3;
        stressScale(kLeft, b.y, kHalf);
        b.scale(R2, b.y, kHalf, [](float q) { return fea::safetyColor(q * 8); }, "0: breaks", "4", "8 and up");
        b.y += 10;
    }

    setup("What holds and what pushes", "Blue: held still. Turquoise: slides. Orange: loads.");
    held();
    b.y += 5;
    loads();
    b.y += 5;
    material();

    if (many) parts();
    else {
        b.page("Other materials", "The same shape and the same loads.");
        {
            const std::vector<float> ends = {50, 72, 94, 112};
            b.row({"", "Buckles", "Gives way", "Weight"}, ends, kLeft, true);
            eachMaterial([&](size_t m, const fea::Material& o, const std::string& name) {
                const float bond = o.layer > 0 && (layered || !printed) && s.layers ? o.yield * o.layer : 0;
                const float give = fea::safetyWithLayers(res, layerDir(s.layers), o.yield, bond), jump = never ? 1e9f : f * o.E / mat.E, worst = std::min(give, jump);
                const float w = 44, x = kLeft + 122;
                b.p().rect(x, b.y - 2.9f, w * std::min(worst, 5.0f) / 5, 3.4f, jump < give ? safetyInk(jump >= 3 ? 9.0f : jump >= 1 ? 1.0f : 0.0f) : safetyInk(give));
                b.row({name, timesText(jump >= 999 ? 0 : jump), factorText(give) + " x", num3(res.mass * o.density / mat.density) + " g"}, ends, kLeft, false, kInk, (int)m == s.material);
            });
            b.y += 1;
            b.words("Buckling follows how stiff the material is, not how strong. Bars show the one that comes first, from 0 to 5 times the loads. These are close estimates." + noMetals(), kLeft, kWide, kSmall, kGrey);
        }
    }
    how("the stress was solved from the loads. Then the smallest size of the same loads that lets the part jump out to the side was worked out.",
        "Counted: a perfectly straight part of springy material. Not counted: parts that are a bit crooked from the start, loads that push a bit off the middle, and what happens after it has buckled.");
}

// ---------------------------------------------------------------------------
// Heat
// ---------------------------------------------------------------------------
void Writer::heat() {
    const fea::Heat& h = *r.heat;
    const Softest warm = softest(res, h);  // with several parts: the one closest to going soft
    const float sf = res.safety, soft = warm.soft;
    const bool melts = warm.highest >= soft, near = warm.highest >= soft - 10;
    auto warmScale = [&](float x, float y, float w) { b.scale(x, y, w, [](float f) { return fea::stressColor(f, 1); }, degrees(h.lowest), "", degrees(h.highest)); };
    front("Heat study");
    answer(many ? "Closest to soft" : "Warmest", degrees(warm.highest), safetyInk(melts ? 0.0f : near ? 1.0f : 9.0f), melts ? "Too warm: it goes soft" : near ? "Close to going soft" : "Fine: it stays hard",
           (many ? partText(warm.part) : std::string(mat.name)) + " goes soft from about " + degrees(soft) + (melts ? ". The part loses its shape there, whatever the stress says." : ", which is " + num3(soft - warm.highest) + " degrees more than " + (many ? "its" : "the") + " warmest place."));
    b.y += b.picture(r.warm, kLeft, b.y, kWide, "How warm each place gets in the end") + 3;
    warmScale(kLeft, b.y, kWide);
    b.y += 13;
    figures({{"Warmest", degrees(h.highest)}, {"Coolest", degrees(h.lowest)}, {"Safety factor", factorText(sf)}, {"Most movement", num3(res.maxDisp) + " mm"}, {"Goes out into the air", num3(h.toAir) + " W"}});
    {
        std::vector<std::string> say;
        size_t hot = 0;
        for (size_t n = 1; n < h.temp.size(); n++) if (h.temp[n] > h.temp[hot]) hot = n;
        if (hot < res.nodeAt.size()) {
            const Vector3 at = toUser(res.nodeAt[hot]);
            std::snprintf(buf, sizeof buf, "The warmest place is at X %.1f, Y %.1f, Z %.1f (up) mm.", at.x, at.y, at.z);
            say.push_back(buf);
        }
        const int heatLoad = (int)size.size() - 1;
        const std::string what = s.loads.empty() && !anyWeight(s) ? "the heat" : "the heat and the loads together";
        say.push_back(sf >= 100 ? "The part takes more than 100 times the stress from " + what + "."
                      : sf >= 1 ? "It takes about " + factorText(sf) + " times the stress from " + what + (melts ? ", but only where it is still hard." : ".") : "The stress from " + what + " is more than the part takes: it gives way at the weakest spot.");
        if (heatLoad > 0 && heatLoad < (int)res.units.size()) say.push_back("The heat alone makes a stress of " + num3(fea::loadAlone(res, heatLoad, 1).stress) + " MPa, out of " + num3(res.maxStress) + " MPa in all.");
        if (melts) {
            std::string other;
            for (size_t m = 0; m < r.warmest.size(); m++)
                if (fair(fea::materials()[m]) && r.warmest[m] < fea::thermalOf((int)m).soft - 10) other += (other.empty() ? "" : ", ") + std::string(fea::materials()[m].name);
            if (!other.empty()) say.push_back("These stay hard here: " + other + ".");
        }
        inShort(say);
    }

    setup("What warms, holds and pushes", "Red: warm or cold. Blue: held still. Orange: loads.");
    b.heading("Heat", kLeft, kWide);
    for (size_t i = 0; i < s.warm.size(); i++) {
        const StressHeat& q = s.warm[i];
        b.p().text(shortened(heatName(s, (int)i) + ": " + (q.fixed ? "kept at " + degrees(q.amount) : num3(q.amount) + " W flow in") + ", " + facesText(q.faces), kText, kWide), kLeft, b.y, kText);
        b.y += kRow;
    }
    b.words("Air at " + degrees(s.air) + ", " + (s.cooling > 0 ? "which takes away " + num3(s.cooling) + " W for every m2 and degree." : "which takes no heat away.") + (s.cooling > 0 ? " About 10 is still air, 25 to 50 a fan." : ""), kLeft, kWide, kText);
    b.words("In all " + num3(h.in) + " W go into the part, and " + num3(h.toAir) + " W go out into the air.", kLeft, kWide, kText);
    b.y += 5;
    held();
    b.y += 5;
    loads();
    b.y += 5;
    material();

    b.page("Warm and cold", "The same colours in all the pictures: blue is the coolest place, red the warmest.");
    {
        float tall = 0;
        for (size_t i = 0; i < r.warmSides.size(); i++) {
            if (i % 2 == 0) { b.room(80, "Warm and cold"); tall = 0; }
            tall = std::max(tall, b.picture(r.warmSides[i].second, i % 2 ? R2 : kLeft, b.y, kHalf, r.warmSides[i].first));
            if (i % 2 || i + 1 == r.warmSides.size()) b.y += tall + 5;
        }
        warmScale(kLeft, b.y, kWide);
        b.y += 12;
    }

    b.page("Stress from the heat", "What gets warm grows. Where something holds it back it is strained, and that is added to the loads.");
    b.y += b.picture(r.stress, kLeft, b.y, kWide, "Stress, seen from the weakest spot. The numbers are the weakest spots.") + 3;
    stressScale(kLeft, b.y, kWide);
    safetyAndMovement();
    weakest();

    if (many) parts();
    else {
        b.page("Other materials", "The same shape, the same heat and the same air.");
        if (r.warmest.size() == fea::materials().size()) {
            const std::vector<float> ends = {50, 74, 98, 122};
            b.row({"", "Gets", "Soft from", "Room left"}, ends, kLeft, true);
            eachMaterial([&](size_t m, const fea::Material&, const std::string& name) {
                const float soft = fea::thermalOf((int)m).soft, left = soft - r.warmest[m];
                const Color c = safetyInk(left <= 0 ? 0.0f : left <= 10 ? 1.0f : 9.0f);
                b.p().rect(kLeft + 128, b.y - 2.9f, 50 * std::clamp(left / 100, 0.01f, 1.0f), 3.4f, c);
                b.row({name, degrees(r.warmest[m]), degrees(soft), left <= 0 ? "too warm" : num3(left)}, ends, kLeft, false, c, (int)m == s.material);
            });
            b.y += 1;
            b.words("Worked out again for each material. Bars show how many degrees are left before it goes soft, up to 100. The stress is not worked out for the others: a stiffer material that grows as much is strained more." + noMetals(),
                    kLeft, kWide, kSmall, kGrey);
        }
    }
    b.y += 5;
    points();
    how("the way the heat flows through it was solved first. Then the stress from growing was solved together with the loads.",
        "Counted: how it ends up after a long time. Not counted: how fast it gets there, heat that shines from one thing to another, plastic that gets weaker as it warms up, and plastic that slowly sags.");
}

// ---------------------------------------------------------------------------
// Drop test
// ---------------------------------------------------------------------------
void Writer::drop() {
    const fea::Drop& d = *r.drop;
    const float sf = res.safety, most = s.dropHigh * sf * sf;
    const std::string high = metres(s.dropHigh), from = most > 20000 ? "more than 20 m" : "about " + metres(most);
    front("Drop test");
    answer("Safety factor", factorText(sf), safetyInk(sf), sf >= 2 ? "Survives" : sf >= 1 ? "Just survives" : "Breaks",
           "Dropped from " + high + " " + dropText(s) + ", on a floor as hard as concrete. " + (sf >= 1 ? "It would break from " + from + "." : "It takes a fall from " + from + "."));
    b.y += b.picture(r.stress, kLeft, b.y, kWide, "The highest stress each place is under at any time. The numbers are the weakest spots.") + 3;
    stressScale(kLeft, b.y, kWide);
    b.y += 13;
    figures({{"Highest stress", num3(res.maxStress) + " MPa"}, {"Lands at", num3(d.speed) + " m/s"}, {"Pushed with", num3(d.force) + " N"}, {"Brakes with", num3(d.g) + " g"}, {"On the floor", num3(d.time) + " ms"}});
    {
        std::vector<std::string> say;
        if (!res.spots.empty()) {
            const Vector3 at = toUser(res.spots[0].at);
            std::snprintf(buf, sizeof buf, "The weakest spot is at X %.1f, Y %.1f, Z %.1f (up) mm", at.x, at.y, at.z);
            say.push_back(std::string(buf) + (many ? ", in " + partText(res.spots[0].part) + "." : "."));
        }
        if (d.dent > 0.1f) say.push_back("About " + num3(d.dent) + " mm is squeezed flat where it lands. That place is not counted in the safety factor.");
        say.push_back("Things inside or screwed on hit just as hard: " + num3(d.g) + " g makes 10 grams push like " + num3(d.g * 0.01f) + " kg.");
        inShort(say);
    }
    setup("How it lands", "The square is the floor.");
    b.words("It falls from " + high + " and lands " + dropText(s) + ". It weighs " + num3(res.mass) + " g.", kLeft, kWide, kText);
    b.y += 5;
    material();
    parts();
    allRound();
    safetyAndMovement();
    inside();
    weakest();
    otherWays();
    how("the fall was followed in " + std::to_string(d.steps) + " tiny steps of time, from when it touches the floor until it is off it again.",
        "Counted: how the part squeezes together, shakes and springs back. Not counted: bending for good, a floor that gives way, the next bounces, that plastic is more brittle when it is hit "
        "fast, and that a part which lands flat always tips a little first.");
}

}  // namespace

const char* reportName(int kind) { return kind == 1 ? "vibration" : kind == 2 ? "buckling" : kind == 3 ? "heat" : kind == 5 ? "drop" : "stress"; }

std::string reportPdf(const Report& r, const StressStudy& s, const fea::Result& res, std::string& pdf) {
    if (!res.ok) return "The study has no answer yet";
    Writer w(r, s, res);
    switch (s.kind) {
    case 0: w.stress(); break;
    case 1:
        if (!r.modes || r.modes->modes.empty()) return "The study found no way for the part to shake";
        w.vibration();
        break;
    case 2:
        if (!r.buckles) return "The study has no answer yet";
        w.buckling();
        break;
    case 3:
        if (!r.heat || !r.heat->ok) return "The study has no answer yet";
        w.heat();
        break;
    case 5:
        if (!r.drop || !r.drop->ok) return "The study has no answer yet";
        w.drop();
        break;
    default: return "Press Use this shape first: the report is about the finished part";
    }
    std::string title = reportName(s.kind);
    title[0] = (char)(title[0] - 'a' + 'A');
    pdf = w.b.file(title + " study, " + r.part);
    return "";
}

}  // namespace study
