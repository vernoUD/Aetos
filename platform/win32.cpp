#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <aetos/win32.hpp>
#include "d3d11_timing.hpp"

#include <d2d1_1.h>
#include <dwrite_3.h>
#include <imm.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace aetos::win32 {
namespace {

using Microsoft::WRL::ComPtr;

bool device_lost(HRESULT result) {
    return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET;
}

HRESULT with_device_status(HRESULT result, ID3D11Device* device) {
    if (FAILED(result) && !device_lost(result) && device) {
        const HRESULT reason = device->GetDeviceRemovedReason();
        if (FAILED(reason)) return reason == DXGI_ERROR_DEVICE_RESET ? reason : DXGI_ERROR_DEVICE_REMOVED;
    }
    return result;
}

void log_graphics_failure(const char* operation, HRESULT result) {
    std::fprintf(stderr, "Aetos %s failed (0x%08lX)\n", operation, static_cast<unsigned long>(result));
}

float window_dpi(HWND window) {
    const UINT dpi = GetDpiForWindow(window);
    return dpi ? static_cast<float>(dpi) : 96.0f;
}

std::optional<Key> translate_key(WPARAM key) {
    switch (key) {
    case VK_TAB: return Key::tab;
    case VK_RETURN: return Key::enter;
    case VK_SPACE: return Key::space;
    case VK_ESCAPE: return Key::escape;
    case VK_UP: return Key::up;
    case VK_DOWN: return Key::down;
    case VK_HOME: return Key::home;
    case VK_END: return Key::end;
    case VK_LEFT: return Key::left;
    case VK_RIGHT: return Key::right;
    case VK_BACK: return Key::backspace;
    case VK_DELETE: return Key::del;
    case 'A': return Key::a;
    case 'C': return Key::c;
    case 'V': return Key::v;
    case 'X': return Key::x;
    case 'Y': return Key::y;
    case 'Z': return Key::z;
    default: return std::nullopt;
    }
}

bool is_high_surrogate(char32_t value) {
    return value >= 0xd800 && value <= 0xdbff;
}

bool is_low_surrogate(char32_t value) {
    return value >= 0xdc00 && value <= 0xdfff;
}

char32_t decode_surrogates(char32_t high, char32_t low) {
    return 0x10000 + ((high - 0xd800) << 10) + (low - 0xdc00);
}

std::u32string decode_utf16(std::wstring_view text) {
    std::u32string output;
    output.reserve(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char32_t unit = text[index];
        if (is_high_surrogate(unit) && index + 1 < text.size() && is_low_surrogate(text[index + 1])) {
            output.push_back(decode_surrogates(unit, text[++index]));
        } else {
            output.push_back(is_high_surrogate(unit) || is_low_surrogate(unit) ? U'\ufffd' : unit);
        }
    }
    return output;
}

class ImeContext {
public:
    explicit ImeContext(HWND window) : window_(window), context_(ImmGetContext(window)) {}
    ~ImeContext() {
        if (context_) {
            ImmReleaseContext(window_, context_);
        }
    }
    ImeContext(const ImeContext&) = delete;
    ImeContext& operator=(const ImeContext&) = delete;
    HIMC get() const { return context_; }

private:
    HWND window_;
    HIMC context_;
};

std::optional<std::u32string> ime_text(HIMC context, DWORD index) {
    const LONG size = ImmGetCompositionStringW(context, index, nullptr, 0);
    if (size < 0 || size % static_cast<LONG>(sizeof(wchar_t))) {
        return std::nullopt;
    }
    if (!size) {
        return std::u32string{};
    }
    std::wstring text(static_cast<std::size_t>(size) / sizeof(wchar_t), L'\0');
    const LONG bytes = ImmGetCompositionStringW(context, index, text.data(), size);
    if (bytes < 0 || bytes > size) {
        return std::nullopt;
    }
    text.resize(static_cast<std::size_t>(bytes) / sizeof(wchar_t));
    return decode_utf16(text);
}

void position_ime(HWND window, Rect caret) {
    const ImeContext ime(window);
    if (!ime.get()) {
        return;
    }
    const float scale = window_dpi(window) / 96.0f;
    const auto pixels = [scale](float dip) { return static_cast<LONG>(std::lround(dip * scale)); };
    const LONG left = pixels(caret.x);
    const LONG top = pixels(caret.y);
    const LONG bottom = pixels(caret.y + caret.height);
    COMPOSITIONFORM composition{};
    composition.dwStyle = CFS_POINT;
    composition.ptCurrentPos = {left, top};
    ImmSetCompositionWindow(ime.get(), &composition);
    CANDIDATEFORM candidate{};
    candidate.dwStyle = CFS_EXCLUDE;
    candidate.ptCurrentPos = {left, bottom};
    candidate.rcArea = {left, top, pixels(caret.x + caret.width), bottom};
    ImmSetCandidateWindow(ime.get(), &candidate);
}

class ClipboardScope {
public:
    explicit ClipboardScope(HWND window)
        : open_(window && GetFocus() == window && OpenClipboard(window)) {}
    ~ClipboardScope() {
        if (open_) {
            CloseClipboard();
        }
    }
    ClipboardScope(const ClipboardScope&) = delete;
    ClipboardScope& operator=(const ClipboardScope&) = delete;
    explicit operator bool() const { return open_; }

private:
    bool open_;
};

std::string clipboard_read(void* context) {
    const ClipboardScope clipboard(static_cast<HWND>(context));
    if (!clipboard) {
        return {};
    }
    const HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (!data) {
        return {};
    }
    const auto unlock = [data](const wchar_t*) { GlobalUnlock(data); };
    const std::unique_ptr<const wchar_t, decltype(unlock)> text(
        static_cast<const wchar_t*>(GlobalLock(data)), unlock);
    if (!text) {
        return {};
    }
    const std::size_t capacity = GlobalSize(data) / sizeof(wchar_t);
    std::size_t length = 0;
    while (length < capacity && text.get()[length]) {
        ++length;
    }
    if (!length || length == capacity || length > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
        return {};
    }
    const auto units = static_cast<int>(length);
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.get(), units, nullptr, 0, nullptr, nullptr);
    if (!bytes) {
        return {};
    }
    std::string result(static_cast<std::size_t>(bytes), '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, text.get(), units, result.data(), bytes, nullptr, nullptr)) {
        return {};
    }
    return result;
}

