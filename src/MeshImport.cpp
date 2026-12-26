#include "MeshImport.h"
#include "ThreeMfImport.h"

#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>

namespace {

struct Builder {
    ImportedMesh&                                         m;
    std::map<std::tuple<float, float, float>, uint32_t> ids;
    uint32_t corner(float x, float y, float z) {
        auto key = std::make_tuple(x, y, z);
        auto it = ids.find(key);
        if (it != ids.end()) return it->second;
        uint32_t n = (uint32_t)(m.verts.size() / 3);
        m.verts.insert(m.verts.end(), {x, y, z});
        ids[key] = n;
        return n;
    }
    void tri(uint32_t a, uint32_t b, uint32_t c) {
        if (a == b || b == c || c == a) return;  // squashed triangle
        m.tris.insert(m.tris.end(), {a, b, c});
    }
};

bool endsWith(std::string s, const char* ext) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    size_t n = std::strlen(ext);
    return s.size() >= n && s.compare(s.size() - n, n, ext) == 0;
}

bool readStl(const std::string& data, ImportedMesh& out, std::string& error) {
    Builder b{out, {}};
    // Binary STL: 80-byte header, triangle count, then 50 bytes per triangle. Some binary files
    // start with "solid" too, so trust the size when it matches exactly.
    if (data.size() >= 84) {
        uint32_t n;
        std::memcpy(&n, data.data() + 80, 4);
        if (data.size() == 84 + (size_t)n * 50) {
            for (uint32_t i = 0; i < n; i++) {
                const char* p = data.data() + 84 + (size_t)i * 50 + 12;  // skip the normal
                float v[9];
                std::memcpy(v, p, sizeof v);
                b.tri(b.corner(v[0], v[1], v[2]), b.corner(v[3], v[4], v[5]), b.corner(v[6], v[7], v[8]));
            }
            if (out.tris.empty()) { error = "The STL file has no triangles"; return false; }
            return true;
        }
    }
    // Text STL: "vertex x y z" lines, three per facet.
    std::istringstream in(data);
    std::string word;
    std::vector<uint32_t> facet;
    while (in >> word) {
        if (word == "vertex") {
            float x, y, z;
            if (!(in >> x >> y >> z)) { error = "The STL file is damaged"; return false; }
            facet.push_back(b.corner(x, y, z));
        } else if (word == "endfacet") {
            if (facet.size() == 3) b.tri(facet[0], facet[1], facet[2]);
            facet.clear();
        }
    }
    if (out.tris.empty()) { error = "No triangles found: is this really an STL file?"; return false; }
    return true;
}

bool readObj(const std::string& data, ImportedMesh& out, std::string& error) {
    Builder b{out, {}};
    std::vector<uint32_t> idx;  // OBJ vertex number -> joined corner
    std::istringstream in(data);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "v") {
            float x, y, z;
            if (ls >> x >> y >> z) idx.push_back(b.corner(x, y, z));
        } else if (tag == "f") {
            std::vector<uint32_t> face;
            std::string item;
            while (ls >> item) {
                long k = std::atol(item.c_str());  // "7", "7/2" or "7/2/5": the corner is the first number
                if (k < 0) k = (long)idx.size() + k + 1;
                if (k < 1 || k > (long)idx.size()) { error = "The OBJ file points at a corner that isn't there"; return false; }
                face.push_back(idx[k - 1]);
            }
            for (size_t i = 2; i < face.size(); i++) b.tri(face[0], face[i - 1], face[i]);  // fan
        }
    }
    if (out.tris.empty()) { error = "No faces found in the OBJ file"; return false; }
    return true;
}

const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string toB64(const unsigned char* p, size_t n) {
    std::string s;
    s.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        s += kB64[v >> 18 & 63];
        s += kB64[v >> 12 & 63];
        s += i + 1 < n ? kB64[v >> 6 & 63] : '=';
        s += i + 2 < n ? kB64[v & 63] : '=';
    }
    return s;
}

bool fromB64(const std::string& s, std::vector<unsigned char>& out) {
    int val[256];
    for (int& v : val) v = -1;
    for (int i = 0; i < 64; i++) val[(unsigned char)kB64[i]] = i;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        if (c == '=') break;
        int v = val[(unsigned char)c];
        if (v < 0) return false;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((unsigned char)(acc >> bits & 0xFF));
        }
    }
    return true;
}

template <class T>
bool fromText(const std::string& s, std::vector<T>& v) {
    std::vector<unsigned char> bytes;
    if (!fromB64(s, bytes) || bytes.size() % sizeof(T)) return false;
    v.resize(bytes.size() / sizeof(T));
    if (!bytes.empty()) std::memcpy(v.data(), bytes.data(), bytes.size());
    return true;
}

}  // namespace

bool readMeshFile(const std::string& path, ImportedMesh& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "Could not open " + path; return false; }
    std::stringstream ss;
    ss << in.rdbuf();
    out = {};
    if (endsWith(path, ".obj")) return readObj(ss.str(), out, error);
    return readStl(ss.str(), out, error);
}

bool isMeshName(const std::string& path) { return endsWith(path, ".stl") || endsWith(path, ".obj") || endsWith(path, ".3mf"); }

