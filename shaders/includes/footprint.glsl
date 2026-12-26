// How much of a surface a pixel sees.
// tests/texture.cpp compiles this file as C++, where OUT is a reference.
#ifndef OUT
#define OUT(T) out T
#define INOUT(T) inout T
#endif

// A pixel sees an ellipse. width is that of its ray, and the wall draws it out
// along the way the ray goes.
void footprint(vec3 n, vec3 d, float width, OUT(vec3) across, OUT(vec3) along) {
    float c = dot(n,d);
    vec3 way = d-c*n;
    float size = length(way);
    if (size < 1.e-3) { way = abs(n.x) < .9 ? cross(n,vec3(1.,0.,0.)) : cross(n,vec3(0.,1.,0.)); size = length(way); }
    way = way/size;
    float wide = max(width,1.e-6);
    across = wide*cross(n,way);
    along = wide/max(abs(c),.01)*way;
}
