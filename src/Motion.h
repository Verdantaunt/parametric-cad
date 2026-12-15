#pragma once
// Motion study: moving joints driven by hand, played back and forth, or swinging under gravity.
// Each moving joint has a value (turn in degrees, gap in mm, hinge opening in degrees). A body is
// drawn moved by its own joint and by every joint under it (a knob on a lid swings with the lid).

#include "Modeler.h"
#include <map>
#include <utility>
#include <vector>

using JointValues = std::map<int, float>;  // joint id -> value; joints not in the map rest where the model puts them

// The joints that move something: the last joint placing each body, with a motion set.
std::vector<const Feature*> movingJoints(const Document& doc, const BuildResult& r);
// A joint's value now: from `values`, or worked out from the joint driving it (motion link).
float jointValue(const Document& doc, const Feature& joint, const JointValues& values);
// How far to move `body` from where the model puts it, for these values (its joint and the ones under it).
Matrix bodyMotion(const Document& doc, const BuildResult& r, int body, const JointValues& values);

// Gravity: each moving joint (not driven by a link) swings or slides like a real part of even
// density, with a little friction, stopping (and bouncing a bit) at its limits.
struct GravityJoint {
    int     jointId = 0;
    double  volume = 0;        // mm^3 of the body and everything it carries
    Vector3 centre{0, 0, 0};   // their centre of mass where the model puts them
    double  second[3][3]{};    // sum of x*x^T over the material (for the turning inertia)
    float   lo = 0, hi = 0;    // where it stops (contact or From/To)
};
std::vector<GravityJoint> prepareGravity(const Document& doc, const BuildResult& r,
                                         const std::map<int, std::pair<float, float>>& limits);
// Moves the simulation on by dt seconds. `speeds` holds each joint's speed (deg/s or mm/s).
void gravityStep(const Document& doc, const BuildResult& r, const std::vector<GravityJoint>& model,
                 JointValues& values, JointValues& speeds, float dt);
