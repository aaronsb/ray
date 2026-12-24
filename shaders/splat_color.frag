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
    // Above 1 it is how much cloud there is in the middle, see sampleLight.
    float a = exp(-.5*dot(uv,uv));
    // Cloud lets through as little as it does, since the sun shows through less
    // than a thousandth. All else keeps a hundredth open.
    float through = color.a > 1. ? exp(-(color.a-1.)*a) : max(.01,1.-color.a*a);
    a = 1.-through;
    if (a<1./255.) discard;
    rgb = vec4(color.rgb,a);
    // The image holds half floats, which end at 65504, so far land counts in
    // units of 2 km. splat_resolve.comp turns them back.
    float unit = surface.y < -1.5 ? 1./2048. : 1.;
    geometry = surface.x < 0. || surface.y < -2.5 ? vec4(0.) : vec4(unit*surface.x,surface.yz,a);
    // The square tells how far the depths in a pixel spread. Beyond 524 km it
    // no longer fits, and the mean has to do.
    if (surface.y < -1.5 && surface.y >= -2.5) geometry.y = min(65504.,unit*unit*surface.x*surface.x);
    // Levels blend by the share that they let by. Half floats keep a small one,
    // and would round what is covered to 1.
    if (surface.y < -1.5) { rgb.a = through; geometry.a = 1.-geometry.a; }
}
