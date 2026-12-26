// The one table of what a star, a planet and a moon are. Each row is a name, a
// unit, the bodies that have it, where it comes from, and the formula.
//
// Dice are for causes. The rest follows, and where the causes leave no room the
// answer is none. A name has one unit for all bodies, so a file can be sorted.
#include "stars.h"
#include "glow.h"
#include "places.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace stars {
using graph::Ask, graph::Origin, graph::Rule, graph::Value;
using Body = graph::Entry;
using System = graph::Graph;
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
// What a giant sends back of the light, by how warm it is and by its star: Sudarsky, Burrows and Pinto 2000, tables 1a and
// 1b. Clouds of water between 150 and 350 K are the whitest. Without clouds up to 900 K sodium and potassium take the light,
// and more so up to 1500 K. Beyond, dust as of rock floats so high that it is bright again. For each star two of their
// models are the ends of the odds: with a hundredth of the water frozen out and with all of it, then with the two
// courses of warmth in the air, then a tenth around the one value, as exact as they say it is.
double giantAlbedo(double light, double star, double u) {
    struct Row { double star, water[2], clear[2], dark[2], dust; }; // their types of star are M4, K4, G7, G2, F7 and A8. The K are ours
    static constexpr Row rows[] = {{3200, {.16, .56}, {.005, .01}, {.005, .08}, .51}, {4600, {.25, .70}, {.04, .05}, {.005, .11}, .53}, {5550, {.34, .79}, {.07, .10}, {.02, .15}, .55},
                                   {5770, {.37, .81}, {.09, .12}, {.03, .16}, .55}, {6250, {.40, .84}, {.10, .14}, {.03, .18}, .56}, {7600, {.47, .88}, {.13, .17}, {.04, .21}, .57}};
    // The warmth that decides is that of a body that sends back .3, a free choice: with its own it would have to know the answer.
    const double warm = balanceOf(light, .3);
    if (warm < 150) return .3 + .2 * u; // as before. Theirs are .16 to .63, and the .343 that they quote for Jupiter lies within both
    int i = 0; while (i < 4 && rows[i + 1].star < star) ++i;
    const double part = std::clamp((star - rows[i].star) / (rows[i + 1].star - rows[i].star), 0., 1.);
    const auto odds = [&](const Row& r) { return warm < 350 ? r.water[0] + u * (r.water[1] - r.water[0]) : warm < 900 ? r.clear[0] + u * (r.clear[1] - r.clear[0]) : warm < 1500 ? r.dark[0] + u * (r.dark[1] - r.dark[0]) : r.dust * (.9 + .2 * u); };
    return (1 - part) * odds(rows[i]) + part * odds(rows[i + 1]);
}

// Stars that live now, in Suns, from the lightest one to 8. As many are born as
// Kroupa 2001 has it: with mass^-1.3 up to half a Sun and mass^-2.3 above. They
// are born evenly over 10 billion years, and one that lives shorter is seen only
// for that share of the time: life goes with mass^-3, and with mass^-2.5 / 1.4 above 2.
double livingStar(double u) {
    struct Piece { double from, to, slope, height; };
    static const Piece pieces[] = {{.08, .5, -1.3, 1}, {.5, 1, -2.3, .5}, {1, 2, -5.3, .5}, {2, 8, -4.8, .5 / 1.4}};
    const auto stars = [](const Piece& p, double to) { return p.height * (std::pow(to, p.slope + 1) - std::pow(p.from, p.slope + 1)) / (p.slope + 1); };
    double all = 0;
    for (const Piece& p : pieces) all += stars(p, p.to);
    double at = u * all;
    for (const Piece& p : pieces) {
        const double here = stars(p, p.to);
        if (at <= here || &p == std::end(pieces) - 1) return std::min(p.to, std::pow(std::pow(p.from, p.slope + 1) + at * (p.slope + 1) / p.height, 1 / (p.slope + 1)));
        at -= here;
    }
    return 8;
}
// Of the light that a star gets, the share between two temperatures of the star
// lets water be liquid (Kopparapu and others 2014, equation 4 and table 1).
double waterLimit(double kelvin, double sun, double a, double b, double c, double d) {
    const double t = std::clamp(kelvin, 2600., 7200.) - 5780;
    return sun + t * (a + t * (b + t * (c + t * d)));
}
double smooth(double from, double to, double x) { const double t = std::clamp((x - from) / (to - from), 0., 1.); return t * t * (3 - 2 * t); }

// Light of a star that burns hydrogen, in Suns.
double burning(double m) { return m < .43 ? .23 * std::pow(m, 2.3) : m < 2 ? std::pow(m, 4) : 1.4 * std::pow(m, 3.5); }
// The color of a glowing body as a screen shows it, the strongest part at full.
std::string glowing(double kelvin) {
    std::string out = "#";
    for (double v : glow(kelvin)) {
        v = v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - .055;
        const int n = int(std::lround(255 * v));
        out += "0123456789abcdef"[n / 16], out += "0123456789abcdef"[n % 16];
    }
    return out;
}

