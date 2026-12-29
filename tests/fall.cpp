// Things that fall on ground with a known answer, near the middle of the world
// and thousands of kilometers away from it.
#include "../src/apps/ray/body_groups.h"
#include "../src/apps/ray/fall.h"
#include "../src/apps/ray/workers.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>

using Vec = Solids::Vec;
using Kind = Fall::Kind;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failures, printf("FAILED: %s\n", what);
}
static double gap(const Vec& a, const Vec& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

// Ground that rises to the east, in pieces 32 m wide with triangles of 2 m, as
// land has them. `at` is a place on it. There may be a post in every piece.
struct Ramp : Solids {
    Vec at{};
    double rise = 0; // meters for each meter
    float post = 0;
    bool mixed = false; // a number for the surface of each triangle
    mutable bool late = false; // pieces are not made yet
    mutable double from = -1e9; // or only those from this x on
    mutable int made = 0;
    double height(double x) const { return at[1] + rise * (x - at[0]); }
    static constexpr double wide = 32;
    void near(const Vec& p, double reach, double, std::vector<Key>& out) const override {
        const auto cell = [&](double x, int k) { return int64_t(std::floor((x - at[size_t(k)]) / wide)) + (int64_t(1) << 30); };
        for (int64_t i = cell(p[0] - reach, 0); i <= cell(p[0] + reach, 0); ++i)
            for (int64_t j = cell(p[2] - reach, 2); j <= cell(p[2] + reach, 2); ++j) out.push_back(uint64_t(i) << 32 | uint64_t(j));
    }
    std::shared_ptr<const Piece> piece(Key key, bool wait, double) const override {
        if (late && !wait && at[0] + (double(key >> 32) - (1 << 30)) * wide >= from) return nullptr;
        ++made;
        auto p = std::make_shared<Piece>();
        const double x = at[0] + (double(key >> 32) - (1 << 30)) * wide, z = at[2] + (double(key & 0xffffffffu) - (1 << 30)) * wide;
        p->origin = {x, height(x), z};
        const auto corner = [&](int i, int j) { return std::array<float, 3>{2.f * float(i), float(rise * 2 * i), 2.f * float(j)}; };
        for (int j = 0; j < 16; ++j)
            for (int i = 0; i < 16; ++i)
                for (const auto& [a, b] : {std::pair{0, 0}, {1, 1}, {1, 0}, {0, 0}, {0, 1}, {1, 1}}) p->corners.push_back(corner(i + a, j + b));
        for (size_t i = 0; mixed && i < p->corners.size() / 3; ++i) p->surface.push_back(uint8_t(i % 4));
        if (post > 0) p->posts.push_back({{16, float(16 * rise) - .5f, 16}, {16, float(16 * rise) + 8, 16}, post});
        return p;
    }
    Vec gravity(const Vec&) const override { return {0, -9.81, 0}; }
};
// Nothing at all.
struct Space : Solids {
    void near(const Vec&, double, double, std::vector<Key>&) const override {}
    std::shared_ptr<const Piece> piece(Key, bool, double) const override { return nullptr; }
    Vec gravity(const Vec&) const override { return {}; }
};
static void run(Fall& f, double seconds) { for (int k = 0; k < int(std::lround(seconds * 60)); ++k) f.advance(1. / 60); }

int main() {
    {
        struct Weak : Ramp {
            Vec gravity(const Vec&) const override { return {0, -.1, 0}; }
        };
        auto level = std::make_shared<Weak>();
        level->at[1] = 24;
        Fall f(level);
        f.wait = true, f.bounce = 0;
        f.release({{.3, .3, .3}, 917}, {-5, 34, 0});
        run(f, 2);
        const auto b = f.body(0);
        printf("Weak gravity at %.3f s: y %.6f m, vy %.6f m/s, rests %d\n", b.age, b.at[1], b.velocity[1], b.rests);
        check(!b.rests && std::abs(b.at[1] - 33.8) < .005 && std::abs(b.velocity[1] + .2) < .005,
              "a released box keeps falling under weak gravity");
        run(f, 18);
        const auto end = f.body(0);
        printf("After release at %.3f s: y %.6f m, rests %d\n", end.age, end.at[1], end.rests);
        check(end.rests && std::abs(end.at[1] - 24.3) < .005, "it comes to rest on the ground");

        // Jolt can report a speculative contact within 2 cm of the ground.
        f.clear();
        f.drop(Kind::Box, {4, 24 + Fall::box + .019, 5});
        run(f, 2);
        check(!f.running() && std::abs(f.body(0).at[1] - 24.3) < .002, "a nearby floor cannot hold a box across a gap");

        f.clear();
        f.drop(Kind::Box, {4, 24 + Fall::box, 5});
        f.drop(Kind::Box, {4, 24 + 3 * Fall::box, 5});
        run(f, 2);
        check(!f.running() && std::abs(f.body(1).at[1] - 24.9) < .005, "a stack sleeps under weak gravity");
    }
    {
        Fall f(std::make_shared<Space>());
        f.drop(Kind::Box, {});
        run(f, 2);
        check(!f.running(), "a stationary box sleeps without gravity or support");
    }
    {
        struct Shallows : Ramp {
            std::optional<Fluid> fluid(const Vec&) const override {
                return Fluid{{0,.04,0}, {0,1,0}, 1000.};
            }
        };
        Fall hull(std::make_shared<Shallows>());
        hull.wait = true;
        hull.drop(Kind::Ball, {2,.45,3});
        run(hull, 8);
        const auto b = hull.body(0);
        check(b.rests && b.submerged && *b.submerged > 0 && *b.submerged < .1,
              "a partially immersed ball can rest on a shallow bottom");
    }
    {
        // No provider, terrain or gravity. Measure just the signed normal
        // drag impulse at a half-submerged sphere in one solver step.
        struct Surface : Space {
            double speed = 0.;
            std::optional<Fluid> fluid(const Vec&) const override {
                Fluid result{{}, {0,1,0}, 850.};
                result.wave = Wave{0.,{},.125,"test",0., Wave::Motion{speed,1.}};
                return result;
            }
        };
        const auto sample = [](double speed, double surface, double offset = 0.) {
            auto plane = std::make_shared<Surface>();
            plane->speed = surface;
            Fall hull(plane);
            hull.drop(Kind::Ball, {0,offset,0}, {2.,speed,0});
            hull.advance(1./120);
            const auto b = hull.body(0);
            const auto& d = hull.drag(0);
            if (std::abs(offset) > Fall::ball || !std::isfinite(surface)) {
                check(!d, "no moving-interface drag outside a valid surface cut");
                return 0.;
            }
            check(d && d->hullNormalMps == speed && d->surfaceNormalMps == surface,
                  "both normal velocities refer to the same physics step");
            if (!d) return 0.;
            const double rel = speed - surface, after = b.velocity[1] - surface;
            const double area = M_PI * Fall::ball * Fall::ball * .5;
            const double expected = -std::copysign(std::min(.25*850.*area*rel*rel/120,b.massKg*std::abs(rel)),rel);
            check(std::abs(d->area - area) < 1e-6 && std::abs(expected - d->impulse) < 1e-5 &&
                  std::abs(b.velocity[1] - speed - expected/b.massKg) < 1e-5,
                  "normal drag follows density, projected area, slip squared and elapsed seconds");
            check(std::abs(after) <= std::abs(rel) && after*rel >= 0 && b.velocity[0] == 2.,
                  "normal drag dissipates in the interface frame without lateral forcing or overshoot");
            return d->impulse;
        };
        const auto moving = sample(0.,2.);
        check(moving > 0 && moving == sample(7.,9.) && moving == -sample(0.,-2.),
              "a moving surface can accelerate a resting hull and a shared velocity shift cancels");
        check(sample(1.,1.) == 0., "matching velocities give zero impulse");
        sample(100.,0.);
        sample(0.,2.,1.);
        sample(0.,2.,-1.);
        sample(0.,NAN);
    }
    // The middle of the world, and places on a ball as big as the Earth.
    const Vec places[] = {{0, 0, 0}, {-803315, 4401634, 4535646}, {4900000, -1200000, -3900000}};
    double rolled[3]{}, bounced[3]{};
    for (int k = 0; k < 3; ++k) {
        auto ramp = std::make_shared<Ramp>();
        ramp->at = places[k];
        const auto on = [&](double x, double above) { return Vec{ramp->at[0] + x, ramp->height(ramp->at[0] + x) + above, ramp->at[2] + 7.3}; };

        // Down a slope of 1 in 5: a full ball turns 2/7 of what it gains into spin.
        ramp->rise = .2;
        const double turn = std::atan(.2), a = 9.81 * (std::sin(turn) - Fall::rolls * std::cos(turn)) / 1.4;
        {
            Fall f(ramp);
            f.wait = true;
            const auto start = on(5.7, Fall::ball / std::cos(turn) + .001);
            f.drop(Kind::Ball, start);
            run(f, .5);
            const auto from = f.body(0);
            const double speed = gap(from.velocity, {});
            run(f, 5);
            const auto now = f.body(0);
            rolled[k] = gap(now.at, from.at);
            const double wanted = speed * 5 + .5 * a * 25;
            if (!k) printf("A ball rolls %.2f m down in 5 s, and %.2f by calculation. Its speed is %.2f m/s, and %.2f\n", rolled[k], wanted, gap(now.velocity, {}), speed + 5 * a);
            check(std::abs(rolled[k] / wanted - 1) < .03, "a ball rolls down a slope as fast as it should");
            check(std::abs(now.at[1] - ramp->height(now.at[0]) - Fall::ball / std::cos(turn)) < .02, "and stays on it");
            check(std::abs(now.at[2] - from.at[2]) < .15, "and keeps its way over the edges of triangles");
            check(from.at[0] > ramp->at[0] && now.at[0] < ramp->at[0], "from one piece of ground to the next");
        }
        // On a slope, a box stays where its friction holds it.
        {
            Fall f(ramp);
            f.wait = true;
            const auto start = on(9.1, 2);
            f.drop(Kind::Box, start), f.drop(Kind::Teapot, on(13.1, 2));
            run(f, 8);
            for (int i = 0; i < 2; ++i) check(f.body(size_t(i)).rests, "a box and a teapot come to rest on a slope");
            check(!f.running() && !f.advance(1. / 60), "and then nothing is left to do");
            const double above = (f.body(0).at[1] - ramp->height(f.body(0).at[0])) * std::cos(turn);
            check(std::abs(above - Fall::box) < .012, "a box lies on its side and does not sink in");
        }
        // Flat ground: how high things bounce, and that they rest on it.
        ramp->rise = 0;
        {
            Fall f(ramp);
            f.wait = true, f.bounce = .7;
            f.drop(Kind::Ball, on(3.3, 5 + Fall::ball));
            double top = 0;
            bool hit = false;
            for (int i = 0; i < 180; ++i) {
                f.advance(1. / 60);
                const auto b = f.body(0);
                hit |= b.velocity[1] > .5;
                if (hit) top = std::max(top, b.at[1] - ramp->at[1] - Fall::ball);
            }
            bounced[k] = top;
            if (!k) printf("From 5 m it bounces to %.2f m, and %.2f by calculation\n", top, 5 * .49);
            check(std::abs(top - 5 * .49) < .12, "a ball bounces as high as the ground lets it");
            const auto t = f.touches();
            const double hard = 8 * 1.7 * std::sqrt(2 * 9.81 * 5);
            check(!t.empty() && t[0].body == 0 && t[0].other == Fall::ground && std::abs(t[0].hard / hard - 1) < .05, "and tells how hard it hit");
            check(!t.empty() && std::abs(t[0].at[0] - ramp->at[0] - 3.3) < .05 && std::abs(t[0].at[1] - ramp->at[1]) < .05, "and where");
            check(f.touches().empty(), "once");
            run(f, 20);
            const auto b = f.body(0);
            check(b.rests && std::abs(b.at[1] - ramp->at[1] - Fall::ball) < .004, "a ball rests on flat ground and does not sink in");
        }
        // Level ground made of triangles is as smooth as a plane.
        {
            Fall f(ramp);
            f.wait = true;
            f.drop(Kind::Ball, on(1.1, Fall::ball + .001), {7, 0, 3});
            f.drop(Kind::Box, on(-3.1, Fall::box + .001), {-3, 0, -1});
            double hop[2]{}, bend = 0;
            for (int i = 0; i < 90; ++i) {
                f.advance(1. / 60);
                for (size_t j = 0; j < 2; ++j) hop[j] = std::max(hop[j], f.body(j).at[1] - ramp->at[1] - (j ? Fall::box : Fall::ball));
                bend = std::max(bend, std::abs(f.body(0).at[2] - ramp->at[2] - 7.3 - (f.body(0).at[0] - ramp->at[0] - 1.1) * 3 / 7));
            }
            if (!k) printf("On level ground a ball rises by %.4f m at most and a box by %.4f m. The ball gets %.4f m off its line\n", hop[0], hop[1], bend);
            check(hop[0] < .002 && hop[1] < .02, "nothing hops over the edges between triangles");
            check(f.body(0).at[0] - ramp->at[0] > 8 && bend < .01, "a ball goes straight ahead");
        }
        // Against a trunk.
        ramp->post = .3f;
        {
            Fall f(ramp);
            f.wait = true;
            f.drop(Kind::Ball, {ramp->at[0] + 10, ramp->at[1] + Fall::ball, ramp->at[2] + 16}, {6, 0, 0});
            double far = 0, back = 0;
            for (int i = 0; i < 120; ++i) f.advance(1. / 60), far = std::max(far, f.body(0).at[0] - ramp->at[0]), back = std::min(back, f.body(0).velocity[0]);
            check(far < 16 - .3 - Fall::ball + .03 && far > 15 && back < -.5, "a ball comes back from a trunk");
        }
        // As fast as a stone from high up, onto thin triangles.
        ramp->post = 0;
        {
            Fall f(ramp);
            f.wait = true, f.bounce = 0;
            for (int i = 0; i < 3; ++i) f.drop(Kind(i), on(2.2 + 3 * i, 30), {0, -90, 0});
            run(f, 10);
            for (int i = 0; i < 3; ++i) check(f.body(size_t(i)).at[1] > ramp->at[1] + (i == 0 ? Fall::ball - .005 : i == 1 ? Fall::box - .005 : .1) && f.body(size_t(i)).at[1] < ramp->at[1] + 1, "nothing falls through the ground or stays in it");
        }
    }
    printf("Thousands of kilometers away it rolls %.4f and %.4f m further, and bounces %.4f and %.4f m higher\n", rolled[1] - rolled[0], rolled[2] - rolled[0], bounced[1] - bounced[0], bounced[2] - bounced[0]);
    for (int k = 1; k < 3; ++k) check(std::abs(rolled[k] - rolled[0]) < .02 && std::abs(bounced[k] - bounced[0]) < .01, "all of it is the same far from the middle of the world");

    // Ground that takes its time.
    auto flat = std::make_shared<Ramp>();
    {
        Fall f(flat);
        flat->late = true;
        f.drop(Kind::Ball, {1, 3, 1});
        run(f, 2);
        check(f.running() && f.body(0).at[1] == 3, "a body waits for its ground");
        flat->late = false;
        for (int i = 0; i < 480; ++i) f.advance(1. / 60), Workers::ground()->finish(); // threads make its shape
        check(std::abs(f.body(0).at[1] - Fall::ball) < .01, "and then falls on it");
    }
    // Ground that comes a little late, but in time, holds nobody up.
    {
        auto level = std::make_shared<Ramp>();
        level->late = true, level->from = 32;
        Fall f(level);
        f.drop(Kind::Ball, {20, Fall::ball + .001, 5}, {10, 0, 0}, {0, 0, -10 / Fall::ball});
        const auto on = [&](double seconds) { // with time for the threads
            double least = 1;
            for (int i = 0; i < int(seconds * 60); ++i) {
                const double x = f.body(0).at[0];
                Workers::ground()->finish();
                f.advance(1. / 60), least = std::min(least, f.body(0).at[0] - x);
            }
            return least;
        };
        on(.2);
        check(on(.75) > .15, "a body does not wait for ground that it does not reach yet");
        level->late = false;
        check(on(1) > .14 && f.body(0).at[0] > 38 && f.body(0).at[1] > Fall::ball - .01, "and rolls on over it");
        level->late = true, level->from = 64;
        on(6);
        check(f.running() && f.body(0).at[0] < 64 + Fall::ball && f.body(0).at[1] > Fall::ball - .01, "but it stops where there is none");
        const double speed = f.body(0).velocity[0];
        level->late = false;
        on(1);
        check(speed > 7 && f.body(0).at[0] > 69 && f.body(0).velocity[0] > speed - .6, "and goes on as fast as before when it comes");
    }
    // Bodies rest wherever they are, and one that flies far does not jump.
    {
        Fall f(flat);
        f.wait = true, f.bounce = 0;
        f.drop(Kind::Ball, {0, 1, 0}), f.drop(Kind::Ball, {5e6, 1, 0}), f.drop(Kind::Box, {1, 1, 0});
        run(f, 10);
        for (size_t i = 0; i < 3; ++i) check(f.body(i).rests, "bodies rest wherever they are");
        const size_t fast = f.drop(Kind::Ball, {0, 300, 0}, {400, 0, 0});
        double worst = 0;
        f.advance(1. / 60); // what is shown is a step behind
        Vec last = f.body(fast).at;
        for (int i = 0; i < 450; ++i) {
            f.advance(1. / 60);
            const auto b = f.body(fast);
            worst = std::max(worst, std::abs(gap(b.at, last) - gap(b.velocity, {}) / 60)), last = b.at;
        }
        check(last[0] > 2500 && worst < .02, "a body that flies far does not jump on its way");
    }
    // The first give way when there are too many, and a hundred cost little.
    {
        auto wavy = std::make_shared<Ramp>();
        wavy->rise = .1;
        Fall f(wavy);
        f.wait = true;
        for (int i = 0; i < 100; ++i) f.drop(Kind(i % 3), {3. * (i % 10), 8 + .3 * i, 3. * (i / 10)});
        run(f, 1);
        double sum = 0, most = 0;
        for (int i = 0; i < 300; ++i) {
            const auto from = std::chrono::steady_clock::now();
            f.advance(1. / 60);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
            sum += ms / 300, most = std::max(most, ms);
        }
        printf("100 bodies in motion take %.2f ms of a frame at 60 frames per second, %.2f at most\n", sum, most);
        for (int i = 0; i < 40; ++i) f.drop(Kind::Ball, {0, 50. + i, 0});
        check(f.count() == Fall::capacity, "there is room for so many");
        // The 129th body takes the place of the furthest one that rests out of view.
        f.clear();
        auto level = std::make_shared<Ramp>();
        Fall g(level);
        g.wait = true;
        for (size_t i = 0; i < Fall::capacity; ++i) g.drop(Kind::Box, {2. * double(i), Fall::box + .01, 1});
        run(g, 6);
        g.unseen = [](const Vec& at) { return at[0] > 199 ? -1 : at[0]; }; // body 100 and after are in view
        check(g.body(99).rests && g.drop(Kind::Ball, {300, 90, 9}) == 99, "a body at rest and out of view gives way");
        g.unseen = [](const Vec& at) { return at[0] > 199 && at[0] < 299 ? -1 : at[0]; }; // the ball that falls is the furthest now
        check(g.drop(Kind::Ball, {0, 91, 9}) == 98, "and then the next furthest, not one that falls");
        g.unseen = [](const Vec&) { return -1.; };
        check(g.drop(Kind::Ball, {0, 92, 9}) == 0 && g.drop(Kind::Ball, {0, 93, 9}) == 1, "with all in view, the oldest does");
        // What stood on the body that gives way falls. The case is from the review.
        Fall h(level);
        h.wait = true;
        for (size_t i = 0; i < Fall::capacity; ++i) h.drop(Kind::Box, i == 1 ? Vec{0, 3 * Fall::box + .02, 1} : Vec{2. * double(i), Fall::box + .01, 1});
        run(h, 6);
        check(h.body(1).rests && h.body(1).at[1] > .85, "a box rests on another one");
        h.unseen = [](const Vec& at) { return at[0] < 1 && at[1] < .5 ? 1. : -1.; };
        check(h.drop(Kind::Ball, {500, 9, 9}) == 0, "the lower one gives way");
        run(h, 4);
        check(std::abs(h.body(1).at[1] - Fall::box) < .01, "and the upper one falls to the ground");
        check(!f.count() && !f.running(), "and none are left after a sweep");
    }
    // Two balls meet, however far apart they start, also at the radius of a
    // planet. The case is by Omar: with simulations 1.4 km wide side by side,
    // the balls went through each other from 702 m on.
    for (const double far : {0., 6371000.})
        for (const double apart : {698., 702., 1400.}) {
            Fall f(std::make_shared<Space>());
            f.drop(Kind::Ball, {far, 0, far / 2}, {15, 0, 0}), f.drop(Kind::Ball, {far + apart, 0, far / 2}, {-15, 0, 0});
            run(f, apart / 30 + 2);
            const auto a = f.body(0), b = f.body(1);
            check(f.touches().size() == 1 && std::abs(a.velocity[0] + 15) < .01 && std::abs(b.velocity[0] - 15) < .01 && a.at[0] < b.at[0], "two balls meet and turn back");
        }
    // Ground comes in pieces of 32 m. Nothing hops where two of them meet.
    for (const double far : {0., 6371000.})
        for (const double speed : {1.5, 5., 15.})
            for (const double way : {0., .7, 1.5})
                for (const Kind kind : {Kind::Ball, Kind::Box}) {
                    auto level = std::make_shared<Ramp>();
                    level->at = {far, far ? 3000. : 0, far / 3};
                    Fall f(level);
                    f.wait = true;
                    const double low = kind == Kind::Ball ? Fall::ball : Fall::box, x = std::cos(way), z = std::sin(way);
                    f.drop(kind, {far + 32 - .4 * speed * x, level->at[1] + low + .0005, far / 3 + 32 - .4 * speed * z}, {speed * x, 0, speed * z},
                           kind == Kind::Ball ? Vec{speed * z / low, 0, -speed * x / low} : Vec{});
                    double hop = 0;
                    for (int i = 0; i < 60; ++i) f.advance(1. / 60), hop = std::max(hop, f.body(0).at[1] - level->at[1] - low);
                    check(hop < .01, "nothing hops from one piece of ground to the next");
                }
    // Nor does anything fall through where they meet, whichever way it lands.
    {
        auto ridge = std::make_shared<Ramp>();
        ridge->rise = .3;
        Fall f(ridge);
        f.wait = true;
        for (int i = 0; i < 126; ++i) f.drop(Kind(i % 3), {.02 * (i % 7) - .06, 1 + .7 * (i / 42), 1.5 * (i % 42) - 31}, {0, -.1 * i, 0}, {.3 * i, 5 - .1 * i, .2 * i});
        run(f, 12);
        int below = 0;
        for (size_t i = 0; i < f.count(); ++i) below += f.body(i).at[1] < ridge->height(f.body(i).at[0]);
        check(!below, "nothing falls through between two pieces of ground");
    }
    // Fast and many, so that some of them look for ground only every .25 s.
    {
        auto level = std::make_shared<Ramp>();
        Fall f(level);
        f.wait = true;
        for (int i = 0; i < 60; ++i) f.drop(Kind::Ball, {0, Fall::ball + .001, 1.5 * i}, {15. + 2 * i, 0, 0}, {0, 0, -(15. + 2 * i) / Fall::ball});
        double low = 1, high = 0;
        for (int i = 0; i < 180; ++i) {
            f.advance(1. / 60);
            for (size_t k = 0; k < f.count(); ++k) low = std::min(low, f.body(k).at[1]), high = std::max(high, f.body(k).at[1]);
        }
        check(low > Fall::ball - .01, "fast balls have their ground in time");
        check(high < Fall::ball + .5, "and stay close to it");
    }
    // A picture may come between two steps, and shows bodies between them.
    {
        Fall f(std::make_shared<Space>());
        f.drop(Kind::Ball, {0, 0, 0}, {6, 0, 0});
        f.advance(1. / 60);
        double worst = 0, last = 0;
        for (int i = 0; i < 150; ++i) {
            f.advance(1. / 75);
            const double at = f.body(0).at[0];
            if (i > 1) worst = std::max(worst, std::abs(at - last - 6. / 75));
            last = at;
        }
        check(worst < 1e-3, "a body moves evenly at 75 pictures a second");
    }
    // A body lands in the same place when the first one is on the other side of
    // the planet.
    {
        Vec landed[2];
        for (int k = 0; k < 2; ++k) {
            auto slope = std::make_shared<Ramp>();
            slope->at = {6371000, 3000, 2000000}, slope->rise = .1;
            Fall f(slope);
            f.wait = true;
            if (k) f.drop(Kind::Box, {-6371000, 3000, -2000000});
            const size_t n = f.drop(Kind::Ball, {6371005.3, 3004, 2000007.1}, {1, 0, 2});
            run(f, 5);
            landed[k] = f.body(n).at;
        }
        check(gap(landed[0], landed[1]) < 1e-3, "a body lands in the same place wherever the first one is");
        // Floats are half a meter apart here.
        check(landed[0][0] != double(float(landed[0][0])) && landed[0][2] != double(float(landed[0][2])), "and its place is not rounded to floats");
    }
    // Threads and numbers for surfaces do not change the result.
    {
        Vec first[3]{};
        for (int k = 0; k < 3; ++k) {
            auto ground = std::make_shared<Ramp>();
            ground->rise = .1, ground->mixed = k == 2;
            Fall f(ground);
            f.wait = true, f.threads = k == 1 ? 4 : 1;
            for (int i = 0; i < 60; ++i) f.drop(Kind(i % 3), {.7 * (i % 8), 2 + .3 * i, .7 * (i / 8)});
            run(f, 4);
            Vec sum{};
            for (size_t i = 0; i < f.count(); ++i)
                for (size_t c = 0; c < 3; ++c) sum[c] += f.body(i).at[c] * double(i + 1);
            first[k] = sum;
        }
        check(first[0] == first[1], "four threads give the same as one, to the bit");
        // Contacts of a mixed ground stay apart, so a pile may settle a little otherwise.
        check(gap(first[0], first[2]) / (60 * 61 / 2) < 2, "ground with numbers for its surfaces is as solid");
    }
    // Fast down a steep slope, where a ball turns 12 times a second.
    {
        auto steep = std::make_shared<Ramp>();
        steep->rise = .4;
        Fall f(steep);
        f.wait = true;
        const double turn = std::atan(.4), wanted = 9 * 9.81 * (std::sin(turn) - Fall::rolls * std::cos(turn)) / 1.4;
        f.drop(Kind::Ball, {5.7, steep->height(5.7) + Fall::ball / std::cos(turn) + .001, 7.3});
        run(f, 9);
        printf("Down a steep slope a ball has %.2f m/s after 9 s, and %.2f by calculation\n", gap(f.body(0).velocity, {}), wanted);
        check(std::abs(gap(f.body(0).velocity, {}) / wanted - 1) < .01, "a ball rolls as fast as it should down a steep slope");
    }
    // A pile that leans on a gentle slope comes to rest, balls and all.
    {
        auto gentle = std::make_shared<Ramp>();
        gentle->rise = .02;
        Fall f(gentle);
        f.wait = true;
        for (int i = 0; i < 60; ++i) f.drop(Kind(i % 3), {.9 * (i % 8), 2 + .02 * i, .9 * (i / 8)});
        run(f, 25);
        int awake = 0;
        for (size_t i = 0; i < f.count(); ++i) awake += !f.body(i).rests;
        printf("%d of 60 bodies still move after 25 s\n", awake);
        check(awake == 0, "a pile comes to rest");
    }
    // Lamps have a limit of their own, and the oldest one goes.
    {
        auto flat = std::make_shared<Ramp>();
        flat->rise = 0;
        Fall f(flat);
        f.wait = true;
        f.drop(Kind::Ball, {0, 5, 0});
        bool tells = true;
        for (size_t i = 0; i < Fall::mostLamps + 3; ++i) {
            tells &= f.full(Kind::Lamp) == (i >= Fall::mostLamps) && !f.full(Kind::Ball);
            f.drop(Kind::Lamp, {2. + double(i), 5, 0});
        }
        check(tells, "a lamp gives way from the 17th on, and other bodies do not yet");
        size_t lamps = 0, first = 0;
        for (size_t i = 0; i < f.count(); ++i) lamps += f.body(i).kind == Kind::Lamp, first += f.body(i).at[0] < 5;
        check(lamps == Fall::mostLamps && f.count() == lamps + 1 && first == 1, "of too many lamps the oldest go, and nothing else");
        run(f, 8);
        bool rest = true;
        for (size_t i = 0; i < f.count(); ++i)
            if (const auto b = f.body(i); b.kind == Kind::Lamp) rest &= b.rests && std::abs(b.at[1] - flat->height(b.at[0]) - Fall::lamp) < .006;
        check(rest, "lamps come to rest on the ground");
    }
    // What the shaders look through.
    {
        const auto fits = [](const BodyGroups& g, const std::vector<std::array<float, 3>>& at, float radius) {
            std::vector<int> seen(at.size());
            for (uint32_t k = 0, i = 0; k < g.groups; ++k)
                for (; i < g.end[k]; ++i) {
                    const auto& p = at[g.order[i]];
                    ++seen[g.order[i]];
                    if (std::hypot(p[0] - g.ball[k][0], p[1] - g.ball[k][1], p[2] - g.ball[k][2]) + radius > g.ball[k][3] + 1e-3f) return false;
                }
            return std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; });
        };
        const auto widest = [](const BodyGroups& g) { return (*std::max_element(g.ball, g.ball + g.groups, [](const auto& a, const auto& b) { return a[3] < b[3]; }))[3]; };
        std::vector<std::array<float, 3>> heaps, spread, many;
        for (int i = 0; i < 80; ++i) heaps.push_back({(i % 2 ? 1000.f : 0.f) + .6f * float(i % 5), .6f * float(i / 20), .6f * float(i % 4)});
        const BodyGroups two(heaps, 5, .5f), none;
        check(two.groups == 2 && two.first == 5 && two.count == 80 && two.end[0] == 40 && fits(two, heaps, .5f) && widest(two) < 5, "two heaps far apart are two small groups");
        BodyGroups one({{2, 3, 4}}, 0, .5f), pair({{2, 3, 4}, {2, 4, 4}}, 0, .5f);
        pair.support({0,1,0}, .1f, .02);
        one.support({0,1,0}, .6f, .02);
        one.support({0,1,0}, .1f, -.6);
        one.support({0,1,0}, NAN, .02);
        one.support({0,.8f,.6f}, .1f, .02);
        check(one.contact[1] == 0 && pair.contact[1] == 0, "one nearby hull needs a bounded, gentle support plane");
        one.support({0,1,0}, -.1f, -.02);
        check(one.contact[1] == 1 && one.contact[3] == -.1f, "the signed distance to water survives the upload");
        // One body on its way from the first heap to the other.
        for (const float x : {5.f, 12.f, 500.f, 990.f})
            for (const bool early : {false, true}) {
                auto at = heaps;
                at.insert(early ? at.begin() : at.end(), {x, 0, 0});
                const BodyGroups g(at, 5, .5f);
                check(g.groups <= 3 && fits(g, at, .5f) && widest(g) < 5, "a body between two heaps does not join them");
            }
        // Seven balls left on a walk, and then the two heaps. Found by the review.
        std::vector<std::array<float, 3>> walk;
        for (int i = 0; i < 7; ++i) walk.push_back({60.f * float(i), 0, 200});
        walk.insert(walk.end(), heaps.begin(), heaps.end());
        const BodyGroups after(walk, 5, .5f);
        for (uint32_t k = 0, i = 0; k < after.groups; i = after.end[k++]) check(after.end[k] - i <= 40 && (after.end[k] - i < 40 || after.ball[k][3] < 5), "each heap keeps a small group of its own");
        check(after.groups == BodyGroups::most && fits(after, walk, .5f) && widest(after) < 40, "and of the balls neighbors share one");
        // Twelve heaps in a row, 100 m apart. Four pairs have to share a group.
        for (int i = 0; i < 128; ++i) many.push_back({100.f * float(i % 12) + .6f * float(i % 5), 0, .6f * float(i % 4)});
        const BodyGroups row(many, 5, .5f);
        check(row.groups <= BodyGroups::most && fits(row, many, .5f) && widest(row) < 60, "of more than eight heaps neighbors share a group");
        for (int i = 0; i < 128; ++i) spread.push_back({37.f * float(i % 12), 0, 41.f * float(i / 12)});
        const BodyGroups far(spread, 5, .5f);
        const auto began = std::chrono::steady_clock::now();
        for (int i = 0; i < 1000; ++i) check(BodyGroups(spread, uint32_t(i), .5f).groups == far.groups, "the same bodies give the same groups");
        const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        printf("Twelve heaps 100 m apart: %u groups, the widest ball %.0f m. 128 bodies over 407 by 410 m: %u groups, %.0f m, in %.0f us\n", row.groups, widest(row), far.groups, widest(far), took);
        check(fits(far, spread, .5f) && widest(far) < 260, "bodies all over the place share groups with their neighbors");
        const std::vector<std::array<float, 3>> lost(20, {NAN, NAN, NAN});
        check(fits(BodyGroups(lost, 5, .5f), lost, .5f), "places that are not numbers stay within the groups, too");
        check(none.groups == 0, "without bodies there is no group");
    }
    if (failures) return printf("%d failed\n", failures), 1;
    printf("fall ok\n");
}
