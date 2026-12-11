// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// The reference image shown in the preview card.
#pragma once

#include <cstdint>

namespace hl {

constexpr int kSceneW = 320, kSceneH = 180;

// A small evening landscape (sky, low sun, layered hills). It has the colors
// a tint changes most: a blue sky, a warm light source, greens and a bright
// horizon. Pixels are 0xAABBGGRR with R in the low byte, as Canvas stores them.
const uint32_t *scene_image();

} // namespace hl