// ---- One step down: from a body to what grows around it
// It is the same step from a star to planets and from a planet to moons. A body
// offers matter that lies around it, and conditions. Some sorts of things fit.
// The heaviest takes its share from the matter within its reach, and a lighter
// one stays only where there is room and matter left. What it hands on is the
// next table's business. Another level is another table.
struct Sort { std::function<double(Ask&)> chance; double low, high, slope; bool share; }; // share: of the mass it goes around
struct Step {
    const char *matter, *gas;      // what the parent offers: around it by distance, and in one pot, or none
    double slope;                  // matter for each step in the logarithm of distance goes with distance^slope. Both slopes are free choices for planets: dust and young planets drifted inward
    double near;                   // how many things begin there goes with distance^near, for the same step
    const char* line;              // beyond this distance there is more, or none
    double more;                   // so many times
    double inward, outward;        // it takes from so far inside and outside of its orbit
    double apart;                  // mutual Hill radii between two paths at their closest
    double smallest;               // km. What is smaller is not listed
    double round, flat;            // spreads of eccentricity and, in degrees, of inclination
    double iron, ironSpread;       // of rock and iron
    std::vector<Sort> sorts;       // chances add up to 1
};
const Step& stepTo(graph::Kinds child) {
    static const Step planets{"solids", "gas", -.2, -.15, "frost-line", 3, 1.5, 4, 6, 0, .083, 1.5, .325, .06,
        {{[](Ask& a) { const double cold = a("cold"); return std::min(.5, (.006 + .054 * cold) * a.up("mass") / sunMass * std::pow(10, 1.2 * a.up("metals"))); }, 50, 13 * 317.8, -.31, false},
         {[](Ask&) { return 1.; }, .03, 30, 0, false}}};
    static const Step moons{"moon-matter", nullptr, 0, 0, nullptr, 1, 2, 2, 6, 200, .01, 1.5, .13, .06,
        {{[](Ask& a) { return a.up("hydrogen") > 0 ? 1. : 0.; }, 1e-6, 1e-4, 0, true},
         {[](Ask&) { return 1.; }, 1e-6, 2e-2, 0, true}}};
    return child == Planet ? planets : moons;
}
// ---- What observers know
// The pull of a planet makes its star go to and fro. What is measured is its mass
// times the sine of the angle between the axis of its path and the line of sight:
// 90 degrees is edge-on. One angle holds for the system, unless a planet has its own.
constexpr double degree = pi / 180;
double ownView(const Body& planet) { // in degrees, or -1 if nothing about this planet gives it
    using namespace named;
    if (const Value* v = Ask::given(planet, view)) return v->number;
    const Value *mass = Ask::given(planet, "mass"), *least = Ask::given(planet, leastMass), *seen = Ask::given(planet, transits);
    if (mass && least && least->number <= mass->number) return std::asin(least->number / mass->number) / degree;
    return seen && seen->text == "yes" ? 90 : -1;
}
Value viewOfStar(Ask& a) {
    using namespace named;
    const Body* best = nullptr; // the heaviest that knows it
    double weight = -1, sine = 0;
    std::string because;
    struct Seen { const Body* body; double least, orbit, eccentricity; };
    std::vector<Seen> seen;
    for (Body* b : a.children()) {
        const Value *least = Ask::given(*b, leastMass), *mass = Ask::given(*b, "mass"), *orbit = Ask::given(*b, "orbit"), *period = Ask::given(*b, "period");
        const double heavy = least ? least->number : mass ? mass->number : 0;
        if (ownView(*b) >= 0 && heavy > weight) weight = heavy, best = b;
        if (!least || mass) continue;
        // Its own mass changes the path by less than counts here, and would need the angle.
        const double at = orbit ? orbit->number : period ? std::cbrt(G * a("mass") * earthMass * std::pow(period->number * day / (2 * pi), 2)) / au : 0;
        if (at > 0) seen.push_back({b, least->number, at, a.of(*b, "eccentricity")});
        const double most = 13 * 317.8;
        if (least->number < most && least->number / most > sine) sine = least->number / most, because = b->id + " would weigh more than 13 Jupiters";
    }
    if (best) return a.say("known from " + best->id), Value(ownView(*best));
    // Two planets on such paths stay apart for good with 3.5 mutual Hill radii between
    // them (Gladman 1993). A pair that is closer even edge-on is
    // held in some other way, as by a resonance, and no simple rule says how heavy it may
    // be. Such masses stay under twice the least ones, which is a guess.
    std::sort(seen.begin(), seen.end(), [](const Seen& x, const Seen& y) { return x.orbit < y.orbit; });
    for (size_t k = 1; k < seen.size(); ++k) {
        const Seen &x = seen[k - 1], &y = seen[k];
        const double gap = y.orbit * (1 - y.eccentricity) - x.orbit * (1 + x.eccentricity);
        const double needs = gap <= 0 ? 1 : (x.least + y.least) / (3 * a("mass") * std::pow(gap / (3.46 * (x.orbit + y.orbit) / 2), 3));
        if (needs >= 1) {
            if (sine < .5) sine = .5, because = x.body->id + " and " + y.body->id + ", which are close even edge-on, would weigh more than twice the least, a guess";
        } else if (needs > sine) sine = needs, because = x.body->id + " and " + y.body->id + " would not stay apart";
    }
    const double angle = std::acos(a.dice() * std::sqrt(1 - sine * sine)) / degree;
    if (sine > .1) { char text[24]; std::snprintf(text, sizeof text, "%.0f", std::asin(sine) / degree); a.say(std::string("drawn above ") + text + " degrees only, since below that " + because); }
    return angle;
}
// Meters a second, on the line of sight.
double pullOn(Ask& a) {
    const double e = a("eccentricity");
    return 28.4329 * a("mass") / 317.8 * std::sin(a(named::view) * degree) * std::pow((a.root("mass") + a("mass")) / sunMass, -2. / 3) * std::cbrt(year / a("period")) / std::sqrt(1 - e * e);
}
// Whether somebody measured this system, so that the angle matters.
bool watched(System& system, Body&) {
    const auto has = [](const Body& b, const char* name) { return b.stated.count(name) || b.given.count(name); };
    Body& star = system.root();
    if (has(star, named::view) || (has(star, named::foundPull) && has(star, named::foundPeriod))) return true;
    for (const auto& b : system.children(star)) for (const char* name : {named::leastMass, named::view, named::transits}) if (has(*b, name)) return true;
    return false;
}
std::function<bool(System&, Body&)> onlyIfStated(const char* name) { return [name](System&, Body& b) { return b.stated.count(name) || b.given.count(name); }; }

double weigh(Ask& a) {
    if (a.kind() == Planet && a.stated(named::leastMass) && a.value(named::leastMass).is()) {
        const double least = a(named::leastMass), angle = a(named::view);
        char text[120];
        std::snprintf(text, sizeof text, "measured at least %.4g, angle of view %s %.3g degrees", least, ownView(a.self()) >= 0 ? "of its own" : a.rootValue(named::view).origin == Origin::Drawn ? "drawn" : "known for the system", angle);
        a.say(text);
        return least / std::sin(std::max(angle, .01) * degree);
    }
    double u = a.dice();
    for (const Sort& s : stepTo(a.kind()).sorts) {
        const double chance = s.chance(a);
        if (u < chance) return power(u / chance, s.low, s.high, s.slope) * (s.share ? a.up("mass") : 1);
        u = (u - chance) / (1 - chance);
    }
    return 0;
}
double gapBetween(double orbitA, double eccentricityA, double massA, double orbitB, double eccentricityB, double massB, double around) {
    if (orbitA > orbitB) std::swap(orbitA, orbitB), std::swap(eccentricityA, eccentricityB), std::swap(massA, massB);
    return (orbitB * (1 - eccentricityB) - orbitA * (1 + eccentricityA)) / (std::cbrt((massA + massB) / (3 * around)) * (orbitA + orbitB) / 2);
}
// The solid matter that a body took from around it. A giant took a core, and the
// rest of what is heavy in it came with the gas.
double solidPart(double mass, double hydrogen) { return std::min(mass * (1 - hydrogen), mass >= 50 ? 20. : 1e9); }

