// Light and air of a landscape, a scene of many copies. The light patches are
// too small for it, so a map of the canopy tells how much sky a point sees.
layout(std430, binding=30) buffer Canopy {
    vec4 canopyPlace; // corner x and z, cell size, haze per unit of distance
    vec4 cloudPlace;  // corner of the map of clouds, its cell size, height of their base
    vec4 standColor[8]; // of distant forest, and in w the exposure, how far the wind took the clouds along x and z, the time, on a planet the sine of the height the sun had at first, and the place of the scene in its world, in meters below 4096
    vec4 eyeSet; // the exposure set by hand, as a factor, 1 where the exposure does not adapt and -1 where the middle counts most, 1 when the map of clouds holds all there are, and for sheets above the cumulus 1, plus the row of their substance, plus 16 times that of the cumulus
    vec4 suspension[24]; // three for each of 8 substances, see clouds.glsl
    uvec4 bodyRange; // of bodies that fall: the first of their instances, how many, and in how many groups
    vec4 bodyBall[8]; // around each group: middle and radius
    uint bodyEnd[8];  // of each group in bodyOrder
    uint bodyOrder[128]; // which bodies, counted from the first
    vec4 bodyContact; // scene normal, offset from bodyBall[0].xyz, zero when unsupported
    float airThick, airSkyShare;
    uint groundless;
    float airRadius; // datum in metres, including vacuum terrain
    vec4 referenceSun;
    vec4 gasScatter; // per metre at the datum, w is scale height in metres or 0 for legacy air
    vec4 gasAbsorb;  // per metre at the datum
    vec4 referenceDay; // sky calibration for explicit gas
    vec2 groundThermal; // base and normal absorbed flux, W/m²
    uint coverMode; // WorldTree::Ground::Cover
    uint fineSupport; // fines: 0 absent, 1/2 authored land/ice, 3/4 streamed land/ice
    vec4 mixEast, mixNorth, mixFraction, mixOrigin; // w: half width, side, vec4 offset, distant detail gain
    vec4 fineEast, fineNorth, fineFraction, fineOrigin; // w holds half-width, diameter, share, unused
    vec4 canopy[];    // leaf area over a unit of ground, its mean height and spread, low leaf area, then the clouds, then the air
};
const int canopyCells = 512;
// Shadows of all plants, seen from the sun. Two numbers in a cell: the mean
// place along the light and its spread, then how much leaf the light crosses.
layout(std430, binding=32) readonly buffer Shade {
    vec4 shadePlace; // corner, cell size, 0 for none, 1 for all over, or how far from shadeMiddle it holds
    vec4 shadeSun;   // the sun of the maps, and where places along its light count from
    vec4 shadeMiddle; // centre XZ, independent low cover range, outer grid support
    vec4 cloudSun;    // cloud light direction, then centre Y of the outer shade grid
    uvec2 shade[];
};
#include "clouds.glsl"
#include "air.glsl"

const uint legacyCover = 0u, plantedCover = 1u;

// Leaf area above p.
float leafAbove(vec3 p) {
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
    return above;
}
// Area of low blades per square metre. Only the receiving ground loses
// diffuse sky light. Sun, lamps and the leaf litter use independent paths.
float bladeArea(vec3 p) {
    vec2 at = (p.xz-canopyPlace.xy)/canopyPlace.z-.5;
    ivec2 c = ivec2(floor(at));
    vec2 f = fract(at);
    float low = 0.;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        if (any(lessThan(q,ivec2(0))) || any(greaterThanEqual(q,ivec2(canopyCells)))) continue;
        vec2 w = mix(1.-f,f,vec2(o));
        low += w.x*w.y*canopy[q.y*canopyCells+q.x].w;
    }
    return low;
}
float lowSkyShare(vec3 p) {
    return mix(.35 + .65*exp(-.5*bladeArea(p)),1.,smoothstep(45.,120.,distance(p,pc.camPos)));
}
// Share of the sky's light that the leaves let through.
float skyShare(vec3 p) { return exp(-.5*leafAbove(p)); }
// A good guess at the share of the sun, whose light comes in at a slant.
float sunShare(vec3 p, vec3 sun) { return exp(-.5*leafAbove(p+sun*4.)/max(.15,sun.y)); }

// Falling bodies change the light around them in every frame, so no cached
// result includes them. Each pixel near them computes here how much of its
// light they block.
//
// The share of the sky that they leave open, with a sphere in place of each.
float bodySky(vec3 p, vec3 n) {
    float open = 1.;
    if (!bodies || (seenMeshes & bodyMeshes) == 0u) return open; // light that is stored
    for (uint k=0u, i=0u; k<bodyRange.z; i=bodyEnd[k++]) {
        if (distance(p,bodyBall[k].xyz) > bodyBall[k].w+3.) continue;
        for (; i<bodyEnd[k]; ++i) {
            MeshInstance inst = meshInstances[bodyRange.x+bodyOrder[i]];
            vec3 d = vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w)-p;
            float r = meshBounds[inst.meshId].high.y, far = dot(d,d);
            if (far >= 100.*r*r) continue;
            float taken = max(0.,dot(n,d))/sqrt(far)*min(1.,r*r/far);
            open *= 1.-taken;
            if (taken > .02 && (inst.flags & 64u) != 0u) bodyMoves = true;
        }
    }
    return open;
}
// Whether light from a source along dir, up to far, may meet a ball around at.
// The source looks as wide as the tangent off.
bool mayMeet(vec3 at, float radius, vec3 p, vec3 dir, float far, float off) {
    vec3 d = at-p;
    float along = dot(d,dir);
    return along > -radius && along < far+radius && length(d-along*dir) < radius+off*max(0.,along);
}
// The share of such light that they let through.
float bodyShare(vec3 p, vec3 dir, float far, float off) {
    if (!bodies || (seenMeshes & bodyMeshes) == 0u) return 1.;
    bool meets = false, moves = false;
    for (uint k=0u, i=0u; k<bodyRange.z && !moves; i=bodyEnd[k++]) {
        if (!mayMeet(bodyBall[k].xyz,bodyBall[k].w,p,dir,far,off)) continue;
        for (; i<bodyEnd[k] && !moves; ++i) {
            MeshInstance inst = meshInstances[bodyRange.x+bodyOrder[i]];
            if (!mayMeet(vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w),length(meshBounds[inst.meshId].high),p,dir,far,off)) continue;
            meets = true;
            moves = (inst.flags & 64u) != 0u;
        }
    }
    if (!meets) return 1.;
    // The place decides and not the rays, which would change from frame to
    // frame at the soft edge of a shadow.
    if (moves) bodyMoves = true;
    const int n = 4;
    uint all = meshMask, own = pcgHash(gl_GlobalInvocationID.x ^ pcgHash(gl_GlobalInvocationID.y ^ pcgHash(pc.fieldFrame)));
    float turn = 6.2831853*float(own & 65535u)/65536., shift = float(own >> 16)/65536., lit = 0., t;
    vec3 u = normalize(cross(dir,abs(dir.y) < .9 ? vec3(0.,1.,0.) : vec3(1.,0.,0.))), v = cross(dir,u), normal;
    uint mesh;
    p += dir*(2.*EPSILON+1.e-6*(length(p)+length(p-pc.camPos)));
    meshMask = bodyMeshes;
    for (int i=0; i<n; ++i) {
        float angle = turn+2.3999632*float(i), wide = off*sqrt((float(i)+shift)/float(n));
        if (!hitMeshes(Ray(p,normalize(dir+wide*(cos(angle)*u+sin(angle)*v))),EPSILON,far,t,normal,mesh)) ++lit;
    }
    meshMask = all;
    return lit/float(n);
}
bool ofBody(uint surface) { return (surface & 0x80000000u) != 0u && (meshInstances[surface & 0x7fffffffu].flags & 32u) != 0u; }
// The maps reach as far around the place where the camera was when they were
// made. All that stands or lies far off leaves them before that, slowly and by
// its distance from here, so neither their edge nor a new map shows. Trees have
// a function to go over to and start early. Ground has none, so it keeps the
// shadows of trees as long as the maps are sure to hold them.
float leftMaps(vec3 p, float from) {
    if (shadePlace.w <= 1.) return 0.;
    float away = length(p-pc.camPos);
    if (shadeMiddle.z > 0.) {
        // The map footprint is horizontal. Rising straight up keeps the
        // ground beneath the viewer inside it. Fade the outer cells and
        // the distant shadows independently.
        float edge = distance(p.xz,shadeMiddle.xy)/shadePlace.w;
        return max(smoothstep(.5,.95,edge),smoothstep(.5,1.,away/shadeMiddle.z));
    }
    return smoothstep(from,.85,away/shadePlace.w);
}
float leftMaps(vec3 p) { return leftMaps(p,.72); }

