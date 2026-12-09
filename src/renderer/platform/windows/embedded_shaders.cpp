#include "liquid_glass/platform/windows/embedded_shaders.hpp"

#include "blur_downsample_ps.embedded.hpp"
#include "blur_upsample_ps.embedded.hpp"
#include "fullscreen_vs.embedded.hpp"
#include "liquid_glass_ps.embedded.hpp"

namespace liquid_glass::platform::windows {
namespace {

[[nodiscard]] ShaderBytecode bytecode(
    const std::uint8_t* data,
    std::size_t size) noexcept {
    return ShaderBytecode{data, size};
}

}  // namespace

EmbeddedShaderSet embedded_shaders() noexcept {
    return EmbeddedShaderSet{
        .blur = BlurShaderBytecode{
            .fullscreen_vs = bytecode(
                ::liquid_glass::shaders::fullscreen_vs_cso,
                ::liquid_glass::shaders::fullscreen_vs_cso_size),
            .downsample_ps = bytecode(
                ::liquid_glass::shaders::blur_downsample_ps_cso,
                ::liquid_glass::shaders::blur_downsample_ps_cso_size),
            .upsample_ps = bytecode(
                ::liquid_glass::shaders::blur_upsample_ps_cso,
                ::liquid_glass::shaders::blur_upsample_ps_cso_size),
        },
        .composite = CompositeShaderBytecode{
            .fullscreen_vs = bytecode(
                ::liquid_glass::shaders::fullscreen_vs_cso,
                ::liquid_glass::shaders::fullscreen_vs_cso_size),
            .composite_ps = bytecode(
                ::liquid_glass::shaders::liquid_glass_ps_cso,
                ::liquid_glass::shaders::liquid_glass_ps_cso_size),
        },
    };
}

}  // namespace liquid_glass::platform::windows
