// Clouds in the light of the sun. A map seen from the sun holds, for each ray
// of sunlight, how much cloud it crosses and where: the optical depth, and its
// mean place and spread along the ray. That gives the light at any point, the
// shadows on the land, and a soft copy of the clouds for mirrors.
const uint cloudMaterial = 0xfffffff0u;
const uint standMaterial = 0xffffff00u; // distant forest, plus its color
const int cloudCells = 2048;
const float cloudTop = 2600.; // over the base

vec3 airGain(vec3 p, vec3 sun);
vec3 airDay(float mu);
float airMu(vec3 p, vec3 sun);
float airHeight(vec3 p);
bool cloudy() { return cloudPlace.w > -1.e8; }

// Cloud between p and the sun, and how dense it is at p.
float cloudToward(vec3 p, vec3 sun, out float density) {
    p.xz -= vec2(standColor[1].w,standColor[2].w); // the wind carries the map along
    sun = cloudSun.xyz; // of the map, since the sun may have moved on a little
    vec3 u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    vec2 at = (vec2(dot(p,u),dot(p,v))-cloudPlace.xy)/cloudPlace.z-.5;
    ivec2 c = ivec2(floor(at));
    vec2 f = at-vec2(c);
    float place = dot(p,sun), above = 0.;
    density = 0.;
    if (any(lessThan(c,ivec2(0))) || any(greaterThanEqual(c,ivec2(cloudCells-1)))) return 0.;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec3 cell = canopy[canopyCells*canopyCells+q.y*cloudCells+q.x].xyz;
        if (cell.x <= 0.) continue;
        vec2 w = mix(1.-f,f,vec2(o));
        float t = (place-cell.y)/cell.z;
        above += w.x*w.y*cell.x/(1.+exp(min(40.,1.7*t)));
        density += w.x*w.y*cell.x*exp(-.5*t*t)/(2.5066*cell.z);
    }
    return above;
}

// How a puff has moved with the wind. It also rolls around its place on the
// bubble it sits on, small ones faster, and thins out and thickens again as
// droplets form. breath is how thick it is now.
vec3 rollPuff(uint material, vec3 at, float size, out float breath) {
    breath = 1.;
    float time = standColor[3].w;
    if (material != cloudMaterial || time == 0.) return vec3(0.);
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
    float unused;
    return exp(-.7*cloudToward(p,sun,unused));
}

// Light that a puff sends to the camera. Droplets throw most light forward,
// which lines a cloud before the sun with silver. Light that bounced several
// times goes any way and gets deeper into the cloud. Each round of the loop
// stands for more bounces (after Wrenninge and others, "Oz", 2013).
vec3 lampGlow(vec3 p); // lamps.glsl
vec3 cloudLight(vec3 p, vec3 dir) {
    vec3 sun, color;
    getSunLight(sun,color);
    color *= airGain(p,sun);
    float density, above = cloudToward(p,sun,density), c = dot(dir,sun), sum = 0., a = 1., b = 1., g = .82;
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

// The clouds along a ray that left the scene: their light, and the share of
// the sky that shows between.
vec4 cloudsAlong(vec3 from, vec3 dir) {
    if (!cloudy() || abs(dir.y) < 1.e-3) return vec4(0.,0.,0.,1.);
    float a = (cloudPlace.w-from.y)/dir.y, b = (cloudPlace.w+cloudTop-from.y)/dir.y;
    float near = max(0.,min(a,b)), far = min(70000.,max(a,b));
    if (far <= near) return vec4(0.,0.,0.,1.);
    vec3 sun, color, light = vec3(0.);
    getSunLight(sun,color);
    const int steps = 40;
    float size = (far-near)/float(steps), left = 1.;
    for (int i=0; i<steps && left>.02; ++i) {
        vec3 p = from+(near+size*(float(i)+rand()))*dir;
        float density;
        cloudToward(p,sun,density);
        if (density < 1.e-5) continue;
        float through = exp(-density*size);
        light += left*(1.-through)*cloudLight(p,dir);
        left *= through;
    }
    return vec4(light,left);
}
