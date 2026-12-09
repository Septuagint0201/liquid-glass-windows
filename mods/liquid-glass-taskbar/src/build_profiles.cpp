#include "liquid_glass/taskbar/build_profiles.hpp"

#include <utility>

namespace liquid_glass::taskbar {
namespace {

constexpr std::uint32_t tier_a_build = 22631U;
constexpr std::uint32_t tier_a_revision = 6060U;

[[nodiscard]] ModuleIdentity taskbar_module() {
    return {
        "Taskbar.dll",
        3'891'912U,
        "7CA03793BBBDB0DC51C698E0DCA1496604AF2D795E50302BF1E015BF453244DB",
    };
}

[[nodiscard]] ModuleIdentity taskbar_view_module() {
    return {
        "Taskbar.View.dll",
        10'554'368U,
        "92669A3D83BB8B76A67DC2BE22304A33BF42DF1A77C6AE8D66E318B52B6574F1",
    };
}

[[nodiscard]] ModuleIdentity twinui_pcshell_module() {
    return {
        "twinui.pcshell.dll",
        10'616'832U,
        "D4698878A8CC85B418DDA95EC0CE22F8BA11BE0969B0723783C0B858AB2118D1",
    };
}

[[nodiscard]] ModuleIdentity windows_xaml_module() {
    return {
        "Windows.UI.Xaml.dll",
        19'194'656U,
        "F36F27826886D3E1EF66792A28825DB88B438494F2689E682EAFC8311476F978",
    };
}

[[nodiscard]] AdapterDefinition definition(
    AdapterKind kind,
    std::string name,
    std::vector<ModuleIdentity> modules,
    std::vector<SymbolRequirement> symbols,
    std::string xaml_target) {
    return {
        kind,
        std::move(name),
        tier_a_build,
        tier_a_revision,
        "explorer.exe",
        std::move(modules),
        std::move(symbols),
        std::move(xaml_target),
    };
}

}  // namespace

std::array<AdapterDefinition, 5> tier_a_22631_6060() {
    return {
        definition(
            AdapterKind::taskbar,
            "Taskbar",
            {taskbar_view_module(), windows_xaml_module()},
            {{
                "Taskbar.View.dll",
                "private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateVisualStates(void)",
                false,
            }},
            "Taskbar.TaskbarFrame > Grid#RootGrid"),
        definition(
            AdapterKind::tray_overflow,
            "Tray overflow",
            {taskbar_view_module(), windows_xaml_module()},
            {{
                "Taskbar.View.dll",
                "public: void __cdecl winrt::Taskbar::implementation::TaskbarResources::OnExperienceToggleButtonVisualStateChanged(struct winrt::Taskbar::ITaskbarButton const &,struct winrt::Taskbar::TaskbarButtonVisualStateChangedEventArgs const &)",
                true,
            }},
            "SystemTray.NotificationAreaOverflow > Grid#OverflowRootGrid"),
        definition(
            AdapterKind::window_preview,
            "Window preview",
            {taskbar_module(), taskbar_view_module(), windows_xaml_module()},
            {
                {
                    "Taskbar.dll",
                    "protected: long __cdecl CTaskListWnd::_DisplayExtendedUI(struct ITaskBtnGroup *,int,unsigned long,int)",
                    false,
                },
                {
                    "Taskbar.dll",
                    "private: int __cdecl CTaskListThumbnailWnd::_CanShowThumbnails(class CDPA<struct ITaskThumbnail,class CTContainer_PolicyUnOwned<struct ITaskThumbnail> > const *,int,int)",
                    false,
                },
            },
            "Taskbar.FlyoutFrame > Canvas#HoverFlyoutCanvas > Grid#HoverFlyoutGrid"),
        definition(
            AdapterKind::task_view,
            "Task View",
            {twinui_pcshell_module(), windows_xaml_module()},
            {{
                "twinui.pcshell.dll",
                "public: virtual long __cdecl CMultitaskingViewFrame::CreateFrame(struct Geometry::CRect const &,enum MultitaskingViewZOrder)",
                true,
            }},
            "WindowsInternal.ComposableShell.Experiences.Switcher.* (Task View candidate)"),
        definition(
            AdapterKind::alt_tab,
            "Alt+Tab",
            {twinui_pcshell_module(), windows_xaml_module()},
            {
                {
                    "twinui.pcshell.dll",
                    "public: virtual long __cdecl XamlAltTabViewHost::Show(struct IImmersiveMonitor *,enum ALT_TAB_VIEW_FLAGS,struct IApplicationView *)",
                    false,
                },
                {
                    "twinui.pcshell.dll",
                    "long __cdecl XamlAltTabViewHost_CreateInstance(struct XamlViewHostInitializeArgs const &,struct _GUID const &,void * *)",
                    false,
                },
            },
            "WindowsInternal.ComposableShell.Experiences.Switcher.* (Alt+Tab candidate)"),
    };
}

}  // namespace liquid_glass::taskbar
