// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#include <algorithm>
#include <cmath>

#include "gfx/icons.h"
#include "gfx/theme.h"

namespace hl {

namespace {

constexpr int kMaxIconSize = 48;
constexpr int kIconCacheEntries = 32;

struct IconCacheEntry {
    IconMask mask; // `data` points to this entry's own storage
    Icon icon;
    bool used;
    uint8_t data[kMaxIconSize * kMaxIconSize];
};

IconCacheEntry g_icon_cache[kIconCacheEntries];

// Signed distance helpers in a coordinate system where the icon spans [-1, 1] on both axes.
float sd_circle(float x, float y, float cx, float cy, float r) {
    return std::hypot(x - cx, y - cy) - r;
}

float sd_segment(float x, float y, float ax, float ay, float bx, float by, float r) {
    float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
    float h = std::clamp((px * dx + py * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    return std::hypot(px - dx * h, py - dy * h) - r;
}

// Negative inside the shape. Each icon is built from unions (min) and
// differences (max with the negated shape).
float icon_sdf(Icon icon, float x, float y) {
    switch (icon) {
        default:
        case Icon::Sun: {
            float d = sd_circle(x, y, 0, 0, 0.46f);
            for (int i = 0; i < 8; ++i) {
                float angle = i * 0.7853981634f; // 45 degrees
                d = std::min(d, sd_segment(x, y, std::cos(angle) * 0.68f, std::sin(angle) * 0.68f,
                    std::cos(angle) * 0.98f, std::sin(angle) * 0.98f, 0.085f));
            }
            return d;
        }
        case Icon::Moon:
            return std::max(sd_circle(x, y, -0.1f, 0.05f, 0.78f), -sd_circle(x, y, 0.42f, -0.22f, 0.64f));
        case Icon::Dusk:
        case Icon::Dawn: {
            float horizon = 0.34f;
            float d = std::max(sd_circle(x, y, 0, horizon, 0.46f), y - horizon);
            d = std::min(d, sd_segment(x, y, -1.0f, horizon + 0.02f, 1.0f, horizon + 0.02f, 0.09f));
            float tip = icon == Icon::Dusk ? -0.30f : -0.58f, base = icon == Icon::Dusk ? -0.60f : -0.30f;
            d = std::min(d, sd_segment(x, y, -0.24f, base, 0, tip, 0.09f));
            d = std::min(d, sd_segment(x, y, 0, tip, 0.24f, base, 0.09f));
            return d;
        }
        case Icon::Sliders: {
            float d = sd_segment(x, y, -1.0f, -0.62f, 1.0f, -0.62f, 0.09f);
            d = std::min(d, sd_segment(x, y, -1.0f, 0.0f, 1.0f, 0.0f, 0.09f));
            d = std::min(d, sd_segment(x, y, -1.0f, 0.62f, 1.0f, 0.62f, 0.09f));
            d = std::min(d, sd_circle(x, y, -0.42f, -0.62f, 0.25f));
            d = std::min(d, sd_circle(x, y, 0.40f, 0.0f, 0.25f));
            d = std::min(d, sd_circle(x, y, -0.18f, 0.62f, 0.25f));
            return d;
        }
        case Icon::Clock: {
            float d = std::max(sd_circle(x, y, 0, 0, 0.88f), -sd_circle(x, y, 0, 0, 0.68f));
            d = std::min(d, sd_segment(x, y, 0, 0.08f, 0, -0.52f, 0.10f));
            d = std::min(d, sd_segment(x, y, 0, 0.08f, 0.40f, 0.30f, 0.10f));
            return d;
        }
        case Icon::Info: {
            float d = std::max(sd_circle(x, y, 0, 0, 0.88f), -sd_circle(x, y, 0, 0, 0.68f));
            d = std::min(d, sd_circle(x, y, 0, -0.46f, 0.16f));
            d = std::min(d, sd_segment(x, y, 0, -0.12f, 0, 0.52f, 0.16f));
            return d;
        }
        case Icon::Check:
            return std::min(sd_segment(x, y, -0.78f, 0.02f, -0.22f, 0.56f, 0.19f), sd_segment(x, y, -0.22f, 0.56f, 0.80f, -0.56f, 0.19f));
        case Icon::ChevronLeft:
            return std::min(sd_segment(x, y, 0.34f, -0.72f, -0.38f, 0.0f, 0.18f), sd_segment(x, y, -0.38f, 0.0f, 0.34f, 0.72f, 0.18f));
        case Icon::ChevronRight:
            return std::min(sd_segment(x, y, -0.34f, -0.72f, 0.38f, 0.0f, 0.18f), sd_segment(x, y, 0.38f, 0.0f, -0.34f, 0.72f, 0.18f));
        case Icon::ChevronUp:
            return std::min(sd_segment(x, y, -0.72f, 0.28f, 0.0f, -0.38f, 0.18f), sd_segment(x, y, 0.0f, -0.38f, 0.72f, 0.28f, 0.18f));
        case Icon::ChevronDown:
            return std::min(sd_segment(x, y, -0.72f, -0.28f, 0.0f, 0.38f, 0.18f), sd_segment(x, y, 0.0f, 0.38f, 0.72f, -0.28f, 0.18f));
        case Icon::Power: {
            // Ring (x^2 + y^2 = 1) broken at the top, plus a vertical bar through the gap.
            float r = std::hypot(x, y + 0.08f);
            float angle = std::atan2(x, -(y + 0.08f)); // 0 at the top, growing clockwise
            float ring = std::max(std::fabs(r - 0.76f) - 0.10f, 0.34f - std::fabs(angle));
            return std::min(ring, sd_segment(x, y, 0, -0.94f, 0, -0.12f, 0.11f));
        }
        case Icon::Eye: {
            float outer = std::max(sd_circle(x, y, 0, -1.02f, 1.25f), sd_circle(x, y, 0, 1.02f, 1.25f));
            float inner = std::max(sd_circle(x, y, 0, -0.86f, 1.06f), sd_circle(x, y, 0, 0.86f, 1.06f));
            return std::min(std::max(outer, -inner), sd_circle(x, y, 0, 0, 0.24f));
        }
        case Icon::Flame: {
            float d = sd_circle(x, y, -0.02f, 0.36f, 0.54f);
            d = std::min(d, sd_circle(x, y, 0.0f, -0.02f, 0.40f));
            d = std::min(d, sd_segment(x, y, 0.02f, -0.10f, 0.20f, -0.80f, 0.11f));
            // The notch that makes the shape read as a flame rather than a drop.
            return std::max(d, -sd_circle(x, y, -0.50f, -0.24f, 0.34f));
        }
    }
}

} // namespace

const IconMask &icon_mask(Icon icon, int size) {
    size = std::clamp(size, 1, kMaxIconSize);
    for (auto &entry : g_icon_cache)
        if (entry.used && entry.icon == icon && entry.mask.size == size)
            return entry.mask;

    for (auto &entry : g_icon_cache) {
        if (entry.used)
            continue;
        entry.icon = icon, entry.mask.size = size, entry.mask.data = entry.data, entry.used = true;
        constexpr int kSamples = 4; // Per axis, per pixel
        float scale = 2.0f / static_cast<float>(size * kSamples);
        for (int py = 0; py < size; ++py) {
            for (int px = 0; px < size; ++px) {
                int inside = 0;
                for (int sy = 0; sy < kSamples; ++sy) {
                    for (int sx = 0; sx < kSamples; ++sx) {
                        float x = (px * kSamples + sx + 0.5f) * scale - 1.0f, y = (py * kSamples + sy + 0.5f) * scale - 1.0f;
                        inside += icon_sdf(icon, x, y) <= 0.0f;
                    }
                }
                entry.data[py * size + px] = static_cast<uint8_t>(inside * 255 / (kSamples * kSamples));
            }
        }
        return entry.mask;
    }

    // The cache holds every distinct icon at every size the app uses; this is only a guard.
    static IconMask empty = {1, g_icon_cache[0].data};
    g_icon_cache[0].data[0] = 0;
    return empty;
}

void draw_icon(Canvas &canvas, Icon icon, int size, int x, int y, Color color) {
    const IconMask &mask = icon_mask(icon, size);
    canvas.blit_mask(x, y, mask.size, mask.size, mask.data, color);
}

void draw_logo_tile(Canvas &canvas, int size, int x, int y) {
    canvas.fill_round_rect(x, y, size, size, size * 0.27f, theme::accent);
    draw_icon(canvas, Icon::Flame, (size * 5) / 8, x + size / 8, y + size / 8, theme::on_accent);
}

} // namespace hl
