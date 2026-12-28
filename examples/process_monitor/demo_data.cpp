#include "demo_data.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <string_view>

namespace process_monitor {
namespace {

struct Fixture {
    std::string_view name;
    std::uint32_t pid;
    double cpu;
    unsigned memory_mib;
    unsigned threads;
    bool system;
};

constexpr std::array<Fixture, 20> fixtures{{
    {"Lumen Studio.exe", 4312, 16.8, 1820, 32, false},
    {"Lumen Render.exe", 4360, 11.3, 1248, 18, false},
    {"Northwind Browser.exe", 2204, 8.2, 884, 26, false},
    {"Cedar Index.exe", 3180, 6.0, 296, 9, false},
    {"Studio Audio.exe", 4128, 4.3, 140, 14, false},
    {"Orchard Engine.exe", 5220, 3.6, 528, 22, false},
    {"Lumen Cache.exe", 4392, 2.8, 264, 6, false},
    {"Display Bridge.exe", 620, 2.4, 148, 16, true},
    {"Maps Preview.exe", 6040, 1.8, 220, 12, false},
    {"Harbor Notes.exe", 1944, 1.2, 108, 8, false},
    {"Aurora Sync.exe", 5088, 0.9, 120, 7, false},
    {"Cedar Search.exe", 3216, 0.8, 82, 5, false},
    {"Clock Service.exe", 828, 0.6, 36, 4, true},
    {"Pebble Terminal.exe", 2920, 0.4, 70, 6, false},
    {"Surface Broker.exe", 748, 0.3, 42, 5, true},
    {"Juniper Queue.exe", 864, 0.2, 24, 4, true},
    {"Atlas Service.exe", 936, 0.2, 52, 6, true},
    {"Fern Clipboard.exe", 2612, 0.1, 22, 3, false},
    {"License Agent.exe", 1020, 0.1, 28, 3, true},
    {"Integrity Guard.exe", 576, 0, 0, 7, true},
}};

constexpr std::uint64_t mib = 1024 * 1024;

} // namespace

Snapshot demo_snapshot() {
    using namespace std::chrono_literals;
    Snapshot snapshot{};
    snapshot.time = Clock::time_point{} + 60s;
    snapshot.cpu_percent = 48.4;
    snapshot.memory_bytes = 9600 * mib;
    snapshot.total_memory_bytes = 16384 * mib;

    for (int second = 0; second < 60; ++second) {
        const double t = second;
        const double spike = 27 * std::exp(-std::pow((t - 41) / 3.8, 2));
        const double cpu = 34 + 9 * std::sin(t * 0.41) + 5 * std::sin(t * 1.37) + spike;
        const auto memory = static_cast<std::uint64_t>(7700 + t * 27 + 150 * std::sin(t * 0.34)) * mib;
        snapshot.history.push_back({Clock::time_point{} + std::chrono::seconds(second), cpu, memory});
    }
    snapshot.history.push_back({snapshot.time, snapshot.cpu_percent, snapshot.memory_bytes});

    for (const Fixture& fixture : fixtures) {
        Process process{};
        process.id.pid = fixture.pid;
        process.name = fixture.name;
        process.kind = fixture.system ? ProcessKind::system : ProcessKind::user;
        process.threads = fixture.threads;
        if (fixture.memory_mib == 0) {
            process.access_denied = true;
        } else {
            process.id.creation_time = 100'000 + fixture.pid;
            process.path = std::string(fixture.system ? "C:\\Demo\\Services\\" : "C:\\Demo\\Apps\\") + process.name;
            process.start_time = "2026-01-15 09:24:00 UTC";
            process.cpu_percent = fixture.cpu;
            process.memory_bytes = fixture.memory_mib * mib;
            for (int second = 0; second < 60; ++second) {
                const double t = second + fixture.pid % 13;
                const double burst = 2.2 * std::exp(-std::pow((second - 39) / 4.5, 2));
                const double cpu = fixture.cpu * std::max(0.05, 0.64 + 0.31 * std::sin(t * 0.48)
                    + 0.18 * std::sin(t * 1.45) + burst);
                const auto memory = static_cast<std::uint64_t>(fixture.memory_mib
                    * (0.71 + second * 0.004 + 0.055 * std::sin(t * 0.18))) * mib;
                process.history.push_back({Clock::time_point{} + std::chrono::seconds(second), cpu, memory});
            }
            process.history.push_back({snapshot.time, process.cpu_percent, process.memory_bytes});
        }
        snapshot.processes.push_back(std::move(process));
    }
    return snapshot;
}

} // namespace process_monitor
