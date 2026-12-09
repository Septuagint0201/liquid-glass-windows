#pragma once

#include "liquid_glass/renderer/image.hpp"

#include <cstdint>

namespace liquid_glass::renderer {

enum class BackdropStatus : std::uint8_t {
    valid,
    unavailable,
    invalid,
    protected_content,
    occluded,
};

struct BackdropFrame final {
    Image sharp{};
    std::uint64_t sequence{};
    double timestamp_seconds{};
    BackdropStatus status{BackdropStatus::unavailable};
    bool hdr{};

    [[nodiscard]] bool usable() const noexcept {
        return status == BackdropStatus::valid && !sharp.empty();
    }
};

class BackdropProvider {
public:
    virtual ~BackdropProvider() = default;
    [[nodiscard]] virtual BackdropFrame acquire(double time_seconds) noexcept = 0;
    virtual void reset() noexcept = 0;
};

class StaticTestProvider final : public BackdropProvider {
public:
    StaticTestProvider(std::uint32_t width, std::uint32_t height) noexcept;

    [[nodiscard]] BackdropFrame acquire(double time_seconds) noexcept override;
    void reset() noexcept override;
    void set_status(BackdropStatus status) noexcept { status_ = status; }

private:
    std::uint32_t width_{};
    std::uint32_t height_{};
    std::uint64_t sequence_{};
    BackdropStatus status_{BackdropStatus::valid};
};

}  // namespace liquid_glass::renderer
