// How far the exposure opens or closes for the light of a view, 1 in ordinary
// daylight. Near the ground all places of the picture count, and it closes from
// the light of snow at noon on. High up white clouds fill the view, so it closes
// earlier, and dark places tell nothing, since many of them are space. Both rules
// hold in part between two heights, or the picture would jump on the way up.
// tests/exposure.cpp compiles this file too, so it uses only what GLSL and C++
// share.
const float exposureLow = 10000.f, exposureHigh = 20000.f; // meters

float exposureFor(float light, float limit, float most) {
    if (light < .085f) return min(pow(.085f/light,.75f),most);
    return light > limit ? max(pow(limit/light,.75f),.02f) : 1.f;
}
// all is the mean light of the picture, bright that of the places that are not
// dark, and most how far the exposure may open.
float exposureWanted(float height, float all, float bright, float most) {
    float x = clamp((height-exposureLow)/(exposureHigh-exposureLow),0.f,1.f);
    return exp(mix(log(exposureFor(all,.35f,most)),log(exposureFor(bright,.13f,most)),x*x*(3.f-2.f*x)));
}
