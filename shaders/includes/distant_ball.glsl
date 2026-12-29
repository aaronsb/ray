// A ball far beyond the scene, with rings or without, as one pixel sees it.
// Lengths count in radii of the ball and from its middle, so the numbers stay
// small wherever it is. The processor works out where it is in doubles, see
// src/apps/ray/distant.h.
//
// A ball smaller than a pixel would flicker, since a ray hits or misses it. So
// it turns into a point with the same light, spread over some pixels.
//
// tests/distant.cpp compiles this too. Whoever includes it brings four functions:
//   float distantSheetDepth(DistantBody b, vec3 n, float span)
//     vertical optical depth at this normal, filtered over an angular footprint
//   float distantDetail(uint index, float u, float v, float dx, float dy, float pixel)
//     repeating linear red, with a path gradient and a pixel footprint
//   vec3 distantPaint(DistantBody b, vec3 n, vec3 across, vec3 along, float incidence)
//     its diffuse response over this pixel. Negative incidence requests mean colour.
//   float distantStrip(DistantBody b, float from, float to, OUT(vec3) color)
//     how much its rings hide between two distances from the middle, seen from
//     straight above, and in what color. Both places lie on the rings

const float distantPi = 3.14159265;

// ---- A point of light

// The share of its light that a pixel gets whose middle is so far away, squared
// and in pixels. Narrower than this, the sum over all pixels would depend on
// where between them the point lies, and it would twinkle when the view turns.
const float distantSpread = .75, distantSpot = 2.75; // where it ends
float distantShare(float off2) {
    return off2 > distantSpot*distantSpot ? 0. : exp(-.5*off2/(distantSpread*distantSpread))/(2.*distantPi*distantSpread*distantSpread);
}

// Lights lie in cells of a square that holds all directions: the ball becomes an
// octahedron, and that unfolds (Engelhardt and Dachsbacher 2008). Each cell lists
// the lights that a pixel in it may see, also those just beyond its edge.
uint distantCell(vec3 d, uint side) {
    vec3 p = d/(abs(d.x)+abs(d.y)+abs(d.z));
    float x = p.x, y = p.y;
    if (p.z < 0.) {
        x = (1.-abs(p.y))*(p.x < 0. ? -1. : 1.);
        y = (1.-abs(p.x))*(p.y < 0. ? -1. : 1.);
    }
    float most = float(side)-1.;
    return uint(clamp(floor((.5*y+.5)*float(side)),0.,most))*side+uint(clamp(floor((.5*x+.5)*float(side)),0.,most));
}

// ---- A ball

// The light of a whole ball in the light of a sun, for a radius of 1 seen from a
// distance of 1. A flat white thing that faces the sun has a brightness of 1.
// `toSun` is the cosine between the ways from the ball to the sun and to the eye.
// This is Lambert's phase function.
float distantPhase(float toSun) {
    float c = clamp(toSun,-1.,1.);
    return 2./3.*(sqrt(1.-c*c)+(distantPi-acos(c))*c);
}
// What is left of the sun at a place p where the ball may stand before it. The
// sun is as wide as its angle from the middle to the edge.
float distantShade(vec3 p, vec3 sun, float sunWide) {
    float along = dot(p,sun);
    if (along >= 0.) return 1.;
    float edge = max(1.e-4,-along*sunWide);
    return smoothstep(-edge,edge,length(p-along*sun)-1.);
}
// How much of a ball with a radius of so many pixels is drawn as a ball, and not
// as a point.
float distantRound(float pixels) { return smoothstep(1.,2.,pixels); }

// ---- Rings, a flat disc with a hole

