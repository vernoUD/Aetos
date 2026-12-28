#include <aetos/aetos.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>

namespace aetos {
namespace {

constexpr float scroll_gutter = 8.0f;
constexpr float cell_padding = 6.0f;

Rect intersection(Rect a, Rect b) {
    const float x = std::max(a.x, b.x);
    const float y = std::max(a.y, b.y);
    return {x, y, std::max(0.0f, std::min(a.x + a.width, b.x + b.width) - x),
        std::max(0.0f, std::min(a.y + a.height, b.y + b.height) - y)};
}

bool contains(Rect bounds, float x, float y) {
    return x >= bounds.x && x < bounds.x + bounds.width
        && y >= bounds.y && y < bounds.y + bounds.height;
}

float positive_dimension(float value) {
    return std::isfinite(value) ? std::max(0.0f, value) : 0.0f;
}

Rect inset_cell(Rect bounds) {
    bounds.x += std::min(cell_padding, bounds.width / 2);
    bounds.width = std::max(0.0f, bounds.width - 2 * cell_padding);
    return bounds;
}

double column_weight(Ui::Column column) {
    return std::isfinite(column.weight) && column.weight > 0.0f ? column.weight : 1.0;
}

} // namespace

Ui::ScrollRegion::ScrollRegion(Ui& ui, std::string_view key, float height, std::optional<double> extent)
    : ui_(ui), bounds_(ui.row(positive_dimension(height))), previous_clip_(ui.clip_),
      previous_x_(ui.content_x_), previous_width_(ui.content_width_), next_cursor_(ui.cursor_),
      widget_(ui.id(key)), known_extent_(extent), grouped_(ui.grouped_),
      first_group_row_(ui.first_group_row_) {
    auto& state = ui_.regions_[widget_];
    state.seen = ui_.frame_;
    const double limit = std::max(0.0, extent.value_or(state.extent) - bounds_.height);
    offset_ = std::clamp(state.offset, 0.0, limit);
    const double step = 2.0 * ui_.theme_.control_height;
    for (const Action& action : ui_.actions_) {
        if (action.kind == Action::Kind::wheel && action.hit.id == widget_
                && action.hit.kind == HitKind::scroll && std::isfinite(action.wheel)) {
            offset_ = std::clamp(offset_ - step * action.wheel, 0.0, limit);
        }
    }

    ui_.add_hit(widget_, bounds_, HitKind::scroll);
    ui_.clip_ = intersection(previous_clip_, bounds_);
    ui_.paint({DrawKind::clip_begin, ui_.clip_});
    ui_.push_id(key);
    ui_.content_width_ = std::max(0.0f, bounds_.width - scroll_gutter);
    content_start_ = extent ? bounds_.y : bounds_.y - static_cast<float>(offset_);
    ui_.cursor_ = content_start_;
    ui_.grouped_ = false;
    ui_.first_group_row_ = false;
}

Ui::ScrollRegion::~ScrollRegion() {
    const double extent = known_extent_.value_or(std::max(0.0,
        static_cast<double>(ui_.cursor_) - content_start_ - ui_.theme_.gap));
    const double limit = std::max(0.0, extent - bounds_.height);
    auto& state = ui_.regions_.at(widget_);
    state.extent = extent;
    state.offset = std::min(offset_, limit);
    ui_.redraw_needed_ |= state.offset != offset_;

    if (limit > 0.0 && bounds_.height > 0.0f && bounds_.width >= scroll_gutter) {
        const float thumb_height = std::clamp(
            static_cast<float>(bounds_.height * (bounds_.height / extent)),
            std::min(16.0f, bounds_.height), bounds_.height);
        const float thumb_y = bounds_.y
            + static_cast<float>(state.offset / limit) * (bounds_.height - thumb_height);
        ui_.paint({DrawKind::fill, {bounds_.x + bounds_.width - 5.0f, thumb_y, 3.0f, thumb_height},
            ui_.theme_.border, 1.5f});
    }
    ui_.paint({DrawKind::clip_end, ui_.clip_});
    ui_.pop_id();
    ui_.clip_ = previous_clip_;
    ui_.content_x_ = previous_x_;
    ui_.content_width_ = previous_width_;
    ui_.cursor_ = next_cursor_;
    ui_.grouped_ = grouped_;
    ui_.first_group_row_ = first_group_row_;
}

void Ui::scroll_region(std::string_view key, float height, const std::function<void()>& draw) {
    if (!draw || positive_dimension(height) == 0.0f) return;
    ScrollRegion region(*this, key, height);
    draw();
}

void Ui::columns(float left_fraction, float gap, const std::function<void()>& left,
        const std::function<void()>& right) {
    const float original_x = content_x_;
    const float original_width = content_width_;
    const float start = cursor_;
    const float spacing = std::min(positive_dimension(gap), original_width);
    const float usable = original_width - spacing;
    const float fraction = std::isfinite(left_fraction) ? std::clamp(left_fraction, 0.0f, 1.0f) : 0.5f;
    const float left_width = usable * fraction;
    content_width_ = left_width;
    if (left) left();
    const float left_bottom = cursor_;
    content_x_ = original_x + left_width + spacing;
    content_width_ = usable - left_width;
    cursor_ = start;
    if (right) right();
    cursor_ = std::max(cursor_, left_bottom);
    content_x_ = original_x;
    content_width_ = original_width;
}

bool Ui::split_panes(std::string_view key, float height, float& left_fraction, SplitPaneLimits limits,
        const std::function<void()>& left, const std::function<void()>& right) {
    height = positive_dimension(height);
    if (height == 0.0f) return false;

    const Id divider_id = id(key);
    const Rect bounds = row(height);
    const float spacing = std::min(bounds.width, std::max(8.0f, theme_.gap));
    const float usable = bounds.width - spacing;
    const float min_left = positive_dimension(limits.min_left);
    const float min_right = positive_dimension(limits.min_right);
    const double minimum_total = static_cast<double>(min_left) + min_right;
    const float lower = minimum_total > usable
        ? static_cast<float>(usable * (min_left / minimum_total)) : min_left;
    const float upper = minimum_total > usable ? lower : std::max(lower, usable - min_right);
    const float preferred = std::isfinite(left_fraction) ? std::clamp(left_fraction, 0.0f, 1.0f) : 0.5f;
    float left_width = std::clamp(usable * preferred, lower, upper);
    bool changed = false;
    const auto resize = [&](float width) {
        if (!std::isfinite(width)) return;
        const float clamped = std::clamp(width, lower, upper);
        if (std::abs(clamped - left_width) >= 0.001f) {
            left_width = clamped;
            left_fraction = clamped / usable;
            changed = true;
        }
    };

    const bool adjustable = upper > lower;
    const bool dragging = adjustable && pressed_ && pressed_->id == divider_id;
    std::optional<float> drag_offset;
    if (split_drag_ && split_drag_->id == divider_id) {
        drag_offset = split_drag_->offset;
        split_drag_.reset();
    }
    if (adjustable) {
        constexpr float key_step = 8.0f;
        for (const Action& action : actions_) {
            if (action.hit.id != divider_id) continue;
            if (action.kind == Action::Kind::press) {
                drag_offset = action.x - (bounds.x + left_width);
            } else if (action.kind == Action::Kind::release && drag_offset) {
                resize(action.x - bounds.x - *drag_offset);
                drag_offset.reset();
            } else if (action.kind == Action::Kind::key) {
                switch (action.key) {
                case Key::left: resize(left_width - key_step); break;
                case Key::right: resize(left_width + key_step); break;
                case Key::home: resize(lower); break;
                case Key::end: resize(upper); break;
                default: break;
                }
            }
        }
        if (dragging && drag_offset) {
            resize(pointer_x_ - bounds.x - *drag_offset);
            split_drag_ = SplitDrag{divider_id, *drag_offset};
        }
    }

    const Rect divider{bounds.x + left_width, bounds.y, spacing, bounds.height};
    if (spacing > 0.0f) {
        if (adjustable) add_hit(divider_id, divider);
        const bool hovered = adjustable && contains(intersection(clip_, divider), pointer_x_, pointer_y_);
        const bool focused = adjustable && focus_ == divider_id;
        fill(divider, dragging ? theme_.pressed : hovered ? theme_.hover : theme_.canvas);
        const float rule_width = std::min(spacing, focused || dragging ? 2.0f : 1.0f);
        fill({divider.x + (spacing - rule_width) / 2, bounds.y, rule_width, bounds.height},
            focused ? theme_.focus : dragging ? theme_.accent : theme_.border);
    }

    const Rect previous_clip = clip_;
    const Rect previous_review = review_area_;
    const float next_cursor = cursor_;
    const float previous_workspace_width = workspace_width_;
    const float previous_workspace_bottom = workspace_bottom_;
    const bool previous_grouped = grouped_;
    const bool previous_first_group_row = first_group_row_;
    const auto draw_pane = [&](std::string_view side, Rect pane, const std::function<void()>& draw) {
        if (!draw) return;
        const Rect pane_clip = intersection(previous_clip, pane);
        clip_ = pane_clip;
        review_area_ = {};
        cursor_ = pane.y;
        content_x_ = pane.x;
        workspace_width_ = content_width_ = pane.width;
        workspace_bottom_ = pane.y + pane.height;
        grouped_ = first_group_row_ = false;
        paint({DrawKind::clip_begin, pane_clip});
        push_id(key);
        push_id(side);
        const auto finish = [&] {
            pop_id();
            pop_id();
            paint({DrawKind::clip_end, pane_clip});
            clip_ = previous_clip;
            review_area_ = previous_review;
            cursor_ = next_cursor;
            content_x_ = bounds.x;
            content_width_ = bounds.width;
            workspace_width_ = previous_workspace_width;
            workspace_bottom_ = previous_workspace_bottom;
            grouped_ = previous_grouped;
            first_group_row_ = previous_first_group_row;
        };
        try {
            draw();
        } catch (...) {
            finish();
            throw;
        }
        finish();
    };
    draw_pane("left", {bounds.x, bounds.y, left_width, bounds.height}, left);
    draw_pane("right", {divider.x + spacing, bounds.y, usable - left_width, bounds.height}, right);
    return changed;
}

void Ui::table(std::string_view key, std::span<const Column> columns, std::size_t rows,
        float height, float row_height, const std::function<void(std::size_t, std::size_t)>& draw_cell) {
    table(key, columns, rows, height, row_height, draw_cell, {});
}

void Ui::table(std::string_view key, std::span<const Column> columns, std::size_t rows,
        float height, float row_height, const std::function<void(std::size_t, std::size_t)>& draw_cell,
        const std::function<void(std::size_t)>& draw_header) {
    height = positive_dimension(height);
    if (columns.empty() || height == 0.0f || positive_dimension(row_height) == 0.0f
            || !draw_cell) return;
    row_height = std::max(1.0f, row_height);

    const float header_height = std::min(theme_.control_height, height);
    const Rect header = row(header_height);
    cursor_ -= theme_.gap;
    const Rect header_clip = intersection(clip_, header);
    paint({DrawKind::clip_begin, header_clip});
    fill(header, theme_.canvas);
    fill({header.x, header.y + header.height - 1.0f, header.width, 1.0f}, theme_.border);

    const float columns_width = std::max(0.0f, header.width - scroll_gutter);
    double total_weight = 0.0;
    for (const Column& column : columns) total_weight += column_weight(column);
    double weight = 0.0;
    float column_x = header.x;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        const Column& column = columns[i];
        weight += column_weight(column);
        const float right = header.x + columns_width * static_cast<float>(weight / total_weight);
        const Rect bounds{column_x, header.y, right - column_x, header_height};
        column_x = right;
        const Rect content = inset_cell(bounds);
        if (!draw_header) {
            label(content, column.label, theme_.muted, theme_.font_size, true);
            continue;
        }
        const Rect cell_clip = intersection(header_clip, bounds);
        if (cell_clip.width <= 0.0f || cell_clip.height <= 0.0f) continue;
        const Rect previous_clip = clip_;
        const float next_cursor = cursor_;
        const bool previous_first_group_row = first_group_row_;
        clip_ = cell_clip;
        cursor_ = content.y;
        content_x_ = content.x;
        content_width_ = content.width;
        paint({DrawKind::clip_begin, cell_clip});
        std::array<char, std::numeric_limits<std::size_t>::digits10 + 2> column_key{};
        const auto encoded = std::to_chars(column_key.data(), column_key.data() + column_key.size(), i);
        push_id(key);
        push_id("header");
        push_id({column_key.data(), static_cast<std::size_t>(encoded.ptr - column_key.data())});
        const auto leave_header = [&] {
            pop_id();
            pop_id();
            pop_id();
            paint({DrawKind::clip_end, cell_clip});
            clip_ = previous_clip;
            cursor_ = next_cursor;
            content_x_ = header.x;
            content_width_ = header.width;
            first_group_row_ = previous_first_group_row;
        };
        try {
            draw_header(i);
        } catch (...) {
            leave_header();
            paint({DrawKind::clip_end, header_clip});
            throw;
        }
        leave_header();
    }
    paint({DrawKind::clip_end, header_clip});

