// The color that the sums of batches begin at, see Batched in splat.cpp. A 256th is
// exact in a half float, so a pixel without splats comes out as nothing at all.
vec3 lastColor(vec3 stored) { return floor(255.*stored+.5)/256.; }
