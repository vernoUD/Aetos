#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "collector.hpp"
#include "demo_data.hpp"
#include <aetos/win32.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace process_monitor;
using namespace std::chrono_literals;
constexpr std::array<std::string_view, 3> pages{"Processes", "Performance", "Settings"};
constexpr std::array icons{aetos::Ui::Icon::layers, aetos::Ui::Icon::activity, aetos::Ui::Icon::appearance};
constexpr std::array<std::string_view, 3> filters{"All", "User", "System"};
constexpr std::array<std::string_view, 2> themes{"Dark", "Light"};
constexpr std::array<std::string_view, 2> layouts{"Full window", "Card"};
constexpr std::array<std::string_view, 4> motions{"Off", "Fast", "Normal", "Slow"};
constexpr std::array<float, 4> durations{0, 0.08f, 0.14f, 0.28f};
constexpr std::array<std::string_view, 4> rates{"0.5 s", "1 s", "2 s", "5 s"};
constexpr std::array periods{500ms, 1000ms, 2000ms, 5000ms};
constexpr std::array<aetos::Ui::Column, 4> columns{{
    {"Name", 2.8f}, {"PID", 1}, {"CPU %", 1}, {"Memory", 1.25f},
}};
struct Settings {
    std::size_t theme = 0;
    std::size_t layout = 0;
    std::size_t motion = 2;
    std::size_t rate = 1;
    bool paused = false;
};
aetos::Theme palette(const Settings& settings) {
    aetos::Theme theme;
    if (!settings.theme) {
        theme.canvas = {14, 20, 23};
        theme.surface = {22, 30, 34};
        theme.hover = {33, 46, 50};
        theme.pressed = {42, 61, 62};
        theme.border = {62, 83, 87};
        theme.text = {231, 240, 237};
        theme.muted = {155, 182, 181};
        theme.accent = {114, 226, 186};
        theme.on_accent = {14, 39, 32};
        theme.focus = {151, 243, 207};
        theme.workspace = aetos::Theme::Workspace{{17, 24, 28}, {25, 36, 39}, {24, 34, 38}, 178};
    } else {
        theme.canvas = {230, 239, 235};
        theme.surface = {247, 250, 247};
        theme.hover = {226, 239, 232};
        theme.pressed = {208, 233, 220};
        theme.border = {163, 189, 178};
        theme.text = {25, 46, 43};
        theme.muted = {66, 94, 89};
        theme.accent = {23, 111, 84};
        theme.on_accent = {248, 255, 251};
        theme.focus = {21, 104, 81};
        theme.workspace = aetos::Theme::Workspace{{231, 241, 236}, {237, 246, 240}, {255, 255, 253}, 178};
    }
    theme.padding = settings.layout ? 16.0f : 24.0f;
    theme.control_height = 34;
    theme.motion_seconds = durations[settings.motion];
    theme.frame_layout = settings.layout ? aetos::FrameLayout::card : aetos::FrameLayout::full_window;
    return theme;
}
std::string memory_label(std::optional<std::uint64_t> bytes) {
    if (!bytes) return "—";
    constexpr double mib = 1024.0 * 1024;
    constexpr double gib = 1024 * mib;
    std::array<char, 32> label{};
    if (*bytes >= gib) std::snprintf(label.data(), label.size(), "%.1f GiB", *bytes / gib);
    else std::snprintf(label.data(), label.size(), "%.1f MiB", *bytes / mib);
    return label.data();
}
std::string cpu_label(std::optional<double> percent) {
    if (!percent) return "—";
    std::array<char, 24> label{};
    std::snprintf(label.data(), label.size(), "%.1f%%", *percent);
    return label.data();
}
std::string_view metadata(const std::optional<std::string>& value, const Process& process) {
    if (value) return *value;
    return process.access_denied ? "Access denied" : "Unavailable";
}
std::string thread_label(const Process& process) {
    if (process.threads) return std::to_string(*process.threads);
    return process.access_denied ? "Access denied" : "Unavailable";
}
bool copy_to_clipboard(std::string_view value) {
    const HWND window = GetActiveWindow();
    if (!window || !OpenClipboard(window)) return false;
    struct ClipboardScope { ~ClipboardScope() { CloseClipboard(); } } clipboard;
    const int length = static_cast<int>(value.size());
    const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, nullptr, 0);
    if (!units) return false;
    const auto free = [](void* memory) { GlobalFree(memory); };
    std::unique_ptr<void, decltype(free)> memory(GlobalAlloc(GMEM_MOVEABLE, (units + 1) * sizeof(wchar_t)), free);
    if (!memory) return false;
    auto* output = static_cast<wchar_t*>(GlobalLock(memory.get()));
    if (!output) return false;
    const int converted = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, output, units);
    output[units] = L'\0';
    GlobalUnlock(memory.get());
    if (converted != units || !EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory.get())) return false;
    memory.release();
    return true;
}

