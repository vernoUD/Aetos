#include <aetos/aetos.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <span>
#include <string_view>

namespace {

void check(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Aetos smoke test: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

const aetos::DrawCommand* find_text(const aetos::Ui& ui, std::string_view label) {
    for (const auto& command : ui.commands()) {
        if (command.kind == aetos::DrawKind::text && command.text == label) {
            return &command;
        }
    }
    return nullptr;
}

aetos::Rect text_bounds(const aetos::Ui& ui, std::string_view label) {
    const auto* command = find_text(ui, label);
    check(command != nullptr, label);
    return command->bounds;
}

aetos::Event key(aetos::Key value, bool shift = false) {
    return {.kind = aetos::EventKind::key, .key = value, .shift = shift};
}

constexpr std::array<std::string_view, 3> densities{
    "Comfortable", "Compact", "Spacious",
};
constexpr std::array<std::string_view, 8> projects{
    "Project 1", "Project 2", "Project 3", "Project 4",
    "Project 5", "Project 6", "Project 7", "Project 8",
};

struct SettingsPanel {
    aetos::Ui ui;
    bool show_grid = false;
    std::size_t density = 0;
    std::size_t selected_project = 0;
    int apply_count = 0;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;

    void frame(std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(640.0f, 480.0f, {
            .pointer_x = pointer_x,
            .pointer_y = pointer_y,
            .events = std::span{events.begin(), events.size()},
        });
        ui.heading("Settings");
        ui.checkbox("Show grid", show_grid);
        ui.combo("Density", density, densities);
        ui.list("Recent projects", selected_project, projects, 3);
        if (ui.button("Apply")) {
            ++apply_count;
        }
        ui.end_frame();
    }

    void move_pointer_to(std::string_view label) {
        const auto bounds = text_bounds(ui, label);
        pointer_x = bounds.x + 1.0f;
        pointer_y = bounds.y + 1.0f;
    }

    void click(std::string_view label) {
        move_pointer_to(label);
        frame({{.kind = aetos::EventKind::pointer_down, .x = pointer_x, .y = pointer_y}});
        frame({{.kind = aetos::EventKind::pointer_up, .x = pointer_x, .y = pointer_y}});
    }
};

void test_pointer() {
    SettingsPanel panel;
    panel.frame();

    panel.click("Show grid");
    check(panel.show_grid, "pointer toggles the checkbox");

    panel.click("Density");
    check(find_text(panel.ui, "Compact"), "pointer opens the combo");
    panel.click("Compact");
    check(panel.density == 1, "pointer selects a combo option");
    check(!find_text(panel.ui, "Spacious"), "pointer selection dismisses the combo");

    panel.click("Project 2");
    check(panel.selected_project == 1, "pointer selects a visible list row");

    check(!find_text(panel.ui, "Project 8"), "the list starts with its first rows visible");
    panel.move_pointer_to("Project 2");
    panel.frame({{
        .kind = aetos::EventKind::wheel,
        .x = panel.pointer_x,
        .y = panel.pointer_y,
        .wheel = -20.0f,
    }});
    check(find_text(panel.ui, "Project 8"), "wheel exposes the final list row");
    check(panel.selected_project == 1, "wheel preserves list selection");
    panel.click("Project 8");
    check(panel.selected_project == 7, "pointer selects a scrolled list row");

    panel.click("Apply");
    panel.frame();
    check(panel.apply_count == 1, "pointer activates the button once");
}

void test_keyboard() {
    SettingsPanel panel;
    panel.frame();

    panel.frame({key(aetos::Key::tab)});
    panel.frame({key(aetos::Key::space)});
    check(panel.show_grid, "Tab and Space operate the checkbox");

    panel.frame({key(aetos::Key::tab)});
    panel.frame({key(aetos::Key::enter)});
    check(find_text(panel.ui, "Compact"), "Enter opens the focused combo");
    panel.frame({key(aetos::Key::down)});
    panel.frame({key(aetos::Key::escape)});
    check(panel.density == 0, "Escape leaves the combo value unchanged");
    check(!find_text(panel.ui, "Compact"), "Escape dismisses the combo");

    panel.frame({key(aetos::Key::enter)});
    check(find_text(panel.ui, "Compact"), "Escape preserves combo focus");
    panel.frame({key(aetos::Key::down)});
    panel.frame({key(aetos::Key::enter)});
    check(panel.density == 1, "arrows and Enter select a combo option");

    panel.frame({key(aetos::Key::tab, true)});
    panel.frame({key(aetos::Key::space)});
    check(!panel.show_grid, "Shift+Tab returns focus to the previous control");
}

void test_scoped_ids() {
    aetos::Ui ui;
    constexpr std::array<std::string_view, 2> edit_options{"Edit default", "Edit alternate"};
    constexpr std::array<std::string_view, 2> view_options{"View default", "View alternate"};
    std::size_t edit_selection = 0;
    std::size_t view_selection = 0;

    auto submit_combo = [&](std::string_view scope, std::size_t& selection, auto& options) {
        ui.push_id(scope);
        ui.combo("Mode", selection, options);
        ui.pop_id();
    };
    auto frame = [&](std::initializer_list<aetos::Event> events, bool reverse = false) {
        ui.begin_frame(640.0f, 480.0f, {.events = std::span{events.begin(), events.size()}});
        if (reverse) {
            submit_combo("view", view_selection, view_options);
            submit_combo("edit", edit_selection, edit_options);
        } else {
            submit_combo("edit", edit_selection, edit_options);
            submit_combo("view", view_selection, view_options);
        }
        ui.end_frame();
    };

    frame({});
    frame({key(aetos::Key::tab)});
    frame({key(aetos::Key::tab)});
    frame({}, true);
    frame({key(aetos::Key::enter)}, true);
    check(!find_text(ui, "Edit alternate"), "same-label combos have separate identities");
    check(find_text(ui, "View alternate"), "the focused combo follows its scope when reordered");
    frame({key(aetos::Key::down)}, true);
    frame({key(aetos::Key::enter)}, true);
    check(edit_selection == 0 && view_selection == 1, "only the focused combo changes value");
}

void test_accumulated_events() {
    SettingsPanel panel;
    panel.frame();
    panel.frame({
        key(aetos::Key::tab), key(aetos::Key::space),
        key(aetos::Key::tab), key(aetos::Key::enter),
        key(aetos::Key::down), key(aetos::Key::enter),
        key(aetos::Key::tab), key(aetos::Key::tab), key(aetos::Key::enter),
    });
    check(panel.show_grid, "a batched key event toggles the checkbox");
    check(panel.density == 1, "a combo commits before later events move focus");
    check(panel.apply_count == 1, "later activation reaches the Apply button");
}

void test_sidebar_and_toggle() {
    aetos::Ui ui;
    constexpr std::array<std::string_view, 2> pages{"General", "Display"};
    std::size_t active_page = 0;
    bool start_maximized = false;
    bool show_guides = false;
    int navigation_changes = 0;
    int toggle_changes = 0;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;

    auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(1000.0f, 600.0f, {
            .pointer_x = pointer_x,
            .pointer_y = pointer_y,
            .events = std::span{events.begin(), events.size()},
        });
        if (ui.sidebar("Aetos", "Preferences", active_page, pages)) {
            ++navigation_changes;
        }
        if (active_page == 0) {
            ui.section("Window behavior");
            if (ui.toggle("Start maximized", "Fill the available window area.", start_maximized)) {
                ++toggle_changes;
            }
        } else {
            ui.section("Editor canvas");
            if (ui.toggle("Show guides", "Draw alignment guides on the canvas.", show_guides)) {
                ++toggle_changes;
            }
        }
        ui.end_frame();
    };

    auto click = [&](std::string_view label) {
        const auto bounds = text_bounds(ui, label);
        pointer_x = bounds.x + 1.0f;
        pointer_y = bounds.y + 1.0f;
        frame({{.kind = aetos::EventKind::pointer_down, .x = pointer_x, .y = pointer_y}});
        frame({{.kind = aetos::EventKind::pointer_up, .x = pointer_x, .y = pointer_y}});
    };

    frame();
    check(find_text(ui, "Start maximized"), "the initial sidebar page submits its controls");
    check(navigation_changes == 0, "initial sidebar rendering preserves the active page");

    frame({key(aetos::Key::tab)});
    frame({key(aetos::Key::tab)});
    check(active_page == 0, "Tab focus alone preserves the active page");
    frame({key(aetos::Key::enter)});
    check(active_page == 1 && navigation_changes == 1, "Enter activates the focused sidebar page");
    check(!find_text(ui, "Start maximized") && find_text(ui, "Show guides"),
        "sidebar activation replaces the page content");

    frame({key(aetos::Key::tab)});
    frame({key(aetos::Key::space)});
    check(show_guides && toggle_changes == 1, "Tab reaches the page toggle and Space operates it");
    check(!start_maximized, "keyboard changes only the current page toggle");

    click("General");
    check(active_page == 0 && navigation_changes == 2, "pointer activates a sidebar page");
    click("Start maximized");
    check(start_maximized && toggle_changes == 2, "pointer toggles the visible page control once");
    click("General");
    check(navigation_changes == 2, "activating an already selected sidebar page leaves it unchanged");
    click("Display");
    check(active_page == 1 && navigation_changes == 3, "pointer can return to the other sidebar page");
    check(start_maximized && show_guides && toggle_changes == 2, "page transitions preserve toggle values");
}

void test_segmented_centering(aetos::Theme theme) {
    constexpr std::array<std::string_view, 2> options{"Blue", "Extra long caption"};
    constexpr std::array<aetos::Color, 1> swatches{{{19, 101, 165}}};
    const auto measure = [](void*, std::string_view label, float) { return 7.0f * label.size(); };
    aetos::Ui ui{theme};
    std::size_t selected = 0;
    const auto frame = [&](float width, std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(width, 480, {.events = events, .metrics = {nullptr, measure}});
        const bool changed = ui.segmented("Accent", selected, options, swatches);
        ui.end_frame();
        return changed;
    };
    const auto track_bounds = [&] {
        const auto commands = ui.commands();
        const auto track = std::ranges::find_if(commands, [&](const aetos::DrawCommand& command) {
            return command.kind == aetos::DrawKind::fill && command.bounds.height == theme.control_height;
        });
        check(track != commands.end(), "segmented control has a track");
        return track->bounds;
    };
    const auto swatch_bounds = [&]() -> std::optional<aetos::Rect> {
        for (const auto& command : ui.commands()) {
            if (command.kind == aetos::DrawKind::fill && command.color.r == swatches[0].r
                    && command.color.g == swatches[0].g && command.color.b == swatches[0].b) {
                return command.bounds;
            }
        }
        return {};
    };
    const auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };

