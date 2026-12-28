#pragma once

#include <aetos/theme.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aetos {

struct Rect { float x{}, y{}, width{}, height{}; };
enum class DrawKind { fill, stroke, text, clip_begin, clip_end, line };

struct DrawCommand {
    DrawKind kind;
    // For lines, x and y are the start and width and height are signed offsets.
    Rect bounds;
    Color color{};
    float radius{}, size{};
    bool emphasized{};
    std::string_view text{};
};

enum class Key { tab, enter, space, escape, up, down, home, end, left, right, backspace, del, a, c, v, x, y, z };
enum class EventKind { pointer_down, pointer_up, wheel, key, focus_lost, text };

struct Event {
    EventKind kind;
    float x{}, y{}, wheel{};
    Key key{};
    bool shift{};
    bool ctrl{};
    char32_t character{};
};

struct Clipboard {
    void* context{};
    std::string (*read)(void*){};
    bool (*write)(void*, std::string_view){};
};

struct TextMetrics {
    void* context{};
    float (*width)(void*, std::string_view, float){};
};

struct Input {
    float pointer_x{}, pointer_y{};
    std::span<const Event> events{};
    std::u32string_view composition{};
    Clipboard clipboard{};
    TextMetrics metrics{};
};

class Ui {
    class ScrollRegion {
    public:
        ScrollRegion(Ui&, std::string_view, float, std::optional<double> extent = {});
        ~ScrollRegion();
        ScrollRegion(const ScrollRegion&) = delete;
        ScrollRegion& operator=(const ScrollRegion&) = delete;
        [[nodiscard]] Rect bounds() const { return bounds_; }
        [[nodiscard]] double offset() const { return offset_; }
    private:
        Ui& ui_;
        Rect bounds_, previous_clip_;
        float previous_x_, previous_width_, next_cursor_, content_start_;
        std::uint64_t widget_;
        double offset_{};
        std::optional<double> known_extent_;
        bool grouped_, first_group_row_;
    };
    class Group {
    public:
        explicit Group(Ui& ui);
        ~Group();
        Group(const Group&) = delete;
        Group& operator=(const Group&) = delete;
    private:
        Ui& ui_;
        Rect bounds_;
        std::size_t background_, border_;
        bool was_grouped_, was_first_row_;
    };

public:
    enum class FooterAction { none, reset, apply };
    enum class Icon { activity, layers, display, appearance };
    struct Detail { std::string_view label, value; };
    struct Change { std::string_view label, before, after; };
    struct Column { std::string_view label; float weight = 1.0f; };
    struct SplitPaneLimits { float min_left = 0.0f, min_right = 0.0f; };
    struct Widget { Rect bounds; bool hovered, focused, pressed, activated; };
    Ui() = default;
    explicit Ui(Theme theme) : theme_(theme) {}
    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    // Coordinates are device-independent pixels. Input views and callbacks must
    // stay valid until end_frame.
    // Hosts should pass elapsed monotonic time between frames for transitions.
    void begin_frame(float width, float height, const Input& input = {}, float delta_seconds = 1.0f / 60.0f);
    void end_frame();
    // Query after end_frame. Continue drawing while a control is transitioning.
    [[nodiscard]] bool animation_active() const { return animation_active_; }
    // A frame is needed for a transition or to finish a layout update.
    [[nodiscard]] bool redraw_needed() const { return animation_active_ || redraw_needed_; }
    // The draw list and its text remain valid until the next begin_frame.
    [[nodiscard]] std::span<const DrawCommand> commands() const { return commands_; }
    [[nodiscard]] std::optional<Rect> caret_rect() const { return caret_rect_; }
    [[nodiscard]] float remaining_height() const { return workspace_bottom_ - cursor_; }

    [[nodiscard]] const Theme& theme() const { return theme_; }
    // Apply between frames. Theme dimensions must be finite, with a positive
    // control height and font sizes and nonnegative spacing.
    void set_theme(const Theme& theme) { theme_ = theme; }
    // Scope keys distinguish controls that would otherwise share a label.
    void push_id(std::string_view key);
    void pop_id();

