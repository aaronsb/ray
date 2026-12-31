// The air of the Earth, up to 100 km. Molecules scatter blue light and thin
// out over 8 km, haze scatters all light and thins out over 1.2 km, and ozone
// absorbs orange light near 25 km. air_tables.h makes three tables at the
// start. Before each frame, pass 35 adds up the shade of the clouds along lines
// that leave the eye, see shafts.glsl. Then pass 30 follows the light along one
// ray for each block of 8 x 8 pixels, and for a map of the sky that mirrors see.
#include "shafts.glsl"
#include "../air_way.glsl"
const float airTop = 100000.;
// The density relative to Earth, sky ratio, reference sunlight and
// ground visibility travel with the tables in the Canopy buffer.
const vec3 airBlue = vec3(5.802e-6,13.558e-6,33.1e-6), airOzone = vec3(1.9e-6,1.6e-6,.17e-6); // over the red, green and blue of a screen
const int airWide = 256, airHigh = 64, airBounce = 32;
const uvec2 skyGrid = uvec2(192u,108u), airMost = uvec2(480u,271u);
const uint airStart = nearStart+1u+uint(nearCells*nearCells); // blocks, then the tables, then the map
const uint airTable = airStart+airMost.x*airMost.y*uint(airSlices/2), dayTable = airTable+uint(airWide*airHigh+airBounce*airBounce);
const uint skyStart = dayTable+uint(airBounce);
// After the map of the sky, where hills keep the sun away: four grids around
// the camera, each four times as wide as the last. A cell holds the height
// that the shadow of the hills reaches. First comes the middle, the size of
// the finest cell, and the height of the highest shadow, or 0 if there is none.
const int hillSide = 256, hillGrids = 4;
const uint hillStart = skyStart+skyGrid.x*skyGrid.y;
// Last the running sums of the shade, two cells for each place on a line.
const uint shaftStart = hillStart+1u+uint(hillSide*hillSide*hillGrids);
struct HillTop { float height, cell, beyond; }; // beyond: 0 where the map knows it, 1 past its end
HillTop hillTop(vec2 p) {
    vec4 place = canopy[hillStart];
    vec2 off = p-place.xy;
    float cell = place.z, reach = max(abs(off.x),abs(off.y));
    int grid = 0;
    while (grid < hillGrids-1 && reach > cell*float(hillSide/2-2)) { cell *= 4.; ++grid; }
    vec2 at = clamp(off/cell+float(hillSide/2),vec2(0.),vec2(float(hillSide)-1.001));
    ivec2 c = ivec2(at);
    vec2 f = at-vec2(c);
    uint i = hillStart+1u+uint(grid*hillSide*hillSide+c.y*hillSide+c.x);
    HillTop top;
    top.height = mix(mix(canopy[i].x,canopy[i+1u].x,f.x),mix(canopy[i+uint(hillSide)].x,canopy[i+uint(hillSide)+1u].x,f.x),f.y);
    top.cell = cell;
    top.beyond = grid == hillGrids-1 ? smoothstep(.40,.49,reach/(cell*float(hillSide))) : 0.;
    return top;
}
// The edge widens a little with the cells and hides them.
float hillEdge(float cell) { return 1.+.25*cell; }
#include "hill_query.glsl"
float hillShade(vec3 p, out bool sure) {
    sure = false;
    if (canopy[hillStart].w == 0.) return 1.;
    HillTop top = hillTop(p.xz);
    float above = p.y-top.height, edge = hillEdge(top.cell);
    sure = hillCertain(above,top.cell,top.height,top.beyond);
    return mix(smoothstep(-edge,edge,above),1.,top.beyond);
}
float hillShade(vec3 p) { bool sure; return hillShade(p,sure); }
uvec2 airGrid() { return min((uvec2(pc.width,pc.height)+7u)/8u+1u,airMost); }

// Height over the sea, exact also where the Earth bends away.
float airHeight(vec3 p) {
    float more = dot(p,p)+2.*airRadius*p.y;
    return more/(sqrt(airRadius*airRadius+more)+airRadius);
}
vec3 airLayers(float h) { return airThick*vec3(exp(-max(h,0.)/8000.),exp(-max(h,0.)/1200.),ozoneAt(h)); }

