// What a small white lamp does from a few remembered places. One state holds
// the bounce light every patch receives from a lamp at one position, for a
// lamp whose radiance times squared radius is one. Light transport is linear, so the
// bounce light now is a weighted sum of states over all lamps.
// Entry: half RGB, 10 bits naming the patch, 6 bits counting visits.
layout(std430, binding=21) buffer LightPool { uvec2 remembered[]; };

const uint memoryJobs = 1024u, memoryStates = 6u, memoryRays = 64u;
struct MemoryLamp {
    vec4 strength;  // radiance times squared radius
    uvec4 slot;     // up to four states in the pool, or ~0
    vec4 weight;
};
struct MemoryJob {
    uint id, count;
    uint slot[memoryStates];
};
layout(std430, binding=22) buffer LightWork {
    uint memoryLamps, memoryPad;
    uint urgentBefore, refineBefore; // demand of the last frame
    uint urgent, refine, memoryQueued, memoryPad2;
    MemoryLamp memoryLamp[64];
    vec4 memoryPlace[128];           // where the state in each slot stands
    MemoryJob memoryJob[memoryJobs];
    vec4 memoryLight[patches];
};

bool lightMemory() { return (pc.fieldFlags & 131072u) != 0u; }

// Names the patch in a slot. A reused slot must not keep the light of another patch.
uint patchName(Anchor a) {
    ivec3 c = ivec3(floor(a.point/patchSize)), n = ivec3(round(a.normal*2.));
    return pcgHash(uint(c.x)*73856093u ^ uint(c.y)*19349663u ^ uint(c.z)*83492791u ^
                   pcgHash(a.surface ^ uint(n.x+2+8*(n.y+2)+64*(n.z+2)))) & 1023u;
}

uint visits(uvec2 entry, uint name) { return ((entry.y >> 16) & 1023u) == name ? entry.y >> 26 : 0u; }

// Blend the states around every lamp into each patch in use, and queue the
// patches for which some state has no light yet, or only a rough value.
void recallLight(uint id) {
    if (id >= patches) return;
    Anchor a = gi.anchors[id];
    uint unseen = pc.fieldFrame+1u - gi.samples[id].epoch;
    if (a.surface == 0u || unseen > 60u) return;
    uint name = patchName(a);
    vec3 sum = vec3(0.);
    uint wanted[memoryStates], count = 0u;
    bool blank = false;
    for (uint l=0u; l<memoryLamps; ++l) {
        MemoryLamp lamp = memoryLamp[l];
        vec3 part = vec3(0.);
        float known = 0.;
        for (int j=0; j<4; ++j) {
            uint slot = lamp.slot[j];
            if (slot == 0xffffffffu) continue;
            uvec2 entry = remembered[slot*patches+id];
            uint n = visits(entry,name);
            if (n != 0u) {
                part += lamp.weight[j]*vec3(unpackHalf2x16(entry.x),unpackHalf2x16(entry.y & 0xffffu).x);
                known += lamp.weight[j];
            }
            if (n >= 4u || count == memoryStates) continue;
            bool listed = false;
            for (uint k=0u; k<count; ++k) listed = listed || wanted[k] == slot;
            if (!listed) wanted[count++] = slot;
            blank = blank || (n == 0u && lamp.weight[j] > 0.);
        }
        if (known > 1e-3) sum += lamp.strength.rgb*part/known;
    }
    memoryLight[id] = vec4(sum,1.);
    if (count == 0u || unseen > 4u) return;
    // Share a full queue fairly by the demand of the last frame.
    float chance = float(pcgHash(id ^ pcgHash(pc.fieldFrame)) >> 8)/16777216.;
    float room = float(memoryJobs);
    if (blank) {
        atomicAdd(urgent,1u);
        if (chance*float(urgentBefore) > room) return;
    } else {
        atomicAdd(refine,1u);
        if (chance*float(refineBefore) > max(0.,room-float(urgentBefore))) return;
    }
    uint job = atomicAdd(memoryQueued,1u);
    if (job < memoryJobs) memoryJob[job] = MemoryJob(id,count,wanted);
}
