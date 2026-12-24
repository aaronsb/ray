// Splats gather in half floats, from far to near: the color, and in alpha what
// still passes of the picture behind. A half float keeps 11 bits, so every layer
// over a nearly opaque pixel rounds the color that is there. On cards that round
// toward zero the picture darkens by it, and layers of the same alpha always
// round the same way. So on these, a layer's alpha gives up a random share of a
// step, which makes up for the rounding on average. Cards that round to the
// nearest go without. tests/splat_precision.cpp compiles this file too.
const float splatStep = 1.44/2048.; // rounding toward zero takes half of it on average, .5/ln(2) of 1/2048

// x and y tell where the pixel lies in the splat, as the bits of two floats. So
// a still picture stays still, and neighbors differ.
float splatShare(uint x, uint y) {
    uint h = x*0x9E3779B1u ^ (y*0x85EBCA77u+(y>>15));
    h = (h^(h>>15))*0x2C1B3C6Du;
    h ^= h>>13;
    return splatStep*(float(h>>8)/16777216.);
}
