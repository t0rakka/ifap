#version 450

layout(location = 0) in vec2 vTexcoord;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform Push
{
    layout(offset = 0) vec4 uTransform;
    layout(offset = 16) vec4 uColor;
} pc;

void main()
{
    vec4 c = pc.uColor;
    outColor = vec4(c.rgb * c.a, c.a);
}
