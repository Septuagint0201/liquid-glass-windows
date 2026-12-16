#pragma once
#include <windows.h>
#include <mutex>
#include <memory>
#include <vector>
#include "own_vector_ledger.hpp"
#include <winrt/base.h>

namespace lg_runtime {
class CapturePolicy {
    std::mutex mutex_;
    HWND host_{};
    bool restored_{};
    static constexpr wchar_t property[]=L"LiquidGlass.Runtime.CaptureLease";
public:
    explicit CapturePolicy(HWND host):host_(host) {
        DWORD pid{},value{}; GetWindowThreadProcessId(host,&pid);
        if (!host || pid!=GetCurrentProcessId() || GetAncestor(host,GA_ROOT)!=host
            || !GetWindowDisplayAffinity(host,&value) || value || GetPropW(host,property)
            || !SetPropW(host,property,reinterpret_cast<HANDLE>(this)))
            throw winrt::hresult_error(E_ACCESSDENIED,L"capture policy owner/baseline conflict");
    }
    void exclude() {
        std::lock_guard lock(mutex_); DWORD value{};
        if (restored_ || GetPropW(host_,property)!=reinterpret_cast<HANDLE>(this)
            || !SetWindowDisplayAffinity(host_,WDA_EXCLUDEFROMCAPTURE)
            || !GetWindowDisplayAffinity(host_,&value) || value!=WDA_EXCLUDEFROMCAPTURE)
            throw winrt::hresult_error(E_FAIL,L"capture policy activation failed");
    }
    HWND host() const { return host_; }
    // Applied again while the window is shown: an exclusion kept over a hide and a show still
    // reads as active, but captures then show the window as a black box instead of leaving it
    // out (2026-11-20: the window preview's glass, made from such a capture, turned black).
    void reapply() {
        std::lock_guard lock(mutex_); DWORD value{};
        if (restored_ || GetPropW(host_,property)!=reinterpret_cast<HANDLE>(this) || !IsWindowVisible(host_)
            || !SetWindowDisplayAffinity(host_,WDA_NONE) || !SetWindowDisplayAffinity(host_,WDA_EXCLUDEFROMCAPTURE)
            || !GetWindowDisplayAffinity(host_,&value) || value!=WDA_EXCLUDEFROMCAPTURE)
            throw winrt::hresult_error(E_FAIL,L"capture policy reapply failed");
    }
    bool restored() { std::lock_guard lock(mutex_); return restored_; } // No display-affinity call.
    bool active() {
        std::lock_guard lock(mutex_); DWORD value{};
        return !restored_ && GetPropW(host_,property)==reinterpret_cast<HANDLE>(this)
            && GetWindowDisplayAffinity(host_,&value) && value==WDA_EXCLUDEFROMCAPTURE;
    }
    bool restore() noexcept {
        std::lock_guard lock(mutex_); if (restored_) return true;
        if (!IsWindow(host_)) { restored_=true; return true; }
        DWORD value{};
        if (GetPropW(host_,property)!=reinterpret_cast<HANDLE>(this)
            || !SetWindowDisplayAffinity(host_,WDA_NONE)
            || !GetWindowDisplayAffinity(host_,&value) || value) return false;
        if (RemovePropW(host_,property)!=reinterpret_cast<HANDLE>(this)) return false;
        restored_=true; return true;
    }
    ~CapturePolicy() { restore(); }
};
class Policies {
    std::mutex mutex_;
    lg_own_vector::Vector<std::weak_ptr<CapturePolicy>,lg_own_vector::Tag::policy_weakrefs> leases_;
    std::vector<std::shared_ptr<CapturePolicy>> kept_;
    bool revoked_{};
public:
    std::shared_ptr<CapturePolicy> acquire(HWND host) {
        std::lock_guard lock(mutex_);
        if (revoked_) throw winrt::hresult_error(E_ABORT,L"controller revoked capture consent");
        auto lease=std::make_shared<CapturePolicy>(host);
        std::erase_if(leases_,[](auto const& old){ return old.expired(); });
        leases_.push_back(lease); return lease;
    }
    // Excluded at each opening while shown (reapply) and kept so until the session ends (revoke),
    // for a window whose display affinity must not change while it is hidden: the taskbar's
    // window preview. Resetting it
    // there at every close (2026-11-20) left Task View's desktop bar without pointer input after
    // its next desktop switch, for the rest of the Explorer run. Clicking the current desktop consistently
    // had no effect. Keeping the exclusion from the first opening avoided the problem.
    std::shared_ptr<CapturePolicy> keep(HWND host) {
        std::lock_guard lock(mutex_);
        if (revoked_) throw winrt::hresult_error(E_ABORT,L"controller revoked capture consent");
        // A still backdrop lifts the exclusion while the preview is shown (restore); that lease is done.
        // The window preview of 25H2/26H2 is shown through a new window at each opening (flyout_surface.hpp): a
        // lease whose window is gone is done too.
        std::erase_if(kept_,[](auto const& kept){ return kept->restored() || !IsWindow(kept->host()); });
        for (auto const& kept:kept_) if (kept->host()==host && kept->active()) { kept->reapply(); return kept; }
        auto lease=std::make_shared<CapturePolicy>(host); lease->exclude();
        std::erase_if(leases_,[](auto const& old){ return old.expired(); });
        leases_.push_back(lease); kept_.push_back(lease); return lease;
    }
    // May run independently of a stalled UI dispatcher. This restores capture
    // policy only; XAML cleanup still requires a UI-thread acknowledgement.
    bool revoke() noexcept {
        std::lock_guard lock(mutex_); revoked_=true; bool ok=true;
        for (auto const& weak:leases_) if (auto lease=weak.lock()) ok=lease->restore() && ok;
        if (ok) kept_.clear();
        return ok;
    }
};
}
