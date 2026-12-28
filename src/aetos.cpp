#include <aetos/aetos.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>

namespace aetos {
namespace {

bool contains(Rect r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}

Rect intersect(Rect a, Rect b) {
    const float x = std::max(a.x, b.x);
    const float y = std::max(a.y, b.y);
    return {x, y, std::max(0.0f, std::min(a.x + a.width, b.x + b.width) - x),
        std::max(0.0f, std::min(a.y + a.height, b.y + b.height) - y)};
}

Rect inset_x(Rect r, float padding) {
    r.x += padding;
    r.width = std::max(0.0f, r.width - 2 * padding);
    return r;
}

std::size_t navigate(std::size_t current, std::size_t count, Key key) {
    current = std::min(current, count - 1);
    switch (key) {
    case Key::up: return current == 0 ? 0 : current - 1;
    case Key::down: return std::min(current + 1, count - 1);
    case Key::home: return 0;
    case Key::end: return count - 1;
    default: return current;
    }
}

bool navigation_key(Key key) {
    return key == Key::up || key == Key::down || key == Key::home || key == Key::end;
}

float approach(float value, bool target, float step) {
    return target ? std::min(1.0f, value + step) : std::max(0.0f, value - step);
}

float smooth(float t) {
    return t * t * (3.0f - 2.0f * t);
}

Color blend(Color a, Color b, float progress) {
    const auto channel = [progress](std::uint8_t start, std::uint8_t end) {
        return static_cast<std::uint8_t>(std::lerp(static_cast<float>(start),
            static_cast<float>(end), progress) + 0.5f);
    };
    return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), channel(a.a, b.a)};
}

} // namespace

void Ui::begin_frame(float width, float height, const Input& input, float delta_seconds) {
    ++frame_;
    hits_.clear();
    overlay_hits_.clear();
    focus_order_.clear();
    actions_.clear();
    commands_.clear();
    overlay_.clear();
    text_storage_.clear();
    text_refs_.clear();
    scopes_.clear();
    grouped_ = first_group_row_ = false;
    animation_active_ = redraw_needed_ = false;
    window_ = {0, 0, std::max(width, 0.0f), std::max(height, 0.0f)};
    clip_ = window_;
    clipboard_ = input.clipboard;
    metrics_ = input.metrics;
    composition_ = input.composition;
    caret_rect_.reset();
    review_area_ = {};
    const float delta = std::isfinite(delta_seconds) ? std::max(0.0f, delta_seconds) : 0.0f;
    const float duration = theme_.motion_seconds;
    motion_step_ = std::isfinite(duration) && duration > 0.0f ? std::min(1.0f, delta / duration) : 1.0f;
    pointer_x_ = input.pointer_x;
    pointer_y_ = input.pointer_y;
    previous_popup_ = popup_;
    previous_highlighted_ = highlighted_;
    for (const Event& event : input.events) route(event);
    popup_ = 0;

    const bool full_window = theme_.frame_layout == FrameLayout::full_window;
    const float card_width = full_window ? window_.width
        : std::clamp(window_.width - 2 * theme_.padding, 0.0f, 560.0f);
    const float card_x = (window_.width - card_width) / 2;
    const float card_y = full_window ? 0.0f : theme_.padding;
    const Rect card{card_x, card_y, card_width, std::max(0.0f, window_.height - 2 * card_y)};
    content_x_ = card.x + theme_.padding;
    content_width_ = std::max(0.0f, card.width - 2 * theme_.padding);
    cursor_ = card.y + theme_.padding;
    workspace_width_ = content_width_;
    workspace_bottom_ = card.y + card.height;
    paint({DrawKind::fill, window_, theme_.canvas});
    paint({DrawKind::fill, card, theme_.surface, full_window ? 0.0f : theme_.radius});
    if (!full_window) paint({DrawKind::stroke, card, theme_.border, theme_.radius, 1});
}

void Ui::end_frame() {
    for (const TextRef& ref : text_refs_) {
        auto& stream = ref.overlay ? overlay_ : commands_;
        stream[ref.command].text = {text_storage_.data() + ref.offset, ref.length};
    }
    commands_.insert(commands_.end(), overlay_.begin(), overlay_.end());
    hits_.insert(hits_.end(), overlay_hits_.begin(), overlay_hits_.end());
    hits_.swap(previous_hits_);
    focus_order_.swap(previous_focus_order_);
    if (std::ranges::find(previous_focus_order_, focus_) == previous_focus_order_.end()) focus_ = 0;
    if (std::ranges::find(previous_focus_order_, popup_) == previous_focus_order_.end()) popup_ = 0;
    std::erase_if(lists_, [this](const auto& item) { return item.second.seen != frame_; });
    std::erase_if(regions_, [this](const auto& item) { return item.second.seen != frame_; });
    std::erase_if(edits_, [this](const auto& item) { return item.second.seen != frame_; });
    std::erase_if(control_motions_, [this](const auto& item) { return item.second.seen != frame_; });
}

Ui::Id Ui::id(std::string_view key) const {
    Id hash = scopes_.empty() ? 14695981039346656037ull : scopes_.back();
    for (unsigned char character : key) {
        hash ^= character;
        hash *= 1099511628211ull;
    }
    return (hash ^ 255) * 1099511628211ull;
}

