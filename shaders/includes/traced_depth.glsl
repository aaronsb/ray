// Splats of a land are hidden by what the camera rays hit. The depth buffer
// holds these depths, so the card drops most hidden splats before it shades them.
// Seen as whole numbers, the bits of positive floats have the same order as the
// floats, up to any distance. A depth buffer of 32 bits holds the upper 24 of
// them exactly. One step more for what was traced, and the buffer never drops a
// splat that the comparison in splat_color.frag keeps. That one stays, for the
// last 1/65536 of the depth. tests/traced_depth.cpp compiles this file too.
const float depthStep = 1./16777216.;
float splatDepth(uint bits) { return float(bits>>7)*depthStep; }
float tracedDepth(uint bits) { return float(bits>>7)*depthStep+depthStep; }
