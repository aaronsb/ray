// What a body looks like, in the words of a scene file for Ray. This is the only
// place that knows both the graph and Ray's scenes. Ray itself hears nothing
// about stars and orbits, it gets a sun with a color, a strength and a size,
// and balls that stand in the sky (sky.h).
#pragma once
#include <QJsonArray>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>
namespace looks {
// Where the camera stands for a place that somebody chose, in degrees. No scene
// knows how high the ground is there, only Ray does.
struct Stand {
    QString planet;               // its name in the addresses of Ray
    double latitude = 0, longitude = 0, heading = 0, pitch = 0;
    std::optional<double> height; // in meters above its zero level, or nothing for on the ground
};
struct Scene {
    QString text;     // the scene file
    QString snow;     // what has to stand in snowFile beside it, or nothing
    QString lights;   // and in lightsFile
    QString ground;   // two scenes with the same ground can keep the camera where it is
    QStringList said; // what the picture does not show, for people
    QString refused;  // why there is no picture. Then the rest is empty
    std::optional<Stand> stand = {}; // if somebody wished for a place. `there` is a viewpoint near it with the right lens
    bool home = true; // the scene starts at a place of its own, in a valley, and not where one goes
};
struct Wish {
    bool names = false; // quick, and good only to know which places there are
    bool sky = false;   // whether Ray can draw other bodies in the sky, and stars
    bool bare = false;  // whether Ray can draw ground of one color where nothing grows, and a frozen sea
    bool air = false;    // whether Ray can take the air away, and the clouds with it
    bool toward = false; // whether Ray takes the way to the sun along the axes of the planet
    // Unrolls a body into a map so many pixels wide, or a ring into a strip (tools/plate). The file, or nothing.
    // Without it each body has one color.
    std::function<QString(const QString& id, int wide)> map = {};
    QString place;      // where somebody wants to go. `night` has another hour than all others
    struct At { double latitude = 0, longitude = 0; bool orbit = false; };
    std::optional<At> at = {}; // or any place, in degrees, on the ground or high above it. Then the hour is that of this place
};
Scene scene(const QJsonArray& bodies, const QString& id, const QString& scenes, const Wish& wish = {});
// Where snow lies on a body, as a table for Ray, or nothing if no climate is known. Up to 60 ms.
QString snow(const QJsonArray& bodies, const QString& id);
constexpr const char *snowFile = "body.snow", *lightsFile = "sky.lights";

struct Sun { double red, green, blue, strength; }; // against the light of the Sun at the Earth
Sun sun(double kelvin, double light);
}
