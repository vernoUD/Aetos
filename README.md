# Aetos

**Immediate-mode C++20 UI library for Windows tools and editors.**

Aetos provides widgets, layout, theming, and input handling for desktop tools and embedded panels. Applications bind controls to their own C++ state. The core produces a portable draw list, and the Win32 backend renders it with Direct2D and DirectWrite on a D3D11 swap chain.

**Project status:** Early development. The public API is subject to change.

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

The window runner calls the UI function each frame. Controls use the supplied values directly and report changes through their return values. See the [complete example](examples/quickstart.cpp).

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

## UI capabilities

- **Editing** — UTF-8 text fields, selection, clipboard, undo and redo, integer inputs, and sliders. The Win32 adapter handles IME composition and committed text.
- **Composition** — Groups, columns, scroll regions, virtualized tables, popup menus, and primitives for custom drawing and input handling.
- **Appearance** — Runtime themes for colors, spacing, and motion, plus animated checkboxes and switches. Set `Theme::motion_seconds` to zero for immediate transitions.
- **Rendering** — Draw commands remain valid until the next frame begins. The Windows backend supports app-supplied font files and host-owned swap chains.

## License

[MIT](LICENSE)
