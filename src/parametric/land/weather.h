#pragma once
#include "planet.h"
#include <memory>
#include <string>

namespace parametric {

// Projects an immutable provider snapshot into tiles. The seed decorrelates
// sub-grid geometry without changing the supplied meteorology.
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
    // Banks and storm links share one table and its measured optical footprints.
    static const std::vector<Model>& models();

    // As in Planet, so that Planet::axes tells where x, y and z of the model
    // point. The place is at the base of the cloud.
    using Cloud = Planet::Plant;
    static constexpr double highest = 20400; // meters. No cloud reaches higher, see also clouds.glsl. The shadow map holds 20,460
    static constexpr int mostClouds = 48, cloudLevel = 6, firstDeck = 7;

    Weather(int64_t seed, std::shared_ptr<const WeatherGrid> grid, const Planet& planet);
    Weather(int64_t seed, std::shared_ptr<const WeatherGrid> grid) : Weather(seed, std::move(grid), Planet(seed)) {}

    // Share of the sky that clouds cover around a place, 0 to 1, with the
    // detail that such a cell can show. The cell is in nominal meters.
    double cover(const Vec& place, double cell) const;
    // Single clouds, for a tile of level 6.
    std::vector<Cloud> clouds(const Tile& tile) const;
    // One flat Gaussian for each cell of a tile of level 7 up, relative to its
    // origin. Level 7 projects the bank footprints. Level 8 blends into the field.
    std::vector<Puff> deck(const Tile& tile) const;

    // Point samples of lower cover and thickness in metres. Use cover()
    // for a spatial average across a wide cell.
    void covers(const std::vector<Vec>& up, double cell, float* cover, float* thick = nullptr) const;

    // ---- Kinds of clouds, after ADR-025.

    // The ten genera of the World Meteorological Organization.
    enum Genus : uint8_t { Cirrus, Cirrocumulus, Cirrostratus, Altocumulus, Altostratus, Nimbostratus, Stratocumulus, Stratus, Cumulus, Cumulonimbus };
    static constexpr int genera = 10;
    static const char* name(Genus genus);
    // What a generator hands to whoever draws: a list of layers for a place.
    // Here they are three sheets of clouds, and the towers through all of them.
    struct Layer {
        Genus genus;
        float cover;      // of the sky, 0 to 1
        float base, top;  // meters above the ball, where no mountain lifts them
        float depth;      // optical depth of what is covered
        uint8_t substance; // index into the renderer’s suspension rows
    };
    static constexpr uint8_t substances = 3;
    enum Sheet { Upper, Middle, Lower, Towers, sheets };
    struct Column {
        Layer layers[sheets];
    };
    // Sheets that are not asked for, by their bits, are left clear.
    void columns(const std::vector<Vec>& up, double cell, Column* out, unsigned wanted = 15) const;
    // Authored storm cells keep the same coordinates and links at every level.
    using Thunderstorm = WeatherGrid::Thunderstorm;
    std::vector<Thunderstorm> storms(const Tile& tile) const;

    // The way the wind goes at a place, along the ground, of length 1.
    Vec along(const Vec& up) const;

  private:
    struct Air;
    std::shared_ptr<const Air> air;
};

} // namespace parametric
