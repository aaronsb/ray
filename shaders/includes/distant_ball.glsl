// A ball far beyond the scene, with rings or without, as one pixel sees it.
// Lengths count in radii of the ball and from its middle, so the numbers stay
// small wherever it is. The processor works out where it is in doubles, see
// src/apps/ray/distant.h.
//
// A ball smaller than a pixel would flicker, since a ray hits or misses it. So
// it turns into a point with the same light, spread over some pixels.
//
// tests/distant.cpp compiles this too. Whoever includes it brings three functions:
//   float distantSheetDepth(DistantBody b, vec3 n, float span)
//     vertical optical depth at this normal, filtered over an angular footprint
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
    float pad;
};
vec3 distantPaint(DistantBody b, vec3 n, vec3 across, vec3 along, float incidence);
float distantStrip(DistantBody b, float from, float to, OUT(vec3) color);
float distantSheetDepth(DistantBody b, vec3 n, float span);

// An eastward turn of the pattern samples a longitude to the west.
float sheetLongitude(DistantBody b, vec3 n) {
    float x = dot(n,b.zero), y = dot(n,cross(b.pole,b.zero));
    return (x*x+y*y > 1.e-12 ? atan(y,x) : 0.)-b.phase;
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
    if (lit < 0. && incoming > 0.) incoming *= sheetSun(b,p,span);
    sent = b.tint*(incoming*distantScatter(depth,lit,facing));
    return exp(-depth/max(.001,abs(facing)));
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
            if (middle <= 0. && b.far >= b.sheetRadius) continue;
            vec3 nearest = middle*ray+eye;
            float past = length(nearest);
            // How wide the pixel is where the ray passes the edge.
            float wide = fine*pixel*sqrt(max(1.e-12,b.far*b.far-min(past*past,1.))), covers = clamp((1.-past)/wide+.5,0.,1.);
            if (middle <= 0.) covers = 0.;
            float through = 1.;
            if (b.sheet != 0u) {
                float r = b.sheetRadius;
                float halfChord = sqrt(max(0.,r*r-past*past));
                float edge = clamp((r-past)/wide+.5,0.,1.);
                if (edge <= 0.) continue;
                vec3 sent = vec3(0.,0.,0.);
                float nearT = middle-halfChord, farT = middle+halfChord;
                if (nearT > 0.) {
                    vec3 normal = normalize(nearest-halfChord*ray);
                    through = sheetCrossing(b,normal,ray,fine*pixel*nearT/r,sunWide,sent);
                    ball = ball+edge*sent;
                }
                // The opposite side shows beyond the limb, or from inside.
                float backPass = 1.;
                if (farT > 0. && covers < 1.) {
                    vec3 normal = normalize(nearest+halfChord*ray);
                    backPass = sheetCrossing(b,normal,ray,fine*pixel*farT/r,sunWide,sent);
                    ball = ball+(edge-covers)*through*sent;
                }
                cover += part*round_*(edge-covers)*(1.-through*backPass);
            }
            if (covers <= 0.) continue;
            float in_ = sqrt(max(0.,1.-past*past)), far = middle-in_;
            cover += part*round_*covers;
            first = min(first,far);
            vec3 n = normalize(nearest-in_*ray);
            float incidence = dot(n,sun);
            if (incidence <= 0.) continue;
            float lit = through;
            if (b.sheet != 0u) lit *= sheetSun(b,n,fine*pixel*far/b.sheetRadius);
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
