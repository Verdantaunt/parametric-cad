#include "StlExport.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

// Our world is Y-up; slicers want Z-up. (x, y, z) -> (x, -z, y) keeps the triangles facing the right way.
static void putVec(FILE* f, Vector3 v) {
    float xyz[3] = {v.x, -v.z, v.y};
    fwrite(xyz, sizeof(float), 3, f);
}

bool writeStl(const std::string& path, const std::vector<Triangle3>& triangles) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;

    char header[80] = {};
    std::strncpy(header, "ParametricCAD export", sizeof(header) - 1);
    fwrite(header, 1, 80, f);

    // Two corners in the same place, once they are written with the digits a file has room for: no area, and a slicer calls the
    // edges beside it broken. Without it those two meet each other.
    auto same = [](Vector3 p, Vector3 q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
    auto flat = [&](const Triangle3& t) { return same(t.a, t.b) || same(t.b, t.c) || same(t.c, t.a); };
    uint32_t count = 0;
    for (const Triangle3& t : triangles) count += !flat(t);
    fwrite(&count, sizeof(count), 1, f);

    for (const Triangle3& t : triangles) {
        if (flat(t)) continue;
        putVec(f, t.normal);
        putVec(f, t.a);
        putVec(f, t.b);
        putVec(f, t.c);
        uint16_t attributes = 0;
        fwrite(&attributes, sizeof(attributes), 1, f);
    }
    fclose(f);
    return true;
}
