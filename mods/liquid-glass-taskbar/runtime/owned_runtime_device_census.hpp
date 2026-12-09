// Separate owned-only census ABI. It does not extend the 456-byte item ABI.
#pragma once
#include <windows.h>
using OwnedRuntimeReportDeviceCensusFn=HRESULT (__stdcall*)(DWORD version,DWORD expected_cycle);
using OwnedRuntimeCensusIdleCallback=HRESULT (__stdcall*)(void* context,DWORD* handled);
using OwnedRuntimeReportDeviceCensusWithIdleFn=HRESULT (__stdcall*)(DWORD version,DWORD expected_cycle,OwnedRuntimeCensusIdleCallback idle,void* context);

#ifdef LG_RUNTIME_DEVICE_CENSUS_TEST
#if !defined(LG_RUNTIME_OWNED_TEST) || !defined(LG_RUNTIME_ITEM_CACHE_TEST)
#error Runtime device census is owned-only and requires the item-cache candidate.
#endif
#include <d3d11sdklayers.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>
extern "C" HRESULT WINAPI LgOwnedRuntimeRawD3DReport(ID3D11Debug*,UINT);

namespace lg_runtime::device_census {
namespace w=liquid_glass::platform::windows;
using winrt::com_ptr;
inline void require(bool condition,char const* stage) {
    if(!condition) {std::cerr<<"runtime_device_census_guard stage="<<stage<<'\n'; winrt::throw_hresult(E_FAIL);}
}
inline void check(HRESULT hr,char const* stage) {
    if(FAILED(hr)) {std::cerr<<"runtime_device_census_api_failure stage="<<stage<<" hresult="<<static_cast<unsigned>(hr)<<'\n'; winrt::throw_hresult(hr);}
}
struct RawContext {ID3D11InfoQueue* queue{}; unsigned call{},cycle{},slot{},reports{}; size_t bytes{};};
inline thread_local RawContext* raw_context{};
struct RawScope {
    explicit RawScope(RawContext& context) {require(!raw_context,"nonreentrant_raw_report"); raw_context=&context;}
    ~RawScope() {raw_context=nullptr;}
};
// The existing C11 bridge is built under a private symbol. This wrapper copies
// every original message before the unchanged helper reads/clears the queue.
// No additional ReportLiveDeviceObjects call and no enum/layout substitution.
extern "C" inline HRESULT WINAPI LgOwnedReportLiveD3DObjects(ID3D11Debug* debug,UINT flags) {
    if(!raw_context || flags!=6U) return E_UNEXPECTED;
    const auto result=LgOwnedRuntimeRawD3DReport(debug,flags);
    try {
        auto& raw=*raw_context; const auto report=++raw.reports;
        require(report<=2,"two_reports_per_slot");
        const char* phase=report==1?"positive_texture_held":"negative_texture_released";
        const auto count=raw.queue->GetNumStoredMessagesAllowedByRetrievalFilter();
        require(count==raw.queue->GetNumStoredMessages() && count<=65536,"raw_report_message_count");
        std::cout<<"runtime_device_census_raw_report schema=1 call_seq="<<raw.call<<" cycle="<<raw.cycle<<" slot="<<raw.slot
            <<" phase="<<phase<<" hresult="<<static_cast<unsigned>(result)<<" messages="<<count<<" flags=6\n";
        constexpr char hex[]="0123456789abcdef";
        for(UINT64 index=0;index<count;++index) {
            SIZE_T size{}; check(raw.queue->GetMessage(index,nullptr,&size),"raw_message_size");
            require(size>=sizeof(D3D11_MESSAGE) && size<=1024*1024,"raw_message_size_bound");
            std::vector<unsigned char> storage(size); auto* message=reinterpret_cast<D3D11_MESSAGE*>(storage.data());
            check(raw.queue->GetMessage(index,message,&size),"raw_message_read");
            const auto start=reinterpret_cast<uintptr_t>(storage.data()),address=reinterpret_cast<uintptr_t>(message->pDescription);
            const auto length=message->DescriptionByteLength;
            require(address>=start && address-start<=storage.size() && length<=storage.size()-(address-start),"raw_description_in_returned_storage");
            raw.bytes+=length; require(raw.bytes<=8*1024*1024,"raw_description_total_bound");
            std::cout<<"runtime_device_census_raw_message schema=1 call_seq="<<raw.call<<" cycle="<<raw.cycle<<" slot="<<raw.slot<<" phase="<<phase
                <<" message_index="<<index<<" id="<<unsigned(message->ID)<<" severity="<<unsigned(message->Severity)
                <<" description_bytes="<<length<<" encoding=hex description_hex=";
            auto* bytes=reinterpret_cast<unsigned char const*>(message->pDescription);
            for(size_t i=0;i<length;++i) {std::cout.put(hex[bytes[i]>>4]); std::cout.put(hex[bytes[i]&15]);}
            std::cout<<'\n';
        }
    } catch(...) {return winrt::to_hresult();}
    // A non-failure status is not evidence of a complete report. Keep its raw
    // HRESULT above, but do not let the helper's SUCCEEDED check accept it.
    return SUCCEEDED(result) && result!=S_OK ? E_UNEXPECTED : result;
}

// All required standard/SDK headers are included above, before entering this
// namespace. The existing helper and C source remain byte-for-byte unchanged.
#include "../experiments/backdrop-source/d3d11_live_object_audit.hpp"

struct State {
    unsigned calls{},first_cycle{}; bool active{},failed{};
    std::array<uintptr_t,2> devices{},contexts{};
};
inline State& state() {static State value; return value;}
inline OwnedRuntimeItemCacheStats snapshot() {return item_cache_test::update([](auto& stats) {return stats;});}
inline void validate_snapshot(OwnedRuntimeItemCacheStats const& stats,DWORD cycle) {
    require(stats.version==1 && stats.size==sizeof(stats) && stats.selected_policy==2 && stats.ui_thread==GetCurrentThreadId(),"owned_UI_reuse_identity");
    require(stats.taps_created==1 && stats.taps_live==1 && !stats.taps_retired && stats.runtimes_created==1 && stats.runtimes_live==1
        && !stats.runtimes_stopped && !stats.runtimes_retired && stats.retained_total==2 && stats.retained_peak==2 && !stats.closed_events && !stats.validation_failures,"owned_live_lifecycle");
    for(auto const& slot:stats.slots) {
        require(slot.factory_requests==cycle && slot.item_requests==1 && slot.item_uses==cycle && slot.cache_hits==cycle-1
            && slot.retained_refs==1 && !slot.reference_releases && slot.source_attempts==cycle && slot.source_opens==cycle && slot.source_closes==cycle
            && slot.surface_opens==cycle && slot.surface_closes==cycle && !slot.sources_live && slot.source_accepted>=uint64_t(cycle)*5
            && slot.pools_created==cycle && slot.pools_closed==cycle && !slot.pools_live
            && slot.sessions_created==cycle && slot.sessions_closed==cycle && !slot.sessions_live
            && !slot.close_failures && !slot.constructor_failures && !slot.validation_failures,"disabled_exact_resource_owners");
    }
}
inline void admit(DWORD version,DWORD cycle) {
    if(version!=1 || !cycle || cycle>500) winrt::throw_hresult(E_INVALIDARG);
    const auto stats=snapshot(); validate_snapshot(stats,cycle);
    auto& current=state();
    require(!current.active && !current.failed && ((current.calls==0 && (cycle==1 || cycle==5))
        || (current.calls==1 && ((current.first_cycle==1 && cycle==6) || (current.first_cycle==5 && cycle==500)))),"bounded_census_sequence");
}
struct WaitTelemetry {
    unsigned polls{},s_false{},s_ok_false{},s_ok_true{},other{};
    HRESULT last_getdata{E_PENDING},last_removed{E_PENDING},removed_after{E_PENDING};
    BOOL last_bool{};
    bool query_created{},query_config_valid{},query_device_same{},context_device_same{};
    UINT context_type{},creation_flags{},query_type{},query_misc{},query_data_size{};
    char const* wait_policy{"SLEEP_NO_UI_PUMP"};
};
inline void print_wait_telemetry(WaitTelemetry const& value) {
    std::cout<<" wait_telemetry_schema=1 wait_policy="<<value.wait_policy<<" timeout_ms=2000"
        <<" context_type="<<value.context_type<<" device_creation_flags="<<value.creation_flags
        <<" query_created="<<value.query_created<<" query_config_valid="<<value.query_config_valid
        <<" query_type="<<value.query_type<<" query_misc_flags="<<value.query_misc<<" query_data_size="<<value.query_data_size
        <<" getdata_size="<<sizeof(BOOL)<<" getdata_flags="<<unsigned(D3D11_ASYNC_GETDATA_DONOTFLUSH)
        <<" query_device_same="<<value.query_device_same<<" context_device_same="<<value.context_device_same
        <<" getdata_s_false="<<value.s_false<<" getdata_s_ok_false="<<value.s_ok_false<<" getdata_s_ok_true="<<value.s_ok_true
        <<" getdata_other="<<value.other<<" last_getdata_hresult="<<static_cast<unsigned>(value.last_getdata)
        <<" last_bool="<<value.last_bool<<" last_bool_valid="<<unsigned(value.polls && value.last_getdata==S_OK)
        <<" last_removed_hresult="<<static_cast<unsigned>(value.last_removed)<<" removed_after_hresult="<<static_cast<unsigned>(value.removed_after);
}
inline void dump_wait_failure_queue(ID3D11InfoQueue* queue,unsigned call,unsigned cycle,unsigned slot,unsigned report_calls=0) {
    const auto stored=queue->GetNumStoredMessages(),retrieved=queue->GetNumStoredMessagesAllowedByRetrievalFilter();
    const auto denied=queue->GetNumMessagesDeniedByStorageFilter(),discarded=queue->GetNumMessagesDiscardedByMessageCountLimit();
    std::cout<<"runtime_device_census_wait_queue schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
        <<" stored="<<stored<<" retrieved="<<retrieved<<" denied="<<denied<<" discarded="<<discarded
        <<" before_filter_restore=1 report_live_called="<<unsigned(report_calls!=0)<<" report_live_calls="<<report_calls<<'\n';
    require(stored==retrieved && stored<=65536,"wait_failure_queue_visible_and_bounded");
    constexpr char hex[]="0123456789abcdef"; size_t total{};
    for(UINT64 index=0;index<retrieved;++index) {
        SIZE_T size{}; check(queue->GetMessage(index,nullptr,&size),"wait_failure_message_size");
        require(size>=sizeof(D3D11_MESSAGE) && size<=1024*1024,"wait_failure_message_bound");
        std::vector<unsigned char> storage(size); auto* message=reinterpret_cast<D3D11_MESSAGE*>(storage.data());
        check(queue->GetMessage(index,message,&size),"wait_failure_message_read");
        const auto start=reinterpret_cast<uintptr_t>(storage.data()),address=reinterpret_cast<uintptr_t>(message->pDescription);
        const auto length=message->DescriptionByteLength;
        require(address>=start && address-start<=storage.size() && length<=storage.size()-(address-start),"wait_failure_description_in_storage");
        total+=length; require(total<=8*1024*1024,"wait_failure_description_total_bound");
        std::cout<<"runtime_device_census_wait_message schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot<<" message_index="<<index
            <<" id="<<unsigned(message->ID)<<" severity="<<unsigned(message->Severity)<<" description_bytes="<<length<<" encoding=hex description_hex=";
        auto* bytes=reinterpret_cast<unsigned char const*>(message->pDescription);
        for(size_t i=0;i<length;++i) {std::cout.put(hex[bytes[i]>>4]); std::cout.put(hex[bytes[i]&15]);}
        std::cout<<'\n';
    }
    require(queue->GetNumStoredMessages()==stored && queue->GetNumStoredMessagesAllowedByRetrievalFilter()==retrieved
        && queue->GetNumMessagesDeniedByStorageFilter()==denied && queue->GetNumMessagesDiscardedByMessageCountLimit()==discarded,"wait_failure_queue_stable");
    std::cout<<"runtime_device_census_wait_queue_end schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
        <<" messages="<<retrieved<<" description_bytes="<<total<<" complete=1 report_live_called="<<unsigned(report_calls!=0)<<" report_live_calls="<<report_calls<<'\n';
}
struct PumpCounts {uint64_t calls{},messages{},elapsed_us{},max_slice_us{};};
struct GuardedIdle {
    DeviceBank& bank; State& owner; DWORD cycle;
    OwnedRuntimeItemCacheStats frozen;
    OwnedRuntimeCensusIdleCallback callback{}; void* context{}; PumpCounts counts;
    void guard() {
        require(owner.active,"census_idle_not_reentrant");
        const auto actual=snapshot(); validate_snapshot(actual,cycle);
        require(std::memcmp(&actual,&frozen,sizeof(actual))==0,"census_idle_accounting_unchanged");
        for(unsigned slot=0;slot<2;++slot) {
            auto& device=bank.existing_for_census(slot);
            require(reinterpret_cast<uintptr_t>(device.device())==owner.devices[slot]
                && reinterpret_cast<uintptr_t>(device.context())==owner.contexts[slot],"census_idle_bank_unchanged");
        }
    }
    void pump() {
        guard(); DWORD handled{}; ++counts.calls; const auto start=lg_live::clock_ticks();
        const auto hr=callback(context,&handled);
        const auto elapsed=uint64_t((lg_live::clock_ticks()-start)/10);
        counts.messages+=handled; counts.elapsed_us+=elapsed; counts.max_slice_us=std::max(counts.max_slice_us,elapsed);
        require(handled<=1,"census_idle_one_message_bound");
        if(hr!=S_OK) {
            std::cerr<<"runtime_device_census_idle_failure hresult="<<static_cast<unsigned>(hr)<<'\n';
            winrt::throw_hresult(FAILED(hr)?hr:E_UNEXPECTED);
        }
        guard();
    }
    static void invoke(void* value) {static_cast<GuardedIdle*>(value)->pump();}
};
inline void print_pump(PumpCounts const& value,char const* prefix="") {
    std::cout<<' '<<prefix<<"pump_calls="<<value.calls<<' '<<prefix<<"pump_messages="<<value.messages
        <<' '<<prefix<<"pump_elapsed_us="<<value.elapsed_us<<' '<<prefix<<"pump_max_slice_us="<<value.max_slice_us;
}
inline void run(DeviceBank& bank,DWORD cycle,OwnedRuntimeCensusIdleCallback idle=nullptr,void* idle_context=nullptr) {
    auto& current=state(); current.active=true;
    struct Active {State& value; ~Active(){value.active=false;}} active{current};
    const auto call=++current.calls; if(call==1) current.first_cycle=cycle;
    const char* wait_policy=idle?"GUARDED_UI_PUMP":"SLEEP_NO_UI_PUMP";
    uint64_t total_pump_calls{},total_pump_messages{};
    std::cout<<std::unitbuf;
    std::cout<<"runtime_device_census_begin schema=1 call_seq="<<call<<" cycle="<<cycle<<" thread="<<GetCurrentThreadId()
        <<" slots=2 device_creations0="<<bank.creations[0]<<" device_creations1="<<bank.creations[1]<<" historical_coverage=PARTIAL observer=APP_D3D_ONLY"
        <<" wait_policy="<<wait_policy<<" idle_callback="<<unsigned(bool(idle))<<'\n';
    try {
        // Pin the exact native interfaces before dispatch can trigger a stop.
        // A changed Runtime/bank aborts; failure telemetry never dereferences a
        // possibly replaced wrapper after that callback.
        std::array<com_ptr<ID3D11Device>,2> native_devices;
        std::array<com_ptr<ID3D11DeviceContext>,2> native_contexts;
        for(unsigned slot=0;slot<2;++slot) {
            auto& device=bank.existing_for_census(slot);
            native_devices[slot].copy_from(device.device()); native_contexts[slot].copy_from(device.context());
            const auto identity=reinterpret_cast<uintptr_t>(native_devices[slot].get()),context_identity=reinterpret_cast<uintptr_t>(native_contexts[slot].get());
            if(call==1) {current.devices[slot]=identity; current.contexts[slot]=context_identity;}
            require(identity && context_identity && current.devices[slot]==identity && current.contexts[slot]==context_identity,"stable_slot_native_interfaces");
        }
        const auto frozen=snapshot();
        for(unsigned slot=0;slot<2;++slot) {
            auto& device=bank.existing_for_census(slot);
            const auto identity=reinterpret_cast<uintptr_t>(device.device()),context_identity=reinterpret_cast<uintptr_t>(device.context());
            require(identity && context_identity,"existing_device_context_nonnull");
            if(call==1) {current.devices[slot]=identity; current.contexts[slot]=context_identity;}
            require(current.devices[slot]==identity && current.contexts[slot]==context_identity,"stable_slot_device_context");
            com_ptr<ID3D11InfoQueue> queue; check(device.device()->QueryInterface(__uuidof(ID3D11InfoQueue),queue.put_void()),"census_InfoQueue");
            require((device.device()->GetCreationFlags()&D3D11_CREATE_DEVICE_DEBUG)!=0,"census_actual_debug_device");
            owned_d3d_audit::Coverage coverage(queue.get(),slot);
            const auto prior_denied=coverage.denied_baseline(); const auto origin=GetTickCount64();
            WaitTelemetry wait; wait.wait_policy=wait_policy;
            GuardedIdle pre_idle{bank,current,cycle,frozen,idle,idle_context,{}};
            try {
                com_ptr<ID3D11Query> query; const D3D11_QUERY_DESC description{D3D11_QUERY_EVENT,0};
                check(device.device()->CreateQuery(&description,query.put()),"pre_census_event_create");
                wait.query_created=bool(query); wait.context_type=UINT(device.context()->GetType()); wait.creation_flags=device.device()->GetCreationFlags();
                if(query) {
                    D3D11_QUERY_DESC actual{}; query->GetDesc(&actual);
                    wait.query_type=UINT(actual.Query); wait.query_misc=actual.MiscFlags; wait.query_data_size=query->GetDataSize(); wait.query_config_valid=true;
                    com_ptr<ID3D11Device> query_device,context_device;
                    query->GetDevice(query_device.put()); device.context()->GetDevice(context_device.put());
                    wait.query_device_same=query_device.get()==device.device(); wait.context_device_same=context_device.get()==device.device();
                }
                // Deliberately no ClearState: do not erase bindings to make the
                // first positive report pass. Flush is submission, not a fence.
                device.context()->End(query.get()); device.context()->Flush();
                for(;;) {
                    wait.last_removed=native_devices[slot]->GetDeviceRemovedReason(); check(wait.last_removed,"pre_census_device_available"); BOOL completed=FALSE; ++wait.polls;
                    const auto hr=native_contexts[slot]->GetData(query.get(),&completed,sizeof(completed),D3D11_ASYNC_GETDATA_DONOTFLUSH);
                    wait.last_getdata=hr; wait.last_bool=completed;
                    if(hr==S_FALSE) ++wait.s_false;
                    else if(hr==S_OK) {if(completed) ++wait.s_ok_true; else ++wait.s_ok_false;}
                    else ++wait.other;
                    require(hr==S_OK || hr==S_FALSE,"pre_census_event_result");
                    if(hr==S_OK && completed) break;
                    require(GetTickCount64()-origin<2000,"pre_census_event_timeout");
                    if(idle) {
                        pre_idle.pump();
                        require(GetTickCount64()-origin<2000,"pre_census_idle_exhausted_original_deadline");
                    } else Sleep(1);
                }
            } catch(...) {
                // Query reference has unwound; Coverage/QueueScope are still
                // alive. Save the pending debug messages before their restore
                // clears the queue, without issuing any live-object report.
                const auto primary=winrt::to_hresult(); wait.removed_after=native_devices[slot]->GetDeviceRemovedReason();
                std::cout<<"runtime_device_census_wait_failure schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
                    <<" device_identity="<<identity<<" context_identity="<<context_identity<<" hresult="<<static_cast<unsigned>(primary)
                    <<" polls="<<wait.polls<<" elapsed_ms="<<GetTickCount64()-origin<<" query_released=1 report_live_called=0";
                print_wait_telemetry(wait); print_pump(pre_idle.counts); std::cout<<'\n';
                try {dump_wait_failure_queue(queue.get(),call,cycle,slot);}
                catch(...) {std::cout<<"runtime_device_census_wait_dump_failure schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
                    <<" hresult="<<static_cast<unsigned>(winrt::to_hresult())<<" primary_hresult="<<static_cast<unsigned>(primary)<<" complete=0\n";}
                throw; // A secondary diagnostic failure never replaces primary.
            } // This observer query must not be whitelisted in the report.
            wait.removed_after=native_devices[slot]->GetDeviceRemovedReason();
            coverage.check();
            std::cout<<"runtime_device_census_pre_gate schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
                <<" device_identity="<<identity<<" context_identity="<<context_identity<<" device_creations="<<bank.creations[slot]
                <<" gpu_completed=1 query_released=1 no_pre_clear_state=1 polls="<<wait.polls<<" elapsed_ms="<<GetTickCount64()-origin
                <<" prior_denied="<<prior_denied<<" historical_coverage=PARTIAL";
            print_wait_telemetry(wait); print_pump(pre_idle.counts); std::cout<<'\n';
            RawContext raw{queue.get(),call,cycle,slot,0,0};
            GuardedIdle negative_idle{bank,current,cycle,frozen,idle,idle_context,{}};
            try {
                RawScope scope(raw); owned_d3d_audit::run(device,queue.get(),slot,prior_denied,idle?GuardedIdle::invoke:nullptr,idle?&negative_idle:nullptr);
            } catch(...) {
                const auto primary=winrt::to_hresult();
                std::cout<<"runtime_device_census_report_sequence_failure schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
                    <<" hresult="<<static_cast<unsigned>(primary)<<" report_live_calls="<<raw.reports<<" wait_policy="<<wait_policy;
                print_pump(negative_idle.counts); std::cout<<'\n';
                try {dump_wait_failure_queue(queue.get(),call,cycle,slot,raw.reports);}
                catch(...) {std::cout<<"runtime_device_census_wait_dump_failure schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
                    <<" hresult="<<static_cast<unsigned>(winrt::to_hresult())<<" primary_hresult="<<static_cast<unsigned>(primary)<<" complete=0\n";}
                throw;
            }
            require(raw.reports==2,"exact_positive_negative_reports"); coverage.finish();
            std::cout<<"runtime_device_census_slot_end schema=1 call_seq="<<call<<" cycle="<<cycle<<" slot="<<slot
                <<" device_identity="<<identity<<" context_identity="<<context_identity<<" reports=2 positive_texture2d=1 negative_texture2d=0"
                <<" device=1 context=1 other_resources=0 unrecognized=0 subsequent_denied=0 discarded=0 filters_restored=1 raw_description_bytes="<<raw.bytes<<" hresult=0";
            print_pump(negative_idle.counts,"negative_"); std::cout<<'\n';
            total_pump_calls+=pre_idle.counts.calls+negative_idle.counts.calls; total_pump_messages+=pre_idle.counts.messages+negative_idle.counts.messages;
        }
        validate_snapshot(snapshot(),cycle);
        std::cout<<"runtime_device_census_end schema=1 call_seq="<<call<<" cycle="<<cycle<<" slots=2 reports=4 hresult=0"
            <<" memory_acceptance=NOT_TESTED scope=APP_D3D_REPORT_WINDOW_ONLY wait_policy="<<wait_policy<<" idle_callback="<<unsigned(bool(idle))
            <<" pump_calls="<<total_pump_calls<<" pump_messages="<<total_pump_messages<<'\n';
    } catch(...) {current.failed=true; throw;}
}
}
#endif
