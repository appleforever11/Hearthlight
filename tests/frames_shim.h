// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU
// General Public License for more details.
//
// A test bench in place of the console, behind a plain C interface so that the
// same input can drive the application on a desktop and in an ARM64 emulator
// running the Switch 2 build's own machine code (tests/emulate_aarch64.py).
#pragma once

#include <cstddef>
#include <cstdint>

// Plain C names, so that the emulator can call the bench by name.
extern "C" {

// One poll of the console, as the Switch 2 entry point reads it.
struct HlFrameInput {
    uint32_t held, pressed, released; // Button bits, hl::kBtn*
    uint32_t now_ms;                  // Milliseconds since the application started
    uint32_t seconds_of_day;          // The console's clock
    float touch_x, touch_y;           // In the display layer's pixels, 1280 x 720
    uint8_t touch_active, touch_pressed, touch_released;
    uint8_t docked;
    uint8_t resume;  // Back after the display was elsewhere (HOME menu, sleep)
    uint8_t visible; // False: the system has the display
};

// The color transform a frame was drawn with. `chan` is the per-channel table
// for transforms that do not mix channels, `k` the matrix otherwise.
struct HlTestTint {
    uint32_t identity, diagonal;
    float k[9];
    uint8_t chan[3][256];
};

// What the application handed back to the platform since it started.
struct HlTestState {
    uint32_t save_calls, probe_display_calls, probe_services_calls;
    uint32_t saved_hash; // A digest of the settings passed to the save hook
    int32_t tint_enabled, pinned_look;
};

// Bits hl_test_frame() returns.
enum { HL_TEST_DREW = 1, HL_TEST_EXIT = 2, HL_TEST_HIDDEN = 4 };

// Lines of text the caller provides, shown on the About screen.
struct HlTestLines {
    const char *const *lines;
    int count;
};

// Sizes of the storage the caller provides, which must be 16-byte aligned.
size_t hl_test_app_bytes();
size_t hl_test_canvas_bytes();
size_t hl_test_context_bytes();

// Starts the application the way the entry point does on a first run, with
// default settings: no file on the card yet. The three line lists stand in for
// what the entry point gathers from the console, and for what its probes report.
void hl_test_init(void *context, void *app, void *canvas, const HlTestLines *diagnostics,
                  const HlTestLines *display_probe, const HlTestLines *services_probe);

// One pass of the entry point's loop. `pixels` is 1280 x 720.
int hl_test_frame(void *context, const HlFrameInput *input, uint32_t *pixels);
// The transform of the frame hl_test_frame() just drew.
void hl_test_tint(const void *context, HlTestTint *tint);
// What the entry point does after its loop ends: save a change still waiting.
// Returns 1 when it saved.
int hl_test_finish(void *context);
void hl_test_state(const void *context, HlTestState *state);

} // extern "C"
