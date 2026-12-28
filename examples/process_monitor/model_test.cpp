#include "model.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {

using namespace process_monitor;
using namespace std::chrono_literals;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "Process Monitor model test: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool near(std::optional<double> result, double expected) {
    return result && std::abs(*result - expected) < 0.0001;
}

Process measured_process(ProcessId id, std::string_view name, ProcessKind kind,
        double cpu_percent, std::uint64_t memory_bytes) {
    Process process{};
    process.id = id;
    process.name = name;
    process.kind = kind;
    process.cpu_percent = cpu_percent;
    process.memory_bytes = memory_bytes;
    return process;
}

void test_filter_and_sort() {
    Process inaccessible{};
    inaccessible.id = {80, std::nullopt};
    inaccessible.name = "Other.exe";
    inaccessible.access_denied = true;
    const std::array processes{
        measured_process({20, 100}, "Explorer.exe", ProcessKind::user, 12.0, 500),
        measured_process({100, 200}, "System", ProcessKind::system, 2.0, 1200),
        inaccessible,
        measured_process({9, 800}, "explorer.EXE", ProcessKind::user, 12.0, 100),
        measured_process({40, 900}, "helper.exe", ProcessKind::system,
            std::numeric_limits<double>::quiet_NaN(), 0),
    };
    const Sort pid_ascending{SortColumn::pid, false};
    check(filter_and_sort(processes, "ExPLORER", Filter::all, pid_ascending)
        == std::vector<std::size_t>{3, 0}, "case-insensitive name search and numeric PID ordering");
    check(filter_and_sort(processes, "100", Filter::all, pid_ascending)
        == std::vector<std::size_t>{1}, "PID search");
    check(filter_and_sort(processes, "explorer", Filter::system, pid_ascending).empty(),
        "search and account filter combine");
    check(filter_and_sort(processes, "", Filter::user, pid_ascending)
        == std::vector<std::size_t>{3, 0}, "user filter excludes system and unknown");
    check(filter_and_sort(processes, "", Filter::system, pid_ascending)
        == std::vector<std::size_t>{4, 1}, "system filter excludes user and unknown");
    check(filter_and_sort(processes, "", Filter::all, {SortColumn::name, true})
        == std::vector<std::size_t>{1, 2, 4, 3, 0}, "name sorting applies direction and breaks ties by identity");
    check(filter_and_sort(processes, "", Filter::all, {SortColumn::cpu, true})
        == std::vector<std::size_t>{3, 0, 1, 4, 2}, "CPU sort breaks ties and places invalid values last");
    check(filter_and_sort(processes, "", Filter::all, {SortColumn::cpu, false})
        == std::vector<std::size_t>{1, 3, 0, 4, 2}, "missing CPU remains last after reversing order");
    check(filter_and_sort(processes, "", Filter::all, {SortColumn::memory, false})
        == std::vector<std::size_t>{4, 3, 0, 1, 2}, "zero bytes are measured and missing memory sorts last");
    check(filter_and_sort(processes, "", Filter::all, {SortColumn::memory, true})
        == std::vector<std::size_t>{1, 0, 3, 4, 2}, "memory sorting uses numeric byte values");
}

void test_cpu_percentages() {
    const CpuTimes system{.idle = 30, .kernel = 50, .user = 20};
    check(near(system_cpu_percent(system, {.idle = 90, .kernel = 130, .user = 40}), 40.0),
        "system CPU subtracts idle from kernel plus user");
    check(near(system_cpu_percent(system, {.idle = 130, .kernel = 150, .user = 20}), 0.0),
        "all-idle interval is measured as zero");
    check(near(system_cpu_percent(system, {.idle = 30, .kernel = 50, .user = 120}), 100.0),
        "all-busy interval is measured as one hundred");
    check(!system_cpu_percent(system, system), "a zero delta is undefined");
    check(!system_cpu_percent(system, {.idle = 25, .kernel = 55, .user = 40}),
        "regressed system counters are unavailable");

    Process previous{};
    previous.id = {25, 100};
    previous.cpu_ticks = 20'000'000;
    Process next = previous;
    next.cpu_ticks = 25'000'000;
    check(near(process_cpu_percent(previous, next, 1s, 2), 25.0),
        "process CPU is normalized by elapsed time and logical processor count");
    check(near(process_cpu_percent(previous, next, 250ms, 2), 100.0),
        "process CPU uses the actual refresh interval");
    check(near(process_cpu_percent(previous, previous, 1s, 2), 0.0),
        "an idle process has zero CPU");
    check(!process_cpu_percent(previous, next, 0s, 2) && !process_cpu_percent(previous, next, 1s, 0),
        "invalid capacities yield no measurement");
    check(!process_cpu_percent(next, previous, 1s, 2), "regressed process counters are unavailable");
    next.id.creation_time = 101;
    check(!same_process(previous.id, next.id) && !process_cpu_percent(previous, next, 1s, 2),
        "a reused PID cannot inherit CPU measurements");
    next.id.creation_time.reset();
    check(!same_process(next.id, next.id) && !process_cpu_percent(next, next, 1s, 2),
        "two observations without creation time cannot establish identity");
    next.id = previous.id;
    next.cpu_ticks.reset();
    check(!process_cpu_percent(previous, next, 1s, 2), "missing process counters stay unavailable");
}

void test_history() {
    std::vector<Sample> history;
    const auto start = Clock::time_point{} + 120s;
    update_history(history, {start, 1.0, 32});
    update_history(history, {start + 1s, 2.0, 48});
    update_history(history, {start + 60s, 3.0, 64});
    check(history.size() == 3 && history.front().time == start, "a sample at exactly 60 seconds remains");
    update_history(history, {start + 61s, 4.0, 96});
    check(history.size() == 3 && history.front().time == start + 1s,
        "history is bounded by wall time rather than refresh count");
    update_history(history, {start + 61s, std::nullopt, 100});
    check(history.size() == 3 && !history.back().cpu_percent && history.back().memory_bytes == 100,
        "a replacement preserves unavailable values as gaps instead of using a fake zero");
}

} // namespace

int main() {
    test_filter_and_sort();
    test_cpu_percentages();
    test_history();
}
