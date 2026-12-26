// What tools/looks makes of a few bodies. Without a card, and without Ray.
#include "looks.h"
#include "air.h"
#include "ground.h"
#include "shares.h"
#include "../neighborhood/neighborhood.h"
#include "../system/places.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QJsonObject>
#include <QRegularExpression>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>
#include <vector>

static int faults = 0;
static void check(bool good, const char* what) { if (!good) ++faults, printf("FAILED: %s\n", what); }
static QJsonObject v(const QJsonValue& x) { return {{"value", x}}; }

static QJsonArray system(double kelvin, double radius, double orbit, double light, const char* cls = "rock", const char* water = "may be liquid") {
    return {QJsonObject{{"id", "star"}, {"kind", "star"}, {"temperature", v(kelvin)}, {"radius", v(radius)}},
        QJsonObject{{"id", "p1"}, {"kind", "planet"}, {"parent", "star"}, {"class", v(cls)}, {"orbit", v(orbit)}, {"light", v(light)}, {"water", v(water)}, {"air", v("can stay")}, {"sea", v(.11)}},
        QJsonObject{{"id", "p1.m1"}, {"kind", "moon"}, {"parent", "p1"}, {"class", v("rock")}, {"orbit", v(.002)}, {"light", v(light)}, {"air", v("lost")}}};
}
struct Read { double r, g, b, strength, size, sky; };
static Read read(const QString& text) {
    const auto m = QRegularExpression(R"(\(color (\S+) (\S+) (\S+)\) \(intensity (\S+)\) \(ambient (\S+)\) \(radius (\S+)\))").match(text);
    return {m.captured(1).toDouble(), m.captured(2).toDouble(), m.captured(3).toDouble(), m.captured(4).toDouble(), m.captured(6).toDouble(), m.captured(5).toDouble()};
}
static double angleOf(const places::Vec& a, const places::Vec& b) { return std::atan2(places::length(places::cross(a, b)), places::dot(a, b)); }
static bool near(double a, double b) { return std::abs(a - b) <= 1e-3 * std::abs(b); }

// The light of the scene's sun above the air, as Ray works it out: it takes the numbers of the scene as the light at the
// sea below a sun as high as that of the scene. The way through the air is added up here step by step, without the table.
static std::array<double, 3> shareAtSea(double sine) {
    constexpr double radius = 6371000, top = 100000;
    if (sine < .02) sine = .5; // such a sun counts as one at 30 degrees
    const double far = -radius * sine + std::sqrt(radius * radius * sine * sine + top * (2 * radius + top));
    std::array<double, 3> depth{}, out;
    constexpr int steps = 4000;
    for (int k = 0; k < steps; ++k) {
        const double t = far * std::pow((k + .5) / steps, 2), dt = far * (2 * k + 1.) / steps / steps, h = std::sqrt(radius * radius + t * t + 2 * radius * sine * t) - radius;
        const double thin = std::exp(-h / 8000), low = air::haze * std::exp(-h / 1200), ozone = std::max(0., 1 - std::abs(h - 25000) / 15000);
        const double scattered[]{5.802e-6, 13.558e-6, 33.1e-6}, kept[]{1.9e-6, 1.6e-6, .17e-6};
        for (int c = 0; c < 3; ++c) depth[c] += dt * (scattered[c] * thin + low + kept[c] * ozone);
    }
    for (int c = 0; c < 3; ++c) out[c] = std::max(1e-3, std::exp(-depth[c]));
    return out;
}
static double startOf(const QString& text) { return std::sin(QRegularExpression(R"(\(sun \(azimuth \S+\) \(elevation (\S+)\))").match(text).captured(1).toDouble() * places::pi / 180); }
static std::array<double, 3> aboveAir(const QString& text) {
    const auto s = read(text);
    const auto left = shareAtSea(startOf(text));
    return {s.r * s.strength / left[0], s.g * s.strength / left[1], s.b * s.strength / left[2]};
}
static bool alike(const std::array<double, 3>& a, const std::array<double, 3>& b) {
    bool all = true;
    for (int c = 0; c < 3; ++c) all &= std::abs(a[c] / b[c] - 1) < .015;
    return all;
}

