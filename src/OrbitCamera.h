#pragma once
// OrbitCamera: a CAD-style camera that circles around a target point.
//
//   Right mouse drag   -> orbit (rotate around the target)
//   Middle mouse drag  -> pan   (slide the target sideways)
//   Mouse wheel        -> zoom  (move closer / further away)
//
// Instead of storing the camera position directly, we store
// "how far away" (distance) and "from which angle" (yaw + pitch).
// That makes orbiting trivial: just change the angles.

#include "raylib.h"

class OrbitCamera {
public:
    OrbitCamera();

    // Read the mouse and move the camera. Call once per frame.
    void update();

    // The raylib camera to pass to BeginMode3D().
    const Camera3D& camera() const { return m_camera; }

private:
    void recalculatePosition();

    Camera3D m_camera{};
    Vector3  m_target{0.0f, 0.0f, 0.0f};
    float    m_distance = 12.0f;   // distance from target
    float    m_yaw      = 45.0f;   // degrees, rotation around the up axis
    float    m_pitch    = 30.0f;   // degrees, how far above the ground we look from
};