bool clipboard_write(void* context, std::string_view text) {
    if (text.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
        return false;
    }
    const auto bytes = static_cast<int>(text.size());
    const int units = bytes ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                                   text.data(), bytes, nullptr, 0) : 0;
    if (bytes && !units) {
        return false;
    }
    const auto capacity = static_cast<std::size_t>(units) + 1;
    std::unique_ptr<void, decltype(&GlobalFree)> memory(
        GlobalAlloc(GMEM_MOVEABLE, capacity * sizeof(wchar_t)), GlobalFree);
    if (!memory) {
        return false;
    }
    auto* wide = static_cast<wchar_t*>(GlobalLock(memory.get()));
    if (!wide) {
        return false;
    }
    const int written = bytes ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                                     text.data(), bytes, wide, units) : 0;
    wide[written] = L'\0';
    GlobalUnlock(memory.get());
    if (written != units) {
        return false;
    }
    const ClipboardScope clipboard(static_cast<HWND>(context));
    if (clipboard && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory.get())) {
        memory.release();
        return true;
    }
    return false;
}

D2D1_RECT_F native_rect(Rect rect) {
    return D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height);
}

D2D1_COLOR_F native_color(Color color) {
    constexpr float channel = 1.0f / 255.0f;
    return D2D1::ColorF(color.r * channel, color.g * channel, color.b * channel,
                        color.a * channel);
}

HRESULT load_font_collection(IDWriteFactory* factory, Font font, IDWriteFontCollection1** collection) {
    if (font.family.empty()) return E_INVALIDARG;
    ComPtr<IDWriteFactory3> factory3;
    HRESULT result = factory->QueryInterface(IID_PPV_ARGS(factory3.GetAddressOf()));
    if (FAILED(result)) return result;
    ComPtr<IDWriteFontSetBuilder> builder;
    result = factory3->CreateFontSetBuilder(builder.GetAddressOf());
    if (FAILED(result)) return result;
    for (const auto path : font.files) {
        if (!std::filesystem::path(path).is_absolute()) return E_INVALIDARG;
        ComPtr<IDWriteFontFaceReference> face;
        result = factory3->CreateFontFaceReference(std::wstring(path).c_str(), nullptr,
            0, DWRITE_FONT_SIMULATIONS_NONE, face.GetAddressOf());
        if (FAILED(result)) return result;
        result = builder->AddFontFaceReference(face.Get());
        if (FAILED(result)) return result;
    }
    ComPtr<IDWriteFontSet> set;
    result = builder->CreateFontSet(set.GetAddressOf());
    if (FAILED(result)) return result;
    result = factory3->CreateFontCollectionFromFontSet(set.Get(), collection);
    if (FAILED(result)) return result;
    UINT32 index{};
    BOOL exists = FALSE;
    result = (*collection)->FindFamilyName(std::wstring(font.family).c_str(), &index, &exists);
    if (FAILED(result)) return result;
    return exists ? S_OK : DWRITE_E_NOFONT;
}

} // namespace

void InputAdapter::push_codepoint(char32_t codepoint) {
    if (codepoint < 0x20 || (codepoint >= 0x7f && codepoint <= 0x9f) ||
        codepoint > 0x10ffff || is_high_surrogate(codepoint) || is_low_surrogate(codepoint)) {
        return;
    }
    Event event{EventKind::text};
    event.character = codepoint;
    pending_.push_back(event);
}

void InputAdapter::push_utf16(wchar_t unit) {
    const wchar_t previous = std::exchange(high_surrogate_, 0);
    if (previous) {
        if (is_low_surrogate(unit)) {
            push_codepoint(decode_surrogates(previous, unit));
            return;
        }
        push_codepoint(U'\ufffd');
    }
    if (is_high_surrogate(unit)) {
        high_surrogate_ = unit;
    } else {
        push_codepoint(is_low_surrogate(unit) ? U'\ufffd' : unit);
    }
}

