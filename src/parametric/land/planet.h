#pragma once
#include "clearing.h"
#include "land.h"
#include "scatter.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "landforms.h"
#include <algorithm>
#include <cmath>

namespace parametric {

// Choose the more level diagonal for display, collision and contact.
template<class V>
inline bool cutOther(const V& a, const V& b, const V& c, const V& d, const V& up) {
    const auto rise = [&](const V& p, const V& q) {
        return std::abs((p[0]-q[0])*up[0] + (p[1]-q[1])*up[1] + (p[2]-q[2])*up[2]);
    };
    return rise(b, c) < rise(a, d);
}

// Any tile of a sphere, as a function of seed and place
// alone. It follows the rules of Land for plants and stands, but large bands of
// noise decide where mountains rise, and their valleys branch as if rain had
// made them.
// Queries may run concurrently. An optional region source shares immutable
// snapshots and synchronizes its own cache.
//
// Planet coordinates are meters from the center of the ball. y is the axis,
// north is +y. A float is only good to half a meter out there, so every tile
// has an origin in doubles, and all it holds is relative to that, along the
// axes of the planet.
class Planet {
  public:
    static constexpr double radius = 6371000; // nominal radius for angular charts and legacy scenes
    double referenceRadius() const { return datum; }
    double metresPerNominal() const { return datum / radius; }
    static constexpr int cells = Land::cells;
    static constexpr int levels = 17; // the last one has a tile for each face
    static constexpr double side = 128. * (1 << (levels - 1)); // of a face, in nominal meters
    using Vec = std::array<double, 3>;
    using Small = std::array<float, 3>;

    // Each face of a cube is a quadtree as in Land. Equal steps across a face
    // are equal angles (the tangent mapping), so a nominal meter is .84 to
    // 1.19 m long at the nominal radius. Physical lengths use metresPerNominal(). As in Land,
    // x cross z points into the ground.
    struct Tile {
        int face = 0, level = 0; // +x, -x, +y, -y, +z, -z
        int64_t x = 0, z = 0;
        int64_t count() const { return int64_t(1) << (levels - 1 - level); } // along a face
        double size() const { return 128. * double(int64_t(1) << level); }   // nominal
        double cell() const { return size() / cells; }
        double west() const { return double(x) * size() - side / 2; }
        double north() const { return double(z) * size() - side / 2; }
        Tile child(int i) const { return {face, level - 1, 2 * x + (i & 1), 2 * z + (i >> 1)}; }
        // The tile beyond the side with the lowest x, highest x, lowest z or
        // highest z, also on another face, which has its own x and z.
        Tile neighbor(int side) const;
        // Owner and local sample number in the 8x8 surface lattice,
        // including the one-cell border on the adjacent cube face.
        Tile sampleOwner(int i, int j, int& sample) const;
        // The middle of the tile at height 0, in whole meters.
        Vec origin(double datum = radius) const;
        bool operator==(const Tile& o) const { return face == o.face && level == o.level && x == o.x && z == o.z; }
    };
    static Tile under(const Vec& place, int level);
    // Nominal meters from the corner of a tile to what lies above or below a
    // place, along x and z.
    static std::array<double, 2> within(const Vec& place, const Tile& tile);
    // With seed 1, the floor of a wooded valley at 43.7 degrees north, with
    // sides about 150 m high. Fields lie 1 to 3 km to the east, and behind
    // them a range with snow rises to 2900 m, 6 km away and more.
    static constexpr Vec start{-803315, 4401634, 4535646};
    // That place without a source of landforms, unless it is under water. With
    // a source, the start it names, or else the floor of a dry valley with a
    // ridge beside it. If there is none, some dry land. Looking takes up to
    // a second. A continuous sea starts at 0 degrees latitude and longitude, on the surface.
    Vec home() const;

    // Points go along x first, and cells are cut as in Land. Points that two
    // tiles of a level share are the same to the last bit with the origins
    // added, and so are their normals inside a face.
    struct Ground {
        Tile tile;
        Vec origin;
        float low, high;                 // of the heights
        std::vector<float> height;       // 65 x 65, above the ball
        std::vector<Small> point;        // 65 x 65
        std::vector<Small> normal;       // 65 x 65
        std::vector<Land::Cover> cover;  // 64 x 64
        std::vector<Small> color;        // 64 x 64, the mean over a cell too wide for one cover
        std::vector<std::pair<int, Remains>> cut; // cells of forest that a clearing takes from, in order
        std::vector<uint32_t> finish = {}; // optional vertex RGB and roughness
        // Contact with the displayed triangle, at nominal meters from
        // the tile corner. The older samplers below use a fixed diagonal.
        struct Contact {
            Vec point;
            double height;
            std::array<int, 3> corners;
        };
        Contact contact(double x, double z) const;
        // Heights above the datum and tangent grades (rise/run) at the
        // centres of an 8 by 8 grid, x increasing first, then z.
        struct Sample { double height, grade; };
        std::array<Sample, 64> surfaceSamples() const;
        Vec at(double x, double z) const;
        double heightAt(double x, double z) const;
    };