// Blue from above, the ground's warm reflection from below, and the green
// light that leaves pass on to each other, which there are none of without air.
// ambient scales all of it.
vec2 crownOpen = vec2(0.); // for far trees the share of open sky, and how much it counts against the map
vec4 canopySample(vec3 p);
vec3 landscapeLight(vec3 p, vec3 n, bool terrainReceiver) {
    vec3 sunward, sun, over = vec3(0.,1.,0.), day = vec3(1.), night = vec3(0.);
    getSunLight(sunward,sun);
    if (standColor[4].w > 0.) {
        // Around a planet, up turns and the day ends. The light of the sky
        // follows the table of light that the air scatters.
        float mu = airMu(p,sunward);
        over = normalize(p+vec3(0.,airRadius,0.));
        day = airDayShare(mu);
        sun *= airGain(p,sunward);
        night = vec3(3.e-6,3.6e-6,5.e-6); // moon and stars
        sunward -= (dot(sunward,over)-mu)*over;
    }
    // A little outside its own twig, a leaf sees what lies in front of it.
    float left = crownOpen.y > 0. ? crownOpen.y : leftMaps(p);
    float distantOpen = crownOpen.y > 0. ? crownOpen.x : 1.;
    float open = (left < 1. ? mix(skyShare(p+2.*n),distantOpen,left) : distantOpen)*bodySky(p,n);
    if (terrainReceiver) {
        // The local sky grid ends with the last individual sketches.
        // A surface representing their tops cannot inherit that cut or
        // it reads as a dark rectangle in an otherwise continuous stand.
        float weight = canopyTransfer(p);
        if (weight > 0.) {
            float area = canopySample(p).w;
            float sky = mix(1.,.66,1.-exp(-.5*area));
            open = mix(open,sky*bodySky(p,n),weight);
        }
    }
    float up = .5+.5*dot(n,over), high = dot(sunward,over);
    vec3 sky = mix(vec3(.45,.55,.70),vec3(.75,1.,1.45),up);
    // The sky is brighter toward the sun, which gives form to trunks in shade.
    float toward = dot(n,normalize(sunward+(.3-high)*over));
    sky *= 1.+.5*toward*vec3(1.,.9,.7);
    vec3 ground = .30*max(0.,high)*sun*vec3(1.,.85,.5)*(1.-up);
    // The legacy fill uses one density hint. For a supplied spectrum a
    // transparent band must not inherit another band's scattered light.
    vec3 fill = gasScatter.w > 0. ? min(vec3(1.),gasScatter.rgb*gasScatter.w/(.0000331*8000.)) : vec3(airThick);
    return pc.skyAmbient*(day*sky*open + ground*open + .10*fill*sun*vec3(.8,1.,.45)*sqrt(open) + .04*day)+night;
}

vec3 landscapeLight(vec3 p, vec3 n) { return landscapeLight(p,n,false); }

// What comes from one direction where nothing stands in the way.
vec3 openSky(vec3 p, vec3 d) {
    vec3 sunward, sun, over = vec3(0.,1.,0.), day = vec3(1.), night = vec3(0.);
    getSunLight(sunward,sun);
    if (standColor[4].w > 0.) {
        float mu = airMu(p,sunward);
        over = normalize(p+vec3(0.,airRadius,0.));
        day = airDayShare(mu);
        night = vec3(3.e-6,3.6e-6,5.e-6);
        sunward -= (dot(sunward,over)-mu)*over;
    }
    vec3 sky = mix(vec3(.45,.55,.70),vec3(.75,1.,1.45),.5+.5*dot(d,over));
    sky *= 1.+.5*dot(d,normalize(sunward+(.3-dot(sunward,over))*over))*vec3(1.,.9,.7);
    return pc.skyAmbient*day*sky+night;
}

// Ground and plants, not the shapes and meshes that the scene brings itself.
bool ofLand(uint surface) {
    return surface < 2u || (surface >= 0x80000000u && (surface & 0x7fffffffu) >= ownMeshes);
}

#include "scatter_shadow.glsl"
const int shadeSide = 4096, wideShadeSide = 2048;

// The local sky and litter grid still use leftMaps. Direct light leaves
// only at the end of the outer grid when distant pages are available.
float leaveDirect(vec3 p, float from) {
    return shadeMiddle.w > 0. ? scatterExit(distance(p.xz,shadeMiddle.xy),shadeMiddle.w) : leftMaps(p,from);
}

float shadeAt(vec2 at, float place, bool wide) {
    int side = wide ? wideShadeSide : shadeSide;
    ivec2 c = ivec2(floor(at));
    if (any(lessThan(c,ivec2(0))) || any(greaterThanEqual(c,ivec2(side-1)))) return -1.;
    vec2 f = at-vec2(c);
    float share = 0.;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        uvec2 cell = shade[(wide ? shadeSide*shadeSide : 0) + q.y*side+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        share += w.x*w.y*scatterShare(cell.x,cell.y,place,wide);
    }
    return share;
}

// Share of the sun between the plants, -1 outside both maps.
float treeShade(vec3 p, vec3 sun) {
    float radius = distance(p.xz,shadeMiddle.xy);
    if (shadeMiddle.w > 0. ? radius > shadeMiddle.w : (shadePlace.w > 1. && radius > shadePlace.w)) return -1.;
    if (dot(sun,shadeSun.xyz) < .9994) return -1.;
    sun = shadeSun.xyz;
    vec3 u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    float weight = shadeMiddle.w <= 0. ? 0. : (shadePlace.w > 1. ? scatterBlend(radius,shadePlace.w) : 1.);
    float local = -1.;
    if (weight < 1. && shadePlace.w > 0.) {
        vec2 at = (vec2(dot(p,u),dot(p,v))-shadePlace.xy)/max(1.e-6,shadePlace.z)-.5;
        local = shadeAt(at,dot(p,sun)-shadeSun.w,false);
    }
    if (shadeMiddle.w <= 0. || (weight == 0. && local >= 0.)) return local;
    vec3 d = p-vec3(shadeMiddle.x,cloudSun.w,shadeMiddle.y);
    vec2 at = vec2(dot(d,u),dot(d,v))/32.+(.5*float(wideShadeSide)-.5);
    float outer = shadeAt(at,dot(d,sun),true);
    if (outer < 0.) return local;
    return local < 0. ? outer : mix(local,outer,weight);
}

// The sun is a disk. Rays to all parts of it give shadows a soft edge that
// widens with the distance to what casts them.
vec3 towardSun(vec3 sun) {
    float angle = 6.2831853*rand(), off = tan(pc.sunAngularRadius)*sqrt(rand());
    vec3 u = normalize(cross(sun,abs(sun.y) < .9 ? vec3(0.,1.,0.) : vec3(1.,0.,0.)));
    return normalize(sun+off*(cos(angle)*u+sin(angle)*cross(sun,u)));
}
bool lampBlocked(vec3 p, uint i); // lamps.glsl
bool sunBlockedAlong(vec3 p, vec3 dir) {
    vec3 normal;
    float t;
    uint mesh;
    int mat;
    p += dir*(2.*EPSILON+1.e-6*(length(p)+length(p-pc.camPos)));
    return hitCSG(p,dir,EPSILON,T_MAX,t,normal,mat) || hitMeshes(Ray(p,dir),EPSILON,T_MAX,t,normal,mesh);
}
bool sunBlocked(vec3 p, vec3 sun) { return sunBlockedAlong(p,towardSun(sun)); }

// The share of the sun's disk in view, from rays spread evenly over it.
float sunShareNow(vec3 p, vec3 sun) {
    const int n = 12;
    uint own = pcgHash(gl_GlobalInvocationID.x ^ pcgHash(gl_GlobalInvocationID.y ^ pcgHash(pc.fieldFrame)));
    float turn = 6.2831853*float(own & 65535u)/65536., shift = float(own >> 16)/65536., lit = 0.;
    vec3 u = normalize(cross(sun,abs(sun.y) < .9 ? vec3(0.,1.,0.) : vec3(1.,0.,0.))), v = cross(sun,u);
    for (int i=0; i<n; ++i) {
        float angle = turn+2.3999632*float(i), off = tan(pc.sunAngularRadius)*sqrt((float(i)+shift)/float(n));
        if (!sunBlockedAlong(p,normalize(sun+off*(cos(angle)*u+sin(angle)*v)))) ++lit;
    }
    return lit/float(n);
}

