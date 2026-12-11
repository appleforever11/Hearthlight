// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// A stand-in for the part of libounce that the Switch 2 entry point calls, so
// that main() can run in the desktop tests. Every rule here is libounce's, read
// off its source; the comment beside it names where it comes from.

#pragma once

#define HL_STAND_IN 1

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include <cstdio>

// types.h
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef u32 Result;
typedef u32 Handle;

// result.h
#define R_MODULE(res)      ((res) & 0x1FF)
#define R_DESCRIPTION(res) (((res) >> 9) & 0x1FFF)
#define R_SUCCEEDED(res)   ((res) == 0)
#define R_FAILED(res)      ((res) != 0)
#define MAKERESULT(module, description) ((((module) & 0x1FF)) | ((description) & 0x1FFF) << 9)

enum : u32 {
    Module_Kernel = 1,
    Module_Libnx = 345,
    Module_Hid = 202,
    KernelError_TimedOut = 117,
};
enum : u32 {
    LibnxError_OutOfMemory = 2,
    LibnxError_AlreadyInitialized = 7,
    LibnxError_NotInitialized = 8,
    LibnxError_NotFound = 9,
    LibnxError_BadInput = 11,
    LibnxError_BadGfxInit = 18,
    LibnxError_BadGfxQueueBuffer = 20,
    LibnxError_BadGfxDequeueBuffer = 21,
    LibnxError_IncompatSysVer = 37,
};

// sf/service.h, sm.h
typedef struct {
    Handle session;
    u32 own_handle;
    u32 object_id;
    u16 pointer_buffer_size;
} Service;

typedef struct {
    char name[8];
} SmServiceName;

Service *hidGetServiceSession(void);
namespace hlmock {
Result dispatch_in(Service *service, u32 command, const void *data, size_t size);
}

// Only the fields of SfDispatchParams the app passes are looked at: the command.
#define serviceDispatchIn(service, command, data, ...) \
    hlmock::dispatch_in((service), (command), &(data), sizeof(data))

// services/hid.h
enum : u64 {
    HidNpadButton_A = 1ull << 0,
    HidNpadButton_B = 1ull << 1,
    HidNpadButton_X = 1ull << 2,
    HidNpadButton_Y = 1ull << 3,
    HidNpadButton_L = 1ull << 6,
    HidNpadButton_R = 1ull << 7,
    HidNpadButton_Plus = 1ull << 10,
    HidNpadButton_Minus = 1ull << 11,
    HidNpadButton_Left = 1ull << 12,
    HidNpadButton_Up = 1ull << 13,
    HidNpadButton_Right = 1ull << 14,
    HidNpadButton_Down = 1ull << 15,
    HidNpadButton_StickLLeft = 1ull << 16,
    HidNpadButton_StickLUp = 1ull << 17,
    HidNpadButton_StickLRight = 1ull << 18,
    HidNpadButton_StickLDown = 1ull << 19,
};
constexpr u64 HidNpadButton_AnyLeft = HidNpadButton_Left | HidNpadButton_StickLLeft;
constexpr u64 HidNpadButton_AnyUp = HidNpadButton_Up | HidNpadButton_StickLUp;
constexpr u64 HidNpadButton_AnyRight = HidNpadButton_Right | HidNpadButton_StickLRight;
constexpr u64 HidNpadButton_AnyDown = HidNpadButton_Down | HidNpadButton_StickLDown;
constexpr u32 HidNpadStyleSet_NpadStandard = 1u << 0;

typedef struct {
    u64 delta_time;
    u32 attributes;
    u32 finger_id;
    u32 x;
    u32 y;
    u32 diameter_x;
    u32 diameter_y;
    u32 rotation_angle;
    u32 reserved[4];
} HidTouchState;

typedef struct {
    u64 sampling_number;
    s32 count;
    u32 reserved;
    HidTouchState touches[16];
} HidTouchScreenState;

typedef struct {
    u32 max_players;
    u64 style_set;
} PadState;

// services/applet.h
typedef enum {
    AppletOperationMode_Handheld = 0,
    AppletOperationMode_Console = 1,
} AppletOperationMode;

typedef enum {
    AppletFocusState_Unknown = 0,
    AppletFocusState_InFocus = 1,
    AppletFocusState_OutOfFocus = 2,
    AppletFocusState_Background = 3,
} AppletFocusState;

