# Aetos

Aetos is a Windows-first, immediate-mode C++20 UI library for tools, editors, and embedded panels. Widget calls bind directly to application-owned values. Aetos handles layout, interaction state, and draw command generation.

- Text fields with UTF-8 editing, selection, undo and redo, clipboard integration, and a Windows IME adapter.
- Animated checkboxes and switches, bounded integer fields, sliders, menus, and segmented controls.
- Scroll regions, virtualized tables, and custom drawing and input primitives.
- Runtime theming with configurable colors, spacing, and motion. Set `Theme::motion_seconds` to zero to disable the built-in transitions.
- A standalone Win32 runner and an adapter for host-owned D3D11 swap chains. The Windows renderer uses Direct2D and DirectWrite.

Aetos is early in development. The public API may change. The core builds on Linux for headless testing, and the bundled window and renderer integration targets Windows.

## Quickstart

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

The placement, focus order, and theme come from the UI context. Each control returns whether its bound value changed.

## Build and run

On Windows, use a Visual Studio Developer PowerShell with the C++ desktop tools, Windows SDK, and CMake 3.21 or newer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
.\build\Release\aetos_quickstart.exe
ctest --test-dir build -C Release --output-on-failure
```

On Linux, use a C++20 compiler to build the core and run the headless tests.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Use in your project

With Aetos as a subdirectory of your CMake project:

```cmake
add_subdirectory(external/aetos)
target_link_libraries(my_app PRIVATE Aetos::aetos_win32)
```

For an installed copy, run `cmake --install build --config Release --prefix <prefix>` and pass that prefix in `CMAKE_PREFIX_PATH` when configuring your app. Use `find_package(Aetos CONFIG REQUIRED)` in place of `add_subdirectory`. Link `Aetos::aetos` when supplying your own input and rendering adapter.

The [core API](include/aetos/aetos.hpp) exposes frame input, widgets, and draw commands. The [Win32 API](include/aetos/win32.hpp) exposes the input adapter and renderer for integration into an existing host. The host owns its window, swap-chain resizing, and presentation. For interactive cells in a sortable or filtered table, give each row a stable ID scope.

## License

[MIT](LICENSE)
