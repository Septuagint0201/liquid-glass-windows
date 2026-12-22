// Versioned, bounded local-session control channel; no pointers or pixel data.
#pragma once
#include <windows.h>
#include <string>
#include <stdexcept>
#include <cstdint>
#include "timing_summary.hpp"
#include "frame_rate_policy.hpp"
#include "schedule_diagnostics.hpp"
#include "credit_profile.hpp"
#include "glass_style.hpp"
#include <type_traits>

namespace lg_runtime {
inline constexpr unsigned profile_stride=timing_metric_count*8+16;
inline constexpr unsigned timing_words=1+2*profile_stride;
inline constexpr unsigned profile_words=timing_words+(high_refresh ? dispatch_names.size()+2*schedule_names.size() : 0)
    +(native_credit ? 2*credit_profile_names.size() : 0);
inline constexpr CLSID runtime_clsid{0x3ad97582,0x0e5b,0x4a18,{0xa2,0x21,0x67,0x3f,0x92,0x1c,0x44,0x09}};
// Experiment (LG_RUNTIME_LOCATOR): short-lived second connection that looks for flyout islands.
inline constexpr CLSID locator_clsid{0x3ad97582,0x0e5b,0x4a18,{0xa2,0x21,0x67,0x3f,0x92,0x1c,0x44,0x0a}};
inline uint64_t process_start(HANDLE process) {
    FILETIME start{},exit{},kernel{},user{};
    if(!GetProcessTimes(process,&start,&exit,&kernel,&user)) return 0;
    return (uint64_t(start.dwHighDateTime)<<32)|start.dwLowDateTime;
}
struct alignas(8) ChannelData {
    DWORD magic{},version{},owner{},target{};
    uint64_t owner_start{},target_start{};
    alignas(8) volatile LONG64 heartbeat{},revision{},retry{};
    volatile LONG enabled{},consent{},fps{30},stop{};
    volatile LONG state{},ready{},cleanup{},unsubscribed{},error{},presents{},connections{},advises{},debug_issues{};
    volatile LONG foreign_consumer{},abandoned{};
    volatile LONG slot_state[2]{},slot_presents[2]{};
    alignas(8) volatile LONG64 profile_revision{};
    alignas(8) volatile LONG64 profile[profile_words]{};
    // Surface faults the controller recovered from by retiring a slot (cumulative).
    volatile LONG faults{};
    wchar_t first_fault[160]{};
    volatile LONG relayouts{}; // layout/DPI rebuilds (cumulative)
    // Glass style (channel 11): seqlock revision, odd while a writer is copying.
    alignas(8) volatile LONG64 style_revision{};
    lg_style::GlassStyle style{};
    // Glass snapshot on request: the command raises request, the runtime writes
    // %TEMP%\LiquidGlass-snapshot-<request>.bmp and sets done to the request it served.
    volatile LONG snapshot_request{},snapshot_done{};
    // Channel 12: the TAP released its diagnostics references after every taskbar bound
    // (docs/memory-retention-mechanism-2026-11-07.md); after that it cannot rebind, so a removed
    // root or a changed taskbar set ends the session with rebind_required for the host.
    volatile LONG diagnostics_released{},rebind_required{};
    // Test hook (`--command S rebind-test`): after the release, treat the next topology check as
    // a lost root, so the end-and-relaunch path can be exercised without a display change.
    volatile LONG rebind_test{};
    // Channel 13: quality profile as requested and as in force, the frame cap in force, and
    // whether the machine is on battery (docs/m2-quality-and-always-on-2026-11-17.md).
    volatile LONG quality_requested{},quality_active{},fps_active{},on_battery{};
    // Cost of the runtime's own work on the taskbar's UI thread: number of ticks, thread cycles
    // spent inside them, and the cycle counter's rate, so that cycles / rate is CPU seconds.
    // Not included: Task View's thread, capture callbacks, and GPU time.
    alignas(8) volatile LONG64 tick_count{},tick_cycles{},cycles_per_second{};
    // Added 2026-11-17 without a new channel number (13 was a day old and unreleased): granted
    // frames skipped as unchanged, and dispatch callbacks held back by the tick gate.
    volatile LONG idle_skips{},ticks_held{};
    // Timer ticks on Task View's own UI thread and the thread cycles spent in them (same rate).
    alignas(8) volatile LONG64 taskview_ticks{},taskview_cycles{};
    // Added 2026-11-19, same channel number: times the taskbar thread's dispatch was revived after
    // a stall, and a test hook (`--command S stall-test`) that stops it to exercise the revive.
    volatile LONG dispatch_revives{},stall_test{};
    // Channel 14 (2026-11-20, the style gained a backdrop key): the backdrop as requested
    // (lg_style::Backdrop), whether the surfaces use the still one, whether the taskbar's display
    // is on a virtual adapter, and the taskbar's in-place switches this session.
    volatile LONG backdrop_requested{},backdrop_still{},display_virtual{},backdrop_swaps{};
    // Added 2026-11-21, same channel number (the shell glass host maps this struct from the same
    // header): the still picture taken again. The runtime does it after every unlock of the
    // session; `--command S backdrop-refresh` raises the request for a test. Retakes are counted
    // per session, and unlocks seen since the session started.
    volatile LONG still_refresh_request{},still_retakes{},unlocks_seen{};
    // Channel 15 (2026-11-21, the style gained backdrop_recording): the other reasons backdrop auto
    // takes the still backdrop, as last read (every 2 s): a remote desktop session or remote
    // control, and a screen capture by another application (counted only with backdrop_recording).
    volatile LONG remote_session{},screen_capture{};
    // Same channel (2026-11-22): a full-screen window in front on the taskbar's monitor; the
    // surfaces then use the still backdrop whatever is requested (a game's G-Sync).
    volatile LONG fullscreen_app{};
    // Same channel (2026-11-24, M5 S5; appended, so a shell glass host built before maps the part
    // it knows): the Explorer surfaces' switches (lg_surfaces bits set: off), written by the
    // controller from the saved file and by `--command S surfaces`; and per family, from the
    // runtime, whether its modules were refused and whether it stopped at its fault limit.
    volatile LONG surfaces_off{},surfaces_refused{},surfaces_faulted{};
    // Same channel (2026-11-29, M6 S4b; appended): families switched to their fake mode (lg_surfaces
    // bits, only fake_capable ones): explorer_windows=fake gives the chrome's fills way and draws no
    // plane, so DWM's fake glass (the DWM adapter's mode=fake) shows under the chrome.
    volatile LONG surfaces_fake{};
    // Same channel (2026-12-04; appended): a hang of the taskbar's thread. The runtime's watch writes how long the
    // taskbar thread's dispatch has been stalled (0 while it is not); at 5 s the host saves one minidump of Explorer
    // from outside it (session_host.cpp). `--command S hang-dump-test` raises the request for a test; the host
    // writes the dump's path, or why there is none, and counts the request done.
    volatile LONG dispatch_stall_ms{},hang_dump_request{},hang_dump_done{};
    wchar_t hang_dump_result[260]{};
    // Same channel (2026-12-20, 0.3.1; appended): the module inventory watch (inventory_watch.hpp). Readings that could
    // not be completed (Windows short of memory), the longest run of them in ms, and why the session ended for a
    // foreign tool (lg_runtime::ForeignReason: 1 a tool's module found, 2 no readable inventory for 30 s, 3 the
    // diagnostics site detached by someone else).
    volatile LONG inventory_unknown_reads{},inventory_unknown_longest_ms{},foreign_reason{};
};
static_assert(std::is_trivially_copyable_v<lg_style::GlassStyle>);
struct Command { uint64_t revision{},retry{}; bool enabled{},consent{},stop{}; unsigned fps{}; };
inline LONG64 read64(volatile LONG64& value) { return InterlockedCompareExchange64(&value,0,0); }
inline LONG read32(volatile LONG& value) { return InterlockedCompareExchange(&value,0,0); }
class Channel {
    HANDLE mapping_{},mutex_{},owner_{};
    ChannelData* data_{};
public:
    static std::wstring name(std::wstring const& id) {
        if(id.size()!=36) throw std::runtime_error("invalid session id");
        for(size_t i=0;i<id.size();++i) {
            const bool dash=i==8 || i==13 || i==18 || i==23;
            if(dash ? id[i]!=L'-' : !((id[i]>=L'0'&&id[i]<=L'9')||(id[i]>=L'a'&&id[i]<=L'f')||(id[i]>=L'A'&&id[i]<=L'F')))
                throw std::runtime_error("invalid session id");
        }
        return L"Local\\LiquidGlass.Runtime."+id;
    }
    Channel(std::wstring const& id,bool create,DWORD target=0):mapping_(nullptr) {
        try {
            const auto key=name(id);
            if(create) { mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(ChannelData),key.c_str());
                if(!mapping_ || GetLastError()==ERROR_ALREADY_EXISTS) throw std::runtime_error("session already exists or inaccessible"); }
            else mapping_=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,key.c_str());
            if(!mapping_) throw std::runtime_error("session not found");
            data_=static_cast<ChannelData*>(MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,sizeof(ChannelData)));
            if(!data_) throw std::runtime_error("session mapping failed");
            mutex_=CreateMutexW(nullptr,FALSE,(key+L".commands").c_str()); if(!mutex_) throw std::runtime_error("command mutex failed");
            if(create) {
                HANDLE host=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,target);
                if(!host) throw std::runtime_error("target identity inaccessible");
                const auto start=process_start(host); CloseHandle(host);
                if(!start) throw std::runtime_error("target identity invalid");
                data_->version=channel_version; data_->owner=GetCurrentProcessId(); data_->target=target;
                data_->owner_start=process_start(GetCurrentProcess()); data_->target_start=start;
                data_->fps=30; InterlockedExchange64(&data_->heartbeat,GetTickCount64());
                MemoryBarrier(); data_->magic=0x4c475331;
            }
            if(data_->magic!=0x4c475331 || data_->version!=channel_version) throw std::runtime_error("session version mismatch");
            owner_=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,data_->owner);
            if(!owner_ || process_start(owner_)!=data_->owner_start) throw std::runtime_error("session owner identity mismatch");
        } catch(...) { close(); throw; }
    }
    Channel(Channel const&)=delete;
    ChannelData& data() { return *data_; }
    bool owner_alive() const {
        const auto stamp=read64(data_->heartbeat); const auto now=GetTickCount64();
        return WaitForSingleObject(owner_,0)==WAIT_TIMEOUT && stamp>0 && uint64_t(stamp)<=now && now-uint64_t(stamp)<=2000;
    }
    bool target_matches() const { return data_->target==GetCurrentProcessId() && data_->target_start==process_start(GetCurrentProcess()); }
    void heartbeat() { if(data_->owner!=GetCurrentProcessId()) throw std::runtime_error("not session owner"); InterlockedExchange64(&data_->heartbeat,GetTickCount64()); }
    bool read(Command& result) {
        const auto before=read64(data_->revision); if(before<=0 || (before&1)) return false;
        result={uint64_t(before),uint64_t(read64(data_->retry)),read32(data_->enabled)!=0,read32(data_->consent)!=0,read32(data_->stop)!=0,unsigned(read32(data_->fps))};
        return read64(data_->revision)==before;
    }
    void write(bool enabled,bool consent,unsigned fps,bool retry,bool stop) {
        if(!frame_rate_allowed(fps)) throw std::runtime_error("fps not supported by this runtime build");
        const auto acquired=WaitForSingleObject(mutex_,1000);
        if(acquired==WAIT_ABANDONED) { ReleaseMutex(mutex_); throw std::runtime_error("abandoned command transaction"); }
        if(acquired!=WAIT_OBJECT_0) throw std::runtime_error("command writer busy");
        const auto revision=read64(data_->revision);
        if((revision&1) || revision<0 || revision>0x7ffffffffffffffbLL || read32(data_->stop)) {
            ReleaseMutex(mutex_); throw std::runtime_error("closed or incomplete command transaction");
        }
        InterlockedExchange64(&data_->revision,revision+1);
        InterlockedExchange(&data_->enabled,enabled); InterlockedExchange(&data_->consent,consent);
        InterlockedExchange(&data_->fps,fps); if(retry) InterlockedIncrement64(&data_->retry);
        if(stop) InterlockedExchange(&data_->stop,1);
        InterlockedExchange64(&data_->revision,revision+2); ReleaseMutex(mutex_);
    }
    // Style: the controller or a command client writes; the runtime polls.
    bool read_style(lg_style::GlassStyle& result,uint64_t& revision) {
        const auto before=read64(data_->style_revision); if(before<=0 || (before&1)) return false;
        MemoryBarrier(); lg_style::GlassStyle copy; memcpy(&copy,const_cast<lg_style::GlassStyle const*>(&data_->style),sizeof(copy)); MemoryBarrier();
        if(read64(data_->style_revision)!=before) return false;
        result=lg_style::normalize(copy); revision=uint64_t(before); return true;
    }
    lg_style::GlassStyle current_style() {
        lg_style::GlassStyle style; uint64_t revision{};
        for(int i=0;i<100;++i) { if(read_style(style,revision)) return style; if(read64(data_->style_revision)<=0) break; Sleep(1); }
        return lg_style::GlassStyle{};
    }
    void write_style(lg_style::GlassStyle style) {
        style=lg_style::normalize(style);
        const auto acquired=WaitForSingleObject(mutex_,1000);
        if(acquired==WAIT_ABANDONED) { ReleaseMutex(mutex_); throw std::runtime_error("abandoned style transaction"); }
        if(acquired!=WAIT_OBJECT_0) throw std::runtime_error("style writer busy");
        const auto revision=read64(data_->style_revision);
        if((revision&1) || revision<0 || revision>0x7ffffffffffffffbLL) { ReleaseMutex(mutex_); throw std::runtime_error("incomplete style transaction"); }
        InterlockedExchange64(&data_->style_revision,revision+1); MemoryBarrier();
        memcpy(const_cast<lg_style::GlassStyle*>(&data_->style),&style,sizeof(style)); MemoryBarrier();
        InterlockedExchange64(&data_->style_revision,revision+2); ReleaseMutex(mutex_);
    }
    void close() noexcept { if(data_) UnmapViewOfFile(data_); if(mapping_) CloseHandle(mapping_); if(mutex_) CloseHandle(mutex_); if(owner_) CloseHandle(owner_); data_=nullptr; mapping_=mutex_=owner_=nullptr; }
    ~Channel() { close(); }
};
}
