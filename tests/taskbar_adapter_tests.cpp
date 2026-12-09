#include "liquid_glass/taskbar/adapter.hpp"
#include "liquid_glass/taskbar/build_profiles.hpp"
#include "liquid_glass/taskbar/settings.hpp"
#include "liquid_glass/taskbar/snapshot_queue.hpp"
#include "liquid_glass/taskbar/surface_model.hpp"
#include "liquid_glass/taskbar/frame_pacer.hpp"
#include "../mods/liquid-glass-taskbar/runtime/timing_summary.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace liquid_glass::taskbar;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void test_frame_pacing() {
    constexpr std::int64_t second = 10000000;
    std::int64_t legacy_next{};
    unsigned legacy_count{};
    for (std::int64_t frame = 0; frame < 600; ++frame) {
        const auto millis = frame * 1000 / 60;
        if (millis < legacy_next) continue;
        legacy_next = millis + (1000 + 30 - 1) / 30;
        ++legacy_count;
    }
    require(legacy_count == 200,
        "old rolling deadline reproduces 20fps at a 30fps cap on 60Hz input");
    for (const unsigned source : {30U, 60U, 120U, 144U, 240U}) {
        for (const unsigned cap : {30U, 60U, 120U, 144U, 240U}) {
            FramePacer pacer;
            unsigned count{};
            for (unsigned frame = 0; frame < source * 10; ++frame) {
                const auto timestamp = static_cast<std::int64_t>(frame) * second / source;
                count += pacer.accept(timestamp, cap) ? 1U : 0U;
                require(!pacer.accept(timestamp, cap), "one timestamp cannot render twice");
            }
            const auto expected = std::min(source, cap) * 10;
            require(count >= expected - 1 && count <= expected + 1,
                "pacer must retain source cadence without accumulating rounded delays");
            if (source == 60 && cap == 30) {
                std::cout << "pacer_60hz_30cap legacy=" << legacy_count
                          << " corrected=" << count << " duration_seconds=10\n";
            }
        }
    }
    FramePacer pacer;
    require(!pacer.accept(-1, 60) && !pacer.accept(0, 0) && !pacer.accept(0, 241),
        "invalid clock/rate must not grant frames");
    require(pacer.accept(0, 30), "first fresh frame is immediate");
    require(pacer.accept(10 * second, 30), "late callbacks skip missed slots");
    require(!pacer.accept(10 * second, 30) && !pacer.accept(9 * second, 30),
        "stall cannot produce a catch-up loop or accept a reversed clock");
    require(pacer.accept(10 * second, 60), "rate change starts a fresh schedule");
    require(!pacer.accept(10 * second, 60), "changed rate does not replay frames");
    FramePacer jitter;
    unsigned jitter_count{};
    for (std::int64_t i = 0; i < 600; ++i) {
        const auto timestamp = i * second / 60 + ((i % 2) ? 2500 : 0);
        jitter_count += jitter.accept(timestamp, 60) ? 1U : 0U;
    }
    require(jitter_count == 600, "sub-millisecond deadline jitter must not halve cadence");
    FramePacer eager; PendingFramePacer held;
    unsigned eager_frames{},held_frames{}; uint64_t previous{};
    for(int64_t callback=0;callback<900;++callback) {
        const auto now=callback*second/90;
        const auto sequence=uint64_t(callback*72/90)+1;
        const auto source_time=int64_t(sequence-1)*second/72;
        if(sequence!=previous && eager.accept(now,60)) ++eager_frames;
        held_frames+=held.accept(now,60,sequence,source_time);
        previous=sequence;
    }
    require(eager_frames==540 && held_frames==600,"72Hz input / 90Hz callbacks exposes pending-frame loss");
    std::cout<<"pending_frame_replay eager="<<eager_frames<<" held="<<held_frames<<" duration_seconds=10\n";
    PendingFramePacer expiry;
    require(expiry.accept(0,60,1,0),"first pending frame is immediate");
    require(!expiry.accept(80000,60,2,80000),"new frame waits for due slot");
    require(expiry.accept(170000,60,2,80000),"same unattempted frame survives a callback without new input");
    require(!expiry.accept(340000,60,2,80000),"attempted frame never repeats");
    require(!expiry.accept(3000000,60,3,100000),"expired pending frame never renders");
    require(!expiry.accept(3000000,60,4,3100001),"future timestamp outside provider tolerance rejected");
    require(expiry.accept(3000000,30,5,3000000),"fresh frame and rate change recover after invalid source");
    require(!expiry.accept(4000000,30,4,4000000),"older sequence cannot replay");
    for(unsigned source:{30U,60U,72U,75U,120U}) for(unsigned callback:{90U,120U,144U,240U})
        for(unsigned cap:{30U,60U}) {
            PendingFramePacer candidate; unsigned frames{}; uint64_t last_sequence{};
            for(unsigned i=0;i<callback*10;++i) {
                const auto now=int64_t(i)*second/callback;
                const auto sequence=uint64_t(i)*source/callback+1;
                const auto stamp=int64_t(sequence-1)*second/source;
                if(candidate.accept(now,cap,sequence,stamp)) {
                    require(sequence>last_sequence,"pending policy never duplicates or reverses source identity");
                    last_sequence=sequence; ++frames;
                }
            }
            const auto expected=std::min(source,cap)*10;
            require(frames>=expected-1 && frames<=expected+1,"pending replay preserves bounded cadence across source/callback/cap combinations");
        }
    // Harmonic high-rate inputs isolate pacing from non-harmonic sampling loss.
    unsigned high_cases{},sparse_cases{};
    auto replay=[](unsigned source,unsigned callback,unsigned cap) {
        PendingFramePacer candidate; unsigned frames{}; uint64_t previous{};
        for(unsigned i=0;i<callback*10;++i) {
            const auto now=int64_t(i)*second/callback;
            const auto sequence=uint64_t(i)*source/callback+1;
            const auto stamp=int64_t(sequence-1)*second/source;
            if(candidate.accept(now,cap,sequence,stamp)) {
                require(sequence>previous,"high/sparse replay must not repeat an attempted texture");
                previous=sequence; ++frames;
            }
            require(!candidate.accept(now,cap,sequence,stamp),"same callback cannot retry an attempted or paced texture");
        }
        const auto expected=std::min({source,callback,cap})*10;
        require(frames>=expected-1 && frames<=expected+1,"harmonic/sparse replay retains available bounded cadence");
    };
    for(unsigned source:{30U,60U,120U,240U,480U}) for(unsigned callback:{60U,120U,240U,480U})
        for(unsigned cap:{30U,60U,120U,240U}) { replay(source,callback,cap); ++high_cases; }
    for(unsigned source:{1U,5U,15U}) for(unsigned callback:{30U,60U,120U,144U,240U,480U})
        for(unsigned cap:{30U,60U,120U,144U,240U}) { replay(source,callback,cap); ++sparse_cases; }
    for(unsigned cap:{30U,60U,120U,144U,240U}) {
        PendingFramePacer stopped;
        require(stopped.accept(0,cap,1,0),"stopped-source first attempt");
        require(!stopped.accept(1,cap,2,1),"second texture initially paced");
        require(stopped.accept(second/10,cap,2,1),"single retained texture can render after capture stops");
        for(int64_t now=second/10;now<2*second;now+=10000)
            require(!stopped.accept(now,cap,2,1),"stopped source cannot repeatedly present retained pixels");
        require(!stopped.accept(2*second,cap,3,0),"unattempted stale texture cannot resume output");
        require(stopped.accept(2*second,cap,4,2*second),"new source texture resumes after long pause");
        const auto changed=cap==240 ? 30U : 240U;
        require(!stopped.accept(2*second,changed,4,2*second),"rate change cannot replay last attempted texture");
        require(stopped.accept(2*second,changed,5,2*second),"rate change applies to a new texture");
    }
    PendingFramePacer age_limit,future_limit,invalid;
    require(age_limit.accept(2500000,240,1,0),"250ms source-age boundary is inclusive");
    require(!age_limit.accept(5000001,240,2,2500000),"one tick beyond source-age boundary rejected");
    require(future_limit.accept(0,240,1,100000),"10ms provider lead boundary is inclusive");
    require(!future_limit.accept(second,240,2,second+100001),"one tick beyond provider lead rejected");
    require(!invalid.accept(-1,240,1,0) && !invalid.accept(0,240,1,-1)
        && !invalid.accept(0,240,0,0) && !invalid.accept(0,0,1,0)
        && !invalid.accept(0,241,1,0),"invalid input cannot consume a sequence");
    require(invalid.accept(0,240,1,0),"valid attempt survives prior invalid input");
    require(!invalid.accept(-1,30,2,0),"clock reversal cannot reset schedule through a rate change");
    std::cout<<"pending_boundaries high_cases="<<high_cases<<" sparse_cases="<<sparse_cases
        <<" stopped_caps=5 age_boundaries=4 invalid_recovery=1\n";
}

