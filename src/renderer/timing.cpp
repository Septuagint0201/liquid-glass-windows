#include "liquid_glass/renderer/timing.hpp"

#include <algorithm>

namespace liquid_glass::renderer {

void CpuFrameTimer::begin() noexcept { started_ = Clock::now(); }

FrameTiming CpuFrameTimer::end(bool gpu_valid, double gpu_ms) noexcept {
    const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - started_);
    ++frame_index_;
    return {
        frame_index_,
        std::max(elapsed.count(), 0.0),
        std::max(gpu_ms, 0.0),
        gpu_valid,
    };
}

}  // namespace liquid_glass::renderer
