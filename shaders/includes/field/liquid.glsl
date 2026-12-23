// Lakes: a level surface that bends with the planet, over ground that rays
// reach through it. A ray splits there into one that is reflected and one that
// goes on, as at glass.
uint lakeMet = 0u;

bool hitLake(vec3 o, vec3 d, float far, out float t) {
    t = far;
    bool hit = false;
    for (uint i=0u; i<lakeCount; ++i) {
        // The distance to a ball that wide, without its radius squared, which
        // would leave nothing of the meters. Only from above.
        float level = lakes[i].glow.w, high = 2.*airRadius*(o.y-level)+dot(o,o)-level*level, down = -dot(o,d)-airRadius*d.y;
        if (high <= 0. || down <= 0.) continue;
        float square = down*down-high;
        if (square <= 0.) continue;
        float s = high/(down+sqrt(square));
        if (s >= t || distance(o+s*d,lakes[i].place.xyz) > lakes[i].place.w) continue;
        t = s;
        lakeMet = i;
        hit = true;
    }
    return hit;
}

// The slope of the waves that a pixel can show, and the spread of the others:
// slope squared along x, along z, and their product. A wave is drawn when 2.5
// of its lengths are as long as the pixel is along it, and a pixel as long as
// the wave takes all of it as roughness.
vec2 lakeSlope(vec2 at, vec2 view, float across, float along, out vec3 rest) {
    vec2 side = vec2(-windTo.y,windTo.x), slope = vec2(0.);
    rest = waveRest.x*vec3(windTo*windTo,windTo.x*windTo.y)+waveRest.y*vec3(side*side,side.x*side.y);
    for (uint i=0u; i<waveCount; ++i) {
        vec4 w = waves[i];
        float k = length(w.xy);
        vec2 way = w.xy/k;
        float a = dot(way,view)*along, b = (way.x*view.y-way.y*view.x)*across;
        float shown = smoothstep(1.,2.5,6.2831853/(k*sqrt(a*a+b*b)));
        if (shown > 0.) slope += shown*w.z*cos(dot(w.xy,at)+w.w)*way;
        rest += (1.-shown*shown)*.5*w.z*w.z*vec3(way*way,way.x*way.y);
    }
    return slope;
}

struct LakeSide { vec3 up, normal, mirror; float share; vec3 glint; };

// What lakeSky() needs to know of the facets of the last reflection.
vec3 facetsUp = vec3(0.,1.,0.), facetsSeen = vec3(0.,-1.,0.);
vec2 facetsMean = vec2(0.), facetsAlong = vec2(0.);

vec3 facetMirror(vec2 slope, vec3 up, vec3 d) {
    vec3 facet = normalize(up-vec3(slope.x,0.,slope.y));
    if (dot(facet,d) > -.01) facet = normalize(facet-2.*(dot(facet,d)+.01)*d);
    vec3 to = reflect(d,facet);
    float rise = dot(to,up);
    return rise < .003 ? normalize(to+(.006-2.*rise)*up) : to; // it would meet another wave and go up from there
}

// The sky in all facets that a pixel cannot show. Seen at a slant they spread
// a reflection up and down much more than to the sides.
vec3 skyInFacet(float off) { return airSky(facetMirror(facetsMean+off*facetsAlong,facetsUp,facetsSeen)); }
vec3 lakeSky() {
    return .28*skyInFacet(0.)+.235*(skyInFacet(-.68)+skyInFacet(.68))+.125*(skyInFacet(-1.55)+skyInFacet(1.55));
}

