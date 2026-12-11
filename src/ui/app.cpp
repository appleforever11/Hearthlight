// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// App state, the effective color settings, and the Home screen.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "gfx/scene.h"
#include "gfx/theme.h"
#include "ui/app_internal.h"

namespace hl {

using namespace detail;

namespace {

uint32_t g_background[theme::screen_w * theme::screen_h];
bool g_background_ready = false;

bool same_settings(const Settings &a, const Settings &b) {
    return a.temperature == b.temperature && a.saturation == b.saturation && a.hue == b.hue &&
           a.contrast == b.contrast && a.gamma == b.gamma && a.luminance == b.luminance &&
           a.range_lo == b.range_lo && a.range_hi == b.range_hi;
}

void build_background(Canvas &c) {
    c.fill_rect_vgradient(0, 0, theme::screen_w, theme::screen_h, theme::bg_top, theme::bg_bottom);
    c.fill_radial(1120, 10, 620, theme::accent_deep.with_alpha(56));
    c.fill_radial(40, 760, 640, theme::cool.with_alpha(44));
    c.fill_radial(260, 60, 420, Color::hex(0x8A5CF6).with_alpha(30));
}

} // namespace

namespace detail {

// A time span, e.g. "9:00-9:30 PM" or "11:30 PM-12:15 AM".
void format_range(char *buf, int size, uint32_t from_s, uint32_t to_s) {
    char from[16], to[16];
    format_clock(from, sizeof(from), from_s), format_clock(to, sizeof(to), to_s);
    std::size_t from_len = std::strlen(from), to_len = std::strlen(to);
    if (from_len > 3 && to_len > 3 && std::strcmp(from + from_len - 2, to + to_len - 2) == 0)
        from[from_len - 3] = '\0'; // Same half of the day
    std::snprintf(buf, size, "%s-%s", from, to);
}

Color white_as(uint32_t temperature) {
    float r, g, b;
    whitepoint(temperature, r, g, b);
    auto to8 = [](float v) { return static_cast<uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f)); };
    return Color(to8(r), to8(g), to8(b));
}

Icon phase_icon(Phase phase) {
    switch (phase) {
        default:
        case Phase::Day:    return Icon::Sun;
        case Phase::Dusk:   return Icon::Dusk;
        case Phase::Night:  return Icon::Moon;
        case Phase::Dawn:   return Icon::Dawn;
    }
}

int wrap_text(Canvas &canvas, const Font &font, const char *text, int x, int y, int width, Color color, int max_lines) {
    int line = 0;
    const char *start = text;
    while (*start && line < max_lines) {
        const char *fit = start;   // Furthest point known to fit on this line
        const char *probe = start; // Start of the word being considered
        while (*probe) {
            const char *word_end = probe;
            while (*word_end && *word_end != ' ')
                ++word_end;
            if (text_width(font, start, word_end) > width)
                break;
            fit = word_end;
            probe = word_end;
            while (*probe == ' ')
                ++probe;
        }
        if (fit == start) {
            // A single word is longer than the line: cut it.
            const char *word_end = start;
            while (*word_end && *word_end != ' ' && text_width(font, start, word_end + 1) <= width)
                ++word_end;
            fit = word_end;
            if (fit == start)
                break;
        }
        char piece[96];
        int length = std::min<int>(static_cast<int>(fit - start), static_cast<int>(sizeof(piece) - 1));
        std::memcpy(piece, start, static_cast<std::size_t>(length));
        piece[length] = '\0';
        draw_text(canvas, font, piece, x, y + line * (line_height(font) + 6), color);
        ++line;
        start = fit;
        while (*start == ' ')
            ++start;
    }
    return y + line * (line_height(font) + 6);
}

void draw_preview_content(Canvas &canvas, int x, int y) {
    canvas.blit_rgba_rounded(x, y, kSceneW, kSceneH, scene_image(), kSceneW, 12.0f);
    for (int i = 0; i < 8; ++i)
        canvas.fill_round_rect(x + 344 + (i % 4) * 56, y + (i / 4) * 56, 48, 48, 10.0f, kSwatches[i]);
    // A 16-step gray ramp, the quickest way to judge luminance and range changes.
    canvas.fill_round_rect(x + 344, y + 116, 208, 20, 6.0f, kSwatches[7]);
    for (int i = 1; i < 16; ++i) {
        uint8_t v = static_cast<uint8_t>(i * 17);
        canvas.fill_rect(x + 344 + i * 13, y + 118, 12, 16, Color(v, v, v));
    }
}

} // namespace detail

