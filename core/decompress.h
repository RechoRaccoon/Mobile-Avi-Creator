// Whole-buffer decompression for the importers.
#pragma once

#include <cstdint>
#include <vector>

namespace avi {

// If the bytes are gzip or zstd, replaces them with what they decompress to. False if they are damaged.
bool decompressInPlace(std::vector<uint8_t>& data);

}  // namespace avi
