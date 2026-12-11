// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Day/night schedule with smooth transitions, after Fizeau's
// sysmodule/src/profile.cpp (Copyright (c) 2024 averne, GPL-2.0-or-later).
#pragma once

#include <array>
#include <cstdint>

#include "core/color.h"

namespace hl {

constexpr int kLookCount = 6;

struct ClockTime {
    uint8_t h = 0, m = 0;

    constexpr uint32_t seconds() const { return 3600u * h + 60u * m; }
    constexpr void from_seconds(uint32_t s) { h = static_cast<uint8_t>((s / 3600u) % 24u); m = static_cast<uint8_t>((s / 60u) % 60u); }
    constexpr void sanitize() { if (h > 23) h = 23; if (m > 59) m = 59; }

    constexpr bool operator==(const ClockTime &other) const { return h == other.h && m == other.m; }
    constexpr bool operator<(const ClockTime &other) const { return seconds() < other.seconds(); }
};

// A named set of color settings ("Day", "Night", ...).
struct Look {
    char name[20] = {};
    Settings settings = {};
    uint32_t components = Component_All;
    Filter filter = Filter::None;
};

// The six looks a fresh install starts with: Day, Evening, Night, Candle and two customs.
std::array<Look, kLookCount> default_looks();

// Which looks a schedule fades between, and when.
struct Schedule {
    int day_look = 0, night_look = 2;
    ClockTime dusk_begin{21, 0}, dusk_end{21, 30}, dawn_begin{7, 0}, dawn_end{7, 30};
    uint32_t dimming_timeout_s = 300; // 0 disables dimming
};

enum class Phase : uint8_t { Day, Dusk, Night, Dawn };

const char *phase_name(Phase phase);
const char *phase_caption(Phase phase);

// The settings in effect at `now_s` (seconds since midnight). `day` and
// `night` are the looks the schedule fades between.
Phase evaluate_schedule(const Schedule &schedule, const Settings &day, const Settings &night,
                        uint32_t now_s, Settings &out);

// Fizeau's dimmed luminance values (sysmodule/src/profile.hpp).
constexpr float kDimmedLumaHandheld = -0.1f, kDimmedLumaDocked = -0.7f;

// Scales a look's effect: 1.0 is the full look, 0.0 leaves colors unchanged.
Settings apply_strength(const Settings &s, float strength);

// Linear interpolation of every setting, as Fizeau's interpolate_profile.
Settings lerp_settings(const Settings &from, const Settings &to, float t);

} // namespace hl
