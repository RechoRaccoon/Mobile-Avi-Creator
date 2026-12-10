// Shared by the importers: turns triangles into a deduplicated Mesh, and decodes images into Textures.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "scene.h"

namespace avi {

class MeshBuilder {
public:
    struct Corner {
        float p[3];
        float uv[2];
    };

    explicit MeshBuilder(std::string name) { mesh_.name = std::move(name); }

    // Triangles added after this call use the material, until the next call.
    void beginPart(int material);
    void addTriangle(const Corner& a, const Corner& b, const Corner& c, uint32_t face);
    // Moves the mesh into the scene, merging corners that share position and uv. False if it had no triangles.
    bool finish(Scene& scene);

private:
    void closePart();

    Mesh mesh_;
    std::vector<Corner> corners_;
    Submesh part_;
    bool open_ = false;
};

// Decodes PNG, JPG, TGA, BMP or PSD bytes. Returns the texture's index in the scene, or -1.
int addTexture(Scene& scene, const std::string& name, const uint8_t* bytes, size_t size);

// Starts bounds at nothing, before meshes are added.
void resetBounds(Scene& scene);

}  // namespace avi