std::optional<LRESULT> InputAdapter::handle_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    window_ = window;
    switch (message) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP: {
        const float scale = 96.0f / window_dpi(window);
        pointer_x_ = GET_X_LPARAM(lparam) * scale;
        pointer_y_ = GET_Y_LPARAM(lparam) * scale;
        if (message == WM_LBUTTONDOWN) {
            SetCapture(window);
            captured_ = GetCapture() == window;
            pending_.push_back({.kind = EventKind::pointer_down, .x = pointer_x_, .y = pointer_y_,
                .shift = GetKeyState(VK_SHIFT) < 0, .ctrl = GetKeyState(VK_CONTROL) < 0});
        } else if (message == WM_LBUTTONUP) {
            pending_.push_back({.kind = EventKind::pointer_up, .x = pointer_x_, .y = pointer_y_,
                .shift = GetKeyState(VK_SHIFT) < 0, .ctrl = GetKeyState(VK_CONTROL) < 0});
            if (captured_) {
                captured_ = false;
                ReleaseCapture();
            }
        }
        break;
    }
    case WM_MOUSELEAVE:
        if (!captured_) pointer_x_ = pointer_y_ = -1.0f;
        break;
    case WM_MOUSEWHEEL: {
        POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        if (ScreenToClient(window, &point)) {
            const float scale = 96.0f / window_dpi(window);
            pointer_x_ = static_cast<float>(point.x) * scale;
            pointer_y_ = static_cast<float>(point.y) * scale;
        }
        const float wheel = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        pending_.push_back({EventKind::wheel, pointer_x_, pointer_y_, wheel});
        break;
    }
    case WM_DPICHANGED: {
        POINT point{};
        if (GetCursorPos(&point) && ScreenToClient(window, &point)) {
            const float scale = 96.0f / window_dpi(window);
            pointer_x_ = static_cast<float>(point.x) * scale;
            pointer_y_ = static_cast<float>(point.y) * scale;
        }
        if (text_caret_) {
            position_ime(window, *text_caret_);
        }
        break;
    }
    case WM_KEYDOWN: {
        const auto key = translate_key(wparam);
        const bool repeat = (lparam & (1LL << 30)) != 0;
        const bool repeatable = key == Key::up || key == Key::down || key == Key::left ||
                                key == Key::right || key == Key::backspace || key == Key::del;
        const bool ctrl = GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_RMENU) >= 0;
        const bool shortcut = wparam >= 'A' && wparam <= 'Z';
        if (key && (!repeat || repeatable) && (!shortcut || ctrl)) {
            Event event{EventKind::key};
            event.key = *key;
            event.shift = GetKeyState(VK_SHIFT) < 0;
            event.ctrl = ctrl;
            pending_.push_back(event);
        }
        break;
    }
    case WM_CHAR: {
        const auto unit = static_cast<wchar_t>(wparam);
        const UINT repeats = LOWORD(lparam);
        const UINT count = (is_high_surrogate(unit) || is_low_surrogate(unit) || !repeats) ? 1 : repeats;
        for (UINT index = 0; index < count; ++index) {
            push_utf16(unit);
        }
        return 0;
    }
    case WM_UNICHAR: {
        if (wparam == UNICODE_NOCHAR) {
            return TRUE;
        }
        if (std::exchange(high_surrogate_, 0)) {
            push_codepoint(U'\ufffd');
        }
        if (wparam <= 0x10ffff) {
            const UINT count = LOWORD(lparam) ? LOWORD(lparam) : 1;
            for (UINT index = 0; index < count; ++index) {
                push_codepoint(static_cast<char32_t>(wparam));
            }
        }
        return 0;
    }
    case WM_IME_SETCONTEXT:
        return DefWindowProcW(window, message, wparam,
                              lparam & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
    case WM_IME_STARTCOMPOSITION:
        composition_.clear();
        high_surrogate_ = 0;
        ime_result_handled_ = false;
        if (text_caret_) {
            position_ime(window, *text_caret_);
        }
        return 0;
    case WM_IME_COMPOSITION: {
        const ImeContext ime(window);
        if ((lparam & GCS_RESULTSTR) && ime.get()) {
            const auto result = ime_text(ime.get(), GCS_RESULTSTR);
            if (!result) {
                ime_result_handled_ = false;
                return std::nullopt;
            }
            for (const char32_t codepoint : *result) {
                push_codepoint(codepoint);
            }
            ime_result_handled_ = true;
        } else if (lparam & GCS_RESULTSTR) {
            ime_result_handled_ = false;
            return std::nullopt;
        }
        if (lparam & GCS_COMPSTR) {
            composition_ = ime.get() ? ime_text(ime.get(), GCS_COMPSTR).value_or(std::u32string{})
                                     : std::u32string{};
        } else if (!lparam || (lparam & GCS_RESULTSTR)) {
            composition_.clear();
        }
        return 0;
    }
    case WM_IME_ENDCOMPOSITION:
        composition_.clear();
        return 0;
    case WM_IME_CHAR:
        // A result already received from IMM must not also become a WM_CHAR.
        if (ime_result_handled_) {
            return 0;
        }
        break;
    case WM_KILLFOCUS:
    case WM_CANCELMODE:
        pending_.push_back({EventKind::focus_lost});
        composition_.clear();
        high_surrogate_ = 0;
        ime_result_handled_ = false;
        if (captured_) {
            captured_ = false;
            ReleaseCapture();
        }
        break;
    case WM_CAPTURECHANGED:
        if (captured_) {
            captured_ = false;
            pending_.push_back({EventKind::focus_lost});
        }
        break;
    default:
        break;
    }
    return std::nullopt;
}