#include "lamp_rays.glsl"
// Where the rays for a key are stored, in one of four places. A new key takes
// one that has been out of use for a while, or else the one with the fewest
// rays. A word holds 20 bits of the key, the time of its last use in steps of
// 128 frames, how many rays there were and how many met nothing.
//
// moved is the frame in which a lamp last moved plus 1, or 0. late is how many
// steps of 128 frames ago trees came late, plus 1, or 0. Rays from before that
// count as 4 at most, so new ones soon outweigh them.
uint sunTime() { return pc.fieldFrame >> 7 & 15u; }
bool moves(uint moved) { return sinceMove(pc.fieldFrame,moved) < lampFollows; }
uint sunSlot(uint key, vec3 sun, uint late, uint moved, uint keep, out uint tag, out uvec2 rays) {
    key ^= floatBitsToUint(cam.prevCamUp.w);
    key = pcgHash(key ^ pcgHash(floatBitsToUint(sun.x) ^ pcgHash(floatBitsToUint(sun.y))));
    tag = pcgHash(key ^ 0x9e3779b9u) >> 12;
    uint first = key & (sunSlots-4u), best = first, most = 0u, now = sunTime();
    rays = uvec2(0u);
    for (uint slot=first; slot<first+4u; ++slot) {
        uint word = sunSeen[slot], age = now-(word >> 8) & 15u;
        if (word >> 12 == tag && (word & 0xf0u) != 0u) {
            rays = uvec2(word >> 4 & 15u,word & 15u);
            // Ground or trees came late, and rays from before went past them,
            // or a lamp has moved. Such rays count as `keep` at most, so new
            // ones soon outweigh them.
            bool old = (late != 0u && age+1u >= late) || (moved != 0u && (moves(moved) || age != 0u && age >= (pc.fieldFrame >> 7)-(moved-1u >> 7)));
            // Random rounding needs a new number in every frame, which rand()
            // does not give, or the same share would come out forever.
            if (old = old && rays.x > keep) rays = keepRays(rays,keep,pcgHash(tag ^ pcgHash(pc.fieldFrame)));
            if (age != 0u || old) sunSeen[slot] = tag << 12 | now << 8 | rays.x << 4 | rays.y;
            return slot;
        }
        uint idle = (age > 4u ? 32u : 16u)-(word >> 4 & 15u);
        if (idle > most) {
            most = idle;
            best = slot;
        }
    }
    return best;
}
uint sunSlot(uint key, vec3 light, uint moved, uint keep, out uint tag, out uvec2 rays) { return sunSlot(key,light,pc.fieldFlags >> 24 & 15u,moved,keep,tag,rays); }
uint sunSlot(uint key, vec3 sun, out uint tag, out uvec2 rays) { return sunSlot(key,sun,0u,4u,tag,rays); }
uint rayWord(uint tag, uvec2 rays) { return tag << 12 | sunTime() << 8 | rays.x << 4 | rays.y; }
void storeSun(uint slot, uint tag, uvec2 rays, bool blocked) { sunSeen[slot] = rayWord(tag,addRay(rays,!blocked,min(14u,uint(15.*rand())))); }
// The same for rays that were queued. Those of neighbors lie side by side in the
// queue and come at the same time, also for one wide cell. Each has to count, or
// a cell that keeps many old rays would fall behind. In each round one of them
// gets through, and what is left after eight is spare.
void countRay(uint slot, uint tag, bool blocked) {
    uint word = sunSeen[slot], dice = min(14u,uint(15.*rand()));
    for (int i=0; i<8; ++i) {
        uint was = atomicCompSwap(sunSeen[slot],word,rayWord(tag,addRay(word >> 12 == tag ? uvec2(word >> 4 & 15u,word & 15u) : uvec2(0u),!blocked,dice)));
        if (was == word) return;
        word = was;
    }
}

uint cellKey(vec3 p, vec3 n, uint surface, int level) {
    ivec3 cell = ivec3(floor(p/exp2(float(level))));
    uint face = uint(dot(vec3(greaterThan(n,vec3(0.))),vec3(1.,2.,4.)));
    return pcgHash(uint(cell.x) ^ pcgHash(uint(cell.y) ^ pcgHash(uint(cell.z) ^ pcgHash(surface ^ pcgHash(uint(level+64)*8u+face)))));
}
// A piece of space that depends on the distance alone. After a turn a tree may
// be drawn by other splats, and these start with the rays stored for their place.
uint placeKey(vec3 p) { return cellKey(p,vec3(1.),1u,int(ceil(log2(max(1.,6.*length(p-pc.camPos)*cam.prevCamPos.w/float(pc.height)))))); }

vec3 rayHue(uint rays, bool asks) { return rays == 0u ? showRamp[3] : asks ? vec3(1.) : showRamp[rays < 4u ? 2 : rays < 12u ? 1 : 0]; }

// The block classifier excludes authored shadows from the bare camera
// pass. In mixed blocks neither light map accounts for those occluders.
bool sceneCasters() {
    return hasLand && !bare && (ownMeshes > 0u || pc.numCSGRoots > 0u);
}

// Test only the missing component when blending between traced and mapped
// light. Tracing terrain or vegetation again would double their occlusion.
bool sceneBlocks(vec3 p, vec3 sun) {
    uint saved = meshMask;
    meshMask = authoredMeshes;
    bool blocked = sunBlockedAlong(p,sun);
    meshMask = saved;
    return blocked;
}

// Sample the visible side of a Gaussian. Keep the point used for
// immediate lighting fixed for a given splat and view.
vec3 levelPoint(PlacedLevel placed, vec3 toward) {
    vec3 any = normalize(vec3(rand(),rand(),rand())-.5+1e-4);
    vec3 reach = placed.cov*any/sqrt(max(1e-12,dot(any,placed.cov*any)));
    return placed.p+placed.spread*(reach*rand()*1.5+toward);
}

// The share of the sun for a splat: from its rays so far, or a guess. It is
// -1 for what is far away and outside the map.
float askSun(uint splat, vec3 p, vec3 sun, PlacedLevel placed, vec3 toward) {
    // From afar the map of shadows has to do, since it costs no ray. It lets more
    // light through than rays do, 9 to 28 % on two views of whole trees.
    float mapped = treeShade(p,sun);
    float away = length(p-pc.camPos);
    if (away > 250.) {
        if (show == showRays) showHue = showRamp[6];
        return mapped;
    }
    uint tag;
    uvec2 rays;
    uint slot = sunSlot(splat,sun,tag,rays), broadTag;
    uvec2 broad;
    uint broadSlot = sunSlot(placeKey(p),sun,broadTag,broad);
    // One ray at once, more over the next frames, and then one now and again,
    // since the piece that is lit depends on the side in view.
    uint chance = pcgHash(tag ^ pcgHash(pc.fieldFrame));
    bool asks = rays.x == 0u || (chance & (rays.x < 12u ? 7u : 127u)) == 0u;
    if (show == showRays) showHue = rayHue(rays.x,asks);
    if (asks) {
        uint n = atomicAdd(sunAsked,1u);
        if (n < sunBudget) {
            // Only queued rays accumulate samples. A fresh point for a
            // direct map lookup would flicker across shadow boundaries.
            uint saved = rngState;
            rngState = pcgHash(saved ^ pickedFrame);
            vec3 piece = levelPoint(placed,toward);
            rngState = saved;
            sunRequest[n] = SunRequest(float[](piece.x,piece.y,piece.z),slot,tag,0u,broadSlot,broadTag);
        }
    }
    float guess = mapped >= 0. ? mapped : sunShare(p,sun), lean = max(0.,2.-.5*float(rays.x));
    guess = mix(guess,float(broad.y)/float(max(1u,broad.x)),float(broad.x)/(float(broad.x)+2.));
    float traced = (float(rays.y)+lean*guess)/(float(rays.x)+lean);
    // The low cover map admits more light than a ray through the same
    // fragments. Approach its estimate before the last traced sample.
    if (shadeMiddle.z > 0. && mapped >= 0. && !sceneCasters())
        return mix(traced,mapped,smoothstep(190.,250.,away));
    return traced;
}

