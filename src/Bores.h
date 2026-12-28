#pragma once
// Round things in the part, found in its triangles: holes with what is at their ends (counterbore, countersink, drill point,
// right through or not) and shafts. Holes that were patterned, mirrored, moved or came with an imported file are found the
// same way as the ones from the Hole tool. For notes, centre lines and threads on drawings.

#include "Geometry.h"
#include "raylib.h"

#include <map>
#include <string>
#include <vector>

// What a step in the timeline is on a drawing, when its shape alone does not tell (BuildResult::threads, by feature id)
struct ThreadInfo {
    float d = 0, pitch = 0;   // 0 = not a thread
    bool  inside = true;
    float knurl = 0;          // a grip pattern with its ridges this far apart, mm
    bool  straight = false;   // ... along the part, not crossing
    std::string note;         // more to say about it: "INSERT M3"
};

namespace dwg {

struct Bore {
    int     body = 0, feature = -1;
    bool    inside = true;          // a hole; false = a shaft or another round outside
    bool    whole = true;           // all the way round (a keyway leaves less)
    Vector3 at{0, 0, 0}, dir{0, 1, 0};  // on the middle line: where it opens, and which way it goes into the part
    float   r = 0, depth = 0;       // the narrowest part, and how deep that reaches (from `at`, a counterbore included)
    float   from = 0;               // where that part begins, along dir
    bool    through = false;
    float   tip = 0;                // angle of the drill's point, degrees; 0 = a flat bottom
    struct Step {                   // wider at an end
        bool  cone = false;         // countersink, else counterbore
        bool  far = false;          // at the other end than `at`
        float r = 0, depth = 0, angle = 0;  // depth from the surface, angle of the cone in degrees
    };
    std::vector<Step> steps;        // narrow to wide
    ThreadInfo thread;              // d = 0: smooth
    bool threaded() const { return thread.d > 0; }
};

// body and feature: one for each triangle (feature may be empty).
std::vector<Bore> findBores(const std::vector<Triangle3>& tris, const std::vector<int>& body, const std::vector<int>& feature,
                            const std::map<int, ThreadInfo>& threads);

}  // namespace dwg
