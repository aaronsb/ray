#version 460
layout(location=0) in vec2 uv;
layout(location=1) flat in vec4 color;
layout(location=2) flat in vec3 surface;
layout(location=0) out vec4 rgb;
layout(location=1) out vec4 geometry;
layout(std430,binding=13) readonly buffer Hits { float header[5]; uint primary[]; };
void main() {
    if (surface.y < -1.5) {
        // Levels mix with traced surfaces, so each pixel compares depths.
        float front = abs(uintBitsToFloat(primary[4u*(uint(gl_FragCoord.y)*uint(surface.z)+uint(gl_FragCoord.x))]));
        if (front != 0. && surface.x > front) discard;
    }
    float a = min(.99,color.a*exp(-.5*dot(uv,uv)));
    if (a<1./255.) discard;
    rgb = vec4(color.rgb,a);
    geometry = surface.x < 0. || surface.y < -2.5 ? vec4(0.) : vec4(surface,a);
}
