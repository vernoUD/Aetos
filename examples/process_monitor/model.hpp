#pragma once

#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace process_monitor {

using Clock = std::chrono::steady_clock;

struct ProcessId {
    std::uint32_t pid{};
    // An opaque creation timestamp from the collector, stored as FILETIME ticks on Windows.
    std::optional<std::uint64_t> creation_time;

    auto operator<=>(const ProcessId&) const = default;
};

[[nodiscard]] bool same_process(ProcessId previous, ProcessId current);

enum class ProcessKind { user, system, unknown };
enum class Filter { all, user, system };
enum class SortColumn { name, pid, cpu, memory };

struct Sort {
    SortColumn column = SortColumn::cpu;
    bool descending = true;
};

struct Sample {
    Clock::time_point time;
    std::optional<double> cpu_percent;
    std::optional<std::uint64_t> memory_bytes;
};

struct Process {
    ProcessId id;
    std::string name;
    ProcessKind kind = ProcessKind::unknown;
    std::optional<std::string> path;
    std::optional<std::uint32_t> threads;
    std::optional<std::string> start_time;
    bool access_denied = false;
    std::optional<std::uint64_t> cpu_ticks;
    std::optional<double> cpu_percent;
    std::optional<std::uint64_t> memory_bytes;
    std::vector<Sample> history;
};

struct Snapshot {
    Clock::time_point time;
    std::vector<Process> processes;
    std::optional<double> cpu_percent;
    std::optional<std::uint64_t> memory_bytes;
    std::optional<std::uint64_t> total_memory_bytes;
    std::vector<Sample> history;
};

struct CpuTimes {
    std::uint64_t idle{};
    std::uint64_t kernel{};
    std::uint64_t user{};
};

// Counters use 100-nanosecond ticks, with idle time included in kernel time.
// Both percentages represent the share of total processor capacity (0–100).
[[nodiscard]] std::optional<double> system_cpu_percent(CpuTimes previous, CpuTimes current);
[[nodiscard]] std::optional<double> process_cpu_percent(const Process& previous, const Process& current,
    Clock::duration elapsed, unsigned logical_processors);

void update_history(std::vector<Sample>& history, Sample current);

[[nodiscard]] std::vector<std::size_t> filter_and_sort(std::span<const Process> processes,
    std::string_view query, Filter filter, Sort sort);

} // namespace process_monitor
