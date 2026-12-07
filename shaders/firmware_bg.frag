#version 450

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_Day1;
layout(set = 0, binding = 1) uniform sampler2D u_Day2;
layout(set = 0, binding = 2) uniform sampler2D u_Night1;
layout(set = 0, binding = 3) uniform sampler2D u_Night2;

layout(push_constant) uniform Push {
    vec4 times;        // x=day_time, y=night_time, z=month_time, w=night_brightness
    vec4 blends;       // x=night_day_blend, y=alpha, z=custom_mode, w=colour_shader (0=bg0, 1=bg1)
    vec4 custom_color; // rgb=custom theme colour (when custom_mode > 0.5)
} pc;

const float PI = 3.14159265359;

float safe_tanh(float x) {
    return tanh(clamp(x, -10.0, 10.0));
}

// Quintic-warped texel sampling on 64x32 palette grid (back_colours0)
vec2 warp_uv_64x32(vec2 uv) {
    vec2 p = uv * vec2(64.0, 32.0) + 0.5;
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 s = f * f * f * (f * (6.0 * f - 15.0) + 10.0);
    return (i + s - 0.5) * vec2(1.0 / 64.0, 1.0 / 32.0);
}

// Sun/Moon elliptical dual-Gaussian sky glow (back_colours0)
float sun_glow(float t, vec2 uv) {
    float ang = (t - 600.0) * (PI / 1200.0);
    float ca = cos(ang);
    float sa = sin(ang);
    float dy1 = uv.y - 0.99 * sa;
    float dx1 = uv.x + 0.8 * ca - 0.5;
    float g1 = exp(-8.0 * (1.25 * dy1 * dy1 + dx1 * dx1));
    float dt = t - 1200.0;
    float w = exp(-0.008 * dt * dt) + 1.0;
    float dy2 = uv.y - 0.05;
    float dx2 = uv.x - 0.4 * ca - 0.5;
    float g2 = exp(-4.0 * (4.0 * dy2 * dy2 + (dx2 * dx2) / w));
    return 0.2 * g2 + 0.19 * g1 + 0.6;
}

vec3 rgb2hsv(vec3 c) {
    float cmax = max(c.r, max(c.g, c.b));
    float cmin = min(c.r, min(c.g, c.b));
    float d = cmax - cmin;
    float s = (cmax > 0.0) ? (d / cmax) : 0.0;
    float h = 0.0;
    if (d > 0.0) {
        vec3 delta = ((cmax - c) / 6.0 + 0.5 * d) / d;
        if (c.r == cmax) {
            h = delta.b - delta.g;
        } else if (c.g == cmax) {
            h = (1.0 / 3.0) + delta.r - delta.b;
        } else {
            h = (2.0 / 3.0) + delta.g - delta.r;
        }
        h = fract(h);
    }
    return vec3(h, s, cmax);
}

vec3 hsv2rgb(vec3 hsv) {
    if (hsv.y == 0.0) {
        return vec3(hsv.z);
    }
    float h6 = clamp(hsv.x - 0.0001, 0.0, 1.0) * 6.0;
    float i = floor(h6);
    float f = h6 - i;
    float v = hsv.z;
    float p = v * (1.0 - hsv.y);
    float q = v * (1.0 - hsv.y * f);
    float t = v * (1.0 - hsv.y * (1.0 - f));
    int sector = int(i);
    if (sector == 0) return vec3(v, t, p);
    if (sector == 1) return vec3(q, v, p);
    if (sector == 2) return vec3(p, v, t);
    if (sector == 3) return vec3(p, q, v);
    if (sector == 4) return vec3(t, p, v);
    return vec3(v, p, q);
}

