// What a star system brings along beside its rules: kinds, units, columns, and
// what may contradict itself.
#include "stars.h"
#include "../climate/rows.h"
#include <cmath>

namespace stars {
namespace {
using namespace graph;

constexpr double auInKm = 1.495978707e8;

void check(Graph& g, Entry& b, std::vector<std::string>& out) {
    const auto number = [&](Entry& of, const char* name) { return g.get(of, name).number; };
    if (b.kind == Star) {
        if (b.stated.count(named::foundPull) != b.stated.count(named::foundPeriod)) out.push_back(std::string("a list is complete down to a pull and up to a period, so ") + named::foundPull + " and " + named::foundPeriod + " count only together");
        if (number(b, "age") > number(b, "life")) out.push_back("the star is older than the time it burns hydrogen, and the generator knows no later life");
    }
    if (b.kind == Belt) {
        if (number(b, "outer") <= number(b, "inner")) out.push_back(b.id + " ends before it begins");
        if (number(b, "mass") <= 0) out.push_back(b.id + " has no mass");
        return;
    }
    if (b.kind == Ring) {
        if (number(b, "outer") <= number(b, "inner")) out.push_back(b.id + " ends before it begins");
        if (number(b, "inner") < number(*b.parent, "radius") * 6371) out.push_back(b.id + " begins inside of " + b.parent->id);
        return;
    }
    if (number(b, "mass") <= 0 || number(b, "radius") <= 0) out.push_back(b.id + " has no mass or no size");
    if (b.kind == Star) return;
    Entry& p = *b.parent;
    if (b.stated.count("orbit") && b.stated.count("period")) {
        // Kepler, in years, au and masses of the Sun
        const double year = std::sqrt(std::pow(number(b, "orbit"), 3) * 332946 / (number(p, "mass") + number(b, "mass"))) * 365.25;
        if (std::abs(number(b, "period") / year - 1) > .02) out.push_back("orbit and period of " + b.id + " do not fit the mass of " + p.id);
    }
    if (number(b, "mass") >= number(p, "mass")) out.push_back(b.id + " outweighs " + p.id);
    const double solid = number(b, "ice") + number(b, "iron") + number(b, "rock");
    if (std::abs(solid - 1) > 1e-4) out.push_back("the solid parts of " + b.id + " do not add up to 1");
    if (number(b, "orbit") * (1 - number(b, "eccentricity")) * auInKm <= (number(p, "radius") + number(b, "radius")) * 6371) out.push_back(b.id + " runs into " + p.id);
    if (b.kind == Moon && number(b, "orbit") > .5 * number(p, "hill")) out.push_back(b.id + " is so far out that the star takes it away");
}

// A column of one property. Kinds that do not have it leave it empty.
Column plain(const char* name, const char* unit, double times = 1, bool left = false) { return {name, unit, left, [=](Graph& g, Entry& b) { return cell(g, b, name, times); }}; }

Module make() {
    Module m;
    m.program = "system";
    m.version = 4;
    m.root = "star";
    m.kinds = {{Star, "star", {{Planet, "candidates", "p"}, {Belt, "belt-places", "b"}}}, {Planet, "planet", {{Moon, "candidates", "m"}, {Ring, "ring-places", "r"}}}, {Moon, "moon"}, {Ring, "ring"}, {Belt, "belt"}};
    m.rules = rules();
    m.units = {{"", "earth", "sun", 332946}, {"", "earth", "jupiter", 317.8}, {"", "earth", "moon", .0123}, {"", "earth", "kg", 1 / 5.9722e24}, // masses, but for a radius:
               {"radius", "earth", "km", 1 / 6371.}, {"radius", "earth", "sun", 109.076}, {"radius", "earth", "jupiter", 10.97},
               {"", "au", "km", 1 / auInKm}, {"", "km", "au", auInKm}, {"", "day", "hour", 1 / 24.}, {"", "day", "year", 365.25}, {"", "hour", "day", 24}, {"", "hour", "minute", 1 / 60.}, {"", "Gyr", "Myr", 1e-3}};
    const Range positive{0, HUGE_VAL, true}, some{0, HUGE_VAL}, share{0, 1}, half{0, 180}; // half: a turn, in degrees
    for (const char* name : {"mass", named::leastMass, "radius", "density", "gravity", "escape", "orbit", "period", "day", "first-day", "sun-day", "lock-time", "luminosity", "temperature", "life", "inner", "outer", "smallest", "largest", "air-weight", "air-height", "warmth"}) m.ranges[name] = positive;
    for (const char* name : {"age", "light", "balance", "pressure", "volcanoes", "disk", "solids", "gas", "moon-matter", "frost-line", "inner-edge", "outer-edge", "hill", "candidates", "ring-places", "belt-places", "planets", "moons", "belts", "leftover", "bodies", named::foundPull, named::foundPeriod, "climate-pressure", "climate-carbon-dioxide", "water-hot", "water-cold"}) m.ranges[name] = some;
    for (const char* name : {"ice", "iron", "rock", "hydrogen", "albedo", "climate-albedo", "cold", "sea", "white", "cloud", "nitrogen", "carbon-dioxide", "methane", "lets-through", "survives"}) m.ranges[name] = share;
    for (const char* name : {"tilt", "inclination", named::view}) m.ranges[name] = half;
    m.ranges["eccentricity"] = {0, .999};
    m.there = "room", m.order = "orbit";
    // Whoever states what it weighs or where it goes wants it to be there.
    // Another color or another tilt pushes nobody away.
    m.placing = {"room", "mass", named::leastMass, "orbit", "period", "eccentricity", "inner", "outer"};
    m.check = check;
    m.columns = {{"body", "", true, [](Graph&, Entry& b) { return b.id; }}, plain("class", "", 1, true), plain("mass", "Earths"), plain("radius", "km", 6371), plain("gravity", "m/s2"), plain("escape", "km/s"),
                 {"orbit", "au, km", false, [](Graph& g, Entry& b) { return b.kind == Star ? "" : cell(g, b, "orbit", b.kind & (Planet | Belt) ? 1 : auInKm) + (b.kind & (Planet | Belt) ? " au" : " km"); }},
                 plain("period", "days"), plain("day", "hours"), plain("tilt", "deg"), plain("light", "Earth=1"),
                 {"balance", "K", false, [](Graph& g, Entry& b) { return cell(g, b, b.kind == Star ? "temperature" : "balance"); }},
                 {"air", "", true, [](Graph& g, Entry& b) { return b.kind & (Star | Ring | Belt) ? "" : g.get(b, "air").text; }},
                 {"bar", "", false, [](Graph& g, Entry& b) { return b.kind & (Star | Ring | Belt) || !g.get(b, "pressure").is() ? "" : cell(g, b, "pressure"); }},
                 {"water", "", true, [](Graph& g, Entry& b) { return b.kind & (Star | Ring | Belt) ? "" : g.get(b, "water").text; }},
                 {"moons", "", false, [](Graph& g, Entry& b) { return b.kind == Planet ? cell(g, b, "moons") : ""; }}};
    m.title = [](Graph& g) {
        const auto s = [&](const char* name) { return three(g.get(g.root(), name).number); };
        return "a star of class " + g.get(g.root(), "class").text + " with " + three(g.get(g.root(), "mass").number / 332946) + " suns, " + s("age") + " of " + s("life") + " billion years old, " +
               s("planets") + " planets from " + s("candidates") + " candidates, frost line at " + s("frost-line") + " au, solids for " + s("solids") + " Earths";
    };
    m.rank = "escape", m.ranked = "the deepest gravity well", m.ordered = "from the star outward";
    m.nothing = {"no", "none", "lost"}, m.tells = {"class", "mass", "light"};
    addClimate(m, Planet | Moon);
    m.example = "p3.mass=2", m.examples = "p3.mass=2, \"p1.mass=1 jupiter\", p2.room=none";
    return m;
}
} // namespace

const Module& systems() {
    static const Module m = make();
    return m;
}
} // namespace stars
