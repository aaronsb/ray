// Light and air of a landscape, a scene of many copies. The light patches are
// too small for it, so a map of the canopy tells how much sky a point sees.
layout(std430, binding=30) readonly buffer Canopy {
    vec4 canopyPlace; // corner x and z, cell size, haze per unit of distance
    vec4 canopy[];    // leaf area over a unit of ground, its mean height and spread
};
const int canopyCells = 512;

// Share of the sky's light that the leaves above p let through.
float skyShare(vec3 p) {
    vec2 at = (p.xz-canopyPlace.xy)/canopyPlace.z-.5;
    ivec2 c = ivec2(floor(at));
    vec2 f = at-vec2(c);
    float above = 0.;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        if (any(lessThan(q,ivec2(0))) || any(greaterThanEqual(q,ivec2(canopyCells)))) continue;
        vec4 leaf = canopy[q.y*canopyCells+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        if (leaf.x > 0.) above += w.x*w.y*leaf.x/(1.+exp(1.7*(p.y-leaf.y)/leaf.z));
    }
    return exp(-.5*above);
}

// Blue from above, the ground's warm reflection from below, and the green
// light that leaves pass on to each other. ambient scales all of it.
vec3 landscapeLight(vec3 p, vec3 n) {
    vec3 sunward, sun;
    getSunLight(sunward,sun);
    // A little outside its own twig, a leaf sees what lies in front of it.
    float open = skyShare(p+2.*n), up = .5+.5*n.y;
    vec3 sky = mix(vec3(.45,.55,.70),vec3(.75,1.,1.45),up);
    vec3 ground = .30*max(0.,sunward.y)*sun*vec3(1.,.85,.5)*(1.-up);
    return pc.skyAmbient*(sky*open + ground*open + .10*sun*vec3(.8,1.,.45)*sqrt(open) + .04);
}

// What the air between the camera and a surface does to its color.
vec3 throughAir(vec3 color, vec3 dir, float far) {
    if (canopyPlace.w <= 0.) return color;
    vec3 sunward, sun;
    getSunLight(sunward,sun);
    float glow = pow(max(0.,dot(dir,sunward)),5.);
    vec3 air = sun*(vec3(.10,.16,.30)+glow*vec3(.30,.21,.10));
    return mix(air,color,exp(-canopyPlace.w*far));
}
