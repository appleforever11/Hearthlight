// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Host simulator: runs the real app code on a desktop and either renders
// screenshots (--shots DIR) or runs interaction self-tests (--test).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "png.h"
#include "ui/app.h"

using namespace hl;

namespace {

constexpr int kW = 1280, kH = 720;

uint32_t g_frame[kW * kH];
Config g_saved = default_config();
int g_save_count = 0;
int g_checks = 0, g_failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(condition)) {                                                 \
            ++g_failures;                                                   \
            std::printf("  FAIL line %d: %s\n", __LINE__, #condition);      \
        }                                                                   \
    } while (0)

void on_save(const Config &config, void *user) {
    *static_cast<Config *>(user) = config;
    ++g_save_count;
}

void fake_display_probe(Diagnostics &diag, void *) {
    diag.add("nvdrv: session opened");
    diag.add("/dev/nvmap: reachable");
    diag.add("/dev/nvhost-gpu: reachable");
    diag.add("/dev/nvdisp-disp0: refused (2-2021)");
    diag.add("/dev/nvdisp-disp1: refused (2-2021)");
}

void fake_service_probe(Diagnostics &diag, void *) {
    diag.add("vi:u: refused");
    diag.add("vi:m: refused");
    diag.add("omm: connects");
    diag.add("lbl: refused");
}

Diagnostics sample_diagnostics() {
    Diagnostics diag;
    diag.add("Hearthlight 0.1.0 alpha, Switch 2, system 23.0.1");
    diag.add("kaiHEN: HEN process 0x2f1, protocol 14");
    diag.add("Mode: handheld, display 1280 x 720");
    diag.add("VI2: 60 Hz, HDR output not active");
    return diag;
}

// Widget geometry mirrored from the screen code, for touch-driven tests.
constexpr int kTabX = 640 - 2 * 118;
constexpr int kPresetX = 44, kPresetPitch = 201;

struct Sim {
    App app;
    Canvas canvas;
    Env env;
    Input in = {};
    uint32_t ms = 0;
    bool touch_down = false;
    float touch_x = 0.0f, touch_y = 0.0f;

    explicit Sim(const Diagnostics &diag, const Config &config = default_config()) {
        App::Hooks hooks;
        hooks.save = on_save, hooks.user = &g_saved, hooks.version = "0.1.0";
        hooks.probe_display = fake_display_probe, hooks.probe_services = fake_service_probe;
        app.init(hooks, diag);
        app.set_config(config);
        canvas.reset(g_frame, kW, kH, kW);
        env.seconds_of_day = 22u * 3600u + 41u * 60u;
        settle();
    }

    void frame(uint32_t pressed = 0, uint32_t held = 0) {
        Input next = {};
        next.pressed = pressed, next.held = held, next.released = in.held & ~held;
        next.now_ms = ms += 16;
        next.touch_active = touch_down, next.touch_x = touch_x, next.touch_y = touch_y;
        next.touch_pressed = touch_down && !in.touch_active;
        next.touch_released = !touch_down && in.touch_active;
        in = next;
        app.update(in, env);
        if (app.dirty()) {
            app.render(canvas);
            if (app.tint_enabled())
                apply_tint(g_frame, kW * kH, app.tint());
            app.presented();
        }
    }

    void settle(int frames = 3) {
        for (int i = 0; i < frames; ++i)
            frame();
    }

    void press(uint32_t button) {
        frame(button, button);
        frame(0, 0);
        settle();
    }

    void touch(float x, float y) {
        touch_down = true, touch_x = x, touch_y = y;
        frame();
    }
    void drag(float x, float y) {
        touch_x = x, touch_y = y;
        frame();
    }
    void release() {
        touch_down = false;
        frame();
        settle();
    }
    void tap(float x, float y) {
        touch(x, y);
        release();
    }
};

std::string join(const char *dir, const char *name) {
    return std::string(dir) + "/" + name;
}

void shot(const char *dir, const char *name) {
    std::string path = join(dir, name);
    if (sim::write_png(path.c_str(), g_frame, kW, kH, kW))
        std::printf("wrote %s\n", path.c_str());
    else
        std::printf("FAILED to write %s\n", path.c_str());
}