Input InputAdapter::take_frame() {
    frame_.clear();
    frame_.swap(pending_);
    frame_composition_ = composition_;
    return {pointer_x_, pointer_y_, frame_, frame_composition_,
            {window_, clipboard_read, clipboard_write}};
}

void InputAdapter::set_text_input_rect(HWND window, std::optional<Rect> caret) {
    const auto previous = std::exchange(text_caret_, caret);
    if (caret) {
        if (!previous || caret->x != previous->x || caret->y != previous->y ||
            caret->width != previous->width || caret->height != previous->height) {
            position_ime(window, *caret);
        }
    } else if (previous) {
        composition_.clear();
        const ImeContext ime(window);
        if (ime.get()) {
            ImmNotifyIME(ime.get(), NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        }
    }
}

struct Renderer::Impl {
    struct MeasuredText {
        std::string text;
        float size = 0;
        float width = 0;
    };

    ComPtr<ID3D11Device> device;
    ComPtr<ID2D1DeviceContext> context;
    ComPtr<IDWriteFactory> text_factory;
    ComPtr<IDWriteFontCollection1> font_collection;
    std::wstring font_family = L"Segoe UI";
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1StrokeStyle> round_stroke;
    ComPtr<ID2D1Bitmap1> target;
    ComPtr<IDXGISwapChain1> swap_chain;
    std::map<std::pair<float, bool>, ComPtr<IDWriteTextFormat>> fonts;
    std::wstring wide_text;
    std::array<MeasuredText, 32> measurements;
    std::size_t next_measurement = 0;
    float dpi = 0.0f;

    IDWriteTextFormat* format(float size, bool emphasized);
    int to_utf16(std::string_view text);
    float text_width(std::string_view text, float size);
};

IDWriteTextFormat* Renderer::Impl::format(float size, bool emphasized) {
    if (!text_factory || !std::isfinite(size) || size <= 0.0f) {
        return nullptr;
    }
    const auto key = std::pair{size, emphasized};
    const auto found = fonts.find(key);
    if (found != fonts.end()) {
        return found->second.Get();
    }

    if (fonts.size() >= 64) {
        fonts.clear();
    }
    ComPtr<IDWriteTextFormat> font;
    const auto weight = emphasized ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    const HRESULT result = text_factory->CreateTextFormat(font_family.c_str(),
        font_collection.Get(), weight, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, size, L"en-US", font.GetAddressOf());
    if (FAILED(result)) {
        return nullptr;
    }
    font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return fonts.emplace(key, std::move(font)).first->second.Get();
}

int Renderer::Impl::to_utf16(std::string_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
        return 0;
    }
    const auto length = static_cast<int>(text.size());
    wide_text.resize(text.size());
    return MultiByteToWideChar(CP_UTF8, 0, text.data(), length, wide_text.data(), length);
}

float Renderer::Impl::text_width(std::string_view text, float size) {
    if (text.empty()) {
        return 0;
    }
    for (const auto& item : measurements) {
        if (item.size == size && item.text == text) {
            return item.width;
        }
    }
    auto* font = format(size, false);
    const int length = to_utf16(text);
    if (!font || !length) {
        return 0;
    }
    ComPtr<IDWriteTextLayout> layout;
    const HRESULT result = text_factory->CreateTextLayout(wide_text.data(),
        static_cast<UINT32>(length), font, 0.0f, 0.0f, layout.GetAddressOf());
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(result) || FAILED(layout->GetMetrics(&metrics))) {
        return 0;
    }
    auto& item = measurements[next_measurement];
    item.text.assign(text);
    item.size = size;
    item.width = metrics.widthIncludingTrailingWhitespace;
    next_measurement = (next_measurement + 1) % measurements.size();
    return item.width;
}

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {}
Renderer::~Renderer() = default;

TextMetrics Renderer::text_metrics() {
    return {this, [](void* renderer, std::string_view text, float size) {
        return static_cast<Renderer*>(renderer)->impl_->text_width(text, size);
    }};
}

HRESULT Renderer::initialize(ID3D11Device* device, Font font) {
    if (!device) {
        return E_INVALIDARG;
    }
    ComPtr<IDXGIDevice> dxgi_device;
    HRESULT result = device->QueryInterface(IID_PPV_ARGS(dxgi_device.GetAddressOf()));
    if (FAILED(result)) {
        return result;
    }
    ComPtr<ID2D1Factory1> factory;
    result = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                              nullptr, reinterpret_cast<void**>(factory.GetAddressOf()));
    if (FAILED(result)) {
        return result;
    }
    ComPtr<ID2D1Device> d2d_device;
    result = factory->CreateDevice(dxgi_device.Get(), d2d_device.GetAddressOf());
    if (FAILED(result)) {
        return result;
    }
    auto renderer = std::make_unique<Impl>();
    renderer->device = device;
    result = d2d_device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                             renderer->context.GetAddressOf());
    if (FAILED(result)) {
        return result;
    }
    result = renderer->context->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),
                                                      renderer->brush.GetAddressOf());
    if (FAILED(result)) {
        return result;
    }
    const D2D1_STROKE_STYLE_PROPERTIES round_stroke = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND);
    result = factory->CreateStrokeStyle(round_stroke, nullptr, 0,
                                        renderer->round_stroke.GetAddressOf());
    if (FAILED(result)) {
        return result;
    }
    result = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(renderer->text_factory.GetAddressOf()));
    if (FAILED(result)) return result;
    if (!font.files.empty()) {
        result = load_font_collection(renderer->text_factory.Get(), font,
            renderer->font_collection.GetAddressOf());
        if (FAILED(result)) return result;
    }
    if (!font.family.empty()) renderer->font_family = font.family;
    impl_ = std::move(renderer);
    return S_OK;
}