void Ui::push_id(std::string_view key) { scopes_.push_back(id(key)); }
void Ui::pop_id() { if (!scopes_.empty()) scopes_.pop_back(); }

Rect Ui::row(float height) {
    const Rect bounds{content_x_, cursor_, content_width_, height};
    cursor_ += height + theme_.gap;
    return bounds;
}

const Ui::Hit* Ui::hit_at(float x, float y) const {
    if (!contains(window_, x, y)) return nullptr;
    for (auto it = previous_hits_.rbegin(); it != previous_hits_.rend(); ++it) {
        if (it->kind == HitKind::scroll) continue;
        if (it->kind == HitKind::option && it->id != popup_) continue;
        if (contains(it->bounds, x, y)) return &*it;
    }
    return nullptr;
}

void Ui::route(const Event& event) {
    const auto dismiss_popup = [this] {
        if (focus_) actions_.push_back({Action::Kind::dismiss, {focus_, {}, HitKind::control}});
        popup_ = 0;
    };
    switch (event.kind) {
    case EventKind::focus_lost:
        pressed_.reset();
        dismiss_popup();
        focus_ = 0;
        composition_ = {};
        break;
    case EventKind::pointer_down: {
        const Hit* hit = hit_at(event.x, event.y);
        if (!hit || hit->id != focus_) dismiss_popup();
        if (hit) {
            focus_ = hit->id;
            pressed_ = *hit;
            actions_.push_back({Action::Kind::press, *hit, {}, 0, event.shift,
                event.ctrl, 0, event.x, event.y});
        } else {
            pressed_.reset();
            focus_ = 0;
        }
        break;
    }
    case EventKind::pointer_up: {
        const Hit* hit = hit_at(event.x, event.y);
        if (pressed_) actions_.push_back({Action::Kind::release, *pressed_, {}, 0, false,
            false, 0, event.x, event.y});
        if (hit && pressed_ && pressed_->id == hit->id && pressed_->kind == hit->kind
                && pressed_->index == hit->index) {
            actions_.push_back({Action::Kind::click, *hit, {}, 0, event.shift,
                event.ctrl, 0, event.x, event.y});
        }
        pressed_.reset();
        break;
    }
    case EventKind::wheel: {
        const Hit* hit = hit_at(event.x, event.y);
        if (hit && hit->kind == HitKind::option) {
            actions_.push_back({Action::Kind::wheel, *hit, {}, event.wheel});
            break;
        }
        for (auto it = previous_hits_.rbegin(); it != previous_hits_.rend(); ++it) {
            if ((it->kind == HitKind::scroll || it->kind == HitKind::list || it->kind == HitKind::row)
                    && contains(it->bounds, event.x, event.y)) {
                actions_.push_back({Action::Kind::wheel, *it, {}, event.wheel});
                break;
            }
        }
        break;
    }
    case EventKind::text:
        if (focus_) actions_.push_back({Action::Kind::text, {focus_, {}, HitKind::control},
            {}, 0, false, false, event.character});
        break;
    case EventKind::key:
        if (event.key == Key::tab) {
            dismiss_popup();
            const auto current = std::ranges::find(previous_focus_order_, focus_);
            const auto end = previous_focus_order_.end();
            if (previous_focus_order_.empty()) break;
            if (event.shift) {
                focus_ = current == previous_focus_order_.begin()
                    ? previous_focus_order_.back() : *std::prev(current);
            } else {
                focus_ = current == end || std::next(current) == end
                    ? previous_focus_order_.front() : *std::next(current);
            }
        } else if (focus_) {
            actions_.push_back({Action::Kind::key, {focus_, {}, HitKind::control}, event.key,
                0, event.shift, event.ctrl});
        }
        break;
    }
}

void Ui::add_hit(Id widget, Rect bounds, HitKind kind, std::size_t index) {
    const Rect clipped = intersect(bounds, clip_);
    if (clipped.width <= 0 || clipped.height <= 0) return;
    hits_.push_back({widget, clipped, kind, index});
    if (kind != HitKind::row && kind != HitKind::scroll) focus_order_.push_back(widget);
}

std::size_t Ui::activations(Id widget) const {
    return std::ranges::count_if(actions_, [widget](const Action& action) {
        return action.hit.id == widget && (action.kind == Action::Kind::click
            || (action.kind == Action::Kind::key
                && (action.key == Key::enter || action.key == Key::space)));
    });
}

void Ui::paint(DrawCommand command, bool overlay) {
    (overlay ? overlay_ : commands_).push_back(command);
}

void Ui::label(Rect bounds, std::string_view value, Color color, float size, bool emphasized, bool overlay) {
    if (value.empty() || bounds.width <= 0 || bounds.height <= 0) return;
    text_refs_.push_back({(overlay ? overlay_ : commands_).size(), text_storage_.size(), value.size(), overlay});
    text_storage_.insert(text_storage_.end(), value.begin(), value.end());
    paint({DrawKind::text, bounds, color, 0, size, emphasized}, overlay);
}

