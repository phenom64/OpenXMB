#version 450

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_Scene; // 1920x1080 RGBA8 composite
layout(set = 0, binding = 1) uniform sampler2D u_Glare; // 128x64 RGBA16F accumulated glare

layout(push_constant) uniform Push {
    vec4 glare_params; // x=glare_weight (1.0), y=boot_active, z=boot_exp_top, w=boot_exp_bot
    vec4 corner_glow;  // rgb=colour, a=strength (0 = disabled)
    vec4 corner_geom;  // xy=center UV, zw=inv-radii
} pc;

void main() {
    vec3 scene = texture(u_Scene, in_uv).rgb;
    vec3 glare = texture(u_Glare, in_uv).rgb * pc.glare_params.x;
    // ToneApplyDisplay: additive max(glare * glareWeight - n3 * 0.125, 0)
    float n3 = floor(fract(sin(dot(floor(gl_FragCoord.xy), vec2(12.9898, 78.233))) * 43758.5453) * 8.0) / 255.0;
    vec3 rgb = clamp(scene + max(glare - n3 * 0.125, vec3(0.0)), 0.0, 1.0);

    if (pc.glare_params.y > 0.5) {
        float exp_scale = clamp(mix(pc.glare_params.z, pc.glare_params.w, clamp(in_uv.y, 0.0, 1.0)), 0.0, 1.2);
        rgb = clamp(rgb * exp_scale, 0.0, 1.0);
    }
    if (pc.corner_glow.a > 0.0001) {
        vec2 d = (in_uv - pc.corner_geom.xy) * pc.corner_geom.zw;
        float falloff = exp(-dot(d, d) * 1.85);
        rgb = clamp(rgb + pc.corner_glow.rgb * (pc.corner_glow.a * falloff), 0.0, 1.0);
    }
    out_color = vec4(rgb, 1.0);
}
