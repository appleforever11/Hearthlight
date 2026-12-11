// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Persistent settings, stored as an INI file.
#pragma once

#include <array>

#include "core/schedule.h"

namespace hl {

constexpr int kLookDay = 0, kLookEvening = 1, kLookNight = 2, kLookCandle = 3, kLookCustom1 = 4, kLookCustom2 = 5;

struct Config {
    bool active = true;      // Master switch
    bool manual = false;     // false: follow the schedule; true: stay on manual_look
    int manual_look = kLookNight;
    int strength = 100;      // Percent, 0..100
    bool docked_same = true; // Docked uses the handheld schedule
    Schedule handheld = {}, docked = {};
    std::array<Look, kLookCount> looks = default_looks();

    // The schedule for the current operation mode.
    Schedule &schedule_for(bool is_docked) { return is_docked && !docked_same ? docked : handheld; }
    const Schedule &schedule_for(bool is_docked) const { return is_docked && !docked_same ? docked : handheld; }
};

// Stable identifiers and default names, e.g. "custom1" / "Custom 1".
const char *look_id(int index);
const char *look_default_name(int index);
int look_index_from_id(const char *id); // -1 when unknown

Config default_config();
void config_sanitize(Config &config);

// Returns false when the file is missing or unreadable; `out` is then left at
// `defaults`. Malformed values fall back to their defaults individually.
bool config_load(Config &out, const char *path, const Config &defaults);
bool config_save(const Config &config, const char *path);

} // namespace hl
