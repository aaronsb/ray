// Clouds in the light of the sun. A map seen from the sun holds, for each ray
// of sunlight, how much cloud it crosses and where: the optical depth, and its
// mean place and spread along the ray. That gives the light at any point, the
// shadows on the land, and a soft copy of the clouds for mirrors. Heaps and
// towers have three numbers of a cell. The sheets above them share the fourth,
// or one mean place would lie between the two, where the air is clear.
// A cloud is matter in suspension: small particles held in a carrier. Its
// material is 0xffffffc0 plus a row of the table of substances, plus 16 for
// heaps, which roll and stand below the sheets. A row has the light scattered
// and the light absorbed for each unit of depth, in three colors, the mean
// cosines of a lobe forward and one back, light of its own, and the share of
// the lobe forward. No code here knows the name of any substance.
bool isCloud(uint material) { return (material & 0xffffffe0u) == 0xffffffc0u; }
bool isHeap(uint material) { return (material & 16u) != 0u; }
uint rowOf(uint material) { return min(material & 15u,7u); }
const uint standMaterial = 0xffffff00u; // distant forest, plus its color
const int cloudCells = 2048, softCells = 256; // the map, and its coarse level
// Then a finer map around the eye, which only land and water read: its corner and
// the size of a cell, none from high up, and the cells.
const int nearCells = 1024;
const int farCells = 512;
const uint farStart = uint(canopyCells*canopyCells+cloudCells*cloudCells+softCells*softCells);
const uint nearStart = farStart+1u+uint(farCells*farCells);
const vec2 nearFades = vec2(.55,.72); // of its reach, by the distance from the eye
const float cloudTop = 2600.; // over the base
const float highestCloud = 20400.; // as Weather::highest

// Chosen by eye on pictures of storms, see docs/cloud-figures.md. A heap is
// taken for a tower by its depth along the light and not by a name, since the
// shadow map cannot tell more.
const vec2 towerDepth = vec2(35.,90.); // optical depth: from here on, and fully
const float towerTail = .035;   // of the depth of a tower, what its bell curve lays before the sunny side
const float towerDark = .65;    // of the light from around, what its base loses
const float innerDark = .85;    // and its inner side, against the base
const vec2 innerDepth = vec2(4.,40.); // where the inner side begins, and is reached
const float ownNeighbors = 1.6; // the depth of a piece with what lies beside it
const float underLid = .7;      // sunlight that spreads below a sheet
const float lidLoss = .11, heapLoss = .12; // for each unit of depth, in the sheet and in the heap
const vec2 fromAbove = vec2(9000.,16000.); // eye heights at which all clouds show their lit tops

#include "cloud_between.glsl"
#include "cloud_cell.glsl"
#include "blend_cells.glsl"
bool sceneCasters();
bool sceneBlocks(vec3 p, vec3 sun);
vec3 airGain(vec3 p, vec3 sun);
vec3 airDayShare(float mu);
float airMu(vec3 p, vec3 sun);
float airHeight(vec3 p);
bool cloudy() { return cloudPlace.w > -1.e8; }

// What the map says on average, for places beyond it. Its fourth numbers are
// free: the first cell holds the cloud that a droplet has before it, the
// second the share of the sun that reaches the land.
float cloudMean(int which) { return canopy[canopyCells*canopyCells+which].w; }

float cloudsBetween(vec3 p) {
    p.xz -= vec2(standColor[1].w,standColor[2].w); // the wind carries the map along
    return cloudsBetween(airHeight(p),dot(p,cloudSun.xyz)+airRadius*cloudSun.y,highestCloud,airRadius);
}

// The fourth number of a cell holds the sheets above the heaps, see cloud_cell.glsl.
// The first two cells use it for something else.
uint sheetIn(ivec2 q, float number) { return eyeSet.w <= 0. || (q.y == 0 && q.x < 2) ? 0u : floatBitsToUint(number); }

// A complete sky needs no estimate beyond the map. For an open sky
// measure distance before the wind offset, in the frame of the eye.
// Use the current view for the fade. The physical map changes width
// in steps and keeps its own separate guard at the edges.
float cloudLocal(vec3 p) {
    return eyeSet.z > 0. ? 1. : localCloudShare(distance(p.xz,pc.camPos.xz),airHeight(pc.camPos));
}

