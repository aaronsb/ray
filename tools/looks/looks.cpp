#include "looks.h"
#include "../climate/table.h"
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

// The same causes as in tools/climate/rows.cpp, read from what the generator printed.
QString looks::snow(const QJsonArray& bodies, const QString& id) {
    const auto body = find(bodies, id), round = around(body, bodies);
    if (!value(body, "warmth").isDouble()) return {};
    const auto of = [&](const char* name) { return value(body, name).toDouble(); };
    climate::Body b;
    b.period = value(round, "period").toDouble(), b.eccentricity = value(round, "eccentricity").toDouble();
    b.light = of("light"), b.tilt = of("tilt"), b.day = of("day"), b.gravity = of("gravity"), b.faces = !value(body, "sun-day").isDouble();
    b.pressure = of("pressure");
    if (b.pressure > 0) b.nitrogen = of("nitrogen"), b.carbonDioxide = of("carbon-dioxide"), b.methane = of("methane"), b.airWeight = of("air-weight");
    b.sea = of("sea"), b.volcanoes = of("volcanoes"), b.warm = value(body, "start").toString() == "warm";
    if (const auto of = value(body, "sea-of"); of.isString()) b.falls = of.toString().toStdString();
    const auto all = climate::climateOf(b);
    return all.outside.empty() ? QString::fromStdString(climate::snowTable(all)) : QString();
}

looks::Scene looks::scene(const QJsonArray& bodies, const QString& id, const QString& scenes, bool withSnow) {
    const auto body = find(bodies, id);
    if (body.isEmpty()) return {{}, {}, {}, {}, "There is no " + id + "."};
    const auto kind = body["kind"].toString(), cls = value(body, "class").toString();
    if (kind != "planet" && kind != "moon") return {{}, {}, {}, {}, id + " is a " + kind + ". Ray has no ground for it."};
    if (cls == "giant" || cls == "hulled") return {{}, {}, {}, {}, id + (cls == "giant" ? " is a giant" : " is hulled in hydrogen") + ". Ray draws only bodies with ground."};

    const auto round = around(body, bodies);
    const auto star = find(bodies, round["parent"].toString());
    const double kelvin = value(star, "temperature").toDouble(), radius = value(star, "radius").toDouble();
    const double far = value(round, "orbit").toDouble(), light = value(body, "light").toDouble();
    if (!(kelvin > 0 && radius > 0 && far > 0 && light > 0)) return {{}, {}, {}, {}, "Nothing says how much light reaches " + id + "."};

    QFile file(scenes + "/planet/continents.scene");
    if (!file.open(QIODevice::ReadOnly)) return {{}, {}, {}, {}, "Cannot read " + file.fileName() + "."};
    auto text = QString::fromUtf8(file.readAll());
    text.replace("\"plants.inc\"", "\"" + scenes + "/planet/plants.inc\"");
    // Another coast than in that scene, where few clouds stand before a low sun
    // over the sea, so that its color and strength show at a glance.
    static const QRegularExpression coast(R"(\(viewpoint coast .*\))");
    if (!coast.match(text).hasMatch()) return {{}, {}, {}, {}, "continents.scene has no coast any more."};
    text.replace(coast, "(viewpoint coast (at 1040358.63 -9890966.04 -5207420.87) (target 1039626.55 -9890531.97 -5207945.88) (focal-length 30) (key k))");
    // A Ray that reads tables of snow has one in this scene, by a name that counts from its folder.
    static const QRegularExpression named(R"re(\(snow "([^"]+)"\))re");
    const auto own = named.match(text);
    const auto table = own.hasMatch() && withSnow ? snow(bodies, id) : QString();
    if (own.hasMatch()) text.replace(own.captured(0), "(snow \"" + (table.isEmpty() ? scenes + "/planet/" + own.captured(1) : snowFile) + "\")");
    // The sun of that scene is the Sun at the Earth, low and a little warm.
    static const QRegularExpression form(R"(\(sun \(azimuth (\S+)\) \(elevation (\S+)\) \(color (\S+) (\S+) (\S+)\) \(intensity (\S+)\) \(ambient (\S+)\) \(radius (\S+)\) \(haze (\S+)\)\))");
    const auto m = form.match(text);
    if (!m.hasMatch()) return {{}, {}, {}, {}, "The sun in continents.scene is written in another way than tools/looks knows."};
    const auto today = [&](int i) { return m.captured(i).toDouble(); };

    const auto seen = sun(kelvin, light);
    const double strength = std::clamp(seen.strength, dimmest, brightest);
    const double size = std::min(radius / sunRadius / far, widest / today(8));
    text.replace(m.captured(0), "(sun (azimuth " + m.captured(1) + ") (elevation " + m.captured(2) + ") (color " + number(today(3) * seen.red) + " " + number(today(4) * seen.green)
        + " " + number(today(5) * seen.blue) + ") (intensity " + number(today(6) * strength) + ") (ambient " + m.captured(7) + ") (radius " + number(today(8) * size) + ") (haze " + m.captured(9) + "))");

    QStringList said{"Ray's own planet stands in for " + id + ", with its own size, coasts, plants, air and weather.", "The hour and the place are our choice: a coast with a low sun."};
    if (strength > seen.strength) said << "The light is drawn stronger than it is, or the picture would be black.";
    if (strength < seen.strength) said << "The light is drawn weaker than it is, or the picture would be white.";
    if (value(body, "air").toString() == "lost") said << id + " has no air. Its sky would be black.";
    const auto water = value(body, "water").toString();
    if (!table.isEmpty()) said << "Snow lies where the climate of " + id + " puts it, for more than half of the year.";
    if (water == "frozen") said << (!table.isEmpty() ? "Its water is frozen. In Ray the sea stays open." : "Its water is frozen. Ray cannot show the ice.");
    else if (water.startsWith("boils")) said << "Its water boils away. Ray still shows a sea.";
    else if (value(body, "sea").isDouble() && value(body, "sea").toDouble() <= 0) said << "It has no sea. Ray still shows one.";
    else if (value(body, "sea").isDouble()) said << "Its sea covers " + percent(value(body, "sea").toDouble()) + " of the ground. In Ray it is 71 %.";
    return {text, table, "continents", said, {}};
}
