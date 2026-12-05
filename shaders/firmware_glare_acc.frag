#version 450

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_Mip;

layout(push_constant) uniform Push {
    vec4 params; // x=weight, y=0, z=0, w=0
} pc;

void main() {
    out_color = vec4(texture(u_Mip, in_uv).rgb * pc.params.x, 0.0);
}
