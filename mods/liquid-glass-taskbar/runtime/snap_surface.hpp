// M5 S3 (docs/m5-s3-snap-2026-11-23.md): glass behind Snap layouts (Win+Z, or a maximize button's
// hover). Snap layouts has a thread of its own in Explorer, made at its first showing and kept;
// at every opening it makes an island window (the picker) and over it a windowed popup holding a
// FlyoutPresenter, whose content's Border #SnapPickerBorder draws the acrylic:
//   FlyoutPresenter > Border > ScrollViewer #ScrollViewer > Border #Root > Grid (the plane goes here)
//     > ScrollContentPresenter > ContentPresenter > Border #SnapPickerBorder (the card) > the layouts
// The thread is reached once per Explorer process by one locator connection, made on the
// taskbar's thread when Snap layouts has been shown 400 ms and no desktop switch was seen for 3 s
// (that opening stays native). The flyout sets a style of its own on its presenter, so on the
// thread an implicit style for Border (based on the thread's own, if it has one, as the Win+X
// menu's) sets an attached property of ours on each new Border, whose change callback hides
// #SnapPickerBorder there before anything of it is drawn and leaves every other Border alone; once
// loaded, in its presenter's window and shown, it gets the Win+X menu's surface (lg_menu::Surface,
// card by name) and shows again with the first glass frame. Without glass 400 ms after it was
// loaded it shows native.
#pragma once
#include "menu_surface.hpp"

namespace lg_snap {
namespace UI=winrt::Windows::UI;
using Border=UI::Xaml::Controls::Border; using Grid=UI::Xaml::Controls::Grid; using Control=UI::Xaml::Controls::Control;
inline constexpr wchar_t island_class[]=L"XamlExplorerHostIslandWindow";
inline std::atomic<bool> allowed{}; inline std::atomic<DWORD> thread{}; inline std::atomic<unsigned> faults{},summaries{};
inline void note(std::wstring const& what) noexcept { lg_menu::note(what); }
inline void detail(std::wstring const& what) noexcept { lg_menu::detail(what); }
inline void fault(wchar_t const* where) noexcept {
    if(lg_live::hdr_refusal()) { wchar_t row[260]{}; lg_live::quiet_text(row,std::size(row),where); note(row); return; }
    ++faults; wchar_t row[260]{};
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"fault %s: 0x%08X %s",where,unsigned(e.code()),e.message().c_str()); }
    catch(std::exception const& e) { swprintf_s(row,L"fault %s: %S",where,e.what()); } catch(...) { swprintf_s(row,L"fault %s: not an hresult",where); }
    note(row);
}
inline bool up(HWND w) { if(!IsWindowVisible(w)) return false; DWORD cloaked{}; return !(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked); }