App::App() : ui_(canvas_, input_) {}

void App::init(const Hooks &hooks, const Diagnostics &diagnostics) {
    hooks_ = hooks;
    diag_ = diagnostics;
    dirty_ = true;
}

void App::set_config(Config config) {
    config_sanitize(config);
    cfg_ = config;
    ui_.reset();
    dirty_ = true;
}

void App::set_screen(Screen screen) {
    if (screen == screen_)
        return;
    if (screen == Screen::FineTune)
        edit_look_ = cfg_.manual ? cfg_.manual_look : std::clamp(rendered_look_, 0, kLookCount - 1);
    screen_ = screen;
    // Mid-draw, the widgets of the old screen still have to be registered; the
    // reset then happens as soon as the draw ends.
    if (drawing_)
        deferred_reset_ = true;
    else
        ui_.reset();
    dirty_ = true;
}

void App::save_now() {
    if (hooks_.save)
        hooks_.save(cfg_, hooks_.user);
    save_pending_ = false, save_at_ms_ = 0;
}

void App::changed() {
    dirty_ = true;
    if (!save_pending_)
        save_pending_ = true, save_at_ms_ = input_.now_ms + 600;
}

void App::select_look(int index) {
    if (index < 0 || index >= kLookCount)
        return;
    // Choosing the pinned look again releases it, back to the schedule.
    if (cfg_.manual && cfg_.manual_look == index)
        cfg_.manual = false;
    else
        cfg_.manual = true, cfg_.manual_look = index;
    changed();
}

void App::compute_effective(const Env &env) {
    const Schedule &sched = cfg_.schedule_for(env.docked);
    int day_look = std::clamp(sched.day_look, 0, kLookCount - 1),
        night_look = std::clamp(sched.night_look, 0, kLookCount - 1);

    Settings settings = {};
    int source = night_look;
    if (cfg_.manual) {
        source = std::clamp(cfg_.manual_look, 0, kLookCount - 1);
        settings = cfg_.looks[source].settings;
    } else {
        settings = cfg_.looks[day_look].settings;
        Settings night = cfg_.looks[night_look].settings;
        phase_ = evaluate_schedule(sched, settings, night, env.seconds_of_day, settings);
        source = phase_ == Phase::Day ? day_look : night_look;
    }

    effective_components_ = cfg_.looks[source].components;
    effective_filter_ = cfg_.looks[source].filter;
    if (!cfg_.active) {
        settings = Settings{};
        effective_components_ = Component_All, effective_filter_ = Filter::None;
    }

    settings = apply_strength(settings, static_cast<float>(cfg_.strength) / 100.0f);

    // Dimming: after the configured idle time, as Fizeau's dimming_timeout
    // does, down to the dim level Fizeau uses. A look that is already darker
    // than that level goes one step further down instead, so dimming shows.
    uint32_t idle_ms = input_.now_ms - idle_since_ms_;
    if (cfg_.active && sched.dimming_timeout_s && idle_ms >= sched.dimming_timeout_s * 1000u) {
        float dimmed = env.docked ? kDimmedLumaDocked : kDimmedLumaHandheld;
        settings.luminance = settings.luminance > dimmed ? dimmed : std::max(settings.luminance + dimmed, -1.0f);
    }

    effective_ = settings;
    rendered_look_ = source;
}