    const double extent = static_cast<double>(rows) * row_height;
    ScrollRegion region(*this, key, height - header_height, extent);
    const Rect visible = clip_;
    if (rows == 0 || visible.width <= 0.0f || visible.height <= 0.0f) return;

    const Rect bounds = region.bounds();
    const double view_top = region.offset() + (visible.y - bounds.y);
    const double first_visible = view_top / row_height;
    if (first_visible >= static_cast<double>(rows)) return;
    const auto first = static_cast<std::size_t>(first_visible);
    const double partial_row = std::fmod(view_top, row_height);
    const double visible_rows = std::ceil((partial_row + visible.height) / row_height);
    const auto count = visible_rows >= static_cast<double>(rows - first) ? rows - first
                                                                        : static_cast<std::size_t>(visible_rows);
    for (std::size_t i = 0; i < count; ++i) {
        const float y = visible.y + static_cast<float>(static_cast<double>(i) * row_height - partial_row);
        float x = bounds.x;
        double prefix = 0.0;
        for (std::size_t j = 0; j < columns.size(); ++j) {
            prefix += column_weight(columns[j]);
            const float right = bounds.x + columns_width * static_cast<float>(prefix / total_weight);
            const Rect cell{x, y, right - x, row_height};
            x = right;
            const Rect cell_clip = intersection(visible, cell);
            if (cell_clip.width <= 0.0f || cell_clip.height <= 0.0f) continue;

            const Rect content = inset_cell(cell);
            content_x_ = content.x;
            content_width_ = content.width;
            cursor_ = cell.y;
            clip_ = cell_clip;
            paint({DrawKind::clip_begin, cell_clip});
            std::array<char, std::numeric_limits<std::size_t>::digits10 + 2> column_key{};
            const auto encoded = std::to_chars(column_key.data(), column_key.data() + column_key.size(), j);
            push_id({column_key.data(), static_cast<std::size_t>(encoded.ptr - column_key.data())});
            const auto leave_cell = [&] {
                pop_id();
                paint({DrawKind::clip_end, cell_clip});
                clip_ = visible;
            };
            try {
                draw_cell(first + i, j);
            } catch (...) {
                leave_cell();
                throw;
            }
            leave_cell();
        }
    }
}

