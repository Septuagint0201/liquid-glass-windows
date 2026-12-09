#include "liquid_glass/renderer/harness.hpp"
#include "liquid_glass/platform/windows/float16.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool images_equal(
    const liquid_glass::renderer::Image& left,
    const liquid_glass::renderer::Image& right) {
    if (left.width() != right.width() || left.height() != right.height()) {
        return false;
    }
    for (std::size_t index = 0; index < left.pixels().size(); ++index) {
        const auto& a = left.pixels()[index];
        const auto& b = right.pixels()[index];
        if (a.r != b.r || a.g != b.g || a.b != b.b || a.a != b.a) {
            return false;
        }
    }
    return true;
}

void require_near(float actual, float expected, float tolerance, const char* message) {
    require(std::abs(actual - expected) <= tolerance, message);
}

void require_premultiplied(
    const liquid_glass::renderer::Rgba& pixel,
    const char* message) {
    constexpr float tolerance = 0.000001F;
    require(
        pixel.r <= pixel.a + tolerance && pixel.g <= pixel.a + tolerance &&
            pixel.b <= pixel.a + tolerance,
        message);
}

std::uint32_t horizontal_coverage_span(
    const liquid_glass::renderer::SurfaceField& field,
    std::uint32_t y) {
    std::uint32_t covered{};
    for (std::uint32_t x = 0; x < field.width(); ++x) {
        covered += field.sample(x, y).coverage > 0.5F ? 1U : 0U;
    }
    return covered;
}

std::uint32_t vertical_coverage_span(
    const liquid_glass::renderer::SurfaceField& field,
    std::uint32_t x) {
    std::uint32_t covered{};
    for (std::uint32_t y = 0; y < field.height(); ++y) {
        covered += field.sample(x, y).coverage > 0.5F ? 1U : 0U;
    }
    return covered;
}

void test_capsule_centerline_continuity() {
    using namespace liquid_glass::renderer;
    // Physical Taskbar-like strip, including capture padding above it. A static
    // ramp distinguishes a spatial refraction seam from frame presentation.
    constexpr std::uint32_t width = 320U;
    constexpr std::uint32_t height = 112U;
    SurfaceGeometry shape{};
    shape.width = 304.0F / width;
    shape.height = 42.0F / height;
    shape.center_y = 88.0F / height;
    SurfaceField field(width, height);
    field.rasterize(shape);
    Image ramp(width, height, {});
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const float value = (static_cast<float>(y) + 0.5F) / height;
            ramp.at(x, y) = {value, value, value, 1.0F};
        }
    }
    liquid_glass::core::MaterialSettings material{};
    material.blur_mix = 0.0F;
    material.opacity = 1.0F;
    material.tint = {1.0F, 1.0F, 1.0F, 1.0F};
    material.rim_strength = material.specular_strength = material.noise_strength = 0.0F;
    for (const bool dispersion_only : {false, true}) {
        material.refraction_px = dispersion_only ? 0.0F : 8.0F;
        material.dispersion_px = dispersion_only ? 1.5F : 0.0F;
        const Image output = composite_reference(
            ramp, ramp, field, material, {}, LayerMode::physical_stack, 0.0F);
        const auto above = output.at(width / 2U, 87U);
        const auto below = output.at(width / 2U, 88U);
        const float jump = std::abs(below.r - above.r) * height;
        std::cout << "capsule_centerline " << (dispersion_only ? "dispersion" : "refraction")
                  << " source_row_jump=" << jump << '\n';
        require(jump < 2.0F,
            "adjacent center rows must not jump across a static backdrop");
    }
}