enum class FailureStage {
    none,
    host,
    symbols,
    canary,
    renderer,
    hooks,
    output,
};

class RecordingBackend final : public AdapterBackend {
public:
    FailureStage failure{FailureStage::none};
    std::vector<std::string> calls{};

    bool host_available(const AdapterDefinition&) noexcept override {
        calls.emplace_back("host");
        return failure != FailureStage::host;
    }

    bool resolve_symbols(const AdapterDefinition&) noexcept override {
        calls.emplace_back("symbols");
        return failure != FailureStage::symbols;
    }

    bool validate_canary(const AdapterDefinition&) noexcept override {
        calls.emplace_back("canary");
        return failure != FailureStage::canary;
    }

    bool create_renderer(const AdapterDefinition&) noexcept override {
        calls.emplace_back("create_renderer");
        return failure != FailureStage::renderer;
    }

    bool install_hooks(const AdapterDefinition&) noexcept override {
        calls.emplace_back("install_hooks");
        return failure != FailureStage::hooks;
    }

    bool enable_output(const AdapterDefinition&) noexcept override {
        calls.emplace_back("enable_output");
        return failure != FailureStage::output;
    }

    void disable_output(const AdapterDefinition&) noexcept override {
        calls.emplace_back("disable_output");
    }

    void remove_hooks(const AdapterDefinition&) noexcept override {
        calls.emplace_back("remove_hooks");
    }

