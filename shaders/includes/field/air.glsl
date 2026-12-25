// The air of the Earth, up to 100 km. Molecules scatter blue light and thin
// out over 8 km, haze scatters all light and thins out over 1.2 km, and ozone
// absorbs orange light near 25 km. air_tables.h makes two tables at the
// start. Before each frame, pass 35 adds up the shade of the clouds along lines
// that leave the eye, see shafts.glsl. Then pass 30 follows the light along one
// ray for each block of 8 x 8 pixels, and for a map of the sky that mirrors see.
#include "shafts.glsl"
const float airRadius = 6371000., airTop = 100000.;
const vec3 airBlue = vec3(5.802e-6,13.558e-6,33.1e-6), airOzone = vec3(1.9e-6,1.6e-6,.17e-6); // over the red, green and blue of a screen
const int airWide = 256, airHigh = 64, airBounce = 32;
const uvec2 skyGrid = uvec2(192u,108u), airMost = uvec2(480u,271u);
const uint airStart = uint(canopyCells*canopyCells+cloudCells*cloudCells+softCells*softCells); // blocks with two slices in each cell, then the tables, then the map
const uint airTable = airStart+airMost.x*airMost.y*uint(airSlices/2), skyStart = airTable+uint(airWide*airHigh+airBounce*airBounce);
// After the map of the sky, where hills keep the sun away: four grids around
// the camera, each four times as wide as the last. A cell holds the height
// that the shadow of the hills reaches. First comes the middle, the size of
// the finest cell, and the height of the highest shadow, or 0 if there is none.
const int hillSide = 256, hillGrids = 4;
const uint hillStart = skyStart+skyGrid.x*skyGrid.y;
// Last the running sums of the shade, three cells for each place on a line.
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
float hillShade(vec3 p, out bool sure) {
    sure = false;
    if (canopy[hillStart].w == 0.) return 1.;
    HillTop top = hillTop(p.xz);
    float above = p.y-top.height, edge = hillEdge(top.cell);
    sure = abs(above) > 20.+1.5*top.cell;
    return mix(smoothstep(-edge,edge,above),1.,top.beyond);
}
float hillShade(vec3 p) { bool sure; return hillShade(p,sure); }
uvec2 airGrid() { return min((uvec2(pc.width,pc.height)+7u)/8u+1u,airMost); }

// Height over the sea, exact also where the Earth bends away.
float airHeight(vec3 p) {
    float more = dot(p,p)+2.*airRadius*p.y;
    return more/(sqrt(airRadius*airRadius+more)+airRadius);
}
vec3 airLayers(float h) { return vec3(exp(-max(h,0.)/8000.),exp(-max(h,0.)/1200.),max(0.,1.-abs(h-25000.)/15000.)); }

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
vec3 airGround(vec3 sun) { return max(vec3(1.e-3),airSun(0.,standColor[4].w > 0. ? standColor[4].w : sun.y)); }
// Light of the sky at the ground, also after sunset. A little stays at night.
vec3 airDay(float mu) { return airRead(airTable+uint(airWide*airHigh),ivec2(airBounce),vec2(.5+.5*mu,0.)*float(airBounce-1))+1.e-8; }
vec3 airGain(vec3 p, vec3 sun) { return airSun(airHeight(p),airMu(p,sun))/airGround(sun); }

// Distances of the steps for the map of the sky: dense near the camera. From
// space they start where the air does.
vec2 airSpan() {
    float h = max(1.,airHeight(pc.camPos)), first = max(0.,h-airTop);
    return vec2(first,sqrt(h*(2.*airRadius+h))+sqrt(airTop*(2.*airRadius+airTop))-first);
}
float airDistance(vec2 span, float x) { return span.x+span.y*x*x*x; }

// ---- Shade of the clouds along lines that leave the eye.

