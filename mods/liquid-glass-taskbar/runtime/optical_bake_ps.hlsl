// Optical bake: a port of the personal site's screen-space glass (liquid-glass.js,
// profile modes 0-3). Refraction and lighting depend only on the glass geometry,
// the style and the light, not on the scene, so this pass runs once per geometry/style
// change. It records, per pixel, where the R, G and B rays sample the scene, plus
// coverage and the additive lighting terms. All lengths are CSS px (= DIPs), as on the
// site; positions are relative to the backdrop texture's top-left corner.
cbuffer Bake : register(b0)
{
    float4 Material;  // IOR, thickness, roughness (unused here), dispersion
    float4 Curve;     // shoulder, edge fraction, bias, exponent
    float4 Section;   // front share, scene distance, profile mode, refraction enabled
    float4 Light;     // light xy, viewport resolution xy (light space)
    float4 Surface;   // reflection gain, hover amount, interactive lighting, surface count
    float4 Corners;   // TL, TR, BR, BL; negative selects the uniform radius
    float4 Frame;     // dpi scale (device px per CSS px), light-space offset xy, smooth-union radius
    float4 Rects[32];  // left, top, width, height (non-overlapping surfaces)
    float4 Radii[32];  // x: corner radius, y: presence (a faint surface shrinks toward its centre)
    float4 Map;       // x: texture row of map row 0 (device px); z: contour rounding (roundDepth)
};

// The surface owning the current pixel (nearest footprint).
static float4 Rect;

