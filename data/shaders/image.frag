#version 450

layout(location = 0) in vec2 texcoord;
layout(location = 0) out vec4 outColor;

layout(std430, binding = 1) readonly buffer Meter { layout(offset = (3 * 1024 + 3) * 4) float meteredEV; };
#include "image.glsl"

void main()
{
    bool mask = (pc.flags & 1) != 0;
    bool checker = (pc.flags & 2) != 0;
    bool premul = (pc.flags & 4) != 0;
    bool associate = checker && !mask && !premul && (pc.flags & 8) != 0;
    vec4 c = sampleImage(texcoord, fwidth(texcoord));
    float alpha = c.a;
    if (!mask)
    {
        float coverage = checker && (associate || premul) ? alpha : 1.0;
        vec3 rgb = c.rgb;
        if ((pc.flags & 16) != 0 && alpha > 0.0)
        {
            bool high = any(greaterThan(rgb, vec3(pc.ceiling)));
            bool low = any(lessThan(rgb, vec3(0)));
            if (high || low)
            {
                float stripe = fract((gl_FragCoord.x + gl_FragCoord.y) / pc.checkerSize);
                rgb = (high ? vec3(1,0.02,0.04) : vec3(0.02,0.27,1)) * (stripe < 0.5 ? 1.0 : 0.25);
            }
        }
        c.rgb = rgb * coverage;
    }
    if (checker && !mask)
    {
        ivec2 tile = ivec2(gl_FragCoord.xy / pc.checkerSize);
        float bg = ((tile.x ^ tile.y) & 1) == 0 ? 0.12 : 0.32;
        c.rgb += bg * (1.0 - alpha);
    }
    outColor = vec4(c.rgb, pc.opacity);
}
