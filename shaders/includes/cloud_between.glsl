// How much the clouds may shade a place, by the lowest point that the light of
// the sun passes on its way there: 0 if it stays over the highest clouds, so that
// none can stand between, and all of it from 2 km further down. Above that a map
// with one mean and one spread for each cell knows only the tail of a curve.
// Other things may still stand there. toward is how far up the light the place lies
// from the middle of the planet. tests/cloud_between.cpp compiles this file too,
// so it uses only what GLSL and C++ share.
float cloudsBetween(float height, float toward, float highest) {
    const float radius = 6371000.;
    float lowest = height;
    if (toward < 0.) {
        // A product in place of a difference of two squares keeps the digits.
        float more = height*(2.*radius+height)-toward*toward;
        lowest = more/(sqrt(max(0.,radius*radius+more))+radius);
    }
    return clamp((highest-lowest)/2000.,0.,1.);
}
