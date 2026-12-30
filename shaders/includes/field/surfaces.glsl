// The general field stores incident diffuse light in world space. Meshes
// that can move receive it but never leave stale shadows in it.
const float patchSize = .24;
#ifndef ROOM_FIELD
#include "field/memory.glsl"
#include "flatten.glsl"
#include "field/levels.glsl"
// Light that a thin leaf lets through from its other side, set by the caller.
float throughLeaf = 0.;
#include "field/landscape.glsl"
#include "ground_thermal.glsl"
#include "field/lamps.glsl"
#endif

uint patchIndex(ivec3 cell, uint surface) {
    uvec3 c = uvec3(cell);
    return pcgHash(c.x*73856093u ^ c.y*19349663u ^ c.z*83492791u ^ pcgHash(surface)) & (patches-1u);
}

// A cell can hold several faces of a column, step or ledge. A face that finds
// its home slot taken uses a second one, chosen by its direction and plane.
uint secondIndex(uint home, ivec3 cell, vec3 p, vec3 n) {
    // Measured from the cell so that it changes slowly along a curve.
    uint plane = uint(int(round(dot(p/patchSize-vec3(cell)-.5,n)*2.)));
    uvec3 turn = uvec3(ivec3(round(n))+2);
    return pcgHash(home ^ pcgHash(turn.x + 8u*turn.y + 64u*turn.z + 512u*plane)) & (patches-1u);
}

bool matches(Anchor a, uint surface, vec3 p, vec3 n) {
    return a.surface == surface && dot(a.normal,n) > .90 &&
           abs(dot(a.point-p,n)) < .25*patchSize;
}

// Patches of this size cannot fill a landscape, so land and plants take plain
// sky light. Shapes keep patches as in a room, because they can have a roof,
// up to where a patch is 5 pixels wide: 60 m through a lens of 30 mm.
#define patchesReach (.2*patchSize*float(pc.height)/cam.prevCamPos.w)
float fieldSure = 0.; // how sure the last result is, 0 to 1

