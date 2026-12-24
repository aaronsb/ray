// Gaussians that stand in for whole trees and other distant copies of a mesh.
// The CPU picks a level per instance. Pass 25 places, lights and fades them.
#include "projected_area.glsl"
struct LevelSplat {
    float at[3];
    float area;      // of one side, in the mesh's own units
    float shape[6];
    uint normal;
    float spread;    // 0 all pieces face one way, 1 any way
    uint material;
    uint below;      // first splat three levels finer times 128, plus how many
};
layout(std430, binding=25) readonly buffer LevelSplats { LevelSplat levelSplat[]; };
// One tree and the groups to test for it. A group is a splat of a coarse level
// that stands for up to 64 finer ones, or for itself if the level is coarse.
struct Picked { uint instance, first, start, alone; float margin; }; // start counts all groups before, and above the first bit alone holds the level
layout(std430, binding=26) readonly buffer PickedLevels { uint pickedCount, pickedGroups, pickedFrame; float pickedSharp; Picked picked[]; };

// How far one can see into the splats of the last frame, 0 for all the way. In
// the pixels of that frame, see seenThrough().
// The end of the buffer holds blocks of 8 x 8 pixels: how far one can see
// through the most open pixel, past traced surfaces and splats alike.
layout(std430, binding=27) buffer LevelDepth { float levelDepth[]; };
const uint depthBlocks = 480u*270u;
uint levelPixels() { return uint(levelDepth.length())-depthBlocks; }
uvec2 blockGrid() { return (uvec2(pc.width,pc.height)+7u)/8u; }
bool hasBlocks() { return pc.width*pc.height <= levelPixels() && blockGrid().x*blockGrid().y <= depthBlocks; }

// How far one could see through the splats of the last frame in the direction
// that this pixel looks in now, as a depth in this view. 0 for all the way,
// also where the last frame did not look. The splats have not moved, but the
// view may have. Without that a turn would leave the outlines of the last frame
// in the picture, as holes.
float seenThrough(ivec2 pixel) {
    if ((pc.fieldFlags & 1048576u) == 0u) return 0.; // no last frame to go by
    if (cam.prevCamPos.xyz == pc.camPos && cam.prevCamTarget.xyz == pc.camTarget && cam.prevCamUp.xyz == cam.camUp.xyz) return levelDepth[lensIndex(pixel)];
    vec2 screen = vec2(pc.width,pc.height);
    float focal = screen.y/cam.prevCamPos.w;
    vec3 forward = normalize(pc.camTarget-pc.camPos), right = normalize(cross(forward,cam.camUp.xyz));
    vec2 slope = (vec2(pixel)+.5-.5*screen)/focal;
    vec3 way = forward+slope.x*right+slope.y*cross(forward,right), step = pc.camPos-cam.prevCamPos.xyz;
    forward = normalize(cam.prevCamTarget.xyz-cam.prevCamPos.xyz), right = normalize(cross(forward,cam.prevCamUp.xyz));
    mat3 last = transpose(mat3(right,cross(forward,right),forward));
    way = last*way, step = last*step;
    // A step of the eye moves near things more than far ones. So look far away
    // first, and then at the depth that was found.
    vec3 at = way;
    float deep = 0.;
    for (int k=0; k<3; ++k) {
        if (at.z <= 0. || way.z <= 0.) return 0.;
        vec2 q = .5*screen+at.xy/at.z*focal;
        if (any(lessThan(q,vec2(0.))) || any(greaterThanEqual(q,screen))) return 0.;
        float seen = levelDepth[lensIndex(ivec2(q))], z = (seen-step.z)/way.z;
        if (seen == 0. || z <= 0.) return 0.;
        deep = max(deep,z);
        if (step == vec3(0.)) break;
        at = step+z*way;
    }
    return deep;
}

