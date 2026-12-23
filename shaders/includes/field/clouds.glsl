// Clouds in the light of the sun. A map seen from the sun holds, for each ray
// of sunlight, how much cloud it crosses and where: the optical depth, and its
// mean place and spread along the ray. That gives the light at any point, the
// shadows on the land, and a soft copy of the clouds for mirrors.
const uint cloudMaterial = 0xfffffff0u;
const uint standMaterial = 0xffffff00u; // distant forest, plus its color
const int cloudCells = 2048;
const float cloudTop = 2600.; // over the base

bool cloudy() { return cloudPlace.w > -1.e8; }

// Cloud between p and the sun, and how dense it is at p.
float cloudToward(vec3 p, vec3 sun, out float density) {
    vec3 u = normalize(cross(vec3(0.,1.,0.),sun)), v = cross(sun,u);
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
vec3 cloudLight(vec3 p, vec3 dir) {
    vec3 sun, color;
    getSunLight(sun,color);
    float density, above = cloudToward(p,sun,density), c = dot(dir,sun), sum = 0., a = 1., b = 1., g = .82;
    for (int i=0; i<5; ++i) {
        float lobe = (1.-g*g)/pow(1.+g*g-2.*g*c,1.5);
        sum += a*exp(-b*above)*min(6.,mix(lobe,(1.-.09)/pow(1.09+.6*c,1.5),.3));
        a *= .62;
        b *= .32;
        g *= .55;
    }
    // Blue from the sky above, dimmer near the base, and some light from below.
    float up = clamp((p.y-cloudPlace.w)/900.,0.,1.);
    return .135*color*sum + pc.skyAmbient*vec3(.62,.80,1.08)*mix(.42,1.05,up) + .035*color*vec3(1.,.9,.65)*(1.-up);
}

// The sun shines through gaps between clouds, and the lit air shows as rays.
// Each block of 8 x 8 pixels keeps the share of lit air up to 16 distances
// along its middle ray. The clouds are far away, so pixels can read between.
const int airSteps = 16;
const float airReach = 60000.;
uvec2 airGrid() { return min((uvec2(pc.width,pc.height)+7u)/8u+1u,uvec2(480u,271u)); }
uint airSlot(uvec2 block, int k) { return uint(canopyCells*canopyCells+cloudCells*cloudCells)+(block.y*airGrid().x+block.x)*4u+uint(k/4); }
float airWeight(vec3 dir, float t) { return exp(-max(0.,dir.y*t)/2500.-1.5*canopyPlace.w*t); }

// Pass 30, for one block.
void airBlocks(uint i) {
    uvec2 grid = airGrid();
    if (!cloudy() || i >= grid.x*grid.y) return;
    uvec2 block = uvec2(i%grid.x,i/grid.x);
    vec2 uv = 8.*vec2(block)/vec2(pc.width,pc.height);
    vec3 dir = getCameraRay(vec2(uv.x,1.-uv.y)).direction, sun, color;
    getSunLight(sun,color);
    float lit = 0., all = 1.e-6;
    for (int k=0; k<airSteps; ++k) {
        for (int j=0; j<6; ++j) {
            float x = (float(k)+(float(j)+.5)/6.)/float(airSteps), t = airReach*x*x, unused;
            float w = x*airWeight(dir,t);
            lit += w*exp(-cloudToward(pc.camPos+t*dir,sun,unused));
            all += w;
        }
        canopy[airSlot(block,k)][k%4] = lit/all;
    }
}

// Share of the air along a camera ray that the sun shines on.
float sunlitAir(vec3 dir, float far) {
    if (!cloudy()) return 1.;
    vec3 forward = normalize(pc.camTarget-pc.camPos), right = normalize(cross(forward,vec3(0.,1.,0.))), up = cross(right,forward);
    vec2 film = vec2(dot(dir,right),-dot(dir,up))/max(1.e-3,dot(dir,forward))/cam.prevCamPos.w*float(pc.height)+.5*vec2(pc.width,pc.height);
    vec2 at = clamp(film/8.,vec2(0.),vec2(airGrid())-1.001);
    uvec2 c = uvec2(at);
    vec2 f = at-vec2(c);
    float s = clamp(sqrt(far/airReach)*float(airSteps)-1.,0.,float(airSteps)-1.001), share = 0.;
    int k = int(s);
    for (int q=0; q<4; ++q) {
        uvec2 o = uvec2(q & 1,q >> 1);
        vec2 w = mix(1.-f,f,vec2(o));
        share += w.x*w.y*mix(canopy[airSlot(c+o,k)][k%4],canopy[airSlot(c+o,k+1)][(k+1)%4],s-float(k));
    }
    // Close by there is little air, and its share would jump with each step.
    return mix(1.,share,smoothstep(300.,3000.,far));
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