// The matter around a body, in rings.
class Rings {
  public:
    Rings(Ask& a, const Step& step) : step(step), inner(a.up("inner-edge")), outer(a.up("outer-edge")) {
        const double line = step.line ? a.up(step.line) : 0, matter = a.up(step.matter);
        double all = 0;
        for (int k = 0; k < count; ++k) {
            const double at = inner * std::pow(outer / inner, (k + .5) / count);
            all += left[k] = std::pow(at, step.slope) * (line > 0 ? 1 + (step.more - 1) * smooth(.8, 1.25, at / line) : 1);
        }
        for (double& x : left) x *= matter / all;
    }
    // What is left within reach, and its taking.
    double within(double orbit) const { double sum = 0; for (int k = 0; k < count; ++k) sum += left[k] * covered(k, orbit); return sum; }
    // The same between two distances.
    double between(double from, double to) const { double sum = 0; for (int k = 0; k < count; ++k) sum += left[k] * inside(k, from, to); return sum; }
    void take(double orbit, double mass) {
        const double all = within(orbit), part = all > 0 ? std::min(1., mass / all) : 0;
        for (int k = 0; k < count; ++k) left[k] *= 1 - part * covered(k, orbit);
    }
  private:
    static constexpr int count = 48;
    const Step& step;
    double inner, outer, left[count];
    // The share of a ring that lies within reach, so that no ring counts by a hair.
    double covered(int k, double orbit) const { return inside(k, orbit / step.inward, orbit * step.outward); }
    double inside(int k, double low, double high) const {
        const double wide = std::log(outer / inner) / count, from = std::log(low / inner) / wide - k, to = std::log(high / inner) / wide - k;
        return std::max(0., std::min(to, 1.) - std::max(from, 0.));
    }
};
Value roomFor(Ask& a) {
    if (a.pinned()) return "yes";
    const Step& step = stepTo(a.kind());
    if (a.up("outer-edge") <= a.up("inner-edge")) return Value::nothing("the star leaves no room");
    if (a("radius") * earthRadius < 1000 * step.smallest) return Value::nothing("too small to be round");
    Rings rings(a, step);
    double gas = a("mass") - solidPart(a("mass"), a("hydrogen"));
    const bool wants = a("hydrogen") > 0;
    for (Body* o : a.ahead("mass", named::fits)) {
        const double mass = a.of(*o, "mass"), orbit = a.of(*o, "orbit"), solid = solidPart(mass, a.of(*o, "hydrogen"));
        if (gapBetween(a("orbit"), a("eccentricity"), a("mass"), orbit, a.of(*o, "eccentricity"), mass, a.up("mass")) < step.apart) return Value::nothing("too close to " + o->id);
        rings.take(orbit, solid), gas += mass - solid;
    }
    if (solidPart(a("mass"), a("hydrogen")) > rings.within(a("orbit"))) return Value::nothing("not enough matter around its orbit");
    if (step.gas && wants && gas > a.up(step.gas)) return Value::nothing("no gas is left");
    return "yes";
}
// A planet that found its place may still give way to a list: whoever watched the
// star long enough would have seen it. The others stay as they were settled.
Value roomIn(Ask& a) {
    const Value& fits = a.value(named::fits);
    if (!fits.is() || a.pinned() || a.kind() == Moon) return fits;
    if (!a.rootStates(named::foundPull) || !a.rootStates(named::foundPeriod)) return fits;
    if (a("period") > a.root(named::foundPeriod) || pullOn(a) < a.root(named::foundPull)) return fits;
    return Value::nothing("it would have been found");
}
// ---- Rings
// So close to a planet its tides pull a loose heap apart, so matter stays a ring there
// and becomes no moon (Roche). In radii of the planet, for matter of this density.
double rocheLimit(double planet, double matter) { return 2.44 * std::cbrt(planet / matter); }
double ringMatter(Ask& a) { return 1 / (a("ice") / .92 + (1 - a("ice")) / 3); } // g/cm3
// Of pieces from smallest to largest, with as many of each size as size^-3, the one size
// that would stand in the light as much as all of them.
double pieceOf(Ask& a) { return (a("largest") - a("smallest")) / std::log(a("largest") / a("smallest")); }
double ringLoad(Ask& a) { return a("mass") * earthMass / (pi * (std::pow(a("outer") * 1000, 2) - std::pow(a("inner") * 1000, 2))); } // kg for each square meter

// ---- Belts
// Bodies that never grew together. At most two lie around a star: one beyond the last planet, and
// one in a gap between two. Both are bounded by what the planets beside them sweep clean.
constexpr double giantMass = 50, narrowest = 1.2, missing = 10, broadest = 4; // Earths, and outer over inner edge: of any belt, of a gap that no giant explains, and of what lasts in it
// Four times as far in, bodies meet some 400 times sooner (Wyatt and others 2007), so of a wider gap only the outer part lasts.
struct Gap { double inner = 0, outer = 0; std::string beside, none; bool is() const { return none.empty(); } };
// Around its orbit a planet clears 1.3 (mass / star)^(2/7) of it, where resonances overlap (Wisdom
// 1980). One as heavy as Neptune clears more: the main belt ends where bodies go round twice for each turn of
// Jupiter, and the Kuiper belt begins where they go round twice for three turns of Neptune.
double cleared(Ask& a, const Body& planet, bool outward) {
    const double orbit = a.of(planet, "orbit"), e = a.of(planet, "eccentricity"), mass = a.of(planet, "mass");
    const double near = 1.3 * std::pow(mass / a.up("mass"), 2. / 7), heavy = smooth(10, 17, mass);
    return orbit * (outward ? std::max(1 + e + near, 1 + heavy * (std::pow(1.5, 2. / 3) - 1)) : std::min(1 - e - near, 1 - heavy * (1 - std::pow(2, -2. / 3))));
}
Gap lasting(Gap gap) { return gap.inner = std::max(gap.inner, gap.outer / broadest), gap; }
std::vector<Body*> planetsAround(Ask& a) {
    std::vector<Body*> out;
    for (Body* p : a.beside(Planet)) if (a.valueOf(*p, "room").is()) out.push_back(p);
    return out;
}
Gap gapFor(Ask& a) {
    auto planets = planetsAround(a);
    if (planets.empty()) return {0, 0, "", "no planet bounds it"};
    std::sort(planets.begin(), planets.end(), [&](Body* x, Body* y) { return a.of(*x, "orbit") < a.of(*y, "orbit"); });
    if (a.self().id == "b1") {
        const Gap last{cleared(a, *planets.back(), true), a.up("outer-edge"), "beyond " + planets.back()->id, ""};
        return last.outer > narrowest * last.inner ? lasting(last) : Gap{0, 0, "", "the disk ends too close behind " + planets.back()->id};
    }
    Gap best{0, 0, "", "no gap between two planets is wide enough"};
    double most = 0;
    for (size_t k = 1; k < planets.size(); ++k) {
        const double inner = cleared(a, *planets[k - 1], true), outer = cleared(a, *planets[k], false);
        const bool giant = std::max(a.of(*planets[k - 1], "mass"), a.of(*planets[k], "mass")) >= giantMass;
        // One beside a giant comes first, and then the widest.
        const double wide = inner > 0 ? outer / inner : 0, counts = wide * (giant ? 1e6 : 1);
        if (wide > (giant ? narrowest : missing) && counts > most) most = counts, best = {inner, outer, "between " + planets[k - 1]->id + " and " + planets[k]->id, ""};
    }
    return best.is() ? lasting(best) : best;
}
// The solids between its edges that no planet took.
double leftIn(Ask& a) {
    if (a.up("outer-edge") <= a.up("inner-edge")) return 0;
    Rings rings(a, stepTo(Planet));
    auto planets = planetsAround(a);
    std::sort(planets.begin(), planets.end(), [&](Body* x, Body* y) { return a.of(*x, "mass") > a.of(*y, "mass"); });
    for (Body* p : planets) rings.take(a.of(*p, "orbit"), solidPart(a.of(*p, "mass"), a.of(*p, "hydrogen")));
    return rings.between(a("inner") * 1000 / au, a("outer") * 1000 / au);
}
// Meters across. Of bodies whose number above a size falls with its square, the largest has half of
// the mass. In the main belt Ceres has a third or so.
double largestIn(double mass, double ice) { return 2 * std::cbrt(3 * mass / 2 * earthMass / (4 * pi * 1000 / (ice / .92 + (1 - ice) / 3))); }
// Earths. Bodies in a belt grind each other down, and the more there are the faster, so after some
// time no more than this is left, however much there was (Wyatt and others 2007, equation 19).
double groundDown(Ask& a, double largest) {
    const double middle = a("orbit"), strength = 1e4; // J/kg. A free choice, for bodies of some hundred km
    return 1.4e-9 * std::pow(middle, 13. / 3) * (a("outer") - a("inner")) * 1000 / au / middle * std::min(2000., largest / 1000) * std::pow(strength, 5. / 6) * std::pow(a("eccentricity"), -5. / 3) *
           std::pow(a.up("mass") / sunMass, -4. / 3) / (1000 * a.up("age"));
}

