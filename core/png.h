// PNG encoding for paint sent back to Unity. Decoding goes through stb_image (scene_build.cpp).
#pragma once

#include <cstdint>
#include <vector>

namespace avi {

// width * height RGBA8 pixels, rows top first, as an 8-bit RGBA PNG. Empty on failure.
std::vector<uint8_t> encodePng(int width, int height, const uint8_t* rgba);

}  // namespace avi
