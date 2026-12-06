#version 450

struct RibbonVertex {
    vec4 pos;
    vec4 nrm;
    vec4 uv;
};

layout(std430, set = 0, binding = 0) readonly buffer RibbonVertices {
    RibbonVertex verts[];
};

layout(push_constant) uniform Push {
    vec4 line_params; // x=mipmap_bias, y=brightness, z=fresnel, w=thinness
    vec4 extra;       // x=spacing, y=gain, z=falloff, w=1 for lines2 sheet shading
} pc;

layout(location = 0) out vec2 v_tc0;
layout(location = 1) out vec4 v_tc1;

void main() {
    RibbonVertex rv = verts[gl_VertexIndex];
    vec4 p = rv.pos;
    vec3 nrm = rv.nrm.xyz;

    float invLenP = inversesqrt(max(dot(p.xyz, p.xyz), 1e-12));
    vec3 E = p.xyz * invLenP;
    vec3 N = nrm * inversesqrt(max(dot(nrm, nrm), 1e-12));
    float ndotv = abs(dot(E, N));
    float r0w = invLenP * abs(dot(E, nrm)) * pc.line_params.x;

    v_tc0 = vec2(rv.uv.x, r0w);
    v_tc1 = vec4(
        pc.line_params.z * invLenP * length(nrm) * pc.line_params.x,
        pc.line_params.y * r0w,
        ndotv,
        rv.uv.y
    );
    if (pc.extra.w > 0.5) {
        // lines2.vpo: one solid sheet instead of lines1's fine stripes. The
        // face glows with BRIGHTNESS * |cos| and a FRESNEL term
        // |cos|^FALLOFF * saturate(5|cos| - 0.5); both scale with the
        // projected width |N| / |P| * MIPMAP BIAS and the edge fade uv.y.
        float c = abs(dot(E, N));
        float width = invLenP * length(nrm) * pc.line_params.x;
        float fade = rv.uv.y * width;
        float fres = pc.line_params.z * pow(max(c, 1e-6), pc.extra.z) * clamp(c * 5.0 - 0.5, 0.0, 1.0);
        v_tc0 = vec2(rv.uv.x, width);
        v_tc1 = vec4(fres * fade, pc.line_params.y * c * fade, 0.0, 1.0);
    }

    // Flip Y from OpenGL clip space (+Y up) into Vulkan clip space (+Y down)
    // Depth test is disabled, so place Z cleanly inside [0, w] to avoid near/far clip.
    gl_Position = vec4(p.x, -p.y, 0.5 * p.w, p.w);
}
