// The tray panel's icon (0.2.1-preview.1, S3): drawn in code at the exact pixel size Windows asks for, so one painter
// gives every size, both taskbar themes and the four states. Plain CPU work on a few hundred pixels: 4x4 samples a
// pixel, a signed distance for the shape (in pixels) for the rim's width and the light's direction.
// Output: straight-alpha BGRA, top row first. The design follows the glass's corners (the owner, 2026-12-10): the tile
// for classic corners, the bead for round ones (design_for_radius).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lg_icon {

enum class Design { tile=0, bead=1 };
// classic corners (style.ps1 set corners=classic: radius 8) give the tile; round ones (radius 70 by default) the bead.
inline Design design_for_radius(float radius) { return radius<24.0F ? Design::tile : Design::bead; }
enum class State { on=0, starting=1, paused=2, attention=3 };

struct Rgba { float r,g,b,a; };

// Signed distance in unit space (0..1 across the icon, y down), negative inside.
inline float circle(float x,float y,float cx,float cy,float r) { return std::hypot(x-cx,y-cy)-r; }
inline float round_box(float x,float y,float cx,float cy,float hx,float hy,float r) {
    const float qx=std::fabs(x-cx)-hx+r, qy=std::fabs(y-cy)-hy+r;
    return std::hypot(std::max(qx,0.0F),std::max(qy,0.0F))+std::min(std::max(qx,qy),0.0F)-r;
}
inline float shape(Design d,float x,float y) {
    return d==Design::tile ? round_box(x,y,0.5F,0.5F,0.38F,0.38F,0.14F) : circle(x,y,0.5F,0.5F,0.40F);
}

// dark: the taskbar is dark (light glyph). Pixels in, BGRA out.
inline std::vector<uint32_t> paint(Design design,State state,bool dark,int size) {
    std::vector<uint32_t> out(size_t(size)*size_t(size),0);
    const float px=1.0F/float(size);                                // one pixel in unit space
    const float rim=std::max(1.0F,float(size)/16.0F)*px;            // the rim: 1 px at 16, 2 px at 32
    // The light comes from the top left.
    const float lx=-0.62F, ly=-0.78F;
    // Colours by theme: the glass's body and its rim, and the accent of "on".
    const Rgba body=dark ? Rgba{1,1,1,0.20F} : Rgba{0.08F,0.10F,0.14F,0.13F};
    const Rgba edge=dark ? Rgba{1,1,1,0.92F} : Rgba{0.10F,0.11F,0.13F,0.78F};
    const Rgba accent=dark ? Rgba{0.38F,0.80F,1.0F,1} : Rgba{0.0F,0.40F,0.75F,1};
    const bool filled=state!=State::paused;
    const float fill_scale=state==State::starting ? 0.45F : 1.0F;
    const float accent_mix=state==State::on || state==State::attention ? 0.80F : 0.0F;
    // The attention badge: an amber dot at the bottom right, cut clear of the glass by a gap.
    const float bx=0.78F, by=0.78F, br=0.19F, gap=std::max(1.0F,float(size)/20.0F)*px;
    constexpr int n=4;
    for(int j=0;j<size;++j) for(int i=0;i<size;++i) {
        float r=0,g=0,b=0,a=0;                                       // premultiplied sum
        for(int sj=0;sj<n;++sj) for(int si=0;si<n;++si) {
            const float x=(float(i)+(float(si)+0.5F)/n)*px, y=(float(j)+(float(sj)+0.5F)/n)*px;
            Rgba c{0,0,0,0};
            const bool badge=state==State::attention;
            const float db=badge ? circle(x,y,bx,by,br) : 1.0F;
            if(badge && db<=0) { c={1.0F,0.72F,0.0F,1.0F}; }
            else if(!(badge && db<=gap)) {
                const float d=shape(design,x,y);
                if(d<=0) {
                    // The normal from the distance's gradient, for the rim's light.
                    const float e=px*0.5F;
                    float nx=shape(design,x+e,y)-shape(design,x-e,y), ny=shape(design,x,y+e)-shape(design,x,y-e);
                    const float len=std::hypot(nx,ny); if(len>0) { nx/=len; ny/=len; }
                    const float facing=nx*lx+ny*ly;                     // 1 where the edge faces the light
                    if(d>-rim) {
                        // The rim: on a dark taskbar bright toward the light and softer away from it; on a light
                        // taskbar dark, deepest away from the light.
                        const float k=dark ? std::clamp(0.62F+0.38F*facing,0.35F,1.0F) : std::clamp(0.78F-0.30F*facing,0.45F,1.0F);
                        c={edge.r,edge.g,edge.b,edge.a*(state==State::paused ? 0.80F : k)};
                    } else if(!dark && d>-2*rim && facing>0.35F && filled) {
                        c={1,1,1,0.80F};                                    // a light line inside the lit edge
                    } else if(filled) {
                        // The body: lighter at the top, with the accent mixed in for on and attention.
                        const float t=std::clamp(y,0.0F,1.0F);
                        const float alpha=body.a*(1.25F-0.7F*t)*fill_scale+accent_mix*(dark ? 0.62F : 0.55F)*(1.1F-0.35F*t)*fill_scale;
                        c={body.r+(accent.r-body.r)*accent_mix,body.g+(accent.g-body.g)*accent_mix,body.b+(accent.b-body.b)*accent_mix,alpha};
                        // A highlight near the top left, as a lens catches the light.
                        const float h=circle(x,y,0.38F,0.36F,0.09F);
                        if(h<0) { const float k=std::clamp(-h/(px*1.5F),0.0F,1.0F)*0.85F; c={c.r+(1-c.r)*k,c.g+(1-c.g)*k,c.b+(1-c.b)*k,c.a+(1-c.a)*k}; }
                    }
                }
            }
            r+=c.r*c.a; g+=c.g*c.a; b+=c.b*c.a; a+=c.a;
        }
        const float inv=1.0F/(n*n); r*=inv; g*=inv; b*=inv; a*=inv;
        if(a<=0.0F) continue;
        auto byte=[](float v){ return uint32_t(std::clamp(v,0.0F,1.0F)*255.0F+0.5F); };
        out[size_t(j)*size+size_t(i)]=(byte(a)<<24)|(byte(r/a)<<16)|(byte(g/a)<<8)|byte(b/a);
    }
    return out;
}

} // namespace lg_icon
