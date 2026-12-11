// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Schedule logic after Fizeau (Copyright (c) 2024 averne, GPL-2.0-or-later).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/schedule.h"

namespace hl {

const char *phase_name(Phase phase) {
    switch (phase) {
        default:
        case Phase::Day:    return "Day";
        case Phase::Dusk:   return "Dusk";
        case Phase::Night:  return "Night";
        case Phase::Dawn:   return "Dawn";
    }
}

// Describes what the schedule is doing, for the status line.
const char *phase_caption(Phase phase) {
    switch (phase) {
        default:
        case Phase::Day:    return "Day look until dusk";
        case Phase::Dusk:   return "Fading to the night look";
        case Phase::Night:  return "Night look until dawn";
        case Phase::Dawn:   return "Fading to the day look";
    }
}

Settings lerp_settings(const Settings &from, const Settings &to, float t) {
    auto lerp = [t](float a, float b) { return std::isfinite(a) && std::isfinite(b) ? a + (b - a) * t : b; };
    Settings out;
    out.temperature = static_cast<uint32_t>(std::clamp(std::round(lerp(static_cast<float>(from.temperature),
        static_cast<float>(to.temperature))), static_cast<float>(kMinTemp), static_cast<float>(kMaxTemp)));
    out.saturation = lerp(from.saturation, to.saturation);
    out.hue        = lerp(from.hue, to.hue);
    out.contrast   = lerp(from.contrast, to.contrast);
    out.gamma      = lerp(from.gamma, to.gamma);
    out.luminance  = lerp(from.luminance, to.luminance);
    out.range_lo   = lerp(from.range_lo, to.range_lo);
    out.range_hi   = lerp(from.range_hi, to.range_hi);
    out.sanitize();
    return out;
}

static constexpr bool in_interval(uint32_t cur, uint32_t lo, uint32_t hi) {
    return lo <= cur && cur < hi;
}

Phase evaluate_schedule(const Schedule &schedule, const Settings &day, const Settings &night,
                        uint32_t now_s, Settings &out) {
    uint32_t dub = schedule.dusk_begin.seconds(), due = schedule.dusk_end.seconds(),
             dab = schedule.dawn_begin.seconds(), dae = schedule.dawn_end.seconds();

    // Dusk fades from the day look (factor 1 at dusk_begin) to the night look (factor 0 at dusk_end).
    if (due > dub && in_interval(now_s, dub, due)) {
        float factor = static_cast<float>(due - now_s) / static_cast<float>(due - dub);
        out = lerp_settings(night, day, factor);
        return Phase::Dusk;
    }

    // Dawn fades from the night look (factor 1 at dawn_begin) to the day look (factor 0 at dawn_end).
    if (dae > dab && in_interval(now_s, dab, dae)) {
        float factor = static_cast<float>(dae - now_s) / static_cast<float>(dae - dab);
        out = lerp_settings(day, night, factor);
        return Phase::Dawn;
    }

    if (in_interval(now_s, dae, dub)) {
        out = day;
        return Phase::Day;
    }

    out = night;
    return Phase::Night;
}

Settings apply_strength(const Settings &s, float strength) {
    Settings out = s;
    if (!(strength >= 0.0f && strength <= 1.0f))
        strength = 1.0f;
    if (strength == 1.0f)
        return out;

    // Warmth moves toward D65 along the Planckian locus; everything else blends toward its default.
    float temp = static_cast<float>(s.temperature);
    out.temperature = static_cast<uint32_t>(std::clamp(std::round(kD65Temp + (temp - kD65Temp) * strength),
        static_cast<float>(kMinTemp), static_cast<float>(kMaxTemp)));
    auto blend = [strength](float v, float def) { return def + (v - def) * strength; };
    out.saturation = blend(s.saturation, kDefSat);
    out.hue        = blend(s.hue, kDefHue);
    out.contrast   = blend(s.contrast, kDefContrast);
    out.gamma      = blend(s.gamma, kDefGamma);
    out.luminance  = blend(s.luminance, kDefLuma);
    out.range_lo   = blend(s.range_lo, 0.0f);
    out.range_hi   = blend(s.range_hi, 1.0f);
    out.sanitize();
    return out;
}

} // namespace hl
