// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU
// General Public License for more details.
//
// The application run from outside the console: the calls the Switch 2 entry
// point makes, one poll at a time. Built twice, from this same file: for a
// desktop, and for the console's processor, where it is linked after the
// application's own object files and run in an emulator.
//
// In the console's build the bench must add nothing to the sections the
// application is laid out in, or the application's code would move: so every
// function here is put in a section of its own, and the file keeps no static
// data and no string literals (the lines to show come from the caller).

#include "frames_shim.h"

#include <cstring>
#include <new>

#include "core/color.h"
#include "core/config.h"
#include "gfx/canvas.h"
#include "ui/app.h"

#if defined(__aarch64__) && defined(__SWITCH__)
#define HL_BENCH __attribute__((section(".hl.bench"), no_instrument_function))
#else
#define HL_BENCH
#endif

namespace {

constexpr int kWidth = 1280, kHeight = 720;

struct Context {
    hl::App *app;
    hl::Canvas *canvas;
    HlTestState state;
    // What the probes have to report, as the console's would.
    HlTestLines display_probe, services_probe;
};

// FNV-1a over the values of the fields, leaving padding out of it.
HL_BENCH uint32_t hash_byte(uint32_t h, uint8_t b) { return (h ^ b) * 16777619u; }

HL_BENCH uint32_t hash_u32(uint32_t h, uint32_t v) {
    h = hash_byte(h, static_cast<uint8_t>(v));
    h = hash_byte(h, static_cast<uint8_t>(v >> 8));
    h = hash_byte(h, static_cast<uint8_t>(v >> 16));
    return hash_byte(h, static_cast<uint8_t>(v >> 24));
}

HL_BENCH uint32_t hash_float(uint32_t h, float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    return hash_u32(h, bits);
}

HL_BENCH uint32_t hash_settings(uint32_t h, const hl::Settings &s) {
    h = hash_u32(h, s.temperature);
    h = hash_float(h, s.saturation);
    h = hash_float(h, s.hue);
    h = hash_float(h, s.contrast);
    h = hash_float(h, s.gamma);
    h = hash_float(h, s.luminance);
    h = hash_float(h, s.range_lo);
    return hash_float(h, s.range_hi);
}

HL_BENCH uint32_t hash_time(uint32_t h, const hl::ClockTime &t) { return hash_u32(hash_u32(h, t.h), t.m); }

HL_BENCH uint32_t hash_schedule(uint32_t h, const hl::Schedule &s) {
    h = hash_u32(h, static_cast<uint32_t>(s.day_look));
    h = hash_u32(h, static_cast<uint32_t>(s.night_look));
    h = hash_time(h, s.dusk_begin);
    h = hash_time(h, s.dusk_end);
    h = hash_time(h, s.dawn_begin);
    h = hash_time(h, s.dawn_end);
    return hash_u32(h, s.dimming_timeout_s);
}

HL_BENCH uint32_t hash_look(uint32_t h, const hl::Look &look) {
    for (std::size_t i = 0; i < sizeof(look.name); ++i)
        h = hash_byte(h, static_cast<uint8_t>(look.name[i]));
    h = hash_settings(h, look.settings);
    h = hash_u32(h, look.components);
    return hash_u32(h, static_cast<uint32_t>(look.filter));
}

HL_BENCH uint32_t hash_config(const hl::Config &config) {
    uint32_t h = 2166136261u;
    h = hash_u32(h, config.active);
    h = hash_u32(h, config.manual);
    h = hash_u32(h, static_cast<uint32_t>(config.manual_look));
    h = hash_u32(h, static_cast<uint32_t>(config.strength));
    h = hash_u32(h, config.docked_same);
    h = hash_schedule(h, config.handheld);
    h = hash_schedule(h, config.docked);
    for (const hl::Look &look : config.looks)
        h = hash_look(h, look);
    return h;
}

// Appends a line to a diagnostics list, as Diagnostics::add() would.
HL_BENCH void add_line(hl::Diagnostics &diag, const char *text) {
    if (diag.count < 0 || diag.count >= static_cast<int>(sizeof(diag.lines) / sizeof(diag.lines[0])))
        return;
    char *out = diag.lines[diag.count].text;
    std::size_t i = 0;
    for (; i + 1 < sizeof(diag.lines[0].text) && text[i]; ++i)
        out[i] = text[i];
    out[i] = 0;
    ++diag.count;
}

HL_BENCH void add_lines(hl::Diagnostics &diag, const HlTestLines &list) {
    for (int i = 0; i < list.count; ++i)
        add_line(diag, list.lines[i]);
}

HL_BENCH void on_save(const hl::Config &config, void *user) {
    Context *c = static_cast<Context *>(user);
    c->state.save_calls++;
    c->state.saved_hash = hash_config(config);
}

HL_BENCH void on_probe_display(hl::Diagnostics &diag, void *user) {
    Context *c = static_cast<Context *>(user);
    c->state.probe_display_calls++;
    add_lines(diag, c->display_probe);
}

HL_BENCH void on_probe_services(hl::Diagnostics &diag, void *user) {
    Context *c = static_cast<Context *>(user);
    c->state.probe_services_calls++;
    add_lines(diag, c->services_probe);
}

} // namespace