    frame(640);
    const auto track = track_bounds();
    const float item_width = (track.width - 6) / 2;
    const auto swatch = swatch_bounds();
    const auto first = text_bounds(ui, options[0]);
    const auto second = text_bounds(ui, options[1]);
    check(swatch && near((swatch->x + first.x + measure(nullptr, options[0], 0)) / 2,
              track.x + 3 + item_width / 2),
        "the swatch and label are centered together");
    check(near(second.x + measure(nullptr, options[1], 0) / 2, track.x + 3 + item_width * 1.5f),
        "a plain segmented label is centered");

    const float x = track.x + track.width - 5;
    const float y = track.y + track.height / 2;
    check(frame(640, {{.kind = aetos::EventKind::pointer_down, .x = x, .y = y},
                         {.kind = aetos::EventKind::pointer_up, .x = x, .y = y}})
            && selected == 1 && near(text_bounds(ui, options[1]).x, second.x),
        "clicking beyond the caption selects the segment without moving the labels");

    frame(164);
    const auto narrow_track = track_bounds();
    const auto clipped = text_bounds(ui, options[1]);
    check(!swatch_bounds() && clipped.x >= narrow_track.x + narrow_track.width / 2
            && clipped.x + clipped.width <= narrow_track.x + narrow_track.width
            && clipped.width < measure(nullptr, options[1], 0),
        "narrow segments keep long captions within their own bounds and omit swatches that do not fit");
}