vec3 airRead(uint start, ivec2 size, vec2 at) {
    at = clamp(at,vec2(0.),vec2(size)-1.001);
    ivec2 c = ivec2(at);
    vec2 f = at-vec2(c);
    uint i = start+uint(c.y*size.x+c.x);
    return mix(mix(canopy[i].rgb,canopy[i+1u].rgb,f.x),mix(canopy[i+uint(size.x)].rgb,canopy[i+uint(size.x)+1u].rgb,f.x),f.y);
}
// Share of the sun at a height, where mu is the sine of the sun's height.
vec3 airSun(float h, float mu) {
    h = clamp(h,0.,airTop);
    float r = airRadius+h, rho = sqrt(h*(2.*airRadius+h)), far = sqrt(airTop*(2.*airRadius+airTop)), least = airTop-h;
    float d = -r*mu+sqrt(max(0.,r*mu*r*mu+(airTop-h)*(2.*airRadius+airTop+h)));
    vec2 at = vec2((d-least)/(rho+far-least),rho/far)*vec2(airWide-1,airHigh-1);
    return airRead(airTable,ivec2(airWide,airHigh),at)*smoothstep(-.005,.005,mu+rho/r);
}
// The sine of the sun's height at a place, which changes around the ball.
float airMu(vec3 p, vec3 sun) { return (airRadius*sun.y+dot(p,sun))/(airRadius+max(airHeight(p),0.)); }
// The scene gives the light of the sun as it reaches the ground. On a planet
// that is where the scene started, or it would never get dark. High places
// get more of it, and get it whiter.
vec3 airGround(vec3 sun) { return gasScatter.w > 0. || airThick != 1. ? referenceSun.rgb : max(vec3(1.e-3),airSun(0.,standColor[4].w > 0. ? standColor[4].w : sun.y)); }
// Downwelling sky light, excluding direct ground reflection.
vec3 airDay(float mu) {
    float x = clamp(.5+.5*mu,0.,1.)*float(airBounce-1);
    uint i = min(uint(x),uint(airBounce-2));
    return mix(canopy[dayTable+i].rgb,canopy[dayTable+i+1u].rgb,x-float(i));
}
// The same against the day at the start.
vec3 airDayShare(float mu) {
    if (gasScatter.w > 0.) return airDay(mu)/referenceDay.rgb;
    return airSkyShare*airDay(mu)/max(vec3(1.e-8),airDay(standColor[4].w));
}
vec3 airGain(vec3 p, vec3 sun) { return airSun(airHeight(p),airMu(p,sun))/airGround(sun); }

// Distances of the steps for the map of the sky: dense near the camera. From
// space they start where the air does.
vec2 airSpan() {
    float h = max(1.,airHeight(pc.camPos)), first = max(0.,h-airTop);
    return vec2(first,sqrt(h*(2.*airRadius+h))+sqrt(airTop*(2.*airRadius+airTop))-first);
}
float airDistance(vec2 span, float x) { return span.x+span.y*x*x*x; }
// From this height on each pixel follows the air on its own ray, see airLight(),
// and nobody reads what is kept for blocks of pixels.
const float airOwnRays = 15000.;
bool fromHigh() { return airHeight(pc.camPos) > airOwnRays; }

// ---- Shade of the clouds along lines that leave the eye.

// The lines of this frame in the map of clouds: where the eye is, how they fan
// out from there, and the distances of their samples.
struct Shafts { vec3 u, v; vec2 eye; ShaftFan fan; ShaftReach reach; };
vec2 shaftCorner(Shafts s, float x, float y) {
    vec3 dir = getCameraRay(vec2(x,y)).direction;
    return vec2(dot(dir,s.u),dot(dir,s.v));
}
Shafts shaftsNow() {
    Shafts s;
    vec3 sun = cloudSun.xyz, eye = pc.camPos-vec3(standColor[1].w,0.,standColor[2].w);
    s.u = normalize(cross(vec3(1.e-4,1.,0.),sun));
    s.v = cross(sun,s.u);
    s.eye = vec2(dot(eye,s.u),dot(eye,s.v))-cloudPlace.xy;
    float half_ = .5*float(cloudCells)*cloudPlace.z;
    s.reach = shaftReach(distance(s.eye,vec2(half_)),half_);
    const float least = -shaftMargin, most = 1.+shaftMargin;
    s.fan = shaftFan(shaftCorner(s,least,least),shaftCorner(s,most,least),shaftCorner(s,most,most),shaftCorner(s,least,most));
    return s;
}
// What is gone of the sun at eight heights over one place of the map. Beyond
// the map it is the mean, and ends within the heaps.
ShadeSum shadeBeyond() {
    float dark = 1.-(eyeSet.z > 0. ? 1. : cloudMean(1));
    ShadeSum s;
    s.low = dark*(1.-clamp(shadeLow/cloudTop,0.,1.));
    s.high = dark*(1.-clamp(shadeHigh/cloudTop,0.,1.));
    return s;
}
ShadeSum shadeAt(Shafts s, vec2 at) {
    ShadeSum here = shadeBeyond();
    vec2 cell = at/cloudPlace.z-.5, inside = min(cell,float(cloudCells)-cell)/(.15*float(cloudCells));
    ivec2 c = ivec2(floor(cell));
    if (any(lessThan(c,ivec2(0))) || any(greaterThanEqual(c,ivec2(cloudCells-1)))) return here;
    vec2 f = cell-vec2(c);
    vec4 low = vec4(0.), high = vec4(0.);
    float slant = max(.06,cloudSun.y);
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec4 one = canopy[canopyCells*canopyCells+q.y*cloudCells+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        if (one.x <= 0.) continue;
        // Each cell on its own, as in cloudToward(). Its neighbor may hold a cloud
        // far in front. The height is that over the place of its middle.
        float middle = airHeight((at.x+cloudPlace.x)*s.u+(at.y+cloudPlace.y)*s.v+one.y*cloudSun.xyz)-cloudPlace.w, wide = slant*one.z;
        low += depthOver(w.x*w.y*one.x,(shadeLow-middle)/wide);
        high += depthOver(w.x*w.y*one.x,(shadeHigh-middle)/wide);
    }
    low = 1.-exp(-low);
    high = 1.-exp(-high);
    float known = eyeSet.z > 0. ? 1. : smoothstep(0.,1.,min(inside.x,inside.y));
    here.low = mix(here.low,low,known);
    here.high = mix(here.high,high,known);
    return here;
}
// How many steps read the map directly, from the eye on.
int directNow() { return shaftDirect(airMu(pc.camPos,cloudSun.xyz)); }
// Pass 35: one group of 256 for each line. Each takes two samples, and all
// together turn them into running sums.
shared vec4 lowSums[256], highSums[256];
void sumShafts() {
    if (!cloudy() || fromHigh() || directNow() == airSlices) return;
    uint line = gl_WorkGroupID.x, lane = gl_LocalInvocationIndex, start = shaftStart+2u*line*uint(shaftSamples+1);
    Shafts s = shaftsNow();
    float angle = s.fan.from+s.fan.turn*float(line);
    vec2 way = vec2(cos(angle),sin(angle));
    ShadeSum two[2];
    for (int k=0; k<2; ++k) {
        float from = shaftPlace(s.reach,float(2u*lane+uint(k))/float(shaftSamples)), to = shaftPlace(s.reach,float(2u*lane+uint(k)+1u)/float(shaftSamples));
        two[k] = shadeAt(s,s.eye+.5*(from+to)*way);
        two[k].low *= to-from;
        two[k].high *= to-from;
    }
    lowSums[lane] = two[0].low+two[1].low;
    highSums[lane] = two[0].high+two[1].high;
    barrier();
    for (uint bit=0u; bit<8u; ++bit) {
        if ((lane >> bit & 1u) != 0u) {
            uint before = (lane >> bit << bit)-1u;
            lowSums[lane] += lowSums[before];
            highSums[lane] += highSums[before];
        }
        barrier();
    }
    if (lane == 0u) canopy[start] = canopy[start+1u] = vec4(0.);
    uint at = start+4u*lane+2u;
    canopy[at] = lowSums[lane]-two[1].low;
    canopy[at+1u] = highSums[lane]-two[1].high;
    canopy[at+2u] = lowSums[lane];
    canopy[at+3u] = highSums[lane];
}

