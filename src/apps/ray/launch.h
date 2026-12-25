#pragma once
#include "land_frame.h"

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
