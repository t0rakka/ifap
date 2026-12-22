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

float integrateSource(float a, float b, int stride, int channel, bool mask, int bridge)
{
    if (b < a)
    {
        float swap = a;
        a = b;
        b = swap;
    }
    a = clamp(a, 0.0, float(stride));
    b = clamp(b, 0.0, float(stride));
    float width = b - a;
    if (width <= 0.0)
        return 0.0;
    // Two taps per source code keeps a stretched or compressed interval smooth.
    int taps = clamp(int(ceil(width * 2.0)), 1, 32);
    float sum = 0.0;
    for (int t = 0; t < taps; ++t)
        sum += density(a + (float(t) + 0.5) * width / float(taps), stride, channel, mask, bridge);
    return sum * width / float(taps);
}

// Output sRGB code back to the source code that lands there after exposure.
// valid is false when darkening leaves that output above the new white point.
float sourceForOutput(float x, float gain, out bool valid)
{
    float encoded = clamp(x / 255.0, 0.0, 1.0);
    float source = srgbDecode(encoded) / max(gain, 1e-6);
    valid = source <= 1.0;
    return srgbEncode(clamp(source, 0.0, 1.0)) * 255.0;
}

float sdrClipSource(float gain)
{
    if (gain <= 1.0)
        return 255.0;
    return srgbEncode(1.0 / gain) * 255.0;
}

float exposedCount(float x0, float x1, int stride, int channel, bool mask, int bridge, bool hdr)
{
    if (hdr)
    {
        // Gain is a multiply in linear light, so the log-binned curve only shifts.
        // Keep only the source interval that still lands on the plot, and pile
        // the part that shifts past an edge into the column that crosses it.
        float shift = log2(max(pc.gain, 1e-6)) * float(stride) / 20.0;
        float visLo = shift < 0.0 ? -shift : 0.0;
        float visHi = shift > 0.0 ? float(stride) - shift : float(stride);
        float s0 = clamp(x0 - shift, visLo, visHi);
        float s1 = clamp(x1 - shift, visLo, visHi);
        float count = integrateSource(s0, s1, stride, channel, mask, bridge);
        if (shift < 0.0 && x0 <= 0.0 && x1 > 0.0)
            count += integrateSource(0.0, -shift, stride, channel, mask, bridge);
        if (shift > 0.0 && x0 < float(stride) && x1 >= float(stride))
            count += integrateSource(float(stride) - shift, float(stride), stride, channel, mask, bridge);
        return count;
    }

    // Darkening moves white left. Integrate only the part of the column that
    // still lands inside the exposed range, otherwise the leftover tail piles
    // into the column that crosses the new white point.
    float outMax = pc.gain < 1.0 ? srgbEncode(pc.gain) * 255.0 : 255.0;
    float a = clamp(x0, 0.0, outMax);
    float b = clamp(x1, 0.0, outMax);
    float count = 0.0;
    if (b > a)
    {
        bool validA;
        bool validB;
        float s0 = sourceForOutput(a, pc.gain, validA);
        float s1 = sourceForOutput(b, pc.gain, validB);
        float clip = sdrClipSource(pc.gain);
        count = integrateSource(min(s0, clip), min(s1, clip), stride, channel, mask, bridge);
    }
    // Samples brighter than white after exposure pile up on the last code.
    if (pc.gain > 1.0 && x0 < 255.0 && x1 >= 255.0)
        count += integrateSource(sdrClipSource(pc.gain), 255.0, stride, channel, mask, bridge);
    return count;
}

float columnSample(float center, float pixel, int stride, int channel, bool mask, int bridge, bool hdr)
{
    float width = max(pixel, 1.5);
    float x0 = center - 0.5 * width;
    float x1 = center + 0.5 * width;
    if (mask)
        return integrateSource(x0, x1, stride, channel, mask, bridge) / width;
    return exposedCount(x0, x1, stride, channel, mask, bridge, hdr) / width;
}

float displayPeak(int stride, bool mask, int bridgeR, int bridgeG, int bridgeB, bool hdr)
{
    if (mask)
        return float(max(peak, 1u));
    float top = 1.0;
    for (int i = 0; i < stride; ++i)
    {
        float x = float(i) + 0.5;
        top = max(top, exposedCount(x - 0.5, x + 0.5, stride, 0, false, bridgeR, hdr));
        top = max(top, exposedCount(x - 0.5, x + 0.5, stride, 1, false, bridgeG, hdr));
        top = max(top, exposedCount(x - 0.5, x + 0.5, stride, 2, false, bridgeB, hdr));
    }
    return top;
}

void main()
{
    bool mask = (pc.flags & 1) != 0;
    bool hdr = !mask && (pc.flags & 32) != 0;
    int stride = hdr ? 1024 : 256;

    float center = uv.x * float(stride);
    float pixel = max(fwidth(center), 1e-4);
    int bridgeR = mask ? 2 : occupiedBridge(stride, 0, mask);
    int bridgeG = mask ? bridgeR : occupiedBridge(stride, 1, false);
    int bridgeB = mask ? bridgeR : occupiedBridge(stride, 2, false);

    vec3 n;
    if (mask)
        n = vec3(columnSample(center, pixel, stride, 0, true, bridgeR, false));
    else
    {
        n.x = columnSample(center, pixel, stride, 0, false, bridgeR, hdr);
        n.y = columnSample(center, pixel, stride, 1, false, bridgeG, hdr);
        n.z = columnSample(center, pixel, stride, 2, false, bridgeB, hdr);
    }

    float top = displayPeak(stride, mask, bridgeR, bridgeG, bridgeB, hdr);
    vec3 h = log2(1.0 + n) / log2(1.0 + top);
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