HL_BENCH size_t hl_test_app_bytes() { return sizeof(hl::App); }
HL_BENCH size_t hl_test_canvas_bytes() { return sizeof(hl::Canvas); }
HL_BENCH size_t hl_test_context_bytes() { return sizeof(Context); }

HL_BENCH void hl_test_init(void *context, void *app, void *canvas, const HlTestLines *diagnostics,
                           const HlTestLines *display_probe, const HlTestLines *services_probe) {
    Context *c = new (context) Context;
    c->app = new (app) hl::App();
    c->canvas = new (canvas) hl::Canvas();
    c->state = HlTestState{};
    c->display_probe = *display_probe, c->services_probe = *services_probe;

    hl::App::Hooks hooks;
    hooks.save = on_save, hooks.probe_display = on_probe_display, hooks.probe_services = on_probe_services, hooks.user = c;

    hl::Diagnostics diag = {};
    add_lines(diag, *diagnostics);
    c->app->init(hooks, diag);
    c->app->set_config(hl::default_config());
}

HL_BENCH int hl_test_frame(void *context, const HlFrameInput *in, uint32_t *pixels) {
    Context *c = static_cast<Context *>(context);

    hl::Input input = {};
    input.held = in->held, input.pressed = in->pressed, input.released = in->released, input.now_ms = in->now_ms;
    input.touch_active = in->touch_active != 0, input.touch_pressed = in->touch_pressed != 0;
    input.touch_released = in->touch_released != 0, input.touch_x = in->touch_x, input.touch_y = in->touch_y;

    hl::Env env = {};
    env.docked = in->docked != 0, env.seconds_of_day = in->seconds_of_day;

    // Back after the display was elsewhere: draw, and start the idle timer afresh.
    if (in->resume)
        c->app->resume(in->now_ms);

    c->app->update(input, env);
    if (c->app->wants_exit())
        return HL_TEST_EXIT;

    int result = 0;
    if (c->app->dirty() && in->visible) {
        c->canvas->reset(pixels, kWidth, kHeight, kWidth);
        c->app->render(*c->canvas);
        if (c->app->tint_enabled())
            hl::apply_tint(pixels, static_cast<std::size_t>(kWidth) * kHeight, c->app->tint());
        c->app->presented();
        result = HL_TEST_DREW;
    } else if (!in->visible) {
        // Nothing to show while the system has the display; drop the request.
        c->app->presented();
        result = HL_TEST_HIDDEN;
    }
    return result;
}

HL_BENCH void hl_test_tint(const void *context, HlTestTint *tint) {
    const Context *c = static_cast<const Context *>(context);
    const hl::TintTables &tables = c->app->tint();
    tint->identity = tables.identity;
    tint->diagonal = tables.diagonal;
    for (int i = 0; i < 9; ++i)
        tint->k[i] = tables.cmu.k[static_cast<std::size_t>(i)];
    for (int ch = 0; ch < 3; ++ch)
        for (int i = 0; i < 256; ++i)
            tint->chan[ch][i] = tables.chan[static_cast<std::size_t>(ch)][static_cast<std::size_t>(i)];
}

HL_BENCH int hl_test_finish(void *context) {
    Context *c = static_cast<Context *>(context);
    if (!c->app->save_pending())
        return 0;
    c->app->save_now();
    return 1;
}

HL_BENCH void hl_test_state(const void *context, HlTestState *state) {
    const Context *c = static_cast<const Context *>(context);
    *state = c->state;
    state->tint_enabled = c->app->tint_enabled();
    state->pinned_look = c->app->pinned_look();
}
