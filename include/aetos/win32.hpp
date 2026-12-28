#pragma once

#include <aetos/aetos.hpp>

#include <d3d11.h>
#include <dxgi1_2.h>

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aetos::win32 {

// Forward messages from the window that owns the UI. Each snapshot remains valid
// until the next take_frame() call.
class InputAdapter {
public:
    // Return the result to Windows when present. Let the host handle other messages.
    std::optional<LRESULT> handle_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    Input take_frame();
    // Pass the last frame's text caret in client DIPs to position the IME.
    void set_text_input_rect(HWND window, std::optional<Rect> caret);

private:
    void push_codepoint(char32_t codepoint);
    void push_utf16(wchar_t unit);

    float pointer_x_ = 0.0f;
    float pointer_y_ = 0.0f;
    bool captured_ = false;
    bool ime_result_handled_ = false;
    wchar_t high_surrogate_ = 0;
    HWND window_ = nullptr;
    std::optional<Rect> text_caret_;
    std::u32string composition_;
    std::u32string frame_composition_;
    std::vector<Event> pending_;
    std::vector<Event> frame_;
};

// An empty selection uses Segoe UI. Bundled files require a family name.
// Views are consumed during initialization. Keep the files available to the renderer.
struct Font {
    std::wstring_view family;
    std::span<const std::wstring_view> files;
};

// The host owns the window, swap chain, and presentation. Use a BGRA-enabled
// device and swap chain. Call release_target() before resizing the swap chain.
// Submit on the render thread after unbinding the host's back-buffer targets.
class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Supply absolute paths for bundled files.
    HRESULT initialize(ID3D11Device* device, Font font = {});
    // On D2DERR_RECREATE_TARGET, repaint on the next frame. On DXGI device
    // removal or reset, rebuild the host's graphics resources and initialize again.
    HRESULT paint(IDXGISwapChain1* swap_chain, const Ui& ui, float dpi);
    void release_target();
    // Use on the render thread after initialize(). The callbacks borrow this renderer.
    TextMetrics text_metrics();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct WindowSize {
    int width = 760;
    int height = 620;
    int min_width = 420;
    int min_height = 520;
};

using GpuSample = std::pair<std::size_t, double>; // Earlier frame index and elapsed GPU milliseconds.
using FrameObserver = std::function<void(double build_ms, double submit_ms, std::optional<GpuSample> gpu)>;

class RedrawRequest {
public:
    RedrawRequest();
    ~RedrawRequest();
    RedrawRequest(const RedrawRequest&) = delete;
    RedrawRequest& operator=(const RedrawRequest&) = delete;

    // May be called from any thread. Synchronize access to application data separately.
    void request() const noexcept;

private:
    HANDLE event_{};
    friend int run(const wchar_t*, bool, const std::function<void(Ui&)>&, Theme,
                   WindowSize, Font, const FrameObserver&, const RedrawRequest*);
};

// Sample runner. In embedded mode the simulated host draws its background before
// submitting the same caller UI to Aetos.
// Relative font paths are resolved from the executable directory.
// Observer timings cover UI building and renderer submission, before presentation.
// A redraw request object can be used by one runner at a time and must outlive
// run() and all threads that call request().
int run(const wchar_t* title, bool embedded, const std::function<void(Ui&)>& draw,
        Theme theme = {}, WindowSize size = {}, Font font = {}, const FrameObserver& observer = {},
        const RedrawRequest* redraw = nullptr);

}