void Renderer::release_target() {
    if (impl_->context) {
        impl_->context->SetTarget(nullptr);
    }
    impl_->target.Reset();
    impl_->swap_chain.Reset();
    impl_->dpi = 0.0f;
}

HRESULT Renderer::paint(IDXGISwapChain1* swap_chain, const Ui& ui, float dpi) {
    if (!impl_->context || !swap_chain || dpi <= 0.0f) {
        return E_INVALIDARG;
    }
    auto& context = *impl_->context.Get();
    if (impl_->swap_chain.Get() != swap_chain || impl_->dpi != dpi) {
        release_target();
        ComPtr<IDXGISurface> surface;
        HRESULT result = swap_chain->GetBuffer(0, IID_PPV_ARGS(surface.GetAddressOf()));
        if (FAILED(result)) {
            return with_device_status(result, impl_->device.Get());
        }
        const auto properties = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_IGNORE), dpi, dpi);
        result = context.CreateBitmapFromDxgiSurface(surface.Get(), &properties,
                                                    impl_->target.GetAddressOf());
        if (FAILED(result)) {
            return with_device_status(result, impl_->device.Get());
        }
        context.SetTarget(impl_->target.Get());
        context.SetDpi(dpi, dpi);
        impl_->swap_chain = swap_chain;
        impl_->dpi = dpi;
    }

    unsigned clip_depth = 0;
    context.BeginDraw();
    context.SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    for (const auto& command : ui.commands()) {
        const auto bounds = native_rect(command.bounds);
        impl_->brush->SetColor(native_color(command.color));
        switch (command.kind) {
        case DrawKind::fill:
            if (command.radius > 0) {
                context.FillRoundedRectangle(D2D1::RoundedRect(bounds, command.radius,
                                                                command.radius), impl_->brush.Get());
            } else {
                context.FillRectangle(bounds, impl_->brush.Get());
            }
            break;
        case DrawKind::stroke:
            if (command.radius > 0) {
                context.DrawRoundedRectangle(D2D1::RoundedRect(bounds, command.radius,
                                                               command.radius), impl_->brush.Get(),
                                             command.size);
            } else {
                context.DrawRectangle(bounds, impl_->brush.Get(), command.size);
            }
            break;
        case DrawKind::line:
            context.DrawLine(D2D1::Point2F(bounds.left, bounds.top),
                             D2D1::Point2F(bounds.right, bounds.bottom),
                             impl_->brush.Get(), command.size, impl_->round_stroke.Get());
            break;
        case DrawKind::text: {
            if (command.text.empty()) {
                break;
            }
            auto* font = impl_->format(command.size, command.emphasized);
            const int written = impl_->to_utf16(command.text);
            if (font && written > 0) {
                context.DrawText(impl_->wide_text.data(), static_cast<UINT32>(written),
                                 font, bounds, impl_->brush.Get(),
                                 D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            break;
        }
        case DrawKind::clip_begin:
            context.PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);
            ++clip_depth;
            break;
        case DrawKind::clip_end:
            if (clip_depth) {
                context.PopAxisAlignedClip();
                --clip_depth;
            }
            break;
        }
    }
    while (clip_depth) {
        context.PopAxisAlignedClip();
        --clip_depth;
    }
    const HRESULT result = with_device_status(context.EndDraw(), impl_->device.Get());
    if (result == D2DERR_RECREATE_TARGET || device_lost(result)) {
        release_target();
    }
    return result;
}

