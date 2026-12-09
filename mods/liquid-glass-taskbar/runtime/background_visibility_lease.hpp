// Original reversible lease. Does not remove XAML nodes or alter bindings.
#pragma once
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Core.h>
#include <vector>
#include "own_vector_ledger.hpp"

class BackgroundVisibilityLease {
    using Element=winrt::Windows::UI::Xaml::UIElement;
    using Preview=winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview;
    struct Entry {
        Element element{nullptr};
        winrt::Windows::UI::Composition::Visual visual{nullptr};
        bool original{},pending{};
    };
    lg_own_vector::Vector<Entry,lg_own_vector::Tag::background_lease> entries_;
    bool started_{};
public:
    explicit BackgroundVisibilityLease(std::vector<Element> const& elements) {
        if (elements.empty()) throw winrt::hresult_error(E_INVALIDARG,L"empty background lease");
        // Finish all validation/snapshots before the first mutation.
        for (auto const& element:elements) {
            if (!element || !element.Dispatcher().HasThreadAccess())
                throw winrt::hresult_error(E_INVALIDARG,L"background lease UI thread");
            auto visual=Preview::GetElementVisual(element);
            for (auto const& entry:entries_) if (entry.visual==visual)
                throw winrt::hresult_error(E_INVALIDARG,L"duplicate background visual");
            entries_.push_back({element,visual,visual.IsVisible(),false});
        }
    }
    BackgroundVisibilityLease(BackgroundVisibilityLease const&)=delete;
    BackgroundVisibilityLease& operator=(BackgroundVisibilityLease const&)=delete;
    // The callback is an owned-test fault seam; native callers use the default.
    template<class AfterWrite=void(*)(size_t)>
    void suppress(AfterWrite after_write=+[](size_t){}) {
        if (started_) throw winrt::hresult_error(E_UNEXPECTED,L"background lease already used");
        started_=true;
        try {
            for (size_t i=0;i<entries_.size();++i) {
                auto& entry=entries_[i];
                if (!entry.element.Dispatcher().HasThreadAccess() || Preview::GetElementVisual(entry.element)!=entry.visual
                    || entry.visual.IsVisible()!=entry.original)
                    throw winrt::hresult_error(E_FAIL,L"background changed before activation");
                entry.pending=true;
                entry.visual.IsVisible(false);
                if (entry.visual.IsVisible()) throw winrt::hresult_error(E_FAIL,L"background suppression failed");
                after_write(i);
            }
        } catch (...) { restore(); throw; }
    }
    bool suppressed() const {
        if (!started_) return false;
        for (auto const& entry:entries_) if (!entry.pending || Preview::GetElementVisual(entry.element)!=entry.visual
            || entry.visual.IsVisible()) return false;
        return true;
    }
    bool restore() noexcept {
        bool ok=true;
        // Independent reverse rollback: one error cannot skip the other visual.
        for (auto i=entries_.rbegin();i!=entries_.rend();++i) if (i->pending) {
            try {
                if (!i->element.Dispatcher().HasThreadAccess()) { ok=false; continue; }
                i->visual.IsVisible(i->original);
                if (i->visual.IsVisible()!=i->original) { ok=false; continue; }
                i->pending=false;
            } catch (...) { ok=false; }
        }
        return ok;
    }
    ~BackgroundVisibilityLease() { restore(); }
};
