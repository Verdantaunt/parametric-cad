#include "OrbitCamera.h"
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

    // Orbit: right mouse button
    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        const float sensitivity = 0.3f * orbitSpeed;  // degrees per pixel
        m_yaw   -= mouseDelta.x * sensitivity;
        m_pitch += mouseDelta.y * sensitivity;
        // Stop at straight up/down, otherwise the view flips over.
        m_pitch = Clamp(m_pitch, -kSteepest, kSteepest);
    }

    // Pan: middle mouse button
    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
        Vector3 forward = Vector3Normalize(Vector3Subtract(m_target, m_camera.position));
        Vector3 right   = Vector3Normalize(Vector3CrossProduct(forward, m_camera.up));
        Vector3 up      = Vector3CrossProduct(right, forward);

        // Pan faster when zoomed out, so it always feels the same.
        float speed = m_distance * 0.0015f;
        m_target = Vector3Add(m_target, Vector3Scale(right, -mouseDelta.x * speed));
        m_target = Vector3Add(m_target, Vector3Scale(up,     mouseDelta.y * speed));
    }

    // Zoom: mouse wheel. Multiplying (not adding) makes zoom feel smooth
    // both close up and far away.
    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) {
        m_distance *= ((wheel > 0.0f) != invertZoom) ? 0.9f : 1.1f;
        m_distance = Clamp(m_distance, 5.0f, 5000.0f);
    }

    recalculatePosition();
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
    if (m_ortho) {
        // same framing as the 45 degree perspective view at this distance; the eye sits far back so nothing is clipped
        m_camera.projection = CAMERA_ORTHOGRAPHIC;
        m_camera.fovy       = 2.0f * m_distance * tanf(22.5f * DEG2RAD);
        m_camera.position   = Vector3Add(m_target, Vector3Scale(offset, (m_distance * 4 + 2000.0f) / m_distance));
    } else {
        m_camera.projection = CAMERA_PERSPECTIVE;
        m_camera.fovy       = 45.0f;
        m_camera.position   = Vector3Add(m_target, offset);
    }
}

void OrbitCamera::setView(Vector3 target, float yawDeg, float pitchDeg, float distance) {
    m_target   = target;
    m_yaw      = yawDeg;
    m_pitch    = Clamp(pitchDeg, -kSteepest, kSteepest);
    m_distance = Clamp(distance, 5.0f, 5000.0f);
    recalculatePosition();
}

void OrbitCamera::zoom(float factor) {
    m_distance = Clamp(m_distance * factor, 5.0f, 5000.0f);
    recalculatePosition();
}
