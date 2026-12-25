// What a body looks like, in the words of a scene file for Ray. This is the only
// place that knows both the graph and Ray's scenes. Ray itself hears nothing
// about stars and orbits, it gets a sun with a color, a strength and a size.
#pragma once
#include <QJsonArray>
#include <QString>
#include <QStringList>
namespace looks {
struct Scene {
    QString text;     // the scene file
    QString ground;   // two scenes with the same ground can keep the camera where it is
    QStringList said; // what the picture does not show, for people
    QString refused;  // why there is no picture. Then the rest is empty
};
Scene scene(const QJsonArray& bodies, const QString& id, const QString& scenes);

struct Sun { double red, green, blue, strength; }; // against the light of the Sun at the Earth
Sun sun(double kelvin, double light);
}