// services/time.h
typedef enum {
    TimeType_UserSystemClock = 0,
    TimeType_NetworkSystemClock = 1,
    TimeType_LocalSystemClock = 2,
} TimeType;

typedef struct {
    u16 year;
    u8 month;
    u8 day;
    u8 hour;
    u8 minute;
    u8 second;
    u8 pad;
} TimeCalendarTime;

typedef struct {
    s8 utc_offset;
    u8 weekday;
    u16 day_of_year;
    u8 month_name[8];
    u8 pad[4];
} TimeCalendarAdditionalInfo;

// display/*.h
enum : u32 { PIXEL_FORMAT_RGBA_8888 = 1 };

typedef struct {
    int width, height, format;
    int cur_slot;
} NWindow;

typedef struct {
    NWindow *win;
    void *map;
    void *buf;
    void *buf_linear;
    u32 stride;
    u32 width_aligned;
    u32 height_aligned;
    u32 num_fbs;
    u32 fb_size;
    bool has_init;
    bool pending[3]; // Presented, and not released by the display yet
} Framebuffer;

namespace hlmock {

// runtime/diag.c: diagAbortWithResult ends the process. The entry point
// replaces the library's (it logs first), and ends the process with this.
// Here that is an exception, so a test can see it.
struct Abort {
    Result result;
};

// The console a scenario describes, and what the app did with it. A scenario
// sets the first half before calling main() and reads the second half after.
struct Console {
    // The console.
    std::function<void(int iteration)> on_iteration; // Runs first in every appletMainLoop()
    u64 buttons = 0;                                  // Buttons held, as HidNpadButton bits
    bool finger_down = false;                         // A finger on the panel, at panel pixels
    float finger_x = 0.0f, finger_y = 0.0f;           // ... of a 1920 x 1080 screen
    int focus = AppletFocusState_InFocus;
    bool docked = false;
    bool exit_requested = false;                      // The system asks the app to close
    bool display_takes_frames = true;                 // False: the compositor takes nothing (display off)
    bool clock_readable = true;
    int hour = 22, minute = 41, second = 0;           // The console clock
    int touch_native_w = 1920, touch_native_h = 1080; // Touch coordinates when no range is set
    bool ranges_supported = true;                     // hidSetTouchScreenOutputRanges works (17.0.0+)
    bool touch_activation_refused = false;
    bool second_image_refused = false;                // framebufferCreate fails when it asks for two images
    bool display_refused = false;                     // framebufferCreate fails outright: no layer to draw on
    bool hen_present = true;
    std::set<std::string> reachable = { "apm", "bpc", "omm", "psm", "set:sys", "spsm" };
    int max_iterations = 20000;                       // Then appletMainLoop() gives up
    u32 system_version = 23u << 16 | 1u;
    u64 applet_resource_user_id = 0x2f1ull;

    // Time: a tick is a nanosecond, and only sleeping and waiting move it.
    u64 now_ns = 0;
    u64 next_release_ns = 0;
    int sleeps = 0;

    // What the app did.
    struct Frame {
        u32 hash;
        double warmth;     // Mean of red minus blue over the sampled pixels
        double brightness; // Mean of the brightest channel
        double lit;        // Share of samples that are not near black
    };

