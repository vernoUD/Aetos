#include <aetos/aetos.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>

namespace aetos {
namespace {

struct Utf8Scalar {
    std::uint32_t value;
    std::size_t bytes;
};

Utf8Scalar decode_utf8(std::string_view text, std::size_t offset) {
    const auto first = static_cast<unsigned char>(text[offset]);
    if (first < 0x80) return {first, 1};

    const std::size_t bytes = first >= 0xf0 ? 4 : first >= 0xe0 ? 3 : 2;
    if (first < 0xc2 || first > 0xf4 || bytes > text.size() - offset) return {0xfffd, 0};
    std::uint32_t value = first & (0x7f >> bytes);
    for (std::size_t i = 1; i < bytes; ++i) {
        const auto continuation = static_cast<unsigned char>(text[offset + i]);
        if ((continuation & 0xc0) != 0x80) return {0xfffd, 0};
        value = (value << 6) | (continuation & 0x3f);
    }
    if ((bytes == 3 && value < 0x800) || (bytes == 4 && value < 0x10000)
            || (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) {
        return {0xfffd, 0};
    }
    return {value, bytes};
}

bool is_single_line_character(std::uint32_t value) {
    return value >= 0x20 && !(value >= 0x7f && value <= 0x9f) && value != 0x2028 && value != 0x2029;
}

std::size_t next_offset(std::string_view text, std::size_t offset) {
    return offset == text.size() ? offset
        : offset + std::max<std::size_t>(1, decode_utf8(text, offset).bytes);
}

std::size_t previous_offset(std::string_view text, std::size_t offset) {
    if (!offset) return 0;
    const auto limit = offset > 4 ? offset - 4 : 0;
    for (auto start = offset - 1; start > limit; --start) {
        if ((static_cast<unsigned char>(text[start]) & 0xc0) != 0x80)
            return next_offset(text, start) == offset ? start : offset - 1;
    }
    return next_offset(text, limit) == offset ? limit : offset - 1;
}

std::string single_line(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t offset = 0; offset < text.size();) {
        const auto scalar = decode_utf8(text, offset);
        if (!scalar.bytes) {
            ++offset;
            continue;
        }
        if (is_single_line_character(scalar.value)) result.append(text.substr(offset, scalar.bytes));
        offset += scalar.bytes;
    }
    return result;
}

std::string_view encode_utf8(char32_t value, std::array<char, 4>& bytes) {
    if (!is_single_line_character(value) || (value >= 0xd800 && value <= 0xdfff)
            || value > 0x10ffff) return {};
    if (value <= 0x7f) {
        bytes[0] = static_cast<char>(value);
        return {bytes.data(), 1};
    }
    const std::size_t count = value <= 0x7ff ? 2 : value <= 0xffff ? 3 : 4;
    for (auto i = count - 1; i > 0; --i) {
        bytes[i] = static_cast<char>(0x80 | (value & 0x3f));
        value >>= 6;
    }
    const auto prefix = (0xffu << (8 - count)) & 0xffu;
    bytes[0] = static_cast<char>(prefix | value);
    return {bytes.data(), count};
}

bool is_decimal_draft(std::string_view text) {
    if (!text.empty() && text.front() == '-') text.remove_prefix(1);
    return std::ranges::all_of(text, [](char character) { return character >= '0' && character <= '9'; });
}

float fallback_width(std::string_view text, float font_size) {
    float width = 0;
    for (std::size_t offset = 0; offset < text.size();) {
        const auto scalar = decode_utf8(text, offset);
        const auto value = scalar.value;
        if (value == ' ' || value == 'i' || value == 'l' || value == '.' || value == ',')
            width += font_size * 0.32f;
        else if (value >= 0x2e80 || value == 'm' || value == 'w' || value == 'M' || value == 'W')
            width += font_size * 0.90f;
        else if (!(value >= 0x300 && value <= 0x36f))
            width += font_size * 0.55f;
        offset += std::max<std::size_t>(1, scalar.bytes);
    }
    return width;
}

std::size_t closest_offset(std::string_view text, float x, const auto& measure) {
    if (x <= 0.0f || text.empty()) return 0;
    std::size_t lower = 0;
    std::size_t upper = text.size();
    if (x >= measure(text)) return upper;
    for (;;) {
        auto middle = lower + (upper - lower) / 2;
        while (middle > lower && (static_cast<unsigned char>(text[middle]) & 0xc0) == 0x80)
            --middle;
        if (middle <= lower) middle = next_offset(text, lower);
        if (middle >= upper) break;
        if (measure(text.substr(0, middle)) <= x) lower = middle;
        else upper = middle;
    }
    const float before = measure(text.substr(0, lower));
    const float after = measure(text.substr(0, upper));
    return x - before < after - x ? lower : upper;
}

} // namespace

float Ui::measure_text(std::string_view value, float size) const {
    if (value.empty()) return 0.0f;
    if (metrics_.width) {
        const float width = metrics_.width(metrics_.context, value, size);
        if (std::isfinite(width) && width >= 0.0f) return width;
    }
    return fallback_width(value, size);
}

bool Ui::edit_text(std::string_view title, std::string& value, TextEdit& state, bool numeric,
        std::string_view placeholder) {
    const Id widget = id(title);
    const Rect bounds = row(theme_.control_height);
    const float caption_width = title.empty() ? 0.0f : bounds.width * 0.40f;
    const Rect field{bounds.x + caption_width, bounds.y, bounds.width - caption_width, bounds.height};
    constexpr float padding = 8.0f;
    const Rect clip{field.x + padding, field.y + 1,
        std::max(0.0f, field.width - 2 * padding), std::max(0.0f, field.height - 2)};
    const bool focused = focus_ == widget;
    const auto measure = [&](std::string_view text) {
        return measure_text(text, theme_.font_size);
    };
    state.seen = frame_;
    if (state.saved != value) {
        state.saved = value;
        state.cursor = state.anchor = value.size();
        state.undo.clear();
        state.redo.clear();
    }

    const auto remember = [&](std::vector<TextSnapshot>& history) {
        constexpr std::size_t limit = 32;
        if (history.size() == limit) history.erase(history.begin());
        history.push_back({value, state.cursor, state.anchor});
    };
    const auto restore = [&](std::vector<TextSnapshot>& from, std::vector<TextSnapshot>& to) {
        if (from.empty()) return;
        remember(to);
        value = std::move(from.back().value);
        state.cursor = from.back().cursor;
        state.anchor = from.back().anchor;
        from.pop_back();
    };
    const auto replace = [&](std::size_t first, std::size_t last, std::string_view replacement) {
        const auto count = last - first;
        if (numeric && !is_decimal_draft(std::string(value).replace(first, count, replacement))) return;
        if (std::string_view(value).substr(first, count) != replacement) {
            remember(state.undo);
            state.redo.clear();
            value.replace(first, count, replacement);
        }
        state.cursor = state.anchor = first + replacement.size();
    };

    for (const Action& action : actions_) {
        if (action.hit.id != widget) continue;
        const auto first = std::min(state.cursor, state.anchor);
        const auto last = std::max(state.cursor, state.anchor);
        if (action.kind == Action::Kind::press || action.kind == Action::Kind::release) {
            state.cursor = closest_offset(value, action.x - action.hit.bounds.x - padding + state.scroll,
                measure);
            if (action.kind == Action::Kind::press && !action.shift) state.anchor = state.cursor;
            continue;
        }
        if (action.kind == Action::Kind::text) {
            std::array<char, 4> encoded{};
            const auto character = encode_utf8(action.character, encoded);
            if (!character.empty()) replace(first, last, character);
            continue;
        }
        if (action.kind != Action::Kind::key) continue;
        if (action.ctrl) {
            switch (action.key) {
            case Key::a:
                state.anchor = 0;
                state.cursor = value.size();
                continue;
            case Key::c:
            case Key::x:
                if (clipboard_.write && first != last) {
                    const bool copied = clipboard_.write(clipboard_.context,
                        std::string_view(value).substr(first, last - first));
                    if (copied && action.key == Key::x) replace(first, last, {});
                }
                continue;
            case Key::v:
                if (clipboard_.read) {
                    const auto text = single_line(clipboard_.read(clipboard_.context));
                    if (!text.empty()) replace(first, last, text);
                }
                continue;
            case Key::z:
                if (action.shift) restore(state.redo, state.undo);
                else restore(state.undo, state.redo);
                continue;
            case Key::y:
                restore(state.redo, state.undo);
                continue;
            default:
                break;
            }
        }
        switch (action.key) {
        case Key::left:
            state.cursor = !action.shift && first != last ? first : previous_offset(value, state.cursor);
            break;
        case Key::right:
            state.cursor = !action.shift && first != last ? last : next_offset(value, state.cursor);
            break;
        case Key::home:
            state.cursor = 0;
            break;
        case Key::end:
            state.cursor = value.size();
            break;
        case Key::backspace:
            replace(first != last ? first : previous_offset(value, first), last, {});
            continue;
        case Key::del:
            replace(first, first != last ? last : next_offset(value, last), {});
            continue;
        default:
            continue;
        }
        if (!action.shift) state.anchor = state.cursor;
    }

    if (focused && pressed_ && pressed_->id == widget) {
        state.cursor = closest_offset(value, pointer_x_ - pressed_->bounds.x - padding + state.scroll, measure);
    }

    const bool changed = state.saved != value;
    if (changed) state.saved = value;
    add_hit(widget, field);
    label({bounds.x, bounds.y, std::max(0.0f, caption_width - padding), bounds.height},
        title, theme_.text, theme_.font_size);
    draw_control(field, widget);

    const auto first = std::min(state.cursor, state.anchor);
    const auto last = std::max(state.cursor, state.anchor);
    std::string composition;
    if (focused) {
        for (char32_t character : composition_) {
            std::array<char, 4> encoded{};
            composition.append(encode_utf8(character, encoded));
        }
    }
    std::string preedit;
    std::string_view display = value;
    std::size_t caret = state.cursor;
    if (!composition.empty()) {
        preedit.assign(value).replace(first, last - first, composition);
        display = preedit;
        caret = first + composition.size();
    }
    const float caret_x = focused ? measure(display.substr(0, caret)) : 0.0f;
    const float text_width = focused ? measure(display) : 0.0f;
    if (focused && clip.width > 0.0f) {
        const float visible_width = std::max(0.0f, clip.width - 1);
        const float max_scroll = std::max(0.0f, text_width - visible_width);
        state.scroll = std::clamp(state.scroll, std::max(0.0f, caret_x - visible_width), caret_x);
        state.scroll = std::min(state.scroll, max_scroll);
    } else {
        state.scroll = 0.0f;
    }
    if (clip.width <= 0.0f || clip.height <= 0.0f) return changed;

    const float origin = clip.x - state.scroll;
    const float line_top = field.y + std::max(1.0f, (field.height - theme_.font_size) / 2);
    const float line_height = std::min(theme_.font_size, std::max(0.0f, field.y + field.height - 1 - line_top));
    paint({DrawKind::clip_begin, clip});
    if (focused && first != last && composition.empty()) {
        const float left = measure(display.substr(0, first));
        const float right = measure(display.substr(0, last));
        Color selection = theme_.accent;
        selection.a = static_cast<std::uint8_t>(selection.a / 3);
        paint({DrawKind::fill, {origin + left, line_top, std::max(0.0f, right - left), line_height},
            selection});
    }
    const auto shown = display.empty() ? placeholder : display;
    label({origin, field.y, std::max(clip.width + state.scroll, text_width + 2), field.height},
        shown, display.empty() ? theme_.muted : theme_.text, theme_.font_size);
    if (focused) {
        if (!composition.empty()) {
            const float underline = measure(display.substr(0, first));
            paint({DrawKind::line, {origin + underline, line_top + line_height + 1,
                caret_x - underline, 0}, theme_.accent, 0, 1});
        }
        const Rect caret_bounds{origin + caret_x, line_top, 1, line_height};
        caret_rect_ = caret_bounds;
        paint({DrawKind::fill, caret_bounds, theme_.focus});
    }
    paint({DrawKind::clip_end, clip});
    return changed;
}

bool Ui::input_text(std::string_view title, std::string& value, std::string_view placeholder) {
    return edit_text(title, value, edits_[id(title)], false, placeholder);
}

bool Ui::input_int(std::string_view title, int& value, int minimum, int maximum) {
    if (minimum > maximum) std::swap(minimum, maximum);
    const Id widget = id(title);
    auto& state = edits_[widget];
    const bool pending_edit = std::ranges::any_of(actions_, [widget](const Action& action) {
        return action.hit.id == widget && (action.kind == Action::Kind::text || action.kind == Action::Kind::key);
    });
    if (state.numeric_value != value || (focus_ != widget && !pending_edit)) {
        std::array<char, 32> number{};
        const auto result = std::to_chars(number.data(), number.data() + number.size(), value);
        state.numeric.assign(number.data(), static_cast<std::size_t>(result.ptr - number.data()));
        state.numeric_value = value;
    }
    if (!edit_text(title, state.numeric, state, true)) return false;

    int number{};
    const auto end = state.numeric.data() + state.numeric.size();
    const auto result = std::from_chars(state.numeric.data(), end, number);
    if (result.ptr != end || result.ec == std::errc::invalid_argument) return false;
    if (result.ec == std::errc::result_out_of_range)
        number = state.numeric.front() == '-' ? minimum : maximum;
    const int next = std::clamp(number, minimum, maximum);
    const bool changed = value != next;
    value = next;
    state.numeric_value = value;
    return changed;
}

bool Ui::slider(std::string_view title, float& value, float minimum, float maximum) {
    if (minimum > maximum) std::swap(minimum, maximum);
    const Id widget = id(title);
    const Rect bounds = row(theme_.control_height);
    const float caption_width = title.empty() ? 0.0f : bounds.width * 0.40f;
    const float value_width = title.empty() ? 0.0f : std::min(70.0f, bounds.width * 0.18f);
    const Rect control{bounds.x + caption_width, bounds.y,
        std::max(0.0f, bounds.width - caption_width - value_width - 8), bounds.height};
    const auto thumb_width = [](Rect track) {
        return std::min({12.0f, track.width / 2, std::max(0.0f, track.height)});
    };
    const bool interactive = std::isfinite(minimum) && std::isfinite(maximum)
        && maximum > minimum && control.width > 0.0f;
    const double range = interactive ? static_cast<double>(maximum) - minimum : 0.0;
    bool changed = false;
    const auto set = [&](double next) {
        const auto adjusted = static_cast<float>(std::clamp(next,
            static_cast<double>(minimum), static_cast<double>(maximum)));
        changed |= value != adjusted;
        value = adjusted;
    };
    const auto point = [&](float pointer, Rect hit) {
        if (std::isfinite(pointer) && hit.width > 0.0f) {
            const float thumb = thumb_width(hit);
            const float t = std::clamp((pointer - hit.x - thumb / 2) / (hit.width - thumb), 0.0f, 1.0f);
            set(std::lerp(static_cast<double>(minimum), static_cast<double>(maximum), t));
        }
    };
    if (interactive) {
        for (const Action& action : actions_) {
            if (action.hit.id != widget) continue;
            if (action.kind == Action::Kind::release) {
                point(action.x, action.hit.bounds);
            } else if (action.kind == Action::Kind::key) {
                const float current = std::isfinite(value) ? value : minimum;
                const double step = range * (action.shift ? 0.10 : 0.01);
                switch (action.key) {
                case Key::left:
                case Key::down:
                    set(current - step);
                    break;
                case Key::right:
                case Key::up:
                    set(current + step);
                    break;
                case Key::home:
                    set(minimum);
                    break;
                case Key::end:
                    set(maximum);
                    break;
                default:
                    break;
                }
            }
        }
        if (pressed_ && pressed_->id == widget) point(pointer_x_, pressed_->bounds);
        add_hit(widget, control);
    }

    label({bounds.x, bounds.y, std::max(0.0f, caption_width - 8), bounds.height},
        title, theme_.text, theme_.font_size);
    if (control.width > 0.0f) {
        const float ratio = interactive && std::isfinite(value)
            ? static_cast<float>(std::clamp((static_cast<double>(value) - minimum) / range, 0.0, 1.0))
            : 0.0f;
        const float thumb = thumb_width(control);
        const float center = control.x + thumb / 2 + (control.width - thumb) * ratio;
        const float center_y = control.y + control.height / 2;
        const float line_height = std::min(4.0f, control.height);
        const Rect track{control.x, center_y - line_height / 2, control.width, line_height};
        paint({DrawKind::fill, track, theme_.border, line_height / 2});
        if (ratio > 0.0f) {
            paint({DrawKind::fill, {track.x, track.y, center - track.x, track.height},
                theme_.accent, line_height / 2});
        }
        paint({DrawKind::fill, {center - thumb / 2, center_y - thumb / 2, thumb, thumb},
            theme_.accent, thumb / 2});
        if (focus_ == widget) paint({DrawKind::stroke, control, theme_.focus, theme_.radius, 2});
    }
    if (value_width > 0.0f && std::isfinite(value)) {
        std::array<char, 32> text{};
        const auto result = std::to_chars(text.data(), text.data() + text.size(), value, std::chars_format::general, 5);
        if (result.ec == std::errc{}) {
            label({bounds.x + bounds.width - value_width, bounds.y, value_width, bounds.height},
                {text.data(), static_cast<std::size_t>(result.ptr - text.data())}, theme_.muted, theme_.font_size);
        }
    }
    return changed;
}

} // namespace aetos
