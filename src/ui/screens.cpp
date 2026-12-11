// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// The Fine-tune, Schedule and About screens.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "gfx/theme.h"
#include "ui/app_internal.h"

namespace hl {

using namespace detail;

namespace {

constexpr Hint kSubHints[] = { {"B", "Back"}, {"A", "Select"}, {"Y", "Hold: original"}, {"+", "Exit"} };

// A label, a right-aligned value and a slider track. `value_text` is drawn
// as the value.
void draw_slider_row(Ui &ui, Canvas &canvas, int id, const char *label, const char *value_text, float &value,
                     float min, float max, float step, int y, const Color *stops = nullptr, int stop_count = 0) {
    draw_text(canvas, *font::body(), label, 72, y, theme::text);
    draw_text(canvas, *font::label(), value_text, 608, y + 1, theme::text_dim, Align::Right);
    ui.slider(id, Rect{72, y + 38, 536, 14}, value, min, max, step, stops, stop_count);
}

// A small card that is on or off, used for channels and the filter.
void draw_choice(Ui &ui, Canvas &canvas, int id, Rect rect, const char *label, bool on) {
    ui.card(id, rect, on, on);
    draw_text(canvas, *font::label(), label, rect.x + rect.w / 2, center_text(*font::label(), rect.y, rect.h),
        on ? theme::text : theme::text_faint, Align::Center);
}

int dimming_index(uint32_t seconds) {
    int index = 0;
    for (int i = 0; i < kDimmingCount; ++i)
        if (kDimmingSeconds[i] <= seconds)
            index = i;
    return index;
}

} // namespace

// ---------------------------------------------------------------- Fine-tune

void App::draw_fine_tune(bool compare_held) {
    draw_header(env_);

    const char *labels[kLookCount];
    for (int i = 0; i < kLookCount; ++i)
        labels[i] = cfg_.looks[i].name;
    edit_look_ = std::clamp(edit_look_, 0, kLookCount - 1);
    Look &look = cfg_.looks[edit_look_];
    Settings &s = look.settings;
    char buf[32];

    draw_text(canvas_, *font::small(), "Editing look", theme::margin, 106, theme::text_dim);
    ui_.chips(IdEditLook, Rect{theme::margin, 128, 1192, 34}, labels, kLookCount, edit_look_, 26);

    // ---- Every Fizeau setting, as a slider.
    ui_.panel(Rect{theme::margin, 180, 592, 476});

    // Formats a value into the shared buffer for the row label.
    auto value2 = [&buf](float v) {
        std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(v));
        return buf;
    };

    if (ui_.changed_id() != IdTemperature)
        temperature_f_ = static_cast<float>(s.temperature);
    std::snprintf(buf, sizeof(buf), "%u K", s.temperature);
    draw_slider_row(ui_, canvas_, IdTemperature, "Color temperature", buf, temperature_f_,
                    1000.0f, 10000.0f, 50.0f, 196, kTemperatureStops, 5);
    if (ui_.changed_id() == IdTemperature)
        s.temperature = static_cast<uint32_t>(std::clamp(std::lround(temperature_f_), static_cast<long>(kMinTemp), static_cast<long>(kMaxTemp)));

    draw_slider_row(ui_, canvas_, IdSaturation, "Saturation", value2(s.saturation), s.saturation, 0.0f, 2.0f, 0.02f, 254);
    draw_slider_row(ui_, canvas_, IdHue, "Hue", value2(s.hue), s.hue, -1.0f, 1.0f, 0.02f, 312);
    draw_slider_row(ui_, canvas_, IdContrast, "Contrast", value2(s.contrast), s.contrast, 0.0f, 2.0f, 0.02f, 370);
    draw_slider_row(ui_, canvas_, IdGamma, "Gamma", value2(s.gamma), s.gamma, 0.1f, 5.0f, 0.05f, 428);
    draw_slider_row(ui_, canvas_, IdLuminance, "Luminance", value2(s.luminance), s.luminance, -1.0f, 1.0f, 0.02f, 486);
    draw_slider_row(ui_, canvas_, IdRangeLo, "Color range, low", value2(s.range_lo), s.range_lo, 0.0f, 1.0f, 0.01f, 544);
    draw_slider_row(ui_, canvas_, IdRangeHi, "Color range, high", value2(s.range_hi), s.range_hi, 0.0f, 1.0f, 0.01f, 602);
    s.sanitize();

