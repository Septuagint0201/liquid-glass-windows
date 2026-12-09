// M6 S4: the first liquid glass for a window's backdrop inside DWM. Stands in for DWM's Mica pass (dwmcore 6060),
// so it has that pass's signature: SV_Position, COLOR0 (w = opacity), projective TEXCOORD0; texture0/sampler0;
// SamplerData's first float4 is the rectangle of texture0 that belongs to this window's backdrop (the UV clamp).
// texture0 is what DWM already gives Mica: the blurred wallpaper under the window.
//
// Self-contained (no baked maps, unlike the taskbar's optical_glass_ps.hlsl): the shape is a rounded rectangle
// over the window's rectangle (GlassFrame, b12); the UV's screen-space derivatives turn pixel offsets into UV. Near the rim
// the backdrop is bent inward along the edge's normal (a bevel), with a slight split of red and blue; a rim light
// and a light neutral tint finish it. Output is premultiplied, as DWM's: (rgb, 1) times the opacity.
#ifndef LG_FRAME_SLOT
#define LG_FRAME_SLOT b12
#endif
Texture2D texture0 : register(t0);
SamplerState sampler0 : register(s0);
cbuffer SamplerData : register(b0) { float4 clamp_rect; };
// Ours, bound by the adapter (b12): the window's visible rectangle in screen pixels (left, top, right, bottom).
// The Mica pass draws with a full-screen viewport, so SV_Position is in screen pixels too. For Mica, DWM's clamp
// rectangle is the whole wallpaper texture, so the window's edges come from here.
// S4b: DWM also draws Acrylic's pass into targets other than the screen (the window's own surface while it opens, a
// 64x64 one), each with a viewport at 0,0, so the adapter gives the rectangle in the bound target's pixels, and
// shape.x = 1 where it cannot place the window there. (Acrylic's UV clamp rectangle is no help: it is over 127 px
// larger than the window each way, the blur's margin.)
// S4b's two stairs (fake_ps only): shape.y = the window's title rows' height in px from its top (0: none, all of it
// frosted), shape.z = the extra blur below them in px (0: none). DWM's blur is the clearer stair's.
// shape.w (fake_ps only): flags, 1 the window in dark mode (its tint black, else white), 2 its frosted stair untinted,
// 4 its title rows untinted (no tint or luminosity layer there; style key fake_tint, 2026-12-02),
// 8 the window's own surface while DWM animates it (a soft gradient, below), 16 the title rows clear.
cbuffer GlassFrame : register(LG_FRAME_SLOT) { float4 window_rect; float4 shape; };

struct PSIn {
    float4 position : SV_Position;
    float4 color : COLOR0;
    float4 uv : TEXCOORD0;
};

#ifdef LG_FAKE
// M6 S4b, the fake glass (built as fake_ps): in place of DWM's Acrylic pass, whose texture0 is DWM's own blurred
// host backdrop (what lies behind the window), with a thin bevel and the rim light.
// The 2026-11-30 preset uses the two Acrylic layers configured in DWMBlurGlass:
// a luminosity layer at 0.1 and a tint of 100/255, white in light mode and black in dark (shape.w).
static const float k_radius = 8.0;
static const float k_bevel = 20.0;
static const float k_bend = 14.0;
static const float k_split = 0.06;
static const float k_rim = 0.26;
static const float k_luminosity = 0.10;
static const float k_tint_amount = 100.0 / 255.0;
#else
static const float k_radius = 8.0;       // px, Windows 11's window corners
static const float k_bevel = 28.0;       // px from the rim over which the backdrop bends
static const float k_bend = 22.0;        // px: how far the backdrop is pulled at the rim
static const float k_split = 0.08;       // share of the bend by which red and blue part
static const float k_rim = 0.22;         // rim light strength
static const float3 k_tint = float3(0.96, 0.97, 1.0);
static const float k_tint_amount = 0.10;
#endif

