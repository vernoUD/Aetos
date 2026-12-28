#pragma once

#include "model.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace aetos::win32 {
class RedrawRequest;
}

namespace process_monitor {

class Sampler {
public:
    using Source = std::function<Snapshot()>;

    explicit Sampler(const aetos::win32::RedrawRequest& redraw, Source source = {});
    ~Sampler();
    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    [[nodiscard]] std::shared_ptr<const Snapshot> snapshot() const;
    void configure(std::chrono::milliseconds interval, bool paused);

private:
    void run(const aetos::win32::RedrawRequest& redraw, Source source, std::stop_token stop);

    std::atomic<std::shared_ptr<const Snapshot>> snapshot_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::chrono::milliseconds interval_{1000};
    bool paused_ = false;
    unsigned revision_ = 0;
    // Destroy the worker before the state it can still access.
    std::jthread worker_;
};

} // namespace process_monitor
