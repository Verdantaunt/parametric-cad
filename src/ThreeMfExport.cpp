#include "ThreeMfExport.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <sstream>
#include <tuple>

// A 3MF file is a zip archive holding a few XML files. The files are small enough to store
// without compression, which keeps this writer short: no zlib needed.
namespace {

uint32_t crc32(const std::string& data) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : data) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void put16(std::string& out, uint16_t v) { out += (char)(v & 0xFF); out += (char)(v >> 8); }
void put32(std::string& out, uint32_t v) { put16(out, (uint16_t)(v & 0xFFFF)); put16(out, (uint16_t)(v >> 16)); }

struct ZipEntry {
    std::string name, data;
};

std::string zipStore(const std::vector<ZipEntry>& entries) {
    std::string out, central;
    const uint16_t time = 0, date = (uint16_t)(((2026 - 1980) << 9) | (1 << 5) | 1);
    for (const ZipEntry& e : entries) {
        uint32_t offset = (uint32_t)out.size(), crc = crc32(e.data), size = (uint32_t)e.data.size();
        put32(out, 0x04034b50); put16(out, 20); put16(out, 0); put16(out, 0);
        put16(out, time); put16(out, date); put32(out, crc); put32(out, size); put32(out, size);
        put16(out, (uint16_t)e.name.size()); put16(out, 0);
        out += e.name;
        out += e.data;
        put32(central, 0x02014b50); put16(central, 20); put16(central, 20); put16(central, 0); put16(central, 0);
        put16(central, time); put16(central, date); put32(central, crc); put32(central, size); put32(central, size);
        put16(central, (uint16_t)e.name.size()); put16(central, 0); put16(central, 0); put16(central, 0);
        put16(central, 0); put32(central, 0); put32(central, offset);
        central += e.name;
    }
    uint32_t centralAt = (uint32_t)out.size();
    out += central;
    put32(out, 0x06054b50); put16(out, 0); put16(out, 0);
    put16(out, (uint16_t)entries.size()); put16(out, (uint16_t)entries.size());
    put32(out, (uint32_t)central.size()); put32(out, centralAt); put16(out, 0);
    return out;
}

}  // namespace

bool write3mf(const std::string& path, const std::vector<Triangle3>& triangles, Color color) {
    return write3mf(path, std::vector<MfBody>{{"Part", triangles, color}});
}

bool write3mf(const std::string& path, const std::vector<MfBody>& bodies) {
    std::ostringstream m;
    m.imbue(std::locale::classic());
    m << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
      << " <metadata name=\"Application\">ParametricCAD</metadata>\n"
      << " <resources>\n  <basematerials id=\"1\">";
    for (const MfBody& b : bodies) {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "#%02X%02X%02XFF", b.color.r, b.color.g, b.color.b);
        m << "<base name=\"" << b.name << "\" displaycolor=\"" << hex << "\"/>";
    }
    m << "</basematerials>\n";
    // One object per body. Share corner points between triangles (3MF wants an indexed mesh). Our
    // world is Y-up and 3MF is Z-up: (x, y, z) -> (x, -z, y), the same turn as the STL export.
    for (size_t bi = 0; bi < bodies.size(); bi++) {
        std::map<std::tuple<long, long, long>, int> index;
        std::vector<Vector3> verts;
        std::vector<std::array<int, 3>> tris;
        auto id = [&](Vector3 p) {
            Vector3 q = {p.x, -p.z, p.y};
            auto key = std::make_tuple(std::lround(q.x * 1e4), std::lround(q.y * 1e4), std::lround(q.z * 1e4));
            auto it = index.find(key);
            if (it != index.end()) return it->second;
            index[key] = (int)verts.size();
            verts.push_back(q);
            return (int)verts.size() - 1;
        };
        for (const Triangle3& t : bodies[bi].tris) {
            std::array<int, 3> v = {id(t.a), id(t.b), id(t.c)};
            if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;  // collapsed by the rounding
            tris.push_back(v);
        }
        m << "  <object id=\"" << bi + 2 << "\" type=\"model\" pid=\"1\" pindex=\"" << bi << "\" name=\"" << bodies[bi].name
          << "\">\n   <mesh>\n    <vertices>\n";
        for (Vector3 v : verts) m << "     <vertex x=\"" << v.x << "\" y=\"" << v.y << "\" z=\"" << v.z << "\"/>\n";
        m << "    </vertices>\n    <triangles>\n";
        for (const auto& t : tris) m << "     <triangle v1=\"" << t[0] << "\" v2=\"" << t[1] << "\" v3=\"" << t[2] << "\"/>\n";
        m << "    </triangles>\n   </mesh>\n  </object>\n";
    }
    m << " </resources>\n <build>";
    for (size_t bi = 0; bi < bodies.size(); bi++) m << "<item objectid=\"" << bi + 2 << "\"/>";
    m << "</build>\n</model>\n";

    std::vector<ZipEntry> entries = {
        {"[Content_Types].xml",
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
         "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
         "<Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/></Types>\n"},
        {"_rels/.rels",
         "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
         "<Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" "
         "Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>\n"},
        {"3D/3dmodel.model", m.str()},
    };
    std::string zip = zipStore(entries);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(zip.data(), 1, zip.size(), f) == zip.size();
    std::fclose(f);
    return ok;
}
