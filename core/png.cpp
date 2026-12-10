#include "png.h"

#include <zlib.h>

#include <cstring>

namespace avi {
namespace {

void put32be(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 3; i >= 0; i--) out.push_back(uint8_t(v >> (i * 8)));
}

void chunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, size_t size) {
    put32be(out, uint32_t(size));
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    if (size) out.insert(out.end(), data, data + size);
    uLong crc = crc32(0L, out.data() + start, uInt(out.size() - start));
    put32be(out, uint32_t(crc));
}

}  // namespace

std::vector<uint8_t> encodePng(int width, int height, const uint8_t* rgba) {
    if (width <= 0 || height <= 0 || !rgba) return {};
    size_t row = size_t(width) * 4;
    // Each row starts with filter 0 (none); zlib does the rest. Fast, and the files are only in transit.
    std::vector<uint8_t> raw((row + 1) * size_t(height));
    for (int y = 0; y < height; y++) {
        raw[(row + 1) * y] = 0;
        std::memcpy(&raw[(row + 1) * y + 1], rgba + row * y, row);
    }
    uLongf size = compressBound(uLong(raw.size()));
    std::vector<uint8_t> z(size);
    if (compress2(z.data(), &size, raw.data(), uLong(raw.size()), 6) != Z_OK) return {};

    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    uint8_t ihdr[13];
    for (int i = 0; i < 4; i++) {
        ihdr[i] = uint8_t(uint32_t(width) >> ((3 - i) * 8));
        ihdr[4 + i] = uint8_t(uint32_t(height) >> ((3 - i) * 8));
    }
    ihdr[8] = 8;   // bits per channel
    ihdr[9] = 6;   // RGBA
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk(out, "IHDR", ihdr, sizeof ihdr);
    chunk(out, "IDAT", z.data(), size);
    chunk(out, "IEND", nullptr, 0);
    return out;
}

}  // namespace avi