void test_surface_field_pixel_metric() {
    using namespace liquid_glass::renderer;

    SurfaceGeometry circle{};
    circle.shape = SurfaceShape::circle;
    circle.width = 0.8F;
    circle.height = 0.8F;
    SurfaceField circle_field(201U, 101U);
    circle_field.rasterize(circle);
    const auto circle_right = circle_field.sample(136U, 50U);
    const auto circle_bottom = circle_field.sample(100U, 86U);
    require_near(circle_right.edge, circle_bottom.edge, 0.00001F,
        "circle edge distance must be isotropic in physical pixels");
    require_near(circle_right.thickness, circle_bottom.thickness, 0.00001F,
        "circle thickness must be isotropic in physical pixels");
    require_near(circle_right.normal_x, 36.0F / 40.4F, 0.00001F,
        "circle horizontal normal must use the physical-pixel metric");
    require_near(circle_bottom.normal_y, 36.0F / 40.4F, 0.00001F,
        "circle vertical normal must use the physical-pixel metric");

    SurfaceGeometry capsule{};
    capsule.shape = SurfaceShape::capsule;
    capsule.width = 200.0F / 241.0F;
    capsule.height = 60.0F / 81.0F;
    SurfaceField capsule_field(241U, 81U);
    capsule_field.rasterize(capsule);
    const auto capsule_tip = capsule_field.sample(217U, 40U);
    const auto capsule_top = capsule_field.sample(120U, 13U);
    require_near(capsule_tip.edge, capsule_top.edge, 0.00001F,
        "capsule tip and side edge bands must have equal pixel width");
    require_near(capsule_tip.thickness, capsule_top.thickness, 0.00001F,
        "capsule radius must use equal physical-pixel axes");

    SurfaceGeometry rounded{};
    rounded.shape = SurfaceShape::rounded_rectangle;
    rounded.width = 160.0F / 201.0F;
    rounded.height = 80.0F / 101.0F;
    rounded.corner_radius = 25.0F / 101.0F;
    rounded.inset = 2.0F / 101.0F;
    SurfaceField rounded_field(201U, 101U);
    rounded_field.rasterize(rounded);
    const auto rounded_flat = rounded_field.sample(100U, 17U);
    const auto rounded_arc = rounded_field.sample(165U, 21U);
    require_near(rounded_flat.edge, rounded_arc.edge, 0.00001F,
        "rounded-rectangle arc and flat edge bands must share pixel distance");
    require_near(rounded_flat.thickness, rounded_arc.thickness, 0.00001F,
        "rounded-rectangle radius and inset must share the short-axis pixel scale");
    require_near(rounded_arc.normal_x, 0.48F, 0.0001F,
        "rounded-rectangle arc x normal must be physically isotropic");
    require_near(rounded_arc.normal_y, -0.64F, 0.0001F,
        "rounded-rectangle arc y normal must be physically isotropic");
}

void test_surface_field_resize_at_125_percent() {
    using namespace liquid_glass::renderer;

    SurfaceGeometry circle{};
    circle.shape = SurfaceShape::circle;
    circle.width = 0.6F;
    circle.height = 0.6F;

    // The second render target models the same logical surface at 125% DPI.
    SurfaceField field(160U, 80U);
    field.rasterize(circle);
    const auto base_horizontal = horizontal_coverage_span(field, 39U);
    const auto base_vertical = vertical_coverage_span(field, 79U);
    require(base_horizontal == 48U && base_vertical == 48U,
        "non-square circle coverage must have equal physical-pixel diameters");

    field.resize(200U, 100U);
    field.rasterize(circle);
    const auto scaled_horizontal = horizontal_coverage_span(field, 49U);
    const auto scaled_vertical = vertical_coverage_span(field, 99U);
    require(scaled_horizontal == 60U && scaled_vertical == 60U,
        "125 percent DPI resize must scale the circle diameter by 1.25");
    require(scaled_horizontal * 4U == base_horizontal * 5U,
        "resize must preserve normalized geometry at 125 percent scaling");
}

void test_image_resize_transaction() {
    using namespace liquid_glass::renderer;

    Image image(2U, 3U, {0.2F, 0.4F, 0.6F, 1.0F});
    const Image before = image;
    bool failed = false;
    try {
        image.resize(
            std::numeric_limits<std::uint32_t>::max(),
            std::numeric_limits<std::uint32_t>::max());
    } catch (const std::length_error&) {
        failed = true;
    } catch (...) {
        failed = true;
    }
    require(failed, "an unrepresentable image size must fail without allocation");
    require(images_equal(image, before),
        "failed image resize must preserve dimensions and pixel payload");

    image.resize(4U, 1U, {0.8F, 0.6F, 0.4F, 1.0F});
    require(image.width() == 4U && image.height() == 1U &&
            image.pixels().size() == 4U,
        "a subsequent valid image resize must still commit normally");
}