namespace {

struct SampleWindow {
    InputAdapter input;
    WindowSize size;
    bool closed = false;
    bool redraw = true;
    bool input_boundary = false;
    bool tracking_mouse = false;
};

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* creation = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA,
                         reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
    }
    auto* state = reinterpret_cast<SampleWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (state) {
        switch (message) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_MOUSEWHEEL:
        case WM_KEYDOWN:
        case WM_CHAR:
        case WM_UNICHAR:
        case WM_IME_STARTCOMPOSITION:
        case WM_IME_COMPOSITION:
        case WM_IME_ENDCOMPOSITION:
        case WM_KILLFOCUS:
        case WM_CANCELMODE:
        case WM_CAPTURECHANGED:
        case WM_SIZE:
        case WM_DPICHANGED:
            state->input_boundary = true;
            state->redraw = true;
            break;
        case WM_MOUSEMOVE:
            if (!state->tracking_mouse) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
                state->tracking_mouse = TrackMouseEvent(&track) != FALSE;
            }
            state->redraw = true;
            break;
        case WM_MOUSELEAVE:
            state->tracking_mouse = false;
            state->redraw = true;
            break;
        case WM_SETFOCUS:
        case WM_SHOWWINDOW:
        case WM_DISPLAYCHANGE:
            state->redraw = true;
            break;
        default:
            break;
        }
    }
    if (state && message != WM_DPICHANGED) {
        if (const auto result = state->input.handle_message(window, message, wparam, lparam)) {
            return *result;
        }
    }
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        if (state) state->redraw = true;
        return 0;
    }
    case WM_GETMINMAXINFO: {
        if (!state) return DefWindowProcW(window, message, wparam, lparam);
        const UINT dpi = static_cast<UINT>(window_dpi(window));
        RECT bounds{0, 0, MulDiv(state->size.min_width, dpi, 96), MulDiv(state->size.min_height, dpi, 96)};
        AdjustWindowRectExForDpi(&bounds, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
        auto* limits = reinterpret_cast<MINMAXINFO*>(lparam);
        limits->ptMinTrackSize.x = bounds.right - bounds.left;
        limits->ptMinTrackSize.y = bounds.bottom - bounds.top;
        return 0;
    }
    case WM_DPICHANGED: {
        const auto& rect = *reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left,
                     rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
        if (state) {
            state->input.handle_message(window, message, wparam, lparam);
        }
        return 0;
    }
    case WM_DESTROY:
        if (state) {
            state->closed = true;
        }
        return 0;
    default:
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

HRESULT create_device(D3D_DRIVER_TYPE driver, ComPtr<ID3D11Device>& device,
                      ComPtr<ID3D11DeviceContext>& context) {
    constexpr UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    return D3D11CreateDevice(nullptr, driver, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                            device.ReleaseAndGetAddressOf(), nullptr, context.ReleaseAndGetAddressOf());
}

HRESULT create_swap_chain(HWND window, ID3D11Device* device,
                          ComPtr<IDXGISwapChain1>& swap_chain) {
    ComPtr<IDXGIDevice> dxgi_device;
    HRESULT result = device->QueryInterface(IID_PPV_ARGS(dxgi_device.GetAddressOf()));
    if (FAILED(result)) {
        return result;
    }
    ComPtr<IDXGIAdapter> adapter;
    result = dxgi_device->GetAdapter(adapter.GetAddressOf());
    if (FAILED(result)) {
        return result;
    }
    ComPtr<IDXGIFactory2> factory;
    result = adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) {
        return result;
    }
    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = 2;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    result = factory->CreateSwapChainForHwnd(device, window, &description, nullptr, nullptr,
                                            swap_chain.GetAddressOf());
    if (SUCCEEDED(result)) {
        factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    }
    return result;
}

HRESULT create_host_target(ID3D11Device* device, IDXGISwapChain1* swap_chain,
                           ComPtr<ID3D11RenderTargetView>& target) {
    ComPtr<ID3D11Texture2D> back_buffer;
    const HRESULT result = swap_chain->GetBuffer(0, IID_PPV_ARGS(back_buffer.GetAddressOf()));
    if (FAILED(result)) {
        return result;
    }
    return device->CreateRenderTargetView(back_buffer.Get(), nullptr, target.GetAddressOf());
}

struct SampleGraphics {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain1> swap_chain;
    ComPtr<ID3D11RenderTargetView> host_target;
    Renderer renderer;
    detail::GpuTimer timer;
    UINT width = 0;
    UINT height = 0;

    ~SampleGraphics() {
        release_targets();
        if (context) context->ClearState();
        swap_chain.Reset();
        // DXGI can defer destruction of a flip chain until its context flushes.
        if (context) context->Flush();
    }

    void release_targets() {
        renderer.release_target();
        if (context) context->OMSetRenderTargets(0, nullptr, nullptr);
        host_target.Reset();
    }

    HRESULT initialize(HWND window, Font font, bool measure, D3D_DRIVER_TYPE driver,
                       bool startup_fallback = false) {
        HRESULT result = create_device(driver, device, context);
        if (FAILED(result) && startup_fallback) {
            result = create_device(D3D_DRIVER_TYPE_WARP, device, context);
        }
        if (FAILED(result)) return result;
        result = create_swap_chain(window, device.Get(), swap_chain);
        if (FAILED(result)) return result;
        DXGI_SWAP_CHAIN_DESC1 description{};
        result = swap_chain->GetDesc1(&description);
        if (FAILED(result)) return result;
        width = description.Width;
        height = description.Height;
        result = renderer.initialize(device.Get(), font);
        if (FAILED(result)) return result;
        if (measure) timer.initialize(device.Get(), context.Get());
        return S_OK;
    }

    HRESULT resize(UINT new_width, UINT new_height) {
        release_targets();
        const HRESULT result = swap_chain->ResizeBuffers(0, new_width, new_height, DXGI_FORMAT_UNKNOWN, 0);
        if (SUCCEEDED(result)) {
            width = new_width;
            height = new_height;
        }
        return result;
    }
};

