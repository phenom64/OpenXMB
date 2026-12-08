#version 450

// PS3 Gaia ("earth.qrc") Earth-from-Space Visualiser
// Driven by the three 1024x1024x6 cubemaps extracted from earth.qrc:
//   binding 0: ground_cm  (surface albedo)
//   binding 1: clouds     (global cloud deck)
//   binding 2: specular   (ocean/water specular mask)
// Lighting & atmospheric constants derived directly from earth.qrc:
//   ATM.mnu, CLOUDS.mnu, EARTH.mnu, SUN.mnu, HDR.mnu

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform samplerCube u_ground;
layout(set = 0, binding = 1) uniform samplerCube u_clouds;
layout(set = 0, binding = 2) uniform samplerCube u_specular;

layout(push_constant) uniform GaiaPush {
    vec4 cam_pos_fov;       // xyz = camera position (Earth radii), w = tan(fovy * 0.5)
    vec4 cam_fwd_aspect;    // xyz = forward unit vector, w = aspect ratio (w/h)
    vec4 cam_right_time;    // xyz = right unit vector, w = elapsed seconds
    vec4 sun_dir_cloud_rot; // xyz = unit vector toward Sun, w = cloud drift angle (rad)
    vec4 audio_spin;        // x = bass, y = mid, z = treble, w = planet spin angle (rad)
    vec4 atm_params;        // x = exposure, y = glare_boost, z = star_scale, w = dither_seed
} pc;

const float kPi = 3.14159265359;
const float kEarthRadius = 1.0;
const float kCloudRadius = 1.0075;
const float kAtmRadius   = 1.068;

// earth.qrc ATM.mnu wavelengths: R=0.75, G=0.5639, B=0.518 -> 1/lambda^4 Rayleigh ratios
const vec3 kRayleighBeta = vec3(0.24, 0.72, 1.38) * 3.6;
const vec3 kMieBeta      = vec3(0.95, 0.88, 0.78) * 0.42;
const float kHRayleigh   = 0.0155; // scale height in Earth radii
const float kHMie        = 0.0055;

mat3 rotY(float a) {
    float c = cos(a);
    float s = sin(a);
    return mat3(
         c, 0.0, s,
         0.0, 1.0, 0.0,
        -s, 0.0, c
    );
}

vec2 intersectSphere(vec3 ro, vec3 rd, float r) {
    float b = dot(ro, rd);
    float c = dot(ro, ro) - r * r;
    float h = b * b - c;
    if (h < 0.0) return vec2(-1.0);
    h = sqrt(h);
    return vec2(-b - h, -b + h);
}

float hash31(vec3 p) {
    p = fract(p * vec3(443.8975, 397.2973, 491.1871));
    p += dot(p, p.yxz + 19.19);
    return fract((p.x + p.y) * p.z);
}

vec3 hash33(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}

// Multi-layer crisp pinpoint starfield with realistic stellar colour temperatures
vec3 renderStars(vec3 rd, float treble) {
    vec3 col = vec3(0.0);
    // Faint Milky Way galactic dust ribbon tilted across the sky
    vec3 galDir = normalize(vec3(rd.x * 0.78 - rd.y * 0.62, rd.x * 0.62 + rd.y * 0.78, rd.z));
    float band = exp(-abs(galDir.y) * 5.5);
    float dust = 0.5 + 0.5 * sin(galDir.x * 11.0 + galDir.z * 7.0) * cos(galDir.z * 13.0 - galDir.x * 5.0);
    col += vec3(0.016, 0.021, 0.034) * band * (0.55 + 0.45 * dust);

    // Three scales of sharp pinpoint stars
    const float scales[3] = float[3](170.0, 310.0, 520.0);
    const float thresh[3] = float[3](0.992, 0.994, 0.996);
    const float bright[3] = float[3](1.15, 0.65, 0.35);

    for (int i = 0; i < 3; ++i) {
        vec3 p = rd * scales[i];
        vec3 cell = floor(p);
        vec3 f = fract(p) - 0.5;
        vec3 rnd = hash33(cell + float(i) * 31.7);
        if (rnd.x > thresh[i]) {
            vec3 offset = (rnd - 0.5) * 0.58;
            float d = length(f - offset);
            float core = smoothstep(0.22, 0.02, d);
            float mag = pow((rnd.x - thresh[i]) / (1.0 - thresh[i]), 1.6);
            float twinkle = 0.86 + 0.14 * sin(pc.cam_right_time.w * (2.2 + rnd.y * 4.0) + rnd.z * 62.0) * (1.0 + treble * 1.4);
            // Stellar blackbody tint (blue-white O/B, white A/F, warm gold K/M)
            vec3 tint = mix(vec3(0.74, 0.84, 1.0), vec3(1.0, 0.88, 0.72), rnd.y);
            col += tint * core * (0.25 + 1.45 * mag) * bright[i] * twinkle;
        }
    }
    return col * pc.atm_params.z;
}