void Ui::draw_control(Rect bounds, Id widget, bool primary) {
    Color fill = primary ? theme_.accent : theme_.canvas;
    if (pressed_ && pressed_->id == widget) fill = theme_.pressed;
    else if (contains(bounds, pointer_x_, pointer_y_)) fill = theme_.hover;
    paint({DrawKind::fill, bounds, fill, theme_.radius});
    paint({DrawKind::stroke, bounds, widget == focus_ ? theme_.focus : theme_.border,
        theme_.radius, widget == focus_ ? 2.0f : 1.0f});
}

Ui::ControlMotion Ui::control_motion(Id widget, Rect bounds, bool checked) {
    const bool hover = contains(bounds, pointer_x_, pointer_y_) && contains(clip_, pointer_x_, pointer_y_);
    const bool down = pressed_ && pressed_->id == widget && hover;
    const auto [entry, created] = control_motions_.try_emplace(widget,
        ControlMotion{static_cast<float>(checked), static_cast<float>(hover), static_cast<float>(down), frame_});
    auto& motion = entry->second;
    if (!created && motion.seen != frame_) {
        motion.checked = approach(motion.checked, checked, motion_step_);
        motion.hover = approach(motion.hover, hover, motion_step_ * 1.5f);
        motion.pressed = approach(motion.pressed, down, motion_step_ * 2.5f);
        motion.seen = frame_;
    }
    animation_active_ |= motion.checked != static_cast<float>(checked)
        || motion.hover != static_cast<float>(hover) || motion.pressed != static_cast<float>(down);
    return {smooth(motion.checked), smooth(motion.hover), smooth(motion.pressed), frame_};
}

void Ui::draw_control_feedback(Rect bounds, const ControlMotion& motion) {
    if (motion.hover > 0.0f || motion.pressed > 0.0f) {
        Color fill = blend(theme_.hover, theme_.pressed, motion.pressed);
        fill.a = static_cast<std::uint8_t>(fill.a * std::max(motion.hover, motion.pressed));
        paint({DrawKind::fill, bounds, fill, theme_.radius});
    }
}

void Ui::heading(std::string_view title) {
    label(row(theme_.heading_size + 8), title, theme_.text, theme_.heading_size);
}

void Ui::text(std::string_view value) {
    label(row(theme_.font_size + 6), value, theme_.muted, theme_.font_size);
}

bool Ui::sidebar(std::string_view title, std::string_view subtitle, std::size_t& active,
        std::span<const std::string_view> pages, std::span<const Icon> icons) {
    const float padding = theme_.padding;
    const bool compact = window_.width < 864.0f;
    const Rect shell = window_;
    const auto& workspace = theme_.workspace;
    const float nav_width = compact ? shell.width : workspace ? workspace->sidebar_width : 180.0f;
    const Color sidebar_color = workspace ? workspace->sidebar : theme_.canvas;
    const float brand_height = subtitle.empty() ? 56.0f : 68.0f;
    const float nav_height = compact ? brand_height + (pages.size() + 1) / 2 * 34.0f + 10 : shell.height;
    const Rect nav{shell.x, shell.y, nav_width, std::min(nav_height, shell.height)};
    const Rect brand = inset_x({nav.x, nav.y + 14, nav.width, 28}, 16);
    const float item_top = nav.y + brand_height;
    const float item_height = compact ? 30.0f : 34.0f;
    const float item_width = compact ? std::max(0.0f, (nav.width - 40) / 2)
                                     : std::max(0.0f, nav.width - 32);
    const auto previous = active;

    // The workspace takes the place of the default single-column card.
    commands_[1].bounds = shell;
    commands_[1].radius = 0;
    const DrawCommand sidebar_background{DrawKind::fill, nav, sidebar_color};
    if (commands_.size() == 2) paint(sidebar_background);
    else commands_[2] = sidebar_background;
    label(brand, title, theme_.text, 16, true);
    label({brand.x, brand.y + 27, brand.width, 19}, subtitle, theme_.muted, 12);

    push_id(title);
    for (std::size_t i = 0; i < pages.size(); ++i) {
        if (activations(id(pages[i]))) active = i;
    }
    for (std::size_t i = 0; i < pages.size(); ++i) {
        const Id item_id = id(pages[i]);
        const auto index = compact ? i / 2 : i;
        const float column = compact && i % 2 != 0 ? item_width + 8 : 0.0f;
        const Rect item{nav.x + 16 + column, item_top + static_cast<float>(index) * (item_height + 4),
            item_width, item_height};
        add_hit(item_id, item);
        const bool selected = i == active;
        if (selected || contains(item, pointer_x_, pointer_y_)) {
            const auto selection = workspace ? blend(sidebar_color, theme_.accent, 0.17f) : theme_.pressed;
            paint({DrawKind::fill, item, selected ? selection : theme_.hover, theme_.radius});
        }
        if (selected && !workspace) paint({DrawKind::fill, {item.x, item.y + 8, 2, item.height - 16},
            theme_.selected_control.value_or(theme_.accent), 1});
        if (item_id == focus_) paint({DrawKind::stroke, item, theme_.focus, theme_.radius, 2});
        Rect title_bounds = inset_x(item, 10);
        if (i < icons.size()) {
            draw_icon(icons[i], title_bounds.x, item.y + (item.height - 16) / 2,
                selected ? theme_.accent : theme_.muted);
            title_bounds.x += 24;
            title_bounds.width -= 24;
        }
        label(title_bounds, pages[i], selected ? theme_.text : theme_.muted, theme_.font_size, selected);
    }
    pop_id();

    const float body_x = compact ? shell.x : nav.x + nav.width;
    const float body_y = compact ? nav.y + nav.height : shell.y;
    if (compact) {
        paint({DrawKind::fill, {shell.x + 1, body_y, std::max(0.0f, shell.width - 2), 1}, theme_.border});
    } else {
        paint({DrawKind::fill, {body_x, shell.y + 1, 1, std::max(0.0f, shell.height - 2)}, theme_.border});
    }
    content_x_ = body_x + padding;
    content_width_ = std::max(0.0f, shell.x + shell.width - body_x - 2 * padding);
    cursor_ = body_y + padding;
    workspace_width_ = content_width_;
    workspace_bottom_ = shell.y + shell.height;
    return previous != active;
}

