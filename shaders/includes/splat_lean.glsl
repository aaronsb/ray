// The depth of a flat cloud differs from pixel to pixel. Seen from afar at a slant,
// the ground falls off within a few pixels by more than clouds are high. With one
// depth for all of the splat, a part of it counted as below the ground, although
// both fall off alike.
//
// For a Gaussian this is known: where a ray passes the middle by an offset in the
// picture, the mean depth along it is that of the middle plus lean*offset. A round
// puff does not lean. Beyond its own reach in depth there is no cloud, so four
// standard deviations are the limit, also for one that is seen from the edge.
// tests/splat_lean.cpp compiles this file too.

// across: covariance of the depth with the picture, xx to yy: that of the picture,
// in pixels, deep: the variance of the depth.
vec3 splatLean(vec2 across, float xx, float xy, float yy, float deep) {
    float least = 1.e-6*(xx+yy)+1.e-12;
    xx += least; yy += least;
    float d = xx*yy-xy*xy;
    if (d <= 0.) return vec3(0.);
    return vec3((yy*across.x-xy*across.y)/d,(xx*across.y-xy*across.x)/d,4.*sqrt(max(0.,deep)));
}
// How far the middle of a wide sheet lies below the sheet, since the ball bends down
// on all sides of it. aside: its variance along the ground, both ways together. The
// second term counts for pieces of more than 1,000 km, as a million kilometers out.
float bentDown(float aside, float radius) { return aside/(2.*radius)*(1.+aside/(2.*radius*radius)); }
float leaningDepth(float middle, vec3 lean, vec2 at) { return middle+clamp(lean.x*at.x+lean.y*at.y,-lean.z,lean.z); }
