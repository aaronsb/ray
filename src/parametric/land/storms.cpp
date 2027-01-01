#include "air.h"

namespace parametric {

// The decoder bounds the entire field at 128 cells. Test the direction
// directly so sparse bands need no second spatial index or sky rotation.
std::vector<Weather::Thunderstorm> Weather::storms(const Tile& tile) const {
    std::vector<Thunderstorm> out;
    if (tile.level >= firstDeck)
        for (const auto& storm : air->grid->storms)
            if (Planet::under(storm.up, tile.level) == tile) out.push_back(storm);
    return out;
}

} // namespace parametric
