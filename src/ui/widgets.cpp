// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "gfx/theme.h"
#include "ui/widgets.h"

namespace hl {

namespace {

constexpr uint32_t kDirections = kBtnUp | kBtnDown | kBtnLeft | kBtnRight;
constexpr uint32_t kRepeatDelayMs = 380, kRepeatIntervalMs = 75;

} // namespace

Ui::Ui(Canvas &canvas, const Input &input) : canvas_(canvas), in_(input) {}

void Ui::add(const Widget &widget) {
    if (cur_count_ < kMaxWidgets)
        cur_[cur_count_++] = widget;
}

const Ui::Widget *Ui::find(const Widget *list, int count, int id) const {
    for (int i = 0; i < count; ++i)
        if (list[i].id == id)
            return &list[i];
    return nullptr;
}

void Ui::set_slider(const Widget &widget, float x) {
    float inner_w = static_cast<float>(std::max(widget.rect.w - 1, 1));
    float t = std::clamp((x - static_cast<float>(widget.rect.x)) / inner_w, 0.0f, 1.0f);
    float value = widget.min + (widget.max - widget.min) * t;
    if (widget.step > 0.0f)
        value = std::round(value / widget.step) * widget.step;
    *widget.fvalue = std::clamp(value, widget.min, widget.max);
    changed = true, changed_id_ = widget.id;
}

void Ui::nudge(const Widget &widget, int direction) {
    switch (widget.kind) {
        case WidgetKind::Chips: {
            int value = *widget.ivalue + direction;
            // Chips wrap around, so a row is usable without leaving it.
            *widget.ivalue = (value % widget.count + widget.count) % widget.count;
            break;
        }
        case WidgetKind::Slider: {
            float step = widget.step > 0.0f ? widget.step : (widget.max - widget.min) / 100.0f;
            *widget.fvalue = std::clamp(*widget.fvalue + step * static_cast<float>(direction), widget.min, widget.max);
            break;
        }
        default:
            break;
    }
    changed = true, changed_id_ = widget.id;
}

void Ui::press(const Widget &widget) {
    switch (widget.kind) {
        case WidgetKind::Toggle:
            *widget.bvalue = !*widget.bvalue;
            changed = true, changed_id_ = widget.id;
            break;
        case WidgetKind::Chips:
            for (int i = 0; i < widget.count; ++i) {
                if (chip_rect(widget.rect, widget.labels, widget.count, i, widget.padding).contains(in_.touch_x, in_.touch_y)) {
                    *widget.ivalue = i;
                    changed = true, changed_id_ = widget.id;
                    break;
                }
            }
            break;
        case WidgetKind::Slider:
            set_slider(widget, in_.touch_x);
            break;
        default:
            break; // Buttons act on release
    }
}

uint32_t Ui::repeated_directions() {
    uint32_t held = in_.held & kDirections;
    uint32_t fired = in_.pressed & kDirections;
    if (held != repeat_held_) {
        // A new press, or a release: restart the repeat timer.
        repeat_held_ = held;
        repeat_next_ms_ = in_.now_ms + kRepeatDelayMs;
        return fired;
    }
    if (held && in_.now_ms >= repeat_next_ms_) {
        repeat_next_ms_ = in_.now_ms + kRepeatIntervalMs;
        uint32_t lowest = held & (~held + 1u);
        return fired ? fired : lowest;
    }
    return fired;
}

void Ui::move_focus(uint32_t direction) {
    float fx = 0.0f, fy = 0.0f;
    const Widget *current = find(prev_, prev_count_, focus_id_);
    if (current) {
        fx = current->rect.x + current->rect.w * 0.5f, fy = current->rect.y + current->rect.h * 0.5f;
    }

    const Widget *best = nullptr;
    float best_score = 0.0f;
    for (int i = 0; i < prev_count_; ++i) {
        const Widget &candidate = prev_[i];
        if (current && candidate.id == current->id)
            continue;
        float cx = candidate.rect.x + candidate.rect.w * 0.5f, cy = candidate.rect.y + candidate.rect.h * 0.5f;
        float along = 0.0f, across = 0.0f;
        if (direction & kBtnUp)         { along = fy - cy, across = cx - fx; }
        else if (direction & kBtnDown)  { along = cy - fy, across = cx - fx; }
        else if (direction & kBtnLeft)  { along = fx - cx, across = cy - fy; }
        else                            { along = cx - fx, across = cy - fy; }
        // Candidates must lie in the requested direction; the closest in line
        // sideways wins, distance along the direction breaking ties.
        if (along <= 0.0f)
            continue;
        float score = std::fabs(across) * 3.0f + along;
        if (!best || score < best_score) {
            best = &candidate, best_score = score;
        }
    }
    if (best)
        focus_id_ = best->id;
    else if (!current && prev_count_ > 0)
        focus_id_ = prev_[0].id;
}

bool Ui::hit_test(float x, float y) const {
    for (int i = prev_count_ - 1; i >= 0; --i)
        if (prev_[i].rect.contains(x, y))
            return true;
    return false;
}

void Ui::begin() {
    clicked_id_ = -1, changed_id_ = -1, changed = false, focus_moved_ = false;
    const Widget *focused = find(prev_, prev_count_, focus_id_);
    const int focus_before = focus_id_;

    if (in_.touch_pressed) {
        // Topmost widget under the finger (later widgets draw on top).
        const Widget *hit = nullptr;
        for (int i = prev_count_ - 1; i >= 0 && !hit; --i)
            if (prev_[i].rect.contains(in_.touch_x, in_.touch_y))
                hit = &prev_[i];
        if (hit) {
            focus_moved_ = focus_moved_ || focus_id_ != hit->id;
            focus_id_ = hit->id, touch_target_ = hit->id;
            press(*hit);
        }
    } else if (in_.touch_active && touch_target_ >= 0) {
        if (const Widget *dragged = find(prev_, prev_count_, touch_target_); dragged && dragged->kind == WidgetKind::Slider)
            set_slider(*dragged, in_.touch_x);
    }
    if (in_.touch_released) {
        const Widget *pressed = find(prev_, prev_count_, touch_target_);
        if (pressed && pressed->kind == WidgetKind::Button && pressed->rect.contains(in_.touch_x, in_.touch_y))
            clicked_id_ = pressed->id;
        touch_target_ = -1;
    }

    uint32_t repeat = repeated_directions();
    bool takes_left_right = false;
    if (focused) {
        switch (focused->kind) {
            case WidgetKind::Button:
                if (in_.pressed & kBtnA)
                    clicked_id_ = focused->id;
                break;
            case WidgetKind::Toggle:
                takes_left_right = true;
                if (in_.pressed & (kBtnA | kBtnLeft | kBtnRight)) {
                    *focused->bvalue = !*focused->bvalue;
                    changed = true, changed_id_ = focused->id;
                }
                break;
            case WidgetKind::Chips:
            case WidgetKind::Slider:
                takes_left_right = true;
                if (repeat & kBtnLeft)
                    nudge(*focused, -1);
                if (repeat & kBtnRight)
                    nudge(*focused, 1);
                break;
        }
    }

    uint32_t navigation = repeat & (kBtnUp | kBtnDown | (takes_left_right ? 0u : (kBtnLeft | kBtnRight)));
    if (navigation)
        move_focus(navigation);
    focus_moved_ = focus_moved_ || focus_id_ != focus_before;
}

void Ui::reset() {
    prev_count_ = cur_count_ = 0;
    focus_id_ = clicked_id_ = changed_id_ = touch_target_ = -1;
    repeat_held_ = 0;
    changed = false, focus_moved_ = false;
}

void Ui::end() {
    if (cur_count_ > 0) {
        std::swap(prev_, cur_);
        std::swap(prev_count_, cur_count_);
        cur_count_ = 0;
    }
    // A fresh layout puts the focus on its first widget, so gamepad users can
    // see where they start.
    if (!find(prev_, prev_count_, focus_id_) && prev_count_ > 0) {
        focus_id_ = prev_[0].id;
        focus_moved_ = true;
    }
}

void Ui::focus_ring(Rect rect, float radius) const {
    canvas_.stroke_round_rect(rect.x - 3, rect.y - 3, rect.w + 6, rect.h + 6, radius + 3.0f, theme::knob, 2);
}

bool Ui::card(int id, Rect rect, bool selected, bool strong) {
    Widget widget = {};
    widget.id = id, widget.kind = WidgetKind::Button, widget.rect = rect;
    add(widget);

    canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, theme::card_radius, strong ? theme::card_strong : theme::card);
    if (selected)
        canvas_.stroke_round_rect(rect.x, rect.y, rect.w, rect.h, theme::card_radius, theme::accent, 2);
    bool focus = focus_id_ == id;
    if (focus)
        focus_ring(rect, theme::card_radius);
    return focus;
}

