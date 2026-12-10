// Draws the viewport. The GL ES backend serves Android; iPhone will get a Metal backend behind the same calls.
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "camera.h"
#include "scene.h"

namespace avi {

class Renderer {
public:
    // Render thread.
    void surfaceCreated();
    void resize(int width, int height);
    void draw();
    // RGBA8 of the last frame, rows top to bottom. Render thread, right after draw().
    std::vector<uint8_t> readPixels(int* width, int* height);
    // GL texture of a material's texture, for tools that paint into it. 0 when it has none. Render thread.
    unsigned materialTexture(int material) const;

    // Extra passes drawn after the model, in order, on the render thread, with the frame's view-projection.
    using Overlay = std::function<void(const float viewProjection[16])>;
    void addOverlay(Overlay overlay);
    // Runs on the render thread before every frame, once the scene is on the GPU, with its GL textures (one per
    // Scene::textures), so a tool can update them.
    using BeforeDraw = std::function<void(const Scene* drawn, const std::vector<unsigned>& textures)>;
    void addBeforeDraw(BeforeDraw hook);

    // Any thread. The scene is uploaded on the next draw.
    void setScene(std::shared_ptr<Scene> scene);
    std::shared_ptr<Scene> scene();
    void setMeshVisible(int mesh, bool visible);
    // Points the camera at the whole scene.
    void frameScene();

    void orbit(float dx, float dy);
    void zoom(float scale);
    void pan(float dx, float dy);
    // x, y: pixels from the view's top left.
    void zoomAt(float scale, float x, float y);
    CameraState camera();
    void setCamera(const CameraState& s);
    void viewProjection(float out[16]);

private:
    struct GpuMesh {
        unsigned vao = 0, vbo = 0, ibo = 0;
    };

    void upload();
    void release();

    std::mutex mutex_;
    Camera camera_;
    int width_ = 1, height_ = 1;

    std::shared_ptr<Scene> scene_;      // what the UI set, guarded by mutex_
    std::shared_ptr<Scene> drawn_;      // what is on the GPU, render thread only
    std::vector<char> visible_;         // per mesh, guarded by mutex_
    std::vector<GpuMesh> meshes_;
    std::vector<unsigned> textures_;
    std::vector<Overlay> overlays_;
    std::vector<BeforeDraw> beforeDraw_;
    unsigned program_ = 0;
    int uMvp_ = -1, uColor_ = -1, uUseTexture_ = -1, uTexture_ = -1;
};

}  // namespace avi
