#version 450

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(std430, binding = 1) readonly buffer Histogram { uint bins[3 * 1024]; uint peak; uint interiorPeak; };
layout(push_constant) uniform Push
{
    layout(offset = 28) int flags;
    layout(offset = 48) float ceiling;
    layout(offset = 52) float accent[3];
} pc;

void main()
{
    bool mask = (pc.flags & 1) != 0;
    bool hdr = !mask && (pc.flags & 32) != 0;
    int stride = hdr ? 1024 : 256;

    // Draw discrete bins, including both endpoints. When the plot is narrower
    // than the bin count, retain the tallest bar per channel in each column.
    int width = max(1, int(round(1.0 / fwidth(uv.x))));
    int column = clamp(int(uv.x * width), 0, width - 1);
    int first = column * stride / width;
    int end = max(first + 1, (column + 1) * stride / width);
    uvec3 counts = uvec3(0);
    for (int i = first; i < end; ++i)
    {
        uvec3 sampleCounts = mask ? uvec3(bins[i]) : uvec3(bins[i], bins[stride + i], bins[2 * stride + i]);
        counts = max(counts, sampleCounts);
    }

    // At high gain both black and clipped white can dwarf the remaining
    // tones. Keep their true counts for Log and for endpoint-only images.
    bool logarithmic = (pc.flags & 512) != 0;
    uint limit = !logarithmic && interiorPeak > 0u ? interiorPeak : peak;
    bool remapped = (pc.flags & 1024) != 0;
    float top = remapped ? uintBitsToFloat(limit) : float(limit);
    top = max(top, 1e-6);
    vec3 n = remapped ? uintBitsToFloat(counts) : vec3(counts);
    vec3 h = logarithmic ? log2(1.0 + n) / log2(1.0 + top) : n / top;
    float grid = hdr ? 5.0 : 4.0;
    vec3 color = vec3(0.012,0.014,0.024);
    if (fract(uv.x * grid) < fwidth(uv.x) * grid || fract(uv.y * 4.0) < fwidth(uv.y) * 4.0)
        color = vec3(0.065);
    // Add each primary in linear light. Equal coverage produces neutral gray.
    vec3 coverage = clamp((h - (1.0 - uv.y)) / fwidth(uv.y) + 0.5, 0.0, 1.0);
    color += coverage * (mask ? 0.75 : mix(0.52, 0.92, 1.0 - uv.y));
    if (any(greaterThan(counts, uvec3(limit))) && uv.y < 4.0 * fwidth(uv.y))
        color = vec3(pc.accent[0], pc.accent[1], pc.accent[2]);
    float ev = uv.x * 20.0 - 12.0;
    if (hdr && abs(ev) < fwidth(uv.x) * 12.0) color = vec3(pc.accent[0], pc.accent[1], pc.accent[2]);
    if (hdr && (pc.flags & 16) != 0 && abs(ev - log2(pc.ceiling)) < fwidth(uv.x) * 15.0)
        color = vec3(1,0.06,0.08);
    outColor = vec4(color,1);
}