void Ui::panel(Rect rect, bool strong) const {
    canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, theme::card_radius, strong ? theme::card_strong : theme::card);
}

bool Ui::hotspot(int id, Rect rect) {
    Widget widget = {};
    widget.id = id, widget.kind = WidgetKind::Button, widget.rect = rect;
    add(widget);
    return focus_id_ == id;
}

bool Ui::button(int id, Rect rect, const char *label, bool primary) {
    Widget widget = {};
    widget.id = id, widget.kind = WidgetKind::Button, widget.rect = rect;
    add(widget);

    float radius = 12.0f;
    if (primary) {
        canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, radius, theme::accent);
    } else {
        canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, radius, theme::card_strong);
        canvas_.stroke_round_rect(rect.x, rect.y, rect.w, rect.h, radius, theme::border, 1);
    }
    Color text_color = primary ? theme::on_accent : theme::text;
    if (label && *label)
        draw_text(canvas_, *font::label(), label, rect.x + rect.w / 2, rect.y + (rect.h - line_height(*font::label())) / 2, text_color, Align::Center);
    bool focus = focus_id_ == id;
    if (focus)
        focus_ring(rect, radius);
    return focus;
}

bool Ui::toggle(int id, Rect rect, bool &value) {
    Widget widget = {};
    widget.id = id, widget.kind = WidgetKind::Toggle, widget.rect = rect, widget.bvalue = &value;
    add(widget);

    float radius = rect.h * 0.5f;
    canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, radius, value ? theme::accent : theme::track);
    float knob_r = std::max(static_cast<float>(rect.h) * 0.5f - 5.0f, 3.0f);
    float knob_x = value ? rect.x + rect.w - rect.h * 0.5f : rect.x + rect.h * 0.5f;
    canvas_.fill_circle(static_cast<int>(knob_x), rect.y + rect.h / 2, knob_r, value ? theme::on_accent : theme::knob);
    bool focus = focus_id_ == id;
    if (focus)
        focus_ring(rect, radius);
    return focus;
}

