#version 460
// Trial: the light of a cloud asked for at each pixel of a puff, and not once
// for all of it. The rest is splat_color.frag.
layout(location=0) in vec2 uv;
layout(location=1) flat in vec4 color; // of a cloud: its reach toward the sun, its depth, its substance and kind, how opaque
layout(location=2) flat in vec3 surface;
layout(location=3) flat in vec2 lit; // how far ahead its light is asked for, and how far away its middle is
layout(location=0) out vec4 rgb;
layout(location=1) out vec4 geometry;
layout(constant_id=1) const bool towardZero = true; // how the card rounds
#include "splat_share.glsl"
layout(std430,binding=13) readonly buffer Hits { float header[5]; uint primary[]; };
layout(push_constant) uniform View {
    vec3 eye; float focal;
    vec3 right; uint width;
    vec3 down; uint height;
    vec3 forward; uint count;
    vec3 x; uint pass;
    vec3 y; float gain;
    vec3 z; uint meshes;
    vec4 plane; // light from all around, by how much of its spread a puff is lit before its middle, and what is the same for all puffs: 1 reach and depth, 2 color
} view;

// What the light and the air need of ray.comp.
struct Light { vec3 direction; uint type; vec3 color; float intensity; };
layout(std430,set=1,binding=11) readonly buffer LightBuffer { Light lights[]; };
layout(std430,set=1,binding=5) readonly buffer CameraHistory { vec4 prevCamPos, prevCamTarget, projector; uint cameraWords[4]; vec4 camUp; } cam;
layout(std430,set=1,binding=30) buffer Canopy {
    vec4 canopyPlace, cloudPlace, standColor[8], eyeSet, suspension[24];
    vec4 canopy[];
};
layout(std430,set=1,binding=32) readonly buffer Shade { vec4 shadePlace, shadeSun, shadeMiddle, cloudSun; };
layout(rgba8,set=1,binding=0) uniform image2D outputImage;
const int canopyCells = 512;
const uint show = 0u;
struct { vec3 camPos, camTarget; uint width, height, fieldFrame; float skyAmbient, sunAngularRadius; } pc;
struct Ray { vec3 origin, direction; };
Ray getCameraRay(vec2 at) { return Ray(vec3(0.),vec3(0.)); } // only for passes
float rand() { return .5; }
uint pcgHash(uint seed) {
    uint state = seed * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
bool getSunLight(out vec3 direction, out vec3 color) {
    Light sun = lights[0];
    if (sun.intensity < 0.001) {
        direction = vec3(0.0, 1.0, 0.0);
        color = vec3(0.0);
        return false;
    }
    direction = normalize(sun.direction);
    color = sun.color * sun.intensity;
    return true;
}
#include "includes/field/clouds.glsl"
#include "includes/field/air.glsl"
bool lampLit() { return false; }
vec3 lampGlow(vec3 p) { return vec3(0.); }
vec3 displayRGB(vec3 c) {
    if (canopyPlace.w > 0.) c *= standColor[0].w > 0. ? standColor[0].w : 1.;
    float peak = max(c.r,max(c.g,c.b));
    if (lights[0].intensity > 0. && peak > .75) c *= (.75+.25*(peak-.75)/(peak-.5))/peak;
    return pow(clamp(c,0.,1.),vec3(1./2.2));
}

void main() {
    if (surface.y < -1.5) {
        float front = abs(uintBitsToFloat(primary[4u*(uint(gl_FragCoord.y)*uint(surface.z)+uint(gl_FragCoord.x))]));
        if (front != 0. && surface.x > front) discard;
    }
    float a = exp(-.5*dot(uv,uv));
    a = min(.99,color.a > 1. ? 1.-exp(-(color.a-1.)*a) : color.a*a);
    if (a<1./255.) discard;
    float covers = a-splatShare(floatBitsToUint(uv.x),floatBitsToUint(uv.y),towardZero);
    vec3 c = color.rgb;
    if (surface.y < -2.5) {
        pc.camPos = view.eye;
        pc.camTarget = view.eye+view.forward;
        pc.width = view.width;
        pc.height = view.height;
        pc.skyAmbient = view.plane.x;
        vec2 at = (gl_FragCoord.xy-.5*vec2(view.width,view.height))/view.focal;
        vec3 ahead = view.forward+at.x*view.right+at.y*view.down, dir = normalize(ahead);
        uint kind = uint(c.z+.5);
        if (view.plane.z > 0.) c.xy = vec2(0.,1.);
        c = displayRGB(throughAir(cloudLight(view.eye+lit.x*ahead,dir,c.x,kind >= 16u ? 0. : 1.,c.y,kind & 15u),dir,lit.y));
        if (view.plane.z > 1.) c = vec3(.75);
    }
    rgb = vec4(a*c,covers);
    float unit = surface.y < -1.5 ? 1./2048. : 1.;
    geometry = surface.x < 0. || surface.y < -2.5 ? vec4(0.) : vec4(a*vec3(unit*surface.x,surface.yz),covers);
    if (surface.y < -1.5 && surface.y >= -2.5) geometry.y = a*min(65504.,unit*unit*surface.x*surface.x);
}
