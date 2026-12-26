#pragma once
#include "land_frame.h"
#include <algorithm>
#include <cmath>

// The speed of a walker who has moved this far in a frame, after \p speed in the
// frames before. A frame can hold one step more or less than the next, so it
// follows over .05 s. Of a longer frame than \p longest only that much counted.
inline QVector3D carriedSpeed(const QVector3D& speed, const QVector3D& moved, double seconds, double longest) {
    seconds = std::min(seconds, longest);
    if (seconds <= 0) return speed;
    const auto now = speed + (moved / float(seconds) - speed) * (1 - std::exp(-float(seconds) / .05f));
    return now.length() < 1e-3f ? QVector3D() : now;
}

// The speed with which a thing leaves the hand, in the world: along the view,
// and the speed of whoever throws it on top. Both directions are of the scene.
// What is carried has a limit, since ground for more is not made in time.
inline LandFrame::Vec launchSpeed(const LandFrame& frame, const QVector3D& ahead, double speed, const QVector3D& carried, double fastest) {
    const double length = std::hypot(double(carried.x()), double(carried.y()), double(carried.z())), share = length > fastest ? fastest / length : 1;
    LandFrame::Vec v{};
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j) v[k] += frame.axis[j][k] * (speed * ahead[j] + share * carried[j]);
    return v;
}
