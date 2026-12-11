// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU
// General Public License for more details.
//
// Runs the application on a desktop from a script of console polls, and writes
// what it drew: one file per frame, and a trace of what it handed back to the
// platform. tests/emulate_aarch64.py compares these with the same script run
// through the Switch 2 build's own machine code.

#include "frames_shim.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int kWidth = 1280, kHeight = 720;

struct Script {
    std::vector<std::string> diagnostics, display_probe, services_probe;
    std::vector<HlFrameInput> polls;
};

// The script is sections of lines: "[name]" starts one, "#" comments the rest
// of a line. The [input] section has one poll per line:
//   held pressed released now_ms seconds touch_active touch_pressed touch_released docked x y resume visible
// A whole unsigned number, or -1.
long read_unsigned(const std::string &token) {
    if (token.empty())
        return -1;
    errno = 0;
    char *end = nullptr;
    unsigned long value = std::strtoul(token.c_str(), &end, 0);
    if (errno || *end || value > 0xfffffffful)
        return -1;
    return static_cast<long>(value);
}

bool read_float(const std::string &token, float &out) {
    if (token.empty())
        return false;
    char *end = nullptr;
    out = std::strtof(token.c_str(), &end);
    return *end == 0;
}

// Splits on blanks.
std::vector<std::string> split(const std::string &text) {
    std::vector<std::string> tokens;
    std::size_t at = text.find_first_not_of(" \t");
    while (at != std::string::npos) {
        std::size_t end = text.find_first_of(" \t", at);
        tokens.push_back(text.substr(at, end == std::string::npos ? end : end - at));
        at = end == std::string::npos ? end : text.find_first_not_of(" \t", end);
    }
    return tokens;
}

bool read_script(const char *path, Script &script, std::string &error) {
    FILE *file = std::fopen(path, "r");
    if (!file) {
        error = "cannot open " + std::string(path);
        return false;
    }
    std::string section;
    char line[4096];
    int number = 0;
    while (std::fgets(line, sizeof(line), file)) {
        ++number;
        line[std::strcspn(line, "\r\n")] = 0;
        if (char *hash = std::strchr(line, '#'); hash)
            *hash = 0;
        std::vector<std::string> tokens = split(line);
        if (tokens.empty())
            continue;
        std::string text = tokens[0];
        for (std::size_t i = 1; i < tokens.size(); ++i)
            text += ' ' + tokens[i];
        if (text.front() == '[' && text.back() == ']') {
            section = text;
            continue;
        }
        if (section != "[input]") {
            if (section == "[diagnostics]")
                script.diagnostics.push_back(text);
            else if (section == "[display probe]")
                script.display_probe.push_back(text);
            else if (section == "[services probe]")
                script.services_probe.push_back(text);
            else {
                error = "line " + std::to_string(number) + ": outside any section";
                std::fclose(file);
                return false;
            }
            continue;
        }

        // held pressed released now_ms seconds touch_active touch_pressed touch_released docked x y resume visible
        HlFrameInput in = {};
        uint32_t *words[] = {&in.held, &in.pressed, &in.released, &in.now_ms, &in.seconds_of_day};
        uint8_t *flags[] = {&in.touch_active, &in.touch_pressed, &in.touch_released, &in.docked, &in.resume, &in.visible};
        float *coords[] = {&in.touch_x, &in.touch_y};
        bool ok = tokens.size() == 13;
        for (int i = 0; ok && i < 5; ++i) {
            long value = read_unsigned(tokens[static_cast<std::size_t>(i)]);
            ok = value >= 0;
            *words[i] = static_cast<uint32_t>(value);
        }
        for (int i = 0; ok && i < 4; ++i) {
            long value = read_unsigned(tokens[static_cast<std::size_t>(5 + i)]);
            ok = value >= 0 && value <= 1;
            *flags[i] = static_cast<uint8_t>(value);
        }
        for (int i = 0; ok && i < 2; ++i)
            ok = read_float(tokens[static_cast<std::size_t>(9 + i)], *coords[i]);
        for (int i = 0; ok && i < 2; ++i) {
            long value = read_unsigned(tokens[static_cast<std::size_t>(11 + i)]);
            ok = value >= 0 && value <= 1;
            *flags[4 + i] = static_cast<uint8_t>(value);
        }
        if (!ok) {
            error = "line " + std::to_string(number) + ": not a poll with 13 values";
            std::fclose(file);
            return false;
        }
        script.polls.push_back(in);
    }
    std::fclose(file);
    return true;
}

