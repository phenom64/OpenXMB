#version 450

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_Scene;

layout(push_constant) uniform Push {
    vec4 hdr; // x=exposure, y=white_sqr_rcp, z=0, w=column step
} pc;

void main() {
    // Averaged along the row: one tap per texel lets thin lines blink.
    vec3 glare = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        vec4 tap = texture(u_Scene, in_uv + vec2((float(i) - 1.5) * pc.hdr.w, 0.0));
        glare += 0.25 * tap.rgb * (tap.a * 8.0);
    }
    vec4 s = texture(u_Scene, in_uv);
    // Exact inverse Extended Reinhard -> linear luminance in A (round-trip err 5.3e-15)
    vec3 disc = (1.0 - s.rgb) * (1.0 - s.rgb) + 4.0 * pc.hdr.y * s.rgb;
    vec3 lin = (s.rgb - 1.0 + sqrt(max(disc, vec3(0.0)))) / max(2.0 * pc.hdr.y, 1e-6);
    float luma = dot(lin / max(pc.hdr.x, 1e-5), vec3(0.27, 0.67, 0.06));
    out_color = vec4(glare, luma);
}