// ---- Air
// Bar over ice, from the triple point and the heat that turns ice into vapor (NIST).
double overIce(double kelvin, double triple, double bar, double heat) { return bar * std::exp(-heat / 8.314 * (1 / std::max(kelvin, 5.) - 1 / triple)); }
double overNitrogen(double kelvin) { return kelvin > 63.15 ? 1e9 : overIce(kelvin, 63.15, .1252, 6800); }
double overDryIce(double kelvin) { return kelvin > 216.6 ? 1e9 : overIce(kelvin, 216.6, 5.18, 25200); }
// How much more light it could bear and still keep its air. 1 is the line itself.
double margin(Ask& a) { return .431 * std::pow(a("escape") / 5.03, 4) / a("light"); }
// 1 for a gas that stays: its molecules, at three times the balance as high up, are
// 5 times slower than the speed to escape. 0 from 3 times on.
double stays(Ask& a, double weight) { return smooth(3, 5, a("escape") * 1000 / std::sqrt(3 * 8.314 * 3 * a("balance") / (weight / 1000))); }
Value airless(Ask& a) { return Value::nothing(a("hydrogen") > 0 ? "there is no ground" : a.value("air").text == "frozen" ? "it lies frozen on the ground" : "there is no air"); }
// The share of the ground under a sea of this mean depth, in km. Heights of the ground
// spread as a bell curve, here so wide that 2.7 km of water cover .71 of the Earth. High
// mountains sink in as gravity grows, so the width goes with 1 / gravity.
double underSea(double depth, double gravity) {
    const double wide = 3.65 * 9.82 / gravity, full = depth / wide;
    double low = -8, high = 8;
    for (int k = 0; k < 50; ++k) {
        const double z = (low + high) / 2, share = .5 * std::erfc(-z / std::sqrt(2.));
        (z * share + std::exp(-z * z / 2) / std::sqrt(2 * pi) < full ? low : high) = z;
    }
    return .5 * std::erfc(-high / std::sqrt(2.));
}
// Shares of red, green and blue light (640, 550 and 440 nm) that the bare ground sends back.
Value groundColor(Ask& a) {
    if (a("hydrogen") > 0) return Value::nothing("there is no ground");
    using Three = std::array<double, 3>; // hues, with a mean of 1
    static const Three gray{1, 1, 1}, moon{1.15, 1.01, .84}, rust{1.48, 1, .52};
    const bool air = a.value("air").text == "can stay";
    const double cold = smooth(.05, .2, a("ice")), whole = std::min(a("albedo"), .35); // more than that is cloud
    const auto mixed = [&](const Three& hue, double bright) { std::vector<double> out; for (int k = 0; k < 3; ++k) out.push_back(std::min(1., bright * hue[k] * (1 - cold) + whole * gray[k] * cold)); return Value(std::move(out)); };
    if (cold > .5) return a.say("ice, as gray as the row albedo has it"), mixed(gray, whole);
    if (!air) return a.say("rock without air, darkened and reddened by the wind of the star, as on the Moon"), mixed(moon, whole);
    if (a("pressure") > 10 && a.value("water-by-light").text == "boils away") return a.say("dark and gray, as basalt so hot as on Venus"), mixed(gray, .1);
    if (a("iron") < .01) return a.say("no iron that could rust"), mixed(gray, whole);
    return a.say("iron in the rock has rusted under the air, as on Mars"), mixed(rust, .68 * whole); // Mars sends back more of the infrared
}
bool hasAir(Ask& a) { return a.value("air").text == "can stay"; }

// The year of the planet, also for its moons: light comes from the star.
double yearOf(Ask& a) { return a.kind() == Moon ? a.up("period") : a("period"); }

// ---- Where it stands, which no data say (places.h)
places::Path pathOf(Ask& a) {
    places::Path p;
    p.size = 1, p.eccentricity = std::clamp(a("eccentricity"), 0., .99), p.lean = a("inclination") * pi / 180;
    return places::invent(p, a.self().id), p;
}
Value madeUp(Ask& a, const places::Vec& v) {
    a.note(true, "made up from the name, since no data say it");
    Value out;
    return out.list = {v[0], v[1], v[2]}, out;
}

} // namespace