// Pass 29 fills the blocks.
void openBlocks(uint i) {
    uvec2 grid = blockGrid();
    if (!hasBlocks() || i >= grid.x*grid.y) return;
    ivec2 corner = 8*ivec2(i%grid.x,i/grid.x);
    float open = 0.;
    for (int k=0; k<64; ++k) {
        ivec2 at = corner+ivec2(k & 7,k >> 3);
        if (at.x >= int(pc.width) || at.y >= int(pc.height)) continue;
        float front = abs(uintBitsToFloat(lens[lensIndex(at)].rg)), seen = seenThrough(at);
        open = max(open,min(front == 0. ? 1.e30 : front,seen == 0. ? 1.e30 : seen));
    }
    levelDepth[levelPixels()+i] = open;
}

// How much the last frames drew, for the CPU.
layout(std430, binding=28) writeonly buffer LevelSeen { uint splatsSeen, groupsSeen; };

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

// What a forest lets through, for trees that no map of shadows holds. crown is
// the area of leaves over a unit of ground, the height of a piece above the mean
// height of the leaves in units of their spread, and that spread.
// Both are the mean of what the maps give for the trees in view, on eight places
// of the planet, so the light of near trees goes over into this without a line.
float crownSky(vec3 crown, float up) { return exp(-.5*crown.x/(1.+exp(1.7*(crown.y+3.333*up/max(.5,crown.z))))); }
float crownSun(vec3 crown, float up, float high, float along) {
    float side = sqrt(max(0.,1.-along*along));
    float depth = .647*crown.y*high+.746*along+.444*side+.312-.054*up;
    float leaves = 3.*crown.x/pow(max(.05,high),.077)/(1.+exp(1.7*depth));
    return pow(1.+leaves/.544,-.544); // crowns leave gaps, so more comes through than an even spread lets by
}

struct Run { uint instance, first, count; float margin; }; // count in 8 bits, then the level
layout(std430, binding=29) buffer LevelRuns {
    uint runGroups, runY, runZ, runCount;      // groups in view, 4 per workgroup
    uint sortGroups, sortY, sortZ, levelCount; // splats in view
    Run run[];
};

// Which splats see the sun. Neither moves, so an answer holds from frame to
// frame. A slot has 20 bits to tell splats apart, 4 for the time of its last
// use, then how many rays were sent and how many of them got through, 4 each.
//
// Lanes of a workgroup wait for each other, so a few rays here and there cost
// as much as one for every splat. Splats therefore only ask, and pass 31
// sends the rays of all of them side by side. Until then they make do with an
// estimate from the map of the canopy.
const uint sunSlots = 1u << 24, sunBudget = 1u << 19;
struct SunRequest { float at[3]; uint slot, tag, lamp, broadSlot, broadTag; }; // lamp 0 is the sun
const uint noSlot = 0xffffffffu;
layout(std430, binding=31) buffer SunSeen {
    uint sunGroups, sunY, sunZ, sunAsked;
    uint sunSeen[sunSlots];
    SunRequest sunRequest[];
};

vec3 rollPuff(uint material, vec3 at, float size, out float breath); // clouds.glsl
struct PlacedLevel { vec3 p, n, crown; mat3 cov; float alpha, spread; uint surface, material; };

