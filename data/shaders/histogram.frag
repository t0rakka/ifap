#version 450

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(std430, binding = 1) readonly buffer Histogram { uint bins[256]; uint peak; };
layout(push_constant) uniform Push
{
    layout(offset = 28) int flags;
    layout(offset = 48) float ceiling;
    layout(offset = 52) float accent[3];
} pc;

void main()
{
    float pixel = fwidth(uv.x);
    int first = int(max(0.0, floor((uv.x - pixel * 0.5) * 256.0)));
    int last = min(255, int((uv.x + pixel * 0.5) * 256.0));
    uint n = 0;
    for (int i = first; i <= last; ++i) n = max(n, bins[i]);
    float h = log2(1.0 + float(n)) / log2(1.0 + float(max(peak, 1u)));
    vec3 color = vec3(0.012,0.014,0.024);
    if (fract(uv.x * 5.0) < pixel * 5.0 || fract(uv.y * 4.0) < fwidth(uv.y) * 4.0)
        color = vec3(0.065);
    bool mask = (pc.flags & 1) != 0;
    float ev = uv.x * 20.0 - 12.0;
    if (uv.y > 1.0 - h)
        color = mask ? vec3(0.75) : mix(vec3(0.13,0.52,0.93), vec3(0.51,0.90,1), 1.0 - uv.y);
    if (!mask && abs(ev) < pixel * 12.0) color = vec3(pc.accent[0], pc.accent[1], pc.accent[2]);
    if (!mask && (pc.flags & 16) != 0 && abs(ev - log2(pc.ceiling)) < pixel * 15.0)
        color = vec3(1,0.06,0.08);
    outColor = vec4(color,1);
}