// A view ray among the lines.
struct Shaft { Shafts all; float line, across; float at; ShadeSum sum; };
ShadeSum shaftSum(Shaft s, float r) {
    float x = shaftWhere(s.all.reach,r)*float(shaftSamples), f = fract(s.line);
    uint k = min(uint(x),uint(shaftSamples-1)), i = uint(s.line);
    float from = shaftPlace(s.all.reach,float(k)/float(shaftSamples)), to = shaftPlace(s.all.reach,float(k+1u)/float(shaftSamples)), g = clamp((r-from)/(to-from),0.,1.);
    ShadeSum sum = ShadeSum(vec4(0.),vec4(0.));
    for (uint q=0u; q<4u; ++q) {
        uint at = shaftStart+2u*((i+(q & 1u))%uint(shaftLines)*uint(shaftSamples+1)+k+(q >> 1));
        float w = ((q & 1u) == 0u ? 1.-f : f)*((q >> 1) == 0u ? 1.-g : g);
        sum.low += w*canopy[at];
        sum.high += w*canopy[at+1u];
    }
    float last = s.all.reach.start+s.all.reach.size, over = r < s.all.reach.start ? r-s.all.reach.start : max(0.,r-last);
    if (over != 0.) {
        ShadeSum beyond = shadeBeyond();
        sum.low += over*beyond.low;
        sum.high += over*beyond.high;
    }
    return sum;
}
Shaft shaftAlong(vec3 dir) {
    Shaft s;
    if (!cloudy()) return s;
    s.all = shaftsNow();
    vec2 way = vec2(dot(dir,s.all.u),dot(dir,s.all.v));
    s.line = shaftLine(s.all.fan,way);
    s.across = length(way);
    s.at = -1.; // no sum yet
    s.sum = ShadeSum(vec4(0.),vec4(0.));
    return s;
}
// The mean share of the sun that heaps leave on the ray from a to b, between two
// heights. It keeps the sum at b for the next stretch.
float shaftLight(inout Shaft s, float a, float b, float from, float to) {
    if (!cloudy()) return 1.;
    float first = a*s.across, r = b*s.across, least = cloudPlace.z, size = r-first;
    if (s.at != first) s.sum = shaftSum(s,first);
    ShadeSum end = shaftSum(s,r), start = s.sum;
    s.sum = end;
    s.at = r;
    if (size < least) {
        // Too short to tell from rounding, as in views along the light.
        first = max(0.,r-.5*(size+least));
        start = shaftSum(s,first);
        end = shaftSum(s,first+least);
        size = least;
    }
    ShadeWeights w = shadeWeights(from-cloudPlace.w,to-cloudPlace.w,highestCloud-cloudPlace.w);
    return 1.-clamp((dot(w.low,end.low-start.low)+dot(w.high,end.high-start.high))/size,0.,1.);
}

