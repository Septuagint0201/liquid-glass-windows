// Separate owned-only observation ABI. OwnedRuntimeLifetime v1 is unchanged.
#pragma once
#include <windows.h>
#include <cstdint>
#include <type_traits>

struct OwnedRuntimeItemCacheSlot {
    uint64_t factory_requests{},item_requests{},item_uses{},cache_hits{};
    uint64_t retained_refs{},reference_releases{};
    uint64_t source_attempts{},source_opens{},source_closes{},sources_live{};
    uint64_t source_accepted{};
    uint64_t surface_opens{},surface_closes{};
    uint64_t pools_created{},pools_closed{},pools_live{};
    uint64_t sessions_created{},sessions_closed{},sessions_live{};
    uint64_t close_failures{},constructor_failures{},validation_failures{};
};
struct OwnedRuntimeItemCacheStats {
    DWORD version{1},size{},selected_policy{},ui_thread{};
    uint64_t taps_created{},taps_live{},taps_retired{};
    uint64_t runtimes_created{},runtimes_live{},runtimes_stopped{},runtimes_retired{};
    uint64_t retained_total{},retained_peak{},closed_events{},validation_failures{};
    OwnedRuntimeItemCacheSlot slots[2];
};
static_assert(std::is_standard_layout_v<OwnedRuntimeItemCacheStats> && std::is_trivially_copyable_v<OwnedRuntimeItemCacheStats>);
static_assert(sizeof(OwnedRuntimeItemCacheSlot)==176 && sizeof(OwnedRuntimeItemCacheStats)==456);
// Policy 1: fresh-request; policy 2: runtime-reuse. Configuration is one-shot
// before the first TAP. Counts describe local calls/refs, not OS object lifetime.
using OwnedRuntimeConfigureItemCachePolicy=BOOL (__stdcall*)(DWORD version,DWORD policy);
using OwnedRuntimeReadItemCache=BOOL (__stdcall*)(OwnedRuntimeItemCacheStats*,DWORD size);
