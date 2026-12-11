// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// INI persistence. The format follows Fizeau's config.ini conventions
// (Copyright (c) 2024 averne, GPL-2.0-or-later) with a simpler layout.
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/config.h"

namespace hl {

namespace {

constexpr const char *kLookIds[kLookCount] = { "day", "evening", "night", "candle", "custom1", "custom2" };

void copy_name(char (&dst)[sizeof(Look::name)], const char *src) {
    std::memset(dst, 0, sizeof(dst));
    if (!src)
        return;
    std::size_t n = 0;
    for (; src[n] && n < sizeof(dst) - 1; ++n) {
        unsigned char c = static_cast<unsigned char>(src[n]);
        dst[n] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : ' ';
    }
    // Trim trailing spaces.
    while (n > 0 && dst[n - 1] == ' ')
        dst[--n] = '\0';
}

std::string trim(const char *begin, const char *end) {
    while (begin < end && (*begin == ' ' || *begin == '\t' || *begin == '\r'))
        ++begin;
    while (end > begin && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        --end;
    return std::string(begin, end);
}

bool parse_bool(const std::string &v, bool def) {
    if (v == "true" || v == "1" || v == "yes" || v == "on") return true;
    if (v == "false" || v == "0" || v == "no" || v == "off") return false;
    return def;
}

bool parse_long(const std::string &v, long &out) {
    if (v.empty())
        return false;
    char *end = nullptr;
    errno = 0;
    long n = std::strtol(v.c_str(), &end, 10);
    if (errno == ERANGE || end != v.c_str() + v.size())
        return false;
    out = n;
    return true;
}

bool parse_float(const std::string &v, float &out) {
    if (v.empty())
        return false;
    char *end = nullptr;
    double d = std::strtod(v.c_str(), &end);
    if (end != v.c_str() + v.size())
        return false;
    out = static_cast<float>(d);
    return true;
}

// "HH:MM" or "H:MM"; also accepts plain seconds for the dimming timeout.
bool parse_time(const std::string &v, ClockTime &out) {
    std::size_t colon = v.find(':');
    long h = 0, m = 0;
    if (colon == std::string::npos) {
        if (!parse_long(v, m))
            return false;
        h = m / 60, m = m % 60;
    } else {
        if (!parse_long(v.substr(0, colon), h) || !parse_long(v.substr(colon + 1), m))
            return false;
    }
    if (h < 0 || h > 23 || m < 0 || m > 59)
        return false;
    out.h = static_cast<uint8_t>(h), out.m = static_cast<uint8_t>(m);
    return true;
}

bool parse_components(const std::string &v, uint32_t &out) {
    if (v == "all") { out = Component_All; return true; }
    if (v == "none") { out = Component_None; return true; }
    uint32_t c = Component_None;
    for (char ch : v) {
        if (ch == 'r' || ch == 'R') c |= Component_Red;
        else if (ch == 'g' || ch == 'G') c |= Component_Green;
        else if (ch == 'b' || ch == 'B') c |= Component_Blue;
        else return false;
    }
    out = c;
    return true;
}

bool parse_filter(const std::string &v, Filter &out) {
    if (v == "none") { out = Filter::None; return true; }
    if (v == "red") { out = Filter::Red; return true; }
    if (v == "green") { out = Filter::Green; return true; }
    if (v == "blue") { out = Filter::Blue; return true; }
    return false;
}

void sanitize_schedule(Schedule &s) {
    auto fix_look = [](int &look) {
        if (look < 0 || look >= kLookCount)
            look = 0;
    };
    fix_look(s.day_look);
    fix_look(s.night_look);
    s.dusk_begin.sanitize(), s.dusk_end.sanitize(), s.dawn_begin.sanitize(), s.dawn_end.sanitize();
    // The fades need a begin before an end; swap a reversed pair.
    if (s.dusk_end < s.dusk_begin) { ClockTime t = s.dusk_begin; s.dusk_begin = s.dusk_end; s.dusk_end = t; }
    if (s.dawn_end < s.dawn_begin) { ClockTime t = s.dawn_begin; s.dawn_begin = s.dawn_end; s.dawn_end = t; }
    if (s.dimming_timeout_s > 24 * 3600)
        s.dimming_timeout_s = 0;
}

void sanitize_look(Look &look, int index) {
    look.settings.sanitize();
    if (look.components > Component_All)
        look.components = Component_All;
    if (look.filter > Filter::Blue)
        look.filter = Filter::None;
    // Names are edited by hand in the file, so any look can carry one.
    if (!look.name[0])
        copy_name(look.name, look_default_name(index));
}

} // namespace

namespace {

Look make_look(const char *name, uint32_t temperature, float luminance) {
    Look look = {};
    copy_name(look.name, name);
    look.settings.temperature = temperature;
    look.settings.luminance = luminance;
    return look;
}

} // namespace

std::array<Look, kLookCount> default_looks() {
    return {
        make_look("Day",     6500u,  0.00f),
        make_look("Evening", 5000u, -0.10f),
        make_look("Night",   3400u, -0.20f),
        make_look("Candle",  2300u, -0.30f),
        make_look("Custom 1", 3400u, -0.20f),
        make_look("Custom 2", 5000u, -0.10f),
    };
}

const char *look_id(int index) {
    return index >= 0 && index < kLookCount ? kLookIds[index] : kLookIds[0];
}

const char *look_default_name(int index) {
    static const char *names[kLookCount] = { "Day", "Evening", "Night", "Candle", "Custom 1", "Custom 2" };
    return index >= 0 && index < kLookCount ? names[index] : names[0];
}

int look_index_from_id(const char *id) {
    if (!id)
        return -1;
    for (int i = 0; i < kLookCount; ++i)
        if (std::strcmp(id, kLookIds[i]) == 0)
            return i;
    return -1;
}

Config default_config() {
    Config config;
    config_sanitize(config);
    return config;
}

void config_sanitize(Config &config) {
    if (config.manual_look < 0 || config.manual_look >= kLookCount)
        config.manual_look = kLookNight;
    if (config.strength < 0 || config.strength > 100)
        config.strength = 100;
    sanitize_schedule(config.handheld);
    sanitize_schedule(config.docked);
    for (int i = 0; i < kLookCount; ++i)
        sanitize_look(config.looks[i], i);
}

bool config_load(Config &out, const char *path, const Config &defaults) {
    out = defaults;
    if (!path)
        return false;

    FILE *fp = std::fopen(path, "rb");
    if (!fp)
        return false;

    std::string text;
    char chunk[1024];
    std::size_t got;
    while ((got = std::fread(chunk, 1, sizeof(chunk), fp)) > 0 && text.size() < 64 * 1024)
        text.append(chunk, got);
    std::fclose(fp);

    Config config = defaults;
    std::string section;
    std::size_t pos = 0;
    while (pos <= text.size() && pos < 64 * 1024) {
        std::size_t eol = text.find('\n', pos);
        if (eol == std::string::npos)
            eol = text.size();
        std::string line = trim(text.c_str() + pos, text.c_str() + eol);
        pos = eol + 1;

        if (line.empty() || line[0] == ';' || line[0] == '#')
            continue;

        if (line[0] == '[') {
            std::size_t close = line.find(']');
            section = close == std::string::npos ? std::string() : line.substr(1, close - 1);
            continue;
        }

        std::size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = trim(line.c_str(), line.c_str() + eq), value = trim(line.c_str() + eq + 1, line.c_str() + line.size());
        long n = 0;
        float f = 0.0f;

        if (section == "general") {
            if (key == "active") config.active = parse_bool(value, config.active);
            else if (key == "mode") config.manual = parse_bool(value, false) ? true : (value == "manual");
            else if (key == "manual_look") { int i = look_index_from_id(value.c_str()); if (i >= 0) config.manual_look = i; }
            else if (key == "strength") { if (parse_long(value, n)) config.strength = static_cast<int>(std::clamp<long>(n, 0, 100)); }
            else if (key == "docked_same") config.docked_same = parse_bool(value, config.docked_same);
        } else if (section.rfind("look.", 0) == 0) {
            int index = look_index_from_id(section.c_str() + 5);
            if (index < 0)
                continue;
            Look &look = config.looks[index];
            Settings &s = look.settings;
            if (key == "name") copy_name(look.name, value.c_str());
            else if (key == "temperature") { if (parse_long(value, n)) s.temperature = static_cast<uint32_t>(std::clamp<long>(n, kMinTemp, kMaxTemp)); }
            else if (key == "saturation") { if (parse_float(value, f)) s.saturation = f; }
            else if (key == "hue") { if (parse_float(value, f)) s.hue = f; }
            else if (key == "contrast") { if (parse_float(value, f)) s.contrast = f; }
            else if (key == "gamma") { if (parse_float(value, f)) s.gamma = f; }
            else if (key == "luminance") { if (parse_float(value, f)) s.luminance = f; }
            else if (key == "range_lo") { if (parse_float(value, f)) s.range_lo = f; }
            else if (key == "range_hi") { if (parse_float(value, f)) s.range_hi = f; }
            else if (key == "components") parse_components(value, look.components);
            else if (key == "filter") parse_filter(value, look.filter);
        } else if (section == "schedule.handheld" || section == "schedule.docked") {
            Schedule &s = section == "schedule.handheld" ? config.handheld : config.docked;
            if (key == "day_look") { int i = look_index_from_id(value.c_str()); if (i >= 0) s.day_look = i; }
            else if (key == "night_look") { int i = look_index_from_id(value.c_str()); if (i >= 0) s.night_look = i; }
            else if (key == "dusk_begin") parse_time(value, s.dusk_begin);
            else if (key == "dusk_end") parse_time(value, s.dusk_end);
            else if (key == "dawn_begin") parse_time(value, s.dawn_begin);
            else if (key == "dawn_end") parse_time(value, s.dawn_end);
            else if (key == "dimming_timeout") { if (parse_long(value, n)) s.dimming_timeout_s = static_cast<uint32_t>(std::clamp<long>(n, 0, 24 * 3600)); }
        }
    }

    config_sanitize(config);
    out = config;
    return true;
}

bool config_save(const Config &config, const char *path) {
    if (!path)
        return false;

    Config clean = config;
    config_sanitize(clean);

    std::string text;
    text.reserve(4096);
    auto line = [&text](const std::string &s) { text += s; text += '\n'; };

    line("; Hearthlight configuration. Edited by the app; hand edits are fine.");
    line("");
    line("[general]");
    line(std::string("active         = ") + (clean.active ? "true" : "false"));
    line(std::string("mode           = ") + (clean.manual ? "manual" : "auto"));
    line(std::string("manual_look    = ") + look_id(clean.manual_look));
    line("strength       = " + std::to_string(clean.strength));
    line(std::string("docked_same    = ") + (clean.docked_same ? "true" : "false"));

    static const char *component_names[8] = { "none", "r", "g", "rg", "b", "rb", "gb", "all" };
    static const char *filter_names[4] = { "none", "red", "green", "blue" };
    char buf[96];

    for (int i = 0; i < kLookCount; ++i) {
        const Look &look = clean.looks[i];
        const Settings &s = look.settings;
        line("");
        line(std::string("[look.") + look_id(i) + "]");
        line(std::string("name           = ") + look.name);
        std::snprintf(buf, sizeof(buf), "temperature    = %u", s.temperature);
        line(buf);
        std::snprintf(buf, sizeof(buf), "saturation     = %.4f", s.saturation);
        line(buf);
        std::snprintf(buf, sizeof(buf), "hue            = %.4f", s.hue);
        line(buf);
        std::snprintf(buf, sizeof(buf), "contrast       = %.4f", s.contrast);
        line(buf);
        std::snprintf(buf, sizeof(buf), "gamma          = %.4f", s.gamma);
        line(buf);
        std::snprintf(buf, sizeof(buf), "luminance      = %.4f", s.luminance);
        line(buf);
        std::snprintf(buf, sizeof(buf), "range_lo       = %.4f", s.range_lo);
        line(buf);
        std::snprintf(buf, sizeof(buf), "range_hi       = %.4f", s.range_hi);
        line(buf);
        line(std::string("components     = ") + component_names[look.components & 7]);
        line(std::string("filter         = ") + filter_names[static_cast<int>(look.filter) & 3]);
    }

    auto write_schedule = [&](const char *title, const Schedule &s) {
        line("");
        line(std::string("[schedule.") + title + "]");
        line(std::string("day_look       = ") + look_id(s.day_look));
        line(std::string("night_look     = ") + look_id(s.night_look));
        std::snprintf(buf, sizeof(buf), "dusk_begin     = %02u:%02u", s.dusk_begin.h, s.dusk_begin.m);
        line(buf);
        std::snprintf(buf, sizeof(buf), "dusk_end       = %02u:%02u", s.dusk_end.h, s.dusk_end.m);
        line(buf);
        std::snprintf(buf, sizeof(buf), "dawn_begin     = %02u:%02u", s.dawn_begin.h, s.dawn_begin.m);
        line(buf);
        std::snprintf(buf, sizeof(buf), "dawn_end       = %02u:%02u", s.dawn_end.h, s.dawn_end.m);
        line(buf);
        std::snprintf(buf, sizeof(buf), "dimming_timeout = %u", s.dimming_timeout_s);
        line(buf);
    };
    write_schedule("handheld", clean.handheld);
    write_schedule("docked", clean.docked);

    FILE *fp = std::fopen(path, "wb");
    if (!fp)
        return false;
    std::size_t written = std::fwrite(text.data(), 1, text.size(), fp);
    bool ok = std::fclose(fp) == 0 && written == text.size();
    return ok;
}

} // namespace hl
