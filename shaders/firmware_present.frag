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

// Integer PCG hash for the dither: fract(sin(dot(...))) loses precision at
// large pixel coordinates and draws diagonal streaks, which HDR makes visible.
uint pcg_hash(uint v) {
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}
float dither_hash(uvec2 p, uint seed) {
    return float(pcg_hash(p.x + pcg_hash(p.y + pcg_hash(seed)))) * (1.0 / 4294967296.0);
}

void main() {
    vec3 scene = texture(u_Scene, in_uv).rgb;
    vec3 glare = texture(u_Glare, in_uv).rgb * pc.glare_params.x;
    // ToneApplyDisplay: additive max(glare * glareWeight - n3 * 0.125, 0)
    float n3 = floor(dither_hash(uvec2(gl_FragCoord.xy), 0u) * 8.0) / 255.0;
    vec3 rgb = clamp(scene + max(glare - n3 * 0.125, vec3(0.0)), 0.0, 1.0);

    if (pc.glare_params.y > 0.5) {
        float exp_scale = clamp(mix(pc.glare_params.z, pc.glare_params.w, clamp(in_uv.y, 0.0, 1.0)), 0.0, 1.2);
        rgb = clamp(rgb * exp_scale, 0.0, 1.0);
    }
    if (pc.corner_glow.a > 0.0001) {
        vec2 delta = in_uv - pc.corner_geom.xy;
        vec2 d = delta * pc.corner_geom.zw;
        float r2 = dot(d, d);
        if (pc.corner_glow.a > 0.65) {
            // Prototype 0.90 star-streak & crimson energy orb:
            // tight glowing core + soft wide ambient crimson aura (not a washed-out oval).
            float orb_core = smoothstep(1.25, 0.15, sqrt(r2));
            float hot_star = exp(-r2 * 8.5);
            vec2 wide_d = delta * vec2(2.1, 2.6);
            float wide_aura = exp(-dot(wide_d, wide_d) * 1.45);
            float str = pc.corner_glow.a - 0.65;
            vec3 core_col = mix(pc.corner_glow.rgb, vec3(1.0, 0.85, 0.92), clamp(pc.corner_glow.b * 1.6, 0.0, 0.85));
            rgb = clamp(rgb + pc.corner_glow.rgb * (str * 0.42 * wide_aura)
                            + pc.corner_glow.rgb * (str * 1.25 * orb_core)
                            + core_col * (str * 1.35 * hot_star), 0.0, 1.0);
        } else {
            // Subtle retail gameboot bottom-right XMB colour underglow
            float falloff = exp(-r2 * 1.85);
            rgb = clamp(rgb + pc.corner_glow.rgb * (pc.corner_glow.a * falloff), 0.0, 1.0);
        }
    }
    out_color = vec4(rgb, 1.0);
}
