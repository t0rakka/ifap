#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 0) out vec2 vTexcoord;

layout(push_constant) uniform Push
{
    layout(offset = 0) vec4 uTransform;
    layout(offset = 16) vec4 uColor;
} pc;

void main()
{
    vTexcoord = inPosition * vec2(0.5, 0.5) + vec2(0.5);
    gl_Position = vec4((inPosition + pc.uTransform.xy) * pc.uTransform.zw, 0.0, 1.0);
}
