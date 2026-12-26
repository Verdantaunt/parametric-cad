#include "ThreeMfImport.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string_view>

namespace {

constexpr size_t kMost = (size_t)1 << 30;  // unpacked: more than this is not a part

// Unpacks the "deflate" way of packing (RFC 1951). Every read and write is checked, as the files come from anywhere.
class Inflate {
public:
    Inflate(std::string_view in, size_t size) : m_in(in), m_size(size) {}

    bool run(std::string& out) {
        out.clear();
        if (m_size > kMost) return false;
        out.reserve(std::min(m_size, m_in.size() * 40 + 1024));  // (the size is what the file claims)
        for (bool last = false; !last;) {
            last = bits(1);
            const int kind = bits(2);
            if (m_bad || kind == 3) return false;
            if (kind == 0) {
                m_hold = 0; m_have = 0;
                if (m_at + 4 > m_in.size()) return false;
                const size_t n = byte(m_at) | byte(m_at + 1) << 8;
                m_at += 4;
                if (m_at + n > m_in.size() || out.size() + n > m_size) return false;
                out.append(m_in.substr(m_at, n));
                m_at += n;
                continue;
            }
            Codes lit, dist;
            if (kind == 1) {
                uint8_t l[320];
                for (int k = 0; k < 288; k++) l[k] = k < 144 ? 8 : k < 256 ? 9 : k < 280 ? 7 : 8;
                for (int k = 0; k < 32; k++) l[288 + k] = 5;
                lit.make(l, 288);
                dist.make(l + 288, 30);
            } else {
                const int nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4;
                static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                uint8_t l[320] = {0};
                for (int k = 0; k < nc; k++) l[order[k]] = (uint8_t)bits(3);
                Codes c;
                if (nl > 286 || !c.make(l, 19)) return false;
                std::memset(l, 0, sizeof l);
                for (int k = 0; k < nl + nd;) {
                    const int s = symbol(c);
                    if (s < 0 || m_bad) return false;
                    if (s < 16) { l[k++] = (uint8_t)s; continue; }
                    if (s == 16 && !k) return false;
                    const uint8_t what = s == 16 ? l[k - 1] : 0;
                    int n = s == 16 ? 3 + bits(2) : s == 17 ? 3 + bits(3) : 11 + bits(7);
                    if (k + n > nl + nd) return false;
                    while (n--) l[k++] = what;
                }
                if (!lit.make(l, nl) || !dist.make(l + nl, nd)) return false;
            }
            while (true) {
                const int s = symbol(lit);
                if (s < 0 || m_bad) return false;
                if (s == 256) break;
                if (s < 256) { if (out.size() >= m_size) return false; out += (char)s; continue; }
                static const uint16_t base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
                static const uint8_t  more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
                static const uint16_t dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
                static const uint8_t  dmore[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
                if (s > 285) return false;
                size_t n = base[s - 257] + bits(more[s - 257]);
                const int d = symbol(dist);
                if (d < 0 || d > 29) return false;
                const size_t back = dbase[d] + bits(dmore[d]);
                if (m_bad || back > out.size() || out.size() + n > m_size) return false;
                for (size_t from = out.size() - back; n--; from++) out += out[from];
            }
        }
        return out.size() == m_size;
    }

private:
    struct Codes {
        uint16_t count[16] = {0}, symbol[288] = {0};
        bool make(const uint8_t* length, int n) {
            std::fill(count, count + 16, 0);
            for (int k = 0; k < n; k++) count[length[k]]++;
            count[0] = 0;
            int left = 1;
            for (int k = 1; k < 16; k++) if ((left = left * 2 - count[k]) < 0) return false;
            uint16_t at[16] = {0};
            for (int k = 1; k < 15; k++) at[k + 1] = at[k] + count[k];
            for (int k = 0; k < n; k++) if (length[k]) symbol[at[length[k]]++] = (uint16_t)k;
            return true;
        }
    };
    size_t byte(size_t k) const { return (unsigned char)m_in[k]; }
    int bits(int n) {
        while (m_have < n) {
            if (m_at >= m_in.size()) { m_bad = true; return 0; }
            m_hold |= (uint32_t)byte(m_at++) << m_have;
            m_have += 8;
        }
        const int v = (int)(m_hold & ((1u << n) - 1));
        m_hold >>= n;
        m_have -= n;
        return v;
    }
    int symbol(const Codes& c) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; l++) {
            code |= bits(1);
            if (m_bad) return -1;
            const int n = c.count[l];
            if (code - n < first) return c.symbol[index + code - first];
            index += n;
            first = (first + n) << 1;
            code <<= 1;
        }
        return -1;
    }
    std::string_view m_in;
    size_t           m_size, m_at = 0;
    uint32_t         m_hold = 0;
    int              m_have = 0;
    bool             m_bad = false;
};

