#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "collector.hpp"

#include <aetos/win32.hpp>
#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

namespace process_monitor {
namespace {

class Handle {
public:
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() {
        if (*this) CloseHandle(value_);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }

private:
    HANDLE value_;
};

std::uint64_t file_ticks(FILETIME time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool access_denied() {
    const DWORD error = GetLastError();
    return error == ERROR_ACCESS_DENIED || error == ERROR_PRIVILEGE_NOT_HELD;
}

std::string utf8(std::wstring_view wide) {
    const auto length = static_cast<int>(wide.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string result(bytes, '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, result.data(), bytes, nullptr, nullptr) != bytes)
        return {};
    return result;
}

std::optional<std::string> utc_time(FILETIME time) {
    SYSTEMTIME utc{};
    if (!FileTimeToSystemTime(&time, &utc)) return {};
    std::array<char, 40> date{};
    std::snprintf(date.data(), date.size(), "%04u-%02u-%02u %02u:%02u:%02u UTC",
        unsigned(utc.wYear), unsigned(utc.wMonth), unsigned(utc.wDay),
        unsigned(utc.wHour), unsigned(utc.wMinute), unsigned(utc.wSecond));
    return date.data();
}

std::optional<CpuTimes> current_group_times() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) return {};
    return CpuTimes{file_ticks(idle), file_ticks(kernel), file_ticks(user)};
}

std::optional<CpuTimes> system_times() {
    if (GetActiveProcessorGroupCount() <= 1) return current_group_times();

    // GetSystemTimes is local to the calling thread's processor group. Sample
    // all groups when supported, then restore the sampler's previous affinity.
    if constexpr (sizeof(KAFFINITY) < 8) return {};
    DWORD size = 0;
    GetLogicalProcessorInformationEx(RelationGroup, nullptr, &size);
    constexpr auto groups_offset = offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Group)
        + offsetof(GROUP_RELATIONSHIP, GroupInfo);
    if (size < groups_offset + sizeof(PROCESSOR_GROUP_INFO)) return {};
    std::vector<std::byte> buffer(size);
    auto* info = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data());
    if (!GetLogicalProcessorInformationEx(RelationGroup, info, &size) || info->Relationship != RelationGroup)
        return {};
    const auto groups = info->Group.ActiveGroupCount;
    if (groups < 2 || size < groups_offset + sizeof(PROCESSOR_GROUP_INFO) * groups) return {};

    HANDLE thread = GetCurrentThread();
    GROUP_AFFINITY original{};
    if (!GetThreadGroupAffinity(thread, &original)) return {};
    CpuTimes sum{};
    bool complete = true;
    bool changed = false;
    for (WORD group = 0; group < groups; ++group) {
        PROCESSOR_GROUP_INFO member{};
        std::memcpy(&member, buffer.data() + groups_offset + group * sizeof(member), sizeof(member));
        GROUP_AFFINITY affinity{};
        affinity.Group = group;
        affinity.Mask = member.ActiveProcessorMask;
        if (!SetThreadGroupAffinity(thread, &affinity, nullptr)) {
            complete = false;
            break;
        }
        changed = true;
        const auto times = current_group_times();
        if (!times) {
            complete = false;
            break;
        }
        sum.idle += times->idle;
        sum.kernel += times->kernel;
        sum.user += times->user;
    }
    if (changed && !SetThreadGroupAffinity(thread, &original, nullptr)) return {};
    return complete ? std::optional{sum} : std::nullopt;
}

ProcessKind process_kind(HANDLE process, bool& denied) {
    HANDLE raw{};
    if (!OpenProcessToken(process, TOKEN_QUERY, &raw)) {
        denied |= access_denied();
        return ProcessKind::unknown;
    }
    const Handle token(raw);
    alignas(TOKEN_USER) std::array<std::byte, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> buffer{};
    DWORD received = 0;
    if (!GetTokenInformation(token.get(), TokenUser, buffer.data(), static_cast<DWORD>(buffer.size()), &received)) {
        denied |= access_denied();
        return ProcessKind::unknown;
    }
    const auto sid = reinterpret_cast<const TOKEN_USER*>(buffer.data())->User.Sid;
    return IsWellKnownSid(sid, WinLocalSystemSid) || IsWellKnownSid(sid, WinLocalServiceSid)
        || IsWellKnownSid(sid, WinNetworkServiceSid) ? ProcessKind::system : ProcessKind::user;
}

struct ProcessHistory {
    std::optional<std::uint64_t> cpu_ticks;
    std::vector<Sample> samples;
};

class SystemCollector {
public:
    Snapshot operator()() {
        Snapshot snapshot{};
        snapshot.time = Clock::now();
        const unsigned processors = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        const auto times = system_times();
        if (times && previous_system_ && processors == previous_processors_)
            snapshot.cpu_percent = system_cpu_percent(*previous_system_, *times);
        previous_system_ = times;

        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        if (GlobalMemoryStatusEx(&memory) && memory.ullAvailPhys <= memory.ullTotalPhys) {
            snapshot.total_memory_bytes = memory.ullTotalPhys;
            snapshot.memory_bytes = memory.ullTotalPhys - memory.ullAvailPhys;
        }
        update_history(system_history_, {snapshot.time, snapshot.cpu_percent, snapshot.memory_bytes});
        snapshot.history = system_history_;

        FILETIME enumerated_at{};
        GetSystemTimeAsFileTime(&enumerated_at);
        const Handle list(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        std::map<ProcessId, ProcessHistory> current;
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (list && Process32FirstW(list.get(), &entry)) {
            do {
                auto process = read_process(entry, file_ticks(enumerated_at));
                if (!process) continue;
                if (process->id.creation_time) {
                    auto& history = current[process->id];
                    if (const auto found = process_history_.find(process->id); found != process_history_.end()) {
                        Process previous{};
                        previous.id = process->id;
                        previous.cpu_ticks = found->second.cpu_ticks;
                        if (processors == previous_processors_)
                            process->cpu_percent = process_cpu_percent(previous, *process,
                                snapshot.time - previous_time_, processors);
                        history.samples = std::move(found->second.samples);
                    }
                    history.cpu_ticks = process->cpu_ticks;
                    update_history(history.samples, {snapshot.time, process->cpu_percent, process->memory_bytes});
                    process->history = history.samples;
                }
                snapshot.processes.push_back(std::move(*process));
            } while (Process32NextW(list.get(), &entry));
        }
        process_history_ = std::move(current);
        previous_time_ = snapshot.time;
        previous_processors_ = processors;
        return snapshot;
    }

private:
    std::optional<Process> read_process(const PROCESSENTRY32W& entry, std::uint64_t enumerated_at) {
        Process process{};
        process.id.pid = entry.th32ProcessID;
        process.name = utf8(entry.szExeFile);
        process.threads = entry.cntThreads;
        if (process.id.pid == 0 || std::wstring_view(entry.szExeFile) == L"System")
            process.kind = ProcessKind::system;

        const Handle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process.id.pid));
        if (!handle) {
            process.access_denied = access_denied() || process.id.pid == 0;
            return process;
        }