// The share of the sun for a surface that a camera ray met. A cell in the
// world, about as wide as a pixel, collects rays from frame to frame, so an
// edge stays where it is while the camera moves. Until it has enough of its
// own, it is blended with a cell two or four times as wide, which fills sooner.
float heldSun(vec3 p, vec3 n, vec3 sun, uint surface) {
    // From afar the map of shadows does without a ray. Closer by it is the
    // fallback until there are enough of them. It holds no roofs, so shapes
    // only use their rays.
    bool shape = hasLand && !ofLand(surface);
    float mapped = shape ? -1. : treeShade(p,sun), away = length(p-pc.camPos), far = mapped < 0. ? 0. : smoothstep(120.,280.,away);
    if (mapped >= 0.) mapped = mix(mapped,1.,leaveDirect(p,.72));
    // A canopy on terrain receives light at the crown, not through
    // its own full ground shadow. Keep the mapped shadow on openings.
    // Hills, clouds, authored blockers and moving bodies still apply.
    if (mapped >= 0. && (surface & 0x80000000u) != 0u &&
        (meshInstances[surface & 0x7fffffffu].flags & 8u) != 0u) {
        float transfer = canopyTransfer(p);
        if (transfer > 0.) {
            float area = canopySample(p).w;
            float high = max(.1,dot(sun,normalize(p+vec3(0.,airRadius,0.))));
            float lit = 1./(1.+.1*min(6.,area)/high);
            mapped = mix(mapped,lit,transfer*(1.-exp(-.8*area)));
        }
    }
    // The map holds no hills. Another tells where they surely shade or not,
    // and rays that meet ground alone find the edges. No tree casts a shadow
    // further away than the map reaches.
    bool land = canopy[hillStart].w > 0.; // it has such a map, and flagged ground
    if (show == showRays) showHue = showRamp[6];
    bool authored = sceneCasters();
    if (!land && far == 1. && !authored) return mapped;
    if (authored && far > 0. && far < 1. && sceneBlocks(p,sun)) mapped = 0.;
    bool bare = far == 1. || (land && !shape && mapped < 0. && away > 1000.);
    if (bare) {
        bool sure;
        float hills = hillShade(p,sure);
        mapped = mapped < 0. ? 1. : mapped;
        // A dark hillside can settle the answer. A sunlit one can still
        // sit under a roof, so keep accumulating disk samples below.
        if (sure && (!authored || hills == 0.)) return mapped*hills;
    }
    // Bare ground has about 4 rays for a place when its trees come late, all of
    // them lit, and at rest Ray stops drawing before new ones outweigh those. So
    // on ground and shapes the key also holds how often trees came late, and a
    // place starts again without them. Trees keep them, as splats do.
    uint times = uint(cam.camUp.w), late = 0u;
    // Told apart by where the instance stands. Its number may go to another.
    if ((surface & 0x80000000u) != 0u) {
        MeshInstance inst = meshInstances[surface & 0x7fffffffu];
        if ((inst.flags & 16u) != 0u) times = 0u, late = pc.fieldFlags >> 24 & 15u;
        surface = pcgHash(floatBitsToUint(inst.l2w0.w) ^ pcgHash(floatBitsToUint(inst.l2w2.w)));
    }
    if (bare) surface = pcgHash(~surface);
    float wide = max(1.e-3,1.5*away*cam.prevCamPos.w/float(pc.height));
    float size = log2(wide);
    int level = int(ceil(size)), broadLevel = level+2;
    // Except for shapes on a land, a change of level must not show as a ring
    // around a walker. Each coarse cell gives way to finer ones at a distance of
    // its own. When the camera comes closer, the wide cell has collected rays
    // before, as itself or as a fine one. When it moves away, the wide or the
    // fine one has.
    if (!shape) {
        uint own = cellKey(p,n,surface,int(ceil(size-.5))+1) >> 8;
        level = int(ceil(size+.35*(float(own)/16777216.-.5)));
        broadLevel = (level+2) & ~1;
    }
    uint tag, broadTag;
    uvec2 rays, broad;
    uint slot = sunSlot(cellKey(p,n,surface,level)+0x9e3779b9u*times,sun,late,0u,4u,tag,rays);
    uint broadSlot = sunSlot(cellKey(p,n,surface,broadLevel)+0x9e3779b9u*times,sun,late,0u,4u,broadTag,broad);
    uint chance = pcgHash((gl_WorkGroupID.x ^ gl_WorkGroupID.y*4099u) ^ pcgHash(pc.fieldFrame));
    // Where the wide cell knows enough, the rest can come a little later.
    bool sends = (chance & (rays.x >= 12u ? 63u : rays.x >= 4u ? 7u : broad.x >= 8u ? 3u : 0u)) == 0u;
    if (show == showRays) showHue = rayHue(rays.x,sends);
    if (sends) {
        rngState = pcgHash(rngState ^ pcgHash(tag ^ pcgHash(pc.fieldFrame)));
        uint all = meshMask;
        if (bare) meshMask = 8u | authoredMeshes;
        // Few rays spread over the disk of the sun miss a thin part at its rim, and
        // the cell would count as dark, or lit, for certain. So on a shape three of
        // four rays go around the rim in turn. The fourth finds what covers only the
        // middle, and is more often near it than an even spread would be. The first
        // four, whose share is shown as it is, do spread evenly.
        uint turn = rays.x < 12u ? rays.x : pc.fieldFrame & 1023u;
        vec3 to = towardSun(sun);
        if (shape && broad.x >= 4u) {
            bool inner = (turn & 3u) == 1u;
            float angle = 6.2831853*(inner ? rand() : float(tag & 1023u)/1024.+.381966*float(turn)), off = tan(pc.sunAngularRadius)*(inner ? rand() : .97);
            vec3 u = normalize(cross(sun,abs(sun.y) < .9 ? vec3(0.,1.,0.) : vec3(1.,0.,0.)));
            to = normalize(sun+off*(cos(angle)*u+sin(angle)*cross(sun,u)));
        }
        bool blocked = sunBlockedAlong(p,to);
        meshMask = all;
        storeSun(slot,tag,rays,blocked);
        storeSun(broadSlot,broadTag,broad,blocked);
        rays += uvec2(1u,blocked ? 0u : 1u);
        broad += uvec2(1u,blocked ? 0u : 1u);
    }
    // On a smooth wall the few rays of a cell would show as grain, and so would
    // a result that belongs to another key. Where they are not all alike, look.
    if (shape && broad.x >= 4u && !(rays.y == rays.x && broad.y == broad.x) && !(rays.y == 0u && broad.y == 0u)) return sunShareNow(p,sun);
    // The wide cell counts as four rays at first and not at all in the end.
    float lean = max(0.,4.-.4*float(rays.x));
    float guess = float(broad.y)/float(max(1u,broad.x));
    // The map is coarse. It gives way to the wide cell in the same manner, or a
    // new fine cell would start with a share of it and stand out.
    float coarse = max(0.,4.-.35*float(broad.x));
    if (mapped >= 0. || bare) guess = mix(guess,(bare ? 1. : mapped)*hillShade(p),coarse/(coarse+float(broad.x)));
    float seen = (float(rays.y)+lean*guess)/(float(rays.x)+lean);
    return bare ? mapped*seen : far > 0. ? mix(seen,mapped*hillShade(p),far) : seen;
}

#ifdef BODY_PASS
float seaLevelDepth = 0.; // keep the original triangle point for the underlay
#endif

// With the shadows of bodies that fall. Light on one of them is new in every
// frame, since it turns.
float cellSun(vec3 p, vec3 n, vec3 sun, uint surface) {
    if (!bodies || bodyRange.z == 0u) return heldSun(p,n,sun,surface);
    if (ofBody(surface)) {
#ifdef BODY_PASS
        // A hull exposed in a trough is below the opaque mean triangles.
        // Only the hull itself can shadow it on this open, unoccupied sea.
        uint saved = meshMask;
        if (bodyContact.y > 0.) meshMask = bodyMeshes;
        float lit = sunShareNow(p,sun);
        meshMask = saved;
        return lit;
#else
        return sunShareNow(p,sun);
#endif
    }
    float share = bodyShare(p,sun,T_MAX,tan(pc.sunAngularRadius));
#ifdef BODY_PASS
    // On this continuous sea the only local occluder is the hull.
    // Lighting the displaced patch through its mean triangles would
    // put the entire trough in shadow.
    if (seaLevelDepth > 0.) return share;
#endif
    if (share == 0.) return 0.;
    uint all = meshMask;
    meshMask = heldMeshes;
    share *= heldSun(p,n,sun,surface);
    meshMask = all;
    return share;
}

// Pass 31 sends the rays, pass 32 sizes it.
//
// It also goes through a part of the table in every frame, all of it in 128,
// and drops what nobody used for 14 steps of time. The 4 bits would start
// over, and an old result would count as a new one.
void sizeSun(uint i) {
    if (i != 0u) {
        uint slot = (pc.fieldFrame & 127u)*(sunSlots/128u)+i-1u, word = i <= sunSlots/128u ? sunSeen[slot] : 0u;
        if (word != 0u && (sunTime()-(word >> 8) & 15u) >= 14u) sunSeen[slot] = 0u;
        return;
    }
    sunGroups = (min(sunAsked,sunBudget)+255u)/256u;
    sunY = sunZ = 1u;
}
void sendSun(uint i) {
    if (i >= min(sunAsked,sunBudget)) return;
    SunRequest a = sunRequest[i];
    vec3 sun, color, p = vec3(a.at[0],a.at[1],a.at[2]);
    getSunLight(sun,color);
    meshMask = heldMeshes;
    rngState = pcgHash(a.tag ^ pcgHash(pc.fieldFrame ^ a.slot));
    bool blocked = a.lamp == 0u ? sunBlocked(p,sun) : lampBlocked(p,a.lamp-1u);
    countRay(a.slot,a.tag,blocked);
    if (a.broadSlot != noSlot) countRay(a.broadSlot,a.broadTag,blocked);
}

float groundNoise(vec2 p) {
    ivec2 c = ivec2(floor(p));
    vec2 f = p-vec2(c);
    f = f*f*(3.-2.*f);
    vec4 v;
    for (int k=0; k<4; ++k) v[k] = float(pcgHash(uint(c.x+(k & 1)) ^ pcgHash(uint(c.y+(k >> 1)))) >> 8)/16777216.;
    return mix(mix(v.x,v.y,f.x),mix(v.z,v.w,f.x),f.y);
}
// Smooth noise in space, fixed to the world, so it neither smears on a steep
// slope nor changes when the scene moves. at is below 4096 m or a little
// outside, and size is a power of 2, so that both sides of that border agree.
// Gives the slope, per cell, and the value.
vec4 worldNoise(vec3 at, float size, uint own) {
    vec3 p = at/size, base = floor(p), f = p-base;
    uvec3 c = uvec3(ivec3(base)) & uint(4096./size)-1u;
    uvec3 d = c+1u & uint(4096./size)-1u;
    vec3 u = f*f*(3.-2.*f), du = 6.*f*(1.-f);
    float v[8];
    uvec2 z = uvec2(pcgHash(c.z+own),pcgHash(d.z+own));
    for (int k=0; k<4; ++k) {
        uint column = pcgHash(((k & 1) == 0 ? c.y : d.y) ^ z[k >> 1]);
        v[2*k] = float(pcgHash(c.x ^ column) >> 8)/16777216.;
        v[2*k+1] = float(pcgHash(d.x ^ column) >> 8)/16777216.;
    }
    vec4 along = vec4(v[1]-v[0],v[3]-v[2],v[5]-v[4],v[7]-v[6]), low = vec4(v[0],v[2],v[4],v[6])+u.x*along;
    vec2 up = low.yw-low.xz, flat_ = low.xz+u.y*up;
    vec2 side = mix(along.xz,along.yw,u.y);
    return vec4(du*vec3(mix(side.x,side.y,u.z),mix(up.x,up.y,u.z),flat_.y-flat_.x),mix(flat_.x,flat_.y,u.z));
}