    void destroy_renderer(const AdapterDefinition&) noexcept override {
        calls.emplace_back("destroy_renderer");
    }
};

HostIdentity exact_host(const AdapterDefinition& definition) {
    return {
        definition.windows_build,
        definition.windows_revision,
        definition.process_name,
        definition.modules,
    };
}

EnableRequest exact_request(const AdapterDefinition& definition) {
    return {exact_host(definition), true, false, false};
}

bool ends_with(
    const std::vector<std::string>& values,
    const std::vector<std::string>& suffix) {
    return values.size() >= suffix.size() && std::equal(
        suffix.rbegin(),
        suffix.rend(),
        values.rbegin());
}

void test_profiles() {
    const auto profiles = tier_a_22631_6060();
    require(profiles.size() == 5U, "Tier A must define five internal adapters");
    for (std::size_t index = 0; index < profiles.size(); ++index) {
        const auto& profile = profiles[index];
        require(adapter_index(profile.kind) == index, "adapter order must match settings indices");
        require(profile.windows_build == 22631U && profile.windows_revision == 6060U,
            "Tier A build identity must be exact");
        require(profile.process_name == "explorer.exe", "M2 Tier A adapters must target Explorer");
        require(!profile.modules.empty(), "each adapter must declare exact modules");
        require(!profile.symbols.empty(), "each adapter must declare symbol probes");
        require(!profile.xaml_target.empty(), "each adapter must declare a XAML target");
        for (const auto& module : profile.modules) {
            require(module.file_size != 0U && module.sha256.size() == 64U,
                "module identities must include size and SHA-256");
        }
    }
    require(profiles[adapter_index(AdapterKind::task_view)].symbols.front().optional,
        "Task View candidate must remain optional until live verification");
}