bool wait_for_work(SampleWindow& state, HANDLE redraw_event, DWORD timeout = INFINITE) {
    const DWORD count = redraw_event ? 1 : 0;
    const DWORD result = MsgWaitForMultipleObjectsEx(count, redraw_event ? &redraw_event : nullptr,
        timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (result == WAIT_FAILED) {
        std::fprintf(stderr, "Aetos message wait failed (%lu)\n", GetLastError());
        return false;
    }
    if (redraw_event && result == WAIT_OBJECT_0) state.redraw = true;
    return true;
}

int render_sample(HWND window, SampleWindow& state, bool embedded,
                  const std::function<void(Ui&)>& draw, Theme theme, Font font,
                  const FrameObserver& observer, HANDLE redraw_event) {
    Ui ui(theme);
    std::size_t measured_frame = 0;
    using FrameClock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;
    constexpr std::array retry_delays{std::chrono::milliseconds(100),
        std::chrono::milliseconds(250), std::chrono::milliseconds(500)};
    auto previous_frame = FrameClock::now();
    bool idle = true;
    bool follow_up = true;
    bool occluded = false;
    auto graphics = std::make_unique<SampleGraphics>();
    const bool measure = static_cast<bool>(observer);
    std::size_t recovery_attempts = 0;
    std::optional<FrameClock::time_point> recovery_at;
    D3D_DRIVER_TYPE recovery_driver = D3D_DRIVER_TYPE_HARDWARE;
    const auto prepare_retry = [&] {
        graphics.reset();
        const auto delay = recovery_attempts < retry_delays.size()
            ? retry_delays[recovery_attempts] : std::chrono::milliseconds(0);
        recovery_at = FrameClock::now() + delay;
        follow_up = false;
        idle = true;
        occluded = false;
    };
    const auto recover = [&](const char* operation, HRESULT failure) {
        failure = with_device_status(failure, graphics->device.Get());
        if (!device_lost(failure)) {
            log_graphics_failure(operation, failure);
            return false;
        }
        log_graphics_failure(operation, failure);
        if (graphics->device) {
            const HRESULT reason = graphics->device->GetDeviceRemovedReason();
            if (FAILED(reason) && reason != failure) log_graphics_failure("device status", reason);
        }
        if (recovery_attempts > retry_delays.size()) return false;
        prepare_retry();
        return true;
    };
    HRESULT result = graphics->initialize(window, font, measure, D3D_DRIVER_TYPE_HARDWARE, true);
    if (FAILED(result) && !recover("graphics initialization", result)) return 1;

    while (!state.closed) {
        if (!follow_up) {
            MSG message{};
            for (unsigned messages = 0; messages < 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);
                 ++messages) {
                if (message.message == WM_QUIT) return static_cast<int>(message.wParam);
                TranslateMessage(&message);
                DispatchMessageW(&message);
                if (state.closed) break;
                // Publish the new hit boxes before dispatching another input that can use them.
                if (!recovery_at && state.input_boundary && !IsIconic(window) && !occluded) break;
            }
        }
        if (state.closed) break;
        RECT client{};
        GetClientRect(window, &client);
        const UINT width = static_cast<UINT>(client.right - client.left);
        const UINT height = static_cast<UINT>(client.bottom - client.top);
        if (!width || !height || IsIconic(window)) {
            follow_up = false;
            idle = true;
            if (!wait_for_work(state, nullptr)) return 1;
            continue;
        }
        if (recovery_at) {
            const auto remaining = *recovery_at - FrameClock::now();
            if (remaining > FrameClock::duration::zero()) {
                const auto timeout = std::chrono::ceil<std::chrono::milliseconds>(remaining).count();
                if (!wait_for_work(state, redraw_event, static_cast<DWORD>(timeout))) return 1;
                continue;
            }
            const bool use_warp = recovery_attempts == retry_delays.size();
            if (use_warp) std::fprintf(stderr, "Aetos hardware recovery exhausted. Trying WARP.\n");
            recovery_driver = use_warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
            ++recovery_attempts;
            graphics = std::make_unique<SampleGraphics>();
            result = graphics->initialize(window, font, measure, recovery_driver);
            if (FAILED(result)) {
                log_graphics_failure(use_warp ? "WARP recovery" : "hardware recovery", result);
                if (use_warp) return 1;
                prepare_retry();
                continue;
            }
            recovery_at.reset();
            state.redraw = true;
        }
        if (occluded) {
            follow_up = false;
            idle = true;
            if (!wait_for_work(state, redraw_event, 100)) return 1;
            result = graphics->swap_chain->Present(0, DXGI_PRESENT_TEST);
            if (FAILED(result)) {
                if (!recover("Present test", result)) return 1;
                continue;
            }
            occluded = result == DXGI_STATUS_OCCLUDED;
            state.redraw = true;
            continue;
        }
        // Consume requests before drawing so a request made during draw() survives.
        if (redraw_event && WaitForSingleObject(redraw_event, 0) == WAIT_OBJECT_0) state.redraw = true;
        if (!state.redraw && !follow_up && !ui.redraw_needed()
                && width == graphics->width && height == graphics->height) {
            idle = true;
            if (!wait_for_work(state, redraw_event)) return 1;
            continue;
        }
        state.redraw = false;
        state.input_boundary = false;
        if (width != graphics->width || height != graphics->height) {
            result = graphics->resize(width, height);
            if (FAILED(result)) {
                if (!recover("ResizeBuffers", result)) return 1;
                continue;
            }
        }
        if (!graphics->host_target) {
            result = create_host_target(graphics->device.Get(), graphics->swap_chain.Get(), graphics->host_target);
            if (FAILED(result)) {
                if (!recover("render target creation", result)) return 1;
                continue;
            }
        }

        constexpr float standalone_background[] = {0.055f, 0.071f, 0.090f, 1.0f};
        constexpr float embedded_background[] = {0.110f, 0.150f, 0.190f, 1.0f};
        graphics->context->ClearRenderTargetView(graphics->host_target.Get(),
            embedded ? embedded_background : standalone_background);
        const float dpi = window_dpi(window);
        const float scale = 96.0f / dpi;
        const auto frame_start = FrameClock::now();
        const float delta_seconds = idle ? 1.0f / 60.0f
            : std::chrono::duration<float>(frame_start - previous_frame).count();
        idle = false;
        previous_frame = frame_start;
        auto input = state.input.take_frame();
        // Application code can change state after it has submitted the affected widgets.
        follow_up = !input.events.empty();
        input.metrics = graphics->renderer.text_metrics();
        const auto build_start = observer ? FrameClock::now() : FrameClock::time_point{};
        ui.begin_frame(static_cast<float>(width) * scale, static_cast<float>(height) * scale, input,
                       delta_seconds);
        draw(ui);
        ui.end_frame();
        const auto build_end = observer ? FrameClock::now() : FrameClock::time_point{};
        state.input.set_text_input_rect(window, ui.caret_rect());
        if (observer) graphics->timer.begin(measured_frame);
        const auto submit_start = observer ? FrameClock::now() : FrameClock::time_point{};
        result = graphics->renderer.paint(graphics->swap_chain.Get(), ui, dpi);
        const auto submit_end = observer ? FrameClock::now() : FrameClock::time_point{};
        if (observer) graphics->timer.end(SUCCEEDED(result));
        if (result == D2DERR_RECREATE_TARGET) {
            state.redraw = true;
            continue;
        }
        if (FAILED(result)) {
            if (!recover("renderer paint", result)) return 1;
            continue;
        }
        if (observer) {
            observer(Milliseconds(build_end - build_start).count(),
                     Milliseconds(submit_end - submit_start).count(), graphics->timer.poll());
            ++measured_frame;
        }

        result = graphics->swap_chain->Present(1, 0);
        if (FAILED(result)) {
            if (!recover("Present", result)) return 1;
            continue;
        }
        occluded = result == DXGI_STATUS_OCCLUDED;
        if (!occluded && recovery_attempts != 0) {
            std::fprintf(stderr, "Aetos rendering resumed on %s.\n",
                recovery_driver == D3D_DRIVER_TYPE_HARDWARE ? "hardware" : "WARP");
            recovery_attempts = 0;
        }
    }
    return 0;
}

} // namespace

