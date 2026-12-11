// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#include <algorithm>
#include <cmath>

#include "gfx/scene.h"

namespace hl {

namespace {

struct Rgb {
    float r, g, b;

    constexpr Rgb lerp(const Rgb &other, float t) const {
        return {r + (other.r - r) * t, g + (other.g - g) * t, b + (other.b - b) * t};
    }
};

constexpr Rgb kSkyTop{0.09f, 0.20f, 0.52f}, kSkyLow{0.96f, 0.62f, 0.36f}, kHorizon{1.00f, 0.80f, 0.52f};
constexpr Rgb kSun{1.00f, 0.95f, 0.80f}, kGlow{1.00f, 0.72f, 0.42f};
constexpr Rgb kHillFar{0.20f, 0.34f, 0.33f}, kHillNear{0.09f, 0.15f, 0.14f};

uint32_t g_scene[kSceneW * kSceneH];
bool g_scene_ready = false;

Rgb sample(float x, float y) {
    // x, y in scene pixels; two layers of hills below the horizon at y = 104.
    float t = std::clamp(y / 108.0f, 0.0f, 1.0f);
    Rgb color = t < 0.55f ? kSkyTop.lerp(kSkyLow, t / 0.55f) : kSkyLow.lerp(kHorizon, (t - 0.55f) / 0.45f);

    float dx = x - 214.0f, dy = y - 92.0f;
    float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 13.0f) {
        color = kSun;
    } else {
        float glow = std::exp(-dist / 46.0f) * 0.55f;
        color = color.lerp(kGlow, std::clamp(glow, 0.0f, 1.0f));
    }

    float far_y = 112.0f + 7.0f * std::sin(x * 0.021f + 1.3f) + 3.0f * std::sin(x * 0.057f);
    float near_y = 134.0f + 9.0f * std::sin(x * 0.014f + 0.2f) + 4.0f * std::sin(x * 0.041f + 2.0f);
    if (y >= far_y)
        color = kHillFar;
    if (y >= near_y)
        color = kHillNear;
    return color;
}

} // namespace

const uint32_t *scene_image() {
    if (g_scene_ready)
        return g_scene;

    for (int py = 0; py < kSceneH; ++py) {
        for (int px = 0; px < kSceneW; ++px) {
            // 2x2 supersampling softens the hill outlines and the sun.
            float r = 0, g = 0, b = 0;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    Rgb c = sample(px + 0.25f + sx * 0.5f, py + 0.25f + sy * 0.5f);
                    r += c.r, g += c.g, b += c.b;
                }
            }
            auto to8 = [](float v) { return static_cast<uint32_t>(std::clamp(v * 63.75f + 0.5f, 0.0f, 255.0f)); };
            g_scene[py * kSceneW + px] = 0xFF000000u | (to8(b / 4.0f) << 16) | (to8(g / 4.0f) << 8) | to8(r / 4.0f);
        }
    }
    g_scene_ready = true;
    return g_scene;
}

} // namespace hl
