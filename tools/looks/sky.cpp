#include "sky.h"
#include <QHash>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <functional>

using namespace places;
namespace {
constexpr double degree = pi / 180, au = 149597870700., earth = 6371000;
double value(const QJsonObject& of, const char* name) { return of[name].toObject()["value"].toDouble(); }
QJsonObject find(const QJsonArray& bodies, const QString& id) {
    for (const auto& b : bodies) if (b.toObject()["id"] == id) return b.toObject();
    return {};
}
Path pathOf(const QJsonObject& body) {
    Path p;
    p.size = value(body, "orbit") * au;
    p.eccentricity = std::clamp(value(body, "eccentricity"), 0., .99), p.lean = value(body, "inclination") * degree;
    invent(p, body["id"].toString().toStdString());
    return p;
}
// From the star, in meters, or nothing if an orbit on the way has no size.
std::optional<Vec> placeOf(const QJsonArray& bodies, QJsonObject body) {
    Vec at{};
    for (int k = 0; k < 8 && !body.isEmpty(); ++k) {
        if (body["parent"].toString().isEmpty()) return at;
        const auto path = pathOf(body);
        if (!(path.size > 0)) return {};
        at = at + path.body(), body = find(bodies, body["parent"].toString());
    }
    return {};
}
Vec axisIn(const QJsonObject& body) { return axisOf(pathOf(body), value(body, "tilt") * degree); }

// Hues of the pictures of tools/plate, against its gray ice. How bright it is the albedo says.
std::array<double, 3> colorOf(const QJsonObject& body) {
    static const QHash<QString, std::array<double, 3>> hues{{"rock", {1.11, .99, .9}}, {"ice and rock", {1, 1, 1}}, {"giant", {1.25, 1.01, .74}}, {"hulled", {.97, 1.06, .97}}};
    const double albedo = value(body, "albedo") > 0 ? value(body, "albedo") : .3;
    auto hue = hues.value(body["class"].toObject()["value"].toString(), {1, 1, 1});
    for (double& c : hue) c = std::min(1., c * albedo);
    return hue;
}
// The light of a whole ball after Lambert, against that when it is full.
double lit(double phase) { return (std::sin(phase) + (pi - phase) * std::cos(phase)) / pi; }
double angle(const Vec& a, const Vec& b) { return std::atan2(length(cross(a, b)), dot(a, b)); }

double worth(double magnitude) { return std::clamp(5 - magnitude, 0., 20.); } // to somebody who looks up
double above(double height, double from, double to) {
    const double x = std::clamp((height - from) / (to - from), 0., 1.);
    return x * x * (3 - 2 * x);
}
} // namespace