void App::update(const Input &input, const Env &env_in) {
    Env env = env_in;
    if (time_override_)
        env.seconds_of_day = time_override_s_;
    input_ = input, env_ = env;

    if (input.pressed & kBtnPlus) {
        save_now();
        exit_ = true;
        return;
    }
    if (input.pressed || input.held || input.touch_active)
        idle_since_ms_ = input.now_ms;

    ui_.begin();

    // Shortcuts that work everywhere.
    if (screen_ == Screen::Home && (input.pressed & (kBtnL | kBtnR))) {
        cfg_.manual = true;
        cfg_.manual_look = (cfg_.manual_look + (input.pressed & kBtnR ? 1 : -1) + kLookCount) % kLookCount;
        changed();
    }
    if (input.pressed & kBtnX) {
        cfg_.manual = !cfg_.manual;
        changed();
    }
    if (input.pressed & kBtnMinus) {
        cfg_.active = !cfg_.active;
        changed();
    }
    if ((input.pressed & kBtnB) && screen_ != Screen::Home)
        set_screen(Screen::Home);

    // Screen changes happen here, before drawing, so the new screen is the one
    // that gets drawn.
    for (int i = 0; i < 4; ++i)
        if (ui_.clicked(IdTabHome + i))
            set_screen(static_cast<Screen>(i));
    if (screen_ == Screen::Home && ui_.clicked(IdScheduleCard))
        set_screen(Screen::Schedule);
    if (ui_.changed)
        changed();

    compute_effective(env);

    char clock[16];
    format_clock(clock, sizeof(clock), env.seconds_of_day);
    bool compare = (input.held & kBtnY) != 0;
    // Redraw when anything visible differs from the frame already on screen.
    bool needs = redraw_next_ || ui_.changed || ui_.interacted() || screen_ != drawn_screen_ ||
                 !same_settings(effective_, rendered_settings_) ||
                 effective_components_ != rendered_components_ || effective_filter_ != rendered_filter_ ||
                 compare != rendered_bypass_ || std::strcmp(clock, last_clock_) != 0;
    redraw_next_ = false;
    std::snprintf(last_clock_, sizeof(last_clock_), "%s", clock);
    if (needs)
        dirty_ = true;

    if (save_pending_ && input.now_ms >= save_at_ms_)
        save_now();
}

void App::render(Canvas &canvas) {
    canvas_ = canvas;
    if (!g_background_ready) {
        Canvas bg;
        bg.reset(g_background, theme::screen_w, theme::screen_h, theme::screen_w);
        build_background(bg);
        g_background_ready = true;
    }
    canvas_.blit_rgba(0, 0, theme::screen_w, theme::screen_h, g_background, theme::screen_w);

    bool compare = (input_.held & kBtnY) != 0;
    Screen drawn = screen_;
    drawing_ = true;
    switch (screen_) {
        default:
        case Screen::Home:     draw_home(env_, compare); break;
        case Screen::FineTune: draw_fine_tune(compare); break;
        case Screen::Schedule: draw_schedule(compare); break;
        case Screen::About:    draw_about(compare); break;
    }
    drawing_ = false;
    ui_.end();
    if (deferred_reset_) {
        deferred_reset_ = false;
        ui_.reset();
        dirty_ = true; // The frame just drawn is of the screen we left
    }
    // The focus just landed on its starting widget: draw its ring next frame.
    if (ui_.focus_moved())
        redraw_next_ = true;

    if (!tint_built_ || !same_settings(tint_settings_, effective_) || tint_components_ != effective_components_ ||
        tint_filter_ != effective_filter_) {
        tint_.build(effective_, effective_components_, effective_filter_);
        tint_built_ = true, tint_settings_ = effective_;
        tint_components_ = effective_components_, tint_filter_ = effective_filter_;
    }

    rendered_settings_ = effective_;
    rendered_components_ = effective_components_;
    rendered_filter_ = effective_filter_;
    rendered_bypass_ = compare;
    drawn_screen_ = drawn;
}

// ---------------------------------------------------------------- shared chrome