// How much is in the way of light that crosses them at an angle with this cosine.
float distantDepth(float hides) { return -log(1.-min(hides,.9999)); }
// Light that they send to the eye. `sun` and `eye` are the cosines to the axis,
// both on the same side or not. Each grain sends light evenly to all sides and
// only once (Lommel 1887, Seeliger 1887). Where sun and eye stand equally high,
// a thick ring shows its own color.
float distantScatter(float depth, float sun, float eye) {
    float a = max(1.e-3,abs(sun)), b = max(1.e-3,abs(eye));
    if (sun*eye > 0.) return 2.*a/(a+b)*(1.-exp(-depth*(1./a+1./b)));
    if (abs(a-b) < .01*b) return 2.*depth/b*exp(-depth/b);
    return max(0.,2.*a/(a-b)*(exp(-depth/a)-exp(-depth/b)));
}
float distantGlow(float hides, float sun, float eye) {
    return distantScatter(distantDepth(hides),sun,eye);
}

// ---- All of it

// Must match src/apps/ray/distant.h.
struct DistantBody {
    vec3 toward;  // from the eye to its middle, of length 1
    float far;    // how far that is
    vec3 pole;    // its axis
    float inner;  // edge of the rings
    vec3 zero;    // to longitude 0 on its equator
    float outer;  // 0 without rings
    vec3 flat_;   // the axis for the rings as drawn, see Distance::ringsTurned
    float thin;   // and what is left of them then
    vec3 color;
    uint picture; // 0 for none
    uint strip;   // where the sums of its rings begin
    float reach;  // no ray sees it whose end is further from that of `toward`, squared
    uint relief;       // scalar height image, 0 for none
    float heightRange; // full height span in units of the radius
    vec3 sun;       // the way from it to its light
    float strength; // of that light, where the sun of the scene has 1
    vec3 tint;
    float sheetRadius;
    uint sheet;
    float depth;
    float phase;
    float thickness;
    uint detail;
    float repeats;
    float sheetOffset; // far minus sheetRadius, subtracted in double precision
    float diagonal;    // projected frame diagonal at unit distance
    float density[4];  // relative extinction, inner quarter first
    float upperPhase;  // same as phase unless the outer half drifts independently
    float flowPhase, flowSine, flowCosine; // shared longitudinal displacement and its two latitude terms
    vec3 veilTint;     // single-scattering albedo of a homogeneous outer shell
    float veilInner;
    float veilOuter;
    float veilDepth;   // radial optical depth
    float veilOffset;  // far minus veilOuter, subtracted in double precision
    uint flow;
    float taper; // maximum fractional contraction of the radial profile
    float padding[3];
};
vec3 distantPaint(DistantBody b, vec3 n, vec3 across, vec3 along, float incidence);
float distantStrip(DistantBody b, float from, float to, OUT(vec3) color);
float distantSheetDepth(DistantBody b, vec3 n, float span);
float distantDetail(uint index, float u, float v, float dx, float dy, float pixel);

// An eastward turn of the pattern samples a longitude to the west.
float sheetLongitude(DistantBody b, vec3 n) {
    float x = dot(n,b.zero), y = dot(n,cross(b.pole,b.zero));
    float shift = b.phase;
    if (b.flow != 0u) {
        float latitude = clamp(dot(n,b.pole),-1.,1.);
        shift = b.flowPhase+b.flowSine*sin(11.*latitude)+b.flowCosine*cos(23.*latitude);
    }
    return (x*x+y*y > 1.e-12 ? atan(y,x) : 0.)-shift;
}

// Sunlight reaching anything below the veil crosses exactly one half.
// The difference of squared radii avoids subtracting long, near-equal
// distances for a thin shell. Points on the solid can use the same law.
float veilAbove(DistantBody b, vec3 p) {
    vec3 nearest = p-dot(p,b.sun)*b.sun;
    float impact2 = dot(nearest,nearest);
    float outer = sqrt(max(0.,b.veilOuter*b.veilOuter-impact2));
    float inner = sqrt(max(0.,b.veilInner*b.veilInner-impact2));
    return b.veilDepth*(b.veilOuter+b.veilInner)/max(1.e-12,outer+inner);
}

// A zero-thickness sheet, with the same slab scattering law as the rings.
// Trace to its sunward crossing from a surface point or the unlit side.
float sheetSun(DistantBody b, vec3 p, float span) {
    float along = dot(p,b.sun);
    vec3 nearest = p-along*b.sun;
    float away = sqrt(max(0.,b.sheetRadius*b.sheetRadius-dot(nearest,nearest)));
    vec3 n = (nearest+away*b.sun)/b.sheetRadius;
    return exp(-distantSheetDepth(b,n,span)/max(.001,away/b.sheetRadius));
}

