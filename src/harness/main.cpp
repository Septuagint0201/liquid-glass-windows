#include "liquid_glass/renderer/harness.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    using liquid_glass::core::MaterialSettings;
    using liquid_glass::renderer::ReferenceHarness;
    using liquid_glass::renderer::SurfaceGeometry;
    using liquid_glass::renderer::SurfaceShape;

    const std::string output = argc > 1 ? argv[1] : "liquid-glass-harness.ppm";
    ReferenceHarness harness(192U, 108U);
    if (!harness.initialize()) {
        std::cerr << "FAIL: harness initialization\n";
        return EXIT_FAILURE;
    }
    MaterialSettings material{};
    SurfaceGeometry geometry{};
    geometry.shape = SurfaceShape::capsule;
    geometry.width = 0.76F;
    geometry.height = 0.42F;
    if (!harness.render(1.0F, material, geometry)) {
        std::cerr << "FAIL: reference render\n";
        return EXIT_FAILURE;
    }
    if (!harness.save_ppm(output)) {
        std::cerr << "FAIL: capture output\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS: standalone reference harness, digest=0x" << std::hex
              << harness.capture_digest() << std::dec << "\n";
    return EXIT_SUCCESS;
}
