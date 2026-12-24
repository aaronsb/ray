#pragma once

// The terrain producer supplies a palette and one local index per triangle.
// Rebound and sliding are factors for the two partners, not measured pair values.
namespace contact {
struct Surface {
    float friction;
    float restitution;
    float rollingResistance; // resisting torque / (normal load * radius)
};
} // namespace contact
