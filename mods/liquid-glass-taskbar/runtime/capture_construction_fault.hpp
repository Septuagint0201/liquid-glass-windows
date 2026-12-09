// Only a dedicated owned diagnostic build can instantiate this observer/hook.
#pragma once
#ifndef LG_CAPTURE_CONSTRUCTION_FAULT_TEST
#error Capture construction fault hooks require the explicit diagnostic build.
#endif
#include "capture_session_owner.hpp"
#include <array>
#include <winrt/base.h>

namespace lg_live::capture_fault {
enum class Stage { none, pool_created, session_created, start_returned };
inline constexpr HRESULT injected_hresult=MAKE_HRESULT(SEVERITY_ERROR,FACILITY_ITF,0x6A01);
struct CloseCounts {unsigned attempts{},successes{},failures{};};
struct State {
    Stage fail_after{Stage::none};
    bool injected{};
    unsigned pool_created{},session_created{},start_returned{},source_destructors{},owner_destructors{},wrapper_retired{},destructor_cleanup_failures{};
    HRESULT first_cleanup_error{S_OK};
    std::array<CloseCounts,2> close; // session, pool
};
inline thread_local State* current{};
struct Scope {
    explicit Scope(State& state) {if(current) winrt::throw_hresult(E_UNEXPECTED); current=&state;}
    Scope(Scope const&)=delete; Scope& operator=(Scope const&)=delete;
    ~Scope() {current=nullptr;}
};
// Declared first in MonitorSource, retired last, after all projected members.
// This witness proves wrapper retirement, not backend-object or RPC drainage.
struct Retirement {
    State* state=current;
    ~Retirement() {if(state) ++state->wrapper_retired;}
};
inline void checkpoint(Stage stage) {
    if(!current) return;
    if(stage==Stage::pool_created) ++current->pool_created;
    else if(stage==Stage::session_created) ++current->session_created;
    else if(stage==Stage::start_returned) ++current->start_returned;
    if(current->fail_after==stage) {current->injected=true; winrt::throw_hresult(injected_hresult);}
}
inline void source_destructing() noexcept {if(current) ++current->source_destructors;}
struct Observer {
    static CloseCounts* entry(CaptureOwnedResource kind) noexcept {return current ? &current->close[static_cast<unsigned>(kind)] : nullptr;}
    static void attempting(CaptureOwnedResource kind) noexcept {if(auto value=entry(kind)) ++value->attempts;}
    static void succeeded(CaptureOwnedResource kind) noexcept {if(auto value=entry(kind)) ++value->successes;}
    static void failed(CaptureOwnedResource kind) noexcept {
        if(auto value=entry(kind)) {
            ++value->failures;
            if(current->first_cleanup_error==S_OK) current->first_cleanup_error=winrt::to_hresult();
        }
    }
    static void destructing() noexcept {if(current) ++current->owner_destructors;}
    static void destructor_failed() noexcept {if(current) ++current->destructor_cleanup_failures;}
};
}
