// The lamps of a landscape. Each has a fixed amount of light and fades with the
// square of the distance, without an end. What a lamp adds to the light that a
// place has already decides how often a ray tests its shadow. The results
// share the table of cached sun rays.
//
// Lamps close together are merged into one with the light of all, and those
// again, as splats are. Light from a source is how bright it looks times how
// much of the view it fills, so a group opens where it fills enough of the
// view for its parts to matter. The list holds the tree from the top down, and
// each entry tells where the next one beside it stands.
struct Lamp {
    vec3 at;
    float radius;
    vec3 light;  // over the square of the distance, averaged over all directions
    float focus; // of the beam, 0 for all around
    vec3 aim;
    uint own;    // tells its cached rays apart
    float reach; // from the middle to the furthest lamp of a group, 0 for a single one
    uint next;
    uint kind;   // 1 for lit ground, 2 for a glowing shape, and from 4 up the frame when it moved, plus 1
    float peak;  // of the beam, against the mean over all directions
};
layout(std430, binding=33) readonly buffer Lamps {
    uint lampTotal, lampPad[3];
    Lamp landLamp[];
};
bool lampLit() { return lampTotal > 0u; }
bool soft(Lamp s) { return (s.kind & 1u) != 0u; }
// In this frame or just before. Its light cannot be averaged with the past, see
// bodyMoves.
bool movesNow(Lamp s) { return (s.kind >> 2) != 0u && pc.fieldFrame+1u-(s.kind >> 2) < 3u; }
uint lampKey = 0u;       // of the splat or the surface that is lit, 0 for none
bool lampSplat = false;
float lampFootprint = 1.; // pixels that this splat covers, at most 1

// A beam is a Gaussian on the sphere of directions. Its mean is 1, so focus
// moves light and makes none. A little spills to all sides.
float beamShare(Lamp s, vec3 from) {
    // Lit ground shines with the cosine. In a group focus is the share of that.
    if (soft(s)) return 1.-s.focus+4.*s.focus*max(0.,dot(s.aim,from));
    if (s.focus <= 0.) return 1.;
    float lobe = 2.*s.focus/(1.-exp(-2.*s.focus))*exp(s.focus*(dot(s.aim,from)-1.));
    return .98*lobe+.02;
}

vec3 towardLamp(Lamp s, vec3 p) {
    // Lit ground lies flat, a little higher so that small bumps do not hide it.
    if (soft(s)) p = s.at-s.aim;
    vec3 d = normalize(s.at-p), u = normalize(abs(d.x) < .9 ? cross(d,vec3(1.,0.,0.)) : cross(d,vec3(0.,1.,0.)));
    float angle = 6.2831853*rand(), off = s.radius*sqrt(rand());
    return s.at+off*(cos(angle)*u+sin(angle)*cross(d,u))+(soft(s) ? .5+.03*s.radius : 0.)*s.aim;
}
bool lampBlocked(vec3 p, uint i) {
    Lamp s = landLamp[i];
    vec3 to = towardLamp(s,p)-p;
    float far = length(to);
    to /= far;
    float past = 2.*EPSILON+1.e-6*(length(p)+length(p-pc.camPos));
    // A ray ends before the lamp, and on lit ground just above it.
    float end = (soft(s) ? min(s.radius,1.) : s.radius)+2.*past;
    return far > end && inShadowAreaLight(p+past*to,to,far-end,true);
}

// The part of the lamp that a place sees, from its rays so far. worth is the
// light of the lamp in steps that an eye can tell apart here. It also decides
// how large a piece of the world shares a result: a lamp that matters has
// shadows as fine as a pixel, and a faint one needs few rays, which come
// soon and outlast a look elsewhere. No edge is finer than the half shadow
// that the size of the lamp draws behind something a little away.
float lampSeen(vec3 p, vec3 n, uint i, float worth, float far) {
    Lamp s = landLamp[i];
    vec3 which = vec3(uintBitsToFloat(s.own & 0x3fffffffu),1.,0.);
    float pixel = length(p-pc.camPos)*cam.prevCamPos.w/float(pc.height), wide = 1.5*pixel*clamp(sqrt(16./worth),1.,8.);
    wide = max(max(1.e-3,wide),min(8.,(soft(s) ? 2. : .5)*s.radius/far));
    int level = int(ceil(log2(wide)));
    uint tag, broadTag = 0u, broadSlot = noSlot, slot, moved = s.kind >> 2;
    uvec2 rays, broad = uvec2(0u);
    bool own = lampSplat && worth > 4.; // a splat close to a lamp has its own
    if (own) {
        slot = sunSlot(lampKey,which,moved,tag,rays);
        broadSlot = sunSlot(placeKey(p),which,moved,broadTag,broad);
    }
    else {
        // Splats of a tree share what a piece of it sees, on all its sides.
        uint surface = lampSplat ? 1u : lampKey;
        if (lampSplat) { level = max(level,0); n = vec3(1.); }
        slot = sunSlot(cellKey(p,n,surface,level),which,moved,tag,rays);
        if (worth > 1.) broadSlot = sunSlot(cellKey(p,n,surface,level+2),which,moved,broadTag,broad);
    }
    // One ray soon, more over the next frames, and then one now and again. All
    // pixels of a cell together queue about two in a frame.
    float often = rays.x == 0u ? 1. : rays.x < 12u ? (moves(moved) ? .5 : .25) : 1./64.;
    float share = own ? lampFootprint : min(1.,2.*pixel*pixel/exp2(2.*float(level)));
    float dice = float(pcgHash(tag ^ pcgHash(pc.fieldFrame ^ i*0x9e3779b9u ^ pcgHash(floatBitsToUint(p.x) ^ floatBitsToUint(p.z)))))/4294967296.;
    if (dice < often*min(1.,worth)*share) {
        uint k = atomicAdd(sunAsked,1u);
        if (k < sunBudget) sunRequest[k] = SunRequest(float[](p.x,p.y,p.z),slot,tag,i+1u,broadSlot,broadTag);
    }
    // Until there are rays, take half, or the share of the wide cell.
    float guess = broad.x > 0u ? float(broad.y)/float(broad.x) : .5, lean = max(0.,3.-.4*float(rays.x));
    float past = bodyShare(p,normalize(s.at-p),max(0.,length(s.at-p)-s.radius-.01),.7*s.radius/max(1.e-3,length(s.at-p)));
    return past*(float(rays.y)+lean*guess)/(float(rays.x)+lean);
}

