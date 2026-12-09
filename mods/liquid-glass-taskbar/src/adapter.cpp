#include "liquid_glass/taskbar/adapter.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace liquid_glass::taskbar {
namespace {

[[nodiscard]] std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

}  // namespace

AdapterController::AdapterController(
    AdapterDefinition definition,
    AdapterBackend& backend) noexcept
    : definition_(std::move(definition)), backend_(backend) {}

bool AdapterController::identity_matches(const HostIdentity& host) const noexcept {
    if (lowercase(host.process_name) != lowercase(definition_.process_name)) {
        return false;
    }
    for (const auto& expected : definition_.modules) {
        const auto match = std::find_if(
            host.modules.begin(),
            host.modules.end(),
            [&expected](const ModuleIdentity& actual) {
                return lowercase(actual.name) == lowercase(expected.name);
            });
        if (match == host.modules.end() || match->file_size != expected.file_size ||
            lowercase(match->sha256) != lowercase(expected.sha256)) {
            return false;
        }
    }
    return true;
}

bool AdapterController::enable(const EnableRequest& request) noexcept {
    if (diagnostic_.state == AdapterState::enabled) {
        return true;
    }
    const std::uint64_t activation_generation = diagnostic_.activation_generation;
    rollback();
    diagnostic_ = {};
    diagnostic_.activation_generation = activation_generation;
    diagnostic_.state = AdapterState::probing;

    if (!request.renderer_gate_passed) {
        fail(FailureCode::renderer_unavailable);
        return false;
    }
    const bool exact_build = request.host.windows_build == definition_.windows_build &&
        request.host.windows_revision == definition_.windows_revision;
    if (!exact_build) {
        if (!request.pending_validation_override || !request.override_confirmed) {
            fail(FailureCode::unsupported_build);
            return false;
        }
        diagnostic_.override_used = true;
    }
    if (!identity_matches(request.host)) {
        fail(FailureCode::identity_mismatch);
        return false;
    }
    if (!backend_.host_available(definition_)) {
        fail(FailureCode::host_unavailable);
        return false;
    }

    diagnostic_.state = AdapterState::resolving_symbols;
    if (!backend_.resolve_symbols(definition_)) {
        fail(FailureCode::symbols_unavailable);
        return false;
    }
    diagnostic_.state = AdapterState::validating;
    if (!backend_.validate_canary(definition_)) {
        fail(FailureCode::validation_failed);
        return false;
    }
    diagnostic_.state = AdapterState::creating_renderer;
    if (!backend_.create_renderer(definition_)) {
        fail(FailureCode::renderer_unavailable);
        return false;
    }
    renderer_created_ = true;
    diagnostic_.state = AdapterState::installing_hooks;
    if (!backend_.install_hooks(definition_)) {
        fail(FailureCode::hook_failed);
        return false;
    }
    hooks_installed_ = true;
    diagnostic_.state = AdapterState::enabling;
    if (!backend_.enable_output(definition_)) {
        fail(FailureCode::activation_failed);
        return false;
    }
    output_enabled_ = true;
    diagnostic_.state = AdapterState::enabled;
    diagnostic_.failure = FailureCode::none;
    ++diagnostic_.activation_generation;
    return true;
}

void AdapterController::disable() noexcept {
    if (diagnostic_.state == AdapterState::disabled && !renderer_created_ &&
        !hooks_installed_ && !output_enabled_) {
        return;
    }
    diagnostic_.state = AdapterState::stopping;
    rollback();
    diagnostic_.state = AdapterState::disabled;
    diagnostic_.failure = FailureCode::none;
}

void AdapterController::fail(FailureCode failure) noexcept {
    rollback();
    diagnostic_.state = AdapterState::failed;
    diagnostic_.failure = failure;
}

void AdapterController::rollback() noexcept {
    if (output_enabled_) {
        backend_.disable_output(definition_);
        output_enabled_ = false;
    }
    if (hooks_installed_) {
        backend_.remove_hooks(definition_);
        hooks_installed_ = false;
    }
    if (renderer_created_) {
        backend_.destroy_renderer(definition_);
        renderer_created_ = false;
    }
}

}  // namespace liquid_glass::taskbar