void metric(aetos::Ui& ui, std::string_view title, std::string_view value, std::span<const Sample> samples,
            Clock::time_point time, float height, bool cpu, double maximum) {
    const auto& theme = ui.theme();
    ui.draw_text(ui.canvas(20), title, theme.muted, theme.font_size, true);
    ui.draw_text(ui.canvas(29), value, theme.text, 22);
    const auto bounds = ui.canvas(height);
    ui.fill(bounds, theme.canvas, theme.radius);
    if (bounds.width < 16 || bounds.height < 16) return;
    const aetos::Rect area{bounds.x + 8, bounds.y + 8, bounds.width - 16, bounds.height - 16};
    for (float ratio : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        const float y = area.y + area.height * ratio;
        ui.line(area.x, y, area.x + area.width, y, theme.border);
    }
    const auto from = time - 60s;
    std::optional<std::pair<float, float>> last;
    for (const Sample& sample : samples) {
        if (sample.time < from || sample.time > time) continue;
        std::optional<double> point;
        if (cpu) point = sample.cpu_percent;
        else if (sample.memory_bytes) point = static_cast<double>(*sample.memory_bytes);
        if (!point) {
            last.reset();
            continue;
        }
        const float seconds = std::chrono::duration<float>(sample.time - from).count();
        const float x = area.x + area.width * (seconds / 60.0f);
        const float y = area.y + area.height * static_cast<float>(1.0 - std::clamp(*point / maximum, 0.0, 1.0));
        if (last) ui.line(last->first, last->second, x, y, theme.accent, 2);
        else ui.fill({x - 2, y - 2, 4, 4}, theme.accent, 2);
        last = {x, y};
    }
}

class Monitor {
public:
    Monitor(Sampler& sampler, const aetos::win32::RedrawRequest& redraw, bool demo)
        : sampler_(sampler), redraw_(redraw), demo_(demo) {}

