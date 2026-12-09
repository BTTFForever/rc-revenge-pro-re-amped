#version 450
// render/gs2d (Vulkan R4, the enhanced picture): a picture drawn into a frame buffer target at another size, all four
// channels as stored (the alpha is the GS's). Bind group 2: texture slot 1 = binding 17, sampler slot 1 = binding 33.
layout(set = 2, binding = 17) uniform texture2D uPicture;
layout(set = 2, binding = 33) uniform sampler uSampler;
layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;

void main()
{
    outColor = textureLod(sampler2D(uPicture, uSampler), inUv, 0.0);
}
