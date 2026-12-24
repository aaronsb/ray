// Where a point of a wall lies in a picture, and how much of it a pixel sees.
// tests/texture.cpp compiles this file as C++, where OUT is a reference.
#ifndef OUT
#define OUT(T) out T
#endif

// The axes of a picture on a wall that faces any way, to the right and up as
// one who stands before it sees them. Courses of stone stay level. On a floor
// the picture lies as on a map, with its right along x.
void wallAxes(vec3 n, OUT(vec3) u, OUT(vec3) v) {
    u = abs(n.y) > .99 ? vec3(1.,0.,0.) : normalize(cross(vec3(0.,1.,0.),n));
    v = normalize(cross(n,u));
    u = cross(v,n);
}

// Around a tower, by the angle. A whole number of pictures goes around, so that
// no seam shows. offset is from the axis, and axis has a length of one.
bool roundWall(vec3 offset, vec3 axis, vec3 n, float perMeter, OUT(float) around, OUT(float) perArc) {
    around = perArc = 0.;
    vec3 out_ = offset-dot(offset,axis)*axis;
    float radius = length(out_);
    if (radius < 1.e-4 || abs(dot(n,out_)) < .99*radius) return false; // a cap or a cut
    vec3 east = abs(axis.y) > .99 ? vec3(1.,0.,0.) : normalize(cross(vec3(0.,1.,0.),axis));
    float times = max(1.,floor(6.2831853*radius*perMeter+.5));
    float turn = atan(dot(out_,cross(axis,east)),dot(out_,east))/6.2831853;
    // Seen from inside, right and left change places.
    around = (dot(n,out_) > 0. ? times : -times)*turn;
    perArc = times/(6.2831853*radius);
    return true;
}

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

// Seven places that stand for a disk of radius one: its middle and a ring. Each
// is read diskWidth wide, and together they spread as far as the disk does.
const float diskWidth = .6;
void diskPlace(int i, OUT(float) x, OUT(float) y) {
    float angle = 1.0471976*float(i), far = i == 6 ? 0. : .61;
    x = far*cos(angle);
    y = far*sin(angle);
}

// A pane reflects at both faces, and again and again between them, the more the
// flatter the light comes. Its picture is what passes when seen straight, and
// this is the share of that at an angle. fresnel() is in glass.glsl.
float paneShare(float cosine) {
    float f = fresnel(max(cosine,1.e-3),1.5), straight = .04;
    return (1.-f)/(1.+f)*(1.+straight)/(1.-straight);
}