float sheetCrossing(DistantBody b, vec3 n, vec3 ray, float span, float sunWide, OUT(vec3) sent) {
    float facing = -dot(n,ray), lit = dot(n,b.sun);
    float depth = distantSheetDepth(b,n,span);
    vec3 p = n*b.sheetRadius;
    float incoming = distantShade(p,b.sun,sunWide);
    if (b.veilDepth > 0.) incoming *= exp(-veilAbove(b,p));
    if (lit < 0. && incoming > 0.) incoming *= sheetSun(b,p,span);
    sent = b.tint*(incoming*distantScatter(depth,lit,facing));
    return exp(-depth/max(.001,abs(facing)));
}

// Split a spherical band at closest approach. On each half the material
// runs inward from the outer sphere a distance full. Keep only the parts
// ahead of the observer. gap is the outer radius squared minus the squared
// distance to the observer, and area the same difference for the inner
// radius. Use differences of squares throughout: subtracting two roots
// would lose most of a narrow layer at normal incidence.
struct BandChord {
    float tip, full, inbound, outbound;
};
BandChord bandChord(float middle, float gap, float area, float tip2) {
    BandChord c;
    c.tip = sqrt(max(0.,tip2));
    float base = sqrt(max(0.,tip2-area));
    c.full = base > 0. ? area/(c.tip+base) : c.tip;
    float clipped = gap > 0. ? min(c.full,gap/max(1.e-20,c.tip+abs(middle))) : 0.;
    c.inbound = middle > 0. ? max(0.,c.full-clipped) : 0.;
    c.outbound = middle > 0. ? c.full : clipped;
    return c;
}

// At thousands of repeats a texel may span only a microradian. Keep
// the detail coordinates accurate across drivers. Reduce atan2 to
// [-pi/8,pi/8] so the first omitted term is below 3e-9 radians.
float bandAngle(float y, float x) {
    float a = abs(x), b = abs(y);
    float small = min(a,b), big = max(a,b);
    if (big == 0.) return 0.;
    bool turn = small > .41421356*big;
    float t = turn ? (small-big)/(small+big) : small/big;
    float z = t*t;
    float f = 1./17.;
    f = -1./15.+z*f;
    f = 1./13.+z*f;
    f = -1./11.+z*f;
    f = 1./9.+z*f;
    f = -1./7.+z*f;
    f = 1./5.+z*f;
    f = -1./3.+z*f;
    float angle = t*(1.+z*f)+(turn ? .25*distantPi : 0.);
    if (b > a) angle = .5*distantPi-angle;
    if (x < 0.) angle = distantPi-angle;
    return y < 0. ? -angle : angle;
}

// Flow shares one transported coarse lookup. Only resolved detail sees
// the separate phases. Rotate the upper tile even if the phases agree.
// Fade it out where meridians converge or the view spans a whole tile.
// The projected path can be much longer than a pixel on a grazing ray.
float bandDepth(DistantBody b, vec3 n, float span, float distance_, vec3 path, float upperShare, OUT(float) inset) {
    inset = 0.;
    float depth = distantSheetDepth(b,n,span);
    if (b.detail == 0u || depth == 0.) return depth;
    vec3 east = cross(b.pole,n);
    float up = dot(n,b.pole), latitudeScale = length(east);
    float tiles = b.repeats/(2.*distantPi);
    float across = tiles/max(.0001,latitudeScale);
    float weight = smoothstep(0.,.10,latitudeScale)*(1.-smoothstep(.5,1.25,across*b.diagonal*distance_));
    if (weight <= 0.) return depth;
    float longitude = bandAngle(dot(n,cross(b.pole,b.zero)),dot(n,b.zero));
    float u = .5*b.repeats+tiles*(longitude-b.phase);
    float v = .25*b.repeats-tiles*bandAngle(up,latitudeScale);
    east = east/latitudeScale;
    float dx = across*dot(path,east), dy = tiles*dot(path,cross(east,n));
    float sample_ = 0.;
    if (upperShare < 1.)
        sample_ = (1.-upperShare)*distantDetail(b.detail,u,v,dx,dy,across*span);
    if (upperShare > 0.) {
        float upperU = .5*b.repeats+tiles*(longitude-b.upperPhase);
        sample_ += upperShare*distantDetail(b.detail,-upperU,-v,-dx,-dy,across*span);
    }
    inset = b.taper*weight*(1.-sample_);
    return depth*(1.+weight*(2.*sample_-1.));
}

