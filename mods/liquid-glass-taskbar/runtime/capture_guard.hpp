// Bounded calls into Windows' capture service (2026-12-03). On the development PC the per-user OneCore Capture
// Service (CaptureService_*) stopped answering: CreateCaptureSession never returned, and the taskbar's UI thread waited
// inside it, and every new session froze the taskbar again until the service was restarted. A call that starts,
// stops or closes a capture session now runs on a worker thread, and its caller waits at most k_call_ms. One that does
// not return in time marks the service as not answering for this process: later calls fail at once (k_hung), and a
// session or frame pool that could not be closed is kept, not released, as a release could wait as well. The mark
// lifts by itself when the call that was waited for returns (the service was restarted, or answered late), and what
// was kept is closed then.
// A surface given k_hung keeps its native look and tries again later; that is not a fault (lg_live::hdr_refusal).
//
// Letting go is a call too (2026-12-03, the 24H2 VM with the service suspended): a capture item made for a monitor
// or a window holds a reference in the service, and the release of the item's last reference sends that release
// there and waits. A frame, a session and the item cache each hold the item, so whichever lets go last waits: the
// taskbar's UI thread did, in a frame's Release inside the Rendering event, and the session's teardown never ended.
// Frames and items are therefore let go on one release thread (retire, Retiring), and sessions and pools on their
// close threads (close): the UI thread never makes the last release. A release that takes longer than k_call_ms
// marks the service as not answering, as a call does, until it returns.
#pragma once
#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <windows.graphics.capture.interop.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace lg_capture {
inline constexpr DWORD k_call_ms=2000;   // a session is made and started in 15 to 50 ms when the service answers
inline constexpr HRESULT k_hung=MAKE_HRESULT(SEVERITY_ERROR,FACILITY_ITF,0x4C47);
inline std::atomic<int> hung_calls{0};
inline std::atomic<unsigned> hung_events{0},answered_again{0};
// The service's process ended under this one (RPC server unavailable, call failed, disconnected, died): calls that fail
// so are named "the capture service was restarted" (call, below).
inline std::atomic<unsigned> restarted_events{0};
inline bool restarted_code(HRESULT hr) noexcept {
    return hr==HRESULT(0x800706BA) || hr==HRESULT(0x800706BE) || hr==HRESULT(0x80010108) || hr==HRESULT(0x80010012);
}