// Footprint field over every surface, in texture CSS px. With a smooth-union radius
// (Frame.w > 0) neighbouring surfaces flow together like liquid; with 0 it is the plain
// minimum, identical to the site's single-surface distance.
float boxDistance(float2 q, float2 h, float r)
{
    const float2 d = abs(q) - h + r;
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - r;
}
float2 boxGradient(float2 q, float2 h, float r)
{
    const float2 d = abs(q) - h + r, corner = max(d, 0.0);
    const float lengthCorner = length(corner);
    return lengthCorner > 0.0001 ? sign(q) * corner / lengthCorner
        : (d.x > d.y ? float2(sign(q.x), 0.0) : float2(0.0, sign(q.y)));
}
// Depth inside a rounded box whose contours stay round (2026-11-21: the corners of Start,
// Search and the shell flyouts looked chamfered, a 45 degree seam where the thickness changes). A
// rounded box's own distance is round only as deep as its corner radius: deeper, its contours are
// square with a diagonal crease, and the normal jumps across it. Here the contour at depth t is
// the box inset by t with corner radius r + a t, a growing with the room the box has (1 for a
// panel; a box without room, such as a capsule, keeps its own distance). The outline is the box's
// own, so the glass keeps its corner. The day's first fix blended towards a box with a much larger
// radius instead; that put the corners outside the glass, which cut them back to that box and left
// a sliver of the outline. x: signed depth (negative inside); yz: outward normal.
float3 roundDepth(float2 q, float2 h, float r, float section)
{
    const float outside = boxDistance(q, h, r);
    // Map.z: 1 in the round preset; 0.5 in classic, whose contours grow rounder more slowly, closer
    // to the native corner (still without the crease).
    const float a = min(Map.z, (min(h.x, h.y) - r) / section - 1.0);
    if (outside >= 0.0 || a < -0.5) return float3(outside, boxGradient(q, h, r));
    const float2 s = float2(q.x < 0.0 ? -1.0 : 1.0, q.y < 0.0 ? -1.0 : 1.0);
    const float2 p = abs(q), u = p - (h - r);
    const float b = 1.0 + a, edgeX = h.x - p.x, edgeY = h.y - p.y;
    // On the straight part of the contour through the nearer edge.
    if (edgeX <= edgeY && u.y + b * edgeX <= 0.0) return float3(-edgeX, s.x, 0.0);
    if (edgeY < edgeX && u.x + b * edgeY <= 0.0) return float3(-edgeY, 0.0, s.y);
    // On a corner arc: |u + b t| = r + a t, a quadratic in t; its larger root.
    const float A = 2.0 * b * b - a * a, B = 2.0 * b * (u.x + u.y) - 2.0 * r * a, C = dot(u, u) - r * r;
    const float t = max(0.0, (-B + sqrt(max(B * B - 4.0 * A * C, 0.0))) / (2.0 * A));
    return float3(-t, s * normalize(max(u + b * t, 0.0) + 0.000001));
}
float3 field(float2 world)
{
    const int count = int(Surface.w + 0.5);
    const float k = Frame.w;
    float d = 1e9; float2 g = float2(0.0, 1.0);
    float rowTop = 1e9, rowBottom = -1e9;
    [loop] for (int i = 0; i < count; i++)
    {
        const float2 h = Rects[i].zw * 0.5, q = world - Rects[i].xy - h;
        const float r = min(Radii[i].x, min(h.x, h.y));
        if (Radii[i].y < 0.01) continue;
        rowTop = min(rowTop, Rects[i].y); rowBottom = max(rowBottom, Rects[i].y + Rects[i].w);
        // Round inside as well as at the outline (roundDepth).
        const float section = max(0.5, min(Curve.x, min(h.x, h.y) * 0.98));
        const float3 depth = roundDepth(q, h, r, section);
        const float di = depth.x + (1.0 - Radii[i].y) * min(h.x, h.y);
        const float2 gi = depth.yz;
        if (i == 0 || k <= 0.0)
        {
            if (di < d) { d = di; g = gi; }
        }
        else
        {
            const float blend = saturate(0.5 + 0.5 * (di - d) / k);
            d = lerp(di, d, blend) - k * blend * (1.0 - blend);
            g = normalize(lerp(gi, g, blend) + float2(0.000001, 0.0));
        }
    }
    // Merged surfaces stay within the height of their row. On 2026-11-22 the join between two taskbar islands
    // bulged outside the bar. The merged shape should be a flat capsule. The smooth union swells the outline
    // by up to a quarter of the merge
    // radius (24 DIP at 96) where two fields meet, more than a taskbar capsule's half height. The
    // distance is never less than the distance to the band from the highest top to the lowest
    // bottom of the surfaces, so between merged islands the bridge fills the band with flat edges
    // and nothing reaches above or below it. Inside a surface, and wherever the surfaces do not
    // merge, the band changes nothing (every surface lies inside it).
    if (k > 0.0 && rowBottom > rowTop)
    {
        const float band = max(rowTop - world.y, world.y - rowBottom);
        if (band > d) { d = band; g = float2(0.0, world.y < (rowTop + rowBottom) * 0.5 ? -1.0 : 1.0); }
    }
    return float3(d, g);
}

struct Baked
{
    float4 redGreen : SV_Target0;   // R sample xy, G sample xy
    float4 blueCover : SV_Target1;  // B sample xy, coverage, 0
    float4 lighting : SV_Target2;   // additive light, edge darkening, rim, surface index
};

float3 activeCorner(float2 p, float2 b)
{
    if (p.x < -b.x + Corners.x && p.y < -b.y + Corners.x) return float3(-b + Corners.xx, Corners.x);
    if (p.x > b.x - Corners.y && p.y < -b.y + Corners.y) return float3(b.x - Corners.y, -b.y + Corners.y, Corners.y);
    if (p.x > b.x - Corners.z && p.y > b.y - Corners.z) return float3(b - Corners.zz, Corners.z);
    if (p.x < -b.x + Corners.w && p.y > b.y - Corners.w) return float3(-b.x + Corners.w, b.y - Corners.w, Corners.w);
    return float3(0.0, 0.0, -1.0);
}

float roundedBox(float2 p, float2 halfSize, float radius)
{
    float result;
    if (Corners.x >= 0.0)
    {
        const float3 corner = activeCorner(p, halfSize);
        const float2 d = abs(p) - halfSize;
        result = corner.z >= 0.0 ? length(p - corner.xy) - corner.z : max(d.x, d.y);
    }
    else result = field(p + Rect.xy + halfSize).x;
    return result;
}

