// A surface of facets that are too small to see, whatever it is made of: water,
// ice, wet rock. All that is known of them is a Gaussian of slopes around the
// normal. It mirrors the sun, the sky and the clouds, and lets the rest of the
// light through to what lies below.

// The sun at a place after the clouds, for light that keeps its direction. The
// shafts in the air read the same map and lose light by the same rule, so one
// that reaches the surface ends where its light on the surface does.
float sunThroughClouds(vec3 p, vec3 sun) {
    if (!cloudy()) return 1.;
    CloudAt cloud = cloudToward(p,sun);
    return mix(cloudMean(1),exp(-cloud.above),cloud.known);
}

// The sky over a place, seen from there. The map of the sky holds for the eye,
// so from high up a simpler one takes over that knows the hour at the place.
vec3 skyOver(vec3 p, vec3 up, vec3 d, float low) {
    vec3 far = low < 1. ? openSky(p,d) : vec3(0.);
    if (low <= 0.) return far;
    vec2 flat_ = alongSurface(d,up);
    return mix(far,airSky(vec3(flat_.x,max(.005,dot(d,up)),flat_.y)),low);
}

// What clouds add to that. They lie at the height where heaps are thickest, and
// the map that throws their shadow tells how much there is.
vec3 cloudsOver(vec3 sky, vec3 p, vec3 up, vec3 d, vec3 sun) {
    if (!cloudy()) return sky;
    float rise = max(.03,dot(d,up)), far = max(0.,cloudPlace.w+.35*cloudTop-airHeight(p))/rise;
    vec3 q = p+far*d;
    CloudAt cloud = cloudToward(q,sun);
    float there = mix(1.-cloudMean(1),1.-exp(-.35*cloud.whole),cloud.known)*exp(-far/60000.);
    if (there < .01) return sky;
    return mix(sky,cloudLight(q,d,0.,0.,8.,uint(max(0.,eyeSet.w-1.)) >> 4),there);
}

struct Surface {
    vec3 normal;
    vec2 slope;  // the mean of the facets, along the axes of onSurface()
    vec3 spread; // their covariance: along both axes, and their product
    float ior;
    vec3 below;  // the light that comes from under it, if it mirrored nothing
};

// The light of one lobe of facets at p, toward an eye that looks along d. A
// surface of two kinds, such as snow with a crust, is the sum of two lobes with
// their shares. `lit` is the share of the sun that gets there, and `low` tells
// how far the map of the sky holds for this place.
vec3 facetLight(Surface s, vec3 p, vec3 d, float lit, float low) {
    vec3 up = normalize(p+vec3(0.,airRadius,0.)), sun, color, light = vec3(0.);
    bool shines = getSunLight(sun,color);
    float slant = clamp(-dot(d,s.normal),1.e-4,.9999), flat_ = sqrt(1.-slant*slant), edge = slant/flat_;
    vec2 view = normalize(alongSurface(d,s.normal)+vec2(1.e-6,0.)), side = vec2(-view.y,view.x);
    float along = sqrt(max(1.e-8,s.spread.x*view.x*view.x+s.spread.y*view.y*view.y+2.*s.spread.z*view.x*view.y));
    float across = sqrt(max(0.,s.spread.x*view.y*view.y+s.spread.y*view.x*view.x-2.*s.spread.z*view.x*view.y));
    float mean = dot(s.slope,view), aside = dot(s.slope,side);
    // Facets along the view, by the area that they show to the eye. Those that
    // look away from it are hidden.
    const int count = 6;
    float first = max(-edge,mean-2.8*along), last = max(first+1.e-4,mean+2.8*along), all = 0., share = 0.;
    for (int k=0; k<count; ++k) {
        float a = mix(first,last,(float(k)+.5)/float(count)), off = (a-mean)/along, area = (edge+a)*exp(-.5*off*off);
        float mirrors = area*lakeFresnel((edge+a)*flat_/sqrt(1.+a*a+aside*aside+across*across),s.ior);
        vec3 to = facetMirror(a*view+aside*side,s.normal,d);
        light += mirrors*cloudsOver(skyOver(p,up,to,low),p,up,to,sun);
        share += mirrors;
        all += area;
    }
    all = max(1.e-9,all);
    light /= all;
    share /= all;
    // The sun, by the share of facets that send it here (Cox and Munk 1954),
    // over the area that all of them show.
    if (shines && lit > 0. && dot(sun,up) > -.02) {
        vec3 h = normalize(sun-d);
        float steep = max(.02,dot(h,s.normal)), least = .25*pc.sunAngularRadius*pc.sunAngularRadius+1.e-6;
        vec2 off = -alongSurface(h,s.normal)/steep-s.slope;
        float xx = s.spread.x+least, zz = s.spread.y+least, det = max(1.e-14,xx*zz-s.spread.z*s.spread.z);
        float odds = exp(-.5*(zz*off.x*off.x-2.*s.spread.z*off.x*off.y+xx*off.y*off.y)/det)/(6.2831853*sqrt(det));
        float level = edge+mean, e = level/along, seen = flat_*(level*(.5+.5*sign(e)*sqrt(1.-exp(-.6366*e*e)))+along*.3989423*exp(-.5*e*e));
        // 2.67 turns the light on a matte surface into what falls on it, see lakeSide().
        light += lit*color*airGain(p,sun)*(2.67*lakeFresnel(dot(h,sun),s.ior)*odds/(4.*max(1.e-3,seen)*steep*steep*steep*steep));
    }
    return (1.-share)*s.below+light;
}
