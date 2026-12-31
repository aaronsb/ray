// Gaussians that stand in for whole trees and other distant copies of a mesh.
// The CPU picks a level per instance. Pass 25 places, lights and fades them.
#include "projected_area.glsl"
struct LevelSplat {
    float at[3];
    float area;      // of one side, in the mesh's own units
    float shape[6];
    uint normal;
    float spread;    // 0 all pieces face one way, 1 any way, and above 1 normal holds a crown, see placeLevel
    uint material;
    uint below;      // first splat three levels finer times 128, plus how many
};
layout(std430, binding=25) readonly buffer LevelSplats { LevelSplat levelSplat[]; };
// One tree and the groups to test for it. A group is a splat of a coarse level
// that stands for up to 64 finer ones, or for itself if the level is coarse.
struct Picked { uint instance, first, start, alone; float margin; }; // start counts all groups before, alone packs one flag, 16 level bits and 8 fade bits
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

// From a direction in this view, as right, down and forward, to the last one,
// and how far the eye has moved since, along the axes of the last view.
struct LastView { mat3 turn; vec3 step; };
LastView lastView() {
    if ((pc.fieldFlags & 2097152u) != 0u) return LastView(mat3(1.),vec3(0.)); // at rest nobody asks
    vec3 forward = normalize(pc.camTarget-pc.camPos), right = normalize(cross(forward,cam.camUp.xyz));
    vec3 before = normalize(cam.prevCamTarget.xyz-cam.prevCamPos.xyz), side = normalize(cross(before,cam.prevCamUp.xyz));
    mat3 last = transpose(mat3(side,cross(before,side),before));
    return LastView(last*mat3(right,cross(forward,right),forward),last*(pc.camPos-cam.prevCamPos.xyz));
}

// How far one could see through the splats of the last frame in the direction
// that this pixel looks in now, as a depth in this view. 0 for all the way,
// also where the last frame did not look. The splats have not moved, but the
// view may have. Without that a turn would leave the outlines of the last frame
// in the picture, as holes. A camera at rest looks through another part of each
// pixel in every frame, which is too little to ask elsewhere.
float seenThrough(ivec2 pixel, LastView from) {
    if ((pc.fieldFlags & 2097152u) != 0u) return levelDepth[lensIndex(pixel)]; // at rest
    if ((pc.fieldFlags & 1048576u) == 0u) return 0.; // no last frame to go by
    vec2 screen = vec2(pc.width,pc.height);
    float focal = screen.y/cam.prevCamPos.w;
    vec3 way = from.turn*vec3((vec2(pixel)+.5-.5*screen)/focal,1.);
    // A step of the eye moves near things more than far ones. So look far away
    // first, and then at the depth that was found.
    vec3 at = way;
    float deep = 0., z = 0., before = 0.;
    for (int k=0; k<3; ++k) {
        if (at.z <= 0. || way.z <= 0.) return 0.;
        vec2 q = .5*screen+at.xy/at.z*focal;
        if (any(lessThan(q,vec2(0.))) || any(greaterThanEqual(q,screen))) return 0.;
        float seen = levelDepth[lensIndex(ivec2(q))];
        before = z, z = (seen-from.step.z)/way.z;
        if (seen == 0. || z <= 0.) return 0.;
        deep = max(deep,z);
        if (from.step == vec3(0.)) return deep;
        at = from.step+z*way;
    }
    // Different trees each time, so there may be a gap between them that the
    // step has just opened.
    return abs(z-before) > .1*before+4. ? 0. : deep;
}

