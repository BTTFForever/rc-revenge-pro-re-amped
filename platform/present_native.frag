#version 450
// RC_RENDERER=vk RC_VK_PICTURE=native (platform/vk_host.cpp; Vulkan R4, NOTES "Vulkan R4: picture features"): the native
// picture into the window. The source is a rectangle of the picture's texture in texels (the part shown: the overscan
// crop taken off), the destination the picture's place in the window in pixels; drawn as one triangle over the window,
// the scissor on the destination. Modes (the GL path's presentation, gs_hw_backend.cpp):
//   0  scaled: bilinear, the sample held inside the source rectangle (the exact picture, a picture of another size)
//   1  one to one: the source rectangle has the destination's size, each pixel fetched
//   2  one to one with FXAA (after Timothy Lottes' FXAA 3.11, quality version, sub-pixel 0.5: the GL path's)
//   4  scaled with FXAA (a lower Resolution setting)
//   3  supersampling resolve: each window pixel the area-weighted mean of the source pixels under it, in linear light
// Bind group 0: the parameters (slot 0 = binding 0); group 2: texture slot 1 = binding 17, sampler slot 1 = binding 33
// (bilinear, clamped).
layout(set = 0, binding = 0) uniform Params
{
    vec4 src;  // x, y, width, height in texels
    vec4 dst;  // x, y, width, height in window pixels
    vec4 mode; // x: the mode
} u;
layout(set = 2, binding = 17) uniform texture2D uPicture;
layout(set = 2, binding = 33) uniform sampler uSampler;
layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;

vec2 texSize() { return vec2(textureSize(sampler2D(uPicture, uSampler), 0)); }

// A bilinear sample at a texel coordinate, held inside the source rectangle (no row or column outside it blends in).
vec3 sampleAt(vec2 texel)
{
    const vec2 lo = u.src.xy + 0.5, hi = max(lo, u.src.xy + u.src.zw - 0.5);
    return textureLod(sampler2D(uPicture, uSampler), clamp(texel, lo, hi) / texSize(), 0.0).rgb;
}

float luma(vec2 texel) { return dot(sampleAt(texel), vec3(0.299, 0.587, 0.114)); }

vec3 toLinear(vec3 c) { return pow(c, vec3(2.2)); }

vec3 resolve(vec2 p)
{
    const vec2 ratio = u.src.zw / u.dst.zw;
    const vec2 a = u.src.xy + floor(p) * ratio, b = a + ratio;
    const ivec2 size = textureSize(sampler2D(uPicture, uSampler), 0);
    const ivec2 i0 = ivec2(floor(a));
    ivec2 i1 = min(ivec2(ceil(b)) - 1, size - 1);
    i1 = min(i1, i0 + 5); // at most 6 source pixels a side (a ratio up to 5)
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int y = i0.y; y <= i1.y; ++y)
    {
        const float wy = min(b.y, float(y + 1)) - max(a.y, float(y));
        for (int x = i0.x; x <= i1.x; ++x)
        {
            const float w = wy * (min(b.x, float(x + 1)) - max(a.x, float(x)));
            sum += toLinear(texelFetch(sampler2D(uPicture, uSampler), ivec2(x, y), 0).rgb) * w;
            weight += w;
        }
    }
    return pow(sum / max(weight, 1e-6), vec3(1.0 / 2.2));
}

