#pragma once
#include <array>
#include <charconv>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "snow.h"
#include "scatter.h"
#include "gas.h"

namespace parametric {

// Where the large shape of a planet comes from: continents, floors of oceans,
// chains of mountains. A source answers for places, and nobody asks how it
// knows. It may be a formula, a map from a file or a simulation. The planet
// adds all that is finer than some kilometers by its own rules, and asks a
// source for four numbers alone.
struct Landform {
    double height = 0;    // meters above the level that its coasts are made for
    double mountains = 0; // 0 for a plain, 1 for a chain of mountains
    double worn = 0;      // 0 if they are young and sharp, 1 if old and round
    double detail = 1;    // how much finer ground there is, less on the floor of an ocean
    std::array<float,4> finish{0,0,0,-1}; // signed provider linear RGB and roughness, negative if absent
};

class Landforms {
  public:
    using Vec = std::array<double, 3>;
    // Noise of the planet, about -1 to 1, for the places asked about: the sum of
    // waves from one length to another, in meters, halved each time, and each
    // `less` times as high as the one before. Layers from 60 to 79 are for sources.
    using Noise = std::function<std::vector<double>(int layer, double from, double to, double less)>;
    virtual ~Landforms() = default;
    // A final source supplies signed metres at every scale. Zero is sea level.
    // Skip global calibration, regional interpolation and synthesized relief.
    virtual bool finalHeights() const { return false; }
    // Directions have length 1. What cells this wide, in meters, cannot show may
    // be left out. The answer has to be the same whenever a place is asked for,
    // to the last bit and from any thread, because tiles share their edges.
    virtual std::vector<Landform> at(const std::vector<Vec>& up, double cell, const Noise& noise) const = 0;
    // A good place to begin: dry land. Without one, the planet looks for it.
    virtual std::optional<Vec> start() const { return {}; }
};

std::shared_ptr<const Landforms> loadHeights(const std::string& path, const std::string& revision,
                                             double radius, double sea, const struct WeatherGrid* weather = nullptr);

// What moving plates leave behind, worked out without moving them: 9 to 14 of
// them, each with a direction and most with a continent. The continents reach
// `edge` kilometers further than they were laid out. platesFor() in planet.h
// finds the edge for a share of sea. `count` sets the number of plates, from 3
// to 16, and with 0 the seed draws it.
std::shared_ptr<const Landforms> plates(int64_t seed, double edge, int count = 0);

// The sources that a scene can name, with their parameters. Whoever reads a
// scene checks it against this list and needs none of the code behind it.
struct LandformsKind {
    struct Parameter { const char* name; double low, high; }; // whole numbers
    const char* name;
    double sea; // the share of the surface under water unless the scene sets it, 0 to 1
    std::vector<Parameter> parameters;
};
inline const std::vector<LandformsKind>& landformsKinds() {
    // 71 % is the share of the Earth. For planets with plates it is a working
    // assumption, and a scene can set another.
    static const std::vector<LandformsKind> all{{"noise", 0, {}}, {"plates", .71, {{"count", 3, 16}, {"seed", 0, 1e9}}}};
    return all;
}

// Regular body-fixed weather snapshot. Cloud cover, sea energy and
// velocity come from a provider. Ray chooses the visible representation.
struct WeatherGrid {
    // Slots 0..15 keep v1 semantics after decoding. Filter condensate
    // moments over projected cover and upper heights over transported veil.
    enum { Tau=16, Center, Free, Spread, UpperBase, UpperDepth, UpperTau, WindX, WindY, WindZ, Channels };
    using Row = std::array<float, Channels>;
    struct Thunderstorm {
        using Vec = std::array<double,3>;
        Vec up, next; // its place, and that of the neighbor to which its bank of low cloud reaches
        Vec axis;     // the way along its row of cells, from the young ones to the old
        Vec ahead;    // across it, to the side where the warm air goes in
        float base, top, age;
        uint8_t substance;
        float anvil;      // of its size alone, where a sheet is there already
        bool line;        // one of a line along a front
        float room;       // meters to the next anvil across the wind, or 0 if it is free
        uint8_t upper = 1;
        float opacity = 1; // projected fraction of a prescribed tower
    };
    int stormRadiusM = 0; // physical spacing of the authored band depends on the body
    std::vector<Thunderstorm> storms;
    struct Current {
        struct Knot {
            std::array<double,3> up;
            double level, speed, ice;
        };
        double halfWidth;
        std::vector<Knot> knots;
    };
    static constexpr size_t currentLimit = 1024; // total intervals, across all strips
    std::string currentHeight;
    std::string currentData = "[]"; // validated strips for the optional signed finish
    std::vector<Current> currents;
    std::vector<Row> rows;
    std::vector<std::array<float,7>> detail;
    // Extensive ice-covered fraction in the same cells as wet area.
    std::vector<float> seaIce;
    std::array<float,3> iceReflectance{};
    struct Sample { int index; float weight; };
    using Stencil = std::array<Sample,4>;
    static Stencil stencil(const std::array<double,3>& up);
    float iceFraction(const std::array<double,3>& up) const;
    bool layered = false;
    std::array<uint8_t,2> substances{0,1}; // drops, ice, or a scene override
    std::array<double,3> center, east, north;
    double swellLengthM = 0, surfaceWind = 0;
    std::string revision, digest;
    double latitude = 0, longitude = 0, heightPerSqrtEnergy = 0;
    uint32_t tick = 0;
    std::optional<uint32_t> seed; // absent in archived snapshots
    bool hasClouds() const;
    Row at(const std::array<double,3>& up) const;
};
std::shared_ptr<const WeatherGrid> loadWeatherGrid(const std::string& path, const std::string& digest, bool cloudsOnly = false);

// Compatibility for explicit weather and positive cover in standalone scenes.
std::shared_ptr<const WeatherGrid> loadSkyPreset(const std::string& name, std::optional<double> cover = {});

// A planet as a scene describes it.
struct PlanetSpec {
    static constexpr double mostSea = .95; // largest partial share with a dry start
    static constexpr bool validSea(double share) {
        return (share >= 0 && share <= mostSea) || share == 1;
    }
    int64_t seed = 1;
    std::string landforms = "noise";
    std::map<std::string, double> values; // the parameters that the scene sets
    double sea = 0;                       // share of the surface under water, 0 to 1
    std::shared_ptr<const Snow> snow;     // or none, for snow above one height everywhere
    std::optional<std::array<float, 3>> bare; // ground without plants, and what it sends back of red, green and blue
    std::optional<std::array<float, 3>> ice;  // the same of its sea, if that is frozen
    std::string seaOf = "water";          // the material of the sea
    // x and z are meters from the start to the east and to the south. A level
    // below 0 stands for a little under the lowest point of the rim.
    struct Lake { double x, z, radius, depth, level; std::string liquid; };
    std::vector<Lake> lakes; // not part of name(), so an address does not tell of them
    // For addresses. Two planets that differ, apart from their lakes, have
    // different names, and a planet that sets nothing but its seed is called by
    // that.
    struct HeightMap {
        std::string path, id;
        double scale = 1;
        std::shared_ptr<const class WorldMap> loaded;
        // Validate before committing a scene. Keep this exact snapshot for device recreation.
        std::shared_ptr<const WorldMap> read() const;
    };
    std::optional<HeightMap> heightMap;
    std::string heightPath, heightRevision;
    std::shared_ptr<const Landforms> heights;
    std::shared_ptr<const WeatherGrid> weatherGrid = {};
    // A cloud-only snapshot has no liquid survey. It cannot change waves or fetch.
    std::shared_ptr<const WeatherGrid> cloudField = {};
    std::optional<int> radiusM; // whole metres, independent of the angular map revision
    struct SeaWind {
        double latitude = 0, longitude = 0, east = 0, north = 0; // degrees, metres
        double toward = 0, speed = 0; // clockwise from north, metres per second
    };
    std::optional<SeaWind> seaWind;
    struct SolidFacets {
        float ior, rmsSlope; // isotropic RMS slope along each tangent axis, dimensionless
    };
    std::optional<SolidFacets> solidFacets; // optics only, at the level of the frozen sea
    struct Thermal { float base, normal; }; // absorbed W/m², constant and additional at normal incidence
    std::optional<Thermal> thermal;
    std::optional<GasColumn> gas;
    std::shared_ptr<const struct SurfaceMix> surfaceMix;
    std::optional<uint32_t> groundFinish; // dielectric projected in body metres
    std::shared_ptr<const struct FragmentPatch> fragments;
    std::shared_ptr<const struct ScatterPatch> scatter; // placement snapshot, independent of the terrain address
    struct Placement {
        double latitude, longitude, height, yaw; // degrees north, degrees east, metres above datum, degrees about +Y
        float scale;
    };
    std::optional<Placement> placementOrigin;
    bool canonicalFrame = false; // fixed at zero latitude and longitude, for a scene without ground
    // The scene loader requires explicit zero cover on a scaled survey
    // when the provider has no supported weather field.
    bool clearHeightSource = false;

