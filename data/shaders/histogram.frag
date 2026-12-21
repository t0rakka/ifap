#version 450

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(std430, binding = 1) readonly buffer Histogram { uint bins[3 * 1024]; uint peak; };
layout(push_constant) uniform Push
{
    layout(offset = 28) int flags;
    layout(offset = 40) float gain;
    layout(offset = 48) float ceiling;
    layout(offset = 52) float accent[3];
} pc;

uint binCount(int i, int stride, int channel, bool mask)
{
    if (mask) return bins[i];
    return bins[channel * stride + i];
}

float srgbEncode(float linear)
{
    linear = clamp(linear, 0.0, 1.0);
    return linear <= 0.0031308 ? 12.92 * linear : 1.055 * pow(linear, 1.0 / 2.4) - 0.055;
}

float srgbDecode(float encoded)
{
    return encoded <= 0.04045 ? encoded / 12.92 : pow((encoded + 0.055) / 1.055, 2.4);
}

float sdrSampleGap(float gain)
{
    int previous = int(round(srgbEncode(clamp(srgbDecode(0.0) * gain, 0.0, 1.0)) * 255.0));
    int gap = 1;
    for (int code = 1; code < 256; ++code)
    {
        int bin = int(round(srgbEncode(clamp(srgbDecode(float(code) / 255.0) * gain, 0.0, 1.0)) * 255.0));
        gap = max(gap, bin - previous);
        previous = bin;
    }
    return float(max(gap, 1));
}

// Low-bit sources, such as A4R4G4B4, occupy every Nth code and leave the
// bins between those samples empty. Bridge that regular spacing. A single
// wide hole in an otherwise dense histogram stays open.
int occupiedBridge(int stride, int channel, bool mask)
{
    int prev = -1;
    int occupied = 0;
    int maxGap = 1;
    int secondGap = 1;
    for (int i = 0; i < stride; ++i)
    {
        if (binCount(i, stride, channel, mask) == 0u)
            continue;
        if (prev >= 0)
        {
            int gap = i - prev;
            if (gap > maxGap)
            {
                secondGap = maxGap;
                maxGap = gap;
            }
            else if (gap > secondGap)
                secondGap = gap;
        }
        prev = i;
        occupied++;
    }
    if (occupied < 4)
        return 1;
    if (maxGap > secondGap + max(2, secondGap / 2))
        return secondGap;
    return maxGap;
}

// Empty bins inside a short hole are missing samples, not a true zero.
// Bridge them from the nearest occupied bins so the curve stays continuous.
float sourceCount(int i, int stride, int channel, bool mask, int bridge)
{
    if (i < 0 || i >= stride)
        return 0.0;
    uint count = binCount(i, stride, channel, mask);
    if (count != 0u || bridge <= 1)
        return float(count);

    int left = -1;
    int right = -1;
    for (int d = 1; d <= bridge; ++d)
    {
        int L = i - d;
        int R = i + d;
        if (left < 0 && L >= 0 && binCount(L, stride, channel, mask) != 0u)
            left = L;
        if (right < 0 && R < stride && binCount(R, stride, channel, mask) != 0u)
            right = R;
        if (left >= 0 && right >= 0)
            break;
    }
    if (left < 0 || right < 0)
        return 0.0;
    float t = float(i - left) / float(right - left);
    return mix(float(binCount(left, stride, channel, mask)),
               float(binCount(right, stride, channel, mask)), t);
}

// Bin i is the sample at source coordinate i + 0.5.
float density(float x, int stride, int channel, bool mask, int bridge)
{
    float u = x - 0.5;
    int i = int(floor(u));
    float t = fract(u);
    return mix(sourceCount(i, stride, channel, mask, bridge),
               sourceCount(i + 1, stride, channel, mask, bridge), t);
}

// Each screen column integrates the source curve across the bins it covers.
// A minimum width of about one bin keeps single-bin rounding dips from
// drawing as vertical bars when the plot is wider than the bin count.
float columnSample(float center, float pixel, int stride, int channel, bool mask, int bridge)
{
    float width = max(pixel, 1.5);
    int taps = clamp(int(ceil(width)), 1, 8);
    float sum = 0.0;
    for (int t = 0; t < taps; ++t)
    {
        float x = center + (float(t) + 0.5 - 0.5 * float(taps)) * width / float(taps);
        sum += density(x, stride, channel, mask, bridge);
    }
    return sum / float(taps);
}

void main()
{
    bool mask = (pc.flags & 1) != 0;
    bool hdr = !mask && (pc.flags & 32) != 0;
    int stride = hdr ? 1024 : 256;

    float center = uv.x * float(stride);
    float pixel = max(fwidth(center), 1e-4);
    int bridge = 1;
    if (!hdr)
        bridge = mask ? 2 : max(int(ceil(sdrSampleGap(pc.gain))), 2);

    vec3 n;
    if (mask)
        n = vec3(columnSample(center, pixel, stride, 0, true, max(bridge, occupiedBridge(stride, 0, true))));
    else
    {
        n.x = columnSample(center, pixel, stride, 0, false, max(bridge, occupiedBridge(stride, 0, false)));
        n.y = columnSample(center, pixel, stride, 1, false, max(bridge, occupiedBridge(stride, 1, false)));
        n.z = columnSample(center, pixel, stride, 2, false, max(bridge, occupiedBridge(stride, 2, false)));
    }

    vec3 h = log2(1.0 + n) / log2(1.0 + float(max(peak, 1u)));
    float grid = hdr ? 5.0 : 4.0;
    vec3 color = vec3(0.012,0.014,0.024);
    if (fract(uv.x * grid) < fwidth(uv.x) * grid || fract(uv.y * 4.0) < fwidth(uv.y) * 4.0)
        color = vec3(0.065);
    // Add each primary in linear light. Equal coverage produces neutral gray.
    vec3 coverage = clamp((h - (1.0 - uv.y)) / fwidth(uv.y) + 0.5, 0.0, 1.0);
    color += coverage * (mask ? 0.75 : mix(0.52, 0.92, 1.0 - uv.y));
    float ev = uv.x * 20.0 - 12.0;
    if (hdr && abs(ev) < fwidth(uv.x) * 12.0) color = vec3(pc.accent[0], pc.accent[1], pc.accent[2]);
    if (hdr && (pc.flags & 16) != 0 && abs(ev - log2(pc.ceiling)) < fwidth(uv.x) * 15.0)
        color = vec3(1,0.06,0.08);
    outColor = vec4(color,1);
}