    // A canonical L0 region, with nominal x and z in [0,128) from
    // the tile corner. RG8 holds fine and mat fractions on planted ground.
    // On solid support it holds grain share and diameter in 0.1 mm units.
    struct SurfaceRegion {
        struct Item {
            std::string id, model;
            int variant;
            double x, z, scale, turn;
            bool secondary = false;
        };
        // Optional optical coverage of unresolved surface features. The
        // palette index selects a finish, independent of the placement list.
        struct CoverLayer {
            uint32_t model;
            float heightM, areaRatio;
            std::array<uint8_t,64> density;
        };
        std::optional<CoverLayer> layer;
        std::vector<Item> items;
        std::array<uint8_t, 128> rg8{};
        // Bilinear normalized channels at nominal metres from the corner.
        std::array<double, 2> sample(double x, double z) const;
        struct Placement {
            uint32_t model, rank;
            double x, z;
            float scale, turn, height;
            uint32_t sourceIndex = 0;
        };
        std::vector<Placement> resolved;
        std::string firstId;
        static constexpr int secondaryCapacity = (ScatterPatch::layerFactor - 1) * Land::mostSmall;
        int secondaryAccepted=0;
        std::string digest; // optional source token, independent of render residency
    };
    class SurfaceSource {
      public:
        virtual ~SurfaceSource() = default;
        // Called concurrently. Never wait for new data when fetch is false.
        // On a miss, resolve the reply once against ground(home, true)
        // with prepareSurfaceRegion before publishing an immutable snapshot.
        virtual std::shared_ptr<const SurfaceRegion> region(const Planet&, const Tile& home, bool fetch, bool woodyOnly) = 0;
    };
    Planet withSurfaceSource(std::shared_ptr<SurfaceSource> provider) const;
    bool streamed(const Tile& home) const;
    std::shared_ptr<const SurfaceRegion> surfaceRegion(const Tile& home, bool fetch = false, bool woodyOnly = false) const;
    bool prepareSurfaceRegion(SurfaceRegion& region, const Ground& ground,
                              std::array<int,4> focus = {},
                              int secondaryLimit = SurfaceRegion::secondaryCapacity,
                              std::string* decisions = nullptr) const;

    // Up is the direction from the center of the ball. The turn, in degrees,
    // is around it, from the x of the face: see axes().
    struct Plant {
        uint32_t model;
        Small at, up;
        float scale, turn;
    };
    // Where the x, y and z of a plant's model point. y is up.
    static std::array<Small, 3> axes(int face, const Plant& plant);

    // `sea` is the share of the ball under water, from 0 to 1. The land stays
    // as it is, and water stands on it up to one level. Without a sea all is as
    // if there were no such thing. With one, this takes a moment.
    // `forms` brings continents and oceans. Without it the land is all plains
    // and mountains, as the scenes know it. With it and a share below 0, the
    // sea stands at height 0 of that source.
    explicit Planet(int64_t seed = 1, double sea = 0, std::shared_ptr<const Landforms> forms = nullptr);
    const ScatterPatch* scatter() const { return patch.get(); }
    // The same planet, with plants that stay out of a clearing.
    Planet cleared(std::shared_ptr<const Clearing> clearing) const;
    // The same planet, with snow by latitude and height. It moves no ground.
    Planet snowed(std::shared_ptr<const Snow> snow) const;
    // The same planet without any plant: rock of about this color, and snow. It moves no ground.
    Planet bared(std::optional<Small> color) const;
    // The same planet with a frozen sea of this color, at the same level.
    Planet iced(std::optional<Small> color) const;
    static constexpr double none = -1e9; // the level of water where there is none
    double seaLevel() const { return level; } // above the ball, or none
    // Applied coverage target. Partial coverage estimates a quantile.
    double seaFraction() const { return fraction; }
    const std::string& heightRevision() const { return revision; }
    bool fromHeightMap() const { return mapSpec.has_value(); }
    bool fullSea() const { return fraction == 1; }
    bool frozenSea() const { return level != none && ice.has_value(); }
    // The datum is the continuous surface. Its assumed deep floor has no shoreline.
    static constexpr double assumedDepth = 4000;

