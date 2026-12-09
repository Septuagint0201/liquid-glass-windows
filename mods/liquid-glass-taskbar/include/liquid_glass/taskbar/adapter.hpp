#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace liquid_glass::taskbar {

enum class AdapterKind : std::uint8_t {
    taskbar,
    tray_overflow,
    window_preview,
    task_view,
    alt_tab,
};

enum class AdapterState : std::uint8_t {
    disabled,
    probing,
    resolving_symbols,
    validating,
    creating_renderer,
    installing_hooks,
    enabling,
    enabled,
    stopping,
    failed,
};

enum class FailureCode : std::uint8_t {
    none,
    host_unavailable,
    unsupported_build,
    identity_mismatch,
    symbols_unavailable,
    validation_failed,
    renderer_unavailable,
    hook_failed,
    activation_failed,
};

struct ModuleIdentity final {
    std::string name{};
    std::uint64_t file_size{};
    std::string sha256{};
};

struct HostIdentity final {
    std::uint32_t windows_build{};
    std::uint32_t windows_revision{};
    std::string process_name{};
    std::vector<ModuleIdentity> modules{};
};

struct SymbolRequirement final {
    std::string module_name{};
    std::string exact_name{};
    bool optional{};
};

struct AdapterDefinition final {
    AdapterKind kind{AdapterKind::taskbar};
    std::string diagnostic_name{};
    std::uint32_t windows_build{};
    std::uint32_t windows_revision{};
    std::string process_name{};
    std::vector<ModuleIdentity> modules{};
    std::vector<SymbolRequirement> symbols{};
    std::string xaml_target{};
};

struct EnableRequest final {
    HostIdentity host{};
    bool renderer_gate_passed{};
    bool pending_validation_override{};
    bool override_confirmed{};
};

struct AdapterDiagnostic final {
    AdapterState state{AdapterState::disabled};
    FailureCode failure{FailureCode::none};
    bool override_used{};
    std::uint64_t activation_generation{};
};

class AdapterBackend {
public:
    virtual ~AdapterBackend() = default;

    [[nodiscard]] virtual bool host_available(const AdapterDefinition& definition) noexcept = 0;
    [[nodiscard]] virtual bool resolve_symbols(const AdapterDefinition& definition) noexcept = 0;
    [[nodiscard]] virtual bool validate_canary(const AdapterDefinition& definition) noexcept = 0;
    [[nodiscard]] virtual bool create_renderer(const AdapterDefinition& definition) noexcept = 0;
    [[nodiscard]] virtual bool install_hooks(const AdapterDefinition& definition) noexcept = 0;
    [[nodiscard]] virtual bool enable_output(const AdapterDefinition& definition) noexcept = 0;

    virtual void disable_output(const AdapterDefinition& definition) noexcept = 0;
    virtual void remove_hooks(const AdapterDefinition& definition) noexcept = 0;
    virtual void destroy_renderer(const AdapterDefinition& definition) noexcept = 0;
};

class AdapterController final {
public:
    AdapterController(AdapterDefinition definition, AdapterBackend& backend) noexcept;

    [[nodiscard]] bool enable(const EnableRequest& request) noexcept;
    void disable() noexcept;

    [[nodiscard]] const AdapterDefinition& definition() const noexcept { return definition_; }
    [[nodiscard]] const AdapterDiagnostic& diagnostic() const noexcept { return diagnostic_; }

private:
    [[nodiscard]] bool identity_matches(const HostIdentity& host) const noexcept;
    void fail(FailureCode failure) noexcept;
    void rollback() noexcept;

    AdapterDefinition definition_{};
    AdapterBackend& backend_;
    AdapterDiagnostic diagnostic_{};
    bool renderer_created_{};
    bool hooks_installed_{};
    bool output_enabled_{};
};

}  // namespace liquid_glass::taskbar
