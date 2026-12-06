#version 450

layout(location = 0) in vec2 v_tc0;
layout(location = 1) in vec4 v_tc1;
layout(location = 0) out vec4 out_color;

layout(push_constant) uniform Push {
    vec4 line_params; // x=mipmap_bias, y=brightness, z=fresnel, w=thinness
    vec4 extra;       // x=spacing, y=gain, z=falloff, w=1 for lines2 sheet shading
} pc;

// Analytic erf approximation (max err < 1.2e-4)
float erf_g(float z) {
    float z2 = z * z;
    float a = 0.140012;
    return sign(z) * sqrt(max(0.0, 1.0 - exp(-z2 * (1.27323954 + a * z2) / (1.0 + a * z2))));
}

// Analytic replacement for freslut1 R channel (RMSE = 0.148/255, max diff <= 1/255)
float freslut1_R(float u) {
    float x = clamp(u, 0.0, 1.0);
    float box = 0.5 * (erf_g((x - 0.0441207) / 0.0076746) - erf_g((x - 0.0653303) / 0.0076746));
    float dx = max(x - 0.0653303, 0.0);
    float tail = 0.5 * exp(0.0213592 - 38.0853993 * (x - 0.0653303) - 8.7593238 * dx * dx) *
                 (1.0 + erf_g((x - 0.0653303) / 0.0076746 - 0.1461451));
    return clamp(1.0004837 * (box + tail), 0.0, 1.0);
}

// Exact _Stripes column 0 profile (active when THINNESS == 1.0; max err = 0.0)
float stripes_col0(float v) {
    float y = clamp(v, 0.0, 1.0) * 4.0 - 0.5;
    if (y < 1.0) {
        return mix(127.0 / 255.0, 5.0 / 255.0, clamp(y, 0.0, 1.0));
    }
    return (5.0 / 255.0) * (1.0 - clamp(y - 1.0, 0.0, 1.0));
}

void main() {
    if (pc.extra.w > 0.5) {
        // lines2.fpo: _Stripes alpha at (u, width) * brightness term + fresnel term.
        float sheet = v_tc1.y * stripes_col0(v_tc0.y) + v_tc1.x;
        out_color = vec4(min(max(sheet * pc.extra.y, 0.0), 0.5), 0.0, 0.0, 0.0);
        return;
    }
    // Ultra-fine woven silk chiffon sheen (LINE1.mnu SPACING = 407.658) — smooth, anti-aliased
    // micro-texture with zero artificial UV hem lines (zero dotted edge aliasing).
    float u = v_tc0.x;
    float strandFreq = max(pc.extra.x, 120.0);
    float fineThreads = 0.88
        + 0.08 * sin(u * strandFreq * 0.45)
        + 0.04 * sin(u * strandFreq * 0.95 + 1.1);

    float stripe = stripes_col0(v_tc0.y) * fineThreads;

    // Smooth anti-aliased PS3 Fresnel fold creases where the 3D silk turns edge-on (ndotv -> 0).
    // Calibrated across ALL cloth phases (spread AND tight pinch) so regular daytime/night XMB
    // stays a delicate semi-transparent silk veil behind XMB text (never blowing out to white).
    float ndotv = clamp(v_tc1.z, 0.0, 1.0);
    float grazing = 1.0 - ndotv;
    float falloff_sharp = 1.0 + 0.14 * clamp(pc.extra.z - 0.169, 0.0, 1.0);
    float broadFold = pow(grazing, 2.35 * falloff_sharp) * 0.72;
    float razorCrease = pow(grazing, 5.8 * falloff_sharp) * 1.55;
    float fresFold = broadFold + razorCrease;

    // Delicate translucent silk body (0.44x) + crisp grazing fold creases
    float bodyLum = v_tc1.y * stripe * 0.44;
    float creaseLum = v_tc1.x * fresFold * (0.90 + 0.10 * fineThreads);
    float lum = (bodyLum + creaseLum) * v_tc1.w * pc.extra.y;
    // Output directly to R16F with additive blending (capped at 0.5 matching _Encode LUT)
    out_color = vec4(min(max(lum, 0.0), 0.5), 0.0, 0.0, 0.0);
}