float2 boxNormal(float2 p, float2 halfSize, float radius)
{
    float2 result;
    if (Corners.x >= 0.0)
    {
        const float3 corner = activeCorner(p, halfSize);
        const float2 d = abs(p) - halfSize;
        result = corner.z >= 0.0 ? normalize(p - corner.xy + float2(0.000001, 0.000001))
            : (d.x > d.y ? float2(sign(p.x), 0.0) : float2(0.0, sign(p.y)));
    }
    else result = field(p + Rect.xy + halfSize).yz;
    return result;
}

float2 rayOffset(float3 normal, float ior, float depth)
{
    const float3 ray = refract(float3(0.0, 0.0, -1.0), normal, 1.0 / max(ior, 1.0));
    return ray.xy / max(abs(ray.z), 0.15) * depth;
}

float2 sectionCurve(float distance, float width)
{
    const float t = saturate(-distance / width), b = Curve.z;
    const float q = (1.0 + b) * t / (t + b), tail = max(0.0, 1.0 - q);
    const float h = 1.0 - pow(tail, Curve.w);
    const float derivative = Curve.w * pow(tail, Curve.w - 1.0) * b * (1.0 + b) / ((t + b) * (t + b));
    return float2(Curve.y + (1.0 - Curve.y) * h, (1.0 - Curve.y) * derivative / width);
}

float3 sectionBounds(float3 position, float2 halfSize, float radius, float width)
{
    const float d = roundedBox(position.xy, halfSize, radius);
    const float height = Material.y * sectionCurve(d, width).x;
    return float3(d, position.z - height * Section.x, -height * (1.0 - Section.x) - position.z);
}

float3 sectionNormal(float3 position, float2 halfSize, float radius, float width)
{
    const float3 bounds = sectionBounds(position, halfSize, radius, width);
    const float2 outward = boxNormal(position.xy, halfSize, radius);
    if (bounds.x >= max(bounds.y, bounds.z)) return float3(outward, 0.0);
    const float slope = Material.y * sectionCurve(bounds.x, width).y;
    return bounds.y > bounds.z ? normalize(float3(outward * slope * Section.x, 1.0))
        : normalize(float3(outward * slope * (1.0 - Section.x), -1.0));
}

float3 sectionBisect(float3 origin, float3 ray, float2 halfSize, float radius, float width);

float3 sectionExit(float3 origin, float3 ray, float2 halfSize, float radius, float width)
{
    // Single-sided (flat back): exit through the back plane when it is inside the footprint.
    const bool flatBack = Section.x > 0.99999 && ray.z < -0.00001;
    const float t = flatBack ? -origin.z / ray.z : -1.0;
    const float3 position = origin + ray * max(t, 0.0);
    float3 result;
    if (flatBack && t >= 0.0 && roundedBox(position.xy, halfSize, radius) < -0.001) result = position;
    else result = sectionBisect(origin, ray, halfSize, radius, width);
    return result;
}

float3 sectionBisect(float3 origin, float3 ray, float2 halfSize, float radius, float width)
{
    const float3 lower = float3(-halfSize, -Material.y * (1.0 - Section.x));
    const float3 upper = float3(halfSize, Material.y * Section.x);
    float3 end = float3(100000.0, 100000.0, 100000.0);
    if (abs(ray.x) > 0.00001) end.x = ((ray.x > 0.0 ? upper.x : lower.x) - origin.x) / ray.x;
    if (abs(ray.y) > 0.00001) end.y = ((ray.y > 0.0 ? upper.y : lower.y) - origin.y) / ray.y;
    if (abs(ray.z) > 0.00001) end.z = ((ray.z > 0.0 ? upper.z : lower.z) - origin.z) / ray.z;
    float lo = 0.0, hi = max(0.02, min(end.x, min(end.y, end.z)) + 0.02);
    [unroll] for (int step = 0; step < 12; step++)
    {
        const float mid = (lo + hi) * 0.5;
        const float3 bounds = sectionBounds(origin + ray * mid, halfSize, radius, width);
        if (max(bounds.x, max(bounds.y, bounds.z)) <= 0.0) lo = mid; else hi = mid;
    }
    return origin + ray * ((lo + hi) * 0.5);
}

