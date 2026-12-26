#include "looks.h"
#include "air.h"
#include "ground.h"
#include "shares.h"
#include "sky.h"
#include "../climate/printed.h"
#include "../climate/table.h"
#include "../neighborhood/neighborhood.h"
#include "../system/glow.h"
#include <QFile>
#include <QJsonObject>
#include <QLocale>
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
QString percentOf(double share) { return (share < .095 ? QString::number(100 * share, 'g', 2) : QString::number(100 * share, 'f', 0)) + " %"; } // 100 with two digits would be 1e+02

// A moon has the orbit of its planet.
QJsonObject around(QJsonObject body, const QJsonArray& bodies) {
    while (body["kind"].toString() == "moon") body = find(bodies, body["parent"].toString());
    return body;
}

// A scene counts from its start, a valley of Ray's planet, where y points up and z to
// the south. This is the way there and back from the middle of the planet.
constexpr double planetRadius = 6371000, degree = places::pi / 180;
struct Frame {
    places::Vec east, up, south;
    explicit Frame(const places::Vec& start) : east(places::unit(places::cross({0, 1, 0}, start))), up(places::unit(start)), south(places::cross(east, up)) {}
    places::Vec of(const places::Vec& v) const { using places::dot; return {dot(v, east), dot(v, up), dot(v, south)}; }
    places::Vec back(const places::Vec& v) const { using places::operator+, places::operator*; return east * v[0] + up * v[1] + south * v[2]; }
    places::Vec fromMiddle(const places::Vec& scene) const { return back({scene[0], scene[1] + planetRadius, scene[2]}); }
    places::Vec inScene(const places::Vec& middle) const { const auto v = of(middle); return {v[0], v[1] - planetRadius, v[2]}; }
};
// Where continents.scene starts, by Planet::home() for seed 1 with plates and its usual sea,
// and where a planet without a sea does, which is the same for all of them.
const Frame coasts({0.40937784221710832, 0.48944256043099349, 0.76997127371118057}), mountains({-803315, 4401634, 4535646});
sky::Spot spotOf(const places::Vec& middle) { const auto u = places::unit(middle); return {std::asin(u[1]), std::atan2(u[0], u[2])}; }

QString plain(double x, int digits) { return QString::number(x, 'f', digits); } // a scene knows no exponents
QString three(const places::Vec& v, int digits) { return plain(v[0], digits) + " " + plain(v[1], digits) + " " + plain(v[2], digits); }
// From a place, toward a direction, both along the axes of the planet.
QString viewpoint(const Frame& frame, const QString& name, const places::Vec& eye, const places::Vec& toward, double half, const QString& key, double ahead = 1000) {
    using places::operator+, places::operator*;
    return "(viewpoint " + name + " (at " + three(frame.inScene(eye), 2) + ") (target " + three(frame.inScene(eye + toward * ahead), 2) + ") (focal-length " + number(12 / std::tan(half)) + ") (key " + key + "))";
}
places::Vec turned(const places::Vec& v, double east) { // around the axis of the planet
    const double c = std::cos(east), s = std::sin(east);
    return {c * v[0] + s * v[2], v[1], c * v[2] - s * v[0]};
}

// The light of the sky has one number in a scene and no color, and Ray counts it from the sun at the start of the scene. While
// the sun is low there, that number gives a sky much too blue or a forest much too dark elsewhere. So the hour goes to the
// nearest one at which the sun has set at the start or stands higher, and not much lower at the place. A Ray that takes the
// sun along the axes of the planet needs none of this.
double clearOf(const sky::Sky& made, double noon, const sky::Spot& at, const Frame& frame) {
    const auto first = spotOf(frame.up);
    const auto height = [&](const sky::Spot& of, double n) { return sky::seen(sky::turned(made, n).sun, of).height; };
    const double wished = height(at, noon);
    for (int k = 0; k <= 360; ++k)
        for (const double n : {noon - k * .25 * degree, noon + k * .25 * degree}) // later first, when the sun is higher
            if (const double is = height(first, n); (is < .9 * degree || is > 15 * degree) && height(at, n) > wished - 3 * degree) return n;
    return noon;
}
constexpr double orbitHeight = 5e6; // as in that scene