// The image's storage always matches its dimensions (code review R1): the pixels are a span
// whose length cannot change, a moved-from image is empty, and an empty image has no pixel.
static_assert(std::is_same_v<decltype(std::declval<liquid_glass::renderer::Image&>().pixels()),
                  std::span<liquid_glass::renderer::Rgba>>,
    "an image's mutable pixels must not be resizable apart from its dimensions");

void test_image_storage_invariant() {
    using liquid_glass::renderer::Image;
    Image image(3U, 2U, {0.5F, 0.25F, 0.125F, 1.0F});
    require(image.pixels().size() == 6U && image.capacity() >= 6U,
        "an image holds exactly width * height pixels");
    image.reserve(64U);
    require(image.pixels().size() == 6U && image.capacity() >= 64U && image.width() == 3U,
        "reserving storage must not change the image");

    Image moved = std::move(image);
    require(moved.width() == 3U && moved.height() == 2U && moved.pixels().size() == 6U,
        "a moved image keeps its pixels");
    require(image.empty() && image.width() == 0U && image.height() == 0U &&
            image.pixels().empty(),
        "a moved-from image must be empty, not dimensions without pixels");

    Image assigned(1U, 1U);
    assigned = std::move(moved);
    require(assigned.pixels().size() == 6U && moved.empty() && moved.pixels().empty(),
        "move assignment must leave the source empty");
    Image copy(1U, 1U);
    copy = assigned;
    require(images_equal(copy, assigned) && copy.pixels().size() == 6U,
        "copy assignment must copy dimensions and pixels together");

    bool threw = false;
    try {
        (void)image.at(0U, 0U);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    require(threw, "a pixel of an empty image must be an explicit failure");
    threw = false;
    Image zero_wide(0U, 4U);
    try {
        (void)std::as_const(zero_wide).at(0U, 0U);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    require(threw && zero_wide.empty(), "a 0 x 4 image has no pixel either");
    const auto sampled = image.sample(0.5F, 0.5F);
    require(sampled.r == 0.0F && sampled.a == 1.0F, "sampling an empty image returns the default");
    require(assigned.at(10U, 10U).r == 0.5F, "coordinates past an edge are clamped to it");
}

void test_surface_field_resize_transaction() {
    using namespace liquid_glass::renderer;

    SurfaceGeometry geometry{};
    geometry.shape = SurfaceShape::rounded_rectangle;
    geometry.width = 0.7F;
    geometry.height = 0.6F;
    SurfaceField field(3U, 2U);
    field.rasterize(geometry);
    const SurfaceSample before = field.sample(1U, 1U);

    bool failed = false;
    try {
        field.resize(
            std::numeric_limits<std::uint32_t>::max(),
            std::numeric_limits<std::uint32_t>::max());
    } catch (const std::length_error&) {
        failed = true;
    } catch (...) {
        failed = true;
    }
    require(failed, "an unrepresentable surface-field size must fail without allocation");
    const SurfaceSample after = field.sample(1U, 1U);
    require(field.width() == 3U && field.height() == 2U &&
            after.coverage == before.coverage && after.normal_x == before.normal_x &&
            after.normal_y == before.normal_y && after.edge == before.edge &&
            after.thickness == before.thickness && after.group == before.group,
        "failed surface-field resize must preserve dimensions and samples");

    field.resize(4U, 1U);
    require(field.width() == 4U && field.height() == 1U,
        "a subsequent valid surface-field resize must still commit normally");
    field.rasterize(geometry);
    require(std::isfinite(field.sample(3U, 0U).coverage),
        "a resized surface field must remain safe to rasterize and sample");
}

void test_portable_graph_transaction() {
    using namespace liquid_glass::renderer;

    DualKawaseGraph graph{};
    require(graph.rebuild(16U, 10U, {.levels = 4U}),
        "portable blur graph must build a complete initial candidate");
    Image sharp(16U, 10U, {0.2F, 0.4F, 0.7F, 1.0F});
    require(graph.execute(sharp), "portable blur graph must execute before failure testing");
    const Image previous_blurred = graph.blurred();
    const auto previous_levels = graph.level_count();
    const auto previous_format = graph.format();

    require(!graph.rebuild(0U, 10U, {.levels = 4U}),
        "invalid rebuild candidate must fail before commit");
    require(graph.ready() && graph.width() == 16U && graph.height() == 10U,
        "failed rebuild must preserve the old ready dimensions");
    require(graph.level_count() == previous_levels && graph.format() == previous_format,
        "failed rebuild must preserve the old levels and working format");
    require(images_equal(graph.blurred(), previous_blurred),
        "failed rebuild must preserve the last complete blurred output");
    require(graph.execute(sharp), "old blur graph must remain executable after rebuild failure");
}

void test_portable_blur_preserves_uniform_backdrop() {
    using namespace liquid_glass::renderer;
    for (const auto extent : {std::array{1U, 1U}, std::array{64U, 64U},
             std::array{31U, 17U}, std::array{1U, 19U}}) {
        for (const std::uint32_t levels : {1U, 2U, 4U, 8U}) {
            DualKawaseGraph graph{};
            require(graph.rebuild(extent[0], extent[1], {.levels = levels}),
                "constant-backdrop graph must initialize");
            // Reuse the graph with different colors to catch stale scratch
            // accumulation as well as brightness loss at each pyramid level.
            for (const Rgba color : {Rgba{1.0F, 1.0F, 1.0F, 1.0F},
                     Rgba{0.125F, 0.5F, 0.875F, 1.0F}, Rgba{0.0F, 0.0F, 0.0F, 1.0F}}) {
                require(graph.execute(Image(extent[0], extent[1], color)),
                    "constant-backdrop blur must execute");
                for (const auto pixel : graph.blurred().pixels()) {
                    require_near(pixel.r, color.r, 0.000002F,
                        "normalized blur must preserve constant red");
                    require_near(pixel.g, color.g, 0.000002F,
                        "normalized blur must preserve constant green");
                    require_near(pixel.b, color.b, 0.000002F,
                        "normalized blur must preserve constant blue");
                    require(pixel.a == 1.0F, "blur backdrop must stay opaque");
                }
            }
        }
    }
    // One white texel in a 4x4 black image yields a 0.25 top-left texel in
    // the 2x2 downsample. The reviewed HLSL eight-tap/clamp upsample gives
    // these independently calculated values (not endpoint-based UV sampling).
    Image impulse(4U, 4U, {0.0F, 0.0F, 0.0F, 1.0F});
    impulse.at(1U, 1U) = {1.0F, 1.0F, 1.0F, 1.0F};
    DualKawaseGraph graph{};
    require(graph.rebuild(4U, 4U, {.levels = 1U}) && graph.execute(impulse),
        "one-level impulse blur must execute");
    require_near(graph.blurred().at(0U, 0U).r, 0.13671875F, 0.000001F,
        "blur corner must follow normalized HLSL taps and texel centers");
    require_near(graph.blurred().at(1U, 1U).r, 1.0F / 12.0F, 0.000001F,
        "blur interior must follow normalized HLSL taps");
}

float decode_half_for_test(std::uint16_t bits) {
    const int exponent = static_cast<int>((bits >> 10U) & 31U);
    const int fraction = static_cast<int>(bits & 1023U);
    const float magnitude = exponent == 0
        ? std::ldexp(static_cast<float>(fraction), -24)
        : std::ldexp(1.0F + static_cast<float>(fraction) / 1024.0F, exponent - 15);
    return (bits & 0x8000U) != 0U ? -magnitude : magnitude;
}

void test_surface_field_half_storage() {
    using liquid_glass::platform::windows::float_to_half_bits;
    static_assert(float_to_half_bits(0.49999F) == 0x3800U);
    static_assert(float_to_half_bits(0.124999F) == 0x3000U);
    static_assert(float_to_half_bits(1.9999F) == 0x4000U);
    static_assert(float_to_half_bits(0.0F) == 0x0000U);
    static_assert(float_to_half_bits(-0.0F) == 0x8000U);
    require(float_to_half_bits(std::numeric_limits<float>::infinity()) == 0x7C00U &&
        float_to_half_bits(-std::numeric_limits<float>::infinity()) == 0xFC00U &&
        (float_to_half_bits(std::numeric_limits<float>::quiet_NaN()) & 0x7FFFU) > 0x7C00U,
        "half storage must preserve infinity and a quiet NaN");
    // Check every finite half and every midpoint. The oracle is binary16's
    // representable-number formula, independent of the float bit converter.
    for (std::uint32_t bits = 0U; bits <= 0x7BFFU; ++bits) {
        const float exact = decode_half_for_test(static_cast<std::uint16_t>(bits));
        require(float_to_half_bits(exact) == bits &&
            float_to_half_bits(-exact) == (bits | 0x8000U),
            "every finite half value must round-trip with its sign");
        const float next = bits == 0x7BFFU ? 65536.0F
            : decode_half_for_test(static_cast<std::uint16_t>(bits + 1U));
        const float midpoint = (exact + next) * 0.5F;
        const auto even = static_cast<std::uint16_t>(bits + (bits & 1U));
        require(float_to_half_bits(midpoint) == even &&
            float_to_half_bits(-midpoint) == (even | 0x8000U),
            "halfway values must round to the even neighboring half");
        require(float_to_half_bits(std::nextafter(midpoint, 0.0F)) == bits &&
            float_to_half_bits(std::nextafter(midpoint,
                std::numeric_limits<float>::infinity())) == bits + 1U,
            "values on either side of a midpoint must choose the nearest half");
    }
    liquid_glass::renderer::SurfaceField field(64U, 38U);
    field.rasterize({});
    const float edge = field.sample(9U, 10U).edge;
    require(edge > 0.4999F && edge < 0.5F && float_to_half_bits(edge) == 0x3800U,
        "a real capsule edge near 0.5 must upload as 0.5 rather than 0.25");
}

void test_reference_digest() {
    using namespace liquid_glass::renderer;

    ReferenceHarness harness(192U, 108U);
    require(harness.initialize(), "reference digest harness must initialize");
    SurfaceGeometry geometry{};
    geometry.shape = SurfaceShape::capsule;
    geometry.width = 0.76F;
    geometry.height = 0.42F;
    require(harness.render(1.0F, {}, geometry),
        "reference digest harness must render");
    std::cout << "reference_digest=" << std::hex << harness.capture_digest() << std::dec << '\n';
    // Reviewed after removing CPU-only blur energy loss and matching the
    // unchanged HLSL kernels. Uniform/impulse checks above qualify this change;
    // this digest is only a portable reference regression, not GPU acceptance.
    require(harness.capture_digest() == 0xA5AA8030979FA9B0ULL,
        "reference digest must remain fixed across reviewed changes");
}

void test_reference_compositor_premultiplied_alpha() {
    using namespace liquid_glass::renderer;

    constexpr std::uint32_t width = 16U;
    constexpr std::uint32_t height = 10U;
    constexpr std::uint32_t edge_x = 8U;
    constexpr std::uint32_t edge_y = 2U;

    SurfaceGeometry geometry{};
    geometry.shape = SurfaceShape::rounded_rectangle;
    geometry.width = 0.8F;
    geometry.height = 0.4890625F;
    geometry.corner_radius = 0.1F;
    SurfaceField field(width, height);
    field.rasterize(geometry);
    require_near(field.sample(edge_x, edge_y).coverage, 0.0625F, 0.000001F,
        "premultiplied-alpha regression sample must have fractional coverage");

    liquid_glass::core::MaterialSettings material{};
    material.opacity = 1.0F;
    material.blur_mix = 1.0F;
    material.refraction_px = 0.0F;
    material.dispersion_px = 0.0F;
    material.rim_strength = 0.0F;
    material.specular_strength = 0.0F;
    material.noise_strength = 0.0F;
    material.tint = {1.0F, 1.0F, 1.0F, 1.0F};

    const auto native = composite_reference(
        {}, {}, field, material, {}, LayerMode::native_solid, 0.0F);
    const auto& native_edge = native.at(edge_x, edge_y);
    require_premultiplied(native_edge,
        "native-solid output must keep RGB no greater than alpha");
    require_near(native_edge.b, 0.15F * native_edge.a, 0.000001F,
        "native-solid output must clamp then premultiply RGB by alpha");

    Image white_sharp(width, height, {1.0F, 1.0F, 1.0F, 1.0F});
    Image white_blurred(width, height, {1.0F, 1.0F, 1.0F, 1.0F});
    const auto glass = composite_reference(
        white_sharp,
        white_blurred,
        field,
        material,
        {},
        LayerMode::physical_stack,
        0.0F);
    const auto& glass_edge = glass.at(edge_x, edge_y);
    require_premultiplied(glass_edge,
        "glass output must keep RGB no greater than alpha");
    require_near(glass_edge.r, glass_edge.a, 0.000001F,
        "glass output must clamp then premultiply RGB by alpha");
}

void test_fallback_candidate_failure() {
    using namespace liquid_glass::renderer;

    ReferenceHarness harness(64U, 36U);
    require(harness.initialize(), "fallback transaction harness must initialize");
    SurfaceGeometry geometry{};
    require(harness.render(1.0F, {}, geometry),
        "fallback transaction harness must first produce an optical output");
    require(!harness.output().empty(), "optical output must exist before fallback failure");

    harness.set_provider_status(BackdropStatus::protected_content);
    harness.fail_next_fallback_build_for_testing();
    require(!harness.render(2.0F, {}, geometry),
        "deterministic fallback candidate failure must be reported");
    require(harness.last_frame().status == BackdropStatus::protected_content,
        "fallback failure must retain the unusable-frame diagnostic");
    require(harness.state() == RuntimeState::disabled,
        "fallback candidate failure must enter the fail-closed state");
    require(harness.output().empty(),
        "fallback candidate failure must not expose the previous optical output");
}

}  // namespace

int main() {
    using namespace liquid_glass::renderer;
    using liquid_glass::core::MaterialSettings;

    test_capsule_centerline_continuity();
    test_surface_field_pixel_metric();
    test_surface_field_resize_at_125_percent();
    test_image_resize_transaction();
    test_image_storage_invariant();
    test_surface_field_resize_transaction();
    test_portable_graph_transaction();
    test_portable_blur_preserves_uniform_backdrop();
    test_surface_field_half_storage();
    test_reference_digest();
    test_reference_compositor_premultiplied_alpha();
    test_fallback_candidate_failure();

    ReferenceHarness harness(64U, 36U);
    require(harness.initialize(), "harness must initialize");
    SurfaceGeometry capsule{};
    capsule.shape = SurfaceShape::capsule;
    capsule.width = 0.72F;
    capsule.height = 0.45F;
    MaterialSettings material{};

    Image fixed_sharp(16U, 10U, {0.2F, 0.4F, 0.7F, 1.0F});
    Image fixed_blur(16U, 10U, {0.3F, 0.4F, 0.6F, 1.0F});
    SurfaceField fixed_field(16U, 10U);
    fixed_field.rasterize(capsule);
    const auto stable_a = composite_reference(
        fixed_sharp,
        fixed_blur,
        fixed_field,
        material,
        {},
        LayerMode::physical_stack,
        1.0F);
    const auto stable_b = composite_reference(
        fixed_sharp,
        fixed_blur,
        fixed_field,
        material,
        {},
        LayerMode::physical_stack,
        2.0F);
    require(images_equal(stable_a, stable_b), "noise must be temporally stable");

    auto refractive = material;
    refractive.refraction_px = 64.0F;
    refractive.dispersion_px = 12.0F;
    const auto compatibility_a = composite_reference(
        fixed_sharp,
        fixed_blur,
        fixed_field,
        material,
        {},
        LayerMode::compatibility_blur,
        1.0F);
    const auto compatibility_b = composite_reference(
        fixed_sharp,
        fixed_blur,
        fixed_field,
        refractive,
        {},
        LayerMode::compatibility_blur,
        1.0F);
    require(images_equal(compatibility_a, compatibility_b),
        "compatibility blur must not apply refraction or dispersion");
    Interaction hover{};
    hover.hovered = true;
    hover.pointer_uv = {0.1F, 0.9F};
    const auto compatibility_hover = composite_reference(
        fixed_sharp,
        fixed_blur,
        fixed_field,
        refractive,
        hover,
        LayerMode::compatibility_blur,
        1.0F);
    require(images_equal(compatibility_a, compatibility_hover),
        "compatibility blur must not displace samples during interaction");

    const auto native = composite_reference(
        {},
        {},
        fixed_field,
        material,
        {},
        LayerMode::native_solid,
        1.0F);
    require(!native.empty() && native.at(8U, 5U).a > 0.9F,
        "native fallback must render without a backdrop");

    require(harness.render(0.0F, material, capsule), "capsule must render");
    const auto first_digest = harness.capture_digest();
    require(first_digest != 0U, "capture digest must be populated");
    require(harness.render(1.0F, material, capsule), "dynamic backdrop must render");
    require(harness.capture_digest() != first_digest, "live backdrop must change output");

    SurfaceGeometry circle = capsule;
    circle.shape = SurfaceShape::circle;
    require(harness.render(1.0F, material, circle), "circle must render");
    const auto circle_digest = harness.capture_digest();
    require(circle_digest != first_digest, "surface field shape must affect output");

    harness.simulate_device_loss();
    require(harness.state() == RuntimeState::device_lost, "device loss must be visible");
    require(harness.recover(), "device loss must recover");
    require(harness.render(2.0F, material, circle), "render must resume after recovery");

    harness.set_layer_mode(LayerMode::compatibility_blur);
    require(harness.render(2.5F, material, circle), "compatibility blur must render explicitly");
    const auto compatibility_digest = harness.capture_digest();
    require(compatibility_digest != circle_digest, "compatibility blur must be distinguishable");

    harness.set_provider_status(BackdropStatus::protected_content);
    require(!harness.render(3.0F, material, circle), "protected backdrop must not render");
    require(harness.last_frame().status == BackdropStatus::protected_content,
        "protected status must be reported");
    require(harness.output().at(32U, 18U).a > 0.9F,
        "protected backdrop must use an opaque native fallback");
    harness.set_provider_status(BackdropStatus::valid);
    require(harness.recover(), "suspended state must recover");
    require(harness.render(4.0F, material, circle), "valid provider must resume");

    const auto pre_initialize_failure_digest = harness.capture_digest();
    harness.fail_next_resource_build_for_testing();
    require(!harness.initialize(),
        "deterministic candidate-build failure must reject reinitialization");
    require(harness.state() == RuntimeState::ready,
        "failed reinitialization must preserve the ready runtime state");
    require(harness.capture_digest() == pre_initialize_failure_digest,
        "failed reinitialization must preserve the last complete output");
    require(harness.render(4.25F, material, circle),
        "old harness resources must remain usable after failed reinitialization");

    const auto pre_failure_digest = harness.capture_digest();
    harness.fail_next_resource_build_for_testing();
    require(!harness.resize(80U, 40U),
        "deterministic candidate-build failure must reject resize");
    require(harness.state() == RuntimeState::ready,
        "failed resize must preserve the ready runtime state");
    require(harness.output().width() == 64U && harness.output().height() == 36U &&
            harness.capture_digest() == pre_failure_digest,
        "failed resize must preserve old dimensions and the last complete output");
    require(harness.render(4.5F, material, circle),
        "old harness resources must remain usable after failed resize");

    const auto pre_recovery_failure_digest = harness.capture_digest();
    harness.simulate_device_loss();
    harness.fail_next_resource_build_for_testing();
    require(!harness.recover(), "deterministic recovery build failure must be reported");
    require(harness.state() == RuntimeState::device_lost,
        "failed recovery must honestly remain device-lost and retryable");
    require(harness.capture_digest() == pre_recovery_failure_digest,
        "failed recovery must preserve the last complete output");
    require(harness.recover(), "a later recovery attempt must still succeed");
    require(harness.render(4.75F, material, circle),
        "rendering must resume after retrying recovery");

    require(harness.resize(80U, 40U), "resize must rebuild the graph");
    require(harness.render(5.0F, material, circle), "resized graph must render");

    const auto& pixel = harness.output().at(40U, 20U);
    require(std::isfinite(pixel.r) && std::isfinite(pixel.g) && std::isfinite(pixel.b),
        "composite output must be finite");
    std::cout << "PASS: renderer reference graph, fallback, and recovery\n";
    return EXIT_SUCCESS;
}