int run_shots(const char *dir) {
    {
        Sim sim(sample_diagnostics());
        shot(dir, "01-home-night.png");
        sim.press(kBtnR);
        shot(dir, "02-home-pinned-candle.png");
    }
    {
        Sim sim(sample_diagnostics());
        sim.app.set_time_override(true, 14u * 3600u);
        sim.settle();
        shot(dir, "03-home-day.png");
        sim.frame(0, kBtnY);
        shot(dir, "04-home-original-hold-y.png");
        sim.frame(0, 0);
        sim.press(kBtnMinus);
        shot(dir, "05-home-paused.png");
    }
    {
        Sim sim(sample_diagnostics());
        sim.app.set_screen(Screen::FineTune);
        sim.settle();
        shot(dir, "06-fine-tune.png");
    }
    {
        Sim sim(sample_diagnostics());
        sim.app.set_screen(Screen::Schedule);
        sim.settle();
        shot(dir, "07-schedule.png");
    }
    {
        Sim sim(sample_diagnostics());
        sim.app.set_screen(Screen::About);
        sim.settle();
        sim.tap(813, 626);  // Probe display
        sim.tap(1083, 626); // Probe services: replaces the first probe's results
        sim.app.set_screen(Screen::About);
        sim.settle();
        sim.tap(813, 626);
        shot(dir, "08-about.png");
    }
    return 0;
}

