// Original public-API identity resolver. No geometry/thread/order guessing.
#pragma once
#include <windows.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <crtdbg.h>
#undef GetCurrentTime
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <vector>
#include <mutex>
#include <algorithm>
#include <cstdint>

namespace lg_xaml_identity {
using Source=winrt::Windows::UI::Xaml::Hosting::DesktopWindowXamlSource;
struct Host { HWND child{},top{}; explicit operator bool() const { return child && top; } };
inline Host resolve(winrt::Windows::UI::Xaml::UIElement const& element,
                    std::vector<Source> const& sources) noexcept {
    try {
        if(!element || !element.Dispatcher().HasThreadAccess() || sources.empty() || sources.size()>8) return {};
        const auto root=element.XamlRoot(); if(!root) return {};
        const auto identity=root.as<::IUnknown>();
        unsigned matches{}; Host found;
        for(auto const& source:sources) {
            if(!source) return {}; // An unknown candidate cannot establish uniqueness.
            const auto content=source.Content(); if(!content) continue;
            const auto candidate=content.XamlRoot();
            if(!candidate || candidate.as<::IUnknown>().get()!=identity.get()) continue;
            if(++matches!=1) return {};
            auto native=source.try_as<IDesktopWindowXamlSourceNative>();
            if(!native || FAILED(native->get_WindowHandle(&found.child)) || !IsWindow(found.child)) return {};
            found.top=GetAncestor(found.child,GA_ROOT);
            DWORD child_pid{},host_pid{};
            const auto child_thread=GetWindowThreadProcessId(found.child,&child_pid);
            const auto host_thread=GetWindowThreadProcessId(found.top,&host_pid);
            if(!found.top || found.child==found.top || !IsChild(found.top,found.child)
                || child_pid!=GetCurrentProcessId() || host_pid!=child_pid
                || child_thread!=GetCurrentThreadId() || host_thread!=child_thread) return {};
        }
        return matches==1 ? found : Host{};
    } catch(...) { return {}; } // Closed, wrong-thread and failed-QI sources stay unbound.
}
// Diagnostics callback threads may differ. Keep only weak references and take a
// bounded snapshot for the root's current UI thread before accessing XAML.
class Sources {
    struct Entry { uint64_t handle; DWORD thread; winrt::weak_ref<Source> source; };
    std::mutex mutex_;
    std::vector<Entry> entries_;
    bool complete_{true};
public:
    bool observe(uint64_t handle,Source const& source) noexcept {
        try {
            std::lock_guard lock(mutex_);
            std::erase_if(entries_,[&](auto const& e){return e.handle==handle;});
            if(!handle || !source || entries_.size()>=8) { complete_=false; return false; }
            entries_.push_back({handle,GetCurrentThreadId(),winrt::make_weak(source)}); return complete_;
        } catch(...) { std::lock_guard lock(mutex_); complete_=false; return false; }
    }
    void remove(uint64_t handle) {
        std::lock_guard lock(mutex_);
        std::erase_if(entries_,[&](auto const& e){return e.handle==handle;});
    }
    Host find(winrt::Windows::UI::Xaml::UIElement const& element) noexcept {
        try {
            std::vector<Source> candidates;
            { std::lock_guard lock(mutex_); if(!complete_) return {};
                for(auto const& e:entries_) if(e.thread==GetCurrentThreadId()) candidates.push_back(e.source.get()); }
            return resolve(element,candidates);
        } catch(...) { return {}; }
    }
};
}
