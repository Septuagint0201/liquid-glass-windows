#include "liquid_glass_common.hlsli"

Texture2D Source : register(t0);

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    const float2 halfTexel = InverseBackdropSize * 0.5;
    float3 color = Source.Sample(LinearClamp, uv).rgb * 4.0;
    color += Source.Sample(LinearClamp, uv + float2(-halfTexel.x, -halfTexel.y)).rgb;
    color += Source.Sample(LinearClamp, uv + float2(halfTexel.x, -halfTexel.y)).rgb;
    color += Source.Sample(LinearClamp, uv + float2(-halfTexel.x, halfTexel.y)).rgb;
    color += Source.Sample(LinearClamp, uv + float2(halfTexel.x, halfTexel.y)).rgb;
    return float4(color * 0.125, 1.0);
}