// The lines of this frame in the map of clouds: where the eye is, the angle of
// the first line and that between two, and the distances of their samples.
struct Shafts { vec3 u, v; vec2 eye; float from, turn; ShaftReach reach; };
Shafts shaftsNow() {
    Shafts s;
    vec3 sun = cloudSun.xyz, eye = pc.camPos-vec3(standColor[1].w,0.,standColor[2].w);
    s.u = normalize(cross(vec3(1.e-4,1.,0.),sun));
    s.v = cross(sun,s.u);
    s.eye = vec2(dot(eye,s.u),dot(eye,s.v))-cloudPlace.xy;
    float half_ = .5*float(cloudCells)*cloudPlace.z;
    s.reach = shaftReach(distance(s.eye,vec2(half_)),half_);
    // The lines cover the view, or the whole turn if the sun or the place
    // opposite to it is in view.
    vec2 last = vec2(0.);
    float at = 0., low = 0., high = 0., first = 0.;
    for (int k=0; k<5; ++k) {
        vec2 corner = vec2(k == 1 || k == 2 ? 1.02 : -.02,k == 2 || k == 3 ? 1.02 : -.02);
        vec3 dir = getCameraRay(corner).direction;
        vec2 way = vec2(dot(dir,s.u),dot(dir,s.v));
        if (k == 0) first = atan(way.y,way.x);
        else at += atan(last.x*way.y-last.y*way.x,dot(last,way));
        if (k < 4) { low = min(low,at); high = max(high,at); }
        last = way;
    }
    const float round_ = 6.2831853;
    s.turn = round_/float(shaftLines);
    // Steps of a fixed kind keep the lines where they are while the view turns.
    if (abs(at) < 3.) s.turn *= exp2(-floor(max(0.,log2(round_*(1.-2./float(shaftLines))/max(1.e-3,high-low)))));
    s.from = floor((first+low)/s.turn)*s.turn;
    return s;
}
// What is gone of the sun at eight heights over one place of the map. Beyond
// the map it is the mean, and ends within the heaps.
ShadeSum shadeBeyond() {
    float dark = 1.-(eyeSet.z > 0. ? 1. : cloudMean(1));
    ShadeSum s;
    s.low = dark*(1.-clamp(shadeLow/cloudTop,0.,1.));
    s.high = dark*(1.-clamp(shadeHigh/cloudTop,0.,1.));
    s.sheet = vec3(0.);
    return s;
}
ShadeSum shadeAt(Shafts s, vec2 at) {
    ShadeSum here = shadeBeyond();
    vec2 cell = at/cloudPlace.z-.5, inside = min(cell,float(cloudCells)-cell)/(.15*float(cloudCells));
    ivec2 c = ivec2(floor(cell));
    if (any(lessThan(c,ivec2(0))) || any(greaterThanEqual(c,ivec2(cloudCells-1)))) return here;
    vec2 f = cell-vec2(c);
    vec3 sheet = vec3(0.);
    vec4 low = vec4(0.), high = vec4(0.);
    float slant = max(.06,cloudSun.y);
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec4 one = canopy[canopyCells*canopyCells+q.y*cloudCells+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        uint lid = sheetIn(q,one.w);
        vec3 over = lid == 0u ? vec3(0.) : vec3(sheetDepth(lid),float(lid >> 12 & 1023u)*20.,sheetWide(lid));
        sheet += w.x*w.y*over.x*vec3(1.,over.yz);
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
    if (sheet.x > 0.) here.sheet = known*sheetOf(sheet.x,sheet.y/sheet.x-cloudPlace.w,slant*sheet.z/sheet.x);
    here.low = mix(here.low,low,known);
    here.high = mix(here.high,high,known);
    return here;
}
// How many steps read the map directly, from the eye on. With the sun near the
// horizon a ray may run along the light for 200 km and meet the shade of one
// cloud after the other, which eight heights cannot tell. Points on the ray can,
// and it crosses hardly any shadows there. All steps do so below 2 degrees, and
// the first few from 4 degrees on.
int directNow() {
    float high = airMu(pc.camPos,cloudSun.xyz);
    return directSteps+int(round(float(airSlices-directSteps)*(1.-smoothstep(.035,.07,high))));
}
// Pass 35: one group of 256 for each line. Each takes two samples, and all
// together turn them into running sums.
shared vec4 lowSums[256], highSums[256];
shared vec3 sheetSums[256];
void sumShafts() {
    if (!cloudy() || directNow() == airSlices) return;
    uint line = gl_WorkGroupID.x, lane = gl_LocalInvocationIndex, start = shaftStart+3u*line*uint(shaftSamples+1);
    Shafts s = shaftsNow();
    float angle = s.from+s.turn*float(line);
    vec2 way = vec2(cos(angle),sin(angle));
    ShadeSum two[2];
    for (int k=0; k<2; ++k) {
        float from = shaftPlace(s.reach,float(2u*lane+uint(k))/float(shaftSamples)), to = shaftPlace(s.reach,float(2u*lane+uint(k)+1u)/float(shaftSamples));
        two[k] = shadeAt(s,s.eye+.5*(from+to)*way);
        two[k].low *= to-from;
        two[k].high *= to-from;
        two[k].sheet *= to-from;
    }
    lowSums[lane] = two[0].low+two[1].low;
    highSums[lane] = two[0].high+two[1].high;
    sheetSums[lane] = two[0].sheet+two[1].sheet;
    barrier();
    for (uint bit=0u; bit<8u; ++bit) {
        if ((lane >> bit & 1u) != 0u) {
            uint before = (lane >> bit << bit)-1u;
            lowSums[lane] += lowSums[before];
            highSums[lane] += highSums[before];
            sheetSums[lane] += sheetSums[before];
        }
        barrier();
    }
    if (lane == 0u) canopy[start] = canopy[start+1u] = canopy[start+2u] = vec4(0.);
    uint at = start+6u*lane+3u;
    canopy[at] = lowSums[lane]-two[1].low;
    canopy[at+1u] = highSums[lane]-two[1].high;
    canopy[at+2u] = vec4(sheetSums[lane]-two[1].sheet,0.);
    canopy[at+3u] = lowSums[lane];
    canopy[at+4u] = highSums[lane];
    canopy[at+5u] = vec4(sheetSums[lane],0.);
}

// A view ray among the lines.
struct Shaft { Shafts all; float line, across; float at; ShadeSum sum; };
ShadeSum shaftSum(Shaft s, float r) {
    float x = shaftWhere(s.all.reach,r)*float(shaftSamples), f = fract(s.line);
    uint k = min(uint(x),uint(shaftSamples-1)), i = uint(s.line);
    float from = shaftPlace(s.all.reach,float(k)/float(shaftSamples)), to = shaftPlace(s.all.reach,float(k+1u)/float(shaftSamples)), g = clamp((r-from)/(to-from),0.,1.);
    ShadeSum sum = ShadeSum(vec4(0.),vec4(0.),vec3(0.));
    for (uint q=0u; q<4u; ++q) {
        uint at = shaftStart+3u*((i+(q & 1u))%uint(shaftLines)*uint(shaftSamples+1)+k+(q >> 1));
        float w = ((q & 1u) == 0u ? 1.-f : f)*((q >> 1) == 0u ? 1.-g : g);
        sum.low += w*canopy[at];
        sum.high += w*canopy[at+1u];
        if (eyeSet.w > 0.) sum.sheet += w*canopy[at+2u].xyz;
    }
    float last = s.all.reach.start+s.all.reach.size, over = r < s.all.reach.start ? r-s.all.reach.start : max(0.,r-last);
    if (over != 0.) {
        ShadeSum beyond = shadeBeyond();
        sum.low += over*beyond.low;
        sum.high += over*beyond.high;
    }
    return sum;
}
Shaft shaftAlong(vec3 dir, float from) {
    Shaft s;
    if (!cloudy()) return s;
    s.all = shaftsNow();
    vec2 way = vec2(dot(dir,s.all.u),dot(dir,s.all.v));
    float angle = atan(way.y,way.x)-s.all.from;
    s.line = min((angle-6.2831853*floor(angle/6.2831853))/s.all.turn,float(shaftLines)-.001);
    s.across = length(way);
    s.at = from*s.across;
    s.sum = shaftSum(s,s.at);
    return s;
}
// The mean share of the sun on the ray from the last place asked for up to t,
// between two heights.
float shaftLight(inout Shaft s, float t, float from, float to) {
    if (!cloudy()) return 1.;
    float r = t*s.across, least = cloudPlace.z, size = r-s.at;
    ShadeSum end = shaftSum(s,r), start = s.sum;
    s.sum = end;
    s.at = r;
    if (size < least) {
        // Too short to tell from rounding, as in views along the light.
        float first = max(0.,r-.5*(size+least));
        start = shaftSum(s,first);
        end = shaftSum(s,first+least);
        size = least;
    }
    ShadeWeights w = shadeWeights(from-cloudPlace.w,to-cloudPlace.w,highestCloud-cloudPlace.w);
    float heaps = clamp((dot(w.low,end.low-start.low)+dot(w.high,end.high-start.high))/size,0.,1.);
    // What a sheet leaves, the heaps below it take from.
    return (1.-heaps)*(1.-sheetLost((end.sheet-start.sheet)/size,from-cloudPlace.w,to-cloudPlace.w));
}

// Light that the air between two distances sends back along a ray, for the
// share of the sun it gets. left is what still comes through.
vec3 airBetween(vec3 dir, float a, float b, vec3 sun, float lit, inout vec3 left) {
    float c = dot(dir,sun), t = .5*(a+b), g = .8;
    vec3 p = pc.camPos+t*dir;
    float h = airHeight(p), mu = airMu(p,sun);
    vec3 layer = airLayers(h);
    if (layer.x < 1.e-6 && layer.z <= 0.) return vec3(0.);
    float haze = canopyPlace.w*layer.y;
    vec3 blue = airBlue*layer.x, lost = blue+haze+airOzone*layer.z+1.e-12;
    vec3 once = blue*.0596831*(1.+c*c)+.9*haze*.1193662*((1.-g*g)*(1.+c*c))/((2.+g*g)*pow(1.+g*g-2.*g*c,1.5));
    vec3 more = airRead(airTable+uint(airWide*airHigh),ivec2(airBounce),vec2(.5+.5*mu,clamp(h/airTop,0.,1.))*float(airBounce-1));
    vec3 through = exp(-lost*(b-a));
    vec3 light = left*(1.-through)/lost*(once*airSun(h,mu)*lit+(blue+.9*haze)*more*mix(.6,1.,lit));
    left *= through;
    return light;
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
// The mean share of the sun between two places, from points on the way.
float cloudsAt(vec3 dir, float a, float b, vec3 sun, int points) {
    float lit = 0.;
    for (int k=0; k<points; ++k) lit += sunThroughClouds(pc.camPos+mix(a,b,(float(k)+.5)/float(points))*dir,sun)/float(points);
    return lit;
}
// The light of a stretch of the ray in that shade, from so many points on it, or
// from the sums with none.
vec3 airShaded(vec3 dir, float a, float b, vec3 sun, int points, inout AirPath path, inout vec3 left) {
    float height = airHeight(pc.camPos+b*dir), lit = 1.;
    if (cloudy()) lit = points > 0 ? cloudsAt(dir,a,b,sun,points) : shaftLight(path.shaft,b,path.height,height);
    lit *= hillsAlong(dir,a,b,path);
    path.height = height;
    return airBetween(dir,a,b,sun,lit,left);
}
// What the tables give for a sun of 1, in the units of the scene.
vec3 airScale(out vec3 sun) {
    vec3 color;
    getSunLight(sun,color);
    return .85*3.14159265*color/airGround(sun);
}

// Which part of the picture holds the ball, as its lower left and its upper
// right corner. All of it from close by, and nothing where the ball is not in view.
vec4 ballInView() {
    // Half of the picture to the right and up, at distance 1.
    vec3 f = getCameraRay(vec2(.5)).direction, x = getCameraRay(vec2(1.,.5)).direction, y = getCameraRay(vec2(.5,1.)).direction;
    x = x/dot(x,f)-f; y = y/dot(y,f)-f;
    vec3 d = vec3(0.,-airRadius,0.)-pc.camPos;
    float z = dot(d,f), ahead = z*z-airRadius*airRadius;
    if (z < 1.05*airRadius) return dot(d,d) < 4.*airRadius*airRadius || z > -airRadius ? vec4(0.,0.,1.,1.) : vec4(1.,1.,0.,0.);
    // Seen from the side, the ball touches two lines through the eye.
    vec2 half_ = vec2(length(x),length(y)), at = vec2(dot(d,x),dot(d,y))/half_, wide = airRadius*sqrt(at*at+ahead);
    return clamp(.5+.5*vec4(at*z-wide,at*z+wide)/ahead/half_.xyxy,0.,1.);
}

// Exposure adapts like an eye: it rises below a closed canopy and falls in
// the glare of snow at noon. Ordinary daylight stays as it is. The last picture
// tells how bright this one will be. A correction by hand comes on top.
bool lampLit(); // lamps.glsl
void adaptEye() {
    if (eyeSet.y > 0. || show != 0u) { standColor[0].w = eyeSet.x; return; } // a painted picture tells it nothing
    bool high = airHeight(pc.camPos) > 15000.; // white clouds fill the view, so the exposure falls earlier
    float now = standColor[0].w > 0. ? standColor[0].w : 1., sum = 0.;
    const ivec2 grid = ivec2(32,18);
    int seen = 0;
    standColor[0].w = now;
    // From space it measures on the ball only, or a small one would fall between
    // the places where it looks.
    vec4 part = high ? ballInView() : vec4(0.,0.,1.,1.);
    part.yw = 1.-part.wy; // pictures count from the top
    if (part.x >= part.z || part.y >= part.w) return;
    for (int k=0; k<grid.x*grid.y; ++k) {
        vec2 at = mix(part.xy,part.zw,(vec2(k%grid.x,k/grid.x)+.5)/vec2(grid));
        // What displayRGB pressed together comes apart again, or a white picture
        // would seem darker than it is.
        vec3 c = pow(imageLoad(outputImage,ivec2(at*vec2(pc.width,pc.height))).rgb,vec3(2.2));
        float peak = max(c.r,max(c.g,c.b));
        if (peak > .75 && lights[0].intensity > 0.) c *= freePeak(peak)/peak;
        c /= now;
        float bright = dot(c,vec3(.25,.65,.10));
        // The dark of space tells nothing about the light.
        if (bright < .03 && high) continue;
        sum += log(max(lampLit() ? 1.e-7 : 1.e-3,bright)); // lamps make it worth seeing in the dark
        ++seen;
    }
    if (seen < 8) return; // the night side or a crescent says too little, and the last value stays
    float mean = exp(sum/float(seen)), want = 1.;
    if (mean < .085) want = min(pow(.085/mean,.75),lampLit() ? 4000. : 7.);
    else if (mean > (high ? .13 : .35)) want = max(pow((high ? .13 : .35)/mean,.75),.02);
    want *= eyeSet.x;
    standColor[0].w = exp(mix(log(now),log(want),want < now ? .3 : .08)); // it falls faster than it rises
}

// Two slices in one cell, each as its green and two shares of 12 bits.
vec2 airPack(vec3 c) {
    vec2 share = round(4095.*c.rb/max(1.e-20,c.r+c.g+c.b));
    return vec2(c.g,4096.*share.x+share.y);
}
vec3 airUnpack(vec2 v) {
    float red = floor(v.y/4096.), blue = v.y-4096.*red;
    return v.x*vec3(red,1.,blue)/vec3(max(1.,4095.-red-blue),1.,max(1.,4095.-red-blue));
}

// Pass 30, for one block or one cell of the map.
void airBlocks(uint i) {
    uvec2 grid = airGrid();
    vec3 sun, scale = airScale(sun), light = vec3(0.), left = vec3(1.);
    vec2 span = airSpan();
    if (i < grid.x*grid.y) {
        uvec2 block = uvec2(i%grid.x,i/grid.x);
        vec2 uv = 8.*vec2(block)/vec2(pc.width,pc.height);
        vec3 dir = getCameraRay(vec2(uv.x,1.-uv.y)).direction;
        AirPath path = airPath(dir,0.);
        float a = 0.;
        int direct = directNow();
        vec2 kept;
        for (int k=0; k<airSlices; ++k) {
            float b = airPlace(float(k+1)/float(airSlices),span.y);
            if (k == direct) path.shaft = shaftAlong(dir,a);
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
    float high = airHeight(pc.camPos);
    if (high > 15000.) {
        // From high up all air lies far off in a thin layer, which the blocks
        // miss. Little else is in view there, so each pixel follows its ray.
        const float layer = 70000.;
        float level = airRadius*dir.y+dot(pc.camPos,dir), square = level*level, over = high*(2.*airRadius+high);
        float inside = square-over+layer*(2.*airRadius+layer);
        if (inside <= 0. || (high > layer && level > 0.)) return vec3(0.);
        float first = high > layer ? -level-sqrt(inside) : 0., last = min(far,-level+sqrt(inside));
        bool ground = level < 0. && square > over;
        if (ground) last = min(last,over/(-level+sqrt(square-over)));
        vec3 sun, scale = airScale(sun), light = vec3(0.), left = vec3(1.);
        const int steps = 24;
        AirPath path = airPath(dir,first);
        bool direct = directNow() == airSlices;
        if (!direct) path.shaft = shaftAlong(dir,first);
        for (int k=0; k<steps; ++k) {
            float a = 1.-float(k)/float(steps), b = 1.-float(k+1)/float(steps);
            if (ground) { a *= a; b *= b; } // closer steps near the ground
            light += airShaded(dir,mix(last,first,a),mix(last,first,b),sun,direct ? 1 : 0,path,left);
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
// What the air between the camera and a surface does to its color.
vec3 throughAir(vec3 color, vec3 dir, float far) {
    float a = airHeight(pc.camPos), b = airHeight(pc.camPos+far*dir), rise = b-a;
    vec2 size = vec2(8000.,1200.), start = exp(-max(vec2(a),0.)/size), end = exp(-max(vec2(b),0.)/size);
    vec2 mean = abs(rise) < 1. ? .5*(start+end) : clamp(size*(start-end)/rise,vec2(0.),vec2(1.));
    float ozone = .25*(airLayers(a).z+2.*airLayers(.5*(a+b)).z+airLayers(b).z);
    return color*exp(-far*(airBlue*mean.x+canopyPlace.w*mean.y+airOzone*ozone))+airLight(dir,far);
}
// The sun in the last airSeen(), and how much cloud the map has between it and
// the camera, for discShare().
vec3 discSeen = vec3(0.);
float discDepth = 0.;
// What the camera sees where no mesh is: the sky, or far land beyond the last
// piece of ground, in the mean color of forest and fields.
vec3 airSeen(vec3 dir) {
    float h = airHeight(pc.camPos), fall = -airRadius*dir.y-dot(pc.camPos,dir), inside = fall*fall-h*(2.*airRadius+h);
    if (fall <= 0. || h <= 0. || inside <= 0.) {
        vec3 disc = airDisk(dir);
        discSeen = disc;
        discDepth = 0.;
        if (disc != vec3(0.) && cloudy()) {
            CloudAt cloud = cloudToward(pc.camPos,cloudSun.xyz);
            discDepth = cloud.known*cloud.above;
        }
        return airLight(dir,1.e9)+disc;
    }
    float far = h*(2.*airRadius+h)/(fall+sqrt(inside));
    vec3 sun, color, p = pc.camPos+far*dir;
    getSunLight(sun,color);
    float mu = airMu(p,sun);
    vec3 land = vec3(.085,.095,.05)*.85*max(0.,mu)*color*airSun(0.,mu)/airGround(sun)*cloudShade(p);
    return throughAir(land,dir,far);
}
