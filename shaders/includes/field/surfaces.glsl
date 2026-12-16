// The general field stores incident diffuse light in world space. Dynamic
// meshes receive it but never contribute stale shadows to the static field.
const float patchSize = .24;

uint patchIndex(ivec3 cell, uint surface) {
    uvec3 c = uvec3(cell);
    return pcgHash(c.x*73856093u ^ c.y*19349663u ^ c.z*83492791u ^ pcgHash(surface)) & 65535u;
}

bool matches(Anchor a, uint surface, vec3 p, vec3 n) {
    return a.surface == surface && dot(a.normal,n) > .90 &&
           abs(dot(a.point-p,n)) < .25*patchSize;
}

vec3 gatherLight(vec3 p, vec3 n, uint surface, bool primary) {
    vec3 grid = p/patchSize;
    ivec3 cell = ivec3(floor(grid));
    uint id = patchIndex(cell,surface);
    Anchor prior = gi.anchors[id];
    bool valid = matches(prior,surface,p,n) && all(equal(ivec3(floor(prior.point/patchSize)),cell));
    // A single glass silhouette can reveal thousands of remote cells.
    // Keep these paths from evicting the visible room or starving refinement.
    bool vacant = prior.surface == 0u;
    if ((valid && gi.samples[id].status == 0u) || vacant || (!valid && primary)) {
        uint tier = primary ? (valid ? 2u : 0u) : 3u;
        if (requestPatch(id,tier,p,patchSize))
            gi.pending[id] = valid ? prior : Anchor(p,surface,n,patchSize);
    }

    // A compact Gaussian over the tangent plane, with a smooth cutoff
    // before the stencil changes. Axis-aligned walls need only nine taps.
    // Validate the true position, orientation and surface after hashing.
    vec3 sum = vec3(0.);
    float weight = 0.;
    ivec3 reach = ivec3(lessThan(abs(n),vec3(.99999)));
    for (int z=-reach.z;z<=reach.z;z++)
    for (int y=-reach.y;y<=reach.y;y++)
    for (int x=-reach.x;x<=reach.x;x++) {
        ivec3 c = cell+ivec3(x,y,z);
        vec3 delta = (vec3(c)+.5)-grid;
        float r2 = dot(delta,delta);
        if (r2>=2.25) continue;
        uint k = patchIndex(c,surface);
        Anchor a = gi.anchors[k];
        if (!matches(a,surface,p,n) || any(notEqual(ivec3(floor(a.point/patchSize)),c))) continue;
        vec3 d = (a.point-p)/patchSize;
        float w = exp(-.85*dot(d,d))*(1.-smoothstep(1.,2.25,r2));
        vec3 light = gi.samples[k].mean;
        if (debugField()) {
            uint status = gi.samples[k].status;
            light = status == 1u ? vec3(.02,.7,.18) :
                    status == 2u ? vec3(1.,.03,.33) : vec3(1.,.39,.01);
        }
        sum += w*light;
        weight += w;
    }
    if (debugField() && weight == 0.) return vec3(.01,.14,.85);
    return sum / max(weight,.035);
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
        if (hitAllInstances(Ray(origin,dir),EPSILON,T_MAX,t,normal,mesh) ||
            hitCSG(origin,dir,EPSILON,T_MAX,t,normal,mat)) visibility = .3;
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

vec3 shadeDiffuse(vec3 p, vec3 n, vec3 albedo, uint surface, bool primary) {
    vec3 indirect = gatherLight(p,n,surface,primary);
    if (debugField()) return indirect;
    if (showBounce()) return 6.*indirect;
    vec3 result = directDiffuse(p,n,albedo) + albedo*(pc.skyAmbient + indirect);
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
    float floorT;
    vec3 floorN;
    if (pc.floorEnabled != 0u &&
        hitFloorPlane(origin,d,pc.floorY,EPSILON,hit ? t : T_MAX,floorT,floorN)) {
        vec3 p = origin + floorT*d;
        return directDiffuse(p,floorN,surfaceColor(materials[pc.floorMaterialId],vec3(p.x,0.,p.z)));
    }
    if (!hit) return vec3(0.);
    Material m = materials[mat];
    if (m.type != MAT_DIFFUSE && m.type < MAT_CHECKER) return vec3(0.);
    vec3 p = origin+t*d;
    return directDiffuse(p,n,surfaceColor(m,csgLocalPoint(root,p)));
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