vec3 gatherLight(vec3 p, vec3 n, uint surface, bool primary) {
#ifndef ROOM_FIELD
    if (manyInstances && (!hasLand || bare || ofLand(surface) || distance(p,pc.camPos) > patchesReach)) {
        fieldSure = 1.;
        vec3 ambient = landscapeLight(p,n);
        if (hasLand && coverMode == plantedCover && (surface & 0x80000000u) != 0u &&
            (meshInstances[surface & 0x7fffffffu].flags & 8u) != 0u && distance(p,pc.camPos) < 120.)
            ambient *= lowSkyShare(p);
        return ambient;
    }
#endif
    // A rotated box still has six flat faces. Give each its own 2D lattice
    // so the two sides of an edge never compete for the same world cell.
    // Anchors and Gaussian distances remain in world units.
    mat3 frame = mat3(1.);
    uint key = surface;
    vec3 axisNormal = n;
    if (surface >= 2u && surface < 0x80000000u) {
        CSGNode node = csgNodes[surface-2u];
        if (node.type == CSG_NODE_PRIMITIVE && csgPrimitives[node.left].type == CSG_PRIM_BOX) {
            CSGTransform t = csgTransforms[node.left];
            frame = transpose(buildRotationMatrix(t.rotX,t.rotY,t.rotZ));
            axisNormal = round(frame*n);
            int face = int(dot(axisNormal,vec3(1.,2.,3.)));
            key ^= uint(face)*0x9e3779b9u;
            // Drop the perpendicular coordinate, including its roundoff.
            for (int i=0; i<3; ++i) frame[i] *= 1.-abs(axisNormal);
        }
    }
    vec3 grid = (frame*p)/patchSize;
    ivec3 cell = ivec3(floor(grid));
    uint epoch = pc.fieldFrame + 1u;
    uint id = patchIndex(cell,key);
    Anchor prior = gi.anchors[id];
    bool valid = matches(prior,surface,p,n) && all(equal(ivec3(floor((frame*prior.point)/patchSize)),cell));
    if (!valid && prior.surface != 0u) {
        uint second = secondIndex(id,cell,p,n);
        Anchor other = gi.anchors[second];
        bool found = matches(other,surface,p,n) && all(equal(ivec3(floor((frame*other.point)/patchSize)),cell));
        // Move in only while the home slot is still in view.
        if (found || epoch - gi.samples[id].epoch <= max(4u, pc.sliceCount)) {
            id = second;
            prior = other;
            valid = found;
        }
    }
    // A single glass silhouette can reveal thousands of remote cells.
    // Keep these paths from evicting the visible room or starving refinement.
    bool vacant = prior.surface == 0u;
    // Keep a visible incumbent across hash collisions. Reclaim its slot
    // after a full stagger cycle out of view, including settled samples.
    bool readOnly = thisPass == 1u || thisPass == 13u || thisPass >= 15u || (thisPass == 9u && (pc.fieldFlags & 16384u) != 0u);
    if (!readOnly) {
        bool reclaim = !valid && primary && epoch - atomicAdd(gi.samples[id].epoch,0u) > max(4u, pc.sliceCount);
        if (valid && (gi.samples[id].status & 3u) != 0u && !outdated(gi.samples[id].status)) {
            atomicMax(gi.samples[id].epoch,epoch);
        } else if ((valid || vacant || reclaim) && (primary || ((id + epoch) & 1u) == 0u)) {
            // Give each location a primary-only turn. A refraction reaching
            // the same patch first must not keep it in the last queue forever.
            uint tier = primary ? (valid ? 2u : 0u) : 3u;
            if (requestPatch(id,tier,p,patchSize))
                gi.pending[id] = valid ? prior : Anchor(p,surface,n,patchSize);
        }
    }
    // Reconstruct a broad estimate and a narrower, well-sampled one.
    // Mask both by actual surface identity, normal and tangent distance.
    // Widen the footprint only along planes to keep curved lookups bounded.
    ivec3 axes = ivec3(lessThan(abs(axisNormal),vec3(.99999)));
    int extent = axes.x + axes.y + axes.z == 2 ? 2 : 1;
    ivec3 reach = extent * axes;
    vec4 broad = vec4(0.), fine = vec4(0.);
    for (int z=-reach.z; z<=reach.z; ++z)
    for (int y=-reach.y; y<=reach.y; ++y)
    for (int x=-reach.x; x<=reach.x; ++x) {
        ivec3 c = cell+ivec3(x,y,z);
        vec3 delta = (vec3(c)+.5-grid) * vec3(axes);
        float r2 = dot(delta,delta);
        float limit = float(extent)+.5;
        if (r2 >= limit*limit) continue;
        uint k = patchIndex(c,key);
        Anchor a = gi.anchors[k];
        if (a.surface == 0u) continue;
        if (!matches(a,surface,p,n) || any(notEqual(ivec3(floor((frame*a.point)/patchSize)),c))) {
            k = secondIndex(k,c,p,n);
            a = gi.anchors[k];
            if (!matches(a,surface,p,n) || any(notEqual(ivec3(floor((frame*a.point)/patchSize)),c))) continue;
        }
        vec3 d = (a.point-p)/patchSize;
        float d2 = dot(d,d);
        vec3 light = gi.samples[k].mean;
#ifndef ROOM_FIELD
        if (lightMemory()) light += memoryLight[k].rgb;
#endif
        if (debugField()) {
            uint status = gi.samples[k].status & 3u;
            light = status == 1u ? vec3(.02,.7,.18) :
                    status == 2u ? vec3(1.,.03,.33) : vec3(1.,.39,.01);
        }
        // Fade out before the integer stencil changes. The sample count
        // controls detail locally, even for a new reveal long after startup.
        float taper = 1.-smoothstep(float(extent*extent),limit*limit,r2);
        float w = exp(-.4*d2);
        vec4 sampleLight = vec4(light,1.) * taper;
        broad += sampleLight*w;
        fine += sampleLight*(w*w*smoothstep(0.,6.,float(gi.samples[k].batches)));
    }
    vec3 priorLight = debugField() ? vec3(.01,.14,.85) : vec3(pc.skyAmbient);
    fieldSure = smoothstep(0.,2.5,fine.a);
#ifndef ROOM_FIELD
    if (manyInstances && !debugField()) priorLight = .2*landscapeLight(p,n);
#endif
    // A single normalized sample would otherwise cancel its own falloff.
    vec3 base = mix(priorLight, broad.rgb/max(broad.a,1e-6), smoothstep(0.,1.25,broad.a));
    vec3 light = mix(base, fine.rgb/max(fine.a,1e-6), smoothstep(0.,2.5,fine.a));
#ifndef ROOM_FIELD
    if (manyInstances && !debugField()) light = mix(light,landscapeLight(p,n),smoothstep(.75*patchesReach,patchesReach,distance(p,pc.camPos)));
#endif
    return light;
}