void test_segmented_and_action_bar() {
    using FooterAction = aetos::Ui::FooterAction;
    constexpr std::array<std::string_view, 3> options{"System", "Light", "Dark"};
    constexpr std::string_view unchanged_status = "Preview is up to date";
    constexpr std::string_view pending_status = "Preview changes pending";
    aetos::Ui ui;
    std::size_t selected = 0;
    bool pending = false;
    bool selected_changed = false;
    auto action = FooterAction::none;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;

    auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(1100.0f, 700.0f, {
            .pointer_x = pointer_x,
            .pointer_y = pointer_y,
            .events = std::span{events.begin(), events.size()},
        });
        selected_changed = ui.segmented("Appearance", selected, options);
        action = ui.action_bar(pending ? pending_status : unchanged_status, pending);
        ui.end_frame();
    };
    auto click = [&](std::string_view label) {
        const auto bounds = text_bounds(ui, label);
        pointer_x = bounds.x + 1.0f;
        pointer_y = bounds.y + 1.0f;
        frame({{.kind = aetos::EventKind::pointer_down, .x = pointer_x, .y = pointer_y}});
        frame({{.kind = aetos::EventKind::pointer_up, .x = pointer_x, .y = pointer_y}});
    };

    frame();
    for (const auto option : options) {
        check(find_text(ui, option), option);
    }
    check(find_text(ui, unchanged_status), "the action bar renders its current status");
    check(!selected_changed && action == FooterAction::none, "drawing leaves values and actions unchanged");

    frame({key(aetos::Key::tab)});
    frame({key(aetos::Key::tab)});
    check(selected == 0 && !selected_changed, "Tab focuses segments without selecting them");
    frame({key(aetos::Key::space)});
    check(selected == 1 && selected_changed, "Space selects the focused segment");
    click("Dark");
    check(selected == 2 && selected_changed, "pointer selects the clicked segment");
    click("Dark");
    check(selected == 2 && !selected_changed, "clicking the selected segment preserves the value");

    frame({key(aetos::Key::tab)});
    frame({key(aetos::Key::enter)});
    check(selected == 0 && selected_changed && action == FooterAction::none,
        "Tab wraps from the last segment past unavailable actions");
    click("Discard");
    check(action == FooterAction::none, "Discard ignores pointer input with no pending changes");
    click("Apply preview");
    check(action == FooterAction::none, "Apply preview ignores pointer input with no pending changes");

    pending = true;
    frame();
    check(find_text(ui, pending_status) && !find_text(ui, unchanged_status),
        "the action bar reflects updated pending status");
    click("Dark");
    frame({key(aetos::Key::tab)});
    frame({key(aetos::Key::enter)});
    check(action == FooterAction::reset, "Discard receives keyboard focus and requests a reset");
    frame({key(aetos::Key::tab)});
    frame({key(aetos::Key::space)});
    check(action == FooterAction::apply, "Apply preview receives keyboard focus and requests an apply");
    click("Discard");
    check(action == FooterAction::reset, "Discard responds to a click while changes are pending");
    click("Apply preview");
    check(action == FooterAction::apply, "Apply preview responds to a click while changes are pending");
    frame();
    check(action == FooterAction::none, "actions are delivered once per activation");
}

