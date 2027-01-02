// Which clouds can shade what. A cloud behind the planet has no place in the map
// of cloud shadows, and no cloud shades what lies over all of them in the light.
#include "../src/apps/ray/land_frame.h"
#include "land/weather.h"
#include <cstdio>
#include <random>

// What the shader has built in.
static float max(float a, float b) { return std::max(a, b); }
static float clamp(float x, float a, float b) { return std::clamp(x, a, b); }
static float sqrt(float x) { return std::sqrt(x); }
#include "../shaders/includes/cloud_between.glsl"

using parametric::Planet;
constexpr double R = Planet::radius, highest = parametric::Weather::highest;

int main() {
    int bad = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) printf("FAILED: %s\n", what), ++bad;
    };
    check(cloudsBetween(33000, -350000, 20500, 3902524) == 1 &&
          cloudsBetween(33000, -350000, 20500, float(R)) == 0, "sunlight dips lower around a smaller planet");
    // At sunrise even a point hundreds of km along the ground can
    // project near the middle of the local shadow map.
    for (float height : {12000.f, 42000.f, 285000.f}) {
        const float reach = std::max(50000.f, 2*height);
        const float horizon = float(R * std::sqrt(height*(2*R+height)) / (R+height));
        check(localCloudShare(horizon, height) == 0, "local cloud shadows do not stretch to the sunrise horizon");
        check(localCloudShare(.4f*reach, height) == 1, "nearby shadows keep full detail");
        const float middle = localCloudShare(.675f*reach, height);
        check(middle > .49f && middle < .51f, "distant cloud shadows fade across the ground");
    }
    // A receiver 150 km away sees a continuously changing blend as
    // the observer climbs, regardless of when the renderer uploads.
    float previous = 0;
    for (int h = 86000; h <= 138000; h += 100) {
        const float share = localCloudShare(150000.f, float(h));
        check(share >= previous && share - previous < .004f, "no jump during ascent");
        previous = share;
    }
    check(previous > .95f, "the detailed map takes over");
    // Against a walk along the light in steps of a kilometer.
    std::mt19937 random(3);
    std::uniform_real_distribution<double> any;
    int clouds[2]{}, planets[2]{}, wrong = 0;
    double lowest = 0;
    for (int k = 0; k < 4000; ++k) {
        // A place up to 2,500 km from the origin of the scene, and a sun at -20 to 60 degrees.
        const double away = 2.5e6 * any(random) / R, turn = 2 * M_PI * any(random), height = any(random) < .5 ? 60000 * any(random) : 12000 * any(random);
        const double up = (-20 + 80 * any(random)) * M_PI / 180, r = R + height;
        const double p[3] = {r * std::sin(away) * std::cos(turn), r * std::cos(away) - R, r * std::sin(away) * std::sin(turn)}, sun[3] = {std::cos(up), std::sin(up), 0};
        const double toward = p[0] * sun[0] + p[1] * sun[1] + p[2] * sun[2] + R * sun[1];
        double least = height, gone = 0;
        bool layer = height < highest;
        for (; gone < 1.2e7; gone += 1000) {
            const double q[3] = {p[0] + gone * sun[0], p[1] + gone * sun[1] + R, p[2] + gone * sun[2]}, h = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) - R;
            least = std::min(least, h), layer |= h < highest;
        }
        const bool cloud = cloudsBetween(float(height), float(toward), float(highest), float(R)) > 0, planet = land_math::behindPlanet(QVector3D(float(p[0]), float(p[1]), float(p[2])), QVector3D(float(sun[0]), float(sun[1]), float(sun[2])));
        // Within a few meters of the edge the steps and the floats may differ.
        const double low = lowestInLight(float(height), float(toward), float(R));
        lowest = std::max(lowest, std::abs(low - least) - (least < 0 ? 1e9 : 0)); // the walk goes on under the ground
        wrong += (cloud != layer && std::abs(least - highest) > 50) + (planet != (least < 0) && std::abs(least) > 50);
        ++clouds[cloud], ++planets[planet];
    }
    printf("4000 places: a cloud can shade %d, the planet hides %d, %d wrong\n", clouds[1], planets[1], wrong);
    printf("The lowest height in the light: at most %.1f m off\n", lowest);
    check(lowest < 25, "light that comes down and climbs again is known by its lowest point");
    check(!wrong, "clouds and planet stand where a walk along the light meets them");
    check(clouds[0] > 500 && planets[0] > 500 && planets[1] > 200, "the test has places of all kinds");
    // A tile with a quarter turn around y, which takes x to -z and z to x. Read by
    // columns, its matrix would turn the other way.
    const parametric::Transform tile{120, -40, 7000, 1.5f, parametric::Quat::fromAxisAngle(0, 1, 0, float(M_PI / 2))};
    float m[12];
    tile.worldFromLocal(m);
    check((land_math::placeIn(m, {900, 50, -300}) - QVector3D(-330, 35, 5650)).length() < .1f, "a cloud in a turned tile is where its tile puts it");
    // The edge of the atmosphere from 250 km up with a level sun. In the cells of
    // the map there, clouds 1,680 km toward the sun met others as far behind.
    const QVector3D level(1, 0, 0);
    const auto on = [](double along, double height) { return QVector3D(float(along), float(std::sqrt((R + height) * (R + height) - along * along) - R), 0); };
    check(!land_math::behindPlanet(on(1.68e6, 2000), level), "a cloud on the side of the sun is in the map");
    check(land_math::behindPlanet(on(-1.68e6, 2000), level), "a cloud behind the planet is not");
    // Clouds past the line between day and night still catch light from beside the planet.
    check(!land_math::behindPlanet(on(-1.2e5, 2000), level) && land_math::behindPlanet(on(-2e5, 2000), level), "a cloud 2 km up keeps the sun for 160 km past the line of night");
    for (const double height : {20500., 21410., 33000., 70000.}) check(cloudsBetween(float(height), 1.8e6f, float(highest), float(R)) == 0, "no cloud shades the air over all clouds toward the sun");
    check(cloudsBetween(33000, -9e5f, float(highest), float(R)) == 1, "light that dips through the layer of clouds on its way may be shaded");
    check(cloudsBetween(33000, -3e5f, float(highest), float(R)) == 0, "light that passes over the layer is not");
    // Up through the ceiling, and past the place where the light turns level, the
    // shade ends without a step.
    double step = 0;
    for (const double toward : {1.8e6, 0., -2e5, -6e5})
        for (double h = 15000; h < 60000; h += 20) step = std::max(step, std::abs(double(cloudsBetween(float(h + 20), float(toward), float(highest), float(R))) - cloudsBetween(float(h), float(toward), float(highest), float(R))));
    for (const double h : {10000., 19000., 25000., 40000.})
        for (double toward = -9e5; toward < 3e5; toward += 500) step = std::max(step, std::abs(double(cloudsBetween(float(h), float(toward + 500), float(highest), float(R))) - cloudsBetween(float(h), float(toward), float(highest), float(R))));
    check(step < .05 && cloudsBetween(18100, 0, float(highest), float(R)) == 1, "the shade of clouds fades out over all clouds");
    return bad != 0;
}