    void draw(aetos::Ui& ui) {
        if (settings_.layout == 0) {
            ui.sidebar("Aetos", "Process Monitor", page_, pages, icons);
        } else {
            ui.text("Aetos Process Monitor");
            ui.segmented("Navigation", page_, pages);
        }
        auto fresh = sampler_.snapshot();
        if (fresh != snapshot_) {
            snapshot_ = std::move(fresh);
            refilter();
        }
        switch (page_) {
        case 0: draw_processes(ui); break;
        case 1: draw_performance(ui); break;
        case 2: draw_settings(ui); break;
        }
    }
    void after_frame() {
        if (copy_.empty()) return;
        copy_status_ = copy_to_clipboard(copy_) ? "Details copied" : "Clipboard unavailable";
        copy_.clear();
        redraw_.request();
    }

private:
    void refilter() {
        visible_ = snapshot_ ? filter_and_sort(snapshot_->processes, query_, static_cast<Filter>(filter_), sort_)
                             : std::vector<std::size_t>{};
    }
    const Process* inspection() const {
        if (unknown_selection_) return &*unknown_selection_;
        if (!snapshot_) return nullptr;
        if (selected_) {
            const auto match = std::ranges::find_if(snapshot_->processes, [&](const Process& process) {
                return same_process(*selected_, process.id);
            });
            if (match != snapshot_->processes.end()) return &*match;
        }
        return visible_.empty() ? nullptr : &snapshot_->processes[visible_.front()];
    }
    void draw_processes(aetos::Ui& ui) {
        ui.heading("Processes");
        ui.columns(0.60f, 12, [&] {
            if (ui.input_text("", query_, "Search name or PID")) refilter();
        }, [&] {
            if (ui.segmented("Process owner", filter_, filters)) refilter();
        });
        std::string count = snapshot_
            ? std::to_string(visible_.size()) + " of " + std::to_string(snapshot_->processes.size()) + " processes"
            : "Waiting for the first sample";
        if (demo_) count += "  |  Demo data";
        if (settings_.paused) count += "  |  Sampling paused";
        ui.text(count);
        bool resort = false;
        ui.split_panes("Processes and details", ui.remaining_height() - ui.theme().padding, fraction_,
            {.min_left = 284, .min_right = 190}, [&] {
            const auto* active = inspection();
            const bool empty = visible_.empty();
            const float height = empty ? ui.theme().control_height : ui.remaining_height() - 8.0f;
            ui.table("Processes", columns, visible_.size(), height, 34,
                [&](std::size_t row, std::size_t col) {
                    draw_cell(ui, snapshot_->processes[visible_[row]], col, active);
                }, [&](std::size_t col) {
                    resort |= draw_header(ui, col);
                });
            if (snapshot_ && empty) ui.text("No matching processes");
        }, [&] {
            if (const auto* selected = inspection()) draw_details(ui, *selected);
            else ui.text("Select a process to inspect it.");
        });
        if (resort) {
            refilter();
            redraw_.request();
        }
    }
    bool draw_header(aetos::Ui& ui, std::size_t index) {
        const auto widget = ui.custom("Sort", ui.theme().control_height);
        const auto& theme = ui.theme();
        const auto column = static_cast<SortColumn>(index);
        if (widget.hovered || widget.focused) ui.fill(widget.bounds, theme.hover, theme.radius);
        if (widget.focused) ui.stroke(widget.bounds, theme.focus, theme.radius, 1.5f);
        auto text = widget.bounds;
        const bool sorted = column == sort_.column;
        if (sorted && text.width > 34) {
            const float x = text.x + text.width - 9;
            const float y = text.y + text.height / 2;
            const float direction = sort_.descending ? 1.0f : -1.0f;
            ui.line(x - 4, y - direction * 2, x, y + direction * 2, theme.accent);
            ui.line(x, y + direction * 2, x + 4, y - direction * 2, theme.accent);
            text.width -= 14;
        }
        ui.draw_text(text, columns[index].label, sorted ? theme.accent : theme.text, theme.font_size, true);
        if (!widget.activated) return false;
        const bool descending = sorted ? !sort_.descending : column == SortColumn::cpu || column == SortColumn::memory;
        sort_ = {column, descending};
        return true;
    }
    void draw_cell(aetos::Ui& ui, const Process& process, std::size_t col, const Process* active) {
        const auto& theme = ui.theme();
        if (col == 0) {
            const auto key = std::to_string(process.id.pid) + '/' + (process.id.creation_time
                ? std::to_string(*process.id.creation_time) : "unavailable");
            const auto widget = ui.custom(key, 32);
            const bool selected = active == &process;
            if (selected || widget.hovered) ui.fill(widget.bounds, selected ? theme.pressed : theme.hover, theme.radius);
            if (widget.focused) ui.stroke(widget.bounds, theme.focus, theme.radius, 1.5f);
            auto text = widget.bounds;
            text.x += 5;
            text.width -= 5;
            ui.draw_text(text, process.name, selected ? theme.accent : theme.text, theme.font_size, selected);
            if (widget.activated) {
                selected_ = process.id.creation_time ? std::optional{process.id} : std::nullopt;
                unknown_selection_ = process.id.creation_time ? std::nullopt : std::optional{process};
                copy_status_ = {};
            }
            return;
        }
        const auto value = col == 1 ? std::to_string(process.id.pid)
            : col == 2 ? cpu_label(process.cpu_percent) : memory_label(process.memory_bytes);
        ui.draw_text(ui.canvas(32), value, theme.muted, theme.font_size);
    }
    void detail(aetos::Ui& ui, std::string_view title, std::string_view value) {
        const auto& theme = ui.theme();
        ui.draw_text(ui.canvas(14), title, theme.muted, 12);
        ui.draw_text(ui.canvas(19), value, theme.text, 13);
    }
    void draw_details(aetos::Ui& ui, const Process& selected) {
        const auto& theme = ui.theme();
        ui.scroll_region("Selected process", ui.remaining_height(), [&] {
            ui.group([&] {
                ui.draw_text(ui.canvas(28), selected.name, theme.text, 20, true);
                ui.text("PID " + std::to_string(selected.id.pid));
                detail(ui, "Executable path", metadata(selected.path, selected));
                ui.columns(0.34f, 8, [&] {
                    detail(ui, "Threads", thread_label(selected));
                }, [&] {
                    detail(ui, "Started", metadata(selected.start_time, selected));
                });
            });
            double peak = static_cast<double>(selected.memory_bytes.value_or(1));
            for (const auto& sample : selected.history) {
                peak = std::max(peak, static_cast<double>(sample.memory_bytes.value_or(0)));
            }
            ui.text("Last 60 seconds");
            metric(ui, "CPU", cpu_label(selected.cpu_percent), selected.history, snapshot_->time, 56, true, 100);
            metric(ui, "Working set", memory_label(selected.memory_bytes), selected.history, snapshot_->time,
                56, false, std::max(peak, 1.0));
            if (ui.button("Copy details")) {
                copy_ = selected.name + "\nPID: " + std::to_string(selected.id.pid)
                    + "\nPath: " + std::string(metadata(selected.path, selected))
                    + "\nThreads: " + thread_label(selected)
                    + "\nStarted: " + std::string(metadata(selected.start_time, selected))
                    + "\nCPU: " + cpu_label(selected.cpu_percent)
                    + "\nWorking set: " + memory_label(selected.memory_bytes);
            }
            if (!copy_status_.empty()) ui.text(copy_status_);
        });
    }
    void draw_performance(aetos::Ui& ui) {
        ui.heading("Performance");
        std::string summary = "Last 60 seconds";
        if (demo_) summary += "  |  Demo data";
        if (settings_.paused) summary += "  |  Sampling paused";
        ui.text(summary);
        if (!snapshot_) {
            ui.text("Waiting for the first sample");
            return;
        }
        const float height = std::clamp(ui.remaining_height() * 0.26f, 65.0f, 180.0f);
        ui.group([&] {
            metric(ui, "Total CPU", cpu_label(snapshot_->cpu_percent), snapshot_->history, snapshot_->time,
                height, true, 100);
        });
        ui.group([&] {
            const auto used = memory_label(snapshot_->memory_bytes) + " / " + memory_label(snapshot_->total_memory_bytes);
            metric(ui, "Physical memory", used, snapshot_->history, snapshot_->time, height, false,
                static_cast<double>(std::max<std::uint64_t>(1, snapshot_->total_memory_bytes.value_or(1))));
        });
    }
    void draw_settings(aetos::Ui& ui) {
        ui.heading("Settings");
        ui.section("Appearance");
        bool appearance = false;
        ui.group([&] {
            ui.text("Theme");
            appearance |= ui.segmented("Theme", settings_.theme, themes);
            ui.text("Layout");
            appearance |= ui.segmented("Layout", settings_.layout, layouts);
            ui.text("Motion speed");
            appearance |= ui.segmented("Motion speed", settings_.motion, motions);
        });
        ui.section("Sampling");
        ui.group([&] {
            ui.text("Refresh interval");
            const bool rate = ui.segmented("Refresh interval", settings_.rate, rates);
            const bool paused = ui.toggle("Pause", "Keep the last sample visible", settings_.paused);
            if (rate || paused) sampler_.configure(periods[settings_.rate], settings_.paused);
        });
        if (appearance) {
            ui.set_theme(palette(settings_));
            redraw_.request();
        }
    }

