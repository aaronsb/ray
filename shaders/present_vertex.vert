#version 460
const vec2 corners[3] = vec2[3](vec2(-1,-1), vec2(3,-1), vec2(-1,3));
layout(location = 0) out vec2 uv;
void main() {
    uv = corners[gl_VertexIndex] * .5 + .5;
    gl_Position = vec4(corners[gl_VertexIndex], 0, 1);
}
