// Gaussians that stand in for whole trees and other distant copies of a mesh.
// The CPU picks a level per instance. Pass 25 places, lights and fades them.
struct LevelSplat {
    float at[3];
    float area;      // of one side, in the mesh's own units
    float shape[6];
    uint normal;
    float spread;    // 0 all pieces face one way, 1 any way
    uint material, pad;
};
layout(std430, binding=25) readonly buffer LevelSplats { LevelSplat levelSplat[]; };
struct Picked { uint instance, first, start; float margin; }; // start counts all splats before this one
layout(std430, binding=26) readonly buffer PickedLevels { uint pickedCount, pickedSplats, pickedFrame, pickedPad; Picked picked[]; };

// How far one can see into the splats of the last frame, 0 for all the way,
// then the frame each instance was last in view. The CPU reads the latter.
layout(std430, binding=27) readonly buffer LevelDepth { float levelDepth[]; };
layout(std430, binding=28) writeonly buffer LevelSeen { uint levelSeen[]; };

// Sun light on pieces that face any way, seen from one side: the mean over
// what a viewer sees. Zero spread is an ordinary flat piece.
float facingSpread = 0.;
vec3 facingViewer = vec3(0.);
float litShare(vec3 n, vec3 l) {
    float flatShare = max(0.,dot(n,l));
    if (facingSpread == 0.) return flatShare;
    float c = clamp(dot(facingViewer,l),-1.,1.), a = acos(c);
    return mix(flatShare,2./(3.*PI)*(sin(a)+(PI-a)*c),facingSpread);
}

struct PlacedLevel { vec3 p, n; mat3 cov; float alpha, spread; uint surface, material; };

// False for a splat out of view or behind what the camera rays met.
bool placeLevel(uint i, out PlacedLevel s) {
    if (i >= pickedSplats) return false;
    uint lo = 0u, hi = pickedCount-1u;
    while (lo < hi) {
        uint mid = (lo+hi+1u)/2u;
        if (picked[mid].start <= i) lo = mid; else hi = mid-1u;
    }
    LevelSplat a = levelSplat[picked[lo].first + i-picked[lo].start];
    MeshInstance inst = meshInstances[picked[lo].instance];
    mat3 turn = transpose(mat3(inst.l2w0.xyz,inst.l2w1.xyz,inst.l2w2.xyz)); // rotation times scale
    s.p = turn*vec3(a.at[0],a.at[1],a.at[2]) + vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w);
    s.n = normalize(turn*primaryNormal(a.normal));
    s.spread = a.spread;
    s.surface = 0x80000000u | picked[lo].instance;
    s.material = inst.materialId == 0xffffffffu ? a.material : inst.materialId;
    float scale2 = dot(inst.l2w0.xyz,inst.l2w0.xyz);
    s.cov = turn*mat3(a.shape[0],a.shape[1],a.shape[2],a.shape[1],a.shape[3],a.shape[4],a.shape[2],a.shape[4],a.shape[5])*transpose(turn);
    vec3 d = s.p-pc.camPos, forward = normalize(pc.camTarget-pc.camPos);
    if (dot(d,s.n) > 0.) s.n = -s.n;
    vec3 right = normalize(cross(forward,vec3(0.,1.,0.))), down = cross(forward,right);
    float z = dot(d,forward), focal = float(pc.height)/cam.prevCamPos.w;
    if (z < .1) return false;
    vec2 slope = vec2(dot(d,right),dot(d,down))/z, screen = vec2(pc.width,pc.height), at = .5*screen+slope*focal;
    if (any(lessThan(at,vec2(-20.))) || any(greaterThan(at,screen+20.))) return false;
    ivec2 pixel = clamp(ivec2(at),ivec2(0),ivec2(screen)-1);
    float front = abs(uintBitsToFloat(lens[lensIndex(pixel)].rg)), depth = sqrt(s.cov[0][0]+s.cov[1][1]+s.cov[2][2]);
    if (front != 0. && z > front+4.*depth+.05*z/focal) return false;
    // Behind the crowns that the last frame drew here.
    if (pc.width*pc.height <= uint(levelDepth.length())) {
        float open = 0.;
        for (int k=0; k<5; ++k) {
            ivec2 q = clamp(pixel+(k == 0 ? ivec2(0) : 3*ivec2((k & 1)*2-1,(k & 2)-1)),ivec2(0),ivec2(screen)-1);
            float seen = levelDepth[lensIndex(q)];
            open = seen == 0. ? 1e9 : max(open,seen);
        }
        if (z > open+picked[lo].margin) return false;
    }
    levelSeen[picked[lo].instance] = pickedFrame;
    // The splat covers as many pixels as the pieces in it show. The vertex
    // shader widens it by the same .3 square pixels.
    vec3 dx = (right-slope.x*forward)*(focal/z), dy = (down-slope.y*forward)*(focal/z);
    float xx = dot(dx,s.cov*dx)+.3, yy = dot(dy,s.cov*dy)+.3, xy = dot(dx,s.cov*dy);
    float shown = a.area*scale2*mix(abs(dot(s.n,normalize(d))),.5,s.spread)*(focal/z)*(focal/z);
    float cover = shown/(6.2831853*sqrt(max(1e-6,xx*yy-xy*xy)));
    s.alpha = mix(min(.99,cover),1.-exp(-cover),s.spread);
    return true;
}