bool readMeshBodies(const std::string& path, std::vector<MeshBody>& out, std::string& note, std::string& error) {
    out.clear();
    note.clear();
    if (!endsWith(path, ".3mf")) {
        out.push_back({});
        return readMeshFile(path, out[0].mesh, error);
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "Could not open " + path; return false; }
    std::stringstream ss;
    ss << in.rdbuf();
    int helpers = 0;
    if (!read3mf(ss.str(), out, helpers, error)) return false;
    note = error;
    error.clear();
    if (helpers) note += (note.empty() ? "" : ". ") + std::to_string(helpers) + (helpers == 1 ? " helper shape" : " helper shapes") + " of the slicer (supports, modifiers) left out";
    return true;
}

std::string meshToText(const std::vector<float>& v) { return toB64((const unsigned char*)v.data(), v.size() * sizeof(float)); }
std::string meshToText(const std::vector<uint32_t>& v) { return toB64((const unsigned char*)v.data(), v.size() * sizeof(uint32_t)); }
std::string meshToText(const std::vector<double>& v) { return toB64((const unsigned char*)v.data(), v.size() * sizeof(double)); }
bool        meshFromText(const std::string& s, std::vector<float>& v) { return fromText(s, v); }
bool        meshFromText(const std::string& s, std::vector<uint32_t>& v) { return fromText(s, v); }
bool        meshFromText(const std::string& s, std::vector<double>& v) { return fromText(s, v); }

#include "raylib.h"
#include <algorithm>
#include <cmath>

bool lithophaneMesh(const std::string& bytes, const std::string& ext, float width, float minT, float maxT, bool invert,
                    ImportedMesh& out, std::string& error) {
    out = {};
    Image img = LoadImageFromMemory(ext.c_str(), (const unsigned char*)bytes.data(), (int)bytes.size());
    if (!img.data || img.width < 2 || img.height < 2) { if (img.data) UnloadImage(img); error = "Could not read the picture"; return false; }
    if (width <= 0.1f) width = 0.1f;
    if (maxT < minT + 0.05f) maxT = minT + 0.05f;
    if (minT < 0.2f) minT = 0.2f;
    int nx = std::min(img.width, 260);
    int ny = std::max(2, (int)std::lround(nx * (double)img.height / img.width));
    if (ny > 400) { ny = 400; nx = std::max(2, (int)std::lround(ny * (double)img.width / img.height)); }
    float depth = width * img.height / (float)img.width;
    float dx = width / (nx - 1), dy = depth / (ny - 1);
    Color* px = LoadImageColors(img);
    auto lum = [&](int i, int j) {  // j = 0 is the bottom row of the picture
        int x = std::clamp((int)std::lround(i * (img.width - 1) / (double)(nx - 1)), 0, img.width - 1);
        int y = std::clamp((int)std::lround((ny - 1 - j) * (img.height - 1) / (double)(ny - 1)), 0, img.height - 1);
        Color c = px[y * img.width + x];
        float a = c.a / 255.0f;  // see-through counts as white
        float l = (0.299f * c.r + 0.587f * c.g + 0.114f * c.b) / 255.0f;
        return l * a + (1 - a);
    };
    // top surface
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            float l = lum(i, j);
            float t = minT + (maxT - minT) * (invert ? l : 1 - l);
            out.verts.insert(out.verts.end(), {i * dx - width / 2, j * dy - depth / 2, t});
        }
    UnloadImageColors(px);
    UnloadImage(img);
    auto top = [&](int i, int j) { return (uint32_t)(j * nx + i); };
    for (int j = 0; j + 1 < ny; j++)
        for (int i = 0; i + 1 < nx; i++) {
            out.tris.insert(out.tris.end(), {top(i, j), top(i + 1, j), top(i + 1, j + 1)});
            out.tris.insert(out.tris.end(), {top(i, j), top(i + 1, j + 1), top(i, j + 1)});
        }
    // the ring around the edge, counter-clockwise seen from above, with a corner on the ground under each
    std::vector<std::pair<int, int>> ring;
    for (int i = 0; i < nx - 1; i++) ring.push_back({i, 0});
    for (int j = 0; j < ny - 1; j++) ring.push_back({nx - 1, j});
    for (int i = nx - 1; i > 0; i--) ring.push_back({i, ny - 1});
    for (int j = ny - 1; j > 0; j--) ring.push_back({0, j});
    uint32_t base = (uint32_t)(out.verts.size() / 3);
    for (auto [i, j] : ring) out.verts.insert(out.verts.end(), {i * dx - width / 2, j * dy - depth / 2, 0.0f});
    uint32_t centre = (uint32_t)(out.verts.size() / 3);
    out.verts.insert(out.verts.end(), {0.0f, 0.0f, 0.0f});
    size_t n = ring.size();
    for (size_t k = 0; k < n; k++) {
        size_t k1 = (k + 1) % n;
        uint32_t bp = base + (uint32_t)k, bq = base + (uint32_t)k1;
        uint32_t tp = top(ring[k].first, ring[k].second), tq = top(ring[k1].first, ring[k1].second);
        out.tris.insert(out.tris.end(), {bp, bq, tq});
        out.tris.insert(out.tris.end(), {bp, tq, tp});
        out.tris.insert(out.tris.end(), {centre, bq, bp});  // the floor, as a fan
    }
    return true;
}