    // A scaled planted survey requires an empty, terrain-bound stream.
    // Static placements and nominal detail windows use the original datum.
    bool scalableSurface() const {
        if (!lakes.empty()) return false;
        if (!bare && !(heights && scatter && !scatter->stream.empty() &&
                      !heightRevision.empty() && scatter->heightRevision == heightRevision)) return false;
        if (heights) {
            const bool sky = weatherGrid ? weatherGrid->layered : clearHeightSource;
            return sky && !cloudField && sea > 0 && sea < 1 && !ice && !gas && !seaWind && !thermal && !solidFacets;
        }
        if (heightMap) return sea == 0 && !ice && !gas && !seaWind;
        if (sea != 1 || thermal || (gas && !(radiusM && *radiusM >= 50 * gas->height))) return false;
        // A frozen surface may use solid facets, but has no wind-driven liquid.
        return ice ? !seaWind : !solidFacets;
    }
    std::string name() const {
        if (canonicalFrame) return "canonical";
        std::string out = std::to_string(seed);
        if (heights) return out + "-height-" + heightRevision + (radiusM ? "-r" + std::to_string(*radiusM) : "");
        if (heightMap) return out + "-map-" + heightMap->id + (radiusM ? "-r" + std::to_string(*radiusM) : "");
        const auto number = [](double v) { // the same in every language of the system
            char text[512];
            return std::string(text, std::to_chars(text, text + sizeof text, v, std::chars_format::fixed).ptr);
        };
        for (const auto& kind : landformsKinds())
            if (landforms == kind.name) {
                if (&kind != &landformsKinds().front()) out += "-" + landforms;
                for (const auto& [key, value] : values) out += "-" + key + number(value);
                if (sea != kind.sea) out += "-sea" + number(sea);
            }
        if (radiusM) out += "-r" + std::to_string(*radiusM);
        return out;
    }
};

} // namespace parametric