// Scene position sampled by one wavelength (site: sectionTransmission).
float2 sectionSample(float2 p, float2 local, float2 halfSize, float radius, float width, float3 normal, float ior)
{
    if (Section.w < 0.5) return p;
    ior = max(1.001, ior);
    const float d = roundedBox(local, halfSize, radius);
    const float2 entry = local - boxNormal(local, halfSize, radius) * max(d + 0.01, 0.0);
    const float front = Material.y * Section.x * sectionCurve(roundedBox(entry, halfSize, radius), width).x;
    float3 ray = refract(float3(0.0, 0.0, -1.0), normal, 1.0 / ior);
    float3 origin = float3(entry, front) + ray * 0.02;
    [loop] for (int bounce = 0; bounce < 3; bounce++)
    {
        const float3 exitPoint = sectionExit(origin, ray, halfSize, radius, width);
        const float3 exitNormal = sectionNormal(exitPoint, halfSize, radius, width);
        const float3 outgoing = refract(ray, -exitNormal, ior);
        if (dot(outgoing, outgoing) > 0.00001)
        {
            if (outgoing.z >= -0.02) return p;
            const float distance = max(0.0, (-Section.y - exitPoint.z) / outgoing.z);
            return Rect.xy + halfSize + exitPoint.xy + outgoing.xy * distance;
        }
        ray = reflect(ray, exitNormal);
        origin = exitPoint + ray * 0.02;
    }
    return p;
}

