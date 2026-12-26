#include "looks.h"
#include "air.h"
#include "sky.h"
#include "../climate/printed.h"
#include "../climate/table.h"
#include "../neighborhood/neighborhood.h"
#include "../system/glow.h"
#include <QFile>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace {
QJsonObject find(const QJsonArray& bodies, const QString& id) {
    for (const auto& b : bodies) if (b.toObject()["id"] == id) return b.toObject();
    return {};
}
QJsonValue value(const QJsonObject& body, const char* name) { return body[name].toObject()["value"]; }
QString number(double x) { return QString::number(x, 'g', 4); }
QString percent(double share) { return QString::number(100 * share, 'g', 2) + " %"; }

// A moon has the orbit of its planet.
QJsonObject around(QJsonObject body, const QJsonArray& bodies) {
    while (body["kind"].toString() == "moon") body = find(bodies, body["parent"].toString());
    return body;
}

// The scene counts from its start, a valley of that planet, where y points up and
// z to the south. This is the way there from the middle of the planet.
constexpr places::Vec start{0.40937784221710832, 0.48944256043099349, 0.76997127371118057};
struct Frame {
    places::Vec east, up, south;
    places::Vec of(const places::Vec& v) const { using places::dot; return {dot(v, east), dot(v, up), dot(v, south)}; }
    places::Vec back(const places::Vec& v) const { using places::operator+, places::operator*; return east * v[0] + up * v[1] + south * v[2]; }
};
const Frame& frame() {
    static const Frame one = [] {
        const auto east = places::unit(places::cross({0, 1, 0}, start));
        return Frame{east, start, places::cross(east, start)};
    }();
    return one;
}
constexpr double planetRadius = 6371000, degree = places::pi / 180;
places::Vec fromMiddle(const places::Vec& scene) { return frame().back({scene[0], scene[1] + planetRadius, scene[2]}); }
places::Vec inScene(const places::Vec& middle) { const auto v = frame().of(middle); return {v[0], v[1] - planetRadius, v[2]}; }
sky::Spot spotOf(const places::Vec& middle) { const auto u = places::unit(middle); return {std::asin(u[1]), std::atan2(u[0], u[2])}; }

QString plain(double x, int digits) { return QString::number(x, 'f', digits); } // a scene knows no exponents
QString three(const places::Vec& v, int digits) { return plain(v[0], digits) + " " + plain(v[1], digits) + " " + plain(v[2], digits); }
// From a place, toward a direction, both along the axes of the planet.
QString viewpoint(const QString& name, const places::Vec& eye, const places::Vec& toward, double half, const QString& key) {
    using places::operator+, places::operator*;
    return "(viewpoint " + name + " (at " + three(inScene(eye), 2) + ") (target " + three(inScene(eye + toward * 1000), 2) + ") (focal-length " + number(12 / std::tan(half)) + ") (key " + key + "))";
}
places::Vec turned(const places::Vec& v, double east) { // around the axis of the planet
    const double c = std::cos(east), s = std::sin(east);
    return {c * v[0] + s * v[2], v[1], c * v[2] - s * v[0]};
}

// The light of the sky has one number in a scene and no color, and Ray counts it from the sun at the start of the scene. While
// the sun is low there, that number gives a sky much too blue or a forest much too dark elsewhere. So the hour goes to the
// nearest one at which the sun has set at the start or stands higher, and not much lower at the place. A Ray that
// counts its sun the same at every hour needs neither this nor air::atStart.
double clearOf(const sky::Sky& made, double noon, const sky::Spot& at) {
    const auto first = spotOf(start);
    const auto height = [&](const sky::Spot& of, double n) { return sky::seen(sky::turned(made, n).sun, of).height; };
    const double wished = height(at, noon);
    for (int k = 0; k <= 360; ++k)
        for (const double n : {noon - k * .25 * degree, noon + k * .25 * degree}) // later first, when the sun is higher
            if (const double is = height(first, n); (is < .9 * degree || is > 15 * degree) && height(at, n) > wished - 3 * degree) return n;
    return noon;
}
constexpr double orbitHeight = 5e6; // as in that scene
const char* const planetName = "1-plates"; // of seed 1 with its usual sea, as Ray calls it

