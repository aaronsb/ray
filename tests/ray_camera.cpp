// The camera on a planet, from the ground to far out: the scene may follow it
// without a change in the picture, and the mouse turns it the same everywhere.
#include "../src/apps/ray/place.h"
#include "../src/apps/ray/cartesian_flight.h"
#include "../src/apps/ray/ray_camera.h"
#include "../src/apps/ray/pointer_motion.h"
#include "../src/apps/ray/pointer_controls.h"
#include <algorithm>
#include <cstdio>

#ifndef OTHER_RIG // a build of another camera can stand in for this one
using Vec = LandFrame::Vec;
struct Rig {
    RayCamera camera;
    Rig(const LandFrame& frame, const Vec& at, const Vec& forward, const Vec& right) { camera.stand(frame, at, forward, right); }
    void follow(const LandFrame& to) { camera.follow(to); }
    void mouse(float left, float down) { camera.look(left, down); }
    const LandFrame& frame() const { return *camera.frame(); }
    QVector3D forward() const { return camera.forward(); }
    QVector3D up() const { return camera.up(); }
};
#endif

using namespace land_math;
using parametric::Planet;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}
double length(const Vec& a) { return std::sqrt(dot(a, a)); }
Vec sum(const Vec& a, double s, const Vec& b) { return {a[0] + s * b[0], a[1] + s * b[1], a[2] + s * b[2]}; }
double between(const Vec& a, const Vec& b) { return std::atan2(length(cross(a, b)), dot(a, b)); }
Vec worldly(const LandFrame& f, const QVector3D& d) {
    Vec out{};
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j) out[k] += f.axis[j][k] * d[j];
    return out;
}
// Places all over the ball, with both poles.
std::vector<Vec> places() {
    std::vector<Vec> out{{0, 1, 0}, {0, -1, 0}, unit({1e-4, 1, 0}), unit(Planet::start)};
    for (int k = 0; k < 20; ++k) {
        const double y = 1 - (2 * k + 1.) / 20, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
        out.push_back({r * std::cos(a), y, r * std::sin(a)});
    }
    return out;
}
constexpr double degree = M_PI / 180;
struct View { Vec forward, right; };
// Level against the ground: by so much below the horizon, 90 for straight down.
View levelled(const Vec& up, double heading, double down) {
    const auto f = LandFrame::above(up);
    const Vec ahead = sum({}, -std::cos(heading), f.axis[2]), level = sum(ahead, std::sin(heading), f.axis[0]); // north, then east
    return {sum(sum({}, std::cos(down), level), -std::sin(down), up), cross(level, up)};
}
Vec narrowed(const QVector3D& v) { return {v.x(), v.y(), v.z()}; }
// The same direction in the axes of a frame that stands there.
Vec levelledIn(double heading, double down) { return {std::cos(down) * std::sin(heading), -std::sin(down), -std::cos(down) * std::cos(heading)}; }
} // namespace