void Ui::draw_icon(Icon icon, float x, float y, Color ink, float size) {
    const float unit = size / 16.0f;
    const auto line = [&](float x1, float y1, float x2, float y2) {
        paint({DrawKind::line, {x + x1 * unit, y + y1 * unit, (x2 - x1) * unit, (y2 - y1) * unit},
            ink, 0, 1.5f * unit});
    };
    const auto outline = [&](float px, float py, float width, float height, float radius) {
        paint({DrawKind::stroke, {x + px * unit, y + py * unit, width * unit, height * unit},
            ink, radius * unit, 1.5f * unit});
    };
    switch (icon) {
    case Icon::activity:
        line(1, 9, 4, 9);
        line(4, 9, 6, 4);
        line(6, 4, 9, 12);
        line(9, 12, 12, 7);
        line(12, 7, 15, 7);
        break;
    case Icon::layers:
        outline(2, 2, 9, 9, 2);
        line(6, 14, 12, 14);
        line(12, 14, 14, 12);
        line(14, 12, 14, 6);
        break;
    case Icon::display:
        outline(1.5f, 2, 13, 9, 2);
        line(8, 11, 8, 14);
        line(5, 14, 11, 14);
        break;
    case Icon::appearance:
        outline(1.5f, 1.5f, 13, 13, 6.5f);
        line(8, 2, 8, 14);
        line(8, 11, 12, 7);
        break;
    }
}

void Ui::page_header(std::string_view title, std::string_view description, Icon icon) {
    const Rect bounds = row(82);
    const auto backdrop = theme_.workspace ? theme_.workspace->header : theme_.canvas;
    paint({DrawKind::fill, bounds, backdrop, theme_.radius});
    paint({DrawKind::stroke, bounds, theme_.border, theme_.radius, 1});
    const Rect tile{bounds.x + 14, bounds.y + 19, 44, 44};
    paint({DrawKind::fill, tile, blend(backdrop, theme_.accent, 0.20f), 11});
    draw_icon(icon, tile.x + 10, tile.y + 10, theme_.accent, 24);
    const float text_width = bounds.width - 87;
    label({tile.x + 58, bounds.y + 12, text_width, 32}, title, theme_.text,
        std::min(theme_.heading_size, 26.0f), true);
    label({tile.x + 58, bounds.y + 46, text_width, 23}, description, theme_.muted, theme_.font_size);
}

Ui::Group::Group(Ui& ui)
    : ui_(ui), bounds_{ui.content_x_, ui.cursor_, ui.content_width_, 0},
      background_(ui.commands_.size()), border_(background_ + 1),
      was_grouped_(ui.grouped_), was_first_row_(ui.first_group_row_) {
    const auto fill = ui.theme_.workspace ? ui.theme_.workspace->group : ui.theme_.surface;
    ui.paint({DrawKind::fill, bounds_, fill, ui.theme_.radius});
    ui.paint({DrawKind::stroke, bounds_, ui.theme_.border, ui.theme_.radius, 1});
    ui.content_x_ += 12;
    ui.content_width_ = std::max(0.0f, ui.content_width_ - 24);
    ui.cursor_ += 4;
    ui.grouped_ = ui.first_group_row_ = true;
}

Ui::Group::~Group() {
    bounds_.height = ui_.cursor_ - bounds_.y + 4;
    ui_.commands_[background_].bounds = bounds_;
    ui_.commands_[border_].bounds = bounds_;
    ui_.content_x_ = bounds_.x;
    ui_.content_width_ = bounds_.width;
    ui_.cursor_ = bounds_.y + bounds_.height + ui_.theme_.gap;
    ui_.grouped_ = was_grouped_;
    ui_.first_group_row_ = was_first_row_;
}

void Ui::section(std::string_view title) {
    cursor_ += theme_.gap;
    const Rect bounds = row(theme_.font_size + 8);
    label(bounds, title, theme_.text, theme_.font_size, true);
}

