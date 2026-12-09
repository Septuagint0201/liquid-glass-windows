#pragma once
#include "native_counters.hpp"
#include <ostream>
namespace lg_runtime::drawing_ablation {
enum Metric : unsigned { mode, generations, ticks, grants, skips, renders, copies,
    present_attempts, present_successes, bootstrap_attempts, bootstrap_successes,
    attached, suppressed, closed, metric_count };
inline constexpr const char* names[]={"mode","generations","ticks","grants","skips","renders","copies",
    "present_attempts","present_successes","bootstrap_attempts","bootstrap_successes","attached","suppressed","closed"};
struct alignas(8) Record {
    DWORD magic{},size{},pid{},schema{}; uint64_t birth{};
    volatile LONG64 revision{},values[metric_count]{};
};
inline std::wstring name(DWORD pid,uint64_t birth) {return L"Local\\LiquidGlass.DrawingAblation.v1."+std::to_wstring(pid)+L"."+std::to_wstring(birth);}
// One native single-display UI writer. Retain the bounded record after retirement
// so terminal checks never depend on an object already destroyed during cleanup.
class Writer {
    HANDLE mapping_{}; Record* record_{};
public:
    void initialize(bool frozen) {
        if(!record_) {
            const auto pid=GetCurrentProcessId();const auto birth=native_counts::birth(GetCurrentProcess());
            mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Record),name(pid,birth).c_str());
            if(!mapping_ || GetLastError()==ERROR_ALREADY_EXISTS)throw std::runtime_error("drawing mapping collision");
            record_=static_cast<Record*>(MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,sizeof(Record)));
            if(!record_)throw std::runtime_error("drawing mapping view");
            record_->size=sizeof(Record);record_->pid=pid;record_->birth=birth;record_->schema=1;
            record_->values[mode]=frozen?1:0;MemoryBarrier();record_->magic=0x4c474431;
        }
        add(generations);
        if(record_->values[generations]!=1)throw std::runtime_error("drawing generation reopened");
    }
    void add(Metric metric) noexcept {if(!record_)return;InterlockedIncrement64(&record_->revision);InterlockedIncrement64(&record_->values[metric]);InterlockedIncrement64(&record_->revision);}
    void set(Metric metric,LONG64 value) noexcept {if(!record_)return;InterlockedIncrement64(&record_->revision);InterlockedExchange64(&record_->values[metric],value);InterlockedIncrement64(&record_->revision);}
    void grant(bool skip) noexcept {if(!record_)return;InterlockedIncrement64(&record_->revision);InterlockedIncrement64(&record_->values[grants]);if(skip)InterlockedIncrement64(&record_->values[skips]);InterlockedIncrement64(&record_->revision);}
};
inline Writer& writer(){static Writer value;return value;}
inline bool emit(std::ostream& out,DWORD pid,uint64_t birth,bool required) {
    const auto m=OpenFileMappingW(FILE_MAP_READ,FALSE,name(pid,birth).c_str());
    if(!m){if(required)throw std::runtime_error("drawing record missing");return false;}
    auto r=static_cast<Record*>(MapViewOfFile(m,FILE_MAP_READ,0,0,sizeof(Record)));
    std::array<uint64_t,metric_count> values{};bool valid=false;
    if(r && r->magic==0x4c474431 && r->size==sizeof(Record) && r->schema==1 && r->pid==pid && r->birth==birth) {
        for(unsigned attempt=0;attempt<1000;++attempt){auto revision=native_counts::read(r->revision);if(revision&1)continue;
            for(unsigned i=0;i<metric_count;++i)values[i]=native_counts::read(r->values[i]);
            if(revision==native_counts::read(r->revision)){valid=true;break;}}
    }
    if(r)UnmapViewOfFile(r);CloseHandle(m);
    if(!valid)throw std::runtime_error("drawing record identity/snapshot");
    out<<"{";for(unsigned i=0;i<metric_count;++i)out<<(i?",":"")<<"\""<<names[i]<<"\":"<<values[i];out<<"}";return true;
}
}
