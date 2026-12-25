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

// The disc of the sun behind Gaussians. The color of the sky holds it at 20,
// which is white already. Behind cloud the rest counts: the true disc is about
// 100,000 times as bright as a cloud in the sun, but the light that droplets
// scatter forward drowns it at a depth of 10 to 12, and with 50 it ends there.
const float discBehind = 50.;
// How much of a pixel leaves and other matter leave open to the sun. `solid` is
// what they cover, and Gaussians never cover a pixel quite.
float discOpen(float solid) { return solid < .97 ? 1.-solid/.97 : 0.; }
// The share of the sun that cloud lets by in that open part. `through` is the
// share that all Gaussians let by, leaves among them. They draw the edge of a
// cloud, but none covers more than .99, so a few of them let more by than a
// thick cloud does. `depth` is that of the map of cloud shadows, which is right
// there and too coarse for the edge. The darker one counts.
float discShare(float through, float depth, float solid) {
    float mapped = exp(-depth), cloud = through/(solid < .97 ? 1.-solid : .03);
    return discBehind*(mapped < cloud ? mapped : cloud);
}
