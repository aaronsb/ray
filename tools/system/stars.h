// Star systems as a module of tools/graph: a star, its planets, their moons and rings, and belts.
#pragma once
#include "../graph/graph.h"

namespace stars {

enum : graph::Kinds { Star = 1, Planet = 2, Moon = 4, Ring = 8, Belt = 16 };
// Names of what observers bring along. They stand here once, so that they are easy to change.
namespace named {
constexpr const char *leastMass = "least-mass", *view = "view", *transits = "transits", *foundPull = "found-pull", *foundPeriod = "found-period", *fits = "fits";
}
std::vector<graph::Rule> rules(); // rules.cpp
const graph::Module& systems();    // stars.cpp, with the climate of tools/climate

} // namespace stars
