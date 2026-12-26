// The causes of a climate, read from the bodies as tools/system prints them. The same as in rows.cpp.
#pragma once
#include "climate.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace climate {
inline QJsonObject printedBody(const QJsonArray& bodies, const QString& id) {
    for (const auto& b : bodies) if (b.toObject()["id"] == id) return b.toObject();
    return {};
}
inline QJsonValue printedValue(const QJsonObject& body, const char* name) { return body[name].toObject()["value"]; }
inline Body fromPrinted(const QJsonArray& bodies, const QString& id) {
    const auto body = printedBody(bodies, id);
    auto round = body; // a moon has the year of its planet
    while (round["kind"].toString() == "moon") round = printedBody(bodies, round["parent"].toString());
    const auto of = [&](const char* name) { return printedValue(body, name).toDouble(); };
    Body b;
    b.period = printedValue(round, "period").toDouble(), b.eccentricity = printedValue(round, "eccentricity").toDouble();
    b.light = of("light"), b.tilt = of("tilt"), b.day = of("day"), b.gravity = of("gravity"), b.faces = !printedValue(body, "sun-day").isDouble();
    for (const auto& s : bodies) if (s.toObject()["kind"] == "star") b.star = printedValue(s.toObject(), "temperature").toDouble(), b.dimmest = printedValue(s.toObject(), "water-cold").toDouble();
    b.pressure = of("pressure");
    if (b.pressure > 0) b.nitrogen = of("nitrogen"), b.carbonDioxide = of("carbon-dioxide"), b.methane = of("methane"), b.airWeight = of("air-weight");
    b.sea = of("sea"), b.volcanoes = of("volcanoes"), b.warm = printedValue(body, "start").toString() == "warm";
    if (const auto falls = printedValue(body, "sea-of"); falls.isString()) b.falls = falls.toString().toStdString();
    return b;
}
} // namespace climate
