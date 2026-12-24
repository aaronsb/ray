// How a Gaussian at d from the eye looks in the picture: a flat ellipse, whose
// shape is right at one point and nearly right around it. That point is the
// middle, as usual, as long as the middle is in view. A wide Gaussian beside or
// above the view would then reach far too deep into the picture, so there it is
// the densest point along the ray through the nearest edge.
struct Flat {
    vec2 at;     // the middle, in units of the depth
    vec3 dx, dy; // the way in space that moves it by a pixel
    float scale; // pixels to a meter
    vec3 ray;    // the way there, for each unit of its depth
};

// False if none of it is in view.
bool flatten(mat3 cov, vec3 d, vec3 right, vec3 down, vec3 forward, float focal, vec2 screen, out Flat f) {
    float depth = dot(forward,d);
    vec2 slope = vec2(dot(d,right),dot(d,down))/depth, edge = .5*screen/focal, lean = slope;
    f.at = slope;
    // Small ones look the same either way.
    if (any(greaterThan(abs(slope),edge)) && dot(forward,cov*forward) > .0025*depth*depth) {
        lean = clamp(slope,-edge,edge);
        vec3 ray = forward+lean.x*right+lean.y*down;
        // The inverse of the covariance, but for a factor that cancels out.
        vec3 a = mat3(cross(cov[1],cov[2]),cross(cov[2],cov[0]),cross(cov[0],cov[1]))*ray;
        depth = dot(a,d)/max(1.e-30,dot(a,ray));
        if (depth < .01) return false;
        vec3 off = d-depth*ray;
        f.at = lean+(vec2(dot(off,right),dot(off,down))-lean*dot(off,forward))/depth;
    }
    f.scale = focal/depth;
    f.ray = forward+lean.x*right+lean.y*down;
    f.dx = (right-lean.x*forward)*f.scale;
    f.dy = (down-lean.y*forward)*f.scale;
    return true;
}