    // ---- Preview.
    ui_.panel(Rect{660, 180, 576, 256});
    draw_text(canvas_, *font::label(), "Preview", 688, 200, theme::text);
    draw_text(canvas_, *font::small(), compare_held ? "Showing the original" : "Hold Y for the original", 1208, 202,
        compare_held ? theme::accent : theme::text_faint, Align::Right);
    draw_preview_content(canvas_, 688, 236);

    // ---- Channels and the single-channel filter.
    ui_.panel(Rect{660, 452, 576, 204});
    draw_text(canvas_, *font::label(), "Channels", 688, 470, theme::text);
    draw_text(canvas_, *font::small(), "Unticked: unchanged", 1010, 473, theme::text_faint, Align::Right);
    ui_.button(IdResetLook, Rect{1032, 466, 176, 42}, "Reset look");

    static const struct { int id; const char *label; uint32_t bit; } channels[] = {
        {IdCompRed, "Red", Component_Red}, {IdCompGreen, "Green", Component_Green}, {IdCompBlue, "Blue", Component_Blue},
    };
    for (int k = 0; k < 3; ++k) {
        if (ui_.clicked(channels[k].id))
            look.components ^= channels[k].bit;
        draw_choice(ui_, canvas_, channels[k].id, Rect{688 + k * 112, 500, 104, 44}, channels[k].label,
            (look.components & channels[k].bit) != 0);
    }

    draw_text(canvas_, *font::label(), "Filter", 688, 560, theme::text);
    draw_text(canvas_, *font::small(), "Keeps only that channel", 1212, 563, theme::text_faint, Align::Right);
    static const int filter_ids[4] = { IdFilterNone, IdFilterRed, IdFilterGreen, IdFilterBlue };
    static const char *const filter_labels[4] = { "None", "Red", "Green", "Blue" };
    for (int k = 0; k < 4; ++k) {
        if (ui_.clicked(filter_ids[k]))
            look.filter = static_cast<Filter>(k);
        draw_choice(ui_, canvas_, filter_ids[k], Rect{688 + k * 112, 590, 104, 44}, filter_labels[k], look.filter == static_cast<Filter>(k));
    }

    if (ui_.clicked(IdResetLook)) {
        Look fresh = default_looks()[static_cast<std::size_t>(edit_look_)]; // The values it started with
        std::memcpy(fresh.name, look.name, sizeof(fresh.name));               // ... but it keeps its name
        look = fresh;
    }

    draw_footer(kSubHints, static_cast<int>(sizeof(kSubHints) / sizeof(kSubHints[0])));
}

// ---------------------------------------------------------------- Schedule