bool Ui::slider(int id, Rect rect, float &value, float min, float max, float step, const Color *stops, int stop_count) {
    Widget widget = {};
    widget.id = id, widget.kind = WidgetKind::Slider, widget.rect = rect, widget.fvalue = &value;
    widget.min = min, widget.max = max, widget.step = step;
    add(widget);

    float radius = rect.h * 0.5f;
    float t = max > min ? std::clamp((value - min) / (max - min), 0.0f, 1.0f) : 0.0f;
    int knob_x = rect.x + static_cast<int>(std::round(t * static_cast<float>(rect.w - 1)));

    canvas_.fill_round_rect(rect.x, rect.y, rect.w, rect.h, radius, theme::track);
    if (knob_x > rect.x + rect.h) {
        if (stops && stop_count > 1) {
            Canvas::ClipSave save = canvas_.clip_save();
            canvas_.clip_to(rect.x, rect.y, knob_x - rect.x, rect.h);
            canvas_.fill_rect_hstops(rect.x, rect.y, rect.w, rect.h, stops, stop_count);
            canvas_.clip_restore(save);
            canvas_.fill_circle(rect.x + rect.h / 2, rect.y + rect.h / 2, radius, stops[0]);
        } else {
            canvas_.fill_round_rect(rect.x, rect.y, knob_x - rect.x, rect.h, radius, theme::accent);
        }
    }
    // The knob: a dark rim keeps it readable over the bright end of a gradient.
    canvas_.fill_circle(knob_x, rect.y + rect.h / 2, radius + 5.0f, theme::bg_top);
    canvas_.fill_circle(knob_x, rect.y + rect.h / 2, radius + 2.0f, theme::knob);
    return focus_id_ == id;
}

int Ui::chips_width(const char *const *labels, int count, int padding) {
    int width = 0;
    for (int i = 0; i < count; ++i)
        width += text_width(*font::label(), labels[i]) + 2 * padding + (i ? 8 : 0);
    return width;
}

Rect Ui::chip_rect(Rect rect, const char *const *labels, int count, int index, int padding) {
    int x = rect.x;
    for (int i = 0; i < index && i < count; ++i)
        x += text_width(*font::label(), labels[i]) + 2 * padding + 8;
    int width = text_width(*font::label(), labels[index]) + 2 * padding;
    return index >= 0 && index < count ? Rect{x, rect.y, width, rect.h} : Rect{};
}

bool Ui::chips(int id, Rect rect, const char *const *labels, int count, int &selected, int padding) {
    Widget widget = {};
    widget.id = id, widget.kind = WidgetKind::Chips, widget.rect = rect, widget.ivalue = &selected;
    widget.count = count, widget.labels = labels, widget.padding = padding;
    add(widget);

    selected = std::clamp(selected, 0, std::max(count - 1, 0));
    float radius = rect.h * 0.5f;
    for (int i = 0; i < count; ++i) {
        Rect chip = chip_rect(rect, labels, count, i, padding);
        bool on = i == selected;
        if (on) {
            canvas_.fill_round_rect(chip.x, chip.y, chip.w, chip.h, radius, theme::accent);
        } else {
            canvas_.fill_round_rect(chip.x, chip.y, chip.w, chip.h, radius, theme::card_strong);
            canvas_.stroke_round_rect(chip.x, chip.y, chip.w, chip.h, radius, theme::border, 1);
        }
        draw_text(canvas_, *font::label(), labels[i], chip.x + chip.w / 2, chip.y + (chip.h - line_height(*font::label())) / 2,
            on ? theme::on_accent : theme::text_dim, Align::Center);
    }
    bool focus = focus_id_ == id;
    if (focus)
        focus_ring(rect, radius);
    return focus;
}

void Ui::hint(int x, int y, const char *key, const char *label, Color key_color) const {
    const Font &font = *font::small();
    int key_w = std::max(text_width(font, key) + 18, 30);
    canvas_.fill_round_rect(x, y, key_w, 30, 9.0f, key_color);
    draw_text(canvas_, font, key, x + key_w / 2, y + (30 - line_height(font)) / 2, theme::bg_top, Align::Center);
    draw_text(canvas_, font, label, x + key_w + 10, y + (30 - line_height(font)) / 2, theme::text_dim);
}

} // namespace hl
