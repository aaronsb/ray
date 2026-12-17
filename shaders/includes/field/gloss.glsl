// Each visible metal surface requests estimates of reflected incident light.
// Index on the dominant plane, then check the actual world-space hit,
// normal and incoming direction. A ray never reads a pending estimate.
uint glossIndex(ivec2 cell, uint surface) {
    return pcgHash(pcgHash(uint(cell.x)) ^ uint(cell.y)*19349663u ^ pcgHash(surface)) & 131071u;
}

// The field is cleared on analytic edits. Mesh slots carry the last pose
// in which their geometry, transform or material changed.
bool sameReceiver(uint surface, uint pose) {
    if (probeFor(surface).y > pose) return false;
    if ((surface & 0x80000000u) == 0u) return true;
    MeshInstance inst = meshInstances[surface & 0x7fffffffu];
    return inst.meshId != 0xffffffffu && inst.changedPose <= pose;
}

// Promote only collectors whose entire sampled path set missed the edit.
// An estimate awaiting an earlier refresh must remain stale even if this
// particular change was disjoint. Both photon footprints cover light
// appearing and disappearing away from the moved mesh.
void carryGloss(uint id) {
    if (gi.gloss[id].pose != cam.pose-1u || gi.gloss[id].surface == 0u ||
        !sameReceiver(gi.gloss[id].surface,gi.gloss[id].pose)) return;
    for (uint k=0u;k<16u;++k) {
        uint dirty = cam.changedCells[k];
        if (pc.causticPasses != 0u) dirty |= photonRegions[k] | photonRegions[k+16u];
        if ((dirty & gi.glossPaths[id][k]) != 0u) return;
    }
    gi.gloss[id].pose = cam.pose;
}

// Reserve some of the fixed ray budget for both lower tiers. Empty
// reservations return to higher priority work in the same dispatch.
uint glossSlot(uint job) {
    uint slow = min(gi.glossCounts[2],glossBudget/16u);
    uint regular = min(gi.glossCounts[1],glossBudget/8u);
    uint urgent = min(gi.glossCounts[0],glossBudget-regular-slow);
    if (job < urgent) return job;
    regular = min(gi.glossCounts[1],glossBudget-urgent-slow);
    if (job < urgent+regular) return glossBudget+job-urgent;
    return 2u*glossBudget+job-urgent-regular;
}

// A unit direction difference is the chord of the subtended angle. Scale
// it by the reflection lobe so a sharp metal responds to smaller changes.
// Pure camera rotation can expose holes without changing the light path.
uint glossPriority(vec3 p, uint surface, float angle, float drift, bool hole, bool stale, uint batches) {
    float shift = length(normalize(p-pc.camPos)-normalize(p-cam.prevCamPos.xyz))/angle;
    float motion = max(shift,drift);
    if (motion >= .5) return 0u;
    // Approximate the object's angular diameter from its transformed
    // bounds. Use this as an additional priority signal for scene changes.
    if (stale && (surface & 0x80000000u) != 0u) {
        MeshInstance inst = meshInstances[surface & 0x7fffffffu];
        MeshBounds box = meshBounds[inst.meshId];
        float diameter = length(box.high-box.low)*length(inst.l2w0.xyz);
        float apparent = diameter / max(.001,length(p-pc.camPos));
        if (apparent >= .16) return 0u;
        if (apparent < .04 && motion < .125) return 2u;
    }
    if (hole) return 0u;
    if (stale || motion >= .125 || batches < 2u) return 1u;
    return 2u;
}

void requestGloss(uint id, Gloss target, uint tier) {
    atomicAdd(gi.glossJobs,1u);
    uint rank = atomicAdd(gi.glossCounts[tier],1u);
    if (rank >= glossBudget) return;
    uint slot = tier*glossBudget+rank;
    gi.glossIds[slot] = id;
    gi.targets[slot] = target;
}

