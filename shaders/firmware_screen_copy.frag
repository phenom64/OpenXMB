#version 450

// glutils/ScreenCopy.fpo: one bilinear sample per destination texel. The
// firmware shrinks the frame to 256 wide first, then to 144 tall.
layout(set = 0, binding = 0) uniform sampler2D src;
layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main() {
    out_color = vec4(texture(src, in_uv).rgb, 1.0);
}