void Ui::details(std::string_view title, std::span<const Detail> values) {
    if (workspace_width_ < 680.0f) return;
    constexpr float width = 206;
    constexpr float padding = 14;
    constexpr float row_height = 46;
    const float x = content_x_ + workspace_width_ - width;
    const Rect panel{x, cursor_, width, 48 + row_height * values.size()};
    paint({DrawKind::fill, panel, theme_.canvas, theme_.radius});
    label({x + padding, panel.y + 8, width - 2 * padding, 30}, title, theme_.text,
        theme_.font_size, true);
    float y = panel.y + 42;
    for (const auto& [name, value] : values) {
        paint({DrawKind::fill, {x + padding, y, width - 2 * padding, 1}, theme_.border});
        label({x + padding, y + 4, width - 2 * padding, 16}, name, theme_.muted, theme_.font_size - 1);
        label({x + padding, y + 20, width - 2 * padding, 20}, value, theme_.text, theme_.font_size);
        y += row_height;
    }
    content_width_ = workspace_width_ - width - 24;
}

void Ui::reserve_review() {
    if (content_width_ < 488.0f || review_area_.width > 0.0f) return;
    const float width = std::clamp(content_width_ * 0.35f, 216.0f, 312.0f);
    const float bottom = workspace_bottom_ - theme_.padding - theme_.control_height - 24;
    review_area_ = {content_x_ + content_width_ - width, cursor_, width,
        std::max(0.0f, bottom - cursor_)};
    content_width_ -= width + 24;
}

void Ui::review_changes(std::string_view title, std::span<const Change> changes) {
    if (review_area_.height <= 0.0f) return;
    const Rect area = review_area_;
    constexpr float padding = 12;
    constexpr float header_height = 48;
    const float row_height = changes.empty() ? 44.0f : std::clamp(
        (area.height - header_height) / static_cast<float>(changes.size()), 32.0f, 44.0f);
    const float width = area.width - 2 * padding;
    const float label_x = area.x + padding;
    const float staged_x = label_x + width / 2;
    const Rect backdrop{area.x, area.y, area.width,
        std::min(area.height, changes.empty() ? 72.0f : header_height + changes.size() * row_height)};
    paint({DrawKind::fill, backdrop, theme_.workspace ? theme_.workspace->group : theme_.canvas, theme_.radius});
    if (theme_.workspace) paint({DrawKind::stroke, backdrop, theme_.border, theme_.radius, 1});
    paint({DrawKind::clip_begin, backdrop});
    label({label_x, area.y + 5, width, 24}, title, theme_.text, 17, true);
    if (changes.empty()) {
        label({label_x, area.y + 35, width, 24}, "No changes staged", theme_.muted, theme_.font_size);
    } else {
        label({label_x, area.y + 28, width / 2 - 6, 18}, "Applied", theme_.muted, 13);
        label({staged_x + 7, area.y + 28, width / 2 - 7, 18}, "Staged", theme_.muted, 13);
        float y = area.y + header_height;
        for (const auto& change : changes) {
            if (y >= backdrop.y + backdrop.height) break;
            const float text_y = y + (row_height - 32) / 2;
            paint({DrawKind::fill, {label_x, y, width, 1}, theme_.border});
            label({label_x, text_y, width, 16}, change.label, theme_.text, 13);
            label({label_x, text_y + 15, width / 2 - 6, 17}, change.before, theme_.muted, 14);
            paint({DrawKind::fill, {staged_x, text_y + 18, 2, 11}, theme_.accent, 1});
            label({staged_x + 7, text_y + 15, width / 2 - 7, 17}, change.after, theme_.accent, 14);
            y += row_height;
        }
    }
    paint({DrawKind::clip_end, backdrop});
}

bool Ui::segmented(std::string_view title, std::size_t& selected,
        std::span<const std::string_view> options, std::span<const Color> swatches) {
    if (options.empty()) return false;
    const auto previous = selected;
    const Rect bounds = row(theme_.control_height);
    const float width = std::max(0.0f, (bounds.width - 6) / options.size());
    paint({DrawKind::fill, bounds, theme_.canvas, theme_.radius});

    push_id(title);
    for (std::size_t i = 0; i < options.size(); ++i) {
        if (activations(id(options[i]))) selected = i;
    }
    for (std::size_t i = 0; i < options.size(); ++i) {
        const Id option = id(options[i]);
        const Rect item{bounds.x + 3 + width * i, bounds.y + 3, width, bounds.height - 6};
        add_hit(option, item);
        const bool active = i == selected;
        if (active || contains(item, pointer_x_, pointer_y_)) {
            const Color active_surface = theme_.workspace ? theme_.workspace->group : theme_.pressed;
            paint({DrawKind::fill, item, active ? active_surface : theme_.hover, theme_.radius});
            if (active && theme_.workspace)
                paint({DrawKind::stroke, item, theme_.border, theme_.radius, 1});
        }
        if (option == focus_)
            paint({DrawKind::stroke, item, theme_.focus, theme_.radius, 2});
        Rect caption = inset_x(item, 9);
        if (caption.width <= 0.0f) continue;
        constexpr float swatch_size = 12.0f;
        constexpr float swatch_gap = 7.0f;
        const bool show_swatch = i < swatches.size() && caption.width >= 25.0f && item.height >= swatch_size;
        const float swatch_width = show_swatch ? swatch_size + swatch_gap : 0.0f;
        const float available = caption.width - swatch_width;
        const float label_width = std::min(available, measure_text(options[i], theme_.font_size));
        const float offset = (available - label_width) / 2;
        caption.x += offset;
        if (show_swatch) {
            paint({DrawKind::fill, {caption.x, item.y + (item.height - swatch_size) / 2,
                swatch_size, swatch_size}, swatches[i], swatch_size / 2});
        }
        caption.x += swatch_width;
        caption.width = available - offset;
        // Keep the measured width stable when selection changes.
        label(caption, options[i], active ? theme_.selected_control.value_or(theme_.accent) : theme_.muted,
            theme_.font_size);
    }
    pop_id();
    return previous != selected;
}

