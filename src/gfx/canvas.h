// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#pragma once

#include <cstddef>
#include <cstdint>

namespace hl {

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;

    constexpr bool contains(float px, float py) const {
        return px >= static_cast<float>(x) && py >= static_cast<float>(y) &&
               px < static_cast<float>(x + w) && py < static_cast<float>(y + h);
    }
    constexpr int right() const { return x + w; }
    constexpr int bottom() const { return y + h; }
    constexpr Rect inset(int amount) const { return Rect{x + amount, y + amount, w - 2 * amount, h - 2 * amount}; }
};

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;

    constexpr Color() = default;
    constexpr Color(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255)
        : r(red), g(green), b(blue), a(alpha) {}

    static constexpr Color hex(uint32_t rgb, uint8_t alpha = 255) {
        return Color(static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb), alpha);
    }

    constexpr Color with_alpha(uint8_t alpha) const { return Color(r, g, b, alpha); }

    // Linear interpolation in sRGB, for gradients and fades.
    static constexpr Color lerp(Color x, Color y, float t) {
        auto mix = [t](uint8_t a, uint8_t b) {
            return static_cast<uint8_t>(a + (static_cast<int>(b) - static_cast<int>(a)) * t + 0.5f);
        };
        return Color(mix(x.r, y.r), mix(x.g, y.g), mix(x.b, y.b), mix(x.a, y.a));
    }

    // This color over an opaque background.
    constexpr Color over(Color bg) const {
        auto mix = [this](uint8_t fg, uint8_t under) {
            return static_cast<uint8_t>((static_cast<int>(fg) * a + static_cast<int>(under) * (255 - a) + 127) / 255);
        };
        return Color(mix(r, bg.r), mix(g, bg.g), mix(b, bg.b));
    }
};

// A 32-bit pixel as libnx's PIXEL_FORMAT_RGBA_8888 stores it: R in the low byte.
static inline constexpr uint32_t pack_rgba(Color c) {
    return 0xFF000000u | (static_cast<uint32_t>(c.b) << 16) | (static_cast<uint32_t>(c.g) << 8) | static_cast<uint32_t>(c.r);
}

// A software drawing surface with a rectangular clip region.
struct Canvas {
    uint32_t *px = nullptr;
    int w = 0, h = 0, stride = 0; // Stride in pixels
    int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;

    void reset(uint32_t *pixels, int width, int height, int stride_px);

    struct ClipSave { int x0, y0, x1, y1; };
    ClipSave clip_save() const { return ClipSave{cx0, cy0, cx1, cy1}; }
    void clip_restore(const ClipSave &save) { cx0 = save.x0, cy0 = save.y0, cx1 = save.x1, cy1 = save.y1; }
    void clip_to(int x, int y, int width, int height);

    // Clips a rectangle to the clip region; false when nothing is left.
    bool intersect(int &x, int &y, int &width, int &height) const;

    void fill(Color c);
    void fill_rect(int x, int y, int w, int h, Color c);
    void fill_rect_vgradient(int x, int y, int w, int h, Color top, Color bottom);
    // Horizontal gradient through evenly spaced color stops.
    void fill_rect_hstops(int x, int y, int w, int h, const Color *stops, int stop_count);
    void fill_round_rect(int x, int y, int w, int h, float radius, Color c);
    void stroke_round_rect(int x, int y, int w, int h, float radius, Color c, int thickness);
    void fill_circle(int cx, int cy, float radius, Color c);
    void fill_ring(int cx, int cy, float outer_radius, float inner_radius, Color c);
    // Radial glow: `c` at the center, fading to transparent at `radius`.
    void fill_radial(int cx, int cy, float radius, Color c);

    void blit_mask(int x, int y, int w, int h, const uint8_t *mask, Color c);
    // Draws an 8-bit alpha mask scaled to (w, h) with bilinear filtering.
    void blit_mask_scaled(int x, int y, int w, int h, const uint8_t *mask, int mask_w, int mask_h, Color c);
    // Opaque copy of an RGBA image.
    void blit_rgba(int x, int y, int w, int h, const uint32_t *src, int src_stride);
    // Rounded, opaque copy of an RGBA image.
    void blit_rgba_rounded(int x, int y, int w, int h, const uint32_t *src, int src_stride, float radius);
};

} // namespace hl