// Light that the air between two distances sends back along a ray, for the
// share of the sun it gets. left is what still comes through.
vec3 airStep(vec3 p, vec3 dir, float distanceM, vec3 sun, float lit, inout vec3 left) {
    float c = dot(dir,sun), g = .8;
    float h = airHeight(p), mu = airMu(p,sun);
    vec3 blue, lost;
    float haze = 0.;
    if (gasScatter.w > 0.) {
        if (h >= airTop) return vec3(0.);
        float density = exp(-max(0.,h)/gasScatter.w);
        blue = gasScatter.rgb*density;
        lost = blue+gasAbsorb.rgb*density+1.e-12;
    } else {
        vec3 layer = airLayers(h);
        if (layer.x < 1.e-6 && layer.z <= 0.) return vec3(0.);
        haze = canopyPlace.w*layer.y;
        blue = airBlue*layer.x;
        lost = blue+haze+airOzone*layer.z+1.e-12;
    }
    vec3 once = blue*.0596831*(1.+c*c)+.9*haze*.1193662*((1.-g*g)*(1.+c*c))/((2.+g*g)*pow(1.+g*g-2.*g*c,1.5));
    vec3 more = airRead(airTable+uint(airWide*airHigh),ivec2(airBounce),vec2(.5+.5*mu,clamp(h/airTop,0.,1.))*float(airBounce-1));
    vec3 through = exp(-lost*distanceM);
    vec3 light = left*(1.-through)/lost*(once*airSun(h,mu)*lit+(blue+.9*haze)*more*mix(.6,1.,lit));
    left *= through;
    return light;
}

vec3 airBetween(vec3 dir, float a, float b, vec3 sun, float lit, inout vec3 left) {
    return airStep(pc.camPos+.5*(a+b)*dir,dir,b-a,sun,lit,left);
}

// A ray on its way through the shade of clouds and hills: how high it is, how
// far over the shadow of the hills, and whether it has left their map.
struct AirPath { Shaft shaft; float height, y, over; bool past; };
const float farOver = 1.e5; // over all hills, where nobody has to look
AirPath airPath(vec3 dir, float from) {
    AirPath path;
    vec3 p = pc.camPos+from*dir;
    path.height = airHeight(p);
    path.y = p.y;
    path.over = farOver;
    path.past = canopy[hillStart].w == 0.;
    return path;
}
// The mean share of the sun that hills leave between two places on the ray.
float hillsAlong(vec3 dir, float a, float b, inout AirPath path) {
    if (path.past) return 1.;
    float y = pc.camPos.y+b*dir.y, low = min(y,path.y), lit = 0.;
    path.y = y;
    if (low > canopy[hillStart].w+200.) { path.over = farOver; return 1.; }
    if (path.over == farOver) path.over = pc.camPos.y+a*dir.y-hillTop(pc.camPos.xz+a*dir.xz).height;
    // Ridges are narrow, so each step looks at four places.
    for (int k=1; k<=4; ++k) {
        vec3 p = pc.camPos+mix(a,b,.25*float(k))*dir;
        HillTop top = hillTop(p.xz);
        float over = p.y-top.height;
        lit += .25*mix(meanAbove(path.over,over,hillEdge(top.cell)),1.,top.beyond);
        path.over = over;
        path.past = top.beyond == 1.;
    }
    return lit;
}
// The mean share of the sun that clouds leave between two places, from points on
// the way: all clouds, and the sheets alone.
vec2 cloudsAt(vec3 dir, float a, float b, vec3 sun, int points) {
    vec2 lit = vec2(0.);
    for (int k=0; k<points; ++k) lit += sunThroughClouds(pc.camPos+mix(a,b,(float(k)+.5)/float(points))*dir,sun)/float(points);
    return lit;
}
// The light of a stretch of the ray in that shade, from so many points on it, or
// from the sums with none.
vec3 airShaded(vec3 dir, float a, float b, vec3 sun, int points, inout AirPath path, inout vec3 left) {
    float height = airHeight(pc.camPos+b*dir), lit = 1.;
    if (cloudy()) {
        float up = points > 0 ? 1. : shaftUp(path.height-cloudPlace.w,height-cloudPlace.w);
        vec2 seen = up > 0. || eyeSet.w > 0. ? cloudsAt(dir,a,b,sun,points > 0 ? points : sheetPoints) : vec2(1.);
        lit = seen.x;
        if (up < 1.) lit = mix(shaftLight(path.shaft,a,b,path.height,height)*seen.y,seen.x,up);
    }
    lit *= hillsAlong(dir,a,b,path);
    int steps = airSteps(a,path.height,height,airTop,points);
    path.height = height;
    vec3 light = vec3(0.);
    float start = a;
    for (int i=1; i<=steps; ++i) {
        float end = i == steps ? b : mix(a,b,float(i)/float(steps));
        light += airBetween(dir,start,end,sun,lit,left);
        start = end;
    }
    return light;
}
// What the tables give for a sun of 1, in the units of the scene.
vec3 airScale(out vec3 sun) {
    vec3 color;
    getSunLight(sun,color);
    return .85*3.14159265*color/airGround(sun);
}

