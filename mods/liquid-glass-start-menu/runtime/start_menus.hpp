// Glass behind the menus Start opens over itself (2026-12-26): the power button's menu, and the menus of its apps
// (right-click). Included by shell_glass_tap.cpp, inside its unnamed namespace; everything runs on Start's UI thread.
// They are MenuFlyouts in windows of their own (Xaml_WindowedPopupClass, the card and up to 18 DIP of shadow room),
// with the Win+X menu's tree (surveyed on 24H2; mods/liquid-glass-taskbar/runtime/menu_surface.hpp):
//   MenuFlyoutPresenter > Border (the card, AcrylicBrush) > ScrollViewer > Border #Root > Grid (the plane goes here)
//     > ScrollContentPresenter > ItemsPresenter > StackPanel > MenuFlyoutItem > Grid #LayoutRoot (its highlight)
// While Start is shown its open popups are looked at in every layout pass and frame (Plane's handlers). A menu is
// found in the pass that lays it out as it opens, before it is drawn, and its presenter hidden (Opacity 0, which leaves it clickable). Once it
// is laid out and its window shown, the plane goes in and the host is told the window's rectangle and the glass's
// (lg_shell::Channel::menu); the host draws from the backdrop it already has for Start. With its first frame the
// card's acrylic goes and the menu shows. Without one after 400 ms the native menu shows.
struct StartMenus {
    using Control=X::Controls::Control; using Border=X::Controls::Border; using Grid=X::Controls::Grid; using Tree=X::Media::VisualTreeHelper;
    // A property's own value, kept to give back: its local value, or none (the style's shows again).
    struct Kept {
        X::DependencyObject owner{nullptr}; X::DependencyProperty property{nullptr}; winrt::Windows::Foundation::IInspectable value{nullptr}; bool local{};
        static Kept of(X::DependencyObject const& owner,X::DependencyProperty const& property) {
            Kept k{owner,property}; auto v=owner.ReadLocalValue(property); k.local=v!=X::DependencyProperty::UnsetValue(); if(k.local) k.value=v; return k; }
        void give_back() const noexcept { try { if(local) owner.SetValue(property,value); else owner.ClearValue(property); } catch(...) {} }
    };
    struct Placed { RECT window{},drawn{}; float scale{1},ox{},oy{},cw{},ch{}; float gx{},gy{},r{},inner_r{}; };
    struct Menu {
        Control presenter{nullptr}; int slot{-1}; LONG ordinal{}; bool hidden{},shown{},native{},left{}; ULONGLONG left_at{}; double shown_ms{-1};
        Kept opacity; std::vector<Kept> kept; std::vector<std::pair<X::UIElement,X::Media::Shadow>> shadows;
        Border card{nullptr}; Grid host{nullptr}; Border plane{nullptr}; C::SpriteVisual sprite{nullptr}; C::CompositionSurfaceBrush brush{nullptr};
        HWND window{}; DWORD excluded{}; Placed at; LONG glass[5]{}; std::chrono::steady_clock::time_point began{}; float plane_x{-1},plane_y{-1};
    };
    lg_shell::Channel* channel{}; std::array<HANDLE,lg_shell::max_menus> handles{}; std::array<C::ICompositionSurface,lg_shell::max_menus> surfaces{nullptr,nullptr};
    std::vector<Menu> menus; LONG ordinals{}; unsigned faults{},told{};
    static constexpr double unroll_ms=310,grow_ms=140;   // as the Win+X menu's: the opening's clip, then the growth past the card
    void tell(std::wstring const& text) { if(told<400) { ++told; note(L"start menu: "+text); } }
    static double ms_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count(); }
    bool classic() const { return channel->menu_radius<2400; }
    static bool highlight(X::DependencyObject const& at) {
        auto fe=at.try_as<X::FrameworkElement>(); if(!fe || fe.Name()!=L"LayoutRoot") return false;
        auto up=Tree::GetParent(at); if(!up) return false;
        const std::wstring type(get_class_name(up)); return type.ends_with(L"MenuFlyoutItem") || type.ends_with(L"MenuFlyoutSubItem");
    }
    // What stands at the card's corners, for the shape: each visible leaf and each item's highlight (a capsule in the
    // round preset), in card DIPs with its own corner.
    struct Box { float x0,y0,x1,y1,rho; };
    void content(Menu const& m,X::DependencyObject const& at,int depth,std::vector<Box>& out) const {
        if(!at || depth<0 || out.size()>=200) return;
        auto fe=at.try_as<X::FrameworkElement>(); const int count=Tree::GetChildrenCount(at);
        if(fe) {
            if(fe.Visibility()!=X::Visibility::Visible || fe==m.plane) return;
            const float w=float(fe.ActualWidth()),h=float(fe.ActualHeight()); const bool lit=highlight(at) && w>=24 && h>=24;
            const Shape s(at);
            if(w>0 && h>0 && fe!=m.card && (lit || (count==0 && (!s || visible(s.visit([](auto const& e){ return e.Background(); })))))) {
                const auto o=fe.TransformToVisual(m.card).TransformPoint({0,0});
                if(!(w>=m.at.cw*0.9F && h>=m.at.ch*0.6F)) out.push_back({o.X,o.Y,o.X+w,o.Y+h,lit && !classic() ? std::min(w,h)/2 : 0.0F});
            }
            if(lit) return;   // what a highlight holds lies inside it
        }
        for(int i=0;i<count;++i) content(m,Tree::GetChild(at,i),depth-1,out);
    }
    static bool fits(float ix,float iy,float rho,float R,float clearance) {
        if(ix>=R || iy>=R) return true;
        rho=std::clamp(rho,0.0F,std::max(0.0F,R-clearance)); const float cx=ix+rho,cy=iy+rho;
        return cx>=R || cy>=R || std::hypot(R-cx,R-cy)<=R-clearance-rho;
    }
    // The largest radius, up to the style's, at which everything at the corners stays 6 DIP inside the arc, for the
    // card grown by gx and gy on each side; the card's own radius if none does.
    float radius_for(Menu const& m,std::vector<Box> const& boxes,float native,float gx,float gy) const {
        const float W=m.at.cw+2*gx,H=m.at.ch+2*gy;
        for(float r=std::min(channel->menu_radius/100.0F,std::min(W,H)/2);r>native;r-=0.5F)
            if(std::all_of(boxes.begin(),boxes.end(),[&](Box const& b){ const float l=b.x0+gx,t=b.y0+gy,rr=W-(b.x1+gx),bb=H-(b.y1+gy);
                return fits(l,t,b.rho,r,6) && fits(rr,t,b.rho,r,6) && fits(rr,bb,b.rho,r,6) && fits(l,bb,b.rho,r,6); })) return r;
        return native;
    }
    // The menu's window: the shown popup window of this process that holds the card and is at most 60 DIP larger.
    static HWND window_of(RECT const& card,float scale) {
        for(HWND x=FindWindowExW(nullptr,nullptr,L"Xaml_WindowedPopupClass",nullptr);x;x=FindWindowExW(nullptr,x,L"Xaml_WindowedPopupClass",nullptr)) {
            DWORD pid{}; GetWindowThreadProcessId(x,&pid); if(pid!=GetCurrentProcessId() || !IsWindowVisible(x)) continue;
            RECT r{}; if(!GetWindowRect(x,&r)) continue; const LONG most=LONG(60*scale);
            if(r.left<=card.left+2 && r.top<=card.top+2 && r.right>=card.right-2 && r.bottom>=card.bottom-2
                && (r.right-r.left)-(card.right-card.left)<=most && (r.bottom-r.top)-(card.bottom-card.top)<=most) return x;
        }
        return nullptr;
    }
    static void hide(Menu& m) { if(m.hidden) return; m.opacity=Kept::of(m.presenter,X::UIElement::OpacityProperty()); m.presenter.Opacity(0); m.hidden=true; }
    static void reveal(Menu& m) noexcept { if(!m.hidden) return; m.opacity.give_back(); m.opacity={}; m.hidden=false; }
    template<class Set> static void keep(Menu& m,X::DependencyObject const& owner,X::DependencyProperty const& property,Set&& set) { m.kept.push_back(Kept::of(owner,property)); set(); }
    // Everything of ours out of the menu, its native look back.
    void close(Menu& m) noexcept {
        for(auto it=m.kept.rbegin();it!=m.kept.rend();++it) it->give_back();
        m.kept.clear();
        for(auto const& [element,shadow]:m.shadows) try { if(!element.Shadow()) element.Shadow(shadow); } catch(...) {}
        m.shadows.clear();
        try { if(m.plane) { uint32_t index{}; if(m.host && m.host.Children().IndexOf(m.plane,index)) m.host.Children().RemoveAt(index); X::Hosting::ElementCompositionPreview::SetElementChildVisual(m.plane,nullptr); } } catch(...) {}
        try { if(m.sprite) { m.sprite.Brush(nullptr); m.sprite.Close(); } if(m.brush) { m.brush.Surface(nullptr); m.brush.Close(); } } catch(...) {}
        m.sprite=nullptr; m.brush=nullptr; m.plane=nullptr; m.host=nullptr; m.card=nullptr;
        // Popup windows are kept and used again: never left excluded.
        if(m.excluded) { SetWindowDisplayAffinity(m.window,WDA_NONE); m.excluded=0; }
        if(m.slot>=0) { auto& c=channel->menu[m.slot]; c.ordinal=0; InterlockedIncrement(&c.revision); m.slot=-1; }
        reveal(m);
    }
    void go_native(Menu& m,wchar_t const* why) { tell(std::wstring(L"native: ")+why); close(m); m.native=true; }
    // Where the menu is and the shape of its glass; false while it is not laid out or its window not shown yet.
    bool place(Menu& m,HWND start,Placed& p) {
        p={}; p.scale=float(m.presenter.XamlRoot().RasterizationScale()); p.cw=float(m.card.ActualWidth()); p.ch=float(m.card.ActualHeight());
        RECT origin{}; if(p.cw<16 || p.ch<16 || !GetWindowRect(start,&origin)) return false;
        const auto o=m.card.TransformToVisual(nullptr).TransformPoint({0,0}); const float x=origin.left+o.X*p.scale,y=origin.top+o.Y*p.scale;
        const RECT card{LONG(std::floor(x)),LONG(std::floor(y)),LONG(std::ceil(x+p.cw*p.scale)),LONG(std::ceil(y+p.ch*p.scale))};
        const HWND window=window_of(card,p.scale); MONITORINFO info{}; info.cbSize=sizeof(info);
        if(!window || !GetWindowRect(window,&p.window) || !GetMonitorInfoW(MonitorFromWindow(start,MONITOR_DEFAULTTONEAREST),&info) || !IntersectRect(&p.drawn,&p.window,&info.rcMonitor)) return false;
        if(p.drawn.left>card.left+2 || p.drawn.top>card.top+2 || p.drawn.right<card.right-2 || p.drawn.bottom<card.bottom-2) return false;   // still sliding in from off the screen
        m.window=window; p.ox=(x-p.drawn.left)/p.scale; p.oy=(y-p.drawn.top)/p.scale;
        const float native=std::max(1.0F,float(m.card.CornerRadius().TopLeft)); p.r=p.inner_r=std::min(native,std::min(p.cw,p.ch)/2);
        if(classic()) return true;
        // Grown into the window's shadow room, alike on both sides of each axis, 1 DIP short of its edge.
        const float mx=std::min(p.ox,float(p.drawn.right-p.drawn.left)/p.scale-p.ox-p.cw),my=std::min(p.oy,float(p.drawn.bottom-p.drawn.top)/p.scale-p.oy-p.ch);
        p.gx=std::clamp(mx-1.0F,0.0F,14.0F); p.gy=std::clamp(my-1.0F,0.0F,14.0F);
        const Placed before=m.at; m.at=p; std::vector<Box> boxes; content(m,m.card,40,boxes);
        p.inner_r=radius_for(m,boxes,native,0,0); p.r=radius_for(m,boxes,native,p.gx,p.gy); m.at=before;
        return true;
    }
    static bool animations() { try { return winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled(); } catch(...) { return true; } }
    // The card's parts and the plane, once the template is there.
    bool dress(Menu& m) {
        if(m.plane) return true;
        if(Tree::GetChildrenCount(m.presenter)<1) return false;
        m.card=Tree::GetChild(m.presenter,0).try_as<Border>(); if(!m.card) { go_native(m,L"another tree"); return false; }
        auto viewer=m.card.Child().try_as<X::Controls::ScrollViewer>(); if(!viewer) { go_native(m,L"another tree"); return false; }
        if(Tree::GetChildrenCount(viewer)<1) return false;
        auto root=Tree::GetChild(viewer,0).try_as<Border>(); m.host=root ? root.Child().try_as<Grid>() : nullptr;
        if(!m.host || !is_acrylic(m.card.Background())) { go_native(m,m.host ? L"its material is not acrylic" : L"another tree"); return false; }
        auto compositor=X::Hosting::ElementCompositionPreview::GetElementVisual(m.card).Compositor();
        auto& surface=surfaces[m.slot];
        if(!surface) check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForHandle(handles[m.slot],
            reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
        m.brush=compositor.CreateSurfaceBrush(surface); m.brush.Stretch(C::CompositionStretch::None); m.brush.HorizontalAlignmentRatio(0); m.brush.VerticalAlignmentRatio(0);
        m.sprite=compositor.CreateSpriteVisual(); m.sprite.Brush(m.brush);
        m.plane=Border(); m.plane.Name(L"LiquidGlassMenuPlane"); m.plane.IsHitTestVisible(false); Grid::SetRowSpan(m.plane,64); Grid::SetColumnSpan(m.plane,64);
        X::Hosting::ElementCompositionPreview::SetElementChildVisual(m.plane,m.sprite); m.host.Children().InsertAt(0,m.plane);
        return true;
    }
    // The first glass frame is there: the native material goes, in the round preset with its corner, stroke and
    // shadow, and the items' highlights become capsules.
    void show(Menu& m) {
        m.shown=true; m.shown_ms=ms_since(m.began); const X::Media::SolidColorBrush clear{winrt::Windows::UI::Color{0,0,0,0}};
        keep(m,m.presenter,Control::BackgroundProperty(),[&]{ m.presenter.Background(clear); });
        if(m.card.Background()!=clear) keep(m,m.card,Border::BackgroundProperty(),[&]{ m.card.Background(clear); });
        unsigned rows=0;
        if(!classic()) {
            keep(m,m.presenter,Control::CornerRadiusProperty(),[&]{ m.presenter.CornerRadius({0,0,0,0}); });
            if(m.card.CornerRadius().TopLeft!=0) keep(m,m.card,Border::CornerRadiusProperty(),[&]{ m.card.CornerRadius({0,0,0,0}); });
            keep(m,m.presenter,Control::BorderBrushProperty(),[&]{ m.presenter.BorderBrush(clear); });
            if(m.card.BorderBrush()!=clear) keep(m,m.card,Border::BorderBrushProperty(),[&]{ m.card.BorderBrush(clear); });
            X::DependencyObject at=m.card; for(int level=0;level<6 && at;++level,at=Tree::GetParent(at)) if(auto e=at.try_as<X::UIElement>()) if(auto s=e.Shadow()) { m.shadows.push_back({e,s}); e.Shadow(nullptr); }
            std::vector<X::DependencyObject> stack{m.card};
            while(!stack.empty() && rows<64) {
                auto e=stack.back(); stack.pop_back();
                if(!highlight(e)) { const int count=Tree::GetChildrenCount(e); for(int i=0;i<count;++i) stack.push_back(Tree::GetChild(e,i)); continue; }
                auto grid=e.try_as<Grid>(); auto item=Tree::GetParent(e).try_as<Control>(); if(!grid || !item || grid.ActualHeight()<24 || grid.ActualWidth()<24) continue;
                const double rho=std::min(grid.ActualWidth(),grid.ActualHeight())/2; ++rows;
                keep(m,item,Control::CornerRadiusProperty(),[&]{ item.CornerRadius({rho,rho,rho,rho}); });
                if(std::abs(grid.CornerRadius().TopLeft-rho)>0.01) keep(m,grid,Grid::CornerRadiusProperty(),[&]{ grid.CornerRadius({rho,rho,rho,rho}); });
            }
        }
        reveal(m); wchar_t t[200]; swprintf_s(t,L"%ld shown with glass %.1f ms after it was found; %u highlights rounded, %u shadows taken",m.ordinal,m.shown_ms,rows,unsigned(m.shadows.size())); tell(t);
    }
    // One menu with a slot, each frame.
    void serve(Menu& m,HWND start) {
        if(!m.shown && ms_since(m.began)>=400) { go_native(m,L"no glass in 400 ms"); return; }
        if(!dress(m)) return;
        auto& c=channel->menu[m.slot];
        if(m.ordinal && c.refused==m.ordinal) { go_native(m,L"the host has no backdrop there"); return; }
        Placed p; if(!place(m,start,p)) return;
        // Excluded from capture while the host's picture is live, before the host may draw: a menu on the screen would
        // be in its own backdrop and in Start's.
        if(const DWORD want=channel->menu_exclude ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE; want!=m.excluded) {
            if(SetWindowDisplayAffinity(m.window,want)) m.excluded=want; else if(want) { go_native(m,L"exclusion refused"); return; } }
        // A new window rectangle: the host makes the surface anew.
        if(!m.ordinal || !EqualRect(&p.drawn,&m.at.drawn) || p.scale!=m.at.scale) {
            m.ordinal=++ordinals; c.x=p.drawn.left; c.y=p.drawn.top; c.width=p.drawn.right-p.drawn.left; c.height=p.drawn.bottom-p.drawn.top; c.scale_percent=LONG(std::lround(p.scale*100));
            m.sprite.Size({float(c.width),float(c.height)}); m.sprite.Scale({1/p.scale,1/p.scale,1}); m.plane_x=m.plane_y=-1e6F;
            wchar_t t[260]; swprintf_s(t,L"%ld window %ld,%ld %ldx%ld px, card %.1f,%.1f %.1fx%.1f DIP, grown %.1f and %.1f, radius %.1f (%.1f until unrolled), exclusion %lu",m.ordinal,c.x,c.y,c.width,c.height,p.ox,p.oy,p.cw,p.ch,p.gx,p.gy,p.r,p.inner_r,m.excluded); tell(t);
        }
        m.at=p;
        // The card's own rectangle while the opening's clip runs (it would cut the glass past it), then grown.
        static const bool animated=animations();
        const double t=ms_since(m.began); double k=!animated ? 1.0 : t<unroll_ms ? 0.0 : std::min(1.0,(t-unroll_ms)/grow_ms); k=1-(1-k)*(1-k)*(1-k);
        const float gx=float(p.gx*k),gy=float(p.gy*k),r=float(p.inner_r+(p.r-p.inner_r)*k);
        const LONG now[5]{LONG(std::lround((p.ox-gx)*100)),LONG(std::lround((p.oy-gy)*100)),LONG(std::lround((p.cw+2*gx)*100)),LONG(std::lround((p.ch+2*gy)*100)),LONG(std::lround(r*100))};
        if(c.ordinal!=m.ordinal || !std::equal(now,now+5,m.glass)) { std::copy(now,now+5,m.glass); for(int i=0;i<5;++i) c.glass[i]=now[i]; c.ordinal=m.ordinal; InterlockedIncrement(&c.revision); }
        // The sprite covers the window; the plane sits inside the card.
        if(m.plane.ActualWidth()>0) if(const auto o=m.plane.TransformToVisual(m.card).TransformPoint({0,0}); o.X!=m.plane_x || o.Y!=m.plane_y) { m.plane_x=o.X; m.plane_y=o.Y; m.sprite.Offset({-(p.ox+o.X),-(p.oy+o.Y),0}); }
        if(!m.shown && c.presented==m.ordinal && m.plane_x>-1e5F) show(m);
    }
    static std::vector<Control> open_menus(X::XamlRoot const& root) {
        std::vector<Control> open;
        for(auto const& popup:Tree::GetOpenPopupsForXamlRoot(root)) if(auto c=popup.Child().try_as<Control>(); c && std::wstring_view(get_class_name(c)).ends_with(L"MenuFlyoutPresenter")) open.push_back(c);
        return open;
    }
    // New menus among the open ones: hidden at once. Called with every layout pass too: a menu is laid out as it
    // opens, and that pass comes before it is drawn.
    void find(std::vector<Control> const& open,wchar_t const* when) {
        for(auto const& c:open) {
            if(std::any_of(menus.begin(),menus.end(),[&](Menu const& m){ return m.presenter==c; })) continue;
            Menu m; m.presenter=c; m.began=std::chrono::steady_clock::now();
            for(int i=0;i<lg_shell::max_menus && m.slot<0;++i) if(std::none_of(menus.begin(),menus.end(),[&](Menu const& o){ return o.slot==i; })) m.slot=i;
            if(m.slot<0 || !channel->menu_ready) { m.native=true; m.slot=-1; tell(channel->menu_ready ? L"native: no free slot" : L"native: Start itself has no glass"); }
            else { tell(std::wstring(L"found ")+when); hide(m); }
            menus.push_back(std::move(m));
        }
    }
    void laid_out(X::XamlRoot const& root) { if(root && faults<5) find(open_menus(root),L"in a layout pass"); }
    // Each frame while Start is shown with its glass.
    void tick(X::XamlRoot const& root,HWND start) {
        if(!root || faults>=5) return;
        const auto open=open_menus(root);
        if(open.empty() && menus.empty()) return;
        for(auto& m:menus) {
            const bool here=std::find(open.begin(),open.end(),m.presenter)!=open.end();
            if(here) { m.left=false; continue; }
            // Closed, but still fading out until it is unloaded: its glass stays that long (2 s at most).
            if(!m.left) { m.left=true; m.left_at=GetTickCount64(); }
        }
        std::erase_if(menus,[&](Menu& m){ if(!m.left || (m.presenter.IsLoaded() && GetTickCount64()-m.left_at<2000)) return false; close(m); return true; });
        find(open,L"at a frame");
        for(auto& m:menus) if(!m.native) try { if(m.left) continue; serve(m,start); }
            catch(hresult_error const& e) { ++faults; wchar_t t[200]; swprintf_s(t,L"fault 0x%08X %.120ls",unsigned(e.code()),e.message().c_str()); tell(t); go_native(m,L"after a fault"); }
            catch(...) { ++faults; go_native(m,L"after an unknown fault"); }
    }
    void end() noexcept { for(auto& m:menus) close(m); menus.clear(); }
};
