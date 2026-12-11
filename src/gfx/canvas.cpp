// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#include <algorithm>
#include <cmath>

#include "gfx/canvas.h"

namespace hl {

namespace {

constexpr int kMaxAlpha = 255 * 255; // Coverage times alpha

// Blends `c` over an opaque `dst` with 8-bit coverage.
inline uint32_t blend_px(uint32_t dst, Color c, int cov) {
    if (cov <= 0)
        return dst;
    if (cov >= 255 && c.a == 255)
        return pack_rgba(c);
    int a = cov * c.a, ia = kMaxAlpha - a;
    int r = (c.r * a + static_cast<int>(dst & 0xFF) * ia + kMaxAlpha / 2) / kMaxAlpha;
    int g = (c.g * a + static_cast<int>((dst >> 8) & 0xFF) * ia + kMaxAlpha / 2) / kMaxAlpha;
    int b = (c.b * a + static_cast<int>((dst >> 16) & 0xFF) * ia + kMaxAlpha / 2) / kMaxAlpha;
    return 0xFF000000u | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(r);
}

// Signed distance from a point to a rounded rectangle centered on the origin
// with half extents (hw, hh) and corner radius r. `ax` and `ay` are the
// point's absolute offsets from the center.
inline float sd_rounded_box(float ax, float ay, float hw, float hh, float r) {
    float qx = ax - (hw - r), qy = ay - (hh - r);
    if (qx <= 0.0f && qy <= 0.0f)
        return std::max(qx, qy) - r;
    float px = std::max(qx, 0.0f), py = std::max(qy, 0.0f);
    return std::sqrt(px * px + py * py) - r;
}

inline float sd_circle(float ax, float ay, float r) {
    return std::sqrt(ax * ax + ay * ay) - r;
}

// Converts a signed distance to 8-bit coverage with one-pixel antialiasing.
inline int coverage(float distance) {
    float cov = 0.5f - distance;
    return cov <= 0.0f ? 0 : (cov >= 1.0f ? 255 : static_cast<int>(cov * 255.0f + 0.5f));
}

// Draws one scanline of a rounded rectangle centered on (cx, cy): partial
// coverage around `left` and `right` (the outer x extents), solid between.
// Every span stays inside [x0, x1): a shape running off the right edge of the
// surface must never write into the next scanline.
void rounded_row(uint32_t *row, int x0, int x1, float left, float right,
                 float ay, float hw, float hh, float radius, Color c) {
    auto span = [x0, x1](float edge, int slack) {
        return std::clamp(static_cast<int>(edge) + slack, x0, x1);
    };
    int l0 = span(std::floor(left), -1), l1 = span(std::ceil(left), 1),
        r0 = span(std::floor(right), -1), r1 = span(std::ceil(right), 1);
    l1 = std::max(l1, l0), r0 = std::clamp(r0, l1, x1), r1 = std::max(r1, r0);
    float cx = (left + right) * 0.5f;
    auto partial = [&](int pxi) {
        int cov = coverage(sd_rounded_box(std::fabs(pxi + 0.5f - cx), ay, hw, hh, radius));
        if (cov > 0)
            row[pxi] = blend_px(row[pxi], c, cov);
    };
    for (int pxi = l0; pxi < l1; ++pxi)
        partial(pxi);
    for (int pxi = l1; pxi < r0; ++pxi)
        row[pxi] = blend_px(row[pxi], c, 255);
    for (int pxi = r0; pxi < r1; ++pxi)
        partial(pxi);
}

} // namespace

void Canvas::reset(uint32_t *pixels, int width, int height, int stride_px) {
    px = pixels, w = width, h = height, stride = stride_px;
    cx0 = 0, cy0 = 0, cx1 = width, cy1 = height;
}

void Canvas::clip_to(int x, int y, int width, int height) {
    cx0 = std::max(cx0, x), cy0 = std::max(cy0, y);
    cx1 = std::min(cx1, x + width), cy1 = std::min(cy1, y + height);
}

bool Canvas::intersect(int &x, int &y, int &width, int &height) const {
    int x1 = std::min(x + width, cx1), y1 = std::min(y + height, cy1);
    x = std::max(x, cx0), y = std::max(y, cy0);
    width = x1 - x, height = y1 - y;
    return width > 0 && height > 0;
}

void Canvas::fill(Color c) {
    fill_rect(0, 0, w, h, c);
}

void Canvas::fill_rect(int x, int y, int width, int height, Color c) {
    if (!px || !intersect(x, y, width, height))
        return;
    uint32_t value = pack_rgba(c);
    bool opaque = c.a == 255;
    for (int py = y; py < y + height; ++py) {
        uint32_t *row = px + static_cast<std::size_t>(py) * stride + x;
        if (opaque) {
            for (int i = 0; i < width; ++i)
                row[i] = value;
        } else {
            for (int i = 0; i < width; ++i)
                row[i] = blend_px(row[i], c, 255);
        }
    }
}

void Canvas::fill_rect_vgradient(int x, int y, int width, int height, Color top, Color bottom) {
    if (!px || !intersect(x, y, width, height))
        return;
    for (int py = y; py < y + height; ++py) {
        float t = height > 1 ? static_cast<float>(py - y) / static_cast<float>(height - 1) : 0.0f;
        Color c = Color::lerp(top, bottom, t);
        uint32_t *row = px + static_cast<std::size_t>(py) * stride + x;
        if (c.a == 255) {
            uint32_t value = pack_rgba(c);
            for (int i = 0; i < width; ++i)
                row[i] = value;
        } else {
            for (int i = 0; i < width; ++i)
                row[i] = blend_px(row[i], c, 255);
        }
    }
}

void Canvas::fill_rect_hstops(int x, int y, int width, int height, const Color *stops, int stop_count) {
    if (!px || !stops || stop_count <= 0 || width <= 0 || !intersect(x, y, width, height))
        return;
    static Color colors[1280];
    int count = std::min(width, 1280);
    for (int i = 0; i < count; ++i) {
        if (stop_count == 1) {
            colors[i] = stops[0];
            continue;
        }
        float pos = static_cast<float>(i) / static_cast<float>(std::max(width - 1, 1)) * static_cast<float>(stop_count - 1);
        int index = std::min(static_cast<int>(pos), stop_count - 2);
        colors[i] = Color::lerp(stops[index], stops[index + 1], pos - static_cast<float>(index));
    }
    for (int py = y; py < y + height; ++py) {
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        for (int i = 0; i < width; ++i) {
            Color c = colors[i];
            row[x + i] = c.a == 255 ? pack_rgba(c) : blend_px(row[x + i], c, 255);
        }
    }
}

void Canvas::fill_round_rect(int x, int y, int width, int height, float radius, Color c) {
    if (!px || width <= 0 || height <= 0)
        return;
    radius = std::clamp(radius, 0.0f, std::min(width, height) * 0.5f);
    if (radius <= 0.0f) {
        fill_rect(x, y, width, height, c);
        return;
    }

    int ix = x, iy = y, iw = width, ih = height;
    if (!intersect(ix, iy, iw, ih))
        return;

    float cx = x + width * 0.5f, cy = y + height * 0.5f, hw = width * 0.5f, hh = height * 0.5f;
    for (int py = iy; py < iy + ih; ++py) {
        float ay = std::fabs(py + 0.5f - cy);
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        float reach;
        if (ay <= hh - radius) {
            reach = hw; // Straight side
        } else {
            float dy = ay - (hh - radius);
            float arc = radius * radius - dy * dy;
            if (arc <= 0.0f)
                continue;
            reach = (hw - radius) + std::sqrt(arc); // Corner
        }
        rounded_row(row, ix, ix + iw, cx - reach, cx + reach, ay, hw, hh, radius, c);
    }
}

void Canvas::stroke_round_rect(int x, int y, int width, int height, float radius, Color c, int thickness) {
    if (!px || width <= 0 || height <= 0 || thickness <= 0)
        return;
    if (thickness * 2 >= std::min(width, height)) {
        fill_round_rect(x, y, width, height, radius, c);
        return;
    }
    radius = std::clamp(radius, 0.0f, std::min(width, height) * 0.5f);

    // The four straight bands, then the corner arcs between them.
    int r = static_cast<int>(radius);
    fill_rect(x + r, y, width - 2 * r, thickness, c);
    fill_rect(x + r, y + height - thickness, width - 2 * r, thickness, c);
    fill_rect(x, y + r, thickness, height - 2 * r, c);
    fill_rect(x + width - thickness, y + r, thickness, height - 2 * r, c);
    if (radius <= 0.0f)
        return;

    float cx = x + width * 0.5f, cy = y + height * 0.5f, hw = width * 0.5f, hh = height * 0.5f;
    float inner_hw = (width - 2 * thickness) * 0.5f, inner_hh = (height - 2 * thickness) * 0.5f;
    float inner_r = std::max(radius - thickness, 0.0f);

    for (int py = std::max(y, cy0); py < std::min(y + height, cy1); ++py) {
        float ay = std::fabs(py + 0.5f - cy);
        if (ay <= hh - radius)
            continue; // Only the side bands reach this row
        float dy = ay - (hh - radius);
        float arc = radius * radius - dy * dy;
        if (arc <= 0.0f)
            continue;
        float edge = (hw - radius) + std::sqrt(arc);
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        // The corner arcs lie between the inner straight zone and the outer edge.
        int spans[2][2] = {
            { static_cast<int>(std::floor(cx - edge)) - 1, static_cast<int>(std::ceil(cx - (hw - radius))) + 1 },
            { static_cast<int>(std::floor(cx + (hw - radius))) - 1, static_cast<int>(std::ceil(cx + edge)) + 1 },
        };
        for (auto &span : spans) {
            int from = std::max(span[0], cx0), to = std::min(span[1], cx1);
            for (int pxi = from; pxi < to; ++pxi) {
                float ax = std::fabs(pxi + 0.5f - cx);
                int cov = coverage(sd_rounded_box(ax, ay, hw, hh, radius)) -
                          coverage(sd_rounded_box(ax, ay, inner_hw, inner_hh, inner_r));
                if (cov > 0)
                    row[pxi] = blend_px(row[pxi], c, cov);
            }
        }
    }
}

void Canvas::fill_circle(int cx, int cy, float radius, Color c) {
    fill_ring(cx, cy, radius, 0.0f, c);
}

void Canvas::fill_ring(int cx, int cy, float outer_radius, float inner_radius, Color c) {
    if (!px || outer_radius <= 0.0f || inner_radius >= outer_radius)
        return;
    int x = static_cast<int>(std::floor(static_cast<float>(cx) - outer_radius)) - 1,
        y = static_cast<int>(std::floor(static_cast<float>(cy) - outer_radius)) - 1,
        size = static_cast<int>(std::ceil(outer_radius * 2.0f)) + 3;
    int w0 = size, h0 = size;
    if (!intersect(x, y, w0, h0))
        return;
    bool hollow = inner_radius > 0.0f;
    for (int py = y; py < y + h0; ++py) {
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        float ay = py + 0.5f - cy;
        for (int pxi = x; pxi < x + w0; ++pxi) {
            float ax = pxi + 0.5f - cx;
            int cov = coverage(sd_circle(ax, ay, outer_radius));
            if (hollow)
                cov -= coverage(sd_circle(ax, ay, inner_radius));
            if (cov > 0)
                row[pxi] = blend_px(row[pxi], c, cov);
        }
    }
}

void Canvas::fill_radial(int cx, int cy, float radius, Color c) {
    if (!px || radius <= 0.0f || c.a == 0)
        return;
    int x = static_cast<int>(static_cast<float>(cx) - radius), y = static_cast<int>(static_cast<float>(cy) - radius),
        size = static_cast<int>(radius * 2.0f) + 2;
    int w0 = size, h0 = size;
    if (!intersect(x, y, w0, h0))
        return;
    float ir = 1.0f / radius;
    Color soft = c.with_alpha(static_cast<uint8_t>(c.a));
    for (int py = y; py < y + h0; ++py) {
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        float ay = (py + 0.5f - cy) * ir;
        for (int pxi = x; pxi < x + w0; ++pxi) {
            float ax = (pxi + 0.5f - cx) * ir;
            float d = std::sqrt(ax * ax + ay * ay);
            if (d >= 1.0f)
                continue;
            float fall = 1.0f - d;
            int cov = static_cast<int>(fall * fall * 255.0f);
            row[pxi] = blend_px(row[pxi], soft, cov);
        }
    }
}

void Canvas::blit_mask(int x, int y, int width, int height, const uint8_t *mask, Color c) {
    if (!px || !mask || width <= 0 || height <= 0)
        return;
    int sx = x, sy = y, sw = width, sh = height;
    if (!intersect(sx, sy, sw, sh))
        return;
    for (int py = sy; py < sy + sh; ++py) {
        const uint8_t *src = mask + static_cast<std::size_t>(py - y) * width + (sx - x);
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        for (int i = 0; i < sw; ++i)
            row[sx + i] = blend_px(row[sx + i], c, src[i]);
    }
}

void Canvas::blit_mask_scaled(int x, int y, int width, int height, const uint8_t *mask, int mask_w, int mask_h, Color c) {
    if (!px || !mask || width <= 0 || height <= 0 || mask_w <= 0 || mask_h <= 0)
        return;
    int sx = x, sy = y, sw = width, sh = height;
    if (!intersect(sx, sy, sw, sh))
        return;
    float scale_x = static_cast<float>(mask_w) / width, scale_y = static_cast<float>(mask_h) / height;
    for (int py = sy; py < sy + sh; ++py) {
        float fy = std::clamp((py - y + 0.5f) * scale_y - 0.5f, 0.0f, static_cast<float>(mask_h - 1));
        int y0 = static_cast<int>(fy), y1 = std::min(y0 + 1, mask_h - 1);
        float ty = fy - static_cast<float>(y0);
        const uint8_t *src0 = mask + static_cast<std::size_t>(y0) * mask_w, *src1 = mask + static_cast<std::size_t>(y1) * mask_w;
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        for (int i = 0; i < sw; ++i) {
            float fx = std::clamp((sx + i - x + 0.5f) * scale_x - 0.5f, 0.0f, static_cast<float>(mask_w - 1));
            int x0 = static_cast<int>(fx), x1 = std::min(x0 + 1, mask_w - 1);
            float tx = fx - static_cast<float>(x0);
            float top = src0[x0] + (src0[x1] - src0[x0]) * tx, bottom = src1[x0] + (src1[x1] - src1[x0]) * tx;
            row[sx + i] = blend_px(row[sx + i], c, static_cast<int>(top + (bottom - top) * ty + 0.5f));
        }
    }
}

void Canvas::blit_rgba(int x, int y, int width, int height, const uint32_t *src, int src_stride) {
    if (!px || !src || width <= 0 || height <= 0)
        return;
    int sx = x, sy = y, sw = width, sh = height;
    if (!intersect(sx, sy, sw, sh))
        return;
    for (int py = sy; py < sy + sh; ++py) {
        const uint32_t *from = src + static_cast<std::size_t>(py - y) * src_stride + (sx - x);
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        for (int i = 0; i < sw; ++i)
            row[sx + i] = from[i] | 0xFF000000u;
    }
}

void Canvas::blit_rgba_rounded(int x, int y, int width, int height, const uint32_t *src, int src_stride, float radius) {
    if (!px || !src || width <= 0 || height <= 0)
        return;
    radius = std::clamp(radius, 0.0f, std::min(width, height) * 0.5f);
    if (radius <= 0.0f) {
        blit_rgba(x, y, width, height, src, src_stride);
        return;
    }
    int sx = x, sy = y, sw = width, sh = height;
    if (!intersect(sx, sy, sw, sh))
        return;
    float cx = x + width * 0.5f, cy = y + height * 0.5f, hw = width * 0.5f, hh = height * 0.5f;
    for (int py = sy; py < sy + sh; ++py) {
        float ay = std::fabs(py + 0.5f - cy);
        uint32_t *row = px + static_cast<std::size_t>(py) * stride;
        const uint32_t *from = src + static_cast<std::size_t>(py - y) * src_stride;
        for (int pxi = sx; pxi < sx + sw; ++pxi) {
            int cov = coverage(sd_rounded_box(std::fabs(pxi + 0.5f - cx), ay, hw, hh, radius));
            if (cov <= 0)
                continue;
            uint32_t s = from[pxi - x];
            if (cov >= 255) {
                row[pxi] = s | 0xFF000000u;
            } else {
                row[pxi] = blend_px(row[pxi], Color(static_cast<uint8_t>(s), static_cast<uint8_t>(s >> 8),
                    static_cast<uint8_t>(s >> 16)), cov);
            }
        }
    }
}

} // namespace hl
