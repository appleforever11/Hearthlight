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

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <functional>
#include <string>
#include <vector>

#include "switch.h" // The mock, through -I sim/mock

int hearthlight_main(int argc, char **argv); // switch_main.cpp's main()

namespace {

using hlmock::Abort;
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

#define CHECK(condition) check_impl(#condition, __LINE__, (condition), "%s", "")
#define CHECK_MSG(condition, ...) check_impl(#condition, __LINE__, (condition), __VA_ARGS__)

void check_impl(const char *what, int line, bool passed, const char *format, ...) {
    ++g_checks;
    if (passed)
        return;
    ++g_failures;
    note("    FAIL %s:%d  %s", what, line);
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

    void erase() const {
        std::vector<std::string> entries = list();
        for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) {
            if (entry->back() == '/')
                rmdir((root_ + "/" + entry->substr(0, entry->size() - 1)).c_str());
            else
                std::remove((root_ + "/" + *entry).c_str());
        }
        rmdir(root_.c_str());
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

// The app's settings file as it stands on the card.
std::string config_text(const SdCard &card) {
    const std::string path = card.root() + "/sdmc:/switch/Hearthlight/config.ini";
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

bool config_says(const SdCard &card, const char *line) {
    return config_text(card).find(line) != std::string::npos;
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

int run_main() {
    try {
        return hearthlight_main(0, nullptr);
    } catch (const Abort &abort) {
        std::printf("    the app aborted with %u-%04u\n", static_cast<unsigned>(R_MODULE(abort.result)),
                    static_cast<unsigned>(R_DESCRIPTION(abort.result)));
        return -1;
    }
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
    const std::vector<std::string> written{"sdmc:/", "sdmc:/switch/", "sdmc:/switch/Hearthlight/", "sdmc:/switch/Hearthlight/config.ini"};
    CHECK(card.list() == written);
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
    });
    seq.tap(kProbeServices);
    seq.wait(10);
    seq.then([&] { CHECK(asked_for(c, kServicesProbe)); });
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
    { "docked", docked },
    { "clock-tick", clock_tick },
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
                failures = std::min(scenario.run(card), 255);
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
        } else if (WEXITSTATUS(status) != 0) {
            ++failed;
            std::printf("  FAILED\n");
        } else {
            std::printf("  ok\n");
        }
    }
    std::printf("\n%d scenarios, %d failed\n", scenarios, failed);
    return scenarios > 0 && failed == 0 ? 0 : 1;
}