struct MotionDrawing {
    int check_segments = 0;
    float check_length = 0.0f;
    float thumb_center = 0.0f;
};

struct AnimatedControls {
    aetos::Ui ui{};
    bool checked = false;
    bool switched = false;

    void frame(float delta, std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(640.0f, 480.0f, {
            .events = std::span{events.begin(), events.size()},
        }, delta);
        ui.checkbox("Show grid", checked);
        ui.toggle("Show guides", "Draw alignment guides.", switched);
        ui.end_frame();
    }

    void turn_on(float delta) {
        frame(delta, {key(aetos::Key::tab), key(aetos::Key::space),
            key(aetos::Key::tab), key(aetos::Key::space)});
    }

    MotionDrawing drawing() const {
        MotionDrawing drawing;
        bool saw_thumb = false;
        for (const auto& command : ui.commands()) {
            if (command.kind == aetos::DrawKind::line) {
                ++drawing.check_segments;
                drawing.check_length += std::hypot(command.bounds.width, command.bounds.height);
            }
            if (command.kind == aetos::DrawKind::fill && command.bounds.width == 12.0f
                    && command.bounds.height == 12.0f && command.radius == 6.0f) {
                drawing.thumb_center = command.bounds.x + command.bounds.width / 2;
                saw_thumb = true;
            }
        }
        check(saw_thumb, "the switch draws its thumb");
        return drawing;
    }
};

