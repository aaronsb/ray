// How much a cell counts at a distance from its middle, in cells: a quadratic
// B-spline over three cells. The weights of the cells around any place sum up to
// 1, and neither they nor their slope jump, so no edge of a cell shows.
// tests/cloud_shade.cpp compiles this file too, so it uses only what GLSL and
// C++ share.
float cellWeight(float away) {
    float a = abs(away), b = max(0.f,1.5f-a);
    return a < .5f ? .75f-a*a : .5f*b*b;
}