    int iterations = 0;      // Polls of the main loop that ran
    bool ran_away = false;   // Stopped by max_iterations
    Result aborted = 0;      // The Result given to diagAbortWithResult, if any
    int ranges_asked = 0;
    int range_w = 0, range_h = 0;
    bool ranges_after_activation = false;
    int touch_activation_asks = 0;
    bool touch_activated = false;
    int touch_reads = 0;
    u32 touches_reported = 0;           // Polls in which a finger was reported
    u32 last_touch_x = 0, last_touch_y = 0; // Where, in the coordinates the app was given
    std::vector<int> create_calls;       // framebufferCreate's num_fbs, in order
    bool linear_made = false;
    bool in_begin = false;
    int begins = 0, ends = 0, closes = 0;
    bool begin_twice = false, end_without_begin = false;
    std::vector<std::string> service_requests; // smGetServiceWrapper, in order
    std::vector<Frame> frames;                  // One per presented frame
    std::vector<u32> last_frame;                // The last one as drawn, 0xAABBGGRR
    bool remote_log = false;                    // The app arrived over the network from nxlink, which takes its output
    bool trace = false;                         // Whether to keep `describe()` of each poll, for tests/emulate_entry.py
    std::vector<std::string> polls;
};

// The console's settings as they stand, as one line of words: what a poll was run with.
inline std::string describe(const Console &c) {
    char line[640];
    std::snprintf(line, sizeof(line),
                  "buttons=%llx finger=%d x=%.9g y=%.9g focus=%d docked=%d exit=%d takes=%d clock=%d time=%d:%d:%d "
                  "native=%dx%d ranges=%d refuse_activation=%d refuse_second=%d refuse_display=%d hen=%d max=%d "
                  "version=%x aruid=%llx nxlink=%d reachable=",
                  (unsigned long long)c.buttons, c.finger_down ? 1 : 0, (double)c.finger_x, (double)c.finger_y, c.focus,
                  c.docked ? 1 : 0, c.exit_requested ? 1 : 0, c.display_takes_frames ? 1 : 0, c.clock_readable ? 1 : 0,
                  c.hour, c.minute, c.second, c.touch_native_w, c.touch_native_h, c.ranges_supported ? 1 : 0,
                  c.touch_activation_refused ? 1 : 0, c.second_image_refused ? 1 : 0, c.display_refused ? 1 : 0,
                  c.hen_present ? 1 : 0, c.max_iterations, c.system_version, (unsigned long long)c.applet_resource_user_id,
                  c.remote_log ? 1 : 0);
    std::string text = line;
    bool first = true;
    for (const std::string &name : c.reachable)
        text += (first ? "" : ",") + name, first = false;
    std::snprintf(line, sizeof(line), " now_ns=%llu", (unsigned long long)c.now_ns);
    return text + line;
}

// The one console the app runs on.
inline Console &console() {
    static Console console;
    return console;
}

[[noreturn]] inline void abort_with(Result result, u64 waited_ns = 0) {
    Console &c = console();
    c.now_ns += waited_ns;
    c.aborted = result;
    throw Abort{result};
}

// Keeps a sample of a presented frame: a hash, and how warm and how bright the
// picture is.
inline void capture(Console &c, const void *pixels, u32 width, u32 height) {
    const u32 *p = static_cast<const u32 *>(pixels);
    u32 hash = 2166136261u;
    long warmth = 0, bright = 0, lit = 0;
    int samples = 0;
    for (u32 i = 0; i < width * height; i += 97) {
        const u32 pixel = p[i];
        const int r = pixel & 0xFF, g = (pixel >> 8) & 0xFF, b = (pixel >> 16) & 0xFF, peak = std::max({ r, g, b });
        hash = (hash ^ pixel) * 16777619u;
        warmth += r - b, bright += peak, lit += peak >= 24;
        ++samples;
    }
    c.frames.push_back(Console::Frame{ hash, double(warmth) / samples, double(bright) / samples, double(lit) / samples });
    c.last_frame.assign(p, p + width * height);
}

} // namespace hlmock

using hlmock::Console;
using hlmock::console;

// sf/service.h: the app sends one command by hand, the touch screen's activation.
inline Result hlmock::dispatch_in(Service *service, u32 command, const void *data, size_t size) {
    Console &c = console();
    if (service != hidGetServiceSession() || command != 11 || size != sizeof(u64))
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    (void)data;
    ++c.touch_activation_asks;
    // services/hid.c, _hidActivateTouchScreen.
    if (c.touch_activation_refused)
        return MAKERESULT(Module_Hid, 6);
    c.touch_activated = true;
    return 0;
}

// runtime/diag.c: the entry point defines this one (src/platform/switch_main.cpp).
[[noreturn]] void diagAbortWithResult(Result rc);

namespace hlmock {
[[noreturn]] inline void end_process(Result result) {
    abort_with(result);
}
} // namespace hlmock

// arm/thread_context.h, as far as the crash handler reads it: what the
// processor's registers were at a fault.
typedef union {
    u64 x;
    u32 w;
} CpuRegister;

typedef struct {
    u32 error_desc;
    u32 pad[3];
    CpuRegister cpu_gprs[29];
    CpuRegister fp, lr, sp, pc;
    u64 padding;
    struct {
        u64 low, high;
    } fpu_gprs[32];
    u32 pstate, afsr0, afsr1, esr;
    CpuRegister far;
} ThreadExceptionDump;

