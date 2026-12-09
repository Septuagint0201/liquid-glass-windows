#include "liquid_glass/renderer/harness.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>

namespace {

using liquid_glass::renderer::Image;
using liquid_glass::renderer::Rgba;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

[[nodiscard]] bool images_equal(const Image& left, const Image& right) noexcept {
    if (left.width() != right.width() || left.height() != right.height()) {
        return false;
    }
    for (std::size_t index = 0; index < left.pixels().size(); ++index) {
        const Rgba& a = left.pixels()[index];
        const Rgba& b = right.pixels()[index];
        if (a.r != b.r || a.g != b.g || a.b != b.b || a.a != b.a) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool image_is_finite_and_normalized(const Image& image) noexcept {
    if (image.empty()) {
        return false;
    }
    for (const Rgba pixel : image.pixels()) {
        if (!std::isfinite(pixel.r) || !std::isfinite(pixel.g) ||
            !std::isfinite(pixel.b) || !std::isfinite(pixel.a) ||
            pixel.r < 0.0F || pixel.r > 1.0F || pixel.g < 0.0F || pixel.g > 1.0F ||
            pixel.b < 0.0F || pixel.b > 1.0F || pixel.a < 0.0F || pixel.a > 1.0F) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] Image source_over(const Image& behind, const Image& foreground) noexcept {
    if (behind.empty() || foreground.empty() || behind.width() != foreground.width() ||
        behind.height() != foreground.height()) {
        return {};
    }
    Image output(behind.width(), behind.height());
    for (std::uint32_t y = 0; y < output.height(); ++y) {
        for (std::uint32_t x = 0; x < output.width(); ++x) {
            const Rgba background = behind.at(x, y);
            const Rgba layer = foreground.at(x, y);
            const float inverse_alpha = 1.0F - layer.a;
            output.at(x, y) = liquid_glass::renderer::clamp_rgba({
                layer.r * layer.a + background.r * inverse_alpha,
                layer.g * layer.a + background.g * inverse_alpha,
                layer.b * layer.a + background.b * inverse_alpha,
                layer.a + background.a * inverse_alpha,
            });
        }
    }
    return output;
}

[[nodiscard]] Image blur(const Image& sharp) {
    liquid_glass::renderer::DualKawaseGraph graph;
    require(graph.rebuild(sharp.width(), sharp.height(), {.levels = 4U}),
        "test blur graph must rebuild");
    require(graph.execute(sharp), "test blur graph must execute");
    return graph.blurred();
}

struct TwoLayerResult final {
    Image first_layer{};
    Image second_layer{};
    Image output{};
};

[[nodiscard]] TwoLayerResult render_two_layers(
    const Image& shared_sharp,
    const liquid_glass::renderer::SurfaceField& first_field,
    const liquid_glass::renderer::SurfaceField& second_field,
    const liquid_glass::core::MaterialSettings& material,
    liquid_glass::renderer::LayerMode mode) {
    using namespace liquid_glass::renderer;

    require(mode == LayerMode::physical_stack || mode == LayerMode::shared_backdrop,
        "two-layer reference driver accepts only conforming layer modes");
    // LayerMode selects graph routing: the per-layer optical formula is the
    // same when both modes receive the same input. Physical Stack feeds the
    // first composite back as the second layer's backdrop; Shared Backdrop
    // deliberately reuses the original sharp/blur pair.
    const Image shared_blurred = blur(shared_sharp);
    TwoLayerResult result{};
    result.first_layer = composite_reference(
        shared_sharp,
        shared_blurred,
        first_field,
        material,
        {},
        mode,
        0.0F);
    const Image after_first = source_over(shared_sharp, result.first_layer);

    const Image& second_sharp = mode == LayerMode::physical_stack
        ? after_first
        : shared_sharp;
    const Image second_blurred = mode == LayerMode::physical_stack
        ? blur(after_first)
        : shared_blurred;
    result.second_layer = composite_reference(
        second_sharp,
        second_blurred,
        second_field,
        material,
        {},
        mode,
        0.0F);
    result.output = source_over(after_first, result.second_layer);
    return result;
}

}  // namespace

int main() {
    using namespace liquid_glass::renderer;
    using liquid_glass::core::MaterialSettings;

    constexpr std::uint32_t width = 80U;
    constexpr std::uint32_t height = 48U;
    StaticTestProvider provider(width, height);
    const BackdropFrame base = provider.acquire(0.25);
    require(base.usable(), "static reference frame must be usable");

    SurfaceGeometry first_geometry{};
    first_geometry.shape = SurfaceShape::capsule;
    first_geometry.center_x = 0.42F;
    first_geometry.center_y = 0.50F;
    first_geometry.width = 0.58F;
    first_geometry.height = 0.54F;

    SurfaceGeometry second_geometry = first_geometry;
    second_geometry.center_x = 0.58F;
    SurfaceField first_field(width, height);
    SurfaceField second_field(width, height);
    first_field.rasterize(first_geometry);
    second_field.rasterize(second_geometry);

    MaterialSettings material{};
    material.blur_mix = 0.48F;
    material.refraction_px = 18.0F;
    material.dispersion_px = 3.0F;
    material.opacity = 0.76F;

    const Image base_blurred = blur(base.sharp);
    const Image one_physical = composite_reference(
        base.sharp,
        base_blurred,
        first_field,
        material,
        {},
        LayerMode::physical_stack,
        0.0F);
    const Image one_shared = composite_reference(
        base.sharp,
        base_blurred,
        first_field,
        material,
        {},
        LayerMode::shared_backdrop,
        0.0F);
    require(images_equal(one_physical, one_shared),
        "one layer must not invent a difference between physical and shared routing");

    const TwoLayerResult physical = render_two_layers(
        base.sharp,
        first_field,
        second_field,
        material,
        LayerMode::physical_stack);
    const TwoLayerResult shared = render_two_layers(
        base.sharp,
        first_field,
        second_field,
        material,
        LayerMode::shared_backdrop);
    const TwoLayerResult shared_repeat = render_two_layers(
        base.sharp,
        first_field,
        second_field,
        material,
        LayerMode::shared_backdrop);

    require(!images_equal(physical.second_layer, shared.second_layer),
        "physical second layer must sample the first composite while shared mode reuses the backdrop");
    require(!images_equal(physical.output, shared.output),
        "overlapping physical and shared layer topologies must be distinguishable");
    require(images_equal(shared.first_layer, shared_repeat.first_layer) &&
            images_equal(shared.second_layer, shared_repeat.second_layer) &&
            images_equal(shared.output, shared_repeat.output),
        "shared backdrop topology must be deterministic for identical input");
    require(image_is_finite_and_normalized(physical.first_layer) &&
            image_is_finite_and_normalized(physical.second_layer) &&
            image_is_finite_and_normalized(physical.output) &&
            image_is_finite_and_normalized(shared.first_layer) &&
            image_is_finite_and_normalized(shared.second_layer) &&
            image_is_finite_and_normalized(shared.output),
        "both layer topologies and their outputs must remain finite and normalized");

    const BackdropFrame repeated = provider.acquire(0.25);
    require(repeated.sequence != base.sequence && images_equal(repeated.sharp, base.sharp),
        "provider sequence alone must not change deterministic reference pixels");
    const TwoLayerResult repeated_shared = render_two_layers(
        repeated.sharp,
        first_field,
        second_field,
        material,
        LayerMode::shared_backdrop);
    require(images_equal(shared.output, repeated_shared.output),
        "shared output must stay deterministic when backdrop content is unchanged");

    const BackdropFrame changed = provider.acquire(1.25);
    require(changed.sequence > repeated.sequence && !images_equal(changed.sharp, base.sharp),
        "static provider must expose a changed reference frame");
    const TwoLayerResult changed_shared = render_two_layers(
        changed.sharp,
        first_field,
        second_field,
        material,
        LayerMode::shared_backdrop);
    require(!images_equal(shared.output, changed_shared.output),
        "shared backdrop output must respond to changed backdrop content");
    require(image_is_finite_and_normalized(changed_shared.output),
        "dynamic shared backdrop output must remain finite and normalized");

    ReferenceHarness harness(width, height);
    require(harness.initialize(), "shared backdrop harness must initialize");
    harness.set_layer_mode(LayerMode::shared_backdrop);
    require(harness.render(0.0F, material, first_geometry),
        "valid shared backdrop reference frame must render");
    const Image valid_shared = harness.output();

    harness.set_provider_status(BackdropStatus::protected_content);
    require(!harness.render(0.5F, material, first_geometry),
        "protected shared backdrop must not be reported as a successful render");
    require(harness.last_frame().status == BackdropStatus::protected_content,
        "protected provider status must remain observable");
    SurfaceField fallback_field(width, height);
    fallback_field.rasterize(first_geometry);
    const Image expected_native = composite_reference(
        {},
        {},
        fallback_field,
        material,
        {},
        LayerMode::native_solid,
        0.5F);
    require(images_equal(harness.output(), expected_native),
        "shared backdrop failure must use the native fallback, not stale shared pixels");
    require(!images_equal(harness.output(), valid_shared),
        "shared backdrop failure must not retain the last valid output");

    harness.set_provider_status(BackdropStatus::valid);
    require(harness.render(1.0F, material, first_geometry),
        "shared backdrop rendering must resume after a transient protected frame");
    require(image_is_finite_and_normalized(harness.output()),
        "resumed shared backdrop output must remain finite and normalized");

    std::cout << "PASS: shared backdrop reference topology, determinism, dynamics, and fallback\n";
    return EXIT_SUCCESS;
}
