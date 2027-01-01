#pragma once
#include "weather.h"
#include <functional>

namespace parametric {

// Gaussians for all clouds but the low heaps, for tiles of a quadtree of their
// own. It asks a source which layers lie over some places, which way the wind
// blows and where storms stand, and shapes what it gets. It takes the types and
// the cloud models of weather.h, but knows no fronts and no states. Ray's own
// Weather is one such source.
class HighClouds {
  public:
    using Vec = Planet::Vec;
    using Tile = Planet::Tile;
    struct Source {
        std::function<void(const std::vector<Vec>& up, double cell, Weather::Column* out)> layers;
        std::function<Vec(const Vec& up)> wind; // of length 1, along the ground
        std::function<std::vector<Weather::Thunderstorm>(const Tile& tile)> storms = {}; // that stand in a tile, if there are any
        int64_t seed = 1;
        double radius = Planet::radius;
    };
    // Heaps roll, and stand below the sheets in the light of the sun. The
    // substance is that of the layer.
    struct Puff : Weather::Puff { uint8_t substance; bool heap; };

    // The finest tiles are 33 km wide and show single streaks and rolls. From
    // the next level on there is one flat Gaussian for each cell and layer.
    // Thunderstorms stand where the source says. From tiles of 524 km on, two
    // Gaussians stand for one.
    // Close to a storm, tiles of 16 km show it finer, and the sheets as they are.
    static constexpr int closest = 7, finest = 8, lastStorm = 11;
    // A tile is copied to the graphics card in one piece, within a frame, and
    // needs a gap as large as itself. Where several storms share a tile, they
    // share this room and have fewer and wider bubbles.
    static constexpr size_t mostPuffs = 100000;

    explicit HighClouds(Source source) : source(std::move(source)) {}
    // Relative to the origin of the tile, as Weather::deck().
    std::vector<Puff> tile(const Tile& tile) const;

  private:
    Source source;
    std::vector<Puff> sheets(const Tile& tile) const;
    void raise(const Tile& tile, const Weather::Thunderstorm& storm, size_t room, std::vector<Puff>& out) const;
    void stamp(std::vector<Puff>& out, const Weather::Model& model, const Vec& foot, const Vec& up, const Vec& wind, double turn, double scale, size_t most, bool near, uint8_t substance) const;
    void bank(const Tile& tile, const Weather::Thunderstorm& storm, size_t room, std::vector<Puff>& out) const;
};

} // namespace parametric
