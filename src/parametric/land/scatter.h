#pragma once
#include "land.h"
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace parametric {

// Body-fixed square centred on the supplied location. Samples include
// both edges, with columns west to east and rows south to north.
// Each pair gives fine soil and organic mat area fractions in UNORM8.
struct SurfaceMix {
    std::string id;
    double latitudeDeg, longitudeDeg, widthM;
    uint32_t side;
    std::vector<uint8_t> rg8;
};

std::shared_ptr<const SurfaceMix> readSurfaceMix(const std::string& path);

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
    std::string heightRevision; // optional binding to the terrain sampled for this stream
    std::string stream; // absolute path of the optional opaque resource
    // Explicit support selects a prototype-only palette on bare ground.
    int detailSpan = 0; // optional bounded refinement in nominal chart units
    bool bareStream = false, frozenStream = false;
    uint32_t supplied = 0, accepted = 0, capacityDropped = 0;
    // A bounded, independently sampled layer of additional small instances.
    static constexpr uint32_t layerFactor = 4;
    uint32_t secondarySupplied = 0, secondaryAccepted = 0;
    bool sampleSmall = false, layered = false, meadow = false;
    // Item indices address this scene's prototypes followed by referenced
    // stock models. Planted streams include the full base catalogue.
    // Legacy patches keep their original shared catalogue.
    uint32_t prototypeCount = 0;
    std::vector<Land::Model> models;
    const std::vector<Land::Model>& palette() const {
        return models.empty() ? Land::models(layered, meadow) : models;
    }
    std::map<Home, std::vector<Item>> tiles;
};

std::shared_ptr<const ScatterPatch> readScatter(const std::string& path);

} // namespace parametric
