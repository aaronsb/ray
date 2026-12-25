// How much air lies on a straight way between two places, as meters at full
// strength: molecules, haze and ozone, see airLayers(). Near its lowest place a
// way rises as a parabola, because the ground bends away below it. The sum of an
// exponential along a parabola is known: Gauss's error function.

// exp(x*x)*erfc(x) for x >= 0, to .3 % (Ren and MacKenzie 2007).
float airTail(float xx) {
    xx *= 3.14159265f;
    return 2.7889f/(1.7889f*sqrt(xx)+sqrt(xx+7.7780f));
}
// An exponential that falls to 1/e over a height of size.
float airLayer(float size, float low, float rise, float c, float k) {
    float xx = c*c/(4.f*k*size), more = rise/size;
    return exp(-max(low,0.f)/size)*sqrt(.785398163f*size/k)*max(0.f,airTail(xx)-exp(-more)*airTail(xx+more));
}
// The ozone up to a height, on a way that starts at the height low with the
// slope c and bends by k*u*u. It fills the heights from 10 to 40 km, most at 25.
float airTent(float h) { return max(0.f,1.f-abs(h-25000.f)/15000.f); }
float airReach(float rise, float c, float k) { return 2.f*rise/max(1.e-9f,c+sqrt(c*c+4.f*k*rise)); }
float airOzoneTo(float low, float high, float c, float k) {
    float a = max(low,10000.f), m = clamp(25000.f,a,max(a,high)), b = clamp(high,a,40000.f);
    if (high <= 10000.f || low >= 40000.f) return 0.f;
    m = min(m,b);
    float ua = airReach(a-low,c,k), um = airReach(m-low,c,k), ub = airReach(b-low,c,k), sum = 0.f;
    float u = .5f*(ua+um);
    sum += (um-ua)*(airTent(a)+4.f*airTent(low+u*(c+k*u))+airTent(m));
    u = .5f*(um+ub);
    sum += (ub-um)*(airTent(m)+4.f*airTent(low+u*(c+k*u))+airTent(b));
    return sum/6.f;
}
// From the lowest place of a way up to one of its ends. c is the slope there.
vec3 airUp(float low, float high, float c, float radius) {
    float k = max(1.e-12f,(1.f-c*c)/(2.f*(radius+low))), rise = max(0.f,high-low);
    return vec3(airLayer(8000.f,low,rise,c,k),airLayer(1200.f,low,rise,c,k),airOzoneTo(low,high,c,k));
}
// From the height a over a distance to the height b. past is how far b lies
// behind the place where the line through both is lowest, less than 0 before it.
vec3 airWay(float a, float b, float past, float far, float radius) {
    if (past <= 0.f) return airUp(b,a,min(1.f,-past/(radius+b)),radius);
    if (past >= far) return airUp(a,b,min(1.f,(past-far)/(radius+a)),radius);
    float more = b*(2.f*radius+b)-past*past, low = more/(sqrt(max(0.f,radius*radius+more))+radius);
    return airUp(low,a,0.f,radius)+airUp(low,b,0.f,radius);
}
