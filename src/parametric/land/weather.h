#pragma once
#include "planet.h"
#include <memory>

namespace parametric {

// The clouds of a whole planet, as a function of seed and place alone. A flow
// of jets, lows and highs has stirred the air for some days. What it did to
// each place is worked out once, by the constructor, and all detail is noise
// that this flow has carried along. All members are const and share nothing
// that changes, so any thread may ask.
class Weather {
  public:
    using Vec = Planet::Vec;
    using Tile = Planet::Tile;

    // Droplets as a soft Gaussian: its shape is xx, xy, xz, yy, yz, zz, and
    // area over the area that it covers is the optical depth of its droplets.
    struct Puff { float at[3], shape[6], area; };

    // Clouds that are placed many times: base at y = 0, longest along x.
    struct Model {
        std::vector<Puff> puffs;
        float wide, tall; // meters: the reach from the middle, and the top
        float hidden;     // square meters that nobody sees through from above
        float mean;       // height of the cloud, averaged over what it hides
        bool flat;
    };
    // Grown at the first call, on several threads.
    static const std::vector<Model>& models();

    // As in Planet, so that Planet::axes tells where x, y and z of the model
    // point. The place is at the base of the cloud.
    using Cloud = Planet::Plant;
    static constexpr int mostClouds = 48, cloudLevel = 6, firstDeck = 7;

    explicit Weather(int64_t seed = 1) : Weather(seed, Planet(seed), Planet::start) {}
    // Over the ground and the sea of this planet, with fair weather around a
    // place, which is where a visitor starts.
    Weather(int64_t seed, const Planet& planet, const Vec& fair);

    // Share of the sky that clouds cover around a place, 0 to 1, with the
    // detail that such a cell can show. The cell is in nominal meters.
    double cover(const Vec& place, double cell) const;
    // Single clouds, for a tile of level 6.
    std::vector<Cloud> clouds(const Tile& tile) const;
    // One flat Gaussian for each cell of a tile of level 7 up, relative to its
    // origin. Up to level 9 they show the clouds that clouds() gives.
    std::vector<Puff> deck(const Tile& tile) const;

    // The same for many directions from the center of the ball, which is much
    // faster, and how thick the clouds are in meters if there is room for it.
    // Cells wider than 10 km need the mean of several places.
    void covers(const std::vector<Vec>& up, double cell, float* cover, float* thick = nullptr) const;

  private:
    struct Air;
    std::shared_ptr<const Air> air;
};

} // namespace parametric