void test_transaction_and_override() {
    const auto definition = tier_a_22631_6060().front();
    RecordingBackend backend;
    AdapterController controller(definition, backend);

    auto request = exact_request(definition);
    request.renderer_gate_passed = false;
    require(!controller.enable(request), "Renderer gate must block activation");
    require(controller.diagnostic().failure == FailureCode::renderer_unavailable,
        "Renderer gate failure must be diagnosed");
    require(backend.calls.empty(), "blocked Renderer gate must not touch the host");

    request = exact_request(definition);
    ++request.host.windows_revision;
    require(!controller.enable(request), "untested build must fail without override");
    require(controller.diagnostic().failure == FailureCode::unsupported_build,
        "untested build must be visible");

    request.pending_validation_override = true;
    require(!controller.enable(request), "override must require second confirmation");
    request.override_confirmed = true;
    request.host.modules.front().sha256[0] = '0';
    require(!controller.enable(request), "override must not bypass exact module identity");
    require(controller.diagnostic().failure == FailureCode::identity_mismatch,
        "identity mismatch must remain fail-closed");

    RecordingBackend override_backend;
    AdapterController override_controller(definition, override_backend);
    request = exact_request(definition);
    ++request.host.windows_revision;
    request.pending_validation_override = true;
    request.override_confirmed = true;
    require(override_controller.enable(request),
        "confirmed override may bypass build certification with exact modules");
    require(override_controller.diagnostic().override_used,
        "successful pending-validation activation must remain visible");
    override_controller.disable();

    request = exact_request(definition);
    require(controller.enable(request), "exact profile must complete the simulated transaction");
    require(controller.diagnostic().state == AdapterState::enabled,
        "successful transaction must become enabled");
    require(controller.diagnostic().activation_generation == 1U,
        "first activation generation must be one");
    const auto calls_after_enable = backend.calls.size();
    require(controller.enable(request), "enable must be idempotent while active");
    require(backend.calls.size() == calls_after_enable,
        "idempotent enable must not repeat backend work");

    controller.disable();
    require(ends_with(backend.calls, {"disable_output", "remove_hooks", "destroy_renderer"}),
        "disable must roll back in reverse order");
    require(controller.enable(request), "controller must be re-enableable after rollback");
    require(controller.diagnostic().activation_generation == 2U,
        "activation generation must survive disable and retry");
    controller.disable();
}

void test_failure_rollback() {
    const auto definition = tier_a_22631_6060().front();
    const std::vector<std::pair<FailureStage, FailureCode>> cases{
        {FailureStage::host, FailureCode::host_unavailable},
        {FailureStage::symbols, FailureCode::symbols_unavailable},
        {FailureStage::canary, FailureCode::validation_failed},
        {FailureStage::renderer, FailureCode::renderer_unavailable},
        {FailureStage::hooks, FailureCode::hook_failed},
        {FailureStage::output, FailureCode::activation_failed},
    };
    for (const auto& [stage, expected] : cases) {
        RecordingBackend backend;
        backend.failure = stage;
        AdapterController controller(definition, backend);
        require(!controller.enable(exact_request(definition)),
            "fault-injected transaction must fail");
        require(controller.diagnostic().state == AdapterState::failed &&
                controller.diagnostic().failure == expected,
            "fault-injected transaction must retain its diagnostic");
        if (stage == FailureStage::hooks) {
            require(ends_with(backend.calls, {"install_hooks", "destroy_renderer"}),
                "hook failure must destroy the Renderer");
        }
        if (stage == FailureStage::output) {
            require(ends_with(backend.calls,
                {"enable_output", "remove_hooks", "destroy_renderer"}),
                "output failure must remove hooks before destroying the Renderer");
        }
    }
}

void test_sibling_isolation_and_cycles() {
    const auto profiles = tier_a_22631_6060();
    RecordingBackend first_backend;
    RecordingBackend second_backend;
    second_backend.failure = FailureStage::renderer;
    AdapterController first(profiles[0], first_backend);
    AdapterController second(profiles[1], second_backend);
    require(first.enable(exact_request(profiles[0])), "first sibling must enable");
    require(!second.enable(exact_request(profiles[1])), "second sibling fault must be isolated");
    require(first.diagnostic().state == AdapterState::enabled,
        "failed sibling must not disable an active adapter");
    first.disable();

    RecordingBackend cycle_backend;
    AdapterController cycle_controller(profiles[0], cycle_backend);
    for (std::uint64_t cycle = 1U; cycle <= 50U; ++cycle) {
        require(cycle_controller.enable(exact_request(profiles[0])),
            "enable/disable cycle must enable");
        require(cycle_controller.diagnostic().activation_generation == cycle,
            "cycle generation must be monotonic");
        cycle_controller.disable();
    }

    for (int restart = 0; restart < 10; ++restart) {
        RecordingBackend recreation_backend;
        AdapterController recreated(profiles[0], recreation_backend);
        require(recreated.enable(exact_request(profiles[0])),
            "simulated Explorer recreation must enable a fresh controller");
        recreated.disable();
        require(recreated.diagnostic().state == AdapterState::disabled,
            "simulated Explorer recreation must roll back cleanly");
    }
}