// The degrees by which a body is turned around its axis, so that longitude 0 lies in this
// direction. Ray takes the shortest turn from y to the axis first, and z goes along.
double turnOf(const places::Vec& axis, const places::Vec& front) {
    const auto& a = axis;
    const places::Vec zero = a[1] < -1 + 1e-12 ? places::Vec{0, 0, -1} : places::Vec{-a[0] * a[2] / (1 + a[1]), -a[2], 1 - a[2] * a[2] / (1 + a[1])};
    return std::atan2(places::dot(front, places::cross(a, zero)), places::dot(front, zero)) / degree;
}

// What stands in the sky, in the words of Ray.
QString inSky(const sky::Sky& now, const looks::Wish& wish) {
    // From a third of a degree on a body is some pixels wide, and has a face. The map
    // gets about as many pixels as Ray draws of the ball, in a window of usual size.
    const auto wideOf = [](double angle) { return angle < .3 * degree ? 0 : angle < 5 * degree ? 512 : 2048; };
    const auto file = [&](const QString& id, int wide) { return wide && wish.map ? wish.map(id, wide) : QString(); };
    QString text;
    for (const auto& o : now.others) {
        const double far = places::length(o.at);
        const auto map = file(o.id, wideOf(2 * o.radius / far));
        text += "(distant \"" + o.id + "\" (at " + three(o.at, 0) + ") (r " + plain(o.radius, 0) + ") (axis " + three(o.axis, 9) + ")";
        if (places::length(o.front) > 0) text += " (turn " + plain(turnOf(o.axis, o.front), 4) + ")";
        // A map holds the whole color.
        text += map.isEmpty() ? " (color " + three(o.color, 5) + ")" : " (picture \"" + map + "\")";
        text += "\n  (light (toward " + three(o.sun, 9) + ") (strength " + plain(o.light, 9) + "))";
        // Ray takes one ring for a body, so of several it is the broadest.
        const sky::Ring* broad = nullptr;
        for (const auto& r : now.rings)
            if (r.about == o.id && r.inner >= o.radius && r.outer + planetRadius < far && (!broad || r.outer - r.inner > broad->outer - broad->inner)) broad = &r;
        if (broad)
            if (const auto strip = file(broad->id, wideOf(2 * broad->outer / far)); !strip.isEmpty())
                text += "\n  (rings (inner " + plain(broad->inner, 0) + ") (outer " + plain(broad->outer, 0) + ") (picture \"" + strip + "\"))";
        text += ")\n";
    }
    return text;
}

// The stars around, along the axes of the body one stands on.
QString starsOf(const sky::Sky& now, double seed) {
    QString text = "# x y z, lux, red green blue. Made up from the seed (tools/neighborhood)\n";
    for (const auto& s : neighborhood::of(std::uint64_t(seed)).stars) {
        if (s.magnitude > neighborhood::visible) continue;
        using places::operator+, places::operator*;
        const auto v = now.axes[0] * s.toward[0] + now.axes[1] * s.toward[1] + now.axes[2] * s.toward[2];
        const auto c = glow(s.temperature);
        text += QString::asprintf("%.6f %.6f %.6f  %.4g  %.3f %.3f %.3f\n", v[0], v[1], v[2], neighborhood::lux(s.magnitude), c[0], c[1], c[2]);
    }
    return text;
}

constexpr double sunRadius = 109.1, sunKelvin = 5772; // radius in those of the Earth
constexpr double dimmest = .02, brightest = 4, widest = 5; // what a picture can still show, by eye
}