void test_control_motion() {
    AnimatedControls controls;
    controls.frame(0.0f);
    check(!controls.ui.animation_active() && !controls.ui.redraw_needed(), "resting controls let a host idle");
    const auto off = controls.drawing();
    check(off.check_segments == 0, "an unchecked checkbox draws no checkmark");

    controls.turn_on(0.03f);
    check(controls.ui.animation_active() && controls.ui.redraw_needed(), "a transition schedules another frame");
    const auto moving = controls.drawing();
    check(controls.checked && controls.switched, "motion updates both application values immediately");
    controls.frame(0.25f);
    check(!controls.ui.animation_active() && !controls.ui.redraw_needed(), "the final animation frame can idle");
    const auto on = controls.drawing();
    check(on.check_segments == 2 && on.check_length > 0.0f, "the settled checkmark has two line segments");
    check(!find_text(controls.ui, "\xE2\x9C\x93"), "the checkmark does not need a text glyph");
    check(moving.check_length > 0.0f && moving.check_length < on.check_length,
        "the checkmark is partially drawn shortly after activation");
    check(off.thumb_center < moving.thumb_center && moving.thumb_center < on.thumb_center,
        "the switch thumb moves between its endpoints");

    AnimatedControls initially_on{.checked = true, .switched = true};
    initially_on.frame(0.0f);
    const auto initial = initially_on.drawing();
    check(initial.check_segments == on.check_segments && initial.check_length == on.check_length,
        "an initially checked checkbox draws the full checkmark on the first frame");
    check(initial.thumb_center == on.thumb_center, "an initially enabled switch starts at its endpoint");

    aetos::Theme reduced_theme;
    reduced_theme.motion_seconds = 0.0f;
    AnimatedControls reduced{.ui = aetos::Ui{reduced_theme}};
    reduced.frame(0.0f);
    reduced.turn_on(0.0f);
    check(!reduced.ui.animation_active(), "reduced motion needs no animation frame");
    const auto snapped = reduced.drawing();
    check(snapped.check_segments == on.check_segments && snapped.check_length == on.check_length,
        "the checkmark snaps into place with reduced motion and zero delta");
    check(snapped.thumb_center == on.thumb_center, "the switch snaps with reduced motion and zero delta");

    const auto sample_at = [](float delta, int frames) {
        AnimatedControls controls;
        controls.frame(0.0f);
        controls.turn_on(delta);
        for (int frame = 1; frame < frames; ++frame) {
            controls.frame(delta);
        }
        return controls.drawing();
    };
    const auto hz60 = sample_at(1.0f / 60.0f, 3);
    const auto hz120 = sample_at(1.0f / 120.0f, 6);
    check(std::abs(hz60.check_length - hz120.check_length) < 0.01f,
        "the checkmark covers the same distance at equal elapsed time at 60 and 120 Hz");
    check(std::abs(hz60.thumb_center - hz120.thumb_center) < 0.01f,
        "the switch thumb reaches the same position at equal elapsed time at 60 and 120 Hz");

    aetos::Ui hover_ui;
    bool checked = false;
    const auto draw_hover = [&](aetos::Input input, float delta) {
        hover_ui.begin_frame(640, 480, input, delta);
        hover_ui.checkbox("Hover", checked);
        hover_ui.end_frame();
        return hover_ui.animation_active();
    };
    check(!draw_hover({}, 0), "the checkbox starts at rest");
    const auto bounds = text_bounds(hover_ui, "Hover");
    const aetos::Input hover{.pointer_x = bounds.x + 1, .pointer_y = bounds.y + 1};
    check(draw_hover(hover, 0.01f), "pointer movement alone starts a hover transition");
    check(!draw_hover(hover, 0.25f), "the hover transition settles");
    check(draw_hover({}, 0.01f), "leaving starts a transition back to rest");
    hover_ui.begin_frame(640, 480);
    hover_ui.end_frame();
    check(!hover_ui.redraw_needed(), "removing an animated control lets the frame idle");
}

