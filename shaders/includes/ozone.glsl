// Ozone between two heights. It thins out in a straight line from 25 km to
// nothing at 10 and at 40 km. tests/ozone.cpp compiles this file too, so it uses
// only what GLSL and C++ share.
float ozoneAt(float h) { return max(0.,1.-abs(h-25000.)/15000.); }
// All of it below a height, in meters of air as dense in ozone as at 25 km.
float ozoneBelow(float h) {
    float x = clamp((h-25000.)/15000.,-1.,1.);
    return 15000.*(x < 0. ? .5*(1.+x)*(1.+x) : 1.-.5*(1.-x)*(1.-x));
}
// The mean along a way from one height to another. From space nearly all of the way
// is empty, so a few samples of it say nothing. If one of them falls into the
// layer, a cloud there loses its red and green.
float ozoneBetween(float a, float b) {
    return abs(b-a) < 100. ? .5*(ozoneAt(a)+ozoneAt(b)) : (ozoneBelow(b)-ozoneBelow(a))/(b-a);
}
