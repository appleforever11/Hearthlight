// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Color pipeline. The math is ported from Fizeau (Copyright (c) 2024 averne,
// GPL-2.0-or-later): common/src/color.cpp and sysmodule/src/nvdisp.cpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace hl {

// Parameter ranges, as in Fizeau's common/include/types.h. Gamma is floored
// at 0.1 instead of 0 so that 1/gamma in the regamma curve stays finite.
constexpr uint32_t kMinTemp = 1000u, kD65Temp = 6500u, kMaxTemp = 10000u;
constexpr float kMinSat = 0.0f, kMaxSat = 2.0f, kDefSat = 1.0f;
constexpr float kMinHue = -1.0f, kMaxHue = 1.0f, kDefHue = 0.0f;
constexpr float kMinContrast = 0.0f, kMaxContrast = 2.0f, kDefContrast = 1.0f;
constexpr float kMinGamma = 0.1f, kMaxGamma = 5.0f, kDefGamma = 2.4f;
constexpr float kMinLuma = -1.0f, kMaxLuma = 1.0f, kDefLuma = 0.0f;

enum Component : uint32_t {
    Component_None  = 0,
    Component_Red   = 1u << 0,
    Component_Green = 1u << 1,
    Component_Blue  = 1u << 2,
    Component_All   = Component_Red | Component_Green | Component_Blue,
};

enum class Filter : uint8_t { None = 0, Red, Green, Blue };

struct Settings {
    uint32_t temperature = kD65Temp;
    float saturation = kDefSat;
    float hue        = kDefHue;
    float contrast   = kDefContrast;
    float gamma      = kDefGamma;
    float luminance  = kDefLuma;
    float range_lo   = 0.0f;
    float range_hi   = 1.0f;

    // True when the settings leave every color unchanged.
    bool is_default() const {
        return temperature == kD65Temp && saturation == kDefSat && hue == kDefHue &&
               contrast == kDefContrast && gamma == kDefGamma && luminance == kDefLuma &&
               range_lo == 0.0f && range_hi == 1.0f;
    }

    void sanitize();
};

using ColorMatrix = std::array<float, 9>;

ColorMatrix filter_matrix(Filter filter);
void whitepoint(uint32_t temperature, float &r, float &g, float &b);
ColorMatrix hue_matrix(float hue);
ColorMatrix saturation_matrix(float sat);
float contrast_slant(float c);
float degamma(float x, float gamma);
float regamma(float x, float gamma);

// The program Fizeau uploads to the Switch 1 display's Color Management Unit
// (CSC coefficients and the two LUTs). Kept intact so that a future Switch 2
// backend that finds an equivalent hardware block can use it unchanged.
struct Cmu {
    std::array<float, 9> k = {1, 0, 0, 0, 1, 0, 0, 0, 1}; // Row-major, linear space
    std::array<uint16_t, 256> lut1 = {};                    // 8-bit sRGB -> 12-bit linear
    std::array<uint16_t, 960> lut2 = {};                    // 12-bit linear -> 8-bit, two segments
};

Cmu calculate_cmu(const Settings &settings, uint32_t components, Filter filter);

// Index of a 12-bit linear value in the CMU's second LUT. The first 512
// entries cover [0, 32) of the 8-bit range (one entry per 12-bit step), the
// other 448 cover [32, 256) (eight 12-bit steps each).
static inline int cmu_lut2_index(int linear12) {
    if (linear12 <= 0)
        return 0;
    if (linear12 < 512)
        return linear12;
    if (linear12 >= 4095)
        return 959;
    return 512 + ((linear12 - 512) >> 3);
}

// A Cmu prepared for applying the same transform to 8-bit RGBA pixels in
// software. `chan` is the fast path for diagonal transforms (temperature,
// contrast, gamma, luminance and range only); `k` and `lut1` are used when
// saturation, hue, a component mask or a filter mixes channels.
struct TintTables {
    bool identity = true;
    bool diagonal = false;
    Cmu cmu = {};
    std::array<std::array<uint8_t, 256>, 3> chan = {};

    void build(const Settings &settings, uint32_t components, Filter filter);
};

// Applies `tint` to `count` pixels in place. Pixels are 0xAABBGGRR (R in the
// low byte), which is libnx's PIXEL_FORMAT_RGBA_8888 layout.
void apply_tint(uint32_t *rgba, size_t count, const TintTables &tint);

} // namespace hl