// Exposure adapts like an eye: it rises below a closed canopy and falls in
// the glare of snow at noon. Ordinary daylight stays as it is. The last picture
// tells how bright this one will be. A correction by hand comes on top.
bool lampLit(); // lamps.glsl
float distantLit(vec3 dir); // distant.glsl
#include "exposure.glsl"
float groundDiscriminant(vec3 dir, float along, float over) {
    // Far away the squared range dwarfs the radius. Measure the distance
    // from the ray to the center instead, keeping precision near the limb.
    if (over < 4.*airRadius*airRadius) return along*along-over;
    vec3 offset = cross(pc.camPos+vec3(0.,airRadius,0.),dir);
    return airRadius*airRadius-dot(offset,offset);
}

// The least light that a white pixel stands for. White tells nothing about how
// bright a place is, and with an exposure for the night all that the sun lights
// is white. So whoever turns from the stars to a planet in the sun would be
// blinded for good. This knows the sun, the planet from far above and the balls
// beyond it.
float leastLight(vec3 dir, float height) {
    vec3 sun, color;
    getSunLight(sun,color);
    if (distance(dir,sun) < pc.sunAngularRadius) return 20.;
    float level = airRadius*dir.y+dot(pc.camPos,dir), over = height*(2.*airRadius+height), inside = groundDiscriminant(dir,level,over);
    if (groundless != 0u || level >= 0. || inside <= 0.) return distantLit(dir);
    // Dark land in the sun, as in airSeen(). Snow and clouds are brighter.
    return .08*max(0.,airMu(pc.camPos+over/(sqrt(inside)-level)*dir,sun))*dot(color,vec3(.25,.65,.10));
}
// Once per meter update on a sparse view. Test the same central ray and
// local datum as the picture. Only coverage changes, never measured colour.
float subjectCoverage(float lit, float height, float rows) {
    vec3 dir = getCameraRay(vec2(.5)).direction;
    float level = airRadius*dir.y+dot(pc.camPos,dir), over = height*(2.*airRadius+height);
    if (level >= 0. || over <= 0.) return lit;
    float inside = groundDiscriminant(dir,level,over);
    if (inside <= 0.) return lit;
    float radius = airRadius/(sqrt(over)*cam.prevCamPos.w); // projected radius in frame heights
    vec3 hit = pc.camPos+over/(sqrt(inside)-level)*dir;
    vec3 up = normalize(hit+vec3(0.,airRadius,0.)), sun, light;
    getSunLight(sun,light);
    light *= max(0.,dot(up,sun));
    if ((pc.fieldFlags & directionalFlag) != 0u) {
        Light other = lights[pc.numLights];
        light += other.color*other.intensity*max(0.,dot(up,normalize(other.direction)));
    }
    return exposureSubject(lit,radius*rows,2.*radius,inside/(airRadius*airRadius),dot(light,vec3(.25,.65,.10)));
}

// The sparse display meter can miss a sunlit arc only a few pixels
// thick. Sample the tangent column on the visible part of the rim
// before tone mapping. The air density near a tangent at radius r
// varies as exp(-x*x/(2*r*H)), giving a length of sqrt(2*pi*r*H).
// This estimates highlights for the meter only, once per update.
float rimLight(float height) {
    vec3 eye = pc.camPos+vec3(0.,airRadius,0.);
    vec3 up = normalize(eye), forward = normalize(pc.camTarget-pc.camPos);
    vec3 right = normalize(cross(forward,cam.camUp.xyz)), vertical = cross(right,forward);
    float H = gasScatter.w > 0. ? gasScatter.w : 8000.;
    float radius = airRadius+min(1.5*H,.5*airTop);
    float ratio = radius/(airRadius+height), along = sqrt(max(0.,1.-ratio*ratio));
    float range = (airRadius+height)*along;
    float halfWay = sqrt(1.5707963*radius*H);
    vec3 u = cross(up,right);
    if (dot(u,u) < .01) u = cross(up,vertical);
    u = normalize(u);
    vec3 v = cross(up,u), sun, scale = airScale(sun);
    vec2 halfFrame = .5*cam.prevCamPos.w*vec2(float(pc.width)/float(pc.height),1.);
    float peak = 0.;
    for (int i=0; i<16; ++i) {
        float a = 6.2831853*float(i)/16.;
        vec3 dir = ratio*(u*cos(a)+v*sin(a))-along*up;
        vec2 ndc = abs(vec2(dot(dir,right),dot(dir,vertical)))/halfFrame;
        float inside = smoothstep(0.,.1,dot(dir,forward)-max(ndc.x,ndc.y));
        if (inside <= 0.) continue;
        vec3 left = vec3(1.);
        vec3 value = scale*airBetween(dir,range-halfWay,range+halfWay,sun,1.,left);
        peak = max(peak,inside*max(value.r,max(value.g,value.b)));
    }
    return peak;
}

