// Which ground of Ray stands in for that of a body. Whoever draws a map of it has to
// ask here too, or the map and Ray show two different worlds (tools/regions).
#pragma once
#include <QJsonObject>
#include <QString>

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
} // namespace looks
