#include "camera.h"

#include <algorithm>
#include <cmath>

namespace avi {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kMaxPitch = kPi * 0.5f - 0.01f;

void cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

void normalize(float v[3]) {
    float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.0f) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

// Camera basis: forward (eye to target), right, up.
void basis(const CameraState& s, float f[3], float r[3], float u[3]) {
    float cp = std::cos(s.pitch);
    f[0] = -cp * std::sin(s.yaw);
    f[1] = -std::sin(s.pitch);
    f[2] = -cp * std::cos(s.yaw);
    const float worldUp[3] = {0.0f, 1.0f, 0.0f};
    cross(f, worldUp, r);
    normalize(r);
    cross(r, f, u);
}

}  // namespace

void Camera::orbit(float dx, float dy) {
    state.yaw -= dx * kPi;
    state.pitch = std::clamp(state.pitch + dy * kPi, -kMaxPitch, kMaxPitch);
}

void Camera::orbitAround(float dx, float dy, const float pivot[3]) {
    turnTo(state.yaw - dx * kPi, state.pitch + dy * kPi, pivot);
}

void Camera::turnTo(float yaw, float pitch, const float pivot[3]) {
    // Where the pivot sits in the view now: across, up and in depth from the eye.
    float f[3], r[3], u[3], e[3];
    basis(state, f, r, u);
    eye(e);
    float p[3] = {pivot[0] - e[0], pivot[1] - e[1], pivot[2] - e[2]};
    float a = p[0] * r[0] + p[1] * r[1] + p[2] * r[2];
    float b = p[0] * u[0] + p[1] * u[1] + p[2] * u[2];
    float c = p[0] * f[0] + p[1] * f[1] + p[2] * f[2];
    state.yaw = yaw;
    state.pitch = std::clamp(pitch, -kMaxPitch, kMaxPitch);
    if (!(c > state.distance * 1e-3f)) return;  // the pivot is behind the eye: turn around the target instead
    // Turn the whole view rigidly around the pivot: it keeps its place on screen. The target moves to the pivot's
    // depth, so zooming and panning afterwards are measured at the model too.
    float f2[3], r2[3], u2[3];
    basis(state, f2, r2, u2);
    for (int i = 0; i < 3; i++) {
        float eye2 = pivot[i] - (a * r2[i] + b * u2[i] + c * f2[i]);
        state.target[i] = eye2 + f2[i] * c;
    }
    state.distance = c;
}

void Camera::zoom(float scale) {
    if (scale <= 0.0f) return;
    state.distance = std::clamp(state.distance / scale, 0.01f, 5000.0f);
}

void Camera::pan(float dx, float dy) {
    float f[3], r[3], u[3];
    basis(state, f, r, u);
    // Size of the view height at the target's distance, so the model follows the fingers.
    float h = 2.0f * state.distance * std::tan(kFov * 0.5f);
    for (int i = 0; i < 3; i++) state.target[i] += (-dx * r[i] + dy * u[i]) * h;
}

void Camera::zoomAt(float scale, float x, float y, float aspect) {
    if (scale <= 0.0f) return;
    float before = state.distance;
    zoom(scale);
    // The point under the cursor at the target's depth. The view shrinks with the distance, so moving the target
    // toward that point by the same share keeps it under the cursor.
    float f[3], r[3], u[3];
    basis(state, f, r, u);
    float halfH = before * std::tan(kFov * 0.5f);
    float share = 1.0f - state.distance / before;
    for (int i = 0; i < 3; i++) state.target[i] += (x * aspect * r[i] + y * u[i]) * halfH * share;
}

void Camera::eye(float out[3]) const {
    float f[3], r[3], u[3];
    basis(state, f, r, u);
    for (int i = 0; i < 3; i++) out[i] = state.target[i] - f[i] * state.distance;
}

void Camera::ray(float x, float y, float aspect, float origin[3], float direction[3]) const {
    float f[3], r[3], u[3];
    basis(state, f, r, u);
    eye(origin);
    float t = std::tan(kFov * 0.5f);
    float sx = (x * 2.0f - 1.0f) * t * aspect, sy = (1.0f - y * 2.0f) * t;
    for (int i = 0; i < 3; i++) direction[i] = f[i] + r[i] * sx + u[i] * sy;
    normalize(direction);
}

void Camera::viewProjection(float aspect, float out[16]) const {
    float f[3], r[3], u[3], e[3];
    basis(state, f, r, u);
    eye(e);

    float view[16] = {
        r[0], u[0], -f[0], 0.0f,
        r[1], u[1], -f[1], 0.0f,
        r[2], u[2], -f[2], 0.0f,
        -(r[0] * e[0] + r[1] * e[1] + r[2] * e[2]),
        -(u[0] * e[0] + u[1] * e[1] + u[2] * e[2]),
        (f[0] * e[0] + f[1] * e[1] + f[2] * e[2]),
        1.0f,
    };

    // Sideways, the picture the user sees is as wide as the surface is tall.
    bool side = roll == 90 || roll == 270;
    if (side) aspect = 1.0f / aspect;
    float n = state.distance * 0.01f, fa = state.distance * 100.0f;
    float t = 1.0f / std::tan(kFov * 0.5f);
    float proj[16] = {
        t / aspect, 0, 0, 0,
        0, t, 0, 0,
        0, 0, (fa + n) / (n - fa), -1,
        0, 0, 2 * fa * n / (n - fa), 0,
    };

    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += proj[k * 4 + rr] * view[c * 4 + k];
            out[c * 4 + rr] = s;
        }

    // Turn the picture on the surface: rows x and y of clip space trade places.
    if (roll == 0) return;
    for (int c = 0; c < 4; c++) {
        float x = out[c * 4], y = out[c * 4 + 1];
        if (roll == 90) { out[c * 4] = -y; out[c * 4 + 1] = x; }
        else if (roll == 270) { out[c * 4] = y; out[c * 4 + 1] = -x; }
        else { out[c * 4] = -x; out[c * 4 + 1] = -y; }
    }
}

}  // namespace avi
