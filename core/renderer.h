// Draws the viewport. The GL ES backend serves Android; iPhone will get a Metal backend behind the same calls.
#pragma once

#include <mutex>

#include "camera.h"

namespace avi {

class Renderer {
public:
    void surfaceCreated();
    void resize(int width, int height);
    void draw();

    // Called from the UI thread while drawing happens on the render thread.
    void orbit(float dx, float dy);
    void zoom(float scale);
    void pan(float dx, float dy);
    // x, y: pixels from the view's top left.
    void zoomAt(float scale, float x, float y);
    CameraState camera();
    void setCamera(const CameraState& s);

private:
    std::mutex mutex_;
    Camera camera_;
    int width_ = 1, height_ = 1;
};

}  // namespace avi
