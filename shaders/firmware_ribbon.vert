#version 450

// Evaluate the 16x16 bicubic B-spline ribbon mesh directly on the GPU from
// the 19x19 clip-space control grid (5.6 KiB UBO instead of 768 KiB/frame SSBO).
layout(std140, set = 0, binding = 0) uniform RibbonControlGrid {
    vec4 ctrl[361];
} grid;

layout(push_constant) uniform Push {
    vec4 line_params; // x=mipmap_bias, y=brightness, z=fresnel, w=thinness
    vec4 extra;       // x=spacing, y=gain, z=falloff (lines2 only), w=1 for lines2 sheet shading
} pc;

layout(location = 0) out vec2 v_tc0;
layout(location = 1) out vec4 v_tc1;

vec4 bspline_basis(float t) {
    float om = 1.0 - t;
    float t2 = t * t;
    float t3 = t2 * t;
    const float inv6 = 1.0 / 6.0;
    return vec4(
        (om * om * om) * inv6,
        (3.0 * t3 - 6.0 * t2 + 4.0) * inv6,
        (-3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0) * inv6,
        t3 * inv6
    );
}

vec4 bspline_deriv(float t) {
    float om = 1.0 - t;
    float t2 = t * t;
    return vec4(
        -(om * om) * 0.5,
        (3.0 * t2 - 4.0 * t) * 0.5,
        (-3.0 * t2 + 2.0 * t + 1.0) * 0.5,
        t2 * 0.5
    );
}

void main() {
    uint vid = uint(gl_VertexIndex);
    uint r = vid >> 7u;
    uint c = vid & 127u;
    uint pr = r >> 3u;
    uint sr = r & 7u;
    uint pc_idx = c >> 3u;
    uint sc = c & 7u;

    float tr_s = float(16u * sr) / 127.0;
    float tc_s = float(16u * sc) / 127.0;
    vec4 mr = bspline_basis(tr_s);
    vec4 dr = bspline_deriv(tr_s);
    vec4 mc = bspline_basis(tc_s);
    vec4 dc = bspline_deriv(tc_s);

    vec4 p = vec4(0.0);
    vec3 dp_dr = vec3(0.0);
    vec3 dp_dc = vec3(0.0);
    for (uint a = 0u; a < 4u; ++a) {
        uint row_idx = (pr + a) * 19u + pc_idx;
        vec4 c0 = grid.ctrl[row_idx + 0u];
        vec4 c1 = grid.ctrl[row_idx + 1u];
        vec4 c2 = grid.ctrl[row_idx + 2u];
        vec4 c3 = grid.ctrl[row_idx + 3u];
        vec4 row_p = mc.x * c0 + mc.y * c1 + mc.z * c2 + mc.w * c3;
        vec3 row_dc = dc.x * c0.xyz + dc.y * c1.xyz + dc.z * c2.xyz + dc.w * c3.xyz;
        p += mr[a] * row_p;
        dp_dr += dr[a] * row_p.xyz;
        dp_dc += mr[a] * row_dc;
    }
    vec3 nrm = cross(dp_dr, dp_dc);

    float tr = float(r) / 127.0;
    float tc = float(c) / 127.0;
    float fade_r = clamp(10.0 * min(tr, 1.0 - tr), 0.0, 1.0);
    float fade_c = clamp(10.0 * min(tc, 1.0 - tc), 0.0, 1.0);
    vec2 rv_uv = vec2(tr, fade_r * fade_c);

    float invLenP = inversesqrt(max(dot(p.xyz, p.xyz), 1e-12));
    vec3 E = p.xyz * invLenP;
    vec3 N = nrm * inversesqrt(max(dot(nrm, nrm), 1e-12));
    float r0w = invLenP * abs(dot(E, nrm)) * pc.line_params.x;

    v_tc0 = vec2(rv_uv.x, r0w);
    v_tc1 = vec4(
        pc.line_params.z * r0w,
        pc.line_params.y * r0w,
        abs(dot(E, N)) * r0w,
        rv_uv.y
    );
    if (pc.extra.w > 0.5) {
        // lines2.vpo: one solid sheet instead of lines1's fine stripes. The
        // face glows with BRIGHTNESS * |cos| and a FRESNEL term
        // |cos|^FALLOFF * saturate(5|cos| - 0.5); both scale with the
        // projected width |N| / |P| * MIPMAP BIAS and the edge fade uv.y.
        float cs = abs(dot(E, N));
        float width = invLenP * length(nrm) * pc.line_params.x;
        float fade = rv_uv.y * width;
        float fres = pc.line_params.z * pow(max(cs, 1e-6), pc.extra.z) * clamp(cs * 5.0 - 0.5, 0.0, 1.0);
        v_tc0 = vec2(rv_uv.x, width);
        v_tc1 = vec4(fres * fade, pc.line_params.y * cs * fade, 0.0, 1.0);
    }

    // Flip Y from OpenGL clip space (+Y up) into Vulkan clip space (+Y down)
    // Depth test is disabled, so place Z cleanly inside [0, w] to avoid near/far clip.
    gl_Position = vec4(p.x, -p.y, 0.5 * p.w, p.w);
}
