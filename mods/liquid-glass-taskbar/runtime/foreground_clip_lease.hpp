// Reversible capsule clip on the native foreground (taskbar and tray frames).
// Native hover/pressed highlights are full-height rectangles; without a clip the
// ones at the bar ends (Start, clock, notifications, Show Desktop) spill past the
// rounded glass caps. The clip is a Composition property of the XAML hand-off
// visual only: XAML layout and hit-testing are unchanged, so screen-corner
// targets keep working. A pre-existing foreign clip is never replaced.
#pragma once
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.Foundation.Numerics.h>

class ForegroundClipLease {
    using Element=winrt::Windows::UI::Xaml::UIElement;
    using Preview=winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview;
    Element element_{nullptr};
    winrt::Windows::UI::Composition::Visual visual_{nullptr};
    winrt::Windows::UI::Composition::CompositionGeometricClip clip_{nullptr};
    winrt::Windows::UI::Composition::CompositionRoundedRectangleGeometry geometry_{nullptr};
    bool applied_{},declined_{};
public:
    // Rectangle and radius are in the element's DIP coordinate space.
    ForegroundClipLease(Element const& element,float left,float top,float width,float height,float radius) {
        if (!element || !element.Dispatcher().HasThreadAccess())
            throw winrt::hresult_error(E_INVALIDARG,L"foreground clip UI thread");
        if (!(width>0 && height>0 && radius>=0 && radius*2<=height+0.01F && radius*2<=width+0.01F))
            throw winrt::hresult_error(E_INVALIDARG,L"foreground clip geometry");
        element_=element; visual_=Preview::GetElementVisual(element);
        // Validation and object creation finish before the single mutation.
        auto compositor=visual_.Compositor();
        geometry_=compositor.CreateRoundedRectangleGeometry();
        geometry_.Offset({left,top}); geometry_.Size({width,height}); geometry_.CornerRadius({radius,radius});
        clip_=compositor.CreateGeometricClip(geometry_);
    }
    ForegroundClipLease(ForegroundClipLease const&)=delete;
    ForegroundClipLease& operator=(ForegroundClipLease const&)=delete;
    // Returns false (and leaves native state untouched) when a foreign clip exists.
    bool apply() {
        if (applied_ || declined_) throw winrt::hresult_error(E_UNEXPECTED,L"foreground clip already used");
        if (!element_.Dispatcher().HasThreadAccess() || Preview::GetElementVisual(element_)!=visual_)
            throw winrt::hresult_error(E_FAIL,L"foreground changed before clip");
        if (visual_.Clip()) { declined_=true; return false; }
        visual_.Clip(clip_); applied_=true;
        if (visual_.Clip()!=clip_) { restore(); throw winrt::hresult_error(E_FAIL,L"foreground clip failed"); }
        return true;
    }
    // Moves our own geometry (same clip object, so intact() still holds).
    void update(float left,float top,float width,float height,float radius) {
        if (!(width>0 && height>0 && radius>=0 && radius*2<=height+0.01F && radius*2<=width+0.01F))
            throw winrt::hresult_error(E_INVALIDARG,L"foreground clip geometry");
        geometry_.Offset({left,top}); geometry_.Size({width,height}); geometry_.CornerRadius({radius,radius});
    }
    bool applied() const noexcept { return applied_; }
    bool declined() const noexcept { return declined_; }
    // Holds when not applied (declined or not yet started); otherwise the clip must remain ours.
    bool intact() const {
        if (!applied_) return true;
        return Preview::GetElementVisual(element_)==visual_ && visual_.Clip()==clip_;
    }
    bool restore() noexcept {
        if (!applied_) return true;
        try {
            if (!element_.Dispatcher().HasThreadAccess()) return false;
            // Remove only our own clip; a replaced clip belongs to someone else.
            if (visual_.Clip()==clip_) visual_.Clip(nullptr);
            if (visual_.Clip()==clip_) return false;
            applied_=false;
        } catch (...) { return false; }
        try { clip_.Close(); geometry_.Close(); } catch (...) {}
        clip_=nullptr; geometry_=nullptr;
        return true;
    }
    ~ForegroundClipLease() { restore(); }
};
