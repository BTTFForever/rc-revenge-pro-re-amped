#version 450
// render/gs2d (Vulkan R4, the enhanced picture): one triangle covering the viewport, with the picture's coordinate
// (0..1 across the viewport). Gs2dVk sets the viewport to the rectangle a picture is drawn into: an upload into a frame
// buffer, or a target's old contents when the targets change size. The RHI's clip space is y-up: y = 1 is the first row.
layout(location = 0) out vec2 outUv;

void main()
{
    const vec2 pos = vec2(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0);
    outUv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5);
    gl_Position = vec4(pos, 0.0, 1.0);
}