// The script's lines as the bench takes them.
std::vector<const char *> pointers(const std::vector<std::string> &lines) {
    std::vector<const char *> out;
    for (const std::string &line : lines)
        out.push_back(line.c_str());
    return out;
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: frames_host <script> <output folder>\n");
        return 2;
    }
    Script script;
    std::string error;
    if (!read_script(argv[1], script, error)) {
        std::fprintf(stderr, "frames_host: %s: %s\n", argv[1], error.c_str());
        return 2;
    }

    alignas(16) unsigned char app[64 * 1024], canvas[1024], context[1024];
    if (hl_test_app_bytes() > sizeof(app) || hl_test_canvas_bytes() > sizeof(canvas) || hl_test_context_bytes() > sizeof(context)) {
        std::fprintf(stderr, "frames_host: the application outgrew the bench's storage\n");
        return 2;
    }
    std::vector<const char *> diagnostics = pointers(script.diagnostics), display_probe = pointers(script.display_probe),
                              services_probe = pointers(script.services_probe);
    const HlTestLines diagnostic_lines{diagnostics.data(), static_cast<int>(diagnostics.size())};
    const HlTestLines display_lines{display_probe.data(), static_cast<int>(display_probe.size())};
    const HlTestLines services_lines{services_probe.data(), static_cast<int>(services_probe.size())};
    hl_test_init(context, app, canvas, &diagnostic_lines, &display_lines, &services_lines);

    const std::string folder = argv[2];
    std::vector<uint32_t> pixels(static_cast<std::size_t>(kWidth) * kHeight);
    FILE *trace = std::fopen((folder + "/trace.bin").c_str(), "wb");
    if (!trace) {
        std::fprintf(stderr, "frames_host: cannot write %s/trace.bin\n", folder.c_str());
        return 2;
    }
    // Trace: "HLTR", a version, then per poll its result and the state, the
    // transform after a frame was drawn, and at the end the exit's result and state.
    const uint32_t header[2] = {0x52544c48u, 1};   // "HLTR"
    std::fwrite(header, sizeof(header), 1, trace);

    int frames = 0;
    bool exited = false;
    for (const HlFrameInput &in : script.polls) {
        if (exited)
            break;
        const int result = hl_test_frame(context, &in, pixels.data());
        HlTestState state;
        hl_test_state(context, &state);
        std::fwrite(&result, sizeof(result), 1, trace);
        std::fwrite(&state, sizeof(state), 1, trace);
        if (result & HL_TEST_DREW) {
            HlTestTint tint;
            hl_test_tint(context, &tint);
            std::fwrite(&tint, sizeof(tint), 1, trace);
            char name[32];
            std::snprintf(name, sizeof(name), "/frame-%04d.raw", ++frames);
            FILE *frame = std::fopen((folder + name).c_str(), "wb");
            if (!frame) {
                std::fprintf(stderr, "frames_host: cannot write %s%s\n", folder.c_str(), name);
                std::fclose(trace);
                return 2;
            }
            std::fwrite(pixels.data(), sizeof(uint32_t), pixels.size(), frame);
            std::fclose(frame);
        }
        exited = (result & HL_TEST_EXIT) != 0;
    }
    const int finished = hl_test_finish(context);
    HlTestState state;
    hl_test_state(context, &state);
    std::fwrite(&finished, sizeof(finished), 1, trace);
    std::fwrite(&state, sizeof(state), 1, trace);
    std::fclose(trace);

    std::printf("%zu polls, %d frames, %u saves (last 0x%08x), %u display probes, %u service probes, %s\n", script.polls.size(),
                frames, state.save_calls, state.saved_hash, state.probe_display_calls, state.probe_services_calls,
                exited ? (finished ? "closed with +, saving first" : "closed with +") : "script ended without closing");
    return 0;
}
