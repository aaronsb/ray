// The lamps of a landscape. Each has a fixed amount of light and fades with the
// square of the distance, without an end. What a lamp adds to the light that a
// place has already decides how often a ray asks for its shadow. The answers
// share the table of remembered sun rays.
struct Lamp {
    vec3 at;
    float radius;
    vec3 light;  // over the square of the distance, averaged over all directions
    float focus; // of the beam, 0 for all around
    vec3 aim;
    uint own;    // tells its answers apart, and changes when it moves
};
layout(std430, binding=33) readonly buffer Lamps {
    uint lampTotal, lampPad[3];
    Lamp landLamp[];
};
bool lampLit() { return lampTotal > 0u; }
uint lampKey = 0u;       // of the splat or the surface that asks, 0 for nobody
bool lampSplat = false;
float lampFootprint = 1.; // pixels that the asking splat covers, at most 1

// A beam is a Gaussian on the sphere of directions. Its mean is 1, so focus
// moves light and makes none. A little spills to all sides.
float beamShare(Lamp s, vec3 from) {
    if (s.focus <= 0.) return 1.;
    float lobe = 2.*s.focus/(1.-exp(-2.*s.focus))*exp(s.focus*(dot(s.aim,from)-1.));
    return .98*lobe+.02;
}

vec3 towardLamp(Lamp s, vec3 p) {
    vec3 d = normalize(s.at-p), u = normalize(abs(d.x) < .9 ? cross(d,vec3(1.,0.,0.)) : cross(d,vec3(0.,1.,0.)));
    float angle = 6.2831853*rand(), off = s.radius*sqrt(rand());
    return s.at+off*(cos(angle)*u+sin(angle)*cross(d,u));
}
bool lampBlocked(vec3 p, uint i) {
    Lamp s = landLamp[i];
    vec3 to = towardLamp(s,p)-p;
    float far = length(to);
    to /= far;
    float past = 2.*EPSILON+1.e-6*(length(p)+length(p-pc.camPos));
    return far > s.radius+2.*past && inShadowAreaLight(p+past*to,to,far-s.radius-2.*past,true);
}

// The part of the lamp that a place sees, from its rays so far. worth is the
// light of the lamp in steps that an eye can tell apart here.
float lampSeen(vec3 p, vec3 n, uint i, float worth) {
    Lamp s = landLamp[i];
    vec3 which = vec3(uintBitsToFloat(s.own & 0x3fffffffu),1.,0.);
    uint tag, broadTag = 0u, broadSlot = noSlot;
    uvec2 rays, broad = uvec2(0u);
    uint slot;
    if (lampSplat) slot = sunSlot(lampKey,which,tag,rays);
    else {
        int level = int(ceil(log2(max(1.e-3,1.5*length(p-pc.camPos)*cam.prevCamPos.w/float(pc.height)))));
        slot = sunSlot(cellKey(p,n,lampKey,level),which,tag,rays);
        broadSlot = sunSlot(cellKey(p,n,lampKey,level+2),which,broadTag,broad);
    }
    // One ray soon, more over the next frames, and then one now and again. A
    // faint lamp and a small splat ask less often.
    float often = rays.x == 0u ? 1. : rays.x < 12u ? .25 : 1./64.;
    float dice = float(pcgHash(tag ^ pcgHash(pc.fieldFrame ^ i*0x9e3779b9u)))/4294967296.;
    if (dice < often*min(1.,worth)*lampFootprint) {
        uint k = atomicAdd(sunAsked,1u);
        if (k < sunBudget) sunRequest[k] = SunRequest(float[](p.x,p.y,p.z),slot,tag,i+1u,broadSlot,broadTag);
    }
    // Until there are answers, take half, or what the wide cell knows.
    float guess = broad.x > 0u ? float(broad.y)/float(broad.x) : .5, lean = max(0.,3.-.4*float(rays.x));
    return (float(rays.y)+lean*guess)/(float(rays.x)+lean);
}

vec3 lampLight(vec3 p, vec3 n) {
    vec3 sum = vec3(0.);
    if (lampTotal == 0u) return sum;
    const vec3 eye = vec3(.2126,.7152,.0722);
    float open = standColor[0].w > 0. ? standColor[0].w : 1.;
    float stepHere = max(.02*dot(landscapeLight(p,n),eye),.002/open);
    for (uint i=0u; i<lampTotal; ++i) {
        Lamp s = landLamp[i];
        vec3 d = s.at-p;
        float far = max(length(d),s.radius);
        d /= far;
        // Leaves pass some of it on, yellow-green as for the sun.
        vec3 lit = vec3(litShare(n,d))+throughLeaf*litShare(n,-d)*vec3(1.15,1.1,.5);
        vec3 light = s.light*beamShare(s,-d)/(far*far)*lit;
        float worth = dot(light,eye)/stepHere;
        if (worth <= 0.) continue;
        sum += light*lampSeen(p,n,i,worth);
    }
    return sum;
}

// The lamps themselves, as the camera sees them. One that is narrower than a
// pixel fills a part of it.
vec3 lampsInView(vec3 color, vec3 from, vec3 dir, inout float depth) {
    float nearest = depth > 0. ? depth : 1.e30;
    for (uint i=0u; i<lampTotal; ++i) {
        Lamp s = landLamp[i];
        vec3 d = s.at-from;
        float along = dot(d,dir);
        if (along <= 0. || along > nearest) continue;
        float off2 = dot(d,d)-along*along, wide = max(s.radius,.75*along*cam.prevCamPos.w/float(pc.height));
        if (off2 > wide*wide) continue;
        float part = s.radius*s.radius/(wide*wide);
        color = mix(color,s.light*beamShare(s,-dir)/(PI*s.radius*s.radius),part);
        nearest = depth = along;
    }
    return color;
}
