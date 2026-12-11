// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Switch 2 entry point: libounce services in, the app's frames out.
#include <switch.h>

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if __has_include(<kaihen.h>)
    #include <kaihen.h>
    #define HL_HAVE_KAIHEN 1
#endif

#include "core/color.h"
#include "ui/app.h"

using namespace hl;

namespace {

constexpr const char *kVersion = "0.1.0";
constexpr int kWidth = 1280, kHeight = 720;
// The app's only writing goes to this folder, next to its own .nro.
constexpr const char *kDirectory = "sdmc:/switch/Hearthlight";
constexpr const char *kConfigPath = "sdmc:/switch/Hearthlight/config.ini";

App g_app;
Config g_config;
bool g_config_loaded = false, g_config_saved = true;
int g_touch_space = 0; // 0: raw, 1: the layer's own pixels, 2: 1920 x 1080

void on_save(const Config &config, void *) {
    g_config = config;
    mkdir(kDirectory, 0777);
    g_config_saved = config_save(config, kConfigPath);
}

// A Result as "module-description", the form error screens use.
void describe_result(char *buf, size_t size, Result rc) {
    std::snprintf(buf, size, "%u-%04u", static_cast<unsigned>(R_MODULE(rc)), static_cast<unsigned>(R_DESCRIPTION(rc)));
}

// Opens each service and closes it again at once: a read-only check of what
// this process is allowed to reach.
void list_services(Diagnostics &diag, const char *const *names, int count) {
    for (int i = 0; i < count; ++i) {
        Service service = {};
        Result rc = smGetServiceWrapper(&service, smEncodeName(names[i]));
        if (R_SUCCEEDED(rc)) {
            serviceClose(&service);
            diag.add("%s: opens", names[i]);
        } else {
            char text[16];
            describe_result(text, sizeof(text), rc);
            diag.add("%s: refused %s", names[i], text);
        }
    }
}

// What the display path looks like from an ordinary app: the video and NVIDIA
// driver services. Homebrew's own display layer does not need any of these.
void probe_display(Diagnostics &diag, void *) {
    static const char *const names[] = { "vi:u", "vi:s", "vi:m", "nvdrv", "nvdrv:a", "nvdrv:s", "nvdrv:t" };
    list_services(diag, names, static_cast<int>(sizeof(names) / sizeof(names[0])));
}

// The services a system-wide screen filter would have to go through.
void probe_services(Diagnostics &diag, void *) {
    static const char *const names[] = { "omm", "lbl", "pdm", "apm", "psm", "set:sys", "bpc", "spsm" };
    list_services(diag, names, static_cast<int>(sizeof(names) / sizeof(names[0])));
}

bool time_of_day(uint32_t &seconds_of_day) {
    u64 now = 0;
    TimeCalendarTime calendar = {};
    TimeCalendarAdditionalInfo info = {};
    if (R_FAILED(timeGetCurrentTime(TimeType_UserSystemClock, &now)))
        return false;
    if (R_FAILED(timeToCalendarTimeWithMyRule(now, &calendar, &info)))
        return false;
    seconds_of_day = 3600u * calendar.hour + 60u * calendar.minute + calendar.second;
    return true;
}

Diagnostics collect_diagnostics(bool docked, uint32_t seconds_of_day) {
    Diagnostics diag;
    const u32 version = hosversionGet();
    diag.add("Hearthlight %s alpha", kVersion);
    diag.add("System %u.%u.%u", version >> 16, (version >> 8) & 0xFF, version & 0xFF);

#if HL_HAVE_KAIHEN
    Service ro, hen;
    HenStatus status = {};
    Result rc = kaihenGetRoSession(&ro);
    if (R_FAILED(rc)) {
        diag.add("kaiHEN: no HEN session (not launched by its menu)");
    } else {
        rc = kaihenOpenHomebrewSession(&ro, &hen);
        if (R_SUCCEEDED(rc)) {
            rc = henGetStatus(&hen, &status);
            serviceClose(&hen);
        }
        if (R_SUCCEEDED(rc))
            diag.add("kaiHEN: HEN process 0x%llx, protocol %u", static_cast<unsigned long long>(status.process_id), status.protocol_version);
        else {
            char text[16];
            describe_result(text, sizeof(text), rc);
            diag.add("kaiHEN: HEN answered %s", text);
        }
    }
#else
    diag.add("kaiHEN: status not built in");
#endif

    diag.add("Mode: %s", docked ? "docked" : "handheld");
    diag.add("Display layer: 1280 x 720");
    switch (g_touch_space) {
        case 1:  diag.add("Touch: reported in 1280 x 720"); break;
        case 2:  diag.add("Touch: reported in 1920 x 1080, scaled"); break;
        default: diag.add("Touch: raw coordinates, range not set"); break;
    }
    diag.add("Config: %s", g_config_loaded ? "loaded from the SD card" : "defaults (no file yet)");
    char clock[16];
    format_clock(clock, sizeof(clock), seconds_of_day);
    diag.add("Console clock: %s", clock);
    return diag;
}

uint32_t map_buttons(u64 pad) {
    // The left stick and the D-pad both move the focus.
    const u64 dpad = (pad & HidNpadButton_AnyLeft ? kBtnLeft : 0u) | (pad & HidNpadButton_AnyUp ? kBtnUp : 0u) |
                     (pad & HidNpadButton_AnyRight ? kBtnRight : 0u) | (pad & HidNpadButton_AnyDown ? kBtnDown : 0u);
    return dpad |
           (pad & HidNpadButton_A ? kBtnA : 0u) | (pad & HidNpadButton_B ? kBtnB : 0u) |
           (pad & HidNpadButton_X ? kBtnX : 0u) | (pad & HidNpadButton_Y ? kBtnY : 0u) |
           (pad & HidNpadButton_L ? kBtnL : 0u) | (pad & HidNpadButton_R ? kBtnR : 0u) |
           (pad & HidNpadButton_Plus ? kBtnPlus : 0u) | (pad & HidNpadButton_Minus ? kBtnMinus : 0u);
}

// Opens the display with two buffers, then with one if memory is tight.
Result open_display(Framebuffer &fb) {
    Result rc = framebufferCreate(&fb, nwindowGetDefault(), kWidth, kHeight, PIXEL_FORMAT_RGBA_8888, 2);
    if (R_FAILED(rc)) {
        framebufferClose(&fb);
        rc = framebufferCreate(&fb, nwindowGetDefault(), kWidth, kHeight, PIXEL_FORMAT_RGBA_8888, 1);
    }
    // Switch 2 images are block-linear: we draw into a linear shadow buffer.
    return R_SUCCEEDED(rc) ? framebufferMakeLinear(&fb) : rc;
}

[[noreturn]] void fail(Result rc) {
    // Nothing can be shown without the display. Hold a moment, then return to
    // the homebrew menu; the code is left for a debugger.
    (void)rc;
    svcSleepThread(3'000'000'000ull);
    std::exit(1);
}

} // namespace

int main(int argc, char **argv) {
    (void)argc, (void)argv;

    mkdir(kDirectory, 0777);
    Config config = default_config();
    g_config_loaded = config_load(config, kConfigPath, default_config());
    g_config = config;

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad = {};
    padInitializeDefault(&pad);

    // Touch coordinates in the layer's own pixels, so no scaling is needed.
    if (R_SUCCEEDED(hidSetTouchScreenOutputRanges(kWidth, kHeight)))
        g_touch_space = 1;
    hidInitializeTouchScreen();

    Framebuffer fb = {};
    if (R_FAILED(open_display(fb))) {
        framebufferClose(&fb);
        fail(MAKERESULT(Module_Libnx, LibnxError_BadGfxInit));
    }

    uint32_t seconds_of_day = 12u * 3600u;
    time_of_day(seconds_of_day);
    App::Hooks hooks;
    hooks.save = on_save, hooks.probe_display = probe_display, hooks.probe_services = probe_services, hooks.version = kVersion;
    g_app.init(hooks, collect_diagnostics(appletGetOperationMode() == AppletOperationMode_Console, seconds_of_day));
    g_app.set_config(config);

    Canvas canvas;
    uint64_t held_last = 0, now_ms = 0, frame_tick = armGetSystemTick();
    bool touch_active = false;
    uint32_t touch_id = 0;
    float touch_scale = 1.0f;
    bool diagnostics_current = true, was_hidden = false;
    int clock_polls = 0;

    while (appletMainLoop()) {
        padUpdate(&pad);
        const uint64_t held = padGetButtons(&pad);

        Input input = {};
        input.now_ms = static_cast<uint32_t>(now_ms);
        input.held = map_buttons(held);
        input.pressed = map_buttons(held & ~held_last);
        input.released = map_buttons(held_last & ~held);
        held_last = held;

        // The first finger that touches stays the one followed.
        HidTouchScreenState touch = {};
        if (hidGetTouchScreenStates(&touch, 1) > 0 && touch.count > 0) {
            const HidTouchState *best = &touch.touches[0];
            for (s32 i = 0; i < touch.count && i < 16; ++i)
                if (touch_active && touch.touches[i].finger_id == touch_id)
                    best = &touch.touches[i];
            if (g_touch_space == 0 && (best->x >= static_cast<u32>(kWidth) || best->y >= static_cast<u32>(kHeight))) {
                // No range was set: coordinates larger than the layer mean a 1920 x 1080 touch space.
                g_touch_space = 2, touch_scale = 2.0f / 3.0f;
                diagnostics_current = false;
            }
            input.touch_active = true;
            input.touch_pressed = !touch_active;
            input.touch_x = static_cast<float>(best->x) * touch_scale;
            input.touch_y = static_cast<float>(best->y) * touch_scale;
            touch_active = true, touch_id = best->finger_id;
        } else {
            input.touch_released = touch_active;
            touch_active = false;
        }

        Env env = {};
        env.docked = appletGetOperationMode() == AppletOperationMode_Console;
        // The clock moves a minute at a time: asking twice a second is plenty.
        if (clock_polls++ % 32 == 0)
            time_of_day(seconds_of_day);
        env.seconds_of_day = seconds_of_day;

        g_app.update(input, env);
        if (g_app.wants_exit())
            break;

        // With the HOME menu open or the console asleep the display takes no
        // frames; waiting for it would only run into its timeout.
        const AppletFocusState focus = appletGetFocusState();
        const bool visible = focus != AppletFocusState_OutOfFocus && focus != AppletFocusState_Background;

        if (g_app.dirty() && visible) {
            u32 stride = 0;
            uint32_t *pixels = static_cast<uint32_t *>(framebufferBegin(&fb, &stride)); // Waits for the display
            const int row = static_cast<int>(stride / 4);
            if (pixels && row >= kWidth) {
                // Each frame starts from its own pixels: everything is redrawn anyway.
                canvas.reset(pixels, kWidth, kHeight, row);
                g_app.render(canvas);
                if (g_app.tint_enabled()) {
                    if (row == kWidth) {
                        apply_tint(pixels, static_cast<size_t>(kWidth) * kHeight, g_app.tint());
                    } else {
                        for (int y = 0; y < kHeight; ++y) // Rows are padded
                            apply_tint(pixels + static_cast<size_t>(y) * row, kWidth, g_app.tint());
                    }
                }
                framebufferEnd(&fb);
            }
            g_app.presented();
        } else if (!visible) {
            // Keep the app's idea of its frame honest, and redraw when back.
            g_app.presented();
            was_hidden = true;
        }
        if (was_hidden && visible) {
            was_hidden = false;
            g_app.invalidate();
        } else if (!g_app.dirty() && !diagnostics_current) {
            g_app.update_diagnostics(collect_diagnostics(env.docked, env.seconds_of_day));
            diagnostics_current = true;
        }

        // About 60 polls a second; a redraw is paced by the display itself.
        const uint64_t elapsed_ns = armTicksToNs(armGetSystemTick() - frame_tick);
        if (elapsed_ns < 16'000'000ull)
            svcSleepThread(static_cast<s64>(16'000'000ull - elapsed_ns));
        frame_tick = armGetSystemTick();
        now_ms += 16;
    }

    framebufferClose(&fb);
    return 0;
}
