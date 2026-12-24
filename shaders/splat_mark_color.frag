#version 460
// Marks the pixels that need no more splats, so that the depth test drops the
// next ones before they are shaded. After Krueger and Westermann,
// "Acceleration Techniques for GPU-based Volume Rendering", 2003.
#include "closed.glsl"
layout(input_attachment_index=0,binding=0) uniform subpassInput picture;
layout(input_attachment_index=1,binding=1) uniform subpassInput depths;
layout(depth_less) out float gl_FragDepth;
void main() {
    if (subpassLoad(picture).a < closedAt) discard;
    // Land behind a cloud does not show, but its depth hides what is behind it
    // in the next frame.
    gl_FragDepth = subpassLoad(depths).a < closedAt ? opaqueMark : closedMark;
}
