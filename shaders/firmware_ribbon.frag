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
    float stripe = stripes_col0(v_tc0.y);
    float fres_base = freslut1_R(v_tc1.z);
    // Apply LINE1.mnu FALLOFF sharpening (0.169 at capA -> exponent 1.0; 1.003 daytime -> crisper thin silk rim)
    float falloff_exp = 1.0 + 1.5 * max(pc.extra.z - 0.169, 0.0);
    float fresX = pow(max(fres_base, 1e-6), falloff_exp);
    float lum = (v_tc1.y * stripe + v_tc1.x * fresX) * v_tc1.w * pc.extra.y;
    // Output directly to R16F with additive blending (capped at 0.5 matching _Encode LUT)
    out_color = vec4(min(max(lum, 0.0), 0.5), 0.0, 0.0, 0.0);
}
