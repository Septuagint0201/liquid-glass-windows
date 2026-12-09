#pragma once

#include "liquid_glass/platform/windows/d3d11_graph.hpp"

namespace liquid_glass::platform::windows {

struct EmbeddedShaderSet final {
    BlurShaderBytecode blur{};
    CompositeShaderBytecode composite{};
};

[[nodiscard]] EmbeddedShaderSet embedded_shaders() noexcept;

}  // namespace liquid_glass::platform::windows