struct Entry { std::string_view packed; size_t size = 0; int way = 0; };

std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }
// "/3D/Objects/a.model" and "3d\objects\a.model" are the same place
std::string tidyPath(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    while (!s.empty() && s[0] == '/') s.erase(0, 1);
    return lower(s);
}

std::map<std::string, Entry> zipEntries(const std::string& z) {
    std::map<std::string, Entry> out;
    auto num = [&](size_t at, int n) { uint64_t v = 0; for (int k = 0; k < n; k++) if (at + k < z.size()) v |= (uint64_t)(unsigned char)z[at + k] << (8 * k); return v; };
    if (z.size() < 22) return out;
    size_t end = std::string::npos;
    for (size_t k = z.size() - 22 + 1; k-- > 0 && z.size() - k < 66000;) if (num(k, 4) == 0x06054b50) { end = k; break; }
    if (end == std::string::npos) return out;
    size_t count = num(end + 10, 2), at = num(end + 16, 4);
    if ((count == 0xffff || at == 0xffffffff) && end >= 20 && num(end - 20, 4) == 0x07064b50) {  // the long form for big archives
        const size_t big = num(end - 12, 8);
        if (big + 56 <= z.size() && num(big, 4) == 0x06064b50) { count = num(big + 32, 8); at = num(big + 48, 8); }
    }
    for (size_t k = 0; k < count && at + 46 <= z.size() && num(at, 4) == 0x02014b50; k++) {
        Entry e;
        e.way = (int)num(at + 10, 2);
        size_t packed = num(at + 20, 4), from = num(at + 42, 4);
        e.size = num(at + 24, 4);
        const size_t name = num(at + 28, 2), extra = num(at + 30, 2), note = num(at + 32, 2);
        if (at + 46 + name + extra > z.size()) break;
        for (size_t x = at + 46 + name; x + 4 <= at + 46 + name + extra; x += 4 + num(x + 2, 2)) {
            if (num(x, 2) != 1) continue;
            size_t p = x + 4;
            if (e.size == 0xffffffff) { e.size = num(p, 8); p += 8; }
            if (packed == 0xffffffff) { packed = num(p, 8); p += 8; }
            if (from == 0xffffffff) from = num(p, 8);
        }
        const std::string called = tidyPath(z.substr(at + 46, name));
        at += 46 + name + extra + note;
        if (from >= z.size() || z.size() - from < 30) continue;
        const size_t start = from + 30 + num(from + 26, 2) + num(from + 28, 2);
        if (start > z.size() || packed > z.size() - start) continue;
        e.packed = std::string_view(z).substr(start, packed);
        out[called] = e;
    }
    return out;
}

std::string unpack(const Entry& e) {
    if (e.way == 0) return e.size <= e.packed.size() ? std::string(e.packed) : std::string();
    std::string out;
    if (e.way != 8 || !Inflate(e.packed, e.size).run(out)) return "";
    return out;
}

