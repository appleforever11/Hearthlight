// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#include <cstdarg>
#include <cstdio>

#include "ui/input.h"

namespace hl {

void Diagnostics::add(const char *fmt, ...) {
    if (count >= static_cast<int>(sizeof(lines) / sizeof(lines[0])))
        return;
    DiagLine &line = lines[count++];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line.text, sizeof(line.text), fmt, args);
    va_end(args);
    line.text[sizeof(line.text) - 1] = '\0';
}

void Diagnostics::clear_probe_results() {
    // Probe results are appended after the fixed facts, so dropping the tail removes them.
    count = 0;
    display_probe_run = service_probe_run = false;
}

void format_clock(char *buf, int buf_size, uint32_t seconds_of_day) {
    seconds_of_day %= 24u * 3600u;
    unsigned hour = seconds_of_day / 3600u, minute = (seconds_of_day / 60u) % 60u;
    const char *suffix = hour < 12 ? "AM" : "PM";
    unsigned hour12 = hour % 12u;
    if (hour12 == 0)
        hour12 = 12;
    std::snprintf(buf, static_cast<std::size_t>(buf_size), "%u:%02u %s", hour12, minute, suffix);
}

} // namespace hl
