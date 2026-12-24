// Splats in batches from near to far. Between two batches, a mark in the depth
// buffer tells which pixels need no more of them. tests/blend_order.cpp
// compiles this file too.
const float openAt = .002;                    // the share of light that still passes. Less is worth half a step of 255 at most
const float skipSoft = .75, skipAll = .25;    // depths of splats: clouds and sky, and all others
const float opaqueMark = .5, closedMark = 0.; // stops the first kind, and both. The buffer starts at 1

// From near to far each splat adds to the color what those in front let pass.
// Where the card rounds toward zero, that loses up to half a step of a half
// float, for every layer that still adds something. No random share can make up
// for it, since what a splat brings is dimmed first. So the layers are counted,
// and the color gets back what is lost on average.
const float lostEach = .5/2048.; // of the color, the least error for the kinds in tests/blend_order.cpp
// passes is what gets through all splats, open what gets through those of land.
float layersDrawn(float counted, float passes, float open) {
    // A splat of land counts only as much as the land in front of it lets pass.
    // clear is what gets through the clouds alone.
    float land = 1.-open, clear = min(1.,max(1e-6,passes)/max(1e-6,open));
    if (land > .001) counted *= 1.+clear*(log(1./max(openAt,open))/land-1.);
    // Clouds behind closed ones add nothing any more, and lose nothing.
    return counted*min(1.,log(openAt)/log(clamp(clear,1e-7,.999)));
}
