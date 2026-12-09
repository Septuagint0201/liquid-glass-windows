// Original UI-thread controller; owns surfaces, never owns sibling subscriptions.
#pragma once
#include <winrt/Windows.UI.Xaml.Controls.h>
#include "capture_guard.hpp"
#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <atomic>
#include <cwchar>

namespace lg_session {
using Grid=winrt::Windows::UI::Xaml::Controls::Grid;
struct SuspendSurface {};
struct Surface {
    virtual void tick()=0;
    // False means cleanup is NOT acknowledged; retain ownership and retry.
    virtual bool close() noexcept=0;
    virtual ~Surface()=default;
};
// First fault of this runtime lifetime, kept so the session host can report it
// without an attached debug-string listener. UI thread only.
inline wchar_t first_fault_text[160]{};
// Call only from inside a catch handler. Emits the fault reason as a debug
// string (free when nothing listens); never throws, never changes control flow.
inline void trace_fault(unsigned slot,wchar_t const* phase) noexcept {
    try {
        wchar_t text[320]{};
        try { throw; }
        catch (winrt::hresult_error const& error) {
            swprintf_s(text,L"LiquidGlass fault slot=%u phase=%s hr=0x%08X reason=%s\n",slot,phase,
                static_cast<unsigned>(error.code().value),error.message().c_str());
        } catch (...) { swprintf_s(text,L"LiquidGlass fault slot=%u phase=%s reason=non-hresult\n",slot,phase); }
        OutputDebugStringW(text);
        if(!first_fault_text[0]) {
            wcsncpy_s(first_fault_text,text+12,_TRUNCATE); // drop "LiquidGlass " prefix
            if(auto n=wcslen(first_fault_text);n && first_fault_text[n-1]==L'\n') first_fault_text[n-1]=0;
        }
    } catch (...) {}
}
// A refusal that is not a fault (2026-12-03): a monitor in HDR (lg_live::hdr_monitor, 0x80044C48) or Windows' capture
// service not answering (lg_capture::k_hung, 0x80044C47). The surface keeps the native look and is tried again a second
// later. Only inside a catch handler.
inline bool quiet_refusal() noexcept {
    try { throw; } catch (winrt::hresult_error const& error) { const auto code=static_cast<uint32_t>(error.code().value); return code==0x80044C48u || code==0x80044C47u; }
    catch (...) {}
    return false;
}
inline void trace_quiet(unsigned slot,wchar_t const* phase) noexcept {
    try { wchar_t text[320]{};
        try { throw; } catch (winrt::hresult_error const& error) { swprintf_s(text,L"LiquidGlass slot=%u %s: native, %s (not a fault; tried again in 1 s)\n",slot,phase,error.message().c_str()); }
        catch (...) {}
        OutputDebugStringW(text); } catch (...) {}
}
struct Token { uint64_t session{},generation{}; unsigned slot{}; };
enum class Result { applied, unchanged, stale, stopping, unavailable, failed };
class Controller {
    struct Slot { Grid root{nullptr}; uint64_t handle{},generation{}; std::unique_ptr<Surface> surface; bool retiring{},suspended{}; ULONGLONG retry_at{}; };
    struct Command { Token token; uint64_t sequence{}; bool enable{}; };
    inline static std::atomic<uint64_t> next_session{};
    uint64_t session_{++next_session},sequence_{};
    DWORD thread_{GetCurrentThreadId()};
    std::array<Slot,2> slots_;
    std::deque<Command> commands_;
    std::function<std::unique_ptr<Surface>(unsigned,Grid const&)> factory_;
    bool stopping_{},stopped_{},timed_out_{}; ULONGLONG deadline_{};
    void ui() const { if (GetCurrentThreadId()!=thread_) throw winrt::hresult_error(RPC_E_WRONG_THREAD); }
    bool retire(Slot& slot) noexcept {
        if (!slot.surface) { slot.retiring=false; return true; }
        slot.retiring=true;
        if (!slot.surface->close()) return false;
        slot.surface.reset(); slot.retiring=false; return true;
    }
public:
    unsigned stale_commands{},faults{},binds{},removals{},applied{};
    explicit Controller(std::function<std::unique_ptr<Surface>(unsigned,Grid const&)> factory):factory_(std::move(factory)) {}
    Controller(Controller const&)=delete;
    Controller& operator=(Controller const&)=delete;
    void bind(unsigned index,uint64_t handle,Grid const& root) {
        ui(); if (stopping_ || index>=slots_.size() || !handle || !root) return;
        auto& slot=slots_[index]; if (slot.handle==handle && slot.root==root) return;
        // Keep discovery of the replacement even when the retired renderer has
        // not acknowledged cleanup yet. It cannot activate until retire succeeds.
        ++slot.generation; slot.root=root; slot.handle=handle; slot.suspended=false; ++binds;
        if (!retire(slot)) ++faults;
    }
    void remove(uint64_t handle) {
        ui(); for (auto& slot:slots_) if (slot.handle==handle && handle) {
            ++slot.generation; slot.root=nullptr; slot.handle=0; slot.suspended=false; ++removals;
            if (!retire(slot)) ++faults;
        }
    }
    Token token(unsigned index) const { return {session_,slots_.at(index).generation,index}; }
    bool available(unsigned index) const { return slots_.at(index).root && !slots_.at(index).retiring; }
    bool active(unsigned index) const { return slots_.at(index).surface && !slots_.at(index).retiring; }
    bool consume_suspension(unsigned index) { auto& value=slots_.at(index).suspended; const bool result=value; value=false; return result; }
    void enqueue(Token token,uint64_t sequence,bool enable) { ui(); commands_.push_back({token,sequence,enable}); }
    Result execute(Token token,uint64_t sequence,bool enable) {
        ui();
        if (stopping_) return Result::stopping;
        if (sequence<=sequence_ || token.session!=session_ || token.slot>=slots_.size()) { ++stale_commands; return Result::stale; }
        sequence_=sequence;
        auto& slot=slots_[token.slot];
        if (token.generation!=slot.generation) { ++stale_commands; return Result::stale; }
        if (slot.retiring) return Result::unavailable;
        if (!enable) { if (!slot.surface) return Result::unchanged; if (!retire(slot)) { ++faults; return Result::failed; } ++applied; return Result::applied; }
        if (!slot.root || !slot.root.IsLoaded()) return Result::unavailable;
        if (slot.surface) return Result::unchanged;
        if (GetTickCount64()<slot.retry_at) return Result::unavailable;   // a quiet refusal a moment ago
        // The capture service does not answer: no surface is made (and its hooks put in and taken out each second)
        // until it answers again; the check is cheap and is made again in a second.
        if (lg_capture::hung()) { slot.retry_at=GetTickCount64()+1000; return Result::unavailable; }
        try { slot.surface=factory_(token.slot,slot.root); if (!slot.surface) throw winrt::hresult_error(E_FAIL); }
        catch (...) {
            if (quiet_refusal()) { trace_quiet(token.slot,L"start"); slot.retry_at=GetTickCount64()+1000; return Result::unavailable; }
            trace_fault(token.slot,L"start"); ++faults; return Result::failed;
        }
        ++applied; return Result::applied;
    }
    void pump() {
        ui(); while (!commands_.empty()) { auto value=commands_.front(); commands_.pop_front(); execute(value.token,value.sequence,value.enable); }
        bool pending=false;
        for (unsigned index=0;index<slots_.size();++index) {
            auto& slot=slots_[index];
            if (stopping_ || slot.retiring) { pending=!retire(slot) || pending; continue; }
            if (slot.surface) try { slot.surface->tick(); }
            catch (SuspendSurface const&) { if(retire(slot)) slot.suspended=true; else ++faults; }
            catch (...) {
                // A quiet refusal mid-session (HDR came on, the capture service stopped answering): as a suspension.
                if (quiet_refusal()) { trace_quiet(index,L"tick"); slot.retry_at=GetTickCount64()+1000; if(retire(slot)) slot.suspended=true; else ++faults; }
                else { trace_fault(index,L"tick"); ++faults; retire(slot); }
            }
        }
        if (stopping_) {
            if (!pending) stopped_=true;
            else if (GetTickCount64()>=deadline_) timed_out_=true;
        }
    }
    void shutdown(unsigned timeout_ms=1000) {
        ui(); if (!stopping_) { stopping_=true; deadline_=GetTickCount64()+timeout_ms; }
        pump();
    }
    bool ready_to_unsubscribe() const { return stopped_; }
    bool timed_out() const { return timed_out_; }
};
}