// Where the three internal radii intersect a half chord, measured from
// the outer edge towards the tangent. Use the difference of squared radii
// to keep thin bands accurate. A missed interface ends at the tangent.
float bandCut(float tip, float diameter, float inset) {
    float area = inset*(diameter-inset);
    float inside = tip*tip-area;
    return inside <= 0. ? tip : area/(tip+sqrt(inside));
}
vec3 bandCuts(DistantBody b, float tip) {
    bool together = b.flow != 0u ? b.detail == 0u : b.phase == b.upperPhase;
    if (together && b.density[0] == 1. && b.density[1] == 1. && b.density[2] == 1. && b.density[3] == 1.)
        return vec3(0.,0.,0.);
    float d = 2.*b.sheetRadius+b.thickness;
    return vec3(bandCut(tip,d,.25*b.thickness),bandCut(tip,d,.5*b.thickness),bandCut(tip,d,.75*b.thickness));
}

// A local profile occupies a fraction of the original shell. Contract all
// four quarters about their common optical centroid. Work in metres of the
// ray (in body units), including tangent rays that miss the new top.
float taperedPath(DistantBody b, float tip, float start, float width, float inset) {
    float midProfile = (b.density[0]+3.*b.density[1]+5.*b.density[2]+7.*b.density[3])/32.;
    float diameter = 2.*b.sheetRadius+b.thickness;
    float outer = b.thickness*(inset*(1.-midProfile));
    float stride = .25*b.thickness*(1.-inset);
    float edge = clamp(bandCut(tip,diameter,outer)-start,0.,width);
    float sum = 0.;
    for (int i=1; i<=4; ++i) {
        float next = clamp(bandCut(tip,diameter,outer+float(i)*stride)-start,0.,width);
        sum += b.density[4-i]*(next-edge);
        edge = next;
    }
    return sum/(1.-inset);
}

// Integrate the radial profile exactly within a horizontal texture sample.
// The physical footprint still uses the full segment, even across a gap.
float bandSegment(DistantBody b, vec3 cuts, float start, float width, vec3 n, float span,
                  float distance_, vec3 direction, float unit, float tip) {
    float x = clamp(cuts.x-start,0.,width);
    float y = clamp(cuts.y-start,0.,width);
    float z = clamp(cuts.z-start,0.,width);
    float upper = x*b.density[3]+(y-x)*b.density[2];
    // Merge equal phases in the original summation order. Most segments
    // use just one lookup even with distinct phases.
    bool together = b.flow == 0u && b.phase == b.upperPhase;
    float lower = (together ? upper : 0.)+(z-y)*b.density[1]+(width-z)*b.density[0];
    vec3 path = (width/b.sheetRadius)*direction;
    float first = b.flow != 0u ? lower+upper : lower;
    float depth = 0.;
    // Taper may move extinction into a previously empty quarter. View
    // and light paths both use the one filtered sample for this segment.
    float inset;
    if (first > 0. || b.taper > 0.) {
        float share = b.flow != 0u ? upper/first : 0.;
        float column = bandDepth(b,n,span,distance_,path,share,inset);
        if (inset > 0.) first = taperedPath(b,tip,start,width,inset);
        depth = (first/unit)*column;
    }
    if (b.flow == 0u && !together && upper > 0.) {
        b.phase = b.upperPhase;
        depth += (upper/unit)*bandDepth(b,n,span,distance_,path,0.,inset);
    }
    return depth;
}

