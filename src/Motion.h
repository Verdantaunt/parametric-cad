#pragma once
// Motion study: moving joints driven by hand, played back and forth, or swinging under gravity.
// Each moving joint has a value (turn in degrees, gap in mm, hinge opening in degrees). A body is
// drawn moved by its own joint and by every joint under it (a knob on a lid swings with the lid).

#include "Modeler.h"
#include <algorithm>
#include <map>
#include <utility>
#include <vector>

using JointValues = std::map<int, float>;  // joint id (dofKey) -> value; joints not in the map rest where the model puts them

// The ways a joint can move: 0 for a fixed one, 1 for a turn, slide or hinge, up to 3 for a planar or ball joint.
// Way 0 is what JointValues has under the joint's id; the others are under dofKey(id, way).
constexpr float kEndless = 1e9f;                       // the limits of a turn that goes round and round
constexpr int   kJointKinds = 8;
constexpr int   kLongestChain = 4096;                   // joints on joints, or links on links: more than anyone makes (a damaged file may go round in circles)
inline int dofKey(int joint, int way) { return joint + way * (1 << 24); }
inline int dofJoint(int key) { return key & ((1 << 24) - 1); }
inline int dofWay(int key) { return key >> 24; }
int         dofCount(const Feature& joint);
bool        dofTurns(const Feature& joint, int way);   // in degrees, otherwise mm
const char* dofName(const Feature& joint, int way);    // "Turn", "Slide", "Tilt X"...
const char* dofField(const Feature& joint, int way);   // the number in the feature that says where the model puts it (its name in exprs)
float&      dofRest(Feature& joint, int way);          // that number
float       dofRest(const Feature& joint, int way);
void        setRest(Feature& joint, int way, float v);  // the model puts it there from now on (a formula there goes)
void        dofLimits(const Feature& joint, int way, float& lo, float& hi);   // From..To the right way round, or -kEndless..kEndless
void        dofSetLimits(Feature& joint, int way, float lo, float hi);
bool        dofFollows(const Document& doc, const Feature& joint, int way);   // moved by another one: a motion link, or a screw's slide
// The joint value where the model puts the body: turn (deg), gap (mm) or hinge opening (deg).
inline float jointRest(const Feature& joint) { return dofRest(joint, 0); }
void        setMotion(Feature& joint, int motion);     // another kind of motion, with limits that suit it
const char* motionName(int motion);                    // "Fixed", "Turn"...

// The joints that move something: the last joint placing each body, with a motion set.
std::vector<const Feature*> movingJoints(const Document& doc, const BuildResult& r);
// A joint's value now: from `values`, or worked out from the joint driving it (motion link).
float jointValue(const Document& doc, const Feature& joint, const JointValues& values, int way = 0);
// How far to move `body` from where the model puts it, for these values (its joint and the ones under it).
Matrix bodyMotion(const Document& doc, const BuildResult& r, int body, const JointValues& values);
std::map<int, Matrix> bodyMotions(const Document& doc, const BuildResult& r, const JointValues& values);  // the same for all bodies: much quicker than one by one

// Loops: a crank, a rod and a piston are held by joints in a ring. One of them closes the ring (Feature::closes), and the
// values of the others have to be such that its two faces meet.
struct LoopModel {
    struct Step { const Feature* joint; Feature placed; };       // one joint on the way down to what everything stands on
    struct Loop { int id; Feature joint; std::vector<Step> a, b; Vector3 at, along, side; Vector3 atA, alongA, sideA; std::vector<int> keys; };  // keys: the values it depends on
    std::vector<Loop>       loops;
    std::vector<int>        keys;       // every value that can be changed to close them, in the order of the timeline
    std::vector<int>        followers;  // those that are decided by the rest of them when it plays
    float                   size = 50;  // of the parts, mm: weighs angles against distances
    bool empty() const { return loops.empty(); }
    bool has(int key) const { return std::find(keys.begin(), keys.end(), key) != keys.end(); }
    bool follows(int key) const { return std::find(followers.begin(), followers.end(), key) != followers.end(); }
};
LoopModel prepareLoops(const Document& doc, const BuildResult& r);
// The values of all the joints that these bodies stand on: for Feature::ringAt, and `then` of a component or group.
std::vector<std::pair<int, float>> valuesUnder(const Document& doc, const BuildResult& r, const std::vector<int>& bodies);
// Joints from before v1.29 leave an as-built part where it was modelled, whatever the joints under it say. This makes them
// follow from now on, without moving anything: before a value is changed.
void followFromNow(Document& doc, const BuildResult& r);
// Changes the values that aren't in `hold` until every loop is closed, starting from where they are. Returns how far apart
// the worst one still is, in mm: under kLoopClosed it worked.
constexpr float kLoopClosed = 0.01f;
float solveLoops(const Document& doc, const LoopModel& model, JointValues& values, const std::vector<int>& hold);
// The values where the model puts everything, with the loops closed. True: `values` holds what has to change.
bool closeLoops(const Document& doc, const BuildResult& r, JointValues& values, std::vector<int>& open);
// Brings the spot `at` of a body (where it is at rest) as near as possible to the line of sight through `eye` along `dir`, by
// moving `keys`. Loops stay closed and limits are kept.
void pullTo(const Document& doc, const BuildResult& r, const LoopModel& model, JointValues& values, const std::vector<int>& keys,
            int body, Vector3 at, Vector3 eye, Vector3 dir, const std::map<int, std::pair<float, float>>& limits);
// The values that decide where a body is, its own joint's first, and then what the rest of its loops hangs on.
std::vector<int> keysOf(const Document& doc, const BuildResult& r, int body);

// Where the joints under `body` put it with the values in `then`, seen from where they put it now with all hinges shut.
// Only the joints before step `end` count, with components and groups as they are at step `at`.
Matrix poseThen(const Document& doc, const BuildResult& r, int body, const std::vector<std::pair<int, float>>& then, int end, int at);

// Gravity: each moving joint (not driven by a link) swings or slides like a real part of even
// density, with a little friction, stopping (and bouncing a bit) at its limits.
struct GravityJoint {
    int     jointId = 0, way = 0;
    int     key() const { return dofKey(jointId, way); }
    double  volume = 0;        // mm^3 of the body and everything it carries
    Vector3 centre{0, 0, 0};   // their centre of mass where the model puts them
    double  second[3][3]{};    // sum of x*x^T over the material (for the turning inertia)
    float   lo = 0, hi = 0;    // where it stops (contact or From/To)
    // In a loop everything in it moves along: each body with its own mass, and the loop is closed again at every step.
    struct Part { int body; double volume; Vector3 centre; double second[3][3]; };
    std::vector<Part> ring;
};
std::vector<GravityJoint> prepareGravity(const Document& doc, const BuildResult& r,
                                         const std::map<int, std::pair<float, float>>& limits);
// Moves the simulation on by dt seconds. `speeds` holds each joint's speed (deg/s or mm/s).
void gravityStep(const Document& doc, const BuildResult& r, const std::vector<GravityJoint>& model,
                 JointValues& values, JointValues& speeds, float dt);
