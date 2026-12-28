# Aetos

**A modern C++20 UI library for building Windows tools and editors.**

Aetos is designed to be easy to use and customize. Build a working panel in a few lines of C++ by passing ordinary variables to controls. The immediate-mode API handles layout, input, and keyboard focus, with built-in themes you can change at runtime.

Use the built-in window runner for a standalone tool or embed Aetos in an existing Win32 application. The portable core produces draw commands that the Windows backend renders with Direct2D and DirectWrite.

**Project status:** Early development. The public API is subject to change. See the [0.2.0 changelog](CHANGELOG.md).

![Process Monitor in dark mode with a searchable process table beside the selected process and its CPU and memory history](docs/images/processes-dark.png)

## Features

- Immediate-mode controls with keyboard focus, UTF-8 editing, clipboard, undo, and Win32 IME composition.
- Runtime themes, adjustable control motion, a centered card or full-window layout, and resizable split panes.
- Virtualized tables with custom headers, scroll regions, and drawing primitives for controls and charts.
- On-demand rendering, thread-safe redraw requests, and graphics recovery in the built-in Win32 runner.

## Run Process Monitor

From a Visual Studio Developer PowerShell with the C++ desktop tools and Windows SDK installed:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target aetos_process_monitor
.\build\examples\process_monitor\Release\aetos_process_monitor.exe --demo-data
```

With `--demo-data`, the app uses fixed fictional processes, paths, and histories. Omit the flag to sample the current machine. The demo requests read-only process information without elevation. Memory in the table is each process’s working set. The Settings page controls sampling, layout, theme, and motion. Pause keeps the latest snapshot visible.

## Quick start

```cpp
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
```

The window runner calls the UI function when it needs to draw. Controls use the supplied values directly and report changes through their return values. See the [complete example](examples/quickstart.cpp).

## Process Monitor preview

![Process Monitor in light mode with filtered Lumen processes and the selected renderer’s details](docs/images/processes-light.png)

![Performance page with 60-second graphs of total CPU and physical memory](docs/images/performance.png)

![Settings page with theme, layout, motion speed, refresh interval, and pause controls](docs/images/settings.png)

![Screen recording of typing a process search, selecting a result, dragging the divider, and switching from dark to light mode](docs/images/process-monitor.gif)

## Build

### Windows

Install CMake 3.21 or newer, Visual Studio’s C++ desktop development tools, and a Windows SDK. Run the following from a Developer PowerShell:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
.\build\Release\aetos_quickstart.exe
ctest --test-dir build -C Release --output-on-failure
```

### Linux

The portable core and headless tests build with CMake 3.21 or newer and a C++20 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Integrate

Add Aetos as a CMake subdirectory:

```cmake
add_subdirectory(external/aetos)
target_link_libraries(my_app PRIVATE Aetos::aetos_win32)
```

To consume an installation, run `cmake --install build --config Release --prefix <prefix>`. Add the prefix to your application’s `CMAKE_PREFIX_PATH` and replace `add_subdirectory` with `find_package(Aetos CONFIG REQUIRED)`.

| Target | Provides |
| --- | --- |
| `Aetos::aetos` | [Portable UI core](include/aetos/aetos.hpp), including widgets, layout, frame input, and draw commands |
| `Aetos::aetos_win32` | [Win32 integration](include/aetos/win32.hpp), including a window runner, input adapter, and Direct2D/DirectWrite renderer |

For an existing Win32 application, forward window messages to `InputAdapter`, submit widgets between `Ui::begin_frame` and `Ui::end_frame`, and call `Renderer::paint` with the host’s swap chain. The host handles resizing and presentation.

### Redraw on demand

Pass a pointer to a `win32::RedrawRequest` as the final argument to `run()` if application data can change while the window is idle. Call `request()` from any thread after publishing the update. Synchronize the data separately and keep the request object alive until the runner and requesting threads have finished. Hosts with their own loop can check `Ui::redraw_needed()` after `end_frame()` to schedule another frame. `Ui::animation_active()` reports ongoing control transitions.

### Device loss in an embedded host

The built-in runner recreates its graphics resources on DXGI device removal or reset and keeps the same `Ui`. During recovery it waits roughly 100, 250, and 500 ms before its hardware attempts while continuing to dispatch window messages. If those attempts fail, it tries WARP and logs which backend resumes rendering. If WARP also fails, it logs the HRESULT and exits. Startup can fall back to WARP immediately.

When you own the swap chain, check `ResizeBuffers`, `Renderer::paint`, and `Present` for `DXGI_ERROR_DEVICE_REMOVED` or `DXGI_ERROR_DEVICE_RESET`. Log `ID3D11Device::GetDeviceRemovedReason()` before releasing the old device. Release the renderer target, unbind and release back-buffer references, and destroy the old renderer and device resources. Recreate the device, context, swap chain, and targets, then initialize a renderer with the new device. Keep the same `Ui` and take fresh `text_metrics()` from the new renderer. If painting returns `D2DERR_RECREATE_TARGET` and the device is healthy, rebuild the target by calling `paint` on the next frame.

## Use a full-window layout

Set `theme.frame_layout = aetos::FrameLayout::full_window` and pass the theme to `win32::run()` or the `Ui` constructor. The centered card is the default. To divide the content, keep a fraction in application state and pass it to `split_panes()`.

```cpp
float left_fraction = 0.6f; // Keep this value between frames.

// Inside the draw callback:
ui.split_panes("Editor", 320.0f, left_fraction, {.min_left = 160, .min_right = 120},
    [&] { ui.heading("Files"); },
    [&] { ui.heading("Inspector"); });
```

Drag the divider or focus it with Tab and use Left, Right, Home, and End. Sizes are in device-independent pixels. If the window is too narrow for both minimum widths, the panes share the available space in proportion to their minimums. Widening the window restores the preferred split.

## Native Windows release checks

- Run Process Monitor with `--demo-data`, enable **Pause**, and let the window settle. Check CPU and GPU use with the window visible, minimized, covered, and with the search field focused. In a live run, resume sampling and confirm that process data updates while the window receives no input.
- Enter and commit text with a Windows IME. Move the window between monitors with different scaling and check text placement and pointer hit regions. At the minimum window width, drag both ends of the divider and use Home and End while it is focused.
- With approval to reset the GPU, run `dxcap -forcetdr` twice from another terminal, waiting for recovery after each run. Keep the search field focused with a query entered. After both resets, confirm the query and focus survive and the console logs `Aetos rendering resumed on hardware.`

## License

[MIT](LICENSE)