// Optical depth from the surface or a scatterer out to the light.
// Resolve the slanted shadow on the solid with several samples. For
// light reaching each scatterer use a filtered midpoint per half chord.
float bandSun(DistantBody b, vec3 p, float gap, float span, float distance_, int samples) {
    float middle = -dot(p,b.sun);
    BandChord c = bandChord(middle,gap,2.*b.sheetRadius*b.thickness,middle*middle+gap);
    vec3 cuts = bandCuts(b,c.tip);
    float depth = 0.;
    if (c.inbound > 0.) {
        vec3 n = normalize(p+.5*c.inbound*b.sun);
        depth = bandSegment(b,cuts,c.full-c.inbound,c.inbound,n,span,distance_,b.sun,1.,c.tip);
    }
    if (c.outbound > 0.) {
        float step_ = c.outbound/float(samples);
        for (int i=0; i<samples; ++i) {
            vec3 n = normalize(p+(middle+c.tip-(float(i)+.5)*step_)*b.sun);
            depth += bandSegment(b,cuts,float(i)*step_,step_,n,span,distance_,b.sun,1.,c.tip);
        }
    }
    return depth/b.thickness;
}

// Integrate exp(-optical depth) exactly when the depth along the light
// path varies linearly over this step. This also resolves an opaque layer
// whose lit skin occupies only a small fraction of the step.
float bandMean(float a, float b) {
    float delta = abs(a-b);
    return exp(-min(a,b))*(delta < .001 ? 1.-.5*delta : (1.-exp(-delta))/delta);
}

// Inside the shell the light path can leave the material and enter it
// again. Compute the gap from the chord coordinate, including for a very
// thin shell at a grazing angle.
float veilSun(DistantBody b, vec3 p, float gap, float area) {
    float middle = -dot(p,b.sun);
    BandChord c = bandChord(middle,gap,area,middle*middle+gap);
    return b.veilDepth*(c.inbound+c.outbound)/(b.veilOuter-b.veilInner);
}

// Isotropic single scattering in units of a white Lambert surface at
// normal incidence (pi / 4 pi). The inner sphere can eclipse the light.
// The incoming path ignores shadows from other scattering layers.
float veilCrossing(DistantBody b, BandChord c, bool inbound, vec3 nearest,
                   vec3 ray, float sunWide, OUT(vec3) sent) {
    const int steps = 4;
    float width = b.veilOuter-b.veilInner;
    float area = width*(b.veilOuter+b.veilInner);
    float travel = inbound ? c.inbound : c.outbound;
    float step_ = travel/float(steps), depth = b.veilDepth*step_/width;
    float sign_ = inbound ? -1. : 1.;
    float start = inbound ? c.full-travel : travel;
    vec3 p = nearest+(sign_*(c.tip-start))*ray;
    float before = veilSun(b,p,start*(2.*c.tip-start),area);
    float light = 0.;
    for (int i=1; i<=steps; ++i) {
        float s = inbound ? c.full-float(steps-i)*step_ : float(steps-i)*step_;
        vec3 next = nearest+(sign_*(c.tip-s))*ray;
        float after = veilSun(b,next,s*(2.*c.tip-s),area);
        light += exp(-float(i-1)*depth)*bandMean(before,depth+after)*distantShade(.5*(p+next),b.sun,sunWide);
        before = after;
        p = next;
    }
    sent = (.25*depth*light)*b.veilTint;
    return exp(-depth*float(steps));
}