// Place a splat. False if it is out of view, or behind what the camera rays
// met, or behind the splats of the last frame.
bool placeLevel(uint index, uint instance, float margin, out PlacedLevel s) {
    LevelSplat a = levelSplat[index];
    float breath;
    MeshInstance inst = meshInstances[instance];
    mat3 turn = transpose(mat3(inst.l2w0.xyz,inst.l2w1.xyz,inst.l2w2.xyz)); // rotation times scale
    s.p = turn*vec3(a.at[0],a.at[1],a.at[2]) + vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w);
    s.p += rollPuff(a.material,vec3(a.at[0],a.at[1],a.at[2]),sqrt(a.shape[0]+a.shape[3]+a.shape[5]),breath);
    s.spread = min(1.,a.spread);
    // Trees of a tile face any way. In place of a direction they tell where in
    // the forest they are, see crowns() in live_land.cpp.
    s.crown = a.spread > 1. ? vec3(a.normal & 1023u,(a.normal >> 10 & 2047u),a.normal >> 21)*vec3(1./16.,1./128.,1./64.)-vec3(0.,8.,0.) : vec3(0.);
    s.n = s.crown.z > 0. ? normalize(pc.camPos-s.p) : normalize(turn*primaryNormal(a.normal));
    s.surface = 0x80000000u | instance;
    s.material = inst.materialId == 0xffffffffu ? a.material : inst.materialId;
    float scale2 = dot(inst.l2w0.xyz,inst.l2w0.xyz);
    s.cov = turn*mat3(a.shape[0],a.shape[1],a.shape[2],a.shape[1],a.shape[3],a.shape[4],a.shape[2],a.shape[4],a.shape[5])*transpose(turn);
    vec3 d = s.p-pc.camPos, forward = normalize(pc.camTarget-pc.camPos);
    if (dot(d,s.n) > 0.) s.n = -s.n;
    vec3 right = normalize(cross(forward,cam.camUp.xyz)), down = cross(forward,right);
    float z = dot(d,forward), focal = float(pc.height)/cam.prevCamPos.w;
    float depth = sqrt(s.cov[0][0]+s.cov[1][1]+s.cov[2][2]);
    if (z < .1) return false;
    vec2 slope = vec2(dot(d,right),dot(d,down))/z, screen = vec2(pc.width,pc.height), at = .5*screen+slope*focal;
    float reach = 2.*depth*focal/z+4.;
    if (any(lessThan(at,vec2(-reach))) || any(greaterThan(at,screen+reach))) return false;
    // Visible if any of nine blocks across its footprint is open that far.
    // A few single pixels could all lie on leaves with gaps between them.
    if (hasBlocks()) {
        bool open = false;
        ivec2 last = ivec2(blockGrid())-1;
        for (int k=0; k<9 && !open; ++k) {
            ivec2 block = clamp(ivec2(floor((at+.6*reach*vec2(k%3-1,k/3-1))/8.)),ivec2(0),last);
            open = z < levelDepth[levelPixels()+uint(block.y*(last.x+1)+block.x)]+margin+2.*depth+.05*z/focal;
        }
        if (!open) return false;
    }
    // Merged splats overlap their neighbors and look soft. Drawn narrower they
    // cover less, so the alpha below rises to make up for it.
    s.cov *= mix(1.,pickedSharp*pickedSharp,s.spread);
    // The splat covers as many pixels as the pieces in it show. The vertex
    // shader widens it by the same .3 square pixels.
    Flat f;
    if (!flatten(s.cov,d,right,down,forward,focal,screen,f)) return false;
    float xx = dot(f.dx,s.cov*f.dx)+.3, yy = dot(f.dy,s.cov*f.dy)+.3, xy = dot(f.dx,s.cov*f.dy);
    // Its area counts where its ellipse is taken: seen along that ray.
    float slant = length(f.ray), facing = mix(abs(dot(s.n,f.ray))/slant,.5,s.spread), along = focal/f.scale;
    float shown = projectedArea(breath*a.area*scale2,facing,slant*along,along,focal);
    float cover = shown/(6.2831853*sqrt(max(1e-6,xx*yy-xy*xy)));
    s.alpha = mix(min(.99,cover),1.-exp(-cover),s.spread);
    return true;
}

// Pass 26 lists the groups in view.
void cullLevels(uint i) {
    if (i >= pickedGroups) return;
    uint lo = 0u, hi = pickedCount-1u;
    while (lo < hi) {
        uint mid = (lo+hi+1u)/2u;
        if (picked[mid].start <= i) lo = mid; else hi = mid-1u;
    }
    Picked p = picked[lo];
    uint group = p.first + i-p.start;
    PlacedLevel unused;
    if (!placeLevel(group,p.instance,p.margin,unused)) return;
    uint slot = atomicAdd(runCount,1u);
    if (slot >= uint(run.length())) return;
    uint below = levelSplat[group].below, level = p.alone >> 1 << 8;
    run[slot] = (p.alone & 1u) != 0u ? Run(p.instance,group,1u | level,p.margin) : Run(p.instance,below >> 7,below & 127u | level,p.margin);
}