// Rock breaks into blocks with flat faces: the nearest of a few points spread
// in space owns a place. Gives the way its face leans, and how far the next
// block is, in cells.
vec4 worldBlock(vec3 at, float size, uint own) {
    vec3 p = at/size, base = floor(p-.5);
    ivec3 c = ivec3(base);
    float least = 9., next = 9.;
    uint best = 0u;
    for (int k=0; k<8; ++k) {
        ivec3 o = ivec3(k & 1,k >> 1 & 1,k >> 2);
        uvec3 q = uvec3(c+o) & uint(4096./size)-1u;
        uint h = pcgHash(q.x ^ pcgHash(q.y ^ pcgHash(q.z+own)));
        vec3 d = base+vec3(o)+.1+.8*vec3(h & 1023u,h >> 10 & 1023u,h >> 20 & 1023u)/1023.-p;
        float far = dot(d,d);
        if (far < least) next = least, least = far, best = h;
        else next = min(next,far);
    }
    best = pcgHash(best);
    return vec4(vec3(best & 1023u,best >> 10 & 1023u,best >> 20 & 1023u)/511.5-1.,sqrt(next)-sqrt(least));
}

// Bare rock lies in layers. Hard ones stand out and keep their edge, soft ones
// crumble, cracks run through all of them, and each octave is drawn as far as
// a pixel can show it. rise collects the slope of the relief, in planet axes.
float rockTone(vec3 at, vec3 up, float height, float steep, float pixel, inout vec3 rise) {
    float tone = 0.;
    vec4 broad = worldNoise(at,64.,91u), mid = worldNoise(at,16.,92u);
    float bend = 26.*(broad.w-.5)+5.*(mid.w-.5);
    for (int k=0; k<3; ++k) {
        float thick = k == 0 ? 17. : k == 1 ? 4.3 : .9, shown = steep*(1.-smoothstep(.12,.5,pixel/thick));
        if (shown <= 0.) continue;
        float level = (height+bend)/thick, layer = floor(level), part = level-layer;
        uint own = pcgHash(uint(int(layer)) ^ uint(k)*0x9e3779b9u);
        float hard = float(own & 255u)/255., next = float(pcgHash(uint(int(layer)+1) ^ uint(k)*0x9e3779b9u) & 255u)/255.;
        float edge = smoothstep(.72,1.,part);
        tone += shown*(k == 0 ? .30 : k == 1 ? .34 : .22)*(mix(hard,next,edge)-.5);
        // Under a hard layer the soft one has worn back and lies in shade.
        float over = 4.*edge*(1.-edge)*(next-hard);
        tone -= shown*.35*max(0.,over);
        rise -= shown*(k == 0 ? .9 : .75)*over*up;
    }
    // worldNoise returns a derivative per cell. Relief with a height
    // proportional to the cell width therefore has a constant slope
    // weight. Share the slope variance among the six noise bands and four
    // independent block tilts. A noise component has RMS ~.33, a tilt ~.58.
    // At full resolution these weights give ~.09 RMS slope per axis.
    const float relief = .10, tilt = .04;
    rise += relief*(1.-smoothstep(1.5,6.,pixel))*(broad.xyz+mid.xyz);
    float size = 4.;
    for (int k=0; k<4; ++k, size *= .25) {
        float shown = 1.-smoothstep(.10,.4,pixel/size);
        if (shown <= 0.) break;
        // Blocks are worn round toward their joints, and not every joint is open.
        vec4 v = worldBlock(at+size*(.35*mid.xyz+broad.xyz),size,95u+uint(k)), rough = worldNoise(at,.5*size,99u+uint(k));
        // A footprint straddling a joint sees less of either face. Widen
        // the joint with that footprint while preserving its integrated tone.
        float joint = .05+.6*pixel/size;
        float open = (1.-smoothstep(0.,joint,v.w))*(.05/joint);
        float face = smoothstep(0.,.20+joint,v.w);
        rise += shown*(tilt*face*v.xyz + relief*rough.xyz);
        tone += shown*(.10*face*v.y+.45*(rough.w-.5)-.34*open*smoothstep(-.3,.6,v.x)*(k < 2 ? 1. : .6));
    }
    return tone;
}

// Material fractions are supplied independently of any visible instances.
// Rows run from south to north. The four samples straddle the local hit.
vec2 mixSample(uint i) {
    uint v = uint(canopy[uint(mixFraction.w) + i/4u][i%4u]);
    return vec2(v & 255u, v >> 8u)/255.;
}
vec2 surfaceFractions(vec2 uv) {
    uint side = uint(mixNorth.w);
    vec2 q = clamp(uv,0.,1.)*float(side-1u);
    uvec2 edge = min(uvec2(q),uvec2(side-2u));
    vec2 f = q-vec2(edge);
    uint i = edge.y*side+edge.x;
    return mix(mix(mixSample(i),mixSample(i+1u),f.x),
               mix(mixSample(i+side),mixSample(i+side+1u),f.x),f.y);
}

void soilSurface(vec3 at, vec3 up, float pixel, float amount, vec2 material,
                 inout vec3 color, inout vec3 rise) {
    vec4 earth = worldNoise(at,.25,152u);
    vec4 clod = worldNoise(at,.03125,153u);
    float resolved = 1.-smoothstep(.006,.020,pixel);
    float fleck = (clod.w-.5)*resolved;
    float fines = material.x, cover = material.y;
    float mat = smoothstep(.04,.88,cover + (.48*(earth.w-.5)+.55*fleck)*cover);
    vec3 soil = mix(vec3(.105,.063,.035),vec3(.265,.187,.108),earth.w);
    soil = mix(vec3(.239,.186,.133),soil,.3+.7*fines);
    vec3 turf = mix(vec3(.092,.083,.032),vec3(.144,.169,.047),earth.w);
    vec3 base = mix(soil,turf,mat)*(1.+.95*fleck);
    rise += amount*(.115*earth.xyz+.19*resolved*clod.xyz);

    // Use two overlapping scales of irregular fragments. Exposed earth
    // shows embedded grit, while thatch gathers among the blades.
    if (pixel < .012) {
        vec3 a = abs(up);
        bool horizontal = a.y >= max(a.x,a.z);
        vec2 plane = horizontal ? at.xz : a.x > a.z ? at.zy : at.xy;
        for (int k=0; k<2; ++k) {
            float rate = k == 0 ? 15. : 33.;
            vec2 q = mod(plane,4096.)*rate+float(k)*.37;
            uvec2 cell = uvec2(floor(q));
            uint h = pcgHash(cell.x ^ pcgHash(cell.y+173u+uint(k)));
            float angle = float(h >> 16 & 255u)*.02454369;
            vec2 axis = vec2(cos(angle),sin(angle));
            mat2 basis = mat2(axis,vec2(-axis.y,axis.x));
            vec2 offset = vec2(h & 255u,h >> 8 & 255u)/255.-.5;
            uint seed = pcgHash(h);
            if (float(seed & 255u)/255. > cover) {
                // Vary the footprint and darken the contact rim. The
                // normal follows the gradient of the flattened dome.
                float r = .065+.16*float(seed >> 8 & 255u)/255.;
                vec2 stretch = vec2(1.,1.+.75*float(h >> 28)/15.);
                vec2 v = (fract(q)-.5-(.8-2.*r)*offset)*basis*stretch;
                float edge = length(v)/r;
                float blur = min(.65,.55*pixel*rate/r);
                float weight = (1.-smoothstep(.6,2.,pixel*rate/r))*smoothstep(.18,.64,clod.w)*(1.-.76*fines);
                float stone = weight*(1.-smoothstep(.86-blur,1.+blur,edge));
                float rim = weight*(1.-smoothstep(.95,1.35+blur,edge));
                vec3 mineral = mix(vec3(.077,.054,.039),vec3(.37,.303,.215),float(seed >> 16)/65535.);
                base = mix(base*(1.-.39*rim),mineral*(1.12-.37*edge),stone);
                vec2 slope = basis*(v*stretch)*(-.74*stone/r);
                rise += amount*(horizontal ? vec3(slope.x,0.,slope.y) :
                    a.x > a.z ? vec3(0.,slope.y,slope.x) : vec3(slope,0.));
                continue;
            }
            // Integrate straw width over the pixel and fade below resolution.
            vec2 uv = abs((fract(q)-.5-.26*offset)*basis);
            float halfLength = .17+.15*float(h >> 24 & 15u)/15.;
            float width = .034, blur = min(.06,pixel*rate*.5);
            float stroke = (1.-smoothstep(halfLength-.05,halfLength,uv.x))*
                (1.-smoothstep(max(0.,width-blur),width+blur,uv.y))*width/max(width,blur);
            vec3 straw = mix(vec3(.145,.113,.05),vec3(.48,.334,.119),float(h >> 28)/15.);
            base = mix(base,straw,smoothstep(0.,.24,cover)*stroke*(1.-smoothstep(.003,.012,pixel)));
        }
    }
    color = mix(color,base,amount);
}

// The camera ray can still meet a lamp in front of the water.
float seaDepth = 0.;
float seaIce = 0.;
#ifdef BODY_PASS
// Near one free hull the ocean follows the same tangent plane as its
// buoyancy solver. Beyond the hull silhouette fade the displaced water
// depth out across one more projected radius. At grazing angles and far
// away the footprint no longer constrains the visible surface well.
vec2 waterContact(Ray ray) {
    if (bodyContact.y == 0.) return vec2(0.);
    vec3 d = bodyBall[0].xyz-ray.origin;
    float r = bodyBall[0].w, along = dot(d,ray.direction);
    if (along <= 0. || along > 64.*r) return vec2(0.);
    float across = length(d-along*ray.direction);
    if (across >= 2.*r) return vec2(0.);
    float down = -dot(bodyContact.xyz,ray.direction);
    if (down <= .2) return vec2(0.);
    float t = -(dot(d,bodyContact.xyz)+bodyContact.w)/down;
    if (t <= EPSILON) return vec2(0.);
    return vec2(t, (1.-smoothstep(r,2.*r,across)) * (1.-smoothstep(32.*r,64.*r,along)) * smoothstep(.2,.4,down));
}
#endif