void main() {
    vec2 uv = in_uv;

    float bg1_blend = clamp(pc.blends.w, 0.0, 1.0);

    // COLOUR SHADER == 1: PS3 music_1 warm plum-orchid top sky fading into pure pitch black below
    // Calibrated pixel-for-pixel against direct-capture PS3 Music Visualiser 1 (Wave) frames:
    //   y=0.02 (top):    L=(0.26,0.08,0.30)  M=(0.34,0.12,0.40)  R=(0.41,0.15,0.48)
    //   y=0.35 (mid):    deep velvety aubergine (0.07,0.00,0.11)
    //   y=0.65..1.00:    pure pitch black (0.00,0.00,0.00)
    vec3 col1 = vec3(0.0);
    if (bg1_blend > 0.001) {
        float u = uv.x;
        float v = uv.y; // v=1 is top of screen, v=0 is bottom
        // Top-right plum glow lobe (Sony back_colours1 light centered near (1.35, 1.35))
        float duR = u - 1.25;
        float dvR = v - 1.18;
        float rightGlow = exp(-0.95 * (duR * duR + dvR * dvR));
        // Gentle slow shimmer pulse along the top rim
        float pulse = 0.5 + 0.5 * cos(pc.custom_color.w * 0.55);
        float topShimmer = exp(-3.5 * ((u - (0.55 + 0.25 * pulse)) * (u - (0.55 + 0.25 * pulse)) + (v - 1.02) * (v - 1.02)));

        // Bottom ~40% is pure pitch black; smoothly rises into moody plum-orchid across upper 60%
        float vMask = smoothstep(0.38, 1.0, v);
        float upperCurve = pow(vMask, 2.05);
        // Horizontal brightening left -> right across top edge matching PS3 capture (L=0.26 -> R=0.41)
        float horizBoost = mix(0.74, 1.12, smoothstep(0.0, 1.0, u));

        // Kept cleanly below music_1 glare_thresh so HDR bloom fires ONLY on the luminous ribbon,
        // never blowing out the moody dark plum sky.
        vec3 basePlum = vec3(0.185, 0.095, 0.212) * horizBoost;
        vec3 sky = (basePlum + vec3(0.056, 0.026, 0.068) * rightGlow + vec3(0.018, 0.008, 0.022) * topShimmer) * upperCurve;
        // Subtle sub-threshold ramp around the horizon so G dips to ~0.001 at y=0.35 just like PS3
        sky += vec3(0.044, 0.036, 0.048) * smoothstep(0.42, 0.78, v);
        col1 = max(sky, vec3(0.0));
        if (bg1_blend >= 0.999) {
            out_color = vec4(col1, pc.blends.y);
            return;
        }
    }

    vec2 uv_s = warp_uv_64x32(uv);

    vec3 day1;
    vec3 day2;
    vec3 night1;
    vec3 night2;
    if (pc.blends.z > 0.5) {
        vec3 base = clamp(pc.custom_color.rgb, 0.0, 1.0);
        day1 = base;
        day2 = base;
        float horizon = mix(0.62, 0.06, smoothstep(0.0, 1.0, uv.y));
        night1 = base * horizon;
        night2 = night1;
    } else {
        day1 = texture(u_Day1, uv_s).rgb;
        day2 = texture(u_Day2, uv_s).rgb;
        night1 = texture(u_Night1, uv_s).rgb;
        night2 = texture(u_Night2, uv_s).rgb;
    }

    float day_time = pc.times.x;
    float night_time = pc.times.y;
    float month_time = pc.times.z;
    float night_brightness = pc.times.w;

    // Night boxcar & vertical darkening
    float t1N = safe_tanh(0.005 * (night_time - 600.0));
    float t2N = safe_tanh(-0.005 * (night_time - 1800.0));
    float t3N = safe_tanh(-0.01 * (night_time - 1800.0));
    float boxN_s = 0.25 * (1.0 + t1N) * (1.0 + t2N);
    float boxN_v = 0.25 * (1.0 + t1N) * (1.0 + t3N);
    float glowN = sun_glow(night_time, uv);
    float nightScale = clamp(max(boxN_v * exp(uv.y * -6.4 * (1.0 - boxN_s)) * glowN, night_brightness), 0.0, 1.0);

    // Day boxcar & vertical saturation/value gradients
    float t1D = safe_tanh(0.005 * (day_time - 600.0));
    float t2D = safe_tanh(-0.005 * (day_time - 1800.0));
    float t3D = safe_tanh(-0.01 * (day_time - 1800.0));
    float t4D = safe_tanh(0.01 * (day_time - 600.0));
    float boxD_v = 0.25 * (1.0 + t1D) * (1.0 + t3D);
    float boxD_s = 0.25 * (1.0 + t4D) * (1.0 + t3D);
    float boxD_grad = 0.25 * (1.0 + t1D) * (1.0 + t2D);
    float glowD = sun_glow(day_time, uv);

    float dayGradS = exp(uv.y * -6.4 * (1.0 - boxD_s));
    float dayGradV = exp(uv.y * -6.4 * (1.0 - boxD_grad));
    float md = month_time - 15.0;
    float monthPeak = 0.25 * exp(-0.01 * md * md);
    float satMult = (2.0 - dayGradS - monthPeak) * (1.5 - glowD);
    float valMult = boxD_v * dayGradV * glowD;

    // Day HSV modulation (S unclamped before hsv2rgb; RGB clamped [0,1])
    vec3 hsv1 = rgb2hsv(day1);
    vec3 hsv2 = rgb2hsv(day2);
    vec3 rgb1 = clamp(hsv2rgb(vec3(hsv1.x, hsv1.y * satMult, hsv1.z * valMult)), 0.0, 1.0);
    vec3 rgb2 = clamp(hsv2rgb(vec3(hsv2.x, hsv2.y * satMult, hsv2.z * valMult)), 0.0, 1.0);

    // Vertical month-transition sigmoid
    float m_slope = 0.1 + (4.0 / 90.0) * md * md;
    float m_blend = 0.5 - 0.5 * safe_tanh((uv.y - 0.1 * month_time + 1.0) * m_slope);

    vec3 dayCol = mix(rgb1, rgb2, m_blend);
    vec3 nightCol = nightScale * mix(night1, night2, m_blend);
    vec3 bg0 = mix(nightCol, dayCol, pc.blends.x);
    out_color = vec4(mix(bg0, col1, bg1_blend), pc.blends.y);
}
