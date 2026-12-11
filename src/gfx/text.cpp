// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#include <cstdarg>
#include <cstdio>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "font_data.h"

namespace hl {

static const HlGlyph *find_glyph(const Font &font, char ch) {
    unsigned char c = static_cast<unsigned char>(ch);
    if (c < font.first || c >= font.first + font.count) {
        c = '?';
        if (c < font.first || c >= font.first + font.count)
            c = font.first; // Faces with a reduced character set start at a sensible fallback
    }
    return &font.glyphs[c - font.first];
}

int ascent(const Font &font) {
    return font.ascent;
}

int line_height(const Font &font) {
    return font.ascent + font.descent;
}

int text_width(const Font &font, const char *text) {
    int width = 0;
    if (!text)
        return width;
    for (; *text; ++text)
        width += find_glyph(font, *text)->adv;
    return width;
}

int text_width(const Font &font, const char *begin, const char *end) {
    int width = 0;
    if (!begin)
        return width;
    for (const char *p = begin; p < end; ++p)
        width += find_glyph(font, *p)->adv;
    return width;
}

int draw_text_clipped(Canvas &canvas, const Font &font, const char *text, int x, int y, int clip_right, Color color) {
    if (!text || color.a == 0)
        return x;
    Canvas::ClipSave save = canvas.clip_save();
    canvas.clip_to(x, y, clip_right - x, line_height(font) + 2);
    int baseline = y + font.ascent, pen = x;
    for (; *text; ++text) {
        const HlGlyph &glyph = *find_glyph(font, *text);
        if (glyph.w && glyph.h)
            canvas.blit_mask(pen + glyph.x0, baseline + glyph.y0, glyph.w, glyph.h, font.data + glyph.off, color);
        pen += glyph.adv;
    }
    canvas.clip_restore(save);
    return pen;
}

void draw_text(Canvas &canvas, const Font &font, const char *text, int x, int y, Color color, Align align) {
    if (!text)
        return;
    if (align == Align::Center)
        x -= text_width(font, text) / 2;
    else if (align == Align::Right)
        x -= text_width(font, text);
    draw_text_clipped(canvas, font, text, x, y, canvas.cx1, color);
}

void draw_textf(Canvas &canvas, const Font &font, char *buf, size_t buf_size, int x, int y, Color color,
                Align align, const char *fmt, ...) {
    if (!buf || buf_size == 0 || !fmt)
        return;
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, buf_size, fmt, args);
    va_end(args);
    buf[buf_size - 1] = '\0';
    draw_text(canvas, font, buf, x, y, color, align);
}

} // namespace hl
