#pragma once

#include <cstdint>
#include <optional>

namespace aetos {

enum class FrameLayout { card, full_window };

struct Color {
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
    std::uint8_t a = 255;
};

struct Theme {
    struct Workspace {
        Color sidebar, header, group;
        float sidebar_width = 214.0f;
    };

    Color canvas{17, 22, 29};
    Color surface{26, 34, 45};
    Color hover{35, 47, 60};
    Color pressed{43, 57, 72};
    Color border{112, 132, 155};
    Color text{242, 245, 250};
    Color muted{168, 182, 198};
    Color accent{120, 221, 194};
    Color on_accent{16, 41, 35};
    Color focus{167, 239, 217};

    // Measurements use device-independent pixels.
    float padding = 24.0f;
    float gap = 8.0f;
    float radius = 6.0f;
    float control_height = 36.0f;
    float font_size = 14.0f;
    float heading_size = 26.0f;
    // A value of zero disables control transitions.
    float motion_seconds = 0.14f;
    std::optional<Color> selected_control{};
    std::optional<Workspace> workspace{};
    FrameLayout frame_layout = FrameLayout::card;
};

} // namespace aetos
