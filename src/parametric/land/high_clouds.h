#pragma once
#include "weather.h"
#include <functional>

namespace parametric {

// Gaussians for all clouds but the low heaps, for tiles of a quadtree of their
// own. It knows nothing of weather: it asks a source which layers lie over some
// places and which way the wind blows, and shapes what it gets. Ray's own
// Weather is one such source.
class HighClouds {
  public:
    using Vec = Planet::Vec;
    using Tile = Planet::Tile;
    struct Source {
        std::function<void(const std::vector<Vec>& up, double cell, Weather::Column* out)> layers;
        std::function<Vec(const Vec& up)> wind; // of length 1, along the ground
        int64_t seed = 1;
    };
    // Heaps roll, and stand below the sheets in the light of the sun. The
    // substance is that of the layer.
    struct Puff : Weather::Puff { uint8_t substance; bool heap; };

    // The finest tiles are 33 km wide and show single streaks and rolls. From
    // the next level on there is one flat Gaussian for each cell and layer.
    // Thunderstorms keep their shape up to tiles of 262 km.
    static constexpr int finest = 8, lastStorm = 11;

    explicit HighClouds(Source source) : source(std::move(source)) {}
    // Relative to the origin of the tile, as Weather::deck().
    std::vector<Puff> tile(const Tile& tile) const;

    struct Storm { Vec up; float base, top, turn; uint32_t model; uint8_t substance; float anvil; };
    std::vector<Storm> storms(const Tile& tile) const; // that begin in a tile up to lastStorm

  private:
    Source source;
    void raise(const Tile& tile, const Storm& storm, std::vector<Puff>& out) const;
};

} // namespace parametric
