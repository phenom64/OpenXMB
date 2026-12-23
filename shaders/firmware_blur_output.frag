#version 450

// glutils/BlurOutput.fpo, composited over the sharp frame. The four
// ConeFilter levels form the slices of the firmware's 3D _Tex; LOD picks
// the slice (z = saturate((LOD - 2) / 4) + 0.1), jitters the lookup with
// noise scaled by LOD and fades the blur in with alpha = saturate(LOD / 2).
// MILK blends in the firmware's (0.5, 0.5, 1) tint.
layout(set = 0, binding = 0) uniform sampler2D sharp;
layout(set = 0, binding = 1) uniform sampler2D level0;
layout(set = 0, binding = 2) uniform sampler2D level1;
layout(set = 0, binding = 3) uniform sampler2D level2;
layout(set = 0, binding = 4) uniform sampler2D level3;
layout(push_constant) uniform Push {
    float lod;
    float milk;
} pc;
layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

// The firmware's _Noise is a 32x32 texture tiled every 64 pixels with
// bilinear filtering; this is the same structure built from a hash.
vec3 lattice(ivec2 p) {
    p &= 31;
    uint h = uint(p.x) * 73856093u ^ uint(p.y) * 19349663u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return vec3(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u) / 255.0;
}
vec3 noise(vec2 window) {
    vec2 t = window * (32.0 / 64.0) - 0.5;
    ivec2 i = ivec2(floor(t));
    vec2 f = t - vec2(i);
    return mix(mix(lattice(i), lattice(i + ivec2(1, 0)), f.x),
               mix(lattice(i + ivec2(0, 1)), lattice(i + ivec2(1, 1)), f.x), f.y);
}

vec3 sample_blur_level(int index, vec2 uv) {
    if (index <= 0) return texture(level0, uv).rgb;
    if (index == 1) return texture(level1, uv).rgb;
    if (index == 2) return texture(level2, uv).rgb;
    return texture(level3, uv).rgb;
}

void main() {
    vec3 n = noise(gl_FragCoord.xy) - 0.5;
    vec2 uv = in_uv + pc.lod * n.xy * vec2(0.0004, 0.000225);
    // 3D texture with 4 slices: texel coordinate z * 4 - 0.5, clamped.
    float z = clamp((pc.lod - 2.0) / 4.0, 0.0, 1.0) + 0.1;
    float slice = clamp(z * 4.0 - 0.5, 0.0, 3.0);
    int s0 = int(floor(slice));
    vec3 blur = mix(sample_blur_level(s0, uv), sample_blur_level(min(s0 + 1, 3), uv), slice - float(s0));

    float a = clamp(pc.lod * 0.5, 0.0, 1.0);
    float mw = pc.milk * 0.5;
    float m = mw * a;
    vec3 c = n * (1.0 / 128.0) + blur;
    float alpha = a + mw - m;
    vec3 rgb = (c * (a - m) + mw * vec3(0.5, 0.5, 1.0)) / max(alpha, 1e-6);
    // Source-alpha blend over the sharp frame, as the firmware draws it.
    vec3 base = texture(sharp, in_uv).rgb;
    out_color = vec4(mix(base, rgb, clamp(alpha, 0.0, 1.0)), 1.0);
}