// Cloud between a place and the sun, how dense it is there, and how thick all
// of it is along the light. known fades to 0 toward the edge of the map, or a
// line would show from high up, unless there are no clouds beyond it.
struct CloudAt { float above, density, spread, known, whole, veil, lid; }; // whole: the depth of all of it along the light, veil: how dense the sheets are, lid: the part of above that is sheets
CloudAt cloudToward(vec3 p, vec3 sun) {
    float local = cloudLocal(p);
    p.xz -= vec2(standColor[1].w,standColor[2].w); // the wind carries the map along
    sun = cloudSun.xyz; // of the map, since the sun may have moved on a little
    vec3 u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    vec2 at = (vec2(dot(p,u),dot(p,v))-cloudPlace.xy)/cloudPlace.z-.5;
    ivec2 c = ivec2(floor(at));
    vec2 f = at-vec2(c);
    float place = dot(p,sun), height = eyeSet.w > 0. ? airHeight(p) : 0., slope = sheetSlope(sun.y), all = 0.;
    CloudAt a = CloudAt(0.,0.,0.,0.,0.,0.,0.);
    vec2 inside = min(at,float(cloudCells)-at)/(.15*float(cloudCells));
    a.known = eyeSet.z > 0. ? 1. : local*smoothstep(0.,1.,min(inside.x,inside.y));
    if (any(lessThan(c,ivec2(0))) || any(greaterThanEqual(c,ivec2(cloudCells-1)))) return a;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec4 cell = canopy[canopyCells*canopyCells+q.y*cloudCells+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        uint sheet = sheetIn(q,cell.w);
        if (sheet != 0u) {
            float t = sheetSteps(sheet,height,slope), lid = w.x*w.y*sheetCrossed(sheet,height,slope);
            a.above += lid;
            a.lid += lid;
            a.veil += w.x*w.y*sheetDepth(sheet)*exp(-min(40.,.5*t*t))/(2.5066*sheetWide(sheet));
            a.whole += w.x*w.y*sheetDepth(sheet);
        }
        if (cell.x <= 0.) continue;
        float t = (place-cell.y)/cell.z;
        a.above += w.x*w.y*cell.x/(1.+exp(min(40.,1.7*t)));
        a.whole += w.x*w.y*cell.x;
        a.density += w.x*w.y*cell.x*exp(-.5*t*t)/(2.5066*cell.z);
        a.spread += w.x*w.y*cell.x*cell.z;
        all += w.x*w.y*cell.x;
    }
    if (all > 0.) a.spread /= all;
    return a;
}

// The share of direct sun that clouds let through to a place in the haze: all of
// them, and the sheets alone. Matte land also gets light that clouds pass on, see
// cloudShade().
// The outer map casts shadows into air and onto the surface. Interpolate
// the transmitted light of its cells. Combining depths first makes a
// single dark cloud fill the whole interval to the next one.
// The same cells carry a Gaussian along the sun ray. A reflected
// view needs its density here, while a shadow needs its integral ahead.
// Rough mirrors need the transmission of the whole column, matching
// the share stored in the coarse level of the detailed map.
const int cloudDensityHere = 0, cloudAhead = 1, cloudColumn = 2;
float outerCloud(vec3 p, float clear, float scale, int query) {
    vec4 grid = canopy[farStart];
    if (grid.z <= 0.) return clear;
    vec3 sun = cloudSun.xyz, u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    vec2 at = (vec2(dot(p,u),dot(p,v))-grid.xy)/grid.z-.5;
    vec2 inside = min(at,float(farCells-1)-at);
    float edge = min(inside.x,inside.y);
    if (edge <= 0.) return clear;
    ivec2 c = ivec2(floor(at));
    vec2 f = fract(at);
    float place = dot(p,sun), lit = 0.;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec4 cell = canopy[farStart+1u+uint(q.y*farCells+q.x)];
        vec2 w = mix(1.-f,f,vec2(o));
        if (query == cloudDensityHere) {
            if (cell.x <= 0.) continue;
            float t = (place-cell.y)/cell.z;
            lit += w.x*w.y*cell.x*exp(-.5*t*t)/(2.5066*cell.z);
        } else {
            float depth = query == cloudColumn ? cell.x : heapCrossed(cell.x,cell.y,cell.z,place);
            lit += w.x*w.y*exp(-scale*depth);
        }
    }
    return mix(clear,lit,smoothstep(0.,.15*float(farCells),edge));
}

