// The Look page's style keys (0.2.1-preview.1, S5; the table in tray-panel-s1-2026-12-10.md): for each, what kind of
// control it has, its range and step, what is sent, and how it is read from and set in a style. The window builds its
// rows from this table, and the tray checks every value against it before it goes on a command line. The ranges are
// the runtime's own (glass_style.hpp, normalize); the steps are the panel's.
#pragma once
#include "glass_style.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <string>
#include <string_view>

namespace lg_look {
enum class Kind { slider, choice, toggle };
enum class Group { material, edge, shape, light, nested, task_view, explorer, advanced };
inline constexpr wchar_t const* group_keys[]{L"material",L"edge",L"shape",L"light",L"nested",L"task_view",L"explorer",L"advanced"};
using Style=lg_style::GlassStyle;
struct Key {
    wchar_t const* key; Kind kind; Group group;
    float min, max, step;                 // sliders
    wchar_t const* values[4]; int count;  // choices and toggles: what is sent for 0, 1, ... (a toggle: off, on)
    bool look;                            // part of a look: Defaults sets it (follow is how the runtime works, with_look)
    bool hyperbolic_only;                 // shown only with the hyperbolic edge profile
    float (*get)(Style const&);
    void (*set)(Style&,float);
};
#define LG_LOOK_FLOAT(m) [](Style const& s){ return s.m; }, [](Style& s,float v){ s.m=v; }
#define LG_LOOK_UINT(m) [](Style const& s){ return float(s.m); }, [](Style& s,float v){ s.m=std::uint32_t(v); }
inline const Key keys[]{
    // Material.
    {L"ior",Kind::slider,Group::material,1.0F,4.5F,0.01F,{},0,true,false,LG_LOOK_FLOAT(ior)},
    {L"thickness",Kind::slider,Group::material,0.0F,180.0F,1.0F,{},0,true,false,LG_LOOK_FLOAT(thickness)},
    {L"roughness",Kind::slider,Group::material,0.0F,8.0F,0.1F,{},0,true,false,LG_LOOK_FLOAT(roughness)},
    {L"dispersion",Kind::slider,Group::material,0.0F,1.2F,0.005F,{},0,true,false,LG_LOOK_FLOAT(dispersion)},
    {L"tint",Kind::slider,Group::material,0.0F,0.45F,0.01F,{},0,true,false,LG_LOOK_FLOAT(tint)},
    {L"tint_mode",Kind::choice,Group::material,0,1,1,{L"follow-theme",L"inverted"},2,true,false,LG_LOOK_UINT(inverted_tint)},
    {L"light_tint",Kind::slider,Group::material,0.0F,255.0F,1.0F,{},0,true,false,LG_LOOK_FLOAT(light_tint)},
    {L"reflection",Kind::slider,Group::material,0.0F,2.0F,0.05F,{},0,true,false,LG_LOOK_FLOAT(reflection)},
    {L"refraction",Kind::toggle,Group::material,0,1,1,{L"0",L"1"},2,true,false,LG_LOOK_UINT(refraction)},
    // Edge.
    {L"profile",Kind::choice,Group::edge,0,3,1,{L"bevel",L"rounded",L"soft",L"hyperbolic"},4,true,false,
        [](Style const& s){ return float(unsigned(s.profile)); },[](Style& s,float v){ s.profile=lg_style::Profile(unsigned(v)); }},
    {L"shoulder",Kind::slider,Group::edge,2.0F,140.0F,0.5F,{},0,true,true,LG_LOOK_FLOAT(shoulder)},
    {L"edge",Kind::slider,Group::edge,0.0F,0.8F,0.01F,{},0,true,true,LG_LOOK_FLOAT(edge)},
    {L"bias",Kind::slider,Group::edge,0.03F,4.0F,0.01F,{},0,true,true,LG_LOOK_FLOAT(bias)},
    {L"exponent",Kind::slider,Group::edge,1.0F,6.0F,0.1F,{},0,true,true,LG_LOOK_FLOAT(exponent)},
    {L"front",Kind::slider,Group::edge,0.0F,1.0F,0.01F,{},0,true,true,LG_LOOK_FLOAT(front)},
    {L"scene_distance",Kind::slider,Group::edge,0.0F,2000.0F,1.0F,{},0,true,false,LG_LOOK_FLOAT(scene_distance)},
    // Shape.
    {L"radius",Kind::slider,Group::shape,0.0F,120.0F,1.0F,{},0,true,false,LG_LOOK_FLOAT(radius)},
    {L"hover_drop",Kind::choice,Group::shape,0,2,1,{L"0",L"1",L"2"},3,true,false,LG_LOOK_UINT(hover_drop)},
    {L"island_merge",Kind::slider,Group::shape,0.0F,120.0F,1.0F,{},0,true,false,LG_LOOK_FLOAT(island_merge)},
    {L"pill_merge",Kind::slider,Group::shape,0.0F,120.0F,1.0F,{},0,true,false,LG_LOOK_FLOAT(pill_merge)},
    {L"island_padding",Kind::slider,Group::shape,0.0F,40.0F,1.0F,{},0,true,false,LG_LOOK_FLOAT(island_padding)},
    // Light.
    {L"light_x",Kind::slider,Group::light,-4000.0F,12000.0F,10.0F,{},0,true,false,LG_LOOK_FLOAT(light_x)},
    {L"light_y",Kind::slider,Group::light,-4000.0F,12000.0F,10.0F,{},0,true,false,LG_LOOK_FLOAT(light_y)},
    // Nested surfaces (hover).
    {L"compact_roughness",Kind::slider,Group::nested,0.0F,1.0F,0.01F,{},0,true,false,LG_LOOK_FLOAT(compact_roughness)},
    {L"compact_tint",Kind::slider,Group::nested,0.0F,1.0F,0.01F,{},0,true,false,LG_LOOK_FLOAT(compact_tint)},
    {L"compact_depth",Kind::slider,Group::nested,0.0F,1.0F,0.01F,{},0,true,false,LG_LOOK_FLOAT(compact_depth)},
    // Task View.
    {L"backdrop_blur",Kind::toggle,Group::task_view,0,1,1,{L"0",L"1"},2,true,false,LG_LOOK_UINT(backdrop_blur)},
    {L"follow",Kind::toggle,Group::task_view,0,1,1,{L"0",L"1"},2,false,false,LG_LOOK_UINT(follow)},
    // File Explorer windows with the DWM fake glass: which parts take its tint (bits: 1 the title rows, 2 the frosted part).
    {L"fake_tint",Kind::choice,Group::explorer,0,3,1,{L"0",L"1",L"2",L"3"},4,true,false,LG_LOOK_FLOAT(fake_tint)},
    // Advanced.
    {L"edge_mirror",Kind::toggle,Group::advanced,0,1,1,{L"0",L"1"},2,true,false,LG_LOOK_UINT(edge_mirror)},
};
#undef LG_LOOK_FLOAT
#undef LG_LOOK_UINT
inline constexpr size_t key_count=std::size(keys);

inline Key const* find(std::wstring_view name) { for(auto const& k:keys) if(name==k.key) return &k; return nullptr; }
// A slider's value on its step (a value typed in, or one read back, is kept as it is).
inline float snap(Key const& k,double v) { return float(std::round(v/double(k.step))*double(k.step)); }
// The value as it is sent and saved: a choice or toggle by what it sends, a number in the range, as the runtime prints
// it (six significant digits), so that the profiles' "changed" check sees a value sent back as the same.
inline std::wstring value_text(Key const& k,float v) {
    if(k.kind!=Kind::slider) { const long i=std::lround(std::isfinite(v) ? v : 0.0F); return k.values[std::clamp<long>(i,0,k.count-1)]; }
    if(!std::isfinite(v)) v=k.min;
    v=std::clamp(v,k.min,k.max); if(std::fabs(v)<1e-6F) v=0.0F;
    wchar_t text[32]{}; swprintf(text,std::size(text),L"%g",double(v)); return text;
}
// A value from a command or the saved style: a choice or toggle by what it sends, or a number, kept in the range.
inline bool parse(Key const& k,std::wstring_view text,float& out) {
    for(int i=0;i<k.count;++i) if(text==k.values[i]) { out=float(i); return true; }
    if(k.kind!=Kind::slider || text.empty() || text.size()>24) return false;
    const std::wstring copy(text); wchar_t* end{}; const float v=std::wcstof(copy.c_str(),&end);
    if(!end || *end || !std::isfinite(v)) return false;
    out=std::clamp(v,k.min,k.max); return true;
}
// The saved style's look keys ("style ior=1.45 thickness=6 ..."), on top of the defaults.
inline Style read_text(std::wstring const& text) {
    Style s; size_t start=0;
    while(start<text.size()) {
        auto end=text.find_first_of(L" \r\n",start); if(end==std::wstring::npos) end=text.size();
        const std::wstring_view token=std::wstring_view(text).substr(start,end-start); start=end+1;
        const auto eq=token.find(L'='); if(eq==std::wstring_view::npos) continue;
        float v{}; if(auto const* k=find(token.substr(0,eq)); k && parse(*k,token.substr(eq+1),v)) k->set(s,v);
    }
    return lg_style::normalize(s);
}
}
