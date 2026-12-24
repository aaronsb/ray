#pragma once
#include "columns.h"
#include <cmath>
#include <string>

// Where the camera is on a planet, for people to read. The address in place.h
// is what brings it back.
struct Spot {
    double latitude = 0, longitude = 0; // degrees, north and east are positive
    double height = 0, above = 0;       // meters above the zero level, and above the ground
    bool operator==(const Spot& o) const { return latitude == o.latitude && longitude == o.longitude && height == o.height && above == o.above; }
    std::string overGround() const { return length(std::abs(above)) + (above < -.05 ? " below ground" : " above ground"); }
    static std::string length(double meters) {
        const double far = std::abs(meters);
        if (far < .05) return "0.0 m"; // and not -0.0
        if (far < 1e4) return columns::fixed(meters, far < 1000 ? 1 : 0) + " m";
        return columns::fixed(meters / 1000, far < 1e5 ? 1 : 0) + " km";
    }
};