void App::draw_schedule(bool compare_held) {
    (void)compare_held;
    draw_header(env_);

    Schedule &sched = (env_.docked && !cfg_.docked_same) ? cfg_.docked : cfg_.handheld;
    const char *labels[kLookCount];
    for (int i = 0; i < kLookCount; ++i)
        labels[i] = cfg_.looks[i].name;
    char buf[32];

    // ---- Which looks the schedule fades between.
    const bool editing_docked = env_.docked && !cfg_.docked_same;
    ui_.panel(Rect{theme::margin, 100, 1192, 108});
    draw_text(canvas_, *font::label(), "Day look", 72, center_text(*font::label(), 114, 34), theme::text_dim);
    ui_.chips(IdDayLook, Rect{168, 114, 1044, 34}, labels, kLookCount, sched.day_look, 18);
    draw_text(canvas_, *font::label(), "Night look", 72, center_text(*font::label(), 158, 34), theme::text_dim);
    ui_.chips(IdNightLook, Rect{168, 158, 1044, 34}, labels, kLookCount, sched.night_look, 18);
    char hint[96];
    std::snprintf(hint, sizeof(hint), "%s schedule. Day fades into Night across the dusk window, and back across dawn.",
        editing_docked ? "Docked" : "Handheld");
    draw_text(canvas_, *font::small(), hint, 72, 216, theme::text_faint);

    // ---- The four times that frame the two fades.
    ui_.panel(Rect{theme::margin, 244, 592, 412});
    struct TimeRow { int id; const char *label; ClockTime *time; };
    const TimeRow rows[4] = {
        {IdDuskBegin, "Dusk begins", &sched.dusk_begin}, {IdDuskEnd, "Dusk ends", &sched.dusk_end},
        {IdDawnBegin, "Dawn begins", &sched.dawn_begin}, {IdDawnEnd, "Dawn ends", &sched.dawn_end},
    };
    for (int k = 0; k < 4; ++k) {
        int y = 268 + k * 84;
        if (ui_.changed_id() != rows[k].id)
            time_f_[k] = static_cast<float>(rows[k].time->seconds()) / 60.0f;
        draw_text(canvas_, *font::body(), rows[k].label, 72, y, theme::text);
        format_clock(buf, sizeof(buf), rows[k].time->seconds());
        draw_text(canvas_, *font::label(), buf, 608, y + 1, theme::text_dim, Align::Right);
        ui_.slider(rows[k].id, Rect{72, y + 40, 536, 12}, time_f_[k], 0.0f, 23.75f, 0.25f);
        if (ui_.changed_id() == rows[k].id) {
            ClockTime time;
            time.from_seconds(static_cast<uint32_t>(std::lround(time_f_[k] * 3600.0f)));
            *rows[k].time = time;
        }
    }
    if (ui_.changed_id() >= IdDuskBegin && ui_.changed_id() <= IdDawnEnd) {
        // Each fade has to start before it ends.
        if (sched.dusk_end < sched.dusk_begin)
            sched.dusk_end = sched.dusk_begin;
        if (sched.dawn_end < sched.dawn_begin)
            sched.dawn_end = sched.dawn_begin;
    }
    draw_text(canvas_, *font::small(), "Left and Right move a time in 15 minute steps.", 72, 614, theme::text_faint);

    // ---- Timeline, dimming and the docked mode.
    ui_.panel(Rect{660, 244, 576, 412});
    draw_timeline(Rect{688, 272, 520, 60}, sched, env_.seconds_of_day, true);

    int day_look = std::clamp(sched.day_look, 0, kLookCount - 1), night_look = std::clamp(sched.night_look, 0, kLookCount - 1);
    draw_icon(canvas_, Icon::Sun, 20, 688, 370, theme::cool);
    draw_text(canvas_, *font::body(), cfg_.looks[day_look].name, 718, 366, theme::text);
    draw_text(canvas_, *font::small(), "by day", 718 + text_width(*font::body(), cfg_.looks[day_look].name) + 10, 371, theme::text_faint);
    draw_icon(canvas_, Icon::Moon, 20, 688, 404, theme::accent);
    draw_text(canvas_, *font::body(), cfg_.looks[night_look].name, 718, 400, theme::text);
    draw_text(canvas_, *font::small(), "by night", 718 + text_width(*font::body(), cfg_.looks[night_look].name) + 10, 405, theme::text_faint);

    draw_text(canvas_, *font::body(), "Dim when idle", 688, 452, theme::text);
    if (ui_.changed_id() != IdDimming)
        dimming_index_ = dimming_index(sched.dimming_timeout_s);
    ui_.chips(IdDimming, Rect{688, 484, 520, 34}, kDimmingLabels, kDimmingCount, dimming_index_, 22);
    if (ui_.changed_id() == IdDimming)
        sched.dimming_timeout_s = kDimmingSeconds[std::clamp(dimming_index_, 0, kDimmingCount - 1)];

    draw_text(canvas_, *font::body(), "Same schedule when docked", 688, 548, theme::text);
    ui_.toggle(IdDockedSame, Rect{1152, 548, 56, 32}, cfg_.docked_same);
    draw_text(canvas_, *font::small(), "Off keeps separate handheld and docked schedules.", 688, 592, theme::text_faint);

    draw_footer(kSubHints, static_cast<int>(sizeof(kSubHints) / sizeof(kSubHints[0])));
}

// ---------------------------------------------------------------- About

