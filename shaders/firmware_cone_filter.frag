#version 450

// glutils/ConeFilter.fpo: four bilinear taps on the diagonals at +-step
// texels, colour weighted by each tap's alpha, alpha averaged. Applied four
// times at 256x144 with steps 0.5, 1, 2 and 4 (matches the PS3 capture to
// MAE < 5e-5 per pass).
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform Push {
    vec2 step_uv;
} pc;
layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 c0 = texture(src, in_uv + vec2(-pc.step_uv.x, -pc.step_uv.y));
    vec4 c1 = texture(src, in_uv + vec2( pc.step_uv.x, -pc.step_uv.y));
    vec4 c2 = texture(src, in_uv + vec2(-pc.step_uv.x,  pc.step_uv.y));
    vec4 c3 = texture(src, in_uv + vec2( pc.step_uv.x,  pc.step_uv.y));
    float sa = c0.a + c1.a + c2.a + c3.a;
    vec3 rgb = (c0.rgb * c0.a + c1.rgb * c1.a + c2.rgb * c2.a + c3.rgb * c3.a) / max(sa, 1e-8);
    out_color = vec4(rgb, sa * 0.25);
}
