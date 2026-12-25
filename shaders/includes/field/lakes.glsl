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
const uint lakeColumns = 4096u;
layout(std430, binding=36) buffer LakePicture {
    float lakeExposure; // that displayRGB multiplies by
    uint lakePressed; // whether displayRGB presses bright light together
    uint lakesSeen;   // a bit for each lake
    uint lakeSpare;
    vec4 lakeSun;     // toward the sun, and how wide it is
    // One over the distance of the nearest lake in each column of the picture, as
    // bits. What is nearer than that shows in no lake. Columns wider than a pixel
    // let through ground beside a shore that runs across them.
    uint lakeShore[lakeColumns];
    // What a lake sees on all sides, one ray for each direction, for what the
    // picture does not hold. Dense at the horizon.
    uint lakeAround[2304];
    // Then in one go: the distance to the lake for each pixel, 0 for none, three
    // words for each block of 4 x 4 pixels, and six for each pixel.
    uint lakeWords[];
};
const uint lakeRecord = 6u;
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

const uvec2 aroundGrid = uvec2(96u,24u);
// From the turn around `up` and the height above the horizon, both 0 to 1.
vec3 aroundDirection(vec2 at, vec3 up) {
    float turn = 6.2831853*at.x, lift = 1.5707963*at.y*at.y;
    vec3 east = normalize(cross(vec3(0.,0.,1.),up)), south = cross(up,east);
    return cos(lift)*(cos(turn)*east+sin(turn)*south)+sin(lift)*up;
}
vec2 aroundPlace(vec3 dir, vec3 up) {
    vec3 east = normalize(cross(vec3(0.,0.,1.),up)), south = cross(up,east);
    float lift = asin(clamp(dot(dir,up),0.,1.)), turn = atan(dot(dir,south),dot(dir,east)+1.e-9)/6.2831853;
    return vec2(turn < 0. ? turn+1. : turn,sqrt(lift/1.5707963));
}

// Three numbers in one word, with one exponent for all.
#ifndef LIGHT_PACKED
uint packLight(vec3 c) {
    c = clamp(c,vec3(0.),vec3(65408.));
    float most = max(c.r,max(c.g,c.b)), e = clamp(floor(log2(max(most,1.e-9)))+1.,-15.,16.);
    float unit = exp2(e-9.);
    if (floor(most/unit+.5) > 511.) { unit *= 2.; e += 1.; }
    uvec3 m = uvec3(floor(c/unit+.5));
    return m.r | m.g<<9 | m.b<<18 | uint(e+15.)<<27;
}
vec3 unpackLight(uint bits) { return vec3(bits & 511u,(bits>>9) & 511u,(bits>>18) & 511u)*exp2(float(bits>>27)-24.); }
#endif

// The share of light that a surface mirrors, met at an angle with this cosine.
float lakeFresnel(float c, float ior) {
    c = clamp(c,0.,1.);
    float g = sqrt(ior*ior-1.+c*c), a = (g-c)/(g+c), b = (c*(g+c)-1.)/(c*(g-c)+1.);
    return .5*a*a*(1.+b*b);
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
