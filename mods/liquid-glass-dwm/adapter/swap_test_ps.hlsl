// M6 S4 test shader: stands in for DWM's Mica pass (dwmcore 6060). The same signature as DWM's linked shader:
// SV_Position, COLOR0 (w = opacity), projective TEXCOORD0; texture0/sampler0; SamplerData's first float4 is the
// rectangle the UV is clamped to. Output is premultiplied, as DWM's: (rgb, 1) times the opacity.
// The test: the source texture mixed half and half with magenta, so both the swap and the texture show.
Texture2D texture0 : register(t0);
SamplerState sampler0 : register(s0);
cbuffer SamplerData : register(b0) { float4 clamp_rect; };

struct PSIn {
    float4 position : SV_Position;
    float4 color : COLOR0;
    float4 uv : TEXCOORD0;
};

float4 main(PSIn i) : SV_Target {
    float2 uv = clamp(i.uv.xy / i.uv.z, clamp_rect.xy, clamp_rect.zw);
    float4 c = texture0.Sample(sampler0, uv);
    float3 rgb = c.a > 0 ? c.rgb / c.a : 0;
    rgb = lerp(rgb, float3(1.0, 0.0, 0.8), 0.5);
    return float4(rgb, 1.0) * i.color.w;
}
