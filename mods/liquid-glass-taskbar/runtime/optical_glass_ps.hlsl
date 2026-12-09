// Per-frame optical glass: samples the scene where optical_bake_ps.hlsl traced each
// wavelength, softens it as the site does (9-tap, roughness in CSS px), tints, adds the
// baked lighting plus the pointer hotspot. Two stages, as the site's nested surfaces:
//   stage 0 (islands): Scene = captured backdrop; writes opaque mix(scene, glass) and
//            coverage to an intermediate.
//   stage 1 (compact pills): Scene = the stage-0 intermediate, so pills refract the island
//            glass; writes the final premultiplied colour for the swap chain, using
//            Original (the captured backdrop) to remove what DWM composites behind.
Texture2D Scene : register(t0);
Texture2D<float4> RedGreen : register(t1);
Texture2D<float4> BlueCover : register(t2);
Texture2D<float4> Lighting : register(t3);
Texture2D Original : register(t4);
SamplerState LinearClamp : register(s0);
cbuffer Frame : register(b0)
{
    float4 TintColor;  // rgb tint colour, a tint amount
    float4 Params;     // dpi scale, roughness (CSS px), inverse scene size xy
    float4 Stage;      // x stage, yz pointer (CSS px, texture space), w mirror edges
    float4 Hover[2];   // per-surface hover amount (8 surfaces)
    float4 Presence[2];// per-surface presence (native highlight fade), 1 for islands
    float4 Map;        // x: texture row of map row 0 (device px), y: first row of the mirrored area
    float4 Attention[2];   // per-surface: 1 when the taskbar button asks for attention (8 surfaces)
    float4 AttentionColor; // rgb: Windows' attention colour, a: how far such glass is tinted
};

float3 sampleScene(float2 css)
{
    float2 px = css * Params.x;
    // Stage.w: rays that leave the taskbar's own pixels (rows Map.x..bottom; the rows above
    // only repeat the bar's top row, by the taskbar-only source policy) are mirrored back
    // into the bar, like a reflection, instead of smearing that repeated row into stripes.
    // 0 clamps, as the site does.
    if (Stage.w > 0.5)
    {
        const float2 lo = float2(0.0, Map.y), size = float2(1.0 / Params.z, 1.0 / Params.w) - lo;
        float2 t = abs(px - lo);
        t = fmod(t, 2.0 * size);
        t = t > size ? 2.0 * size - t : t;
        px = lo + t;
    }
    const float2 uv = px * Params.zw;
    const float2 halfTexel = 0.5 * Params.zw;
    return Scene.SampleLevel(LinearClamp, clamp(uv, halfTexel, 1.0 - halfTexel), 0).rgb;
}

float3 softened(float2 p, float spread)
{
    float3 c = sampleScene(p);
    if (spread < 0.05) return c;
    c *= 0.2;
    c += sampleScene(p + float2(1.0, 0.0) * spread) * 0.1;
    c += sampleScene(p + float2(-1.0, 0.0) * spread) * 0.1;
    c += sampleScene(p + float2(0.0, 1.0) * spread) * 0.1;
    c += sampleScene(p + float2(0.0, -1.0) * spread) * 0.1;
    c += sampleScene(p + float2(0.707, 0.707) * spread) * 0.1;
    c += sampleScene(p + float2(-0.707, 0.707) * spread) * 0.1;
    c += sampleScene(p + float2(0.707, -0.707) * spread) * 0.1;
    c += sampleScene(p + float2(-0.707, -0.707) * spread) * 0.1;
    return c;
}

float4 main(float4 position : SV_Position) : SV_Target
{
    const int2 pixel = int2(position.xy);
    const int3 mapped = int3(pixel - int2(0, int(Map.x)), 0);
    const float4 rg = RedGreen.Load(mapped);
    const float4 bc = BlueCover.Load(mapped);
    const float4 light = Lighting.Load(mapped);
    const float4 under = Scene.Load(int3(pixel, 0));
    const int index = clamp(int(light.w + 0.5), 0, 7);
    const float coverage = bc.z * Presence[index >> 2][index & 3];
    float3 result = under.rgb;
    float alpha = Stage.x < 0.5 ? 0.0 : under.a;
    if (coverage > 0.0)
    {
        const float spread = Params.y;
        float3 transmitted = softened(rg.zw, spread);
        if (any(rg.xy != rg.zw)) transmitted.r = softened(rg.xy, spread).r;
        if (any(bc.xy != rg.zw)) transmitted.b = softened(bc.xy, spread).b;
        float3 color = lerp(transmitted, TintColor.rgb, TintColor.a);
        // A button asking for attention (a flashed window not yet activated): tinted glass in
        // Windows' attention colour, in place of the plain highlight of the focused application.
        color = lerp(color, AttentionColor.rgb, AttentionColor.a * Attention[index >> 2][index & 3]);
        // Site hover hotspot: exp(-|light - p|^2 / 9500) * hover * (0.075 + rim * 0.18).
        const float hover = Hover[index >> 2][index & 3];
        const float2 p = position.xy / Params.x;
        const float2 toPointer = Stage.yz - p;
        const float hotspot = exp(-dot(toPointer, toPointer) / 9500.0) * hover;
        color += float3(1.0, 0.98, 0.95) * (light.x + hotspot * (0.075 + light.z * 0.18));
        color -= light.y;
        result = lerp(under.rgb, color, coverage);
        alpha = max(alpha, coverage);
    }
    if (Stage.x < 0.5) return float4(result, alpha);
    // Final: premultiplied, with the backdrop that DWM composites behind removed.
    const float3 original = Original.Load(int3(pixel, 0)).rgb;
    return float4(saturate(saturate(result) - original * (1.0 - alpha)), alpha);
}
