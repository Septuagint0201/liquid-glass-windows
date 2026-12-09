#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <type_traits>
#include <vector>

#if defined(LG_OWN_VECTOR_LEDGER) && !defined(LG_OWN_VECTOR_LEDGER_QUALIFY) && !defined(LG_RUNTIME_OWNED_TEST) && !defined(LG_RUNTIME_ITEM_CACHE_PROBE)
#error Selected-vector ledger is restricted to explicit owned diagnostics.
#endif
namespace lg_own_vector {
enum class Tag : unsigned {pixel,geometry,hold_schedule,discovery_copy,surface_children,background_lease,policy_weakrefs,count};
constexpr unsigned tags=unsigned(Tag::count);
constexpr std::array<char const*,tags> names{"pixel","geometry","hold_schedule","discovery_copy","surface_children","background_lease","policy_weakrefs"};
struct Entry {
    uint64_t allocations{},deallocations{},allocated_bytes{},deallocated_bytes{},live_allocations{},live_bytes{},peak_bytes{},failures{},first_thread{},cross_thread_operations{};
};
struct Snapshot {uint32_t version{1},size{sizeof(Snapshot)},tag_count{tags},errors{};uint64_t revision{};std::array<Entry,tags> entries{};};
static_assert(std::is_standard_layout_v<Snapshot> && sizeof(Entry)==80 && sizeof(Snapshot)==584);
enum : unsigned {overflow=1,underflow=2,bad_tag=4};
class Ledger final {
    std::mutex mutex_;
    Snapshot value_;
    static bool room(uint64_t value,uint64_t amount) {return amount<=std::numeric_limits<uint64_t>::max()-value;}
    Entry* entry(Tag tag,DWORD thread) {
        if(unsigned(tag)>=tags) {value_.errors|=bad_tag;return nullptr;}
        auto& e=value_.entries[unsigned(tag)];
        if(!e.first_thread)e.first_thread=thread;
        if(e.first_thread!=thread) {
            if(room(e.cross_thread_operations,1))++e.cross_thread_operations;else value_.errors|=overflow;
        }
        if(room(value_.revision,1))++value_.revision;else value_.errors|=overflow;
        return &e;
    }
public:
    void allocated(Tag tag,uint64_t bytes,DWORD thread=GetCurrentThreadId()) noexcept {
        std::lock_guard lock(mutex_);auto e=entry(tag,thread);if(!e)return;
        if(!room(e->allocations,1) || !room(e->allocated_bytes,bytes) || !room(e->live_allocations,1) || !room(e->live_bytes,bytes)) {value_.errors|=overflow;return;}
        ++e->allocations;e->allocated_bytes+=bytes;++e->live_allocations;e->live_bytes+=bytes;
        if(e->live_bytes>e->peak_bytes)e->peak_bytes=e->live_bytes;
    }
    void deallocated(Tag tag,uint64_t bytes,DWORD thread=GetCurrentThreadId()) noexcept {
        std::lock_guard lock(mutex_);auto e=entry(tag,thread);if(!e)return;
        if(!e->live_allocations || e->live_bytes<bytes) {value_.errors|=underflow;return;}
        if(!room(e->deallocations,1) || !room(e->deallocated_bytes,bytes)) {value_.errors|=overflow;return;}
        ++e->deallocations;e->deallocated_bytes+=bytes;--e->live_allocations;e->live_bytes-=bytes;
    }
    void failed(Tag tag,DWORD thread=GetCurrentThreadId()) noexcept {
        std::lock_guard lock(mutex_);auto e=entry(tag,thread);if(!e)return;
        if(room(e->failures,1))++e->failures;else value_.errors|=overflow;
    }
    Snapshot read() {std::lock_guard lock(mutex_);return value_;}
#ifdef LG_OWN_VECTOR_LEDGER_QUALIFY
    void qualify_seed(Snapshot value) {std::lock_guard lock(mutex_);value_=value;}
#endif
};
inline Ledger& ledger() {static Ledger value;return value;}
template<class T,Tag Kind,class Backing=std::allocator<T>> class Allocator {
public:
    using value_type=T;using is_always_equal=std::true_type;
    template<class U>struct rebind {using other=Allocator<U,Kind,typename std::allocator_traits<Backing>::template rebind_alloc<U>>;};
    Allocator() noexcept=default;
    template<class U,class Other>Allocator(Allocator<U,Kind,Other> const&) noexcept {}
    T* allocate(size_t n) {
        if(n>std::numeric_limits<size_t>::max()/sizeof(T)) {ledger().failed(Kind);throw std::bad_array_new_length();}
        T* value{};
        try {value=Backing{}.allocate(n);}catch(...) {ledger().failed(Kind);throw;}
        ledger().allocated(Kind,n*sizeof(T));return value;
    }
    void deallocate(T* value,size_t n) noexcept {Backing{}.deallocate(value,n);ledger().deallocated(Kind,n*sizeof(T));}
    template<class U,class Other>bool operator==(Allocator<U,Kind,Other> const&) const noexcept {return true;}
};
#ifdef LG_OWN_VECTOR_LEDGER
template<class T,Tag Kind>using Vector=std::vector<T,Allocator<T,Kind>>;
#else
template<class T,Tag Kind>using Vector=std::vector<T>;
#endif
inline bool valid(Snapshot const& value) {
    if(value.version!=1 || value.size!=sizeof(value) || value.tag_count!=tags || value.errors)return false;
    for(auto const& e:value.entries) {
        if(e.allocations<e.deallocations || e.allocated_bytes<e.deallocated_bytes || e.allocations-e.deallocations!=e.live_allocations
            || e.allocated_bytes-e.deallocated_bytes!=e.live_bytes || e.peak_bytes<e.live_bytes || e.failures)return false;
    }
    return true;
}
inline bool empty(Snapshot const& value) {for(auto const& e:value.entries)if(e.live_allocations || e.live_bytes)return false;return true;}
using Read=BOOL (__stdcall*)(Snapshot*,DWORD);
}
