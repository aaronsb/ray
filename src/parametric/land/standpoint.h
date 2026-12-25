#pragma once
#include <string>
#include <utility>
#include <vector>

namespace parametric {

// What it is like to stand at a place on any body, or to float there at one
// level of a giant: what falls there, how far and by which clock the warmth
// swings, and where the heat comes from, answered from the values of the body
// alone. Koeppen's classes, in climate.h, divide places where water rains.

struct Substance {
    std::string name;
    double triple, pressure;       // K and Pa where solid, liquid and gas meet
    double sublimes, boils;        // J/kg that turn the solid and the liquid into gas
    double molar;                  // kg/mol
    double vapor = 0;              // Pa of it in the air where one stands, at the mean warmth
    double falls = 0;              // kg on a square meter in a year of the Earth, on average
    bool ground = false;           // the ground is made of it
    double saturated(double warmth) const; // Pa of vapor that neither grows nor shrinks
    double settles() const;        // K below which the vapor in the air settles
};

struct Body {
    double light = 1361, reflects = .3; // W/m2 at its distance from the star, and the share that goes back
    double below = 0;                   // W/m2 from the inside
    double day = 24, year = 8766;       // hours, from noon to noon. A day of 0: one side faces the star for good
    double tilt = 0;                    // degrees
    double inertia = 100;               // of the ground, J/m2/K/s^.5
    // The air above where one stands. The next three only matter if there is any.
    double air = 0;                     // kg/m2
    double pressure = 0;                // Pa
    double heat = 1000;                 // J/kg/K
    double warmth = 0, contrast = 0;    // K, the mean, and how much of it depends on latitude
    double reaches = .5;                // the share of the light taken that is left at the ground to lift vapor, after what the ground radiates away
    double wind = 0, radius = 6371000;  // m/s and m, for a side that faces the star for good
    std::vector<Substance> substances;
};

struct Standpoint {
    enum class Falls { Bare, Frost, Dry, Wet } falls = Falls::Bare;
    std::vector<std::string> what;  // that falls or lies there
    enum class Size { Even, Marked, Strong } size = Size::Even;
    enum class Clock { Day, Year, Place } clock = Clock::Day;
    enum class Heat { Star, Both, Below } heat = Heat::Star;
    double coldest = 0, warmest = 0; // K, on that clock. By place: of the whole body
    double here = 0;                 // K, the mean
    double light = 0;                // W/m2 taken from the star, the mean of a year
    double keeps = 0;                // how many days the air keeps its warmth, or for a locked side, how many crossings of the wind
    std::string words() const;       // such as "frost of water, strong by day, warmed by the star"
};

// `noon` is the angle to the east of the meridian where the star stands
// highest, and only counts if the body does not turn. A place in the shade
// never sees the star, such as the floor of a crater at a pole.
Standpoint standAt(const Body& body, double latitude, double noon = 0, bool shade = false);

// The classes of a body and their shares of its surface, the largest first.
// Places in the shade and volcanoes are not among them.
std::vector<std::pair<std::string, double>> classesOf(const Body& body);

} // namespace parametric
