// How far the exposure opens or closes for the light of a view, 1 in ordinary
// daylight. Near the ground all places of the picture count, and it closes from
// the light of snow at noon on. High up white clouds fill the view, so it closes
// earlier, and dark places tell nothing, since many of them are space. Both rules
// hold in part between two heights, or the picture would jump on the way up.
//
// At night, and far out where nothing in view is lit, it opens much further, as
// an eye does in the dark or a camera with a long exposure. That counts for all
// of the picture: ground, clouds, lamps and stars.
// tests/exposure.cpp compiles this file too, so it uses only what GLSL and C++
// share.
const float exposureLow = 10000.f, exposureHigh = 20000.f; // meters
const float exposureDay = 7.f, exposureNight = 4000.f; // how far it opens at most

// How much of the night there is, 0 by day. `sunk` is how many degrees the sun
// stands below the horizon that the camera sees. Above the air the sky is black by
// day too, and there the picture tells, see exposureWanted().
float nightAt(float sunk, float height) {
    float x = clamp((height-60000.f)/40000.f,0.f,1.f);
    return max(clamp(sunk/6.f,0.f,1.f),x*x*(3.f-2.f*x));
}
// How far the exposure may open, and the darkest light that counts on the way.
float exposureMost(float night) { return exposureDay*pow(exposureNight/exposureDay,night); }
float exposureLeast(float night) { return .001f*pow(.0001f,night); }

float exposureFor(float light, float limit, float most) {
    if (light < .085f) return min(pow(.085f/light,.75f),most);
    return light > limit ? max(pow(limit/light,.75f),.02f) : 1.f;
}
// all is the mean light of the picture, bright that of the places that are not
// dark, lit the share of those places, and most how far the exposure may open.
// High up in the dark, the fewer places are lit the more all of them count.
float exposureWanted(float height, float all, float bright, float lit, float most, float night) {
    float x = clamp((height-exposureLow)/(exposureHigh-exposureLow),0.f,1.f), few = clamp(1.f-lit/.04f,0.f,1.f);
    float near = log(exposureFor(all,.35f,most)), far = mix(log(exposureFor(bright,.13f,most)),near,night*few*few*(3.f-2.f*few));
    return exp(mix(near,far,x*x*(3.f-2.f*x)));
}
