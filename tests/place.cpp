// Addresses of places on a planet.
#include "../src/apps/ray/hud.h"
#include <cstdio>

using Vec = Place::Vec;
using parametric::Planet;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

namespace {
double apart(const Vec& a, const Vec& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
bool near(double a, double b, double by) { return std::abs(a - b) <= by; }
} // namespace

int main() {
    const Place begin{"1", 0, 179, 2, 350, 0}, end{"1", 0, -179, 20, 10, -30};
    Journey route(begin, end);
    CHECK(route.sample(0) == begin && route.sample(1) == end);
    CHECK(std::abs(route.sample(.5).longitude) > 179.999 && route.sample(.5).height > 10000);
    CHECK(route.advance(10).height < 10 && route.elapsed == .1);
    const auto paused = route.advance(.05);
    CHECK(Journey(paused, end).sample(0) == paused);
    const auto opposite = Journey(Place{"1"}, Place{"1", 0, 180}).sample(.5);
    CHECK(std::isfinite(opposite.latitude) && std::isfinite(opposite.heading));
    CHECK(near(Journey(begin, begin).sample(.5).height, 2., .001));
    const Journey polar(Place{"1", 89.9999, 0}, Place{"1", 89.9999, 180});
    CHECK(land_math::dot(polar.sample(.49).forward(), polar.sample(.51).forward()) > .98);
    const Journey descent(Place{"1", 22, -133.61, 5000000, 10, -72},
                          Place{"1", 22, -132, 412, 100, -10});
    for (int i=0; i<=100; ++i) {
        const auto at = descent.sample(i*.01);
        // The central sightline must keep intersecting the reference sphere.
        CHECK(at.pitch < 0 && (Planet::radius+at.height)*std::cos(at.pitch*place_math::degree) < Planet::radius);
    }
    const Place orbit{"moon", 22, 17, 5000000, 10, -89.21};
    const Place site{"moon", 1.5, -12.09, 3012, 100, -10};
    for (const auto& flight : {Journey(orbit, site, 260118), Journey(site, orbit, 260118)}) {
        for (int i = 0; i <= 200; ++i) {
            const auto at = flight.sample(i / 200.);
            CHECK(at.pitch < 0 && (flight.radius + at.height) *
                  std::cos(at.pitch * place_math::degree) < flight.radius);
        }
    }
    CHECK(near(route.sample(.5).pitch, -24., .001));
    CHECK(hud::rows(hud::Off, begin, {}, &route, false, false).empty());
    const auto flying = hud::rows(hud::Minimal, begin, {}, &route, true, false);
    CHECK(flying.at(1).value == "Esc");
    const auto room = hud::rows(hud::Maximum, {}, {1., 2., 3.}, nullptr, false, true);
    CHECK(room.front().label == "X");
    for (const auto& row : room) CHECK(row.value != "F3" && row.value != "F7");
    // The start of the planet, as seen by the first camera of planet.scene.
    const auto start = LandFrame::above(Planet::start);
    const auto look = QVector3D(200, -150, -1500).normalized();
    LandFrame turn = start;
    turn.at = {};
    const auto first = Place::of("1", start.toWorld({0, 500, 900}), turn.toWorld(look));
    CHECK(near(first.latitude, 43.6907, 1e-3) && near(first.longitude, -10.0436, 1e-3) && near(first.height, 500, .1));
    CHECK(near(first.heading, 7.6, .02) && near(first.pitch, -5.66, .02));

    // The four directions, where north is known.
    const Place equator{"1", 0, 0, 0, 0, 0};
    CHECK(apart(equator.world(), {0, 0, Planet::radius}) < 1e-6 && apart(equator.forward(), {0, 1, 0}) < 1e-12);
    CHECK(apart(Place{"1", 0, 0, 0, 90, 0}.forward(), {1, 0, 0}) < 1e-12); // east
    CHECK(apart(Place{"1", 0, 90, 0, 0, 0}.world(), {Planet::radius, 0, 0}) < 1e-6);
    CHECK(apart(Place{"1", 0, 0, 0, 0, 90}.forward(), {0, 0, 1}) < 1e-12); // up

    // The axes agree with those of the scene: x is east and z is south.
    for (double latitude : {-70., 0., 43.7, 89.})
        for (double longitude : {-179., -10., 60., 180.}) {
            const Place p{"1", latitude, longitude, 1200, 0, 0};
            const auto f = LandFrame::above(p.world());
            const place_math::Axes axes(p);
            CHECK(apart(axes.east, f.axis[0]) < 1e-9 && apart(axes.up, f.axis[1]) < 1e-9);
            CHECK(apart(axes.north, {-f.axis[2][0], -f.axis[2][1], -f.axis[2][2]}) < 1e-9);
        }

    // There and back as text, to a few centimeters and a hundredth of a degree.
    for (double latitude : {-90., -43.7, 0., 12.3456789, 90.})
        for (double longitude : {-179.99, -10.04, 0., 151.2})
            for (double height : {-20., 168.4, 3300., 4e5, 6e6}) {
                const Place p{"7", latitude, longitude, height, 211.25, -33.5};
                std::string why;
                const auto back = Place::read(p.text(), &why);
                CHECK(back && back->body == "7" && apart(back->world(), p.world()) < .03 * (1 + std::max(0., height) / Planet::radius));
                CHECK(apart(back->forward(), p.forward()) < 3e-4);
                const auto again = Place::of("7", p.world(), p.forward());
                CHECK(apart(again.world(), p.world()) < 1e-5 && apart(again.forward(), p.forward()) < 1e-6);
            }

    // Straight down has no heading, and that is no number that is none.
    // Straight down the top of the picture has the heading, and the way back is
    // exact. Right and ahead are square to each other everywhere.
    for (const char* text : {"1@43.7000000,-10.0500000,5000000.00,130.00,-90.00", "1@-20.0000000,150.0000000,900.00,310.00,90.00", "1@90.0000000,0.0000000,2000000.00,45.00,-89.99"}) {
        const auto p = *Place::read(text);
        CHECK(std::abs(land_math::dot(p.forward(), p.right())) < 1e-12);
        CHECK(Place::of("1", p.world(), p.forward(), land_math::cross(p.right(), p.forward())).text() == text);
    }
    CHECK(Place::of("1", equator.world(), {0, 0, -1}).text() == "1@0.0000000,0.0000000,0.00,0.00,-90.00");

    // Typed by hand.
    const auto short_ = Place::read(" 43.7, -10.04 ,500 ");
    CHECK(short_ && short_->body == "1" && short_->longitude == -10.04 && short_->heading == 0);
    CHECK(Place::read("1@1,2,3;time=5"));
    std::string why;
    for (const char* wrong : {"", "43.7", "43.7,-10", "91,0,0", "0,400,0", "0,0,x", "0,0,0,0,0,0", "0,,0", "0,0,0,0,91", "0,0,nan", "0,0,-10001", "1@1,2,3;!time=5", "1@1,2,3;a=1;!b"}) {
        why.clear();
        CHECK(!Place::read(wrong, &why) && !why.empty());
    }
    CHECK(why.find(" b,") != why.npos);
    return 0;
}
