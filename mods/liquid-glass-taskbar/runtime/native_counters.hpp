// Independent read-only diagnostic record. Legacy control channel is unchanged.
#pragma once
#include <windows.h>
#include <array>
#include <string>
#include <stdexcept>
#include <cstdint>
namespace lg_runtime::native_counts {
enum Metric : unsigned { runtimes, reconnects, source_opens, source_closes, source_toggles, device_creations,
 device_recycles, item_creations, pool_creations, pool_recreations, pool_recreate_calls,
 sessions_created, sessions_closed, close_failures, reuse_runtimes, metric_count };
inline constexpr const char* names[]={"runtimes","reconnects","source_opens","source_closes","source_toggles","device_creations",
 "device_recycles","item_creations","pool_creations","pool_recreations","pool_recreate_calls",
 "sessions_created","sessions_closed","close_failures","reuse_runtimes"};
struct alignas(8) Record {
 DWORD magic{},schema{},size{},pid{};
 uint64_t birth{};
 alignas(8) volatile LONG64 revision{};
 alignas(8) volatile LONG64 values[metric_count]{};
};
inline uint64_t birth(HANDLE h) {FILETIME a{},b{},c{},d{};if(!GetProcessTimes(h,&a,&b,&c,&d))throw std::runtime_error("counter process identity");return (uint64_t(a.dwHighDateTime)<<32)|a.dwLowDateTime;}
inline std::wstring name(DWORD pid,uint64_t stamp) {return L"Local\\LiquidGlass.NativeCounters.v1."+std::to_wstring(pid)+L"."+std::to_wstring(stamp);}
inline LONG64 read(volatile LONG64& v) {const auto result=v;MemoryBarrier();return result;}
struct Snapshot {std::array<uint64_t,metric_count> values{};};
inline bool snapshot(Record& r,DWORD pid,uint64_t stamp,Snapshot& result) {
 if(r.magic!=0x4c474e31 || r.schema!=1 || r.size!=sizeof(Record) || r.pid!=pid || r.birth!=stamp)return false;
 for(unsigned attempt=0;attempt<100;++attempt) {
  const auto before=read(r.revision);if(before&1)continue;
  for(unsigned i=0;i<metric_count;++i)result.values[i]=uint64_t(read(r.values[i]));
  if(read(r.revision)==before)return true;
 }return false;
}
class Writer {
 HANDLE mapping_{}; Record* record_{}; SRWLOCK lock_=SRWLOCK_INIT;
 bool pool_seen_[2]{},source_seen_[2]{};
public:
 void initialize() {
  if(record_)return;
  const auto pid=GetCurrentProcessId();const auto stamp=birth(GetCurrentProcess());
  mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Record),name(pid,stamp).c_str());
  if(!mapping_ || GetLastError()==ERROR_ALREADY_EXISTS)throw std::runtime_error("counter mapping collision");
  record_=static_cast<Record*>(MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,sizeof(Record)));
  if(!record_)throw std::runtime_error("counter mapping view");
  record_->schema=1;record_->size=sizeof(Record);record_->pid=pid;record_->birth=stamp;
  MemoryBarrier();record_->magic=0x4c474e31;
 }
 void source(unsigned slot) noexcept {
  if(!record_ || slot>=2)return;AcquireSRWLockExclusive(&lock_);InterlockedIncrement64(&record_->revision);
  InterlockedIncrement64(&record_->values[source_opens]);
  if(source_seen_[slot])InterlockedIncrement64(&record_->values[source_toggles]);source_seen_[slot]=true;
  InterlockedIncrement64(&record_->revision);ReleaseSRWLockExclusive(&lock_);
 }
 void pool(unsigned slot) noexcept {
  if(!record_ || slot>=2)return;AcquireSRWLockExclusive(&lock_);InterlockedIncrement64(&record_->revision);
  InterlockedIncrement64(&record_->values[pool_creations]);
  if(pool_seen_[slot])InterlockedIncrement64(&record_->values[pool_recreations]);pool_seen_[slot]=true;
  InterlockedIncrement64(&record_->revision);ReleaseSRWLockExclusive(&lock_);
 }
 void add(Metric metric) noexcept {
  if(!record_)return;AcquireSRWLockExclusive(&lock_);InterlockedIncrement64(&record_->revision);
  if(metric==runtimes && read(record_->values[runtimes]))InterlockedIncrement64(&record_->values[reconnects]);
  InterlockedIncrement64(&record_->values[metric]);InterlockedIncrement64(&record_->revision);ReleaseSRWLockExclusive(&lock_);
 }
};
// Resident DLL: no resource destruction under loader lock. Memory bounded to one record.
inline Writer& writer() {static auto* value=new Writer;return *value;}
inline void add(Metric metric) noexcept {writer().add(metric);}
inline void start_runtime() {writer().initialize();add(runtimes);}
} // namespace
