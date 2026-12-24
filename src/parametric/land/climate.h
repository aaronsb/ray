#pragma once
#include "planet.h"
#include <cmath>
#include <functional>

namespace parametric {

// The classes of Koeppen and Geiger by the rules of Peel, Finlayson and
// McMahon 2007, table 1. They hold for water on a world with a year.
enum class Koppen : uint8_t { None, Af, Am, Aw, BWh, BWk, BSh, BSk, Csa, Csb, Csc, Cwa, Cwb, Cwc, Cfa, Cfb, Cfc,
                              Dsa, Dsb, Dsc, Dsd, Dwa, Dwb, Dwc, Dwd, Dfa, Dfb, Dfc, Dfd, ET, EF };

// A year in months, January first: mean warmth in degrees Celsius, and what
// falls, melted, in millimeters.
struct Year { std::array<double, 12> warmth, rain; };
Koppen classOf(const Year& year);
const char* nameOf(Koppen kind);

// The climate of a place on a ball, as a function of place alone. This is a
// simple stand-in on the side of the generator: curves over latitude, and one
// look along the wind for water and mountains, and the vapor that the Hadley
// cells carry toward the equator. A map made by a real model of the air can
// take its place. With the heights and coasts of the Earth it makes 11 % of the
// land tropical where 19 % are, 38 % arid where 30 are, and 21 % polar where 13
// are.
// at() is const and keeps nothing, so any thread may ask, if height and sea may
// be asked by any thread.
class Climate {
  public:
    using Vec = Planet::Vec; // directions have length 1
    static constexpr double lapse = 6.5e-3; // degrees for each meter up, as in the standard atmosphere

    struct Substance {
        const char* name = "water";
        double lift = 2.5e6; // joules that turn a kilogram into vapor
    };
    struct World {
        // Meters above the zero level, as the mean of a cell this wide.
        std::function<double(const Vec& up, double cell)> height;
        // The share of such a cell that is large water. Empty if there is none.
        std::function<double(const Vec& up, double cell)> sea;
        double mean = 15, contrast = 28; // warmth of the whole ball, and how much of it depends on latitude
        double sun = 1;                  // light, as a share of what the Earth gets
        double day = 24;                 // hours. Belts of wind and rain widen with it
        // How wet the air stays far from any sea, as a share of the air above
        // one. On Earth 40 % of the rain on land rose from land (van der Ent
        // and others 2010). Where there are seas, the Hadley cells add to that
        // near the equator and take from it in the belts beside.
        double inland = .4;
        Substance falls;
    };
    struct Place {
        double warmth = 0, swing = 0; // mean of the year, and warmest less coldest month, in degrees Celsius
        double rain = 0, summer = .5; // mm in a year, and the share of it in the warmer half
        double sea = 0;               // the share of large water around it
        bool north = true, water = true;
        // How many degrees the dew point near the ground lies below the
        // warmth, as a mean over the day in the warmer half of the year. 0 is
        // fog. Drops form about 125 m up for each degree. A guess from how much
        // rain there is against what the warmth can take up: 4 at sea, about 5
        // where it is wet and 20 in a desert.
        double spread() const;
        Year year() const;
        bool known() const { return std::isfinite(warmth + swing + rain + summer); } // a file may not know
        Koppen kind() const { return water && known() ? classOf(year()) : Koppen::None; }
    };

    static World planet(int64_t seed = 1); // Ray's own, which has no sea
    explicit Climate(World world) : world(std::move(world)) {}
    // With the height of the ground there, or that of a cell of 25 km.
    Place at(const Vec& up, double height) const;
    Place at(const Vec& up) const { return at(up, world.height(up, 25000)); }

  private:
    World world;
};

} // namespace parametric