void App::draw_about(bool compare_held) {
    (void)compare_held;
    draw_header(env_);
    char buf[96];

    if (ui_.clicked(IdProbeDisplay) && hooks_.probe_display) {
        probe_result_ = Diagnostics{};
        hooks_.probe_display(probe_result_, hooks_.user);
        probing_display_ = true, probing_services_ = false;
        changed();
    }
    if (ui_.clicked(IdProbeServices) && hooks_.probe_services) {
        probe_result_ = Diagnostics{};
        hooks_.probe_services(probe_result_, hooks_.user);
        probing_display_ = false, probing_services_ = true;
        changed();
    }

    // ---- What works, what does not, and why.
    ui_.panel(Rect{theme::margin, 100, 592, 556});
    draw_text(canvas_, *font::item(), "Status", 72, 118, theme::text);

    draw_text(canvas_, *font::label(), "Working in this alpha", 72, 164, theme::accent);
    static const char *const working[] = {
        "The complete Fizeau color engine",
        "Presets, day/night schedule, smooth fades",
        "Tint shown live on this screen",
        "Settings saved to sdmc:/switch/Hearthlight",
    };
    for (std::size_t i = 0; i < sizeof(working) / sizeof(working[0]); ++i) {
        int y = 196 + static_cast<int>(i) * 30;
        draw_icon(canvas_, Icon::Check, 20, 72, y + 2, theme::accent);
        draw_text(canvas_, *font::body(), working[i], 104, y, theme::text);
    }

    draw_text(canvas_, *font::label(), "Not working yet", 72, 334, theme::text_dim);
    static const char *const missing[] = {
        "Tint outside this app: HOME menu, games",
        "A background service or overlay",
    };
    for (std::size_t i = 0; i < sizeof(missing) / sizeof(missing[0]); ++i) {
        int y = 366 + static_cast<int>(i) * 30;
        canvas_.fill_ring(82, y + 12, 8.0f, 6.0f, theme::text_faint);
        draw_text(canvas_, *font::body(), missing[i], 104, y, theme::text_dim);
    }

    static const char *const why =
        "Fizeau colors the whole console through a color unit in the Switch 1 display hardware. Switch 2 has no "
        "known equivalent that homebrew can reach: an app only gets its own display layer, with no color controls, "
        "and a background plugin cannot reach the display at all. Tinting the whole system needs new reverse "
        "engineering of the compositor.";
    wrap_text(canvas_, *font::small(), why, 72, 436, 536, theme::text_dim, 6);

    std::snprintf(buf, sizeof(buf), "v%s alpha  Engine from Fizeau by averne (GPL-2.0)", hooks_.version);
    draw_text(canvas_, *font::small(), buf, 72, 606, theme::text_faint);
    draw_text(canvas_, *font::small(), "Built with libounce and kaiHEN  Font: Inter (OFL)", 72, 628, theme::text_faint);

    // ---- Facts about this console, gathered by the platform code.
    ui_.panel(Rect{660, 100, 576, 556});
    draw_text(canvas_, *font::item(), "Diagnostics", 688, 118, theme::text);
    int y = 158;
    for (int i = 0; i < diag_.count && y < 552; ++i)
        y = wrap_text(canvas_, *font::small(), diag_.lines[i].text, 688, y, 520, theme::text_dim, 2);
    if (probing_display_ || probing_services_) {
        draw_text(canvas_, *font::label(), probing_display_ ? "Display probe" : "Service probe", 688, y + 6, theme::accent);
        y += 36;
        for (int i = 0; i < probe_result_.count && y < 552; ++i)
            y = wrap_text(canvas_, *font::small(), probe_result_.lines[i].text, 688, y, 520, theme::text_dim, 2);
    }

    ui_.button(IdProbeDisplay, Rect{688, 606, 250, 40}, hooks_.probe_display ? "Probe display" : "Display probe: n/a");
    ui_.button(IdProbeServices, Rect{958, 606, 250, 40}, hooks_.probe_services ? "Probe services" : "Service probe: n/a");

    static const Hint hints[] = { {"B", "Back"}, {"A", "Select"}, {"+", "Exit"} };
    draw_footer(hints, static_cast<int>(sizeof(hints) / sizeof(hints[0])));
}

} // namespace hl
