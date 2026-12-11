// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// The application: screens, state, and the settings in effect at each moment.
#pragma once

#include "core/color.h"
#include "core/config.h"
#include "gfx/canvas.h"
#include "ui/input.h"
#include "ui/widgets.h"

namespace hl {

enum class Screen : uint8_t { Home, FineTune, Schedule, About };

// A footer key cap and its meaning.
struct Hint {
    const char *key, *label;
};

class App {
public:
    // What the platform provides.
    struct Hooks {
        // Persists the configuration; called some time after a change and before exit.
        void (*save)(const Config &config, void *user) = nullptr;
        // Optional, read-only checks the About screen can run.
        void (*probe_display)(Diagnostics &diag, void *user) = nullptr;
        void (*probe_services)(Diagnostics &diag, void *user) = nullptr;
        void *user = nullptr;
        const char *version = "0.1.0";
    };

    App();

    void init(const Hooks &hooks, const Diagnostics &diagnostics);
    // Installs a configuration, e.g. one loaded from the SD card.
    void set_config(Config config);

    // Per frame, in this order. update() applies input; render() draws when
    // dirty(); the platform then tints the framebuffer with tint().
    void update(const Input &input, const Env &env);
    void render(Canvas &canvas);
    void presented() { dirty_ = false; }
    // Back after the display was elsewhere (HOME menu, sleep): draw, and start
    // the idle timer afresh so dimming does not fire the moment the user returns.
    void resume(uint32_t now_ms) { idle_since_ms_ = now_ms, dirty_ = true; }

    bool dirty() const { return dirty_; }
    bool wants_exit() const { return exit_; }
    // A change is still waiting for its delayed save; the platform saves
    // before closing (save_now()).
    bool save_pending() const { return save_pending_; }
    // The color transform for the frame just rendered, and whether to apply
    // it (false while the original is being compared or the filter is paused).
    const TintTables &tint() const { return tint_; }
    bool tint_enabled() const { return cfg_.active && !(input_.held & kBtnY); }

    // Hooks for the simulator and tests.
    void set_screen(Screen screen);
    void set_time_override(bool enable, uint32_t seconds_of_day) { time_override_ = enable, time_override_s_ = seconds_of_day; }
    void save_now();
    const Config &config() const { return cfg_; }
    Settings effective_settings() const { return effective_; }
    Phase phase() const { return phase_; }
    Screen screen() const { return screen_; }
    // The widget the gamepad focus is on, or -1.
    int focused_id() const { return ui_.focus_id(); }
    // True when a touch at (x, y), in screen pixels, would land on a control.
    // Lets the platform code tell touch coordinate spaces apart.
    bool touch_hits(float x, float y) const { return ui_.hit_test(x, y); }
    // The look the tint comes from when the filter is pinned: -1 when it follows the schedule.
    int pinned_look() const { return cfg_.manual ? cfg_.manual_look : -1; }

private:
    void draw_header(const Env &env);
    void draw_footer(const Hint *hints, int count);
    void draw_home(const Env &env, bool compare_held);
    void draw_fine_tune(bool compare_held);
    void draw_schedule(bool compare_held);
    void draw_about(bool compare_held);
    void draw_timeline(Rect rect, const Schedule &schedule, uint32_t now_s, bool with_labels);
    void changed();      // Something changed: redraw and save soon
    void select_look(int index);
    void compute_effective(const Env &env);

    Config cfg_ = default_config();
    Hooks hooks_ = {};
    Diagnostics diag_ = {};
    Screen screen_ = Screen::Home, drawn_screen_ = Screen::Home;
    Canvas canvas_;
    Input input_ = {};
    Env env_ = {};
    Ui ui_;
    Diagnostics probe_result_ = {};

    bool exit_ = false, dirty_ = true, save_pending_ = false;
    bool time_override_ = false;
    uint32_t time_override_s_ = 0;
    uint32_t idle_since_ms_ = 0, save_at_ms_ = 0;
    char last_clock_[16] = {};
    // A screen change asked for while that screen is still being drawn is
    // applied once the draw ends.
    bool drawing_ = false, deferred_reset_ = false;
    bool redraw_next_ = false; // The frame just drawn is already out of date

    // What is on screen and what the clock calls for, to detect needed redraws.
    Settings effective_ = {}, rendered_settings_ = {};
    uint32_t effective_components_ = Component_All, rendered_components_ = Component_All;
    Filter effective_filter_ = Filter::None, rendered_filter_ = Filter::None;
    Phase phase_ = Phase::Night;
    int rendered_look_ = -1;
    bool rendered_bypass_ = false;

    // The transform built for the last rendered frame.
    TintTables tint_ = {};
    bool tint_built_ = false;
    Settings tint_settings_ = {};
    uint32_t tint_components_ = Component_All;
    Filter tint_filter_ = Filter::None;
    int mode_index_ = 0;

    // Slider values mirrored as floats (the config keeps integers and times).
    float strength_f_ = 1.0f, temperature_f_ = 6500.0f;
    float time_f_[4] = {};
    int dimming_index_ = 3;
    int edit_look_ = kLookNight;
    bool probing_display_ = false, probing_services_ = false;
};

} // namespace hl