int main() {
#ifndef OTHER_RIG
    {
        // A camera framed from orbit can keep a target hundreds of km
        // ahead on landing. A stride must still reach the very next frame.
        const auto frame = LandFrame::above({0, 1, 0});
        for (float range : {.3f, 1000.f, 195825.f, 4500000.f}) {
            RayCamera camera;
            camera.circle({}, range, 0, 0);
            QVector3D eye(0, 655, 0);
            camera.standAt(eye);
            check(!camera.walkChanged({}, eye), "rounded room target stays still");
            check(camera.walkChanged({}, eye + QVector3D(.01f, 0, 0)), "room sidestep across distant target");
            camera.stand(frame, frame.toWorld(eye), {0, 0, -1}, {1, 0, 0});
            check(!camera.walkChanged(eye, eye), "settled planetary eye");
            for (int hz : {30, 60, 120, 240}) {
                const QVector3D next = eye + QVector3D(2.2f / hz, 0, 0);
                check(camera.walkChanged(eye, next), "walk independent of orbit distance");
                eye = next;
            }
            eye.setZ(90000.f);
            check(camera.walkChanged(eye, eye + QVector3D(.001f, 0, 0)), "independent local axis precision");
        }
    }
    {
        using Motion = pointer::Motion;
        check(pointer::Controls::read({}).easeMs == 0 &&
              pointer::Controls::read({{"easeMs", 6}}).easeMs == 6, "pointer easing is opt-in");
        // Same horizontal pan at two input rates and two frame rates.
        for (int hz : {60,120}) for (int rate : {120,1200}) for (int ease : {0,6}) {
            Motion motion;
            RayCamera camera;
            const Vec pivot{1.2e9, 4e7, -2e8};
            camera.stand(LandFrame::above({0,1,0}),sum(pivot,1.,{0.,0.,1000.}),{0,0,-1},{1,0,0});
            const auto initial = camera.worldForward();
            int frames = 0, events = 0;
            double applied = 0;
            auto orbit = [&](Motion::Turn t) {
                applied += t.x;
                camera.orbitAround(*t.pivot, -t.x * .0025, 0.);
                check(std::abs(length(sum(camera.world(),-1.,pivot))-1000.) < 1e-4, "orbit radius");
            };
            for (int i = 0; i < hz; ++i) {
                for (int n = 0; n < rate / hz; ++n) motion.add(240./rate, 0, pivot);
                events += motion.events();
                frames += motion.sample(1000./hz, ease, orbit);
                const double target = 240. * (i+1) / hz;
                check(applied > target - 240./hz && applied <= target + 1e-8, "prompt turn without overshoot");
            }
            check(events == rate && frames == hz, "one orbit update per rendered frame");
            check(motion.sample(1000./hz, ease, orbit) == unsigned(ease != 0) && !motion.pending(), "bounded stop");
            check(std::abs(applied-240.) < 1e-7 && std::abs(between(camera.worldForward(),initial)-.6) < 1e-7,
                  "aim independent of input rate, display rate and easing");
        }
        // Constant speed, with frames both shorter and longer than
        // the filter. The delayed distance is exactly half a window.
        for (int ease : {0, 6, 20}) {
            Motion pan;
            double elapsed = 0, applied = 0;
            const auto turn = [&](Motion::Turn t) { applied += t.x; };
            for (double ms : {33., 16., 4., 3., 8., 17., 45., 6., 2.}) {
                elapsed += ms;
                pan.add(ms, 0, {});
                pan.sample(ms, ease, turn);
                check(std::abs(applied - (elapsed - .5*ease)) < 1e-8, "steady pan across uneven frames");
            }
            for (int i=0; i<5; ++i) pan.sample(4, ease, turn);
            check(!pan.pending() && std::abs(applied-elapsed)<1e-8, "pan settles within the window");
        }
        Motion motion;
        std::vector<Motion::Turn> result;
        auto take = [&](Motion::Turn turn) { result.push_back(turn); };
        motion.add(16, 0, {});
        motion.sample(8, 6, take);
        motion.add(-16, 0, {});
        motion.sample(8, 6, take);
        check(result.size() == 2 && result[0].x < 16 && result[0].x == -result[1].x && !motion.pending(),
              "reversal leaves no residual drift");
        result.clear();
        const Vec pivot{0,0,1};
        motion.add(4, 5, pivot);
        motion.finishGesture();
        motion.add(6, 7, {});
        motion.sample(8, 6, take);
        check(result.size() == 2 && result[0].pivot == pivot && result[0].x == 4 && !result[1].pivot &&
              result[1].y == 7 && !motion.pending(), "fast orbit release and look retain order and pivot");
        motion.add(1, 1, {});
        motion.sample(8, 6, take);
        motion.add(3, 2, pivot);
        motion.clear();
        check(motion.sample(8, 6, take) == 0 && !motion.pending(), "capture loss clears pending and eased motion");
    }
    {
        using Pose = CartesianFlight::Pose;
        const Vec from{0, 9e7, 0}, to{0, 9e7, -5e12};
        const auto a = *Pose::from(from, {0, 0, 1}, {1, 0, 0}, 24);
        const auto b = *Pose::from(to, {1, 0, 0}, {0, 0, 1}, 50);
        auto path = *CartesianFlight::plan(a, b, 1);
        RayCamera camera;
        camera.stand(LandFrame::above(from), from, {0, 0, 1}, {0, 1, 0});
        for (int i = 0; i < 5; ++i) path.advance(.1).apply(camera);
        check(camera.world() == Vec{0, 9e7, -2.5e12} && between(camera.worldForward(), {0, 0, -1}) < 1e-12,
              "midflight faces travel even when leaving backwards");
        const auto held = *Pose::from(camera.world(), camera.worldForward(), camera.worldUp(), 24./camera.filmScale);
        RayCamera restored;
        restored.stand(LandFrame::above(held.position), to, {1, 0, 0}, {0, 1, 0});
        CartesianFlight::plan(a, held, 0)->advance(0).apply(restored);
        check(restored.world() == camera.world() && between(restored.worldForward(), camera.worldForward()) < 1e-12 &&
              between(restored.worldUp(), camera.worldUp()) < 1e-12 && restored.filmScale == camera.filmScale,
              "restored world pose retains roll and lens across a different local frame");
        auto resumed = *CartesianFlight::plan(held, b, .5);
        for (int i = 0; i < 5; ++i) resumed.advance(.1).apply(restored);
        check(resumed.progress() == 1 && restored.world() == to && between(restored.worldForward(), {1, 0, 0}) < 1e-12 &&
              between(restored.worldUp(), {0, 0, 1}) < 1e-12, "resumed path reaches the requested pose");
        const auto opposite = *Pose::from({0, -9e7, 0}, {1, 0, 0}, {0, 0, 1}, 24);
        check(!CartesianFlight::plan(a, opposite, 2) && CartesianFlight::plan(a, opposite, 0) &&
              !Pose::from(to, {1, 0, 0}, {-1, 0, 0}, 24), "reject singular routes and degenerate orientations");
    }
    {
        const Vec pivot{1.2e9, 4e7, -2e8};
        RayCamera camera;
        camera.stand(LandFrame::above({0,1,0}),sum(pivot,1.,{20.,10.,1000.}),{0,0,-1},{1,0,0});
        for (int i=0; i<360; ++i) {
            camera.orbitAround(pivot,0.,degree);
            if (i == 90) camera.follow(LandFrame::above({1,0,0}));
            const auto offset = sum(camera.world(),-1.,pivot);
            check(std::abs(length(offset)-std::sqrt(1000500.)) < 1e-4 &&
                  std::abs(dot(offset,camera.worldForward()) + 1000.) < 1e-4 &&
                  std::abs(dot(offset,camera.worldUp())-10.) < 1e-4, "orbit preserves range and framing");
        }
        check(length(sum(camera.world(),-1.,sum(pivot,1.,{20.,10.,1000.}))) < 1e-4, "orbit returns to its start");
    }
#endif
    // The scene follows the eye. Neither the direction nor the top of the
    // picture may notice, also in views that lean.
    double worst[2]{};
    int looked = 0;
    for (const double height : {10., 1e3, 1e5, 4e5, 1e6, 5e6, 2e7, 6e7})
        for (const Vec& over : places())
            for (int side = 0; side < 4; ++side) {
                const auto from = LandFrame::above(over);
                // As far to the side as the eye gets before the scene follows.
                const double off = std::max(20000., height / 4), t = side * M_PI / 2 + .3;
                const Vec at = sum(sum(sum(from.at, height, from.axis[1]), off * std::cos(t), from.axis[0]), off * std::sin(t), from.axis[2]);
                const auto to = LandFrame::above(at);
                for (const double down : {-90., -45., 0., 30., 80., 86., 89.9, 90.})
                    for (int turn = 0; turn < 6; ++turn) {
                        const auto view = levelled(from.axis[1], turn * M_PI / 3 + .1, down * degree);
                        Rig rig(from, at, view.forward, view.right);
                        const Vec ahead = worldly(rig.frame(), rig.forward()), top = worldly(rig.frame(), rig.up());
                        rig.follow(to);
                        worst[0] = std::max(worst[0], between(ahead, worldly(rig.frame(), rig.forward())));
                        worst[1] = std::max(worst[1], between(top, worldly(rig.frame(), rig.up())));
                        ++looked;
                    }
            }
    printf("%d times the scene follows: the direction moves by up to %.2g degrees, the top of the picture by %.2g\n", looked, worst[0] / degree, worst[1] / degree);
    check(worst[0] < 1e-5 && worst[1] < 1e-5, "the picture stays when the scene follows the eye");

    // Far out the same way of the mouse turns the view by the same angle,
    // wherever it looks, and nothing stops it on the way across the disc.
    double least = 1e9, most = 0, across = 1e9;
    for (const double height : {1.001e6, 5e6, 2e7, 6e7})
        for (const Vec& over : places()) {
            const auto f = LandFrame::above(over);
            const Vec at = sum(f.at, height, f.axis[1]);
            for (const auto& [left, down] : {std::pair{.02f, 0.f}, {0.f, .02f}, {.012f, -.016f}})
                for (const double from : {-20., 0., 45., 80., 85., 89., 90.}) {
                    const auto view = levelled(f.axis[1], .7, from * degree);
                    Rig rig(f, at, view.forward, view.right);
                    for (int k = 0; k < 3; ++k) {
                        const Vec before = worldly(rig.frame(), rig.forward());
                        rig.mouse(left, down);
                        const double turned = between(before, worldly(rig.frame(), rig.forward()));
                        least = std::min(least, turned), most = std::max(most, turned);
                    }
                }
            // From 30 degrees before the center to 30 behind it.
            const auto view = levelled(f.axis[1], 1.2, 60 * degree);
            Rig rig(f, at, view.forward, view.right);
            const Vec before = worldly(rig.frame(), rig.forward());
            for (int k = 0; k < 60; ++k) rig.mouse(0, float(degree));
            across = std::min(across, between(before, worldly(rig.frame(), rig.forward())));
        }
    printf("A step of %.3f degrees with the mouse turns the view by %.3f to %.3f, and 60 across the disc by at least %.1f\n", .02 / degree, least / degree, most / degree, across / degree);
    check(least > .0199 && most < .0201, "far out the mouse turns the view the same everywhere");
    check(across > 59.9 * degree, "nothing stops the view at the center of the disc");
#ifndef OTHER_RIG
    // Near the ground it is the camera there always was: around the vertical,
    // up and down, with a stop short of straight down, and a level horizon.
    double off = 0;
    for (const double height : {2., 500., 9e4})
        for (const Vec& over : places()) {
            const auto f = LandFrame::above(over);
            const auto view = levelled(f.axis[1], 0, 0);
            Rig rig(f, sum(f.at, height, f.axis[1]), view.forward, view.right);
            float azimuth = 0, elevation = 0;
            for (int k = 0; k < 400; ++k) {
                const float left = .05f * std::sin(k * 1.7f), down = .04f * std::cos(k * .11f);
                rig.mouse(left, down);
                azimuth += left, elevation = std::clamp(elevation + down, -1.5f, 1.5f);
                const QVector3D ahead(-std::sin(azimuth) * std::cos(elevation), -std::sin(elevation), -std::cos(azimuth) * std::cos(elevation)), side(std::cos(azimuth), 0, -std::sin(azimuth));
                off = std::max({off, double((rig.forward() - ahead).length()), double((rig.camera.right() - side).length())});
            }
        }
    printf("Near the ground it differs from azimuth and elevation by %.2g\n", off);
    check(off < 2e-5, "near the ground the mouse does what it always did");

    // An address may look straight down or up, where a last bit decides on which
    // side of the vertical the view is. The mouse does the same there as next to
    // it, and does not get past the stop.
    int wrong = 0, past = 0;
    for (const double height : {2., 900., 9e4})
        for (const Vec& over : places())
            for (int k = 0; k < 40; ++k) {
                auto p = Place::of("1", over, {1, 0, 0});
                p.latitude = std::clamp(p.latitude + .37 * k, -90., 90.), p.longitude += 1.13 * k, p.height = height, p.heading = 9 * k, p.pitch = k % 2 ? -90 : 90;
                auto q = p;
                q.pitch *= .9999;
                const auto f = LandFrame::above(p.world());
                RayCamera a, b;
                a.stand(f, p.world(), p.forward(), p.right()), b.stand(f, q.world(), q.forward(), q.right());
                a.look(.3f, 0), b.look(.3f, 0);
                wrong += (a.up() - b.up()).length() > .01f;
                for (int j = 0; j < 20; ++j) a.look(0, k % 2 ? .02f : -.02f);
                past += dot(a.worldUp(), unit(a.world())) < -1e-3;
            }
    printf("Straight up or down: %d turn to the wrong side, %d get past the stop\n", wrong, past);
    check(!wrong && !past, "a view straight down or up behaves like one next to it");

    // From far out, leaning any way, down to the ground. The horizon levels
    // itself on the way, without a jerk, and what is ahead stays ahead.
    double lean = 0, jerk = 0, drift = 0;
    for (const Vec& over : places())
        for (int k = 0; k < 12; ++k) {
            const auto f = LandFrame::above(over);
            Rig rig(f, sum(f.at, 3e6, f.axis[1]), levelled(f.axis[1], k, (k % 5) * .25).forward, levelled(f.axis[1], k, (k % 5) * .25).right);
            for (int j = 0; j < 40; ++j) rig.mouse(.1f * std::sin(j + k), .1f * std::cos(1.3f * j)); // tumbles
            // Look at the horizon again, however the picture leans.
            Vec look = worldly(f, rig.forward()), up = unit(sum(f.axis[1], .2 * std::sin(k), f.axis[0]));
            const Vec level = unit(sum(look, -dot(look, f.axis[1]) - .1 * (k % 7), f.axis[1])), t = unit(cross(level, up)), b = cross(t, level);
            const double a = k * .52;
            rig.camera.stand(f, sum(f.at, 3e6, f.axis[1]), level, sum(sum({}, std::cos(a), t), std::sin(a), b));
            for (int j = 0; j < 1800; ++j) {
                const double height = rig.camera.height();
                const Vec before = worldly(f, rig.up()), ahead = worldly(f, rig.forward());
                rig.camera.move(QVector3D(0, float(-.01 * height), 0), 1 - std::exp(-1 / 36.));
                jerk = std::max(jerk, between(before, worldly(f, rig.up())));
                drift = std::max(drift, between(ahead, worldly(f, rig.forward())));
            }
            const Vec here = unit(rig.camera.world());
            check(rig.camera.height() < 1000 && dot(worldly(f, rig.up()), here) > 0, "a camera that came down stands upright");
            lean = std::max(lean, std::abs(std::asin(dot(worldly(f, rig.camera.right()), here))));
        }
    printf("After 30 seconds of descent the horizon leans by up to %.2g degrees. It turned by up to %.2f degrees in a frame, and the direction by %.2g\n", lean / degree, jerk / degree, drift / degree);
    check(lean < 1e-4, "the horizon is level near the ground");
    check(jerk < 1 * degree && drift < 1e-5, "it levels itself gently, around the direction of the view");

    // A camera of the scene file, with a target close by and one far ahead in the
    // same direction. The first looks almost at the center of the ball from
    // 22,000 km, where there is no horizon to be level with, and the next ones
    // stand near the ground, far from the start and close to it.
    {
        const auto start = LandFrame::above(Planet::start);
        const auto from = [&](const Vec& eye, const Vec& look, double ahead) {
            const Vec way = unit(look);
            double target[3], d[3]; // as the file has it, and as RayRenderer::applyCamera takes it
            for (int k = 0; k < 3; ++k) target[k] = std::round((eye[k] + ahead * way[k]) * 1000) / 1000, d[k] = eye[k] - target[k];
            RayCamera camera;
            camera.circle(QVector3D(float(target[0]), float(target[1]), float(target[2])), float(std::hypot(d[0], d[1], d[2])), float(std::atan2(d[0], d[2])), float(std::atan2(d[1], std::hypot(d[0], d[2]))));
            camera.onPlanet(start, start, &eye);
            return camera;
        };
        const auto apart = [&](const Vec& eye, const Vec& look, const char* what) {
            const auto near = from(eye, look, 6.4), far = from(eye, look, 4e6);
            const double turned = between(near.worldForward(), far.worldForward()) / degree, rolled = between(near.worldUp(), far.worldUp()) / degree;
            // The place comes from the file, however far away the target is.
            for (const double ahead : {6.4, 4e6, 3.8e8, 6e11}) {
                Vec there = start.at;
                for (int k = 0; k < 3; ++k) there = sum(there, eye[size_t(k)], start.axis[k]);
                const Vec off = sum(from(eye, look, ahead).world(), -1, there);
                check(dot(off, off) < 1e-6, "the distance of the target does not move the camera");
            }
            printf("%s: a target far ahead turns the view by %.3f degrees and the top of the picture by %.3f\n", what, turned, rolled);
            check(turned < .1 && rolled < .1, "the distance of the target does not turn the view");
            return near;
        };
        const auto out = apart({11.23e6, 3.84e6, 13.27e6}, {-.5571, -.5065, -.6583}, "From 22,000 km");
        check(std::abs(out.right().y()) < 1e-3f, "where there is no horizon the y of the scene is up");
        const auto coast = apart({-809065.24, -225594.89, -1472798.11}, {.518, -.1165, -.8468}, "At a coast");
        check(std::abs(dot(coast.worldUp(), cross(unit(coast.world()), coast.worldForward()))) < 1e-4, "near the ground the horizon is level");
        apart({0, 900, 0}, {.001, -1, .0005}, "Straight down at the start");
        // Every other view is level, however steep and wherever it stands, and a
        // small turn of the target does not spin it.
        const auto lean = [](const RayCamera& c) {
            const Vec look = c.worldForward();
            return between(cross(look, c.worldUp()), cross(look, unit(c.world())));
        };
        const auto orbit = from({-2011458.15, 4738855.78, 1350844.81}, {242.66, -878.77, -408.8}, 1000); // of scenes/planet/continents.scene
        printf("The viewpoint orbit leans by %.2g degrees\n", lean(orbit) / degree);
        check(lean(orbit) < .01 * degree, "the viewpoint far out is level");
        double most = 0, spun = 0;
        for (const double height : {500., 3e5, 5e6})
            for (const Vec& over : places())
                for (const double down : {75., 80., 85., 88.})
                    for (int turn = 0; turn < 12; ++turn) {
                        const auto here = LandFrame::above(over);
                        const Vec at = narrowed(start.toScene(sum(here.at, height, here.axis[1])));
                        RayCamera pair[2];
                        for (int k : {0, 1}) pair[k] = from(at, narrowed(start.fromScene(here, narrow(levelledIn(turn * M_PI / 6 + .1 + k * .002, down * degree)))), 1000);
                        most = std::max(most, lean(pair[0])), spun = std::max(spun, between(pair[0].worldUp(), pair[1].worldUp()));
                    }
        printf("Steep views all over the ball lean by up to %.2g degrees, and .11 degrees more to the side turn them by up to %.2g\n", most / degree, spun / degree);
        check(most < .5 * degree && spun < 2 * degree, "steep views are level, and do not spin");
    }

    // A camera that rests keeps every bit, also when the scene follows it.
    {
        const auto f = LandFrame::above(Planet::start);
        const auto view = levelled(f.axis[1], .4, .2);
        RayCamera camera;
        camera.stand(f, sum(f.at, 3e5, f.axis[1]), view.forward, sum(view.right, .4, f.axis[1]));
        const auto before = camera;
        camera.follow(LandFrame::above(sum(f.at, 3e4, f.axis[0])));
        check(camera.stands(before) && camera != before, "nothing but the numbers in the scene changes");
        camera.follow(f);
        check(camera == before, "and those come back");
        // The other ways to turn it keep what they turn around.
        const auto around = camera.target();
        camera.rotate(.3f, .1f), camera.zoom(2);
        check((camera.target() - around).length() < .1f && !camera.stands(before), "it circles and nears a point ahead"); // floats at 300 km
        const Vec at = camera.world();
        camera.turn(20), camera.nudge(1e-4f, 1e-4f), camera.look(.1f, 0);
        check(camera.world() == at, "and turns on the spot");
        // The same around something as far away as a giant from its moon.
        {
            RayCamera far = camera;
            far.setDistance(2e8f);
            const Vec middle = far.worldTarget(), from = far.world();
            const auto apart = [&] { const Vec w = sum(far.world(), -1, middle); return std::sqrt(dot(w, w)); };
            far.rotate(.7f, .3f);
            check(std::abs(apart() / 2e8 - 1) < 1e-6 && far.world() != from, "it circles what is far away");
            far.zoom(3, 6e7f);
            check(std::abs(apart() / (2e8 * std::exp(-.3)) - 1) < 1e-6, "the wheel nears it by a share of the way");
            far.zoom(300, 6e7f);
            check(std::abs(apart() / 6e7 - 1) < 1e-6, "and stops before it");
            far.zoom(-20, 6e7f);
            check(apart() > 4e8, "and goes away again");
            const Vec now = sum(far.worldTarget(), -1, middle);
            check(dot(now, now) < 1e4, "while its middle stays");
        }
        // Its own pixels: what the shaders get gives the axes it has here.
        const auto ahead = (camera.aim() - camera.position()).normalized(), side = QVector3D::crossProduct(ahead, camera.over()).normalized();
        check((ahead - camera.forward()).length() < 1e-4f && (side - camera.right()).length() < 1e-4f, "the shaders see the same axes");
    }
    // Rolled by hand: it stays so while the camera moves and turns, until it is
    // level again or righted. The roll itself keeps place and direction.
    for (const double height : {50., 3e5, 1e7}) {
        const auto f = LandFrame::above(Planet::start);
        const auto view = levelled(f.axis[1], .4, .2);
        RayCamera camera;
        camera.stand(f, sum(f.at, height, f.axis[1]), view.forward, view.right);
        const auto side = [&] {
            const auto r = camera.right();
            return sum(sum(sum({}, r.x(), f.axis[0]), r.y(), f.axis[1]), r.z(), f.axis[2]);
        };
        const auto leans = [&] { return std::asin(std::clamp(dot(side(), unit(camera.world())), -1., 1.)); };
        const auto ahead = camera.forward();
        const Vec at = camera.world();
        camera.roll(.5f);
        check(camera.world() == at && (camera.forward() - ahead).length() < 1e-6f, "a roll keeps the place and the direction");
        check(std::abs(leans() - .5 * std::cos(.2)) < .02, "to the left the right side goes up");
        const double before = leans();
        for (int i = 0; i < 100; ++i) camera.move(camera.forward() * .1f, .1);
        const bool space = height > RayCamera::freeAbove;
        check(std::abs(leans() - before) < 1e-3, "nothing levels it on the way");
        check(camera.rolled() == !space, "in space there is nothing to remember");
        camera.righten();
        for (int i = 0; i < 400; ++i) camera.move(camera.forward() * .1f, .1);
        check(space ? std::abs(leans() - before) < 1e-3 : height < RayCamera::levelBelow ? std::abs(leans()) < 1e-3 : std::abs(leans()) < before, "righted, the horizon levels itself");
        const double level = leans();
        camera.tilt(.2f);
        check(!camera.rolled() && std::abs(leans() - level) > .1, "a lean of the head is no roll");
        camera.tilt(-.2f);
        check(std::abs(leans() - level) < 1e-6, "and it goes back to where it was");
        camera.roll(.3f), camera.roll(-.3f);
        check(!camera.rolled(), "rolled back it is level again");
    }
#endif
    if (failures) return printf("%d failed\n", failures), 1;
    printf("Ray camera: all checks passed\n");
}