// On Snap layouts' thread, for the thread's life (the DLL stays in Explorer; a new session uses it
// again): the style hook, the caught presenters, their surfaces, one device for them all.
class Host final {
    struct Entry {
        winrt::weak_ref<Border> card; winrt::weak_ref<Control> presenter; bool hidden{}; lg_menu::Kept opacity; // hidden: the card's Opacity property at 0
        bool loaded{},gave_up{},waited_chrome{}; double loaded_at{},left_at{};
        std::unique_ptr<lg_menu::Surface> surface; unsigned restarts{},presents{},ordinal{}; double glass_ms{-1}; wchar_t const* native_why{}; bool summarized{true};
    };
    std::vector<std::unique_ptr<Entry>> entries_;
    lg_live::w::D3D11Device device_; std::unique_ptr<lg_runtime::CaptureItemCache> cache_; ULONGLONG idle_since_{}; bool resources_{};
    bool hooked_{},hook_failed_{}; UI::Xaml::Style ours_{nullptr},replaced_{nullptr};
    UI::Xaml::DispatcherTimer timer_{nullptr}; unsigned interval_{}; unsigned openings_{},refusals_{};
    lg_style::GlassStyle style_{}; uint64_t generation_{}; lg_runtime::Settings settings_{};
    static inline thread_local Host* self_{};
    // The picker (the island's root, a UserControl made anew at each opening) takes an implicit
    // style; the flyout's presenter and its card do not (each has a style of its own), nor does
    // the card come again (a new one at each opening, 2026-11-23). The picker's type is read from
    // the card the locator found.
    UI::Xaml::Interop::TypeName picker_type_{};
    UI::Xaml::Interop::TypeName type() const { return picker_type_; }
    static UI::Xaml::DependencyProperty const& property() {
        static const UI::Xaml::DependencyProperty p=UI::Xaml::DependencyProperty::RegisterAttached(L"LiquidGlassSnapPicker",UI::Xaml::Interop::TypeName{L"Boolean",UI::Xaml::Interop::TypeKind::Primitive},
            UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.Grid",UI::Xaml::Interop::TypeKind::Metadata},
            UI::Xaml::PropertyMetadata(nullptr,UI::Xaml::PropertyChangedCallback([](UI::Xaml::DependencyObject const& object,UI::Xaml::DependencyPropertyChangedEventArgs const&) { try { if(self_) self_->caught(object); } catch(...) {} })));
        return p;
    }
    void refresh() { std::lock_guard lock(lg_runtime::SwitcherHost::shared.mutex); auto const& s=lg_runtime::SwitcherHost::shared; style_=s.style; generation_=s.generation; settings_=s.settings; }
    bool on() const { return allowed && faults<5 && settings_.enabled && settings_.capture_consent && settings_.valid(); }
    Entry* find(Border const& card) { for(auto& e:entries_) if(e->card.get()==card) return e.get(); return nullptr; }
    // Hidden by the card's Opacity property (the presenter's own parts are transparent), never by
    // its composition visual: a windowed popup whose content was hidden that way while it opened
    // took no pointer input for that opening (the Win+X menu, 2026-11-23).
    static void hide(Entry& e,Border const& card) { if(e.hidden) return; try { e.opacity=lg_menu::Kept::of(card,UI::Xaml::UIElement::OpacityProperty()); card.Opacity(0); e.hidden=true; } catch(...) {} }
    static void reveal(Entry& e) noexcept { if(!e.hidden) return; e.opacity.give_back(); e.opacity={}; e.hidden=false; }
    void set_interval(unsigned ms) {
        if(!timer_ || interval_==ms) return;
        try { timer_.Stop(); timer_.Interval(std::chrono::milliseconds(ms)); timer_.Start(); interval_=ms; } catch(...) {}
    }
    // The card's presenter: the FlyoutPresenter above it.
    static Control presenter_of(UI::Xaml::DependencyObject at) {
        for(int i=0;i<16 && at;++i,at=UI::Xaml::Media::VisualTreeHelper::GetParent(at))
            if(auto c=at.try_as<Control>(); c && std::wstring_view(winrt::get_class_name(c)).ends_with(L"FlyoutPresenter")) return c;
        return nullptr;
    }
    // As the Win+X menu's: closed cards may stay alive, so the one closed longest goes first.
    bool make_room() {
        entries_.erase(std::remove_if(entries_.begin(),entries_.end(),[](auto const& e){ return !e->card.get() && !e->surface; }),entries_.end());
        if(entries_.size()<8) return true;
        const double now=lg_flyout::qms(); auto oldest=entries_.end();
        for(auto it=entries_.begin();it!=entries_.end();++it) { auto const& e=**it;
            if(e.loaded || e.surface || now-e.left_at<1000) continue;
            if(auto c=e.card.get(); c && c.IsLoaded()) continue;
            if(oldest==entries_.end() || e.left_at<(*oldest)->left_at) oldest=it; }
        if(oldest==entries_.end()) { if(refusals_<12) { ++refusals_; note(L"not caught: 8 cards held, none closed"); } return false; }
        reveal(**oldest); entries_.erase(oldest); return true;
    }
    // The card in a presenter: the Border #SnapPickerBorder in its content.
    static Border card_in(UI::Xaml::DependencyObject const& at,int depth=0) {
        if(!at || depth>14) return nullptr;
        if(auto b=at.try_as<Border>(); b && b.Name()==L"SnapPickerBorder") return b;
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        for(int i=0;i<count;++i) if(auto found=card_in(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),depth+1)) return found;
        return nullptr;
    }
    double picker_at_{};
    // The style's property callback, inside XAML's making of a picker: its flyout, attached to it
    // when it is made, is followed; at Opening, before anything of it is drawn, its content's card
    // is hidden and followed. A picker already loaded (the opening shown when the thread was
    // reached: the style reaches it as it goes in) is left native.
    void caught(UI::Xaml::DependencyObject const& object) {
        auto picker=object.try_as<UI::Xaml::FrameworkElement>(); if(!picker || picker.IsLoaded()) return;
        picker_at_=lg_flyout::qms();
        try { if(auto flyout=UI::Xaml::Controls::Primitives::FlyoutBase::GetAttachedFlyout(picker).try_as<UI::Xaml::Controls::Flyout>()) {
            auto weak=winrt::make_weak(flyout);
            flyout.Opening([weak](auto const&,auto const&) { try { if(!self_) return; if(auto f=weak.get()) self_->opening(f); } catch(...) { fault(L"opening"); } }); }
            else note(L"a picker without its flyout: native"); } catch(...) { fault(L"flyout"); }
    }
    unsigned opening_logs_{};
    void opening(UI::Xaml::Controls::Flyout const& flyout) {
        auto content=flyout.Content().try_as<UI::Xaml::FrameworkElement>();
        Border card=content ? content.try_as<Border>() : nullptr; if(card && card.Name()!=L"SnapPickerBorder") card=nullptr;
        if(!card && content) card=card_in(content);
        if(opening_logs_<1) { ++opening_logs_; std::wstring what=content ? std::wstring(winrt::get_class_name(content))+L"#"+std::wstring(content.Name()) : L"none";
            note(L"flyout opening: content "+what+(card ? L", card found" : L", no card")+L", loaded="+std::to_wstring(int(content && content.IsLoaded()))); }
        if(!card) return;
        Entry* e=find(card); if(!e) { track(card,true); e=find(card); if(!e) return; }
        if(allowed) hide(*e,card);
        if(!e->loaded && card.IsLoaded()) begin(*e,card);
    }
    // A card followed from now on (one per opening): hidden again at Loaded, its glass made there,
    // and everything given back at Unloaded.
    void track(Border const& card,bool hide_now) {
        if(!make_room()) return;
        auto e=std::make_unique<Entry>(); e->card=winrt::make_weak(card); e->left_at=lg_flyout::qms();
        if(hide_now && allowed) hide(*e,card);
        auto weak=winrt::make_weak(card);
        card.Loaded([weak](auto const&,auto const&) { try { if(!self_) return; auto c=weak.get(); if(!c) return; if(auto* x=self_->find(c)) self_->begin(*x,c); } catch(...) {} });
        card.Unloaded([weak](auto const&,auto const&) { try { if(!self_) return; auto c=weak.get(); if(!c) return; if(auto* x=self_->find(c)) { self_->finish(*x,L"unloaded"); x->loaded=false; x->left_at=lg_flyout::qms(); self_->summarize(*x); } } catch(...) {} });
        entries_.push_back(std::move(e));
    }
    void begin(Entry& e,Border const& card) {
        auto presenter=presenter_of(card);
        if(!presenter) { reveal(e); e.gave_up=true; e.loaded=true; e.summarized=true; e.ordinal=0; note(L"a card without a presenter: native"); return; }
        e.presenter=winrt::make_weak(presenter);
        if(allowed) hide(e,card);
        e.loaded=true; e.loaded_at=lg_flyout::qms(); e.gave_up=false; e.waited_chrome=false; e.restarts=0; e.presents=0; e.glass_ms=-1; e.native_why=nullptr; e.summarized=false;
        if(allowed) lg_flyout::chrome_hold::hold();   // File Explorer windows' chrome glass still, their windows back in captures
        e.ordinal=++openings_; lg_menu::quiet=e.ordinal>12;
        if(e.ordinal<=3) { const bool own=presenter.ReadLocalValue(UI::Xaml::FrameworkElement::StyleProperty())!=UI::Xaml::DependencyProperty::UnsetValue();
            wchar_t text[200]{}; swprintf_s(text,L"card caught %.1f ms after its picker was made, its presenter %s",lg_flyout::qms()-picker_at_,own ? L"has a style of its own" : L"has no style set on it"); detail(text); }
        set_interval(lg_runtime::dispatch_interval_ms); // ticks at the display's rate while it is open
    }
    void finish(Entry& e,wchar_t const* why) noexcept {
        if(e.surface) { const unsigned p=e.surface->presents; e.presents+=p; (void)e.surface->close(); e.surface.reset();
            wchar_t text[120]{}; swprintf_s(text,L"surface closed (%s) presents=%u",why,p); detail(text); }
        reveal(e);
        if(!any_surface()) idle_since_=GetTickCount64();
    }
    void summarize(Entry& e) noexcept {
        if(e.summarized || !e.ordinal) return; e.summarized=true;
        if(summaries>=3000) return; ++summaries;
        try { wchar_t text[200]{};
            if(e.glass_ms>=0) swprintf_s(text,L"snap layouts opening %u: glass %.1f ms after it was loaded, presents %u, rebuilds %u\n",e.ordinal,e.glass_ms,e.presents,e.restarts);
            else swprintf_s(text,L"snap layouts opening %u: native (%s), presents %u\n",e.ordinal,e.native_why ? e.native_why : L"no glass",e.presents);
            lg_flyout::log(text); } catch(...) {}
    }
    bool any_surface() const { for(auto const& e:entries_) if(e->surface) return true; return false; }
    bool any_open() const { for(auto const& e:entries_) if(e->loaded && !e->gave_up) return true; return any_surface(); }
    void place_hook() {
        if(hooked_ || hook_failed_) return;
        try {
            auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(type());
            const bool own=resources.HasKey(key);
            UI::Xaml::Style base{nullptr}; try { base=resources.Lookup(key).try_as<UI::Xaml::Style>(); } catch(...) {}
            if(own && !base) { hook_failed_=true; note(L"style not placed: the type's resource here is not a style"); return; }
            UI::Xaml::Style style(type());
            if(base) style.BasedOn(base);
            style.Setters().Append(UI::Xaml::Setter(property(),winrt::box_value(true)));
            resources.Insert(key,style); ours_=style; replaced_=own ? base : nullptr; hooked_=true;
            note(own ? L"style hook in place of the thread's own style, based on it" : base ? L"style hook in place, based on the type's own style" : L"style hook in place");
        } catch(...) { hook_failed_=true; fault(L"style hook"); }
    }
    void unhook() noexcept {
        if(!hooked_) return; hooked_=false;
        try {
            auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(type());
            if(resources.HasKey(key) && resources.Lookup(key)==ours_) { if(replaced_) resources.Insert(key,replaced_); else resources.Remove(key); note(replaced_ ? L"style hook removed, the thread's own style back" : L"style hook removed"); }
            else note(L"style hook not removed: the resource was changed by someone else");
        } catch(...) { fault(L"unhook"); }
        ours_=nullptr; replaced_=nullptr;
    }
    void ensure_device() {
        if(lg_live::device_stale(device_,any_surface())) { cache_.reset(); device_.shutdown(); lg_live::demand(device_.initialize(true),L"snap layouts D3D device"); }
        if(!cache_) cache_=std::make_unique<lg_runtime::CaptureItemCache>();
        resources_=true;
    }
    void release_devices() noexcept {
        if(!resources_ || any_surface()) return;
        try { if(cache_) cache_->release(); } catch(...) {}
        cache_.reset(); try { device_.shutdown(); } catch(...) {} resources_=false;
    }
    // The presenter's window: a windowed popup of this thread, shown, the card's size and at most
    // 60 px more each way (the shadow room).
    HWND window_for(Control const& presenter) const {
        const double w=presenter.ActualWidth(),h=presenter.ActualHeight(); if(w<16 || h<16) return nullptr;
        for(HWND x=FindWindowExW(nullptr,nullptr,lg_menu::popup_class,nullptr);x;x=FindWindowExW(nullptr,x,lg_menu::popup_class,nullptr)) {
            DWORD pid{}; if(GetWindowThreadProcessId(x,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !up(x)) continue;
            bool taken=false; for(auto const& e:entries_) taken=taken || (e->surface && e->surface->top()==x); if(taken) continue;
            RECT r{}; if(!GetWindowRect(x,&r)) continue; const double s=double(GetDpiForWindow(x))/96; if(s<=0) continue;
            const double dw=double(r.right-r.left)-w*s,dh=double(r.bottom-r.top)-h*s;
            if(dw>=-2 && dw<=60 && dh>=-2 && dh<=60 && std::abs(dw-dh)<=4) return x;
        }
        return nullptr;
    }
    // The picker's island window (its origin is the presenter's XamlRoot's): this thread's island
    // window at the XamlRoot's size.
    static HWND island_for(Control const& presenter) {
        auto root=presenter.XamlRoot(); if(!root) return nullptr; const auto size=root.Size();
        for(HWND x=FindWindowExW(nullptr,nullptr,island_class,nullptr);x;x=FindWindowExW(nullptr,x,island_class,nullptr)) {
            DWORD pid{}; if(GetWindowThreadProcessId(x,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(x)) continue;
            RECT r{}; if(!GetWindowRect(x,&r)) continue; const float s=float(GetDpiForWindow(x))/96;
            if(std::abs(size.Width*s-float(r.right-r.left))<=1.5F && std::abs(size.Height*s-float(r.bottom-r.top))<=1.5F) return x;
        }
        return nullptr;
    }
    void open(Entry& e,Control const& presenter) {
        if(!settings_.enabled || !settings_.capture_consent || !settings_.valid()) { e.native_why=L"glass off"; e.gave_up=true; reveal(e); return; }
        const HWND window=window_for(presenter); if(!window) return;
        // A File Explorer window under the picker (its maximize button's hover) is out of captures while its chrome
        // glass is live: the glass waits until every chrome glass has gone still (2026-12-06).
        if(!lg_flyout::chrome_hold::clear()) { if(!e.waited_chrome) { e.waited_chrome=true; detail(L"waiting for File Explorer's chrome glass to go still"); } return; }
        const Border card=e.card.get(); if(!card) { e.native_why=L"card gone"; e.gave_up=true; reveal(e); return; }
        try {
            std::unique_lock hold(lg_runtime::SwitcherHost::shared.policies_mutex); auto* policies=lg_runtime::SwitcherHost::shared.policies;
            if(!policies) { e.native_why=L"no session"; e.gave_up=true; reveal(e); return; }
            ensure_device();
            const auto began=lg_flyout::qms();
            e.surface=std::make_unique<lg_menu::Surface>(presenter,window,island_for(presenter),device_,*cache_,*policies,card);
            hold.unlock();
            wchar_t text[160]{}; swprintf_s(text,L"surface started in %.1f ms, %.1f ms after it was loaded",lg_flyout::qms()-began,lg_flyout::qms()-e.loaded_at); detail(text);
        } catch(...) {
            bool settling{}; try { throw; } catch(winrt::hresult_error const& x) { const std::wstring_view m(x.message()); settling=m==L"menu card bounds" || m==L"menu window smaller than its card" || m==L"menu card off its monitor"; } catch(...) {}
            if(settling) return;
            fault(L"surface start"); e.native_why=L"surface start fault"; e.gave_up=true; reveal(e);
        }
    }
    void stop() noexcept {
        for(auto& e:entries_) { finish(*e,L"session"); if(e->loaded && !e->summarized && e->glass_ms<0) e->native_why=L"glass off"; }
        unhook(); release_devices();
    }
public:
    void tick() {
        refresh(); lg_flyout::style_override=&style_; lg_flyout::generation_override=&generation_; lg_menu::label=L"snap layouts";
        if(!on()) { if(hooked_ || resources_ || any_surface()) stop(); set_interval(250); return; }
        place_hook();
        for(auto& ep:entries_) {
            Entry& e=*ep; auto presenter=e.presenter.get();
            if(!presenter) { if(e.surface) finish(e,L"presenter gone"); continue; }
            if(!e.loaded) continue;
            lg_menu::quiet=e.ordinal>12;
            if(!e.gave_up || e.surface) lg_flyout::chrome_hold::hold();   // while it is up
            if(e.surface) {
                try {
                    if(lg_surfaces::fault_test(lg_surfaces::layouts)) throw winrt::hresult_error(E_FAIL,L"fault test");
                    const auto result=e.surface->tick(settings_);
                    if(result==lg_menu::Surface::Tick::gone) { finish(e,L"hidden"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"hidden before its glass"; continue; }
                    if(result==lg_menu::Surface::Tick::moved) {
                        e.presents+=e.surface->presents; (void)e.surface->close(); e.surface.reset();
                        if(!e.hidden) if(auto card=e.card.get()) hide(e,card);
                        if(++e.restarts>5) { note(L"moved too often: native"); if(e.glass_ms<0) e.native_why=L"moved too often"; e.gave_up=true; reveal(e); }
                        continue; }
                    if(e.surface->presents>0 && e.hidden) { reveal(e); if(e.glass_ms<0) e.glass_ms=lg_flyout::qms()-e.loaded_at;
                        wchar_t text[120]{}; swprintf_s(text,L"glass shown %.1f ms after it was loaded",lg_flyout::qms()-e.loaded_at); detail(text); }
                } catch(...) { fault(L"surface tick"); finish(e,L"fault"); if(e.glass_ms<0) e.native_why=L"fault"; e.gave_up=true; }
                continue;
            }
            if(e.gave_up) continue;
            if(lg_flyout::qms()-e.loaded_at>=400) { note(L"no glass in 400 ms: native"); e.native_why=L"no glass in 400 ms"; e.gave_up=true; reveal(e); continue; }
            open(e,presenter);
        }
        entries_.erase(std::remove_if(entries_.begin(),entries_.end(),[](auto const& e){ return !e->card.get() && !e->surface; }),entries_.end());
        if(!any_surface() && resources_ && GetTickCount64()-idle_since_>=5000) release_devices();
        set_interval(any_open() ? lg_runtime::dispatch_interval_ms : 250);
    }
    // On the thread, from its dispatcher (queued by learn): the host, its hook and its timer.
    static void adopt(Border const& located) {
        if(self_) return;
        self_=new Host{}; lg_menu::label=L"snap layouts";
        thread=GetCurrentThreadId();
        try { if(auto root=located.XamlRoot()) if(auto content=root.Content()) self_->picker_type_=UI::Xaml::Interop::TypeName{winrt::get_class_name(content),UI::Xaml::Interop::TypeKind::Custom}; } catch(...) {}
        if(self_->picker_type_.Name.empty()) { self_->hook_failed_=true; note(L"no picker found at the first opening: native"); }
        else note(L"picker type "+std::wstring(self_->picker_type_.Name));
        self_->refresh(); if(self_->on()) self_->place_hook();
        self_->timer_=UI::Xaml::DispatcherTimer(); self_->timer_.Tick([](auto const&,auto const&) { try { if(self_) self_->tick(); } catch(...) { fault(L"tick"); } });
        self_->interval_=0; self_->set_interval(250);
        note(L"thread reached: glass from its next opening");
    }
};
// In the locator's callback, on Snap layouts' thread: nothing but a queued adopt.
inline void learn(Border const& card) {
    try { card.Dispatcher().RunAsync(UI::Core::CoreDispatcherPriority::Normal,[weak=winrt::make_weak(card)]{ try { if(auto c=weak.get()) Host::adopt(c); } catch(...) { fault(L"adopt"); } }); } catch(...) {}
}

// On the taskbar's thread, at every runtime tick: allowed, and the locator request for the first
// opening in an Explorer process.
class Bridge final {
    ULONGLONG shown_since_{},switch_seen_{},retry_{}; unsigned asks_{};
    // Snap layouts shown: an island window of another thread of this process, about the picker's
    // size, with a windowed popup of the same thread shown.
    static bool shown() {
        for(HWND w=FindWindowExW(nullptr,nullptr,island_class,nullptr);w;w=FindWindowExW(nullptr,w,island_class,nullptr)) {
            DWORD pid{}; const DWORD tid=GetWindowThreadProcessId(w,&pid);
            if(!tid || tid==GetCurrentThreadId() || pid!=GetCurrentProcessId() || !up(w)) continue;
            RECT r{}; if(!GetWindowRect(w,&r)) continue; const LONG wd=r.right-r.left,ht=r.bottom-r.top;
            if(wd<300 || wd>900 || ht<200 || ht>700) continue;
            for(HWND p=FindWindowExW(nullptr,nullptr,lg_menu::popup_class,nullptr);p;p=FindWindowExW(nullptr,p,lg_menu::popup_class,nullptr)) {
                DWORD ppid{}; if(GetWindowThreadProcessId(p,&ppid)!=tid || ppid!=pid || !up(p)) continue;
                RECT pr{}; if(GetWindowRect(p,&pr) && pr.right-pr.left>=wd && pr.bottom-pr.top>=ht) return true; }
        }
        return false;
    }
public:
    void tick(bool running,bool diagnostics_released,lg_runtime::Settings const& settings) {
        allowed=running && settings.enabled && settings.capture_consent && settings.valid();
        if(!running) { shown_since_=0; return; }
        const auto now=GetTickCount64();
        if(lg_flyout::desktop_switch_cover()) switch_seen_=now;
        if(thread.load()) { shown_since_=0; return; } // reached; the host works on its own thread
        if(!shown()) { shown_since_=0; return; }
        if(!shown_since_) shown_since_=now;
        if(asks_>=2 || now-shown_since_<400 || (switch_seen_ && now-switch_seen_<3000) || !diagnostics_released || lg_flyout::registry.busy || now<retry_) return;
        if(lg_flyout::start_locator(L"Snap layouts",lg_flyout::Want::layouts)) { ++asks_; retry_=now+30000; }
    }
    void stop() { allowed=false; }
};
}