// For small sets of glass spheres the projected limb gives a continuous
// estimate of the visible solar disk, including just outside the shadow.
// Return a negative result when a general visibility query is needed.
float sphereVisibility(vec3 p, vec3 dir) {
    if (shapeCount > 16u || pc.causticPasses == 0u) return -1.;
    float visible = 1.;
    for (uint i = 0; i < shapeCount; ++i) {
        CSGNode node = csgNodes[csgRoots[i]];
        if (node.type != CSG_NODE_PRIMITIVE || materials[node.materialId].type != MAT_GLASS) return -1.;
        CSGPrimitive sphere = csgPrimitives[node.left];
        if (sphere.type != CSG_PRIM_SPHERE) return -1.;
        vec3 delta = vec3(sphere.x,sphere.y,sphere.z) - p;
        float depth = dot(delta,dir);
        if (depth <= 0.) continue;
        float limb = length(delta - depth*dir) - sphere.param0*csgTransforms[node.left].scale;
        float disk = max(.0001, depth * pc.sunAngularRadius);
        visible = min(visible,smoothstep(-disk,disk,limb));
    }
    return visible;
}

// Share of the sun a place gets if that is known, else -1 and a ray finds out.
float sunKnown = -1.;
uint sunSurface = 0u; // of a pixel in a landscape, which remembers its sun
#ifndef ROOM_FIELD
float cellSun(vec3 p, vec3 n, vec3 sun, uint surface);
#endif

// Oren-Nayar approximation for directly lit rough ground. The azimuth
// term times sin(alpha) tan(beta) reduces to a projected dot product.
float roughDiffuse(vec3 p, vec3 n, vec3 dir, float variance) {
#ifdef CONTINUOUS_GROUND
    if (variance > 0.) {
        vec3 eye = normalize(pc.camPos-p);
        float nv = max(0.,dot(n,eye)), nl = max(0.,dot(n,dir));
        float corr = max(0.,dot(eye,dir)-nv*nl);
        float a = 1.-.5*variance/(variance+.33);
        float b = .45*variance/(variance+.09);
        return a+b*corr/max(.2,max(nv,nl));
    }
#endif
    return 1.;
}

