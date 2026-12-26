// Ozone between two heights. It thins out in a straight line from 25 km to
// nothing at 10 and at 40 km. tests/ozone.cpp compiles this file too, so it uses
// only what GLSL and C++ share, and an f after numbers, or C++ would count finer.
float ozoneAt(float h) { return max(0.f,1.f-abs(h-25000.f)/15000.f); }
// All of it below a height, in meters of air as dense in ozone as at 25 km.
float ozoneBelow(float h) {
    float x = clamp((h-25000.f)/15000.f,-1.f,1.f);
    return 15000.f*(x < 0.f ? .5f*(1.f+x)*(1.f+x) : 1.f-.5f*(1.f-x)*(1.f-x));
}
// The mean along a way that climbs evenly from one height to another. From space
// nearly all of the way is empty, so a few samples of it say nothing. If one of
// them falls into the layer, a cloud there loses its red and green.
float ozoneBetween(float a, float b) {
    return abs(b-a) < 100.f ? .5f*(ozoneAt(a)+ozoneAt(b)) : (ozoneBelow(b)-ozoneBelow(a))/(b-a);
}
