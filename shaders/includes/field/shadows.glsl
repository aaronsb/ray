// Which lamps a small piece of surface sees. Cells cover about the same
// number of pixels at any distance and outlive the view. A pixel works out
// its own light and only asks here for shadows. Where a cell and its
// neighbors saw a lamp both ways, a shadow edge is near and the pixel traces.
const uint shadowCells = 262144u, shadowLamps = 32u;
struct ShadowCell {
    uint check;            // 0 for a free cell
    uint seen, measured;   // frames, 0 for never
    uint tests;            // rounds of rays since a lamp or a shape moved
    uint key[2];
    float at[3];
    uint normal;
    uint lit, dark;        // lamps seen and missed from this cell
    uint allLit, allDark;  // the same with the neighbors
    uint freshLit, freshDark; // from the last round of rays alone
};
layout(std430, binding=23) buffer ShadowCache {
    uint shadowGroups, shadowY, shadowZ, shadowCount;
    uint shadowFrame;
    float shadowPixels;    // smallest width of a cell on screen
    uint shadowRays;       // per lamp and frame for each cell
    uint lampsNear;        // lamps that moved a little at most since the last frame
    uint lampMoved[shadowLamps]; // frame since when each lamp stands where it is
    uint shadowList[shadowCells];
    ShadowCell shadowCell[];
};

bool shadowCaching() { return (pc.fieldFlags & 262144u) != 0u; }

uvec2 shadowKey(vec3 p, vec3 n) {
    float width = shadowPixels*length(p-pc.camPos)*cam.prevCamPos.w/float(pc.height);
    int level = clamp(int(ceil(log2(max(width,1e-6)))),-20,20);
    vec3 a = abs(n);
    uint axis = a.x > a.y && a.x > a.z ? 0u : a.y > a.z ? 1u : 2u;
    uint face = 2u*axis + uint(n[axis] < 0.);
    // Shift along the normal, so that a wall on a cell border stays in one.
    ivec3 c = ivec3(floor(p*exp2(-float(level)) + .25*n));
    return uvec2(uint(c.x) & 65535u | uint(c.y) << 16, uint(c.z) & 65535u | uint(level+32) << 16 | face << 22);
}

const uint noCell = 0xffffffffu;
// Pixels may add a cell. The passes that measure only look.
uint findShadowCell(uvec2 key, bool add) {
    uint home = pcgHash(key.x ^ pcgHash(key.y)), check = pcgHash(home ^ key.y) | 1u;
    for (uint i=0u; i<4u; ++i) {
        uint k = (home+i) & (shadowCells-1u);
        if (shadowCell[k].check == check) return k;
    }
    if (!add) return noCell;
    for (uint i=0u; i<4u; ++i) {
        uint k = (home+i) & (shadowCells-1u);
        uint old = atomicCompSwap(shadowCell[k].check,0u,check);
        if (old == 0u) shadowCell[k].key = uint[](key.x,key.y);
        if (old == 0u || old == check) return k;
    }
    return noCell;
}

// Emitters, then point lights without the sun.
uint shadowSources() { return pc.numEmissiveLights+pc.numLights-1u; }

// Lamps that have not moved since a frame, so that what was seen then holds.
uint steadyLamps(uint since) {
    uint mask = 0u;
    for (uint i=0u; i<min(shadowSources(),shadowLamps); ++i) mask |= uint(lampMoved[i] <= since) << i;
    return mask;
}

uint sightLit, sightDark; // lamps this point sees and misses, both for an edge

void recallSight(vec3 p, vec3 n) {
    sightLit = sightDark = 0u;
    uint k = findShadowCell(shadowKey(p,n),true);
    if (k == noCell) return;
    if (shadowCell[k].seen != shadowFrame) {
        shadowCell[k].seen = shadowFrame;
        shadowCell[k].at = float[](p.x,p.y,p.z);
        shadowCell[k].normal = packSnorm4x8(vec4(n,0.));
    }
    uint measured = shadowCell[k].measured;
    if (measured == 0u) return;
    uint mask = measured == shadowFrame ? 0xffffffffu : steadyLamps(measured);
    sightLit = shadowCell[k].allLit & mask;
    sightDark = shadowCell[k].allDark & mask;
}

// Pass 22 lists the cells the last frame used and frees forgotten ones.
void listShadowCell(uint k) {
    if (shadowCell[k].check == 0u) return;
    uint age = shadowFrame-shadowCell[k].seen;
    if (age > 1200u) {
        shadowCell[k] = ShadowCell(0u,0u,0u,0u,uint[](0u,0u),float[](0.,0.,0.),0u,0u,0u,0u,0u,0u,0u);
        return;
    }
    if (age > max(1u,pc.sliceCount)) return;
    // A moving lamp keeps the last round, whose edge was close by.
    uint steady = steadyLamps(shadowCell[k].measured);
    bool recent = shadowFrame-shadowCell[k].measured <= max(1u,pc.sliceCount) && shadowCell[k].measured != 0u;
    if (steady != steadyLamps(0xffffffffu)) shadowCell[k].tests = 0u;
    shadowCell[k].lit = shadowCell[k].lit & steady | (recent ? shadowCell[k].freshLit & lampsNear : 0u);
    shadowCell[k].dark = shadowCell[k].dark & steady | (recent ? shadowCell[k].freshDark & lampsNear : 0u);
    uint slot = atomicAdd(shadowCount,1u);
    shadowList[slot] = k;
    atomicMax(shadowGroups,slot/256u+1u);
}

// Pass 24 merges each cell in use with its neighbors.
void mergeShadowCell(uint slot) {
    if (slot >= shadowCount) return;
    uint k = shadowList[slot];
    uvec2 key = uvec2(shadowCell[k].key[0],shadowCell[k].key[1]);
    uint lit = 0u, dark = 0u;
    for (int i=0; i<27; ++i) {
        ivec3 d = ivec3(i%3,i/3%3,i/9)-1;
        uvec2 to = uvec2((key.x+uint(d.x)) & 65535u | ((key.x >> 16)+uint(d.y)) << 16,
                         (key.y+uint(d.z)) & 65535u | key.y & 0xffff0000u);
        uint other = i == 13 ? k : findShadowCell(to,false);
        // Only cells measured in this frame are up to date.
        if (other == noCell || shadowFrame-shadowCell[other].seen > max(1u,pc.sliceCount)) continue;
        lit |= shadowCell[other].lit;
        dark |= shadowCell[other].dark;
    }
    shadowCell[k].allLit = lit;
    shadowCell[k].allDark = dark;
    shadowCell[k].measured = shadowFrame;
}
