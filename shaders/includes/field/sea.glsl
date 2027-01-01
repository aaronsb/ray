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

void drawSea(ivec2 pixel) {
    if (pixel.x >= int(pc.width) || pixel.y >= int(pc.height) || sea.loss.w <= 0.) return;
    // A flat triangle sags below the sphere between its vertices. Its size
    // depends on the tile level, so a height test cuts holes in coarse seas.
    uint mark = lens[seaPixel(lensIndex(pixel))].surface;
    if (mark == 0u) return;
    vec2 uv = (vec2(pixel)+.5)/vec2(pc.width,pc.height);
    vec3 dir = getCameraRay(vec2(uv.x,1.-uv.y)).direction;
    float t;
    // One marks the usual sphere. A local contact stores its positive
    // ray depth here, including the blend outside the hull silhouette.
    float frozen = max(0., -uintBitsToFloat(mark));
    if (mark != 1u && frozen == 0.) t = uintBitsToFloat(mark);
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
    if (drawn > 0.) {
        vec3 rest = spreadOf(seaWind.xy,seaRest.x,seaRest.y);
        s.slope = drawn*lakeSlope(p.xz-waveRest.zw,normalize(alongSurface(dir,s.normal)+vec2(1.e-6,0.)),across,across/max(.005,-dot(dir,s.normal)),rest,mostWaves,uint(seaRest.z));
        s.spread = mix(s.spread,rest,drawn*drawn);
    }
    getSunLight(sun,color);
    vec3 haze = airLight(dir,t), clear = max(vec3(1.e-3),throughAir(vec3(1.),dir,t)-haze);
    s.below = max(vec3(0.),seaShown(pixel)-haze)/clear;
    vec3 light = facetLight(s,p,dir,sunThroughClouds(p,sun).x*hillShade(p),1.-smoothstep(3000.,12000.,airHeight(pc.camPos)));
    light = mix(light,s.below,frozen);
    imageStore(outputImage,pixel,vec4(displayRGB(haze+clear*light),imageLoad(outputImage,pixel).a));
}