Ui::FooterAction Ui::action_bar(std::string_view status, bool pending,
        std::string_view discard_label, std::string_view apply_label) {
    const float height = theme_.control_height;
    const float top = std::max(cursor_ + theme_.gap, workspace_bottom_ - theme_.padding - height - 12);
    const float right = content_x_ + workspace_width_;
    const auto button_width = [this](std::string_view text, float minimum) {
        return std::max(minimum, static_cast<float>(text.size()) * theme_.font_size * 0.58f + 24);
    };
    const float apply_width = button_width(apply_label, 118);
    const float reset_width = button_width(discard_label, 76);
    const Rect apply{right - apply_width, top + 12, apply_width, height};
    const Rect reset{apply.x - reset_width - 8, apply.y, reset_width, height};
    paint({DrawKind::fill, {content_x_, top, workspace_width_, 1}, theme_.border});
    label({content_x_, apply.y, std::max(0.0f, reset.x - content_x_ - 12), height},
        status, theme_.muted, theme_.font_size);

    FooterAction result = FooterAction::none;
    push_id("footer");
    for (const auto& [title, bounds, action] : {
            std::tuple<std::string_view, Rect, FooterAction>{discard_label, reset, FooterAction::reset},
            {apply_label, apply, FooterAction::apply}}) {
        const Id widget = id(title);
        const bool primary = action == FooterAction::apply;
        const bool hover = pending && contains(bounds, pointer_x_, pointer_y_);
        const Color fill = primary && pending ? theme_.accent : hover ? theme_.hover : theme_.canvas;
        paint({DrawKind::fill, bounds, fill, theme_.radius});
        if (pending) {
            add_hit(widget, bounds);
            if (activations(widget)) result = action;
            if (focus_ == widget) paint({DrawKind::stroke, bounds, theme_.focus, theme_.radius, 2});
        }
        label(inset_x(bounds, 12), title, primary && pending ? theme_.on_accent
                : pending ? theme_.text : theme_.muted, theme_.font_size, primary);
    }
    pop_id();
    return result;
}

void Ui::notice(std::string_view message) {
    const Rect bounds = row(std::max(34.0f, theme_.font_size + 14));
    paint({DrawKind::fill, bounds, theme_.canvas, theme_.radius});
    paint({DrawKind::fill, {bounds.x + 1, bounds.y + 7, 3, bounds.height - 14}, theme_.accent, 1.5f});
    label(inset_x(bounds, 12), message, theme_.text, theme_.font_size);
}

bool Ui::toggle(std::string_view title, std::string_view description, bool& value) {
    const Id widget = id(title);
    const float height = std::max(theme_.control_height + 18, theme_.font_size * 2 + 16);
    const Rect bounds = row(height);
    cursor_ -= theme_.gap;
    const bool changed = activations(widget) % 2 != 0;
    if (changed) value = !value;
    add_hit(widget, bounds);
    const auto motion = control_motion(widget, bounds, value);
    draw_control_feedback(bounds, motion);
    if (!grouped_ || !first_group_row_) {
        const float y = grouped_ ? bounds.y : bounds.y + height - 1;
        paint({DrawKind::fill, {bounds.x, y, bounds.width, 1}, theme_.border});
    }
    first_group_row_ = false;

    const float text_width = std::max(0.0f, bounds.width - 76);
    const Rect name{bounds.x + 8, bounds.y + 4, text_width, height / 2};
    const Rect hint{bounds.x + 8, bounds.y + height / 2, text_width, height / 2 - 6};
    label(name, title, theme_.text, theme_.font_size, true);
    label(hint, description, theme_.muted, std::max(10.0f, theme_.font_size - 1));

    if (bounds.width >= 62) {
        const Rect track{bounds.x + bounds.width - 44, bounds.y + (height - 18) / 2, 36, 18};
        if (focus_ == widget) paint({DrawKind::stroke, {track.x - 3, track.y - 3, 42, 24},
            theme_.focus, 12, 1.5f});
        const Color off_track = blend(theme_.pressed, theme_.border, motion.hover);
        paint({DrawKind::fill, track, blend(off_track, theme_.selected_control.value_or(theme_.accent),
            motion.checked), 9});
        const Rect thumb{track.x + std::lerp(4.0f, 20.0f, motion.checked), track.y + 3, 12, 12};
        paint({DrawKind::fill, thumb, blend(theme_.muted, theme_.on_accent, motion.checked), 6});
    }
    return changed;
}

