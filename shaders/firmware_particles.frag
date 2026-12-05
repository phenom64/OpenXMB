#version 450

layout(set = 0, binding = 1) uniform ParticleUniforms {
    mat4 modelview;
    mat4 mvp;
    mat4 light_pack;
    vec4 front_facing_quat;
    vec4 particle_size;
    vec4 focus;
    vec4 focus_curves;
    vec4 near_control;
    vec4 transparency;
    vec4 darkness;
    vec4 glare;
    vec4 life_bounds_min;
    vec4 life_bounds_max;
    vec4 color_gamma;
    vec4 pass_params;
} u;

layout(set = 0, binding = 2) uniform sampler2D u_IridescentTex;

layout(push_constant) uniform Push {
    vec4 pass_override; // x=is_second_pass (0.0 = quads, 1.0 = glare), y=gain, z=0, w=0
} pc;

layout(location = 0) in vec2 v_tex0;
layout(location = 1) in vec4 v_tex2;
layout(location = 2) in vec4 v_tex3;
layout(location = 3) in vec3 v_tex4;
layout(location = 4) in vec3 v_tex5;
layout(location = 5) in vec3 v_tex7;

layout(location = 0) out vec4 out_color;

vec3 particle_lit(vec3 N, vec3 pos, vec3 N_view, bool include_lambert) {
    vec3 camPos = u.light_pack[0].xyz;
    vec3 spotPos = u.light_pack[1].xyz;
    vec3 attnC = u.light_pack[2].xyz;
    float lambC = u.light_pack[0].w;
    float specC = u.light_pack[1].w;
    float expo = u.light_pack[2].w;
    float specP = u.light_pack[3].y;
    float colCtrl = u.light_pack[3].w;

    vec3 iriTex = texture(u_IridescentTex, N_view.xy * 0.5 + 0.5).rgb;
    vec3 iriCol = pow(max(vec3(0.0), 1.0 + colCtrl * (iriTex - 1.0)), vec3(u.pass_params.x));

    vec3 Lvec = spotPos - pos;
    float dL = max(length(Lvec), 1e-4);
    vec3 L = Lvec / dL;
    vec3 V = normalize(camPos - pos);
    vec3 H = normalize(L + V);

    float spec = pow(abs(dot(N, H)), specP) * specC;
    float lamb = include_lambert ? (abs(dot(N, L)) * lambC) : 0.0;
    float atten = max(attnC.x + attnC.y * dL + attnC.z * dL * dL, 1e-4);
    vec3 rad = (vec3(lamb) + spec * iriCol) / atten;
    return 1.0 - exp(-expo * rad);
}

void main() {
    bool is_second = pc.pass_override.x > 0.5;
    vec3 N = normalize(v_tex4);
    if (!is_second) {
        // Pass 1 (Event 643): particles_quads.fpo
        vec3 lit = particle_lit(N, v_tex5, v_tex7, true);
        float blur_near = v_tex2.x;
        float blur = clamp(v_tex2.x + v_tex2.y, 0.0, 1.0);
        float r = length((v_tex0 - 0.5) * 2.0);
        float w = 0.05 + 0.6345 * blur;
        float aa = max(w, fwidth(r) * 0.85);
        float disc = 1.0 - smoothstep(0.5 - aa, 0.5 + aa, r);
        float fuzz = mix(0.85, u.near_control.y, blur_near);
        float ring = 1.0 - exp(-disc * fuzz);
        float shape = mix(disc, ring, blur);
        float alpha = shape * v_tex3.w;
        vec3 rgb = lit * alpha * u.color_gamma.rgb * u.color_gamma.w;
        out_color = vec4(rgb, lit.r * alpha);
    } else {
        // Pass 2 (Event 649): particles_second.fpo
        vec3 lit = particle_lit(N, v_tex5, v_tex7, false);
        float r = clamp(length((v_tex0 - 0.5) * 2.0), 0.0, 1.0);
        float halo = exp(-u.glare.w * pow(max(r, 1e-5), u.glare.z));
        vec3 rgb = lit * v_tex3.w * u.color_gamma.rgb * (halo * u.glare.x * u.color_gamma.w);
        out_color = vec4(rgb, lit.r * v_tex3.w);
    }
}
