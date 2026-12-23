#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 0) out vec2 texcoord;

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
} pc;

void main()
{
    texcoord = inPosition * vec2(0.5, 0.5) + vec2(0.5);
    if ((pc.flags & 64) != 0) texcoord = texcoord.yx;
    if ((pc.flags & 128) != 0) texcoord.x = 1.0 - texcoord.x;
    if ((pc.flags & 256) != 0) texcoord.y = 1.0 - texcoord.y;
    gl_Position = vec4((inPosition + pc.uTransform.xy) * pc.uTransform.zw, 0.0, 1.0);
}