vec3 directDiffuse(vec3 p, vec3 n, vec3 albedo, float variance) {
    bool lampsOnly = thisPass == 21u || thisPass == 23u;
    vec3 dir, light;
    vec3 result = vec3(0.);
    if (!lampsOnly && getSunLight(dir,light) && (litShare(n,dir)>0. || throughLeaf>0.)) {
        float visibility = 1.;
        bool hills = true; // take their shadows from the map
#if FEATURE_SHADOWS
        vec3 origin = p + (throughLeaf > 0. && dot(n,dir) < 0. ? -n : n)*(2.*EPSILON + (manyInstances ? 1.e-6*length(p) : 0.));
        float t;
        vec3 normal;
        uint mesh;
        int mat;
        if (sunKnown >= 0.) {
            visibility = sunKnown;
#ifndef ROOM_FIELD
        } else if (manyInstances && sunSurface != 0u) {
            visibility = cellSun(origin,n,dir,sunSurface);
            hills = false;
#endif
        } else if (manyInstances && hitCSG(origin,dir,EPSILON,T_MAX,t,normal,mat)) {
            visibility = 0.; // a roof is found sooner than a leaf
        } else if (hitMeshes(Ray(origin,dir),EPSILON,T_MAX,t,normal,mesh)) {
            // Rooms are bright all around. In a landscape the sky light does that.
            visibility = manyInstances ? 0. : .3;
        } else {
            visibility = sphereVisibility(origin,dir);
            if (visibility < 0.) {
                visibility = 1.;
                if (!manyInstances && hitCSG(origin,dir,EPSILON,T_MAX,t,normal,mat))
                    visibility = pc.causticPasses > 0u && materials[mat].type == MAT_GLASS ? 0. : .3;
            }
        }
#endif
        // Leaves keep more blue than they pass on, so they glow yellow-green.
        result = albedo*light*(litShare(n,dir)+throughLeaf*litShare(n,-dir)*vec3(1.15,1.1,.5))*visibility*.85;
        result *= roughDiffuse(p,n,dir,variance);
#ifndef ROOM_FIELD
        if (manyInstances && visibility > 0.) result *= cloudShade(p)*(hills ? hillShade(p) : 1.)*airGain(p,dir);
#endif
    }
#ifndef ROOM_FIELD
    // The lamps of a landscape have a list of their own.
    if (manyInstances && canopyPlace.w > 0.) return result+(lampKey != 0u ? albedo*lampLight(p,n) : vec3(0.));
#endif
#if FEATURE_AREA_LIGHTS
    result += sampleEmissiveLights(p,n,albedo);
#endif
#if FEATURE_POINT_LIGHTS
    if (!lampsOnly && !sightKnown) result += evaluatePointLights(p,n,albedo);
#endif
    return result;
}

// True for a mesh instance that live Gaussians stand in for.
bool splatted(uint surface) {
    return (pc.fieldFlags & 65536u) != 0u && (surface & 0x80000000u) != 0u &&
           (meshInstances[surface & 0x7fffffffu].flags & 4u) != 0u;
}

#if FEATURE_CAUSTIC_MAP
// On a land the photons only meet shapes and the scene's own meshes. The air,
// clouds, hills and trees take their share of the sun here.
vec3 causticLight(vec3 p, vec3 n, uint surface) {
#ifndef ROOM_FIELD
    if (hasLand && ofLand(surface)) return vec3(0.);
#endif
    vec3 found = sampleCausticMap(p,n);
#ifndef ROOM_FIELD
    vec3 sun, color;
    if (hasLand && any(greaterThan(found,vec3(0.))) && getSunLight(sun,color)) {
        float leaves = treeShade(p,sun);
        found *= cloudShade(p)*hillShade(p)*airGain(p,sun)*(leaves < 0. ? 1. : leaves);
    }
#endif
    return found;
}
#endif

#ifndef ROOM_FIELD
// A vacuum has no attenuation above the local horizon. The light uses
// the same reference as the sun, but owns no disk or cached visibility.
vec3 directionalGround(vec3 p, vec3 n, vec3 albedo, float variance) {
    Light source = lights[pc.numLights];
    vec3 dir = normalize(source.direction);
    float cosine = litShare(n,dir);
    if (cosine <= 0. || dot(p+vec3(0.,airRadius,0.),dir) <= 0.) return vec3(0.);
    if (directionalShadow() && sunBlockedAlong(p,dir)) return vec3(0.);
    return roughDiffuse(p,n,dir,variance) * .85 * cosine * albedo * source.color * source.intensity / referenceSun.rgb;
}
#endif

#ifndef ROOM_FIELD
vec3 groundEmission(vec3 p, vec3 nm) {
    vec3 sun, ignored;
    vec3 up = normalize(p + vec3(0.,airRadius,0.));
    float incidence = getSunLight(sun,ignored) ? clamp(dot(up,sun),0.,1.) : 0.;
    float kelvin = thermalKelvin(groundThermal.x + groundThermal.y * incidence);
    return vec3(thermalRadiance(kelvin,nm.x), thermalRadiance(kelvin,nm.y),
                thermalRadiance(kelvin,nm.z)) / thermalRadiancePerUnit;
}
#endif