void adaptEye() {
    if (eyeSet.y > 0. || show != 0u) { standColor[0].w = eyeSet.x; return; } // a painted picture tells it nothing
    float now = standColor[0].w > 0. ? standColor[0].w : 1.;
    float height = max(airHeight(pc.camPos),0.), night = 0.;
    float thin = height; // where the air of the Earth is as thin
    if (airThick < 1.) {
        float scaleHeight = gasScatter.w > 0. ? gasScatter.w : 8000.;
        thin = min(height-scaleHeight*log(max(airThick,1.e-30)),1.e6+height);
    }
    if (airThick == 0.) thin = 1.e6+height;
    if (standColor[4].w > 0.) { // on a planet
        vec3 sun, any;
        getSunLight(sun,any);
        night = nightAt(degrees(acos(clamp(airMu(pc.camPos,sun),-1.,1.))-1.5707963-atan(sqrt(height*(2.*airRadius+height)),airRadius)),thin);
    }
    // Lamps make it worth seeing in the dark, whatever the sun does.
    float most = lampLit() ? exposureNight : exposureMost(night), least = lampLit() ? 1.e-7 : exposureLeast(night);
    vec2 sum = vec2(0.), seen = vec2(0.); // of all places, and of those that are not dark
    float litCells = 0.;
    const ivec2 grid = ivec2(32,18);
    for (int k=0; k<grid.x*grid.y; ++k) {
        vec2 at = (vec2(k%grid.x,k/grid.x)+.5)/vec2(grid);
        // What displayRGB pressed together comes apart again, or a white picture
        // would seem darker than it is.
        vec3 c = pow(imageLoad(outputImage,ivec2(at*vec2(pc.width,pc.height))).rgb,vec3(2.2));
        float peak = max(c.r,max(c.g,c.b));
        if (peak > .75 && lights[0].intensity > 0.) c *= freePeak(peak)/peak;
        c /= now;
        float bright = dot(c,vec3(.25,.65,.10));
        if (peak > .98 && night > 0. && (!lampLit() || thin > exposureHigh)) bright = max(bright,leastLight(getCameraRay(vec2(at.x,1.-at.y)).direction,height));
        vec2 counts = vec2(1.,exposureWeight(bright));
        litCells += counts.y; // apparent area before camera metering weights
        // As a camera that gives a circle in the middle, 12 mm of the film's 24,
        // three quarters of the weight.
        if (eyeSet.y < 0.) {
            float wide = float(pc.width)/float(pc.height), circle = 3.14159265/16.;
            counts *= length((at-.5)*vec2(wide,1.)) < .25 ? .75/circle : .25/(wide-circle);
        }
        sum += counts*log(max(least,bright));
        seen += counts;
    }
    vec2 mean = vec2(exp(sum.x/seen.x),seen.y > 0. ? exp(sum.y/seen.y) : .1);
    float lit = exposureCoverage(seen.y/seen.x,litCells/float(grid.x*grid.y));
    if (night > 0. && groundless == 0u && lit < exposureLit)
        lit = subjectCoverage(lit,height,float(grid.y));
    float gain = exposureWanted(thin,mean.x,mean.y,lit,most,night);
    if (airThick > 0. && groundless == 0u && height > airTop && lit < exposureLit && gain > exposureDay) {
        float rows = airRadius*float(grid.y)/(sqrt(height*(2.*airRadius+height))*cam.prevCamPos.w);
        gain = exposureRim(gain,lit,rows,height/airTop,rimLight(height));
    }
    float want = eyeSet.x*gain;
    // Pass 30 has no slices. Its index carries the metering interval in microseconds.
    standColor[0].w = exposureStep(now,want,float(pc.sliceIndex)*1.e-6);
}

// Two slices per cell. Numeric columns may scatter no green at all, so
// store total intensity and two 12-bit fractions for those profiles.
vec2 airPack(vec3 c) {
    vec2 share = round(4095.*c.rb/max(1.e-20,c.r+c.g+c.b));
    return vec2(gasScatter.w > 0. ? c.r+c.g+c.b : c.g,4096.*share.x+share.y);
}
vec3 airUnpack(vec2 v) {
    float red = floor(v.y/4096.), blue = v.y-4096.*red;
    if (gasScatter.w > 0.) return v.x*vec3(red,max(0.,4095.-red-blue),blue)/4095.;
    return v.x*vec3(red,1.,blue)/vec3(max(1.,4095.-red-blue),1.,max(1.,4095.-red-blue));
}

// Pass 30, for one block or one cell of the map.
void airBlocks(uint i) {
    uvec2 grid = airGrid();
    vec3 sun, scale = airScale(sun), light = vec3(0.), left = vec3(1.);
    vec2 span = airSpan();
    if (i < grid.x*grid.y) {
        if (fromHigh()) return;
        uvec2 block = uvec2(i%grid.x,i/grid.x);
        vec2 uv = 8.*vec2(block)/vec2(pc.width,pc.height);
        vec3 dir = getCameraRay(vec2(uv.x,1.-uv.y)).direction;
        AirPath path = airPath(dir,0.);
        float a = 0.;
        int direct = directNow();
        vec2 kept;
        for (int k=0; k<airSlices; ++k) {
            float b = airPlace(float(k+1)/float(airSlices),span.y);
            if (k == direct) path.shaft = shaftAlong(dir);
            light += airShaded(dir,a,b,sun,k < direct ? directPoints : 0,path,left);
            a = b;
            if ((k & 1) == 0) kept = airPack(scale*light);
            else canopy[airStart+(block.y*airMost.x+block.x)*uint(airSlices/2)+uint(k/2)] = vec4(kept,airPack(scale*light));
        }
        return;
    }
    i -= grid.x*grid.y;
    if (i == skyGrid.x*skyGrid.y && pc.fieldFrame > 1u) adaptEye();
    if (i >= skyGrid.x*skyGrid.y) return;
    // Across: the turn away from the sun. Up: dense at the horizon.
    vec2 at = vec2(i%skyGrid.x,i/skyGrid.x)/vec2(skyGrid-1u);
    float turn = 3.14159265*at.x, lift = 2.*at.y-1., up = 1.5707963*lift*abs(lift);
    vec2 flat_ = normalize(sun.xz+vec2(1.e-6,0.));
    vec3 dir = vec3(cos(up)*(cos(turn)*flat_.x-sin(turn)*flat_.y),sin(up),cos(up)*(cos(turn)*flat_.y+sin(turn)*flat_.x));
    for (int k=0; k<40; ++k) light += airBetween(dir,airDistance(span,float(k)/40.),airDistance(span,float(k+1)/40.),sun,1.,left);
    canopy[skyStart+i] = vec4(scale*light,0.);
}

