// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#pragma once

#include <cstdint>

namespace sim {

// Writes an RGBA framebuffer (0xAABBGGRR, R in the low byte) as an RGB PNG.
bool write_png(const char *path, const uint32_t *rgba, int width, int height, int stride);

} // namespace sim
