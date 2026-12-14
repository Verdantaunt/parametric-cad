#include "MeshImport.h"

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

std::string meshToText(const std::vector<float>& v) { return toB64((const unsigned char*)v.data(), v.size() * sizeof(float)); }
std::string meshToText(const std::vector<uint32_t>& v) { return toB64((const unsigned char*)v.data(), v.size() * sizeof(uint32_t)); }
bool        meshFromText(const std::string& s, std::vector<float>& v) { return fromText(s, v); }
bool        meshFromText(const std::string& s, std::vector<uint32_t>& v) { return fromText(s, v); }
