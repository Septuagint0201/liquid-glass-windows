#pragma once
#include <unknwn.h>
#include <atomic>
#include <mutex>

namespace lg_runtime {
// IObjectWithSite's public association is separate from references retained by
// active diagnostics callbacks/cleanup. Detach immediately closes GetSite and
// cannot be undone on this single-session TAP.
class DiagnosticsSite final {
    std::mutex mutex_;
    IUnknown* site_{};
    std::atomic<bool> detached_{};
public:
    DiagnosticsSite()=default;
    DiagnosticsSite(DiagnosticsSite const&)=delete;
    DiagnosticsSite& operator=(DiagnosticsSite const&)=delete;
    bool attach(IUnknown* site) {
        if(!site) return false;
        site->AddRef();
        bool accepted{};
        { std::lock_guard lock(mutex_);
            if(!detached_ && !site_) { site_=site; accepted=true; } }
        if(!accepted) site->Release();
        return accepted;
    }
    void detach() noexcept {
        IUnknown* previous{};
        { std::lock_guard lock(mutex_); detached_=true; previous=site_; site_=nullptr; }
        // Release outside the lock: the container may re-enter GetSite.
        if(previous) previous->Release();
    }
    bool detached() const noexcept { return detached_.load(); }
    bool attached() {
        std::lock_guard lock(mutex_); return site_!=nullptr && !detached_;
    }
    HRESULT query(REFIID iid,void** value) {
        if(!value) return E_POINTER;
        *value=nullptr; IUnknown* current{};
        { std::lock_guard lock(mutex_); current=site_; if(current) current->AddRef(); }
        if(!current) return E_FAIL;
        const auto result=current->QueryInterface(iid,value);
        current->Release(); return result;
    }
    ~DiagnosticsSite() { detach(); }
};
}