    Sampler& sampler_;
    const aetos::win32::RedrawRequest& redraw_;
    bool demo_;
    Settings settings_;
    std::shared_ptr<const Snapshot> snapshot_;
    std::vector<std::size_t> visible_;
    Sort sort_;
    std::optional<ProcessId> selected_;
    std::optional<Process> unknown_selection_;
    std::string query_;
    std::string copy_;
    std::string_view copy_status_;
    std::size_t page_ = 0;
    std::size_t filter_ = 0;
    float fraction_ = 0.62f;
};
} // namespace

int main(int argc, char** argv) {
    const bool demo = argc == 2 && std::string_view(argv[1]) == "--demo-data";
    if (argc != 1 && !demo) {
        std::fputs("Usage: aetos_process_monitor [--demo-data]\n", stderr);
        return 2;
    }
    aetos::win32::RedrawRequest redraw;
    Sampler sampler(redraw, demo ? Sampler::Source(demo_snapshot) : Sampler::Source{});
    Monitor monitor(sampler, redraw, demo);
    return aetos::win32::run(L"Aetos Process Monitor", false, [&](aetos::Ui& ui) {
        monitor.draw(ui);
    }, palette({}), {.width = 1180, .height = 760, .min_width = 790, .min_height = 660}, {},
    [&](double, double, std::optional<aetos::win32::GpuSample>) { monitor.after_frame(); }, &redraw);
}
