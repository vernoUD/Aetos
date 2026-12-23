#include <aetos/aetos.hpp>

#include <array>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

void check(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Aetos layout test: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

struct Point { float x{}, y{}; };

Point center(aetos::Rect bounds) {
    return {bounds.x + bounds.width / 2, bounds.y + bounds.height / 2};
}

aetos::Rect text_bounds(const aetos::Ui& ui, std::string_view text) {
    for (const auto& command : ui.commands()) {
        if (command.kind == aetos::DrawKind::text && command.text == text) return command.bounds;
    }
    check(false, text);
    return {};
}

aetos::Event key(aetos::Key key) {
    return {.kind = aetos::EventKind::key, .key = key};
}

aetos::Event pointer(aetos::EventKind kind, Point point, float wheel = 0.0f) {
    return {.kind = kind, .x = point.x, .y = point.y, .wheel = wheel};
}

void check_clips(std::span<const aetos::DrawCommand> commands, std::size_t expected_depth) {
    std::vector<aetos::Rect> clips;
    std::size_t depth = 0;
    for (const auto& command : commands) {
        if (command.kind == aetos::DrawKind::clip_begin) {
            const auto bounds = command.bounds;
            if (!clips.empty()) {
                const auto parent = clips.back();
                check(bounds.x >= parent.x && bounds.y >= parent.y
                        && bounds.x + bounds.width <= parent.x + parent.width + 0.01f
                        && bounds.y + bounds.height <= parent.y + parent.height + 0.01f,
                    "nested clips remain inside their parent");
            }
            clips.push_back(bounds);
            if (clips.size() > depth) depth = clips.size();
        } else if (command.kind == aetos::DrawKind::clip_end) {
            check(!clips.empty(), "every clip end matches a clip begin");
            clips.pop_back();
        }
    }
    check(clips.empty() && depth == expected_depth, "draw commands include balanced clips");
}

void test_scroll_and_custom() {
    aetos::Ui ui;
    Point mouse{};
    aetos::Ui::Widget first{}, second{}, after{};
    const auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(640.0f, 480.0f, {
            .pointer_x = mouse.x, .pointer_y = mouse.y, .events = events,
        });
        ui.scroll_region("Options", 70.0f, [&] {
            first = ui.custom("First action", 44.0f);
            ui.fill(first.bounds, ui.theme().canvas, 4.0f);
            ui.stroke(first.bounds, ui.theme().border);
            ui.line(first.bounds.x, first.bounds.y, first.bounds.x + 8.0f,
                first.bounds.y + 4.0f, ui.theme().text);
            ui.draw_text(first.bounds, "First action", ui.theme().text, ui.theme().font_size);
            second = ui.custom("Second action", 44.0f);
        });
        after = ui.custom("After region", 44.0f);
        ui.end_frame();
    };

    frame();
    check_clips(ui.commands(), 1);
    const float initial_y = first.bounds.y;
    const auto unreachable = center(second.bounds);
    mouse = unreachable;
    frame({pointer(aetos::EventKind::pointer_down, mouse), pointer(aetos::EventKind::pointer_up, mouse)});
    check(!second.hovered && !second.activated, "the clipped-off part of a custom item ignores pointer input");

    const float after_y = after.bounds.y;
    mouse = center(first.bounds);
    frame({pointer(aetos::EventKind::pointer_down, mouse)});
    check(first.hovered && first.focused && first.pressed, "custom items report pointer and focus state");
    frame({pointer(aetos::EventKind::pointer_up, mouse)});
    check(first.activated && !first.pressed, "releasing a custom item activates it once");
    frame({key(aetos::Key::space)});
    check(first.activated, "Space activates the focused custom item");
    frame();
    check(!first.activated, "activation clears on the next frame");

    frame({pointer(aetos::EventKind::wheel, mouse, -10.0f)});
    check(first.bounds.y < initial_y && second.bounds.y + second.bounds.height == initial_y + 70.0f,
        "the wheel scrolls the viewport to the end of its content");
    check(after.bounds.y == after_y, "scrolling leaves the following layout unchanged");
    mouse = center(second.bounds);
    frame({pointer(aetos::EventKind::pointer_down, mouse), pointer(aetos::EventKind::pointer_up, mouse)});
    check(second.activated, "a scrolled custom item receives pointer input at its visible position");
    check(text_bounds(ui, "First action").y == first.bounds.y, "custom text follows the scrolled layout");
}