// Physical single-scattering Rayleigh + Mie atmosphere integral along ray [t0, t1]
void computeAtmosphere(vec3 ro, vec3 rd, float t0, float t1, vec3 sunDir,
                       out vec3 scatter, out vec3 transmittance) {
    const int kSteps = 14;
    const int kLightSteps = 4;
    float dt = (t1 - t0) / float(kSteps);

    vec3 sumR = vec3(0.0);
    vec3 sumM = vec3(0.0);
    float odR = 0.0;
    float odM = 0.0;

    for (int i = 0; i < kSteps; ++i) {
        float t = t0 + (float(i) + 0.5) * dt;
        vec3 pos = ro + rd * t;
        float rLen = length(pos);
        float h = max(rLen - kEarthRadius, 0.0);
        float dR = exp(-h / kHRayleigh) * dt;
        float dM = exp(-h / kHMie) * dt;
        odR += dR;
        odM += dM;

        // Smooth penumbra terminator instead of a hard step-cutoff shadow (eliminates left-limb banding)
        float bSun = dot(pos, sunDir);
        float minRayDist = (bSun < 0.0) ? length(pos - sunDir * bSun) : rLen;
        float sunVis = smoothstep(kEarthRadius * 0.985, kEarthRadius * 1.012, minRayDist);
        if (sunVis <= 0.001) continue;

        vec2 lightHit = intersectSphere(pos, sunDir, kAtmRadius);
        float ldt = max(lightHit.y, 0.0) / float(kLightSteps);
        float lodR = 0.0;
        float lodM = 0.0;
        for (int j = 0; j < kLightSteps; ++j) {
            vec3 lpos = pos + sunDir * ((float(j) + 0.5) * ldt);
            float lh = max(length(lpos) - kEarthRadius, 0.0);
            lodR += exp(-lh / kHRayleigh) * ldt;
            lodM += exp(-lh / kHMie) * ldt;
        }
        vec3 tau = kRayleighBeta * (odR + lodR) + kMieBeta * 1.15 * (odM + lodM);
        vec3 atten = exp(-tau) * sunVis;
        sumR += atten * dR;
        sumM += atten * dM;
    }

    float mu = dot(rd, sunDir);
    float phaseR = 0.0596831 * (1.0 + mu * mu);
    float g = 0.78;
    float g2 = g * g;
    float phaseM = 0.0795775 * ((1.0 - g2) / pow(max(1.0 + g2 - 2.0 * g * mu, 0.001), 1.5));

    // earth.qrc ATM.mnu: SUN=(1.204, 1.0, 1.0) * intensity
    float audioGlow = 1.0 + 0.18 * pc.audio_spin.x + 0.12 * pc.audio_spin.y;
    vec3 sunCol = vec3(1.18, 1.02, 0.96) * 20.0 * audioGlow;
    scatter = sunCol * (sumR * kRayleighBeta * phaseR + sumM * kMieBeta * phaseM);
    transmittance = exp(-(kRayleighBeta * odR + kMieBeta * 1.15 * odM));
}

