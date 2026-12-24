// A ray that runs exactly along an axis has a zero in its direction. The test
// of boxes in the shaders divides by it, so this compiles that code and compares
// each such ray with one that is tilted by a hair. It also sends rays through
// the plane where two boxes touch, which must not slip between them.
#include <algorithm>
#include <cmath>
#include <cstdio>

struct vec3 {
    float x, y, z;
    vec3() = default;
    vec3(double v) : x(float(v)), y(x), z(x) {}
    vec3(double x, double y, double z) : x(float(x)), y(float(y)), z(float(z)) {}
};
static vec3 operator+(vec3 a, vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
static vec3 operator-(vec3 a, vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
static vec3 operator*(vec3 a, vec3 b) { return {a.x*b.x,a.y*b.y,a.z*b.z}; }
static vec3 operator/(vec3 a, vec3 b) { return {a.x/b.x,a.y/b.y,a.z/b.z}; }
static vec3 operator-(vec3 a) { return {-a.x,-a.y,-a.z}; }
static vec3 abs(vec3 a) { return {std::abs(a.x),std::abs(a.y),std::abs(a.z)}; }
static float sign(float x) { return float((x > 0)-(x < 0)); }
// GLSL leaves open what these do with NaN. Many cards return the other number.
static bool dropNaN;
static float max(float a, float b) { return dropNaN ? std::fmax(a,b) : a < b ? b : a; }
static float min(float a, float b) { return dropNaN ? std::fmin(a,b) : b < a ? b : a; }
static vec3 max(vec3 a, vec3 b) { return {max(a.x,b.x),max(a.y,b.y),max(a.z,b.z)}; }
static vec3 min(vec3 a, vec3 b) { return {min(a.x,b.x),min(a.y,b.y),min(a.z,b.z)}; }
struct Interval {
    float tEnter, tExit;
    vec3 nEnter, nExit;
    Interval(double a, double b, vec3 m, vec3 n) : tEnter(float(a)), tExit(float(b)), nEnter(m), nExit(n) {}
};
static const Interval EMPTY_INTERVAL(1e30,-1e30,vec3(0),vec3(0));
#include "../shaders/includes/slab.glsl"
#include "../shaders/includes/csg/primitives/box.glsl"

static bool meets(vec3 middle, vec3 half, vec3 from, vec3 dir) {
    const Interval a = rayBox(from,dir,middle,half);
    return hitAABB(middle-half,middle+half,from,dir,0,1e30f) && a.tEnter <= a.tExit && a.tExit > 0;
}

// Two boxes share the plane at 1 on one axis, and the camera is in that plane.
// The gap shows here, on the processor. On a Radeon RX 7900 XTX a picture of such
// boxes was the same with the old code, without a gap.
static int slips(int& rays) {
    int gaps = 0;
    for (float zero : {0.f,-0.f}) for (float d : {1.f,-1.f}) for (float side : {-.4f,0.f,.4f}) for (float drift : {0.f,-0.f,.01f}) {
        const vec3 half(.5);
        gaps += !meets({0,.5,0},half,{side,1,5*d},{drift,zero,-d}) && !meets({0,1.5,0},half,{side,1,5*d},{drift,zero,-d});
        gaps += !meets({.5,0,0},half,{1,side,5*d},{zero,drift,-d}) && !meets({1.5,0,0},half,{1,side,5*d},{zero,drift,-d});
        gaps += !meets({0,0,.5},half,{side,5*d,1},{drift,-d,zero}) && !meets({0,0,1.5},half,{side,5*d,1},{drift,-d,zero});
        rays += 3;
    }
    return gaps;
}

int main() {
    // The walls of the Cornell box, a block across the view and one beside it.
    const struct { vec3 middle, half; } boxes[]{{{0,-.05,0},{2.5,.05,2.5}},{{0,5.05,0},{2.5,.05,2.5}},{{0,2.5,-2.55},{2.5,2.5,.05}},
        {{-2.55,2.5,0},{.05,2.5,2.5}},{{2.55,2.5,0},{.05,2.5,2.5}},{{.3,2.2,.4},{.7,.6,.5}},{{4,2.5,0},{1,1,1}}};
    const float still[]{0.f,-0.f}, along[]{1.f,-1.f}, places[]{-2.7f,-.6f,0.f,.3f,2.5f,2.6f};
    int wrong = 0, rays = 0, gaps = 0, between = 0;
    // A ray within the plane of a face may count either way.
    auto test = [&](vec3 from, vec3 dir, vec3 one, vec3 other) {
        for (const auto& box : boxes) {
            const Interval a = rayBox(from,dir,box.middle,box.half);
            const bool hit = a.tEnter <= a.tExit;
            bool same = false;
            for (vec3 tilted : {dir+one+other,dir+one-other,dir-one+other,dir-one-other}) {
                const Interval b = rayBox(from,tilted,box.middle,box.half);
                same |= hit == (b.tEnter <= b.tExit) && (!hit || (std::abs(a.tEnter-b.tEnter) < 1e-2f && std::abs(a.tExit-b.tExit) < 1e-2f &&
                                a.nEnter.x == b.nEnter.x && a.nEnter.y == b.nEnter.y && a.nEnter.z == b.nEnter.z));
            }
            ++rays, wrong += !same;
        }
    };
    const double hair = 1e-6; // where the zeros are
    for (bool drop : {false,true}) {
        dropNaN = drop;
        gaps += slips(between);
        for (float p : places) for (float q : places) for (float zero : still) for (float d : along) {
            // One zero, as in the middle column of a picture with an odd width.
            test({p,q,10.2},{zero,.1,-d},{hair,0,0},0);
            test({p,10.2,q},{zero,-d,.1},{hair,0,0},0);
            test({10.2,p,q},{-d,zero,.1},{0,hair,0},0);
            test({p,q,10.2},{.1,.1*d,zero},{0,0,hair},0);
            // Two of them, as in the pixel in the middle.
            test({p,q,10.2},{zero,zero,-d},{hair,0,0},{0,hair,0});
            test({p,10.2,q},{zero,-d,zero},{hair,0,0},{0,0,hair});
            test({10.2,p,q},{-d,zero,zero},{0,hair,0},{0,0,hair});
        }
    }
    printf("%d of %d rays along an axis meet something else than the rays beside them\n",wrong,rays);
    printf("%d of %d rays slip between two boxes that touch\n",gaps,between);
    return wrong || gaps;
}
