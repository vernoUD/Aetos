#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>

namespace aetos::win32::detail {

// Queries the immediate context asynchronously. A full ring skips a sample
// rather than flushing or stalling the renderer.
class GpuTimer {
public:
    void initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
        for (auto& slot : slots_) {
            D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
            if (FAILED(device->CreateQuery(&desc, slot.clock.GetAddressOf()))) return;
            desc.Query = D3D11_QUERY_TIMESTAMP;
            if (FAILED(device->CreateQuery(&desc, slot.start.GetAddressOf()))
                || FAILED(device->CreateQuery(&desc, slot.end.GetAddressOf()))) return;
        }
        context_ = context;
    }

    void begin(std::size_t frame) {
        if (!context_ || count_ == slots_.size()) return;
        auto& slot = slots_[(first_ + count_) % slots_.size()];
        slot.frame = frame;
        context_->Begin(slot.clock.Get());
        context_->End(slot.start.Get());
        active_ = true;
    }

    void end(bool keep = true) {
        if (!active_) return;
        auto& slot = slots_[(first_ + count_) % slots_.size()];
        context_->End(slot.end.Get());
        context_->End(slot.clock.Get());
        if (keep) ++count_;
        active_ = false;
    }

    std::optional<std::pair<std::size_t, double>> poll() {
        if (!count_) return {};
        auto& slot = slots_[first_];
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        UINT64 start{}, end{};
        constexpr UINT flags = D3D11_ASYNC_GETDATA_DONOTFLUSH;
        const HRESULT got_clock = context_->GetData(slot.clock.Get(), &clock, sizeof(clock), flags);
        if (got_clock == S_FALSE) return {};
        if (SUCCEEDED(got_clock) && !clock.Disjoint && clock.Frequency) {
            const HRESULT got_start = context_->GetData(slot.start.Get(), &start, sizeof(start), flags);
            const HRESULT got_end = context_->GetData(slot.end.Get(), &end, sizeof(end), flags);
            if (got_start == S_FALSE || got_end == S_FALSE) return {};
            if (SUCCEEDED(got_start) && SUCCEEDED(got_end) && end >= start) {
                const std::pair result{slot.frame, 1000.0 * static_cast<double>(end - start) / clock.Frequency};
                advance();
                return result;
            }
        }
        advance();
        return {};
    }

private:
    void advance() {
        first_ = (first_ + 1) % slots_.size();
        --count_;
    }

    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Query> clock, start, end;
        std::size_t frame{};
    };
    std::array<Slot, 12> slots_;
    ID3D11DeviceContext* context_{};
    std::size_t first_{}, count_{};
    bool active_{};
};

} // namespace aetos::win32::detail
