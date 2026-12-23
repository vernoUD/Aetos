#include <aetos/win32.hpp>

#include <string>

int main() {
    std::string title = "Untitled";
    bool live_preview = true;
    float zoom = 100.0f;

    return aetos::win32::run(L"Aetos Quickstart", false, [&](aetos::Ui& ui) {
        ui.heading("Preview settings");
        ui.input_text("Title", title);
        ui.checkbox("Live preview", live_preview);
        ui.slider("Zoom", zoom, 25.0f, 200.0f);
    });
}