// The degrees by which a body is turned around its axis, so that longitude 0 lies in this
// direction. Ray takes the shortest turn from y to the axis first, and z goes along.
double turnOf(const places::Vec& axis, const places::Vec& front) {
    const auto& a = axis;
    const places::Vec zero = a[1] < -1 + 1e-12 ? places::Vec{0, 0, -1} : places::Vec{-a[0] * a[2] / (1 + a[1]), -a[2], 1 - a[2] * a[2] / (1 + a[1])};
    return std::atan2(places::dot(front, places::cross(a, zero)), places::dot(front, zero)) / degree;
}

// What stands in the sky, in the words of Ray. `eye` is where one looks from.
QString inSky(const sky::Sky& now, const looks::Wish& wish, const places::Vec& eye = {}) {
    // From a third of a degree on a body is some pixels wide, and has a face. The map
    // gets about as many pixels as Ray draws of the ball, in a window of usual size.
    const auto wideOf = [](double angle) { return angle < .3 * degree ? 0 : angle < 5 * degree ? 512 : 2048; };
    const auto file = [&](const QString& id, int wide) { return wide && wish.map ? wish.map(id, wide) : QString(); };
    // From the middle of a planet its surface is so much nearer to a ring.
    const double nearer = places::length(eye) > 0 ? 0 : planetRadius;
    QString text;
    for (const auto& o : now.others) {
        const double far = places::length(places::operator-(o.at, eye));
        const auto map = file(o.id, wideOf(2 * o.radius / far));
        text += "(distant \"" + o.id + "\" (at " + three(o.at, 0) + ") (r " + plain(o.radius, 0) + ") (axis " + three(o.axis, 9) + ")";
        if (places::length(o.front) > 0) text += " (turn " + plain(turnOf(o.axis, o.front), 4) + ")";
        // A map holds the whole color.
        text += map.isEmpty() ? " (color " + three(o.color, 5) + ")" : " (picture \"" + map + "\")";
        text += "\n  (light (toward " + three(o.sun, 9) + ") (strength " + plain(o.light, 9) + "))";
        // Ray takes one ring for a body, so of several it is the broadest.
        const sky::Ring* broad = nullptr;
        for (const auto& r : now.rings)
            if (r.about == o.id && r.inner >= o.radius && r.outer + nearer < far && (!broad || r.outer - r.inner > broad->outer - broad->inner)) broad = &r;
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

// A body without ground, seen from space. Everything stands around a camera that is far from
// Ray's own planet, since a scene has to have that planet. It is behind the camera, beside the
// star, so it is small and mostly dark there.
struct Space { sky::Sky now; places::Vec eye, toward; double farther; }; // farther: a true meter against one of the scene
const sky::Other& find(const sky::Sky& now, const QString& id) { return *std::find_if(now.others.begin(), now.others.end(), [&](const auto& o) { return o.id == id; }); }
constexpr double spaceHalf = 31 * degree; // of a lens of 20 mm
std::optional<Space> space(const QJsonArray& bodies, const QString& id) {
    using places::operator+, places::operator*;
    // Ray takes places of a camera up to 100,000 km and flies about 1,200 km in a second out there.
    // So its middle is 8 seconds away and the way around it takes 50, whatever its size.
    constexpr double height = 9e7, away = 1e7, up = 50 * degree;
    auto made = sky::before(bodies, id, away);
    if (!made) return {};
    Space out{std::move(made->sky), coasts.fromMiddle({0, height, 0}), {}, 1 / made->grown};
    // The picture has no horizon, but Ray holds its upper edge to the y of the scene.
    const auto right = coasts.back({1, 0, 0}), top = coasts.back({0, std::cos(up), std::sin(up)}), back = places::cross(right, top);
    const auto turn = [&](places::Vec& v) { v = right * v[0] + top * v[1] + back * v[2]; };
    turn(out.now.sun);
    for (auto& v : out.now.axes) turn(v);
    for (auto& o : out.now.others) turn(o.at), turn(o.axis), turn(o.sun), turn(o.front), o.at = out.eye + o.at;
    out.toward = back * -1;
    return out;
}

constexpr double sunRadius = 109.1, sunKelvin = 5772; // radius in those of the Earth
constexpr double dimmest = .02, brightest = 4, widest = 5; // what a picture can still show, by eye
constexpr double dimmestInSpace = .5, brightestInSpace = 1.5; // where nothing else is lit, a camera sets itself to the one body
// The light of the star at a body, and how a picture can show it.
struct Light {
    bool known = false;
    looks::Sun seen{};
    double strength = 0, size = 0; // against those of the Sun at the Earth
    QStringList said() const {
        if (strength > seen.strength) return {"The light is drawn stronger than it is, or the picture would be black."};
        if (strength < seen.strength) return {"The light is drawn weaker than it is, or the picture would be white."};
        return {};
    }
};
Light lightOf(const QJsonObject& star, double far, double light, bool inSpace) {
    const double kelvin = value(star, "temperature").toDouble(), radius = value(star, "radius").toDouble();
    if (!(kelvin > 0 && radius > 0 && far > 0 && light > 0)) return {};
    const auto seen = looks::sun(kelvin, light);
    return {true, seen, std::clamp(seen.strength, inSpace ? dimmestInSpace : dimmest, inSpace ? brightestInSpace : brightest), radius / sunRadius / far};
}
// The sun of continents.scene is the Sun at the Earth, low and a little warm. This makes it
// the star, which stands `toward` there, along the axes of the planet.
const char* const noSun = "The sun in continents.scene is written in another way than tools/looks knows.";
bool putSun(QString& text, const Frame& frame, const places::Vec& toward, const Light& light, bool free) {
    static const QRegularExpression form(R"(\(sun \(azimuth (\S+)\) \(elevation (\S+)\) \(color (\S+) (\S+) (\S+)\) \(intensity (\S+)\) \(ambient (\S+)\) \(radius (\S+)\) \(haze (\S+)\)\))");
    const auto m = form.match(text);
    if (!m.hasMatch()) return false;
    const auto today = [&](int i) { return m.captured(i).toDouble(); };
    const auto sun = frame.of(toward);
    // `ambient` is the light that the sky throws on clouds, ground and leaves. Ray
    // does not take it from the sun, so it has to follow here. With the 0.34 of
    // the Earth a distant moon had bright clouds before a dark brown sky.
    // A Ray that takes the way to the sun along the axes of the planet counts these numbers for a sun 30 degrees high, about as
    // in that scene. An older one counts them for the ground at the start, where the sun has another height at each hour. So
    // they have to change with it, or the star would not stay the same.
    air::Given given{{today(3) * light.seen.red, today(4) * light.seen.green, today(5) * light.seen.blue}, today(7) * light.strength};
    if (!free) given = air::atStart(given, std::sin(today(2) * degree), sun[1]);
    text.replace(m.captured(0), "(sun " + (free ? "(toward " + three(toward, 9) + ")" : "(azimuth " + plain(std::atan2(sun[0], sun[2]) / degree, 4) + ") (elevation " + plain(std::asin(std::clamp(sun[1], -1., 1.)) / degree, 4) + ")")
        + " (color " + number(given.color[0]) + " " + number(given.color[1]) + " " + number(given.color[2]) + ") (intensity " + number(today(6) * light.strength) + ") (ambient " + number(given.sky)
        + ") (radius " + number(today(8) * std::min(light.size, widest / today(8))) + ") (haze " + m.captured(9) + "))");
    return true;
}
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
    // One without ground shows from space, if this Ray can draw a body there.
    const bool floats = cls == "giant" || cls == "hulled";
    const auto what = id + (cls == "giant" ? " is a giant" : " is hulled in hydrogen");
    if (floats && !wish.sky) return {{}, {}, {}, {}, {}, what + ". This Ray draws only bodies with ground."};
    if (floats && wish.at) return {{}, {}, {}, {}, {}, what + ", so it has no ground to stand on."};

    const auto round = around(body, bodies);
    const auto star = find(bodies, round["parent"].toString());
    const auto light = lightOf(star, value(round, "orbit").toDouble(), value(body, "light").toDouble(), floats);
    if (!light.known) return {{}, {}, {}, {}, {}, "Nothing says how much light reaches " + id + "."};

    QFile file(scenes + "/planet/continents.scene");
    if (!file.open(QIODevice::ReadOnly)) return {{}, {}, {}, {}, {}, "Cannot read " + file.fileName() + "."};
    auto text = QString::fromUtf8(file.readAll());
    text.replace("\"plants.inc\"", "\"" + scenes + "/planet/plants.inc\"");
    if (floats) {
        const auto out = space(bodies, id);
        if (!out) return {{}, {}, {}, {}, {}, "Nothing says where " + id + " stands."};
        // The camera starts there too, so that nothing leads down to the stand-in.
        static const QRegularExpression views(R"(\((camera|viewpoint) .*\)\n?)");
        text.remove(views);
        const auto view = viewpoint(coasts, "orbit", out->eye, out->toward, spaceHalf, "o", 1e5);
        text += view + "\n" + QString(view).replace("(viewpoint orbit", "(camera").remove(QRegularExpression(R"( \(focal-length .*\)(?=\)$))")) + "\n";
        if (wish.names) return {text, {}, {}, {}, {}, {}, {}, false};
        text += "; What is there, where the orbits show it.\n" + inSky(out->now, wish, out->eye) + "(far-lights \"" + lightsFile + "\")\n";
        text.replace(QRegularExpression(R"re(\(snow "([^"]+)"\))re"), "(snow \"" + scenes + "/planet/\\1\")");
        if (!putSun(text, coasts, out->now.sun, light, wish.toward)) return {{}, {}, {}, {}, {}, noSun};
        const double from = places::length(places::operator-(find(out->now, id).at, out->eye)) * out->farther / 1000;
        QStringList said{id + " from space, " + QLocale(QLocale::English, QLocale::UnitedStates).toString(std::round(from / 1000) * 1000, 'f', 0) + " km from its middle. The place is our choice.",
            "Which way its moons stand is made up, as in the orbits, and so are the stars.", "Behind you is Ray's own planet, which does not belong here. Ray has no scene without it."};
        said << light.said();
        return {text, {}, starsOf(out->now, star["seed"].toDouble()), "space around " + id, said, {}, {}, false};
    }
    // Another coast than in that scene, where few clouds stand before a low sun
    // over the sea, so that its color and strength show at a glance.
    static const QRegularExpression coast(R"(\(viewpoint coast .*\))");
    if (!coast.match(text).hasMatch()) return {{}, {}, {}, {}, {}, "continents.scene has no coast any more."};
    // Without a liquid there is no coast. Then it is another planet of Ray, all mountains,
    // and a place on a summit there with an open view, 1.8 m above the ground.
    const auto ground = groundOf(body);
    const bool wet = ground == Ground::Sea || ground == Ground::Frozen, open = ground == Ground::Sea || !wish.bare; // open: water, for all that this Ray can do
    const int percent = seaPercent(body);
    const auto& own = shareOf(percent); // the start and a coast of the planet with that much sea
    const auto frame = wet ? Frame({own.start[0], own.start[1], own.start[2]}) : mountains;
    using places::operator*;
    const places::Vec shore = wet ? sky::up({own.latitude * degree, own.longitude * degree}) * (planetRadius + own.height + 1.8) : sky::up({23.6675 * degree, -156.03979 * degree}) * (planetRadius + 2413.9);
    const auto here = spotOf(shore);
    const auto share = QString::number(percent / 100., 'g', 2);
    const QString surface = wet ? "coast" : "surface";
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
    const auto day = sky::turned(*made, wish.toward ? sky::morning(*made, there, high ? lowAbove : low) : clearOf(*made, sky::morning(*made, there, high ? lowAbove : low), there, frame));
    const auto after = wish.sky && !wish.names ? sky::turned(*made, sky::night(*made, here)) : day;
    const auto& now = dark ? after : day;
    auto drawn = day; // nobody looks at a planet that Ray does not draw
    if (!wish.sky) drawn.others.clear();
    const auto view = wish.names ? sky::View{{}, 21.8 * degree} : sky::byDay(drawn, here, !wet ? sky::seen(day.sun, here).azimuth : percent == usualSea ? 44.4 * degree : 90 * degree);
    text.replace(coast, viewpoint(frame, surface, shore, sky::toward(view.to, here), view.half, "k"));
    // The orbit is above another coast each time, so that the sun stands as high
    // there as it did in that scene, or as high as it gets.
    static const QRegularExpression orbit(R"(\(viewpoint orbit \(at (\S+) (\S+) (\S+)\) \(target (\S+) (\S+) (\S+)\) \(focal-length 30\) \(key o\)\))");
    double over = 0; // how high the sun stands below the orbit
    if (const auto m = orbit.match(text); m.hasMatch()) {
        const auto at = [&](int i) { return places::Vec{m.captured(i).toDouble(), m.captured(i + 1).toDouble(), m.captured(i + 2).toDouble()}; };
        const auto eye = coasts.fromMiddle(at(1)), to = coasts.fromMiddle(at(4));
        const auto below = spotOf(eye);
        const double noon = sky::morning(*made, below, lowAbove), is = std::atan2(now.sun[0], now.sun[2]), east = is - noon;
        over = sky::seen(now.sun, spotOf(turned(eye, east))).height;
        text.replace(m.captured(0), viewpoint(frame, "orbit", turned(eye, east), places::unit(turned(places::operator-(to, eye), east)), 21.8 * degree, "o"));
    }
    if (wish.sky) {
        const auto to = wish.names ? view : sky::byNight(after, here);
        text += viewpoint(frame, "night", shore, sky::toward(to.to, here), to.half, "n") + "\n";
        if (!wish.names) text += "; What stands in its sky, where the orbits show it.\n" + inSky(now, wish) + "(far-lights \"" + lightsFile + "\")\n";
    }
    std::optional<Stand> stand;
    if (wish.at) {
        // From high above straight down, with north above as on a map.
        // Nobody knows where the sea lies there, so without a planet in the sky it is the sun that one looks at.
        const auto to = high ? sky::View{{-90 * degree, 0}, 21.8 * degree} : sky::byDay(drawn, there, sky::seen(now.sun, there).azimuth);
        stand = Stand{!wet ? "1" : percent == usualSea ? "1-plates" : "1-plates-sea" + share, wish.at->latitude, wish.at->longitude, to.to.azimuth / degree, to.to.height / degree, high ? std::optional(orbitHeight) : std::nullopt};
        // Above all mountains, and never quite straight down, which a scene does not allow.
        text += viewpoint(frame, "there", sky::up(there) * (planetRadius + (high ? orbitHeight : 9000)), sky::toward({std::max(to.to.height, -89.9 * degree), to.to.azimuth}, there), to.half, "j") + "\n";
    }
    const auto lights = wish.sky && !wish.names ? starsOf(now, star["seed"].toDouble()) : QString();
    QString table;
    const auto c = groundColor(body).value_or(sky::colorOf(body));
    const auto bare = " (bare " + three({c[0], c[1], c[2]}, 4) + ")";
    constexpr const char *white = "snow 2 2 1000\n1 1\n1 1\n", *none = "snow 2 2 1000\n0 0\n0 0\n";
    if (wet) {
        // A Ray that reads tables of snow has one in this scene, by a name that counts from its folder.
        static const QRegularExpression named(R"re(\(snow "([^"]+)"\))re");
        const auto snowy = named.match(text);
        table = snowy.hasMatch() && !wish.names ? snow(bodies, id) : QString();
        if (table.isEmpty() && !open) table = white;
        static const QRegularExpression sea(R"(\(sea 0\.71 water\))");
        if (!sea.match(text).hasMatch()) return {{}, {}, {}, {}, {}, "The sea in continents.scene is written in another way than tools/looks knows."};
        text.replace(sea, "(sea " + share + " water)");
        if (snowy.hasMatch()) text.replace(snowy.captured(0), "(snow \"" + (table.isEmpty() ? scenes + "/planet/" + snowy.captured(1) : snowFile) + "\")" + cloudsOf(body) + (open ? QString() : bare + " (ice 0.62 0.7 0.78)"));
    } else {
        static const QRegularExpression planet(R"(\(planet .*\))"), home(R"(\(camera .*\))");
        if (!planet.match(text).hasMatch()) return {{}, {}, {}, {}, {}, "continents.scene has no planet any more."};
        table = ground == Ground::Ice ? white : none;
        // An older Ray has no word for bare ground. There it is at least a clearing, though not everywhere.
        const auto look = wish.bare ? bare + ")" : QString(")\n(clear (box -10000000 -10000000 10000000 10000000))");
        text.replace(planet, QString("(planet (seed 1) (snow \"") + snowFile + "\")" + cloudsOf(body) + (wish.air && value(body, "air").toString() == "lost" ? " (air 0)" : "") + look);
        text.replace(home, "(camera (at 0 500 900) (target 200 350 -600))"); // as in planet.scene
    }
    if (!putSun(text, frame, now.sun, light, wish.toward)) return {{}, {}, {}, {}, {}, noSun};
    const auto sunHigh = [&](const sky::Spot& at) {
        const double is = sky::seen(now.sun, at).height / degree;
        return is < 0 ? QString("The sun does not rise there on this day, so ") + (is < -6 ? "it is dark." : "there is only twilight.") : "The hour is our choice: the sun stands " + plain(is, 0) + " degrees high.";
    };
    QStringList said{wet ? "Ray's own planet stands in for " + id + ", with its own size, coasts, " + (open ? "plants, " : "") + "air and weather." : "Ray's own mountains stand in for the ground of " + id + ", on a planet as large as the Earth.",
        wish.at ? sunHigh(there)
        : "The place is our choice: " + (dark ? QString(wet ? "a coast at night" : "a summit at night") + ", at the hour with most to see in the sky."
        : wish.place == "orbit" ? "in orbit, where the sun stands " + plain(over / degree, 0) + " degrees high over the ground below."
        : wish.place == "home" ? "a valley, at the hour when the sun stands low at the " + surface + "."
        : (wet ? "a coast in the morning, with the sun " : "a summit in the morning, with the sun ") + plain(sky::seen(now.sun, here).height / degree, 0) + " degrees high.")};
    said << (now.fixed ? "It always turns one side to " + now.about + "." + (dark ? " So its night is another place than its " + surface + "." : "") : "How far " + id + " has turned is made up, as in the orbits.");
    if (wish.sky && !dark)
        for (const auto& o : now.others)
            if (places::dot(places::unit(o.at), now.sun) > std::cos(std::asin(std::min(1., o.radius / places::length(o.at)))))
                if (o.radius / places::length(o.at) > light.size * .27 * degree) said << o.id + " stands before the star, so it would be dark here. In Ray the day goes on.";
    said << light.said();
    const auto water = value(body, "water").toString();
    if (value(body, "air").toString() == "lost") said << (wish.air ? id + " has no air, so its sky is black by day." : id + " has no air. The sky and the clouds are a stand-in.");
    else if (const auto cloud = value(body, "cloud"); cloud.isDouble()) said << (cloud.toDouble() < .05 ? "Its climate has hardly any clouds. Ray draws a few." : "Clouds cover " + percentOf(cloud.toDouble()) + " of it, as its climate says.");
    if (glows(body) && !open) said << "The ground would glow. Ray cannot draw that yet, so it is painted orange.";
    if (ground == Ground::Ice) said << (water == "frozen" ? "Its water is frozen, so the ground is white all year." : "Its ground is of ice and rock, drawn white.");
    else if (ground == Ground::Rock) said << QString(water.startsWith("boils") ? "Its water boils away, so the ground is bare." : "Its ground is bare rock.") + (wish.bare ? "" : " This Ray gives it the colors of the Earth.");
    else {
        if (!table.isEmpty()) said << "Snow lies where the climate of " + id + " puts it, for more than half of the year.";
        if (ground == Ground::Frozen) said << (open ? "Its water is frozen. In Ray the sea stays open." : "Its water is frozen, and the sea too.");
        const double states = value(body, "sea").toDouble(-1);
        if (states * 100 > mostSea + .5) said << "Its sea covers " + percentOf(states) + " of the ground. In Ray it is 95 %, the most there is.";
        else if (states >= 0 && states * 100 < leastSea - .5) said << "Its sea covers " + percentOf(states) + " of the ground. In Ray it is 3 %, the least there is.";
        else if (states >= 0) said << "Its sea covers " + percentOf(states) + " of the ground, but the coasts are Ray's own.";
    }
    if (wish.sky && (dark || high || wish.place == "orbit")) said << "The stars are made up.";
    return {text, table, lights, wet ? "coasts " + share : "mountains", said, {}, stand};
}
