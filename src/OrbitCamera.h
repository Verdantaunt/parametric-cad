#pragma once
// OrbitCamera: a CAD-style camera that circles around a target point.
//
//   Right mouse drag   -> orbit (rotate around the target)
//   Shift + middle     -> orbit too
//   Middle mouse drag  -> pan   (slide the target sideways)
//   Mouse wheel        -> zoom  (closer to what the mouse points at / further away from it)
//
// Instead of storing the camera position directly, we store
// "how far away" (distance) and "from which angle" (yaw + pitch).
// That makes orbiting trivial: just change the angles.

#include "raylib.h"

#include <optional>

class OrbitCamera {
public:
    OrbitCamera();

    // Read the mouse and move the camera. Call once per frame.
    void update();

    // The raylib camera to pass to BeginMode3D().
    const Camera3D& camera() const { return m_camera; }

    // How far the camera is from what it looks at (handy for "how big is a pixel").
    float distance() const { return m_distance; }

    // Should the mouse be ignored this frame (e.g. it is over the toolbar)?
    void setEnabled(bool enabled) { m_enabled = enabled; }

    // The point the wheel zooms towards this frame (none: the target).
    void setZoomPoint(std::optional<Vector3> p) { m_zoomTo = p; }

    // Jump to a view: look at `target` from direction (yaw, pitch) at `distance`.
    void setView(Vector3 target, float yawDeg, float pitchDeg, float distance);
    Vector3 target() const { return m_target; }
    float yaw() const { return m_yaw; }
    float pitch() const { return m_pitch; }

    // Slide what is seen this many mm sideways, so that it stands clear of a window. The view still turns around the same point.
    void slide(float mm);

    // Zoom by a factor (<1 moves closer), keeping the direction.
    void zoom(float factor);

    // Orthographic: no perspective, parallel lines stay parallel (like a drawing).
    void setOrtho(bool on) { m_ortho = on; recalculatePosition(); }
    // Angle of view, degrees up and down. What is at the target stays the same size: the eye moves closer or further away.
    void setLens(float degrees) { if (degrees != m_lens) { m_lens = degrees; recalculatePosition(); } }
    bool orthoChosen() const { return m_ortho; }
    // What is on the screen now. The perspective is also left out while looking straight at a side of the part or at a sketch, as in
    // Fusion: a sketch at the bottom of a tall part would otherwise look smaller than the part drawn from it.
    bool ortho() const;
    void faceOn(float yawDeg, float pitchDeg) { m_faceYaw = yawDeg; m_facePitch = pitchDeg; recalculatePosition(); }  // this direction is straight at something
    Vector3 nearer(Vector3 p, float part) const;  // p moved this part of the viewing distance towards the eye: a line drawn there isn't lost in the face it lies on

    // Settings: how fast a right drag turns the view, and which way the wheel zooms.
    float orbitSpeed = 1.0f;
    bool  invertZoom = false;

private:
    void recalculatePosition();
    void turn(float yaw, float pitch);  // to these angles, around the pivot when there is one
    Vector3 sideways() const;           // to the right on the screen

    Camera3D m_camera{};
    Vector3  m_target{0.0f, 0.0f, 0.0f};
    float    m_distance = 250.0f;  // distance from target, in mm
    float    m_yaw      = 35.0f;   // degrees, rotation around the up axis
    float    m_pitch    = 35.0f;   // degrees, how far above the ground we look from
    bool     m_enabled  = true;
    bool     m_ortho    = false;
    float    m_lens     = 45.0f;
    float    m_faceYaw = 0, m_facePitch = 0;
    std::optional<Vector3> m_zoomTo;
    std::optional<Vector3> m_pivot;    // what the view turns around after slide(). Else the target
};
