#version 460
layout(location=0) in vec2 uv;
layout(location=1) flat in vec4 color;
layout(location=2) flat in vec3 surface;
layout(location=0) out vec4 rgb;
layout(location=1) out vec4 geometry;
void main() {
    float a = min(.99,color.a*exp(-.5*dot(uv,uv)));
    if (a<1./255.) discard;
    rgb = vec4(color.rgb,a);
    geometry = surface.x < 0. ? vec4(0.) : vec4(surface,a);
}
