#include "liquid_glass/core/host_contract.hpp"
#include "liquid_glass/core/material.hpp"
#include "liquid_glass/core/renderer_contract.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

}  // namespace

int main() {
    using liquid_glass::core::MaterialSettings;

    auto invalid = MaterialSettings{};
    invalid.blur_mix = 2.0F;
    invalid.refraction_px = -1.0F;
    invalid.dispersion_px = std::numeric_limits<float>::quiet_NaN();
    invalid.roughness = 0.0F;
    invalid.noise_strength = 1.0F;
    invalid.tint[0] = -0.5F;
    invalid.tint[1] = std::numeric_limits<float>::infinity();

    const auto safe = liquid_glass::core::normalize(invalid);
    require(safe.blur_mix == 1.0F, "blur mix must clamp to one");
    require(safe.refraction_px == 0.0F, "refraction must not be negative");
    require(std::isfinite(safe.dispersion_px), "dispersion must be finite");
    require(safe.roughness == 0.02F, "roughness must retain a stable floor");
    require(safe.noise_strength == 0.25F, "noise must clamp to its safety ceiling");
    require(safe.tint[0] == 0.0F, "tint channels must clamp to zero");
    require(std::isfinite(safe.tint[1]), "tint channels must be finite");

    const auto constants = liquid_glass::core::make_constants(
        invalid,
        {256.0F, -256.0F},
        std::numeric_limits<float>::infinity());
    require(constants.optics[0] == safe.blur_mix, "constant buffer must use normalized optics");
    require(constants.dynamics[0] == 128.0F, "positive motion must clamp");
    require(constants.dynamics[1] == -128.0F, "negative motion must clamp");
    require(constants.dynamics[3] == 0.0F, "non-finite time must reset");

    const liquid_glass::core::HostSurfaceSnapshot snapshot{};
    require(
        snapshot.contract_version == liquid_glass::core::host_contract_version,
        "host snapshots must advertise the current contract");

    const liquid_glass::core::RendererDevice renderer_device{};
    require(
        renderer_device.contract_version == liquid_glass::core::renderer_contract_version,
        "renderer devices must advertise the current contract");

    std::cout << "PASS: material and host contracts\n";
    return EXIT_SUCCESS;
}