std::vector<Rule> rules() {
    constexpr unsigned any = Star | Planet | Moon, world = Planet | Moon;
    return {
        // ---- The star
        {"mass", "earth", Star, "odds: stars that live now, born evenly over 10 billion years, .08 to 8 Suns (births after Kroupa 2001)", [](Ask& a) { return livingStar(a.dice()) * sunMass; }},
        {"metals", "dex", Star, "odds: a bell curve of width .2 around the Sun, as nearby (Casagrande and others 2011)", [](Ask& a) { return .2 * bell(a.dice()); }},
        {"luminosity", "sun", Star, "from mass, on the main sequence (Salaris and Cassisi 2005)", [](Ask& a) {
            return burning(a("mass") / sunMass); }},
        {"radius", "earth", Star, "from mass, on the main sequence: mass^.8, above one Sun mass^.57", [](Ask& a) {
            const double m = a("mass") / sunMass; return sunRadius * std::pow(m, m < 1 ? .8 : .57); }},
        {"temperature", "K", Star, "from light and radius (Stefan and Boltzmann)", [](Ask& a) { return sunlike * std::pow(a("luminosity") / std::pow(a("radius") / sunRadius, 2), .25); }},
        {"color", "", Star, "from temperature, as a black body on a screen (Kim and others 2002)", [](Ask& a) { return glowing(a("temperature")); }},
        {"life", "Gyr", Star, "fuel over what is burnt: a tenth of the hydrogen in a star like the Sun, nearly all of it below .15 Suns, which mix all through (Adams and others 2004)", [](Ask& a) {
            // A stated light may be that of a star in old age, which burnt less all its life.
            const double m = a("mass") / sunMass; return 10 * m / (a.stated("luminosity") ? burning(m) : a("luminosity")) * (1 + 8 * (1 - smooth(std::log(.15), std::log(.45), std::log(m)))); }},
        {named::view, "degree", Star, "between the axis of the paths and the line of sight, 90 is edge-on. From a planet that knows it, else odds: its cosine evenly from 0 to 1, less where a planet would be a star or two would not stay apart", viewOfStar, watched},
        {named::foundPull, "m/s", Star, "stated: the weakest pull on the star that the list of its planets covers", [](Ask&) { return Value::nothing("nobody said"); }, onlyIfStated(named::foundPull)},
        {named::foundPeriod, "day", Star, "stated: the longest period that the list covers", [](Ask&) { return Value::nothing("nobody said"); }, onlyIfStated(named::foundPeriod)},
        {"age", "Gyr", Star, "odds: born at any time in the last 10 billion years, and still alive", [](Ask& a) {
            const double end = std::min(10., a("life")), begin = std::min(.1, .1 * end); return begin + a.dice() * (end - begin); }},
        {"disk", "earth", Star, "odds: gas and dust at birth, a factor of 2.5 up or down (Andrews and others 2013) around .03 of the star. That is three times what they saw around older stars, a free choice: with less there is not enough for the planets that are seen", [](Ask& a) {
            return a("mass") * std::min(.1, .03 * std::pow(2.5, bell(a.dice()))); }},
        {"solids", "earth", Star, "from disk and metals: .015 of the disk for the Sun (Lodders 2003). It lies around the star in rings", [](Ask& a) { return .015 * a("disk") * std::pow(10, a("metals")); }},
        {"gas", "earth", Star, "the rest of the disk. It flows, so it is one pot", [](Ask& a) { return std::max(0., a("disk") - a("solids")); }},
        {"frost-line", "au", Star, "from light: where a dark grain has 170 K (Hayashi 1981)", [](Ask& a) { return 2.7 * std::sqrt(a("luminosity")); }},
        {"water-hot", "earth", Star, "the light that boils a sea away (Kopparapu and others 2014, runaway greenhouse, one Earth)", [](Ask& a) {
            const double t = a("temperature"); a.note(t < 2600 || t > 7200, "holds for stars of 2600 to 7200 K"); return waterLimit(t, 1.107, 1.332e-4, 1.58e-8, -8.308e-12, -1.931e-15); }},
        {"water-cold", "earth", Star, "the light below which no air keeps water liquid (the same, maximum greenhouse)", [](Ask& a) {
            const double t = a("temperature"); a.note(t < 2600 || t > 7200, "holds for stars of 2600 to 7200 K"); return waterLimit(t, .356, 6.171e-5, 1.698e-9, -3.198e-12, -5.575e-16); }},

        // ---- What each offers to things that may grow around it
        {"inner-edge", "au", Star, "where the gas turned with the young star and the disk ended, once in 2 days. The 2 days are a free choice: the innermost planet of TRAPPIST-1 has 1.5. Around a star that has swollen, twice its radius", [](Ask& a) {
            return std::max(.031 * std::cbrt(a("mass") / sunMass), 2 * a("radius") * earthRadius / au); }},
        {"outer-edge", "au", Star, "odds: the size of its disk of dust, 59 for the Sun, by mass^.58, with a scatter of .3 dex (Andrews and others 2018)", [](Ask& a) {
            return 59 * std::pow(a("mass") / sunMass, .58) * std::pow(10, .3 * std::clamp(bell(a.dice()), -2.5, 2.5)); }},
        {"inner-edge", "au", Planet, "twice the distance at which it tears a moon of 2 g/cm3 apart (Roche), at least one and a half radii", [](Ask& a) {
            return a("radius") * earthRadius / au * std::max(1.5, 2 * 2.44 * std::cbrt(a("density") / 2)); }},
        {"outer-edge", "au", Planet, "half of what the star leaves it is the limit (Domingos and others 2006). Moons grow within a tenth of that, or 40 radii", [](Ask& a) {
            const double most = .49 * a("hill"); return std::min(most, std::max(.1 * most, 40 * a("radius") * earthRadius / au)); }},
        {"moon-matter", "earth", Planet, "2 ten thousandths of a planet with a hull of hydrogen (Canup and Ward 2006). For others a fiftieth, thrown out by a blow (Canup 2004)", [](Ask& a) {
            return a("mass") * (a("hydrogen") > 0 ? 2e-4 : 2e-2); }},
        {"candidates", "", Star, "odds: 0 to 16 places where a planet may have begun. A free choice", [](Ask& a) { return std::floor(17 * a.dice()); }},
        {"candidates", "", Planet, "odds: 3 to 8 moons may have begun around one with a hull of hydrogen, one around every third other", [](Ask& a) {
            const double u = a.dice(); return a("hydrogen") > 0 ? 3 + std::floor(6 * u) : u < 1. / 3 ? 1. : 0.; }},

        {"ring-places", "", Planet, "one, inside the limit where tides pull a moon apart, around a hull of hydrogen. Around others one blow made one moon, which swept its surroundings up", [](Ask& a) { return a("hydrogen") > 0 ? 1. : 0.; }},

        {named::leastMass, "earth", Planet, "stated: its mass times the sine of view, as the pull on the star gives it", [](Ask&) { return Value::nothing("nobody measured it"); }, onlyIfStated(named::leastMass)},
        {named::transits, "", Planet, "stated: yes, if it passes before its star", [](Ask&) { return Value::nothing("nobody said"); }, onlyIfStated(named::transits)},
        {named::view, "degree", Planet, "from its mass and least-mass, 90 if it transits, else that of the star", [](Ask& a) { const double own = ownView(a.self()); return own >= 0 ? own : a.root(named::view); }, watched},

        // ---- What grows there. Planets and moons share these rows, each with its step
        {"orbit", "au", world, "odds: between the edges of what it goes around, evenly in its logarithm for moons, and denser toward a star, by distance^-.15. The last is a free choice. If the period is stated, it follows from that (Kepler)", [](Ask& a) {
            // A mass that is drawn asks for the orbit itself, so then the star has to do. A
            // planet of 13 Jupiters moves the orbit by .4 % around the Sun.
            const bool weighed = a.stated("mass") || a.stated(named::leastMass);
            if (a.stated("period") && a.value("period").is()) return std::cbrt(G * (a.up("mass") + (weighed ? a("mass") : 0)) * earthMass * std::pow(a("period") * day / (2 * pi), 2)) / au;
            const double low = a.up("inner-edge"), high = a.up("outer-edge"), u = a.dice(); return high > low ? power(u, low, high, stepTo(a.kind()).near) : low; }},
        {"eccentricity", "", world, "odds: half a bell curve, .083 for planets as in full systems (Van Eylen and others 2019), .01 for moons, which tides make round", [](Ask& a) {
            return std::min(.8, std::abs(bell(a.dice())) * stepTo(a.kind()).round); }},
        {"inclination", "degree", world, "odds: a Rayleigh curve of 1.5 (Fabrycky and others 2014)", [](Ask& a) { return rayleigh(a.dice(), stepTo(a.kind()).flat); }},
        {"cold", "", Planet, "was ice at hand at birth: 0 inside the frost line, 1 beyond, smooth between .8 and 1.25 of it", [](Ask& a) { return smooth(.8, 1.25, a("orbit") / a.root("frost-line")); }},
        {"cold", "", Moon, "handed on by the planet", [](Ask& a) { return a.up("cold"); }},
        {"mass", "earth", world, "odds. Planets: a giant with .06 M 10^(1.2 metals) in the cold, a tenth of that inside (after Johnson and others 2010), by mass^-.31 from 50 Earths to 13 Jupiters "
                                 "(Cumming and others 2008), else .03 to 30 evenly in its logarithm, a free choice. Moons: a millionth to a ten thousandth of a planet with a hull, up to a fiftieth of others. A stated least-mass gives it with the angle of view", weigh},
        {"ice", "", world, "odds: .2 to .6 of the solid part where ice was at hand, up to .002 elsewhere", [](Ask& a) {
            const double u = a.dice(), cold = a("cold"); return cold * (.2 + .4 * u) + (1 - cold) * logEven(u, 1e-5, 2e-3); }},
        {"iron", "", world, "odds: a bell curve of width .06 around .325 of rock and iron for planets, as the Earth has it, and around .13 for moons", [](Ask& a) {
            const Step& s = stepTo(a.kind()); return (1 - a("ice")) * std::clamp(s.iron + s.ironSpread * bell(a.dice()), .02, .7); }},
        {"rock", "", world, "the rest of the solid part", [](Ask& a) { return std::max(0., 1 - a("ice") - a("iron")); }},
        {"hydrogen", "", world, "a giant: what is not solid, 57.9 Earths at one Jupiter, by mass^.61 (Thorngren and others 2016). Else none where the star blows it away: "
                                "solid radius under 10^(.37 - .09 log year), the gap seen by Van Eylen and others 2018. Else odds, .003 to a hundredth of the mass in Earths", [](Ask& a) {
            const double m = a("mass"), days = yearOf(a);
            if (m >= 50) return std::clamp(1 - 57.9 * std::pow(m / 317.8, .61) / m, .1, .97);
            if (solidRadius(m, a("iron"), a("ice")) < std::pow(10, .37 - .09 * std::log10(std::min(100., days)))) return 0.;
            a.note(days > 100, "the gap was seen for years under 100 days");
            return logEven(a.dice(), .003, std::clamp(m / 100, .01, .5)); }},
        {"radius", "earth", world, "solid: mass^.306 or ^.274 (Sotin and others 2007), iron and ice after Zeng and others 2016 and 2019. A hull of hydrogen after Lopez and Fortney 2014. "
                                   "Giants through Saturn and Jupiter, then mass^-.04 (Chen and Kipping 2017)", [](Ask& a) {
            const double m = a("mass"), iron = a("iron"), ice = a("ice"), h = a("hydrogen");
            if (h <= 0) { a.note(m < .01 || m > 10, "holds for .01 to 10 Earths"); return solidRadius(m, iron, ice); }
            if (m < 50) { a.note(m > 20 || h > .2, "holds up to 20 Earths and a fifth of hydrogen"); return hulledRadius(m, iron, ice, h, a("light"), a.root("age")); }
            const auto between = [&](double m0, double r0, double m1, double r1) { return r0 * std::pow(m / m0, std::log(r1 / r0) / std::log(m1 / m0)); };
            return m < 95.2 ? between(50, 7.2, 95.2, 9.14) : m < 317.8 ? between(95.2, 9.14, 317.8, 10.97) : 10.97 * std::pow(m / 317.8, -.04); }},
        {named::fits, "", world, "the heaviest is settled first. Others need 6 mutual Hill radii to each heavier one, and enough matter left in the rings within reach", roomFor, [](System&, Body&) { return false; }},
        {"room", "", world, "whoever fits, but for a planet that a complete list of this star would hold", roomIn},

        // ---- A ring: countless pieces, kept as one thing. No dice say whether there is one
        {"room", "", Ring, "it is worn away within some hundred million years, so moons have to feed it with what is knocked off them. And its limit has to lie outside of the planet", [](Ask& a) -> Value {
            if (a.pinned()) return "yes";
            if (a.up("moons") < 1) return Value::nothing("no moon feeds it");
            return rocheLimit(a.up("density"), ringMatter(a)) < 1.1 ? Value::nothing("the planet is too thin") : Value("yes"); }},
        {"ice", "", Ring, "that of the innermost moon, which feeds it", [](Ask& a) {
            const Body* nearest = nullptr;
            for (const Body* m : a.beside(Moon)) if (a.valueOf(*m, "room").is() && (!nearest || a.of(*m, "orbit") < a.of(*nearest, "orbit"))) nearest = m;
            return nearest ? a.of(*nearest, "ice") : 0.; }},
        {"outer", "km", Ring, "from the middle of the planet to where tides pull a loose heap of this matter apart (Roche): 2.44 radii by the third root of both densities", [](Ask& a) {
            return a.up("radius") * earthRadius / 1000 * std::max(1.1, rocheLimit(a.up("density"), ringMatter(a))); }},
        {"inner", "km", Ring, "odds: where it thins out, evenly from .1 to .6 of the way from the planet to its outer edge. A free choice", [](Ask& a) {
            const double ground = a.up("radius") * earthRadius / 1000; return ground + (.1 + .5 * a.dice()) * std::max(0., a("outer") - ground); }},
        {"orbit", "au", Ring, "its middle", [](Ask& a) { return (a("inner") + a("outer")) / 2 * 1000 / au; }},
        {"mass", "earth", Ring, "odds: the more moons feed it, the heavier. For three moons 1e-11 of its planet, a factor of 300 up or down, a free choice: Saturn's has about 3e-8, and the dust that is seen at Jupiter 1e-16. "
                                 "The heavier, the faster it spreads out and rains down (Salmon and others 2010), so none has more than 5e-8, a free choice as well", [](Ask& a) {
            return a.up("mass") * std::min(5e-8, 1e-11 * std::max(1., a.up("moons")) / 3 * std::pow(300, bell(a.dice()))); }},
        {"smallest", "m", Ring, "of its pieces: a millionth, dust, where they seldom meet, up to a hundredth where they are crowded and the dust sticks to them. A guess", [](Ask& a) {
            return std::pow(10, -6 + 4 * smooth(-1, 2, std::log10(ringLoad(a)))); }},
        {"largest", "m", Ring, "odds: evenly in its logarithm from .5 to 10. A free choice", [](Ask& a) { return logEven(a.dice(), .5, 10); }},
        {"lets-through", "", Ring, "the share of light that falls through it from straight above, from its mass, its width and its pieces", [](Ask& a) {
            return std::exp(-3 * ringLoad(a) / (4000 * ringMatter(a) * pieceOf(a))); }},
        {"gaps", "km", Ring, "where a piece goes round twice or three times while a moon does once, which clears a gap", [](Ask& a) -> Value {
            std::vector<double> out;
            for (const Body* m : a.beside(Moon)) if (a.valueOf(*m, "room").is()) for (const double turns : {2., 3.})
                if (const double at = a.of(*m, "orbit") * au / 1000 / std::pow(turns, 2. / 3); at > a("inner") && at < a("outer")) out.push_back(at);
            std::sort(out.begin(), out.end());
            return out.empty() ? Value::nothing("no moon pulls there in step") : Value(out); }},

        // ---- A belt: countless bodies that never became a planet, kept as one thing. b1 lies beyond the last planet, b2 between two
        {"belt-places", "", Star, "one beyond the last planet and one between two. None if somebody says that no candidates are missing", [](Ask& a) { return a.stated("candidates") && a("candidates") < 1 ? 0. : 2.; }, [](System&, Body&) { return false; }},
        {"room", "", Belt, "beyond the last planet up to the edge of the disk, and in the widest gap beside a giant, which keeps bodies from growing together. Where no giant explains the gap it has to have room for a whole planet that is missing: its outer edge 10 times as far as the inner one, a free choice. "
                           "Under a millionth of an Earth nothing is listed", [](Ask& a) -> Value {
            if (a.pinned()) return "yes";
            if (const Gap gap = gapFor(a); !gap.is()) return Value::nothing(gap.none);
            if (a("leftover") * a("survives") < 1e-6) return Value::nothing("the planets left nothing there");
            return a("mass") < 1e-6 ? Value::nothing("it has ground itself to dust") : Value("yes"); }},
        {"inner", "km", Belt, "what the planet inside of it sweeps clean: 1.3 (mass / star)^(2/7) of its orbit (Wisdom 1980), and for one as heavy as Neptune up to where three of its turns are two there. But no less than a quarter of the outer edge: further in the bodies meet so often that they are gone, a free choice", [](Ask& a) -> Value {
            const Gap gap = gapFor(a); a.say(gap.beside); return gap.is() ? Value(gap.inner * au / 1000) : Value::nothing(gap.none); }},
        {"outer", "km", Belt, "the same for the planet outside of it, which sweeps, if it is as heavy as Neptune, up to where one of its turns is two there. Beyond the last planet the edge of the disk", [](Ask& a) -> Value {
            const Gap gap = gapFor(a); a.say(gap.beside); return gap.is() ? Value(gap.outer * au / 1000) : Value::nothing(gap.none); }},
        {"orbit", "au", Belt, "its middle, as far from both edges in the logarithm", [](Ask& a) { return std::sqrt(a("inner") * a("outer")) * 1000 / au; }},
        {"leftover", "earth", Belt, "the solids between its edges that no planet took", leftIn},
        {"survives", "", Belt, "odds: the share of them that is still there, evenly in its logarithm from .00003 to .003. Most is thrown out early. A free choice", [](Ask& a) { return logEven(a.dice(), 3e-5, 3e-3); }},
        {"eccentricity", "", Belt, "odds: the mean of its bodies, evenly in its logarithm from .03 to .15. A free choice", [](Ask& a) { return logEven(a.dice(), .03, .15); }},
        {"inclination", "degree", Belt, "the mean of its bodies: half of the eccentricity, in radians, as meetings share the motion out evenly", [](Ask& a) { return a("eccentricity") / 2 / degree; }},
        {"cold", "", Belt, "was ice at hand at its middle: 0 inside the frost line, 1 beyond, smooth between .8 and 1.25 of it", [](Ask& a) { return smooth(.8, 1.25, a("orbit") / a.up("frost-line")); }},
        {"ice", "", Belt, "odds: as for planets, .2 to .6 where ice was at hand, up to .002 elsewhere", [](Ask& a) {
            const double u = a.dice(), cold = a("cold"); return cold * (.2 + .4 * u) + (1 - cold) * logEven(u, 1e-5, 2e-3); }},
        {"mass", "earth", Belt, "what survives of the leftover, but no more than is left after its bodies ground each other down for so long (Wyatt and others 2007, equation 19). How much they withstand, 10,000 J/kg, is a free choice", [](Ask& a) {
            const double was = a("leftover") * a("survives"), end = was > 0 && a("outer") > a("inner") ? groundDown(a, largestIn(was, a("ice"))) : was;
            a.say(end < was ? "ground down" : "not ground down yet"); return std::min(was, end); }},
        {"largest", "m", Belt, "of its bodies, from side to side. It has half of the mass, if the number above a size falls with its square", [](Ask& a) { return largestIn(a("mass"), a("ice")); }},
        {"bodies", "", Belt, "larger than 1 km, if their number falls with the square of the size", [](Ask& a) { return std::floor(std::pow(a("largest") / 1000, 2)); }},
        {"class", "", Belt, "from what it is made of", [](Ask& a) { return a("ice") > .1 ? "ice and rock" : "rock"; }},

        // ---- What follows from mass, radius and place
        {"density", "g/cm3", any, "from mass and radius", [](Ask& a) { return 5.5134 * a("mass") / std::pow(a("radius"), 3); }},
        {"gravity", "m/s2", any, "from mass and radius", [](Ask& a) { return G * a("mass") * earthMass / std::pow(a("radius") * earthRadius, 2); }},
        {"escape", "km/s", any, "the speed that leaves it for good, from mass and radius: how deep its gravity well is", [](Ask& a) {
            return std::sqrt(2 * G * a("mass") * earthMass / (a("radius") * earthRadius)) / 1000; }},
        {"ground", "", world, "is there one to stand on: not below a hull of hydrogen", [](Ask& a) { return a("hydrogen") > 0 ? "no" : "yes"; }},
        {"period", "day", world, "from orbit and both masses (Kepler)", [](Ask& a) { return periodOf(a("orbit"), a.up("mass") + a("mass")); }},
        {"hill", "au", Planet, "how far its own gravity rules (Hill)", [](Ask& a) { return hillRadius(a("orbit"), a("eccentricity"), a("mass"), a.root("mass")); }},
        {"light", "earth", Planet, "from the star's light and the distance, the mean of a year. The Earth gets 1", [](Ask& a) {
            const double e = a("eccentricity"), d = a("orbit"); return a.root("luminosity") / (d * d * std::sqrt(1 - e * e)); }},
        {"light", "earth", Moon, "that of its planet", [](Ask& a) { return a.up("light"); }},

        // ---- Its turning
        {"first-day", "hour", world, "odds: evenly in its logarithm, 6 to 40 at birth", [](Ask& a) { return logEven(a.dice(), 6, 40); }},
        {"lock-time", "Gyr", world, "until one side faces what it goes around, by tides (Gladman and others 1996). A factor of ten or worse", [](Ask& a) {
            const bool gas = a("hydrogen") > .05; const double Q = gas ? 1e5 : 100, k2 = gas ? .4 : .3, R = a("radius") * earthRadius, spin = 2 * pi / (a("first-day") * 3600);
            const double pull = a.up("mass") * earthMass; return spin * std::pow(a("orbit") * au, 6) * .33 * a("mass") * earthMass * Q / (3 * G * pull * pull * k2 * R * R * R) / (year * day * 1e9); }},
        {"day", "hour", world, "one turn against the stars: the first day, slowed evenly until lock-time, then the period", [](Ask& a) {
            const double left = 1 - a.root("age") / a("lock-time"), locked = a("period") * 24; return left <= 0 ? locked : std::min(a("first-day") / left, std::max(locked, a("first-day"))); }},
        {"tilt", "degree", world, "odds: the axis points anywhere (Kokubo and Ida 2007), and comes upright as one side turns to what it goes around", [](Ask& a) {
            const double left = 1 - a.root("age") / a("lock-time"); return left <= 0 ? 0. : std::acos(1 - 2 * a.dice()) * 180 / pi * left; }},
        {"sun-day", "hour", world, "from noon to noon", [](Ask& a) -> Value {
            const double turn = std::cos(a("tilt") * pi / 180) < 0 ? -1 / a("day") : 1 / a("day"), around = 1 / (24 * yearOf(a)), rest = std::abs(turn - around);
            if (rest < 1e-5 * around) return Value::nothing("one side always faces the star");
            return 1 / rest; }},

        // ---- Warmth and air, without weather
        {"albedo", "", world, "odds: what it sends back of the light, .3 to .5 with a hull of hydrogen, .4 to .8 with ice outside, else .08 to .35. A climate would work it out. A giant warmer than 150 K by its class: bright with clouds of water, nearly black from 350 to 1500 K (Sudarsky and others 2000)", [](Ask& a) {
            const double u = a.dice(); if (a("hydrogen") > 0 && a("mass") >= giantMass) return giantAlbedo(a("light"), a.root("temperature"), u);
            const double cold = smooth(.05, .2, a("ice")); return a("hydrogen") > 0 ? .3 + .2 * u : cold * (.4 + .4 * u) + (1 - cold) * (.08 + .27 * u); }},
        {"ground-color", "", world, "from ice, iron, air and albedo: the shares of red, green and blue light that bare ground sends back. Without air the hue of soil from the Moon (sample 62231 in Pieters 1999), under air the rust of Mars (Mallama and others 2017), gray for ice, and dark gray where it is as hot as on Venus (Pieters and others 1986)", groundColor},
        {"balance", "K", world, "warmth in balance with the light. Not that of the ground: air keeps more, 34 K on the Earth", [](Ask& a) { return balanceOf(a("light"), a("albedo")); }},
        {"air", "", world, "can it keep one: light under .43 (escape / 5.03)^4, the line through Mars (Zahnle and Catling 2017). Below 30 K even nitrogen lies on the ground", [](Ask& a) {
            if (a("hydrogen") > 0) return "hydrogen";
            return a("light") > .431 * std::pow(a("escape") / 5.03, 4) ? "lost" : a("balance") < 30 ? "frozen" : "can stay"; }},

        // Air and sea ask for this one. What is printed is the row water, which a climate may know better.
        {"water-by-light", "", world, "can water be liquid on the ground, by light alone and if the air is right (Kopparapu and others 2014)", [](Ask& a) -> Value {
            if (a("hydrogen") > 0) return Value::nothing("there is no ground");
            if (a.value("air").text != "can stay") return Value::nothing("there is no air");
            a.note(a("mass") < .1 || a("mass") > 5, "holds for .1 to 5 Earths");
            return a("light") > a.root("water-hot") ? "boils away" : a("light") < a.root("water-cold") ? "frozen" : "may be liquid"; }, [](System&, Body&) { return false; }},
        {"water", "", world, "can water be liquid on the ground: by light alone, or by the climate where there is one", [](Ask& a) {
            const Value v = a.value("water-by-light"); a.note(!v.note.empty(), v.note); return v; }},

        {"pressure", "bar", world, "odds: evenly in its logarithm from .001 to 100 at the ground, less near the line for keeping air, and never more than nitrogen gives off over its ice. A free choice", [](Ask& a) -> Value {
            if (!hasAir(a)) return airless(a);
            const double high = std::min(.01 * std::pow(1e4, smooth(0, std::log(4.), std::log(margin(a)))), overNitrogen(a("balance")));
            return logEven(a.dice(), std::min(.001, high / 10), high); }},
        {"carbon-dioxide", "", world, "odds: most of the air, but a hundredth to nearly nothing where water may be liquid, since rain takes it into the rock (Walker and others 1981). "
                                      "No more than stands over its ice. A share of the molecules, a free choice", [](Ask& a) -> Value {
            if (!hasAir(a)) return airless(a);
            const double u = a.dice(), share = a.value("water-by-light").text == "may be liquid" ? logEven(u, 1e-4, .1) : 1 - logEven(u, .01, .5);
            return std::min(share * stays(a, 44), overDryIce(a("balance")) / a("pressure")); }},
        {"methane", "", world, "odds: up to a tenth of the molecules where ice was at hand, up to a thousandth elsewhere. A free choice", [](Ask& a) -> Value {
            if (!hasAir(a)) return airless(a);
            const double cold = a("cold"), u = a.dice(); return (1 - a("carbon-dioxide")) * stays(a, 16) * (cold * logEven(u, 1e-3, .1) + (1 - cold) * logEven(u, 1e-7, 1e-3)); }},
        {"nitrogen", "", world, "the rest, with what is nearly as heavy, such as oxygen", [](Ask& a) -> Value {
            if (!hasAir(a)) return airless(a);
            return std::max(0., 1 - a("carbon-dioxide") - a("methane")); }},
        {"air-weight", "g/mol", world, "the mean of its molecules", [](Ask& a) -> Value {
            if (!hasAir(a)) return airless(a);
            return 44.01 * a("carbon-dioxide") + 16.04 * a("methane") + 28.01 * a("nitrogen"); }},
        {"air-height", "km", world, "in which it thins out to 1/e, at the warmth in balance", [](Ask& a) -> Value {
            if (!hasAir(a)) return airless(a);
            return 8.314 * a("balance") / (a("air-weight") / 1000 * a("gravity")) / 1000; }},
        {"sea-of", "", world, "what would be liquid on the ground, by the warmth in balance: water above 150 K, ammonia down to 120, methane below", [](Ask& a) -> Value {
            if (!hasAir(a)) return airless(a);
            return a("balance") > 150 ? "water" : a("balance") > 120 ? "ammonia" : "methane"; }},
        {"sea", "", world, "share of the ground under a sea, open or under ice: from its water, which is the row ice, and the relief of the ground. None of the water is taken to be in the rock. 0 without air, "
                           "under .006 bar or where the light boils it away", [](Ask& a) -> Value {
            if (a("hydrogen") > 0) return Value::nothing("there is no ground");
            if (!hasAir(a) || a("pressure") < .00612 || a.value("water-by-light").text == "boils away") return 0.;
            if (a.value("sea-of").text != "water") return Value::nothing("how much " + a.value("sea-of").text + " there is, nobody knows");
            const double depth = a("ice") * a("mass") * earthMass / (4 * pi * std::pow(a("radius") * earthRadius, 2)) / 1e6; // km of water
            const double share = underSea(depth, a("gravity")); return share < .001 ? 0. : share; }},
        {"volcanoes", "", world, "odds: the gas that comes out of the ground, the Earth gives 1. Heat from inside fades with 2.9 billion years for an Earth, and faster in small bodies, by the area of the ground. "
                                 "It grows with gravity, for a body has more inside below each piece of its ground. A factor of 2 up or down. Without the heat of tides, so not for Io. All of it is a guess", [](Ask& a) -> Value {
            if (a("hydrogen") > 0) return Value::nothing("there is no ground");
            const double fades = 2.9 * a("radius") * a("radius"), give = a("gravity") / 9.82 * std::exp(4.57 / 2.9 - a.root("age") / fades) * std::pow(2, bell(a.dice()));
            return give < .001 ? 0. : give; }},

        // ---- Where it stands. Lists of x, y and z: y is up from the plane of reference, the same axes for all bodies
        {"to-nearest", "", world, "the way from what it goes around to the nearest point of its orbit, of length 1. Made up from the name", [](Ask& a) {
            auto p = pathOf(a); p.eccentricity = 0; return madeUp(a, p.at(0)); }, {}, "places"},
        {"ahead", "", world, "the way it goes there, of length 1. Made up from the name", [](Ask& a) {
            auto p = pathOf(a); p.eccentricity = 0; return madeUp(a, p.at(pi / 2)); }, {}, "places"},
        {"place", "au", world, "where on its orbit it stands, from the middle of what it goes around. Made up from the name, evenly in time", [](Ask& a) {
            const auto p = pathOf(a); return madeUp(a, places::operator*(p.body(), a("orbit"))); }, {}, "places"},
        {"axis", "", world, "around which it turns, toward its north and of length 1: as far from upright on its orbit as the tilt says, and which way is made up from the name", [](Ask& a) {
            return madeUp(a, places::axisOf(pathOf(a), a("tilt") * pi / 180)); }, {}, "places"},
        {"planets", "", Star, "how many have room", [](Ask& a) { return double(a.count(Planet)); }},
        {"belts", "", Star, "how many there are", [](Ask& a) { return double(a.count(Belt)); }, [](System& s, Body& b) { return s.get(b, "belts").number > 0; }},
        {"moons", "", Planet, "how many have room", [](Ask& a) { return double(a.count(Moon)); }},

        // ---- A word for it, read off at the end
        {"class", "", Star, "from temperature (limits after Pecaut and Mamajek 2013)", [](Ask& a) {
            const double t = a("temperature"); return t >= 30000 ? "O" : t >= 10000 ? "B" : t >= 7500 ? "A" : t >= 6000 ? "F" : t >= 5200 ? "G" : t >= 3900 ? "K" : "M"; }},
        {"class", "", Ring, "from what it is made of", [](Ask& a) { return a("ice") > .1 ? "ice and rock" : "rock"; }},
        {"class", "", world, "from what it is made of", [](Ask& a) {
            if (a("mass") >= 50) return "giant";
            if (a("hydrogen") > 0) return "hulled";
            return a("ice") > .1 ? "ice and rock" : "rock"; }},
    };
}

} // namespace stars
