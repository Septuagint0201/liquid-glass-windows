// M6 S4: stands in for an app's own Mica pass (Settings' wallpaper backdrop brush) in an opted-in window, so the
// window's system backdrop under it (Acrylic, with the glass in place of its pass) shows through. The same
// signature as DWM's pass; the output is premultiplied, so zero is fully clear.
struct PSIn {
    float4 position : SV_Position;
    float4 color : COLOR0;
    float4 uv : TEXCOORD0;
};

float4 main(PSIn i) : SV_Target {
    return float4(0, 0, 0, 0) * i.color.w;
}