        FILETIME created{}, exited{}, kernel{}, user{};
        if (GetProcessTimes(handle.get(), &created, &exited, &kernel, &user)) {
            const auto started = file_ticks(created);
            // The PID can be reused between the Toolhelp snapshot and OpenProcess.
            if (started > enumerated_at) return {};
            process.id.creation_time = started;
            process.start_time = utc_time(created);
            process.cpu_ticks = file_ticks(kernel) + file_ticks(user);
        } else {
            process.access_denied |= access_denied();
        }

        if (process.kind == ProcessKind::unknown)
            process.kind = process_kind(handle.get(), process.access_denied);
        DWORD length = static_cast<DWORD>(path_buffer_.size());
        if (QueryFullProcessImageNameW(handle.get(), 0, path_buffer_.data(), &length)) {
            process.path = utf8({path_buffer_.data(), length});
        } else {
            process.access_denied |= access_denied();
        }
        PROCESS_MEMORY_COUNTERS counters{};
        counters.cb = sizeof(counters);
        if (K32GetProcessMemoryInfo(handle.get(), &counters, sizeof(counters))) {
            process.memory_bytes = counters.WorkingSetSize;
        } else {
            process.access_denied |= access_denied();
        }
        return process;
    }

    Clock::time_point previous_time_{};
    unsigned previous_processors_ = 0;
    std::optional<CpuTimes> previous_system_;
    std::vector<Sample> system_history_;
    std::map<ProcessId, ProcessHistory> process_history_;
    std::wstring path_buffer_ = std::wstring(32768, L'\0');
};

} // namespace

Sampler::Sampler(const aetos::win32::RedrawRequest& redraw, Source source)
    : worker_([this, &redraw, source = std::move(source)](std::stop_token stop) mutable {
        run(redraw, std::move(source), stop);
    }) {}

Sampler::~Sampler() = default;

std::shared_ptr<const Snapshot> Sampler::snapshot() const {
    return snapshot_.load();
}

void Sampler::configure(std::chrono::milliseconds interval, bool paused) {
    interval = std::max(interval, std::chrono::milliseconds(100));
    {
        const std::lock_guard lock(mutex_);
        if (interval_ == interval && paused_ == paused) return;
        interval_ = interval;
        paused_ = paused;
        ++revision_;
    }
    changed_.notify_all();
}

void Sampler::run(const aetos::win32::RedrawRequest& redraw, Source source, std::stop_token stop) {
    if (!source) source = SystemCollector{};
    std::unique_lock lock(mutex_);
    while (!stop.stop_requested()) {
        if (!changed_.wait(lock, stop, [this] { return !paused_; })) break;
        const auto revision = revision_;
        const auto next = Clock::now() + interval_;
        lock.unlock();
        auto sampled = std::make_shared<const Snapshot>(source());
        lock.lock();
        if (stop.stop_requested()) break;
        if (revision_ != revision) continue;
        snapshot_.store(std::move(sampled));
        redraw.request();
        changed_.wait_until(lock, stop, next, [this, revision] { return revision_ != revision; });
    }
}

} // namespace process_monitor
