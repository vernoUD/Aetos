#include "model.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace process_monitor {
namespace {

std::string fold_ascii(std::string_view value) {
    std::string folded(value);
    for (char& character : folded) {
        if (character >= 'A' && character <= 'Z')
            character = static_cast<char>(character + ('a' - 'A'));
    }
    return folded;
}

bool matches_filter(ProcessKind kind, Filter filter) {
    return filter == Filter::all
        || (filter == Filter::user && kind == ProcessKind::user)
        || (filter == Filter::system && kind == ProcessKind::system);
}

template<class T>
int compare(const T& left, const T& right, bool descending = false) {
    if (right < left) return descending ? -1 : 1;
    if (left < right) return descending ? 1 : -1;
    return 0;
}

template<class T>
int compare_metric(const std::optional<T>& left, const std::optional<T>& right, bool descending) {
    if (left && right) return compare(*left, *right, descending);
    return compare(right.has_value(), left.has_value());
}

std::optional<double> finite_cpu(std::optional<double> value) {
    return value && std::isfinite(*value) ? value : std::nullopt;
}

} // namespace

bool same_process(ProcessId previous, ProcessId current) {
    return previous.creation_time.has_value() && previous == current;
}

std::optional<double> system_cpu_percent(CpuTimes previous, CpuTimes current) {
    if (current.idle < previous.idle || current.kernel < previous.kernel || current.user < previous.user)
        return std::nullopt;

    const auto idle = current.idle - previous.idle;
    const auto kernel = current.kernel - previous.kernel;
    const auto user = current.user - previous.user;
    if (idle > kernel || (kernel == 0 && user == 0)) return std::nullopt;

    const auto busy = static_cast<double>(kernel - idle) + static_cast<double>(user);
    const auto total = static_cast<double>(kernel) + static_cast<double>(user);
    return 100.0 * busy / total;
}

std::optional<double> process_cpu_percent(const Process& previous, const Process& current,
        Clock::duration elapsed, unsigned logical_processors) {
    if (!same_process(previous.id, current.id) || !previous.cpu_ticks || !current.cpu_ticks
            || *current.cpu_ticks < *previous.cpu_ticks || elapsed <= Clock::duration::zero()
            || logical_processors == 0)
        return std::nullopt;

    using CpuTicks = std::chrono::duration<double, std::ratio<1, 10'000'000>>;
    const auto capacity = CpuTicks(elapsed).count() * logical_processors;
    const auto delta = static_cast<double>(*current.cpu_ticks - *previous.cpu_ticks);
    return std::min(100.0, 100.0 * delta / capacity);
}

void update_history(std::vector<Sample>& history, Sample current) {
    if (!history.empty()) {
        if (current.time < history.back().time) history.clear();
        else if (current.time == history.back().time) history.pop_back();
    }
    const auto cutoff = current.time - std::chrono::seconds(60);
    const auto first = std::ranges::lower_bound(history, cutoff, {}, &Sample::time);
    history.erase(history.begin(), first);
    history.push_back(std::move(current));
}

std::vector<std::size_t> filter_and_sort(std::span<const Process> processes,
        std::string_view query, Filter filter, Sort sort) {
    struct Match {
        std::size_t row;
        std::string name;
    };

    const std::string needle = fold_ascii(query);
    std::vector<Match> matches;
    matches.reserve(processes.size());
    for (std::size_t row = 0; row < processes.size(); ++row) {
        const auto& process = processes[row];
        if (!matches_filter(process.kind, filter)) continue;
        auto name = fold_ascii(process.name);
        if (name.find(needle) != std::string::npos
                || std::to_string(process.id.pid).find(needle) != std::string::npos) {
            matches.push_back({row, std::move(name)});
        }
    }

    std::ranges::sort(matches, [&](const Match& left, const Match& right) {
        const auto& a = processes[left.row];
        const auto& b = processes[right.row];
        int order = 0;
        switch (sort.column) {
        case SortColumn::name: order = compare(left.name, right.name, sort.descending); break;
        case SortColumn::pid: order = compare(a.id.pid, b.id.pid, sort.descending); break;
        case SortColumn::cpu:
            order = compare_metric(finite_cpu(a.cpu_percent), finite_cpu(b.cpu_percent), sort.descending);
            break;
        case SortColumn::memory: order = compare_metric(a.memory_bytes, b.memory_bytes, sort.descending); break;
        }
        if (order != 0) return order < 0;
        if (left.name != right.name) return left.name < right.name;
        if (a.id != b.id) return a.id < b.id;
        return left.row < right.row;
    });

    std::vector<std::size_t> rows;
    rows.reserve(matches.size());
    for (const auto& match : matches) rows.push_back(match.row);
    return rows;
}

} // namespace process_monitor
