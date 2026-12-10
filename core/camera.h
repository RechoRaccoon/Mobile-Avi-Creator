// Orbit camera shared by every platform: one finger orbits, pinch zooms, two fingers pan.
#pragma once

namespace avi {

struct CameraState {
    float yaw = 0.6f;       // radians around the vertical axis
    float pitch = 0.25f;    // radians above the horizon
    float distance = 3.0f;  // from the target
    float target[3] = {0.0f, 1.0f, 0.0f};
};

class Camera {
public:
    static constexpr float kFov = 0.7f;  // vertical field of view, radians

    CameraState state;

    // dx, dy: finger movement as a fraction of the view height.
    void orbit(float dx, float dy);
    // scale > 1 moves closer.
    void zoom(float scale);
    // dx, dy: finger movement as a fraction of the view height.
    void pan(float dx, float dy);
    // Zooms toward a point on screen, which stays under the cursor. x, y: -1..1 from the view's left and bottom.
    void zoomAt(float scale, float x, float y, float aspect);

    // Column-major view-projection matrix for an aspect ratio of width / height.
    void viewProjection(float aspect, float out[16]) const;
    void eye(float out[3]) const;
    // Ray from the eye through a point of the view; x, y run 0..1 from the top left corner.
    void ray(float x, float y, float aspect, float origin[3], float direction[3]) const;
};

}  // namespace avi