// Goes through the tags of an XML text one at a time.
class Tags {
public:
    explicit Tags(std::string_view s) : m_s(s) {}
    std::string_view name;   // without what is before a colon
    bool opens = false, closes = false;
    bool next() {
        while (true) {
            const size_t a = m_s.find('<', m_at);
            if (a == std::string_view::npos) return false;
            if (m_s.compare(a, 4, "<!--") == 0) { m_at = m_s.find("-->", a); if (m_at == std::string_view::npos) return false; continue; }
            size_t b = a + 1;
            for (char quote = 0; b < m_s.size() && (quote || m_s[b] != '>'); b++) {
                if (quote) { if (m_s[b] == quote) quote = 0; }
                else if (m_s[b] == '"' || m_s[b] == '\'') quote = m_s[b];
            }
            if (b >= m_s.size()) return false;
            m_at = b + 1;
            std::string_view t = m_s.substr(a + 1, b - a - 1);
            if (t.empty() || t[0] == '?' || t[0] == '!') continue;
            opens = t[0] != '/';
            if (!opens) t.remove_prefix(1);
            closes = !opens || t.back() == '/';
            if (opens && closes) t.remove_suffix(1);
            const size_t e = std::min(t.find_first_of(" \t\r\n"), t.size());
            name = t.substr(0, e);
            if (const size_t c = name.find(':'); c != std::string_view::npos) name.remove_prefix(c + 1);
            m_rest = t.substr(e);
            return true;
        }
    }
    // The value of an attribute, also when it has something with a colon before it
    std::string_view get(std::string_view key) const {
        for (size_t at = 0; at < m_rest.size();) {
            const size_t eq = m_rest.find('=', at);
            if (eq == std::string_view::npos) break;
            size_t a = m_rest.find_first_not_of(" \t\r\n", at), b = eq;
            while (b > a && (m_rest[b - 1] == ' ' || m_rest[b - 1] == '\n' || m_rest[b - 1] == '\t' || m_rest[b - 1] == '\r')) b--;
            const size_t q = m_rest.find_first_of("\"'", eq);
            if (q == std::string_view::npos) break;
            const size_t z = m_rest.find(m_rest[q], q + 1);
            if (z == std::string_view::npos) break;
            std::string_view k = a < b ? m_rest.substr(a, b - a) : std::string_view();
            if (const size_t c = k.find(':'); c != std::string_view::npos) k.remove_prefix(c + 1);
            if (k == key) return m_rest.substr(q + 1, z - q - 1);
            at = z + 1;
        }
        return {};
    }
    std::string text(std::string_view key) const {
        std::string s(get(key));
        for (auto [code, is] : {std::pair{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}})
            for (size_t at = 0; (at = s.find(code, at)) != std::string::npos; at++) s.replace(at, std::strlen(code), is);
        return s;
    }
    int whole(std::string_view key, int other = -1) const {
        const std::string_view v = get(key);
        int n = other;
        std::from_chars(v.data(), v.data() + v.size(), n);
        return n;
    }

private:
    std::string_view m_s, m_rest;
    size_t           m_at = 0;
};

bool numberAt(std::string_view& v, double& out) {
    while (!v.empty() && (v[0] == ' ' || v[0] == '\t' || v[0] == '\n' || v[0] == '\r' || v[0] == '+')) v.remove_prefix(1);
    const auto [end, bad] = std::from_chars(v.data(), v.data() + v.size(), out);
    if (bad != std::errc()) return false;
    v.remove_prefix(end - v.data());
    return true;
}

struct Pose {
    double m[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};  // as in the file: three rows and then the move
    static Pose of(std::string_view s) {
        Pose p;
        double v[12];
        for (double& x : v) if (!numberAt(s, x)) return p;
        std::copy(v, v + 12, p.m);
        return p;
    }
    Pose then(const Pose& o) const {
        Pose r;
        for (int i = 0; i < 4; i++)
            for (int k = 0; k < 3; k++) {
                r.m[3 * i + k] = i == 3 ? o.m[9 + k] : 0;
                for (int j = 0; j < 3; j++) r.m[3 * i + k] += m[3 * i + j] * o.m[3 * j + k];
            }
        return r;
    }
    bool mirrors() const { return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]) < 0; }
};

