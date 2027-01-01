// The lowest height that the light of the sun passes on its way to a place. Past
// the line of night it first comes down and then climbs again. toward is how far
// up the light the place lies from the middle of the planet. tests/cloud_between.cpp
// compiles this file too, so it uses only what GLSL and C++ share.
float lowestInLight(float height, float toward, float radius) {
    if (toward >= 0.) return height;
    // A product in place of a difference of two squares keeps the digits.
    float more = height*(2.*radius+height)-toward*toward;
    return more/(sqrt(max(0.,radius*radius+more))+radius);
}
// How much the clouds may shade a place: 0 if its light stays over the highest
// clouds, so that none can stand between, and all of it from 2 km further down.
// Above that a map with one mean and one spread for each cell knows only the tail
// of a curve. Other things may still stand there.
float cloudsBetween(float height, float toward, float highest, float radius) {
    return clamp((highest-lowestInLight(height,toward,radius))/2000.,0.,1.);
}

// A local map projects along the sunlight. Near sunset that projection
// can put a distant bank of clouds in the same cell as one overhead.
// Fade to the distant light over the ground as well as at the map edges.
// The inner half keeps full detail. Leave room for the map to follow
// the eye in steps of 15 percent of its reach.
// Follow the desired map radius from LiveLand on each frame. A cached
// width would change the blend of a whole ring of receivers on upload.
float localCloudShare(float away, float eyeHeight) {
    float reach = max(50000.f,2.f*eyeHeight);
    float t = clamp((away - .5f*reach)/(.35f*reach),0.f,1.f);
    return 1.f-t*t*(3.f-2.f*t);
}