Baked main(float4 position : SV_Position)
{
    Baked output;
    const float dpr = Frame.x;
    const float2 p = (position.xy + float2(0.0, Map.x)) / dpr;
    // Pick the nearest surface. Overlapping surfaces (a hover drop over a native pill) tie on
    // their shared edges; the later surface (drawn on top) wins within 0.05 px so rounding
    // cannot alternate ownership row by row.
    float best = 1e9; int index = 0;
    const int count = int(Surface.w + 0.5);
    [loop] for (int i = 0; i < count; i++)
    {
        const float2 h = Rects[i].zw * 0.5;
        if (Radii[i].y < 0.01) continue;
        const float d = boxDistance(p - Rects[i].xy - h, h, min(Radii[i].x, min(h.x, h.y))) + (1.0 - Radii[i].y) * min(h.x, h.y);
        if (d <= best + 0.05) { index = i; best = min(best, d); }
    }
    Rect = Rects[index];
    const float2 halfSize = Rect.zw * 0.5;
    const float2 local = p - Rect.xy - halfSize;
    const float radius = min(Radii[index].x, min(halfSize.x, halfSize.y));
    const float dist = count > 0 ? roundedBox(local, halfSize, radius) : 1e9;
    output.redGreen = float4(p, p);
    output.blueCover = float4(p, 0.0, 0.0);
    output.lighting = float4(0.0, 0.0, 0.0, 0.0);
    if (dist > 1.0 / dpr) return output;

    const int profile = int(Section.z + 0.5);
    const float2 outward = boxNormal(local, halfSize, radius);
    const float bevel = min(9.0 + Material.y * 0.32, min(halfSize.x, halfSize.y) * 0.7);
    float edge = 1.0 - saturate(-dist / max(bevel, 1.0));
    float slope = pow(edge, 1.7) * 2.8;
    float localThickness = 1.0;
    const float sectionWidth = max(0.5, min(Curve.x, min(halfSize.x, halfSize.y) * 0.98));
    if (profile == 3)
    {
        const float2 section = sectionCurve(dist, sectionWidth);
        slope = Material.y * Section.x * section.y;
        localThickness = section.x;
        edge = (1.0 - section.x) / max(0.001, 1.0 - Curve.y);
    }
    else if (profile == 2)
    {
        // Site softCurve constants: referenceWidthScale 1.75, widthScale 2.4,
        // referenceBias 0.85, edgeSlopeGain 1.1.
        const float referenceWidth = min(bevel * 1.75, min(halfSize.x, halfSize.y) * 0.92);
        const float width = min(bevel * 2.4, min(halfSize.x, halfSize.y) * 0.97);
        const float t = saturate(-dist / max(width, 1.0));
        const float widthRatio = width / max(referenceWidth, 0.001);
        const float b = 1.0 / (1.1 * widthRatio * (1.0 + 1.0 / 0.85) - 1.0);
        const float q = (1.0 + b) * t / (t + b);
        const float tail = max(1.0 - q, 0.0);
        const float height = 1.0 - tail * tail * tail;
        const float derivative = 3.0 * tail * tail * b * (1.0 + b) / ((t + b) * (t + b));
        slope = Material.y * 0.82 * derivative / max(width, 1.0);
        localThickness = 0.18 + 0.82 * height;
        edge = tail * tail * tail;
    }
    else if (profile == 1)
    {
        const float arcHeight = sqrt(max(1.0 - edge * edge, 0.0));
        slope = (Material.y * 0.82 / max(bevel, 1.0)) * edge / max(arcHeight, 0.045);
        localThickness = 0.18 + 0.82 * arcHeight;
    }
    const float2 crown = profile >= 2 ? float2(0.0, 0.0) : local / halfSize * 0.045;
    const float3 normal = normalize(float3(outward * slope + crown, 1.0));
    const float depth = Material.y * localThickness * Section.w;
    float2 red = p, green = p, blue = p;
    if (profile == 3 && dist <= -sectionWidth)
    {
        // Flat interior: no refraction, no dispersion.
    }
    else if (profile == 3)
    {
        green = sectionSample(p, local, halfSize, radius, sectionWidth, normal, Material.x);
        red = green; blue = green;
        if (Material.w > 0.0 && Section.w > 0.0)
        {
            red = sectionSample(p, local, halfSize, radius, sectionWidth, normal, Material.x - Material.w);
            blue = sectionSample(p, local, halfSize, radius, sectionWidth, normal, Material.x + Material.w);
        }
    }
    else
    {
        green = p + rayOffset(normal, Material.x, depth);
        red = green; blue = green;
        if (Material.w > 0.0 && Section.w > 0.0)
        {
            red = p + rayOffset(normal, Material.x - Material.w, depth);
            blue = p + rayOffset(normal, Material.x + Material.w, depth);
        }
    }

    // Lighting (site main()). The light lives in a viewport-sized space whose origin is
    // offset from the texture by Frame.yz, so a taskbar can share the monitor's light.
    const float2 lp = p + Frame.yz;
    const float f0 = pow((Material.x - 1.0) / (Material.x + 1.0), 2.0);
    const float fresnel = f0 + (1.0 - f0) * pow(1.0 - normal.z, 5.0);
    const float3 light = normalize(float3((Light.xy - lp) / Light.zw, 0.65));
    const float sheen = pow(max(dot(normal, normalize(light + float3(0.0, 0.0, 1.0))), 0.0), 40.0);
    const float rim = exp(-abs(dist + 0.8) * 1.5);
    const float2 toLight = (Light.xy - lp) / max(length(Light.xy - lp), 0.001);
    const float2 lightDirection = lerp(float2(-0.65, -0.8), toLight, Surface.z);
    const float directional = 0.4 + 0.6 * max(dot(outward, lightDirection / max(length(lightDirection), 0.001)), 0.0);
    // The pointer hotspot (site: hover) is added per frame from the stored rim.
    const float add = (fresnel * 0.22 + sheen * 0.12 + rim * directional * 0.24) * Surface.x;
    const float darken = edge * (1.0 - directional) * 0.065;
    const float aa = 0.75 / dpr;
    const float coverage = 1.0 - smoothstep(-aa, aa, dist);
    output.redGreen = float4(red, green);
    output.blueCover = float4(blue, coverage, 0.0);
    output.lighting = float4(add, darken, rim, float(index));
    return output;
}
