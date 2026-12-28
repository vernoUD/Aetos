#include <aetos/aetos.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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

bool close(float a, float b) {
    return std::abs(a - b) < 0.01f;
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

void test_frame_layout() {
    aetos::Ui ui;
    ui.begin_frame(1440.0f, 720.0f);
    const auto card_content = ui.canvas(44.0f);
    ui.end_frame();
    check(ui.commands()[1].bounds.width == 560.0f
            && close(card_content.x + card_content.width / 2, 720.0f),
        "the default card keeps the 560-DIP cap and centers its contents");

    auto theme = ui.theme();
    theme.frame_layout = aetos::FrameLayout::full_window;
    ui.set_theme(theme);
    ui.begin_frame(1440.0f, 720.0f);
    const auto full_content = ui.canvas(44.0f);
    ui.end_frame();
    const auto surface = ui.commands()[1].bounds;
    check(surface.x == 0.0f && surface.y == 0.0f && surface.width == 1440.0f && surface.height == 720.0f,
        "the full-window surface uses the entire viewport");
    check(full_content.x == theme.padding && full_content.y == theme.padding
            && full_content.width == 1440.0f - 2 * theme.padding,
        "full-window content uses one inset of theme padding");

    ui.begin_frame(8.0f, 12.0f);
    const auto tiny_content = ui.canvas(44.0f);
    ui.end_frame();
    check(tiny_content.width == 0.0f, "full-window content doesn't acquire a negative width");
}

void test_split_panes() {
    using aetos::EventKind;
    using aetos::Key;
    aetos::Theme theme;
    theme.frame_layout = aetos::FrameLayout::full_window;
    aetos::Ui ui{theme};
    constexpr aetos::Ui::SplitPaneLimits limits{.min_left = 120.0f, .min_right = 180.0f};
    float fraction = 0.5f;
    float width = 720.0f;
    Point mouse{};
    aetos::Rect left, right, after;
    aetos::Ui::Widget left_control, right_control, clipped_control;
    const auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(width, 480.0f, {.pointer_x = mouse.x, .pointer_y = mouse.y, .events = events});
        const bool changed = ui.split_panes("Browser", 120.0f, fraction, limits, [&] {
            check(ui.remaining_height() == 120.0f, "the pane has its own remaining height");
            left = ui.canvas(20.0f);
            left_control = ui.custom("Options", 24.0f);
            (void)ui.canvas(96.0f);
            clipped_control = ui.custom("Outside the pane", 24.0f);
        }, [&] {
            right = ui.canvas(20.0f);
            right_control = ui.custom("Options", 24.0f);
        });
        after = ui.canvas(30.0f);
        ui.end_frame();
        return changed;
    };

    check(!frame(), "initial layout preserves the caller's split fraction");
    check_clips(ui.commands(), 1);
    check(left.y == right.y && left.x + left.width < right.x
            && after.x == left.x && after.y >= left.y + 120.0f
            && close(after.x + after.width, right.x + right.width),
        "the divider separates the panes and subsequent rows use the original layout");

    const float original_width = left.width;
    check(frame({key(Key::tab), key(Key::right)}) && close(left.width, original_width + 8.0f),
        "Tab reaches the divider and an arrow key moves it");
    mouse = {left.x + left.width + 1.0f, left.y + 58.0f};
    const float before_drag = left.width;
    check(!frame({pointer(EventKind::pointer_down, mouse)}) && close(left.width, before_drag),
        "grabbing an edge of the divider keeps the starting width");
    mouse.x += 45.0f;
    check(frame() && close(left.width, before_drag + 45.0f),
        "a held divider follows pointer motion without another button event");
    mouse = {width + 100.0f, 490.0f};
    check(frame({pointer(EventKind::pointer_up, mouse)}) && close(right.width, limits.min_right),
        "the captured release takes effect outside the pane and respects the right minimum");
    check(frame({key(Key::home)}) && close(left.width, limits.min_left),
        "Home moves the divider to the left minimum");
    check(frame({key(Key::end)}) && close(right.width, limits.min_right),
        "End moves the divider to the right minimum");

    mouse = center(left_control.bounds);
    frame({pointer(EventKind::pointer_down, mouse), pointer(EventKind::pointer_up, mouse)});
    check(left_control.activated && !right_control.activated,
        "controls with the same label have separate pane identities");
    mouse = center(clipped_control.bounds);
    frame({pointer(EventKind::pointer_down, mouse), pointer(EventKind::pointer_up, mouse)});
    check(!clipped_control.hovered && !clipped_control.activated,
        "a control below its pane receives no pointer input");

    const float saved = fraction;
    width = 180.0f;
    check(!frame() && fraction == saved && left.width > 0.0f && right.width > 0.0f
            && close(left.width / (left.width + right.width), 0.4f),
        "an infeasible width divides the space proportionally without saving a different fraction");
    mouse = {left.x + left.width + 1.0f, left.y + 58.0f};
    check(!frame({pointer(EventKind::pointer_down, mouse), pointer(EventKind::pointer_up, mouse), key(Key::home)})
            && fraction == saved,
        "a divider with no room to move does not accept resize input");
    width = 720.0f;
    check(!frame() && fraction == saved && close(right.width, limits.min_right),
        "the original fraction applies again when the window grows");
}