void App::draw_header(const Env &env) {
    draw_logo_tile(canvas_, 44, 26, 44);
    draw_text(canvas_, *font::title(), "Hearthlight", 102, 26, theme::text);

    static const char *const tabs[] = { "Home", "Fine-tune", "Schedule", "About" };
    int tab_x = theme::screen_w / 2 - 2 * 118;
    for (int i = 0; i < 4; ++i) {
        Rect rect{tab_x + i * 118, 30, 112, 40};
        bool selected = static_cast<int>(screen_) == i;
        if (selected)
            canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, 12.0f, theme::card_strong);
        draw_text(canvas_, *font::label(), tabs[i], rect.x + rect.w / 2, center_text(*font::label(), rect.y, rect.h),
            selected ? theme::accent : theme::text_dim, Align::Center);
        if (ui_.hotspot(IdTabHome + i, rect))
            canvas_.stroke_round_rect(rect.x - 3, rect.y - 3, rect.w + 6, rect.h + 6, 15.0f, theme::knob, 2);
    }

    char clock[16];
    format_clock(clock, sizeof(clock), env.seconds_of_day);
    draw_text(canvas_, *font::item(), clock, theme::screen_w - theme::margin, 36, theme::text, Align::Right);
}

void App::draw_footer(const Hint *hints, int count) {
    int x = theme::margin;
    for (int i = 0; i < count; ++i) {
        ui_.hint(x, 666, hints[i].key, hints[i].label, theme::knob);
        int key_w = std::max(text_width(*font::small(), hints[i].key) + 18, 30);
        x += key_w + 10 + text_width(*font::small(), hints[i].label) + 32;
    }
}

// ---------------------------------------------------------------- Home

