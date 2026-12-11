// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#include <cstdio>
#include <vector>

#include <zlib.h>

#include "png.h"

namespace sim {

namespace {

void put32(std::vector<uint8_t> &out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value >> 24));
    out.push_back(static_cast<uint8_t>(value >> 16));
    out.push_back(static_cast<uint8_t>(value >> 8));
    out.push_back(static_cast<uint8_t>(value));
}

void chunk(std::vector<uint8_t> &out, const char *type, const uint8_t *data, size_t length) {
    put32(out, static_cast<uint32_t>(length));
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data, data + length);
    uint32_t crc = static_cast<uint32_t>(crc32(0, out.data() + start, static_cast<uInt>(out.size() - start)));
    put32(out, crc);
}

} // namespace

bool write_png(const char *path, const uint32_t *rgba, int width, int height, int stride) {
    if (!path || !rgba || width <= 0 || height <= 0)
        return false;

    std::vector<uint8_t> raw;
    raw.reserve(static_cast<std::size_t>(width * 3 + 1) * static_cast<std::size_t>(height));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0); // Filter type 0 (None) for every scanline
        for (int x = 0; x < width; ++x) {
            uint32_t p = rgba[static_cast<std::size_t>(y) * stride + x];
            raw.push_back(static_cast<uint8_t>(p));
            raw.push_back(static_cast<uint8_t>(p >> 8));
            raw.push_back(static_cast<uint8_t>(p >> 16));
        }
    }

    uLong bound = deflateBound(nullptr, static_cast<uLong>(raw.size()));
    std::vector<uint8_t> deflated(bound);
    z_stream stream = {};
    if (deflateInit(&stream, 6) != Z_OK)
        return false;
    stream.next_in = raw.data(), stream.avail_in = static_cast<uInt>(raw.size());
    stream.next_out = deflated.data(), stream.avail_out = static_cast<uInt>(deflated.size());
    bool ok = deflate(&stream, Z_FINISH) == Z_STREAM_END;
    deflated.resize(stream.total_out);
    deflateEnd(&stream);
    if (!ok)
        return false;

    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    uint8_t header[13] = {};
    header[0] = static_cast<uint8_t>(width >> 24), header[1] = static_cast<uint8_t>(width >> 16);
    header[2] = static_cast<uint8_t>(width >> 8), header[3] = static_cast<uint8_t>(width);
    header[4] = static_cast<uint8_t>(height >> 24), header[5] = static_cast<uint8_t>(height >> 16);
    header[6] = static_cast<uint8_t>(height >> 8), header[7] = static_cast<uint8_t>(height);
    header[8] = 8, header[9] = 2; // 8-bit, truecolor RGB
    chunk(png, "IHDR", header, sizeof(header));
    chunk(png, "IDAT", deflated.data(), deflated.size());
    chunk(png, "IEND", nullptr, 0);

    FILE *fp = std::fopen(path, "wb");
    if (!fp)
        return false;
    std::size_t written = std::fwrite(png.data(), 1, png.size(), fp);
    bool closed = std::fclose(fp) == 0;
    return closed && written == png.size();
}

} // namespace sim