void test_columns_and_placeholder() {
    aetos::Ui ui;
    std::string query;
    aetos::Rect left{}, right{};
    ui.begin_frame(640, 480);
    ui.columns(0.65f, 16, [&] {
        ui.input_text("Search", query, "Find a setting");
        left = ui.canvas(50);
    }, [&] {
        right = ui.canvas(30);
        ui.draw_text(right, "Inspector", ui.theme().text, 14);
    });
    const auto full = ui.canvas(20);
    ui.end_frame();
    const auto placeholder = text_bounds(ui, "Find a setting");
    check(query.empty() && placeholder.x + placeholder.width <= right.x,
        "the search placeholder is drawn in the left column without changing its value");
    check(left.x + left.width + 16 == right.x && full.x == left.x
            && full.y >= left.y + left.height && full.width > left.width,
        "columns sit side by side and restore the layout below their tallest child");
}

void test_virtual_table() {
    constexpr std::size_t row_count = 100'000;
    constexpr std::array<aetos::Ui::Column, 2> columns{{{"Record", 2.0f}, {"Enabled", 1.0f}}};
    aetos::Ui ui;
    std::vector<std::size_t> visited;
    std::optional<std::size_t> changed;
    bool reverse = false;
    Point mouse{};
    const auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        visited.clear();
        changed.reset();
        ui.begin_frame(640.0f, 480.0f, {
            .pointer_x = mouse.x, .pointer_y = mouse.y, .events = events,
        });
        ui.table("Records", columns, row_count, 156.0f, 40.0f,
            [&](std::size_t row, std::size_t column) {
                const auto record = reverse && row < 2 ? 1 - row : row;
                const std::string record_key = std::to_string(record);
                ui.push_id(record_key);
                if (column == 0) {
                    visited.push_back(row);
                    ui.text(record_key);
                } else {
                    bool enabled = false;
                    if (ui.checkbox("Enable", enabled)) changed = record;
                }
                ui.pop_id();
            });
        ui.button("After table");
        ui.end_frame();
    };

    frame();
    check(visited == std::vector<std::size_t>{0, 1, 2}, "the table submits only the initial visible rows");
    check_clips(ui.commands(), 2);
    const auto header = text_bounds(ui, "Record");
    const auto next = text_bounds(ui, "Enabled");
    check(next.width > 0.0f && header.width > next.width && header.x + header.width < next.x,
        "weighted columns have distinct header cells");

    frame({key(aetos::Key::tab)});
    reverse = true;
    frame();
    frame({key(aetos::Key::space)});
    check(changed == 0, "keyboard focus follows the caller's row identity after reordering");

    mouse = center(text_bounds(ui, "Enable"));
    frame({pointer(aetos::EventKind::wheel, mouse, -2.0f)});
    check(!visited.empty() && visited.front() > 0 && visited.size() <= 4,
        "wheel over a cell scrolls the table with bounded callback count");
    check(text_bounds(ui, "Record").y == header.y, "the table header stays fixed while scrolling");
    check_clips(ui.commands(), 2);

    frame({pointer(aetos::EventKind::wheel, mouse, -1'000'000.0f)});
    check(visited.size() == 3 && visited.back() == row_count - 1,
        "scrolling to the end exposes the final row");
    mouse = center(text_bounds(ui, "Enable"));
    const auto first_record = visited.front();
    frame({pointer(aetos::EventKind::pointer_down, mouse), pointer(aetos::EventKind::pointer_up, mouse)});
    check(changed == first_record, "a scrolled table cell can still be edited by pointer");
}

} // namespace

int main() {
    test_scroll_and_custom();
    test_columns_and_placeholder();
    test_virtual_table();
    aetos::Ui ui;
    constexpr std::array<std::string_view, 2> actions{"Clear", "Reset"};
    const auto frame = [&](std::initializer_list<aetos::Event> events) {
        ui.begin_frame(640, 480, {.events = events});
        const auto choice = ui.popup_menu("Actions", actions);
        ui.end_frame();
        return choice;
    };
    frame({});
    using enum aetos::Key;
    check(frame({key(tab), key(enter)}).has_value() == false, "opening a menu does not choose an action");
    check(frame({key(enter)}) == 0, "the first menu action is returned");
    check(frame({key(enter), key(down), key(escape)}).has_value() == false, "Escape dismisses the menu");
    check(frame({key(enter), key(down), key(enter)}) == 1, "a menu can be reopened without retaining a selection");
}
