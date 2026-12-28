#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace parametric {

// Immutable input. Positions are nominal coordinates from the L0 tile's
// corner. Only the axes and burial are physical metres.
struct FragmentPatch {
    using Home = std::array<int64_t, 3>;
    using Color = std::array<float, 3>;
    struct Item {
        std::string id;
        bool chip;
        std::array<double, 3> up;
        double x, z, longitude, turn, burial;
        std::array<double, 3> axes;
        Color albedo;
    };
    struct Fines {
        double latitudeDeg, longitudeDeg, widthM, diameterM, share;
    };
    std::optional<Fines> fines;
    std::string id;
    bool frozen;
    uint32_t supplied;
    std::map<Home, std::vector<Item>> tiles;
};

std::shared_ptr<const FragmentPatch> readFragments(const std::string& path);

} // namespace parametric
