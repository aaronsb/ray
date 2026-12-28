#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace parametric {

// Loaded once by the scene reader. Keys are the face and L0 tile indices.
// x and z stay in double precision in nominal metres on that face.
struct ScatterPatch {
    // Beyond this level a 176 m patch occupies only a few pixels at normal FOV.
    static constexpr int fieldLevel = 6;
    static constexpr int maxHeightM = 54;
    struct Item {
        std::string id;
        uint32_t model;
        std::array<double, 3> up;
        double x, z, scale, turn;
        bool secondary = false;
    };
    using Home = std::array<int64_t, 3>;
    std::string id;
    uint32_t supplied = 0, accepted = 0, capacityDropped = 0;
    // A bounded, independently sampled layer of additional small instances.
    static constexpr uint32_t layerFactor = 4;
    uint32_t secondarySupplied = 0, secondaryAccepted = 0;
    bool sampleSmall = false, layered = false, meadow = false;
    std::map<Home, std::vector<Item>> tiles;
};

std::shared_ptr<const ScatterPatch> readScatter(const std::string& path);

} // namespace parametric
