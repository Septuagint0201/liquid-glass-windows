#pragma once

#include "liquid_glass/renderer/image.hpp"

#include <cstdint>
#include <vector>

namespace liquid_glass::renderer {

enum class WorkingFormat : std::uint8_t {
    rgba16_float,
    rgba8_unorm,
};

struct DualKawaseConfig final {
    std::uint32_t levels{4U};
    WorkingFormat format{WorkingFormat::rgba16_float};
};

class DualKawaseGraph final {
public:
    [[nodiscard]] bool rebuild(
        std::uint32_t width,
        std::uint32_t height,
        DualKawaseConfig config = {}) noexcept;

    [[nodiscard]] bool execute(const Image& sharp) noexcept;
    [[nodiscard]] const Image& blurred() const noexcept { return blurred_; }
    [[nodiscard]] bool ready() const noexcept { return ready_; }
    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }
    [[nodiscard]] WorkingFormat format() const noexcept { return format_; }
    [[nodiscard]] std::size_t level_count() const noexcept { return down_.size(); }

private:
    static void downsample(const Image& source, Image& destination) noexcept;
    static void upsample(const Image& source, Image& destination) noexcept;

    std::uint32_t width_{};
    std::uint32_t height_{};
    WorkingFormat format_{WorkingFormat::rgba16_float};
    bool ready_{};
    std::vector<Image> down_{};
    std::vector<Image> up_{};
    Image blurred_{};
};

}  // namespace liquid_glass::renderer
