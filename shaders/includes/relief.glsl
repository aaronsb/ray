// The light on a wall whose relief may be finer than a pixel. tests/texture.cpp
// compiles this file as C++, so it keeps to what both languages share.
//
// A pixel sees many normals. Their mean and how far they spread are enough for
// a matte surface: the light on one facet is the dot product of its normal and
// the light's direction, and what counts is the mean of that, without the part
// below zero. LEADR mapping does the same with slopes (Dupuy and others, 2013).
// The part of the unit normal in the wall is used here instead. It stays below
// one at the steep edges of a joint, where slopes would outweigh all others.
struct Relief {
    vec3 normal;      // the mean of the unit normals, shorter than one
    vec3 spread;      // of their parts along u and v, squared, and the product
    vec3 allNormal;   // the same for the whole set
    vec3 allSpread;
    vec3 u, v;        // the axes of the picture in the scene, to the right and up
    float roughness;
};

// The mean of what is above zero, for values with this mean and spread.
float aboveZero(float mean, float spread) {
    if (spread < 1.e-4) return max(mean,0.);
    float t = clamp(mean/spread,-6.,6.), x = .5*t*t;
    // The share above zero, after Winitzki.
    float half_ = .5*sqrt(max(0.,1.-exp(-x*(1.2732395+.147*x)/(1.+.147*x))));
    return max(0.,mean*(t < 0. ? .5-half_ : .5+half_)+.3989423*spread*exp(-x));
}

float litFacets(vec3 normal, vec3 spread, vec3 u, vec3 v, vec3 toLight) {
    float a = dot(u,toLight), b = dot(v,toLight);
    return aboveZero(dot(normal,toLight),sqrt(max(0.,spread.x*a*a+spread.y*b*b+2.*spread.z*a*b)));
}

// How much more or less light a pixel of the wall takes than a flat one would.
// No relief takes more light than falls on the wall, so under a low sun the
// facets that face it have shaded others. Dividing by the mean of the whole
// wall keeps its brightness alike from near and far.
float reliefGain(Relief r, vec3 n, vec3 toLight) {
    float all_ = litFacets(r.allNormal,r.allSpread,r.u,r.v,toLight);
    return litFacets(r.normal,r.spread,r.u,r.v,toLight)/max(all_,max(dot(n,toLight),1.e-4));
}

// From the pictures: the mean normal along u and v, and the means of its
// squares along u, along v and along the diagonal.
Relief readRelief(float x, float y, vec3 squares) {
    Relief r;
    float product = squares.z-.5*(squares.x+squares.y);
    vec3 spread = vec3(max(0.,squares.x-x*x),max(0.,squares.y-y*y),0.);
    float most = sqrt(spread.x*spread.y);
    spread.z = clamp(product-x*y,-most,most);
    r.spread = r.allSpread = spread;
    r.normal = r.allNormal = vec3(x,y,sqrt(clamp(1.-squares.x-squares.y,0.,1.)));
    r.u = r.v = vec3(0.,0.,0.); // the caller knows the wall
    r.roughness = 1.;
    return r;
}

// How much the facets hide each other from a direction, after Smith, with the
// fit of Walter and others, 2007. The direction is x*u+y*v+z*n.
float hiddenFacets(float x, float y, float z, vec3 spread) {
    float flat2 = max(1.e-8,x*x+y*y);
    float wide = sqrt(2.*max(1.e-8,(spread.x*x*x+spread.y*y*y+2.*spread.z*x*y)/flat2));
    float a = z/(sqrt(flat2)*wide);
    return a > 1.6 ? 0. : (1.-1.259*a+.396*a*a)/(3.535*a+2.181*a*a);
}

// The share of sunlight that a dull stone reflects toward the eye, against the
// light on a flat matte wall. Facets too small to see and those of the relief
// both spread it, so their squares add up (LEAN mapping, Olano and Baker 2010).
float glintRelief(Relief r, vec3 n, vec3 toLight, vec3 toEye) {
    float nl = dot(n,toLight), nv = dot(n,toEye);
    if (nl <= 0. || nv <= 0.) return 0.;
    vec3 h = normalize(toLight+toEye);
    float nh = max(dot(n,h),.05), vh = max(dot(toEye,h),1.e-3), up = max(dot(r.normal,n),.2);
    float alpha = max(r.roughness*r.roughness,.01), own = .5*alpha*alpha;
    float x = dot(h,r.u)/nh-dot(r.normal,r.u)/up, y = dot(h,r.v)/nh-dot(r.normal,r.v)/up;
    float xx = own+r.spread.x, yy = own+r.spread.y, xy = r.spread.z, det = max(1.e-8,xx*yy-xy*xy);
    float odds = exp(-.5*(yy*x*x-2.*xy*x*y+xx*y*y)/det)/(6.2831853*sqrt(det))/(nh*nh*nh*nh);
    float fresnel_ = .04+.96*pow(1.-min(1.,vh),5.);
    vec3 all_ = vec3(xx,yy,xy);
    float hidden = hiddenFacets(dot(toEye,r.u),dot(toEye,r.v),nv,all_)+hiddenFacets(dot(toLight,r.u),dot(toLight,r.v),nl,all_);
    return 3.1415927*fresnel_*odds/(4.*nv*(1.+hidden));
}
