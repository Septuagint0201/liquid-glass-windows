// Extend the valid backdrop's edge texels into allocation padding before blur.
// Integer Load avoids bilinear leakage from pixels outside the valid domain.
Texture2D<float4> Source : register(t0);
cbuffer Domain : register(b0) { int4 Bounds; };
float4 main(float4 position : SV_Position) : SV_Target
{
    const int2 pixel = clamp(int2(position.xy), Bounds.xy, Bounds.zw - 1);
    return Source.Load(int3(pixel, 0));
}
