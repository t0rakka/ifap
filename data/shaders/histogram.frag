#version 450

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(std430, binding = 1) readonly buffer Histogram { uint bins[3 * 1024]; uint peak; };
layout(push_constant) uniform Push
{
    layout(offset = 28) int flags;
    layout(offset = 48) float ceiling;
    layout(offset = 52) float accent[3];
} pc;

vec3 counts(int i, int stride, bool mask)
{
    if (mask) return vec3(bins[i]);
    return vec3(bins[i], bins[stride + i], bins[2 * stride + i]);
}

void main()
{
    float pixel = fwidth(uv.x);
    bool mask = (pc.flags & 1) != 0;
    bool hdr = !mask && (pc.flags & 32) != 0;
    int stride = hdr ? 1024 : 256;

    // Interpolate at bin centers. On narrow plots retain peaks inside each pixel.
    float x = clamp(uv.x * stride - 0.5, 0.0, float(stride - 1));
    int i = int(x);
    vec3 n = mix(counts(i, stride, mask), counts(min(i + 1, stride - 1), stride, mask), fract(x));
    float span = pixel * stride;
    if (span > 1.0)
    {
        int first = max(0, int(ceil(x - span * 0.5)));
        int last = min(stride - 1, int(floor(x + span * 0.5)));
        for (int j = first; j <= last; ++j)
            n = max(n, counts(j, stride, mask));
    }
    vec3 h = log2(1.0 + n) / log2(1.0 + float(max(peak, 1u)));
    float grid = hdr ? 5.0 : 4.0;
    vec3 color = vec3(0.012,0.014,0.024);
    if (fract(uv.x * grid) < pixel * grid || fract(uv.y * 4.0) < fwidth(uv.y) * 4.0)
        color = vec3(0.065);
    // Add each primary in linear light. Equal coverage produces neutral gray.
    vec3 coverage = clamp((h - (1.0 - uv.y)) / fwidth(uv.y) + 0.5, 0.0, 1.0);
    color += coverage * (mask ? 0.75 : mix(0.52, 0.92, 1.0 - uv.y));
    float ev = uv.x * 20.0 - 12.0;
    if (hdr && abs(ev) < pixel * 12.0) color = vec3(pc.accent[0], pc.accent[1], pc.accent[2]);
    if (hdr && (pc.flags & 16) != 0 && abs(ev - log2(pc.ceiling)) < pixel * 15.0)
        color = vec3(1,0.06,0.08);
    outColor = vec4(color,1);
}
