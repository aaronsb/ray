// Between linear light and what the display shows, before its gamma. The
// brightest channel goes through here and the others keep their ratio to it.
// Up to .75 nothing changes, and all light above that fits below 1. The way
// back ends at 8.8, since rounding leaves nothing to tell higher ones apart.
// tests/sun_disc.cpp compiles this too.
float pressPeak(float peak) { return peak > .75 ? .75+.25*(peak-.75)/(peak-.5) : peak; }
float freePeak(float shown) {
    float over = 4.*shown-3.;
    if (over > .97) over = .97;
    return over > 0. ? (.75-.5*over)/(1.-over) : shown;
}

// The disc of the sun, which pass 7 of splat_resolve.comp lays over the sky and
// behind the clouds. airDisk() gives it 20, and this makes it bright enough to
// show through thin cloud. See discShare() for where it ends.
const float discBehind = 50.;
// One channel of the disc for the display. `light` is the picture without the
// sun and `glow` its brightest channel, `sun` and `peak` are the same with the
// sun and not pressed yet. A low sun is orange, and pressing by the brightest
// channel takes green and blue from it, so that it would be darker than a white
// glow around it. The brighter the glow, the more each channel goes its own way,
// which turns the sun white, and none ever falls below the glow. That counts for
// the sun's part of the light alone, so nothing changes where none comes by.
float discChannel(float light, float glow, float sun, float peak) {
    float t = glow < .6 ? 0. : glow > .95 ? 1. : (glow-.6)/.35, part = 1.-freePeak(glow)/peak;
    float white = part > 0. ? part*t*t*(3.-2.*t) : 0.;
    float hue = sun*pressPeak(peak)/peak, shown = hue+white*(pressPeak(sun)-hue);
    return shown > light ? shown : light;
}
// How much of a pixel leaves and other matter leave open to the sun. `solid` is
// what they cover, and Gaussians never cover a pixel quite.
float discOpen(float solid) { return solid < .97 ? 1.-solid/.97 : 0.; }
// The share of the sun that cloud lets by in that open part. `through` is the
// share that all Gaussians let by, leaves among them. They draw the edge of a
// cloud, but none covers more than .99, so a few of them let more by than a
// thick cloud does. `depth` is that of the map of cloud shadows, which is right
// there. Its cells are wider than a gap between clouds, though, so it only
// counts where the Gaussians see cloud too, from a depth of 1 on and fully at 3.
// The light that droplets scatter drowns the true disc at a depth of 10 to 12.
// A small dark cumulus here is only about 10 deep, though, and the eye finds a
// circle in it at once, so the disc fades from a depth of 6 on and ends at 10.
float discShare(float through, float depth, float solid) {
    float cloud = through/(solid < .97 ? 1.-solid : .03);
    float seen = -log(cloud > 1.e-9 ? cloud : 1.e-9), trust = seen < 1. ? 0. : seen > 3. ? 1. : .5*(seen-1.);
    float all = seen+(depth > seen ? trust*(depth-seen) : 0.), end = all < 6. ? 0. : all > 10. ? 1. : .25*(all-6.);
    return discBehind*exp(-all)*(1.-end*end*(3.-2.*end));
}
