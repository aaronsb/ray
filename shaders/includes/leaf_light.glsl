// How much light a group of leaves sends to a viewer: from the side that the
// viewer sees, and through the leaves from behind. n is the main direction they
// face, spread how much they differ, 0 for one way and 1 for any. v and l point
// to the viewer and to the light. Both shares are parts of the area that the
// viewer sees, so the cover of a splat has to hold that area.
//
// The mean of (n.v)(n.l) over the leaves follows from n and spread alone. The
// mean of its size is taken as for two numbers that vary like a bell curve.
// Heitz et al., "The SGGX microflake distribution" (2015), describe leaves by
// the same moments. Found and measured by Omar on leaves of fir and aspen.
vec2 leafShares(vec3 n, float spread, vec3 v, vec3 l) {
    float a = dot(n,v), b = dot(n,l);
    float seen = mix(abs(a),.5,spread), lit = mix(abs(b),.5,spread);
    if (min(seen,lit) <= 0.) return vec2(0.);
    float vv = mix(a*a,1./3.,spread), ll = mix(b*b,1./3.,spread), vl = mix(a*b,dot(v,l)/3.,spread);
    float size = sqrt(vv*ll), r = clamp(vl/max(size,1.e-30),-1.,1.);
    float both = size*.6366198*(sqrt(max(0.,1.-r*r))+r*asin(r));
    vec2 pair = max(vec2(0.),.5*vec2(both+vl,both-vl));
    // No group sends back more than it catches or shows, also seen edge-on.
    return pair*min(1.,min(seen,lit)/max(1.e-30,pair.x+pair.y))/seen;
}
