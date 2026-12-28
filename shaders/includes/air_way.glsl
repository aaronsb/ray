// How much air lies on a straight way between two places, in meters of air as
// dense as at the ground, or for the ozone as at 25 km. The ground bends away
// below a straight way, so its height is close to a parabola around its lowest
// place. The sum of an exponential along a parabola is known, it is the error
// function. Seen from space the way near the edge of the planet is many times
// longer than the difference in height tells. tests/air_way.cpp and
// tests/ozone.cpp compile this file too, so it uses only what GLSL and C++ share,
// and an f after numbers, or C++ would count finer.

// exp(x*x)*erfc(x) for x >= 0, to .3 % (Ren and MacKenzie 2007).
float airTail(float xx) {
    xx *= 3.14159265f;
    return 2.7889f/(1.7889f*sqrt(xx)+sqrt(xx+7.7780f));
}
// A layer that thins out to 1/e over a height of size, along a way that starts at
// the height low with the slope c, bends up by k*u*u, and ends higher by rise.
float airLayer(float size, float low, float rise, float c, float k) {
    float xx = c*c/(4.f*k*size), more = rise/size;
    return exp(-max(low,0.f)/size)*sqrt(.785398163f*size/k)*max(0.f,airTail(xx)-exp(-more)*airTail(xx+more));
}
// Ozone thins out in a straight line from 25 km to nothing at 10 and at 40 km.
float ozoneAt(float h) { return max(0.f,1.f-abs(h-25000.f)/15000.f); }
// How far along that way it has risen so much.
float airReach(float rise, float c, float k) { return 2.f*rise/max(1.e-9f,c+sqrt(c*c+4.f*k*rise)); }
// Below and above 25 km the ozone is a parabola too, which three samples sum up.
float ozoneAlong(float low, float high, float c, float k) {
    float a = max(low,10000.f), m = clamp(25000.f,a,max(a,high)), b = clamp(high,a,40000.f);
    if (high <= 10000.f || low >= 40000.f) return 0.f;
    m = min(m,b);
    float ua = airReach(a-low,c,k), um = airReach(m-low,c,k), ub = airReach(b-low,c,k), sum = 0.f;
    float u = .5f*(ua+um);
    sum += (um-ua)*(ozoneAt(a)+4.f*ozoneAt(low+u*(c+k*u))+ozoneAt(m));
    u = .5f*(um+ub);
    sum += (ub-um)*(ozoneAt(m)+4.f*ozoneAt(low+u*(c+k*u))+ozoneAt(b));
    return sum/6.f;
}
// One exponential gas layer. Restrict integration to the same top as
// the CPU tables and keep density constant below the reference surface.
float gasUp(float low, float high, float c, float radius, float size, float top) {
    high = min(top,high);
    if (high <= low) return 0.f;
    float k = max(1.e-12f,(1.f-c*c)/(2.f*(radius+low))), base = 0.f;
    if (low < 0.f) {
        base = airReach(min(0.f,high)-low,c,k);
        if (high <= 0.f) return base;
        c += 2.f*k*base;
        low = 0.f;
    }
    return base+airLayer(size,low,high-low,c,k);
}
float gasWay(float a, float b, float past, float far, float radius, float size, float top) {
    if (past <= 0.f) return gasUp(b,a,min(1.f,-past/(radius+b)),radius,size,top);
    if (past >= far) return gasUp(a,b,min(1.f,(past-far)/(radius+a)),radius,size,top);
    float more = b*(2.f*radius+b)-past*past, low = more/(sqrt(max(0.f,radius*radius+more))+radius);
    return gasUp(low,a,0.f,radius,size,top)+gasUp(low,b,0.f,radius,size,top);
}

// From the lowest place of a way up to one of its ends. c is the slope there.
vec3 airUp(float low, float high, float c, float radius) {
    float k = max(1.e-12f,(1.f-c*c)/(2.f*(radius+low))), rise = max(0.f,high-low);
    return vec3(airLayer(8000.f,low,rise,c,k),airLayer(1200.f,low,rise,c,k),ozoneAlong(low,high,c,k));
}
// From the height a over a distance to the height b. past is how far b lies
// behind the place where the line through both is lowest, less than 0 before it.
vec3 airWay(float a, float b, float past, float far, float radius) {
    if (past <= 0.f) return airUp(b,a,min(1.f,-past/(radius+b)),radius);
    if (past >= far) return airUp(a,b,min(1.f,(past-far)/(radius+a)),radius);
    float more = b*(2.f*radius+b)-past*past, low = more/(sqrt(max(0.f,radius*radius+more))+radius);
    return airUp(low,a,0.f,radius)+airUp(low,b,0.f,radius);
}
