// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// The Switch 2 entry point, run on a desktop against sim/mock's model of
// libounce. main() is written to run once, so every scenario runs in a child
// process of its own, in a fresh folder that stands in for the SD card.
//
//   hearthlight-platform-test [scenario ...]      No names: all of them.

#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "switch.h" // The mock, through -I sim/mock

int hearthlight_main(int argc, char **argv); // switch_main.cpp's main()

namespace {

using hlmock::Abort;

// The entry point's, in place of the library's (src/platform/switch_main.cpp).
extern "C" void __libnx_exception_handler(const ThreadExceptionDump *);
using hlmock::Console;

int g_checks = 0, g_failures = 0;

// Failure lines follow the scenario's name on the same output line: the first
// one moves to a new line, the rest go under it.
void note(const char *format, ...) {
    static bool first = true;
    if (first) {
        std::printf("\n");
        first = false;
    }
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
}

#define CHECK(condition) check_impl(#condition, __LINE__, (condition), "")
#define CHECK_MSG(condition, ...) check_impl(#condition, __LINE__, (condition), __VA_ARGS__)

void check_impl(const char *what, int line, bool passed, const char *format, ...) {
    ++g_checks;
    if (passed)
        return;
    ++g_failures;
    note("    FAIL line %d  %s", line, what);
    if (*format) {
        std::printf(": ");
        va_list args;
        va_start(args, format);
        std::vprintf(format, args);
        va_end(args);
    }
    std::printf("\n");
}

constexpr float kPanel = 1.5f; // Panel pixels per layer pixel: 1920 x 1080 over 1280 x 720

struct Point {
    float x, y;
};

// Where things are on screen, in the layer's pixels.
constexpr Point kEvening{338, 444}; // The preset cards, at x = 44 + index * 201
constexpr Point kCandle{740, 444};
constexpr Point kCustom2{1141, 444};
constexpr Point kTabAbout{814, 50};
constexpr Point kProbeDisplay{813, 626};
constexpr Point kProbeServices{1083, 626};

// A folder standing in for the SD card. The app writes to "sdmc:/..." paths,
// which resolve relative to the folder it starts in.
class SdCard {
public:
    SdCard() {
        char pattern[] = "/tmp/hearthlight-platform-XXXXXX";
        if (const char *made = mkdtemp(pattern))
            root_ = made;
        make_folder(root_ + "/sdmc:");
        make_folder(root_ + "/sdmc:/switch");
        ok_ = !root_.empty() && chdir(root_.c_str()) == 0;
    }

    bool ok() const { return ok_; }
    const std::string &root() const { return root_; }

    // Everything under the card, in reading order; folders end with a slash.
    std::vector<std::string> list() const { return list(root_, ""); }

    // A file the app left behind on an earlier run. Its folder is made if the
    // app has not got there yet.
    void write(const std::string &relative, const std::string &text) const {
        mkdir((root_ + "/" + relative.substr(0, relative.rfind('/'))).c_str(), 0755);
        if (FILE *fp = std::fopen((root_ + "/" + relative).c_str(), "wb")) {
            std::fwrite(text.data(), 1, text.size(), fp);
            std::fclose(fp);
        }
    }

    void erase() const { erase(root_); }

    // Removes a folder standing in for an SD card, and everything in it.
    static void erase(const std::string &root) {
        std::vector<std::string> entries = list(root, "");
        for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) {
            if (entry->back() == '/')
                rmdir((root + "/" + entry->substr(0, entry->size() - 1)).c_str());
            else
                std::remove((root + "/" + *entry).c_str());
        }
        rmdir(root.c_str());
    }

private:
    static void make_folder(const std::string &path) { mkdir(path.c_str(), 0755); }

    static std::vector<std::string> list(const std::string &dir, const std::string &prefix) {
        std::vector<std::string> entries;
        DIR *handle = opendir(dir.c_str());
        if (!handle)
            return entries;
        while (const dirent *entry = readdir(handle)) {
            const std::string name = entry->d_name;
            if (name == "." || name == "..")
                continue;
            const bool folder = entry->d_type == DT_DIR;
            entries.push_back(prefix + name + (folder ? "/" : ""));
            if (folder) {
                const std::vector<std::string> below = list(dir + "/" + name, prefix + name + "/");
                entries.insert(entries.end(), below.begin(), below.end());
            }
        }
        closedir(handle);
        return entries;
    }