Color colorOf(std::string_view s) {  // "#RRGGBB" or "#RRGGBBAA"
    unsigned v = 0;
    if (s.size() < 7 || s[0] != '#') return {0, 0, 0, 0};
    std::from_chars(s.data() + 1, s.data() + 7, v, 16);
    return {(unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v, 255};
}

struct Part { std::string path; int id = 0; Pose pose; };
struct Object {
    std::string           name;
    bool                  helper = false;
    int                   pid = -1, pindex = 0;
    std::vector<double>   verts;
    std::vector<uint32_t> tris;
    std::map<std::pair<int, int>, int> paint;  // colour of the triangles -> how many
    std::vector<Part>     parts;
};
struct Contents {
    double                            unit = 1;
    std::map<int, Object>             objects;
    std::vector<Part>                 plate;
    std::map<int, std::vector<Color>> colours;
    bool                              damaged = false;
};

Contents readModel(const std::string& xml) {
    Contents m;
    Tags t(xml);
    Object* o = nullptr;
    std::vector<Color>* group = nullptr;
    while (t.next()) {
        if (t.name == "vertex" && o) {
            double v[3] = {0, 0, 0};
            const char* key[3] = {"x", "y", "z"};
            for (int k = 0; k < 3; k++) { std::string_view s = t.get(key[k]); if (!numberAt(s, v[k])) m.damaged = true; }
            o->verts.insert(o->verts.end(), v, v + 3);
        } else if (t.name == "triangle" && o) {
            const int a = t.whole("v1"), b = t.whole("v2"), c = t.whole("v3"), n = (int)(o->verts.size() / 3);
            if (a < 0 || b < 0 || c < 0 || a >= n || b >= n || c >= n) { m.damaged = true; continue; }
            if (a == b || b == c || c == a) continue;
            o->tris.insert(o->tris.end(), {(uint32_t)a, (uint32_t)b, (uint32_t)c});
            if (const int pid = t.whole("pid", o->pid); pid >= 0) o->paint[{pid, t.whole("p1", o->pindex)}]++;
        } else if (t.name == "object") {
            o = nullptr;
            if (!t.opens) continue;
            o = &m.objects[t.whole("id")];
            o->name = t.text("name");
            const std::string_view type = t.get("type");
            o->helper = type == "support" || type == "solidsupport" || type == "other";
            o->pid = t.whole("pid");
            o->pindex = t.whole("pindex", 0);
        } else if (t.name == "component" && o && t.opens) {
            o->parts.push_back({tidyPath(t.text("path")), t.whole("objectid"), Pose::of(t.get("transform"))});
        } else if (t.name == "item" && t.opens) {
            m.plate.push_back({tidyPath(t.text("path")), t.whole("objectid"), Pose::of(t.get("transform"))});
        } else if (t.name == "basematerials" || t.name == "colorgroup") {
            group = t.opens ? &m.colours[t.whole("id")] : nullptr;
        } else if (group && t.opens && t.name == "base") group->push_back(colorOf(t.get("displaycolor")));
        else if (group && t.opens && t.name == "color") group->push_back(colorOf(t.get("color")));
        else if (t.name == "model" && t.opens) {
            const std::string_view u = t.get("unit");
            m.unit = u == "micron" ? 0.001 : u == "centimeter" ? 10 : u == "inch" ? 25.4 : u == "foot" ? 304.8 : u == "meter" ? 1000 : 1;
        }
    }
    return m;
}

// What Bambu Studio and OrcaSlicer keep beside the parts
struct Extras {
    struct About { std::string name; bool helper = false; int filament = 0; };
    std::map<int, About> objects;
    std::map<std::pair<int, int>, About> parts;  // object on the plate, part of it
    std::vector<Color> filaments;
};

Extras readExtras(const std::map<std::string, Entry>& files) {
    Extras x;
    auto at = files.find("metadata/model_settings.config");
    if (at == files.end()) return x;
    const std::string xml = unpack(at->second);
    Tags t(xml);
    int object = -1;
    Extras::About* on = nullptr;
    while (t.next()) {
        if (t.name == "object") { object = t.opens ? t.whole("id") : -1; on = t.opens ? &x.objects[object] : nullptr; }
        else if (t.name == "part" && object >= 0) {
            on = t.opens ? &x.parts[{object, t.whole("id")}] : nullptr;
            if (on) { const std::string_view s = t.get("subtype"); on->helper = !s.empty() && s != "normal_part"; }
        } else if (t.name == "metadata" && t.opens && on) {
            if (t.get("key") == "name") on->name = t.text("value");
            if (t.get("key") == "extruder") on->filament = t.whole("value", 0);
        }
    }
    if (at = files.find("metadata/project_settings.config"); at != files.end()) {
        const nlohmann::json j = nlohmann::json::parse(unpack(at->second), nullptr, false);
        if (j.is_object() && j.contains("filament_colour") && j["filament_colour"].is_array())
            for (const auto& c : j["filament_colour"]) x.filaments.push_back(c.is_string() ? colorOf(c.get<std::string>()) : Color{0, 0, 0, 0});
    }
    return x;
}

}  // namespace

std::string unzip(const std::string& zip, const std::string& name) {
    const std::map<std::string, Entry> files = zipEntries(zip);
    auto it = files.find(tidyPath(name));
    return it == files.end() ? "" : unpack(it->second);
}

