// A ray that runs exactly along an axis has a zero in its direction. The tests
// of boxes in the shaders divide by it, so this compiles that code and compares
// each such ray with one that is tilted by a hair. It also sends rays through
// the plane where two boxes touch, which must not slip between them, and rays
// just beside a box, which must miss it.
#include "../src/parametric/csg/csg_bvh.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace glsl {
struct bvec3 { bool x, y, z; };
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
static bvec3 lessThan(vec3 a, vec3 b) { return {a.x < b.x,a.y < b.y,a.z < b.z}; }
static bvec3 greaterThan(vec3 a, vec3 b) { return lessThan(b,a); }
static bool any(bvec3 a) { return a.x || a.y || a.z; }
static vec3 mix(vec3 a, vec3 b, bvec3 s) { return {s.x ? b.x : a.x,s.y ? b.y : a.y,s.z ? b.z : a.z}; }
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

// As getPrimitiveInterval in ray.comp does it, for a box that is not turned.
static Interval primitive(vec3 ro, vec3 rd, vec3 center, vec3 half, float scale) {
    const float inverse = 1.f/scale;
    return rayBox((ro-center)*inverse,rd*inverse,vec3(0.),half,roundingAt(ro,center)/scale);
}
static bool hits(const Interval& i) { return i.tEnter <= i.tExit && (i.tEnter >= 1e-3f || i.tExit >= 1e-3f); }

// Puts y on one of the three axes, so that each gets the same tests.
static vec3 turned(vec3 a, int axis) { return axis == 0 ? vec3(a.y,a.z,a.x) : axis == 1 ? a : vec3(a.z,a.x,a.y); }

struct Box { float middle, half; }; // on the axis across the ray, and 4 wide on the others
// Each box has a tree of bounds of its own, the worst case: their trees may
// part in the plane where they touch.
static bool meets(Box b, float scale, int axis, vec3 ro, vec3 rd) {
    const vec3 middle = turned({0,b.middle,0},axis), half = turned({2/scale,b.half/scale,2/scale},axis);
    parametric::CSGScene scene;
    scene.addBoxShape(middle.x,middle.y,middle.z,half.x,half.y,half.z,0);
    scene.setTransform(0,0,0,0,scale);
    parametric::CSGBVH tree;
    tree.build(scene);
    const auto& n = tree.nodes[0];
    return hitAABB({n.minX,n.minY,n.minZ},{n.maxX,n.maxY,n.maxZ},ro,rd,1e-3f,1e30f) && hits(primitive(ro,rd,middle,half,scale));
}
// The bounds of a mesh have no margin.
static bool nearsMesh(Box b, int axis, vec3 ro, vec3 rd) {
    return hitAABB(turned({-2,b.middle-b.half,-2},axis),turned({2,b.middle+b.half,2},axis),ro,rd,1e-3f,1e30f);
}
}

using namespace glsl;

// A number as a scene has it, with three digits after the point.
static float written(double x) { return std::strtof(std::to_string(std::round(x*1000)/1000).c_str(),nullptr); }

int main() {
#ifdef __FMA__
    if (!__builtin_cpu_supports("fma")) return 77; // skipped
#endif
    const float zeros[]{0.f,-0.f}, along[]{1.f,-1.f};
    int wrong = 0, rays = 0, gaps = 0, meshGaps = 0, between = 0, caught = 0, beside = 0;

    // The walls of the Cornell box, a block across the view and one beside it.
    const struct { vec3 middle, half; } boxes[]{{{0,-.05,0},{2.5,.05,2.5}},{{0,5.05,0},{2.5,.05,2.5}},{{0,2.5,-2.55},{2.5,2.5,.05}},
        {{-2.55,2.5,0},{.05,2.5,2.5}},{{2.55,2.5,0},{.05,2.5,2.5}},{{.3,2.2,.4},{.7,.6,.5}},{{4,2.5,0},{1,1,1}}};
    const float places[]{-2.7f,-.6f,0.f,.3f,2.5f,2.6f};
    // A ray within the plane of a face may count either way.
    auto test = [&](vec3 from, vec3 dir, vec3 one, vec3 other) {
        for (const auto& box : boxes) {
            const Interval a = primitive(from,dir,box.middle,box.half,1);
            const bool hit = a.tEnter <= a.tExit;
            bool same = false;
            for (vec3 tilted : {dir+one+other,dir+one-other,dir-one+other,dir-one-other}) {
                const Interval b = primitive(from,tilted,box.middle,box.half,1);
                same |= hit == (b.tEnter <= b.tExit) && (!hit || (std::abs(a.tEnter-b.tEnter) < 1e-2f && std::abs(a.tExit-b.tExit) < 1e-2f &&
                                a.nEnter.x == b.nEnter.x && a.nEnter.y == b.nEnter.y && a.nEnter.z == b.nEnter.z));
            }
            ++rays, wrong += !same;
        }
    };
    const double hair = 1e-6; // where the zeros are
    for (bool drop : {false,true}) {
        dropNaN = drop;
        for (float p : places) for (float q : places) for (float zero : zeros) for (float d : along) {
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

        // One box ends at the height of the camera, and the next begins there.
        // From about 2,000 units on, single precision swallows the margin that
        // CSGBVH gives its bounds, so there the test of the bounds matters too.
        for (float height : {0.f,.4f,1.f,1.6f,1.7f,2.5f,5.f,40.3f,3000.f,5000.f})
            for (float below : {.05f,.1f,.25f,.35f,.6f,1.f,1.25f,3.f}) for (float above : {.05f,.3f,.5f,.7f,1.1f,2.5f})
                for (float scale : {1.f,.7f,3.f}) for (int axis : {0,1,2}) for (float zero : zeros) for (float d : along) for (float drift : {0.f,.05f}) {
                    const Box low{written(double(height)-below),below}, high{written(double(height)+above),above};
                    const vec3 from = turned({.3,height,10*d},axis), dir = turned({drift,zero,-d},axis);
                    ++between;
                    gaps += !meets(low,scale,axis,from,dir) && !meets(high,scale,axis,from,dir);
                    meshGaps += !nearsMesh(low,axis,from,dir) && !nearsMesh(high,axis,from,dir);
                    // Light that leaves a wall starts EPSILON from it and must not meet that wall.
                    if (height > 10) continue;
                    ++beside;
                    caught += meets(low,scale,axis,turned({.3,double(low.middle)+low.half+1e-4,10*d},axis),dir);
                }
    }
    printf("%d of %d rays along an axis meet something else than the rays beside them\n",wrong,rays);
    printf("%d of %d rays slip between two boxes that touch, and %d between the bounds of meshes\n",gaps,between,meshGaps);
    printf("%d of %d rays that start .0001 beside a box meet it\n",caught,beside);
    return wrong || gaps || meshGaps || caught;
}
