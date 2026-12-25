// Occlusion culling for the splats of a land. A depth buffer holds what the
// camera rays hit, and with an early depth test the card drops most hidden
// splats before it shades them.
// Seen as whole numbers, the bits of positive floats have the same order as the
// floats, up to any distance. A depth buffer of 32 bits holds the upper 24 of
// them exactly. All corners of a splat have the same depth, but a rasterizer may
// round it, so what was traced lies a few steps farther. With that the buffer
// never drops a splat that the comparison in splat_color.frag keeps. The
// comparison stays, for splats up to 1/13,000 of the depth behind the hit.
// tests/traced_depth.cpp compiles this file too.
const float depthStep = 1./16777216., roomSteps = 4.;
float splatDepth(uint bits) { return float(bits>>7)*depthStep; }
float tracedDepth(uint bits) { return (float(bits>>7)+roomSteps)*depthStep; }