void test_responsive_workspace(float width) {
    constexpr std::array<std::string_view, 2> pages{"General", "Display"};
    constexpr std::array<aetos::Ui::Detail, 1> details{{{"Renderer", "Direct2D"}}};
    constexpr std::array<aetos::Ui::Column, 2> columns{{{"Setting", 2.0f}, {"Value", 1.0f}}};
    aetos::Theme theme;
    theme.frame_layout = aetos::FrameLayout::full_window;
    aetos::Ui ui{theme};
    std::size_t page = 0;
    std::size_t scroll_count = 6;
    std::size_t visible_cells = 0;
    aetos::Rect body, first_scroll_row;
    const auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(width, 680.0f, {.events = events});
        ui.sidebar("Workspace", "Layout preview", page, pages);
        ui.details("Inspector", details);
        body = ui.canvas(20.0f);
        visible_cells = 0;
        ui.table("Settings", columns, 100'000, 132.0f, 32.0f, [&](std::size_t, std::size_t) {
            ++visible_cells;
        });
        ui.scroll_region("Options", 72.0f, [&] {
            first_scroll_row = ui.canvas(34.0f);
            for (std::size_t i = 1; i < scroll_count; ++i) (void)ui.canvas(34.0f);
        });
        ui.end_frame();
    };

    frame();
    check_clips(ui.commands(), 2);
    const auto nav = text_bounds(ui, "General");
    const auto backdrop = std::ranges::find_if(ui.commands(), [width](const aetos::DrawCommand& command) {
        if (command.kind != aetos::DrawKind::fill || command.bounds.x != 0.0f || command.bounds.y != 0.0f)
            return false;
        return width >= 864.0f ? command.bounds.width < width && command.bounds.height == 680.0f
                              : command.bounds.width == width && command.bounds.height < 680.0f;
    });
    check(backdrop != ui.commands().end(), "the full-window sidebar draws its responsive navigation backdrop");
    if (width >= 864.0f) {
        const auto inspector = text_bounds(ui, "Inspector");
        check(nav.x + nav.width < body.x && body.x + body.width <= inspector.x,
            "wide navigation and details flank the workspace");
    } else {
        check(nav.y + nav.height <= body.y
                && std::ranges::find(ui.commands(), "Inspector", &aetos::DrawCommand::text) == ui.commands().end(),
            "narrow navigation moves above the workspace and details release their column");
    }
    const auto setting = text_bounds(ui, "Setting");
    const auto value = text_bounds(ui, "Value");
    check(setting.x >= body.x && setting.x + setting.width < value.x
            && value.x + value.width <= body.x + body.width && visible_cells == 6,
        "the table columns stay in the workspace and submit only the visible cells");
    check(first_scroll_row.x == body.x && first_scroll_row.width < body.width,
        "the scroll region fits the workspace and reserves its gutter");

    const auto origin = first_scroll_row.y;
    frame({pointer(aetos::EventKind::wheel, center(first_scroll_row), -10.0f)});
    check(first_scroll_row.y < origin, "a scroll region receives wheel input at this width");
    scroll_count = 1;
    frame();
    check(ui.redraw_needed(), "a viewport whose contents shrink requests a frame at the clamped scroll offset");
    frame();
    check(first_scroll_row.y == origin && !ui.redraw_needed(),
        "the scroll correction settles after an input-free frame");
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

void test_interactive_headers() {
    constexpr std::array<aetos::Ui::Column, 2> columns{{{"Name", 2}, {"Value", 1}}};
    aetos::Ui ui;
    std::optional<std::size_t> activation;
    std::array<aetos::Rect, 2> header_bounds{};
    aetos::Rect after{};
    const auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        activation.reset();
        ui.begin_frame(640, 400, {.events = events});
        ui.table("Sortable", columns, 10'000, 120, 30, [&](std::size_t, std::size_t) {
            ui.text("Cell");
        }, [&](std::size_t col) {
            const auto header = ui.custom("Sort", ui.theme().control_height);
            header_bounds[col] = header.bounds;
            if (header.activated) activation = col;
        });
        after = ui.canvas(20);
        ui.end_frame();
    };
    frame();
    check_clips(ui.commands(), 2);
    check(header_bounds[0].width > header_bounds[1].width
            && header_bounds[0].x + header_bounds[0].width < header_bounds[1].x
            && after.width > header_bounds[0].width,
        "interactive headers use independent cells and restore the layout");
    frame({key(aetos::Key::tab), key(aetos::Key::tab), key(aetos::Key::space)});
    check(activation == 1, "keyboard reaches the second independent table header");
    const auto point = center(header_bounds[0]);
    frame({pointer(aetos::EventKind::pointer_down, point), pointer(aetos::EventKind::pointer_up, point)});
    check(activation == 0, "pointer activates the first table header");
}

} // namespace

int main() {
    test_scroll_and_custom();
    test_columns_and_placeholder();
    test_frame_layout();
    test_split_panes();
    test_responsive_workspace(650.0f);
    test_responsive_workspace(1280.0f);
    test_virtual_table();
    test_interactive_headers();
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