// Red, green and blue at 612, 549 and 465 nm after Planck, each against the Sun.
// `light` counts all wavelengths. A cool star sends more of it as infrared, so
// less than that share can be seen.
looks::Sun looks::sun(double kelvin, double light) {
    const auto against = [&](double nm) {
        const double c = 1.4388e7 / nm;
        return std::expm1(c / sunKelvin) / std::expm1(c / kelvin) / std::pow(kelvin / sunKelvin, 4);
    };
    const double r = against(612), g = against(549), b = against(465), most = std::max({r, g, b});
    return {r / most, g / most, b / most, light * most};
}

QString looks::snow(const QJsonArray& bodies, const QString& id) {
    if (!value(find(bodies, id), "warmth").isDouble()) return {};
    const auto all = climate::climateOf(climate::fromPrinted(bodies, id));
    return all.outside.empty() ? QString::fromStdString(climate::snowTable(all)) : QString();
}

looks::Scene looks::scene(const QJsonArray& bodies, const QString& id, const QString& scenes, const Wish& wish) {
    const auto body = find(bodies, id);
    if (body.isEmpty()) return {{}, {}, {}, {}, {}, "There is no " + id + "."};
    const auto kind = body["kind"].toString(), cls = value(body, "class").toString();
    if (kind != "planet" && kind != "moon") return {{}, {}, {}, {}, {}, id + " is a " + kind + ". Ray has no ground for it."};
    if (cls == "giant" || cls == "hulled") return {{}, {}, {}, {}, {}, id + (cls == "giant" ? " is a giant" : " is hulled in hydrogen") + ". Ray draws only bodies with ground."};

    const auto round = around(body, bodies);
    const auto star = find(bodies, round["parent"].toString());
    const double kelvin = value(star, "temperature").toDouble(), radius = value(star, "radius").toDouble();
    const double far = value(round, "orbit").toDouble(), light = value(body, "light").toDouble();
    if (!(kelvin > 0 && radius > 0 && far > 0 && light > 0)) return {{}, {}, {}, {}, {}, "Nothing says how much light reaches " + id + "."};

    QFile file(scenes + "/planet/continents.scene");
    if (!file.open(QIODevice::ReadOnly)) return {{}, {}, {}, {}, {}, "Cannot read " + file.fileName() + "."};
    auto text = QString::fromUtf8(file.readAll());
    text.replace("\"plants.inc\"", "\"" + scenes + "/planet/plants.inc\"");
    // Another coast than in that scene, where few clouds stand before a low sun
    // over the sea, so that its color and strength show at a glance.
    static const QRegularExpression coast(R"(\(viewpoint coast .*\))");
    if (!coast.match(text).hasMatch()) return {{}, {}, {}, {}, {}, "continents.scene has no coast any more."};
    const places::Vec shore = fromMiddle({1040358.63, -9890966.04, -5207420.87});
    const auto here = spotOf(shore);
    // The orbits tab says over which latitude the sun stands. The hour is chosen: a
    // low sun in the morning, or the night that has most to see.
    constexpr double low = 10.4 * degree;
    const bool dark = wish.sky && wish.place == "night";
    const auto made = sky::of(bodies, id);
    if (!made) return {{}, {}, {}, {}, {}, "Nothing says where " + id + " stands."};
    // Of any other place the hour follows from the same two heights of the sun.
    constexpr double lowAbove = 31.1 * degree;
    const auto there = wish.at ? sky::Spot{wish.at->latitude * degree, wish.at->longitude * degree} : here;
    const bool high = wish.at && wish.at->orbit;
    const auto day = sky::turned(*made, clearOf(*made, sky::morning(*made, there, high ? lowAbove : low), there));
    const auto after = wish.sky && !wish.names ? sky::turned(*made, sky::night(*made, here)) : day;
    const auto& now = dark ? after : day;
    auto drawn = day; // nobody looks at a planet that Ray does not draw
    if (!wish.sky) drawn.others.clear();
    const auto view = wish.names ? sky::View{{}, 21.8 * degree} : sky::byDay(drawn, here);
    text.replace(coast, viewpoint("coast", shore, sky::toward(view.to, here), view.half, "k"));
    // The orbit is above another coast each time, so that the sun stands as high
    // there as it did in that scene, or as high as it gets.
    static const QRegularExpression orbit(R"(\(viewpoint orbit \(at (\S+) (\S+) (\S+)\) \(target (\S+) (\S+) (\S+)\) \(focal-length 30\) \(key o\)\))");
    double over = 0; // how high the sun stands below the orbit
    if (const auto m = orbit.match(text); m.hasMatch()) {
        const auto at = [&](int i) { return places::Vec{m.captured(i).toDouble(), m.captured(i + 1).toDouble(), m.captured(i + 2).toDouble()}; };
        const auto eye = fromMiddle(at(1)), to = fromMiddle(at(4));
        const auto below = spotOf(eye);
        const double noon = sky::morning(*made, below, lowAbove), is = std::atan2(now.sun[0], now.sun[2]), east = is - noon;
        over = sky::seen(now.sun, spotOf(turned(eye, east))).height;
        text.replace(m.captured(0), viewpoint("orbit", turned(eye, east), places::unit(turned(places::operator-(to, eye), east)), 21.8 * degree, "o"));
    }
    if (wish.sky) {
        const auto to = wish.names ? view : sky::byNight(after, here);
        text += viewpoint("night", shore, sky::toward(to.to, here), to.half, "n") + "\n";
        if (!wish.names) text += "; What stands in its sky, where the orbits show it.\n" + inSky(now, wish) + "(far-lights \"" + lightsFile + "\")\n";
    }
    std::optional<Stand> stand;
    if (wish.at) {
        // From high above straight down, with north above as on a map.
        auto to = high ? sky::View{{-90 * degree, 0}, 21.8 * degree} : sky::byDay(drawn, there);
        // Without a planet in the sky byDay looks a little beside the sun, over the sea of the one coast. Here nobody knows what lies there.
        const bool parent = std::any_of(drawn.others.begin(), drawn.others.end(), [&](const auto& o) { return o.id == now.about && sky::seen(o.at, there).height >= 0; });
        if (!high && !parent) to.to.azimuth = sky::seen(now.sun, there).azimuth;
        stand = Stand{planetName, wish.at->latitude, wish.at->longitude, to.to.azimuth / degree, to.to.height / degree, high ? std::optional(orbitHeight) : std::nullopt};
        // Above all mountains, and never quite straight down, which a scene does not allow.
        using places::operator*;
        text += viewpoint("there", sky::up(there) * (planetRadius + (high ? orbitHeight : 9000)), sky::toward({std::max(to.to.height, -89.9 * degree), to.to.azimuth}, there), to.half, "j") + "\n";
    }
    const auto lights = wish.sky && !wish.names ? starsOf(now, star["seed"].toDouble()) : QString();
    // A Ray that reads tables of snow has one in this scene, by a name that counts from its folder.
    static const QRegularExpression named(R"re(\(snow "([^"]+)"\))re");
    const auto own = named.match(text);
    const auto table = own.hasMatch() && !wish.names ? snow(bodies, id) : QString();
    if (own.hasMatch()) text.replace(own.captured(0), "(snow \"" + (table.isEmpty() ? scenes + "/planet/" + own.captured(1) : snowFile) + "\")");
    // The sun of that scene is the Sun at the Earth, low and a little warm.
    static const QRegularExpression form(R"(\(sun \(azimuth (\S+)\) \(elevation (\S+)\) \(color (\S+) (\S+) (\S+)\) \(intensity (\S+)\) \(ambient (\S+)\) \(radius (\S+)\) \(haze (\S+)\)\))");
    const auto m = form.match(text);
    if (!m.hasMatch()) return {{}, {}, {}, {}, {}, "The sun in continents.scene is written in another way than tools/looks knows."};
    const auto today = [&](int i) { return m.captured(i).toDouble(); };

    const auto seen = looks::sun(kelvin, light);
    const auto sun = frame().of(now.sun);
    const double strength = std::clamp(seen.strength, dimmest, brightest);
    // `ambient` is the light that the sky throws on clouds, ground and leaves. Ray
    // does not take it from the sun, so it has to follow here. With the 0.34 of
    // the Earth a distant moon had bright clouds before a dark brown sky.
    const double size = std::min(radius / sunRadius / far, widest / today(8));
    // Its numbers are the light on the ground at the start. There the sun has another height at each hour, and the star stays the same.
    const auto given = air::atStart({{today(3) * seen.red, today(4) * seen.green, today(5) * seen.blue}, today(7) * strength}, std::sin(today(2) * degree), sun[1]);
    text.replace(m.captured(0), "(sun (azimuth " + plain(std::atan2(sun[0], sun[2]) / degree, 4) + ") (elevation " + plain(std::asin(std::clamp(sun[1], -1., 1.)) / degree, 4) + ") (color " + number(given.color[0]) + " " + number(given.color[1])
        + " " + number(given.color[2]) + ") (intensity " + number(today(6) * strength) + ") (ambient " + number(given.sky) + ") (radius " + number(today(8) * size) + ") (haze " + m.captured(9) + "))");

    const auto sunHigh = [&](const sky::Spot& at) {
        const double is = sky::seen(now.sun, at).height / degree;
        return is < 0 ? QString("The sun does not rise there on this day, so ") + (is < -6 ? "it is dark." : "there is only twilight.") : "The hour is our choice: the sun stands " + plain(is, 0) + " degrees high.";
    };
    QStringList said{"Ray's own planet stands in for " + id + ", with its own size, coasts, plants, air and weather.", wish.at ? sunHigh(there)
        : "The place is our choice: " + (dark ? "a coast at night, at the hour with most to see in the sky."
        : wish.place == "orbit" ? "in orbit, where the sun stands " + plain(over / degree, 0) + " degrees high over the ground below."
        : wish.place == "home" ? "a valley, at the hour when the sun stands low at the coast."
        : "a coast in the morning, with the sun " + plain(sky::seen(now.sun, here).height / degree, 0) + " degrees high.")};
    said << (now.fixed ? "It always turns one side to " + now.about + "." + (dark ? " So its night is another place than its coast." : "") : "How far " + id + " has turned is made up, as in the orbits.");
    if (wish.sky && !dark)
        for (const auto& o : now.others)
            if (places::dot(places::unit(o.at), now.sun) > std::cos(std::asin(std::min(1., o.radius / places::length(o.at)))))
                if (o.radius / places::length(o.at) > radius / sunRadius / far * .27 * degree) said << o.id + " stands before the star, so it would be dark here. In Ray the day goes on.";
    if (strength > seen.strength) said << "The light is drawn stronger than it is, or the picture would be black.";
    if (strength < seen.strength) said << "The light is drawn weaker than it is, or the picture would be white.";
    if (value(body, "air").toString() == "lost") said << id + " has no air. Its sky would be black.";
    const auto water = value(body, "water").toString();
    if (!table.isEmpty()) said << "Snow lies where the climate of " + id + " puts it, for more than half of the year.";
    if (water == "frozen") said << (!table.isEmpty() ? "Its water is frozen. In Ray the sea stays open." : "Its water is frozen. Ray cannot show the ice.");
    else if (water.startsWith("boils")) said << "Its water boils away. Ray still shows a sea.";
    else if (value(body, "sea").isDouble() && value(body, "sea").toDouble() <= 0) said << "It has no sea. Ray still shows one.";
    else if (value(body, "sea").isDouble()) said << "Its sea covers " + percent(value(body, "sea").toDouble()) + " of the ground. In Ray it is 71 %.";
    if (wish.sky && (dark || high || wish.place == "orbit")) said << "The stars are made up.";
    return {text, table, lights, "continents", said, {}, stand};
}
