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

void Ui::table(std::string_view key, std::span<const Column> columns, std::size_t rows,
        float height, float row_height, const std::function<void(std::size_t, std::size_t)>& draw_cell) {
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
    for (const Column& column : columns) {
        weight += column_weight(column);
        const float right = header.x + columns_width * static_cast<float>(weight / total_weight);
        const Rect bounds{column_x, header.y, right - column_x, header_height};
        label(inset_cell(bounds), column.label, theme_.muted, theme_.font_size, true);
        column_x = right;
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
