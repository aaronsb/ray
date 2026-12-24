#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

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
};

class Landforms {
  public:
    using Vec = std::array<double, 3>;
    // Noise of the planet, about -1 to 1, for the places asked about: the sum of
    // waves from one length to another, in meters, halved each time, and each
    // `less` times as high as the one before. Layers from 60 to 79 are for sources.
    using Noise = std::function<std::vector<double>(int layer, double from, double to, double less)>;
    virtual ~Landforms() = default;
    // Directions have length 1. What cells this wide, in meters, cannot show may
    // be left out. The answer has to be the same whenever a place is asked for,
    // to the last bit and from any thread, because tiles share their edges.
    virtual std::vector<Landform> at(const std::vector<Vec>& up, double cell, const Noise& noise) const = 0;
    // A good place to begin: dry land. Without one, the planet looks for it.
    virtual std::optional<Vec> start() const { return {}; }
};

// What moving plates leave behind, worked out without moving them: 9 to 14 of
// them, each with a direction and most with a continent. The continents reach
// `edge` kilometers further than they were laid out. platesFor() in planet.h
// finds the edge for a share of sea.
std::shared_ptr<const Landforms> plates(int64_t seed, double edge);

} // namespace parametric
