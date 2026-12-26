layout(set = 0, binding = 0) uniform sampler2D uTexture;
layout(push_constant) uniform Push
{
    layout(offset = 0) vec4 uTransform;
    layout(offset = 16) vec2 uTexScale;
    layout(offset = 24) int filterMode;
    layout(offset = 28) int flags;
    layout(offset = 32) float checkerSize;
    layout(offset = 36) float opacity;
    layout(offset = 40) float gain;
    layout(offset = 44) float sharpen;
    layout(offset = 48) float ceiling;
    layout(offset = 64) vec4 tile;
    layout(offset = 80) vec2 viewport;
    layout(offset = 88) float headroom;
} pc;

vec4 cubic(float v)
{
    vec4 n = vec4(1.0, 2.0, 3.0, 4.0) - v;
    vec4 s = n * n * n;
    float x = s.x;
    float y = s.y - 4.0 * s.x;
    float z = s.z - 4.0 * s.y + 6.0 * s.x;
    float w = 6.0 - x - y - z;
    return vec4(x, y, z, w);
}

vec4 texture_filter(sampler2D tex, vec2 uv, vec2 texscale)
{
    uv /= texscale;
    uv -= vec2(0.5, 0.5);

    float fx = fract(uv.x);
    float fy = fract(uv.y);
    uv.x -= fx;
    uv.y -= fy;

    vec4 cx = cubic(fx);
    vec4 cy = cubic(fy);

    vec4 c = vec4(uv.x - 0.5, uv.x + 1.5, uv.y - 0.5, uv.y + 1.5);
    vec4 s = vec4(cx.x + cx.y, cx.z + cx.w, cy.x + cy.y, cy.z + cy.w);
    vec4 offset = c + vec4(cx.y, cx.w, cy.y, cy.w) / s;

    vec4 sample0 = texture(tex, vec2(offset.x, offset.z) * texscale);
    vec4 sample1 = texture(tex, vec2(offset.y, offset.z) * texscale);
    vec4 sample2 = texture(tex, vec2(offset.x, offset.w) * texscale);
    vec4 sample3 = texture(tex, vec2(offset.y, offset.w) * texscale);

    float sx = s.x / (s.x + s.y);
    float sy = s.z / (s.z + s.w);

    return mix(mix(sample3, sample2, sx), mix(sample1, sample0, sx), sy);
}

// Modes match TextureFilter. Compute the separable weights only
// once per axis. The Lanczos window spans three source texels.
vec2 kernel(vec2 t)
{
    vec2 x = abs(t);
    if (pc.filterMode == 1)
        return max(1.0 - x, 0.0);
    if (pc.filterMode == 2)
        return mix(pow(max(2.0-x, 0.0), vec2(3.0))/6.0,
                   (4.0 + x*x*(3.0*x-6.0))/6.0, lessThan(x, vec2(1.0)));
    if (pc.filterMode == 3)
        return mix(2.0 + x*(-4.0 + x*(2.5 - 0.5*x)),
                   1.0 + x*x*(1.5*x - 2.5), lessThan(x, vec2(1.0)));
    vec2 p = max(x, vec2(1e-5)) * 3.14159265359;
    return 3.0 * sin(p) * sin(p/3.0) / (p*p);
}

vec4 reconstruct(vec2 texcoord, bool associate)
{
    if (pc.filterMode == 0)
    {
        vec4 c = texture(uTexture, texcoord);
        if (associate) c.rgb *= c.a;
        return c;
    }
    // Opaque images can use the hardware bilinear fast paths.
    if (!associate && pc.filterMode == 1)
        return texture(uTexture, texcoord);
    if (!associate && pc.filterMode == 2)
        return texture_filter(uTexture, texcoord, pc.uTexScale);

    int radius = pc.filterMode == 4 ? 3 : min(pc.filterMode, 2);
    vec2 pos = texcoord / pc.uTexScale - 0.5;
    ivec2 origin = ivec2(floor(pos)) + 1 - radius;
    ivec2 last = textureSize(uTexture, 0) - 1;
    vec2 weights[6];
    vec2 total = vec2(0);
    for (int i = 0; i < 2*radius; ++i)
    {
        weights[i] = kernel(vec2(i+1-radius) - fract(pos));
        total += weights[i];
    }
    vec4 result = vec4(0);
    for (int j = 0; j < 2*radius; ++j)
    for (int i = 0; i < 2*radius; ++i)
    {
        ivec2 q = clamp(origin + ivec2(i,j), ivec2(0), last);
        vec4 c = texelFetch(uTexture, q, 0);
        // Associate each tap before filtering to prevent color
        // from transparent texels leaking into the visible edge.
        if (associate) c.rgb *= c.a;
        result += c * (weights[i].x * weights[j].y);
    }
    return result / (total.x * total.y);
}

// Sample the cross around the reconstructed pixel. Weight each neighbor
// by coverage so that hidden RGB cannot introduce halos on cutout edges.
vec3 neighbor(vec2 uv, vec3 center, bool associate, bool premul)
{
    vec4 n = textureLod(uTexture, uv, 0);
    if (associate)
        return (n.rgb - center) * n.a;
    return n.rgb - center * (premul ? n.a : 1.0);
}


// Both passes evaluate the same exposed, unassociated image color.
// Checkerboard composition and clipping stripes belong to the viewer.
vec4 sampleImage(vec2 texcoord, vec2 pixelSize)
{
    bool mask = (pc.flags & 1) != 0;
    bool checker = (pc.flags & 2) != 0;
    bool premul = (pc.flags & 4) != 0;
    bool associate = checker && !mask && !premul && (pc.flags & 8) != 0;
    vec4 c;
    if (pc.tile.z > 0.0)
    {
        // Clamp to texel centers so filtering cannot bleed adjacent images.
        vec2 p = pc.tile.xy + clamp(texcoord * pc.tile.zw, vec2(0.5), pc.tile.zw - 0.5);
        c = textureLod(uTexture, p / vec2(textureSize(uTexture, 0)), 0.0);
        if (associate) c.rgb *= c.a;
    }
    else
        c = reconstruct(texcoord, associate);
    vec2 stepUV = max(pc.uTexScale, pixelSize);
    float alpha = clamp(c.a, 0.0, 1.0);
    if (mask)
        c.rgb = vec3(alpha);
    else
    {
        bool covered = checker && (associate || premul);
        float coverage = covered ? alpha : 1.0;
        vec3 rgb = c.rgb / max(coverage, 1e-6);
        if (pc.sharpen > 0.0)
        {
            vec2 dx = vec2(stepUV.x, 0.0), dy = vec2(0.0, stepUV.y);
            vec3 delta = neighbor(texcoord - dx, rgb, associate, covered && premul)
                       + neighbor(texcoord + dx, rgb, associate, covered && premul)
                       + neighbor(texcoord - dy, rgb, associate, covered && premul)
                       + neighbor(texcoord + dy, rgb, associate, covered && premul);
            rgb -= delta * (0.25 * pc.sharpen);
        }
        rgb *= (pc.flags & 8192) != 0 ? exp2(meteredEV) : pc.gain;
        c.rgb = rgb;
    }
    return vec4(c.rgb, alpha);
}
