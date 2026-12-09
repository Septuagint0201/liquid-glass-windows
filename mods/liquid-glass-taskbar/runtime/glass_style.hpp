// Glass style: the personal site's lab properties (glass-lab, profile-lab and
// ui-glass-preset.js). Lengths are CSS px, used as DIPs. Defaults are the site's
// approved B material ("b-single-2026-10-13").
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lg_style {
enum class Profile : std::uint32_t { bevel=0, rounded=1, soft=2, hyperbolic=3 };
enum class Theme : std::uint32_t { system=0, dark=1, light=2 };
// Quality profile (2026-11-17). It sets the frame cap and whether Task View's
// glass follows the windows; the material is a separate matter. custom leaves both to the
// session's own frame-rate command and the style's follow key (scripted test sessions).
//   visual_first  display refresh (the largest supported cap not above it, at least 60), follow on
//   power_saver   60, follow on
// Measurements on 2026-11-17 showed that the first power saver (30, follow off) saved
// too little over 60 and was dropped; what was called balanced is now power_saver and keeps
// its value 2, so a style saved as balanced reads as power_saver.
enum class Quality : std::uint32_t { custom=0, visual_first=1, power_saver=2 };
// Backdrop (2026-11-20): switched in the running session and chosen by the display.
//   live       the screen is captured continuously with the glass excluded from capture, so screen
//              capture and remote viewers do not see the taskbar or its flyouts
//   still      one clean picture is kept and the capture ended, then the exclusion is lifted:
//              screen capture and remote viewers see the glass, over a still backdrop
//   automatic  still when the screen is being watched: the taskbar's display is driven by a
//              virtual adapter (not on PCI: a VDD or a remote-desktop display, watched through
//              screen capture), the session is a remote desktop session or is remotely controlled
// (2026-11-21), or, with backdrop_recording on, an application is capturing
//              the screen; live otherwise. The runtime resolves it to live or still for the surfaces.
enum class Backdrop : std::uint32_t { automatic=0, live=1, still=2 };

struct GlassStyle {
    // Material (glass-lab).
    // Taskbar default D (2026-11-08): the site B material with dispersion 0.05
    // and scene distance 192. site() returns the unmodified site B values.
    // Defaults since 2026-11-30: tint 0.4 (was 0.15), the tint following the theme
    // (was inverted) and light_tint 130 (below).
    float ior{1.45F}, thickness{6.0F}, roughness{1.5F}, dispersion{0.05F}, tint{0.4F};
    std::uint32_t inverted_tint{0}; // 1: light tint on dark theme, dark tint on light theme; 0: follows the theme.
    std::uint32_t refraction{1};
    Profile profile{Profile::hyperbolic};
    // Section curve (profile-lab, hyperbolic only).
    float shoulder{67.68F}, edge{0.18F}, bias{0.438F}, exponent{3.0F}, front{1.0F}, scene_distance{192.0F};
    // Shape and surface.
    float radius{70.0F}, reflection{1.0F};
    // Light in monitor DIPs from its top-left corner (site: viewport (-100,-150)).
    float light_x{-100.0F}, light_y{-150.0F};
    // Compact/nested surfaces (hover): multipliers from the site preset.
    float compact_roughness{0.45F}, compact_tint{0.65F};
    // Taskbar: pills sit close to the island glass (scene distance multiplier), so their
    // refraction stays inside the island instead of repeating its bright rims.
    float compact_depth{1.0F};
    // Taskbar shape (not on the site): smooth-union radius between islands and between
    // pills (0: hard edges), island end padding, and the hover shape (0 native pills, 1 drop,
    // 2 slide: one native-shaped block that slides between slots).
    float island_merge{96.0F}, pill_merge{12.0F}, island_padding{10.0F};
    std::uint32_t hover_drop{1};
    // Mirror the backdrop past the captured edges (0: clamp, as the site does).
    std::uint32_t edge_mirror{1};
    // Task View glass: 1 blurs (and tints, as the native acrylic layer did) the wallpaper the
    // glass refracts; 0 refracts it as captured. Task View's own background is sharp either way.
    // Task View only. Off again by default (2026-11-30): it was set on to blur flyouts, which it never did, and
    // Task View's glass went as blurred as the native layer.
    std::uint32_t backdrop_blur{0};
    // Task View (enabled by default on 2026-11-16): 1 draws each window's glass where its
    // thumbnail is on every tick (the opening flight, drags, scrolls); 0 draws it when the
    // layout has come to rest.
    std::uint32_t follow{1};
    Quality quality{Quality::custom};
    // 1: on battery the active profile is power_saver, whatever is requested (opt-in).
    std::uint32_t battery_saver{0};
    Theme theme{Theme::system};
    Backdrop backdrop{Backdrop::automatic};
    // With backdrop auto (2026-11-21): 1 also takes a screen recording for a reason to keep
    // the still backdrop, so that the recording shows the glass. Seen through Windows' own record
    // of Windows.Graphics.Capture use (the capture consent store's start and stop times); a
    // recorder that reads the screen another way (desktop duplication, GDI) is not seen.
    std::uint32_t backdrop_recording{1};
    // The light tint's grey (0 to 255; key light_tint), the colour the glass is mixed toward by `tint` where
    // the tint is light. On 2026-11-30, the light tint was made greyer to distinguish the glass from white
    // windows behind it: at tint 0.15, 235 gave 252 over white and 150 gave 240. The
    // site's was 0.99, 0.99, 0.97. Appended: a style block from a build without it reads the default.
    float light_tint{130.0F};
    // M6 S4b, the DWM fake glass on File Explorer windows (key fake_tint): which of its two stairs take the fake
    // glass's tint and luminosity layer, as bits: 1 the title rows (tab row and address bar), 2 the frosted stair
    // (toolbar and file area); 3 both (DWMBlurGlass's look), 0 neither. On 2026-12-02 the setting switched from 1
    // (frosted stair untinted) to 2 (title rows untinted). The window's mark (lg_wchrome::mark) passes it along so
    // it switches live. Appended.
    float fake_tint{2.0F};
};
// A style profile is the look alone. These keys are how the runtime works rather than how the
// glass looks, so they stay as they are when a profile or preset is applied: quality,
// battery_saver, follow (part of the quality profile), backdrop and backdrop_recording.
inline GlassStyle with_look(GlassStyle const& current,GlassStyle look) {
    look.quality=current.quality; look.battery_saver=current.battery_saver; look.follow=current.follow; look.backdrop=current.backdrop;
    look.backdrop_recording=current.backdrop_recording;
    return look;
}

struct Range { float min,max; };
// Union of glass-lab slider ranges and glass-profile.js LIMITS.
inline constexpr Range ior_range{1.0F,4.5F}, thickness_range{0.0F,180.0F}, roughness_range{0.0F,8.0F},
    dispersion_range{0.0F,1.2F}, tint_range{0.0F,0.45F}, shoulder_range{2.0F,140.0F}, edge_range{0.0F,0.8F},
    bias_range{0.03F,4.0F}, exponent_range{1.0F,6.0F}, front_range{0.0F,1.0F}, scene_range{0.0F,2000.0F},
    radius_range{0.0F,120.0F}, merge_range{0.0F,120.0F}, padding_range{0.0F,40.0F}, reflection_range{0.0F,2.0F}, light_range{-4000.0F,12000.0F}, compact_range{0.0F,1.0F};

inline float clamp_to(float value,Range range,float fallback) {
    return std::isfinite(value) ? std::clamp(value,range.min,range.max) : fallback;
}

inline GlassStyle normalize(GlassStyle in) {
    const GlassStyle d{}; GlassStyle s=in;
    s.ior=clamp_to(in.ior,ior_range,d.ior); s.thickness=clamp_to(in.thickness,thickness_range,d.thickness);
    s.roughness=clamp_to(in.roughness,roughness_range,d.roughness); s.dispersion=clamp_to(in.dispersion,dispersion_range,d.dispersion);
    s.tint=clamp_to(in.tint,tint_range,d.tint); s.shoulder=clamp_to(in.shoulder,shoulder_range,d.shoulder);
    s.edge=clamp_to(in.edge,edge_range,d.edge); s.bias=clamp_to(in.bias,bias_range,d.bias);
    s.exponent=clamp_to(in.exponent,exponent_range,d.exponent); s.front=clamp_to(in.front,front_range,d.front);
    s.scene_distance=clamp_to(in.scene_distance,scene_range,d.scene_distance); s.radius=clamp_to(in.radius,radius_range,d.radius);
    s.reflection=clamp_to(in.reflection,reflection_range,d.reflection);
    s.light_x=clamp_to(in.light_x,light_range,d.light_x); s.light_y=clamp_to(in.light_y,light_range,d.light_y);
    s.compact_roughness=clamp_to(in.compact_roughness,compact_range,d.compact_roughness);
    s.compact_tint=clamp_to(in.compact_tint,compact_range,d.compact_tint);
    s.light_tint=clamp_to(in.light_tint,Range{0.0F,255.0F},d.light_tint);
    s.fake_tint=std::isfinite(in.fake_tint) ? std::round(std::clamp(in.fake_tint,0.0F,3.0F)) : d.fake_tint;
    s.compact_depth=clamp_to(in.compact_depth,compact_range,d.compact_depth);
    s.island_merge=clamp_to(in.island_merge,merge_range,d.island_merge); s.pill_merge=clamp_to(in.pill_merge,merge_range,d.pill_merge);
    s.island_padding=clamp_to(in.island_padding,padding_range,d.island_padding); s.hover_drop=std::min<std::uint32_t>(in.hover_drop,2); s.edge_mirror=in.edge_mirror ? 1 : 0; s.backdrop_blur=in.backdrop_blur ? 1 : 0; s.follow=in.follow ? 1 : 0; s.battery_saver=in.battery_saver ? 1 : 0;
    s.inverted_tint=in.inverted_tint ? 1 : 0; s.refraction=in.refraction ? 1 : 0; s.backdrop_recording=in.backdrop_recording ? 1 : 0;
    if(std::uint32_t(in.profile)>3) s.profile=d.profile;
    if(std::uint32_t(in.theme)>2) s.theme=d.theme;
    if(std::uint32_t(in.quality)>2) s.quality=d.quality;
    if(std::uint32_t(in.backdrop)>2) s.backdrop=d.backdrop;
    return s;
}
// The profile in force: the requested one, or power_saver on battery when that is opted into.
inline Quality active_quality(GlassStyle const& s,bool on_battery) {
    return s.battery_saver && on_battery && s.quality!=Quality::custom ? Quality::power_saver : s.quality;
}
// The frame cap a profile asks for; 0 for custom (the session's own setting stands).
inline unsigned quality_frame_cap(Quality quality,unsigned display_refresh) {
    switch(quality) {
    case Quality::visual_first: { unsigned cap=60; for(unsigned allowed:{120U,144U,240U}) if(display_refresh+1>=allowed) cap=allowed; return cap; }
    case Quality::power_saver: return 60;
    default: return 0;
    }
}
// The style the surfaces see under a profile: both profiles turn follow on; the rest is as requested.
inline GlassStyle with_quality(GlassStyle s,Quality quality) {
    if(quality!=Quality::custom) s.follow=1;
    return s;
}

// Lab material presets (glass-lab.js). They use the lab's default soft edge profile.
inline GlassStyle lab_preset(float ior,float thickness,float roughness,float dispersion,float tint) {
    GlassStyle s; s.ior=ior; s.thickness=thickness; s.roughness=roughness; s.dispersion=dispersion; s.tint=tint;
    s.profile=Profile::soft; return s;
}
// The approved site B material, unmodified (ui-glass-preset.js).
// The site's original tint (0.15, inverted, a light tint of about 252) is set explicitly here
// because the runtime defaults changed on 2026-11-30.
inline GlassStyle site() { GlassStyle s; s.dispersion=0.10F; s.scene_distance=384.0F; s.tint=0.15F; s.inverted_tint=1; s.light_tint=252.0F; s.backdrop_blur=0; return s; }
inline GlassStyle crystal() { return lab_preset(1.45F,28,0.8F,0.02F,0.08F); }
inline GlassStyle silk()    { return lab_preset(1.36F,22,6.2F,0.005F,0.26F); }
inline GlassStyle liquid()  { return lab_preset(1.68F,62,1.2F,0.025F,0.10F); }
inline GlassStyle prism()   { return lab_preset(1.82F,72,0.4F,0.115F,0.05F); }

// Dark mode (2026-11-30): after Quick Settings testing, apply the same rule to all glass, including the taskbar. The
// inverted tint (the site's default) gave a light tint in dark mode, under text that follows the theme and
// goes white. In dark mode every glass takes the dark tint, at least dark_min_tint of it; light mode keeps the
// style's tint and tint mode.
inline constexpr float dark_min_tint=0.4F;
inline bool tint_inverted(GlassStyle const& s,bool dark_theme) { return s.inverted_tint!=0 && !dark_theme; }
inline float tint_amount(GlassStyle const& s,bool dark_theme) { return dark_theme && s.tint<dark_min_tint ? dark_min_tint : s.tint; }
// Tint colour (site main()): mix(light, dark, darkTint).
inline void tint_color(bool dark_theme,bool inverted,float light_grey,float (&rgb)[3]) {
    const float dark_tint=inverted ? (dark_theme ? 0.0F : 1.0F) : (dark_theme ? 1.0F : 0.0F);
    // The light tint: the style's grey (light_tint, 0 to 255).
    const float g=light_grey/255.0F; const float light_rgb[3]{g,g,g}, dark_rgb[3]{0.055F,0.065F,0.1F};
    for(int i=0;i<3;++i) rgb[i]=light_rgb[i]+(dark_rgb[i]-light_rgb[i])*dark_tint;
}
}
