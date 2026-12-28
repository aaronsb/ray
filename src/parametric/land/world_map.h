#pragma once
#include "climate.h"
#include <memory>
#include <optional>
#include <string>

namespace parametric {

// Numbers for places on a ball, from a file that any tool can write: heights,
// where the sea is, a climate, classes. The form is in tools/worldmap/README.md.
class WorldMap {
  public:
    using Vec = Planet::Vec; // directions have length 1
    explicit WorldMap(const std::string& path); // throws a runtime_error that says what is wrong
    // Heights of a planet, and its sea if it has one, every quarter of a degree.
    // Heights then count from the sea. This takes a few seconds of many threads.
    explicit WorldMap(const Planet& planet);
    void save(const std::string& path) const; // throws as well

    // A live dry landscape requires complete coverage and bounded relief.
    void requireTerrain(const std::string& revision, double scale) const;
    bool has(const std::string& field) const { return find(field) != nullptr; }
    // Between the cells of the file, or the mean of a wider cell, in meters.
    // Not a number where the file does not know or does not reach.
    double read(const std::string& field, const Vec& up, double cell = 0) const;
    // The cell of the file itself, for numbers that stand for something.
    double nearest(const std::string& field, const Vec& up) const;
    const std::string& classes() const { return table; } // path of a table of classes, or empty

  private:
    struct Grid { int wide, high; std::vector<float> value; }; // unknown is not a number
    struct Field { std::string name; std::vector<Grid> levels; }; // each half as fine as the one before
    void add(const std::string& name, Grid grid);
    const Field* find(const std::string& name) const;
    double value(const Field& field, int level, const Vec& place, bool smooth) const;
    double west = -180, south = -90, stepX = 1, stepY = 1; // the last two are the size of a cell, all in degrees
    std::string terrainId;
    bool around = false; // it closes at the back
    std::vector<Field> fields;
    std::string table;
};

// Any source of a climate: Ray's own rule, or a file with the same four
// numbers. The height is that of the ground, in meters.
using ClimateAt = std::function<Climate::Place(const Climate::Vec& up, double height)>;
ClimateAt climateFrom(std::shared_ptr<const WorldMap> map);
// Heights of such a file, and its sea if it has one, for the rule to read.
Climate::World worldFrom(std::shared_ptr<const WorldMap> map);
// The heights of such a file as landforms of a planet, which adds the detail
// that is finer than its cells. Its sea has to stand at height 0.
std::shared_ptr<const Landforms> landformsFrom(std::shared_ptr<const WorldMap> map, double scale = 1);
// The same for a planet. Without a sea, that is Climate::planet().
Climate::World worldFrom(const Planet& planet);

} // namespace parametric