int run_tests() {
    // ---- Color pipeline.
    {
        TintTables identity;
        identity.build(Settings{}, Component_All, Filter::None);
        CHECK(identity.identity);
        uint32_t pixel = 0xFF8040C0;
        apply_tint(&pixel, 1, identity);
        CHECK(pixel == 0xFF8040C0);

        Settings night;
        night.temperature = 3400;
        TintTables tint;
        tint.build(night, Component_All, Filter::None);
        CHECK(!tint.identity && tint.diagonal);
        uint32_t white = 0xFFFFFFFF;
        apply_tint(&white, 1, tint);
        CHECK((white & 0xFF) > ((white >> 16) & 0xFF)); // White turns warm: more red than blue

        Settings mixed = night;
        mixed.saturation = 0.5f, mixed.hue = 0.2f, mixed.contrast = 1.2f, mixed.gamma = 2.2f, mixed.luminance = 0.1f;
        TintTables full;
        full.build(mixed, Component_All, Filter::None);
        CHECK(!full.identity && !full.diagonal);
        uint32_t gray = 0xFF808080;
        apply_tint(&gray, 1, full);
        CHECK((gray >> 24) == 0xFF);

        // A single-channel filter keeps only that channel: everything else drops to black.
        Settings filtered;
        TintTables mono;
        mono.build(filtered, Component_All, Filter::Green);
        uint32_t colors[3] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF }; // Blue, green, red inputs (R is the low byte)
        apply_tint(colors, 3, mono);
        int green_of[3];
        for (int i = 0; i < 3; ++i) {
            CHECK((colors[i] & 0xFF) == 0 && ((colors[i] >> 16) & 0xFF) == 0 && (colors[i] >> 24) == 0xFF);
            green_of[i] = (colors[i] >> 8) & 0xFF;
        }
        CHECK(green_of[1] > green_of[2] && green_of[2] > green_of[0]); // Green is the brightest primary

        // Only the ticked output channels are transformed; the others pass through, as in Fizeau.
        Settings warm;
        warm.temperature = 3400;
        TintTables partial;
        partial.build(warm, Component_Red | Component_Green, Filter::None);
        uint32_t pixels[2] = { 0xFF305070, 0xFFC0A080 };
        apply_tint(pixels, 2, partial);
        CHECK(((pixels[0] >> 16) & 0xFF) == 0x30 && ((pixels[1] >> 16) & 0xFF) == 0xC0); // Blue untouched
        CHECK(((pixels[1] >> 8) & 0xFF) != 0xA0);                                          // Green is scaled at 3400 K
    }

    // ---- Schedule.
    {
        Schedule schedule;
        Settings day = default_config().looks[kLookDay].settings, night = default_config().looks[kLookNight].settings, out;
        CHECK(evaluate_schedule(schedule, day, night, 14u * 3600u, out) == Phase::Day && out.temperature == kD65Temp);
        CHECK(evaluate_schedule(schedule, day, night, 22u * 3600u, out) == Phase::Night && out.temperature == night.temperature);
        // Dusk starts from the day look and arrives at the night look.
        CHECK(evaluate_schedule(schedule, day, night, 21u * 3600u, out) == Phase::Dusk && out.temperature == day.temperature);
        CHECK(evaluate_schedule(schedule, day, night, 21u * 3600u + 1799u, out) == Phase::Dusk && out.temperature == night.temperature + 2);
        Phase phase = evaluate_schedule(schedule, day, night, 21u * 3600u + 900u, out);
        CHECK(phase == Phase::Dusk && out.temperature == 4950);
        CHECK(std::fabs(out.luminance - -0.10f) < 1e-6f);
        phase = evaluate_schedule(schedule, day, night, 7u * 3600u + 900u, out);
        CHECK(phase == Phase::Dawn && out.temperature == 4950);
        // The small hours belong to the night.
        CHECK(evaluate_schedule(schedule, day, night, 3u * 3600u, out) == Phase::Night);
        CHECK(evaluate_schedule(schedule, day, night, 8u * 3600u, out) == Phase::Day);
        // Half strength halves the distance from daylight.
        Settings half = apply_strength(night, 0.5f);
        CHECK(half.temperature == 4950 && std::fabs(half.luminance - -0.10f) < 1e-6f);
        CHECK(apply_strength(night, 0.0f).is_default());
    }

    // ---- Config round trip and malformed input.
    {
        const char *path = "/tmp/hearthlight-test-config.ini";
        Config config = default_config();
        config.active = false, config.manual = true, config.manual_look = kLookCandle, config.strength = 70, config.docked_same = false;
        config.looks[kLookCustom1].settings.temperature = 4321;
        config.looks[kLookCustom1].settings.saturation = 1.25f;
        config.looks[kLookCustom1].components = Component_Red | Component_Blue;
        config.looks[kLookCustom1].filter = Filter::Blue;
        config.handheld.dusk_begin = {18, 45}, config.handheld.dawn_begin = {5, 45}, config.handheld.dawn_end = {6, 15};
        config.handheld.dimming_timeout_s = 600;
        CHECK(config_save(config, path));
        Config loaded = default_config();
        CHECK(config_load(loaded, path, default_config()));
        CHECK(!loaded.active && loaded.manual && loaded.manual_look == kLookCandle && loaded.strength == 70 && !loaded.docked_same);
        CHECK(loaded.looks[kLookCustom1].settings.temperature == 4321);
        CHECK(loaded.looks[kLookCustom1].settings.saturation == 1.25f);
        CHECK(loaded.looks[kLookCustom1].components == (Component_Red | Component_Blue));
        CHECK(loaded.looks[kLookCustom1].filter == Filter::Blue);
        CHECK(loaded.handheld.dusk_begin == (ClockTime{18, 45}) && loaded.handheld.dawn_end == (ClockTime{6, 15}));
        CHECK(loaded.handheld.dawn_begin == (ClockTime{5, 45}));
        CHECK(loaded.handheld.dimming_timeout_s == 600);
        // A docked schedule of its own survives too.
        Config split = default_config();
        split.docked_same = false, split.docked.night_look = kLookCandle;
        CHECK(config_save(split, path) && config_load(loaded, path, default_config()));
        CHECK(!loaded.docked_same && loaded.docked.night_look == kLookCandle && loaded.handheld.night_look == kLookNight);
        CHECK(loaded.schedule_for(true).night_look == kLookCandle && loaded.schedule_for(false).night_look == kLookNight);

        if (FILE *fp = std::fopen(path, "wb")) {
            std::fputs("[general\nactive = maybe\nstrength = 999999\n[look.night]\ntemperature = abc\nsaturation = nan\n"
                       "[schedule.handheld]\ndusk_begin = 99:99\ndusk_end = 25:00\n", fp);
            std::fclose(fp);
        }
        Config garbage = default_config();
        CHECK(config_load(garbage, path, default_config()));
        CHECK(garbage.active && garbage.strength == 100);
        CHECK(garbage.looks[kLookNight].settings.temperature == 3400); // "abc" keeps the default
        CHECK(garbage.looks[kLookNight].settings.saturation == kDefSat);
        CHECK(garbage.handheld.dusk_begin.seconds() <= 86399u && garbage.handheld.dusk_begin.m < 60);
        Config missing = default_config();
        CHECK(!config_load(missing, "/nonexistent/hearthlight.ini", default_config()));
    }

    // ---- App behavior.
    {
        Sim sim(sample_diagnostics());
        CHECK(sim.app.phase() == Phase::Night && sim.app.effective_settings().temperature == 3400);

        sim.press(kBtnR); // Night -> Candle
        CHECK(sim.app.config().manual && sim.app.config().manual_look == kLookCandle);
        CHECK(sim.app.effective_settings().temperature == 2300);
        sim.press(kBtnL);
        CHECK(sim.app.config().manual_look == kLookNight);
        sim.press(kBtnX); // Back to the schedule
        CHECK(!sim.app.config().manual);
        sim.press(kBtnMinus);
        CHECK(!sim.app.config().active && sim.app.effective_settings().is_default() && !sim.app.tint_enabled());
        sim.press(kBtnMinus);
        CHECK(sim.app.config().active && sim.app.tint_enabled());

        // Tapping a preset pins it; tapping it again releases it.
        sim.tap(kPresetX + 1 * kPresetPitch + 93, 444);
        CHECK(sim.app.config().manual && sim.app.config().manual_look == kLookEvening);
        sim.tap(kPresetX + 1 * kPresetPitch + 93, 444);
        CHECK(!sim.app.config().manual);

        // The strength slider: half strength halves the night temperature's distance from D65.
        sim.tap(204 + 165, 325);
        CHECK(sim.app.config().strength >= 49 && sim.app.config().strength <= 51);
        CHECK(sim.app.effective_settings().temperature == 4950);
        sim.press(kBtnX);
        CHECK(sim.app.config().manual);

        // Tabs by touch, back with B.
        sim.tap(kTabX + 1 * 118 + 56, 50);
        CHECK(sim.app.screen() == Screen::FineTune);
        sim.press(kBtnB);
        CHECK(sim.app.screen() == Screen::Home);
        sim.tap(kTabX + 2 * 118 + 56, 50);
        CHECK(sim.app.screen() == Screen::Schedule);
        sim.press(kBtnB);
        sim.tap(kTabX + 3 * 118 + 56, 50);
        CHECK(sim.app.screen() == Screen::About);
        sim.tap(813, 626), sim.tap(1083, 626);
        sim.press(kBtnB);
        CHECK(sim.app.screen() == Screen::Home);

        // The schedule card opens the Schedule screen.
        sim.tap(400, 560);
        CHECK(sim.app.screen() == Screen::Schedule);

        // A time slider takes the touched position, in 15 minute steps.
        sim.touch(337, 314);
        sim.release();
        ClockTime dusk = sim.app.config().handheld.dusk_begin;
        CHECK(dusk.h == 11 && dusk.m == 45);
        sim.press(kBtnB);
        CHECK(sim.app.screen() == Screen::Home);
    }

    // ---- Dimming after idle time.
    {
        Config config = default_config();
        config.handheld.dimming_timeout_s = 60;
        Sim sim(sample_diagnostics(), config);
        sim.app.set_time_override(true, 14u * 3600u);
        sim.settle();
        CHECK(sim.app.phase() == Phase::Day && sim.app.effective_settings().luminance == 0.0f);
        sim.ms += 61 * 1000;
        sim.settle();
        CHECK(sim.app.effective_settings().luminance < 0.0f); // Dimmed, and only ever darker
        sim.press(kBtnA);
        CHECK(sim.app.effective_settings().luminance == 0.0f); // Input restores it
    }

    // ---- Fine-tune by touch.
    {
        Sim sim(sample_diagnostics());
        sim.app.set_screen(Screen::FineTune);
        sim.settle();
        sim.touch(72 + 535, 241); // Far right: maximum temperature
        sim.release();
        CHECK(sim.app.config().looks[kLookNight].settings.temperature == kMaxTemp);
        sim.touch(72 + 10, 299); // Saturation near its minimum
        sim.release();
        CHECK(sim.app.config().looks[kLookNight].settings.saturation < 0.1f);
        // Channel toggles and the filter.
        sim.tap(688 + 56, 522), sim.tap(688 + 2 * 112 + 56, 522);
        CHECK(sim.app.config().looks[kLookNight].components == Component_Green);
        sim.tap(688 + 3 * 112 + 56, 612);
        CHECK(sim.app.config().looks[kLookNight].filter == Filter::Blue);
        sim.tap(1120, 487); // Reset look
        const Look &look = sim.app.config().looks[kLookNight];
        CHECK(look.settings.temperature == 3400 && look.settings.saturation == 1.0f);
        CHECK(look.components == Component_All && look.filter == Filter::None);
        // Y shows the original while held.
        sim.frame(0, kBtnY);
        CHECK(!sim.app.tint_enabled());
        sim.frame(0, 0);
        CHECK(sim.app.tint_enabled());
    }

    // ---- Gamepad navigation: focus moves, A activates, Left and Right adjust.
    {
        Sim sim(sample_diagnostics());
        CHECK(sim.app.focused_id() == 1); // The focus starts on the Home tab
        sim.press(kBtnRight);
        CHECK(sim.app.focused_id() == 2);
        sim.press(kBtnA);
        CHECK(sim.app.screen() == Screen::FineTune);
        CHECK(sim.app.focused_id() == 1); // A new layout starts again at the top
        sim.press(kBtnDown);
        CHECK(sim.app.focused_id() == 31); // The temperature slider is straight below the tab
        sim.press(kBtnRight);
        CHECK(sim.app.config().looks[kLookNight].settings.temperature == 3450);
        sim.press(kBtnLeft);
        CHECK(sim.app.config().looks[kLookNight].settings.temperature == 3400);
        sim.press(kBtnB);
        CHECK(sim.app.screen() == Screen::Home);
    }

    // ---- Wandering every screen by gamepad never breaks the configuration.
    {
        Sim sim(sample_diagnostics());
        uint32_t seed = 12345u;
        auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 16; };
        for (int screen = 0; screen < 4; ++screen) {
            sim.app.set_screen(static_cast<Screen>(screen));
            sim.settle();
            for (int i = 0; i < 400; ++i) {
                static const uint32_t keys[8] = { kBtnRight, kBtnLeft, kBtnDown, kBtnUp, kBtnA, kBtnB, kBtnA, kBtnDown };
                uint32_t key = keys[next() % 8];
                if (key == kBtnB && screen != 0)
                    continue; // Stay on the screen being exercised
                sim.press(key);
            }
        }
        const Config &config = sim.app.config();
        CHECK(config.strength >= 0 && config.strength <= 100);
        for (int i = 0; i < kLookCount; ++i) {
            const Settings &s = config.looks[i].settings;
            CHECK(s.temperature >= kMinTemp && s.temperature <= kMaxTemp);
            CHECK(config.looks[i].components <= Component_All && config.looks[i].filter <= Filter::Blue);
            CHECK(s.saturation >= 0.0f && s.saturation <= 2.0f && s.gamma >= 0.1f && s.gamma <= 5.0f);
            CHECK(s.hue >= -1.0f && s.hue <= 1.0f && s.contrast >= 0.0f && s.contrast <= 2.0f && s.luminance >= -1.0f && s.luminance <= 1.0f);
            CHECK(s.range_lo <= s.range_hi && s.range_lo >= 0.0f && s.range_hi <= 1.0f);
            // Every look still produces a transform that maps a pixel to a pixel.
            TintTables tables;
            tables.build(s, config.looks[i].components, config.looks[i].filter);
            uint32_t probe = 0xFF806040;
            apply_tint(&probe, 1, tables);
            CHECK((probe >> 24) == 0xFF);
        }
        for (const Schedule *schedule : { &config.handheld, &config.docked }) {
            CHECK(!(schedule->dusk_end < schedule->dusk_begin) && !(schedule->dawn_end < schedule->dawn_begin));
            CHECK(schedule->dusk_begin.seconds() < 86400u && schedule->dawn_end.seconds() < 86400u);
            CHECK(schedule->day_look >= 0 && schedule->day_look < kLookCount);
            CHECK(schedule->night_look >= 0 && schedule->night_look < kLookCount);
        }
    }

    // ---- Saving and exit.
    {
        Sim sim(sample_diagnostics());
        int before = g_save_count;
        sim.press(kBtnR);
        for (int i = 0; i < 60; ++i)
            sim.frame(); // Past the save debounce
        CHECK(g_save_count > before);
        CHECK(g_saved.manual && g_saved.manual_look == kLookCandle);
        CHECK(!sim.app.wants_exit());
        sim.press(kBtnPlus);
        CHECK(sim.app.wants_exit());
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

void benchmark() {
    Sim sim(sample_diagnostics());
    auto started = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) {
        sim.env.seconds_of_day += 60; // A new minute redraws the clock
        sim.frame();
    }
    auto render_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count() / 20;

    Settings mixed;
    mixed.saturation = 0.8f, mixed.hue = 0.1f, mixed.temperature = 3400;
    TintTables slow;
    slow.build(mixed, Component_All, Filter::None);
    started = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i)
        apply_tint(g_frame, kW * kH, slow);
    auto tint_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count() / 20;
    std::printf("host timing: render+tint %.2f ms/frame, worst-case tint pass %.2f ms\n", render_ns / 1e6, tint_ns / 1e6);
}

} // namespace

int main(int argc, char **argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--shots") == 0)
        return run_shots(argv[2]);
    if (argc >= 2 && std::strcmp(argv[1], "--test") == 0) {
        int rc = run_tests();
        benchmark();
        return rc;
    }
    std::printf("usage: %s --shots DIR | --test\n", argv[0]);
    return 2;
}