// arm.h, svc: time only passes while the app waits.
inline u64 armGetSystemTick(void) { return hlmock::console().now_ns; }
inline u64 armTicksToNs(u64 ticks) { return ticks; }
inline void svcSleepThread(s64 ns) {
    hlmock::Console &c = hlmock::console();
    if (ns > 0)
        c.now_ns += static_cast<u64>(ns), ++c.sleeps;
}

// runtime/hosversion.c
inline u32 hosversionGet(void) { return hlmock::console().system_version; }

// services/sm.c
inline SmServiceName smEncodeName(const char *name) {
    SmServiceName encoded = {};
    std::strncpy(encoded.name, name, sizeof(encoded.name));
    return encoded;
}

inline Result smGetServiceWrapper(Service *out, SmServiceName name) {
    hlmock::Console &c = hlmock::console();
    const std::string service(name.name, strnlen(name.name, sizeof(name.name)));
    c.service_requests.push_back(service);
    *out = {};
    if (!c.reachable.count(service))
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    out->session = 0x100u + static_cast<u32>(c.service_requests.size());
    return 0;
}

inline void serviceClose(Service *service) { service->session = 0; }

// runtime/pad.c
inline void padConfigureInput(u32, u32) {}
inline void padInitializeDefault(PadState *pad) { *pad = PadState{}; }
inline void padUpdate(PadState *) {}
inline u64 padGetButtons(PadState *) { return hlmock::console().buttons; }

// services/hid.c
inline Service *hidGetServiceSession(void) {
    static Service hid = { 0x20, 0, 0, 0 };
    return &hid;
}

// services/applet.c
inline u64 appletGetAppletResourceUserId(void) { return hlmock::console().applet_resource_user_id; }

// Exists from 17.0.0, and has to come before the touch screen is activated.
inline Result hidSetTouchScreenOutputRanges(s32 width, s32 height) {
    hlmock::Console &c = hlmock::console();
    ++c.ranges_asked;
    if (c.touch_activated)
        c.ranges_after_activation = true;
    if (!c.ranges_supported)
        return MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
    c.range_w = width, c.range_h = height;
    return 0;
}

// Reads the newest entry of the touch screen's shared memory. There is none
// until the screen has been activated.
inline size_t hidGetTouchScreenStates(HidTouchScreenState *states, size_t count) {
    hlmock::Console &c = hlmock::console();
    ++c.touch_reads;
    if (count == 0)
        return 0;
    states[0] = HidTouchScreenState{};
    states[0].sampling_number = static_cast<u64>(c.touch_reads);
    if (!c.touch_activated)
        return 0;
    if (c.finger_down) {
        // Coordinates come in the range that was set, else in the screen's own.
        const float w = static_cast<float>(c.range_w ? c.range_w : c.touch_native_w);
        const float h = static_cast<float>(c.range_h ? c.range_h : c.touch_native_h);
        HidTouchState &touch = states[0].touches[0];
        touch.finger_id = 1;
        touch.x = static_cast<u32>(c.finger_x * w / 1920.0f);
        touch.y = static_cast<u32>(c.finger_y * h / 1080.0f);
        states[0].count = 1;
        ++c.touches_reported, c.last_touch_x = touch.x, c.last_touch_y = touch.y;
    }
    return 1;
}

// services/applet.c: the message queue is polled without waiting, and an exit
// request ends the loop.
inline bool appletMainLoop(void) {
    hlmock::Console &c = hlmock::console();
    if (c.exit_requested)
        return false;
    if (c.iterations >= c.max_iterations) {
        c.ran_away = true;
        return false;
    }
    if (c.on_iteration)
        c.on_iteration(c.iterations);
    if (c.trace)
        c.polls.push_back(describe(c));
    ++c.iterations;
    return true;
}

inline AppletFocusState appletGetFocusState(void) { return static_cast<AppletFocusState>(hlmock::console().focus); }
inline AppletOperationMode appletGetOperationMode(void) {
    return hlmock::console().docked ? AppletOperationMode_Console : AppletOperationMode_Handheld;
}

// services/time.c
inline Result timeGetCurrentTime(TimeType, u64 *out) {
    if (!hlmock::console().clock_readable)
        return MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
    *out = 0;
    return 0;
}

