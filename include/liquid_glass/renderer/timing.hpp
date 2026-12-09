#pragma once

#include <chrono>
#include <cstdint>

namespace liquid_glass::renderer {

struct FrameTiming final {
    std::uint64_t frame_index{};
    double cpu_ms{};
    double gpu_ms{};
    bool gpu_valid{};
};

class CpuFrameTimer final {
public:
    void begin() noexcept;
    [[nodiscard]] FrameTiming end(bool gpu_valid = false, double gpu_ms = 0.0) noexcept;

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point started_{};
    std::uint64_t frame_index_{};
};

}  // namespace liquid_glass::renderer
