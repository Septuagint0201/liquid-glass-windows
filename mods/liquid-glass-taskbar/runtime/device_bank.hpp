#pragma once
#include "live_glass_pipeline.hpp"
#include <array>
#include <mutex>
#include "native_counters.hpp"
#if defined(LG_RUNTIME_DEVICE_CENSUS_TEST) && (!defined(LG_RUNTIME_OWNED_TEST) || !defined(LG_RUNTIME_ITEM_CACHE_TEST))
#error Runtime device census requires the isolated owned item-cache candidate.
#endif

namespace lg_runtime {
// One UI-thread owner at a time. Only devices persist; no capture objects,
// window bindings, textures, graphs, consent or channel state live here.
class DeviceBank {
    // A cached device's adapter is a DXGI snapshot: after a display driver reload (seen with a
    // virtual display) its outputs no longer include the recreated monitor, and every new
    // capture source fails the same-adapter check. A non-current factory means recreate.
    static bool stale_adapters(lg_live::w::D3D11Device& device) noexcept {
        try {
            winrt::com_ptr<IDXGIDevice> dxgi; winrt::check_hresult(device.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
            winrt::com_ptr<IDXGIAdapter> adapter; winrt::check_hresult(dxgi->GetAdapter(adapter.put()));
            winrt::com_ptr<IDXGIFactory1> factory; winrt::check_hresult(adapter->GetParent(__uuidof(IDXGIFactory1),factory.put_void()));
            return !factory->IsCurrent();
        } catch(...) { return true; }
    }
    std::mutex mutex_;
    void* owner_{};
    DWORD thread_{};
    std::array<lg_live::w::D3D11Device,2> devices_;
public:
    std::array<unsigned,2> creations{};
#ifdef LG_RUNTIME_DEVICE_CENSUS_TEST
    // Borrow only an existing device on its owning UI thread. Never construct,
    // recreate, claim, discard or change the bank's capture-free ownership.
    lg_live::w::D3D11Device& existing_for_census(unsigned slot) {
        std::lock_guard lock(mutex_);
        lg_live::demand(owner_ && thread_==GetCurrentThreadId() && slot<2 && creations[0]==1 && creations[1]==1,L"owned census bank identity");
        auto& value=devices_[slot]; lg_live::demand(value.ready(),L"owned census existing device required");
        winrt::check_hresult(value.device()->GetDeviceRemovedReason()); return value;
    }
#endif
    void claim(void* owner) {
        std::lock_guard lock(mutex_);
        lg_live::demand(owner && !owner_ && (!thread_ || thread_==GetCurrentThreadId()),L"device bank ownership conflict");
        owner_=owner; thread_=GetCurrentThreadId();
    }
    lg_live::w::D3D11Device& device(void* owner,unsigned slot,bool& created) {
        std::lock_guard lock(mutex_);
        lg_live::demand(owner_==owner && thread_==GetCurrentThreadId() && slot<2,L"device bank access");
        auto& device=devices_[slot]; created=false;
        if(!device.ready() || FAILED(device.device()->GetDeviceRemovedReason()) || stale_adapters(device)) {
            if(device.ready()) native_counts::add(native_counts::device_recycles);
            device.shutdown(); lg_live::demand(device.initialize(true),L"runtime private D3D device");
            ++creations[slot]; created=true; native_counts::add(native_counts::device_creations);
        }
        return device;
    }
    // Let one slot's device go while keeping ownership; device() makes a new one on demand.
    void drop(void* owner,unsigned slot) {
        std::lock_guard lock(mutex_);
        lg_live::demand(owner_==owner && thread_==GetCurrentThreadId() && slot<2,L"device bank access");
        devices_[slot].shutdown();
    }
    // With no owner, on the bank's thread: let the kept devices go. Used some time after a
    // session ended without a successor, so a stopped mod does not keep them in Explorer
    // (measured 2026-11-16: about 40 MiB and the driver's threads).
    bool discard_idle() noexcept {
        std::lock_guard lock(mutex_);
        if(owner_ || thread_!=GetCurrentThreadId()) return false;
        bool any{}; for(auto& device:devices_) { if(device.ready()) any=true; device.shutdown(); }
        return any;
    }
    void release(void* owner,bool discard) noexcept {
        std::lock_guard lock(mutex_);
        if(owner_!=owner) return;
        if(discard) for(auto& device:devices_) device.shutdown();
        owner_=nullptr;
    }
};

class DeviceLease {
    DeviceBank private_;
    DeviceBank& bank_;
    bool shared_,released_{};
public:
    explicit DeviceLease(DeviceBank* bank):bank_(bank?*bank:private_),shared_(bank!=nullptr) { bank_.claim(this); }
    DeviceLease(DeviceLease const&)=delete;
    lg_live::w::D3D11Device& device(unsigned slot,bool& created) {
        lg_live::demand(!released_,L"device lease retired"); return bank_.device(this,slot,created);
    }
    void drop(unsigned slot) { if(!released_) bank_.drop(this,slot); }
    bool shared() const { return shared_; }
    void release() noexcept { if(!released_) { bank_.release(this,!shared_); released_=true; } }
    ~DeviceLease() { release(); }
};
}
