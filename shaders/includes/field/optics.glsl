// Each world cell owns eight possible anchors, including different viewing
// directions. Read only the last published table during a camera dispatch.
const uint noAnchor = 0xffffffffu;
uint opticalSlot = noAnchor;
Optical opticalTarget;
uint refreshPhase;

void publishOptical(uint job) {
    if (job < min(gi.opticalCount,opticalBudget))
        gi.optics[gi.opticalSlots[job]] = gi.opticalPending[job];
}

void stageOptical(vec3 color) {
    if (opticalSlot == noAnchor || any(isnan(color)) || any(isinf(color))) return;
    uint job = atomicAdd(gi.opticalCount,1u);
    if (job >= opticalBudget) return;
    vec3 front = clamp(color-transmitted,0.,65504.);
    vec3 through = clamp(transmitted,0.,65504.);
    opticalTarget.radiance = uvec4(packHalf2x16(through.rg),packHalf2x16(vec2(through.b,front.r)),
                                   packHalf2x16(front.gb),packSnorm4x8(vec4(exitDirection,0.)));
    opticalTarget.info.x = packHalf2x16(angularShift.xy);
    opticalTarget.info.y |= packHalf2x16(vec2(angularShift.z,0.));
    gi.opticalSlots[job] = opticalSlot;
    gi.opticalPending[job] = opticalTarget;
}

bool reconstructOptical(vec3 p, vec3 n, vec3 incoming, uint surface, uint material,
                        bool mesh, out vec3 color) {
    Material mat = materials[material];
    bool glass = mat.type == MAT_GLASS;
    if (!glass && (mat.type != MAT_METAL || (mesh && mat.metallic > 0.) ||
        (mat.roughness >= .015 && 2.*mat.roughness*mat.roughness*float(pc.height) > cam.prevCamPos.w))) return false;
    if (glass && dot(n,incoming) >= 0.) return false;
    uint owner = glass ? (mesh ? 0x8000u | surface : surface+1u) : 0u;
    if (material >= 32768u || surface >= (mesh ? 32768u : 32767u)) return false;
    uint key = (mesh ? 0x80000000u : 0u) | (glass ? 0x40000000u : 0u) | (material << 15u) | surface;
    float pixel = max(1e-6,length(pc.camPos-p)*cam.prevCamPos.w/float(pc.height));
    float stepSize = exp2(floor(log2(pixel))+1.);
    uvec3 cell = uvec3(ivec3(floor(p/stepSize)));
    uint start = 8u*(pcgHash(pcgHash(cell.x)^cell.y*19349663u^cell.z*83492791u^pcgHash(key)^pcgHash(material)) & 65535u);
    uint epoch = pc.fieldFrame+1u;
    bool moving = (pc.fieldFlags & 4096u) != 0u;
    uint packedNormal = packSnorm4x8(vec4(n,0.));
    uint best = start, oldest = epoch;
    bool exact = false;
    float total = 0., closest = 1.;
    vec3 through = vec3(0.), front = vec3(0.), shift = vec3(0.), direction = vec3(0.);
    for (uint i=0u;i<8u;++i) {
        uint id = start+i;
        Optical g = gi.optics[id];
        uint stamp = g.info.z == cam.pose ? g.info.w : 0u;
        if (stamp < oldest) { oldest = stamp; best = id; }
        if (stamp == 0u || g.surface != key) continue;
        vec3 dp = (p-g.point)/pixel;
        vec3 da = incoming-g.incoming;
        float r2 = dot(dp,dp), a2 = dot(da,da);
        exact = r2 < 1e-6 && a2 < 1e-12 && g.normal == packedNormal;
        vec2 footprint = unpackHalf2x16(g.info.y);
        float error = r2 + a2*40000.;
        if (exact) {
            best = id;
            total = 0.;
            // Refresh coherent blocks more often while lighting warms up.
            uint period = pc.fieldFrame < 16u ? 4u : 24u;
            if (epoch-stamp >= period || (epoch+refreshPhase)%period == 0u) break;
            through = front = shift = direction = vec3(0.);
        } else {
            if (!moving || error >= 1. || epoch-stamp > 24u ||
                abs(footprint.y-pixel) > .25*pixel ||
                distance(n,unpackSnorm4x8(g.normal).xyz) > .015) continue;
            closest = min(closest,error);
        }
        float w = exact ? 1. : exp(-3.*error);
        vec2 br = unpackHalf2x16(g.radiance.y);
        through += w*vec3(unpackHalf2x16(g.radiance.x),br.x);
        front += w*vec3(br.y,unpackHalf2x16(g.radiance.z));
        shift += w*vec3(unpackHalf2x16(g.info.x),footprint.x);
        direction += w*unpackSnorm4x8(g.radiance.w).xyz;
        total += w;
        if (exact) break;
    }
    bool stats = (pc.fieldFlags & 8u) != 0u;
    // Less confident matches give way to fresh rays more frequently.
    if (total > 0. && (exact || (epoch+refreshPhase) % (closest < .16 ? 8u : 2u) != 0u)) {
        if (stats) {
            if (exact) atomicAdd(gi.exactHits,1u);
            else atomicAdd(gi.gaussianHits,1u);
        }
        transmitted = through/total;
        angularShift = shift/total;
        exitDirection = direction/total;
        glassOwner = owner;
        color = transmitted+front/total;
        return true;
    }
    if (stats) atomicAdd(gi.opticalTraces,1u);
    // Only one producer per destination. Queue overflow leaves the direct
    // trace intact. Never feed a reconstructed value back into the table.
    for (uint i=0u;i<(exact ? 1u : 8u);++i) {
        uint id = start+((best+i)&7u);
        if (!exact && gi.optics[id].info.z == cam.pose && gi.optics[id].info.w > oldest) continue;
        if (atomicExchange(gi.opticalClaims[id],epoch) == epoch) continue;
        opticalSlot = id;
        opticalTarget.point = p;
        opticalTarget.surface = key;
        opticalTarget.incoming = incoming;
        opticalTarget.normal = packedNormal;
        opticalTarget.info = uvec4(0u,packHalf2x16(vec2(0.,pixel)),cam.pose,epoch);
        break;
    }
    return false;
}
