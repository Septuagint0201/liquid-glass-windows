#include "liquid_glass_common.hlsli"

Texture2D Source : register(t0);

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    const float2 texel = InverseBackdropSize;
    float3 color = 0.0;
    color += Source.Sample(LinearClamp, uv + float2(-texel.x, 0.0)).rgb;
    color += Source.Sample(LinearClamp, uv + float2(texel.x, 0.0)).rgb;
    color += Source.Sample(LinearClamp, uv + float2(0.0, -texel.y)).rgb;
    color += Source.Sample(LinearClamp, uv + float2(0.0, texel.y)).rgb;
    color += Source.Sample(LinearClamp, uv + float2(-texel.x, -texel.y)).rgb * 0.5;
    color += Source.Sample(LinearClamp, uv + float2(texel.x, -texel.y)).rgb * 0.5;
    color += Source.Sample(LinearClamp, uv + float2(-texel.x, texel.y)).rgb * 0.5;
    color += Source.Sample(LinearClamp, uv + float2(texel.x, texel.y)).rgb * 0.5;
    return float4(color / 6.0, 1.0);
}
