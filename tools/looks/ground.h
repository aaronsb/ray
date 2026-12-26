// Which ground of Ray stands in for that of a body. Whoever draws a map of it has to
// ask here too, or the map and Ray show two different worlds (tools/regions).
#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QString>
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
    const auto of = [&](const char* name) { return body[name].toObject()["value"]; };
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
    const auto sea = body["sea"].toObject()["value"];
    return sea.isDouble() ? std::clamp(int(std::lround(100 * sea.toDouble())), leastSea, mostSea) : usualSea;
}

// What bare ground sends back of red, green and blue. This is the place to say so for any kind of body.
// Nothing if the data have no color for it.
inline std::optional<std::array<double, 3>> groundColor(const QJsonObject& body) {
    const auto of = body["ground-color"].toObject()["value"].toArray();
    if (of.size() != 3) return {};
    std::array<double, 3> out;
    for (int k = 0; k < 3; ++k) out[size_t(k)] = std::clamp(of[k].toDouble(), 0., 1.);
    return out;
}
} // namespace looks