// The release thread: jobs run in order, and the objects a job holds are let go on this thread when it ends.
namespace release_detail {
inline std::mutex lock; inline std::condition_variable wake;
inline std::deque<std::function<void()>> jobs;
inline bool started{},marked{};
inline ULONGLONG busy_since{};   // GetTickCount64 when the running job began; 0 when none runs
}
// Runs job on the release thread. Should the job not be queued (no memory), it runs here.
inline void schedule(std::function<void()> job) noexcept;
// Objects whose Close did not return, or was not tried while the service did not answer. They are closed (on the
// release thread) once the service answers again; until then they are held, never released.
inline std::mutex kept_lock; inline std::vector<winrt::Windows::Foundation::IClosable> kept;
template<class T> void keep(T const& value) noexcept {
    try { auto closable=value.template as<winrt::Windows::Foundation::IClosable>(); std::lock_guard hold(kept_lock); kept.push_back(std::move(closable)); }
    catch(...) { struct Held { T value; }; try { (void)new Held{value}; } catch(...) {} }   // held for the process's life
}
// A call or a release that was waited for has returned: when nothing else is waited for, what was kept is closed.
inline void answered() noexcept {
    ++answered_again;
    if(--hung_calls>0) return;
    std::vector<winrt::Windows::Foundation::IClosable> list;
    { std::lock_guard hold(kept_lock); list.swap(kept); }
    if(!list.empty()) schedule([list=std::move(list)]() mutable { for(auto& c:list) { try { c.Close(); } catch(...) {} c=nullptr; } });
}
namespace release_detail {
inline void loop() {
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch(...) {}
    for(;;) {
        std::function<void()> job;
        { std::unique_lock hold(lock); wake.wait(hold,[]{ return !jobs.empty(); });
          job=std::move(jobs.front()); jobs.pop_front(); busy_since=std::max<ULONGLONG>(GetTickCount64(),1); }
        try { job(); } catch(...) {}
        try { job=nullptr; } catch(...) {}   // what the job held is let go here
        bool was_marked;
        { std::lock_guard hold(lock); busy_since=0; was_marked=marked; marked=false; }
        if(was_marked) { OutputDebugStringW(L"LiquidGlass capture service took a release it had kept waiting\n"); answered(); }
    }
}
}
inline void schedule(std::function<void()> job) noexcept {
    try {
        { std::lock_guard hold(release_detail::lock);
          if(!release_detail::started) { std::thread(release_detail::loop).detach(); release_detail::started=true; }
          release_detail::jobs.push_back(std::move(job)); }
        release_detail::wake.notify_one(); return;
    } catch(...) {}
    try { if(job) job(); } catch(...) {}
}
// Whether the release thread has waited in one release for k_call_ms (marks the service as not answering once).
inline bool release_stuck() noexcept {
    std::lock_guard hold(release_detail::lock);
    if(!release_detail::busy_since || GetTickCount64()-release_detail::busy_since<k_call_ms) return false;
    if(!release_detail::marked) { release_detail::marked=true; ++hung_calls; ++hung_events; OutputDebugStringW(L"LiquidGlass capture service did not take a release in 2 s\n"); }
    return true;
}
inline bool hung() noexcept { return hung_calls.load()>0 || release_stuck(); }
// value is let go on the release thread (null afterwards).
template<class T> void retire(T& value) noexcept {
    if(!value) return;
    T held{nullptr}; std::swap(held,value);
    schedule([held=std::move(held)]() mutable { held=nullptr; });
}
// One frame or item, let go on the release thread whichever way its scope ends.
template<class T> class Retiring {
    T value_{nullptr};
public:
    Retiring() noexcept=default;
    explicit Retiring(T value) noexcept : value_(std::move(value)) {}
    Retiring(Retiring const&)=delete; Retiring& operator=(Retiring const&)=delete;
    ~Retiring() { retire(value_); }
    explicit operator bool() const noexcept { return bool(value_); }
    T const* operator->() const noexcept { return &value_; }
    T const& get() const noexcept { return value_; }
    T take() noexcept { T value{nullptr}; std::swap(value,value_); return value; }
    void reset(T value=nullptr) noexcept { retire(value_); value_=std::move(value); }
};

// Runs fn on a worker thread (in the multithreaded apartment) and waits up to k_call_ms. fn owns what it uses
// (copies of the WinRT objects): after a timeout it goes on alone.
template<class F> auto call(wchar_t const* what,F fn) -> std::invoke_result_t<F&> {
    using R=std::invoke_result_t<F&>;
    if(hung()) throw winrt::hresult_error(k_hung,std::wstring(L"the capture service does not answer (")+what+L")");
    struct State { std::mutex m; std::condition_variable cv; bool done{},abandoned{}; std::exception_ptr error;
                   std::conditional_t<std::is_void_v<R>,bool,std::optional<R>> value{}; };
    auto s=std::make_shared<State>();
    std::thread([s,fn=std::move(fn)]() mutable {
        bool apartment=false; try { winrt::init_apartment(winrt::apartment_type::multi_threaded); apartment=true; } catch(...) {}
        try { if constexpr(std::is_void_v<R>) fn(); else s->value.emplace(fn()); } catch(...) { s->error=std::current_exception(); }
        bool abandoned;
        { std::lock_guard hold(s->m); s->done=true; abandoned=s->abandoned; }
        s->cv.notify_all();
        if(abandoned) { OutputDebugStringW(L"LiquidGlass capture service answered a call it had kept waiting\n"); answered(); }
        if(apartment) try { winrt::uninit_apartment(); } catch(...) {}
    }).detach();
    std::unique_lock hold(s->m);
    if(!s->cv.wait_for(hold,std::chrono::milliseconds(k_call_ms),[&]{ return s->done; })) {
        s->abandoned=true; ++hung_calls; ++hung_events;
        OutputDebugStringW(L"LiquidGlass capture service did not answer in 2 s\n");
        throw winrt::hresult_error(k_hung,std::wstring(L"the capture service did not answer in 2 s (")+what+L")");
    }
    if(s->error) {
        // Named for the keeper's log and the panel (0.3.1, S6c): on this PC (23H2) on 2026-12-21, after the hung
        // service's process was ended and Windows started it again, every capture call in that Explorer failed with
        // 0x800706BA until Explorer restarted. On 26H2 the same process recovered by itself.
        try { std::rethrow_exception(s->error); }
        catch(winrt::hresult_error const& e) {
            if(restarted_code(e.code())) { ++restarted_events;
                throw winrt::hresult_error(e.code(),std::wstring(L"the capture service was restarted and this process cannot reach the new one (")+what+L")"); }
            throw;
        }
    }
    if constexpr(!std::is_void_v<R>) return std::move(*s->value);
}