Ui::Widget Ui::custom(std::string_view key, float height) {
    const Id widget = id(key);
    const Rect bounds = row(positive_dimension(height));
    const Rect visible = intersection(bounds, clip_);
    if (visible.width <= 0.0f || visible.height <= 0.0f) return {bounds, false, false, false, false};
    add_hit(widget, bounds);
    const bool hovered = contains(visible, pointer_x_, pointer_y_);
    return {bounds, hovered, focus_ == widget, hovered && pressed_ && pressed_->id == widget,
        activations(widget) != 0};
}

Rect Ui::canvas(float height) {
    return row(positive_dimension(height));
}

void Ui::fill(Rect bounds, Color color, float radius) {
    paint({DrawKind::fill, bounds, color, radius});
}

void Ui::stroke(Rect bounds, Color color, float thickness, float radius) {
    paint({DrawKind::stroke, bounds, color, radius, thickness});
}

void Ui::line(float x1, float y1, float x2, float y2, Color color, float thickness) {
    paint({DrawKind::line, {x1, y1, x2 - x1, y2 - y1}, color, 0.0f, thickness});
}

void Ui::draw_text(Rect bounds, std::string_view text, Color color, float size, bool emphasized) {
    label(bounds, text, color, size, emphasized);
}

} // namespace aetos
