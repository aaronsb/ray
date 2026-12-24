// Whether a cloud can stand between a place and the sun: not over the highest
// ones where the light comes from above, nor where it passes over them all on
// its way. Other things may still stand there. toward is how far up the light the
// place lies from the middle of the planet. The product in place of a difference
// of two squares keeps the digits near the ceiling. tests/cloud_between.cpp
// compiles this file too, so it uses only what GLSL and C++ share.
bool cloudBetween(float height, float toward, float highest) {
    float over = height-highest;
    return over <= 0. || (toward < 0. && toward*toward > over*(2.*6371000.+height+highest));
}
