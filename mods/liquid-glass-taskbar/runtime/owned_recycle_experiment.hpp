#pragma once
#ifndef LG_RUNTIME_OWNED_TEST
#error Device recycling experiment is owned-test-only.
#endif
// Included after host_devices(). Called only by the owned UI harness after
// normal cleanup, Unadvise, worker signal and complete TAP member retirement.
extern "C" __declspec(dllexport) HRESULT __stdcall OwnedRuntimeRecycleDevices(uint64_t retired,DWORD* creations) {
    try {
        if(!creations || !retired) return E_INVALIDARG;
        std::lock_guard lock(owned_lifetime_mutex);
        if(live_runtime_taps.load() || owned_lifetime.live || owned_lifetime.callbacks_active
            || owned_lifetime.apartment_failures || owned_lifetime.created!=retired
            || owned_lifetime.members_retired!=retired) return E_UNEXPECTED;
        auto& bank=host_devices();
        int owner{};
        // claim enforces the original UI thread and requires no existing lease.
        // DeviceBank's existing legal discard path releases both devices.
        bank.claim(&owner);
        creations[0]=bank.creations[0]; creations[1]=bank.creations[1];
        bank.release(&owner,true);
        return S_OK;
    } catch(...) {return winrt::to_hresult();}
}
