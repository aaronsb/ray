// How bright the picture is: the way from light to what the display shows, and
// in landscapes the exposure, which follows the last picture.

vec3 displayRGB(vec3 color) {
#ifndef ROOM_FIELD
    if (manyInstances && canopyPlace.w > 0.) color *= standColor[0].w > 0. ? standColor[0].w : 1.;
#endif
    // Compress bright daylight caustics without clipping the channels independently.
    float peak = max(color.r, max(color.g, color.b));
    if (lights[0].intensity > 0. && peak > .75) color *= (.75 + .25 * (peak - .75) / (peak - .5)) / peak;

    // Gamma correction for display
    return pow(clamp(color, 0.0, 1.0), vec3(1.0 / 2.2));
}

#ifndef ROOM_FIELD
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
    for (int k=0; k<grid.x*grid.y; ++k) {
        vec2 at = (vec2(k%grid.x,k/grid.x)+.5)/vec2(grid);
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
    float mean = seen > 0 ? exp(sum/float(seen)) : .1, want = 1.;
    if (mean < .085) want = min(pow(.085/mean,.75),lampLit() ? 4000. : 7.);
    else if (mean > (high ? .13 : .35)) want = max(pow((high ? .13 : .35)/mean,.75),.02);
    want *= eyeSet.x;
    standColor[0].w = exp(mix(log(now),log(want),want < now ? .3 : .08)); // it falls faster than it rises
}
#endif
