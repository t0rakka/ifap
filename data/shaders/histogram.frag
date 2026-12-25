#version 450

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(std430, binding = 1) readonly buffer Histogram { uint bins[3 * 1024]; uint peak; uint samples; uint interiorPeak; };
layout(push_constant) uniform Push
{
    layout(offset = 28) int flags;
    layout(offset = 40) float gain;
    layout(offset = 48) float ceiling;
    layout(offset = 52) float accent[3];
    layout(offset = 88) float headroom;
} pc;

vec4 encodeOutput(vec4 color, float headroom);

vec3 binCounts(int i, int stride, bool mask)
{
    if (!mask && stride == 256 && pc.gain > 1.0)
        i += 768;
    return mask ? vec3(bins[i]) : vec3(bins[i], bins[stride + i], bins[2 * stride + i]);
}

void main()
{
    bool mask = (pc.flags & 1) != 0;
    bool hdr = !mask && (pc.flags & 32) != 0;
    int stride = hdr ? 1024 : 256;

    bool automatic = (pc.flags & 1024) != 0;
    bool logarithmic = (pc.flags & 512) != 0 || (automatic && hdr);
    // Two pixels above the plot supply the Auto button's Lin and Log lights.
    if ((pc.flags & 2048) != 0)
    {
        bool lit = samples > 0u && (uv.x >= 0.5) == logarithmic;
        outColor = vec4(lit ? vec3(pc.accent[0], pc.accent[1], pc.accent[2]) : vec3(0.0), 1.0);
        return;
    }

    // Join bin centers when magnified. Keep narrow peaks when multiple
    // bins share a column. Neither operation changes the measured counts.
    int width = max(1, int(round(1.0 / fwidth(uv.x))));
    vec3 n = vec3(0);
    if (width > stride)
    {
        float x = clamp(uv.x * stride - 0.5, 0.0, float(stride - 1));
        int i = int(x);
        n = mix(binCounts(i, stride, mask), binCounts(min(i + 1, stride - 1), stride, mask), fract(x));
    }
    else
    {
        int column = clamp(int(uv.x * width), 0, width - 1);
        for (int i = column * stride / width; i < (column + 1) * stride / width; ++i)
            n = max(n, binCounts(i, stride, mask));
    }

    // Convert the SDR fixed-point counters back to pixel counts before log.
    float unit = hdr || mask ? 1.0 : 1.0 / 256.0;
    n *= unit;
    float top = float(max(peak, 1u)) * unit;
    // Bound Auto SDR zoom as a large highlight moves across the last bins.
    if (automatic && !hdr && !mask)
    {
        float mean = float(samples) / 256.0;
        top = min(top, clamp(float(interiorPeak), mean, 5.0 * mean) * unit);
    }
    top = max(top, unit);
    vec3 h = logarithmic ? log2(1.0 + n) / log2(1.0 + top) : n / top;
    float grid = hdr ? 5.0 : 4.0;
    vec3 color = vec3(0.012,0.014,0.024);
    if (fract(uv.x * grid) < fwidth(uv.x) * grid || fract(uv.y * 4.0) < fwidth(uv.y) * 4.0)
        color = vec3(0.065);
    // Add each primary in linear light. Equal coverage produces neutral gray.
    vec3 coverage = clamp((h - (1.0 - uv.y)) / fwidth(uv.y) + 0.5, 0.0, 1.0);
    color += coverage * (mask ? 0.75 : mix(0.52, 0.92, 1.0 - uv.y));
    float ev = uv.x * 20.0 - 12.0;
    if (hdr && abs(ev) < fwidth(uv.x) * 12.0) color = vec3(pc.accent[0], pc.accent[1], pc.accent[2]);
    float threshold = encodeOutput(vec4(pc.ceiling), pc.headroom).r;
    if (hdr && (pc.flags & 16) != 0 && abs(ev - log2(threshold)) < fwidth(uv.x) * 15.0)
        color = vec3(1,0.06,0.08);

    outColor = vec4(color,1);
}
