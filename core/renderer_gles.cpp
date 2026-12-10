#include "renderer.h"

#include <GLES3/gl3.h>

namespace avi {

void Renderer::surfaceCreated() {
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::resize(int width, int height) {
    std::lock_guard<std::mutex> lock(mutex_);
    width_ = width > 0 ? width : 1;
    height_ = height > 0 ? height : 1;
    glViewport(0, 0, width_, height_);
}

void Renderer::draw() {
    float viewProjection[16];
    {
        std::lock_guard<std::mutex> lock(mutex_);
        camera_.viewProjection(float(width_) / float(height_), viewProjection);
    }
    (void)viewProjection;  // used once a model is loaded
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void Renderer::orbit(float dx, float dy) { std::lock_guard<std::mutex> l(mutex_); camera_.orbit(dx, dy); }
void Renderer::zoom(float scale) { std::lock_guard<std::mutex> l(mutex_); camera_.zoom(scale); }
void Renderer::pan(float dx, float dy) { std::lock_guard<std::mutex> l(mutex_); camera_.pan(dx, dy); }
void Renderer::zoomAt(float scale, float x, float y) {
    std::lock_guard<std::mutex> l(mutex_);
    float w = float(width_), h = float(height_);
    camera_.zoomAt(scale, x / w * 2.0f - 1.0f, 1.0f - y / h * 2.0f, w / h);
}
CameraState Renderer::camera() { std::lock_guard<std::mutex> l(mutex_); return camera_.state; }
void Renderer::setCamera(const CameraState& s) { std::lock_guard<std::mutex> l(mutex_); camera_.state = s; }

}  // namespace avi
