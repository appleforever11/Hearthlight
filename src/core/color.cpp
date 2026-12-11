// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Color math ported from Fizeau (Copyright (c) 2024 averne, GPL-2.0-or-later).
#include <algorithm>
#include <cmath>
#include <tuple>

#include "core/color.h"

namespace hl {

static constexpr ColorMatrix dot(const ColorMatrix &r, const ColorMatrix &l) {
    return {
        r[0]*l[0] + r[1]*l[3] + r[2]*l[6], r[0]*l[1] + r[1]*l[4] + r[2]*l[7], r[0]*l[2] + r[1]*l[5] + r[2]*l[8],
        r[3]*l[0] + r[4]*l[3] + r[5]*l[6], r[3]*l[1] + r[4]*l[4] + r[5]*l[7], r[3]*l[2] + r[4]*l[5] + r[5]*l[8],
        r[6]*l[0] + r[7]*l[3] + r[8]*l[6], r[6]*l[1] + r[7]*l[4] + r[8]*l[7], r[6]*l[2] + r[7]*l[5] + r[8]*l[8],
    };
}

ColorMatrix filter_matrix(Filter filter) {
    ColorMatrix arr = {};

    static constexpr float luma_components[3] = { 0.2126f, 0.7152f, 0.0722f };

    if (filter == Filter::None) {
        arr[0] = arr[4] = arr[8] = 1.0f;
        return arr;
    }

    std::size_t offset = 0;
    switch (filter) {
        default:
        case Filter::Red:   offset = 0; break;
        case Filter::Green: offset = 3; break;
        case Filter::Blue:  offset = 6; break;
    }

    for (std::size_t i = 0; i < 3; ++i)
        arr[offset + i] = luma_components[i];

    return arr;
}

void whitepoint(uint32_t temperature, float &r, float &g, float &b) {
    if (temperature == kD65Temp) {
        r = g = b = 1.0f; // Fast path
        return;
    }

    float temp = static_cast<float>(temperature) / 100.0f, red, green, blue;

    if (temp <= 66.0f)
        red = 255.0f;
    else
        red = 329.698727446f * std::pow(temp - 60.0f, -0.1332047592f);

    if (temp <= 66.0f)
        green = 99.4708025861f * std::log(temp) - 161.1195681661f;
    else
        green = 288.1221695283f * std::pow(temp - 60.0f, -0.0755148492f);

    if (temp >= 66.0f)
        blue = 255.0f;
    else if (temp <= 19.0f)
        blue = 0.0f;
    else
        blue = 138.5177312231f * std::log(temp - 10.0f) - 305.0447927307f;

    r = std::clamp(red,   0.0f, 255.0f) / 255.0f;
    g = std::clamp(green, 0.0f, 255.0f) / 255.0f;
    b = std::clamp(blue,  0.0f, 255.0f) / 255.0f;
}

ColorMatrix hue_matrix(float hue) {
    if (hue == kDefHue) // Fast path
        return { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };

    constexpr float pi = 3.14159265358979323846f;
    float angle = hue * pi;
    float c1 = (1.0f + 2.0f * std::cos(angle)) / 3.0f,
          c2 = (1.0f - std::cos(angle)) / 3.0f,
          c3 = std::sin(angle) / std::sqrt(3.0f);
    return {
        c1,      c2 - c3, c2 + c3,
        c2 + c3, c1,      c2 - c3,
        c2 - c3, c2 + c3, c1,
    };
}

ColorMatrix saturation_matrix(float sat) {
    if (sat == kDefSat) // Fast path
        return { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };

    return {
        (1.0f - sat) * 0.2126f + sat, (1.0f - sat) * 0.7152f      , (1.0f - sat) * 0.0722f,
        (1.0f - sat) * 0.2126f      , (1.0f - sat) * 0.7152f + sat, (1.0f - sat) * 0.0722f,
        (1.0f - sat) * 0.2126f      , (1.0f - sat) * 0.7152f      , (1.0f - sat) * 0.0722f + sat,
    };
}

float contrast_slant(float c) {
    c -= kDefContrast;
    return c * c * c + kDefContrast;
}

float degamma(float x, float gamma) {
    if (x <= 0.040045f)
        return x * 24.972f * std::pow(0.090f, gamma);
    return std::pow((x + 0.055f) / (1.0f + 0.055f), gamma);
}

float regamma(float x, float gamma) {
    if (x <= 0.0031308f)
        return x * (1.055f * std::pow(0.0031308f, (1.0f - gamma) / gamma) - 17.567f);
    return (1.0f + 0.055f) * std::pow(x, 1.0f / gamma) - 0.055f;
}

static void gamma_ramp(float (*func)(float, float), uint16_t *array, std::size_t size,
                       float gamma, std::size_t nb_bits, float lo, float hi, float off) {
    float step = (hi - lo) / static_cast<float>(size - 1), cur = lo;
    uint16_t shift = (1u << nb_bits) - 1, mask = (1u << (nb_bits + 1)) - 1;

    for (std::size_t i = 0; i < size; ++i, cur += step)
        array[i] = static_cast<uint16_t>(std::round(func(std::clamp(cur + off, 0.0f, 1.0f), gamma) * shift)) & mask;
}

static void degamma_ramp(uint16_t *array, std::size_t size, float gamma, std::size_t nb_bits) {
    gamma_ramp(degamma, array, size, gamma, nb_bits, 0.0f, 1.0f, 0.0f);
}

static void regamma_ramp(uint16_t *array, std::size_t size, float gamma, std::size_t nb_bits,
                         float lo, float hi, float off) {
    gamma_ramp(regamma, array, size, gamma, nb_bits, lo, hi, off);
}

static void apply_luma(uint16_t *array, std::size_t size, std::size_t nb_bits, float luma) {
    luma = std::clamp(luma, kMinLuma, kMaxLuma) + kMaxLuma;
    if (luma == 1.0f)
        return; // No effect, fast path

    auto max = (1u << nb_bits) - 1;
    for (std::size_t i = 0; i < size; ++i)
        array[i] = std::clamp(static_cast<uint16_t>(std::round(array[i] * luma)),
            static_cast<uint16_t>(0), static_cast<uint16_t>(max));
}

static void apply_range(uint16_t *array, std::size_t size, std::size_t nb_bits, float lo, float hi) {
    lo = std::clamp(lo, 0.0f, hi), hi = std::clamp(hi, lo, 1.0f);
    if ((lo == 0.0f) && (hi == 1.0f))
        return; // No effect, fast path

    auto max = std::min<std::size_t>(array[size - 1], (1u << nb_bits) - 1);
    for (std::size_t i = 0; i < size; ++i)
        array[i] = static_cast<uint16_t>(std::round(array[i] * (hi - lo) + lo * max));
}

void Settings::sanitize() {
    if (temperature < kMinTemp || temperature > kMaxTemp || std::isnan(static_cast<float>(temperature)))
        temperature = kD65Temp;
    auto fix = [](float &v, float lo, float hi, float def) {
        if (!(v >= lo && v <= hi)) // Also rejects NaN
            v = def;
    };
    fix(saturation, kMinSat, kMaxSat, kDefSat);
    fix(hue, kMinHue, kMaxHue, kDefHue);
    fix(contrast, kMinContrast, kMaxContrast, kDefContrast);
    fix(gamma, kMinGamma, kMaxGamma, kDefGamma);
    fix(luminance, kMinLuma, kMaxLuma, kDefLuma);
    fix(range_lo, 0.0f, 1.0f, 0.0f);
    fix(range_hi, 0.0f, 1.0f, 1.0f);
    if (range_hi < range_lo)
        range_hi = range_lo;
}

Cmu calculate_cmu(const Settings &settings, uint32_t components, Filter filter) {
    Cmu cmu;

    // Calculate initial coefficients
    ColorMatrix coeffs = filter_matrix(filter);

    // Apply temperature color correction
    ColorMatrix m = {};
    whitepoint(settings.temperature, m[0], m[4], m[8]);
    m[0] = degamma(m[0], 2.4f), m[4] = degamma(m[4], 2.4f), m[8] = degamma(m[8], 2.4f);
    coeffs = dot(coeffs, m);

    // Apply contrast multiplier
    float c = contrast_slant(settings.contrast);
    m[0] = m[4] = m[8] = c;
    coeffs = dot(coeffs, m);

    // Apply saturation
    coeffs = dot(coeffs, saturation_matrix(settings.saturation));

    // Apply hue rotation
    coeffs = dot(coeffs, hue_matrix(settings.hue));

    // Copy the calculated coefficients for the enabled output channels
    if (components & Component_Red)
        std::copy_n(coeffs.begin() + 0, 3, cmu.k.begin() + 0);
    if (components & Component_Green)
        std::copy_n(coeffs.begin() + 3, 3, cmu.k.begin() + 3);
    if (components & Component_Blue)
        std::copy_n(coeffs.begin() + 6, 3, cmu.k.begin() + 6);

    // Calculate gamma ramps, with contrast offset
    float off = (1.0f - c) / 2.0f;
    degamma_ramp(cmu.lut1.data(), cmu.lut1.size(), kDefGamma, 12);                          // Incoming data
    regamma_ramp(cmu.lut2.data(), 512, settings.gamma, 8, 0.0f, 0.125f, off);               // More precision in darks
    regamma_ramp(cmu.lut2.data() + 512, cmu.lut2.size() - 512, settings.gamma, 8, 0.125f, 1.0f, off);

    // Apply luminance
    apply_luma(cmu.lut2.data(), cmu.lut2.size(), 8, settings.luminance);

    // Apply color range
    apply_range(cmu.lut2.data(), cmu.lut2.size(), 8,
        settings.range_lo, std::min(settings.range_hi, cmu.lut2.back() / 255.0f)); // Adjust max for luma

    return cmu;
}

void TintTables::build(const Settings &settings, uint32_t components, Filter filter) {
    components &= Component_All;
    identity = settings.is_default() && components == Component_All && filter == Filter::None;

    // The linear ramps cost little and document the transform; skip them only for the pass-through case.
    if (identity) {
        diagonal = false;
        cmu = Cmu();
        for (auto &table : chan)
            for (int i = 0; i < 256; ++i)
                table[i] = static_cast<uint8_t>(i);
        return;
    }

    cmu = calculate_cmu(settings, components, filter);

    const auto &k = cmu.k;
    diagonal = k[1] == 0.0f && k[2] == 0.0f && k[3] == 0.0f && k[5] == 0.0f && k[6] == 0.0f && k[7] == 0.0f;
    if (diagonal) {
        for (int ch = 0; ch < 3; ++ch) {
            float kk = k[ch * 3 + ch];
            for (int i = 0; i < 256; ++i) {
                int lin = static_cast<int>(std::round(cmu.lut1[i] * kk));
                chan[ch][i] = static_cast<uint8_t>(cmu.lut2[cmu_lut2_index(lin)] & 0xFF);
            }
        }
    }
}

static inline int luma12(const std::array<uint16_t, 256> &lut1, uint8_t v) {
    return lut1[v] & 0xFFF;
}

void apply_tint(uint32_t *rgba, size_t count, const TintTables &tint) {
    if (tint.identity)
        return;

    const uint16_t *lut2 = tint.cmu.lut2.data();

    if (tint.diagonal) {
        const uint8_t *tr = tint.chan[0].data(), *tg = tint.chan[1].data(), *tb = tint.chan[2].data();
        for (size_t i = 0; i < count; ++i) {
            uint32_t p = rgba[i];
            rgba[i] = 0xFF000000u | (uint32_t(tb[(p >> 16) & 0xFF]) << 16) |
                     (uint32_t(tg[(p >> 8) & 0xFF]) << 8) | uint32_t(tr[p & 0xFF]);
        }
        return;
    }

    const float *k = tint.cmu.k.data();
    for (size_t i = 0; i < count; ++i) {
        uint32_t p = rgba[i];
        float r = static_cast<float>(luma12(tint.cmu.lut1, static_cast<uint8_t>(p))),
              g = static_cast<float>(luma12(tint.cmu.lut1, static_cast<uint8_t>(p >> 8))),
              b = static_cast<float>(luma12(tint.cmu.lut1, static_cast<uint8_t>(p >> 16)));
        int orr = static_cast<int>(k[0] * r + k[1] * g + k[2] * b + 0.5f),
            ogg = static_cast<int>(k[3] * r + k[4] * g + k[5] * b + 0.5f),
            obb = static_cast<int>(k[6] * r + k[7] * g + k[8] * b + 0.5f);
        rgba[i] = 0xFF000000u | (uint32_t(lut2[cmu_lut2_index(obb)] & 0xFF) << 16) |
                  (uint32_t(lut2[cmu_lut2_index(ogg)] & 0xFF) << 8) | uint32_t(lut2[cmu_lut2_index(orr)] & 0xFF);
    }
}

} // namespace hl