// The clear sky toward any side, without the sun itself.
vec3 airSky(vec3 dir) {
    vec3 sun, color;
    getSunLight(sun,color);
    float c = dot(normalize(dir.xz+vec2(1.e-6,0.)),normalize(sun.xz+vec2(1.e-6,0.))), up = asin(clamp(dir.y,-1.,1.))/1.5707963;
    vec2 at = vec2(acos(clamp(c,-1.,1.))/3.14159265,.5+.5*sign(up)*sqrt(abs(up)));
    return airRead(skyStart,ivec2(skyGrid),at*vec2(skyGrid-1u));
}
// The disk of the sun, dimmed by the air.
vec3 airDisk(vec3 dir) {
    vec3 sun, color;
    getSunLight(sun,color);
    float off = acos(clamp(dot(dir,sun),-1.,1.))/max(1.e-4,pc.sunAngularRadius);
    return off < 1. ? 20.*color*(standColor[4].w > 0. ? airGain(pc.camPos,sun) : vec3(1.)) : vec3(0.);
}

// Light that the air sends to the camera from up to a distance.
vec3 airLight(vec3 dir, float far) {
    if (airThick == 0.) return vec3(0.);
    float high = airHeight(pc.camPos);
    if (fromHigh()) {
        // From high up all air lies far off in a thin layer, which the blocks
        // miss. Little else is in view there, so each pixel follows its ray.
        float layer = airTop;
        float level = airRadius*dir.y+dot(pc.camPos,dir), over = high*(2.*airRadius+high);
        float groundInside = groundDiscriminant(dir,level,over);
        float inside = groundInside+layer*(2.*airRadius+layer);
        if (inside <= 0. || (high > layer && level > 0.)) return vec3(0.);
        float first = high > layer ? -level-sqrt(inside) : 0., last = min(far,-level+sqrt(inside));
        bool ground = level < 0. && groundInside > 0.;
        if (ground) last = min(last,over/(-level+sqrt(groundInside)));
        vec3 sun, scale = airScale(sun), light = vec3(0.), left = vec3(1.);
        const int steps = 24;
        for (int k=0; k<steps; ++k) {
            float a = 1.-float(k)/float(steps), b = 1.-float(k+1)/float(steps);
            if (ground) { a *= a; b *= b; } // closer steps near the ground
            a = mix(last,first,a);
            b = mix(last,first,b);
            // One look at the shade in each step. A second one takes 2 ms more there.
            vec3 p = pc.camPos+.5*(a+b)*dir;
            float lit = sunThroughClouds(p,sun).x;
            if (airHeight(p) < 6000.) lit *= hillShade(p);
            light += airBetween(dir,a,b,sun,lit,left);
        }
        return scale*light;
    }
    vec3 forward = normalize(pc.camTarget-pc.camPos), right = normalize(cross(forward,cam.camUp.xyz)), up = cross(right,forward);
    vec2 film = vec2(dot(dir,right),-dot(dir,up))/max(1.e-3,dot(dir,forward))/cam.prevCamPos.w*float(pc.height)+.5*vec2(pc.width,pc.height);
    vec2 at = clamp(film/8.,vec2(0.),vec2(airGrid())-1.001), span = airSpan();
    uvec2 c = uvec2(at);
    vec2 f = at-vec2(c);
    float s = float(airSlices)*airWhere(far,span.y)-1.;
    int k = clamp(int(floor(s)),-1,airSlices-2);
    float x = min(1.,s-float(k));
    if (k < 0) x = pow(x,airBend); // no light at the camera itself, then evenly with distance
    vec3 light = vec3(0.);
    for (int q=0; q<4; ++q) {
        uvec2 o = uvec2(q & 1,q >> 1);
        vec2 w = mix(1.-f,f,vec2(o));
        uint start = airStart+((c.y+o.y)*airMost.x+c.x+o.x)*uint(airSlices/2);
        vec4 next = canopy[start+uint(k+1)/2u];
        vec3 b = airUnpack((k & 1) == 0 ? next.zw : next.xy), a = vec3(0.);
        if (k >= 0) a = airUnpack((k & 1) == 0 ? next.xy : canopy[start+uint(k)/2u].zw);
        light += w.x*w.y*mix(a,b,x);
    }
    return light;
}
// The same extinction applies to the direct ray and reflected paths.
vec3 airTransmission(vec3 from, vec3 dir, float far) {
    vec3 end = from+far*dir;
    float a = airHeight(from), b = airHeight(end), past = airRadius*dir.y+dot(end,dir);
    if (gasScatter.w > 0.) {
        float way = gasWay(a,b,past,far,airRadius,gasScatter.w,airTop);
        return exp(-(gasScatter.rgb+gasAbsorb.rgb)*way);
    }
    vec3 way = airWay(a,b,past,far,airRadius);
    return exp(-airThick*(airBlue*way.x+canopyPlace.w*way.y+airOzone*way.z));
}
// What the air between the camera and a surface does to its color.
vec3 throughAir(vec3 color, vec3 dir, float far) {
    return color*airTransmission(pc.camPos,dir,far)+airLight(dir,far);
}
// The sun in the last airSeen(), and how much cloud the map has between it and
// the camera, for discShare().
vec3 discSeen = vec3(0.);
float discDepth = 0.;
// What the camera sees where no mesh is: the sky, or far land beyond the last
// piece of ground, in the mean color of forest and fields.
vec3 airSeen(vec3 dir) {
    float h = airHeight(pc.camPos), fall = -airRadius*dir.y-dot(pc.camPos,dir), inside = groundDiscriminant(dir,fall,h*(2.*airRadius+h));
    if (groundless != 0u || fall <= 0. || h <= 0. || inside <= 0.) {
        vec3 disc = airDisk(dir);
        discSeen = disc;
        discDepth = 0.;
        if (disc != vec3(0.) && cloudy()) {
            CloudAt cloud = cloudToward(pc.camPos,cloudSun.xyz);
            discDepth = cloud.known*cloud.above;
        }
        // Where splats follow, pass 7 of splat_resolve.comp adds the sun.
        return airLight(dir,1.e9)+(thisPass == 0u && (pc.fieldFlags & 4194304u) != 0u ? vec3(0.) : disc);
    }
    float far = h*(2.*airRadius+h)/(fall+sqrt(inside));
    vec3 sun, color, p = pc.camPos+far*dir;
    getSunLight(sun,color);
    float mu = airMu(p,sun);
    vec3 land = vec3(.085,.095,.05)*.85*max(0.,mu)*color*airSun(0.,mu)/airGround(sun)*cloudShade(p);
    return throughAir(land,dir,far);
}

