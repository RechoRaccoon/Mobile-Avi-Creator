// Orbit camera shared by every platform: one finger orbits, pinch zooms, two fingers pan.
// Orbiting turns the view around a pivot on the model (the point under the finger), so the model turns in place
// instead of the camera looking around.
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
    // How far the picture is turned on the screen, in degrees clockwise: 0, 90, 180 or 270. The app stays in
    // portrait, so when the phone is held sideways the picture turns to stay upright. Not saved with the camera.
    int roll = 0;

    // dx, dy: finger movement as a fraction of the view height, as the user sees the view.
    void orbit(float dx, float dy);
    // Same, turning around `pivot` instead of the target: the pivot stays where it is on screen.
    void orbitAround(float dx, float dy, const float pivot[3]);
    // Turns to an absolute yaw and pitch around `pivot`.
    void turnTo(float yaw, float pitch, const float pivot[3]);
    // scale > 1 moves closer.
    void zoom(float scale);
    // dx, dy: finger movement as a fraction of the view height.
    void pan(float dx, float dy);
    // Zooms toward a point on screen, which stays under the cursor. x, y: -1..1 from the view's left and bottom,
    // as the user sees it; aspect likewise.
    void zoomAt(float scale, float x, float y, float aspect);

    // Column-major view-projection matrix for a surface of width / height, turned by `roll`.
    void viewProjection(float aspect, float out[16]) const;
    void eye(float out[3]) const;
    // Ray from the eye through a point of the view; x, y run 0..1 from the top left corner.
    void ray(float x, float y, float aspect, float origin[3], float direction[3]) const;
};

}  // namespace avi
