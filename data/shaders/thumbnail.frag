#version 450

layout(set = 0, binding = 0) uniform sampler2D sourceImage;
layout(location = 0) in vec2 uv;
layout(push_constant) uniform Thumbnail { layout(offset = 28) int flags; } pc;
layout(location = 0) out vec4 outColor;
void main()
{
    // Integrate up to 16 bilinear taps over the destination pixel
    // in linear light. A 1:1 copy needs only the center sample.
    vec2 footprint = fwidth(uv);
    vec2 ratio = footprint * vec2(textureSize(sourceImage, 0));
    ivec2 taps = ivec2(clamp(ceil(ratio * 0.5), 1.0, 4.0));
    vec4 sum = vec4(0.0);
    for (int y = 0; y < taps.y; ++y)
    for (int x = 0; x < taps.x; ++x)
    {
        vec2 offset = (vec2(x, y) + 0.5) / vec2(taps) - 0.5;
        vec4 c = textureLod(sourceImage, uv + offset * footprint, 0.0);
        sum += vec4((pc.flags & 4) != 0 ? c.rgb : c.rgb * c.a, c.a);
    }
    outColor = vec4(sum.rgb / max(sum.a, 1e-6), sum.a / float(taps.x * taps.y));
}
