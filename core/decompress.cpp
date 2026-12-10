#include "decompress.h"

#include <zlib.h>

#include "third_party/zstd.h"

namespace avi {
namespace {

bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    z_stream z = {};
    if (inflateInit2(&z, 15 + 32) != Z_OK) return false;
    z.next_in = const_cast<Bytef*>(in.data());
    z.avail_in = uInt(in.size());
    out.clear();
    std::vector<uint8_t> chunk(1 << 20);
    int r;
    do {
        z.next_out = chunk.data();
        z.avail_out = uInt(chunk.size());
        r = inflate(&z, Z_NO_FLUSH);
        if (r != Z_OK && r != Z_STREAM_END) { inflateEnd(&z); return false; }
        out.insert(out.end(), chunk.data(), chunk.data() + (chunk.size() - z.avail_out));
        // Concatenated gzip members continue as one stream.
        if (r == Z_STREAM_END && z.avail_in > 0) { inflateReset(&z); r = Z_OK; }
    } while (r != Z_STREAM_END);
    inflateEnd(&z);
    return true;
}

bool unzstd(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    ZSTD_DStream* s = ZSTD_createDStream();
    if (!s) return false;
    ZSTD_initDStream(s);
    out.clear();
    std::vector<uint8_t> chunk(ZSTD_DStreamOutSize());
    ZSTD_inBuffer input = {in.data(), in.size(), 0};
    while (input.pos < input.size) {
        ZSTD_outBuffer output = {chunk.data(), chunk.size(), 0};
        size_t r = ZSTD_decompressStream(s, &output, &input);
        if (ZSTD_isError(r)) { ZSTD_freeDStream(s); return false; }
        out.insert(out.end(), chunk.data(), chunk.data() + output.pos);
    }
    // Flush what is still buffered.
    for (;;) {
        ZSTD_outBuffer output = {chunk.data(), chunk.size(), 0};
        size_t r = ZSTD_decompressStream(s, &output, &input);
        if (ZSTD_isError(r)) { ZSTD_freeDStream(s); return false; }
        out.insert(out.end(), chunk.data(), chunk.data() + output.pos);
        if (output.pos < output.size) break;
    }
    ZSTD_freeDStream(s);
    return true;
}

}  // namespace

bool decompressInPlace(std::vector<uint8_t>& data) {
    std::vector<uint8_t> out;
    if (data.size() >= 2 && data[0] == 0x1f && data[1] == 0x8b) {
        if (!gunzip(data, out)) return false;
    } else if (data.size() >= 4 && data[0] == 0x28 && data[1] == 0xb5 && data[2] == 0x2f && data[3] == 0xfd) {
        if (!unzstd(data, out)) return false;
    } else {
        return true;
    }
    data.swap(out);
    return true;
}

}  // namespace avi
