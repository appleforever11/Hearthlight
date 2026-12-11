// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// The Hearthlight palette: a night-sky surface with ember accents.
#pragma once

#include "gfx/canvas.h"

namespace hl::theme {

constexpr Color bg_top    = Color::hex(0x0A0E20);
constexpr Color bg_bottom = Color::hex(0x1B1440);

constexpr Color text        = Color::hex(0xF6F3EC); // Warm white
constexpr Color text_dim    = Color::hex(0xB3AFC8);
constexpr Color text_faint  = Color::hex(0x807C9C);

constexpr Color accent      = Color::hex(0xFFB454); // Ember amber
constexpr Color accent_deep = Color::hex(0xFF7A45); // Coral
constexpr Color on_accent   = Color::hex(0x2A1602);
constexpr Color cool        = Color::hex(0x6EA8FF); // Daylight blue

constexpr Color card         = Color(255, 255, 255, 15);
constexpr Color card_strong  = Color(255, 255, 255, 28);
constexpr Color border       = Color(255, 255, 255, 30);
constexpr Color track        = Color(255, 255, 255, 34);
constexpr Color knob         = Color::hex(0xFFFFFF);
constexpr Color danger       = Color::hex(0xFF5D6C);

// Timeline colors: daylight is cool and bright, night is deep and warm.
constexpr Color day_fill   = Color::hex(0x4F7FD9);
constexpr Color night_fill = Color::hex(0x3A2450);

constexpr int screen_w = 1280, screen_h = 720;
constexpr int margin = 44;
constexpr float card_radius = 20.0f;

} // namespace hl::theme
