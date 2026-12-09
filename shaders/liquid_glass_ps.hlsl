#include "liquid_glass_common.hlsli"

Texture2D BackdropSharp : register(t0);
Texture2D BackdropBlurred : register(t1);

// R: coverage, GB: signed lens slope encoded in [0, 1], A: edge proximity.
Texture2D SurfaceField : register(t2);

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    const float4 field = SurfaceField.Sample(LinearClamp, uv);
    const float2 normal = field.gb * 2.0 - 1.0;

    const float2 dynamicOffsetPx = Dynamics.xy * Dynamics.z;
    const float2 refractedUv = uv +
        (normal * Optics.y + dynamicOffsetPx) * InverseBackdropSize;

    const float3 sharp = SampleDispersed(
        BackdropSharp,
        refractedUv,
        normal,
        Optics.z);
    const float3 blurred = BackdropBlurred.Sample(LinearClamp, refractedUv).rgb;
    float3 glass = lerp(sharp, blurred, saturate(Optics.x));

    const float edge = saturate(field.a);
    const float rim = pow(edge, 1.5) * Lighting.x;

    const float3 surfaceNormal = normalize(float3(normal, 1.0));
    const float3 halfVector = normalize(float3(-0.35, -0.45, 1.0));
    const float exponent = lerp(128.0, 8.0, saturate(Lighting.z));
    const float specular = pow(saturate(dot(surfaceNormal, halfVector)), exponent) * Lighting.y;

    const float noise =
        (InterleavedGradientNoise(position.xy) - 0.5) * Lighting.w;
    glass = glass * Tint.rgb + rim + specular + noise;

    const float alpha = saturate(field.r * Optics.w * Tint.a);
    // The DirectComposition swap chain declares PREMULTIPLIED alpha. Keep the
    // stored color in that convention so translucent edges do not over-brighten.
    return float4(saturate(glass) * alpha, alpha);
}