    // A level surface of some liquid. A sea stands around the whole ball. A lake
    // lies in a hollow, and the land around it is bent toward its rim, which
    // nowhere lies below that surface.
    struct Body {
        Vec middle;         // the direction from the center of the ball, of length 1
        double radius;      // meters, of the mean shore, and 0 for a sea
        double depth;       // of the middle of a lake
        double level;       // of the surface above the ball
        std::string liquid; // the name of its material
        static constexpr double most = 1.6;  // where the hollow has turned into the land, in radii
        static constexpr double reach = 1.3; // no part of the surface lies further out
    };
    std::vector<Body> bodies() const; // the liquid sea first, if present, then the lakes
    // A broad-phase reach check at a radial unit vector, as in lakeReaches.
    // Pass water().level to select the measured layer in overlapping bounds.
    int lakeAt(const Vec& up, double atLevel = none) const;

    // The water at a place, in meters. Depth and shore are below 0 on land.
    struct Water {
        double level = none;           // of its surface above the ball
        double depth = -1e9;           // from there down to the ground
        double shore = -1e9;           // to the nearest shore
        bool wet() const { return depth > 0; }
    };
    // With the detail that a mesh of such cells can show. The way to the shore
    // takes much longer than the rest, about 8 ms. It is right to 3 % for half
    // of all places. For one in ten it misses a small island or pond close by,
    // and says about twice the way.
    Water water(const Vec& place, double cell, bool shore = true) const;

    // Height above the ball below or above a place, with the detail that a
    // mesh of such cells can show.
    double height(const Vec& place, double cell) const;
    struct MapSample { std::string revision; double heightM, scale; };
    std::optional<MapSample> mapSample(const Vec& up) const;
    // With `trees`, forest shows its soil, because whole trees stand on it.
    Ground ground(const Tile& tile, bool trees = false) const { return groundOf(tile, trees, false); }
    // The same as seen from above: where the sea covers the ground, its level
    // surface, in a color that tells how deep it is. Without a sea there is no
    // difference to the last bit.
    Ground surface(const Tile& tile, bool trees = false) const { return groundOf(tile, trees, true); }
    double surface(const Vec& place, double cell) const { return std::max(height(place, cell), level); }
    // The trees of a tile of level 0 to 2, at most Land::mostTrees for each of
    // level 0, then the small plants if it is one of level 0. All levels give
    // the same trees, standing on the ground given.
    // A missing streamed leaf can be retried. An empty reply is complete.
    // For L0 inspection, identify the exact input page used to build the instances.
    std::vector<Plant> plants(const Ground& ground, bool fetch = false, bool* missingLeaf = nullptr, std::string* digest = nullptr) const;
    // Gaussians as in Land: three for a tree up to level 2, then one for the
    // trees of a cell. The shape is along the axes of the planet.
    std::vector<Land::Gaussian> forest(const Ground& ground, bool fetch = false) const;

  private:
    double datum = radius;
    int64_t seed;
    double level = none, fraction = 0;
    std::shared_ptr<const Landforms> forms;
    std::shared_ptr<const ScatterPatch> sourcePatch, patch;
    std::shared_ptr<SurfaceSource> surfaceSource;
    void placeScatter(const std::shared_ptr<const ScatterPatch>& supplied);
    std::shared_ptr<const Snow> snow;
    std::optional<Small> bare, ice;
    Ground groundOf(const Tile& tile, bool trees, bool filled) const;
    std::shared_ptr<const Clearing> clearing;
    Clearing::Near clear(const Tile& tile) const;
    std::string seaOf = "water";
    std::vector<Body> lakes;
    std::shared_ptr<const class WorldMap> source;
    std::optional<PlanetSpec::HeightMap> mapSpec;
    std::string revision;
    std::optional<Vec> began; // home() without its lakes, if it has any
    friend Planet planetOf(const PlanetSpec& spec);
    struct Tree { uint32_t model; double x, z, scale, turn; }; // nominal, on the face
    std::vector<Tree> trees(const Tile& tile, bool fetch, bool* missingLeaf = nullptr, std::string* digest = nullptr) const;
};

// Plates whose continents leave this share of the ball under water, with coasts
// near height 0.
std::shared_ptr<const Landforms> platesFor(int64_t seed, double sea, int count = 0);

// The planet that a scene describes.
Planet planetOf(const PlanetSpec& spec);

} // namespace parametric
