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
// lower edges of clouds better than sums at eight heights can.
//
// With the sun near the horizon a ray may run along the light for 200 km and meet
// the shade of one cloud after the other, which eight heights cannot tell. Points
// on the ray can, and it crosses hardly any shadows there. All steps do so below
// 2 degrees, and the first few from 4 degrees on. mu is the sine of the sun's height.
const int directSteps = 6, directPoints = 4;
int shaftDirect(float mu) { return directSteps+int(round(float(airSlices-directSteps)*(1.-smoothstep(.035,.07,mu)))); }
// The direct section reaches beyond the knee only with a low sun. Long
// intervals there can cross the whole twilight gradient. Keep the original
// cloud and hill samples but resolve the changing light inside the gas.
int airSteps(float start, float h0, float h1, float top, int points) {
    bool inAir = min(h0,h1) < top && max(h0,h1) > 0.;
    return points > 0 && start >= airNear && inAir ? 4 : 1;
}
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
// light. low has the lower four heights.
//
// That is for the heaps. Sheets above them are wide and soft, so a few points in
// each step find their shade. The same points stand for all clouds from the seventh
// height on: only towers reach that far up, and sums that know nothing between
// there and the eighth height would let their shade fade out far above their tops.
struct ShadeSum { vec4 low, high; };
const int sheetPoints = 2;
const vec4 shadeLow = vec4(-1500.,-100.,400.,900.), shadeHigh = vec4(1500.,2300.,4000.,10000.);

// How much points count in place of the sums on a stretch between two heights.
float shaftUp(float from, float to) { return smoothstep(shadeHigh.y,shadeHigh.z,min(from,to)); }

// How much of a cloud of some depth is over a height, if its middle lies under
// it by so many times its spread. Of the light, 1-exp(-depth) is gone.
vec4 depthOver(float depth, vec4 under) { return depth/(1.+exp(min(vec4(40.),1.7*under))); }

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
// The lines of a view: the angle of the first one on the map and that between two.
// They reach this far beyond each edge of the picture, in parts of its size. Clouds
// ask for the air toward their middle, which may lie outside.
struct ShaftFan { float from, turn; };
const float shaftMargin = .2, shaftRound = 6.2831853;
float shaftTurn(vec2 a, vec2 b) { return atan(a.x*b.y-a.y*b.x,a.x*b.x+a.y*b.y); }
// a to d are the corners of the view on the map, one after the other. The lines
// take the whole turn if the sun or the place opposite to it is in view.
ShaftFan shaftFan(vec2 a, vec2 b, vec2 c, vec2 d) {
    float one = shaftTurn(a,b), two = one+shaftTurn(b,c), three = two+shaftTurn(c,d);
    float low = min(min(0.,one),min(two,three)), high = max(max(0.,one),max(two,three));
    ShaftFan fan;
    fan.turn = shaftRound/float(shaftLines);
    // Steps of a fixed kind keep the lines where they are while the view turns.
    if (abs(three+shaftTurn(d,a)) < 3.) fan.turn *= pow(2.,-floor(max(0.,log(shaftRound*(1.-2./float(shaftLines))/max(1.e-3,high-low))/log(2.))));
    fan.from = floor((atan(a.y,a.x)+low)/fan.turn)*fan.turn;
    return fan;
}
// The place of a direction among the lines. Beside all of them it is the closest.
float shaftLine(ShaftFan fan, vec2 way) {
    float all = shaftRound/fan.turn, last = float(shaftLines)-1., x = (atan(way.y,way.x)-fan.from)/fan.turn;
    x -= all*floor(x/all);
    if (all < 1.5*float(shaftLines)) return min(x,last+.999); // the whole turn: the first follows the last
    return x <= last ? x : x < .5*(last+all) ? last : 0.;
}

float shaftPlace(ShaftReach s, float x) { return s.start+s.size*x*(s.even+(1.-s.even)*x); }
float shaftWhere(ShaftReach s, float r) {
    float q = clamp((r-s.start)/s.size,0.,1.);
    return s.even == 1. ? q : min(1.,(sqrt(s.even*s.even+4.*(1.-s.even)*q)-s.even)/(2.*(1.-s.even)));
}