    void heading(std::string_view label);
    void text(std::string_view label);
    // Call first in a frame. Subsequent controls occupy the workspace beside
    // the navigation, or below it when the window is narrow.
    bool sidebar(std::string_view title, std::string_view subtitle, std::size_t& active,
        std::span<const std::string_view> pages, std::span<const Icon> icons = {});
    void page_header(std::string_view title, std::string_view description, Icon icon);
    template<class Draw>
    void group(Draw&& draw) {
        Group group(*this);
        std::forward<Draw>(draw)();
    }
    // Reserve a column for read-only workspace details on wider windows.
    void details(std::string_view title, std::span<const Detail> values);
    // Reserve room before submitting the main controls, then draw the review
    // after those controls update the draft.
    void reserve_review();
    void review_changes(std::string_view title, std::span<const Change> changes);
    bool segmented(std::string_view title, std::size_t& selected,
        std::span<const std::string_view> options, std::span<const Color> swatches = {});
    FooterAction action_bar(std::string_view status, bool pending,
        std::string_view discard_label = "Discard", std::string_view apply_label = "Apply preview");
    void section(std::string_view title);
    void notice(std::string_view message);
    bool checkbox(std::string_view label, bool& value);
    bool toggle(std::string_view label, std::string_view description, bool& value);
    // Pass an empty label inside a unique scope for an inline editor.
    bool input_text(std::string_view label, std::string& value, std::string_view placeholder = {});
    bool input_int(std::string_view label, int& value, int minimum, int maximum);
    bool slider(std::string_view label, float& value, float minimum, float maximum);
    void scroll_region(std::string_view key, float height, const std::function<void()>& draw);
    void columns(float left_fraction, float gap, const std::function<void()>& left,
        const std::function<void()>& right);
    // Each pane is clipped to its bounds. The minimum widths and height are in DIPs.
    // Drag the divider or focus it and use Left, Right, Home, and End.
    // Returns true and updates left_fraction when the user moves the divider.
    // If both minimums cannot fit, shrink the panes in proportion to their minimums.
    bool split_panes(std::string_view key, float height, float& left_fraction, SplitPaneLimits limits,
        const std::function<void()>& left, const std::function<void()>& right);
    // Calls draw_cell only for visible cells. Scope interactive content with a
    // stable row key when rows may be reordered or filtered.
    void table(std::string_view key, std::span<const Column> columns, std::size_t rows,
        float height, float row_height,
        const std::function<void(std::size_t row, std::size_t column)>& draw_cell);
    // Draw each fixed header cell in its own clipped layout and ID scope.
    void table(std::string_view key, std::span<const Column> columns, std::size_t rows,
        float height, float row_height,
        const std::function<void(std::size_t row, std::size_t column)>& draw_cell,
        const std::function<void(std::size_t column)>& draw_header);
    Widget custom(std::string_view key, float height);
    [[nodiscard]] Rect canvas(float height);
    void fill(Rect bounds, Color color, float radius = 0);
    void stroke(Rect bounds, Color color, float thickness = 1, float radius = 0);
    void line(float x1, float y1, float x2, float y2, Color color, float thickness = 1);
    void draw_text(Rect bounds, std::string_view value, Color color, float size, bool emphasized = false);
    bool combo(std::string_view label, std::size_t& selected,
        std::span<const std::string_view> choices);
    [[nodiscard]] std::optional<std::size_t> popup_menu(std::string_view label,
        std::span<const std::string_view> choices);
    bool list(std::string_view label, std::size_t& selected,
        std::span<const std::string_view> items, std::size_t visible_rows = 4);
    bool button(std::string_view label);

private:
    using Id = std::uint64_t;
    enum class HitKind { control, combo, option, list, row, scroll };
    struct Hit { Id id; Rect bounds; HitKind kind; std::size_t index{}; };
    struct SplitDrag { Id id; float offset; };
    struct Action {
        enum class Kind { click, key, wheel, dismiss, text, press, release } kind;
        Hit hit;
        Key key{};
        float wheel{};
        bool shift{}, ctrl{};
        char32_t character{};
        float x{}, y{};
    };
    struct TextRef { std::size_t command, offset, length; bool overlay; };
    struct ListState { float scroll{}; std::size_t seen{}; };
    struct ScrollState { double offset{}, extent{}; std::size_t seen{}; };
    struct TextSnapshot { std::string value; std::size_t cursor{}, anchor{}; };
    struct TextEdit {
        std::size_t cursor{}, anchor{}, seen{};
        float scroll{};
        std::string saved, numeric;
        std::vector<TextSnapshot> undo, redo;
        std::optional<int> numeric_value;
    };
    struct ControlMotion {
        float checked{}, hover{}, pressed{};
        std::size_t seen{};
    };

    [[nodiscard]] Id id(std::string_view label) const;
    [[nodiscard]] Rect row(float height);
    [[nodiscard]] const Hit* hit_at(float x, float y) const;
    void route(const Event& event);
    void add_hit(Id id, Rect bounds, HitKind kind = HitKind::control, std::size_t index = 0);
    [[nodiscard]] std::size_t activations(Id id) const;
    void paint(DrawCommand command, bool overlay = false);
    void label(Rect bounds, std::string_view value, Color color, float size,
        bool emphasized = false, bool overlay = false);
    [[nodiscard]] float measure_text(std::string_view value, float size) const;
    void draw_control(Rect bounds, Id id, bool primary = false);
    [[nodiscard]] ControlMotion control_motion(Id id, Rect bounds, bool checked);
    void draw_control_feedback(Rect bounds, const ControlMotion& motion);
    void draw_icon(Icon icon, float x, float y, Color ink, float size = 16.0f);
    bool edit_text(std::string_view label, std::string& value, TextEdit& state,
        bool numeric = false, std::string_view placeholder = {});
    std::optional<std::size_t> choose(std::string_view title,
        std::optional<std::size_t> selected, std::span<const std::string_view> choices);

    Theme theme_{};
    Rect window_{};
    Rect clip_{};
    Rect review_area_{};
    std::u32string_view composition_;
    Clipboard clipboard_;
    TextMetrics metrics_;
    std::optional<Rect> caret_rect_;
    float content_x_{}, content_width_{}, cursor_{}, pointer_x_{}, pointer_y_{};
    float workspace_width_{}, workspace_bottom_{};
    float motion_step_{};
    bool animation_active_{}, redraw_needed_{};
    bool grouped_{}, first_group_row_{};
    Id focus_{}, popup_{}, previous_popup_{};
    std::size_t highlighted_{}, previous_highlighted_{}, frame_{};
    std::optional<Hit> pressed_;
    std::optional<SplitDrag> split_drag_;
    std::vector<Id> scopes_, focus_order_, previous_focus_order_;
    std::vector<Hit> hits_, previous_hits_, overlay_hits_;
    std::vector<Action> actions_;
    std::vector<DrawCommand> commands_, overlay_;
    std::vector<char> text_storage_;
    std::vector<TextRef> text_refs_;
    std::unordered_map<Id, ListState> lists_;
    std::unordered_map<Id, ScrollState> regions_;
    std::unordered_map<Id, TextEdit> edits_;
    std::unordered_map<Id, ControlMotion> control_motions_;
};

} // namespace aetos
