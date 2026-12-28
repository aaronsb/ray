// Synthetic elapsed time, real pointer queue, camera, gait-independent
// displacement and collision steps. No window, GPU or system generator.
#include "../src/apps/ray/pointer_motion.h"
#include "../src/apps/ray/ray_camera.h"
#include "../src/apps/ray/walk_input.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using Vec = RayCamera::Vec;
constexpr int64_t ms = 1000000, second = 1000 * ms;
const Walker::Ways ways{{0,0,-1},{0,0,-1},{1,0,0},{0,1,0}};
void check(bool ok, const char* why) {
    if (!ok) std::fprintf(stderr, "input replay: %s\n", why), std::exit(1);
}
double distance(Vec a, Vec b) {
    return std::hypot(a[0]-b[0], a[1]-b[1], a[2]-b[2]);
}

void replay(int hz, int rate, bool ease, bool orbit, double clock) {
    const Vec pivot{0,6400000,0}, start{0,6400000,1000};
    RayCamera camera;
    camera.stand(LandFrame::above(pivot), start, {0,0,-1},{1,0,0}, true);
    pointer::Motion pointer;
    WalkInput keys;
    Walker walker(1.6f);
    walker.setFloor(0);
    walker.fly(orbit);
    walker.start({0,orbit ? 40.f : 1.6f,0});
    walker.ease = ease ? (orbit ? .35f : .14f) : 0;
    int64_t previous = 0, event = 0;
    double applied = 0, angle = 0, radius = 0, rest = 0;
    double epoch = 0;
    for (int frame=1; previous < 4*second; ++frame) {
        // A slow drawing frame spans both edges of the 8 ms tap.
        const int64_t now = frame*second/hz;
        if (now >= 90*ms && now < 155*ms) continue;
        for (; event < now; event += second/rate) {
            const double dx = event < 400*ms ? 240. : event < 600*ms ? -120. : 0.;
            if (dx) pointer.add(dx/rate, 0, orbit ? pointer::Motion::Pivot(pivot) : std::nullopt);
            Walker::Input held;
            held.right = event >= 96*ms && event < 104*ms;
            held.forward = event >= 200*ms && event < 400*ms ? 1 :
                           event >= 400*ms && event < 520*ms ? -1 : 0;
            keys.set(event,held);
        }
        // A moving local frame follows the world clock. The controls always
        // use real elapsed time, including while the frame pauses or reverses.
        const double dt = (now-previous)*1e-9;
        epoch += dt*clock*(now <= 300*ms ? 1 : -1);
        camera.follow(LandFrame::above({std::sin(epoch*.001),std::cos(epoch*.001),0}));
        pointer.sample(dt*1e3, ease ? 6 : 0, [&](const pointer::Motion::Turn& turn) {
            applied += turn.x;
            if (turn.pivot) camera.orbitAround(*turn.pivot,-.0025*turn.x,0);
            else camera.look(float(-.0025*turn.x),0);
        });
        parametric::Vec3 went;
        const bool busy = keys.step(walker,ways,now,dt,went);
        if (now >= second) {
            check(!pointer.pending() && std::abs(applied-72.) < 1e-7,"lost pointer or residual turn");
            radius = distance(camera.world(),pivot);
            angle = std::acos(-camera.worldForward()[2]);
            check(std::abs(angle-.18)<1e-6 && std::abs(radius-1000.)<1e-5,"angle or radius after frame change");
            if (!orbit) check(distance(camera.world(),start)==0,"look moved the eye");
        }
        if (now == 3*second) rest = walker.eye().z;
        if (now > 3*second || (!ease && now >= second))
            check(!busy && (now <= 3*second || walker.eye().z==rest),"post-release drift");
        previous=now;
    }
    const auto at = walker.eye();
    check(std::abs(at.x-.008*2.2)<.0015,"lost sub-tick tap");
    check(std::abs(at.z+.080*2.2)<.0015,"press, reversal and release changed distance");
    std::printf("%s fps=%d events=%d ease=%d clock=%.0f angle=%.8f radius=%.6f tap=%.6f z=%.6f\n",
                orbit ? "orbit/flight" : "look/walk", hz, rate, ease, clock, angle, radius, at.x, at.z);
}

void reframeFlight() {
    Walker baseline(1.6f), changed(1.6f);
    for (auto* w : {&baseline, &changed}) {
        w->fly(true);
        w->start({0,1e7f,0});
        w->clear = true;
        w->ease = .35f;
    }
    const Walker::FlightAxes original{ways.side,ways.over,ways.ahead};
    // Cyclic permutation (x,y,z) -> (z,x,y), with all three axes changing.
    const Walker::FlightAxes rebased{{0,1,0},{0,0,1},{-1,0,0}};
    const Walker::Ways turned{{},rebased.forward,rebased.right,rebased.up};
    for (int i=0; i<60; ++i) {
        if (i==8) changed.reframeFlight(original,rebased);
        if (i==25) changed.reframeFlight(rebased,original);
        const bool rotated = i>=8 && i<25;
        Walker::Input keys;
        if (i<16) keys = {1,.5f,-.25f,true};
        baseline.step(.02,keys,ways);
        changed.step(.02,keys,rotated ? turned : ways);
        auto a=baseline.went(), b=changed.went();
        const auto expected = rotated ? Vec{a.z,a.x,a.y} : Vec{a.x,a.y,a.z};
        check(distance(expected,{b.x,b.y,b.z}) < 1e-6,"flight frame changed acceleration or braking");
    }
}

void farTap() {
    Walker w(1.6f);
    w.fly(true);
    w.start({0,1e7f,0});
    w.clear = true;
    WalkInput keys;
    parametric::Vec3 went;
    keys.set(ms,{0,1});
    keys.set(3*ms,{});
    keys.set(4*ms,{1});
    keys.set(8*ms,{});
    keys.step(w,ways,10*ms,.01,went);
    check(std::abs(went.x-.002*2.2)<1.e-6 && std::abs(went.z+.004*2.2)<1.e-6,"lost far-flight segment");
    keys.set(11*ms,{1});
    keys.set(22*ms,{});
    keys.set(990*ms,{1});
    keys.step(w,ways,second,.99,went);
    check(std::abs(went.z+.010*2.2)<1.e-6,"replayed a stale press after a suspension");
}
}
int main() {
    farTap();
    reframeFlight();
    for (int hz : {30,60,144}) for (int rate : {125,1000})
        for (bool ease : {false,true}) for (bool orbit : {false,true})
            for (double clock : {0.,60.,600.,3600.}) replay(hz,rate,ease,orbit,clock);
}