void App::draw_home(const Env &env, bool compare_held) {
    // Choices act before drawing, so the frame shows their result.
    for (int i = 0; i < kLookCount; ++i)
        if (ui_.clicked(IdLookFirst + i))
            select_look(i);
    compute_effective(env);

    draw_header(env);

    const Schedule &sched = cfg_.schedule_for(env.docked);
    const bool active = cfg_.active;
    const bool dimmed = cfg_.active && sched.dimming_timeout_s != 0 &&
                        input_.now_ms - idle_since_ms_ >= sched.dimming_timeout_s * 1000u;
    char buf[96], time[16];

    // ---- Hero card: what is in effect now, and how strongly.
    ui_.panel(Rect{theme::margin, 100, 600, 256});

    // Status pill.
    const char *pill_text = "Paused";
    Icon pill_icon = Icon::Power;
    if (active) {
        if (cfg_.manual) {
            const Look &look = cfg_.looks[std::clamp(cfg_.manual_look, 0, kLookCount - 1)];
            pill_text = look.name;
            pill_icon = look.settings.temperature >= kD65Temp ? Icon::Sun : Icon::Moon;
        } else {
            pill_text = phase_name(phase_);
            pill_icon = phase_icon(phase_);
        }
    }
    int pill_w = 12 + 18 + 8 + text_width(*font::label(), pill_text) + 14;
    canvas_.fill_round_rect(72, 122, pill_w, 32, 16.0f, theme::card_strong);
    draw_icon(canvas_, pill_icon, 18, 84, 129, active ? theme::accent : theme::text_dim);
    draw_text(canvas_, *font::label(), pill_text, 110, center_text(*font::label(), 122, 32), theme::text);

    // Auto / pinned.
    static const char *const mode_labels[] = { "Auto", "Pinned" };
    if (ui_.changed_id() != IdMode)
        mode_index_ = cfg_.manual ? 1 : 0;
    int mode_w = Ui::chips_width(mode_labels, 2);
    ui_.chips(IdMode, Rect{616 - mode_w, 121, mode_w, 34}, mode_labels, 2, mode_index_);
    if (ui_.changed_id() == IdMode) {
        cfg_.manual = mode_index_ == 1;
        changed();
    }

    // The headline number.
    if (active) {
        std::snprintf(buf, sizeof(buf), "%u", effective_.temperature);
        draw_text(canvas_, *font::huge(), buf, 68, 162, theme::text);
        int digits_w = text_width(*font::huge(), buf);
        // Baselines of the two sizes align.
        draw_text(canvas_, *font::big(), "K", 68 + digits_w + 10, 162 + ascent(*font::huge()) - ascent(*font::big()), theme::accent);
    } else {
        draw_text(canvas_, *font::hero(), "Off", 72, 184, theme::text_dim);
    }

    // One line about why.
    if (!active) {
        std::snprintf(buf, sizeof(buf), "Filter paused. Press - to resume.");
    } else if (dimmed) {
        uint32_t minutes = std::max<uint32_t>(sched.dimming_timeout_s / 60u, 1u);
        std::snprintf(buf, sizeof(buf), "Dimmed after %u min idle. Any button or touch restores it.", minutes);
    } else if (cfg_.manual) {
        std::snprintf(buf, sizeof(buf), "Pinned. Tap the preset again, or press X, for Auto.");
    } else {
        switch (phase_) {
            default:
            case Phase::Day:   format_clock(time, sizeof(time), sched.dusk_begin.seconds());
                     std::snprintf(buf, sizeof(buf), "Day look until dusk at %s.", time); break;
            case Phase::Dusk:  format_clock(time, sizeof(time), sched.dusk_end.seconds());
                     std::snprintf(buf, sizeof(buf), "Fading to the night look until %s.", time); break;
            case Phase::Night: format_clock(time, sizeof(time), sched.dawn_begin.seconds());
                     std::snprintf(buf, sizeof(buf), "Night look until dawn at %s.", time); break;
            case Phase::Dawn:  format_clock(time, sizeof(time), sched.dawn_end.seconds());
                     std::snprintf(buf, sizeof(buf), "Fading to the day look until %s.", time); break;
        }
    }
    draw_text(canvas_, *font::body(), buf, 72, 258, active ? theme::text_dim : theme::accent);

    // Strength.
    Color label_color = active ? theme::text : theme::text_faint;
    draw_text(canvas_, *font::body(), "Strength", 72, 306, label_color);
    if (ui_.changed_id() != IdStrength)
        strength_f_ = static_cast<float>(cfg_.strength) / 100.0f;
    ui_.slider(IdStrength, Rect{204, 318, 330, 14}, strength_f_, 0.0f, 1.0f, 0.01f);
    if (ui_.changed_id() == IdStrength) {
        cfg_.strength = static_cast<int>(std::lround(strength_f_ * 100.0f));
        changed();
    }
    std::snprintf(buf, sizeof(buf), "%d%%", cfg_.strength);
    draw_text(canvas_, *font::label(), buf, 616, 308, active ? theme::text : theme::text_faint, Align::Right);

    // ---- Preview card.
    ui_.panel(Rect{660, 100, 576, 256});
    draw_text(canvas_, *font::label(), "Live preview", 688, 120, theme::text);
    draw_text(canvas_, *font::small(), "Hold Y for the original", 1208, 122, theme::text_faint, Align::Right);
    draw_preview_content(canvas_, 688, 158);
    draw_text(canvas_, *font::small(), compare_held ? "Showing the original" : "This screen only (alpha)",
        1208, 304, compare_held ? theme::accent : theme::text_dim, Align::Right);

    // ---- Presets.
    for (int i = 0; i < kLookCount; ++i) {
        const Look &look = cfg_.looks[i];
        Rect rect{theme::margin + i * 201, 372, 187, 144};
        bool pinned = active && cfg_.manual && cfg_.manual_look == i;
        ui_.card(IdLookFirst + i, rect, pinned);

        Color tint = white_as(look.settings.temperature);
        canvas_.fill_circle(rect.x + 42, rect.y + 46, 22, theme::bg_top);
        canvas_.fill_circle(rect.x + 42, rect.y + 46, 19, tint);
        // Its role in the schedule, for reference.
        if (sched.day_look == i)
            draw_icon(canvas_, Icon::Sun, 18, rect.x + 127, rect.y + 20, theme::cool);
        if (sched.night_look == i)
            draw_icon(canvas_, Icon::Moon, 18, rect.x + 151, rect.y + 20, theme::accent);
        if (pinned)
            draw_icon(canvas_, Icon::Check, 20, rect.x + rect.w - 38, rect.y + 110, theme::accent);

        draw_text(canvas_, *font::item(), look.name, rect.x + 20, rect.y + 78, theme::text);
        std::snprintf(buf, sizeof(buf), "%u K", look.settings.temperature);
        draw_text(canvas_, *font::small(), buf, rect.x + 20, rect.y + 112, theme::text_dim);
    }

    // ---- Schedule strip.
    Rect strip{theme::margin, 532, 1192, 104};
    ui_.card(IdScheduleCard, strip);
    draw_icon(canvas_, Icon::Clock, 26, 72, 550, theme::accent);
    draw_text(canvas_, *font::item(), "Schedule", 110, 544, theme::text);
    // Dusk and dawn windows, e.g. "Dusk 9:00-9:30 PM   Dawn 7:00-7:30 AM".
    char dusk[32], dawn[32];
    format_range(dusk, sizeof(dusk), sched.dusk_begin.seconds(), sched.dusk_end.seconds());
    format_range(dawn, sizeof(dawn), sched.dawn_begin.seconds(), sched.dawn_end.seconds());
    std::snprintf(buf, sizeof(buf), "Dusk %s   Dawn %s", dusk, dawn);
    draw_text(canvas_, *font::small(), buf, 110, 582, theme::text_dim);
    draw_timeline(Rect{476, 556, 672, 36}, sched, env.seconds_of_day, true);
    draw_icon(canvas_, Icon::ChevronRight, 22, 1180, 573, theme::text_faint);

    static const Hint hints[] = {
        {"L R", "Presets"}, {"A", "Select"}, {"X", "Auto or pinned"},
        {"Y", "Hold: original"}, {"-", "Pause"}, {"+", "Exit"},
    };
    draw_footer(hints, static_cast<int>(sizeof(hints) / sizeof(hints[0])));
}