// What the surface does to a ray: the normal for the light that goes in, the
// direction of one reflected ray, drawn from the spread of slopes, the share
// that is reflected, and the sun in all facets that a pixel cannot show.
LakeSide lakeSide(vec3 p, vec3 d, float t, uint lake) {
    LakeSide o;
    o.up = normalize(p+vec3(0.,airRadius,0.));
    float down = max(.02,-dot(d,o.up)), pixel = t*cam.prevCamPos.w/float(pc.height);
    vec2 view = normalize(d.xz+vec2(1.e-6,0.));
    vec3 rest;
    vec2 slope = lakeSlope(p.xz-lakes[lake].place.xz,view,pixel,pixel/down,rest);
    o.normal = normalize(o.up-vec3(slope.x,0.,slope.y));
    // A facet that looks away from the eye is hidden by the one before it.
    if (dot(o.normal,d) > -.01) o.normal = normalize(o.normal-(dot(o.normal,d)+.02)*d);
    // The mean over the slopes, after Bruneton, Neyret and Holzschuch, 2010.
    float wide = sqrt(max(0.,rest.x*view.x*view.x+rest.y*view.y*view.y+2.*rest.z*view.x*view.y)), ior = lakes[lake].loss.w;
    float r0 = (ior-1.)/(ior+1.);
    r0 *= r0;
    float facing = clamp(-dot(o.normal,d),0.,1.);
    o.share = r0+(1.-r0)*pow(1.-facing,5.*exp(-2.69*wide))/(1.+22.7*pow(wide,1.5));
    // One facet by chance.
    float a = sqrt(max(1.e-9,rest.x)), b = rest.z/a, c = sqrt(max(0.,rest.y-b*b));
    float far = min(2.2,sqrt(-2.*log(max(1.e-6,1.-rand())))), turn = 6.2831853*rand();
    // Most of the blur comes from the sky, which lakeSky() takes from several
    // facets. A ray to all of their spread would only add grain to the shores.
    vec2 g = .4*far*vec2(cos(turn),sin(turn));
    facetsUp = o.up;
    facetsSeen = d;
    facetsMean = slope;
    facetsAlong = wide*view;
    o.mirror = facetMirror(slope+vec2(a*g.x,b*g.x+c*g.y),o.up,d);
    // The sun, by the share of facets that send it here.
    o.glint = vec3(0.);
    vec3 sun, color;
    if (getSunLight(sun,color) && dot(sun,o.up) > 0.) {
        vec3 h = normalize(sun-d);
        float level = max(.01,dot(h,o.up));
        vec2 need = -(h-level*o.up).xz/level-slope;
        // The disk of the sun is as wide as facets half as far apart.
        float least = .25*pc.sunAngularRadius*pc.sunAngularRadius+1.e-6, xx = rest.x+least, zz = rest.y+least, det = xx*zz-rest.z*rest.z;
        float odds = exp(-.5*(zz*need.x*need.x-2.*rest.z*need.x*need.y+xx*need.y*need.y)/det)/(6.2831853*sqrt(det));
        float f = r0+(1.-r0)*pow(1.-clamp(dot(h,sun),0.,1.),5.), leaves = treeShade(p,sun);
        // 2.67 turns the light on a matte surface, albedo times color times
        // .85, into the light that falls on it.
        o.glint = color*airGain(p,sun)*(2.67*f*odds/(4.*max(.05,-dot(o.normal,d))*level*level*level*level))
                *cloudShade(p)*hillShade(p)*(leaves < 0. ? 1. : leaves);
    }
    return o;
}

// The air between a place and what it sees, roughly as for the camera.
vec3 airBetween(vec3 color, vec3 from, vec3 dir, float far) {
    float a = airHeight(from), rise = airHeight(from+far*dir)-a;
    vec2 size = vec2(8000.,1200.), start = exp(-max(vec2(a),0.)/size), end = exp(-max(vec2(a+rise),0.)/size);
    vec2 mean = abs(rise) < 1. ? .5*(start+end) : clamp(size*(start-end)/rise,vec2(0.),vec2(1.));
    vec3 stays = exp(-far*(airBlue*mean.x+canopyPlace.w*mean.y));
    return color*stays+airSky(normalize(vec3(dir.x,max(dir.y,.02),dir.z)))*(1.-stays);
}
