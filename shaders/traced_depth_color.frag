#version 460
// Fills the depth buffer from the hits of the camera rays, 0 where they hit nothing.
layout(location=0) flat in uint width;
layout(location=0) out vec4 rgb;
layout(location=1) out vec4 geometry;
layout(std430,binding=13) readonly buffer Hits { float header[5]; uint primary[]; };
layout(rgba8,binding=15) readonly uniform image2D last;
#include "traced_depth.glsl"
#include "last_color.glsl"
void main() {
    float front = abs(uintBitsToFloat(primary[4u*(uint(gl_FragCoord.y)*width+uint(gl_FragCoord.x))]));
    gl_FragDepth = front == 0. ? 1. : tracedDepth(floatBitsToUint(front));
    // Only batches take these: all light passes, and the color of the last frame is owed.
    rgb = vec4(-lastColor(imageLoad(last,ivec2(gl_FragCoord.xy)).rgb),1.);
    geometry = vec4(0.,0.,0.,1.);
}
