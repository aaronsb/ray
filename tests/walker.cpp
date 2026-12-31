#include "../src/apps/ray/gait.h"
#include "../src/apps/ray/pointer_hold.h"
#include "../src/apps/ray/walker.h"
#include "scene/scene_loader.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <unistd.h>

using namespace parametric;

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            fprintf(stderr, "Failed at line %d (eye height %g): %s\n", __LINE__, h, #expr);                  \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

namespace {
constexpr float quarter = float(M_PI) / 2;
bool near(float a, float b, float tolerance) { return std::abs(a - b) < tolerance; }

// Hold the keys for some time at 60 frames per second. Return the highest eye.
float hold(Walker& w, double seconds, const Walker::Input& in, float azimuth = 0, float elevation = 0) {
    float top = -1e9f;
    for (int i = 0; i < int(std::lround(seconds * 60)); ++i) {
        w.step(1. / 60, in, azimuth, elevation);
        top = std::max(top, w.eye().y);
    }
    return top;
}

// All distances below are for a person whose eyes are at 1.6. `h / 1.6` turns
// them into the scene's units, so each check runs at several scales.
int walk(float h) {
    const float u = h / 1.6f;
    CSGScene scene;
    // Azimuth 0 looks toward -Z.
    scene.addBoxShape(0, 1 * u, -4 * u, 3 * u, 1 * u, .1f * u, 0);        // a wall across the way
    for (int i = 0; i < 4; ++i)                                           // four stairs toward +X
        scene.addBoxShape((3 + .4f * i + 5) * u, (.1f + .2f * i) * u, 0, 5 * u, .1f * u, 1 * u, 0);
    scene.addBoxShape(-4 * u, .5f * u, 0, .5f * u, .5f * u, 2 * u, 0);    // too tall to step on
    const uint32_t lamp = scene.addSphereShape(0, 1 * u, 2 * u, .5f * u, 1);
    Walker w(h);
    w.setShapes(scene, [&](uint32_t root) { return root != lamp; });
    w.setFloor(0);

    // Falling onto the floor
    w.start({0, 3 * u, 0});
    CHECK(!w.floating());
    hold(w, .25, {});
    CHECK(!w.grounded() && w.eye().y < 2.95f * u && w.eye().y > 2 * u);
    hold(w, 1.5, {});
    CHECK(w.grounded() && near(w.eye().y, h, .05f * u));
    CHECK(w.support().source == Walker::Support::Safety && near(w.support().clearance, h, .05f * u));
    const Vec3 rest = w.eye();
    CHECK(!w.step(1. / 60, {}, 0, 0));
    CHECK(near(w.eye().x, rest.x, 1e-3f * u) && near(w.eye().z, rest.z, 1e-3f * u));

    // Starting lower than the eyes stands the walker up instead of sinking in.
    w.start({0, .4f * u, 0});
    hold(w, 1, {});
    CHECK(w.grounded() && near(w.eye().y, h, .05f * u));

    // Walking speed, and no head bob
    const float before = w.eye().z;
    hold(w, 1, {1});
    CHECK(near(before - w.eye().z, 2.2f * u, .15f * u) && near(w.eye().y, h, .05f * u));
    // The wall stops the body, which is a quarter unit wide on each side.
    hold(w, 3, {1});
    CHECK(near(w.eye().z, (-3.9f + .25f) * u, .08f * u));
    // Running into it does not help either.
    hold(w, 2, {1, 0, 0, true});
    CHECK(w.eye().z > -3.75f * u);
    // At an angle the walker slides along the wall.
    const float along = w.eye().x;
    hold(w, .5, {1}, -.7f);
    CHECK(w.eye().x > along + .4f * u && w.eye().z > -3.75f * u);

    // Nobody bumps into a lamp.
    w.start({0, h, 0});
    hold(w, 2, {-1});
    CHECK(w.eye().z > 3.5f * u);

    // Up the stairs, and down again
    w.start({1 * u, h, 0});
    hold(w, 2.2, {1}, -quarter);
    CHECK(w.eye().x > 4.6f * u && w.grounded() && near(w.eye().y, h + .8f * u, .05f * u));
    hold(w, 3, {-1}, -quarter);
    CHECK(w.eye().x < 2 * u && w.grounded() && near(w.eye().y, h, .05f * u));

    // The block to the left is too tall to step on. A jump does not reach it either.
    w.start({-2 * u, h, 0});
    hold(w, 2, {1}, quarter);
    CHECK(near(w.eye().x, -3.25f * u, .08f * u) && near(w.eye().y, h, .05f * u));
    CHECK(hold(w, 3, {1, 0, 0, false, true}, quarter) > h + .4f * u);
    hold(w, 1, {}, quarter);
    CHECK(near(w.eye().x, -3.25f * u, .08f * u) && near(w.eye().y, h, .05f * u));

    // A tap that ends before the next step, however short that step is
    w.start({0, h, 0});
    hold(w, .5, {});
    w.jump();
    CHECK(w.step(1e-4, {}, 0, 0));
    CHECK(near(hold(w, .6, {}), h + .55f * u, .12f * u));
    hold(w, 1, {});
    CHECK(hold(w, 1, {}) < h + .05f * u); // one tap, one jump

    // One jump from standing
    w.start({0, h, 0});
    hold(w, .5, {});
    CHECK(near(hold(w, .1, {0, 0, 0, false, true}), h + .28f * u, .2f * u));
    const float top = hold(w, .6, {});
    CHECK(near(top, h + .55f * u, .12f * u));
    hold(w, .8, {});
    CHECK(w.grounded() && near(w.eye().y, h, .05f * u));

    // Shapes that a track moves carry their collision with them.
    CSGScene moved;
    for (const auto& p : scene.primitives()) {
        switch (CSGPrimType(p.type)) {
        case CSGPrimType::Sphere: moved.addSphereShape(p.x, p.y, p.z, p.param0, 1); break;
        default: moved.addBoxShape(p.x, p.y, p.z - (p.z < -1 * u ? 2 * u : 0), p.param0, p.param1, p.param2, 0);
        }
    }
    w.setShapes(moved, [](uint32_t) { return true; });
    w.start({0, h, 0});
    hold(w, 4, {1});
    CHECK(near(w.eye().z, (-5.9f + .25f) * u, .08f * u));
    return 0;
}

// A mesh ledge over nothing: walk on it, then step off and float.
int ledge(float h) {
    const float u = h / 1.6f;
    std::vector<GPUVertex> v(4);
    const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int i = 0; i < 4; ++i) {
        v[i].px = corners[i][0];
        v[i].py = 0;
        v[i].pz = corners[i][1];
    }
    std::vector<GPUTriangle> t(2);
    t[0].v0 = 0, t[0].v1 = 1, t[0].v2 = 2;
    t[1].v0 = 0, t[1].v1 = 2, t[1].v2 = 3;
    Walker w(h);
    const auto mesh = w.addMesh(v.data(), t.data(), t.size());
    Transform place;
    place.scale = 2 * u;
    place.py = 5 * u;
    const auto ledge = w.addInstance(mesh, place);
    w.start({0, 7 * u, 0});
    hold(w, 1, {});
    CHECK(w.grounded() && !w.floating() && near(w.eye().y, 5 * u + h, .05f * u));
    // A thin floor must also lift a walker who starts too low.
    w.start({0, 5.3f * u, 0});
    hold(w, 1, {});
    CHECK(w.grounded() && near(w.eye().y, 5 * u + h, .05f * u));
    hold(w, 2, {1});
    CHECK(w.floating() && w.eye().z < -2 * u);
    const float y = w.eye().y;
    hold(w, 1, {});
    CHECK(near(w.eye().y, y, .02f * u));
    // Floating follows the view direction. Looking down means a positive elevation.
    hold(w, 1, {-1}, 0, .5f);
    CHECK(w.eye().y > y + .8f * u);
    place.px = 20 * u;
    w.moveInstance(ledge, place);
    w.start({0, 7 * u, 0});
    CHECK(w.floating());
    w.start({20 * u, 7 * u, 0});
    CHECK(!w.floating());
    return 0;
}

// A flight step longer than the width of a column must hit the near face.
// This wall is 10 km wide and 100 km tall, outside the local 100 km zone.
int distantWall() {
    const float h = 1.6f;
    Walker w(h);
    GPUVertex v[4]{};
    for (int i = 0; i < 4; ++i) {
        v[i].px = i & 1 ? 5000 : -5000;
        v[i].py = i & 2 ? 50000 : -50000;
    }
    const GPUTriangle t[]{{0, 1, 2, 0}, {1, 3, 2, 0}};
    Transform place;
    place.py = 50000;
    place.pz = -150000;
    const auto wall = w.addInstance(w.addMesh(v, t, 2), place);
    w.fly(true);
    w.clear = true;
    w.haste = 100000;
    w.start({1100, 51000, -143000});
    w.step(.1, {1}, 0, 0);
    CHECK(w.went().z > -7000 && w.went().z < -6999);
    w.step(.1, {1}, 0, 0);
    CHECK(std::abs(w.went().z) < .1f);
    w.step(.1, {-1}, 0, 0);
    CHECK(near(w.went().z, 22000, .01f));
    // An empty flight ignores the safety plane and preserves sub-float steps.
    place.px = 30000;
    w.moveInstance(wall, place);
    w.setFloor(51000);
    w.shift({1100, 51000, -143000});
    w.step(.1, {1}, 0, 0);
    CHECK(near(w.went().z, -22000, .01f));
    w.haste = 1;
    w.shift({0, 0, 6e11f});
    w.step(.01, {1}, 0, 0);
    CHECK(near(w.went().z, -.022f, 1e-6f));
    // Keep pushing diagonally into the roof after a change of frame.
    for (auto& pt : v) {
        pt.pz = pt.py * .1f;
        pt.py = 50000;
    }
    place.px = place.pz = 0;
    w.addInstance(w.addMesh(v, t, 2), place);
    w.setFloor(0);
    w.start({0, 111000, 0});
    w.haste = 10000;
    for (int i = 0; i < 90; ++i) {
        w.step(1. / 60, {1, 0, 0, true}, 0, 1.55334f);
        CHECK(w.eye().y >= 100000);
    }
    CHECK(near(w.eye().y, 100000 + h, .1f));
    return 0;
}

// Flight over a floor, faster with haste, that ends on the feet.
int flight(float h) {
    const float u = h / 1.6f;
    Walker w(h);
    w.setFloor(0);
    w.fly(true);
    w.start({0, 40 * u, 0});
    hold(w, 1, {});
    CHECK(w.floating() && near(w.eye().y, 40 * u, .02f * u));
    hold(w, 1, {1});
    const float slow = -w.eye().z;
    w.haste = 5;
    hold(w, 1, {1});
    CHECK(slow > u && near(-w.eye().z - slow, 5 * slow, .1f * slow));
    // With nothing near, the same flight tells its steps, also where a float could not add them up.
    w.clear = true;
    double far = 0;
    w.shift({6e11f * u, 6e11f * u, 0});
    const Walker::Ways ways{{0, 0, -1}, {0, 0, -1}, {1, 0, 0}, {0, 1, 0}};
    for (int i = 0; i < 60; ++i) w.step(1. / 60, {1}, ways), far -= w.went().z;
    CHECK(near(far, 5 * slow, .1f * slow));
    w.clear = false;
    // Another name for the same place, and it goes on from there.
    w.shift({1000 * u, 60 * u, 7 * u});
    CHECK(near(w.eye().x, 1000 * u, .01f * u) && near(w.eye().y, 60 * u, .01f * u) && near(w.eye().z, 7 * u, .01f * u));
    hold(w, 1, {});
    CHECK(near(w.eye().y, 60 * u, .02f * u));
    w.fly(false);
    hold(w, 8, {});
    CHECK(w.grounded() && !w.floating() && near(w.eye().y, h, .05f * u));
    return 0;
}

// A track that changes the size of a shape. Its collision follows, and the
// old sizes are given back.
int resize() {
    const float h = 1.6f;
    auto size = [](float major) {
        CSGScene s;
        s.addTorusShape(0, 1, 0, major, .5f, 0);
        return s;
    };
    auto resident = [] {
        long total = 0, pages = 0;
        std::ifstream("/proc/self/statm") >> total >> pages;
        return pages * sysconf(_SC_PAGESIZE) / 1e6;
    };
    Walker w(h);
    w.setFloor(0);
    auto solid = [](uint32_t) { return true; };
    w.setShapes(size(2), solid);
    for (float major : {2.f, 4.f}) {
        w.setShapes(size(major), solid);
        w.start({0, h, 10});
        hold(w, 6, {1});
        CHECK(near(w.eye().z, major + .5f + .25f, .1f));
    }
    const double before = resident();
    for (int i = 0; i < 1000; ++i) w.setShapes(size(2 + .001f * (i % 100)), solid);
    CHECK(resident() - before < 20);
    return 0;
}

int pointer() {
    const float h = 0;
    using Point = PointerHold::Point;
    const Point center{400, 300};
    auto still = [](Point p) { return std::abs(p.x) < 1e-3f && std::abs(p.y) < 1e-3f; };
    PointerHold hold;
    // Events from before the cursor moves count as motion, the move itself does not.
    CHECK(hold.enter({700, 500}, center));
    CHECK(near(hold.move({705, 500}, center).x, 5, 1e-3f) && !hold.stray(center, 150));
    CHECK(near(hold.move({712, 500}, center).x, 7, 1e-3f) && !hold.stray(center, 150));
    CHECK(still(hold.move({400, 300}, center)));
    CHECK(near(hold.move({390, 300}, center).x, -10, 1e-3f) && !hold.stray(center, 150));
    CHECK(near(hold.move({600, 300}, center).x, 210, 1e-3f) && hold.stray(center, 150));
    CHECK(near(hold.move({602, 300}, center).x, 2, 1e-3f));
    CHECK(near(hold.move({403, 300}, center).x, 3, 1e-3f)); // moved, and pushed on since
    // Starting beside the center needs no move, and so no event is mistaken for one.
    CHECK(!hold.enter({420, 310}, center));
    CHECK(near(hold.move({405, 305}, center).x, -15, 1e-3f));
    // A desktop that never moves the cursor. Give up, but not over a few late events.
    PointerHold refused;
    CHECK(refused.enter({700, 500}, center));
    int events = 0;
    for (; events < 1000 && refused.usable(); ++events) {
        CHECK(near(refused.move({700.f + events % 2, 500}, center).x, events ? (events % 2 ? 1 : -1) : 0, 1e-3f));
        refused.stray(center, 150);
    }
    CHECK(events > 60 && events < 300);
    CHECK(!refused.stray(center, 150));
    CHECK(refused.enter({700, 500}, center) && refused.usable());
    return 0;
}

// A piece of land: level for 8 m to the west of 0, then a cliff 6 m high, and
// level again. A trunk stands at the foot of it.
int land(float h) {
    const float u = h / 1.6f;
    Solids::Piece piece;
    const auto face = [&](float x0, float y0, float x1, float y1) {
        const std::array<float, 3> a{x0 * u, y0 * u, -8 * u}, b{x1 * u, y1 * u, -8 * u}, c{x0 * u, y0 * u, 8 * u}, d{x1 * u, y1 * u, 8 * u};
        for (const auto& p : {a, d, b, a, c, d}) piece.corners.push_back(p);
    };
    face(-8, 6, 0, 6), face(0, 6, .5f, 0), face(.5f, 0, 20, 0);
    piece.posts.push_back({{8 * u, -1 * u, 0}, {8 * u, 5 * u, 0}, .3f * u});
    // Simulate a coarse survey above the fine valley floor. The backup
    // still protects a missing tile, and falls below it once ready.
    {
        Walker w(h);
        w.start({0, h, 0});
        CHECK(!w.grounded() && w.support().source == Walker::Support::None && w.support().clearance < 0);
        w.setFloor(3 * u);
        w.start({4 * u, 3 * u + h, 0});
        hold(w, .5, {});
        CHECK(w.grounded() && w.support().source == Walker::Support::Safety);
        w.addGround(7, piece, {});
        w.setFloor(3 * u, true);
        hold(w, 2, {});
        CHECK(w.grounded() && w.support().source == Walker::Support::Mesh);
        CHECK(near(w.eye().y, h, .03f * u) && near(w.support().clearance, h, .03f * u));
    }
    Walker w(h);
    w.addGround(7, piece, {});
    w.start({-3 * u, 6 * u + h, 0});
    hold(w, .5, {});
    CHECK(w.grounded() && !w.floating() && near(w.eye().y, 6 * u + h, .03f * u));
    // Toward +X over the edge: it falls, as fast as anything does, and lands.
    const float east = -float(M_PI) / 2;
    hold(w, 1.8, {1}, east);
    CHECK(!w.grounded() && w.eye().y < 6 * u + h - .05f * u);
    hold(w, 2, {});
    CHECK(w.grounded() && near(w.eye().y, h, .03f * u) && w.eye().x > .5f * u);
    // Up the cliff there is no way back, and through the trunk neither.
    const float foot = w.eye().x;
    hold(w, 2, {1}, -east);
    CHECK(near(w.eye().y, h, .6f * u) && w.eye().x > 0 && w.eye().x < foot);
    w.start({4 * u, h, 0});
    hold(w, 4, {1}, east);
    CHECK(near(w.eye().x, (8 - .3f - .25f) * u, .05f * u));
    // The scene moves, and the land with it. Nobody notices.
    parametric::Transform moved;
    moved.px = 30 * u, moved.py = -2 * u;
    const Vec3 before = w.eye();
    w.moveGround(7, moved), w.shift({before.x + 30 * u, before.y - 2 * u, before.z});
    hold(w, .5, {});
    CHECK(w.grounded() && near(w.eye().x, before.x + 30 * u, 1e-3f * u) && near(w.eye().y, before.y - 2 * u, .01f * u));
    w.moveGround(7, {}), w.shift(before);

    // Thrown up and along by 5 and 4 m/s: half a second up, a second in all.
    w.start({3 * u, h, 4 * u});
    hold(w, .2, {});
    w.push({4 * u, 5 * u, 0});
    const float top = hold(w, 1.2, {});
    CHECK(near(top, h + 25 / 19.6f * u, .06f * u));
    CHECK(near(w.eye().x, (3 + 4 * 10 / 9.8f) * u, .6f * u));
    hold(w, 2, {});
    CHECK(w.grounded() && !w.step(1. / 60, {}, 0, 0));
    // From 6 m onto ground that gives half of the speed back: up to 1.5 m, and
    // then to rest.
    w.bounce = .5f;
    w.start({4 * u, 6 * u + h, 4 * u});
    hold(w, 1.15, {});
    CHECK(near(hold(w, 1.2, {}), h + 1.5f * u, .1f * u));
    hold(w, 5, {});
    CHECK(w.grounded() && near(w.eye().y, h, .03f * u));
    // Without its land the walker floats.
    w.removeGround(7);
    hold(w, .1, {});
    CHECK(w.floating());
    return 0;
}

// A jump to another place on a land, whose ground is somewhere else.
int arrival() {
    const float h = 1.8f;
    Walker w(h);
    w.setFloor(0);
    w.start({0, 3, 0});
    hold(w, 3, {});
    CHECK(w.grounded());
    // From the ground to a high place, where nobody may fall
    CHECK(w.startAbove({0, 500, 0}, 120) && w.floating());
    hold(w, 3, {});
    CHECK(near(w.eye().y, 500, .05f));
    // On foot not far above the ground, and from a fall to another place
    CHECK(!w.startAbove({0, 149, 0}, 120) && !w.floating());
    hold(w, 1, {});
    CHECK(w.eye().y < 146);
    CHECK(!w.startAbove({0, 149, 0}, 120));
    hold(w, .1, {});
    CHECK(w.eye().y > 148.8f); // the speed of the fall before is gone
    hold(w, 6, {});
    CHECK(w.grounded() && near(w.eye().y, 120 + h, .1f));
    CHECK(w.startAbove({0, 500, 0}, 120));
    hold(w, 3, {});
    CHECK(near(w.eye().y, 500, .05f));
    return 0;
}

// The head beside the straight way: never far, never at once, and nothing at rest.
int gait() {
    const double h = 1.6;
    Gait g;
    CHECK(g.still());
    Gait::Pose last = g.step(1. / 60, {});
    CHECK(last.up == 0 && last.side == 0 && last.lean == 0 && g.still());
    double low = 0, wide = 0, most = 0;
    const auto run = [&](double seconds, const Gait::Way& way) {
        low = wide = most = 0;
        for (int k = 0; k < int(seconds * 60); ++k) {
            const auto p = g.step(1. / 60, way);
            low = std::min(low, p.up), wide = std::max(wide, std::abs(p.side));
            most = std::max({most, std::abs(p.up - last.up), std::abs(p.side - last.side), std::abs(p.lean - last.lean)});
            last = p;
        }
        return last;
    };
    run(5, {2.2, 0, 0, true, false});
    CHECK(low < -.015 && low > -.025 && wide > .008 && wide < .02 && most < .005); // walking: about two centimeters
    run(5, {5.5, 0, 0, true, false});
    CHECK(low < -.03 && low > -.045 && wide < .03 && most < .01);
    run(3, {0, 0, 0, true, false});
    CHECK(g.still() && last.up == 0 && last.side == 0 && last.lean == 0);
    CHECK(run(1, {0, 0, 1, true, false}).lean > .2 && last.side > .25 && most < .08); // around a corner, and back
    run(1.5, {0, 0, 0, true, false});
    CHECK(g.still() && last.lean == 0);
    CHECK(run(1, {0, 0, 1, false, true}).side == 0); // in flight there is no corner
    CHECK(run(2, {0, 1, 0, false, true}).lean > .08 && last.lean < .12);
    run(3, {0, 0, 0, false, true});
    g.land(1e6); // however fast somebody comes down
    run(2, {0, 0, 0, true, false});
    CHECK(low < -.05 && low > -.2 && g.still());
    return 0;
}

// With a weight the walker gets going and stops within some tenths of a second, and stands still after.
int weight() {
    const double h = 1.6;
    Walker heavy(1.6f), light(1.6f);
    for (auto* w : {&heavy, &light}) w->setFloor(0), w->start({0, 1.6f, 0}), hold(*w, .5, {});
    heavy.ease = .14f;
    const Walker::Input go{1};
    hold(heavy, .1, go), hold(light, .1, go);
    CHECK(-heavy.eye().z > .01f && -heavy.eye().z < -.6f * light.eye().z);
    hold(heavy, 1, go);
    const float at = heavy.eye().z;
    hold(heavy, 1.5, {});
    CHECK(at - heavy.eye().z > .15f && at - heavy.eye().z < .5f);
    CHECK(!heavy.step(1. / 60, {}, 0, 0));
    return 0;
}

int even(float h) {
    const float u = h / 1.6f;
    for (const bool flight : {false, true}) {
        double ends[2]{1e9, -1e9};
        for (const double rate : {240., 120., 100., 90., 75., 41.}) {
            Walker w(h);
            w.setFloor(0);
            w.fly(flight);
            w.start({0, h + (flight ? 40 * u : 0), 0});
            hold(w, 1, {});
            Walker::Input in;
            in.right = 1;
            // One picture is up to a tenth longer or shorter than the next.
            const auto picture = [&](int k) { return (1 + .1 * std::sin(k * 2.4)) / rate; };
            double least = 1e9, most = 0, time = 0;
            for (int k = 0; time < 2; ++k) {
                const float before = w.eye().x;
                w.step(picture(k), in, 0, 0);
                const double speed = (w.eye().x - before) / (2.2 * u * picture(k));
                // The first moments go into getting faster.
                if (time > 1) least = std::min(least, speed), most = std::max(most, speed);
                time += picture(k);
            }
            if (h == 1.6f) printf("%s at %3.0f pictures a second: %.1f to %.1f %% of the true speed\n", flight ? "In flight" : "On foot  ", rate, 100 * least, 100 * most);
            CHECK(least > .99 && most < 1.01);
            // It stops, and then keeps every bit.
            const float x = w.eye().x;
            for (int k = 0; k < int(rate); ++k) w.step(picture(k), {}, 0, 0);
            const Vec3 rest = w.eye();
            CHECK(rest.x >= x && rest.x < x + .5f * u);
            CHECK(!w.step(1 / rate, {}, 0, 0) && !w.step(.6 / rate, {}, 0, 0));
            CHECK(w.eye().x == rest.x && w.eye().y == rest.y && w.eye().z == rest.z);
        }
        // Where a second of keys leads does not depend on the pictures.
        for (const double rate : {300., 144., 60., 25.}) {
            Walker w(h);
            w.setFloor(0);
            w.fly(flight);
            w.start({0, h + (flight ? 40 * u : 0), 0});
            hold(w, 1, {});
            for (int k = 0; k < int(rate); ++k) w.step(1 / rate, {0, 1}, 0, 0);
            for (int k = 0; k < int(rate); ++k) w.step(1 / rate, {}, 0, 0);
            ends[0] = std::min(ends[0], double(w.eye().x)), ends[1] = std::max(ends[1], double(w.eye().x));
        }
        CHECK(ends[1] - ends[0] < .02 * u && near(float(ends[1]), 2.2f * u, .16f * u)); // it starts a little slower than it stops
    }
    // Flight eases both direction and speed. The distance to the moment
    // the key is released must be independent of the number of frames.
    auto accelerate = [&](int frames) {
        Walker w(h);
        w.fly(true);
        w.start({0, h + 40 * u, 0});
        w.ease = .35f;
        Walker::Input in;
        in.right = 1;
        in.run = true;
        for (int k = 0; k < frames; ++k) w.step(.1 / frames, in, 0, 0);
        return w.eye().x;
    };
    CHECK(near(accelerate(1), accelerate(24), 1e-5f * u));
    // The scene may move at any time between two steps.
    Walker w(h);
    w.setFloor(0);
    w.start({0, h, 0});
    hold(w, 1, {});
    for (int k = 0; k < 50; ++k) w.step(.0111, {0, 1}, 0, 0);
    const Vec3 at = w.eye();
    w.shift({at.x + 7 * u, at.y, at.z - 3 * u});
    CHECK(near(w.eye().x, at.x + 7 * u, 1e-4f * u) && near(w.eye().z, at.z - 3 * u, 1e-4f * u));
    w.step(.0111, {0, 1}, 0, 0);
    CHECK(near(w.eye().x, at.x + (7 + .0111f * 2.2f) * u, 1e-3f * u));
    return 0;
}

int form() {
    const double h = 0;
    SceneData plain, sized, low;
    CHECK(!plain.surfaceGravity);
    CHECK(SceneLoader::loadString("(surface-gravity 1.62)", low) && low.surfaceGravity == 1.62);
    Walker slow(1.6f, float(*low.surfaceGravity));
    slow.setFloor(0);
    slow.start({0, 3, 0});
    // The displayed eye eases toward the collision capsule. Check the
    // landing time instead. A 1.4 m drop takes about 1.31 s at 1.62 m/s².
    hold(slow, 1.25, {});
    CHECK(!slow.grounded());
    hold(slow, .15, {});
    CHECK(slow.grounded());
    CHECK(SceneLoader::loadString("(background 0 0 0)", plain) && plain.walkHeight == 1.6f);
    CHECK(plain.bounce < 0 && SceneLoader::loadString("(bounce 0.8)", plain) && plain.bounce == .8f);
    CHECK(SceneLoader::loadString("(let tall 0.64)(walk (height $tall))", sized) && sized.walkHeight == .64f);
    for (const char* text : {"(walk)", "(walk 1.6)", "(walk (height 0))", "(walk (height 1))(walk (height 2))",
                             "(surface-gravity)", "(surface-gravity 0)", "(surface-gravity -3)",
                             "(surface-gravity 101)", "(surface-gravity 1)(surface-gravity 2)",
                             "(walk (speed 1))", "(bounce)", "(bounce 1.5)", "(bounce -1)"}) {
        SceneData bad;
        CHECK(!SceneLoader::loadString(text, bad));
    }
    return 0;
}
} // namespace

int main() {
    for (float h : {1.6f, .64f, 16.f})
        if (walk(h) || ledge(h) || flight(h) || land(h) || even(h)) return 1;
    return distantWall() || resize() || pointer() || arrival() || gait() || weight() || form();
}
