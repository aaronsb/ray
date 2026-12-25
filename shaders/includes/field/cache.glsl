const uint side = 32u;
const uint area = side*side;
const uint slots = 768u; // of each queue, as LightField::budget
// How many patches a frame measures, and how many share a workgroup. The room
// takes 256 rays for each, the general field 32, so eight fill a group.
#ifdef ROOM_FIELD
const uint budget = 192u, groupPatches = 1u;
#else
const uint budget = slots, groupPatches = 8u;
#endif
const uint patches = 262144u;
struct Gaussian {
    vec3 mean;
    uint batches;
    float meanSquare; // E[dot(L,L)]
    uint epoch;
    float error;
    // 0 refining, 1 below error threshold, 2 budget exhausted. Outside the
    // projection room the bits above hold the frame of the last measurement.
    uint status;
};
struct Anchor {
    vec3 point;
    uint surface;
    vec3 normal;
    float radius;
};
// Directional collectors for rough reflection. A separate queue keeps
// these view requests out of the diffuse field's refinement budget.
const uint glossBudget = 2048u;
const uint glossTiers = 3u;
struct Gloss {
    vec3 point;
    uint surface;
    vec3 normal;
    float roughness;
    vec3 incoming;
    uint batches;
    vec3 mean;
    uint pose;
};
// Pinhole paths. Keep the two branches separate so the lens can project
// dispersion in the current camera basis even after a view change.
const uint opticalBudget = 65536u;
struct Optical {
    vec3 point;
    uint surface;
    vec3 incoming;
    uint normal;
    uvec4 radiance; // half RGB transmission + RGB reflection, snorm exit
    uvec4 info;     // half XYZ angular shift + footprint, pose, frame
};
layout(std430, set=0, binding=13) buffer GI {
    uint jobs, groupsY, groupsZ, demand;
    uint counts[4];
    uint requests[4][slots];
#ifdef ROOM_FIELD
    uint stats[1024][8];
    float direct[5*256*256];
    uint flux[5*5*512*512];
    Gaussian samples[5*32*32];
    uvec2 cells[5*256*256];
    vec4 glossyPosition[336];
    vec4 glossyLight[336];
#else
    Gaussian samples[patches];
    Anchor anchors[patches];
    Anchor pending[patches];
    uint glossJobs;
    uint glossCounts[glossTiers];
    uint glossIds[glossTiers*glossBudget];
    uint glossEpoch[131072];
    Gloss gloss[131072];
    Gloss targets[glossTiers*glossBudget];
    uint glossPaths[131072][16];
    uint opticalCount, exactHits, gaussianHits, opticalTraces;
    uint opticalClaims[524288];
    uint opticalSlots[opticalBudget];
    Optical opticalPending[opticalBudget];
    Optical optics[524288];
#endif
} gi;

// Only lights moved. Keep the old measurements and let new ones replace them.
bool following() { return (pc.fieldFlags & 32768u) != 0u; }
// True for a patch last measured before the lights came to rest.
bool outdated(uint status) { return (status >> 2) < floatBitsToUint(cam.gridOrigin.w); }
bool debugField() { return (pc.fieldFlags & 1u) != 0u; }
bool showBounce() { return (pc.fieldFlags & 32u) != 0u; }
bool showFlux() { return (pc.fieldFlags & 2u) != 0u; }
void countWork(uint kind) {
#ifdef ROOM_FIELD
    if ((pc.fieldFlags&8u)!=0u && pc.fieldFrame < 1024u)
        atomicAdd(gi.stats[pc.fieldFrame][kind],1u);
#endif
}

// Angular motion in pixels, including camera translation and rotation.
// Only affects queue order. A valid settled diffuse measurement stays valid.
vec2 projected(vec3 p, vec3 eye, vec3 target, vec3 up) {
    vec3 f = normalize(target-eye);
    vec3 r = normalize(cross(f,up));
    vec3 d = p-eye;
    return vec2(dot(d,r),dot(d,cross(r,f))) * float(pc.height) /
           max(.001, dot(d,f)*cam.prevCamPos.w);
}

