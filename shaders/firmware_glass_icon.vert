#version 450

layout(location = 0) out vec2 vUV;

layout(push_constant) uniform GlassPush {
    mat4 matrix;
    vec4 color;
    vec4 params; // x = refr_scale, y = aspect, z = expose, w = glass_mix
    vec4 light1; // xyz = LIT1 direction (ICONS.mnu), w = time colour mix beyond day
    vec4 light2; // xyz = LIT2 direction
} pc;

void main() {
    const vec2 positions[4] = vec2[4](
        vec2(0.0, 0.0),
        vec2(2.0, 0.0),
        vec2(0.0, 2.0),
        vec2(2.0, 2.0)
    );
    const vec2 texCoords[4] = vec2[4](
        vec2(0.0, 0.0),
        vec2(1.0, 0.0),
        vec2(0.0, 1.0),
        vec2(1.0, 1.0)
    );
    gl_Position = pc.matrix * vec4(positions[gl_VertexIndex], 0.0, 1.0);
    vUV = texCoords[gl_VertexIndex];
}