// Streamed L0 vertices encode RG8 and an edge weight in a negative V.
// Interpolate these directly, independent of the colour noise below.
vec3 regionSample(float v) {
    uint bits = floatBitsToUint(v);
    return vec3(bits & 255u, (bits >> 8u) & 255u, (bits >> 16u) & 127u) / vec3(255.,255.,127.);
}

void applyGrain(vec4 detail, mat3 turn, float coverage, inout vec3 n, inout vec3 color) {
    vec3 slope = detail.xyz*turn;
    n = normalize(n-.20*coverage*(slope-dot(slope,n)*n));
    color *= 1.+.85*coverage*detail.w;
}

// A stream has no patch origin. Blend adjacent powers of two so the two
// grain bands remain periodic in the same world frame as the terrain.
// The field gives share in R and diameter in tenths of a millimetre in G.
vec4 regionGrain(vec3 at, float pixel, float diameter) {
    float octave = log2(diameter);
    float spacing = exp2(floor(octave)), f = fract(octave);
    float gain = inversesqrt((1.-f)*(1.-f)+f*f);
    vec4 detail = vec4(0.);
    for (int k=0; k<2; ++k) {
        float weight = 1.-smoothstep(.22,.82,pixel/diameter);
        if (weight > 0.) {
            vec4 a = worldNoise(at,spacing,331u+uint(k));
            vec4 b = worldNoise(at,spacing*2.,331u+uint(k));
            vec4 field = mix(a,b,f);
            field.w -= .5;
            detail += field*(gain*weight*(k == 0 ? 1. : .55));
        }
        diameter *= 8.;
        spacing *= 8.;
    }
    return detail;
}

// Keep grazing silhouettes. At steep incidence, hand unresolved
// crown area to the opaque terrain material, using the same footprint
// for the two passes. A missing or invalid map leaves the splats intact.
const int surfaceSide = 512, surfaceCells = surfaceSide*surfaceSide;
float canopyTransfer(vec3 p) {
    int extra = shade.length()-shadeSide*shadeSide-wideShadeSide*wideShadeSide;
    if (shadeMiddle.w <= 0. || (extra != surfaceCells && extra != surfaceCells+2*(1024*1024+32*32))) return 0.;
    float radius = min(8000.,shadeMiddle.w);
    float support = 1.-smoothstep(.71*radius,.97*radius,distance(p.xz,shadeMiddle.xy));
    vec3 d = pc.camPos-p;
    float away = max(.01,length(d));
    vec3 up = normalize(p+vec3(0.,airRadius,0.));
    float incidence = dot(up,d)/away;
    return support*smoothstep(.18,.67,incidence)*smoothstep(.38,.92,away*cam.prevCamPos.w/float(pc.height));
}

vec4 canopySample(vec3 p, out vec3 finish) {
    vec2 uv = p.xz/32.-floor(shadeMiddle.xy/32.)+float(surfaceSide/2)-.5;
    ivec2 cell = ivec2(floor(uv));
    vec2 f = fract(uv);
    vec4 a = vec4(0.);
    finish = vec3(0.);
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k&1,k>>1), q = clamp(cell+o,ivec2(0),ivec2(surfaceSide-1));
        uvec2 c = shade[shade.length()-surfaceCells+q.y*surfaceSide+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        vec4 rgb = unpackUnorm4x8(c.x);
        float weight = float(c.y&0x1ffffu)/1024.*w.x*w.y;
        a += vec4(rgb.rgb*rgb.rgb,1.)*weight;
        finish += vec3(rgb.a*rgb.a,vec2((c.y>>17)&127u,c.y>>24)/127.)*weight;
    }
    finish /= max(.0001,a.w);
    return vec4(a.rgb/max(.0001,a.w),a.w);
}
vec4 canopySample(vec3 p) {
    vec3 unused;
    return canopySample(p,unused);
}

// Alternate orientations to break up lattice lines. Near octaves need
// sub-metre precision, so use the tile-local position plus its wrapped
// origin. The integer matrix has orthogonal columns of length three
// and maps every 4096 m wrap to a whole number of periods. Long bands
// use the unwrapped planet direction and have no local tile repeat.
vec4 surfaceBand(vec3 point, float span, uint seed, float gain, bool local) {
    if (gain <= 0.) return vec4(0.);
    const mat3 axes = mat3(2.,2.,-1., 2.,-1.,2., 1.,-2.,-2.);
    bool rotate = (seed&1u)!=0u;
    vec3 q = rotate ? axes*point : point;
    float pitch = rotate ? 4.*span : span;
    vec4 band = local ? worldNoise(q,pitch,seed) : worldNoise(q/pitch,1.,seed);
    if (rotate) band.xyz = band.xyz*axes/3.;
    return gain*(band-vec4(0.,0.,0.,.5));
}