void App::draw_timeline(Rect rect, const Schedule &schedule, uint32_t now_s, bool with_labels) {
    float radius = rect.h * 0.5f;
    canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, radius, theme::card_strong);

    const float day = 86400.0f;
    float dusk_begin = static_cast<float>(schedule.dusk_begin.seconds()), dusk_end = static_cast<float>(schedule.dusk_end.seconds()),
          dawn_begin = static_cast<float>(schedule.dawn_begin.seconds()), dawn_end = static_cast<float>(schedule.dawn_end.seconds());

    Canvas::ClipSave save = canvas_.clip_save();
    canvas_.clip_to(rect.x + 2, rect.y + 2, rect.w - 4, rect.h - 4);
    for (int x = rect.x; x < rect.right(); ++x) {
        float t = (static_cast<float>(x - rect.x) + 0.5f) / static_cast<float>(rect.w) * day;
        // How far into night the moment is: 0 by day, 1 by night, fading across dusk and dawn.
        float night = 1.0f;
        bool is_day = dawn_end <= dusk_begin ? (t >= dawn_end && t < dusk_begin) : (t >= dawn_end || t < dusk_begin);
        if (is_day)
            night = 0.0f;
        else if (dusk_end > dusk_begin && t >= dusk_begin && t < dusk_end)
            night = 1.0f - (t - dusk_begin) / (dusk_end - dusk_begin);
        else if (dawn_end > dawn_begin && t >= dawn_begin && t < dawn_end)
            night = 1.0f - (t - dawn_begin) / (dawn_end - dawn_begin);
        canvas_.fill_rect(x, rect.y + 2, 1, rect.h - 4, Color::lerp(theme::day_fill, theme::night_fill, night));
    }
    canvas_.clip_restore(save);

    if (with_labels) {
        static const char *const labels[] = { "12a", "3", "6", "9a", "12p", "3", "6", "9p" };
        const Font &font = *font::small();
        for (int i = 0; i < 8; ++i) {
            int x = rect.x + rect.w * i * 3 / 24;
            // Keep the end labels inside the bar's span.
            x = std::clamp(x, rect.x + 10, rect.right() - 10);
            draw_text(canvas_, font, labels[i], x, rect.bottom() + 2, theme::text_faint, Align::Center);
        }
    }

    // Now.
    if (now_s < 86400u) {
        int x = rect.x + static_cast<int>(static_cast<float>(rect.w) * static_cast<float>(now_s) / day);
        x = std::clamp(x, rect.x + 1, rect.right() - 2);
        canvas_.fill_rect(x - 1, rect.y - 5, 3, rect.h + 10, theme::knob);
        canvas_.fill_circle(x + 1, rect.y - 7, 4.0f, theme::knob);
    }
}

} // namespace hl
