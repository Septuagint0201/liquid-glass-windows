// Whether a new backdrop picture differs from the one the glass last drew (content_check.hpp, 2026-12-06): any pixel
// that differs writes 1 into the flag; the flag was cleared to 0 before the dispatch.
Texture2D<float4> now_picture : register(t0);
Texture2D<float4> drawn_picture : register(t1);
RWByteAddressBuffer differs : register(u0);

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    now_picture.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;
    if (any(now_picture.Load(int3(id.xy, 0)) != drawn_picture.Load(int3(id.xy, 0))))
        differs.Store(0, 1u);
}
