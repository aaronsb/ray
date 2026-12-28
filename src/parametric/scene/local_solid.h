#pragma once
#include <array>
#include <string>

namespace parametric {
// The same metre dimensions drive the mesh and the collision hull. Bound
// them by the broad-phase radius of Ray's existing 60 cm box.
struct SolidBox {
    std::array<double,3> half{};
    double density = 0;
    bool valid() const {
        for (double h : half) if (!(h >= .03 && h <= .30)) return false;
        return density >= 10 && density <= 30000;
    }
};
struct LocalSolid {
    std::string id, material;
    SolidBox box;
    std::array<double,3> at{}; // metres in the original scene frame
};
} // namespace parametric
