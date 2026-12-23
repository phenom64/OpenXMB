#version 450

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_Src;

// Per-channel 15-tap separable RGB Gaussian (k = 0..7) matching Gaussian.vpo/.fpo
layout(push_constant) uniform Push {
    vec4 offset_lod; // xy=texel step (1/W, 0) or (0, 1/H), z=mip_lod, w=mode (-1=average 8 rows, 0=copy, 1=gaussian)
    vec4 wR0;        // k=0..3 for R
    vec4 wR1;        // k=4..7 for R
    vec4 wG0;        // k=0..3 for G
    vec4 wG1;        // k=4..7 for G
    vec4 wB0;        // k=0..3 for B
    vec4 wB1;        // k=4..7 for B
} pc;

vec3 get_weight(int k) {
    if (k == 0) return vec3(pc.wR0.x, pc.wG0.x, pc.wB0.x);
    if (k == 1) return vec3(pc.wR0.y, pc.wG0.y, pc.wB0.y);
    if (k == 2) return vec3(pc.wR0.z, pc.wG0.z, pc.wB0.z);
    if (k == 3) return vec3(pc.wR0.w, pc.wG0.w, pc.wB0.w);
    if (k == 4) return vec3(pc.wR1.x, pc.wG1.x, pc.wB1.x);
    if (k == 5) return vec3(pc.wR1.y, pc.wG1.y, pc.wB1.y);
    if (k == 6) return vec3(pc.wR1.z, pc.wG1.z, pc.wB1.z);
    return vec3(pc.wR1.w, pc.wG1.w, pc.wB1.w);
}

void main() {
    if (pc.offset_lod.w < -0.5) {
        vec4 rows = vec4(0.0);
        for (int i = 0; i < 8; ++i) {
            rows += 0.125 * textureLod(u_Src, in_uv + vec2(0.0, (float(i) - 3.5) * pc.offset_lod.y), 0.0);
        }
        out_color = rows;
        return;
    }
    if (pc.offset_lod.w < 0.5) {
        out_color = textureLod(u_Src, in_uv, pc.offset_lod.z);
        return;
    }
    vec4 center = textureLod(u_Src, in_uv, pc.offset_lod.z);
    vec3 acc = center.rgb * get_weight(0);
    vec2 step_uv = pc.offset_lod.xy;
    for (int k = 1; k <= 7; ++k) {
        vec3 w = get_weight(k);
        if (w.r + w.g + w.b <= 0.0) {
            continue;
        }
        vec2 d = step_uv * float(k);
        vec3 s_pos = textureLod(u_Src, in_uv + d, pc.offset_lod.z).rgb;
        vec3 s_neg = textureLod(u_Src, in_uv - d, pc.offset_lod.z).rgb;
        acc += (s_pos + s_neg) * w;
    }
    out_color = vec4(acc, center.a);
}