bool Ui::checkbox(std::string_view title, bool& value) {
    const Id widget = id(title);
    const Rect bounds = row(theme_.control_height);
    const bool changed = activations(widget) % 2 != 0;
    if (changed) value = !value;
    add_hit(widget, bounds);
    const auto motion = control_motion(widget, bounds, value);
    draw_control_feedback(bounds, motion);

    constexpr float size = 18.0f;
    const Rect resting_box{bounds.x + 10, bounds.y + (bounds.height - size) / 2, size, size};
    if (focus_ == widget) paint({DrawKind::stroke, {resting_box.x - 3, resting_box.y - 3, 24, 24},
        theme_.focus, 6, 1.5f});
    const float scale = std::lerp(1.0f, 0.88f, motion.pressed);
    const float side = size * scale;
    const float inset = (size - side) / 2;
    const Rect box{resting_box.x + inset, resting_box.y + inset, side, side};
    const float fill = std::min(1.0f, motion.checked * 1.45f);
    paint({DrawKind::fill, box, blend(theme_.canvas, theme_.accent, fill), 4});
    if (fill < 1.0f) {
        const Color edge = blend(theme_.muted, theme_.focus, motion.hover);
        paint({DrawKind::stroke, box, blend(edge, theme_.accent, fill), 4, 1});
    }

    // Reveal the shorter leg first, then extend the longer stroke to the upper right.
    constexpr float corner = 0.36f;
    const float first = std::min(1.0f, motion.checked / corner);
    const float second = std::max(0.0f, (motion.checked - corner) / (1.0f - corner));
    if (first > 0.0f)
        paint({DrawKind::line, {box.x + 4 * scale, box.y + 9 * scale,
            3.5f * scale * first, 3.5f * scale * first}, theme_.on_accent, 0, 1.8f * scale});
    if (second > 0.0f)
        paint({DrawKind::line, {box.x + 7.5f * scale, box.y + 12.5f * scale,
            6.5f * scale * second, -7 * scale * second}, theme_.on_accent, 0, 1.8f * scale});

    Rect caption = inset_x(bounds, 10);
    caption.x += 29;
    caption.width -= 29;
    label(caption, title, theme_.text, theme_.font_size);
    return changed;
}

bool Ui::button(std::string_view title) {
    const Id widget = id(title);
    Rect bounds = row(theme_.control_height);
    bounds.width = std::min(bounds.width, 148.0f);
    add_hit(widget, bounds);
    draw_control(bounds, widget, true);
    const bool highlighted = (pressed_ && pressed_->id == widget)
        || contains(bounds, pointer_x_, pointer_y_);
    label(inset_x(bounds, 12), title, highlighted ? theme_.text : theme_.on_accent,
        theme_.font_size, true);
    return activations(widget) != 0;
}

bool Ui::combo(std::string_view title, std::size_t& selected,
        std::span<const std::string_view> choices) {
    const auto choice = choose(title, selected, choices);
    if (!choice || *choice == selected) return false;
    selected = *choice;
    return true;
}

std::optional<std::size_t> Ui::popup_menu(std::string_view title,
        std::span<const std::string_view> choices) {
    return choose(title, std::nullopt, choices);
}

std::optional<std::size_t> Ui::choose(std::string_view title, std::optional<std::size_t> selected,
        std::span<const std::string_view> choices) {
    const Id widget = id(title);
    const bool menu = !selected.has_value();
    Rect bounds = row(theme_.control_height);
    if (menu) bounds.width = std::min(bounds.width, 220.0f);
    std::optional<std::size_t> committed;
    bool open = previous_popup_ == widget;
    auto highlighted = open ? previous_highlighted_ : selected.value_or(0);
    if (!choices.empty()) {
        for (const Action& action : actions_) {
            if (action.hit.id != widget) continue;
            if (action.kind == Action::Kind::click && action.hit.kind == HitKind::option) {
                if (open && action.hit.index < choices.size()) committed = action.hit.index;
                open = false;
            } else if (action.kind == Action::Kind::dismiss
                    || (action.kind == Action::Kind::key && action.key == Key::escape)) {
                open = false;
            } else if (action.kind == Action::Kind::key && navigation_key(action.key) && open) {
                highlighted = navigate(highlighted, choices.size(), action.key);
            } else if (action.kind == Action::Kind::wheel && open && action.wheel != 0) {
                highlighted = navigate(highlighted, choices.size(), action.wheel > 0 ? Key::up : Key::down);
            } else if (action.kind == Action::Kind::click || (action.kind == Action::Kind::key
                    && (action.key == Key::enter || action.key == Key::space))) {
                if (open && action.kind == Action::Kind::key) {
                    committed = std::min(highlighted, choices.size() - 1);
                }
                open = !open;
                if (open) highlighted = std::min(committed.value_or(selected.value_or(0)), choices.size() - 1);
            }
        }
        add_hit(widget, bounds, HitKind::combo);
    }

    draw_control(bounds, widget);
    Rect caption = inset_x(bounds, 12);
    caption.width = menu ? std::max(0.0f, caption.width - 24) : caption.width * 0.42f;
    label(caption, title, theme_.text, theme_.font_size);
    if (!menu) {
        selected = committed.value_or(*selected);
        const float value_x = caption.x + caption.width;
        label({value_x, bounds.y, bounds.x + bounds.width - value_x - 36, bounds.height},
            *selected < choices.size() ? choices[*selected] : "Select an option", theme_.muted, theme_.font_size);
    }
    if (!choices.empty() && bounds.width >= 34) {
        const float x = bounds.x + bounds.width - 18;
        const float y = bounds.y + bounds.height / 2 - 3;
        paint({DrawKind::fill, {x - 5, y, 10, 2}, theme_.muted});
        paint({DrawKind::fill, {x - 3, y + 2, 6, 2}, theme_.muted});
        paint({DrawKind::fill, {x - 1, y + 4, 2, 2}, theme_.muted});
    }

    if (!open || focus_ != widget || choices.empty() || intersect(bounds, clip_).height <= 0) return committed;
    const float below = std::max(0.0f, window_.height - bounds.y - bounds.height - theme_.gap);
    const float above = std::max(0.0f, bounds.y - theme_.gap);
    const bool open_above = below < theme_.control_height * std::min<std::size_t>(choices.size(), 5)
        && above > below;
    const auto capacity = static_cast<std::size_t>(
        std::min(8.0f, std::floor((open_above ? above : below) / theme_.control_height)));
    const auto count = std::min(capacity, choices.size());
    if (count == 0) return committed;

    popup_ = widget;
    highlighted_ = highlighted;
    const std::size_t last = std::min(highlighted, choices.size() - 1);
    const std::size_t first = last >= count ? last - count + 1 : 0;
    const float height = static_cast<float>(count) * theme_.control_height;
    const float y = open_above ? bounds.y - theme_.gap - height : bounds.y + bounds.height + theme_.gap;
    const Rect popup{bounds.x, y, bounds.width, height};
    paint({DrawKind::fill, popup, theme_.surface}, true);
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = first + i;
        const Rect option{bounds.x, y + static_cast<float>(i) * theme_.control_height,
            bounds.width, theme_.control_height};
        overlay_hits_.push_back({widget, intersect(option, window_), HitKind::option, index});
        if (index == last || contains(option, pointer_x_, pointer_y_))
            paint({DrawKind::fill, option, theme_.hover}, true);
        label(inset_x(option, 12), choices[index], theme_.text, theme_.font_size, index == selected, true);
    }
    paint({DrawKind::stroke, popup, theme_.focus, 0, 1}, true);
    return committed;
}