// A mirror can look out of the camera frustum, from a different altitude.
// Integrate only between the metal and its next hit. The camera air grid and
// the projected cloud splats describe the other side of the reflection.
vec3 reflectedAir(vec3 from, vec3 dir, float far, inout vec3 weight, float standDepth, inout vec4 stand) {
    float h = airHeight(from), fall = -airRadius*dir.y-dot(from,dir);
    float over = (h-airTop)*(2.*airRadius+h+airTop);
    float inside = fall*fall-over;
    if (h > airRadius) {
        vec3 side = cross(from+vec3(0.,airRadius,0.),dir);
        inside = (airRadius+airTop)*(airRadius+airTop)-dot(side,side);
    }
    if (inside <= 0.) return vec3(0.);
    float halfSpan = sqrt(inside);
    float first = max(0.,fall-halfSpan), last = min(far,fall+halfSpan);
    // The reflected direction may leave the resident terrain. Stop at
    // the datum in that case rather than integrating through the planet.
    float ground = inside-airTop*(2.*airRadius+airTop);
    if (groundless == 0u && h > 0. && fall > 0. && ground > 0.)
        last = min(last,h*(2.*airRadius+h)/(fall+sqrt(ground)));
    if (last <= first) return vec3(0.);

    // Spend steps near the lowest altitude, even on a grazing ray whose
    // closest approach lies in the middle. Fixed samples keep a held view still.
    float low = clamp(fall,first,last);
    float start = -sqrt(low-first), end = sqrt(last-low), a = first;
    vec3 sun, scale = airScale(sun), light = vec3(0.), left = vec3(1.);
    uint rows = uint(max(0.,eyeSet.w-1.));
    const int steps = 40;
    for (int k=1; k<=steps; ++k) {
        float u = mix(start,end,float(k)/float(steps));
        float b = clamp(low+u*abs(u),a,last);
        // Insert a filtered crown between the neighbouring air samples.
        // This preserves the clouds behind a partially covered pixel.
        if (stand.a > 0. && standDepth < .5*(a+b)) {
            light += left*stand.a*stand.rgb;
            left *= 1.-stand.a;
            stand.a = 0.;
        }
        vec3 p = from+(.5*(a+b))*dir;
        light += scale*airStep(p,dir,b-a,sun,1.,left);
        if (cloudy() && airHeight(p) < highestCloud) {
            CloudAt cloud = cloudToward(p,sun);
            float density = reflectedDensity(p,cloud);
            if (density > 1.e-8) {
                float alpha = 1.-exp(-density*(b-a));
                bool sheet = cloud.veil > cloud.density;
                light += left*alpha*cloudLightAt(p,dir,0.,sheet ? 1. : 0.,8.,sheet ? rows & 15u : rows >> 4,cloud);
                left *= 1.-alpha;
            }
        }
        if (max(left.x,max(left.y,left.z)) < .001) break;
        a = b;
    }
    light *= weight;
    weight *= left;
    return light;
}
