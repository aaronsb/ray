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
// Close to the eye steps are short, so a few points in each do, and they know the
// lower edges of clouds better than sums at eight heights can. With a low sun more
// steps do so, see directNow() in air.glsl.
const int directSteps = 6, directPoints = 4;
float airPlace(float x, float end) {
    return x < airKnee ? airNear*pow(x/airKnee,airBend) : airNear*pow(x/airKnee,log(end/airNear)/log(1./airKnee));
}
float airWhere(float t, float end) {
    return min(1.,airKnee*pow(max(t,1.e-3)/airNear,t < airNear ? 1./airBend : log(1./airKnee)/log(end/airNear)));
}

// Shade as numbers that add up: the share of the sun that is gone at eight
// heights over the base of the clouds. A ray between two of them gets a mix, and
// above all clouds nothing is gone. No single height would do, since in one
// step of a ray near and far clouds shade it, which stand far apart along the
// light. low has the lower four heights. A sheet over the heaps is thin and lies
// at nearly one height, so it has numbers of its own: what is gone below it, and
// that times the height where half of it is gone and how softly it ends.
struct ShadeSum { vec4 low, high; vec3 sheet; };
const vec4 shadeLow = vec4(-1500.,-100.,400.,900.), shadeHigh = vec4(1500.,2300.,4000.,10000.);

// How much of a cloud of some depth is over a height, if its middle lies under
// it by so many times its spread. Of the light, 1-exp(-depth) is gone.
vec4 depthOver(float depth, vec4 under) { return depth/(1.+exp(min(vec4(40.),1.7*under))); }

// What a sheet takes, as one step from light to shade. In a deep one nearly all
// is gone close to its top. This gives the middle and the width of a step that
// fits, for a middle of 0 and a width of 1.
vec2 shadeEdge(float depth) {
    float all = 1.-exp(-depth);
    float quarter = -log(1.-.25*all)/depth, half_ = -log(1.-.5*all)/depth, most = -log(1.-.75*all)/depth;
    return vec2(log(1./half_-1.)/1.7,(log(1./quarter-1.)-log(1./most-1.))/2.1972);
}
vec3 sheetOf(float depth, float high, float wide) {
    vec2 edge = shadeEdge(max(depth,1.e-3));
    return (1.-exp(-depth))*vec3(1.,high+wide*edge.x,wide*edge.y);
}
// The mean of 1/(1+exp(x)) for x that goes evenly from a to b.
float softStep(float x) { return x > 30. ? x : log(1.+exp(max(x,-30.))); }
float meanBelow(float a, float b) {
    return abs(b-a) < .1 ? 1./(1.+exp(clamp(.5*(a+b),-30.,30.))) : 1.-(softStep(b)-softStep(a))/(b-a);
}
float sheetLost(vec3 mean, float from, float to) {
    if (mean.x < 1.e-6) return 0.;
    float high = mean.y/mean.x, soft = 1.7/max(5.,mean.z/mean.x);
    return mean.x*meanBelow(soft*(from-high),soft*(to-high));
}

// How much each height counts on a stretch of a ray between two heights: the
// integral of a tent over each of them, from far below up to h.
vec4 tentBelow(vec4 before, vec4 at, vec4 after, float h) {
    vec4 up = clamp((h-before)/(at-before),0.,1.), down = clamp((h-at)/(after-at),0.,1.);
    return .5*(at-before)*up*up+(after-at)*(down-.5*down*down);
}
struct ShadeWeights { vec4 low, high; };
ShadeWeights shadeWeights(float from, float to, float top) {
    float low = min(from,to), high = max(from,to);
    if (high-low < 20.) { low -= 10.; high += 10.; } // or the differences would be rounding
    // Below the lowest height the shade is the same all the way down.
    vec4 before = vec4(shadeLow.x-.01,shadeLow.x,shadeLow.y,shadeLow.z), after = vec4(shadeLow.y,shadeLow.z,shadeLow.w,shadeHigh.x);
    ShadeWeights w;
    w.low = tentBelow(before,shadeLow,after,high)-tentBelow(before,shadeLow,after,low);
    w.low.x += min(high,shadeLow.x)-min(low,shadeLow.x);
    before = vec4(shadeLow.w,shadeHigh.x,shadeHigh.y,shadeHigh.z);
    after = vec4(shadeHigh.y,shadeHigh.z,shadeHigh.w,top);
    w.high = tentBelow(before,shadeHigh,after,high)-tentBelow(before,shadeHigh,after,low);
    w.low = w.low/(high-low);
    w.high = w.high/(high-low);
    return w;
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