// For each step, sample extinction at the midpoint and sunlight at both
// ends. s measures distance inward from the outer edge on either half.
float bandCrossing(DistantBody b, BandChord c, bool inbound, vec3 nearest, vec3 ray,
                   float middle, float pixel, float sunWide, OUT(vec3) sent) {
    const int steps = 4;
    vec3 cuts = bandCuts(b,c.tip);
    float travel = inbound ? c.inbound : c.outbound;
    float step_ = travel/float(steps), pass = 1., light = 0.;
    float sign_ = inbound ? -1. : 1.;
    float start = inbound ? c.full-travel : travel;
    float offset = sign_*(c.tip-start);
    vec3 p = nearest+offset*ray;
    float distance_ = max(0.,middle+offset)/b.sheetRadius;
    float before = bandSun(b,p,start*(2.*c.tip-start),pixel*distance_,distance_,1);
    if (b.veilDepth > 0.) before += veilAbove(b,p);
    for (int i=1; i<=steps; ++i) {
        float s = inbound ? c.full-float(steps-i)*step_ : float(steps-i)*step_;
        offset = sign_*(c.tip-s);
        vec3 next = nearest+offset*ray;
        vec3 at = .5*(p+next);
        distance_ = max(0.,middle+offset)/b.sheetRadius;
        float after = bandSun(b,next,s*(2.*c.tip-s),pixel*distance_,distance_,1);
        if (b.veilDepth > 0.) after += veilAbove(b,next);
        float mid = max(0.,distance_-.5*step_/b.sheetRadius);
        float depth = bandSegment(b,cuts,inbound ? s-step_ : s,step_,normalize(at),pixel*mid,mid,ray,b.thickness,c.tip);
        light += pass*2.*depth*bandMean(before,depth+after)*distantShade(at,b.sun,sunWide);
        pass *= exp(-depth);
        p = next;
        before = after;
    }
    sent = light*b.tint;
    return pass;
}

// One of four rays through a pixel, in four rows and four columns.
vec3 distantRay(int k, vec3 dir, vec3 across, vec3 down) {
    float x = k == 0 ? .125 : k == 1 ? -.375 : k == 2 ? .375 : -.125, y = -.375+.25*float(k);
    return normalize(dir+x*across+y*down);
}

