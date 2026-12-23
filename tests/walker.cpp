#include "../src/apps/ray/walker.h"
#include "scene/scene_loader.h"
#include <cmath>
#include <cstdio>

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

int form() {
    const double h = 0;
    SceneData plain, sized;
    CHECK(SceneLoader::loadString("(background 0 0 0)", plain) && plain.walkHeight == 1.6f);
    CHECK(SceneLoader::loadString("(let tall 0.64)(walk (height $tall))", sized) && sized.walkHeight == .64f);
    for (const char* text : {"(walk)", "(walk 1.6)", "(walk (height 0))", "(walk (height 1))(walk (height 2))",
                             "(walk (speed 1))"}) {
        SceneData bad;
        CHECK(!SceneLoader::loadString(text, bad));
    }
    return 0;
}
} // namespace

int main() {
    for (float h : {1.6f, .64f, 16.f})
        if (walk(h) || ledge(h)) return 1;
    return form();
}
