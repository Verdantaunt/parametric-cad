#include "OrbitCamera.h"
#include <cmath>
#include "raymath.h"   // Vector3 maths helpers (add, scale, cross product...)

const float kSteepest = 89.95f;  // straight down as far as the eye can tell, but "up" still has a direction

OrbitCamera::OrbitCamera() {
    m_camera.up         = {0.0f, 1.0f, 0.0f};  // Y points up
    m_camera.fovy       = 45.0f;               // field of view in degrees
    m_camera.projection = CAMERA_PERSPECTIVE;
    recalculatePosition();
}

void OrbitCamera::update() {
    if (!m_enabled) { recalculatePosition(); return; }
    Vector2 mouseDelta = GetMouseDelta();  // how far the mouse moved this frame

    // Orbit: right mouse button, or Shift and the middle one like in Fusion
    const bool shiftMiddle = IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || shiftMiddle) {
        const float sensitivity = 0.3f * orbitSpeed;  // degrees per pixel
        turn(m_yaw - mouseDelta.x * sensitivity, m_pitch + mouseDelta.y * sensitivity);
    }

    // Pan: middle mouse button
    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) && !shiftMiddle) {
        if (mouseDelta.x != 0 || mouseDelta.y != 0) m_pivot.reset();
        Vector3 forward = Vector3Normalize(Vector3Subtract(m_target, m_camera.position));
        Vector3 right   = Vector3Normalize(Vector3CrossProduct(forward, m_camera.up));
        Vector3 up      = Vector3CrossProduct(right, forward);

        // mm in one pixel at the target, so what is there stays under the mouse
        float speed = 2.0f * tanf(22.5f * DEG2RAD) * m_distance / (float)GetScreenHeight();
        m_target = Vector3Add(m_target, Vector3Scale(right, -mouseDelta.x * speed));
        m_target = Vector3Add(m_target, Vector3Scale(up,     mouseDelta.y * speed));
    }

    // Zoom: mouse wheel. Multiplying (not adding) makes zoom feel smooth
    // both close up and far away.
    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) {
        const float was = m_distance;
        m_distance = Clamp(m_distance * (((wheel > 0.0f) != invertZoom) ? 0.9f : 1.0f / 0.9f), 5.0f, 5000.0f);
        // Everything shrinks towards that point, so it stays where it is on the screen.
        if (m_zoomTo) m_target = Vector3Add(*m_zoomTo, Vector3Scale(Vector3Subtract(m_target, *m_zoomTo), m_distance / was));
    }

    recalculatePosition();
}

bool OrbitCamera::ortho() const {
    const float turn = std::fabs(std::remainder(m_yaw, 90.0f));
    return m_ortho || std::fabs(m_pitch) >= kSteepest - 0.001f || (std::fabs(m_pitch) < 0.001f && turn < 0.001f) ||
           (std::fabs(m_pitch - m_facePitch) < 0.001f && std::fabs(std::remainder(m_yaw - m_faceYaw, 360.0f)) < 0.001f);
}

void OrbitCamera::recalculatePosition() {
    // Turn (yaw, pitch, distance) into an x/y/z position.
    // This is "spherical coordinates": imagine standing on a ball around the target.
    float yawRad   = m_yaw   * DEG2RAD;
    float pitchRad = m_pitch * DEG2RAD;

    Vector3 offset = {
        m_distance * cosf(pitchRad) * sinf(yawRad),
        m_distance * sinf(pitchRad),
        m_distance * cosf(pitchRad) * cosf(yawRad),
    };

    m_camera.target   = m_target;
    if (ortho()) {
        // same framing as the 45 degree perspective view at this distance; the eye sits far back so nothing is clipped
        m_camera.projection = CAMERA_ORTHOGRAPHIC;
        m_camera.fovy       = 2.0f * m_distance * tanf(22.5f * DEG2RAD);
        m_camera.position   = Vector3Add(m_target, Vector3Scale(offset, (m_distance * 4 + 2000.0f) / m_distance));
    } else {
        m_camera.projection = CAMERA_PERSPECTIVE;
        m_camera.fovy       = m_lens;
        m_camera.position   = Vector3Add(m_target, Vector3Scale(offset, tanf(22.5f * DEG2RAD) / tanf(m_lens / 2 * DEG2RAD)));
    }
}

Vector3 OrbitCamera::nearer(Vector3 p, float part) const {
    const Vector3 to = Vector3Subtract(m_camera.position, p);
    // the eye of the orthographic view is far behind where it seems to be
    return Vector3Add(p, Vector3Scale(to, ortho() ? part * m_distance / std::max(Vector3Length(to), 1e-6f) : part));
}

void OrbitCamera::setView(Vector3 target, float yawDeg, float pitchDeg, float distance) {
    if (target.x != m_target.x || target.y != m_target.y || target.z != m_target.z) m_pivot.reset();  // (the same: only turned)
    m_target   = target;
    turn(yawDeg, pitchDeg);
    m_distance = Clamp(distance, 5.0f, 5000.0f);
    recalculatePosition();
}

Vector3 OrbitCamera::sideways() const { return {cosf(m_yaw * DEG2RAD), 0, -sinf(m_yaw * DEG2RAD)}; }

void OrbitCamera::turn(float yaw, float pitch) {
    const Vector3 off = m_pivot ? Vector3Subtract(m_target, *m_pivot) : Vector3{0, 0, 0};
    // towards the eye, and up on the screen
    auto towards = [&] { const float y = m_yaw * DEG2RAD, p = m_pitch * DEG2RAD; return Vector3{cosf(p) * sinf(y), sinf(p), cosf(p) * cosf(y)}; };
    auto upwards = [&] { return Vector3CrossProduct(towards(), sideways()); };
    const float right = Vector3DotProduct(off, sideways()), up = Vector3DotProduct(off, upwards()), near = Vector3DotProduct(off, towards());
    m_yaw = yaw;
    m_pitch = Clamp(pitch, -kSteepest, kSteepest);  // stop at straight up/down, otherwise the view flips over
    if (m_pivot) m_target = Vector3Add(Vector3Add(*m_pivot, Vector3Scale(sideways(), right)), Vector3Add(Vector3Scale(upwards(), up), Vector3Scale(towards(), near)));
}

void OrbitCamera::slide(float mm) {
    if (!m_pivot) m_pivot = m_target;
    m_target = Vector3Add(m_target, Vector3Scale(sideways(), mm));
    recalculatePosition();
}

void OrbitCamera::zoom(float factor) {
    m_distance = Clamp(m_distance * factor, 5.0f, 5000.0f);
    recalculatePosition();
}