// A capture session made, its cursor left out, and (when the frame request was answered) its frame turned off, in
// one call; started separately (start), as the frame answer may come later.
inline winrt::Windows::Graphics::Capture::GraphicsCaptureSession make_session(
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const& pool,winrt::Windows::Graphics::Capture::GraphicsCaptureItem const& item) {
    return call(L"making a capture session",[pool,item]() { auto s=pool.CreateCaptureSession(item); s.IsCursorCaptureEnabled(false); return s; });
}
inline void start(winrt::Windows::Graphics::Capture::GraphicsCaptureSession const& session) {
    call(L"starting a capture",[session]() { session.StartCapture(); });
}
inline void border_off(winrt::Windows::Graphics::Capture::GraphicsCaptureSession const& session) {
    call(L"turning the capture frame off",[session]() { session.IsBorderRequired(false); });
}
// A capture item for a monitor, made with the time limit (an item for a monitor or a window is made in the service).
// The factory is asked for on the worker thread.
inline winrt::Windows::Graphics::Capture::GraphicsCaptureItem make_monitor_item(HMONITOR monitor) {
    using Item=winrt::Windows::Graphics::Capture::GraphicsCaptureItem;
    return call(L"making a capture item",[monitor]() {
        auto factory=winrt::get_activation_factory<Item,IGraphicsCaptureItemInterop>();
        Item item{nullptr}; winrt::check_hresult(factory->CreateForMonitor(monitor,winrt::guid_of<Item>(),winrt::put_abi(item))); return item; });
}
// Made, cursor off and started at once (the surfaces that take one picture).
inline winrt::Windows::Graphics::Capture::GraphicsCaptureSession make_started(
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const& pool,winrt::Windows::Graphics::Capture::GraphicsCaptureItem const& item) {
    return call(L"making and starting a capture",[pool,item]() { auto s=pool.CreateCaptureSession(item); s.IsCursorCaptureEnabled(false); s.StartCapture(); return s; });
}
// Closed on a worker thread that nobody waits for: a close has no answer that matters, and one that waited (even with
// the time limit) held up a session's teardown past its deadline, so the session was taken for unconfirmed cleanup
// (seen in the VM with the service suspended, 2026-12-03). While the service does not answer the object is kept
// (never released) instead. value is null afterwards.
template<class T> void close(T& value) noexcept {
    if(!value) return;
    T copy=value; value=nullptr;
    if(hung()) { keep(copy); return; }
    try {
        std::thread([copy]() mutable {
            bool apartment=false; try { winrt::init_apartment(winrt::apartment_type::multi_threaded); apartment=true; } catch(...) {}
            try { copy.Close(); } catch(...) {}
            copy=nullptr;
            if(apartment) try { winrt::uninit_apartment(); } catch(...) {}
        }).detach();
    } catch(...) { keep(copy); }
}
template<class T> void close_quietly(T& value) noexcept { try { close(value); } catch(...) { value=nullptr; } }

// A log line when the service stopped or started answering since `seen` (hung_events, answered_again).
inline bool hung_line(unsigned& seen_hung,unsigned& seen_back,wchar_t* row,size_t count) {
    const unsigned h=hung_events.load(),b=answered_again.load();
    if(h!=seen_hung) { seen_hung=h; swprintf_s(row,count,L"the capture service did not answer in 2 s: no capture is made until it answers again (%u in all)",h); return true; }
    if(b!=seen_back) { seen_back=b; swprintf_s(row,count,L"the capture service answered again (%u in all)",b); return true; }
    return false;
}
}
