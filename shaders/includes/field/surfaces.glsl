// The general field stores incident diffuse light in world space. Meshes
// that can move receive it but never leave stale shadows in it.
const float patchSize = .24;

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

vec3 gatherLight(vec3 p, vec3 n, uint surface, bool primary) {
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
    bool readOnly = pc.updateGI == 13u || pc.updateGI >= 15u || (pc.updateGI == 9u && (pc.fieldFlags & 16384u) != 0u);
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
    // A single normalized sample would otherwise cancel its own falloff.
    vec3 base = mix(priorLight, broad.rgb/max(broad.a,1e-6), smoothstep(0.,1.25,broad.a));
    return mix(base, fine.rgb/max(fine.a,1e-6), smoothstep(0.,2.5,fine.a));
}

// For small sets of glass spheres the projected limb gives a continuous
// estimate of the visible solar disk, including just outside the shadow.
// Return a negative result when a general visibility query is needed.
float sphereVisibility(vec3 p, vec3 dir) {
    if (pc.numCSGRoots > 16u || pc.causticPasses == 0u) return -1.;
    float visible = 1.;
    for (uint i = 0; i < pc.numCSGRoots; ++i) {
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

vec3 directDiffuse(vec3 p, vec3 n, vec3 albedo) {
    vec3 dir, light;
    vec3 result = vec3(0.);
    if (getSunLight(dir,light) && dot(n,dir)>0.) {
        float visibility = 1.;
#if FEATURE_SHADOWS
        vec3 origin = p + n*(2.*EPSILON);
        float t;
        vec3 normal;
        uint mesh;
        int mat;
        if (hitMeshes(Ray(origin,dir),EPSILON,T_MAX,t,normal,mesh)) {
            visibility = .3;
        } else {
            visibility = sphereVisibility(origin,dir);
            if (visibility < 0.) {
                visibility = 1.;
                if (hitCSG(origin,dir,EPSILON,T_MAX,t,normal,mat))
                    visibility = pc.causticPasses > 0u && materials[mat].type == MAT_GLASS ? 0. : .3;
            }
        }
#endif
        result = albedo*light*dot(n,dir)*visibility*.85;
    }
#if FEATURE_AREA_LIGHTS
    result += sampleEmissiveLights(p,n,albedo);
#endif
#if FEATURE_POINT_LIGHTS
    result += evaluatePointLights(p,n,albedo);
#endif
    return result;
}

// True for a mesh instance that live Gaussians stand in for.
bool splatted(uint surface) {
    return (pc.fieldFlags & 65536u) != 0u && (surface & 0x80000000u) != 0u &&
           (meshInstances[surface & 0x7fffffffu].flags & 4u) != 0u;
}

vec3 shadeDiffuse(vec3 p, vec3 n, vec3 albedo, uint surface, bool primary) {
    vec3 indirect = gatherLight(p,n,surface,primary);
    if (debugField()) return indirect;
    if (showBounce()) return 6.*indirect;
    // Live Gaussians cover this pixel. It only asks the field for light here.
    if (primary && pc.updateGI == 0u && splatted(surface)) return indirect;
    vec3 result = directDiffuse(p,n,albedo) + albedo*indirect;
#if FEATURE_CAUSTIC_MAP
    result += sampleCausticMap(p,n)*albedo;
#endif
    return result;
}

// Sample exactly one diffuse bounce. Projectors, glass and explicit
// emitters belong to the live direct and caustic terms.
vec3 incidentLight(vec3 origin, vec3 d) {
    float t;
    vec3 n;
    int mat;
    uint root;
    bool hit = hitCSG(origin,d,EPSILON,T_MAX,t,n,mat,root);
    float nearest = hit ? t : T_MAX;
    float floorT;
    vec3 floorN;
    bool onFloor = pc.floorEnabled != 0u && hitFloorPlane(origin,d,pc.floorY,EPSILON,nearest,floorT,floorN);
    if (onFloor) nearest = floorT;
    // Fixed meshes can bounce light too. The renderer passes no meshes here
    // when they might move.
    float meshT;
    vec3 meshN;
    uint meshMat, instance, face;
    // Find the surface first and light it in one place. The compiler copies
    // directDiffuse into every call and runs out of IDs with several.
    vec3 p, normal, albedo;
    if (pc.numMeshes != 0u && hitMeshes(Ray(origin,d),EPSILON,nearest,meshT,meshN,meshMat,instance,face)) {
        Material m = materials[meshMat];
        if (m.type != MAT_DIFFUSE) return vec3(0.);
        p = origin+meshT*d;
        normal = meshN;
        albedo = vec3(m.r,m.g,m.b);
        if (hasImage(m)) albedo *= imageColor(m.baseMap,instance,face,p);
    } else if (onFloor) {
        p = origin+floorT*d;
        normal = floorN;
        albedo = surfaceColor(materials[pc.floorMaterialId],vec3(p.x,0.,p.z));
    } else {
        if (!hit) return vec3(pc.skyAmbient);
        Material m = materials[mat];
        if (m.type != MAT_DIFFUSE && m.type < MAT_CHECKER) return vec3(0.);
        p = origin+t*d;
        normal = n;
        albedo = surfaceColor(m,csgLocalPoint(root,p));
    }
    return directDiffuse(p,normal,albedo);
}

void updateSurface() {
    uint tier;
    uint id = nextPatch(tier);
    Anchor a = gi.pending[id];
    Anchor old = gi.anchors[id];
    bool reset = old.surface != a.surface || any(notEqual(a.point,old.point)) ||
                 any(notEqual(a.normal,old.normal));
    uint lane = gl_LocalInvocationIndex;
    const uint lanes = 32u;
    vec3 light = vec3(0.);
    if (lane < lanes) {
        uint batch = reset ? 0u : gi.samples[id].batches;
        rngState = pcgHash(id*lanes+lane) ^ pcgHash(batch);
        // Rotate the stratified disk for each batch so the same angular
        // sectors do not always coincide with the same radial strata.
        float radius2 = (float(lane)+rand())/float(lanes);
        float turn = float(pcgHash(id ^ pcgHash(batch))) / 4294967296.;
        float angle = fract(turn + (float(bitfieldReverse(lane) >> 27) + rand())/float(lanes));
        vec3 d = cosineWeightedHemisphere(a.normal,radius2,angle);
        light = incidentLight(a.point + a.normal*(2.*EPSILON),d);
        if (any(isnan(light)) || any(isinf(light))) light = vec3(0.);
        // Bound rare near-emitter outliers before caching them across views.
        light *= min(1.,4./max(.001,dot(light,vec3(.2126,.7152,.0722))));
    }
    integratePatch(id,light,lanes,reset);
    if (lane==0u) gi.anchors[id] = a;
}