// About how much light all lamps bring to a place, from a few groups.
float lampRough(vec3 p) {
    float sum = 0.;
    for (uint i=0u; i<lampTotal; ) {
        Lamp s = landLamp[i];
        vec3 d = s.at-p;
        float middle = length(d);
        if (s.reach > .8*middle) { ++i; continue; }
        i = s.next;
        sum += dot(s.light,vec3(.2126,.7152,.0722))*beamShare(s,-d/max(1.e-3,middle))/max(s.radius*s.radius,middle*middle);
    }
    return .5*sum; // it comes from all sides
}

vec3 lampLight(vec3 p, vec3 n) {
    vec3 sum = vec3(0.);
    if (lampTotal == 0u) return sum;
    const vec3 eye = vec3(.2126,.7152,.0722);
    float open = standColor[0].w > 0. ? standColor[0].w : 1.;
    float stepHere = max(.02*(dot(landscapeLight(p,n),eye)+lampRough(p)),.002/open);
    for (uint i=0u; i<lampTotal; ) {
        Lamp s = landLamp[i];
        vec3 d = s.at-p;
        float middle = length(d);
        if (s.reach > 0.) {
            // How wrong one lamp in the middle can be, in steps that show.
            // Among its lamps, one may be right here.
            float near = max(middle-s.reach,2.), wide = s.reach/max(middle,s.reach);
            if (dot(s.light,eye)*s.peak/(near*near)*wide*wide > stepHere) { ++i; continue; }
        }
        uint k = i;
        i = s.next;
        float far = max(middle,s.radius);
        d /= max(1.e-3,middle);
        // Leaves pass some of it on, yellow-green as for the sun.
        vec3 lit = vec3(litShare(n,d))+throughLeaf*litShare(n,-d)*vec3(1.15,1.1,.5);
        vec3 light = s.light*beamShare(s,-d)/(far*far)*lit;
        float worth = dot(light,eye)/stepHere;
        if (worth <= 0.) continue;
        if (bodies && worth > 1. && movesNow(s)) bodyMoves = true;
        sum += light*(worth < .25 ? .6 : lampSeen(p,n,k,worth,far));
    }
    return sum;
}

// The lamps themselves, as the camera sees them. One that is narrower than a
// pixel fills a part of it, and so does a whole town.
vec3 lampsInView(vec3 color, vec3 from, vec3 dir, inout float depth) {
    float nearest = depth > 0. ? depth : 1.e30;
    for (uint i=0u; i<lampTotal; ) {
        Lamp s = landLamp[i];
        if (soft(s)) { i = s.next; continue; } // lit ground shows by itself
        vec3 d = s.at-from;
        float along = dot(d,dir), off2 = dot(d,d)-along*along, pixel = .75*max(along,0.)*cam.prevCamPos.w/float(pc.height);
        float bound = s.reach > 0. ? s.reach+pixel : max(s.radius,pixel);
        bool past = along+s.reach <= 0. || along-s.reach > nearest || off2 > bound*bound;
        // So does a glowing shape, unless it is narrower than a pixel.
        bool shape = (s.kind & 2u) != 0u && s.radius > pixel;
        if (!past && (s.reach > pixel || shape && s.reach > 0.)) { ++i; continue; }
        i = s.next;
        float wide = max(max(s.radius,s.reach),pixel);
        if (past || shape || along <= 0. || along > nearest || off2 > wide*wide) continue;
        // Its light, spread over the disk that is drawn.
        vec3 seen = s.light*beamShare(s,-dir)/(PI*wide*wide);
        if (bodies && movesNow(s)) showBody(s.own);
        if (wide <= s.radius) { color = seen; nearest = depth = along; }
        else color += seen;
    }
    return color;
}

// Clouds from below. Nothing stands between that is worth a ray.
vec3 lampGlow(vec3 p) {
    const vec3 eye = vec3(.2126,.7152,.0722);
    float open = standColor[0].w > 0. ? standColor[0].w : 1., stepHere = .002/open;
    vec3 sum = vec3(0.);
    for (uint i=0u; i<lampTotal; ) {
        Lamp s = landLamp[i];
        vec3 d = s.at-p;
        float middle = length(d), near = max(middle-s.reach,20.), wide = s.reach/max(middle,s.reach);
        if (s.reach > 0. && dot(s.light,eye)*s.peak/(near*near)*wide*wide > stepHere) { ++i; continue; }
        i = s.next;
        sum += s.light*beamShare(s,-d/max(1.e-3,middle))/max(1.,middle*middle);
    }
    return sum;
}