void test_change_review(float width) {
    constexpr float height = 620.0f;
    constexpr std::array<std::string_view, 2> pages{"General", "Review"};
    constexpr std::array<aetos::Ui::Change, 10> changes{{
        {"Theme", "System", "Dark"},
        {"Density", "Comfortable", "Compact"},
        {"Layout", "Columns", "Rows"},
        {"Contrast", "Standard", "Elevated"},
        {"Sidebar", "Expanded", "Minimized"},
        {"Motion", "Enabled", "Reduced"},
        {"Frequency", "60 Hz", "120 Hz"},
        {"Work area", "1920 x 1080", "2560 x 1440"},
        {"Aligned to", "Left edge", "Right edge"},
        {"Zoom", "100%", "150%"},
    }};
    aetos::Ui ui;
    std::size_t active_page = 1;
    bool show_grid = false;
    bool dock_sidebar = false;

    auto frame = [&](bool pending) {
        auto submitted_changes = changes;
        std::array<char, 4> formatted_zoom{'1', '5', '0', '%'};
        submitted_changes.back().after = {formatted_zoom.data(), formatted_zoom.size()};
        ui.begin_frame(width, height);
        ui.sidebar("Aetos", "Preferences", active_page, pages);
        ui.reserve_review();
        ui.heading("Review settings");
        ui.checkbox("Show grid", show_grid);
        ui.toggle("Dock sidebar", "Keep navigation visible.", dock_sidebar);
        ui.review_changes("Pending settings",
            pending ? std::span<const aetos::Ui::Change>{submitted_changes} : std::span<const aetos::Ui::Change>{});
        formatted_zoom.fill('?');
        ui.action_bar(pending ? "Changes ready to apply" : "All settings saved", pending,
            "Revert all", "Save changes");
        ui.end_frame();
    };

    frame(true);
    const auto commands = ui.commands();
    const auto clip = std::ranges::find(commands, aetos::DrawKind::clip_begin, &aetos::DrawCommand::kind);
    check(clip != commands.end(), "the review supplies a clip region");
    const auto review = clip->bounds;
    const auto footer = text_bounds(ui, "Changes ready to apply");
    check(footer.y >= 0.0f && footer.y + footer.height <= height, "the footer stays inside the window");
    const auto revert = text_bounds(ui, "Revert all");
    const auto save = text_bounds(ui, "Save changes");
    check(footer.x + footer.width <= revert.x && revert.x + revert.width <= save.x
            && save.x + save.width <= width,
        "custom footer labels fit beside the status");
    const auto title = text_bounds(ui, "Pending settings");
    check(title.y >= 0.0f && title.y + title.height <= footer.y, "the review title sits above the footer");
    float previous_bottom = title.y + title.height;
    for (const auto& change : changes) {
        const auto label = text_bounds(ui, change.label);
        const auto before = text_bounds(ui, change.before);
        const auto after = text_bounds(ui, change.after);
        const float top = std::min({label.y, before.y, after.y});
        const float bottom = std::max({label.y + label.height, before.y + before.height,
            after.y + after.height});
        check(top >= previous_bottom && bottom <= footer.y && bottom <= review.y + review.height,
            "review rows stay ordered and fully visible above the footer");
        check(before.x + before.width <= after.x, "applied and staged values use separate columns");
        for (const auto bounds : {label, before, after}) {
            check(bounds.x >= 0.0f && bounds.x + bounds.width <= width
                    && bounds.x >= review.x && bounds.x + bounds.width <= review.x + review.width
                    && bounds.width > 0.0f && bounds.height > 0.0f,
                "review text stays inside the window and review clip region");
        }
        previous_bottom = bottom;
    }

    frame(false);
    check(find_text(ui, "All settings saved"), "clearing the review refreshes the footer status");
    check(find_text(ui, "No changes staged"), "clearing the review shows its empty state");
    for (const auto& change : changes) {
        check(!find_text(ui, change.label) && !find_text(ui, change.before) && !find_text(ui, change.after),
            "clearing the review removes its previous rows");
    }
}

