// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Icons are vector shapes rasterized once, on first use, to alpha masks.
#pragma once

#include <cstdint>

#include "gfx/canvas.h"

namespace hl {

enum class Icon : uint8_t {
    Sun, Moon, Dusk, Dawn, Sliders, Clock, Info, Check,
    ChevronLeft, ChevronRight, ChevronUp, ChevronDown, Power, Eye, Flame,
};

struct IconMask {
    int size;
    const uint8_t *data;
};

// The antialiased mask of `icon` at `size` x `size` pixels (at most 48).
const IconMask &icon_mask(Icon icon, int size);
// Draws `icon` with its top-left corner at (x, y).
void draw_icon(Canvas &canvas, Icon icon, int size, int x, int y, Color color);

// The brand mark: a flame inside a rounded tile, for the header and About screen.
void draw_logo_tile(Canvas &canvas, int size, int x, int y);

} // namespace hl
