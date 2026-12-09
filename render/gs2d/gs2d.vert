#version 450
// render/gs2d (renderer plan P1 step 7; RENDERER_2D_DESIGN.md 6.1, 8.1): places a primitive record's vertices, nothing
// else. Window coordinates (1/16 pixel) moved half a pixel, so the GPU's pixel-centre samples are the software GS's
// integer sample points; the viewport is 8192 x 8192 at (-4096, -4096) (step 8 batch 2: every window coordinate a 16-bit
// GS vertex can have, X / 16 - OFX, lies inside it, so the GPU never clips; it was 4096 at -2048 for K1, but PATH1 sends
// vertices up to 2,368 pixels right of the window origin), so ndc = framebuffer / 4096 and back is exact.
// The RHI's clip space is y-up (third_party/ico_rhi/VENDORED.md): y is negated. Built twice: triangles (three
// vertices a record) and, with GS2D_POINTS, one point a record (the line pixels, gl_PointSize 1 at the pixel centre).
// Records: Gs2dPrim (gs2d_vk.h), 44 words, in the storage buffer of bind group 1 slot 0 (binding 16).
// GS2D_SCALED (Vulkan R4, the enhanced picture; NOTES "Vulkan R4"): the targets are the picture at the window's size.
// A GS coordinate x lands on host x * scale + 0.5 per axis (words 41, 42: the scale; word 43: the target's width and
// height), so the host pixel i samples the GS point i / scale and a GS pixel edge x is the host pixel edge
// ceil(x * scale), as on the GL path. The viewport is the target (the GPU clips), and the triangle's barycentric
// weights go to the fragment shader, which takes the GPU's coverage instead of the software GS's edge functions.
// With kPrimFloatPos (flags bit 12) the record's positions are floats in pixels instead of 1/16-pixel integers.
layout(std430, set = 1, binding = 16) readonly buffer Prims { uint w[]; } prims;
layout(location = 0) flat out uint vPrim;
#ifdef GS2D_SCALED
layout(location = 1) noperspective out vec3 vBary;
#endif

void main()
{
#ifdef GS2D_POINTS
    const uint prim = uint(gl_VertexIndex);
    const uint vi = 0u;
#else
    const uint prim = uint(gl_VertexIndex) / 3u;
    const uint vi = uint(gl_VertexIndex) % 3u;
#endif
    const uint base = prim * 44u;
#ifdef GS2D_SCALED
    const bool floatPos = (prims.w[base + 35u] & 4096u) != 0u;
    const vec2 at = floatPos ? vec2(uintBitsToFloat(prims.w[base + vi]), uintBitsToFloat(prims.w[base + 3u + vi]))
                             : vec2(float(int(prims.w[base + vi])), float(int(prims.w[base + 3u + vi]))) / 16.0;
    const vec2 scale = vec2(uintBitsToFloat(prims.w[base + 41u]), uintBitsToFloat(prims.w[base + 42u]));
    const vec2 target = vec2(float(prims.w[base + 43u] & 0xFFFFu), float(prims.w[base + 43u] >> 16));
    const vec2 host = at * scale + 0.5;
    // Depth is the GPU's own interpolation of the vertex Z (a flat primitive's is its last vertex's), so the fragment
    // shader writes no depth and hidden pixels are rejected before it runs. The pipelines clamp depth (Gs2dVk: the
    // RHI's depthClamp): a Z beyond 24 bits (a triangle reaching the near plane) is interpolated as it is and
    // saturates per pixel, as the software GS's. Word 40 bit 15: no depth clamp on this device, the vertex's Z is
    // limited instead (such a triangle's depth is then too far over most of it).
    uint zv = (prims.w[base + 35u] & 1u) != 0u ? prims.w[base + 20u] : prims.w[base + 18u + vi];
    if ((prims.w[base + 40u] & 0x8000u) != 0u)
        zv = min(zv, 0xFFFFFFu);
    gl_Position = vec4(host.x / target.x * 2.0 - 1.0, 1.0 - host.y / target.y * 2.0, float(zv) * (1.0 / 16777216.0), 1.0);
    vBary = vec3(vi == 0u ? 1.0 : 0.0, vi == 1u ? 1.0 : 0.0, vi == 2u ? 1.0 : 0.0);
#else
    const int x = int(prims.w[base + vi]);
    const int y = int(prims.w[base + 3u + vi]);
    const bool noHalf = (prims.w[base + 40u] & 1u) != 0u; // planted fault: the half pixel left out
    const float h = noHalf ? 0.0 : 0.5;
    precise vec2 pos = vec2(float(x), float(y)) / 16.0 + h;
    gl_Position = vec4(pos.x / 4096.0, -pos.y / 4096.0, 0.5, 1.0);
#endif
#ifdef GS2D_POINTS
    gl_PointSize = 1.0;
#endif
    vPrim = prim;
}
