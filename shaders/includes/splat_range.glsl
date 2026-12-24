// Splats gather in a picture of whole numbers with 16 bits, whose steps are as
// fine for a nearly opaque pixel as for an empty one. Half floats stop short of
// 1 when many thin layers lie over each other, and lose light on the way.
// tests/splat_precision.cpp compiles this file too.
const float colorRange = 4.; // the brightest display color that the picture holds
