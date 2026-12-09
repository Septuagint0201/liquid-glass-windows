#ifndef LIQUID_GLASS_COMMON_HLSLI
#define LIQUID_GLASS_COMMON_HLSLI

cbuffer MaterialConstants : register(b0)
{
    // x: blur mix, y: refraction px, z: dispersion px, w: opacity
    float4 Optics;
    // x: rim, y: specular, z: roughness, w: noise
    float4 Lighting;
    float4 Tint;
    // xy: motion px, z: response, w: time seconds
    float4 Dynamics;
};

cbuffer FrameConstants : register(b1)
{
    float2 InverseBackdropSize;
    float2 _FramePadding;
};

SamplerState LinearClamp : register(s0);

float InterleavedGradientNoise(float2 position)
{
    return frac(52.9829189 * frac(dot(position, float2(0.06711056, 0.00583715))));
}

float3 SampleDispersed(Texture2D source, float2 uv, float2 direction, float amountPx)
{
    const float2 offset = direction * amountPx * InverseBackdropSize;
    return float3(
        source.Sample(LinearClamp, uv + offset).r,
        source.Sample(LinearClamp, uv).g,
        source.Sample(LinearClamp, uv - offset).b);
}

#endif
