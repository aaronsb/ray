#version 460
// Marks the pixels that need no more splats, so that the depth test drops the
// next ones before they are shaded. After Krueger and Westermann,
// "Acceleration Techniques for GPU-based Volume Rendering", 2003.
// Land behind a closed cloud then leaves no depth. The next frame sorts a little
// more land for it, which costs less than drawing on until the land closes too.
#include "closed.glsl"
layout(input_attachment_index=0,binding=0) uniform subpassInput picture;
layout(push_constant) uniform Sun { vec4 sun; }; // as view.plane in splat_resolve.comp
void main() {
    // Even a thousandth of the sun is bright, so all clouds in front of its disc count.
    vec2 away = gl_FragCoord.xy-sun.xy;
    if (subpassLoad(picture).a > openAt || dot(away,away) < sun.z) discard;
}
