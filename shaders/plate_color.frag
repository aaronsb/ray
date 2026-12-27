#version 460
#extension GL_EXT_buffer_reference : require
// The plate with the figures, over the picture on the window. A byte for each
// of its pixels tells what is there, see stats_plate.h.
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Pixels { uint tones[]; };
layout(push_constant) uniform Push {
    Pixels page;
    ivec2 corner, size;
    int scale;
};
layout(location = 0) out vec4 color; // multiplied by its alpha

void main() {
    // The card also runs this for pixels beside the plate, to complete blocks of
    // 2 x 2 at its edge. Reading outside of the page there can lose the device.
    const ivec2 p = clamp((ivec2(gl_FragCoord.xy) - corner) / scale, ivec2(0), size - 1);
    const uint at = uint(p.y * size.x + p.x), tone = page.tones[at >> 2] >> 8 * (at & 3) & 255;
    color = tone == 4 ? vec4(.031, .039, .055, 1) : tone == 0 ? vec4(.025, .031, .044, .8) : tone == 1 ? vec4(.8, .84, .89, 1) : tone == 2 ? vec4(1) : vec4(1, .8, .3, 1);
}
