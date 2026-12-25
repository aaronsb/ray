// How bright the picture is: the way from light to what the display shows, and
// in landscapes the exposure, which follows the last picture.

#include "glare.glsl"
vec3 displayRGB(vec3 color) {
#ifndef ROOM_FIELD
    if (manyInstances && canopyPlace.w > 0.) color *= standColor[0].w > 0. ? standColor[0].w : 1.;
    if (manyInstances && eyeHow.z > 0.) return pow(clamp(pressColor(max(color,0.),true),0.,1.),vec3(1./2.2));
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
    if (eyeSet.y == 1. || show != 0u) { standColor[0].w = eyeSet.x; return; } // a painted picture tells it nothing
    bool high = airHeight(pc.camPos) > 15000.; // white clouds fill the view, so the exposure falls earlier
    float now = standColor[0].w > 0. ? standColor[0].w : 1., sum = 0., all = 0., plain = 0.;
    // How the places count: 2 is the eye, which adapts to what it looks at, 3 a
    // camera that gives 75 % of the weight to a circle of 12 mm, 4 one of 4 mm.
    int mode = int(eyeSet.y);
    float wide = float(pc.width)/float(pc.height), circle = mode == 4 ? 1./12. : .25;
    const ivec2 grid = ivec2(32,18);
    int seen = 0;
    for (int k=0; k<grid.x*grid.y; ++k) {
        vec2 at = (vec2(k%grid.x,k/grid.x)+.5)/vec2(grid);
        float share = 1.;
        if (mode == 4) at = .5+(at-.5)*2.*circle*vec2(1./wide,1.);
        float off = length((at-.5)*vec2(wide,1.));
        if (mode == 2) { float angle = degrees(atan(off*cam.prevCamPos.w)); share = exp(-angle*angle/100.)+.02; }
        if (mode == 3) share = off < circle ? .75/(3.14159265*circle*circle) : .25/(wide-3.14159265*circle*circle);
        if (mode == 4 && off > circle) continue;
        // What displayRGB pressed together comes apart again, or a white picture
        // would seem darker than it is.
        vec3 c = pow(imageLoad(outputImage,ivec2(at*vec2(pc.width,pc.height))).rgb,vec3(2.2));
        float peak = max(c.r,max(c.g,c.b)), over = min(4.*peak-3.,.97);
        if (eyeHow.z > 0.) c *= freeLong(peak)/max(peak,1.e-6);
        else if (over > 0. && lights[0].intensity > 0.) c *= (.75-.5*over)/(1.-over)/peak;
        c /= now;
        float bright = dot(c,vec3(.25,.65,.10));
        // The dark of space tells nothing about the light.
        if (bright < .03 && high) continue;
        // smooth.comp made the shadows deeper after all else.
        if (eyeHow.w > 0. && bright*now < .12) bright = .12/now*pow(max(bright*now/.12,1.e-6),1./(1.+eyeHow.w));
        // The sun is one or two of 576 places. None counts for more than 4 times
        // white, or a small bright thing would decide what the eye does.
        float place = log(clamp(bright,lampLit() ? 1.e-7 : 1.e-3,mode == 2 ? 4. : 1.e9));
        sum += share*place;
        plain += place; // lamps make it worth seeing in the dark
        all += share;
        ++seen;
    }
    float mean = seen > 0 ? exp(sum/all) : .1, want = 1.;
    vec3 veil = vec3(0.);
    if (mode == 2) {
        // Light that the eye scatters over what it sees falls with the square of
        // the angle to its source (Stiles and Holladay): 10 times the light on the
        // eye, by square degrees. White matter in the sun is what .85 stands for.
        vec3 sun, color;
        getSunLight(sun,color);
        float seenNow = sunBlocked(pc.camPos,sun) ? 0. : 1.;
        if (seenNow > 0. && cloudy()) { CloudAt cloud = cloudToward(pc.camPos,cloudSun.xyz); seenNow = exp(-cloud.known*cloud.above); }
        eyeSeen.w = mix(eyeSeen.w,seenNow,1.-exp(-eyeHow.x/.15));
        veil = eyeHow.y*31.4*.85*color*airGain(pc.camPos,sun)*eyeSeen.w;
        // It is mostly in the picture already, but not where the eye looks at the sun.
        vec3 look = getCameraRay(vec2(.5)).direction;
        float angle = max(1.5,degrees(acos(clamp(dot(look,sun),-1.,1.))));
        mean = max(mean,dot(veil,vec3(.25,.65,.10))/(angle*angle)*max(0.,dot(look,sun)));
    }
    if (mean < .085) want = min(pow(.085/mean,.75),lampLit() ? 4000. : 7.);
    else if (mean > (high ? .13 : .35)) want = max(pow((high ? .13 : .35)/mean,.75),.02);
    // The eye goes at most a stop and a half below what the whole picture asks for.
    // So the land stays in sight while one looks at the sun.
    if (mode == 2 && seen > 0) {
        float even = exp(plain/float(seen)), top = high ? .13 : .35;
        want = max(want,min(1.,pow(top/even,.75))/(eyeHow.y > 0. ? 16. : 2.83)); // with the veil, for comparison, four stops
    }
    want *= eyeSet.x;
    // By time, in seconds to 1/e. Those of a camera are what .3 and .08 a frame
    // were at 60 frames a second.
    float step_ = 1.-exp(-eyeHow.x/(mode == 2 ? (want < now ? .15 : 1.2) : want < now ? .04673 : .19989));
    standColor[0].w = exp(mix(log(now),log(want),step_)); // it falls faster than it rises
    eyeSeen.rgb = veil*standColor[0].w;
}
#endif