vec3 fxaa(vec2 uv) // uv: the pixel's centre in texels
{
    const vec3 colour = sampleAt(uv);
    const float lM = dot(colour, vec3(0.299, 0.587, 0.114));
    const float lS = luma(uv + vec2(0.0, -1.0)), lN = luma(uv + vec2(0.0, 1.0));
    const float lW = luma(uv + vec2(-1.0, 0.0)), lE = luma(uv + vec2(1.0, 0.0));
    const float lMin = min(lM, min(min(lS, lN), min(lW, lE))), lMax = max(lM, max(max(lS, lN), max(lW, lE)));
    const float range = lMax - lMin;
    if (range < max(0.0312, lMax * 0.125))
        return colour;
    const float lSW = luma(uv - 1.0), lNE = luma(uv + 1.0);
    const float lNW = luma(uv + vec2(-1.0, 1.0)), lSE = luma(uv + vec2(1.0, -1.0));
    const float lNS = lN + lS, lWE = lW + lE;
    const float edgeH = abs(lNW + lSW - 2.0 * lW) + 2.0 * abs(lNS - 2.0 * lM) + abs(lNE + lSE - 2.0 * lE);
    const float edgeV = abs(lNW + lNE - 2.0 * lN) + 2.0 * abs(lWE - 2.0 * lM) + abs(lSW + lSE - 2.0 * lS);
    const bool horizontal = edgeH >= edgeV;
    const float l1 = horizontal ? lS : lW, l2 = horizontal ? lN : lE;
    const float g1 = l1 - lM, g2 = l2 - lM;
    const bool steepest1 = abs(g1) >= abs(g2);
    const float gradient = 0.25 * max(abs(g1), abs(g2));
    float stepLength = 1.0;
    float localAverage;
    if (steepest1)
    {
        stepLength = -stepLength;
        localAverage = 0.5 * (l1 + lM);
    }
    else
        localAverage = 0.5 * (l2 + lM);
    vec2 centre = uv;
    if (horizontal)
        centre.y += stepLength * 0.5;
    else
        centre.x += stepLength * 0.5;
    const vec2 offset = horizontal ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    vec2 uv1 = centre - offset, uv2 = centre + offset;
    float e1 = luma(uv1) - localAverage, e2 = luma(uv2) - localAverage;
    bool done1 = abs(e1) >= gradient, done2 = abs(e2) >= gradient;
    const float kSteps[11] = float[](1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0, 8.0, 8.0, 8.0, 8.0);
    for (int i = 0; i < 11 && !(done1 && done2); ++i)
    {
        if (!done1)
        {
            uv1 -= offset * kSteps[i];
            e1 = luma(uv1) - localAverage;
            done1 = abs(e1) >= gradient;
        }
        if (!done2)
        {
            uv2 += offset * kSteps[i];
            e2 = luma(uv2) - localAverage;
            done2 = abs(e2) >= gradient;
        }
    }
    const float d1 = horizontal ? uv.x - uv1.x : uv.y - uv1.y, d2 = horizontal ? uv2.x - uv.x : uv2.y - uv.y;
    const bool nearer1 = d1 < d2;
    const float edgeLength = d1 + d2;
    const float pixelOffset = -min(d1, d2) / edgeLength + 0.5;
    const bool centreSmaller = lM < localAverage;
    const bool rightVariation = ((nearer1 ? e1 : e2) < 0.0) != centreSmaller;
    float finalOffset = rightVariation ? pixelOffset : 0.0;
    const float average = (2.0 * (lNS + lWE) + (lNW + lNE + lSW + lSE)) / 12.0;
    const float sub1 = clamp(abs(average - lM) / range, 0.0, 1.0);
    const float sub2 = (-2.0 * sub1 + 3.0) * sub1 * sub1;
    finalOffset = max(finalOffset, sub2 * sub2 * 0.5); // sub-pixel quality 0.5 (FXAA's default is 0.75)
    vec2 at = uv;
    if (horizontal)
        at.y += finalOffset * stepLength;
    else
        at.x += finalOffset * stepLength;
    return sampleAt(at);
}

void main()
{
    const vec2 p = gl_FragCoord.xy - u.dst.xy; // the pixel's centre inside the destination
    const int mode = int(u.mode.x);
    vec3 c;
    if (mode == 1)
        c = texelFetch(sampler2D(uPicture, uSampler), ivec2(u.src.xy + floor(p)), 0).rgb;
    else if (mode == 2)
        c = fxaa(u.src.xy + p);
    else if (mode == 3)
        c = resolve(p);
    else if (mode == 4)
        c = fxaa(u.src.xy + p / u.dst.zw * u.src.zw);
    else
        c = sampleAt(u.src.xy + p / u.dst.zw * u.src.zw);
    outColor = vec4(c, 1.0);
}