// Adds the light that comes from it along `dir` to `light`, and takes what it
// hides from `left`, the share that still gets to the eye. Both count for a sun
// of the scene that lets a flat white thing shine with 1. `sunWide` is the angle
// from the middle of that sun to its edge. `across` and `down` lead to the next
// pixels, `off2` is how far its middle is from this pixel, squared and in
// pixels, and `solid` the angle of the pixel.
void distantSeen(DistantBody b, vec3 dir, vec3 across, vec3 down, float off2, float solid, float sunWide, INOUT(vec3) light, INOUT(float) left) {
    float pixel = sqrt(solid), radius = 1./(b.far*pixel), round_ = distantRound(radius);
    // A nearby ring may surround the camera while its planet is behind it.
    float share = dot(b.toward,dir) > 0. ? distantShare(off2) : 0.;
    // The same star is so much wider where its light is stronger.
    sunWide = sunWide*sqrt(b.strength);
    vec3 sun = b.sun, eye = -b.far*b.toward, any = vec3(0.,0.,0.);
    float towardSun = dot(b.pole,sun);

    vec3 ball = vec3(0.,0.,0.), point = vec3(0.,0.,0.);
    float cover = 0., first = 1.e30;
    if (round_ > 0.) {
        // On a small ball the light changes much within a pixel. That is worth
        // more rays, since it has few pixels.
        int side_ = radius < 4. ? 4 : radius < 10. ? 2 : 1, rays = side_*side_;
        float part = 1./float(rays), fine = 1./float(side_);
        for (int k=0; k<rays; ++k) {
            vec3 ray = rays == 1 ? dir : normalize(dir+((float(k%side_)+.5)*fine-.5)*across+((float(k/side_)+.5)*fine-.5)*down);
            float middle = b.far*dot(b.toward,ray);
            if (middle <= 0. && b.veilOffset >= 0. &&
                (b.thickness > 0. ? b.sheetOffset >= .5*b.thickness : b.far >= b.sheetRadius)) continue;
            vec3 nearest = middle*ray+eye;
            float past = length(nearest);
            // How wide the pixel is where the ray passes the edge.
            float wide = fine*pixel*sqrt(max(1.e-12,b.far*b.far-min(past*past,1.))), covers = clamp((1.-past)/wide+.5,0.,1.);
            if (middle <= 0.) covers = 0.;
            // The optional veil encloses every sheet. Composite its near
            // half before the sheet, and the far half only in the openings.
            float frontPass = 1., sheetCover = 0.;
            BandChord veil;
            if (b.veilDepth > 0.) {
                float r = b.veilOuter;
                float gap = -b.veilOffset*(r+b.far);
                float tip2 = b.far < 2.*r ? middle*middle+gap : (r-past)*(r+past);
                veil = bandChord(middle,gap,(r-b.veilInner)*(r+b.veilInner),tip2);
                if (veil.inbound > 0.) {
                    vec3 sent = vec3(0.,0.,0.);
                    frontPass = veilCrossing(b,veil,true,nearest,ray,sunWide,sent);
                    ball = ball+sent;
                }
            }
            float through = 1.;
            if (b.thickness > 0.) {
                float r = b.sheetRadius, h = .5*b.thickness;
                float gap = (h-b.sheetOffset)*(r+b.far+h);
                // Near the layer, use the eye distance directly. At large
                // distances use the impact parameter to resolve the limb.
                float tip2 = b.far < 2.*r ? middle*middle+gap : ((r-past)+h)*(r+past+h);
                BandChord c = bandChord(middle,gap,2.*r*b.thickness,tip2);
                vec3 sent = vec3(0.,0.,0.);
                if (c.inbound > 0.) {
                    through = bandCrossing(b,c,true,nearest,ray,middle,fine*pixel,sunWide,sent);
                    ball = ball+frontPass*sent;
                }
                float backPass = 1.;
                if (c.outbound > 0. && covers < 1.) {
                    backPass = bandCrossing(b,c,false,nearest,ray,middle,fine*pixel,sunWide,sent);
                    ball = ball+(1.-covers)*frontPass*through*sent;
                }
                sheetCover = (1.-covers)*(1.-through*backPass);
            } else if (b.sheet != 0u && past < b.sheetRadius+.5*wide) {
                float r = b.sheetRadius;
                float halfChord = sqrt(max(0.,r*r-past*past));
                float edge = clamp((r-past)/wide+.5,0.,1.);
                vec3 sent = vec3(0.,0.,0.);
                float nearT = middle-halfChord, farT = middle+halfChord;
                if (nearT > 0.) {
                    vec3 normal = normalize(nearest-halfChord*ray);
                    through = sheetCrossing(b,normal,ray,fine*pixel*nearT/r,sunWide,sent);
                    ball = ball+edge*frontPass*sent;
                }
                // The opposite side shows beyond the limb, or from inside.
                float backPass = 1.;
                if (farT > 0. && covers < 1.) {
                    vec3 normal = normalize(nearest+halfChord*ray);
                    backPass = sheetCrossing(b,normal,ray,fine*pixel*farT/r,sunWide,sent);
                    ball = ball+(edge-covers)*frontPass*through*sent;
                }
                sheetCover = (edge-covers)*(1.-through*backPass);
            }
            if (b.veilDepth > 0.) {
                float open_ = max(0.,(1.-covers)-sheetCover);
                float backPass = 1.;
                if (veil.outbound > 0. && open_ > 0.) {
                    vec3 sent = vec3(0.,0.,0.);
                    backPass = veilCrossing(b,veil,false,nearest,ray,sunWide,sent);
                    ball = ball+open_*frontPass*sent;
                }
                sheetCover += open_*(1.-frontPass*backPass);
            }
            cover += part*round_*sheetCover;
            if (covers <= 0.) continue;
            float in_ = sqrt(max(0.,1.-past*past)), far = middle-in_;
            cover += part*round_*covers;
            first = min(first,far);
            vec3 n = normalize(nearest-in_*ray);
            float incidence = dot(n,sun);
            if (incidence <= 0.) continue;
            float lit = through*frontPass;
            if (b.veilDepth > 0.) lit *= exp(-veilAbove(b,n));
            if (b.thickness > 0.) {
                float r = b.sheetRadius, h = .5*b.thickness;
                lit *= exp(-bandSun(b,n,((r-1.)+h)*(r+1.+h),fine*pixel*far/r,far/r,b.detail == 0u ? 1 : 8));
            } else if (b.sheet != 0u) lit *= sheetSun(b,n,fine*pixel*far/b.sheetRadius);
            if (b.outer > 0. && towardSun != 0.) {
                // The rings may stand between this place and the sun.
                float away = -dot(n,b.pole)/towardSun;
                if (away > 0.) {
                    float at = length(n+away*sun), soft = max(far*pixel,away*sunWide/max(.05,abs(towardSun)));
                    float from = max(at-soft,b.inner), to = min(at+soft,b.outer);
                    if (to > from) lit = lit*(1.-(to-from)/(2.*soft)*(1.-exp(-distantDepth(distantStrip(b,from,to,any))/max(1.e-3,abs(towardSun)))));
                }
            }
            // The pixel lies on the ball as a long patch, longer toward the edge.
            vec3 side = cross(n,ray);
            float slant = length(side), facing = max(.02,-dot(n,ray)), step_ = fine*far*pixel;
            side = slant > 1.e-4 ? side/slant : normalize(cross(n,b.zero+.3*b.pole));
            ball = ball+covers*lit*b.color*distantPaint(b,n,step_*side,step_/facing*cross(n,side),incidence);
        }
        // The soft edge makes a small ball a little too large.
        ball = part*round_*radius*radius/(radius*radius+fine*fine/12.)*ball;
    }
    if (round_ < 1. && share > 0.) {
        float lit = distantPhase(-dot(b.toward,sun));
        point = (1.-round_)*share*lit*radius*radius*b.color*distantPaint(b,-b.toward,vec3(9.,0.,0.),vec3(0.,9.,0.),-1.);
    }

    vec3 front = vec3(0.,0.,0.), back = vec3(0.,0.,0.);
    float hidesFront = 0., hidesBack = 0.;
    if (b.outer > 0.) {
        float ringRound = distantRound(b.outer*radius), eyeUp = -dot(b.toward,b.pole);
        if (ringRound > 0.) {
            // Four rays, since the rings may be much thinner than a pixel.
            for (int k=0; k<4; ++k) {
                vec3 ray = distantRay(k,dir,across,down);
                float steep = dot(ray,b.flat_), up = dot(eye,b.flat_);
                if (up*steep >= 0.) continue; // behind the eye, or along the rings
                float t = -up/steep;
                vec3 p = eye+t*ray, out_ = normalize(p);
                float at = length(p), soft = .25*t*pixel*length(out_-dot(out_,ray)/steep*b.flat_);
                // Along the plane a pixel sees very far, and next to nothing of it is
                // rings. So how much of it they fill counts by itself.
                float from = max(at-soft,b.inner), to = min(at+soft,b.outer), fills = (to-from)/(2.*soft);
                if (fills <= 0.) continue;
                vec3 color = vec3(0.,0.,0.);
                float toEye = b.thin < 1. ? eyeUp : -steep; // drawn less flat than they are, the first is right
                float hides = distantStrip(b,from,to,color), seen = fills*b.thin*ringRound*(1.-exp(-distantDepth(hides)/max(1.e-3,abs(toEye))));
                vec3 sent = fills*b.thin*ringRound*distantGlow(hides,towardSun,toEye)*distantShade(p,sun,sunWide)*color;
                if (t < first) { front = front+.25*sent; hidesFront += .25*seen; }
                else { back = back+.25*sent; hidesBack += .25*seen; }
            }
        }
        if (ringRound < 1. && share > 0.) {
            vec3 color = vec3(0.,0.,0.);
            float hides = distantStrip(b,b.inner,b.outer,color);
            point = point+(1.-ringRound)*share*distantPi*(b.outer*b.outer-b.inner*b.inner)*abs(eyeUp)*distantGlow(hides,towardSun,eyeUp)*radius*radius*color;
        }
    }
    light = light+left*b.strength*(front+(1.-hidesFront)*(ball+(1.-cover)*back)+point);
    left = left*(1.-hidesFront)*(1.-cover)*(1.-hidesBack);
}
