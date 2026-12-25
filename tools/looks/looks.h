// What a body looks like, in the words of a scene file for Ray. This is the only
// place that knows both the graph and Ray's scenes. Ray itself hears nothing
// about stars and orbits, it gets a sun with a color, a strength and a size,
// and balls that stand in the sky (sky.h).
#pragma once
#include <QJsonArray>
#include <QString>
#include <QStringList>
namespace looks {
struct Scene {
    QString text;     // the scene file
    QString snow;     // what has to stand in snowFile beside it, or nothing
    QString ground;   // two scenes with the same ground can keep the camera where it is
    QStringList said; // what the picture does not show, for people
    QString refused;  // why there is no picture. Then the rest is empty
};
struct Wish {
    bool names = false; // quick, and good only to know which places there are
    bool sky = false;   // whether Ray can draw other bodies in the sky
    QString place;      // where somebody wants to go. `night` has another hour than all others
};
Scene scene(const QJsonArray& bodies, const QString& id, const QString& scenes, const Wish& wish = {});
// Where snow lies on a body, as a table for Ray, or nothing if no climate is known. Up to 60 ms.
QString snow(const QJsonArray& bodies, const QString& id);
constexpr const char* snowFile = "body.snow";

struct Sun { double red, green, blue, strength; }; // against the light of the Sun at the Earth
Sun sun(double kelvin, double light);
}
