// Lakes and the waves on them, written anew for each frame. See liquid.glsl.
struct Lake {
    vec4 place; // the middle of the surface in the scene, and how far from it the surface can be, 0 for all around the planet
    vec4 loss;  // of light per meter, and the index of refraction
    vec4 glow;  // the color of a depth without end, and the height of the surface above the ball
};
layout(std430, binding=35) readonly buffer Liquids {
    uint lakeCount, waveCount;
    vec2 windTo;      // where the wind goes, of length 1
    vec4 waveRest;    // slope squared along and across the wind, of waves shorter than those below, then x and z where the phases count from
    Lake lakes[8];
    vec4 waves[];     // the wave vector, the greatest slope, and the phase of now
};

bool lakeReaches(uint i, vec3 p) { return lakes[i].place.w <= 0. || distance(p,lakes[i].place.xyz) <= lakes[i].place.w; }

// Where a ray from above meets a level on the planet: the distance to a ball
// that wide, without its radius squared, which would leave nothing of the
// meters.
bool hitLevel(vec3 o, vec3 d, float level, out float t) {
    const float radius = 6371000.; // airRadius
    float high = 2.*radius*(o.y-level)+dot(o,o)-level*level, down = -dot(o,d)-radius*d.y, square = down*down-high;
    t = 0.;
    if (high <= 0. || down <= 0. || square <= 0.) return false;
    t = high/(down+sqrt(square));
    return true;
}

// What a flat lake would show at the pixels of this frame is put together by
// mirror.comp, after the splats are drawn. Until then the camera pass leaves
// here what it knows of each pixel with a lake in it. Everything is in units of
// the display before its curve, so that nights fit in half floats too.
layout(std430, binding=36) buffer LakePicture {
    float lakeExposure; // that displayRGB multiplies by
    uint lakePressed; // whether displayRGB presses bright light together
    uint lakesSeen;   // a bit for each lake
    uint lakeSpare;
    vec4 lakeSun;     // toward the sun, and how wide it is
    // One over the distance of the nearest lake in each of 256 columns of the
    // picture, as bits. What is nearer than that shows in no lake.
    uint lakeShore[256];
    // Then in one go: the distance to the lake for each pixel, 0 for none, three
    // words for each block of 4 x 4 pixels, and five for each pixel.
    uint lakeWords[];
};
const uint lakeRecord = 5u;
uvec2 lakeBlocks(uvec2 size) { return (size+3u)/4u; }
uint lakeBlockAt(uvec2 block, uvec2 size) { return size.x*size.y+3u*(block.y*lakeBlocks(size).x+block.x); }
uint lakeRecordAt(uvec2 pixel, uvec2 size) {
    uvec2 blocks = lakeBlocks(size);
    return size.x*size.y+3u*blocks.x*blocks.y+lakeRecord*(pixel.y*size.x+pixel.x);
}

// How sure it is that the picture shows what a lake mirrors there. Toward the
// upper edge and the sides, rays take over. Things near the lower edge are
// mirrored below it.
float inPicture(vec2 pixel, vec2 size) {
    return smoothstep(0.,.06*size.y,min(min(pixel.x,size.x-pixel.x),pixel.y));
}

// Where a facet of this slope sends a ray. A facet that looks away from the eye
// is hidden by one that does not, and a ray that starts out downward meets
// another wave. Both limits shrink with the slant of the view, or even level
// water far away would mirror something above what it should.
vec3 facetMirror(vec2 slope, vec3 up, vec3 d) {
    vec3 facet = normalize(up-vec3(slope.x,0.,slope.y));
    float slant = max(1.e-5,-dot(up,d)), least = min(.01,.5*slant), lowest = min(.003,.5*slant);
    if (dot(facet,d) > -least) facet = normalize(facet-2.*(dot(facet,d)+least)*d);
    vec3 to = reflect(d,facet);
    float rise = dot(to,up);
    return rise < lowest ? normalize(to+2.*(lowest-rise)*up) : to;
}
