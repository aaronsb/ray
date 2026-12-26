// Cached shadow rays of lamps and the sun: how many rays a cell of the world
// keeps, how one is added, and what share of a lamp a place sees from them.
// x counts the rays, at most 15, and y those that met nothing.
// tests/lamp_rays.cpp compiles this file too, so it uses only what GLSL and C++
// share. A dice is a random number, a new one for each cell and frame.

// A lamp counts as moving for so many frames after its last step.
const uint lampFollows = 16u;
// The frames since then, with this one. moved is the frame of the step plus 1,
// or 0 for a lamp that never moved.
uint sinceMove(uint frame, uint moved) { return moved == 0u ? 0xffffffffu : frame+1u-moved; }

// Old rays count as `most` at most, so new ones soon outweigh them.
uvec2 keepRays(uvec2 rays, uint most, uint dice) {
    return rays.x > most ? uvec2(most,(most*rays.y+dice%rays.x)/rays.x) : rays;
}
// Of 15 the old ones count for less. Random rounding lets a share reach 0 and 1.
uvec2 addRay(uvec2 rays, bool seen, uint dice) {
    if (rays.x == 15u) rays = uvec2(12u,(12u*rays.y+dice%15u)/15u);
    return uvec2(rays.x+1u,rays.y+(seen ? 1u : 0u));
}

// While a lamp moves, a cell keeps only 4 rays from before, and with so few of
// them neighbors differ at random, which looks like grain. A cell four times as
// wide gets the rays of 16, so it may keep more and is still up to date.
uint wideKeeps(uint since) { return since < lampFollows ? 15u : 4u; }
// As how many rays the wide cell counts beside those of the small one. When the
// lamp rests, it gives way ray by ray, or the grain would come back for a
// moment. Once a small cell has 12 rays, it decides alone.
float wideCounts(uvec2 rays, uvec2 wide, uint since) {
    float few = max(0.,3.-.4*float(rays.x)); // until there are rays, also without a wide cell
    float most = since < lampFollows ? 12. : since < 144u ? 12.-float(rays.x) : 0.;
    return max(few,min(float(wide.x),most));
}
float lampShare(uvec2 rays, uvec2 wide, uint since) {
    float guess = wide.x > 0u ? float(wide.y)/float(wide.x) : .5, counts = wideCounts(rays,wide,since);
    return (float(rays.y)+counts*guess)/(float(rays.x)+counts);
}
