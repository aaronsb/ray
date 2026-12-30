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
const float exposureLit = .04f; // effective coverage that fully selects the lit samples

// The whole-frame meter can mistake a small sunlit disc for a star field.
// As a resolved disc covers the centre, favour the measured lit samples.
// Fade at the limb, at grazing light and when the disc fills the frame.
float exposureRamp(float x) {
    x = clamp(x,0.f,1.f);
    return x*x*(3.f-2.f*x);
}
float exposureSubject(float lit, float radiusInRows, float diameterInFrames, float chordSquared, float incident) {
    float resolved = exposureRamp(2.f*radiusInRows-1.f)*exposureRamp(2.f-diameterInFrames);
    float centred = exposureRamp(2.f*chordSquared);
    float daylight = exposureRamp(incident/.02f);
    return lit + max(0.f,exposureLit-lit)*resolved*centred*daylight;
}

// all is the mean light of the picture, bright that of the places that are not
// dark, lit the share of those places, and most how far the exposure may open.
// High up in the dark, the fewer places are lit the more all of them count.
float exposureWanted(float height, float all, float bright, float lit, float most, float night) {
    float x = clamp((height-exposureLow)/(exposureHigh-exposureLow),0.f,1.f), few = clamp(1.f-lit/exposureLit,0.f,1.f);
    float near = log(exposureFor(all,.35f,most)), far = mix(log(exposureFor(bright,.13f,most)),near,night*few*few*(3.f-2.f*few));
    return exp(mix(near,far,x*x*(3.f-2.f*x)));
}

// A thin limb crossing the meter used to switch an entire sample on or
// off at .03. Give partially lit samples a continuous weight instead.
float exposureWeight(float light) {
    float x = clamp((light-.02f)/.02f,0.f,1.f);
    return x*x*(3.f-2.f*x);
}

// A centred subject can close the iris early. A planet at the edge still
// fills its true share of the view when deciding whether to expose for stars.
float exposureCoverage(float weighted, float area) {
    return max(weighted,area);
}

// Protect a resolved sunlit rim without metering an unresolved speck
// or dimming an ordinary daylight view. Blend in stops like the meter.
float exposureRim(float gain, float lit, float rows, float altitude, float peak) {
    if (peak <= 0.f || gain <= exposureDay) return gain;
    float limit = max(exposureDay,1.f/peak);
    float weight = exposureRamp(rows-1.f)*exposureRamp(altitude-1.f)*exposureRamp(1.f-lit/exposureLit);
    return gain*pow(min(1.f,limit/gain),weight);
}

// Follow the meter in log light. Response is measured in seconds. A single
// frame of empty sky or glare must not move the iris by several stops.
float exposureStep(float now, float want, float seconds) {
    const float stop = .69314718f;
    float dt = clamp(seconds,0.f,.05f);
    float error = log(want/now);
    if (error > -.02f*stop && error < .02f*stop) return now;
    float response = 1.f-exp(-dt/(error < 0.f ? .22f : .55f));
    float stepSize = clamp(error*response,-4.f*stop*dt,2.f*stop*dt);
    return now*exp(stepSize);
}
