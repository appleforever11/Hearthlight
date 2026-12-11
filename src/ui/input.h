// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Input and environment passed to the app. Kept free of console types so the
// same UI code builds for the host simulator.
#pragma once

#include <cstdint>

namespace hl {

enum Btn : uint32_t {
    kBtnA     = 1u << 0,
    kBtnB     = 1u << 1,
    kBtnX     = 1u << 2,
    kBtnY     = 1u << 3,
    kBtnL     = 1u << 4,
    kBtnR     = 1u << 5,
    kBtnPlus  = 1u << 6,
    kBtnMinus = 1u << 7,
    kBtnUp    = 1u << 8,
    kBtnDown  = 1u << 9,
    kBtnLeft  = 1u << 10,
    kBtnRight = 1u << 11,
};

// One frame of input. Button masks: `pressed` went down this frame, `held` is
// down now, `released` went up this frame. Touch is in 1280x720 coordinates.
struct Input {
    uint32_t pressed = 0, held = 0, released = 0;
    bool touch_active = false;
    bool touch_pressed = false;  // A finger landed this frame
    bool touch_released = false; // The finger lifted this frame
    float touch_x = 0.0f, touch_y = 0.0f;
    uint32_t now_ms = 0; // Monotonic milliseconds, for key repeat
};

// What the app needs to know about the console this frame.
struct Env {
    uint32_t seconds_of_day = 0; // Local time
    bool docked = false;
};

// Text shown by the platform: version, kaiHEN status, probe results.
struct DiagLine {
    char text[88] = {};
};

struct Diagnostics {
    DiagLine lines[18] = {};
    int count = 0;
    bool display_probe_run = false, service_probe_run = false;
    bool has_hen = false;
    char display[48] = {};
    char operation[24] = {};

    void add(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
    void clear_probe_results();
};

// Formats "7:05 PM" for a time of day given in seconds.
void format_clock(char *buf, int buf_size, uint32_t seconds_of_day);

} // namespace hl
