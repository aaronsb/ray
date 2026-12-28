// Lakes: a level surface that bends with the planet, over ground that rays
// reach through it. A ray splits there into one that is reflected and one that
// goes on, as at glass.
uint lakeMet = 0u;

bool hitLake(vec3 o, vec3 d, float far, out float t) {
    t = far;
    bool hit = false;
    for (uint i=0u; i<lakeCount; ++i) {
        float s = 0.;
        if (!hitLevel(o,d,lakes[i].glow.w,s)) continue;
        if (s >= t || !lakeReaches(i,o+s*d)) continue;
        t = s;
        lakeMet = i;
        hit = true;
    }
    return hit;
}

// The slope of the waves that a pixel can show, and the spread of the others:
// slope squared along x, along z, and their product. A wave is drawn in full when
// it is as long as 2.5 pixels across its crests, and one as short as a pixel is
// roughness alone. Far away a pixel is much longer than wide, and only waves
// whose crests run along the view would be left. One or two straight ones show
// as a fan of stripes there, so a pixel counts as a quarter as wide as it is long
// at least.
vec3 spreadOf(vec2 wind, float along, float across) {
    vec2 side = vec2(-wind.y,wind.x);
    return along*vec3(wind*wind,wind.x*wind.y)+across*vec3(side*side,side.x*side.y);
}
vec2 lakeSlope(vec2 at, vec2 view, float across, float along, inout vec3 rest, uint first, uint count) {
    vec2 slope = vec2(0.);
    for (uint i=first; i<first+count; ++i) {
        vec4 w = waves[i];
        float k = length(w.xy);
        vec2 way = w.xy/k;
        float a = dot(way,view)*along, b = (way.x*view.y-way.y*view.x)*max(across,.25*along);
        float shown = smoothstep(1.,2.5,6.2831853/(k*sqrt(a*a+b*b)));
        if (shown > 0.) slope += shown*w.z*cos(dot(w.xy,at)+w.w)*way;
        rest += (1.-shown*shown)*.5*w.z*w.z*vec3(way*way,way.x*way.y);
    }
    return slope;
}

// slope is the mean of the facets in a pixel, and wide is their spread along
// the view and across it. `lean` is how much more they tilt to the side for
// each step along the view.
struct LakeSide { vec3 up, normal, mirror; float share; vec3 glint; vec2 slope, wide; float lean; };

// What lakeSky() needs to know of the facets of the last reflection.
vec3 facetsUp = vec3(0.,1.,0.), facetsSeen = vec3(0.,-1.,0.);
vec2 facetsMean = vec2(0.), facetsAlong = vec2(0.);

// The sky in all facets that a pixel cannot show. Seen at a slant they spread
// a reflection up and down much more than to the sides.
// Each counts by the area it shows to the eye.
vec4 skyInFacet(float off, float share) {
    vec2 slope = facetsMean+off*facetsAlong;
    share *= max(1.e-3,dot(alongSurface(facetsSeen,facetsUp),slope)-dot(facetsSeen,facetsUp));
    return share*vec4(airSky(facetMirror(slope,facetsUp,facetsSeen)),1.);
}
vec3 lakeSky() {
    vec4 sum = skyInFacet(0.,.28)+skyInFacet(-.68,.235)+skyInFacet(.68,.235)+skyInFacet(-1.55,.125)+skyInFacet(1.55,.125);
    return sum.rgb/sum.a;
}

