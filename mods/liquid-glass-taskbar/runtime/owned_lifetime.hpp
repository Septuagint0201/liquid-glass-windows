// Test-only in-process observation ABI. Never exported by the native runtime.
#pragma once
#include <windows.h>
#include <cstdint>
struct OwnedRuntimeLifetime {
    DWORD version{1},worker_thread_id{};
    uint64_t created{},live{},members_retired{},callbacks_active{},callbacks_total{},apartment_failures{};
};
using OwnedRuntimeReadLifetime=BOOL (__stdcall*)(OwnedRuntimeLifetime*,DWORD);
