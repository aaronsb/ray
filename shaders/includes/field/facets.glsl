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

// What the coarse level of the map says of the clouds around a place, as a mean
// over about a kilometer: the share of the sky that they hide, and how deep
// they are where there are any.
CloudAt cloudsAround(vec3 p, out float hides) {
    CloudAt a = CloudAt(0.,0.,0.,0.,0.,0.,0.);
    hides = 1.-cloudMean(1);
    p.xz -= vec2(standColor[1].w,standColor[2].w);
    vec3 sun = cloudSun.xyz, u = normalize(cross(vec3(1.e-4,1.,0.),sun)), v = cross(sun,u);
    vec2 at = (vec2(dot(p,u),dot(p,v))-cloudPlace.xy)/(cloudPlace.z*float(cloudCells/softCells))-.5;
    vec2 inside = min(at,float(softCells)-1.-at)/(.15*float(softCells));
    a.known = eyeSet.z > 0. ? 1. : smoothstep(0.,1.,min(inside.x,inside.y));
    ivec2 c = ivec2(floor(at));
    if (any(lessThan(c,ivec2(0))) || any(greaterThanEqual(c,ivec2(softCells-1)))) { a.known = 0.; return a; }
    vec2 f = at-vec2(c);
    float place = dot(p,sun), share = 0.;
    for (int k=0; k<4; ++k) {
        ivec2 o = ivec2(k & 1,k >> 1), q = c+o;
        vec4 cell = canopy[canopyCells*canopyCells+cloudCells*cloudCells+q.y*softCells+q.x];
        vec2 w = mix(1.-f,f,vec2(o));
        share += w.x*w.y*cell.w;
        if (cell.x <= 0.) continue;
        a.whole += w.x*w.y*cell.x;
        a.above += w.x*w.y*cell.x/(1.+exp(clamp(1.7*(place-cell.y)/cell.z,-40.,40.)));
        a.spread += w.x*w.y*cell.x*cell.z;
    }
    a.spread /= max(1.e-6,a.whole);
    a.whole /= max(.05,share);
    a.above /= max(.05,share);
    hides = mix(hides,share,a.known);
    return a;
}

// What clouds add to that. They lie at the height where heaps are thickest. The
// facets of a pixel throw its rays apart by about as much as that is high, times
// twice their slope, so a mirrored cloud has no edges, and the coarse level of
// the map is sharp enough.
vec3 cloudsOver(vec3 sky, vec3 p, vec3 up, vec3 d) {
    if (!cloudy()) return sky;
    float rise = max(.03,dot(d,up)), far = max(0.,cloudPlace.w+.35*cloudTop-airHeight(p))/rise, hides;
    vec3 q = p+far*d;
    CloudAt cloud = cloudsAround(q,hides);
    hides *= exp(-far/60000.);
    if (hides < .01) return sky;
    cloudsMerge = true;
    cloudMerged = cloud;
    vec3 light = cloudLight(q,d,0.,0.,8.,uint(max(0.,eyeSet.w-1.)) >> 4);
    cloudsMerge = false;
    return mix(sky,light,hides);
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
        light += mirrors*cloudsOver(skyOver(p,up,to,low),p,up,to);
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