void test_snapshot_queue() {
    SnapshotQueue queue(4U);
    SurfaceEvent create{SurfaceEventKind::create, {.surface_id = 1U, .sequence = 1U}};
    SurfaceEvent geometry{SurfaceEventKind::geometry, {.surface_id = 1U, .sequence = 2U}};
    require(queue.push(create), "create must enter the queue");
    require(queue.push(geometry), "geometry must enter for a live surface");
    geometry.snapshot.sequence = 3U;
    require(queue.push(geometry), "new geometry must coalesce");
    require(queue.size() == 2U, "coalescing must keep the queue bounded");
    SurfaceEvent event{};
    require(queue.pop(event) && event.kind == SurfaceEventKind::create,
        "create ordering must be preserved");
    require(queue.pop(event) && event.snapshot.sequence == 3U,
        "coalescing must retain the newest snapshot");

    queue.clear();
    require(queue.push(create), "surface must be recreatable after clear");
    require(queue.push(geometry), "geometry must queue after create");
    SurfaceEvent destroy{SurfaceEventKind::destroy, {.surface_id = 1U, .sequence = 4U}};
    require(queue.push(destroy), "destroy must supersede queued coalescible updates");
    require(queue.size() == 2U, "destroy must discard obsolete surface updates");
    require(!queue.push(geometry), "post-destroy update must require resync");
    require(queue.resync_required(), "lifecycle violation must expose resync state");

    SnapshotQueue overflow(2U);
    SurfaceEvent create_two{SurfaceEventKind::create, {.surface_id = 2U, .sequence = 1U}};
    require(overflow.push(create) && overflow.push(create_two),
        "lifecycle events must fill the bounded queue");
    require(!overflow.push(destroy), "lifecycle overflow must fail instead of dropping create");
    require(overflow.resync_required(), "lifecycle overflow must request a full resync");

    SnapshotQueue recreate(4U);
    require(recreate.push(create) && recreate.push(destroy) && recreate.push(create),
        "destroy followed by create must preserve explicit recreation ordering");
}

InteractionOutput run_response(float refresh_hz, const InteractionInput& input, float seconds) {
    InteractionResponse response;
    InteractionOutput output{};
    const int frames = static_cast<int>(std::lround(refresh_hz * seconds));
    const float dt = 1.0F / refresh_hz;
    for (int frame = 0; frame < frames; ++frame) {
        output = response.advance(input, dt);
    }
    return output;
}