// The color of a piece of land. Corners carry the mean color around them and
// the size of a cell. Noise shifts the weights in between, so that borders look
// natural, and adds patches from the size of a tuft to that of a field, as far
// as a pixel can show them.
vec3 groundColor(vec3 p, uint instance, uint face, float away, bool first, inout vec3 n,
                 Material m, vec3 d, float width, inout vec2 finish, inout float finishShare) {
    MeshTriangle tri = meshTris[face];
    MeshInstance inst = meshInstances[instance];
    vec2 far = cornerWeights(instance,face,p);
    vec3 w = vec3(1.-far.x-far.y,far), color = vec3(0.);
    vec4 corner[3] = vec4[](meshVerts[tri.v0].nyzUV,meshVerts[tri.v1].nyzUV,meshVerts[tri.v2].nyzUV);
    bool streamed = corner[0].w < 0.;
    float cell = streamed ? 2.*airRadius/6371000. : corner[0].w;
    float all = 0., pixel = away*cam.prevCamPos.w/float(pc.height)/max(.15,abs(dot(n,normalize(p-pc.camPos))));
    // Tiles lie at whole meters of their world and along its axes.
    mat3 turn = mat3(inst.l2w0.xyz,inst.l2w1.xyz,inst.l2w2.xyz); // takes a direction of the scene to the world
    vec3 local = vec3(dot(inst.w2l0,vec4(p,1.)),dot(inst.w2l1,vec4(p,1.)),dot(inst.w2l2,vec4(p,1.)));
    vec3 at = local+mod(round(vec3(standColor[5].w,standColor[6].w,standColor[7].w)+turn*vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w)),4096.);
    // A sea is even. live_land.cpp marks its corners.
    bool sea = max(corner[0].z,max(corner[1].z,corner[2].z)) < .5;
    vec3 region = vec3(0.);
    if (streamed && first && away < 48.)
        region = clamp(w.x*regionSample(corner[0].w) + w.y*regionSample(corner[1].w) +
                       w.z*regionSample(corner[2].w), 0., 1.);
    vec3 up = standColor[4].w > 0. ? normalize(p+vec3(0.,airRadius,0.)) : vec3(0.,1.,0.);
    float mappedShare = 0.;
    vec3 mapped = vec3(0.), mappedNormal = n;
    // Project on the dominant body plane. Terrain vertex UVs carry region
    // data. The wrapped position preserves phase through camera rebases.
    if (!sea && first && hasImage(m) && pixel < .08 && away < 48.) {
        PictureUse maps = pictureUse[m.baseMap-1u];
        float share = (1.-smoothstep(.02,.08,pixel))*(1.-smoothstep(24.,48.,away));
        if (fineSupport < 3u) share *= 1.-region.y*region.z;
        if (maps.relief >= 0. && maps.color != 0u && share > 0.) {
            vec3 a = abs(turn*up);
            vec3 u = a.x > max(a.y,a.z) ? vec3(0,0,1) : vec3(1,0,0);
            vec3 v = a.y >= max(a.x,a.z) ? vec3(0,0,-1) : vec3(0,1,0);
            mapped = vec3(m.r,m.g,m.b);
            vec2 uv = vec2(dot(u,at),dot(v,at));
            vec2 response = projectedFinish(m,maps,uv,u*turn,v*turn,mappedNormal,d,width,mapped);
            finish = mix(vec2(1.),response,share);
            // In the interior there is no second ground recipe to evaluate.
            if (share >= 1.) {
                n = mappedNormal;
                return mapped;
            }
            mappedShare = share;
        }
    }
    float grain = worldNoise(at,ldexp(1.,min(10,int(round(log2(.3*cell))))),0u).w-.5;
    for (int k=0; k<3; ++k) {
        vec3 c = unpackUnorm4x8(floatBitsToUint(corner[k].z)).rgb;
        c *= c;
        // Bright ground gains where the noise is high, dark where it is low.
        float share = w[k]*max(.02,1.+3.*grain*(dot(c,vec3(1.))-.35));
        share *= share;
        color += share*c;
        all += share;
    }
    color /= max(1.e-6,all);
    if (streamed && first && away < 48.) {
        // Streamed soil belongs to the near material pass. Baking this
        // mean into every tile left bright borders across distant fields.
        // Follow the same support and range as the resolved clods below.
        if (!sea && fineSupport < 3u && region.z > 0.) {
            vec3 soil = mix(vec3(.239,.186,.133),vec3(.185,.125,.0715),.3+.7*region.x);
            vec3 mean = mix(soil,vec3(.118,.126,.0395),region.y);
            color = mix(color,mean,.65*region.z*(1.-smoothstep(24.,48.,away)));
        }
        float diameter = .0255*region.y;
        if (fineSupport == (sea ? 4u : 3u) && region.x*region.z > 0. && pixel < 8.*diameter) {
            float coverage = sqrt(region.x)*region.z*(1.-smoothstep(32.,48.,away));
            applyGrain(regionGrain(at,pixel,diameter),turn,coverage,n,color);
        }
    }
    if (first && fineSupport == (sea ? 2u : 1u) && away < 48.) {
        // Project onto a local square, but vary material in 3D on slopes.
        // Integer tile origins keep grain phase fixed across rebases.
        vec3 center = round(fineOrigin.xyz+turn*vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w));
        vec3 delta = center+local-fineFraction.xyz;
        float edge = max(abs(dot(delta,fineEast.xyz)),abs(dot(delta,fineNorth.xyz)));
        float radius = fineEast.w, size_ = fineNorth.w;
        if (edge < radius && dot(delta,delta) < max(1e4,16.*radius*radius) && pixel < 8.*size_) {
            // Variance scales with covered area. Apply its square root to amplitude.
            float coverage = sqrt(fineFraction.w)*(1.-smoothstep(.85*radius,radius,edge))*(1.-smoothstep(32.,48.,away));
            // A grain and a coarser band of grain clusters. Fade each to
            // its mean independently when the pixel covers the detail.
            // Crossing smooth displacements bend the otherwise visible
            // rows of the value-noise lattice. Stay in patch coordinates
            // so changing the camera never moves or reseeds the texture.
            const mat3 basis = mat3(2.,14.,-5., -10.,5.,10., 11.,2.,10.)/15.;
            vec3 point = basis*delta;
            vec4 detail = vec4(0.);
            for (int k=0; k<2; ++k) {
                float weight = 1.-smoothstep(.22,.82,pixel/size_);
                if (weight > 0.) {
                    vec3 q = point/size_;
                    vec3 a = .71*q.yzx+.43*q.zxy;
                    vec3 b = .37*q.yzx-.59*q.zxy;
                    vec4 field = worldNoise(q+.65*sin(a)+.42*sin(b),1.,331u+uint(k));
                    // Chain rule for the warped slope. Compensate for
                    // the extra slope variance before lighting the surface.
                    vec3 ga = field.xyz*(.65*cos(a)), gb = field.xyz*(.42*cos(b));
                    field.xyz = .86*(field.xyz+(.71*ga+.37*gb).zxy+(.43*ga-.59*gb).yzx);
                    field.w -= .5;
                    detail += field*(weight*(k == 0 ? 1. : .55));
                }
                size_ *= 8.;
            }
            detail.xyz = detail.xyz*basis;
            applyGrain(detail,turn,coverage,n,color);
        }
    }
    if (sea) {
        if (first) {
            seaDepth = away;
            // Interpolate the linear ice fraction separately from the
            // colour weights. A legacy liquid corner has tag 0x3e.
            uvec3 tag = floatBitsToUint(vec3(corner[0].z,corner[1].z,corner[2].z)) >> 24u;
            seaIce = clamp(dot(w, vec3(62.)-vec3(tag))/30., 0., 1.);
        }
        return color;
    }
    // A signed finish already includes the local parent, deposited
    // material and water response. Preserve it through LOD changes.
    uvec3 tags = floatBitsToUint(vec3(corner[0].z,corner[1].z,corner[2].z)) >> 24u;
    if (min(tags.x,min(tags.y,tags.z)) >= 64u) {
        vec3 base = vec3(0.);
        for (int i=0; i<3; ++i) {
            vec3 c = unpackUnorm4x8(floatBitsToUint(corner[i].z)).rgb;
            base += w[i]*c*c;
        }
        float rough = dot(w,vec3(tags-uvec3(64u)))/62.;
        if (first) {
            vec4 detail = surfaceBand(at,.125,933u,1.-smoothstep(.02,.09,pixel),true);
            detail += surfaceBand(at,.03125,937u,1.-smoothstep(.005,.022,pixel),true);
            // Filter joints, laminae and loose grains in body coordinates.
            // The signed mean survives when the footprint covers the relief.
            float broken = 1.-smoothstep(.75,.97,dot(n,up));
            float strength = rough*(.58+.65*broken);
            vec3 rise = vec3(0.);
            float tone = 0.;
            if (pixel < 8.)
                tone = rockTone(at,turn*up,airHeight(p),broken,pixel,rise);
            float tint = 0.;
            if (pixel < 16.) {
                vec4 mineral = worldNoise(at,32.,941u);
                tint = (mineral.w-.5)*(1.-smoothstep(4.,16.,pixel));
                tone += .55*tint;
            }
            vec3 slope = (strength*rise+.21*rough*detail.xyz)*turn;
            n = normalize(n-(slope-n*dot(slope,n)));
            base *= clamp(1.+strength*tone+.38*rough*detail.w
                          +rough*tint*vec3(.36,.04,-.34),.35,1.75);
            finish = vec2(rough,1.);
            finishShare = 1.;
        }
        return base;
    }
    float level = dot(n,up), gray = max(color.r,max(color.g,color.b));
    // Rock has little color of its own, and snow is much brighter.
    float rock = first ? (1.-smoothstep(.22,.34,(gray-min(color.r,min(color.g,color.b)))/gray))*(1.-smoothstep(.3,.45,gray)) : 0.;
    float size = .0625, sum = 0., tint = 0.;
    for (int k=0; k<5; ++k) {
        float shown = 1.-smoothstep(.15,.6,pixel/size);
        if (shown > 0.) {
            float v = shown*(worldNoise(at,size,uint(k)+1u).w-.5);
            sum += v*(k == 0 ? .8 : k == 1 ? .7 : .5)*(1.-.6*rock);
            tint += k > 2 || k == 0 ? v*(1.-.55*rock) : 0.;
        }
        size *= k == 2 ? 8. : 4.;
    }
    vec3 rise = vec3(0.);
    // Small bumps catch the light of a low sun.
    if (pixel < .25 && rock < 1.) rise = .10*(1.-smoothstep(.05,.25,pixel))*(1.-rock)*worldNoise(at,1.,7u).xyz;
    if (rock > 0. && pixel < 8.) {
        vec3 own = vec3(0.);
        float height = standColor[4].w > 0. ? airHeight(p) : p.y;
        sum += rock*rockTone(at,turn*up,height,1.-smoothstep(.75,.93,level),pixel,own);
        rise += rock*own;
    }
    // The legacy forest palette has to be read before any supplied
    // material changes the colour. Bare earth may use that same brown.
    float legacySoil = 1.-smoothstep(.02,.05,distance(color,vec3(.17,.13,.07)));
    float soilDetail = 0.;
    if (first && pixel < .05 && away < 48.) {
        float amount = fineSupport < 3u ? region.z : 0.;
        vec2 fractions = region.xy;
        // An authored patch takes precedence and feathers into streamed soil.
        if (mixNorth.w > 0.) {
            vec3 center = round(mixOrigin.xyz+turn*vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w));
            vec3 delta = center+local-mixFraction.xyz;
            vec2 pos = vec2(dot(delta,mixEast.xyz),dot(delta,mixNorth.xyz))/mixEast.w;
            float edge = max(abs(pos.x),abs(pos.y));
            if (edge < 1. && dot(delta,delta) < max(1e4,16.*mixEast.w*mixEast.w)) {
                float patchWeight = 1.-smoothstep(.9,1.,edge);
                amount = mix(amount,1.,patchWeight);
                fractions = mix(fractions,surfaceFractions(.5+.5*pos),patchWeight/max(amount,1.e-6));
            }
        }
        if (amount > 0.) {
            soilDetail = amount*(1.-smoothstep(.012,.05,pixel))*(1.-smoothstep(24.,48.,away));
            soilSurface(at,turn*up,pixel,soilDetail,fractions,color,rise);
        }
    }
    // Resolved grain on all solid ground, in the same wrapped world
    // frame. Each layer fades with its projected footprint. Combine the
    // slopes in planet axes before projecting onto the actual surface.
    if (first && pixel < .6/64.) {
        for (int k=0; k<(soilDetail > 0. ? 3 : 2); ++k) {
            float spacing = k == 0 ? 1./64. : k == 1 ? 1./128. : 1./256.;
            float shown = 1.-smoothstep(.15,.6,pixel/spacing);
            if (shown <= 0.) break;
            vec4 grit = worldNoise(at,spacing,117u+uint(k));
            sum += ((k < 2 ? .24 : 0.)+.51*soilDetail)*shown*(grit.w-.5);
            rise += ((k < 2 ? .045 : 0.)+.085*soilDetail)*shown*grit.xyz;
        }
    }
    if (rise != vec3(0.)) {
        rise = rise*turn; // back to the scene
        n = normalize(n-(rise-dot(rise,n)*n));
    }
    // Moss and fallen leaves on the soil of a forest.
    float soil = coverMode == legacyCover ? legacySoil*(1.-soilDetail) : 0.;
    // A supplied patch replaces the procedural forest cover. Reuse
    // projected crown area from the shadow map builder at walking range.
    if (coverMode == plantedCover) {
        if (first && pixel < .06) {
            soil = smoothstep(.04,.7,leafAbove(p))*(1.-smoothstep(.02,.06,pixel));
            color = mix(color,vec3(.17,.13,.07),.75*soil);
        }
    }
    if (soil > 0.) {
        float moss = smoothstep(.52,.75,worldNoise(at,2.,8u).w+.35*(worldNoise(at,.25,9u).w-.5));
        color = mix(color,vec3(.075,.105,.03),.75*soil*moss);
        float near = soil*(1.-smoothstep(.02,.06,pixel));
        for (int k=0; k<2 && near > 0.; ++k) {
            vec2 q = p.xz/(k == 0 ? .16 : .11)+17.*float(k);
            if (coverMode == plantedCover) {
                // Keep markings fixed across tile changes and camera rebases.
                // Both spacings divide the wrapped 4096 m world grid exactly.
                vec3 a = abs(turn*up);
                vec2 plane = a.y >= max(a.x,a.z) ? at.xz : a.x > a.z ? at.zy : at.xy;
                q = mod(plane,4096.)*(k == 0 ? 6. : 9.)+17.*float(k);
            }
            uint h = pcgHash(uint(int(floor(q.x))) ^ pcgHash(uint(int(floor(q.y)))+uint(k)));
            if ((h & 7u) > 3u) continue;
            float turn = float(h >> 3 & 255u)*.02454369, size_ = .22+.13*float(h >> 11 & 7u)/7.;
            vec2 d = fract(q)-.5-.25*(vec2(h >> 14 & 15u,h >> 18 & 15u)/15.-.5);
            d = vec2(cos(turn)*d.x+sin(turn)*d.y,cos(turn)*d.y-sin(turn)*d.x);
            float inside = 1.-smoothstep(.8,1.,(abs(d.x)+1.7*abs(d.y)+.6*d.x*d.x)/size_);
            vec3 leaf = mix(mix(vec3(.30,.17,.05),vec3(.42,.27,.05),float(h >> 22 & 15u)/15.),vec3(.13,.08,.04),float(h >> 26 & 15u)/15.);
            color = mix(color,leaf*(abs(d.y) < .02 ? 1.3 : 1.),near*inside);
        }
    }
    // A distant terrain finish can exist with no vegetation. Suppress
    // relief on flats and leave the measured mean and the ocean intact.
    float land = mixOrigin.w*smoothstep(2.,7.,pixel);
    float transfer = first ? canopyTransfer(p) : 0.;
    if (first && (land > 0. || transfer > 0.)) {
        vec3 body = (turn*up)*airRadius;
        if (land > 0.) {
            vec4 bands = vec4(0.);
            float span = 96.;
            for (int k=0; k<7; ++k) {
                float ratio = pixel/span;
                float weight = smoothstep(.018,.065,ratio)*(1.-smoothstep(.18,.65,ratio));
                bands += surfaceBand(body,span,701u+uint(k),weight,false);
                span *= 3.625;
            }
            float broken = smoothstep(.0001,.012,1.-level);
            float gain = land*(1.-.8*smoothstep(.4,.8,gray));
            vec3 slope = bands.xyz*turn;
            n = normalize(n-.21*gain*broken*(slope-dot(slope,n)*n));
            color *= 1.+gain*(.48+.52*broken)*bands.w*vec3(.52,.36,.23);
            finish = vec2(clamp(.86+.07*broken-.1*bands.w,.68,1.),1.-.15*gain*broken*max(0.,-bands.w));
            finishShare = gain;
        }
        if (transfer > 0.) {
            vec3 response;
            vec4 leaf = canopySample(p,response);
            float mask = transfer*(1.-exp(-.65*leaf.w));
            if (mask > 0.) {
                // Spectrum gains from the very same Gaussian hierarchy.
                // Fixed wavelengths never swim as the mixture changes.
                vec4 relief = vec4(0.);
                for (int k=0; k<4; ++k) {
                    float span = k==3 ? 32. : exp2(float(k+1));
                    float energy = k==0 ? .28+.75*response.z : k==1 ? .48+.70*response.y :
                                   k==2 ? .55+.29*response.y : .36;
                    float shown = 1.-smoothstep(.24,.90,pixel/span);
                    relief += surfaceBand(at,span,415u+uint(k),energy*shown,true);
                }
                vec3 slope = relief.xyz*turn;
                n = normalize(n-.36*mask*(slope-dot(slope,n)*n));
                color = mix(color,leaf.rgb*clamp(.96+.81*relief.w,.25,1.67),mask);
                // Keep the diffuse part when coverage is partial. The
                // environment already accounts for stand self-shadowing.
                float rough = clamp(sqrt(response.x)+.08*response.z-.12*relief.w,.58,1.);
                float ao = 1.-.24*clamp(-relief.w,0.,1.);
                finishShare = mix(finishShare,1.,mask);
                finish.x = mix(finish.x,rough,mask/finishShare);
                finish.y = mix(finish.y,ao,mask);
            }
        }
    }
    float calm = 1.-.8*smoothstep(.4,.8,color.g); // snow is even
    vec3 ground = color*exp(calm*sum)*(1.+calm*tint*vec3(.30,.05,-.25));
    if (mappedShare > 0.) {
        n = normalize(mix(n,mappedNormal,mappedShare));
        ground = mix(ground,mapped,mappedShare);
    }
    return ground;
}