    std::string root_;
    bool ok_ = false;
};

std::string read_text(const std::string &path) {
    std::string text;
    if (FILE *fp = std::fopen(path.c_str(), "rb")) {
        char chunk[1024];
        size_t got;
        while ((got = std::fread(chunk, 1, sizeof(chunk), fp)) > 0)
            text.append(chunk, got);
        std::fclose(fp);
    }
    return text;
}

// The app's settings file as it stands on the card.
std::string config_text(const SdCard &card) {
    return read_text(card.root() + "/sdmc:/switch/Hearthlight/config.ini");
}

bool config_says(const SdCard &card, const char *line) {
    return config_text(card).find(line) != std::string::npos;
}

// The note of how far the last run got, as it stands on the card.
bool log_says(const SdCard &card, const char *line) {
    return read_text(card.root() + "/sdmc:/switch/Hearthlight/last-run.txt").find(line) != std::string::npos;
}

void write_file(const SdCard &card, const std::string &relative, const std::string &text) {
    card.write(relative, text);
}

// What the console does, one step per poll of the app's main loop.
class Sequence {
public:
    explicit Sequence(Console &console) : console_(console) {
        console_.on_iteration = [this](int poll) {
            if (poll < static_cast<int>(steps_.size()))
                steps_[static_cast<size_t>(poll)]();
        };
    }

    void then(std::function<void()> step) { steps_.push_back(std::move(step)); }
    void wait(int polls) { steps_.insert(steps_.end(), static_cast<size_t>(polls), [] {}); }

    // A finger comes down and lifts three polls later.
    void tap(Point where) {
        then([this, where] {
            console_.finger_down = true;
            console_.finger_x = where.x * kPanel, console_.finger_y = where.y * kPanel;
        });
        wait(2);
        then([this] { console_.finger_down = false; });
    }

    // A button goes down and comes up `polls` later.
    void press(u64 button, int polls = 1) {
        then([this, button] { console_.buttons |= button; });
        wait(polls);
        then([this, button] { console_.buttons &= ~button; });
    }

private:
    Console &console_;
    std::vector<std::function<void()>> steps_;
};

// The services a probe asks the service manager for, in order.
bool asked_for(const Console &c, const std::vector<std::string> &tail) {
    return std::search(c.service_requests.begin(), c.service_requests.end(), tail.begin(), tail.end()) != c.service_requests.end();
}

const std::vector<std::string> kDisplayProbe{"vi:u", "vi:s", "vi:m", "nvdrv", "nvdrv:a", "nvdrv:s", "nvdrv:t"};
const std::vector<std::string> kServicesProbe{"omm", "lbl", "pdm", "apm", "psm", "set:sys", "bpc", "spsm"};

// A record of a run, for tests/emulate_entry.py to replay through the .nro's own
// entry point: the card and the console as the app finds them, what the console
// was set to on each poll, then what the app did. Written when HL_TRACE names a
// folder (make -f Makefile.host traces).
const SdCard *g_card = nullptr;
const char *g_scenario = "";
std::map<std::string, std::string> g_before; // The card's files when the app started
const ThreadExceptionDump *g_crash = nullptr; // The fault the crash handler was given, if one was
std::string g_start;                         // The console's settings and clock when the app started
bool g_traced = false;

std::string card_file(const std::string &path) {
    return read_text(g_card->root() + "/" + path);
}

