// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// Immediate-mode widgets with gamepad focus and touch. Call begin(), draw the
// widgets (which registers them), then end(). Input is applied in begin()
// against the widget layout of the previous frame.
#pragma once

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "ui/input.h"

namespace hl {

enum class WidgetKind : uint8_t { Button, Toggle, Chips, Slider };

class Ui {
public:
    Ui(Canvas &canvas, const Input &input);

    void begin();
    void end();

    // Clickable container. Returns true when focused. `selected` adds an
    // accent border, `strong` a brighter fill.
    // A card that is not a widget.
    void panel(Rect rect, bool strong = false) const;
    bool card(int id, Rect rect, bool selected = false, bool strong = false);
    // Registers a focusable button the caller draws itself. Returns true when focused.
    bool hotspot(int id, Rect rect);
    bool button(int id, Rect rect, const char *label, bool primary = false);
    bool toggle(int id, Rect rect, bool &value);
    // Drawn as a track with a knob; labels are the caller's job. `stops`, when
    // given, colors the track left to right.
    bool slider(int id, Rect rect, float &value, float min, float max, float step,
                const Color *stops = nullptr, int stop_count = 0);
    // A row of pills; `selected` is the chosen index, `padding` the space on
    // either side of each label (36 by default, 18 for compact rows).
    bool chips(int id, Rect rect, const char *const *labels, int count, int &selected, int padding = 36);
    // The pill for `index` within a chips widget.
    static Rect chip_rect(Rect rect, const char *const *labels, int count, int index, int padding = 36);
    // Total width of the pills in a chips widget.
    static int chips_width(const char *const *labels, int count, int padding = 36);

    bool clicked(int id) const { return clicked_id_ == id; }
    // The widget that changed a value this frame, or -1.
    int changed_id() const { return changed_id_; }
    // True when this frame's input did something visible: changed a value,
    // clicked, or moved the focus. The frame then has to be redrawn.
    bool interacted() const { return changed || clicked_id_ >= 0 || focus_moved_; }
    bool focus_moved() const { return focus_moved_; }
    int focus_id() const { return focus_id_; }
    // True when a point lies on a widget of the frame already on screen.
    bool hit_test(float x, float y) const;
    bool has_focus(int id) const { return focus_id_ == id; }
    void set_focus(int id) { focus_id_ = id; }
    // Forgets the previous frame's widgets. Call when the screen changes or a
    // bound value changes identity, so input never reaches a stale widget.
    void reset();
    bool changed = false; // A widget changed a value this frame

    // A rounded "key cap" followed by a label, for the footer hints.
    void hint(int x, int y, const char *key, const char *label, Color key_color) const;

private:
    enum : int { kMaxWidgets = 96 };

    struct Widget {
        int id;
        WidgetKind kind;
        Rect rect;
        float *fvalue = nullptr;
        bool *bvalue = nullptr;
        int *ivalue = nullptr;
        float min = 0.0f, max = 1.0f, step = 0.0f;
        int count = 0;
        int padding = 36;
        const char *const *labels = nullptr;
    };

    void add(const Widget &widget);
    const Widget *find(const Widget *list, int count, int id) const;
    void press(const Widget &widget);
    void nudge(const Widget &widget, int direction);
    void set_slider(const Widget &widget, float x);
    void move_focus(uint32_t direction);
    uint32_t repeated_directions();
    void focus_ring(Rect rect, float radius) const;

    Canvas &canvas_;
    const Input &in_;
    Widget prev_[kMaxWidgets];
    int prev_count_ = 0;
    Widget cur_[kMaxWidgets];
    int cur_count_ = 0;
    int focus_id_ = -1, clicked_id_ = -1, changed_id_ = -1, touch_target_ = -1;
    bool focus_moved_ = false;
    uint32_t repeat_held_ = 0, repeat_next_ms_ = 0;
};

} // namespace hl