// Up close a leaf is more than one flat color. Each has its own shade, broad
// ones a fold and veins, and sprays of a conifer show their needles. Leaves
// are quads from plants.py: foot, one side, tip and the other side, cut from
// foot to tip.
vec3 leafColor(vec3 p, vec3 color, uint instance, uint face, float away, inout vec3 n) {
    MeshInstance inst = meshInstances[instance];
    MeshTriangle tri = meshTris[face];
    bool other = ((face-meshBounds[inst.meshId].firstTriangle) & 1u) != 0u;
    uint own = pcgHash((face >> 1u) ^ pcgHash(floatBitsToUint(inst.l2w0.w)));
    float a = float(own & 1023u)/1023., b = float(own >> 10 & 1023u)/1023.;
    color *= exp(.75*(a-.5))*mix(vec3(1.),vec3(1.35,1.08,.65),b*b*b);
    vec3 foot = meshVerts[tri.v0].posNx.xyz, tip = meshVerts[other ? tri.v1 : tri.v2].posNx.xyz, edge = meshVerts[other ? tri.v2 : tri.v1].posNx.xyz;
    float size = length(tip-foot), pixel = away*cam.prevCamPos.w/float(pc.height);
    float shown = 1.-smoothstep(.03,.12,pixel/size);
    if (shown <= 0.) return color;
    vec2 w = cornerWeights(instance,face,p);
    float along = other ? w.x+.45*w.y : .45*w.x+w.y, across = other ? w.y : w.x; // 0 at the fold, 1 at the edge
    vec3 out_ = edge-mix(foot,tip,.45);
    float wide = length(out_);
    if (size > 3.6*wide) {
        // Needles lean toward the tip on both sides of a twig.
        float row = abs(fract(18.*along-3.*across)-.5)*2., gap = smoothstep(.35,.8,row)*smoothstep(.02,.15,across);
        color *= 1.-.75*shown*gap;
        color = mix(color,vec3(.12,.08,.05),shown*(1.-smoothstep(.03,.07,across)));
    } else {
        float vein = abs(fract(7.*along-2.2*across)-.5)*2.;
        color *= 1.+shown*(.45*(1.-smoothstep(.02,.07,across))+.22*smoothstep(.86,.97,vein)-.18*across*across);
        // The two halves fold up along the middle.
        vec3 side = normalize(vec3(dot(inst.l2w0.xyz,out_),dot(inst.l2w1.xyz,out_),dot(inst.l2w2.xyz,out_)));
        n = normalize(n-.45*shown*side*sign(dot(n,vec3(0.,1.,0.))+1.e-4));
    }
    return color;
}

// Bark up close: furrows along the trunk, or dark marks across a pale one.
vec3 barkColor(vec3 p, vec3 color, uint instance, float away, inout vec3 n) {
    float pixel = away*cam.prevCamPos.w/float(pc.height), shown = 1.-smoothstep(.02,.10,pixel);
    if (shown <= 0.) return color;
    MeshInstance inst = meshInstances[instance];
    vec4 at = vec4(p,1.);
    vec3 q = vec3(dot(inst.w2l0,at),dot(inst.w2l1,at),dot(inst.w2l2,at));
    float around = atan(q.z,q.x)*1.9098593; // 12 to a turn
    if (color.g > .45) {
        float mark = groundNoise(vec2(2.*around,14.*q.y)), scar = groundNoise(vec2(1.3*around+9.,3.5*q.y));
        return color*mix(1.,mix(1.,.18,max(smoothstep(.80,.90,mark),smoothstep(.88,.95,scar))),shown);
    }
    float bend = groundNoise(vec2(around,2.*q.y)), ridge = abs(groundNoise(vec2(3.*around+1.5*bend,3.2*q.y))-.5)*2.;
    float fine = groundNoise(vec2(9.*around,14.*q.y));
    float deep = 1.-smoothstep(.0,.35,ridge);
    // The walls of a furrow face sideways.
    vec3 across = normalize(cross(n,vec3(0.,1.,0.))+1.e-4);
    n = normalize(n+.5*shown*(groundNoise(vec2(3.*around+1.5*bend+.25,3.2*q.y))-groundNoise(vec2(3.*around+1.5*bend-.25,3.2*q.y)))*across);
    return color*mix(1.,(1.-.62*deep)*(.78+.5*fine),shown);
}