// Pass 29 fills the blocks.
void openBlocks(uint i) {
    uvec2 grid = blockGrid();
    if (!hasBlocks() || i >= grid.x*grid.y) return;
    ivec2 corner = 8*ivec2(i%grid.x,i/grid.x);
    float open = 0.;
    LastView from = lastView();
    for (int k=0; k<64; ++k) {
        ivec2 at = corner+ivec2(k & 7,k >> 3);
        if (at.x >= int(pc.width) || at.y >= int(pc.height)) continue;
        float front = abs(uintBitsToFloat(lens[lensIndex(at)].rg)), seen = seenThrough(at,from);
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
// height of the leaves in units of their spread, and that spread. Both functions
// are fitted to what the maps give on average for the trees in view, on eight
// places of the planet, for a sun 5 to 57 degrees high and views 10 and 26
// degrees down. up is the height of the viewer as the sine of its angle, high
// that of the sun, along the cosine between the two.
float crownSky(vec3 crown, float up) {
    up = max(0.,up);
    return exp(-.339*crown.x/(1.+exp(1.888*(crown.y-.285+(12.*up-3.91)*up/max(.5,crown.z)))));
}
float crownSun(vec3 crown, float up, float high, float along) {
    high = max(.05,high);
    float depth = .814*crown.y*high+.548*along+.344*sqrt(max(0.,1.-along*along))+2.678-.175*up+(.233*along-1.76)*high;
    float leaves = 12.*crown.x/pow(high,1.197)/(1.+exp(1.7*depth));
    return 1./sqrt(1.+2.*leaves); // crowns leave gaps, so more comes through than an even spread lets by
}
// A few Gaussians for a tree send back less light than its leaves, whose best
// lit ones also face the light. This makes up for it, with the maps as without,
// by the angle between viewer and sun. Measured against whole trees 700 m away.
float mergedCost(float along) { float turned = .5-.5*along; return turned*(1.-.45*turned); }
float mergedSun(float along) { return 1.03+.34*mergedCost(along); }
vec3 mergedSky(float along) { return vec3(1.005,1.06,1.085)+vec3(.24,.28,.24)*mergedCost(along); }

struct Run { uint instance, first, count; float margin; }; // 7-bit count, fine field flag, level, fade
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

bool isCloud(uint material);
vec3 rollPuff(uint material, vec3 at, float size, out float breath); // clouds.glsl
float canopyTransfer(vec3 p);
struct PlacedLevel { bool sheet; vec3 p, n, crown; mat3 cov; float alpha, spread; uint surface, material; };

// Place a splat. False if it is out of view, or behind what the camera rays
// met, or behind the splats of the last frame.
bool placeLevel(uint index, uint instance, float margin, bool group, bool fineField, float displayShare, out PlacedLevel s) {
    LevelSplat a = levelSplat[index];
    float breath;
    MeshInstance inst = meshInstances[instance];
    mat3 turn = transpose(mat3(inst.l2w0.xyz,inst.l2w1.xyz,inst.l2w2.xyz)); // rotation times scale
    s.p = turn*vec3(a.at[0],a.at[1],a.at[2]) + vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w);
    s.p += rollPuff(a.material,vec3(a.at[0],a.at[1],a.at[2]),sqrt(a.shape[0]+a.shape[3]+a.shape[5]),breath);
    // Low cover has two shapes, a survey sheet (3) or a group of
    // individual plants (4). Neither belongs in the distant canopy.
    bool lowCover = a.spread >= 3.;
    s.sheet = lowCover && a.spread < 4.;
    // Optional optical profile in the same 56-byte record. For ordinary
    // meshes the negative integer part carries the two band gains, the
    // fraction is half the original facing spread. Crown records have
    // unit spread and use the unused interval between 2 and 2.5.
    s.spread = a.spread < 0. ? 2.*fract(-a.spread) : min(1.,a.spread);
    // Trees of a tile face any way. In place of a direction they tell where in
    // the forest they are, see forest_density.h.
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
    // A negative margin carries the range of a survey overlapping its
    // fine instances. Never cull a group by the distance to its centre.
    if (margin < 0.) {
        if (!group) {
            float survey = smoothstep(.6,1.,length(d)/(-margin));
            displayShare *= fineField ? 1.-survey : survey;
            if (displayShare == 0.) return false;
        }
        margin = 40.;
    }
    if (!group && s.crown.z > 0. && !lowCover) {
        displayShare *= 1.-canopyTransfer(s.p);
        if (displayShare <= 0.) return false;
    }
    bool cloud = isCloud(s.material);
    // A group is only a proxy. Its center can be behind the camera while
    // some children are in view. Test the sides of the frustum in meters.
    if (group && cloud) {
        vec2 edge = .5*vec2(pc.width,pc.height)/focal;
        float radius = 4.2*depth;
        vec2 offset = abs(vec2(dot(d,right),dot(d,down)));
        return z > -radius && all(lessThanEqual(offset,edge*z+radius*sqrt(1.+edge*edge)));
    }
    if (z < .1) return false;
    vec2 slope = vec2(dot(d,right),dot(d,down))/z, screen = vec2(pc.width,pc.height), at = .5*screen+slope*focal;
    float reach = 2.*depth*focal/z+4.;
    bool outside = any(lessThan(at,vec2(-reach))) || any(greaterThan(at,screen+reach));
    if (outside && !cloud) return false;
    // Visible if any of nine blocks across its footprint is open that far.
    // A few single pixels could all lie on leaves with gaps between them.
    // Nine depth samples cannot rule out a broad patch of cloud between
    // them, particularly when the center is past the edge during a roll.
    if (hasBlocks() && !(cloud && (outside || reach > 32.))) {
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
    // Use the ellipse that splat_vertex.vert draws, including the shift
    // to the nearest edge for a large Gaussian centered outside the view.
    if (cloud && outside) {
        vec2 extent = 4.2*sqrt(max(vec2(.3),vec2(xx,yy)));
        if (any(greaterThan(abs(f.at*focal),.5*screen+extent))) return false;
    }
    // Its area counts where its ellipse is taken: seen along that ray.
    float slant = length(f.ray), facing = mix(abs(dot(s.n,f.ray))/slant,.5,s.spread), along = focal/f.scale;
    float shown = projectedArea(breath*a.area*scale2,facing,slant*along,along,focal);
    // Transfer area before extinction so overlapping crowns do not
    // acquire a second, full-strength layer during a page transition.
    float cover = shown*displayShare/(6.2831853*sqrt(max(1e-6,xx*yy-xy*xy)));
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
    bool fineField = (p.alone & (1u<<25)) != 0u;
    if (!placeLevel(group,p.instance,p.margin,(p.alone & 1u) == 0u,fineField,1.,unused)) return;
    uint slot = atomicAdd(runCount,1u);
    if (slot >= uint(run.length())) return;
    uint below = levelSplat[group].below, level = (p.alone >> 1 << 8) | (fineField ? 128u : 0u);
    run[slot] = (p.alone & 1u) != 0u ? Run(p.instance,group,1u | level,p.margin) : Run(p.instance,below >> 7,below & 127u | level,p.margin);
}