float distantSun(vec3 p, float clear, float scale) {
    return outerCloud(p,clear,scale,cloudAhead);
}

float reflectedDensity(vec3 p, CloudAt cloud) {
    float density = cloud.density+cloud.veil;
    if (cloud.known >= 1. || eyeSet.z > 0.) return density;
    p.xz -= vec2(standColor[1].w,standColor[2].w);
    return mix(outerCloud(p,0.,0.,cloudDensityHere),density,cloud.known);
}

vec2 sunThroughClouds(vec3 p, vec3 sun) {
    float between = cloudy() ? cloudsBetween(p) : 0.;
    if (between <= 0.) return vec2(1.);
    CloudAt cloud = cloudToward(p,sun);
    // Clouds shade no air above them.
    float beyond = mix(cloudMean(1),1.,clamp((airHeight(p)-cloudPlace.w)/cloudTop,0.,1.));
    if (cloud.known < 1.) {
        p.xz -= vec2(standColor[1].w,standColor[2].w);
        beyond = distantSun(p,beyond,between);
    }
    return mix(vec2(beyond,1.),exp(-between*vec2(cloud.above,cloud.lid)),cloud.known);
}

// Light that has bounced for long inside a heap comes from all around, and the
// further in the wider. So the depth is that of the coarse level there, and
// near the lit surface that of the fine one, which keeps edges crisp. The coarse
// level knows heaps alone.
void widen(vec3 p, inout CloudAt cloud) {
    float cell = cloudPlace.z*float(cloudCells/softCells), near = 1.-smoothstep(500.,1500.,cell);
    if (near <= 0.) return; // from high up its cells are wider than clouds
    p.xz -= vec2(standColor[1].w,standColor[2].w);
    vec3 sun = cloudSun.xyz, u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    vec2 at = clamp((vec2(dot(p,u),dot(p,v))-cloudPlace.xy)/cell-.5,vec2(0.),vec2(float(softCells)-1.001));
    ivec2 c = ivec2(at);
    vec2 f = at-vec2(c);
    float place = dot(p,sun), above = 0., whole = 0.;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec4 heap = canopy[canopyCells*canopyCells+cloudCells*cloudCells+q.y*softCells+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        if (heap.x <= 0.) continue;
        whole += w.x*w.y*heap.x;
        above += w.x*w.y*heap.x/(1.+exp(clamp(1.7*(place-heap.y)/heap.z,-40.,40.)));
    }
    float inside = near*smoothstep(.2,3.,above), own = cloud.above-cloud.lid;
    cloud.whole = cloud.lid+mix(cloud.whole-cloud.lid,whole,inside);
    cloud.above = cloud.lid+mix(own,above,inside);
}

// How a puff has moved with the wind. It also rolls around its place on the
// bubble it sits on, small ones faster, and thins out and thickens again as
// droplets form. breath is how thick it is now.
vec3 rollPuff(uint material, vec3 at, float size, out float breath) {
    breath = 1.;
    float time = standColor[3].w;
    if (!isCloud(material) || time == 0.) return vec3(0.);
    if (!isHeap(material)) return vec3(standColor[1].w,0.,standColor[2].w);
    uint own = pcgHash(floatBitsToUint(at.x) ^ pcgHash(floatBitsToUint(at.z)));
    float around = 6.2831853*float(own >> 10 & 1023u)/1023., turned = 6.2831853*float(own & 1023u)/1023.+time*3.5/max(size,12.);
    breath = .82+.30*sin(.7*turned+around);
    return vec3(standColor[1].w,0.,standColor[2].w)+.42*size*exp(-size/160.)*vec3(cos(around)*cos(turned),.8*sin(turned),sin(around)*cos(turned));
}