std::string trace_text(int rc, const Console &c) {
    std::string text = std::string("trace ") + g_scenario + "\n";
    for (const auto &file : g_before)
        text += "pre " + file.first + " " + std::to_string(file.second.size()) + "\n" + file.second;
    text += "start " + g_start + "\n"; // A run that never reaches its loop has no poll to tell this
    if (g_crash) {
        char line[1024];
        std::snprintf(line, sizeof(line), "crash desc=%x pc=%llx lr=%llx sp=%llx fp=%llx esr=%x far=%llx", g_crash->error_desc,
                      (unsigned long long)g_crash->pc.x, (unsigned long long)g_crash->lr.x, (unsigned long long)g_crash->sp.x,
                      (unsigned long long)g_crash->fp.x, g_crash->esr, (unsigned long long)g_crash->far.x);
        text += line;
        for (int i = 0; i < 29; ++i) {
            std::snprintf(line, sizeof(line), " r%d=%llx", i, (unsigned long long)g_crash->cpu_gprs[i].x);
            text += line;
        }
        text += "\n";
    }
    for (const std::string &poll : c.polls)
        text += "poll " + poll + "\n";
    char line[1024];
    std::snprintf(line, sizeof(line), "end rc=%d aborted=%u ran_away=%d iterations=%d now_ns=%llu sleeps=%d\n", rc,
                  (unsigned)c.aborted, c.ran_away ? 1 : 0, c.iterations, (unsigned long long)c.now_ns, c.sleeps);
    text += line;
    std::string creates;
    for (int call : c.create_calls)
        creates += (creates.empty() ? "" : ",") + std::to_string(call);
    std::snprintf(line, sizeof(line),
                  "display create=%s ranges_asked=%d range=%dx%d ranges_after_activation=%d activation_asks=%d "
                  "activated=%d touch_reads=%d touches_reported=%u last_touch=%ux%u linear=%d begin_twice=%d "
                  "end_without_begin=%d in_begin=%d begins=%d ends=%d closes=%d\n",
                  creates.c_str(), c.ranges_asked, c.range_w, c.range_h, c.ranges_after_activation ? 1 : 0,
                  c.touch_activation_asks, c.touch_activated ? 1 : 0, c.touch_reads, (unsigned)c.touches_reported,
                  (unsigned)c.last_touch_x, (unsigned)c.last_touch_y, c.linear_made ? 1 : 0, c.begin_twice ? 1 : 0,
                  c.end_without_begin ? 1 : 0, c.in_begin ? 1 : 0, c.begins, c.ends, c.closes);
    text += line;
    text += "requests";
    for (const std::string &name : c.service_requests)
        text += " " + name;
    text += "\nframes";
    char hash[16];
    for (const Console::Frame &frame : c.frames) {
        std::snprintf(hash, sizeof(hash), " %08x", frame.hash);
        text += hash;
    }
    text += "\n";
    if (g_card) {
        text += "card";
        for (const std::string &entry : g_card->list())
            text += " " + entry;
        text += "\n";
        for (const std::string &entry : g_card->list()) {
            if (entry.back() == '/')
                continue;
            const std::string content = card_file(entry);
            text += "file " + entry + " " + std::to_string(content.size()) + "\n" + content;
        }
    }
    return text;
}

void write_trace(int rc) {
    const char *folder = std::getenv("HL_TRACE");
    if (!folder || g_traced || !g_card)
        return;
    g_traced = true;
    const std::string path = std::string(folder) + "/" + g_scenario + ".trace";
    if (FILE *fp = std::fopen(path.c_str(), "wb")) {
        const std::string text = trace_text(rc, console());
        std::fwrite(text.data(), 1, text.size(), fp);
        std::fclose(fp);
    }
}

int run_main() {
    std::atexit([] { write_trace(-2); });   // An app that ends the process itself never gets further
    if (g_card) {
        // The card and the console as the app finds them: a scenario sets both up before this.
        g_before.clear();
        for (const std::string &entry : g_card->list())
            if (entry.back() != '/')
                g_before[entry] = card_file(entry);
        g_start = describe(console());
        console().trace = std::getenv("HL_TRACE") != nullptr;
    }
    int rc = -3;
    try {
        rc = hearthlight_main(0, nullptr);
    } catch (const Abort &abort) {
        std::printf("    the app aborted with %u-%04u\n", static_cast<unsigned>(R_MODULE(abort.result)),
                    static_cast<unsigned>(R_DESCRIPTION(abort.result)));
        rc = -1;
    }
    write_trace(rc);
    return rc;
}