// What the surface does to a ray: the normal for the light that goes in, the
// direction in which the mean facet reflects it, the share that is reflected,
// and the sun in all facets that a pixel cannot show.
LakeSide lakeSide(vec3 p, vec3 d, float t, uint lake) {
    LakeSide o;
    o.up = normalize(p+vec3(0.,airRadius,0.));
    float down = max(.02,-dot(d,o.up)), pixel = t*cam.prevCamPos.w/float(pc.height);
    vec2 view = normalize(alongSurface(d,o.up)+vec2(1.e-6,0.));
    vec3 rest = spreadOf(windTo,waveRest.x,waveRest.y);
    vec2 slope = lakeSlope(p.xz-waveRest.zw,view,pixel,pixel/down,rest,0u,waveCount);
    o.normal = normalize(o.up-onSurface(slope,o.up));
    // A facet that looks away from the eye is hidden by the one before it.
    if (dot(o.normal,d) > -.01) o.normal = normalize(o.normal-(dot(o.normal,d)+.02)*d);
    float wide = sqrt(max(0.,rest.x*view.x*view.x+rest.y*view.y*view.y+2.*rest.z*view.x*view.y)), ior = lakes[lake].loss.w;
    float r0 = (ior-1.)/(ior+1.);
    r0 *= r0;
    facetsUp = o.up;
    facetsSeen = d;
    facetsMean = slope;
    facetsAlong = wide*view;
    o.mirror = facetMirror(slope,o.up,d);
    o.slope = slope;
    float both = (rest.y-rest.x)*view.x*view.y+rest.z*(view.x*view.x-view.y*view.y);
    o.lean = both/max(1.e-9,wide*wide);
    o.wide = vec2(wide,sqrt(max(0.,rest.x*view.y*view.y+rest.y*view.x*view.x-2.*rest.z*view.x*view.y-both*o.lean)));
    // With equal indices even the grazing and empty-footprint limits transmit.
    if (ior == 1.) {
        o.share = 0.;
        o.glint = vec3(0.);
        return o;
    }
    // Each facet mirrors by its own angle to the view and counts by the area it
    // shows. Rays at a real patch of waves give the same within 2 %, with all
    // the waves that hide others and mirror a second time.
    float slant = clamp(-dot(d,o.up),1.e-4,.9999), level = slant/sqrt(max(1.e-6,1.-slant*slant)), mean = dot(slope,view), across = dot(slope,view.yx*vec2(-1.,1.)), all = 0.;
    float first = max(-level,mean-3.*wide), last = max(first+1.e-4,mean+3.*wide);
    o.share = 0.;
    for (int k=0; k<8; ++k) {
        float a = mix(first,last,(float(k)+.5)/8.), off = (a-mean)/max(1.e-4,wide), area = (level+a)*exp(-.5*off*off), aside = across+o.lean*(a-mean);
        o.share += area*lakeFresnel((level+a)*sqrt(1.-slant*slant)/sqrt(1.+a*a+aside*aside+o.wide.y*o.wide.y),ior);
        all += area;
    }
    o.share = all > 1.e-9 ? clamp(o.share/all,0.,.99) : .5;
    // The sun, by the share of facets that send it here.
    o.glint = vec3(0.);
    vec3 sun, color;
    if (getSunLight(sun,color) && dot(sun,o.up) > 0.) {
        vec3 h = normalize(sun-d);
        float level = max(.01,dot(h,o.up));
        vec2 need = -alongSurface(h,o.up)/level-slope;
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
    vec3 end = from+far*dir;
    vec3 way = airWay(airHeight(from),airHeight(end),airRadius*dir.y+dot(end,dir),far,airRadius);
    vec3 stays = exp(-airThick*(airBlue*way.x+canopyPlace.w*way.y+airOzone*way.z));
    return color*stays+airSky(normalize(vec3(dir.x,max(dir.y,.02),dir.z)))*(1.-stays);
}

// The pixel in which the camera sees a direction, far outside if it is behind.
vec2 lakeFilm(vec3 dir) {
    vec3 forward = normalize(pc.camTarget-pc.camPos), right = normalize(cross(forward,cam.camUp.xyz)), up = cross(right,forward);
    float z = dot(dir,forward);
    if (z < 1.e-3) return vec2(-1.e6);
    return .5*vec2(pc.width,pc.height)+vec2(dot(dir,right),-dot(dir,up))/z*float(pc.height)/cam.prevCamPos.w;
}

// Whether what a flat lake mirrors here may lie outside the picture. All of it
// lies on the line between this pixel and the end of the mirrored ray, so the
// two ends decide.
bool lakeAsks(vec3 d, vec3 up) {
    vec2 size = vec2(pc.width,pc.height);
    return min(inPicture(lakeFilm(d),size),inPicture(lakeFilm(reflect(d,up)),size)) < 1.;
}

// Ground beside a lake is wet up to a height that varies a little, and darker
// by the light that a film keeps inside.
float lakeWet(vec3 p, uint instance) {
    float dry = 1.;
    // The place in its tile and world, as in groundColor.
    MeshInstance inst = meshInstances[instance];
    vec3 local = vec3(dot(inst.w2l0,vec4(p,1.)),dot(inst.w2l1,vec4(p,1.)),dot(inst.w2l2,vec4(p,1.)));
    vec3 at = local+mod(round(vec3(standColor[5].w,standColor[6].w,standColor[7].w)+mat3(inst.l2w0.xyz,inst.l2w1.xyz,inst.l2w2.xyz)*vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w)),4096.);
    for (uint i=0u; i<lakeCount; ++i) {
        float over = airHeight(p)-lakes[i].glow.w;
        if (over > .3 || over < -1. || !lakeReaches(i,p)) continue;
        float reach = .06+.16*worldNoise(at,2.,77u).w;
        dry = min(dry,mix(.75,1.,smoothstep(.3*reach,reach,over)));
    }
    return dry;
}
