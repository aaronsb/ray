// Which ground of Ray stands in for that of a body. Whoever draws a map of it has to
// ask here too, or the map and Ray show two different worlds (tools/regions).
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include "../system/glow.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace looks {
enum class Ground {
    Sea,  // coasts of plates, with plants, clouds and water. Only where water stays liquid
    Frozen, // the same coasts around a sea of ice, without plants
    Ice,  // dry mountains, white all year
    Rock, // dry mountains, bare
};
inline Ground groundOf(const QJsonObject& body) {
    const auto of = [&](const char* name) -> QJsonValue { return body[name].toObject()["value"]; }; // here and below not auto, which would be a reference into an object that is gone
    const auto water = of("water").toString();
    const auto sea = of("sea");
    if (water == "may be liquid" && !(sea.isDouble() && sea.toDouble() <= 0)) return Ground::Sea;
    if (water == "frozen" && sea.toDouble() > 0) return Ground::Frozen;
    return water == "frozen" || of("class").toString() == "ice and rock" ? Ground::Ice : Ground::Rock;
}

// How many percent of the ground lie under the sea in Ray. Each has a planet of its own there, with
// other coasts (shares.h). Above 95 Ray may find no dry place to start,
// and below 3 the sea lies deeper than an address there can say, so no place could be found on the ground.
constexpr int usualSea = 71, leastSea = 3, mostSea = 95;
inline int seaPercent(const QJsonObject& body) {
    const QJsonValue sea = body["sea"].toObject()["value"];
    return sea.isDouble() ? std::clamp(int(std::lround(100 * sea.toDouble())), leastSea, mostSea) : usualSea;
}

// Rock melts between some 1000 and 1500 K and glows, but Ray's ground has no light of its own.
// So it is painted in that color, which is a stand-in: such paint is dark at night.
inline bool glows(const QJsonObject& body) {
    const auto of = [&](const char* name) -> QJsonValue { return body[name].toObject()["value"]; };
    return of("warmth").toDouble(of("balance").toDouble()) > 1000;
}
// What bare ground sends back of red, green and blue. This is the place to say so for any kind of body.
// Nothing if the data have no color for it.
inline std::optional<std::array<double, 3>> groundColor(const QJsonObject& body) {
    const auto of = [&](const char* name) -> QJsonValue { return body[name].toObject()["value"]; };
    if (glows(body)) return glow(of("warmth").toDouble(of("balance").toDouble()));
    const auto color = of("ground-color").toArray();
    if (color.size() != 3) return {};
    std::array<double, 3> out;
    for (int k = 0; k < 3; ++k) out[size_t(k)] = std::clamp(color[k].toDouble(), 0., 1.);
    return out;
}

// The words for the clouds of a planet, or nothing where nobody knows, and then a sea has those of the Earth.
// Ray draws no less than .05 and no more than .95, and only of a weather that has a name.
// All but the fair one put their clouds above the start of the scene.
inline QString cloudsOf(const QJsonObject& body) {
    const QJsonValue cloud = body["cloud"].toObject()["value"];
    if (!cloud.isDouble() && groundOf(body) == Ground::Sea) return {};
    const double share = cloud.toDouble();
    return " (weather fair) (cover " + QString::number(std::clamp(share, .05, .95), 'f', 2) + ")";
}
} // namespace looks
