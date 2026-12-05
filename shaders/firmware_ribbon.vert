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
    vec4 extra;       // x=spacing, y=gain, z=0, w=0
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
    float r0w = invLenP * abs(dot(E, nrm)) * pc.line_params.x;

    v_tc0 = vec2(rv.uv.x, r0w);
    v_tc1 = vec4(
        pc.line_params.z * r0w,
        pc.line_params.y * r0w,
        abs(dot(E, N)) * r0w,
        rv.uv.y
    );

    // Flip Y from OpenGL clip space (+Y up) into Vulkan clip space (+Y down)
    // Depth test is disabled, so place Z cleanly inside [0, w] to avoid near/far clip.
    gl_Position = vec4(p.x, -p.y, 0.5 * p.w, p.w);
}
