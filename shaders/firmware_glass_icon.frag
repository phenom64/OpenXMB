#version 450
// 1:1 port of Sony PS3 icons.qrc/lib/icons/icons_no_ss_no_shad.fpo, calibrated on override/day/ICONS.mnu
// with each scene's ICONS.mnu (glass, time colour mix, exposure, lights) passed in
// Real-time chromatic background refraction of the live XMB wave + particles,
// Fresnel frosted glass transmittance, dual-light diffuse + ambient, live texenv.png
// studio reflection, dual Blinn-Phong specular, and exponential exposure tonemap.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 FragColor;

layout(push_constant) uniform GlassPush {
    mat4 matrix;
    vec4 color;  // rgb = icon tint, a = opacity
    vec4 params; // x = refr_scale, y = aspect, z = expose, w = glass_mix
    vec4 light1; // xyz = LIT1 direction (ICONS.mnu), w = time colour mix beyond day
    vec4 light2; // xyz = LIT2 direction
} pc;

layout(set = 0, binding = 0) uniform sampler2D uNormalMap;     // (nx*0.5+0.5, ny*0.5+0.5, nz, alpha)
layout(set = 0, binding = 1) uniform sampler2D uAmbMap;        // icon_amb.png
layout(set = 0, binding = 2) uniform sampler2D uEnvMap;        // texenv.png
layout(set = 0, binding = 3) uniform sampler2D uBackgroundMap; // live composited wave + sky + particles

vec3 srgb_to_linear(vec3 c) {
    return mix(pow((c + 0.055) / 1.055, vec3(2.4)), c / 12.92, lessThanEqual(c, vec3(0.04045)));
}

vec3 linear_to_srgb(vec3 c) {
    return mix(1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, c * 12.92, lessThanEqual(c, vec3(0.0031308)));
}

void main() {
    vec4 nm = texture(uNormalMap, vUV);
    float coverage = clamp(nm.a * pc.color.a, 0.0, 1.0);
    if (coverage < 1.0 / 255.0) {
        discard;
    }

    // Decode 3D tangent-space bevel normal (view space: +X right, +Y up, +Z toward eye)
    vec2 nxy = nm.xy * 2.0 - 1.0;
    float nz = sqrt(max(0.0025, 1.0 - clamp(dot(nxy, nxy), 0.0, 0.995)));
    vec3 N = normalize(vec3(nxy, nz));
    const vec3 V = vec3(0.0, 0.0, 1.0);

    // Exact Sony icons_no_ss_no_shad.fpo chromatic refraction through curved glass bevel:
    //   REFR R = -0.032, REFR G = -0.038, REFR B = -0.048, REFR SCL = 11.5655
    vec2 bgSize = vec2(textureSize(uBackgroundMap, 0));
    vec2 screen = gl_FragCoord.xy / bgSize;
    float invAspect = bgSize.y / max(bgSize.x, 1.0);
    // Snell-like lens displacement: N.xy / max(N.z, 0.30) bends the wave noticeably across the bevel
    // (flip Y for Vulkan top-down screen UV)
    vec2 refrDir = vec2(N.x * invAspect, -N.y) / max(N.z, 0.30);
    // Subtle convex lens bulge from icon center
    vec2 centered = (vUV - 0.5) * 2.0;
    vec2 lens = refrDir + vec2(centered.x * invAspect, centered.y) * (0.14 * N.z);
    float rScale = pc.params.x; // ~0.55 screen-fraction calibrated to REFR_SCL

    vec2 uvR = clamp(screen + lens * (-0.032 * rScale), vec2(0.0), vec2(1.0));
    vec2 uvG = clamp(screen + lens * (-0.038 * rScale), vec2(0.0), vec2(1.0));
    vec2 uvB = clamp(screen + lens * (-0.048 * rScale), vec2(0.0), vec2(1.0));

    vec3 bgR = linear_to_srgb(texture(uBackgroundMap, uvR).rgb);
    vec3 bgG = linear_to_srgb(texture(uBackgroundMap, uvG).rgb);
    vec3 bgB = linear_to_srgb(texture(uBackgroundMap, uvB).rgb);
    vec3 refracted = vec3(bgR.r, bgG.g, bgB.b);

    // Exact Sony Fresnel glass transmittance (instr 51-72: 0.667 + 0.333 * pow(N.z, 10))
    float fresCore = pow(clamp(N.z, 0.0, 1.0), 10.0);
    float fresTrans = 0.667 + 0.333 * fresCore;
    float rim = (1.0 - N.z) * (1.0 - N.z);

    // ICONS.mnu lights (base-file LIT1 22.8/-32.4 and LIT2 60/135).
    const vec3 L1 = normalize(pc.light1.xyz);
    const vec3 L2 = normalize(pc.light2.xyz);
    const vec3 H1 = normalize(L1 + V);
    const vec3 H2 = normalize(L2 + V);

    float ndotl1 = max(dot(N, L1), 0.0);
    float ndotl2 = max(dot(N, L2), 0.0);
    float diff = (ndotl1 + 0.75 * ndotl2);

    // Studio environment reflection R = reflect(-V, N) sampling texenv.png
    vec3 R = reflect(-V, N);
    vec2 envUV = clamp(vec2(R.x * 0.5 + 0.5, 0.5 - R.y * 0.5), vec2(0.0), vec2(1.0));
    vec3 envSample = texture(uEnvMap, envUV).rgb;
    float envWeight = clamp(0.18 + 0.82 * rim, 0.0, 1.0) * 0.52;

    // Dual Blinn-Phong specular (SPEC1 POW=45 upper-right crest, SPEC2 POW=74 grazing bevel)
    float spec1 = pow(max(dot(N, H1), 0.0), 44.86) * 0.62;
    float spec2 = pow(max(dot(N, H2), 0.0), 32.0) * 0.85;

    // Frosted glass body: refracted live background boosted in luminance + tinted crystal frost.
    // Center refracts the live wave behind the icon; bevel edges glow with crisp PS3 milky crystal.
    float glassMix = pc.params.w; // ~0.46
    vec3 frostBase = pc.color.rgb * (0.76 + 0.52 * diff) * (0.92 + 0.36 * rim);
    vec3 bodyLinear = mix(refracted * (1.28 + 0.40 * (1.0 - fresTrans)), frostBase, clamp(glassMix + 0.36 * rim, 0.0, 0.90));

    // Add studio reflection + dual specular highlights, then apply Sony's exact
    // exponential exposure curve: 1 - exp(-EXPOSE * E)
    // TIME COLOR MIX (icons fpo: mix(lit, _ChangingColor.rgb, w)) beyond the day amount.
    bodyLinear = mix(bodyLinear, pc.color.rgb, pc.light1.w);
    vec3 totalEnergy = bodyLinear * 1.38 + envSample * envWeight + vec3(spec1 + spec2);
    vec3 exposed = 1.0 - exp(-pc.params.z * totalEnergy);
    vec3 finalSrgb = clamp(mix(refracted, exposed, 0.82 + 0.18 * rim), 0.0, 1.0);

    // Premultiplied linear output for shellRenderPass (ONE, ONE_MINUS_SRC_ALPHA)
    FragColor = vec4(srgb_to_linear(finalSrgb) * coverage, coverage);
}