RedrawRequest::RedrawRequest() : event_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
    if (!event_) throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
}

RedrawRequest::~RedrawRequest() {
    CloseHandle(event_);
}

void RedrawRequest::request() const noexcept {
    SetEvent(event_);
}

int run(const wchar_t* title, bool embedded, const std::function<void(Ui&)>& draw, Theme theme,
        WindowSize size, Font font, const FrameObserver& observer, const RedrawRequest* redraw) {
    std::vector<std::wstring> paths;
    std::vector<std::wstring_view> path_views;
    if (!font.files.empty()) {
        std::wstring executable(MAX_PATH, L'\0');
        for (;;) {
            const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
            if (!length || executable.size() > 32768) return 1;
            if (length < executable.size()) {
                executable.resize(length);
                break;
            }
            executable.resize(executable.size() * 2);
        }
        const auto directory = std::filesystem::path(executable).parent_path();
        paths.reserve(font.files.size());
        path_views.reserve(font.files.size());
        for (const auto file : font.files) {
            paths.push_back((directory / std::filesystem::path(file)).native());
        }
        for (const auto& path : paths) path_views.push_back(path);
        font.files = path_views;
    }
    const auto previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    constexpr wchar_t class_name[] = L"AetosSampleWindow";
    WNDCLASSW window_class{};
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    window_class.lpszClassName = class_name;

    int result = 1;
    const ATOM registration = RegisterClassW(&window_class);
    if (registration || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        SampleWindow state{.input = {}, .size = size};
        const UINT dpi = GetDpiForSystem();
        RECT bounds{0, 0, MulDiv(size.width, dpi, 96), MulDiv(size.height, dpi, 96)};
        AdjustWindowRectExForDpi(&bounds, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
        const HWND window = CreateWindowExW(0, class_name, title, WS_OVERLAPPEDWINDOW,
                                             CW_USEDEFAULT, CW_USEDEFAULT,
                                             bounds.right - bounds.left, bounds.bottom - bounds.top,
                                             nullptr, nullptr, instance, &state);
        if (window) {
            ShowWindow(window, SW_SHOW);
            result = render_sample(window, state, embedded, draw, theme, font, observer,
                                   redraw ? redraw->event_ : nullptr);
            if (IsWindow(window)) {
                DestroyWindow(window);
            }
        }
        if (registration) {
            UnregisterClassW(class_name, instance);
        }
    }
    if (previous_dpi) {
        SetThreadDpiAwarenessContext(previous_dpi);
    }
    return result;
}

} // namespace aetos::win32
