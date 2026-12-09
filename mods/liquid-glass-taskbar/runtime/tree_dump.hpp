// Diagnostic only (LG_RUNTIME_TREE_DUMP): writes the taskbar XAML content tree to
// OutputDebugString as "LiquidGlass tree ..." lines. Read-only; no property is changed.
#pragma once
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <string>
#include <mutex>
#include <cstdio>

namespace lg_tree {
namespace X=winrt::Windows::UI::Xaml;
// Also appended to %TEMP%\LiquidGlass-tree.txt, so no debug-string listener is needed.
inline void log_line(std::wstring const& line) {
    static std::mutex mutex; std::lock_guard lock(mutex);
    OutputDebugStringW(line.c_str());
    wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH,temp);
    FILE* file{}; if(_wfopen_s(&file,(std::wstring(temp)+L"LiquidGlass-tree.txt").c_str(),L"a, ccs=UTF-8") || !file) return;
    fputws(line.c_str(),file); fclose(file);
}
inline void dump(X::UIElement const& element,X::UIElement const& origin,int depth,unsigned& budget) {
    if(!element || !budget) return; --budget;
    std::wstring line=L"LiquidGlass tree "+std::to_wstring(depth)+L" "+std::wstring(winrt::get_class_name(element));
    if(auto fe=element.try_as<X::FrameworkElement>()) {
        if(!fe.Name().empty()) line+=L" #"+std::wstring(fe.Name());
        try {
            const auto p=element.TransformToVisual(origin).TransformPoint({0,0});
            wchar_t box[128]; swprintf_s(box,L" @%.1f,%.1f %.1fx%.1f",p.X,p.Y,fe.ActualWidth(),fe.ActualHeight()); line+=box;
        } catch(...) { line+=L" @?"; }
        if(element.Visibility()!=X::Visibility::Visible) line+=L" hidden";
        if(element.Opacity()<1) line+=L" opacity="+std::to_wstring(element.Opacity());
    }
    if(auto control=element.try_as<X::Controls::Control>()) {
        auto groups=X::VisualStateManager::GetVisualStateGroups(control);
        if(groups && groups.Size()) line+=L" states="+std::to_wstring(groups.Size());
    }
    line+=L"\n"; log_line(line);
    const int count=X::Media::VisualTreeHelper::GetChildrenCount(element);
    for(int i=0;i<count && budget;++i)
        dump(X::Media::VisualTreeHelper::GetChild(element,i).try_as<X::UIElement>(),origin,depth+1,budget);
}
inline void dump_root(X::UIElement const& content) {
    unsigned budget=2500; log_line(L"LiquidGlass tree begin\n");
    dump(content,content,0,budget); log_line(L"LiquidGlass tree end\n");
}
}