vec3 shadeDiffuse(vec3 p, vec3 n, vec3 albedo, uint surface, bool primary, float variance) {
    vec3 indirect = gatherLight(p,n,surface,primary);
    if (debugField()) return indirect;
    if (showBounce()) return 6.*indirect;
    // Live Gaussians cover this pixel. It only asks the field for light here.
    if (primary && thisPass == 0u && splatted(surface)) return indirect;
    vec3 result = directDiffuse(p,n,albedo,variance) + albedo*indirect;
#ifndef ROOM_FIELD
    if ((pc.fieldFlags & directionalFlag) != 0u && hasLand && primary && thisPass != 21u && thisPass != 23u &&
            (surface & 0x80000000u) != 0u && (meshInstances[surface & 0x7fffffffu].flags & 8u) != 0u)
        result += directionalGround(p,n,albedo,variance);
    // Only the planetary ground mesh emits. Incident power here is already
    // absorbed, independent of the exposure, albedo and reflected illumination.
    if (hasLand && (groundThermal.x > 0. || groundThermal.y > 0.) &&
            (surface & 0x80000000u) != 0u && (meshInstances[surface & 0x7fffffffu].flags & 8u) != 0u) {
        result += groundEmission(p,vec3(thermalRed,thermalGreen,thermalBlue));
    }
#endif
#if FEATURE_CAUSTIC_MAP
    result += causticLight(p,n,surface)*albedo;
#endif
    return result;
}

// Follow one diffuse bounce. False if it leaves the scene or meets a surface
// that does not scatter. Projectors, glass and explicit emitters belong to
// the live direct and caustic terms.
uint bounceSurfaceId;  // what the last ray met, 0 for nothing
bool bouncePasses;     // it goes on from there, by way of a mirror or glass
vec3 bounceTo, bounceTint;
#ifndef ROOM_FIELD
void passOn(Material m, vec3 at, vec3 n, vec3 d, out vec3 p) {
    bouncePasses = true;
    p = at+(m.type == MAT_METAL ? 2. : -2.)*EPSILON*n*(dot(d,n) < 0. ? 1. : -1.);
    bounceTo = m.type == MAT_METAL ? reflect(d,n) : d; // glass bends it, which hardly shows in a mean
    bounceTint = m.type == MAT_METAL ? vec3(m.r,m.g,m.b) : sqrt(vec3(m.r,m.g,m.b));
}
#endif
bool bounceSurface(vec3 origin, vec3 d, out vec3 p, out vec3 normal, out vec3 albedo, out vec3 light) {
    light = vec3(0.);
    bounceSurfaceId = 0u;
    bouncePasses = false;
    float t;
    vec3 n;
    int mat;
    uint root;
    bool hit = hitCSG(origin,d,EPSILON,T_MAX,t,n,mat,root);
    float nearest = hit ? t : T_MAX;
    float floorT;
    vec3 floorN;
    bool onFloor = floorOn != 0u && hitFloorPlane(origin,d,pc.floorY,EPSILON,nearest,floorT,floorN);
    if (onFloor) nearest = floorT;
    // Fixed meshes can bounce light too. The renderer passes no meshes here
    // when they might move.
    float meshT;
    vec3 meshN;
    uint meshMat, instance, face;
    if (pc.numMeshes != 0u && hitMeshes(Ray(origin,d),EPSILON,nearest,meshT,meshN,meshMat,instance,face)) {
        Material m = materials[meshMat];
#ifndef ROOM_FIELD
        if (hasLand && (m.type == MAT_METAL || m.type == MAT_GLASS)) passOn(m,origin+meshT*d,meshN,d,p);
#endif
        if (m.type != MAT_DIFFUSE) return false;
        bounceSurfaceId = 0x80000000u | instance;
        p = origin+meshT*d;
        normal = meshN;
        albedo = vec3(m.r,m.g,m.b);
        // One of 32 rays over the hemisphere stands for a wide piece.
        if (hasImage(m)) albedo *= imageColor(m.baseMap,instance,face,p,meshN,d,.2*meshT);
    } else if (onFloor) {
        p = origin+floorT*d;
        normal = floorN;
        albedo = surfaceColor(materials[pc.floorMaterialId],vec3(p.x,0.,p.z));
    } else {
        if (!hit) {
            if (thisPass == 1u) light = vec3(pc.skyAmbient);
#ifndef ROOM_FIELD
            if (hasLand && thisPass == 1u) light = openSky(origin,d);
#endif
            return false;
        }
        Material m = materials[mat];
        bounceSurfaceId = 2u+root;
#ifndef ROOM_FIELD
        // A place on the edge of a floor can lie a hair inside the wall. What
        // leaves the wall on its far side has not seen the light there.
        if (hasLand && m.type != MAT_GLASS && dot(d,n) > 0.) return false;
        if (hasLand && (m.type == MAT_METAL || m.type == MAT_GLASS)) {
            passOn(m,origin+t*d,n,d,p);
        }
#endif
        if (m.type != MAT_DIFFUSE && m.type < MAT_CHECKER) return false;
        p = origin+t*d;
        normal = n;
        albedo = surfaceColor(m,csgLocalPoint(root,p));
    }
    return true;
}

