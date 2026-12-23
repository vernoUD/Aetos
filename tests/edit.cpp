#include <aetos/aetos.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <span>
#include <string>
#include <string_view>

namespace {

void check(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Aetos edit test: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

aetos::Event key(aetos::Key value, bool shift = false, bool ctrl = false) {
    return {.kind = aetos::EventKind::key, .key = value, .shift = shift, .ctrl = ctrl};
}

aetos::Event text(char32_t character) {
    return {.kind = aetos::EventKind::text, .character = character};
}

const aetos::DrawCommand* find_text(const aetos::Ui& ui, std::string_view value) {
    const auto commands = ui.commands();
    const auto match = std::ranges::find_if(commands, [value](const aetos::DrawCommand& command) {
        return command.kind == aetos::DrawKind::text && command.text == value;
    });
    return match == commands.end() ? nullptr : &*match;
}

void test_text() {
    using enum aetos::Key;
    constexpr std::string_view accented = "\xC3\xA9";
    constexpr std::string_view emoji = "\xF0\x9F\x98\x80";
    constexpr std::string_view japanese = "\xE3\x81\x82";
    aetos::Ui ui;
    std::string value = "A";
    std::string clipboard;
    bool allow_copy = true;
    bool changed = false;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;
    auto frame = [&](std::initializer_list<aetos::Event> events = {}, std::u32string_view preedit = {}) {
        ui.begin_frame(640.0f, 480.0f, {
            .pointer_x = pointer_x,
            .pointer_y = pointer_y,
            .events = std::span{events.begin(), events.size()},
            .composition = preedit,
            .clipboard = {&clipboard,
                [](void* context) { return *static_cast<std::string*>(context); },
                allow_copy ? +[](void* context, std::string_view copied) {
                    static_cast<std::string*>(context)->assign(copied);
                    return true;
                } : +[](void*, std::string_view) { return false; }},
            .metrics = {nullptr, [](void*, std::string_view line, float) {
                return 10.0f * std::ranges::count_if(line, [](unsigned char byte) {
                    return (byte & 0xc0) != 0x80;
                });
            }},
        });
        changed = ui.input_text("Workspace", value);
        ui.end_frame();
    };

    frame();
    frame({key(tab), text(U'\u00e9'), text(U'\U0001f600')});
    check(changed && value == std::string("A").append(accented).append(emoji), "text events encode UTF-8");
    frame({key(left, true), key(c, false, true)});
    check(!changed && clipboard == emoji, "Shift+Left selects one UTF-8 scalar and Ctrl+C copies it");
    allow_copy = false;
    frame({key(x, false, true)});
    check(!changed && value.ends_with(emoji), "a failed clipboard write preserves selected text");
    allow_copy = true;
    frame({key(x, false, true)});
    check(changed && value == std::string("A").append(accented), "Ctrl+X removes the selection");
    frame({key(z, false, true)});
    check(changed && value.ends_with(emoji), "Ctrl+Z restores the selected text");
    frame({key(y, false, true)});
    check(changed && !value.ends_with(emoji), "Ctrl+Y reapplies the cut");
    frame({key(home), key(del), key(end), key(backspace)});
    check(changed && value.empty(), "Home/Delete and End/Backspace remove whole UTF-8 scalars");

    clipboard = "B\r\nC\xFF";
    frame({key(v, false, true)});
    check(changed && value == "BC", "single-line paste filters controls and malformed UTF-8");
    frame({}, U"\u3042");
    check(!changed && value == "BC" && find_text(ui, std::string("BC").append(japanese)),
        "composition draws a preview and preserves the application value");
    frame({text(U'\u3042')});
    check(changed && value == std::string("BC").append(japanese), "committed IME text is inserted once");

    value = std::string("A").append(accented).append("B");
    frame();
    const auto* run = find_text(ui, value);
    check(run, "a caller-side edit replaces the rendered value");
    pointer_x = run->bounds.x + 19;
    pointer_y = run->bounds.y + run->bounds.height / 2;
    frame({{.kind = aetos::EventKind::pointer_down, .x = pointer_x, .y = pointer_y},
        {.kind = aetos::EventKind::pointer_up, .x = pointer_x, .y = pointer_y}, text(U'x')});
    check(changed && value == std::string("A").append(accented).append("xB"),
        "pointer placement uses host metrics and preserves UTF-8 boundaries");

    const auto* drag_run = find_text(ui, value);
    check(drag_run, "the edited value supplies a drag origin");
    const float text_left = drag_run->bounds.x;
    pointer_x = text_left + 1;
    frame({{.kind = aetos::EventKind::pointer_down, .x = pointer_x, .y = pointer_y}});
    pointer_x = text_left + 20;
    frame();
    frame({{.kind = aetos::EventKind::pointer_up, .x = pointer_x, .y = pointer_y},
        key(c, false, true)});
    check(clipboard == std::string("A").append(accented), "pointer drag selects UTF-8 text");

    value.assign(150, 'A');
    frame();
    auto caret = ui.caret_rect();
    const auto commands = ui.commands();
    const auto clip = std::ranges::find(commands, aetos::DrawKind::clip_begin, &aetos::DrawCommand::kind);
    check(clip != commands.end(), "long text uses a clip");
    const auto clip_bounds = clip->bounds;
    check(caret && caret->x >= clip_bounds.x && caret->x + caret->width <= clip_bounds.x + clip_bounds.width,
        "the long field scrolls far enough to reveal the caret");
    frame({key(home)});
    caret = ui.caret_rect();
    check(caret && std::abs(caret->x - clip_bounds.x) < 0.1f, "Home scrolls back to the start");
    frame({{.kind = aetos::EventKind::focus_lost}}, U"\u3042");
    check(!ui.caret_rect() && find_text(ui, value), "losing focus hides the caret and composition");
}

void test_integer() {
    using enum aetos::Key;
    aetos::Ui ui;
    int value = 7;
    auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(640.0f, 480.0f, {.events = std::span{events.begin(), events.size()}});
        const bool changed = ui.input_int("Offset", value, -10, 20);
        ui.end_frame();
        return changed;
    };

    check(!frame(), "drawing an integer preserves the application value");
    check(!frame({key(tab), key(a, false, true), text(U'-')}) && value == 7 && find_text(ui, "-"),
        "a partial negative integer stays in the field until it is valid");
    check(frame({text(U'1'), text(U'5')}) && value == -10, "typed integers clamp to the lower bound");
    check(frame({key(z, false, true)}) && value == -1, "integer undo restores both the draft and value");
    check(!frame({text(U'q')}) && value == -1 && find_text(ui, "-1"), "integer fields reject letters");
    check(frame({key(a, false, true), text(U'9'), text(U'9')}) && value == 20,
        "typed integers clamp to the upper bound");
    value = 4;
    check(!frame() && value == 4 && find_text(ui, "4"), "the integer field follows caller updates");
}

void test_slider() {
    using enum aetos::Key;
    aetos::Ui ui;
    float value = 50.0f;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;
    auto frame = [&](std::initializer_list<aetos::Event> events = {}) {
        ui.begin_frame(640.0f, 480.0f, {
            .pointer_x = pointer_x, .pointer_y = pointer_y,
            .events = std::span{events.begin(), events.size()},
        });
        const bool changed = ui.slider("Opacity", value, 0.0f, 100.0f);
        ui.end_frame();
        return changed;
    };

    check(!frame(), "drawing the slider leaves its initial value intact");
    const auto commands = ui.commands();
    const auto track = std::ranges::find_if(commands, [](const auto& command) {
        return command.kind == aetos::DrawKind::fill && command.bounds.height == 4.0f;
    });
    check(track != commands.end(), "the slider draws its track");
    constexpr float thumb = 12.0f;
    pointer_x = track->bounds.x + thumb / 2 + (track->bounds.width - thumb) * 0.25f;
    pointer_y = track->bounds.y + 2;
    check(frame({{.kind = aetos::EventKind::pointer_down, .x = pointer_x, .y = pointer_y}})
            && std::abs(value - 25.0f) < 0.1f,
        "the slider updates on pointer down");
    pointer_x = 700.0f;
    check(frame() && value == 100.0f, "the slider keeps dragging outside its track");
    pointer_x = 0.0f;
    check(frame({{.kind = aetos::EventKind::pointer_up, .x = pointer_x, .y = pointer_y}}) && value == 0.0f,
        "the captured release applies its final position");
    check(frame({key(right)}) && value == 1.0f, "the focused slider supports arrow-key adjustment");
    check(frame({key(end)}) && value == 100.0f, "End moves the slider to the upper bound");
    check(frame({key(home)}) && value == 0.0f, "Home moves the slider to the lower bound");
}

} // namespace

int main() {
    test_text();
    test_integer();
    test_slider();
}
