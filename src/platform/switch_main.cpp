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

#ifndef HL_STAND_IN
    #define HL_STAND_IN 0 // 1 when this is built against sim/mock in place of libounce
#endif

#include <sys/stat.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if __has_include(<kaihen.h>)
    #include <kaihen.h>
    #define HL_HAVE_KAIHEN 1
#endif

#include "core/color.h"
#include "ui/app.h"

#if !HL_STAND_IN
#include <netinet/in.h> // struct in_addr, which the library's nxlink header only names
extern "C" {
extern const u8 _start[]; // The image's first byte, where the loader put it
}
#endif

using namespace hl;

namespace {

constexpr const char *kVersion = "0.1.0";
constexpr int kWidth = 1280, kHeight = 720;
// The handheld panel, 1920 x 1080, scaled down to the layer. Touch may arrive
// in panel pixels if the console refuses the output range asked for below.
constexpr float kPanelToLayer = 2.0f / 3.0f;
// The app's only writing goes to this folder, next to its own .nro.
constexpr const char *kDirectory = "sdmc:/switch/Hearthlight";
constexpr const char *kConfigPath = "sdmc:/switch/Hearthlight/config.ini";
// How far the last run got, for when the screen shows nothing.
constexpr const char *kLogPath = "sdmc:/switch/Hearthlight/last-run.txt";

App g_app;
Config g_config;
bool g_config_loaded = false, g_config_saved = true;
int g_touch_space = 0; // 0: unknown, 1: the layer's own pixels
bool g_touch_on = false;
FILE *g_log = nullptr; // Null when the card will not take the log
bool g_remote = false; // The log goes to the computer that sent the app over the network, too

// Started afresh with every run and flushed line by line, so a run that dies
// still leaves what came before that.
void log_open() {
    mkdir(kDirectory, 0777); // Also for a fault that comes before main()
    g_log = std::fopen(kLogPath, "w");
    if (g_log)
        std::fprintf(g_log, "Hearthlight: how far its last run got.\n"), std::fflush(g_log);
}

void log_line(const char *format, ...) __attribute__((format(printf, 1, 2)));
void log_line(const char *format, ...) {
    if (g_remote) {
        va_list args;
        va_start(args, format);
        std::vprintf(format, args);
        va_end(args);
        std::putchar('\n');
        std::fflush(stdout);
    }
    if (!g_log)
        return;
    va_list args;
    va_start(args, format);
    std::vfprintf(g_log, format, args);
    va_end(args);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}

void log_lines(const Diagnostics &diag, int from = 0) {
    for (int i = from; i < diag.count; ++i)
        log_line("%s", diag.lines[i].text);
}

// Where the image was loaded. Addresses in the log are counted from here, so
// that they can be looked up in the build's Hearthlight.elf, where they start
// at zero.
constexpr uintptr_t image_base() {
#if HL_STAND_IN
    return 0;
#else
    return reinterpret_cast<uintptr_t>(_start);
#endif
}

// runtime/diag.c: how the library's own routine ends the process. Here the
// stand-in's is an exception, so that a test can see it.
[[noreturn]] void end_process(Result result) {
#if HL_STAND_IN
    hlmock::end_process(result);
#else
    svcBreak(BreakReason_Panic, reinterpret_cast<uintptr_t>(&result), sizeof(result));
#endif
    __builtin_unreachable();
}

void on_save(const Config &config, void *) {
    g_config = config;
    mkdir(kDirectory, 0777);
    g_config_saved = config_save(config, kConfigPath);
    if (!g_config_saved)
        log_line("Settings: the card would not take config.ini");
}

// A Result as "module-description", the form error screens use.
void describe_result(char *buf, size_t size, Result rc) {
    std::snprintf(buf, size, "%u-%04u", static_cast<unsigned>(R_MODULE(rc)), static_cast<unsigned>(R_DESCRIPTION(rc)));
}

// The touch screen reports nothing until it is activated. This is the command
// hidInitializeTouchScreen sends (libounce's ActivateTouchScreen), with the
// result kept instead of the abort that helper causes when it is refused:
// without touch, the gamepad still runs everything.
Result activate_touch() {
    const u64 aruid = appletGetAppletResourceUserId();
    return serviceDispatchIn(hidGetServiceSession(), 11, aruid, .in_send_pid = true);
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

// A probe's answers are kept in the log too, so a report can be read off the
// card. Returns where this probe's lines begin.
int probe_log_start(const Diagnostics &diag, const char *title) {
    log_line("%s", title);
    return diag.count;
}

// What the display path looks like from an ordinary app: the video and NVIDIA
// driver services. Homebrew's own display layer does not need any of these.
void probe_display(Diagnostics &diag, void *) {
    static const char *const names[] = { "vi:u", "vi:s", "vi:m", "nvdrv", "nvdrv:a", "nvdrv:s", "nvdrv:t" };
    const int from = probe_log_start(diag, "Display services:");
    list_services(diag, names, static_cast<int>(sizeof(names) / sizeof(names[0])));
    log_lines(diag, from);
}

// The services a system-wide screen filter would have to go through.
void probe_services(Diagnostics &diag, void *) {
    static const char *const names[] = { "omm", "lbl", "pdm", "apm", "psm", "set:sys", "bpc", "spsm" };
    const int from = probe_log_start(diag, "System services:");
    list_services(diag, names, static_cast<int>(sizeof(names) / sizeof(names[0])));
    log_lines(diag, from);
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
    if (!g_touch_on)
        diag.add("Touch: not available (the console refused it)");
    else if (g_touch_space == 1)
        diag.add("Touch: reported in 1280 x 720");
    else
        diag.add("Touch: no range set, judged per tap");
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
    if (R_SUCCEEDED(rc)) {
        log_line("Display: opened, with two images");
    } else {
        char first[16];
        describe_result(first, sizeof(first), rc);
        framebufferClose(&fb);
        rc = framebufferCreate(&fb, nwindowGetDefault(), kWidth, kHeight, PIXEL_FORMAT_RGBA_8888, 1);
        if (R_SUCCEEDED(rc)) {
            log_line("Display: two images refused (%s), opened with one", first);
        } else {
            describe_result(first, sizeof(first), rc);
            log_line("Display: refused with two images and with one (%s)", first);
        }
    }
    // Switch 2 images are block-linear: we draw into a linear shadow buffer.
    rc = R_SUCCEEDED(rc) ? framebufferMakeLinear(&fb) : rc;
    if (R_FAILED(rc)) {
        char text[16];
        describe_result(text, sizeof(text), rc);
        log_line("Display: no buffer to draw in (%s)", text);
    }
    return rc;
}

[[noreturn]] void fail(Result rc) {
    // Nothing can be shown without the display. Hold a moment, then return to
    // the homebrew menu; the log says why.
    char text[16];
    describe_result(text, sizeof(text), rc);
    log_line("Closed: no display to draw on (%s)", text);
    if (g_log)
        std::fclose(g_log);
    svcSleepThread(3'000'000'000ull);
    std::exit(1);
}

// Sent over the network by nxlink, the app is told where to send its output.
// That is how a first run can be watched from the computer that sent it, with
// nobody reading a screen: what goes to the card goes there too.
void open_network_log() {
    Result rc = 0;
    int connected = -1;
#if HL_STAND_IN
    if (!hlmock::console().remote_log)
        return;
    connected = 3;
#else
    if (__nxlink_host.s_addr == 0)
        return;
    rc = socketInitializeDefault();
    if (R_SUCCEEDED(rc))
        connected = nxlinkStdio();
#endif
    if (R_FAILED(rc)) {
        log_line("Network log: the console would not open its sockets (%u-%04u)", static_cast<unsigned>(R_MODULE(rc)),
                 static_cast<unsigned>(R_DESCRIPTION(rc)));
        return;
    }
    if (connected < 0) {
        log_line("Network log: the computer that sent the app did not take the connection");
        return;
    }
    g_remote = true;
    std::printf("Hearthlight: how far its last run got.\n"); // The log's first line, as the card has it
    std::fflush(stdout);
    log_line("Network log: sent to the computer that sent the app");
}

} // namespace

// ---- What the card keeps when the process dies before the end

// runtime/diag.c: the libraries call this when the display has not taken a
// frame for two seconds, and for whatever else they cannot recover from. Their
// own hands the Result to the kernel, and the process ends there with nothing
// on the card. The library's is weak, so this one takes its place: it writes
// the Result, and the address it was called from, to the log first.
void diagAbortWithResult(Result result) {
    static bool ending = false; // One that comes while this is being logged is not logged again
    if (!ending) {
        ending = true;
        const uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_extract_return_addr(__builtin_return_address(0)));
        log_line("Aborted with %u-%04u, called from 0x%llx", static_cast<unsigned>(R_MODULE(result)),
                 static_cast<unsigned>(R_DESCRIPTION(result)), static_cast<unsigned long long>(caller - image_base()));
        if (g_log)
            std::fclose(g_log), g_log = nullptr;
    }
    end_process(result);
    __builtin_unreachable();
}

// runtime/exception.s: when the processor faults, the library's entry saves
// the registers and calls this, if the program has one. Without one it ends
// the process with nothing written. This one writes what happened, and where,
// to the log, then returns: the library ends the process as it would have.
extern "C" void __libnx_exception_handler(const ThreadExceptionDump *dump) {
    static bool handling = false; // A fault while this runs comes straight back here
    if (handling)
        return;
    handling = true;
    if (!g_log)
        log_open(); // A fault before main() opened the log
    log_line("Crash: exception 0x%x at 0x%llx, called from 0x%llx, bad address 0x%llx", static_cast<unsigned>(dump->error_desc),
             static_cast<unsigned long long>(dump->pc.x - image_base()),
             static_cast<unsigned long long>(dump->lr.x - image_base()), static_cast<unsigned long long>(dump->far.x));
    // The registers as they were, eight to a line.
    for (int first = 0; first < 29; first += 8) {
        char line[256];
        int used = 0;
        for (int i = first; i < first + 8 && i < 29; ++i)
            used += std::snprintf(line + used, sizeof(line) - static_cast<size_t>(used), "x%d 0x%llx ", i,
                                  static_cast<unsigned long long>(dump->cpu_gprs[i].x));
        log_line("%s", line);
    }
    log_line("sp 0x%llx fp 0x%llx esr 0x%x", static_cast<unsigned long long>(dump->sp.x),
             static_cast<unsigned long long>(dump->fp.x), static_cast<unsigned>(dump->esr));
    if (g_log)
        std::fclose(g_log), g_log = nullptr;
}

#if !HL_STAND_IN
// The library gives its exception handler one kilobyte of stack, enough for one
// that only ends the process. This one writes to the card.
extern "C" {
alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
}
#endif

int main(int argc, char **argv) {
    (void)argc, (void)argv;

    log_open();
    open_network_log();
    Config config = default_config();
    g_config_loaded = config_load(config, kConfigPath, default_config());
    g_config = config;

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad = {};
    padInitializeDefault(&pad);

    // Touch in the layer's own pixels, so no scaling is needed. It has to be
    // asked for before the touch screen is activated.
    char text[16];
    const Result range_rc = hidSetTouchScreenOutputRanges(kWidth, kHeight);
    if (R_SUCCEEDED(range_rc)) {
        g_touch_space = 1;
    } else {
        describe_result(text, sizeof(text), range_rc);
        log_line("Touch: no coordinate range (%s), taps are judged per tap", text);
    }
    const Result touch_rc = activate_touch();
    g_touch_on = R_SUCCEEDED(touch_rc);
    if (!g_touch_on) {
        describe_result(text, sizeof(text), touch_rc);
        log_line("Touch: the console refused to activate it (%s)", text);
    }

    Framebuffer fb = {};
    if (R_FAILED(open_display(fb))) {
        framebufferClose(&fb);
        fail(MAKERESULT(Module_Libnx, LibnxError_BadGfxInit));
    }

    uint32_t seconds_of_day = 12u * 3600u;
    time_of_day(seconds_of_day);
    App::Hooks hooks;
    hooks.save = on_save, hooks.probe_display = probe_display, hooks.probe_services = probe_services, hooks.version = kVersion;
    const Diagnostics diagnostics = collect_diagnostics(appletGetOperationMode() == AppletOperationMode_Console, seconds_of_day);
    log_lines(diagnostics);
    g_app.init(hooks, diagnostics);
    g_app.set_config(config);

    Canvas canvas;
    const uint64_t start_tick = armGetSystemTick();
    uint64_t held_last = 0, frame_tick = start_tick;
    bool touch_active = false;
    uint32_t touch_id = 0;
    float touch_scale = 1.0f;
    float touch_x = 0.0f, touch_y = 0.0f; // The finger's last position
    bool was_hidden = false, first_frame = true;
    int clock_polls = 0;

    while (appletMainLoop()) {
        padUpdate(&pad);
        const uint64_t held = padGetButtons(&pad);

        Input input = {};
        // The app's time is the console's, so idle dimming keeps real time.
        const uint32_t now_ms = static_cast<uint32_t>(armTicksToNs(armGetSystemTick() - start_tick) / 1'000'000ull);
        input.now_ms = now_ms;
        input.held = map_buttons(held);
        input.pressed = map_buttons(held & ~held_last);
        input.released = map_buttons(held_last & ~held);
        held_last = held;

        // The first finger that touches stays the one followed.
        HidTouchScreenState touch = {};
        if (g_touch_on && hidGetTouchScreenStates(&touch, 1) > 0 && touch.count > 0) {
            const HidTouchState *best = &touch.touches[0];
            for (s32 i = 0; i < touch.count && i < 16; ++i)
                if (touch_active && touch.touches[i].finger_id == touch_id)
                    best = &touch.touches[i];
            input.touch_active = true;
            input.touch_pressed = !touch_active;
            if (g_touch_space == 0 && input.touch_pressed) {
                // No range was set, so the coordinate space is unknown. Take the
                // press the way it lands on a control: as given, else as panel pixels.
                const float x = static_cast<float>(best->x), y = static_cast<float>(best->y);
                const bool panel = !g_app.touch_hits(x, y) && g_app.touch_hits(x * kPanelToLayer, y * kPanelToLayer);
                touch_scale = panel ? kPanelToLayer : 1.0f;
            }
            input.touch_x = touch_x = static_cast<float>(best->x) * touch_scale;
            input.touch_y = touch_y = static_cast<float>(best->y) * touch_scale;
            touch_active = true, touch_id = best->finger_id;
        } else {
            // A lift reports no position: the release lands where the finger last was.
            input.touch_released = touch_active;
            input.touch_x = touch_x, input.touch_y = touch_y;
            touch_active = false;
        }

        Env env = {};
        env.docked = appletGetOperationMode() == AppletOperationMode_Console;

        // With the HOME menu open or the console asleep the display takes no
        // frames; waiting for it would only run into its timeout.
        const AppletFocusState focus = appletGetFocusState();
        const bool visible = focus != AppletFocusState_OutOfFocus && focus != AppletFocusState_Background;
        if (was_hidden && visible) {
            // Back from elsewhere: the idle timer starts afresh, and the clock
            // may have moved.
            was_hidden = false;
            clock_polls = 0;
            g_app.resume(now_ms);
        }

        // The clock moves a minute at a time: asking twice a second is plenty.
        if (clock_polls++ % 32 == 0)
            time_of_day(seconds_of_day);
        env.seconds_of_day = seconds_of_day;

        g_app.update(input, env);
        if (g_app.wants_exit())
            break;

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
                if (first_frame) {
                    first_frame = false;
                    log_line("First frame on screen after %u ms", now_ms);
                }
            }
            g_app.presented();
        } else if (!visible) {
            // Keep the app's idea of its frame honest, and redraw when back.
            g_app.presented();
            was_hidden = true;
        }

        // About 60 polls a second; a redraw is paced by the display itself.
        const uint64_t elapsed_ns = armTicksToNs(armGetSystemTick() - frame_tick);
        if (elapsed_ns < 16'000'000ull)
            svcSleepThread(static_cast<s64>(16'000'000ull - elapsed_ns));
        frame_tick = armGetSystemTick();
    }

    // The system can close the app before a change's delayed save comes due.
    if (g_app.save_pending())
        g_app.save_now();
    const uint32_t seconds = static_cast<uint32_t>(armTicksToNs(armGetSystemTick() - start_tick) / 1'000'000'000ull);
    log_line(g_app.wants_exit() ? "Closed with + after %u s" : "Closed by the system after %u s", seconds);
    if (g_log)
        std::fclose(g_log);
    framebufferClose(&fb);
    return 0;
}
