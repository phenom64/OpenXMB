#version 450

// PS3 Canyon ("canyon.qrc") Procedural Music Visualiser
// Implements the winding topographic canyon flythrough, glowing contour lines,
// volumetric distance fog, and colour/camera presets decoded from canyon.qrc:
//   Blue01, Volcano02, Voyage02, Bir_A01, Volvic01, canyon05.

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform CanyonUbo {
    vec4 time_aspect_zoom_speed; // x = time, y = aspect, z = tanHalfFov, w = travel_z
    vec4 fog_color_min;          // xyz = fog RGB, w = fog_min
    vec4 terrain_color_max;      // xyz = terrain tint RGB, w = fog_max
    vec4 line_color_strength;    // xyz = glowing contour line RGB, w = line_intensity
    vec4 sky_top_horizon;        // xyz = zenith sky RGB, w = sky_glow
    vec4 terrain_params;         // x = height_scale, y = valley_width, z = valley_depth, w = cam_height
    vec4 audio_energy;           // x = bass, y = mid, z = treble, w = dither_seed
    vec4 spectrum[6];            // 24-band live audio FFT spectrum
} ubo;

float sampleSpectrum(float u) {
    float idx = clamp(u, 0.0, 0.999) * 23.0;
    int i0 = int(floor(idx));
    int i1 = min(i0 + 1, 23);
    float f = fract(idx);
    float v0 = ubo.spectrum[i0 >> 2][i0 & 3];
    float v1 = ubo.spectrum[i1 >> 2][i1 & 3];
    return mix(v0, v1, f);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.52;
    mat2 m = mat2(0.80, -0.60, 0.60, 0.80);
    for (int i = 0; i < 4; ++i) {
        v += a * noise2(p);
        p = m * p * 2.04 + vec2(17.3, 9.2);
        a *= 0.48;
    }
    return v;
}

// Sinuous canyon river centerline X(z)
float canyonCenter(float z) {
    return sin(z * 0.028) * 14.0 + cos(z * 0.013 + 1.4) * 9.5;
}

// Procedural canyon terrain height H(x, z) modulated by live 24-band audio FFT
float canyonHeight(vec2 p) {
    float cx = canyonCenter(p.y);
    float dx = abs(p.x - cx);

    // Carved U/V canyon gorge profile (CANYON_TERRAIN.mnu VALLEY WIDTH / HEIGHT)
    float vw = max(ubo.terrain_params.y, 4.0);
    float wall = smoothstep(0.0, vw * 1.45, dx);
    float steepWall = pow(wall, 1.35) * ubo.terrain_params.z;

    // Multi-octave organic canyon mesas & sweeping ridges
    float baseRidges = fbm(p * vec2(0.042, 0.036));
    float detailRidges = fbm(p * vec2(0.11, 0.095) + vec2(3.1, -1.7)) * 0.32;
    float strata = sin(baseRidges * 10.5) * 0.08;

    // Audio-reactive traveling frequency waves across the canyon walls
    float lateralBand = clamp(dx / 38.0, 0.0, 1.0);
    float fft = sampleSpectrum(lateralBand);
    float wavePhase = p.y * 0.14 - ubo.time_aspect_zoom_speed.x * 2.4;
    float audioRidge = (0.35 + 0.65 * sin(wavePhase + lateralBand * 4.5))
                     * fft * (1.2 + 2.8 * wall);

    float h = (baseRidges + detailRidges + strata) * ubo.terrain_params.x * (0.38 + 0.88 * wall)
            + steepWall
            + audioRidge * (1.4 + ubo.audio_energy.x * 2.2);

    // Subtle undulating floor ribbon down the middle of the canyon
    float floorWave = sin(p.y * 0.22 - ubo.time_aspect_zoom_speed.x * 3.1) * (0.28 + ubo.audio_energy.x * 0.9) * (1.0 - wall);
    return h + floorWave;
}

vec3 canyonNormal(vec2 p) {
    float eps = 0.22;
    float hL = canyonHeight(p - vec2(eps, 0.0));
    float hR = canyonHeight(p + vec2(eps, 0.0));
    float hD = canyonHeight(p - vec2(0.0, eps));
    float hU = canyonHeight(p + vec2(0.0, eps));
    return normalize(vec3(hL - hR, 2.0 * eps, hD - hU));
}

