#version 460
layout(rgba8, set = 0, binding = 0) readonly uniform image2D rendered;
layout(location = 0) out vec4 color;
void main() {
    color = imageLoad(rendered, ivec2(gl_FragCoord.xy));
}