// Signed distance to a rounded rectangle of half size `half_size`, centred at 0 (negative inside).
float rounded_box(float2 p, float2 half_size, float r) {
    float2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float3 sample_backdrop(float2 uv) {
    return texture0.SampleLevel(sampler0, clamp(uv, clamp_rect.xy, clamp_rect.zw), 0).rgb;
}

#ifdef LG_FAKE
// The frosted stair: DWM's blurred backdrop blurred on by `sigma` px, a Gaussian over 64 taps on a golden-angle
// (Vogel) disk out to 2 sigma. DWM's own blur (4 px by default) smooths between the taps: at 15 px they
// are about 6 px apart (32 taps left 9 px, a faint ghost of sharp edges).
float3 frosted(float2 uv, float2 uv_per_px, float sigma) {
    static const int k_taps = 64;
    float3 acc = 0; float wsum = 0;
    [unroll] for (int k = 0; k < k_taps; ++k) {
        const float r = 2.0 * sqrt((k + 0.5) / k_taps);          // in sigmas
        const float a = k * 2.39996323;                         // the golden angle
        const float2 o = float2(cos(a), sin(a)) * r * sigma;    // px
        const float w = exp(-0.5 * r * r);
        acc += w * sample_backdrop(uv + o * uv_per_px); wsum += w;
    }
    return acc / wsum;
}
#endif

float4 main(PSIn i) : SV_Target {
    float2 uv = i.uv.xy / i.uv.z;
    // Pixels per unit of UV, from how far the UV moves per screen pixel.
    float2 uv_per_px = float2(length(float2(ddx(uv.x), ddy(uv.x))), length(float2(ddx(uv.y), ddy(uv.y))));
    uv_per_px = max(uv_per_px, 1e-7);
    float2 size_px = window_rect.zw - window_rect.xy;
    float2 p = i.position.xy - 0.5 * (window_rect.xy + window_rect.zw);    // px from the window's centre
    const float scale = 1.0;

    float d = rounded_box(p, 0.5 * size_px, k_radius * scale);                   // <= 0 inside
#ifdef LG_DEBUG_RAW
    // Debug: texture0 as sampled here, untinted: whether the UV reaches the backdrop's detail.
    return float4(sample_backdrop(uv), 1.0) * i.color.w;
#endif
#ifdef LG_DEBUG_SHAPE
    // Debug (fake_ps): the frame as read, for decoding from a grab. Red = shape.w / 32, green = shape.y / 1024
    // (1 for the whole window), blue = shape.z / 32; the window's left edge in the first 8 px of each row as red only
    // (window_rect.x / 4096).
    if (i.position.x - window_rect.x < 8.0 && i.position.x >= window_rect.x) return float4(window_rect.x / 4096.0, 0, 0, 1) * i.color.w;
    return float4(saturate(shape.w / 32.0), saturate(shape.y / 1024.0), saturate(shape.z / 32.0), 1) * i.color.w;
#endif
#ifdef LG_DEBUG_FRAME
    // Debug (fake_ps): which path this pixel takes. Red = flag 8 (a surface: the soft gradient), green = the frosted
    // stair, blue = no shape (shape.x).
    {
        const uint fl = (uint)(shape.w + 0.5);
        const bool fr = shape.x < 0.5 && shape.z > 0.5 && (i.position.y - window_rect.y) >= shape.y;
        return float4((fl & 8) ? 1 : 0, fr ? 1 : 0, shape.x > 0.5 ? 1 : 0, 1) * i.color.w;
    }
#endif
#ifdef LG_DEBUG_COORDS
    // Debug: red = across the rectangle, green = down it, blue = 1 inside; shows whether SV_Position and the
    // rectangle share a space.
    return float4(saturate(p.x / max(size_px.x, 1) + 0.5), saturate(p.y / max(size_px.y, 1) + 0.5), d <= 0 ? 1 : 0, 1) * i.color.w;
#endif
    float inside = saturate(-d / (k_bevel * scale));                               // 0 at the rim, 1 past the bevel
    if (shape.x > 0.5) inside = 1.0;   // the adapter could not place the window in this target: no bevel, no rim
    // The edge normal from the distance field (finite differences, 1 px).
    float2 n = float2(rounded_box(p + float2(1, 0), 0.5 * size_px, k_radius * scale) - rounded_box(p - float2(1, 0), 0.5 * size_px, k_radius * scale),
                      rounded_box(p + float2(0, 1), 0.5 * size_px, k_radius * scale) - rounded_box(p - float2(0, 1), 0.5 * size_px, k_radius * scale));
    n = length(n) > 1e-4 ? normalize(n) : float2(0, 0);

    // The bevel: strongest at the rim, gone past k_bevel; the backdrop is pulled from further inside.
    float bend = k_bend * (1.0 - inside) * (1.0 - inside);
    float2 pull = -n * bend * uv_per_px;
    float3 c;
#ifdef LG_FAKE
    // Below the title rows (all of the window when none were found): the frosted stair; the bevel bends it too.
    const bool frost = shape.x < 0.5 && shape.z > 0.5 && (i.position.y - window_rect.y) >= shape.y;
    // The title rows clear (flag 16): the taskbar runtime's glass covers them in its glass mode, and where that is
    // not up what is behind the window shows. In the window's own surface (flag 8, while DWM animates it) they are
    // left transparent: the surface is blended over the screen. On the screen DWM writes this pass without
    // blending, so transparent came out black (VM, 2026-12-02); there they are the backdrop as DWM blurred it
    // (the clearer stair's 4 px), with no tint and no rim.
    if ((((uint)(shape.w + 0.5)) & 16) && shape.x < 0.5 && !frost) {
        if (((uint)(shape.w + 0.5)) & 8) return float4(0, 0, 0, 0);
        return float4(sample_backdrop(uv), 1.0) * i.color.w;
    }
    if (((uint)(shape.w + 0.5)) & 8) {
        // The window's own surface, which DWM stretches and crossfades while the window opens, is maximized or
        // restored: stretching a detailed backdrop produced a smear during motion (2026-12-02).
        // A flat colour avoided smearing but lost the backdrop's variation, so use a soft gradient:
        // 8x8 points spread over the window, blended by a Gaussian of 0.9 cells around this pixel, so the frost's
        // colours stay where they are with no detail to stretch. The frosted detail comes back when the window is
        // drawn on the screen again.
        const float2 cell = size_px / 8.0;
        const float2 rel = i.position.xy - window_rect.xy;
        float3 acc = 0; float wsum = 0;
        [unroll] for (int gy = 0; gy < 8; ++gy) [unroll] for (int gx = 0; gx < 8; ++gx) {
            const float2 node = (float2(gx, gy) + 0.5) * cell;
            const float2 d = (node - rel) / max(cell, 1.0);
            const float w = exp(-0.5 * dot(d, d) / 0.81);
            acc += w * sample_backdrop(uv + (window_rect.xy + node - i.position.xy) * uv_per_px); wsum += w;
        }
        c = acc / max(wsum, 1e-4);
    } else if (frost) {
        c = frosted(uv + pull, uv_per_px, shape.z);
    } else
#endif
    {
        c.g = sample_backdrop(uv + pull).g;
        c.r = sample_backdrop(uv + pull * (1.0 + k_split)).r;
        c.b = sample_backdrop(uv + pull * (1.0 - k_split)).b;
    }

    // A light from the upper left: the rim facing it brightens, the opposite rim a little less.
    float facing = saturate(dot(n, normalize(float2(-0.6, -0.8))) * 0.5 + 0.5);
    float rim = k_rim * pow(1.0 - inside, 3.0) * (0.45 + 0.55 * facing);
#ifdef LG_FAKE
    const uint flags = (uint)(shape.w + 0.5);
    if (frost ? (flags & 2) : (flags & 4)) {
        c += rim;   // this stair untinted: the backdrop as blurred, with the rim light
    } else {
        const float3 tint = (flags & 1) ? float3(0, 0, 0) : float3(1, 1, 1);
        // The luminosity layer: the backdrop's colour moved to the tint's luminance (a luminosity blend), at 0.1.
        static const float3 k_luma = float3(0.299, 0.587, 0.114);
        const float3 at_tint = saturate(c + (dot(tint, k_luma) - dot(c, k_luma)));
        c = lerp(c, at_tint, k_luminosity);
        c = lerp(c, tint, k_tint_amount) + rim;
    }
#else
    c = lerp(c, k_tint, k_tint_amount) + rim;
#endif
    return float4(saturate(c), 1.0) * i.color.w;
}
