// The sea of a planet. Its tiles are ground with a level surface in the color
// of its depth, and the camera pass draws them like any ground. This pass
// follows it and lets the surface mirror. Waves that a pixel can show tilt it,
// and the others are a Gaussian of slopes. From high up all of them are, so the
// same code serves an eye above the water and one in orbit.

// displayRGB() and the exposure undone.
vec3 seaShown(ivec2 pixel) {
    vec3 c = pow(imageLoad(outputImage,pixel).rgb,vec3(2.2));
    float peak = max(c.r,max(c.g,c.b)), over = min(4.*peak-3.,.9);
    if (over > 0. && lights[0].intensity > 0.) c *= (.75-.5*over)/(1.-over)/peak;
    return canopyPlace.w > 0. && standColor[0].w > 0. ? c/standColor[0].w : c;
}

// The sheet is clipped against the traced terrain. Only leaves of the
// interval hierarchy intersecting this ray need a plane and bank test.
// Positive travel time increases downstream. Phase has a 16 second wrap.
bool currentHit(vec3 dir, inout float t, out vec3 normal, out vec2 ripple, out float ice) {
    const uint base = 2u*mostWaves;
    uint end = uint(waves[base].x);
    bool found = false;
    vec3 inv = 1./mix(dir,vec3(1.e-12),lessThan(abs(dir),vec3(1.e-12)));
    for (uint i=1u; i<end;) {
        vec4 lo = waves[base+i], hi = waves[base+i+1u];
        vec3 a = (lo.xyz-pc.camPos)*inv, b = (hi.xyz-pc.camPos)*inv;
        vec3 near = min(a,b), far = max(a,b);
        uint k = base+i+2u;
        i = uint(lo.w);
        if (max(max(0.,near.x),max(near.y,near.z)) > min(min(t,far.x),min(far.y,far.z))) continue;
        if (hi.w == 0.) { i = k-base; continue; }
        vec4 start = waves[k], finish = waves[k+1u], motion = waves[k+2u];
        vec3 ab = finish.xyz-start.xyz;
        float len = length(ab);
        if (len < .001) continue;
        vec3 axis = ab/len, radial = normalize(start.xyz+.5*ab+vec3(0.,seaRest.w,0.));
        vec3 side = cross(radial,axis);
        if (dot(side,side) < 1.e-6) continue;
        side = normalize(side);
        vec3 n = cross(axis,side);
        float down = -dot(dir,n);
        if (down < .0001) continue;
        vec3 from = pc.camPos-start.xyz;
        float depth = dot(from,n)/down;
        if (depth <= 0. || depth >= t) continue;
        vec3 local = from+depth*dir;
        float u = clamp(dot(local,axis)/len,0.,1.);
        if (length(local-ab*u) > start.w) continue;
        t = depth;
        normal = n;
        ice = mix(motion.y,motion.z,u);
        float phase = 6.2831853*(finish.w+u*motion.x)/16.;
        float x = dot(local,side);
        float footprint = depth*cam.prevCamPos.w/float(pc.height)/down;
        float frequency = motion.x/len;
        float visible = 1.-smoothstep(.15,.48,footprint*max(1.4,frequency));
        vec2 along = alongSurface(axis,n);
        ripple = visible*(1.-ice)*(
            along*(.045*cos(9.*phase+1.8*sin(x*2.1))+.032*sin(16.*phase-4.3*x))+
            vec2(-along.y,along.x)*.036*cos(13.*phase+7.8*x));
        found = true;
    }
    return found;
}

void drawSea(ivec2 pixel) {
    if (pixel.x >= int(pc.width) || pixel.y >= int(pc.height) || sea.loss.w <= 0.) return;
    // A flat triangle sags below the sphere between its vertices. Its size
    // depends on the tile level, so a height test cuts holes in coarse seas.
    uint mark = lens[seaPixel(lensIndex(pixel))].surface;
    if (mark == 0u && waves[2u*mostWaves].x == 0.) return;
    vec2 uv = (vec2(pixel)+.5)/vec2(pc.width,pc.height);
    vec3 dir = getCameraRay(vec2(uv.x,1.-uv.y)).direction;
    float t;
    // One marks the usual sphere. A local contact stores its positive
    // ray depth here, including the blend outside the hull silhouette.
    float frozen = max(0., -uintBitsToFloat(mark));
    bool flowing = mark == 0u;
    vec3 sheet;
    vec2 ripple;
    float bed = 0.;
    if (flowing) {
        float forward = dot(dir,normalize(pc.camTarget-pc.camPos));
        if (forward <= 0.) return;
        bed = uintBitsToFloat(lens[lensIndex(pixel)].rg)/forward;
        t = bed;
        if (!currentHit(dir,t,sheet,ripple,frozen)) return;
        lens[lensIndex(pixel)].rg = floatBitsToUint(t*forward);
    } else if (mark != 1u && frozen == 0.) t = uintBitsToFloat(mark);
    else if (!hitLevel(pc.camPos,dir,sea.glow.w,t)) return;
    float across = t*cam.prevCamPos.w/float(pc.height);
    vec3 p = pc.camPos+t*dir, sun, color;
    Surface s;
    s.normal = normalize(p+vec3(0.,airRadius,0.));
    s.ior = sea.loss.w;
    s.slope = vec2(0.);
    s.spread = spreadOf(seaWind.xy,seaWind.z,seaWind.w);
    // From high up the few straight waves would show as a lattice, so they give
    // way to the Gaussian before a pixel is as wide as they are long.
    float drawn = 1.-smoothstep(.5,2.,across);
    if (flowing) {
        s.normal = sheet;
        s.slope = ripple;
        s.spread = vec3(.0016,.0016,0.);
    } else if (drawn > 0.) {
        vec3 rest = spreadOf(seaWind.xy,seaRest.x,seaRest.y);
        s.slope = drawn*lakeSlope(p.xz-waveRest.zw,normalize(alongSurface(dir,s.normal)+vec2(1.e-6,0.)),across,across/max(.005,-dot(dir,s.normal)),rest,mostWaves,uint(seaRest.z));
        s.spread = mix(s.spread,rest,drawn*drawn);
    }
    getSunLight(sun,color);
    vec3 haze = airLight(dir,t), clear = max(vec3(1.e-3),throughAir(vec3(1.),dir,t)-haze);
    s.below = max(vec3(0.),seaShown(pixel)-haze)/clear;
    float lit = sunThroughClouds(p,sun).x*hillShade(p);
    if (flowing) {
        vec3 daylight = landscapeLight(p,s.normal)+max(0.,dot(sun,s.normal))*lit*color*airGain(p,sun);
        vec3 through = exp(-sea.loss.rgb*min(80.,bed-t));
        s.below = mix(sea.glow.rgb*daylight,s.below,through);
        s.below = mix(s.below,daylight*waves[2u*mostWaves].yzw,frozen);
    }
    vec3 light = facetLight(s,p,dir,lit,1.-smoothstep(3000.,12000.,airHeight(pc.camPos)));
    light = mix(light,s.below,frozen);
    imageStore(outputImage,pixel,vec4(displayRGB(haze+clear*light),imageLoad(outputImage,pixel).a));
}
