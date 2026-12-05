#version 450

struct ParticleInstance {
    vec4 pos_alpha; // world xyz, w = age_alpha
    vec4 rot_quat;  // unit quaternion (qx, qy, qz, qw)
};

layout(std430, set = 0, binding = 0) readonly buffer ParticleBuffer {
    ParticleInstance particles[];
};

layout(set = 0, binding = 1) uniform ParticleUniforms {
    mat4 modelview;
    mat4 mvp;
    mat4 light_pack;         // col0=(camPos,lambert), col1=(spotPos,specC), col2=(attn,exposure), col3=(0,specPow,0,colCtrl)
    vec4 front_facing_quat;  // (0, 0, 0, 1)
    vec4 particle_size;      // (size_middle, size_near, size_far, 0)
    vec4 focus;              // (near-dist, near, far, far+dist)
    vec4 focus_curves;       // (near_pow, far_pow, radians(fovy), 0)
    vec4 near_control;       // (size_align, near_fuzziness, near_align, 0)
    vec4 transparency;       // (fresnel, global_alpha, 0, 0)
    vec4 darkness;           // (near_darkness, far_darkness, 0, 0)
    vec4 glare;              // (glare, glare_scale, glare_p1, glare_p2)
    vec4 life_bounds_min;    // (-10.5, -3.8, -12.0, 0)
    vec4 life_bounds_max;    // ( 10.5,  3.8,  -2.0, 0)
    vec4 color_gamma;        // rgb=color, w=gamma
    vec4 pass_params;        // x=iridescent_exp, y=is_second_pass (0 or 1), z=gain, w=0
} u;

layout(push_constant) uniform Push {
    vec4 pass_override; // x=is_second_pass (0.0 = quads, 1.0 = glare), y=gain, z=0, w=0
} pc;

layout(location = 0) out vec2 v_tex0;
layout(location = 1) out vec4 v_tex2;
layout(location = 2) out vec4 v_tex3;
layout(location = 3) out vec3 v_tex4;
layout(location = 4) out vec3 v_tex5;
layout(location = 5) out vec3 v_tex7;

mat3 quat_to_mat3(vec4 q) {
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float xx = 2.0 * x * x, yy = 2.0 * y * y, zz = 2.0 * z * z;
    float xy = 2.0 * x * y, xz = 2.0 * x * z, yz = 2.0 * y * z;
    float wx = 2.0 * w * x, wy = 2.0 * w * y, wz = 2.0 * w * z;
    return mat3(
        vec3(1.0 - yy - zz, xy + wz, xz - wy),
        vec3(xy - wz, 1.0 - xx - zz, yz + wx),
        vec3(xz + wy, yz - wx, 1.0 - xx - yy)
    );
}

void main() {
    ParticleInstance inst = particles[gl_InstanceIndex];
    float age_alpha = inst.pos_alpha.w;
    if (age_alpha <= 1e-5) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        v_tex0 = vec2(0.0);
        v_tex2 = vec4(0.0);
        v_tex3 = vec4(0.0);
        v_tex4 = vec3(0.0, 0.0, 1.0);
        v_tex5 = vec3(0.0);
        v_tex7 = vec3(0.0, 0.0, 1.0);
        return;
    }

    const vec2 kQuadUV[6] = vec2[6](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
    );
    vec2 tc0 = kQuadUV[gl_VertexIndex];
    vec3 pos = inst.pos_alpha.xyz;
    vec4 q = normalize(inst.rot_quat);
    mat3 R_q = quat_to_mat3(q);
    vec3 N = R_q[2];
    vec3 N_view = mat3(u.modelview) * N;

    vec3 camPos = u.light_pack[0].xyz;
    vec3 spotPos = u.light_pack[1].xyz;
    float spec_pow = u.light_pack[3].y;

    vec3 to_p = pos - camPos;
    float dist = max(length(to_p), 1e-4);
    vec3 V = -to_p / dist;

    // DOF focus ramps (particles_quads.vpo / particles_second.vpo)
    float t_near = clamp((u.focus.y - dist) / max(u.focus.y - u.focus.x, 1e-4), 0.0, 1.0);
    float t_far = clamp((dist - u.focus.z) / max(u.focus.w - u.focus.z, 1e-4), 0.0, 1.0);
    float pow_near = pow(t_near, u.focus_curves.x);
    float pow_far = pow(t_far, u.focus_curves.y);

    float ramp_a = clamp((dist - (u.focus.z - 0.2)) * 5.0, 0.0, 1.0);
    float ramp_b = clamp((dist - (u.focus.z - 0.6)) * 5.0, 0.0, 1.0);
    float ramp_m = clamp((dist - (u.focus.z - 0.4)) * 5.0, 0.0, 1.0);
    float notch_alpha = 1.0 + ramp_a - ramp_b;

    float size = mix(mix(u.particle_size.x, u.particle_size.y, pow_near), u.particle_size.z, pow_far);
    float ang_size = 2.0 * atan(size / dist) / u.focus_curves.z;

    float dark_far = 1.0 - clamp(t_far * ang_size * u.darkness.y, 0.0, 1.0);
    float dark_near = 1.0 - clamp(t_near * ang_size * u.darkness.x, 0.0, 1.0);

    vec3 d_edge = min(pos - u.life_bounds_min.xyz, u.life_bounds_max.xyz - pos);
    float edge_d = min(d_edge.x, min(d_edge.y, d_edge.z));
    float bounds_fade = smoothstep(0.0, 0.2, edge_d);

    vec2 corner = tc0 - 0.5;
    bool is_second = pc.pass_override.x > 0.5;
    vec3 wpos;
    vec3 c2;
    if (!is_second) {
        float align = clamp(ang_size * u.near_control.x + pow_near * u.near_control.z + ramp_m, 0.0, 1.0);
        // Ensure shortest-path quaternion hemisphere before linear mix
        vec4 qf = (dot(q, u.front_facing_quat) < 0.0) ? -u.front_facing_quat : u.front_facing_quat;
        mat3 R_al = quat_to_mat3(normalize(mix(q, qf, align)));
        wpos = pos + size * (corner.x * R_al[0] + corner.y * R_al[1]);
        c2 = R_al[2];
    } else {
        mat3 R_f = quat_to_mat3(u.front_facing_quat);
        vec3 L = normalize(spotPos - pos);
        vec3 H = normalize(L + V);
        float spec_w = pow(abs(dot(N, H)), spec_pow);
        wpos = pos + (size * spec_w * u.glare.y) * (corner.x * R_f[0] + corner.y * R_f[1]);
        c2 = R_f[2];
    }

    float fresnel_a = (1.0 - pow(max(0.0, 1.0 - abs(dot(V, c2))), u.transparency.x)) * u.transparency.y;
    float alpha_out = age_alpha * fresnel_a * notch_alpha * dark_far * dark_near * bounds_fade * pc.pass_override.y;

    vec4 clip = u.mvp * vec4(wpos, 1.0);
    // Flip Y from OpenGL clip space to Vulkan clip space; depth test disabled
    gl_Position = vec4(clip.x, -clip.y, 0.5 * clip.w, clip.w);

    v_tex0 = tc0;
    v_tex2 = vec4(pow_near, pow_far, is_second ? 0.0 : ramp_m, ang_size);
    v_tex3 = vec4(1.0, 1.0, 1.0, alpha_out);
    v_tex4 = N;
    v_tex5 = wpos;
    v_tex7 = N_view;
}
