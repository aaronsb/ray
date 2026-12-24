// Thin surfaces that let light through, colored by a picture. No ordinary ray
// meets them: they have a bit of their own in the tree of the world, and the
// loop over the meshes of a room leaves them out. So whatever is found or
// remembered about light behind a pane is right as it is, and only its color is
// missing. A second ray to the same place, which meets nothing else, finds that.
#define panes hidePanes
const uint paneFlag = 32u; // of a mesh instance

struct Pane { float t; uint instance, face; };

uint paneMaterial(uint instance, uint face) {
    uint own = meshInstances[instance].materialId;
    return own == 0xffffffffu ? meshTris[face].materialId : own;
}

// The place on a pane and its normal.
vec2 panePlace(uint instance, uint face, vec3 p, float perMeter, out vec3 perU, out vec3 perV, out vec3 n) {
    vec2 at = facePlace(instance,face,p,perU,perV)*perMeter;
    perU *= perMeter;
    perV *= perMeter;
    n = cross(perU,perV);
    n = dot(n,n) > 0. ? normalize(n) : vec3(0.,1.,0.);
    return at;
}

// What a pane lets through of light that is spread over a disk this wide, by
// its radius. Seven places in the disk make it round, and no chance is in it.
vec3 paneColor(uint instance, uint face, vec3 p, vec3 d, float radius) {
    PictureUse set = pictureUse[firstSet+materials[paneMaterial(instance,face)].surface-1u];
    vec3 perU, perV, n, across, along, sum = vec3(0.);
    vec2 at = panePlace(instance,face,p,set.perMeter,perU,perV,n);
    footprint(n,d,radius,across,along);
    vec2 a = vec2(dot(perU,across),dot(perV,across)), b = vec2(dot(perU,along),dot(perV,along));
    // A picture that fills the pane once ends at its edge, and must not go on
    // with its other side.
    vec2 rim = set.perMeter == 1. ? min(vec2(.5),.5*diskWidth*(abs(a)+abs(b))) : vec2(-1.e9);
    for (int i=0; i<7; ++i) {
        float x, y;
        diskPlace(i,x,y);
        sum += pictureAt(set.color,clamp(at+x*a+y*b,rim,1.-rim),diskWidth*a,diskWidth*b).rgb;
    }
    return sum/7.*paneShare(abs(dot(n,d)));
}

// The color of all panes between a point and a distance, and the nearest one.
// The light is radius wide at the point and widens by cone in a meter.
vec3 throughPanes(vec3 o, vec3 d, float far, float radius, float cone, out Pane first) {
    vec3 color = vec3(1.);
    first = Pane(far,0u,noFace);
    float last = -1.;
    if (manyInstances) {
        rayQueryEXT query;
        rayQueryInitializeEXT(query,worldTree,gl_RayFlagsNoOpaqueEXT,64u,o,EPSILON,d,far);
        while (rayQueryProceedEXT(query)) {
            float t = rayQueryGetIntersectionTEXT(query,false);
            // Two triangles may both claim their common edge.
            if (abs(t-last) < 1.e-4+1.e-6*t) continue;
            last = t;
            uint instance = rayQueryGetIntersectionInstanceCustomIndexEXT(query,false);
            uint face = meshBounds[meshInstances[instance].meshId].firstTriangle+rayQueryGetIntersectionPrimitiveIndexEXT(query,false);
            color *= paneColor(instance,face,o+t*d,d,radius+t*cone);
            if (t < first.t) first = Pane(t,instance,face);
        }
        return color;
    }
    for (uint i=0u; i<uint(meshInstances.length()); ++i) {
        MeshInstance inst = meshInstances[i];
        if (inst.meshId == 0xffffffffu) break;
        if ((inst.flags & paneFlag) == 0u) continue;
        vec4 at = vec4(o,1.);
        vec3 lo = vec3(dot(inst.w2l0,at),dot(inst.w2l1,at),dot(inst.w2l2,at)), n;
        vec3 ld = vec3(dot(inst.w2l0.xyz,d),dot(inst.w2l1.xyz,d),dot(inst.w2l2.xyz,d));
        float from = EPSILON, t = 0.;
        uint face = noFace;
        // A mesh may hold panes one behind the other.
        for (int k=0; k<4 && hitLocalMesh(inst.meshId,lo,ld,from,far,t,n,face); ++k) {
            color *= paneColor(i,face,o+t*d,d,radius+t*cone);
            if (t < first.t) first = Pane(t,i,face);
            from = t+1.e-3;
        }
    }
    return color;
}

vec3 throughPanes(vec3 o, vec3 d, float far, float radius, float cone) {
    Pane any;
    return throughPanes(o,d,far,radius,cone,any);
}

// The color of sunlight at a point. The disk of the sun blurs a window by as
// much as the window is far away.
vec3 sunColorAt(vec3 p, vec3 sun, float visibility) {
    // Bounced light asks for a wide piece, or neighbors would differ by a tint.
    float radius = thisPass == 1u ? .25 : 0., wide = tan(pc.sunAngularRadius);
    // In the soft edge of a window, the way to the middle of the sun may pass
    // beside the pane, while a part of the disk still shines through its rim.
    // Then the ways to eight places at the rim of the disk tell the color.
    vec3 sum = vec3(0.), u = vec3(0.), v = vec3(0.);
    float met = 0.;
    for (int i=0; i<9; ++i) {
        vec3 way = i == 0 ? sun : normalize(sun+.95*wide*(cos(.7853982*float(i))*u+sin(.7853982*float(i))*v));
        Pane first;
        vec3 color = throughPanes(p,way,T_MAX,radius,i == 0 ? wide : .3*wide,first);
        if (i == 0) {
            if (first.face != noFace || visibility >= 1.) return color;
            u = normalize(cross(sun,abs(sun.y) < .9 ? vec3(0.,1.,0.) : vec3(1.,0.,0.)));
            v = cross(sun,u);
        } else if (first.face != noFace) {
            sum += color;
            met += 1.;
        }
    }
    return met > 0. ? sum/met : vec3(1.);
}
