#pragma once
#include "clearing.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace parametric {

// Any tile of a landscape, as a function of seed and place alone.
// tools/landscape describes the same world in Python, and heights agree with
// terrain.py. All members are const and share nothing, so any thread may ask.
//
// x and z are meters from the middle of the valley, y is up, north is -z.
// The ground is flat here: to bend it like the Earth, lower ground, plants and
// Gaussians alike by (x*x + z*z) / (2 * 6371000).
class Land {
  public:
    static constexpr double side = 131072; // of the square that tiles divide
    static constexpr int cells = 64;       // along a tile, at every level
    static constexpr int mostSmall = 1640; // separate L0 slots for undergrowth
    static constexpr int mostTrees = 800;  // on a tile of level 0
    static constexpr int levels = 11;      // tiles of 128 m to the whole square

    // A quadtree: tile (x, z) of a level holds (2x, 2z) to (2x+1, 2z+1) of
    // the level below. Counts start at the corner with the lowest x and z.
    // The flat world is face 0. A planet would have six.
    struct Tile {
        int face = 0, level = 0;
        int64_t x = 0, z = 0;
        double size() const { return 128. * double(int64_t(1) << level); }
        double cell() const { return size() / cells; }
        double west() const { return double(x) * size() - side / 2; }
        double north() const { return double(z) * size() - side / 2; }
        Tile child(int i) const { return {face, level - 1, 2 * x + (i & 1), 2 * z + (i >> 1)}; }
    };

    // What the ground shows, in the order of COVERS in generate.py.
    enum Cover : uint8_t { Soil, Forest0, Forest1, Forest2, Forest3, Meadow0, Meadow1, Field, Rock0, Rock1, Snow };
    static const std::array<std::array<float, 3>, 11> coverColors;

    // Points go along x first. Cells are cut from their lowest corner to
    // their highest, and at() gives the height on those two triangles.
    struct Ground {
        Tile tile;
        std::vector<float> height;                 // 65 x 65
        std::vector<std::array<float, 3>> normal;  // 65 x 65
        std::vector<Cover> cover;                  // 64 x 64
        double at(double x, double z) const;
    };

    // Stock models follow plants.models() order. Scene prototypes carry
    // their own names and use mesh detail instead of analytic crown data.
    struct Model {
        std::string name;
        int variant;
        double height, crown, leaves; // meters, radius in meters, square meters
        int color;                    // of forestColors
        double trunk = 0;             // radius in meters at the height of a chest
        bool flexible = false;         // root-fixed blade mesh
        bool small() const { return trunk == 0; }
    };
    static const std::vector<Model>& models(bool layered = true, bool meadow = true);
    struct Plant {
        uint32_t model;
        float x, y, z, scale, turn; // turn in degrees around y
    };

    // As a row of stands.py: place, shape (xx, xy, xz, yy, yz, zz), leaf area,
    // and 1 up for one of forestColors. Those are the mean colors of what one
    // sees of the models of trees, leaves and bark, and two more for stands with
    // some gold trees in them.
    struct Gaussian { float at[3], shape[6], area, kind; };
    static const std::array<std::array<float, 3>, 8> forestColors;

    // Plants stay out of a clearing. Without one, nothing changes.
    explicit Land(int64_t seed = 1, std::shared_ptr<const Clearing> clearing = {}) : seed(seed), clearing(std::move(clearing)) {}

    // Height with the detail that a mesh of such cells can show.
    double height(double x, double z, double cell) const;
    // The same on a square of n x n places that lie a cell apart, x first.
    std::vector<float> grid(double west, double north, double cell, int n) const;
    // With `trees`, forest shows its soil, because whole trees stand on it.
    Ground ground(const Tile& tile, bool trees = false) const;
    // Everything that grows on a tile of level 0, trees first.
    std::vector<Plant> plants(const Ground& ground) const;
    // The same trees up to level 2, then a Gaussian for the trees of a cell.
    // Both want the ground as ground() made it, not bent yet.
    std::vector<Gaussian> forest(const Ground& ground) const;

  private:
    int64_t seed;
    std::shared_ptr<const Clearing> clearing;
    Clearing::Near clear(const Tile& tile) const;
    struct Tree { uint32_t model; double x, z, scale, turn; };
    std::vector<double> heights(double x, double z, double step, int n, double cell) const;
    std::vector<Tree> trees(const Tile& tile) const;
};

} // namespace parametric
