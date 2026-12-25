// The one table of what a star, a planet and a moon are. Each row is a name, a
// unit, the bodies that have it, where it comes from, and the formula.
//
// Dice are for causes. The rest follows, and where the causes leave no room the
// answer is none. A name has one unit for all bodies, so a file can be sorted.
#include "graph.h"
#include <algorithm>
#include <cmath>

namespace graph {
namespace {

constexpr double G = 6.6743e-11, earthMass = 5.9722e24, earthRadius = 6.371e6, sunMass = 332946; // the last in Earths
constexpr double sunRadius = 109.076, au = 1.495978707e11, day = 86400, year = 365.25; // radii of the Earth, meters, seconds, days
constexpr double pi = 3.14159265358979323846, sunlike = 5772;

// ---- From an even number between 0 and 1 to the odds that are meant
double logEven(double u, double low, double high) { return low * std::pow(high / low, u); }
double power(double u, double low, double high, double slope) { // dN/dlog x goes with x^slope
    if (std::abs(slope) < 1e-9) return logEven(u, low, high);
    const double a = std::pow(low, slope), b = std::pow(high, slope);
    return std::pow(a + u * (b - a), 1 / slope);
}
double rayleigh(double u, double sigma) { return sigma * std::sqrt(-2 * std::log1p(-u)); }
double bell(double u) { // the inverse of the normal distribution, to .00045 (Abramowitz and Stegun 26.2.23)
    const double p = std::clamp(std::min(u, 1 - u), 1e-12, .5), t = std::sqrt(-2 * std::log(p));
    const double x = t - (2.515517 + t * (.802853 + t * .010328)) / (1 + t * (1.432788 + t * (.189269 + t * .001308)));
    return u < .5 ? -x : x;
}

// ---- Relations that more than one row uses
// Earth radii of a ball of rock, iron and ice. The exponent is .306 up to one
// Earth and .274 above (Sotin and others 2007), and a third for small bodies
// that nothing presses together.
double solidRadius(double mass, double iron, double ice) {
    const double size = mass < .01 ? std::pow(.01, .306) * std::cbrt(mass / .01) : std::pow(mass, mass < 1 ? .306 : .274);
    return size * (1.07 - .21 * iron) / (1.07 - .21 * .325) * (1 + .55 * ice - .14 * ice * ice);
}
// Of a planet with a hull of hydrogen, its share between .0001 and .5.
double hulledRadius(double mass, double iron, double ice, double hydrogen, double light, double age) {
    const double hull = 2.06 * std::pow(mass, -.21) * std::pow(hydrogen / .05, .59) * std::pow(std::max(light, 1e-6), .044) * std::pow(std::max(age, .1) / 5, -.18);
    return solidRadius(mass * (1 - hydrogen), iron, ice) + hull;
}
double hillRadius(double orbit, double eccentricity, double mass, double around) { return orbit * (1 - eccentricity) * std::cbrt(mass / (3 * around)); }
double periodOf(double orbit, double masses) { return 2 * pi * std::sqrt(std::pow(orbit * au, 3) / (G * masses * earthMass)) / day; }
// Heat that arrives and glows away again, both as if spread over all of the ball.
double balanceOf(double light, double albedo) { return 278.6 * std::pow(light * (1 - albedo), .25); }

// Kroupa 2001: numbers of stars go with mass^-1.3 up to half a Sun and with
// mass^-2.3 above. In Suns, from the lightest star to 8.
double starMass(double u) {
    constexpr double a = .08, b = .5, c = 8;
    const double low = (std::pow(a, -.3) - std::pow(b, -.3)) / .3, high = b * (std::pow(b, -1.3) - std::pow(c, -1.3)) / 1.3;
    const double at = u * (low + high);
    return at < low ? std::pow(std::pow(a, -.3) - .3 * at, -1 / .3) : std::pow(std::pow(b, -1.3) - 1.3 * (at - low) / b, -1 / 1.3);
}
// The color of a glowing body as a screen shows it, the strongest part at full.
std::string glowing(double kelvin) {
    const double t = std::clamp(kelvin, 1667., 25000.), a = 1e3 / t, x = t < 4000 ? -.2661239 * a * a * a - .2343589 * a * a + .8776956 * a + .179910 : -3.0258469 * a * a * a + 2.1070379 * a * a + .2226347 * a + .240390;
    const double y = t < 2222 ? -1.1063814 * x * x * x - 1.34811020 * x * x + 2.18555832 * x - .20219683
                   : t < 4000 ? -.9549476 * x * x * x - 1.37418593 * x * x + 2.09137015 * x - .16748867
                              : 3.0817580 * x * x * x - 5.87338670 * x * x + 3.75112997 * x - .37001483;
    const double X = x / y, Z = (1 - x - y) / y;
    double c[3] = {3.2406 * X - 1.5372 - .4986 * Z, -.9689 * X + 1.8758 + .0415 * Z, .0557 * X - .2040 + 1.0570 * Z};
    const double most = std::max({c[0], c[1], c[2]});
    std::string out = "#";
    for (double v : c) {
        v = std::max(0., v / most), v = v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - .055;
        const int n = int(std::lround(255 * v));
        out += "0123456789abcdef"[n / 16], out += "0123456789abcdef"[n % 16];
    }
    return out;
}

// How many mutual Hill radii lie between the paths of two neighbors. Systems
// with less than about 10 come apart (Chambers and others 1996). The paths here
// are taken at their closest, so less is asked for. Jupiter and Saturn have 6.5.
constexpr double apart = 6;
double gapBetween(double orbitA, double eccentricityA, double massA, double orbitB, double eccentricityB, double massB, double around) {
    if (orbitA > orbitB) std::swap(orbitA, orbitB), std::swap(eccentricityA, eccentricityB), std::swap(massA, massB);
    return (orbitB * (1 - eccentricityB) - orbitA * (1 + eccentricityA)) / (std::cbrt((massA + massB) / (3 * around)) * (orbitA + orbitB) / 2);
}
bool giant(Ask& a) { return a("mass") >= 50; }

} // namespace

std::vector<Rule> rules() {
    constexpr unsigned any = Star | Planet | Moon, world = Planet | Moon;
    return {
        // ---- The star
        {"mass", "earth", Star, "odds: numbers go with mass^-1.3 below and mass^-2.3 above half a Sun (Kroupa 2001), .08 to 8 Suns", [](Ask& a) { return starMass(a.dice()) * sunMass; }},
        {"metals", "dex", Star, "odds: a bell curve of width .2 around the Sun, as nearby (Casagrande and others 2011)", [](Ask& a) { return .2 * bell(a.dice()); }},
        {"luminosity", "sun", Star, "from mass, on the main sequence (Salaris and Cassisi 2005)", [](Ask& a) {
            const double m = a("mass") / sunMass; return m < .43 ? .23 * std::pow(m, 2.3) : m < 2 ? std::pow(m, 4) : 1.4 * std::pow(m, 3.5); }},
        {"radius", "earth", Star, "from mass, on the main sequence: mass^.8, above one Sun mass^.57", [](Ask& a) {
            const double m = a("mass") / sunMass; return sunRadius * std::pow(m, m < 1 ? .8 : .57); }},
        {"temperature", "K", Star, "from light and radius (Stefan and Boltzmann)", [](Ask& a) { return sunlike * std::pow(a("luminosity") / std::pow(a("radius") / sunRadius, 2), .25); }},
        {"color", "", Star, "from temperature, as a black body on a screen (Kim and others 2002)", [](Ask& a) { return glowing(a("temperature")); }},
        {"life", "Gyr", Star, "from mass and light: 10 for the Sun, fuel over what is burnt", [](Ask& a) { return 10 * a("mass") / sunMass / a("luminosity"); }},
        {"age", "Gyr", Star, "odds: any time from .1 to 10, the age of the disk of the galaxy, or to the end of its life", [](Ask& a) {
            const double end = std::min(10., a("life")), begin = std::min(.1, .1 * end); return begin + a.dice() * (end - begin); }},
        {"disk", "earth", Star, "odds: gas and dust at birth, a hundredth of the star, a factor of 2.5 up or down (Andrews and others 2013)", [](Ask& a) {
            return a("mass") * std::min(.1, .01 * std::pow(2.5, bell(a.dice()))); }},
        {"solids", "earth", Star, "from disk and metals: .015 of the disk for the Sun (Lodders 2003)", [](Ask& a) { return .015 * a("disk") * std::pow(10, a("metals")); }},
        {"frost-line", "au", Star, "from light: where a dark grain has 170 K (Hayashi 1981)", [](Ask& a) { return 2.7 * std::sqrt(a("luminosity")); }},

        // ---- Orbits
        {"orbit", "au", Planet, "odds: evenly in its logarithm, from where dust melts to 40 au, both by the star's mass", [](Ask& a) {
            const double m = std::cbrt(a.star("mass") / sunMass); return logEven(a.dice(), .04 * m, 40 * m); }},
        {"eccentricity", "", Planet, "odds: a Rayleigh curve of .05, as in full systems (Van Eylen and others 2019)", [](Ask& a) { return std::min(.8, rayleigh(a.dice(), .05)); }},
        {"inclination", "degree", world, "odds: a Rayleigh curve of 1.5 (Fabrycky and others 2014)", [](Ask& a) { return rayleigh(a.dice(), 1.5); }},

        // ---- What it is made of
        {"mass", "earth", Planet, "odds: a giant beyond the frost line with .06 M 10^(1.2 metals), a tenth of that inside (after Johnson and others 2010), "
                                  "its mass by mass^-.31 up to 13 Jupiters (Cumming and others 2008). Else .02 to 30, small ones most", [](Ask& a) {
            const double m = a.star("mass") / sunMass, chance = std::min(.5, (a("orbit") > a.star("frost-line") ? .06 : .006) * m * std::pow(10, 1.2 * a.star("metals"))), u = a.dice();
            return u < chance ? power(u / chance, 50, 13 * 317.8, -.31) : power((u - chance) / (1 - chance), .02, 30, -.2); }},
        {"ice", "", Planet, "odds: .2 to .6 of the solid part beyond the frost line, up to .002 inside", [](Ask& a) {
            return a("orbit") > a.star("frost-line") ? .2 + .4 * a.dice() : logEven(a.dice(), 1e-5, 2e-3); }},
        {"iron", "", Planet, "odds: a bell curve of width .06 around .325 of rock and iron, as the Earth has it", [](Ask& a) {
            return (1 - a("ice")) * std::clamp(.325 + .06 * bell(a.dice()), .05, .7); }},
        {"rock", "", world, "the rest of the solid part", [](Ask& a) { return std::max(0., 1 - a("ice") - a("iron")); }},
        {"hydrogen", "", Planet, "a giant: what is not solid, 57.9 Earths at one Jupiter, by mass^.61 (Thorngren and others 2016). Else none where the star blows it away: "
                                 "solid radius under 10^(.37 - .09 log period), seen up to 100 days and kept beyond (Van Eylen and others 2018). Else odds, .003 to a hundredth of the mass in Earths", [](Ask& a) {
            const double m = a("mass");
            if (giant(a)) return std::clamp(1 - 57.9 * std::pow(m / 317.8, .61) / m, .1, .97);
            if (solidRadius(m, a("iron"), a("ice")) < std::pow(10, .37 - .09 * std::log10(std::min(100., a("period"))))) return 0.;
            return logEven(a.dice(), .003, std::clamp(m / 100, .01, .5)); }},
        {"radius", "earth", Planet, "solid: mass^.306 or ^.274 (Sotin and others 2007), iron and ice after Zeng and others 2016 and 2019. A hull of hydrogen after Lopez and Fortney 2014. "
                                    "Giants through Saturn and Jupiter, then mass^-.04 (Chen and Kipping 2017)", [](Ask& a) {
            const double m = a("mass"), iron = a("iron"), ice = a("ice"), h = a("hydrogen");
            if (h <= 0) return solidRadius(m, iron, ice);
            if (m < 50) return hulledRadius(m, iron, ice, h, a("light"), a.star("age"));
            const auto between = [&](double m0, double r0, double m1, double r1) { return r0 * std::pow(m / m0, std::log(r1 / r0) / std::log(m1 / m0)); };
            return m < 95.2 ? between(50, 7.2, 95.2, 9.14) : m < 317.8 ? between(95.2, 9.14, 317.8, 10.97) : 10.97 * std::pow(m / 317.8, -.04); }},

        // ---- A moon, from the planet it goes around
        {"mass", "earth", Moon, "odds: of a giant a millionth to a ten thousandth of it (Canup and Ward 2006). Of others, born of a blow, up to a fiftieth (Canup 2004)", [](Ask& a) {
            const double m = a.up("mass"); return a.up("hydrogen") > 0 ? m * logEven(a.dice(), 1e-6, 1e-4) : m * logEven(a.dice(), 1e-6, 2e-2); }},
        {"ice", "", Moon, "odds: .2 to .6 around a planet with ice, none around others", [](Ask& a) { return a.up("ice") > .05 ? .2 + .4 * a.dice() : 0.; }},
        {"iron", "", Moon, "odds: .02 to .25 of rock and iron", [](Ask& a) { return (1 - a("ice")) * (.02 + .23 * a.dice()); }},
        {"radius", "earth", Moon, "as for a solid planet", [](Ask& a) { return solidRadius(a("mass"), a("iron"), a("ice")); }},
        {"innermost", "au", Moon, "twice the distance at which the planet would tear it apart (Roche)", [](Ask& a) {
            return 2 * 2.44 * a.up("radius") * earthRadius / au * std::cbrt(a.up("density") / a("density")); }},
        {"outermost", "au", Moon, "about half of the room that the star leaves the planet (Domingos and others 2006)", [](Ask& a) { return .49 * a.up("hill"); }},
        {"orbit", "au", Moon, "odds: evenly in its logarithm, from innermost to a tenth of outermost, or to 40 radii of the planet if that is more", [](Ask& a) {
            const double low = a("innermost"), high = std::min(a("outermost"), std::max(.1 * a("outermost"), 40 * a.up("radius") * earthRadius / au));
            return high > low ? logEven(a.dice(), low, high) : low; }},
        {"eccentricity", "", Moon, "odds: a Rayleigh curve of .01, tides make it round", [](Ask& a) { return std::min(.3, rayleigh(a.dice(), .01)); }},

        // ---- What follows from mass, radius and place
        {"density", "g/cm3", any, "from mass and radius", [](Ask& a) { return 5.5134 * a("mass") / std::pow(a("radius"), 3); }},
        {"gravity", "m/s2", any, "from mass and radius", [](Ask& a) { return G * a("mass") * earthMass / std::pow(a("radius") * earthRadius, 2); }},
        {"escape", "km/s", any, "the speed that leaves it for good, from mass and radius: how deep its gravity well is", [](Ask& a) {
            return std::sqrt(2 * G * a("mass") * earthMass / (a("radius") * earthRadius)) / 1000; }},
        {"period", "day", world, "from orbit and both masses (Kepler)", [](Ask& a) { return periodOf(a("orbit"), a.up("mass") + a("mass")); }},
        {"hill", "au", Planet, "how far its own gravity rules (Hill)", [](Ask& a) { return hillRadius(a("orbit"), a("eccentricity"), a("mass"), a.star("mass")); }},
        {"light", "earth", world, "from the star's light and the distance, the mean of a year. The Earth gets 1", [](Ask& a) {
            const bool moon = a.kind() == Moon; const double e = moon ? a.up("eccentricity") : a("eccentricity"), d = moon ? a.up("orbit") : a("orbit");
            return a.star("luminosity") / (d * d * std::sqrt(1 - e * e)); }},

        // ---- Its turning
        {"first-day", "hour", world, "odds: evenly in its logarithm, 6 to 40 at birth", [](Ask& a) { return logEven(a.dice(), 6, 40); }},
        {"lock-time", "Gyr", world, "until one side faces what it goes around, by tides (Gladman and others 1996). A factor of ten or worse", [](Ask& a) {
            const bool gas = a.kind() == Planet && a("hydrogen") > .05; const double Q = gas ? 1e5 : 100, k2 = gas ? .4 : .3, R = a("radius") * earthRadius, spin = 2 * pi / (a("first-day") * 3600);
            const double pull = a.up("mass") * earthMass; return spin * std::pow(a("orbit") * au, 6) * .33 * a("mass") * earthMass * Q / (3 * G * pull * pull * k2 * R * R * R) / (year * day * 1e9); }},
        {"day", "hour", world, "one turn against the stars: the first day, slowed evenly until lock-time, then the period", [](Ask& a) {
            const double left = 1 - a.star("age") / a("lock-time"), locked = a("period") * 24; return left <= 0 ? locked : std::min(a("first-day") / left, std::max(locked, a("first-day"))); }},
        {"tilt", "degree", world, "odds: the axis points anywhere (Kokubo and Ida 2007). None once one side faces what it goes around", [](Ask& a) {
            return a.star("age") >= a("lock-time") ? 0. : std::acos(1 - 2 * a.dice()) * 180 / pi; }},
        {"sun-day", "hour", world, "from noon to noon", [](Ask& a) -> Value {
            const double turn = std::cos(a("tilt") * pi / 180) < 0 ? -1 / a("day") : 1 / a("day"), around = 1 / (24 * (a.kind() == Moon ? a.up("period") : a("period"))), rest = std::abs(turn - around);
            if (rest < 1e-5 * around) return Value::nothing("one side always faces the star");
            return 1 / rest; }},

        // ---- Warmth and air, without weather
        {"albedo", "", world, "odds: what it sends back of the light, .3 to .5 with a hull of hydrogen, .4 to .8 with ice outside, else .08 to .35. A climate would work it out", [](Ask& a) {
            const double u = a.dice(); return a.kind() == Planet && a("hydrogen") > 0 ? .3 + .2 * u : a("ice") > .1 ? .4 + .4 * u : .08 + .27 * u; }},
        {"balance", "K", world, "warmth in balance with the light, without what air keeps", [](Ask& a) { return balanceOf(a("light"), a("albedo")); }},
        {"air", "", world, "can it keep one: light under .43 (escape / 5.03)^4, the line through Mars (Zahnle and Catling 2017). Below 30 K even nitrogen lies on the ground", [](Ask& a) {
            if (a.kind() == Planet && a("hydrogen") > 0) return "hydrogen";
            return a("light") > .431 * std::pow(a("escape") / 5.03, 4) ? "lost" : a("balance") < 30 ? "frozen" : "can stay"; }},

        // ---- Who is there at all
        {"candidates", "", Star, "odds: 0 to 16 places where a planet may have begun. A free choice", [](Ask& a) { return std::floor(17 * a.dice()); }},
        {"candidates", "", Planet, "odds: 3 to 8 moons may have begun around one with a hull of hydrogen, one around every third other", [](Ask& a) {
            const double u = a.dice(); return a("hydrogen") > 0 ? 3 + std::floor(6 * u) : u < 1. / 3 ? 1. : 0.; }},
        {"room", "", Planet, "the heaviest is settled first. Others need 6 mutual Hill radii to each heavier one, and matter that is left in the disk", [](Ask& a) -> Value {
            if (a.pinned()) return "yes";
            double mass = a("mass"), solids = mass * (1 - a("hydrogen"));
            for (const auto& o : a.heavier()) {
                if (gapBetween(a("orbit"), a("eccentricity"), a("mass"), o.orbit, o.eccentricity, o.mass, a.star("mass")) < apart) return Value::nothing("too close to " + o.id);
                mass += o.mass, solids += o.solids;
            }
            if (solids > a.star("solids")) return Value::nothing("no solid matter is left");
            if (mass > a.star("disk")) return Value::nothing("no gas is left");
            return "yes"; }},
        {"room", "", Moon, "as for a planet, between innermost and outermost, and at least 200 km in radius. All together keep below 2 ten thousandths of a giant", [](Ask& a) -> Value {
            if (a.pinned()) return "yes";
            if (a("innermost") >= a("outermost")) return Value::nothing("the star leaves no room");
            if (a("radius") * earthRadius < 2e5) return Value::nothing("too small to be round");
            double mass = a("mass");
            for (const auto& o : a.heavier()) {
                if (gapBetween(a("orbit"), a("eccentricity"), a("mass"), o.orbit, o.eccentricity, o.mass, a.up("mass")) < apart) return Value::nothing("too close to " + o.id);
                mass += o.mass;
            }
            if (a.up("hydrogen") > 0 && mass > 2e-4 * a.up("mass")) return Value::nothing("no matter is left");
            return "yes"; }},
        {"planets", "", Star, "how many have room", [](Ask& a) { return double(a.count()); }},
        {"moons", "", Planet, "how many have room", [](Ask& a) { return double(a.count()); }},

        // ---- A word for it, read off at the end
        {"class", "", Star, "from temperature (limits after Pecaut and Mamajek 2013)", [](Ask& a) {
            const double t = a("temperature"); return t >= 30000 ? "O" : t >= 10000 ? "B" : t >= 7500 ? "A" : t >= 6000 ? "F" : t >= 5200 ? "G" : t >= 3900 ? "K" : "M"; }},
        {"class", "", world, "from what it is made of", [](Ask& a) {
            if (a.kind() == Planet && giant(a)) return "giant";
            if (a.kind() == Planet && a("hydrogen") > 0) return "hulled";
            return a("ice") > .1 ? "ice and rock" : "rock"; }},
    };
}

} // namespace graph