inline Result timeToCalendarTimeWithMyRule(u64, TimeCalendarTime *calendar, TimeCalendarAdditionalInfo *info) {
    const hlmock::Console &c = hlmock::console();
    if (!c.clock_readable)
        return MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
    *calendar = TimeCalendarTime{ 2026, 12, 11, static_cast<u8>(c.hour), static_cast<u8>(c.minute), static_cast<u8>(c.second), 0 };
    *info = TimeCalendarAdditionalInfo{};
    return 0;
}

// display/native_window.c
inline NWindow *nwindowGetDefault(void) {
    static NWindow window;
    return &window;
}

// display/framebuffer.c. Images are registered with the display as they are
// created, which is where a second one can be refused.
inline Result framebufferCreate(Framebuffer *fb, NWindow *win, u32 width, u32 height, u32 format, u32 num_fbs) {
    hlmock::Console &c = hlmock::console();
    c.create_calls.push_back(static_cast<int>(num_fbs));
    if (!fb || !win || !width || !height || format != PIXEL_FORMAT_RGBA_8888 || num_fbs < 1 || num_fbs > 3)
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    std::memset(fb, 0, sizeof(*fb));
    if (c.display_refused || (c.second_image_refused && num_fbs > 1))
        return MAKERESULT(Module_Libnx, LibnxError_BadGfxInit);
    fb->has_init = true, fb->win = win, fb->num_fbs = num_fbs;
    fb->stride = (width * 4 + 63) & ~63u; // Bytes per row; rows end on a 64-byte GOB
    fb->width_aligned = width, fb->height_aligned = (height + 127) & ~127u;
    win->width = static_cast<int>(width), win->height = static_cast<int>(height);
    win->cur_slot = static_cast<int>(num_fbs) - 1;
    return 0;
}

// The CPU draws into a shadow buffer: RGBA8 with red in the low byte.
inline Result framebufferMakeLinear(Framebuffer *fb) {
    if (!fb->has_init)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (fb->buf_linear)
        return MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
    const size_t rows = (static_cast<size_t>(fb->win->height) + 7) & ~size_t(7);
    fb->buf_linear = std::calloc(static_cast<size_t>(fb->stride) * rows, 1);
    if (!fb->buf_linear)
        return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    hlmock::console().linear_made = true;
    return 0;
}

constexpr u64 kWaitLimitNs = 2'000'000'000ull; // switch2/display/cpu_window.c WAIT_LIMIT_NS
constexpr u64 kFrameNs = 16'666'667ull;        // One refresh at 60 Hz

// Waits for the display to release the image that is about to be drawn over.
// With no release pending that is immediate, otherwise it takes up to one
// refresh; two seconds without any end the process.
inline void *framebufferBegin(Framebuffer *fb, u32 *out_stride) {
    if (!fb->has_init || !fb->buf_linear)
        return nullptr;
    hlmock::Console &c = hlmock::console();
    if (c.in_begin)
        c.begin_twice = true;
    c.in_begin = true;
    const int slot = (fb->win->cur_slot + 1) % static_cast<int>(fb->num_fbs);
    if (fb->pending[slot]) {
        if (!c.display_takes_frames) {
            c.now_ns += kWaitLimitNs;
            diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_BadGfxDequeueBuffer));
        }
        c.now_ns = std::max(c.now_ns, c.next_release_ns);
        c.next_release_ns = c.now_ns + kFrameNs;
        fb->pending[slot] = false;
    }
    fb->win->cur_slot = slot;
    ++c.begins;
    if (out_stride)
        *out_stride = fb->stride;
    return fb->buf_linear;
}

// Turns the shadow buffer into the image and presents it. A display that takes
// no frame lets the wait for somewhere to put it run out.
inline void framebufferEnd(Framebuffer *fb) {
    if (!fb->has_init || !fb->buf_linear)
        return;
    hlmock::Console &c = hlmock::console();
    if (!c.in_begin) {
        c.end_without_begin = true;
        return;
    }
    c.in_begin = false, ++c.ends;
    if (!c.display_takes_frames) {
        c.now_ns += kWaitLimitNs;
        diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_BadGfxQueueBuffer));
    }
    fb->pending[fb->win->cur_slot] = true;
    hlmock::capture(c, fb->buf_linear, fb->width_aligned, static_cast<u32>(fb->win->height));
}

// Closing one that was never created is nothing.
inline void framebufferClose(Framebuffer *fb) {
    if (!fb || !fb->has_init)
        return;
    std::free(fb->buf_linear);
    std::memset(fb, 0, sizeof(*fb));
    ++hlmock::console().closes;
}