namespace sky {
Vec up(const Spot& p) { return {std::cos(p.latitude) * std::sin(p.longitude), std::sin(p.latitude), std::cos(p.latitude) * std::cos(p.longitude)}; }
static Vec eastAt(const Spot& p) { return {std::cos(p.longitude), 0, -std::sin(p.longitude)}; }
Seen seen(const Vec& v, const Spot& at) {
    const auto u = up(at), east = eastAt(at), north = cross(u, east), d = unit(v);
    return {std::asin(std::clamp(dot(d, u), -1., 1.)), std::atan2(dot(d, east), dot(d, north))};
}
Vec toward(const Seen& s, const Spot& at) {
    const auto u = up(at), east = eastAt(at), north = cross(u, east);
    return u * std::sin(s.height) + (north * std::cos(s.azimuth) + east * std::sin(s.azimuth)) * std::cos(s.height);
}

// All other bodies as somebody sees them from `here`, a place near the body `id`, or in its
// middle. `along` turns directions of the system, and `grown` is one meter in the picture.
static Sky around(const QJsonArray& bodies, const QString& id, const Vec& here, const std::array<Vec, 3>& to, double grown, bool itself) {
    const auto along = [&](const Vec& v) { return Vec{dot(v, to[0]), dot(v, to[1]), dot(v, to[2])}; };
    const auto body = find(bodies, id);
    Sky out;
    out.sun = along(unit(here * -1));
    out.axes = {along({1, 0, 0}), along({0, 1, 0}), along({0, 0, 1})};
    out.about = body["parent"].toString();
    out.fixed = body["kind"] == "moon" || !body["sun-day"].toObject()["value"].isDouble();
    const double light = value(body, "light");
    for (const auto& b : bodies) {
        const auto o = b.toObject();
        if (o["kind"] == "ring" && (itself || o["parent"] != id) && value(o, "inner") > 0 && value(o, "outer") > value(o, "inner"))
            out.rings.push_back({o["id"].toString(), o["parent"].toString(), value(o, "inner") * 1000 * grown, value(o, "outer") * 1000 * grown});
        if ((!itself && o["id"] == id) || (o["kind"] != "planet" && o["kind"] != "moon") || o["class"].toObject()["value"].isNull()) continue;
        const auto there = placeOf(bodies, o);
        const double r = value(o, "radius") * earth;
        if (!there || !(r > 0)) continue;
        const auto way = *there - here;
        const double far = length(way), fromStar = length(*there);
        Other one{o["id"].toString(), o["kind"].toString(), o["parent"].toString(), along(way) * grown, along(axisIn(o)), r * grown, r * grown, colorOf(o), along(*there * (-1 / fromStar)), dot(here, here) / (fromStar * fromStar), {}, 99};
        if (o["kind"] == "moon" || !o["sun-day"].toObject()["value"].isDouble())
            if (const auto center = placeOf(bodies, find(bodies, one.about))) one.front = along(unit(*center - *there));
        const double albedo = (one.color[0] + one.color[1] + one.color[2]) / 3, share = 2. / 3 * albedo * lit(angle(way, *there)) * std::pow(r / far, 2) * one.light;
        if (share > 0 && light > 0) one.magnitude = -26.74 - 2.5 * std::log10(share * light);
        out.others.push_back(one);
    }
    for (const auto& r : out.rings)
        for (auto& o : out.others) if (o.id == r.about) o.reach = std::max(o.reach, r.outer);
    return out;
}

std::optional<Sky> of(const QJsonArray& bodies, const QString& id) {
    const auto body = find(bodies, id);
    const auto here = placeOf(bodies, body);
    const double radius = value(body, "radius") > 0 ? value(body, "radius") : 1;
    if (!here || !(length(*here) > 0)) return {};
    const auto pole = axisIn(body), sun = unit(*here * -1);
    const auto side = sun - pole * dot(sun, pole);
    if (length(side) < 1e-9) return {}; // it stands above a pole, and no longitude has noon
    // The way to the middle of the sunlit side and a quarter turn east of it, on the equator.
    const auto z = unit(side), x = cross(pole, z);
    // Ray draws every body with ground as large as the Earth. If all lengths grow
    // with it, each angle in the sky is as on the true body. This is the only place
    // that knows it, and it goes away once Ray draws a body in its own size.
    return around(bodies, id, *here, {x, pole, z}, 1 / radius, false);
}

std::optional<Before> before(const QJsonArray& bodies, const QString& id, double away) {
    const auto body = find(bodies, id);
    const auto middle = placeOf(bodies, body);
    const double radius = value(body, "radius") * earth;
    if (!middle || !(length(*middle) > 0) || !(radius > 0)) return {};
    const auto sun = unit(*middle * -1), pole = axisIn(body);
    double reach = radius;
    for (const auto& b : bodies)
        if (const auto r = b.toObject(); r["kind"] == "ring" && r["parent"] == id) reach = std::max(reach, value(r, "outer") * 1000);
    const double far = std::max(radius / std::sin(20 * degree), reach / std::sin(30 * degree)), half = std::asin(radius / far);
    // Three quarters of the disc have light where the star stands 60 degrees beside the
    // eye. Of all these places it is one a little above the plane of the rings, on the
    // side that has light, and rather one that has moons in the picture.
    const double above = (dot(sun, pole) < 0 ? -12 : 12) * degree;
    const auto one = unit(std::abs(dot(sun, pole)) > .99 ? cross(sun, {1, 0, 0}) : cross(sun, pole)), two = cross(sun, one);
    std::vector<std::pair<Vec, double>> moons;
    for (const auto& b : bodies)
        if (const auto o = b.toObject(); o["kind"] == "moon" && o["parent"] == id)
            if (const auto at = placeOf(bodies, o)) moons.push_back({*at - *middle, value(o, "radius") * earth});
    Vec best{};
    double least = 1e9;
    for (int k = 0; k < 360; ++k) {
        const auto way = sun * .5 + (one * std::cos(k * degree) + two * std::sin(k * degree)) * std::sqrt(.75);
        double cost = std::abs(std::asin(std::clamp(dot(way, pole), -1., 1.)) - above) / degree;
        for (const auto& [at, r] : moons) {
            const auto to = at - way * far;
            const double off = angle(to, way * -1), wide = std::asin(std::min(1., r / length(to)));
            if (wide > .3 * half && off < half + wide + 30 * degree) cost += 100; // it would hide what one came for
            else if (off > half + 2 * degree && off < 28 * degree) cost -= 5;
        }
        if (cost < least) least = cost, best = way;
    }
    // Along the picture: to the right, up, and back to the eye. The north pole is up.
    const auto right = unit(cross(pole, best)), top = cross(best, right);
    const double grown = away / far;
    return Before{around(bodies, id, *middle + best * far, {right, top, best}, grown, true), grown};
}

Sky turned(Sky sky, double noon) {
    const double c = std::cos(noon), s = std::sin(noon);
    const auto east = [&](Vec& v) { v = {c * v[0] + s * v[2], v[1], c * v[2] - s * v[0]}; };
    east(sky.sun);
    for (auto& o : sky.others) east(o.at), east(o.axis), east(o.sun), east(o.front);
    for (auto& v : sky.axes) east(v);
    return sky;
}

double morning(const Sky& sky, const Spot& at, double height) {
    const double over = std::asin(std::clamp(sky.sun[1], -1., 1.));
    const double c = (std::sin(height) - std::sin(at.latitude) * std::sin(over)) / (std::cos(at.latitude) * std::cos(over));
    return at.longitude + std::acos(std::clamp(c, -1., 1.)); // the sun comes from the east
}

double night(const Sky& sky, const Spot& at) {
    // At 8 degrees below the horizon the last light in Ray's air is still as bright as
    // most planets. At 16 it is gone, but for a trace on the side of the sun.
    constexpr double down = -16 * degree;
    double best = at.longitude + pi, most = -1, lowest = 9;
    for (int k = 0; k < 360; ++k) {
        const double noon = at.longitude + k * degree;
        const auto now = turned(sky, noon);
        const double sun = seen(now.sun, at).height;
        double sum = 0;
        if (sun > down) {
            if (most < 0 && sun < lowest) lowest = sun, best = noon; // it never gets dark there, so the darkest hour
            continue;
        }
        for (const auto& o : now.others) sum += worth(o.magnitude) * above(seen(o.at, at).height, 3 * degree, 15 * degree);
        if (sum > most + 1e-9) most = sum, best = noon;
    }
    return best;
}

namespace {
// Half the height of a picture as high as wide that holds all of these, each with
// room around it, if one looks there. 90 degrees if it cannot.
struct Thing { Vec toward; double room; };
double needs(const Vec& ahead, const Vec& zenith, const std::vector<Thing>& things) {
    const auto right = unit(cross(ahead, zenith)), top = cross(right, ahead);
    double most = 0;
    for (const auto& t : things) {
        const double z = dot(t.toward, ahead);
        if (z <= .1) return pi / 2;
        for (const auto& axis : {right, top}) most = std::max(most, std::atan(std::abs(dot(t.toward, axis)) / z) + t.room);
    }
    return most;
}
constexpr double usual = 21.8 * degree, widest = 36.9 * degree; // of a lens of 30 and of 16 mm
View holds(const Spot& at, double azimuth, double around, const std::vector<Thing>& things) {
    View best{{4 * degree, azimuth}, pi / 2};
    const auto zenith = up(at);
    for (int a = -int(around); a <= int(around); ++a)
        for (int h = 0; h <= 60; ++h) {
            const Seen to{h * degree, azimuth + a * degree};
            auto all = things;
            all.push_back({toward({-3 * degree, to.azimuth}, at), 0}); // some ground below the horizon
            // Of two that are equally wide the one with less sky.
            if (const double half = needs(toward(to, at), zenith, all) + .002 * to.height; half < best.half - 1e-9) best = {to, half};
        }
    best.half = std::max(best.half, usual);
    return best;
}
} // namespace

View byDay(const Sky& now, const Spot& at) {
    const auto sun = seen(now.sun, at);
    for (const auto& o : now.others) {
        if (o.id != now.about) continue;
        const auto it = seen(o.at, at);
        const double half = std::asin(std::min(1., o.reach / length(o.at)));
        if (it.height < 0) break; // more than half of it is below the horizon
        const Thing parent{unit(o.at), half + 2 * degree};
        const double between = std::remainder(sun.azimuth - it.azimuth, 2 * pi);
        if (std::abs(between) < 70 * degree)
            if (const auto both = holds(at, it.azimuth + between / 2, 40, {parent, {now.sun, 2 * degree}}); both.half <= widest) return both;
        return holds(at, it.azimuth, 0, {parent});
    }
    // As the scene had it: over the sea, and no further to the side than the sun asks for.
    constexpr double before = 44.4 * degree, side = 14 * degree;
    const double off = std::remainder(sun.azimuth - before, 2 * pi);
    return {{4 * degree, sun.azimuth - std::clamp(off, -side, side)}, usual};
}

View byNight(const Sky& now, const Spot& at) {
    const double half = 26.6 * degree; // a lens of 24 mm
    const auto zenith = up(at);
    View best{{12 * degree, 44.4 * degree}, half};
    double most = 0;
    for (const auto& o : now.others)
        if (o.id == now.about && seen(o.at, at).height > 0) return holds(at, seen(o.at, at).azimuth, 0, {{unit(o.at), std::asin(std::min(1., o.reach / length(o.at))) + 2 * degree}});
    for (int a = 0; a < 360; a += 2) {
        const Seen to{18 * degree, a * degree};
        double sum = 0;
        for (const auto& o : now.others)
            if (const auto it = seen(o.at, at); needs(toward(to, at), zenith, {{unit(o.at), 2 * degree}}) < half) sum += worth(o.magnitude) * above(it.height, 1 * degree, 8 * degree);
        if (sum > most) most = sum, best.to = to;
    }
    return best;
}
} // namespace sky
