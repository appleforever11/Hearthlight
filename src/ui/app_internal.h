// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Helpers shared by the screen files. Not part of the app's public interface.
#pragma once

#include "gfx/font.h"
#include "gfx/icons.h"
#include "ui/app.h"

namespace hl::detail {

// Widget ids. The registry is reset on screen changes, so unique per screen
// would be enough; these are unique overall so they are easy to tell apart.
enum Id : int {
    IdTabHome = 1, IdTabFineTune, IdTabSchedule, IdTabAbout,
    IdMode, IdStrength,
    IdLookFirst = 10, IdLookLast = IdLookFirst + kLookCount - 1,
    IdScheduleCard = 20,
    IdEditLook = 30, IdTemperature, IdSaturation, IdHue, IdContrast, IdGamma, IdLuminance, IdRangeLo, IdRangeHi,
    IdCompRed, IdCompGreen, IdCompBlue, IdFilterNone, IdFilterRed, IdFilterGreen, IdFilterBlue, IdResetLook,
    IdDayLook = 60, IdNightLook, IdDuskBegin, IdDuskEnd, IdDawnBegin, IdDawnEnd, IdDimming, IdDockedSame,
    IdProbeDisplay = 80, IdProbeServices,
};

// Idle time before dimming: Off, 1, 5, 10 and 30 minutes.
constexpr uint32_t kDimmingSeconds[] = { 0, 60, 300, 600, 1800 };
constexpr const char *kDimmingLabels[] = { "Off", "1 min", "5 min", "10 min", "30 min" };
constexpr int kDimmingCount = static_cast<int>(sizeof(kDimmingSeconds) / sizeof(kDimmingSeconds[0]));

// The preview swatches: neutrals, a skin tone and the primaries.
constexpr Color kSwatches[8] = {
    Color::hex(0xFFFFFF), Color::hex(0xE8B08E), Color::hex(0x5FA8E0), Color::hex(0x808080),
    Color::hex(0xD8402C), Color::hex(0x3FA34D), Color::hex(0x2A6FD6), Color::hex(0x101010),
};

// The color temperature track, from candlelight to overcast daylight.
constexpr Color kTemperatureStops[] = {
    Color::hex(0xFF7A2A), Color::hex(0xFFA64D), Color::hex(0xFFD9A0), Color::hex(0xFFFFFF), Color::hex(0xBFD9FF),
};

// Top y for a line of text centered in a band starting at `y`.
inline int center_text(const Font &font, int y, int height) {
    return y + (height - line_height(font)) / 2;
}

// The color white takes under a color temperature.
Color white_as(uint32_t temperature);
Icon phase_icon(Phase phase);

// A time span in the clock's own format, e.g. "9:00-9:30 PM".
void format_range(char *buf, int size, uint32_t from_s, uint32_t to_s);

// Greedy word wrap over ASCII text. Returns the y just below the last line.
int wrap_text(Canvas &canvas, const Font &font, const char *text, int x, int y, int width, Color color, int max_lines);

// The scene, swatches and gray ramp, laid out with the scene at (x, y).
void draw_preview_content(Canvas &canvas, int x, int y);

} // namespace hl::detail