// What has to hold after any run that ended the way the app meant it to.
void check_clean_exit(const Console &c, int rc, const std::vector<int> &create_calls = {2}) {
    CHECK(rc == 0);
    CHECK(c.aborted == 0);
    CHECK(!c.ran_away);
    CHECK(c.create_calls == create_calls);
    CHECK(c.linear_made);
    CHECK(!c.begin_twice && !c.end_without_begin && !c.in_begin);
    CHECK(c.begins == c.ends && c.ends == static_cast<int>(c.frames.size()));
    CHECK(c.closes == 1);
    CHECK(c.sleeps > 0);
}

// An ordinary first run on a handheld console: nothing is touched, then +.
int first_run(const SdCard &card) {
    Console &c = console();
    Sequence seq(c);
    seq.wait(60);
    seq.then([&] {
        // Nothing happened, so after the first frames nothing more is drawn.
        CHECK(c.frames.size() >= 1 && c.frames.size() <= 3);
        CHECK(c.frames.back().lit > 0.05);   // A picture, not a blank layer
        CHECK(c.frames.back().warmth > 0.0); // 22:41: the night look is on
    });
    seq.press(HidNpadButton_Plus); // Save and exit
    const int rc = run_main();
    check_clean_exit(c, rc);

    // Touch was asked for in the layer's own pixels, before the screen was activated.
    CHECK(c.range_w == 1280 && c.range_h == 720);
    CHECK(!c.ranges_after_activation);
    CHECK(c.touch_activated);
    CHECK(c.touch_reads == c.iterations); // Once per poll
    // Plus saved. There was no file; now there is exactly one, in the app's own folder.
    CHECK(config_says(card, "mode           = auto"));
    const std::vector<std::string> written{"sdmc:/", "sdmc:/switch/", "sdmc:/switch/Hearthlight/",
                                           "sdmc:/switch/Hearthlight/config.ini", "sdmc:/switch/Hearthlight/last-run.txt"};
    CHECK(card.list() == written);
    // The log says how the run went, for a first run that shows nothing.
    CHECK(log_says(card, "Hearthlight: how far its last run got."));
    CHECK(log_says(card, "System 23.0.1"));
    CHECK(log_says(card, "Display: opened, with two images"));
    CHECK(log_says(card, "Touch: reported in 1280 x 720"));
    CHECK(log_says(card, "First frame on screen after "));
    CHECK(log_says(card, "Closed with + after "));
    // Polled at about 60 a second, a minute of polls took close to a minute... of milliseconds:
    // 61 polls is about a second.
    CHECK(c.now_ns > 900'000'000ull && c.now_ns < 6'000'000'000ull);
    return g_failures;
}

// Touch, with the range set: presets pin and release, and the probes run.
int taps(const SdCard &card) {
    Console &c = console();
    Sequence seq(c);
    size_t shown = 0;
    seq.wait(10);
    seq.then([&] { shown = c.frames.size(); });
    seq.tap(kCandle);
    seq.wait(50); // A change is saved 600 ms after it is made
    seq.then([&] {
        CHECK(config_says(card, "mode           = manual"));
        CHECK(config_says(card, "manual_look    = candle"));
        CHECK(c.frames.size() > shown); // The new look is on screen
        CHECK(c.frames.back().hash != c.frames[shown - 1].hash);
    });
    seq.tap(kCandle); // The same card again: back to the clock
    seq.wait(50);
    seq.then([&] { CHECK(config_says(card, "mode           = auto")); });
    seq.tap(kTabAbout);
    seq.wait(10);
    seq.tap(kProbeDisplay);
    seq.wait(10);
    seq.then([&] {
        CHECK(asked_for(c, kDisplayProbe));
        CHECK(!asked_for(c, kServicesProbe));
        CHECK(log_says(card, "Display services:"));
        CHECK(log_says(card, "\nvi:u: refused "));
        CHECK(!log_says(card, "System services:"));
    });
    seq.tap(kProbeServices);
    seq.wait(10);
    seq.then([&] {
        CHECK(asked_for(c, kServicesProbe));
        CHECK(log_says(card, "System services:"));
        CHECK(log_says(card, "\nvi:u: refused ")); // The earlier probe is still in the log
    });
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    return g_failures;
}

// The gamepad alone: shortcuts, and the focus ring moving.
int gamepad(const SdCard &card) {
    Console &c = console();
    Sequence seq(c);
    size_t shown = 0;
    seq.wait(10);
    seq.then([&] { shown = c.frames.size(); });
    seq.press(HidNpadButton_R); // Pins the next look
    seq.wait(50);
    seq.then([&] {
        CHECK(config_says(card, "mode           = manual"));
        CHECK(config_says(card, "manual_look    = candle"));
        CHECK(c.frames.size() > shown);
    });
    seq.press(HidNpadButton_Minus); // Pauses the filter
    seq.wait(5);
    seq.then([&] { CHECK(c.frames.size() > shown + 1); });
    seq.press(HidNpadButton_Minus);
    seq.wait(5);
    seq.then([&] { shown = c.frames.size(); });
    for (u64 direction : { HidNpadButton_Right, HidNpadButton_Down, HidNpadButton_Left, HidNpadButton_Up }) {
        seq.press(direction);
        seq.wait(5);
    }
    seq.then([&] { CHECK(c.frames.size() >= shown + 4); }); // Every move of the focus is drawn
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    return g_failures;
}

// No range was set, and touch comes in the panel's own 1920 x 1080 pixels.
int refused_panel(const SdCard &card) {
    Console &c = console();
    c.ranges_supported = false;
    Sequence seq(c);
    seq.wait(10); // Until the first frame is up
    auto pin = [&](Point where, const char *look) {
        seq.tap(where);
        seq.wait(50);
        seq.then([&card, look] { CHECK_MSG(config_says(card, look), "after tapping %s", look); });
    };
    pin(kEvening, "manual_look    = evening");
    pin(kCandle, "manual_look    = candle");
    pin(kCustom2, "manual_look    = custom2");
    seq.tap(kTabAbout);
    seq.wait(10);
    seq.tap(kProbeDisplay);
    seq.wait(10);
    seq.then([&] { CHECK(asked_for(c, kDisplayProbe)); });
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    CHECK(log_says(card, "Touch: no coordinate range (345-0037), taps are judged per tap"));
    CHECK(log_says(card, "Touch: no range set, judged per tap"));
    return g_failures;
}

// No range was set either, but touch already comes in the layer's pixels.
int refused_layer(const SdCard &card) {
    Console &c = console();
    c.ranges_supported = false;
    c.touch_native_w = 1280, c.touch_native_h = 720;
    Sequence seq(c);
    seq.wait(10); // Until the first frame is up
    auto pin = [&](Point where, const char *look) {
        seq.tap(where);
        seq.wait(50);
        seq.then([&card, look] { CHECK_MSG(config_says(card, look), "after tapping %s", look); });
    };
    pin(kEvening, "manual_look    = evening");
    pin(kCandle, "manual_look    = candle");
    pin(kCustom2, "manual_look    = custom2");
    seq.tap(kTabAbout);
    seq.wait(10);
    seq.tap(kProbeServices);
    seq.wait(10);
    seq.then([&] { CHECK(asked_for(c, kServicesProbe)); });
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    return g_failures;
}

// The console refuses to activate the touch screen: the gamepad still runs it all.
int touch_refused(const SdCard &card) {
    Console &c = console();
    c.touch_activation_refused = true;
    Sequence seq(c);
    size_t shown = 0;
    seq.wait(10);
    seq.then([&] { shown = c.frames.size(); });
    seq.tap(kCandle);
    seq.wait(50);
    seq.then([&] { CHECK(c.frames.size() == shown); }); // The finger is never heard of
    seq.press(HidNpadButton_R);
    seq.wait(50);
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    CHECK(!c.touch_activated);
    CHECK(config_says(card, "manual_look    = candle"));
    CHECK(log_says(card, "Touch: the console refused to activate it (202-0006)"));
    CHECK(log_says(card, "Touch: not available (the console refused it)"));
    return g_failures;
}

// The HOME menu opens (or a library applet, or sleep), the display takes
// nothing, and the app comes back minutes later: no frame may be offered
// meanwhile, and the idle timer must not count the time away.
int away(const SdCard &card, int focus_state) {
    Console &c = console();
    // Dim after a minute idle, so an idle timer that kept counting would show.
    write_file(card, "sdmc:/switch/Hearthlight/config.ini", "[schedule.handheld]\ndimming_timeout = 60\n");
    Sequence seq(c);
    size_t shown = 0;
    double brightness = 0.0;
    seq.wait(20);
    seq.then([&] {
        shown = c.frames.size();
        brightness = c.frames.back().brightness;
        c.focus = focus_state;
        c.display_takes_frames = false;
        c.now_ns += 300ull * 1000'000'000ull; // Five minutes pass
    });
    seq.wait(200);
    seq.then([&] { CHECK(c.frames.size() == shown); }); // Nothing was offered to the display
    seq.then([&] {
        c.focus = AppletFocusState_InFocus;
        c.display_takes_frames = true;
    });
    seq.wait(200);
    seq.then([&] {
        CHECK(c.frames.size() == shown + 1); // Drawn once on return, with no input at all
        CHECK(std::abs(c.frames.back().brightness - brightness) < 1e-9); // ...and not dimmed
    });
    seq.then([&] { c.now_ns += 61ull * 1000'000'000ull; }); // Then left alone for good
    seq.wait(10);
    seq.then([&] {
        CHECK_MSG(c.frames.size() == shown + 2, "%zu frames, %zu shown", c.frames.size(), shown);
        CHECK_MSG(c.frames.back().brightness < brightness * 0.9, "brightness %g after %g", c.frames.back().brightness, brightness);
    });
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    return g_failures;
}

int home_menu(const SdCard &card) { return away(card, AppletFocusState_Background); }
int library_applet(const SdCard &card) { return away(card, AppletFocusState_OutOfFocus); }

// The system closes the app while a change is still waiting for its delayed save.
int exit_requested(const SdCard &card) {
    Console &c = console();
    Sequence seq(c);
    seq.wait(10);
    seq.press(HidNpadButton_R);
    seq.wait(3);
    seq.then([&] { c.exit_requested = true; });
    const int rc = run_main();
    check_clean_exit(c, rc);
    CHECK(c.iterations == 17); // Closed on the poll after the request
    CHECK(log_says(card, "Closed by the system after "));
    CHECK(config_says(card, "manual_look    = candle")); // Saved on the way out
    return g_failures;
}

// Only one image fits: the app falls back to a single buffer.
int single_image(const SdCard &card) {
    Console &c = console();
    c.second_image_refused = true;
    Sequence seq(c);
    seq.wait(10);
    seq.tap(kCandle);
    seq.wait(50);
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc, {2, 1});
    CHECK(log_says(card, "Display: two images refused (345-0018), opened with one"));
    CHECK(c.frames.size() >= 3);
    CHECK(config_says(card, "manual_look    = candle"));
    return g_failures;
}

