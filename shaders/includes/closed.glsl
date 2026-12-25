// Splats in batches from near to far. Between two batches, a mark in the depth
// buffer tells which pixels need no more of them. tests/blend_order.cpp
// compiles this file too.
const float openAt = .002;                    // the share of light that still passes. Less is worth half a step of 255 at most
const float skipSoft = .75, skipAll = .25;    // depths of splats: clouds and sky, and all others
const float opaqueMark = .5, closedMark = 0.; // stops the first kind, and both. The buffer starts at 1

// From near to far each splat adds to the color what those in front let pass.
// Where the card rounds toward zero, that loses up to half a step of a half
// float, for every layer that still adds something. Dithering can not make up
// for it, since what a splat brings is dimmed first. So the resolve gives back
// what is lost on average. The number of layers follows from the transmittance
// and a usual alpha. To count them would need another channel, and the card
// blends clouds faster where they write nothing to the second image.
// tests/blend_order.cpp has the kinds of layers that these figures suit best.
const float lostEach = .5/2048., cloudAlpha = .065, landAlpha = .11;
// passes is the transmittance of all splats, open that of the land alone.
float layersOf(float transmittance, float alpha) { return log(1./max(openAt,transmittance))/alpha; }
float colorBack(float passes, float open) {
    float clear = min(1.,max(1e-6,passes)/max(1e-6,open)); // the transmittance of the clouds alone
    return 1.+lostEach*(layersOf(clear,cloudAlpha)+clear*layersOf(open,landAlpha));
}
float depthBack(float open) { return 1.+lostEach*layersOf(open,landAlpha); }
