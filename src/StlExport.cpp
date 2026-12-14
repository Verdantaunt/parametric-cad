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

    uint32_t count = (uint32_t)triangles.size();
    fwrite(&count, sizeof(count), 1, f);

    for (const Triangle3& t : triangles) {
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
