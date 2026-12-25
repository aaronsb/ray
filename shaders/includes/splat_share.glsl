// Splats gather in half floats, from far to near: the color as premultiplied
// alpha, and in the alpha channel the transmittance, the share of the picture
// behind that still passes. A half float keeps 11 bits, so every layer over a
// nearly opaque pixel rounds the color that is there, and layers of the same
// alpha always round the same way. So the alpha of a layer is dithered, it moves
// by a random share of a step.
// On cards that round toward zero the picture darkens, and the share makes up
// for it on average. On cards that round to the nearest it is 0 on average. Some
// of these round 1-alpha to a half float too, before they multiply, as an RTX
// 4060 Ti seems to: an alpha of .01 would count as .0098 in every layer.
// tests/splat_precision.cpp compiles this file too.
const float splatStep = 1./2048.;
const float lostToZero = 1.44; // twice what rounding toward zero takes on average, 1/ln(2)

// From 0 to 1. x and y tell where the pixel lies in the splat, as the bits of two
// floats. So a still picture stays still, and neighbors differ.
float splatRandom(uint x, uint y) {
    uint h = x*0x9E3779B1u ^ (y*0x85EBCA77u+(y>>15));
    h = (h^(h>>15))*0x2C1B3C6Du;
    h ^= h>>13;
    return float(h>>8)/16777216.;
}
// What the alpha gives up.
float splatShare(uint x, uint y, bool towardZero) {
    float r = splatRandom(x,y);
    return splatStep*(towardZero ? lostToZero*r : 2.*r-1.);
}
