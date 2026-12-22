// The tray panel's words (0.2.1-preview.1): English only (decision 4), all in one place so that other languages can be
// added later.
#pragma once
#include <string>
#include <utility>

namespace lg_text {
inline constexpr wchar_t app[]=L"Liquid Glass";
// The icon's tooltip, first line.
inline constexpr wchar_t tip_on[]=L"Liquid Glass: on";
inline constexpr wchar_t tip_starting[]=L"Liquid Glass: starting";
inline constexpr wchar_t tip_paused[]=L"Liquid Glass: paused";
inline constexpr wchar_t tip_off[]=L"Liquid Glass: off";
inline constexpr wchar_t tip_not_set_up[]=L"Liquid Glass: not set up";
inline constexpr wchar_t tip_attention[]=L"Liquid Glass: ";
// Second-line notes and attention reasons.
inline constexpr wchar_t gave_up[]=L"the glass gave up after its retries";
inline constexpr wchar_t keeper_failed[]=L"the keeper stopped on an error (see the logs folder)";
inline constexpr wchar_t not_running[]=L"the glass is not running";
inline constexpr wchar_t sign_in_wait[]=L"the glass comes on once the taskbar has settled";
inline constexpr wchar_t refused[]=L" refused";
inline constexpr wchar_t faulted[]=L" stopped at a fault";
inline constexpr wchar_t shell_gave_up[]=L" glass gave up";
inline constexpr wchar_t dwm_blind[]=L"the DWM glass sees no Acrylic pass";
// 0.3.1 (S6c): Windows' capture service was restarted and this Explorer cannot reach the new one (seen on 23H2).
inline constexpr wchar_t capture_restarted[]=L"Windows' capture service restarted; the glass returns when Explorer restarts or at sign-in";
inline constexpr wchar_t dwm_next_sign_in[]=L"the DWM glass comes back at the next sign-in";
inline constexpr wchar_t dwm_unpinned[]=L"the DWM glass stays out: Windows' DWM files are newer than this release";
// The menu.
inline constexpr wchar_t menu_open[]=L"Open Liquid Glass";
inline constexpr wchar_t menu_pause[]=L"Pause";
inline constexpr wchar_t menu_resume[]=L"Resume";
inline constexpr wchar_t menu_profiles[]=L"Profiles";
inline constexpr wchar_t menu_profiles_none[]=L"(none read yet)";
inline constexpr wchar_t menu_backdrop[]=L"Backdrop";
inline constexpr wchar_t menu_backdrop_auto[]=L"Auto";
inline constexpr wchar_t menu_backdrop_live[]=L"Live";
inline constexpr wchar_t menu_backdrop_still[]=L"Still";
inline constexpr wchar_t menu_sign_in[]=L"Start at sign-in";
inline constexpr wchar_t menu_logs[]=L"Open the logs folder";
inline constexpr wchar_t menu_quit[]=L"Quit";
inline constexpr wchar_t modified[]=L" (changed)";
// Results.
inline constexpr wchar_t failed_title[]=L"Liquid Glass: that did not work";
inline constexpr wchar_t busy[]=L"Liquid Glass is still doing the last change";
inline constexpr wchar_t working[]=L"Working…";
inline constexpr wchar_t last_failed[]=L"The last change did not work: ";
inline constexpr wchar_t pwsh_missing[]=L"PowerShell 7 (pwsh) was not found";
inline constexpr wchar_t report_copied[]=L"The status report is on the clipboard";

// ---- The window (S4). The surfaces' names, in the order of lg_surfaces::keys.
inline constexpr wchar_t const* surface_names[]{L"Win+X menu",L"Volume and brightness display",L"Snap layouts",L"Snap Assist",
    L"Taskbar tooltips",L"File Explorer menus",L"File Explorer tooltips",L"File Explorer windows"};
// The shell glass's hosts, by their keys in its state file.
inline constexpr std::pair<wchar_t const*,wchar_t const*> host_names[]{{L"start",L"Start"},{L"search",L"Search"},
    {L"notifications",L"Notification Center"},{L"quicksettings",L"Quick Settings"},{L"banners",L"Notification banners"},{L"jumplists",L"Jump lists"}};
// The state, as the Status page's headline.
inline constexpr wchar_t state_on[]=L"On";
inline constexpr wchar_t state_starting[]=L"Starting";
inline constexpr wchar_t state_paused[]=L"Paused";
inline constexpr wchar_t state_off[]=L"Off";
inline constexpr wchar_t state_attention[]=L"Needs attention";
inline constexpr wchar_t state_not_set_up[]=L"Not set up";
// The Status page's cards.
inline constexpr wchar_t card_glass[]=L"The glass";
inline constexpr wchar_t card_session[]=L"The session";
inline constexpr wchar_t card_surfaces[]=L"Surfaces";
inline constexpr wchar_t card_shell[]=L"Shell glass";
inline constexpr wchar_t card_dwm[]=L"DWM glass";
inline constexpr wchar_t card_sign_in[]=L"Start at sign-in";
inline constexpr wchar_t mark_refused[]=L"refused (its Windows files are not known)";
inline constexpr wchar_t mark_faulted[]=L"stopped at a fault until the glass starts again";
inline constexpr wchar_t mark_fake[]=L"DWM fake glass";
// Labels put into the window's XAML (@key@), so that the XAML itself holds no words.
inline constexpr std::pair<wchar_t const*,wchar_t const*> xaml_words[]{
    {L"nav_status",L"Status"},{L"nav_surfaces",L"Surfaces and profiles"},
    {L"status_title",L"Status"},{L"pause",L"Pause"},{L"retry",L"Retry"},
    {L"logs",L"Open the logs folder"},{L"dumps",L"Open the dumps folder"},{L"report",L"Copy a status report"},
    {L"surfaces_title",L"Surfaces and profiles"},{L"surfaces",L"Surfaces"},
    {L"surfaces_hint",L"Which parts of Windows get the glass. A change applies now and is kept for the next start."},
    {L"explorer_mode",L"The glass of File Explorer windows"},{L"mode_glass",L"Glass"},{L"mode_fake",L"DWM fake glass"},
    {L"profiles",L"Profiles"},{L"profile",L"Profile"},{L"use",L"Use"},{L"delete",L"Delete"},
    {L"profile_name",L"Name: letters, digits, - and _"},{L"save_as",L"Save the look as"},{L"rename_to",L"Rename to"},
    {L"behaviour",L"Behaviour"},{L"backdrop",L"Backdrop"},{L"auto",L"Auto"},{L"live",L"Live"},{L"still",L"Still"},
    {L"recording",L"With Auto, keep the still backdrop while another app records the screen"},
    {L"theme",L"Theme"},{L"theme_system",L"As Windows"},{L"theme_dark",L"Dark"},{L"theme_light",L"Light"},
    {L"quality",L"Quality"},{L"visual_first",L"Visual first"},{L"power_saver",L"Power saver"},{L"custom",L"Custom"},
    {L"battery",L"Power saver on battery"},
    // The Look page (S5).
    {L"nav_look",L"Look"},{L"look_title",L"Look"},
    {L"look_hint",L"Changes apply at once to the taskbar and the shell glass, and are kept for the next start."},
    {L"corners_round",L"Round corners"},{L"corners_classic",L"Classic corners"},
    {L"corners_hint",L"Round: a capsule bar with a drop on hover. Classic: the 8 DIP corners of Windows, with a hover that slides."},
    {L"look_revert",L"Revert"},{L"look_defaults",L"Defaults"},
    {L"look_buttons_hint",L"Revert goes back to the look when this page opened. Defaults sets the default look; the backdrop, quality and battery settings stay as they are."},
    {L"save_look",L"Save as a profile"},
    // The DWM page (S6).
    {L"nav_dwm",L"DWM glass"},{L"dwm_title",L"DWM glass"},
    {L"dwm_intro",L"The DWM fake glass: File Explorer windows, classic title bars and the apps you choose get a glass that DWM draws. It is attached at each sign-in and after DWM restarts."},
    {L"dwm_state",L"State"},{L"dwm_refresh",L"Read the state again"},
    {L"dwm_missing_title",L"Not installed"},
    {L"dwm_missing",L"The DWM part was not chosen at setup. To add it, set up again with it: startup.ps1 -Action install with -AllowDwmFakeGlass and -DwmDirectory (INSTALL.md)."},
    {L"dwm_switches",L"Switches"},
    {L"dwm_switch",L"DWM fake glass"},{L"dwm_switch_hint",L"Turning it off takes it out of DWM now, which asks for administrator rights. Turned on, it comes in at once if DWM has drawn no Acrylic since it started, otherwise at the next sign-in."},
    {L"title_bars",L"Title bars"},{L"title_bars_hint",L"Classic title bars take the fake glass. Turning them off stops the helper now, which asks for administrator rights."},
    {L"dwm_look",L"Look"},
    {L"dwm_blur",L"Blur"},{L"dwm_blur_hint",L"The blur behind the title rows, 1 to 29 (DWM's own is 30)."},
    {L"dwm_frost",L"Frost"},{L"dwm_frost_hint",L"The extra blur below the title rows, 1 to 16, or off."},
    {L"dwm_apply",L"Apply"},{L"dwm_look_default",L"Defaults (blur 4, frost 15)"},
    {L"dwm_look_hint",L"Applied together, with one administrator prompt. If the prompt is declined the look is still saved, and used from the next sign-in."},
    {L"dwm_rules",L"Rules"},
    {L"dwm_rules_hint",L"Leave windows out of the fake glass, or give an app's windows the fake glass over their whole backdrop. Leaving out wins. The helper reads the rules within a second."},
    {L"rule_kind",L"What the rule does"},{L"rule_except",L"Leave out"},{L"rule_take",L"Give the whole backdrop"},
    {L"rule_by",L"Which windows"},{L"rule_exe",L"Program (exe=)"},{L"rule_class",L"Window class (class=)"},{L"rule_package",L"App package (package=)"},
    {L"rule_value",L"For example notepad.exe"},{L"rule_add",L"Add the rule"},
    {L"dwm_crash",L"After a DWM crash"},
    {L"dwm_crash_hint",L"If DWM restarted while the fake glass was in, it is not attached again until allowed. This asks for administrator rights."},
    {L"dwm_clear_crash",L"Allow it again"},
    // The Set up page (S7, D5) and the About page. The consents are DISCLOSURE.md's words.
    {L"nav_setup",L"Set up"},{L"setup_title",L"Set up Liquid Glass"},
    {L"setup_intro",L"Liquid Glass draws glass on Windows 11's own shell. To do that it runs code inside Windows processes. Read DISCLOSURE.md first: it lists every such place, every file it writes and every check it makes. Run it only on a PC you own or administer."},
    {L"read_disclosure",L"Read DISCLOSURE.md"},
    {L"setup_taskbar",L"The taskbar glass (needed)"},
    {L"setup_taskbar_hint",L"The taskbar glass starts only with all three."},
    {L"consent_diag",L"Load the taskbar glass into Explorer through Windows' XAML diagnostics interface (InitializeXamlDiagnosticsEx), as a developer tool would. It holds that interface: other tools that use it must not run at the same time."},
    {L"consent_capture",L"Capture the screen behind the glass with Windows' screen capture, and exclude the taskbar's windows from capture. That also hides them from other capture tools and screenshots while the live backdrop is on. The frames stay on the GPU and are not written anywhere."},
    {L"consent_background",L"Hide the taskbar's own background under the glass while it runs. Everything it changed in Explorer goes back when its session ends."},
    {L"setup_shell",L"The shell glass (optional)"},
    {L"consent_shell",L"Start and Search: connect to them through the same XAML diagnostics interface, exclude their windows from capture, and hide their own acrylic under the glass. Their build folder is made readable by their app-container identities."},
    {L"consent_flyouts",L"Also the Notification Center and Quick Settings"},
    {L"consent_banners",L"Also notification banners"},
    {L"consent_jumplists",L"Also taskbar jump lists"},
    {L"setup_dwm",L"The DWM fake glass (optional)"},
    {L"consent_dwm",L"File Explorer windows and classic title bars: an adapter loaded into dwm.exe at each sign-in, and after DWM restarts, by a scheduled task with highest privileges. Installing it asks for administrator rights once. DWM tools such as DWMBlurGlass must not run beside it."},
    {L"setup_fps",L"Frames a second, at most"},
    {L"setup_go",L"Set up and start"},
    {L"nav_about",L"About"},{L"about_title",L"About"},
    {L"about_privacy",L"No telemetry, no update check and no network access at run time. Your settings are in %LOCALAPPDATA%\\LiquidGlass."},
    {L"open_folder",L"Open its folder"},
    {L"remove_title",L"Remove Liquid Glass"},
    {L"remove_hint",L"Takes out the sign-in start, the Start menu entry and the DWM part (which asks for administrator rights), then stops the glass. Your settings stay in %LOCALAPPDATA%\\LiquidGlass until you delete it."},
    {L"remove_button",L"Remove Liquid Glass…"},
    {L"remove_confirm",L"Remove Liquid Glass now? The glass stops, and does not start at the next sign-in."},
    {L"remove_yes",L"Remove"},{L"cancel",L"Cancel"}};
inline constexpr wchar_t profile_name_bad[]=L"A name is 1 to 32 letters, digits, - and _.";
inline constexpr wchar_t profile_builtin[]=L"A built-in profile cannot be changed or deleted.";

// ---- The Look page's rows (S5), by key: KEY is the label, KEY.hint the line under it, KEY.0, KEY.1, ... a choice's
// options; group.NAME a card's title. The keys are lg_look::keys'.
inline constexpr std::pair<wchar_t const*,wchar_t const*> look_words[]{
    {L"group.material",L"Material"},{L"group.edge",L"Edge"},{L"group.shape",L"Shape"},{L"group.light",L"Light"},
    {L"group.nested",L"Hover and nested glass"},{L"group.task_view",L"Task View"},
    {L"group.explorer",L"File Explorer windows with the DWM fake glass"},{L"group.advanced",L"Advanced"},
    {L"ior",L"Refraction index"},{L"ior.hint",L"How strongly the glass bends what is behind it."},
    {L"thickness",L"Thickness"},{L"thickness.hint",L"In DIPs. Thicker glass bends the backdrop further."},
    {L"roughness",L"Roughness"},{L"roughness.hint",L"How much the backdrop is blurred."},
    {L"dispersion",L"Dispersion"},{L"dispersion.hint",L"Colour fringes where the glass bends."},
    {L"tint",L"Tint"},{L"tint.hint",L"How much the glass is mixed with its tint. Dark mode uses at least 0.4."},
    {L"tint_mode",L"Tint colour"},{L"tint_mode.hint",L"Inverted: a dark tint in light mode."},
    {L"tint_mode.0",L"Follows the theme"},{L"tint_mode.1",L"Inverted"},
    {L"light_tint",L"Light tint"},{L"light_tint.hint",L"The grey that light glass is mixed toward, from 0 (black) to 255 (white)."},
    {L"reflection",L"Reflection"},{L"reflection.hint",L"The strength of the light on the edges."},
    {L"refraction",L"Refraction"},{L"refraction.hint",L"Off: the glass blurs and tints without bending."},
    {L"profile",L"Edge profile"},{L"profile.hint",L"The shape of the glass's edge in section."},
    {L"profile.0",L"Bevel"},{L"profile.1",L"Rounded"},{L"profile.2",L"Soft"},{L"profile.3",L"Hyperbolic"},
    {L"shoulder",L"Shoulder"},{L"shoulder.hint",L"The width of the curved band at the edge, in DIPs."},
    {L"edge",L"Edge height"},{L"edge.hint",L"The glass's height at its very edge, as a share of its thickness."},
    {L"bias",L"Bias"},{L"bias.hint",L"The hyperbola's bias: lower makes the curve steeper at the edge."},
    {L"exponent",L"Exponent"},{L"exponent.hint",L"The power of the curve."},
    {L"front",L"Front"},{L"front.hint",L"The share of the thickness on the front face; 1 is a flat back."},
    {L"scene_distance",L"Scene distance"},{L"scene_distance.hint",L"How far behind the glass the backdrop is; farther bends it more."},
    {L"radius",L"Corner radius"},{L"radius.hint",L"In DIPs. Below 24 the glass takes the classic look."},
    {L"hover_drop",L"Hover"},{L"hover_drop.hint",L"The glass under the item the pointer is on."},
    {L"hover_drop.0",L"Native"},{L"hover_drop.1",L"Drop"},{L"hover_drop.2",L"Slide"},
    {L"island_merge",L"Island merge"},{L"island_merge.hint",L"How smoothly the taskbar's islands flow together, in DIPs; 0 keeps hard edges."},
    {L"pill_merge",L"Pill merge"},{L"pill_merge.hint",L"The same between the pills under the taskbar's items."},
    {L"island_padding",L"Island padding"},{L"island_padding.hint",L"The room at each end of an island, in DIPs."},
    {L"light_x",L"Light, across"},{L"light_x.hint",L"Where the light is, in DIPs from the display's left edge."},
    {L"light_y",L"Light, down"},{L"light_y.hint",L"Where the light is, in DIPs from the display's top edge."},
    {L"compact_roughness",L"Nested roughness"},{L"compact_roughness.hint",L"Of glass on glass, such as the pills under the taskbar's items, as a share of the roughness."},
    {L"compact_tint",L"Nested tint"},{L"compact_tint.hint",L"As a share of the tint."},
    {L"compact_depth",L"Nested depth"},{L"compact_depth.hint",L"As a share of the scene distance."},
    {L"backdrop_blur",L"Blurred wallpaper"},{L"backdrop_blur.hint",L"Task View's glass blurs the wallpaper it bends."},
    {L"follow",L"Follow the windows"},{L"follow.hint",L"The glass moves with the windows. Visual first and Power saver keep it on; Custom lets it be set."},
    {L"fake_tint",L"Tinted parts"},{L"fake_tint.hint",L"Which parts of a File Explorer window take the fake glass's tint."},
    {L"fake_tint.0",L"Neither"},{L"fake_tint.1",L"The title rows"},{L"fake_tint.2",L"The frosted part"},{L"fake_tint.3",L"Both"},
    {L"edge_mirror",L"Mirror at the edges"},{L"edge_mirror.hint",L"Past the captured area the backdrop is mirrored, not stretched."}};
inline std::wstring look_word(std::wstring const& key) {
    for(auto const& [k,v]:look_words) if(key==k) return v;
    return key;
}
inline constexpr wchar_t look_default[]=L"Default: ";
inline constexpr wchar_t look_reset[]=L"Back to the default: ";
inline constexpr wchar_t look_value[]=L" value";
inline constexpr wchar_t look_profile_in_use[]=L"Profile in use: ";
inline constexpr wchar_t look_no_profile[]=L"No profile in use";
inline constexpr wchar_t look_saved[]=L"Saving the look as ";
// The DWM page (S6).
inline constexpr wchar_t dwm_declined[]=L"The administrator prompt was declined: the change is saved, and used from the next sign-in. ";
inline constexpr wchar_t dwm_last[]=L"The last change: ";
inline constexpr wchar_t rule_bad[]=L"A rule's value is one word: letters, digits and . _ - + # @ ! ~ { } ( ) [ ] :";
inline constexpr wchar_t rule_remove[]=L"Remove the rule ";
inline constexpr wchar_t dwm_s_switch[]=L"The switch: ";
// The Set up and About pages (S7).
inline constexpr wchar_t setup_windows[]=L"Windows: build ";
inline constexpr wchar_t setup_windows_ok[]=L", supported.";
inline constexpr wchar_t setup_windows_bad[]=L": the glass runs only on builds 22631, 26100, 26200 and 26300 (23H2 to 26H2).";
inline constexpr wchar_t setup_pwsh_ok[]=L"PowerShell 7: ";
inline constexpr wchar_t setup_pwsh_missing[]=L"PowerShell 7 (pwsh) was not found: install it first.";
inline constexpr wchar_t setup_package[]=L"This release: ";
inline constexpr wchar_t setup_no_package[]=L"No release folder here: set up from an extracted release (its manifest.json names the builds), or with startup.ps1 as INSTALL.md shows.";
inline constexpr wchar_t setup_working[]=L"Setting up: the folder unblocked, the shell glass made readable, the install, then the start. This takes a minute or two.";
inline constexpr wchar_t setup_not_in_release[]=L" (not in this release)";
inline constexpr wchar_t about_version[]=L"Liquid Glass ";
inline constexpr wchar_t about_development[]=L"a development build";
inline constexpr wchar_t about_taskbar[]=L"The taskbar glass: ";
inline constexpr wchar_t about_shell[]=L"The shell glass: ";
inline constexpr wchar_t about_dwm[]=L"The DWM part: ";
inline constexpr wchar_t about_panel[]=L"This panel: ";
inline constexpr wchar_t about_none[]=L"not included";
inline constexpr wchar_t about_not_set_up[]=L"Not set up yet.";
inline constexpr wchar_t removing[]=L"Removing: the sign-in start and the DWM part, then the glass is stopped. Stopping can take a few minutes.";
inline constexpr wchar_t remove_not_done[]=L"Nothing was removed, and the glass runs on: taking out the DWM part needs administrator rights, and that step did not go through (a declined prompt does this). ";
inline constexpr wchar_t removed_title[]=L"Liquid Glass is removed";
inline constexpr wchar_t removed_text[]=L"Liquid Glass is removed: the sign-in start, the Start menu entry and the DWM part are gone, and the glass is stopped.\n\nSign out and back in before you delete its folder: Explorer and the shell hosts keep the glass's files in use until they restart.\n\nYour settings stay in %LOCALAPPDATA%\\LiquidGlass until you delete it.";
inline constexpr wchar_t dwm_s_in[]=L"; in DWM now: ";
inline constexpr wchar_t dwm_s_blind[]=L" (it has seen no Acrylic pass: Blind)";
inline constexpr wchar_t dwm_s_unpinned[]=L"\nNot pinned: ";
inline constexpr wchar_t dwm_s_unpinned_end[]=L". This release has no pins for these DWM files, which a Windows update brought, so the DWM part stays out of DWM. A newer release with pins for them brings it back.";
inline constexpr wchar_t dwm_s_titles[]=L"Title bars: ";
inline constexpr wchar_t dwm_s_helper[]=L"; the helper: ";
inline constexpr wchar_t dwm_s_running[]=L"running";
inline constexpr wchar_t dwm_s_not_running[]=L"not running";
inline constexpr wchar_t dwm_s_look[]=L"The look: blur ";
inline constexpr wchar_t dwm_s_frost[]=L", frost ";
inline constexpr wchar_t dwm_s_defaults[]=L" (the defaults)";
inline constexpr wchar_t dwm_s_rules[]=L"Rules: ";
inline constexpr wchar_t on_cap[]=L"On";
inline constexpr wchar_t off_cap[]=L"Off";
// The Status page's cards and the status report (S8: their words moved here from panel.cpp).
inline constexpr wchar_t st_report[]=L" status\n";
inline constexpr wchar_t st_keeper[]=L"The keeper: ";
inline constexpr wchar_t st_running[]=L"running";
inline constexpr wchar_t st_not_running[]=L"not running";
inline constexpr wchar_t st_phase[]=L", phase ";
inline constexpr wchar_t st_none[]=L"none";
inline constexpr wchar_t st_sessions[]=L" sessions, ";
inline constexpr wchar_t st_early[]=L" ended early in a row";
inline constexpr wchar_t st_last[]=L"Last: ";
inline constexpr wchar_t st_since[]=L"Since: ";
inline constexpr wchar_t st_build[]=L"Build: ";
inline constexpr wchar_t st_drawing[]=L"Drawing: ";
inline constexpr wchar_t st_frames[]=L" frames; ";
inline constexpr wchar_t st_fps_most[]=L" frames a second at most (";
inline constexpr wchar_t st_on_battery[]=L", on battery";
inline constexpr wchar_t st_backdrop[]=L"Backdrop: ";
inline constexpr wchar_t st_still[]=L"still";
inline constexpr wchar_t st_live[]=L"live";
inline constexpr wchar_t st_asked[]=L" (asked: ";
inline constexpr wchar_t st_why_virtual[]=L" a virtual display;";
inline constexpr wchar_t st_why_remote[]=L" a remote session;";
inline constexpr wchar_t st_why_recording[]=L" a screen recording;";
inline constexpr wchar_t st_why_fullscreen[]=L" a full-screen app;";
inline constexpr wchar_t st_still_because[]=L"Still because of:";
inline constexpr wchar_t st_no_session[]=L"No session is running.";
inline constexpr wchar_t st_not_started[]=L"Not started.";
inline constexpr wchar_t st_not_installed[]=L"Not installed.";
inline constexpr wchar_t st_dwm_switch[]=L"Switch: ";
inline constexpr wchar_t st_dwm_titles[]=L"; title bars: ";
inline constexpr wchar_t st_dwm_in[]=L"In DWM: ";
inline constexpr wchar_t st_dwm_blind[]=L"; Blind (no Acrylic pass seen)";
inline constexpr wchar_t st_dwm_unpinned[]=L"; no pin in this release for ";
inline constexpr wchar_t st_consent_saved[]=L"; consent saved, ";
inline constexpr wchar_t st_fps[]=L" frames a second";
inline constexpr wchar_t st_not_set_up[]=L"; not set up";
inline constexpr wchar_t fps_note_set_up[]=L"Set up at ";
inline constexpr wchar_t fps_note_caps[]=L" frames a second; Visual first caps it at the display's refresh, Power saver at 60.";
inline constexpr wchar_t on_word[]=L"on";
inline constexpr wchar_t off_word[]=L"off";
inline constexpr wchar_t yes_word[]=L"yes";
inline constexpr wchar_t no_word[]=L"no";
}