// 0 visible holes, 1 urgent refinement, 2 slow refinement, 3 secondary paths.
bool requestPatch(uint id, uint tier, vec3 p, float span) {
    uint epoch = pc.fieldFrame + 1u;
    if (atomicMax(gi.samples[id].epoch,epoch) >= epoch) return false;
    if (tier == 2u) {
#ifndef ROOM_FIELD
        // After the lights change, renew what has waited longest.
        uint status = gi.samples[id].status;
        if (outdated(status) && pc.fieldFrame-(status >> 2) >= 32u) tier = 1u;
        else {
#endif
        vec2 before = projected(p,cam.prevCamPos.xyz,cam.prevCamTarget.xyz,cam.prevCamUp.xyz);
        vec2 now = projected(p,pc.camPos,pc.camTarget,cam.camUp.xyz);
        float pixels = span * float(pc.height) / max(.001,length(p-pc.camPos)*cam.prevCamPos.w);
        float motion = min(1.,length(now-before)/8.);
        float uncertainty = gi.samples[id].error / (.006+.045*length(gi.samples[id].mean));
        float score = min(2.,pixels/8.) * min(2.,uncertainty) + motion;
#ifndef ROOM_FIELD
        if (projecting()) score /= 1. + abs(firstRadius)*.25;
#endif
        // Stagger refreshes across the surface. Never throttle first coverage.
        uint phase = epoch + pcgHash(id);
        uint period = score >= 1.4 ? 1u : score >= .65 ? 2u : 4u;
        if (phase % period != 0u) return false;
        if (period == 1u || (phase & 15u)==0u) tier = 1u;
#ifndef ROOM_FIELD
        }
#endif
    }
    uint slot = atomicAdd(gi.counts[tier],1u);
    if (slot < budget) gi.requests[tier][slot] = id;
    uint place = atomicAdd(gi.demand,1u);
    if (place < budget && place%groupPatches == 0u) atomicAdd(gi.jobs,1u);
    return slot < budget;
}


// The last group may have room for more patches than are left. They get id patches.
uint nextPatch(uint job, out uint tier) {
    tier = 0u;
    if (job >= min(gi.demand,budget)) return patches;
    while (tier < 3u && job >= gi.counts[tier]) {
        job -= gi.counts[tier];
        ++tier;
    }
    return gi.requests[tier][job];
}

// Reduce one independent batch for each patch of a workgroup. The sum of RGB variances
// estimates squared standard error. Keep the budget stop distinct.
shared vec4 terms[256];
void integratePatch(uint id, vec3 light, uint lanes, bool reset) {
    uint lane = gl_LocalInvocationIndex;
    terms[lane] = vec4(light,dot(light,light));
    barrier();
    for (uint jump=lanes/2u; jump>0u; jump>>=1u) {
        if (lane%lanes<jump) terms[lane] += terms[lane+jump];
        barrier();
    }
    if (lane%lanes==0u && id<patches) {
        Gaussian g=gi.samples[id];
        if (reset) {
            g.mean=vec3(0.);
            g.meanSquare=0.;
            g.batches=0u;
            g.status=0u;
        }
        // While a lamp moves, a patch blends in the same directions each time.
        // Its small fixed error disturbs less than noise that changes.
        if (following()) {
            g.batches=min(g.batches,3u);
            g.status=0u;
        }
#ifndef ROOM_FIELD
        else if (outdated(g.status)) {
            g.batches=0u;
            g.status=0u;
        }
        g.status &= 3u;
#endif
        g.batches++;
        float share=1./float(g.batches);
#ifndef ROOM_FIELD
        // Walls in a landscape pass light on to each other, and the first
        // measurements know little of it yet. Later ones count for more.
        if (hasLand) share=2./float(g.batches+1u);
#endif
        vec4 m=mix(vec4(g.mean,g.meanSquare),terms[lane]/float(lanes),share);
        g.mean=m.xyz;
        g.meanSquare=m.w;
        g.error=sqrt(max(0.,m.w-dot(m.xyz,m.xyz))/(float(g.batches*lanes)-1.));
        if(g.batches>=6u && g.error < .002+.025*length(g.mean)) g.status=1u;
        else if(g.batches>=32u) g.status=2u;
#ifndef ROOM_FIELD
        g.status|=pc.fieldFrame<<2;
#endif
        gi.samples[id]=g;
    }
}