void test_geometry_and_response() {
    const auto layout = compute_fixed_capsule({
        2560.0F,
        60.0F,
        1.25F,
        80.0F,
        2480.0F,
        8.0F,
        3.0F,
    });
    require(std::abs(layout.glass.left - 10.0F) < 0.001F,
        "capsule inset must scale with DPI");
    require(std::abs(layout.glass.top - 3.75F) < 0.001F,
        "vertical inset must scale with DPI");
    require(std::abs(layout.corner_radius - layout.glass.height() * 0.5F) < 0.001F,
        "fixed Taskbar shape must be a capsule");
    require(layout.content_shift_left == 0.0F && layout.content_shift_right == 0.0F,
        "content already inside the safe arc must not move");

    const auto constrained = compute_fixed_capsule({
        240.0F,
        64.0F,
        1.0F,
        0.0F,
        240.0F,
        8.0F,
        3.0F,
    });
    require(constrained.constrained && constrained.content_shift_left > 0.0F &&
            constrained.content_shift_right > 0.0F,
        "content at capsule ends must move inward minimally");

    const InteractionInput hover{true, false, false, 0.0F};
    const auto reference = run_response(240.0F, hover, 1.0F);
    for (const float refresh : {48.0F, 60.0F, 144.0F}) {
        const auto output = run_response(refresh, hover, 1.0F);
        require(std::abs(output.expansion - reference.expansion) < 0.0002F,
            "time-based response must converge across refresh rates");
    }

    InteractionResponse response;
    const auto pressed = response.advance({false, true, false, 2400.0F}, 1.0F / 60.0F);
    require(pressed.compression > 0.0F, "press must begin a compression response");
    const float initial_highlight = std::abs(pressed.inertial_highlight);
    InteractionOutput settled{};
    for (int frame = 0; frame < 60; ++frame) {
        settled = response.advance({}, 1.0F / 120.0F);
    }
    require(std::abs(settled.inertial_highlight) < initial_highlight,
        "inertial highlight must decay after pointer motion stops");

    const auto weights = optical_coupling({100.0F, 140.0F, 180.0F}, 140.0F, 80.0F);
    require(weights[1] > weights[0] && weights[1] > weights[2],
        "nearest Taskbar icon must receive the strongest optical coupling");
    require(std::abs(weights[0] - weights[2]) < 0.0001F,
        "optical coupling must be symmetric around the pointer");
}

void test_settings() {
    PackageSettings settings{};
    auto policy = resolve_policy(settings, AdapterKind::taskbar, false, true);
    require(policy.enabled && policy.allow_private_hooks && policy.full_liquid_glass,
        "default override policy must request the full path");

    settings.switch_quality_on_battery = true;
    settings.battery_quality = QualityProfile::power_saver;
    policy = resolve_policy(settings, AdapterKind::taskbar, true, true);
    require(policy.quality == QualityProfile::power_saver,
        "battery policy must select the user-chosen quality profile");
    settings.battery_quality = QualityProfile::custom;
    policy = resolve_policy(settings, AdapterKind::taskbar, true, true);
    require(policy.quality == QualityProfile::balanced,
        "invalid battery quality must fall back to Balanced");

    settings.conflict = ConflictMode::compatible;
    policy = resolve_policy(settings, AdapterKind::taskbar, false, true);
    require(!policy.allow_private_hooks && !policy.full_liquid_glass &&
            policy.quality == QualityProfile::compatibility_blur,
        "Compatible mode must avoid private effect paths");

    settings.conflict = ConflictMode::override_effect;
    settings.quality = QualityProfile::custom;
    policy = resolve_policy(settings, AdapterKind::taskbar, false, false);
    require(policy.quality == QualityProfile::custom && !policy.full_liquid_glass,
        "custom quality must remain distinct and require a live backdrop");

    settings.adapter_enabled[adapter_index(AdapterKind::taskbar)] = false;
    policy = resolve_policy(settings, AdapterKind::taskbar, false, true);
    require(!policy.enabled && !policy.allow_private_hooks,
        "per-adapter kill switch must dominate package settings");
}

}  // namespace

int main() {
    {
        lg_runtime::TimingHistogram histogram;
        require(histogram.summary().count==0 && histogram.quantile(99)==0,"empty timing histogram");
        for(int i=1;i<=100;++i) histogram.add_ticks(i*100);
        const auto summary=histogram.summary();
        require(summary.count==100 && summary.p50_us==500 && summary.p95_us==950 && summary.p99_us==990,"nearest rank upper bounds");
        histogram.add_ticks(-1); histogram.add_ticks(9999999);
        require(histogram.invalid==1 && histogram.negative_max_us==1 && histogram.overflow==1 && histogram.quantile(100)==1000000,"invalid and overflow remain visible");
        lg_runtime::TimingHistogram age; age.step_us=100; age.add_ticks(1001);
        require(age.quantile(99)==200 && age.maximum==101,"age buckets round conservatively");
    }
    test_frame_pacing();
    test_profiles();
    test_transaction_and_override();
    test_failure_rollback();
    test_sibling_isolation_and_cycles();
    test_snapshot_queue();
    test_geometry_and_response();
    test_settings();
    std::cout << "PASS: M2 Taskbar model, rollback, lifecycle, and response\n";
    return EXIT_SUCCESS;
}
