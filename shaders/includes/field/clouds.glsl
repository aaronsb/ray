// Clouds in the light of the sun. A map seen from the sun holds, for each ray
// of sunlight, how much cloud it crosses and where: the optical depth, and its
// mean place and spread along the ray. That gives the light at any point, the
// shadows on the land, and a soft copy of the clouds for mirrors. Heaps and
// towers have three numbers of a cell. The sheets above them share the fourth,
// or one mean place would lie between the two, where the air is clear.
const uint cloudMaterial = 0xfffffff0u, iceMaterial = 0xfffffff1u, sheetMaterial = 0xfffffff2u;
bool isCloud(uint material) { return material >= cloudMaterial && material <= sheetMaterial; }
const uint standMaterial = 0xffffff00u; // distant forest, plus its color
const int cloudCells = 2048;
const float cloudTop = 2600.; // over the base

vec3 airGain(vec3 p, vec3 sun);
vec3 airDay(float mu);
float airMu(vec3 p, vec3 sun);
float airHeight(vec3 p);
bool cloudy() { return cloudPlace.w > -1.e8; }

// What the map says on average, for places beyond it. Its fourth numbers are
// free: the first cell holds the cloud that a droplet has before it, the
// second the share of the sun that reaches the land.
float cloudMean(int which) { return canopy[canopyCells*canopyCells+which].w; }

// Cloud between a place and the sun, how dense it is there, and how thick all
// of it is along the light. known fades to 0 toward the edge of the map, or a
// line would show from high up, unless there are no clouds beyond it.
struct CloudAt { float above, density, spread, known, whole, veil, over; }; // whole and veil: depth and density of the sheets, over: the part of above that is heaps
CloudAt cloudToward(vec3 p, vec3 sun) {
    p.xz -= vec2(standColor[1].w,standColor[2].w); // the wind carries the map along
    sun = cloudSun.xyz; // of the map, since the sun may have moved on a little
    vec3 u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    vec2 at = (vec2(dot(p,u),dot(p,v))-cloudPlace.xy)/cloudPlace.z-.5;
    ivec2 c = ivec2(floor(at));
    vec2 f = at-vec2(c);
    float place = dot(p,sun), height = eyeSet.w > 0. ? airHeight(p) : 0., all = 0.;
    CloudAt a = CloudAt(0.,0.,0.,0.,0.,0.,0.);
    vec2 inside = min(at,float(cloudCells)-at)/(.15*float(cloudCells));
    a.known = eyeSet.z > 0. ? 1. : smoothstep(0.,1.,min(inside.x,inside.y));
    if (any(lessThan(c,ivec2(0))) || any(greaterThanEqual(c,ivec2(cloudCells-1)))) return a;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec4 cell = canopy[canopyCells*canopyCells+q.y*cloudCells+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        uint sheet = eyeSet.w <= 0. || (q.y == 0 && q.x < 2) ? 0u : floatBitsToUint(cell.w);
        if (sheet != 0u) {
            float amount = (exp2(float(sheet >> 22)/64.)-1.)/8., high = float(sheet >> 12 & 1023u)*20., wide = max(20.,(exp2(float(sheet & 4095u)/120.)-1.)*100.);
            float t = (height-high)/(max(.06,sun.y)*wide);
            a.above += w.x*w.y*amount/(1.+exp(clamp(1.7*t,-40.,40.)));
            a.veil += w.x*w.y*amount*exp(-min(40.,.5*t*t))/(2.5066*wide);
            a.whole += w.x*w.y*amount;
        }
        if (cell.x <= 0.) continue;
        float t = (place-cell.y)/cell.z;
        float over = w.x*w.y*cell.x/(1.+exp(min(40.,1.7*t)));
        a.above += over;
        a.over += over;
        a.density += w.x*w.y*cell.x*exp(-.5*t*t)/(2.5066*cell.z);
        a.spread += w.x*w.y*cell.x*cell.z;
        all += w.x*w.y*cell.x;
    }
    if (all > 0.) a.spread /= all;
    return a;
}

// How a puff has moved with the wind. It also rolls around its place on the
// bubble it sits on, small ones faster, and thins out and thickens again as
// droplets form. breath is how thick it is now.
vec3 rollPuff(uint material, vec3 at, float size, out float breath) {
    breath = 1.;
    float time = standColor[3].w;
    if (!isCloud(material) || time == 0.) return vec3(0.);
    if (material != cloudMaterial) return vec3(standColor[1].w,0.,standColor[2].w);
    uint own = pcgHash(floatBitsToUint(at.x) ^ pcgHash(floatBitsToUint(at.z)));
    float around = 6.2831853*float(own >> 10 & 1023u)/1023., turned = 6.2831853*float(own & 1023u)/1023.+time*3.5/max(size,12.);
    breath = .82+.30*sin(.7*turned+around);
    return vec3(standColor[1].w,0.,standColor[2].w)+.42*size*exp(-size/160.)*vec3(cos(around)*cos(turned),.8*sin(turned),sin(around)*cos(turned));
}

// Share of the sun that reaches the land.
float cloudShade(vec3 p) {
    if (!cloudy()) return 1.;
    vec3 sun, color;
    getSunLight(sun,color);
    CloudAt cloud = cloudToward(p,sun);
    return mix(cloudMean(1),exp(-.7*cloud.above),cloud.known);
}

