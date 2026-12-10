// Texture painting on the model: a stack of layers over the imported textures, brush strokes on the surface,
// and undo. Pure CPU, so every platform shares it; the renderer only uploads the composite where it changed.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "history.h"

namespace avi {

// One piece of the model drawn with one paintable texture. The arrays stay owned by the scene.
struct PaintSurface {
    const float* positions = nullptr;   // xyz per vertex, world space
    const float* uvs = nullptr;         // uv per vertex, sampled the way GL samples: row = v * height
    const uint32_t* indices = nullptr;  // 3 per triangle
    uint32_t vertexCount = 0;
    uint32_t triangleCount = 0;
    int texture = -1;                   // index from Painter::addTexture
    // Polygon selection, one byte per triangle of this surface: paint stays on nonzero ones. Null paints all.
    const uint8_t* selected = nullptr;
};

// The camera when a stroke starts.
struct PaintView {
    float viewProjection[16];  // column-major
    float eye[3];
    float pixelAngle;          // world size of one screen pixel at distance 1
    int width, height;         // viewport in pixels
};

struct PixelRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // x1, y1 exclusive
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    void add(const PixelRect& r);
};

// The nearest surface under a screen point, and its normal facing the camera. For the brush cursor.
bool pickSurface(const std::vector<PaintSurface>& surfaces, const PaintView& view, float x, float y,
                 float point[3], float normal[3]);

class Painter {
public:
    // Undo steps go into the app's shared history.
    explicit Painter(History& history);
    ~Painter();

    // ---- textures (one per paintable material), straight-alpha RGBA8, rows as uploaded to GL

    // Drops every texture, layer and history step.
    void reset();
    // Adds a texture; its pixels become the bottom layer. Returns the texture index.
    int addTexture(int width, int height, const uint8_t* rgba);
    int textureCount() const;

    // ---- layers, bottom first. They span the whole model: each layer keeps one image per texture.

    int layerCount() const;
    int activeLayer() const;
    void setActiveLayer(int layer);
    bool layerVisible(int layer) const;
    void setLayerVisible(int layer, bool visible);  // undoable
    void addLayer();                                // above the active one, undoable
    void deleteLayer(int layer);                    // undoable; the last layer stays
    void moveLayer(int from, int to);               // undoable
    // A size x size RGBA8 preview of a layer (straight alpha), from the texture it was last painted on.
    void thumbnail(int layer, int size, uint8_t* out) const;
    // Raised whenever layers or pixels change, so the UI can redraw its previews.
    uint32_t version() const;

    // ---- strokes

    // Starts a stroke at a screen point. False when the point misses the model (the stroke doesn't start).
    // radius is the brush radius on the model, in world units, so the paint is the same size at any zoom.
    bool beginStroke(const std::vector<PaintSurface>& surfaces, const PaintView& view, float x, float y,
                     uint32_t rgba, float radius);
    void strokeTo(float x, float y);
    // Keeps the paint and records one undo step.
    void endStroke();
    // Takes the stroke back, as if it never happened.
    void cancelStroke();
    bool inStroke() const;

    // ---- display

    // The composite of every visible layer. Calls back for each texture with a changed area, then forgets it.
    using Upload = std::function<void(int texture, int width, int height, const PixelRect& changed, const uint8_t* rgba)>;
    void takeChanges(const Upload& upload);
    // Everything needs uploading again, for example after the GL context was lost.
    void markAllChanged();

    // ---- exchange with Unity (.mavi files). Pixels are copies, straight-alpha RGBA8, rows as uploaded to GL.

    int textureWidth(int texture) const;
    int textureHeight(int texture) const;
    // The composite of every visible layer.
    std::vector<uint8_t> compositeImage(int texture) const;
    // One layer's pixels on a texture; empty when nothing was ever painted there.
    std::vector<uint8_t> layerImage(int layer, int texture) const;
    // Sets every layer's visibility and replaces the layers above the bottom one, without an undo step.
    // images[k][t] is layer k + 1 on texture t: width * height * 4 bytes, or empty.
    void importLayers(const std::vector<bool>& visible, const std::vector<std::vector<std::vector<uint8_t>>>& images);

    // ---- saving: every layer of every texture, compressed. Load keeps nothing unless it matches the textures.

    bool save(const char* path) const;
    bool load(const char* path);

private:
    struct Texture;
    struct Layer;
    struct Stroke;

    void composite(int texture, const PixelRect& r);
    void compositeAll();
    std::vector<uint8_t>& layerPixels(Layer& layer, int texture);
    bool hitTest(float x, float y, float out[3]) const;
    void paintSegment(const float a[3], const float b[3]);
    void restoreStroke();

    mutable std::mutex mutex_;
    std::vector<std::unique_ptr<Texture>> textures_;
    std::vector<std::shared_ptr<Layer>> layers_;
    int active_ = 0;
    uint32_t version_ = 1;
    std::unique_ptr<Stroke> stroke_;
    History& history_;
};

}  // namespace avi
