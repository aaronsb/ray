#version 460
// Fills the depth buffer from the hits of the camera rays, 0 where they hit nothing.
layout(location=0) flat in uint width;
layout(std430,binding=13) readonly buffer Hits { float header[5]; uint primary[]; };
#include "traced_depth.glsl"
void main() {
    float front = abs(uintBitsToFloat(primary[4u*(uint(gl_FragCoord.y)*width+uint(gl_FragCoord.x))]));
    gl_FragDepth = front == 0. ? 1. : tracedDepth(floatBitsToUint(front));
}