// Share of the sun that one cell of a map lets through.
bool nearMap = false; // of the finer one
float cellLight(int i, int j, float place, float height) {
    vec4 cell = canopy[nearMap ? nearStart+1u+uint(j*nearCells+i) : uint(canopyCells*canopyCells+j*cloudCells+i)];
    return exp(-.7*(heapCrossed(cell.x,cell.y,cell.z,place)+sheetCrossed(sheetIn(ivec2(i,j),cell.w),height,sheetSlope(cloudSun.y))));
}

// Share of the sun that reaches the land. The light of nine cells is blended and
// not their depth: beside a thick cloud a mean of depths stays dark to the last
// bit, so its shadow would end along the cells and show their corners.
float cloudShade(vec3 p) {
    if (!cloudy()) return 1.;
    float local = cloudLocal(p);
    p.xz -= vec2(standColor[1].w,standColor[2].w); // the wind carries the map along
    vec3 sun = cloudSun.xyz, u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    vec2 across = vec2(dot(p,u),dot(p,v));
    float place = dot(p,sun), height = eyeSet.w > 0. ? airHeight(p) : 0.;
    // The finer map moves with the eye by steps. Its share does not, but goes by
    // the way from the eye to the place, so that no step shows.
    vec4 near = canopy[nearStart];
    float share = 0., fine = 1.;
    if (near.z > 0.) {
        vec2 off = p.xz-pc.camPos.xz+vec2(standColor[1].w,standColor[2].w), at = (across-near.xy)/near.z-.5;
        vec2 away = abs(vec2(dot(off,u.xz),dot(off,v.xz)))/(.5*near.z*float(nearCells)), inside = min(at,float(nearCells-1)-at);
        // On high mountains the map may end earlier.
        share = (1.-smoothstep(nearFades.x,nearFades.y,max(away.x,away.y)))*clamp(min(inside.x,inside.y)/32.-.1,0.,1.);
        if (share > 0.) {
            nearMap = true;
            fine = blendCells(at.x,at.y,place,height);
            nearMap = false;
        }
        if (share >= 1.) return fine;
    }
    vec2 at = (across-cloudPlace.xy)/cloudPlace.z-.5, inside = min(at,float(cloudCells)-at)/(.15*float(cloudCells));
    float known = eyeSet.z > 0. ? 1. : local*smoothstep(0.,1.,min(inside.x,inside.y));
    ivec2 c = ivec2(floor(at+.5));
    bool off = any(lessThan(c,ivec2(1))) || any(greaterThanEqual(c,ivec2(cloudCells-1)));
    float beyond = known < 1. ? distantSun(p,cloudMean(1),.7) : 1.;
    return mix(mix(beyond,off ? 1. : blendCells(at.x,at.y,place,height),known),fine,share);
}

vec3 lampGlow(vec3 p); // lamps.glsl
float lobe(float g, float c) { return (1.-g*g)/pow(1.+g*g-2.*g*c,1.5); }

#ifdef LAKES
// A rough mirror shows clouds that merge into each other, see cloudsAround(). It
// also spreads the light that they throw forward, by this factor on its cosine.
bool cloudsMerge = false;
CloudAt cloudMerged;
float cloudsRough = 1.;
#endif