// Light that a puff sends to the camera. Droplets throw most light forward,
// which lines a cloud before the sun with silver. Light that bounced several
// times goes any way and gets deeper into the cloud. Each round of the loop
// stands for more bounces (after Wrenninge and others, "Oz", 2013).
vec3 lampGlow(vec3 p); // lamps.glsl
// thick is how far a puff reaches along the light. From afar one puff stands
// for a whole cloud. Its middle lies deep inside, but from the side of the sun
// one sees no deeper than light gets.
vec3 cloudLight(vec3 p, vec3 dir, float thick) {
    vec3 sun, color;
    getSunLight(sun,color);
    color *= airGain(p,sun);
    CloudAt cloud = cloudToward(p,sun);
    float above = mix(cloudMean(0),cloud.above,cloud.known), c = dot(dir,sun), sum = 0., a = 1., b = 1., g = .82;
    float whole = mix(1.,min(1.,thick*thick/max(1.,cloud.spread*cloud.spread)),cloud.known);
    if (thick > 0.) above = mix(above,min(above,1.),whole*smoothstep(0.,.4,-c));
    for (int i=0; i<5; ++i) {
        float lobe = (1.-g*g)/pow(1.+g*g-2.*g*c,1.5);
        sum += a*exp(-b*above)*min(6.,mix(lobe,(1.-.09)/pow(1.09+.6*c,1.5),.3));
        a *= .62;
        b *= .32;
        g *= .55;
    }
    // After very many bounces a thick cloud throws most of the light back.
    sum += 1.4*clamp(.5-.7*c,0.,1.)*exp(-.28*above);
    // Blue from the sky above, dimmer near the base, and some light from below.
    float up = clamp(((standColor[4].w > 0. ? airHeight(p) : p.y)-cloudPlace.w)/900.,0.,1.);
    vec3 day = vec3(1.);
    if (standColor[4].w > 0.) day = airDay(airMu(p,sun))/airDay(standColor[4].w);
    return .135*color*sum + day*pc.skyAmbient*vec3(.62,.80,1.08)*mix(.42,1.05,up) + .035*color*vec3(1.,.9,.65)*(1.-up)+.22*lampGlow(p);
}

// Light of the sheets above the heaps. Thin ones are ice, which throws light
// forward, and what bounced twice hardly counts. In thick ones light bounces
// until it leaves above or below. One Gaussian stands for a sheet from its base
// to its top, so whoever looks up sees light that came all the way through, and
// whoever looks down sees the lit side.
vec3 sheetLight(vec3 p, vec3 dir, uint material) {
    vec3 sun, color;
    getSunLight(sun,color);
    color *= airGain(p,sun);
    CloudAt cloud = cloudToward(p,sun);
    // What the map does not hold is as thick as such clouds mostly are.
    float whole = mix(material == iceMaterial ? 1. : 8.,cloud.whole,cloud.known), over = cloud.over*cloud.known, c = dot(dir,sun);
    vec3 up = normalize(p+vec3(0.,6371000.,0.)), day = vec3(1.);
    if (standColor[4].w > 0.) day = airDay(airMu(p,sun))/airDay(standColor[4].w);
    float g = .80, h = -.25, ahead = (1.-g*g)/pow(1.+g*g-2.*g*c,1.5), back = (1.-h*h)/pow(1.+h*h-2.*h*c,1.5);
    float ice = .135*(min(7.,.62*ahead+.38*back)+1.1);
    // The share that a thick layer lets through without loss: two streams, with
    // g = .85.
    float through = 1./(1.+.11*whole), below = smoothstep(-.15,.15,dot(dir,up));
    float sheet = .42*max(.05,dot(sun,up))*mix(1.-through,through-.5*exp(-whole),below)+.135*min(6.,ahead)*exp(-.5*whole);
    float thick = smoothstep(.7,5.,whole), shade = 1./(1.+.11*over);
    return color*mix(ice,sheet,thick)*mix(exp(-over),shade,.6)
         + day*pc.skyAmbient*vec3(.62,.80,1.08)*mix(.9,mix(1.05,.25+.8*through,below),thick)*mix(.35,1.,shade) + .22*lampGlow(p);
}

// The clouds along a ray that left the scene: their light, and the share of
// the sky that shows between.
vec4 cloudSpan(vec3 from, vec3 dir, float low, float high, float most, int steps, bool sheets) {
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
        light += left*(1.-through)*(sheets ? sheetLight(p,dir,sheetMaterial) : cloudLight(p,dir,0.));
        left *= through;
    }
    return vec4(light,left);
}
// First the heaps and then the sheets above them, or the other way round for a
// ray that looks down.
vec4 cloudsAlong(vec3 from, vec3 dir) {
    if (!cloudy() || abs(dir.y) < 1.e-3) return vec4(0.,0.,0.,1.);
    vec4 heaps = cloudSpan(from,dir,cloudPlace.w,cloudPlace.w+cloudTop,70000.,40,false);
    if (eyeSet.w <= 0.) return heaps;
    vec4 sheets = cloudSpan(from,dir,cloudPlace.w,15000.,150000.,24,true);
    vec4 first = dir.y > 0. ? heaps : sheets, last = dir.y > 0. ? sheets : heaps;
    return vec4(first.rgb+first.a*last.rgb,first.a*last.a);
}
