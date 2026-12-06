#version 450

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_Ribbon; // full-res R16F
layout(set = 0, binding = 1) uniform sampler2D u_BgGrad; // 64x32 RGBA16F (row 0 = bottom horizon, row 31 = top sky)

layout(push_constant) uniform Push {
    vec4 colour1;     // BACKGROUND.mnu 1 RGB (vgrad bottom)
    vec4 colour2;     // BACKGROUND.mnu 2 RGB (vgrad top)
    vec4 colour3;     // BACKGROUND.mnu 3 RGB (hgrad left)
    vec4 colour4;     // BACKGROUND.mnu 4 RGB (hgrad right)
    vec4 hdr;         // x=exposure, y=white_sqr_rcp, z=glare_thresh, w=waves_enabled
    vec4 resolution;  // x=width, y=height, z=1/width, w=1/height
} pc;

// 4-tap bicubic B-spline upsample matching bg_copy.fpo (_BicubicTable)
vec3 sample_bg_bicubic(vec2 uv) {
    vec2 texSize = vec2(64.0, 32.0);
    vec2 invSize = 1.0 / texSize;
    vec2 tc = uv * texSize - 0.5;
    vec2 f = fract(tc);
    vec2 tc0 = tc - f;

    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    vec2 w0 = (1.0 / 6.0) * (-f3 + 3.0 * f2 - 3.0 * f + 1.0);
    vec2 w1 = (1.0 / 6.0) * (3.0 * f3 - 6.0 * f2 + 4.0);
    vec2 w2 = (1.0 / 6.0) * (-3.0 * f3 + 3.0 * f2 + 3.0 * f + 1.0);
    vec2 w3 = (1.0 / 6.0) * f3;

    vec2 s0 = w0 + w1;
    vec2 s1 = w2 + w3;
    vec2 f0 = w1 / max(s0, vec2(1e-6));
    vec2 f1 = w3 / max(s1, vec2(1e-6));

    vec2 t0 = (tc0 - 0.5 + f0) * invSize;
    vec2 t1 = (tc0 + 1.5 + f1) * invSize;

    vec3 c00 = texture(u_BgGrad, vec2(t0.x, t0.y)).rgb;
    vec3 c10 = texture(u_BgGrad, vec2(t1.x, t0.y)).rgb;
    vec3 c01 = texture(u_BgGrad, vec2(t0.x, t1.y)).rgb;
    vec3 c11 = texture(u_BgGrad, vec2(t1.x, t1.y)).rgb;

    return (c00 * s0.x + c10 * s1.x) * s0.y + (c01 * s0.x + c11 * s1.x) * s1.y;
}

void main() {
    // Ribbon lookup with exact _ScreenOffset = (0.25, 0.25) and PS3 8-bit rt_e163 hardware ceiling (17/32 = 0.53125)
    vec2 rib_uv = (gl_FragCoord.xy + vec2(0.25)) * pc.resolution.zw;
    float L = (pc.hdr.w > 0.5) ? min(texture(u_Ribbon, rib_uv).r, 0.53125) : 0.0;

    // Background texture has row 0 = bottom horizon, row 31 = top sky; flip V from Vulkan top-down UV
    vec2 bg_uv = vec2(in_uv.x, 1.0 - in_uv.y);
    vec3 bg = sample_bg_bicubic(bg_uv);

    // colour1 is top-of-screen (in_uv.y = 0), colour2 is bottom-of-screen (in_uv.y = 1)
    vec3 vgrad = mix(pc.colour1.rgb, pc.colour2.rgb, in_uv.y);
    vec3 hgrad = mix(pc.colour3.rgb, pc.colour4.rgb, in_uv.x);

    // On standard XMB (neutral hgrad where colour3 == colour4), apply a photographic soft-knee
    // and subtle sky-hue silk scattering so every fold is richly visible and blended with the
    // XMB sky colour (+0.05 body, +0.11 folds, +0.17 max creases) without EVER flaring bright
    // many seconds later when folds pinch tightly over a daytime sunspot. Music Visualiser
    // (colour3 != colour4) bypasses this completely.
    float isNeutralXmb = 1.0 - clamp(length(pc.colour3.rgb - pc.colour4.rgb) * 4.0, 0.0, 1.0);
    vec3 bgCol = bg * vgrad;
    float bgMax = max(bgCol.r, max(bgCol.g, bgCol.b));
    float skyHeadroom = mix(1.14, 0.84, smoothstep(0.10, 0.55, bgMax));
    float L_xmb = ((L * 2.10) / (1.0 + 10.5 * L)) * skyHeadroom;
    float L_final = mix(L, L_xmb, isNeutralXmb);

    vec3 skyHue = (bgMax > 0.04)
        ? mix(vec3(1.0), bgCol / max(bgMax, 1e-4), smoothstep(0.04, 0.22, bgMax))
        : vec3(1.0);
    float specWhite = smoothstep(0.10, 0.18, L_xmb);
    vec3 xmbSilkTint = mix(mix(vec3(1.0), skyHue, 0.44), vec3(1.0), specWhite * 0.58);
    vec3 ribbonTint = mix(hgrad, hgrad * xmbSilkTint, isNeutralXmb);

    vec3 C = L_final * ribbonTint + bgCol;

    // Exact half-texel black-level shift from RSX ExposeTex0/1 (0-ULP match)
    vec3 c_eff = clamp((C * 8.0 - 0.5) / 127.0, 0.0, 1.0) * 16.0;
    vec3 v = c_eff * pc.hdr.x;
    vec3 T = v * (1.0 + v * pc.hdr.y) / (1.0 + v); // Extended Reinhard

    float Tmax = max(T.r, max(T.g, T.b));
    float A = (Tmax > 0.0) ? (Tmax - pc.hdr.z) * max(1.0, Tmax) / 8.0 : 0.0;

    // 3-bit sub-LSB dither matching preexpose_Noise * 0.125
    float n3 = floor(fract(sin(dot(floor(gl_FragCoord.xy), vec2(12.9898, 78.233))) * 43758.5453) * 8.0) / 255.0;
    out_color = clamp(vec4(T + n3 * 0.125, A), 0.0, 1.0);
}