// Sky gradient + luminous horizon band + subtle upper canyon glow
vec3 renderSky(vec3 rd, float bass, float treble) {
    float elev = clamp(rd.y * 0.5 + 0.5, 0.0, 1.0);
    float horizon = exp(-abs(rd.y) * 5.2);
    vec3 sky = mix(ubo.fog_color_min.rgb * 1.08, ubo.sky_top_horizon.rgb, smoothstep(0.46, 0.92, elev));
    // Luminous horizon halo tinted by the preset's line colour
    vec3 horizonGlow = mix(ubo.fog_color_min.rgb, ubo.line_color_strength.rgb, 0.45)
                     * horizon * (0.42 + 0.35 * ubo.sky_top_horizon.w + 0.24 * bass);
    sky += horizonGlow;

    // Subtle drifting light streaks / stars in dark skies (Volcano, Voyage, Neon Canyon)
    float darkSky = 1.0 - smoothstep(0.10, 0.48, dot(ubo.sky_top_horizon.rgb, vec3(0.33)));
    if (darkSky > 0.01 && rd.y > 0.02) {
        vec2 suv = rd.xz / (rd.y + 0.22) * 18.0;
        vec2 sc = floor(suv);
        vec2 sf = fract(suv) - 0.5;
        float h = hash21(sc);
        if (h > 0.965) {
            float star = smoothstep(0.22, 0.02, length(sf)) * (h - 0.965) * 28.0;
            sky += mix(vec3(0.85, 0.92, 1.0), ubo.line_color_strength.rgb, 0.35)
                 * star * darkSky * smoothstep(0.02, 0.24, rd.y) * (0.65 + 0.6 * treble);
        }
    }
    return sky;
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
    vec2 ndc = in_uv * 2.0 - 1.0;
    ndc.y = -ndc.y;

    float t = ubo.time_aspect_zoom_speed.x;
    float aspect = ubo.time_aspect_zoom_speed.y;
    float tanHalfFov = ubo.time_aspect_zoom_speed.z;
    float travelZ = ubo.time_aspect_zoom_speed.w;
    float bass = ubo.audio_energy.x;
    float mid = ubo.audio_energy.y;
    float treble = ubo.audio_energy.z;

    // Camera flies smoothly down the winding canyon centerline
    float camX = canyonCenter(travelZ) + sin(t * 0.31) * 3.4;
    float camFloor = canyonHeight(vec2(camX, travelZ));
    float camY = max(camFloor + 5.2, ubo.terrain_params.w) + sin(t * 0.43) * 1.4;
    vec3 ro = vec3(camX, camY, travelZ);

    float lookAhead = 34.0;
    float targetX = canyonCenter(travelZ + lookAhead) + sin(t * 0.22 + 0.7) * 2.2;
    float targetY = camY - 4.4 + cos(t * 0.27) * 1.1;
    vec3 ta = vec3(targetX, targetY, travelZ + lookAhead);

    vec3 fwd = normalize(ta - ro);
    // Subtle cinematic banking as the canyon bends
    float bank = clamp((canyonCenter(travelZ + 18.0) - canyonCenter(travelZ - 6.0)) * 0.012, -0.18, 0.18);
    vec3 worldUp = normalize(vec3(sin(bank), cos(bank), 0.0));
    vec3 right = normalize(cross(fwd, worldUp));
    vec3 up = normalize(cross(right, fwd));

    vec3 rd = normalize(fwd + right * (ndc.x * aspect * tanHalfFov) + up * (ndc.y * tanHalfFov));

    vec3 skyCol = renderSky(rd, bass, treble);
    vec3 color = skyCol;

    // Adaptive heightfield raymarch through the canyon (88 steps + 6 binary refinements)
    const float kMaxDist = 185.0;
    float dist = 1.2;
    float prevDist = dist;
    bool hit = false;

    for (int i = 0; i < 88; ++i) {
        vec3 p = ro + rd * dist;
        float h = canyonHeight(p.xz);
        float diff = p.y - h;
        if (diff < 0.0) {
            float lo = prevDist;
            float hi = dist;
            for (int r = 0; r < 6; ++r) {
                float midD = 0.5 * (lo + hi);
                vec3 mp = ro + rd * midD;
                if (mp.y - canyonHeight(mp.xz) < 0.0) hi = midD;
                else lo = midD;
            }
            dist = 0.5 * (lo + hi);
            hit = true;
            break;
        }
        prevDist = dist;
        float stepLen = max(0.24, diff * 0.34 + dist * 0.012);
        dist += stepLen;
        if (dist > kMaxDist) break;
    }

    if (hit) {
        vec3 pos = ro + rd * dist;
        vec3 N = canyonNormal(pos.xz);
        vec3 V = -rd;

        // Grazing dramatic key light + atmospheric rim fill
        vec3 L = normalize(vec3(0.45, 0.52, 0.72));
        float NdotL = max(dot(N, L), 0.0);
        float fresnel = pow(1.0 - max(dot(N, V), 0.0), 3.4);

        float cx = canyonCenter(pos.z);
        float dx = abs(pos.x - cx);
        float lateralBand = clamp(dx / 38.0, 0.0, 1.0);
        float bandEnergy = sampleSpectrum(lateralBand);

        // Deep sculptural shaded canyon rock body driven by CANYON_COLOUR.mnu
        float heightNorm = clamp(pos.y / max(ubo.terrain_params.x * 1.4, 1.0), 0.0, 1.5);
        vec3 bodyBase = ubo.terrain_color_max.rgb * (0.12 + 0.58 * pow(NdotL, 1.25));
        bodyBase += ubo.fog_color_min.rgb * (0.06 + 0.24 * fresnel);
        bodyBase += ubo.line_color_strength.rgb * smoothstep(0.65, 1.45, heightNorm) * (0.08 + 0.22 * bandEnergy);

        // Silky anti-aliased PS3 Canyon luminous contour ribbons (Gaussian glow, zero jaggies)
        // 1) Delicate longitudinal silk flow threads sweeping down the canyon walls
        float flowCoord = (pos.x - cx) * 0.42;
        float flowDist = abs(fract(flowCoord) - 0.5);
        float flowW = max(0.022, fwidth(flowCoord) * 1.35);
        float flowCore = exp(-pow(flowDist / flowW, 2.0));
        float flowHalo = exp(-pow(flowDist / (flowW * 3.8), 2.0)) * 0.22;

        // 2) Flowing topographic contour strata (fine luminous threads)
        float elevCoord = pos.y * 0.58 - t * 0.22;
        float elevDist = abs(fract(elevCoord) - 0.5);
        float elevW = max(0.024, fwidth(elevCoord) * 1.45);
        float elevCore = exp(-pow(elevDist / elevW, 2.0));
        float elevHalo = exp(-pow(elevDist / (elevW * 4.2), 2.0)) * 0.28;

        // 3) Audio-reactive traveling energy ribbon racing forward down the gorge
        float waveCoord = pos.z * 0.085 - t * 1.65;
        float pulseLine = pow(0.5 + 0.5 * sin(waveCoord * 6.28318), 22.0) * (0.45 + 1.35 * bandEnergy);

        float lineFade = 1.0 - smoothstep(42.0, 150.0, dist);
        float lineIntensity = (flowCore * 0.55 + flowHalo + elevCore * 0.85 + elevHalo + pulseLine * 0.65) * lineFade;

        vec3 lineGlow = ubo.line_color_strength.rgb * lineIntensity
                      * ubo.line_color_strength.w
                      * (0.72 + 0.95 * bandEnergy + 0.40 * bass + 0.30 * treble);

        // Soft glowing mist river down the valley center
        float riverVein = exp(-dx * 0.28) * (0.32 + 0.85 * bass + 0.50 * mid);
        vec3 riverGlow = mix(ubo.fog_color_min.rgb, ubo.line_color_strength.rgb, 0.55) * riverVein * 0.55 * lineFade;

        vec3 surface = bodyBase + lineGlow + riverGlow;

        // Volumetric canyon distance fog (CANYON_FOG.mnu FOG MIN .. FOG MAX)
        float fogMin = ubo.fog_color_min.w;
        float fogMax = max(ubo.terrain_color_max.w, fogMin + 30.0);
        float fogT = smoothstep(fogMin, fogMax, dist);
        float valleyMist = exp(-max(pos.y - 1.5, 0.0) * 0.13) * smoothstep(10.0, 82.0, dist) * 0.42;
        float combinedFog = clamp(max(fogT, valleyMist), 0.0, 1.0);

        vec3 fogTarget = mix(ubo.fog_color_min.rgb, skyCol, smoothstep(0.30, 1.0, fogT));
        color = mix(surface, fogTarget, combinedFog);
    }

    // Subtle atmospheric vignette & HDR filmic tone map
    float vig = 1.0 - dot(ndc * vec2(0.45, 0.52), ndc * vec2(0.45, 0.52));
    color *= mix(0.76, 1.06, clamp(vig, 0.0, 1.0));

    color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
    color = clamp(color, 0.0, 1.0);

    vec3 srgb = mix(
        12.92 * color,
        1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055,
        step(vec3(0.0031308), color)
    );

    float dither = (dither_hash(uvec2(gl_FragCoord.xy), uint(ubo.time_aspect_zoom_speed.x * 60.0)) - 0.5) / 255.0;
    out_color = vec4(clamp(srgb + dither, 0.0, 1.0), clamp(ubo.audio_energy.w, 0.0, 1.0));
}