// Light that a piece of a cloud sends to the camera. Particles throw most light
// forward, which lines a cloud before the sun with silver. Light that bounced
// several times goes any way and gets deeper into the cloud. Each round of the
// loop stands for more bounces (after Wrenninge and others, "Oz", 2013).
//
// p is the place that is seen. thick is how far the piece reaches along the
// light. From afar one stands for a whole cloud. Its middle lies deep inside,
// but from the side of the sun one sees no deeper than light gets. level is how
// flat it lies, 0 for a heap. Light leaves a heap at its sides, but a wide flat
// layer only above and below. own is the depth of the piece itself, for places
// that the map does not reach.
vec3 cloudLightAt(vec3 p, vec3 dir, float thick, float level, float own, uint row, CloudAt cloud) {
    vec4 a = suspension[3u*row], b = suspension[3u*row+1u], e = suspension[3u*row+2u];
    vec3 lost = a.rgb+b.rgb, kept = a.rgb/max(lost,vec3(1.e-4)); // of the light that meets a particle, the part that goes on
    vec3 sun, color;
    getSunLight(sun,color);
    color *= airGain(p,sun);
    // The weather map contains particles only. Check the incoming beam
    // against authored geometry for both visible and reflected clouds.
    // Skylight, local lamps and emission still reach the shaded volume.
    if (sceneCasters() && any(greaterThan(color,vec3(0.))) && sceneBlocks(p,sun))
        color = vec3(0.);
#ifdef LAKES
    if (!cloudsMerge && eyeSet.w > 0. && level < 1.) widen(p,cloud);
#else
    if (eyeSet.w > 0. && level < 1.) widen(p,cloud);
#endif
    vec3 up = standColor[4].w > 0. ? normalize(p+vec3(0.,airRadius,0.)) : vec3(0.,1.,0.);
    // At grazing incidence the map collapses kilometers of a sheet
    // into the same cell. Its depth along the sun cannot describe the
    // thickness above the visible surface. Use the sheet's own depth
    // until the sun rises clear of the slope limit in sheetSteps().
    if (level > 0. && eyeSet.z <= 0.) {
        float slope = sheetSlope(0.);
        cloud.known *= mix(1.,smoothstep(slope,3.*slope,dot(sun,up)),level);
    }
    float tilt = dot(dir,up), c = dot(dir,sun);
    own *= ownNeighbors*abs(tilt); // straight down
    float above = mix(mix(cloudMean(0),own*(tilt > 0. ? .85 : .1),level),cloud.above,cloud.known), whole = mix(mix(2.*cloudMean(0),own,level),cloud.whole,cloud.known);
    // The map knows one middle and one spread for a tower. The tail of that bell
    // would lay some of its great depth before the side in the sun.
    float mass = eyeSet.w > 0. ? (cloud.whole-cloud.lid)*cloud.known*(1.-level) : 0., bias = towerTail*mass*smoothstep(towerDepth.x,towerDepth.y,mass);
    float sheet = cloud.lid*cloud.known*(1.-level), heap = max(0.,above-sheet); // what sheets take away stays
    above = sheet+heap*heap/max(1.e-3,heap+bias);
    // Light cannot bounce often where there is little to bounce on.
    float many = 1.-level*exp(-1.5*whole), slab = level*smoothstep(4.,9.,whole);
    float all = mix(1.,min(1.,thick*thick/max(1.,cloud.spread*cloud.spread)),cloud.known);
    if (thick > 0.) above = mix(above,min(above,1.+sheet),all*(1.-slab)*smoothstep(0.,.4,-c));
    // From above all clouds one sees their lit tops, however much lies below. The
    // map only knows the middle of all layers together.
    if (eyeSet.w > 0.) above = mix(above,min(above,1.),mix(.7,1.,level)*smoothstep(0.,.25,-tilt)*smoothstep(fromAbove.x,fromAbove.y,airHeight(pc.camPos)));
    vec3 sum = vec3(0.), left = kept, seen = lost*above;
    float back = lobe(b.w,c), g = a.w, part = 1., depth = 1.;
#ifdef LAKES
    if (cloudsMerge) {
        g *= cloudsRough;
        back = lobe(b.w*cloudsRough,c);
    }
#endif
    for (int i=0; i<5; ++i) {
        sum += left*part*exp(-depth*seen)*min(6.,mix(back,lobe(g,c),e.w));
        part *= i == 0 ? .62*many : .62;
        depth *= .32;
        g *= .55;
        left *= kept;
    }
    // After very many bounces a thick cloud throws most of the light back, or
    // what its particles leave of it (van de Hulst).
    vec3 like = sqrt((1.-kept)/max(vec3(1.e-4),1.-kept*a.w)), throws = (1.-like)*(1.-.139*like)/(1.+1.17*like);
    vec3 far = 1.4*clamp(.5-.7*c,0.,1.)*many*exp(-.28*seen)*throws;
    float deep = 0., through = 1., high = max(0.,dot(sun,up));
    if (slab > 0.) {
        // Two streams: the share of light that a layer lets through.
        float k = .75*(1.-a.w);
        deep = smoothstep(.3,.7,above/max(.01,whole));
        through = 1./(1.+k*above);
        vec3 worn = exp(-sqrt(3.*max(vec3(0.),(1.-kept)*(1.-kept*a.w)))*above);
        far = mix(far,3.1*max(.05,high)*mix((1.-1./(1.+k*whole))*throws*through,through*worn,deep),slab);
    }
    // Blue from the sky above, dimmer near the base, and some light from below.
    float rise = clamp(((standColor[4].w > 0. ? airHeight(p) : p.y)-cloudPlace.w)/900.,0.,1.);
    vec3 day = vec3(1.), tint = mix(kept,throws,many);
    if (standColor[4].w > 0.) day = airDayShare(airMu(p,sun));
    float open = mix(mix(.42,1.05,rise),mix(1.05,.25+.8*through,deep),slab);
    vec3 around = day*pc.skyAmbient*vec3(.62,.80,1.08)*open + .035*color*vec3(1.,.9,.65)*(1.-rise);
    // Below a sheet that is not its own, a heap gets the light that the sheet
    // lets through in place of the sky, and the ground has less to send back.
    // The heap itself takes that light away further in, which gives it relief.
    if (cloud.lid > 0. && level < 1.) {
        float lid = cloud.lid*cloud.known*(1.-level), less = 1./(1.+lidLoss*lid), own = max(0.,(cloud.above-cloud.lid)*cloud.known-bias);
        around = mix(around,around*less+underLid*open*high*less/(1.+heapLoss*own)*color,1.-exp(-lid));
    }
    // So much cloud as in a thunderstorm leaves its base and its inner side dark.
    if (mass > 0.) around *= 1.-towerDark*max(1.-rise,innerDark*smoothstep(innerDepth.x,innerDepth.y,(cloud.above-cloud.lid)*cloud.known-bias))*smoothstep(towerDepth.x,towerDepth.y,mass);
    return .135*color*(sum+far) + tint*(around+.22*lampGlow(p)) + e.rgb;
}