// Without the clock the app runs on its 12:00 stand-in.
int no_clock(const SdCard &card) {
    Console &c = console();
    c.clock_readable = false;
    Sequence seq(c);
    seq.wait(10);
    seq.tap(kEvening);
    seq.wait(50);
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    CHECK(config_says(card, "manual_look    = evening"));
    CHECK(log_says(card, "Console clock: 12:00 PM")); // The stand-in time
    return g_failures;
}

// Launched without a HEN behind it: the status line is the only thing missing.
int no_hen(const SdCard &card) {
    Console &c = console();
    c.hen_present = false;
    Sequence seq(c);
    seq.wait(10);
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    CHECK(c.frames.size() >= 1);
    CHECK(log_says(card, "kaiHEN: no HEN session"));
    return g_failures;
}

// No layer to draw on at all: the app says so in the log, holds a moment and
// closes. main() never returns, so the parent process reads the log.
int no_display(const SdCard &card) {
    Console &c = console();
    c.display_refused = true;
    if (FILE *fp = std::fopen("/tmp/hearthlight-platform-sandbox", "w")) { // Tells the parent where to look
        std::fputs(card.root().c_str(), fp);
        std::fclose(fp);
    }
    Sequence seq(c);
    seq.wait(100); // Never reached
    return run_main();
}

