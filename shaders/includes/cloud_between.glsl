// The lowest height that the light of the sun passes on its way to a place. Past
// the line of night it first comes down and then climbs again. toward is how far
// up the light the place lies from the middle of the planet. tests/cloud_between.cpp
// compiles this file too, so it uses only what GLSL and C++ share.
float lowestInLight(float height, float toward) {
    const float radius = 6371000.;
    if (toward >= 0.) return height;
    // A product in place of a difference of two squares keeps the digits.
    float more = height*(2.*radius+height)-toward*toward;
    return more/(sqrt(max(0.,radius*radius+more))+radius);
}
// How much the clouds may shade a place: 0 if its light stays over the highest
// clouds, so that none can stand between, and all of it from 2 km further down.
// Above that a map with one mean and one spread for each cell knows only the tail
// of a curve. Other things may still stand there.
float cloudsBetween(float height, float toward, float highest) {
    return clamp((highest-lowestInLight(height,toward))/2000.,0.,1.);
}