// Projected splats ask for their own sample. Rays that already know
// the density pass that sample to cloudLightAt directly.
vec3 cloudLight(vec3 p, vec3 dir, float thick, float level, float own, uint row) {
    vec3 sun, color;
    getSunLight(sun,color);
#ifdef LAKES
    CloudAt cloud = cloudsMerge ? cloudMerged : cloudToward(p,sun);
#else
    CloudAt cloud = cloudToward(p,sun);
#endif
    return cloudLightAt(p,dir,thick,level,own,row,cloud);
}

// The clouds along a ray that left the scene: their light, and the share of
// the sky that shows between.
vec4 cloudSpan(vec3 from, vec3 dir, float low, float high, float most, int steps, bool sheets, uint row) {
    float a = (low-from.y)/dir.y, b = (high-from.y)/dir.y;
    float near = max(0.,min(a,b)), far = min(most,max(a,b));
    if (far <= near) return vec4(0.,0.,0.,1.);
    vec3 sun, color, light = vec3(0.);
    getSunLight(sun,color);
    float size = (far-near)/float(steps), left = 1.;
    for (int i=0; i<steps && left>.02; ++i) {
        vec3 p = from+(near+size*(float(i)+rand()))*dir;
        CloudAt cloud = cloudToward(p,sun);
        // The map tells how dense a sheet is along the light.
        float density = sheets ? cloud.veil : cloud.density;
        if (density < 1.e-5) continue;
        float through = exp(-density*size);
        light += left*(1.-through)*cloudLightAt(p,dir,0.,sheets ? 1. : 0.,8.,row,cloud);
        left *= through;
    }
    return vec4(light,left);
}
// First the heaps and then the sheets above them, or the other way round for a
// ray that looks down.
vec4 cloudsAlong(vec3 from, vec3 dir) {
    if (!cloudy() || abs(dir.y) < 1.e-3) return vec4(0.,0.,0.,1.);
    uint rows = uint(max(0.,eyeSet.w-1.));
    vec4 heaps = cloudSpan(from,dir,cloudPlace.w,cloudPlace.w+cloudTop,70000.,40,false,rows >> 4);
    if (eyeSet.w <= 0.) return heaps;
    vec4 sheets = cloudSpan(from,dir,cloudPlace.w,highestCloud,150000.,24,true,rows & 15u);
    vec4 first = dir.y > 0. ? heaps : sheets, last = dir.y > 0. ? sheets : heaps;
    return vec4(first.rgb+first.a*last.rgb,first.a*last.a);
}