void test_workspace_groups(bool use_skin) {
    using Icon = aetos::Ui::Icon;
    constexpr std::array<std::string_view, 2> pages{"General", "Display"};
    constexpr std::array icons{Icon::activity};
    aetos::Theme theme;
    if (use_skin) {
        theme.workspace = aetos::Theme::Workspace{{20, 28, 44}, {36, 48, 66}, {32, 42, 56}};
    }
    const auto group_color = theme.workspace ? theme.workspace->group : theme.surface;
    aetos::Ui ui{theme};
    std::size_t active_page = 0;
    bool show_grid = false;
    bool show_guides = false;
    bool keep_sidebar = false;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;

    auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(1080.0f, 620.0f, {
            .pointer_x = pointer_x,
            .pointer_y = pointer_y,
            .events = std::span{events.begin(), events.size()},
        });
        ui.sidebar("Aetos", "Preferences", active_page, pages, icons);
        ui.page_header("Workspace settings", "Configure the editor workspace.", Icon::appearance);
        ui.section("Canvas");
        ui.group([&] {
            ui.toggle("Show grid", "Draw the grid dots.", show_grid);
            ui.toggle("Show guides", "Draw alignment guides.", show_guides);
        });
        ui.section("Navigation");
        ui.group([&] {
            ui.toggle("Keep sidebar", "Keep the sidebar visible.", keep_sidebar);
        });
        ui.heading("Further settings");
        ui.end_frame();
    };
    auto click = [&](std::string_view label) {
        const auto bounds = text_bounds(ui, label);
        pointer_x = bounds.x + 1.0f;
        pointer_y = bounds.y + 1.0f;
        frame({{.kind = aetos::EventKind::pointer_down, .x = pointer_x, .y = pointer_y}});
        frame({{.kind = aetos::EventKind::pointer_up, .x = pointer_x, .y = pointer_y}});
    };

    frame();
    const auto nav = text_bounds(ui, "General");
    check(std::ranges::any_of(ui.commands(), [nav](const auto& command) {
        return command.kind == aetos::DrawKind::line && command.bounds.x < nav.x
            && command.bounds.y >= nav.y && command.bounds.y < nav.y + nav.height;
    }), "the sidebar renders an icon before its navigation label");
    const auto header = text_bounds(ui, "Workspace settings");
    const auto header_hint = text_bounds(ui, "Configure the editor workspace.");
    const auto first_heading = text_bounds(ui, "Canvas");
    check(header.y + header.height <= header_hint.y && header_hint.y + header_hint.height <= first_heading.y,
        "the page header title and description precede the first section");

    std::array<aetos::Rect, 2> backgrounds{};
    std::size_t count = 0;
    for (const auto& command : ui.commands()) {
        const auto color = command.color;
        if (command.kind == aetos::DrawKind::fill && command.bounds.y > first_heading.y
                && color.r == group_color.r && color.g == group_color.g
                && color.b == group_color.b && color.a == group_color.a) {
            check(count < backgrounds.size(), "only two group backgrounds are drawn");
            backgrounds[count++] = command.bounds;
        }
    }
    check(count == backgrounds.size(), "both group backgrounds are drawn");
    const auto contains_label = [&](aetos::Rect area, std::string_view label) {
        const auto bounds = text_bounds(ui, label);
        check(area.x <= bounds.x && bounds.x + bounds.width <= area.x + area.width
                && area.y <= bounds.y && bounds.y + bounds.height <= area.y + area.height,
            "the group background contains the label and its full bounds");
    };
    contains_label(backgrounds[0], "Show grid");
    contains_label(backgrounds[0], "Draw the grid dots.");
    contains_label(backgrounds[0], "Show guides");
    contains_label(backgrounds[0], "Draw alignment guides.");
    contains_label(backgrounds[1], "Keep sidebar");
    contains_label(backgrounds[1], "Keep the sidebar visible.");
    const auto second_heading = text_bounds(ui, "Navigation");
    const auto following_heading = text_bounds(ui, "Further settings");
    check(backgrounds[0].y + backgrounds[0].height <= second_heading.y
            && second_heading.y + second_heading.height <= backgrounds[1].y
            && backgrounds[1].y + backgrounds[1].height <= following_heading.y,
        "stacked groups end before the following headings");

    frame({key(aetos::Key::tab), key(aetos::Key::tab), key(aetos::Key::tab), key(aetos::Key::space)});
    check(show_grid && !show_guides && !keep_sidebar, "Tab reaches the first group control after navigation");
    frame({key(aetos::Key::tab), key(aetos::Key::space)});
    check(show_grid && show_guides && !keep_sidebar, "Tab follows the group submission order");
    frame({key(aetos::Key::tab), key(aetos::Key::space)});
    check(keep_sidebar, "Tab moves from the first group to the second");
    click("Show guides");
    check(show_grid && !show_guides && keep_sidebar, "the pointer activates only the targeted group control");
    click("Display");
    check(active_page == 1, "a navigation entry without a matching icon is still clickable");
}

} // namespace

int main() {
    test_pointer();
    test_keyboard();
    test_scoped_ids();
    test_accumulated_events();
    test_sidebar_and_toggle();
    test_segmented_centering({});
    aetos::Theme light;
    light.canvas = {244, 247, 250};
    light.text = {23, 38, 48};
    light.workspace = aetos::Theme::Workspace{{233, 238, 242}, {238, 242, 245}, {251, 253, 254}};
    test_segmented_centering(light);
    test_segmented_and_action_bar();
    test_control_motion();
    test_change_review(1080.0f);
    test_change_review(680.0f);
    test_workspace_groups(false);
    test_workspace_groups(true);
}