#ifndef ROOM_FIELD
// Average the rays of one job into one state. Four jobs share a workgroup.
void remember(uint job, uint state, vec3 light) {
    uint lane = gl_LocalInvocationIndex;
    terms[lane] = vec4(light,0.);
    barrier();
    for (uint jump=memoryRays/2u; jump>0u; jump>>=1u) {
        if (lane%memoryRays < jump) terms[lane] += terms[lane+jump];
        barrier();
    }
    if (lane%memoryRays != 0u || job >= min(memoryQueued,memoryJobs) || state >= memoryJob[job].count) return;
    uint id = memoryJob[job].id, at = memoryJob[job].slot[state]*patches+id, name = patchName(gi.anchors[id]);
    uvec2 entry = remembered[at];
    uint n = visits(entry,name);
    vec3 before = vec3(unpackHalf2x16(entry.x),unpackHalf2x16(entry.y & 0xffffu).x);
    vec3 mean = mix(before,terms[lane].xyz/float(memoryRays),1./float(n+1u));
    remembered[at] = uvec2(packHalf2x16(mean.rg),
                           (packHalf2x16(vec2(mean.b,0.)) & 0xffffu) | name << 16 | min(n+1u,63u) << 26);
}
#endif

// Pass 1 measures all light that has no memory, eight patches in a workgroup.
// Pass 21 measures remembered lamps. Its states share the bounce rays, which
// are the same for every lamp. Pass 23 finds the lamps that shadow cells see.
// All light their points in a single place, because the compiler copies
// directDiffuse into every call and runs out of IDs with several.
void updateSurface() {
    bool remembering = thisPass == 21u, sighting = thisPass == 23u;
    uint lane = gl_LocalInvocationIndex, tier, id, job = 0u, states = 1u;
    uint lanes = 32u;
    Anchor a;
    bool reset = false, busy;
#ifndef ROOM_FIELD
    if (remembering) {
        lanes = memoryRays;
        job = 4u*gl_WorkGroupID.x + lane/lanes;
        lane %= lanes;
        busy = job < min(memoryQueued,memoryJobs);
        id = busy ? memoryJob[job].id : 0u;
        states = busy ? memoryJob[job].count : 0u;
        a = gi.anchors[id];
    } else if (sighting) {
        uint slot = gl_WorkGroupID.x*256u+lane;
        id = slot < shadowCount ? shadowList[slot] : 0u;
        busy = false;
        // A cell that has seen enough looks again only now and then.
        if (slot < shadowCount && (shadowCell[id].tests*shadowRays < 64u || ((shadowFrame+id) & 15u) == 0u)) states = shadowRays;
        else states = 0u;
        a = Anchor(vec3(shadowCell[id].at[0],shadowCell[id].at[1],shadowCell[id].at[2]),0u,
                   normalize(unpackSnorm4x8(shadowCell[id].normal).xyz+vec3(0.,1e-9,0.)),0.);
    } else
#endif
    {
        id = nextPatch(groupPatches*gl_WorkGroupID.x + lane/lanes,tier);
        lane %= lanes;
        busy = id < patches;
        uint slot = busy ? id : 0u;
        a = gi.pending[slot];
        Anchor old = gi.anchors[slot];
        reset = old.surface != a.surface || any(notEqual(a.point,old.point)) || any(notEqual(a.normal,old.normal));
    }
    vec3 p, normal, albedo, light = vec3(0.), from, to;
    bool hit = false;
    if (busy) {
        uint batch = remembering ? pc.fieldFrame : reset ? 0u : gi.samples[id].batches;
        rngState = pcgHash(id*lanes+lane) ^ pcgHash(batch);
        // Rotate the stratified disk for each batch so the same angular
        // sectors do not always coincide with the same radial strata.
        float radius2 = (float(lane)+rand())/float(lanes);
        float turn = float(pcgHash(id ^ pcgHash(batch))) / 4294967296.;
        float angle = fract(turn + (float(bitfieldReverse(lane) >> (remembering ? 26 : 27)) + rand())/float(lanes));
        vec3 d = cosineWeightedHemisphere(a.normal,radius2,angle);
        from = a.point + a.normal*(2.*EPSILON);
        to = d;
    }
#ifndef ROOM_FIELD
    // In a landscape a ray goes on by way of mirrors, and from wall to wall
    // until one has settled light of its own. On land the ray always ends.
    const bool walks = hasLand && thisPass == 1u;
#else
    const bool walks = false;
#endif
    vec3 through = vec3(1.), sum = vec3(0.);
    bool going = busy;
    if (walks) states = 8u;
    else if (busy) hit = bounceSurface(from,to,p,normal,albedo,light);
#ifndef ROOM_FIELD
    if (sighting) {
        rngState = pcgHash(id ^ pcgHash(shadowFrame));
        // Points beside this one may lie inside a curved wall. The next frame
        // brings another pixel's point, and the neighbors have theirs.
        hit = true;
        p = a.point;
        normal = a.normal;
        albedo = vec3(1.);
        sightLit = sightDark = 0u;
    }
#endif
    for (uint state=0u; state<(remembering ? 6u : sighting ? 4u : walks ? 8u : 1u); ++state) {
        if (walks) {
            hit = going && bounceSurface(from,to,p,normal,albedo,light);
            if (going && !hit) {
                going = bouncePasses;
                if (going) through *= bounceTint, from = p, to = bounceTo;
                else sum += through*light;
            }
        }
        if (hit && state < states) {
#ifndef ROOM_FIELD
            if (remembering) lampPlace = memoryPlace[memoryJob[job].slot[state]].xyz;
#endif
            light = directDiffuse(p,normal,albedo,0.);
            if (any(isnan(light)) || any(isinf(light))) light = vec3(0.);
            // Bound rare near-emitter outliers before caching them across views.
            light *= min(1.,(remembering ? 16. : 4.)/max(.001,dot(light,vec3(.2126,.7152,.0722))));
        } else if (remembering) light = vec3(0.);
#ifndef ROOM_FIELD
        if (walks) {
            if (hit) {
                sum += through*light;
                through *= albedo;
                sum += through*gatherLight(p,normal,bounceSurfaceId,false)*(ofLand(bounceSurfaceId) ? 1. : fieldSure);
                going = !ofLand(bounceSurfaceId) && fieldSure < 1.;
                through *= 1.-fieldSure;
                from = p+normal*(2.*EPSILON);
                to = cosineWeightedHemisphere(normal,rand(),rand());
            }
            // Patches read each other's light, so one bad value would spread to all.
            if (state == 7u) integratePatch(id,any(isnan(sum)) || any(isinf(sum)) ? vec3(0.) : min(sum,vec3(16.)),lanes,reset);
            continue;
        }
        if (remembering) remember(job,state,light);
        else if (!sighting)
#endif
            integratePatch(id,light,lanes,reset);
    }
#ifndef ROOM_FIELD
    if (sighting && states != 0u) {
        shadowCell[id].freshLit = sightLit;
        shadowCell[id].freshDark = sightDark;
        shadowCell[id].lit |= sightLit;
        shadowCell[id].dark |= sightDark;
        ++shadowCell[id].tests;
    }
#endif
    if (!remembering && !sighting && lane==0u && id<patches) gi.anchors[id] = a;
}