bool Ui::list(std::string_view title, std::size_t& selected,
        std::span<const std::string_view> items, std::size_t visible_rows) {
    const Id widget = id(title);
    const std::size_t rows = std::max(std::size_t{1}, std::min(visible_rows, items.size()));
    const float row_height = theme_.control_height;
    label(row(theme_.font_size + 6), title, theme_.text, theme_.font_size, true);
    const Rect bounds = row(static_cast<float>(rows) * row_height);
    auto& state = lists_[widget];
    state.seen = frame_;
    const float max_scroll = items.size() > rows ? static_cast<float>(items.size() - rows) : 0.0f;
    const auto previous = selected;
    for (const Action& action : actions_) {
        if (action.hit.id != widget || items.empty()) continue;
        if (action.kind == Action::Kind::wheel && std::isfinite(action.wheel)) {
            state.scroll = std::clamp(state.scroll - action.wheel * 3, 0.0f, max_scroll);
        } else if (action.kind == Action::Kind::click && action.hit.kind == HitKind::row
                && action.hit.index < items.size()) {
            selected = action.hit.index;
        } else if (action.kind == Action::Kind::key && navigation_key(action.key)) {
            selected = navigate(selected, items.size(), action.key);
            const float selection = static_cast<float>(selected);
            state.scroll = std::clamp(state.scroll,
                std::max(0.0f, selection - static_cast<float>(rows - 1)), selection);
        }
    }
    state.scroll = std::clamp(state.scroll, 0.0f, max_scroll);
    add_hit(widget, bounds, HitKind::list);
    draw_control(bounds, widget);
    const auto first = static_cast<std::size_t>(state.scroll);
    const auto count = std::min(rows, items.size() - std::min(first, items.size()));
    const bool scrollable = max_scroll > 0.0f;
    paint({DrawKind::clip_begin, bounds});
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = first + i;
        const Rect item{bounds.x + 2, bounds.y + static_cast<float>(i) * row_height + 1,
            std::max(0.0f, bounds.width - (scrollable ? 12.0f : 4.0f)), row_height - 2};
        add_hit(widget, item, HitKind::row, index);
        if (index == selected || contains(item, pointer_x_, pointer_y_))
            paint({DrawKind::fill, item, index == selected ? theme_.pressed : theme_.hover, 3});
        label(inset_x(item, 10), items[index], index == selected ? theme_.accent : theme_.text,
            theme_.font_size, index == selected);
    }
    if (scrollable && bounds.width >= 12 && bounds.height > 8) {
        const float track = bounds.height - 8;
        const float thumb = std::clamp(track * (static_cast<float>(rows) / items.size()),
            std::min(12.0f, track), track);
        paint({DrawKind::fill, {bounds.x + bounds.width - 7,
            bounds.y + 4 + (track - thumb) * state.scroll / max_scroll, 3, thumb}, theme_.muted, 2});
    }
    paint({DrawKind::clip_end, bounds});
    return previous != selected;
}

} // namespace aetos
