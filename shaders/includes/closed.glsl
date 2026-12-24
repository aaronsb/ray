// Splats are drawn from near to far. Between two batches, a mark in the depth
// buffer tells which pixels need no more of them. tests/blend_order.cpp
// compiles this file too.
const float closedAt = .998;                  // alpha. What is left out is worth half a step of 255 at most
// The picture holds whole numbers of 16 bits, in steps that are as fine for a
// nearly opaque pixel as for an empty one. Half floats stop short of 1 when
// many thin layers lie over each other, and lose light on the way.
const float colorRange = 4.;                  // the brightest color it can hold
const float skipSoft = .75, skipAll = .25;    // depths of splats: clouds and sky, and all others
const float opaqueMark = .5, closedMark = 0.; // stops the first kind, and both. The buffer starts at 1