// The display stops taking frames while the app is in front of it (a stall
// somewhere behind the display). Both images are then out with the display, so
// the library's wait for somewhere to draw runs out and it ends the process:
// what it died of, and where it was called from, has to be on the card by then.
int display_stalls(const SdCard &card) {
    Console &c = console();
    Sequence seq(c);
    seq.wait(20);
    seq.then([&] { c.display_takes_frames = false; });
    seq.press(HidNpadButton_R); // Another look: somewhere to draw is asked for
    const int rc = run_main();
    CHECK(rc == -1);
    CHECK(c.aborted == MAKERESULT(Module_Libnx, LibnxError_BadGfxDequeueBuffer));
    CHECK(c.begins == 2 && c.ends == 2 && c.frames.size() == 2); // The third never began
    CHECK(c.closes == 0);
    CHECK(c.now_ns >= 2'000'000'000ull);
    CHECK(log_says(card, "First frame on screen after 0 ms"));
    CHECK(log_says(card, "Aborted with 345-0021, called from 0x"));
    return g_failures;
}

// A fault anywhere in the process. The handler the entry point puts in place
// of the library's writes the registers to the card. None of that is main()'s
// doing, so it is called by hand, with the dump a fault leaves.
int crash_report(const SdCard &card) {
    static ThreadExceptionDump dump = {};
    dump.error_desc = 0x135; // A data abort
    for (int i = 0; i < 29; ++i)
        dump.cpu_gprs[i].x = 0x1000ull * static_cast<u64>(i + 1);
    dump.fp.x = 0x7000123400ull, dump.lr.x = 0x123400ull, dump.sp.x = 0x7000123450ull, dump.pc.x = 0x123456ull;
    dump.esr = 0x96000006u, dump.far.x = 0xdeadbeefull;
    g_crash = &dump;
    g_start = describe(console());
    __libnx_exception_handler(&dump);
    __libnx_exception_handler(&dump); // As a fault inside the first would bring: nothing more is written
    CHECK(log_says(card, "Crash: exception 0x135 at 0x123456, called from 0x123400, bad address 0xdeadbeef"));
    CHECK(log_says(card, "x0 0x1000 x1 0x2000 x2 0x3000 x3 0x4000 x4 0x5000 x5 0x6000 x6 0x7000 x7 0x8000 "));
    CHECK(log_says(card, "x24 0x19000 x25 0x1a000 x26 0x1b000 x27 0x1c000 x28 0x1d000 "));
    CHECK(log_says(card, "sp 0x7000123450 fp 0x7000123400 esr 0x96000006"));
    const std::string log = read_text(card.root() + "/sdmc:/switch/Hearthlight/last-run.txt");
    CHECK(std::count(log.begin(), log.end(), '\n') == 7); // The log's first line, and the report once
    return g_failures;
}

// The app arrives over the network from nxlink. The menu hands it the address
// of the computer that sent it, and everything that goes to the card goes there
// too: that is how a first run can be watched with nobody reading a screen.
// Here the computer is a file, standing in for the connection.
int network_log(const SdCard &card) {
    Console &c = console();
    c.remote_log = true;
    const int saved = dup(1);
    const int capture = open("/tmp/hearthlight-platform-stdout", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(saved >= 0 && capture >= 0);
    dup2(capture, 1), close(capture);
    Sequence seq(c);
    seq.wait(20);
    seq.press(HidNpadButton_R);
    seq.wait(5);
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    std::fflush(stdout);
    dup2(saved, 1), close(saved);
    CHECK(rc == 0);
    const std::string printed = read_text("/tmp/hearthlight-platform-stdout");
    const std::string logged = read_text(card.root() + "/sdmc:/switch/Hearthlight/last-run.txt");
    std::remove("/tmp/hearthlight-platform-stdout");
    CHECK_MSG(printed == logged, "the computer that sent the app got %zu bytes and the card %zu", printed.size(), logged.size());
    CHECK(logged.find("Hearthlight: how far its last run got.\nNetwork log: sent to the computer that sent the app\nDisplay: opened") !=
          std::string::npos);
    return g_failures;
}

// Docked: the docked schedule decides, and nothing else changes.
int docked(const SdCard &card) {
    Console &c = console();
    c.docked = true;
    Sequence seq(c);
    seq.wait(10);
    seq.tap(kCandle);
    seq.wait(50);
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    CHECK(config_says(card, "manual_look    = candle"));
    return g_failures;
}

// The clock moves a minute: the frame follows with no input at all.
int clock_tick(const SdCard &card) {
    Console &c = console();
    Sequence seq(c);
    size_t shown = 0;
    seq.wait(10);
    seq.then([&] { shown = c.frames.size(); });
    seq.wait(100);
    seq.then([&] { CHECK(c.frames.size() == shown); }); // Still 22:41
    seq.then([&] { c.minute = 42; });
    seq.wait(40); // Asked for every 32nd poll
    seq.then([&] {
        CHECK(c.frames.size() == shown + 1);
        CHECK(c.frames.back().hash != c.frames[shown - 1].hash);
    });
    seq.press(HidNpadButton_Plus);
    const int rc = run_main();
    check_clean_exit(c, rc);
    return g_failures;
}

struct Scenario {
    const char *name;
    int (*run)(const SdCard &card);
    int closes_with = 0; // The exit code the process is expected to end with
};

const Scenario kScenarios[] = {
    { "first-run", first_run },
    { "taps", taps },
    { "gamepad", gamepad },
    { "ranges-refused-panel", refused_panel },
    { "ranges-refused-layer", refused_layer },
    { "touch-refused", touch_refused },
    { "home-menu", home_menu },
    { "library-applet", library_applet },
    { "exit-requested", exit_requested },
    { "single-image", single_image },
    { "no-clock", no_clock },
    { "no-hen", no_hen },
    { "no-display", no_display, 1 },
    { "docked", docked },
    { "clock-tick", clock_tick },
    { "display-stalls", display_stalls },
    { "crash-report", crash_report },
    { "network-log", network_log },
};

} // namespace

int main(int argc, char **argv) {
    int scenarios = 0, failed = 0;
    for (const Scenario &scenario : kScenarios) {
        const bool wanted = argc == 1 ||
                            std::any_of(argv + 1, argv + argc, [&](const char *name) { return scenario.name == std::string(name); });
        if (!wanted)
            continue;
        ++scenarios;
        std::printf("%-21s", scenario.name);
        std::fflush(stdout);
        const pid_t child = fork();
        if (child == 0) {
            SdCard card;
            int failures = 1;
            if (card.ok()) {
                g_card = &card, g_scenario = scenario.name;
                failures = std::min(scenario.run(card), 255);
                if (std::getenv("HL_TRACE"))
                    write_trace(failures == 0 ? 0 : -4), g_card = nullptr;   // Before the card is erased
                if (failures == 0) {
                    card.erase();
                } else {
                    note("    (the SD card folder is left in %s)\n", card.root().c_str());
                }
            } else {
                ++g_checks, ++g_failures;
                note("    FAIL could not make the SD card folder\n");
            }
            std::printf("%d checks", g_checks);
            std::fflush(stdout);
            std::_Exit(failures);
        }
        int status = 0;
        waitpid(child, &status, 0);
        if (WIFSIGNALED(status)) {
            ++failed;
            std::printf("  crashed with signal %d\n", WTERMSIG(status));
        } else if (WEXITSTATUS(status) != scenario.closes_with) {
            ++failed;
            std::printf("  FAILED\n");
        } else if (scenario.closes_with != 0) {
            // The app ended the process itself, as this scenario expects. The
            // log it left behind is the result, and this process reads it.
            const std::string sandbox = read_text("/tmp/hearthlight-platform-sandbox");
            const std::string log = read_text(sandbox + "/sdmc:/switch/Hearthlight/last-run.txt");
            const bool told = log.find("Display: refused with two images and with one (345-0018)") != std::string::npos &&
                              log.find("Closed: no display to draw on (345-0018)") != std::string::npos;
            std::remove("/tmp/hearthlight-platform-sandbox");
            std::printf("%d checks  %s\n", 2, told ? "ok" : "FAILED");
            if (told) {
                SdCard::erase(sandbox);
            } else {
                ++failed;
                std::printf("    (the SD card folder is left in %s)\n", sandbox.c_str());
            }
        } else {
            std::printf("  ok\n");
        }
    }
    std::printf("\n%d scenarios, %d failed\n", scenarios, failed);
    return scenarios > 0 && failed == 0 ? 0 : 1;
}