vec4 reflectedLight(vec3 p, vec3 n, vec3 incoming, float roughness, uint surface) {
    if ((pc.updateGI != 0u && pc.updateGI != 6u && pc.updateGI != 9u) || roughness < .015 || debugField() || showBounce()) return vec4(0.);
    // The median GGX half-vector slope is roughness squared. Reflection
    // doubles its small-angle spread. A patch several pixels wide would
    // erase detail from a reflection whose core is smaller than one pixel.
    float spread = 2.*roughness*roughness;
    float radiusPixels = spread * float(pc.height) / cam.prevCamPos.w;
    if (radiusPixels <= 1.) return vec4(0.);
    if (radiusPixels >= 2.) roughReceiver = surface;
    vec3 outgoing = reflect(incoming,n);
    vec3 axis = abs(n);
    int drop = axis.x > max(axis.y,axis.z) ? 0 : (axis.y > axis.z ? 1 : 2);
    float pixel = length(pc.camPos-p)*cam.prevCamPos.w/float(pc.height);
    float span = exp2(floor(log2(max(pixel*3.,.0001))));
    vec2 grid = vec2(p[(drop+1)%3],p[(drop+2)%3])/span;
    ivec2 cell = ivec2(floor(grid));
    uint key = surface ^ (uint(drop)*0x45d9f3bu) ^ pcgHash(floatBitsToUint(span));
    float angle = .007 + .55*roughness*roughness;
    vec4 sum = vec4(0.);
    for (int y=-1; y<=1; ++y)
    for (int x=-1; x<=1; ++x) {
        bool center = x == 0 && y == 0;
        uint id = glossIndex(cell + ivec2(x,y),key);
        for (int probe=0; probe<(center ? 6 : 1); ++probe) {
            Gloss g = gi.gloss[id];
            vec3 delta = (g.point-p)/span;
            vec3 dv = (g.incoming-incoming)/angle;
            float r2 = dot(delta,delta);
            float v2 = dot(dv,dv);
            bool compatible = g.surface == surface && sameReceiver(surface,g.pose) &&
                              r2 < 4. && abs(dot(n,delta)) < .25 && dot(g.normal,n) > .9998;
            bool match = compatible && v2 < 1.;
            if (match) {
                // Nearly parallel normals can still reflect different
                // features on curved metal. Bound reuse by the actual lobe.
                vec3 rayDelta = (reflect(g.incoming,g.normal)-outgoing)/spread;
                float w = exp(-1.25*r2 - 2.*v2) * min(1.,.25*float(g.batches));
                w *= 1.-smoothstep(.25,1.,dot(rayDelta,rayDelta));
                // Cover a four-frame stagger and one frame in flight, then
                // drop a stale estimate even under sustained overload.
                w *= 1.-smoothstep(1.,6.,float(cam.pose-g.pose));
                w *= (1.-smoothstep(.36,1.,v2)) * (1.-smoothstep(1.,4.,r2));
                sum += vec4(g.mean,1.)*w;
            }
            if (!center) break;
            if (pc.updateGI == 9u) {
                id = pcgHash(id) & 131071u;
                continue; // jittered coverage must never retarget the field
            }
            uint epoch = pc.fieldFrame+1u;
            // Measure accumulated camera travel at the anchor itself. Pixel
            // offsets and different pupil samples should not cause churn.
            float drift = compatible && cam.projector.w == 0.
                        ? length(normalize(g.point-pc.camPos)-g.incoming)/angle : 0.;
            bool retarget = drift >= .5;
            if (!match && !retarget && g.surface != 0u && sameReceiver(g.surface,g.pose) &&
                epoch - atomicAdd(gi.glossEpoch[id],0u) <= max(4u,pc.sliceCount)) {
                id = pcgHash(id) & 131071u;
                continue;
            }
            bool stale = match && g.pose != cam.pose;
            // Disjoint patches can keep accumulating through motion.
            // Defocused patches contribute to many overlapping footprints.
            // Keep the same anchors so pulling focus resumes full refinement.
            float blur = projecting() ? abs(firstRadius) : 0.;
            bool refine = g.batches < (blur > 5. ? 2u : blur > 2. ? 4u : 8u);
            if (atomicExchange(gi.glossEpoch[id],epoch) != epoch &&
                (!match || retarget || stale || refine)) {
                uint tier = glossPriority(p,surface,angle,drift,!match,stale,g.batches);
                // Rank alone cannot defer a small, distant object if it
                // fits in the reserved share. Stagger compatible refreshes.
                if (stale && ((epoch+pcgHash(id)) & ((1u<<tier)-1u)) != 0u) break;
                Gloss target = match && !retarget ? g : Gloss(p,surface,n,roughness,incoming,0u,vec3(0.),cam.pose);
                requestGloss(id,target,tier);
            }
            break;
        }
    }
    if (sum.w < .001) return vec4(0.);
    return vec4(sum.rgb/sum.w, smoothstep(0.,.65,sum.w)*smoothstep(1.,2.,radiusPixels));
}
