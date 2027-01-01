#pragma once
#include "planet.h"
#include <functional>
#include <memory>
#include <string>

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
    // The exact shapes used by clouds(), including their optical footprints.
    const std::vector<Model>& cloudModels() const;

    // As in Planet, so that Planet::axes tells where x, y and z of the model
    // point. The place is at the base of the cloud.
    using Cloud = Planet::Plant;
    static constexpr double highest = 20400; // meters. No cloud reaches higher, see also clouds.glsl. The shadow map holds 20,460
    static constexpr int mostClouds = 48, cloudLevel = 6, firstDeck = 7;

    // Which sky to show. Without a name it is the one from before ADR-025, with
    // one layer of heaps. "fair" is the sky of the seed with all kinds, and any
    // other name turns that sky until such weather is above the start.
    struct Look {
        std::string name;
        double cover = .6; // of the whole planet, about
        std::string of = {}; // the one substance of all clouds, if they are not of water
        // How much of the ground around a place is sea, 0 to 1. Without it all is land.
        std::function<float(const Vec& up)> sea = {};
        // By how many degrees the dew point near the ground lies below the
        // warmth. Rising air forms drops where the two meet, so this gives the
        // height of heaps over their ground. Without it a wave of noise does.
        std::function<float(const Vec& up)> spread = {};
        double rise = 125; // meters for each degree: 9.8 degrees a kilometer less 1.8, for the Earth
        std::shared_ptr<const WeatherGrid> grid = {};
        bool kinds() const { return !grid && !name.empty() && name != "today"; }
    };
    static bool knows(const std::string& name);

    explicit Weather(int64_t seed = 1) : Weather(seed, Look()) {}
    Weather(int64_t seed, const Look& look) : Weather(seed, look, Planet(seed), Planet::start) {}
    Weather(int64_t seed, const Planet& planet, const Vec& fair) : Weather(seed, Look(), planet, fair) {}
    Weather(int64_t seed, const Look& look, const Planet& planet, const Vec& fair);
    bool kinds() const;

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

    // ---- Kinds of clouds, after ADR-025.

    // The ten genera of the World Meteorological Organization.
    enum Genus : uint8_t { Cirrus, Cirrocumulus, Cirrostratus, Altocumulus, Altostratus, Nimbostratus, Stratocumulus, Stratus, Cumulus, Cumulonimbus };
    static constexpr int genera = 10;
    static const char* name(Genus genus);
    // The weather at a place, which decides what kinds it can have.
    enum State : uint8_t { High, Trades, Tropics, Polar, WarmFront, WarmSector, ColdFront, Showers, Low, Storm };
    static constexpr int states = 10;
    static const char* name(State state);

    // What a generator hands to whoever draws: a list of layers for a place.
    // Here they are three sheets of clouds, and the towers through all of them.
    struct Layer {
        Genus genus;
        float cover;      // of the sky, 0 to 1
        float base, top;  // meters above the ball, where no mountain lifts them
        float depth;      // optical depth of what is covered
        uint8_t substance; // see substance()
    };
    // The name of what a layer is made of. Whoever draws it knows how that
    // scatters light.
    std::string substance(uint8_t which) const;
    static constexpr uint8_t substances = 3;
    enum Sheet { Upper, Middle, Lower, Towers, sheets };
    struct Column {
        State state;      // the one with the most weight
        float weight;     // its share, 0 to 1
        float front;      // km to the nearest front, positive in cold air
        float warm;       // 1 if warm air moves in at that front, -1 if cold air
        float pressure;   // about -1 in a low and 1 in a high
        Layer layers[sheets];
    };
    // Sheets that are not asked for, by their bits, are left clear.
    void columns(const std::vector<Vec>& up, double cell, Column* out, unsigned wanted = 15) const;
    // Thunderstorms, which stand on their own and not in a sheet. They come in
    // families, see storms.cpp. The age is 0 for one that begins, about .5 for one
    // in full growth, and 1 for one that fades.
    struct Thunderstorm {
        Vec up, next; // its place, and that of the neighbor to which its bank of low cloud reaches
        Vec axis;     // the way along its row of cells, from the young ones to the old
        Vec ahead;    // across it, to the side where the warm air goes in
        float base, top, age;
        uint8_t substance;
        float anvil;      // of its size alone, where a sheet is there already
        bool line;        // one of a line along a front
        float room;       // meters to the next anvil across the wind, or 0 if it is free
    };
    // Those that stand in a tile of level 7 up. All are worked out at the first
    // call, for the whole planet, so all tiles agree.
    std::vector<Thunderstorm> storms(const Tile& tile) const;

    // Where on the ball such weather shows best, to look at it.
    Vec example(State state) const;
    // The way the wind goes at a place, along the ground, of length 1.
    Vec along(const Vec& up) const;

  private:
    struct Air;
    std::shared_ptr<const Air> air;
};

} // namespace parametric
