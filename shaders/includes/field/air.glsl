// The air of the Earth, up to 100 km. Molecules scatter blue light and thin
// out over 8 km, haze scatters all light and thins out over 1.2 km, and ozone
// absorbs orange light near 25 km. air_tables.h makes two tables at the
// start. Before each frame, pass 30 follows the light along one ray for each
// block of 8 x 8 pixels, and for a map of the sky that mirrors see.
const float airRadius = 6371000., airTop = 100000.;
const vec3 airBlue = vec3(5.802e-6,13.558e-6,33.1e-6), airOzone = vec3(1.9e-6,1.6e-6,.17e-6); // over the red, green and blue of a screen
const int airSteps = 16, airWide = 256, airHigh = 64, airBounce = 32;
const uvec2 skyGrid = uvec2(192u,108u), airMost = uvec2(480u,271u);
const uint airStart = uint(canopyCells*canopyCells+cloudCells*cloudCells+softCells*softCells); // blocks, then the tables, then the map
const uint airTable = airStart+airMost.x*airMost.y*uint(airSteps), skyStart = airTable+uint(airWide*airHigh+airBounce*airBounce);
// After the map of the sky, where hills keep the sun away: four grids around
// the camera, each four times as wide as the last. A cell holds the height
// that the shadow of the hills reaches. First comes the middle, the size of
// the finest cell, and 1 if there is anything.
const int hillSide = 256, hillGrids = 4;
const uint hillStart = skyStart+skyGrid.x*skyGrid.y;
const uint ballStart = hillStart+1u+uint(hillGrids*hillSide*hillSide); // trial
bool ballOn() { return canopy[ballStart].x > 0.; }
float hillShade(vec3 p, out bool sure) {
    vec4 place = canopy[hillStart];
    sure = false;
    if (place.w == 0.) return 1.;
    vec2 off = p.xz-place.xy;
    float cell = place.z, reach = max(abs(off.x),abs(off.y));
    int grid = 0;
    while (grid < hillGrids-1 && reach > cell*float(hillSide/2-2)) { cell *= 4.; ++grid; }
    vec2 at = clamp(off/cell+float(hillSide/2),vec2(0.),vec2(float(hillSide)-1.001));
    ivec2 c = ivec2(at);
    vec2 f = at-vec2(c);
    uint i = hillStart+1u+uint(grid*hillSide*hillSide+c.y*hillSide+c.x);
    float top = mix(mix(canopy[i].x,canopy[i+1u].x,f.x),mix(canopy[i+uint(hillSide)].x,canopy[i+uint(hillSide)+1u].x,f.x),f.y);
    // The edge widens a little with the cells and hides them. Nothing is known
    // beyond the widest grid.
    float edge = smoothstep(.40,.49,reach/(cell*float(hillSide)));
    sure = abs(p.y-top) > 20.+1.5*cell;
    return mix(smoothstep(-1.-.25*cell,1.+.25*cell,p.y-top),1.,grid == hillGrids-1 ? edge : 0.);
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

// Distances of the steps: dense near the camera. From space they start where
// the air does.
vec2 airSpan() {
    float h = max(1.,airHeight(pc.camPos)), first = max(0.,h-airTop);
    return vec2(first,sqrt(h*(2.*airRadius+h))+sqrt(airTop*(2.*airRadius+airTop))-first);
}
float airDistance(vec2 span, float x) { return span.x+span.y*x*x*x; }

// Light that the air between two distances sends back along a ray. left is
// what still comes through.
vec3 airBetween(vec3 dir, float a, float b, vec3 sun, bool clouds, inout vec3 left) {
    float c = dot(dir,sun), t = .5*(a+b), g = .8;
    vec3 p = pc.camPos+t*dir;
    float h = airHeight(p), mu = airMu(p,sun);
    vec3 layer = airLayers(h);
    if (layer.x < 1.e-6 && layer.z <= 0.) return vec3(0.);
    float haze = canopyPlace.w*layer.y;
    vec3 blue = airBlue*layer.x, lost = blue+haze+airOzone*layer.z+1.e-12;
    vec3 once = blue*.0596831*(1.+c*c)+.9*haze*.1193662*((1.-g*g)*(1.+c*c))/((2.+g*g)*pow(1.+g*g-2.*g*c,1.5));
    float lit = 1.;
    if (clouds && cloudy()) {
        CloudAt cloud = cloudToward(p,sun);
        // Clouds shade no air above them.
        lit = mix(mix(cloudMean(1),1.,clamp((h-cloudPlace.w)/cloudTop,0.,1.)),exp(-cloud.above),cloud.known);
    }
    if (clouds && h < 6000.) lit *= hillShade(p);
    vec3 more = airRead(airTable+uint(airWide*airHigh),ivec2(airBounce),vec2(.5+.5*mu,clamp(h/airTop,0.,1.))*float(airBounce-1));
    vec3 through = exp(-lost*(b-a));
    vec3 light = left*(1.-through)/lost*(once*airSun(h,mu)*lit+(blue+.9*haze)*more*mix(.6,1.,lit));
    left *= through;
    return light;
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
        float peak = max(c.r,max(c.g,c.b)), over = min(4.*peak-3.,.97);
        if (over > 0. && lights[0].intensity > 0.) c *= (.75-.5*over)/(1.-over)/peak;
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

// Pass 30, for one block or one cell of the map.
void airBlocks(uint i) {
    uvec2 grid = airGrid();
    vec3 sun, scale = airScale(sun), light = vec3(0.), left = vec3(1.);
    vec2 span = airSpan();
    if (i < grid.x*grid.y) {
        uvec2 block = uvec2(i%grid.x,i/grid.x);
        vec2 uv = 8.*vec2(block)/vec2(pc.width,pc.height);
        vec3 dir = getCameraRay(vec2(uv.x,1.-uv.y)).direction;
        for (int k=0; k<airSteps; ++k) {
            for (int j=0; j<4; ++j)
                light += airBetween(dir,airDistance(span,(float(k)+float(j)*.25)/float(airSteps)),airDistance(span,(float(k)+float(j+1)*.25)/float(airSteps)),sun,true,left);
            canopy[airStart+(block.y*airMost.x+block.x)*uint(airSteps)+uint(k)] = vec4(scale*light,0.);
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
    for (int k=0; k<40; ++k) light += airBetween(dir,airDistance(span,float(k)/40.),airDistance(span,float(k+1)/40.),sun,false,left);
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
        for (int k=0; k<steps; ++k) {
            float a = 1.-float(k)/float(steps), b = 1.-float(k+1)/float(steps);
            if (ground) { a *= a; b *= b; } // closer steps near the ground
            light += airBetween(dir,mix(last,first,a),mix(last,first,b),sun,true,left);
        }
        return scale*light;
    }
    vec3 forward = normalize(pc.camTarget-pc.camPos), right = normalize(cross(forward,cam.camUp.xyz)), up = cross(right,forward);
    vec2 film = vec2(dot(dir,right),-dot(dir,up))/max(1.e-3,dot(dir,forward))/cam.prevCamPos.w*float(pc.height)+.5*vec2(pc.width,pc.height);
    vec2 at = clamp(film/8.,vec2(0.),vec2(airGrid())-1.001), span = airSpan();
    uvec2 c = uvec2(at);
    vec2 f = at-vec2(c);
    float s = float(airSteps)*pow(clamp((far-span.x)/span.y,0.,1.),1./3.)-1.;
    int k = clamp(int(floor(s)),-1,airSteps-2);
    vec3 light = vec3(0.);
    for (int q=0; q<4; ++q) {
        uvec2 o = uvec2(q & 1,q >> 1);
        vec2 w = mix(1.-f,f,vec2(o));
        uint start = airStart+((c.y+o.y)*airMost.x+c.x+o.x)*uint(airSteps);
        // No light at the camera itself, then more than evenly with distance.
        vec3 a = k < 0 ? vec3(0.) : canopy[start+uint(k)].rgb, b = canopy[start+uint(k+1)].rgb;
        float x = s-float(k);
        light += w.x*w.y*mix(a,b,k < 0 ? x*x*x : x);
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
// What the camera sees where no mesh is: the sky, or far land beyond the last
// piece of ground, in the mean color of forest and fields.
vec3 airSeen(vec3 dir) {
    float h = airHeight(pc.camPos), fall = -airRadius*dir.y-dot(pc.camPos,dir), inside = fall*fall-h*(2.*airRadius+h);
    if (fall <= 0. || h <= 0. || inside <= 0.) return airLight(dir,1.e9)+airDisk(dir);
    float far = h*(2.*airRadius+h)/(fall+sqrt(inside));
    vec3 sun, color, p = pc.camPos+far*dir;
    getSunLight(sun,color);
    float mu = airMu(p,sun);
    vec3 land = vec3(.085,.095,.05)*.85*max(0.,mu)*color*airSun(0.,mu)/airGround(sun)*cloudShade(p);
    return throughAir(land,dir,far);
}