// Procedural subtle city-light clusters on night landmasses (never on water)
float cityLightsMask(vec3 nrm, vec3 groundRgb, float waterMask) {
    float land = 1.0 - smoothstep(0.12, 0.45, waterMask);
    // Avoid polar ice caps (high brightness / high |y|) and extreme deserts
    float polarFade = smoothstep(0.84, 0.56, abs(nrm.y));
    float iceFade = 1.0 - smoothstep(0.42, 0.65, min(groundRgb.r, min(groundRgb.g, groundRgb.b)));
    float temp = land * polarFade * iceFade;
    if (temp <= 0.001) return 0.0;

    // Multi-frequency sparse urban clusters
    vec3 q1 = nrm * 42.0;
    float macro = hash31(floor(q1));
    float cluster = smoothstep(0.62, 0.92, macro);

    vec3 q2 = nrm * 190.0;
    vec3 c2 = floor(q2);
    vec3 f2 = fract(q2) - 0.5;
    float h2 = hash31(c2);
    float dotGlow = smoothstep(0.36, 0.05, length(f2)) * smoothstep(0.76, 0.98, h2);

    vec3 q3 = nrm * 360.0;
    float h3 = hash31(floor(q3));
    float fine = smoothstep(0.84, 0.99, h3) * 0.55;

    return temp * (dotGlow * (0.45 + 0.95 * cluster) + fine * cluster);
}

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
    // Reconstruct camera basis (Vulkan Y-down UV -> Y-up screen space)
    vec2 ndc = in_uv * 2.0 - 1.0;
    ndc.y = -ndc.y;

    vec3 ro = pc.cam_pos_fov.xyz;
    vec3 fwd = normalize(pc.cam_fwd_aspect.xyz);
    vec3 right = normalize(pc.cam_right_time.xyz);
    vec3 up = normalize(cross(right, fwd));

    float tanHalfFov = pc.cam_pos_fov.w;
    float aspect = pc.cam_fwd_aspect.w;
    vec3 rd = normalize(fwd + right * (ndc.x * aspect * tanHalfFov) + up * (ndc.y * tanHalfFov));

    vec3 sunDir = normalize(pc.sun_dir_cloud_rot.xyz);
    float bass = pc.audio_spin.x;
    float mid  = pc.audio_spin.y;
    float treble = pc.audio_spin.z;

    vec2 earthHit = intersectSphere(ro, rd, kEarthRadius);
    vec2 atmHit   = intersectSphere(ro, rd, kAtmRadius);

    vec3 color = vec3(0.0);

    if (earthHit.x > 0.0) {
        // Hit Earth's surface
        vec3 hitPos = ro + rd * earthHit.x;
        vec3 N = normalize(hitPos);
        vec3 V = -rd;

        mat3 spinMat  = rotY(pc.audio_spin.w);
        mat3 cloudMat = rotY(pc.audio_spin.w + pc.sun_dir_cloud_rot.w);

        vec3 sampleDir = spinMat * N;
        vec3 cloudDir  = cloudMat * N;

        // Sample earth.qrc cubemaps (sRGB -> linear for ground)
        vec3 groundSrgb = texture(u_ground, sampleDir).rgb;
        vec3 groundLin  = pow(max(groundSrgb, vec3(0.0)), vec3(2.2));
        float waterMask = texture(u_specular, sampleDir).r;
        float cloudDens = texture(u_clouds, cloudDir).r;

        // Cloud shadow cast onto Earth surface along sun direction (CLOUDS.mnu)
        vec3 shadowSampleDir = cloudMat * normalize(N + sunDir * 0.011);
        float cloudShadowDens = texture(u_clouds, shadowSampleDir).r;
        float cloudShadow = 1.0 - smoothstep(0.18, 0.85, cloudShadowDens) * 0.52;

        float NdotL = dot(N, sunDir);
        float dayFactor = smoothstep(-0.10, 0.22, NdotL);
        float diffuse = max(NdotL, 0.0);

        // Warm orange-crimson terminator Rayleigh extinction band
        float twilight = exp(-pow((NdotL - 0.02) / 0.14, 2.0));
        vec3 sunTint = mix(vec3(1.0, 0.97, 0.93), vec3(1.45, 0.58, 0.24), twilight * 0.72);

        // Deep ocean richness + landmass clarity
        vec3 oceanBoost = mix(groundLin, groundLin * vec3(0.75, 0.95, 1.32) + vec3(0.002, 0.007, 0.020), waterMask * 0.55);
        vec3 landDiffuse = oceanBoost * sunTint * (diffuse * 1.48 * cloudShadow);

        // Ocean sun-glint specular (EARTH.mnu SEA POW)
        vec3 H = normalize(sunDir + V);
        float NdotH = max(dot(N, H), 0.0);
        float specTight = pow(NdotH, 96.0) * 0.72;
        float specBroad = pow(NdotH, 22.0) * 0.09;
        float fresnel = pow(1.0 - max(dot(N, V), 0.0), 4.0);
        vec3 oceanSpec = vec3(1.15, 0.98, 0.84) * (specTight + specBroad * (0.5 + 0.7 * fresnel))
                       * waterMask * smoothstep(0.0, 0.18, NdotL) * (1.0 - cloudDens * 0.90);

        // Night side: faint deep sapphire earthshine + subtle warm city lights
        float nightMask = smoothstep(0.08, -0.18, NdotL);
        vec3 nightAmbient = oceanBoost * vec3(0.012, 0.020, 0.042) * (0.4 + 0.6 * (1.0 - cloudDens));
        float cities = cityLightsMask(sampleDir, groundSrgb, waterMask) * nightMask * (1.0 - cloudDens * 0.82);
        vec3 cityCol = vec3(1.0, 0.72, 0.36) * cities * (0.42 + 0.14 * mid + 0.12 * treble);

        vec3 surface = landDiffuse + oceanSpec + nightAmbient + cityCol;

        // Volumetric-feel cloud deck layer above surface (CLOUDS.mnu)
        float cloudAlpha = smoothstep(0.08, 0.88, cloudDens) * 0.90;
        // Clouds catch sunlight slightly past the ground terminator
        float cloudLit = max(dot(N, sunDir) + 0.06, 0.0);
        vec3 cloudDayTint = mix(vec3(0.95, 0.97, 1.0), vec3(1.35, 0.62, 0.34), twilight * 0.82);
        vec3 cloudColor = cloudDayTint * (0.018 + 1.28 * pow(cloudLit, 0.82));
        // Subtle blue earthshine on night clouds
        cloudColor += vec3(0.008, 0.014, 0.032) * nightMask;

        vec3 planetCol = mix(surface, cloudColor, cloudAlpha);

        // Atmospheric scattering between camera and Earth surface
        float tStart = max(atmHit.x, 0.0);
        vec3 atmScatter, atmTrans;
        computeAtmosphere(ro, rd, tStart, earthHit.x, sunDir, atmScatter, atmTrans);

        // Extra PS3 Gaia sapphire horizon limb sheen (ATM.mnu HORIZ BLEED)
        float rim = pow(1.0 - max(dot(N, V), 0.0), 3.4);
        vec3 limbGlow = vec3(0.18, 0.56, 1.35) * rim * (0.28 + 0.72 * dayFactor) * (1.0 + 0.25 * bass);

        color = planetCol * atmTrans + atmScatter * 0.62 + limbGlow;
    } else {
        // Space background: stars + Sun disc/corona + outer atmosphere limb glow
        color = renderStars(rd, treble);

        // Solar disc & Asahi diffraction corona (SUN.mnu)
        float muSun = dot(rd, sunDir);
        if (muSun > 0.0) {
            float sunDisc = smoothstep(0.99925, 0.99985, muSun);
            float haloTight = pow(max(muSun, 0.0), 320.0) * 1.4;
            float haloWide  = pow(max(muSun, 0.0), 28.0) * 0.16;
            // Subtle horizontal/vertical diffraction flare spikes
            vec3 sunRight = normalize(cross(vec3(0.0, 1.0, 0.001), sunDir));
            vec3 sunUp = cross(sunDir, sunRight);
            vec2 sOff = vec2(dot(rd, sunRight), dot(rd, sunUp));
            float spikeH = exp(-abs(sOff.y) * 95.0) * exp(-abs(sOff.x) * 8.0) * 0.45;
            float spikeV = exp(-abs(sOff.x) * 95.0) * exp(-abs(sOff.y) * 10.0) * 0.30;
            float glareGain = pc.atm_params.y * (1.0 + 0.25 * bass + 0.15 * treble);
            vec3 sunRadiance = vec3(1.18, 1.02, 0.88) * (sunDisc * 6.0 + (haloTight + haloWide + spikeH + spikeV) * glareGain);
            color += sunRadiance;
        }

        // Ray passes through outer atmospheric halo around Earth's limb
        if (atmHit.y > 0.0) {
            float tStart = max(atmHit.x, 0.0);
            vec3 atmScatter, atmTrans;
            computeAtmosphere(ro, rd, tStart, atmHit.y, sunDir, atmScatter, atmTrans);
            color = color * atmTrans + atmScatter * 1.12;
        }
    }

    // HDR filmic exposure & soft highlight rolloff (HDR.mnu)
    color *= pc.atm_params.x;
    // ACES-like filmic curve preserving deep cobalt blues and crisp highlights
    color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
    color = clamp(color, 0.0, 1.0);

    // Linear -> sRGB encoding (matches firmware_present.frag output encoding)
    vec3 srgb = mix(
        12.92 * color,
        1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055,
        step(vec3(0.0031308), color)
    );

    // Subtle 1/255 tri-dither to eliminate sky-to-space banding (HDR.mnu DITHER)
    float dither = (dither_hash(uvec2(gl_FragCoord.xy), uint(pc.cam_right_time.w * 60.0)) - 0.5) / 255.0;
    out_color = vec4(clamp(srgb + dither, 0.0, 1.0), clamp(pc.atm_params.w, 0.0, 1.0));
}
