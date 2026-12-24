// Shafts of light below clouds. In the map of clouds seen from the sun, all
// rays of a view are lines that leave one point, the eye. The shade along such
// lines is added up once for each frame. The mean shade between any two places
// on a ray is then the difference of two sums, however far apart they are
// (epipolar sampling, after Engelhardt and Dachsbacher 2010, with running sums
// in place of samples). tests/shafts.cpp compiles this file too, so
// it uses only what GLSL and C++ share.

const int shaftLines = 1024, shaftSamples = 512;

// Where the light of the air is kept along a ray, for x from 0 to 1: 30 of 48
// slices lie within 60 km, where shafts show, and the rest reach to `end`.
const int airSlices = 48;
const float airKnee = .625, airNear = 60000., airBend = 1.6;
float airPlace(float x, float end) {
    return x < airKnee ? airNear*pow(x/airKnee,airBend) : airNear*pow(x/airKnee,log(end/airNear)/log(1./airKnee));
}
float airWhere(float t, float end) {
    return min(1.,airKnee*pow(max(t,1.e-3)/airNear,t < airNear ? 1./airBend : log(1./airKnee)/log(end/airNear)));
}

// Shade as numbers that add up: how much of the sun is gone below the cloud,
// and times that, the height where half of it is gone and how softly it ends.
// Heaps and the sheets over them stay apart.
struct ShadeSum { vec3 heap, sheet; };

// Light falls by exp(-depth*s), where s goes from 0 above a cloud to 1 below
// it. In a deep cloud nearly all is gone close to its top. This gives the
// middle and the width of a step from light to shade that fits, for a middle
// of 0 and a width of 1.
vec2 shadeEdge(float depth) {
    float all = 1.-exp(-depth);
    float quarter = -log(1.-.25*all)/depth, half_ = -log(1.-.5*all)/depth, most = -log(1.-.75*all)/depth;
    return vec2(log(1./half_-1.)/1.7,(log(1./quarter-1.)-log(1./most-1.))/2.1972);
}
vec3 shadeOf(float dark, float depth, float high, float wide) {
    vec2 edge = shadeEdge(max(depth,1.e-3));
    return dark*vec3(1.,high+wide*edge.x,wide*edge.y);
}
// What the map says beyond its edge, as shade that ends within the heaps.
ShadeSum shadeBeyond(float dark, float base) {
    ShadeSum s;
    s.heap = dark*vec3(1.,base+1300.,700.);
    s.sheet = vec3(0.);
    return s;
}

// The mean of 1/(1+exp(x)) for x that goes evenly from a to b.
float softStep(float x) { return x > 30. ? x : log(1.+exp(max(x,-30.))); }
float meanBelow(float a, float b) {
    return abs(b-a) < .1 ? 1./(1.+exp(clamp(.5*(a+b),-30.,30.))) : 1.-(softStep(b)-softStep(a))/(b-a);
}
// The share of the sun that a stretch of a ray gets between two heights.
float shadeLost(vec3 shade, float from, float to) {
    if (shade.x < 1.e-6) return 0.;
    float high = shade.y/shade.x, soft = 1.7/max(20.,shade.z/shade.x);
    return shade.x*meanBelow(soft*(from-high),soft*(to-high));
}
float shadeLight(ShadeSum mean, float from, float to) {
    return clamp(1.-shadeLost(mean.heap,from,to)-shadeLost(mean.sheet,from,to),0.,1.);
}

// The mean of smoothstep(-edge,edge,x) for x that goes evenly from a to b: how
// much of a stretch lies above the shadow of a hill.
float areaAbove(float x, float edge) {
    float s = clamp(.5+.5*x/edge,0.,1.);
    return x > edge ? x : 2.*edge*s*s*s*(1.-.5*s);
}
float meanAbove(float a, float b, float edge) {
    if (abs(b-a) > .01*edge) return clamp((areaAbove(b,edge)-areaAbove(a,edge))/(b-a),0.,1.);
    float s = clamp(.5+.25*(a+b)/edge,0.,1.);
    return s*s*(3.-2.*s);
}

// Distances of the samples on a line, in meters across the map. Lines start
// where the map does, and near an eye above the map the samples lie closer.
struct ShaftReach { float start, size, even; };
ShaftReach shaftReach(float off, float half_) { // from the eye to the middle of the map, and half its side
    ShaftReach s;
    float corner = 1.4143*half_;
    s.start = max(0.,off-corner);
    s.size = off+corner-s.start;
    s.even = s.start > 0. ? 1. : .3;
    return s;
}
float shaftPlace(ShaftReach s, float x) { return s.start+s.size*x*(s.even+(1.-s.even)*x); }
float shaftWhere(ShaftReach s, float r) {
    float q = clamp((r-s.start)/s.size,0.,1.);
    return s.even == 1. ? q : min(1.,(sqrt(s.even*s.even+4.*(1.-s.even)*q)-s.even)/(2.*(1.-s.even)));
}