int main(int, char** argv) {
    const QString scenes = argv[1];
    const auto earth = looks::scene(system(5772, 109.1, 1, 1), "p1", scenes);
    const auto e = read(earth.text);
    check(earth.refused.isEmpty(), "the Earth gets a scene");
    QFile own(scenes + "/planet/continents.scene");
    check(own.open(QIODevice::ReadOnly), "the scene of Ray");
    const auto its = QString::fromUtf8(own.readAll());
    check(alike(aboveAir(earth.text), aboveAir(its)) && near(e.strength, 3.6) && near(e.size, .27), "the Earth's light is that of continents.scene");
    check(its.contains(QString("(haze %1)").arg(air::haze, 0, 'f', 6)), "with the haze for which the numbers in air.h hold");
    check(air::carried(std::sin(31 * places::pi / 180), std::sin(31 * places::pi / 180)) == air::Light{1, 1, 1}, "and the same height changes nothing");

    // Seed 190 with a star of .6 suns
    const auto cool = looks::scene(system(3900, 66, .993, .132, "rock", "frozen"), "p1", scenes);
    const auto c = read(cool.text);
    check(c.b / c.r < .7 * e.b / e.r && c.g / c.r < e.g / e.r, "a cool star is redder");
    check(c.strength < .132 * e.strength && c.strength > .05 * e.strength, "a cool star sends less of its light as visible light");
    check(c.size < e.size, "a small star is a small disc");
    check(cool.said.join(" ").contains("sea stays open") && !cool.text.contains("(ice "), "ice that Ray cannot show is said");
    // What the water is decides on the ground.
    const looks::Wish can{.sky = true, .bare = true};
    const auto shut = looks::scene(system(3900, 66, .993, .132, "rock", "frozen"), "p1", scenes, can);
    check(shut.ground == earth.ground && shut.text.contains("(sea 0.11 water) (snow \"body.snow\") (weather fair) (cover 0.05) (bare 0.3330 0.2970 0.2700) (ice ") && !shut.said.join(" ").contains("stays open"), "a frozen sea has the same coasts, and nothing grows there");
    check(!looks::scene(system(5772, 109.1, 1, 1), "p1", scenes, can).text.contains("(bare "), "where water is liquid, plants grow");
    for (const auto& [cls, water, white] : {std::tuple{"rock", "boils away", false}, {"rock", "", false}, {"ice and rock", "", true}}) {
        auto dry = system(5772, 109.1, 1, 1, cls, water);
        auto planet = dry[1].toObject();
        planet["sea"] = v(0), dry[1] = planet;
        const auto made = looks::scene(dry, "p1", scenes, can), old = looks::scene(dry, "p1", scenes);
        check(made.ground != earth.ground && !made.text.contains("(sea ") && !made.text.contains("viewpoint coast") && made.text.contains("(viewpoint surface ") && made.text.contains(" (bare "), "dry ground has no sea and no coast");
        check(made.snow == (white ? "snow 2 2 1000\n1 1\n1 1\n" : "snow 2 2 1000\n0 0\n0 0\n"), "ice is white all year, and rock never");
        check(!looks::scene(dry, "p1", scenes, {.sky = true, .bare = true, .air = true}).text.contains("(air 0)"), "a body that keeps air has some");
        check(!old.text.contains("(bare ") && old.text.contains("(clear (box ") && old.ground == made.ground, "a Ray without that word gets a clearing");
        check(made.text.count("(planet ") == 1 && made.text.count("(camera ") == 1, "one planet, and one start");
    }
    check(cool.ground == earth.ground, "another star leaves the ground as it is");
    // What the graph says of color, warmth and clouds.
    const auto with = [&](std::vector<std::pair<const char*, QJsonValue>> values, const char* water = "boils away") {
        auto all = system(5772, 109.1, 1, 1, "rock", water);
        auto planet = all[1].toObject();
        for (const auto& [name, x] : values) planet[name] = v(x);
        all[1] = planet;
        return looks::scene(all, "p1", scenes, can);
    };
    const QJsonArray rust{.12, .08, .04};
    const auto desert = with({{"sea", 0}, {"ground-color", rust}, {"balance", 270}, {"cloud", 0}});
    check(desert.text.contains(" (weather fair) (cover 0.05) (bare 0.1200 0.0800 0.0400)") && !desert.said.join(" ").contains("painted"), "bare ground has the color of the graph");
    check(desert.said.join(" ").contains("hardly any clouds"), "clouds that are not there are said");
    const auto lava = with({{"sea", 0}, {"ground-color", rust}, {"balance", 1776}});
    const auto m = QRegularExpression(R"(\(bare (\S+) (\S+) (\S+)\))").match(lava.text);
    check(m.captured(1).toDouble() == 1 && m.captured(2).toDouble() < .6 && m.captured(3).toDouble() < .1 && lava.said.join(" ").contains("painted orange"), "ground that would glow is orange, and the line says that it is paint");
    check(with({{"sea", 0}, {"ground-color", rust}, {"balance", 1776}, {"warmth", 400}}).text.contains("(bare 0.1200 "), "the warmth of a climate counts before that of the light");
    check(with({{"sea", .7}, {"cloud", .437}, {"ground-color", rust}}, "may be liquid").text.contains("(sea 0.7 water) (snow \"") && with({{"sea", .7}, {"cloud", .437}}, "may be liquid").text.contains("\") (weather fair) (cover 0.44))"), "a sea has the clouds of its climate");
    check(with({{"sea", .7}, {"cloud", 1.}}, "may be liquid").text.contains("(weather fair) (cover 0.95)") && with({{"sea", .7}, {"cloud", 1e-7}}, "frozen").text.contains("(weather fair) (cover 0.05) (bare "), "clouds stay within what Ray takes");
    check(!with({{"sea", .7}}, "may be liquid").text.contains("(cover "), "where nobody knows the clouds, a sea has those of Ray");
    for (const auto& [share, said] : {std::pair{1., " 100 %"}, {.066, " 6.6 %"}, {.71, " 71 %"}, {.0964, " 10 %"}, {.0012, " 0.12 %"}}) check(with({{"sea", share}}, "may be liquid").said.join(" ").contains("Its sea covers" + QString(said) + " of"), "a share is said in plain digits");

    const auto hot = read(looks::scene(system(9000, 200, 2, 3), "p1", scenes).text);
    check(hot.b / hot.r > e.b / e.r, "a hot star is bluer");
    const auto close = looks::scene(system(5772, 109.1, .048, 417), "p1", scenes);
    check(near(read(close.text).strength, 4 * 3.6) && close.said.join(" ").contains("weaker"), "too much light is cut, and said");
    check(read(close.text).size <= 5.001, "the disc has a widest size");
    const auto outside = looks::scene(system(5772, 109.1, 18, .0028), "p1", scenes);
    check(near(read(outside.text).strength, .02 * 3.6) && outside.said.join(" ").contains("stronger"), "too little light is raised, and said");

    for (const auto& one : {c, hot, read(close.text), read(outside.text)}) check(near(one.sky / one.strength, e.sky / e.strength), "the light of the sky follows the star");
    const double carried = air::carriedSky(std::sin(31 * places::pi / 180), startOf(earth.text));
    check(std::abs(e.sky / .34 / carried - 1) < 2e-3, "and at the Earth it is that of continents.scene, as bright as at that hour");

    const auto moon = looks::scene(system(5772, 109.1, 1, 1), "p1.m1", scenes);
    check(near(read(moon.text).size, .27), "a moon sees the star from its planet's place");
    // The sea of the graph, in whole percent, and with it another planet of Ray with a start and a coast of its own.
    for (const auto& [share, words, name] : {std::tuple{.0661, "(sea 0.07 water)", "1-plates-sea0.07"}, {.7096, "(sea 0.71 water)", "1-plates"}, {.004, "(sea 0.01 water)", "1-plates-sea0.01"}, {1., "(sea 0.95 water)", "1-plates-sea0.95"}}) {
        auto all = system(5772, 109.1, 1, 1);
        auto planet = all[1].toObject();
        planet["sea"] = v(share), planet["ground-color"] = v(QJsonArray{.25, .17, .09}), all[1] = planet;
        const auto wet = looks::scene(all, "p1", scenes, {.sky = true, .bare = true, .at = looks::Wish::At{10, 20}});
        check(wet.text.contains(words) && wet.stand->planet == name, "the sea is that of the graph");
        check(!wet.text.contains("(bare ") && wet.said.join(" ").contains("covers 100 % of the ground. In Ray it is 95 %") == (share == 1), "and what Ray cannot draw is said");
        planet["sea"] = v(0), all[1] = planet;
        check(looks::scene(all, "p1", scenes, {.sky = true, .bare = true}).text.contains("(bare 0.2500 0.1700 0.0900)"), "a desert has the color that the graph gives its ground");
    }
    check(looks::shareOf(71).start[0] / 6371000 > .409 && looks::shareOf(71).start[0] / 6371000 < .4098, "the usual sea has the usual start");
    check(moon.said.join(" ").contains("stand-in") && !moon.text.contains("(air "), "a sky that would be black is said");
    const auto black = looks::scene(system(5772, 109.1, 1, 1), "p1.m1", scenes, {.sky = true, .bare = true, .air = true});
    check(black.text.contains(" (air 0) (bare ") && black.said.join(" ").contains("black by day"), "without air the sky is black, if Ray can do that");
    const auto giant = system(5772, 109.1, 5, .04, "giant");
    check(looks::scene(giant, "p1", scenes).refused.contains("only bodies with ground"), "a Ray without other bodies cannot show a giant");
    check(looks::scene(giant, "p1", scenes, {.sky = true, .at = looks::Wish::At{10, 20}}).refused.contains("no ground"), "nobody can stand on a giant");
    check(!looks::scene(system(5772, 109.1, 1, 1), "star", scenes).refused.isEmpty(), "a star has no ground");
    check(!looks::scene(system(5772, 109.1, 1, 1), "p7", scenes).refused.isEmpty(), "a body that is not there");
    // The hour: a low sun in the morning, wherever the orbits tab has the star.
    const auto place = [](const QString& text, const QString& name) {
        const auto m = QRegularExpression("\\(viewpoint " + name + R"( \(at (\S+) (\S+) (\S+)\) \(target (\S+) (\S+) (\S+)\))").match(text);
        std::array<places::Vec, 2> out{};
        for (int k = 0; k < 6; ++k) out[size_t(k / 3)][size_t(k % 3)] = m.captured(k + 1).toDouble();
        return out;
    };
    const auto sunOf = [](const QString& text) { // along the axes of the scene
        const auto m = QRegularExpression(R"(\(sun \(azimuth (\S+)\) \(elevation (\S+)\))").match(text);
        const double a = m.captured(1).toDouble() * places::pi / 180, e = m.captured(2).toDouble() * places::pi / 180;
        return places::Vec{std::cos(e) * std::sin(a), std::sin(e), std::cos(e) * std::cos(a)};
    };
    const auto high = [](const places::Vec& v, const places::Vec& eye) { return std::asin(places::dot(places::unit(v), places::unit({eye[0], eye[1] + 6371000, eye[2]}))) * 180 / places::pi; };
    // Snow, for a system that the generator printed with its climates. What is worked
    // out here again has to be the climate that it printed.
    QJsonArray kept;
    for (QFile file(argv[2]); file.open(QIODevice::ReadOnly);) {
        for (const auto& line : file.readAll().split('\n')) if (const auto b = QJsonDocument::fromJson(line).object(); b.contains("kind")) kept << b;
        break;
    }
    // A planet between its moon and the star. The name says where a moon stands, so one is looked for behind its planet.
    {
        QJsonArray line = system(5772, 109.1, 1, 1);
        places::Path planet, moon;
        places::invent(planet, "p1");
        double apart = 4;
        QString name;
        for (int k = 1; k < 200 && apart > .5; ++k) {
            name = QString("p1.m%1").arg(k), moon = {}, places::invent(moon, name.toStdString());
            apart = angleOf(moon.body(), planet.body());
        }
        const double far = .002;
        auto big = line[1].toObject(), small = line[2].toObject();
        // As large as it takes to reach the line, and then a little smaller.
        for (const double share : {1.05, .95}) {
            big["radius"] = v(share * std::sin(apart) * far * 149597870.7 / 6371), small["radius"] = v(.3), small["id"] = name, line[1] = big, line[2] = small;
            const bool said = looks::scene(line, name, scenes, {.sky = true}).said.join(" ").contains("p1 stands before the star");
            check(said == (share > 1), "a planet before the star is said, and only then");
        }
    }
    int climates = 0;
    for (const auto& b : kept) {
        const auto body = b.toObject();
        const bool known = body["warmth"].toObject()["value"].isDouble();
        const auto table = looks::snow(kept, body["id"].toString());
        check(table.isEmpty() == !known, "a table for a body with a climate, and only then");
        if (!known) continue;
        ++climates;
        // The lowest height from which snow lies all year is the printed snow line.
        QStringList rows;
        for (const auto& row : table.split('\n')) if (!row.isEmpty() && row[0] != '#') rows << row;
        const auto lines = body["snow-line"].toObject()["value"].toArray();
        check(rows.size() == 20 && rows[0] == "snow 19 25 500" && lines.size() == 19, "the table has 19 latitudes");
        for (int i = 0; i < 19 && i + 1 < rows.size(); ++i) {
            const auto shares = rows[i + 1].split(' ');
            check(shares.size() == 25, "and 25 heights");
            int first = 0;
            while (first < shares.size() && shares[first] != "1") ++first;
            const double printed = lines[i].isDouble() ? lines[i].toDouble() : 1e9;
            check(first == 25 ? printed > 11999 : printed <= 500 * first + 1 && printed >= 500 * (first - 1) - 1, "snow stays where the climate printed it");
        }
    }
    check(climates > 0, "the kept system has a climate");

    // The sky, against the numbers of tools/system/places.h, by what does not depend
    // on how the body one stands on is turned: the angles between all of them.
    const auto standsAt = [&](const QString& id) {
        places::Vec at{};
        for (QString of = id; !of.isEmpty();) {
            QJsonObject b;
            for (const auto& one : kept) if (one.toObject()["id"] == of) b = one.toObject();
            const auto is = [&](const char* name) { return b[name].toObject()["value"].toDouble(); };
            if (!b["parent"].toString().isEmpty()) {
                places::Path p;
                p.size = is("orbit") * 149597870700., p.eccentricity = is("eccentricity"), p.lean = is("inclination") * places::pi / 180;
                places::invent(p, of.toStdString());
                at = places::operator+(at, p.body());
            }
            of = b["parent"].toString();
        }
        return at;
    };
    const auto angle = [](const places::Vec& a, const places::Vec& b) { return angleOf(a, b) * 180 / places::pi; };
    for (const QString id : {"p12", "p6", "p3", "p4.m1", "p13.m1"}) {
        const auto day = looks::scene(kept, id, scenes, {.sky = true}), night = looks::scene(kept, id, scenes, {.sky = true, .place = "night"});
        const bool wet = day.text.contains("viewpoint coast");
        check(wet == (id == "p12" || id == "p6" || id == "p3"), "a coast only where there is a sea");
        const auto shore = place(day.text, wet ? "coast" : "surface")[0], sun = sunOf(day.text);
        // Where the scene has its start on Ray's planet, in degrees north and east.
        const auto body = [&] { for (const auto& b : kept) if (b.toObject()["id"] == id) return b.toObject(); return QJsonObject(); }();
        const auto& own = looks::shareOf(looks::seaPercent(body));
        const auto home = places::unit({own.start[0], own.start[1], own.start[2]});
        const double startNorth = wet ? std::asin(home[1]) * 180 / places::pi : 43.69883, startEast = wet ? std::atan2(home[0], home[2]) * 180 / places::pi : -10.04356;
        check(high(sun, shore) > 7.4 && high(sun, shore) < 28, "the sun stands low at the coast");
        // A Ray that takes the sun along the axes of the planet gets the hour that was meant, and the plain numbers.
        const auto free = looks::scene(kept, id, scenes, {.sky = true, .toward = true});
        const auto way = QRegularExpression(R"(\(sun \(toward (\S+) (\S+) (\S+)\) \(color)").match(free.text);
        const auto spot = [&](const places::Vec& v) { // from the scene to the axes of the planet
            const double n = startNorth * places::pi / 180, e = startEast * places::pi / 180, ahead = v[1] * std::cos(n) + v[2] * std::sin(n);
            return places::Vec{ahead * std::sin(e) + v[0] * std::cos(e), v[1] * std::sin(n) - v[2] * std::cos(n), ahead * std::cos(e) - v[0] * std::sin(e)};
        };
        check(std::abs(angle({way.captured(1).toDouble(), way.captured(2).toDouble(), way.captured(3).toDouble()}, spot({shore[0], shore[1] + 6371000, shore[2]})) - 79.6) < .01, "the sun stands 10.4 degrees high at the coast");
        check(near(read(free.text).sky / read(free.text).strength, .34 / 3.6), "with the light of the sky as in continents.scene");
        check(high(sunOf(night.text), shore) < -16 + .01, "and well below the horizon at night");
        check(place(night.text, "night")[0] == shore, "the night is at the same coast");
        check(std::abs(high(sunOf(night.text), place(night.text, "orbit")[0]) - high(sun, place(day.text, "orbit")[0])) < .01, "the orbit has light at any hour");
        const auto above = looks::scene(kept, id, scenes, {.sky = true, .place = "orbit"});
        check(above.text == day.text && above.said.join(" ").contains(QString("stands %1 degrees high over the ground").arg(high(sun, place(day.text, "orbit")[0]), 0, 'f', 0)), "the words about the orbit are those of the orbit");
        // How high the sun stands at a place, from the scene.
        const auto sunAt = [&](const QString& text, double north, double east) {
            const auto v = sunOf(text);
            const double n = north * places::pi / 180, e = east * places::pi / 180, n0 = startNorth * places::pi / 180, e0 = startEast * places::pi / 180, ahead = v[1] * std::cos(n0) + v[2] * std::sin(n0);
            return std::asin(places::dot({ahead * std::sin(e0) + v[0] * std::cos(e0), v[1] * std::sin(n0) - v[2] * std::cos(n0), ahead * std::cos(e0) - v[0] * std::sin(e0)}, {std::cos(n) * std::sin(e), std::sin(n), std::cos(n) * std::cos(e)})) * 180 / places::pi;
        };
        // Any other place has its own morning, by the same rule.
        for (const auto& [north, east] : {std::pair{31.5, -14.}, {-33.8, 152.5}, {5.3, -179.5}}) {
            const auto ground = looks::scene(kept, id, scenes, {.sky = true, .at = looks::Wish::At{north, east}});
            const auto over = looks::scene(kept, id, scenes, {.sky = true, .at = looks::Wish::At{north, east, true}});
            const double n = north * places::pi / 180, e = east * places::pi / 180, n0 = startNorth * places::pi / 180, e0 = startEast * places::pi / 180;
            const places::Vec up{std::cos(n) * std::sin(e), std::sin(n), std::cos(n) * std::cos(e)};
            // From the axes of the scene to those of the planet.
            const auto from = [&](const places::Vec& v) {
                const double ahead = v[1] * std::cos(n0) + v[2] * std::sin(n0);
                return places::Vec{ahead * std::sin(e0) + v[0] * std::cos(e0), v[1] * std::sin(n0) - v[2] * std::cos(n0), ahead * std::cos(e0) - v[0] * std::sin(e0)};
            };
            const auto eye = place(ground.text, "there")[0], above = place(over.text, "there")[0];
            const auto middle = [&](places::Vec v) { v[1] += 6371000; return from(v); };
            check(angle(middle(eye), up) < 1e-3 && angle(middle(above), up) < 1e-3 && std::abs(places::length(middle(above)) - 11371000) < 1, "the camera is above the place");
            check(ground.stand && !ground.stand->height && over.stand->height == 5e6 && over.stand->pitch == -90 && over.stand->heading == 0, "on the ground, or high above and straight down");
            const auto s = from(sunOf(ground.text));
            const double height = std::asin(places::dot(s, up)) * 180 / places::pi, most = 90 - std::abs(north - std::asin(s[1]) * 180 / places::pi);
            check(height > std::min(10.4, most) - 3.01 && height < 28, "the sun is low there too, or as high as it gets");
            check(places::dot(s, places::Vec{std::cos(e), 0, -std::sin(e)}) > -1e-6, "and in the east");
            const auto said = ground.said.join(" ");
            check(said.contains(height > 0 ? "The hour is our choice" : "The sun does not rise there"), "the hour is said, or that the sun stays down");
            // The sun stands in the picture: upright above its middle, but for a moon with its planet in the sky.
            const auto bare = looks::scene(kept, id, scenes, {.at = looks::Wish::At{north, east}}); // for a Ray without other bodies, which has no planet to look at
            const auto look = place(id.contains('.') ? bare.text : ground.text, "there");
            check(!bare.text.contains("(distant ") && bare.stand->pitch == 4, "a Ray that draws no planet does not look up at one");
            const auto ahead = from(places::unit(places::operator-(look[1], look[0]))), east_ = places::Vec{std::cos(e), 0, -std::sin(e)};
            const auto azimuth = [&](const places::Vec& v) { return std::atan2(places::dot(v, east_), places::dot(v, places::cross(up, east_))); };
            check(std::abs(std::remainder(azimuth(ahead) - azimuth(s), 2 * places::pi)) < 1e-3, "one looks toward the sun");
        }
        // The star stays the same above the air, wherever the sun stands at the start: below the horizon, low, or high.
        if (id == "p12" || id == "p4.m1") {
            const auto same = aboveAir(day.text);
            int down = 0, low = 0, high = 0;
            double most = 0;
            for (int north = -60; north <= 75; north += 45)
                for (int east = -180; east < 180; east += 30)
                    for (const bool orbit : {false, true}) {
                        const auto one = looks::scene(kept, id, scenes, {.sky = true, .at = looks::Wish::At{double(north), double(east), orbit}});
                        const double start = startOf(one.text);
                        ++(start < .02 ? down : start < .258 ? low : high);
                        if (!orbit) most = std::max(most, one.stand ? std::abs(sunAt(one.text, north, east)) : 90);
                        check(alike(aboveAir(one.text), same), "one star has one light above the air at every hour");
                        const auto is = air::sky(start), was = air::sky(std::sin(31 * places::pi / 180));
                        const double sky = read(one.text).sky / read(one.text).strength * 3.6 / .34;
                        check(sky * was[2] / is[2] < 1.51 && sky * was[1] / is[1] < 1.01, "no hour has a sky that is much too blue or too bright");
                    }
            check(down > 5 && high > 5 && !low, "the sun has set at the start, or stands well above the horizon");
            printf("%s: at a place on the ground the sun stands %.0f degrees high at most\n", qPrintable(id), most);
            check(alike(aboveAir(night.text), same), "the night has the same star");
        }
        check(!looks::scene(kept, id, scenes).text.contains("(distant "), "an older Ray gets no body that it does not know");
        const auto here = standsAt(id);
        double worst = 0, wrong = 0, mirrored = 0;
        for (const auto& text : {day.text, night.text}) {
            std::vector<std::pair<QString, places::Vec>> all;
            const QRegularExpression form(R"re(\(distant "(\S+)" \(at (\S+) (\S+) (\S+)\) \(r (\S+)\))re");
            for (auto m = form.globalMatch(text); m.hasNext();) {
                const auto one = m.next();
                all.push_back({one.captured(1), {one.captured(2).toDouble(), one.captured(3).toDouble(), one.captured(4).toDouble()}});
                const auto way = places::operator-(standsAt(one.captured(1)), here);
                double r = 0;
                for (const auto& b : kept) if (b.toObject()["id"] == one.captured(1)) r = b.toObject()["radius"].toObject()["value"].toDouble() * 6371000;
                wrong = std::max(wrong, std::abs(one.captured(5).toDouble() / places::length(all.back().second) / (r / places::length(way)) - 1));
            }
            check(all.size() == 14, "all other bodies of the system are there");
            // The sun counts from the start of the scene.
            const double north = startNorth * places::pi / 180, east = startEast * places::pi / 180;
            const auto s = sunOf(text);
            const double ahead = s[1] * std::cos(north) + s[2] * std::sin(north), over = s[1] * std::sin(north) - s[2] * std::cos(north);
            const places::Vec star{ahead * std::sin(east) + s[0] * std::cos(east), over, ahead * std::cos(east) - s[0] * std::sin(east)};
            const auto way = [&](size_t i) { return places::unit(places::operator-(standsAt(all[i].first), here)); };
            const auto toStar = places::unit(places::operator*(here, -1));
            for (size_t i = 0; i < all.size(); ++i) {
                const auto a = places::unit(all[i].second), b = places::unit(all[(i + 1) % all.size()].second);
                worst = std::max({worst, std::abs(angle(a, b) - angle(way(i), way((i + 1) % all.size()))), std::abs(angle(a, star) - angle(way(i), toStar))});
                // Left and right: a mirror keeps the angles and changes this sign.
                mirrored = std::max(mirrored, std::abs(places::dot(places::cross(a, b), star) - places::dot(places::cross(way(i), way((i + 1) % all.size())), toStar)));
            }
        }
        // The stars around, the light of each body, and the side that it turns to what it circles.
        const auto vector = [](const QRegularExpressionMatch& m, int from) { return places::Vec{m.captured(from).toDouble(), m.captured(from + 1).toDouble(), m.captured(from + 2).toDouble()}; };
        double lit = 0, faced = 0, starred = 0;
        const auto stars = neighborhood::of(190).stars;
        const auto lights = night.lights.split('\n');
        check(lights.size() > 5000 && night.text.contains("(far-lights \"sky.lights\")") && looks::scene(kept, id, scenes).lights.isEmpty(), "the night has its stars");
        const QRegularExpression whole(R"re(\(distant "(\S+)" \(at (\S+) (\S+) (\S+)\) \(r \S+\) \(axis (\S+) (\S+) (\S+)\)(?: \(turn (\S+)\))?.*\n.*\(light \(toward (\S+) (\S+) (\S+)\) \(strength ([^\s)]+)\))re");
        int turned = 0;
        for (auto m = whole.globalMatch(night.text); m.hasNext();) {
            const auto one = m.next();
            const auto there = standsAt(one.captured(1)), way = places::operator-(there, here), at = vector(one, 2);
            lit = std::max({lit, std::abs(angle(vector(one, 9), at) - angle(places::operator*(there, -1), way)), std::abs(one.captured(12).toDouble() * places::dot(there, there) / places::dot(here, here) - 1)});
            for (int k = 0; k < 40; ++k) {
                const auto v = lights[k + 1].split(' ', Qt::SkipEmptyParts);
                starred = std::max(starred, std::abs(angle({v[0].toDouble(), v[1].toDouble(), v[2].toDouble()}, at) - angle(stars[size_t(k)].toward, way)));
            }
            QString around;
            for (const auto& b : kept) if (b.toObject()["id"] == one.captured(1)) around = b.toObject()["parent"].toString();
            if (one.captured(8).isEmpty() || around == id) continue;
            // Longitude 0 as docs/scene-format.md of Ray has it: y goes to the axis by the shortest way, z comes along, and then `turn` to the east.
            const auto a = vector(one, 5), side = places::unit(places::cross({0, 1, 0}, a));
            const double by = std::acos(a[1]), c = std::cos(by), s = std::sin(by), t = one.captured(8).toDouble() * places::pi / 180;
            using places::operator+, places::operator*;
            const auto spin = [&](const places::Vec& v, const places::Vec& n, double c, double s) { return v * c + places::cross(n, v) * s + n * (places::dot(n, v) * (1 - c)); };
            const auto zero = spin(spin({0, 0, 1}, side, c, s), a, std::cos(t), std::sin(t));
            // It looks along the equator, so it misses a parent that stands north or south of that.
            const auto to = places::operator-(standsAt(around), there);
            const auto axis = [&] { places::Path p; for (const auto& b : kept) if (b.toObject()["id"] == one.captured(1)) p.lean = b.toObject()["inclination"].toObject()["value"].toDouble() * places::pi / 180; places::invent(p, one.captured(1).toStdString()); return places::axisOf(p, 0); }();
            const auto flat = places::operator-(to, axis * places::dot(to, axis));
            faced = std::max(faced, std::abs(angle(zero, at) - angle(flat, way))), ++turned;
        }
        check(lit < 1e-3, "each body has the light of the star from its own place");
        check(starred < 1e-3, "the stars stand where the neighborhood has them");
        check(turned > 3 && faced < .01, "a moon turns its face to its planet");
        check(worst < 1e-3, "the bodies and the star stand as far apart as in the orbits");
        check(mirrored < 1e-4, "and the sky is not mirrored");
        check(wrong < 1e-3, "and look as large as they are");
    }

    // A giant from space, and one with a ring and without a moon.
    auto ringed = system(5772, 109.1, 5, .04, "hulled");
    {
        auto planet = ringed[1].toObject();
        planet["radius"] = v(4), planet["albedo"] = v(.4), planet["tilt"] = v(130), ringed[1] = planet;
        ringed[2] = QJsonObject{{"id", "p1.r1"}, {"kind", "ring"}, {"parent", "p1"}, {"class", v("ice and rock")}, {"inner", v(45000)}, {"outer", v(60000)}};
    }
    for (const auto& [all, id] : {std::pair{kept, QString("p4")}, {ringed, QString("p1")}}) {
        QStringList drawn;
        const auto made = looks::scene(all, id, scenes, {.sky = true, .map = [&](const QString& of, int) { return drawn << of, "map-" + of; }});
        check(made.refused.isEmpty() && !made.home && !made.text.contains("viewpoint coast") && made.text.count("(viewpoint ") == 1 && made.text.count("(camera ") == 1, "from space there is one place");
        check(looks::scene(all, id, scenes, {.names = true, .sky = true}).text.contains("(viewpoint orbit "), "and its name is orbit");
        check(drawn.contains(id), "the giant has its face");
        const auto [eye, target] = place(made.text, "orbit");
        const auto ahead = places::unit(places::operator-(target, eye));
        double most = 0;
        for (int k = 0; k < 3; ++k) most = std::max({most, std::abs(eye[k]), std::abs(target[k])});
        check(most < 1e8, "Ray takes a camera only up to 100,000 km");
        check(made.text.contains(QRegularExpression(R"(\(camera \(at \S+ \S+ \S+\) \(target \S+ \S+ \S+\)\)\n)")), "and it starts there");
        // From the middle of Ray's planet along its axes to the scene, and to the eye.
        const double n = 29.3039 * places::pi / 180, e = 27.9987 * places::pi / 180;
        const auto turned = [&](const places::Vec& a) {
            const double south = a[0] * std::sin(e) + a[2] * std::cos(e);
            return places::Vec{a[0] * std::cos(e) - a[2] * std::sin(e), south * std::cos(n) + a[1] * std::sin(n), south * std::sin(n) - a[1] * std::cos(n)};
        };
        std::map<QString, std::pair<places::Vec, double>> seen;
        const QRegularExpression form(R"re(\(distant "(\S+)" \(at (\S+) (\S+) (\S+)\) \(r (\S+)\))re");
        for (auto m = form.globalMatch(made.text); m.hasNext();) {
            const auto one = m.next();
            auto at = turned({one.captured(2).toDouble(), one.captured(3).toDouble(), one.captured(4).toDouble()});
            at[1] -= 6371000;
            seen[one.captured(1)] = {places::operator-(at, eye), one.captured(5).toDouble()};
        }
        check(seen.size() == (id == "p4" ? 15 : 1), "all bodies are there, the giant too");
        const auto [to, r] = seen[id];
        const double far = places::length(to), wide = std::asin(r / far) * 180 / places::pi;
        check(angle(to, ahead) < .1, "the camera looks at the giant");
        check(id == "p4" ? std::abs(wide - 20) < .01 : std::abs(std::asin(60000. / 6371 / 4 * r / far) * 180 / places::pi - 30) < .01, "the giant or its ring fills the picture");
        check(std::abs(angle(sunOf(made.text), places::operator*(to, -1)) - 60) < .1, "three quarters of it have light");
        check(angle({0, -eye[1] - 6371000, 0}, ahead) > 90, "Ray's own planet is behind the camera");
        check(near(read(made.text).strength, .5 * 3.6) && made.said.join(" ").contains("stronger"), "a dark giant is drawn brighter, and that is said");
        check(made.said.join(" ").contains("Behind you is Ray's own planet"), "what does not belong there is said");
        if (id != "p4") {
            check(made.text.contains(QRegularExpression(R"re(\(rings \(inner \d+\) \(outer \d+\) \(picture "map-p1.r1"\)\))re")), "the ring is there");
            continue;
        }
        // All others stand around it as in the orbits: the same lengths between them, but for one factor.
        const double grown = r / (10.7541 * 6371000);
        double worst = 0;
        for (const auto& [a, one] : seen)
            for (const auto& [b, two] : seen)
                if (a < b) worst = std::max(worst, std::abs(places::length(places::operator-(one.first, two.first)) / places::length(places::operator-(standsAt(a), standsAt(b))) / grown - 1));
        check(worst < 1e-4, "the bodies stand as in the orbits");
        double side = 0;
        const auto star = places::operator*(standsAt("p4"), -1);
        for (const QString m : {"p4.m1", "p4.m2", "p4.m3"}) {
            const auto here = places::unit(places::operator-(seen[m].first, to)), there = places::unit(places::operator-(standsAt(m), standsAt("p4")));
            side = std::max(side, std::abs(angle(here, sunOf(made.text)) - angle(there, star)));
            const auto next = places::unit(seen["p12"].first), way = places::unit(places::operator-(standsAt("p12"), standsAt("p4")));
            side = std::max(side, 60 * std::abs(places::dot(places::cross(here, sunOf(made.text)), next) - places::dot(places::cross(there, places::unit(star)), way)));
        }
        check(side < .1, "with the star on the right side, and not mirrored");
    }

    // A Ray that reads such tables has one in its own scene.
    QTemporaryDir other;
    QDir(other.path()).mkdir("planet");
    QFile from(scenes + "/planet/continents.scene"), to(other.filePath("planet/continents.scene"));
    check(from.open(QIODevice::ReadOnly) && to.open(QIODevice::WriteOnly), "a folder of scenes");
    auto text = QString::fromUtf8(from.readAll()).remove(QRegularExpression(R"re( \(snow "[^"]+"\))re"));
    to.write(text.toUtf8()), to.close();
    const auto none = looks::scene(kept, "p12", other.path());
    check(none.snow.isEmpty() && !none.text.contains("(snow ") && none.refused.isEmpty(), "a Ray without tables gets none");
    check(to.open(QIODevice::WriteOnly) && to.write(text.replace("water))", "water) (snow \"earth.snow\"))").toUtf8()) > 0, "another scene"), to.close();
    const auto snowy = looks::scene(kept, "p12", other.path());
    check(!snowy.snow.isEmpty() && snowy.text.contains("(snow \"body.snow\")") && !snowy.text.contains("earth.snow"), "a Ray with tables gets that of the body");
    check(looks::scene(kept, "p12", other.path(), {.names = true}).snow.isEmpty(), "but not for a question");
    check(looks::scene(system(5772, 109.1, 1, 1), "p1", other.path()).text.contains("(snow \"" + other.path() + "/planet/earth.snow\")"), "without a climate it keeps the table of its scene");
    printf(faults ? "%d checks failed\n" : "all checks passed\n", faults);
    return faults != 0;
}