bool read3mf(const std::string& data, std::vector<MeshBody>& out, int& leftOut, std::string& error) {
    out.clear();
    leftOut = 0;
    const std::map<std::string, Entry> files = zipEntries(data);
    if (files.empty()) { error = "This is not a whole 3MF file: it may have been cut off while downloading"; return false; }
    std::string start;
    if (auto rels = files.find("_rels/.rels"); rels != files.end()) {
        const std::string xml = unpack(rels->second);
        Tags t(xml);
        while (t.next())
            if (t.name == "Relationship" && t.get("Type").find("3dmodel") != std::string_view::npos) start = tidyPath(t.text("Target"));
    }
    if (!files.count(start)) {
        start.clear();
        for (const auto& [name, e] : files) if (name.size() > 6 && name.substr(name.size() - 6) == ".model" && (start.empty() || name == "3d/3dmodel.model")) start = name;
    }
    if (start.empty()) { error = "There is no model in the 3MF file"; return false; }
    std::map<std::string, std::unique_ptr<Contents>> models;
    bool damaged = false;
    auto model = [&](const std::string& path) -> Contents* {
        std::unique_ptr<Contents>& m = models[path];
        if (m) return m.get();
        m = std::make_unique<Contents>();
        auto it = files.find(path);
        const std::string xml = it == files.end() ? "" : unpack(it->second);
        if (xml.empty()) damaged = true;
        else *m = readModel(xml);
        damaged = damaged || m->damaged;
        return m.get();
    };
    Contents* main = model(start);
    const Extras extras = readExtras(files);
    size_t total = 0;
    int steps = 0;
    std::function<void(const std::string&, int, const Pose&, int, const std::string&, bool, int)> add =
        [&](const std::string& path, int id, const Pose& pose, int top, const std::string& name, bool helper, int deep) {
        Contents* m = model(path);
        auto it = m->objects.find(id);
        if (it == m->objects.end() || deep > 20 || ++steps > 20000 || total > 100000000) { damaged = true; return; }
        const Object& o = it->second;
        std::string called = o.name.empty() ? name : o.name;
        int filament = 0;
        if (auto k = extras.objects.find(top); k != extras.objects.end()) {
            filament = k->second.filament;
            if (!deep && !k->second.name.empty()) called = k->second.name;
        }
        if (auto k = extras.parts.find({top, id}); k != extras.parts.end() && (deep || o.parts.empty())) {
            helper = helper || k->second.helper;
            if (!k->second.name.empty()) called = k->second.name;
            if (k->second.filament) filament = k->second.filament;
        }
        helper = helper || o.helper;
        if (!o.tris.empty()) {
            if (helper) { leftOut++; return; }
            MeshBody b;
            b.name = called;
            const double unit = main->unit;
            for (size_t v = 0; v + 2 < o.verts.size(); v += 3)
                for (int k = 0; k < 3; k++)
                    b.mesh.verts.push_back((float)(unit * (o.verts[v] * pose.m[k] + o.verts[v + 1] * pose.m[3 + k] + o.verts[v + 2] * pose.m[6 + k] + pose.m[9 + k])));
            b.mesh.tris = o.tris;
            if (pose.mirrors()) for (size_t k = 0; k + 2 < b.mesh.tris.size(); k += 3) std::swap(b.mesh.tris[k + 1], b.mesh.tris[k + 2]);
            total += o.tris.size() / 3;
            std::pair<int, int> most{o.pid, o.pindex};
            int n = 0;
            for (const auto& [paint, count] : o.paint) if (count > n) { n = count; most = paint; }
            if (auto g = m->colours.find(most.first); g != m->colours.end() && most.second >= 0 && most.second < (int)g->second.size()) b.color = g->second[most.second];
            if (!b.color.a && filament > 0 && filament <= (int)extras.filaments.size()) b.color = extras.filaments[filament - 1];
            out.push_back(std::move(b));
        }
        for (const Part& p : o.parts) add(p.path.empty() ? path : p.path, p.id, p.pose.then(pose), top, called, helper, deep + 1);
    };
    for (const Part& p : main->plate) add(p.path.empty() ? start : p.path, p.id, p.pose, p.id, "", false, 0);
    if (main->plate.empty())  // nothing was put on the plate: everything that isn't a part of something else
        for (const auto& [id, o] : main->objects) {
            bool used = false;
            for (const auto& [other, q] : main->objects) for (const Part& p : q.parts) used = used || (p.path.empty() && p.id == id);
            if (!used) add(start, id, {}, id, "", false, 0);
        }
    if (out.empty()) { error = damaged ? "The 3MF file is damaged" : "The 3MF file has no parts in it"; return false; }
    if (damaged) error = "Some of the file is damaged and was left out";
    return true;
}
