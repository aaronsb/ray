// From the causes of a planet to its warmth by latitude and month, and to where something lies frozen.
// A trial, apart from Ray: nothing in Ray uses it. README.md says what holds and what fails.
//
// An energy balance by latitude and time of the year, after North, Cahalan and Coakley 1981, with the rule of
// Williams and Kasting 1997 (their equation 9) for the heat that air carries to the poles. Own code and own
// constants where no source is named. Land and sea are two surfaces at each latitude that exchange heat.
// Works at sea level first, then lifts the result to any height.
//
// No dice and no memory: the same causes give the same answer in any order of asking. climateOf() at the end is
// the short way in, for a body whose causes stand in the units of tools/system.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace climate {

constexpr double sigma = 5.670e-8, gas = 8.314, tau = 6.283185307179586;

// A substance by its triple point and its heats, J/kg. All three states follow from these (Clausius and Clapeyron).
struct Substance {
    const char* name; double molar, triple, pressure, melts, boils;
    double full(double t) const { // pressure of its vapor above the solid or the liquid, Pa
        return pressure * std::exp(-(boils + (t < triple ? melts : 0)) * molar / gas * (1 / t - 1 / triple));
    }
    double frost(double p) const { // where its vapor of this pressure freezes or condenses, K
        const double h = (boils + (p < pressure ? melts : 0)) * molar / gas;
        return 1 / (1 / triple - std::log(std::max(p, 1e-30) / pressure) / h);
    }
    enum State { Solid, Liquid, Gas };
    State at(double t, double p) const { return full(t) > p ? Gas : t < triple ? Solid : p < pressure ? Gas : Liquid; }
};
constexpr Substance water{"water", .018015, 273.16, 611.7, 3.34e5, 2.50e6}, dioxide{"carbon dioxide", .04401, 216.6, 5.18e5, 2.05e5, 3.88e5},
    methane{"methane", .01604, 90.7, 1.17e4, 5.87e4, 5.3e5}, ammonia{"ammonia", .01703, 195.4, 6060, 3.32e5, 1.48e6},
    nitrogen{"nitrogen", .02801, 63.15, 12520, 2.57e4, 2.17e5}; // over ice as in tools/system

struct Causes {
    double light = 1361;       // of the star at the mean distance, W/m2
    double round = .0167;      // eccentricity
    double nearest = 283;      // where on the orbit it is closest, degrees after the spring of the north
    double tilt = 23.44;       // degrees
    double day = 24;           // hours
    double year = 365.25;      // days of 24 hours
    double gravity = 9.81, pressure = 101325, molar = .02897, heat = 1005; // of the air: Pa, kg/mol, J/(kg K)
    double carbon = 41;        // partial pressure of carbon dioxide, Pa
    Substance falls = water;   // what rains and snows, if there is a sea of it
    double sea = .71;          // share of the ball
    std::vector<double> seas;  // or the share for each band, from the south pole to the north. It then counts instead
    double start = 288;        // K, everywhere
    bool faces = false;        // one side always faces the star. Then a latitude is 90 degrees less the angle from the point under it, so the north pole is that point, and tilt and day count for nothing
    double star = 5772;        // K. Counts only for a side that faces it: red light makes ice darker
};

// The only numbers that were chosen. Tuned to the Earth where it says so.
struct Constants {
    // Only where one side always faces the star. None is tuned
    double mixes = 6.4;        // W/(m2 K), how fast 1 bar of air brings warmth back to the mean of the ball, without that of its vapor. From figure 8D of Checlair and others 2017, a model of the whole air: 880 W/m2 between ground of 240 and of 308 K, half of it by vapor
    double redStar = 3000, redWhite = .27 / .55; // ice sends back this much less under a star of 3000 K than under the Sun (Turbet and others 2016). Evenly between the two, a free choice
    double carry = .50;        // W/(m2 K). Tuned. Williams and Kasting have .58, for one mixed surface
    double exchange = 23;      // W/(m2 K) between the air of land and of sea at one latitude. Tuned to the swing of the seasons
    double grayDry = .2405;    // greenhouse of the carbon dioxide of the Earth. Tuned. More or less of it goes by carbonDepth
    double grayWet = .227;     // greenhouse of vapor, for pressure of vapor to the power below. Tuned
    double wetPower = .141;    // Tuned, with the 6 K of the last ice age
    double humid = .8;         // how full of vapor the air is
    double cloudShare = .46, cloudWhite = .19, cloudSlant = .37; // sky under cloud, and how white, steeply and flat. Tuned
    double cloudAt = 100;      // Pa of vapor for half of that cloud. A guess
    double clear = .06;        // what one bar of clear air sends back at 9.81 m/s2
    double landDark = .20, seaDark = .07, white = .745; // what grounds send back. White, snow and ice: tuned
    double ground = 1000;      // thermal inertia of dry ground, J/(m2 K s^.5)
    double mixed = 50;         // m of sea that follow the year (Williams and Kasting)
    double falls = 2.9;        // kg/m2 a day at 288 K over a ball with the seas of the Earth. Tuned to 1 m a year
    double melting = 9.3;       // W/(m2 K) that a warm air gives to snow, 2.4 kg a day and K for water. Tuned
    double changes = 1.07;      // K by which days differ from the mean of their month. Tuned to the snow line
};

// W/m2 that leave a planet with ground of this warmth under 1 bar of nitrogen and p bar of carbon dioxide, full of vapor:
// Williams and Kasting 1997, equation A18 with their 14.06 for clouds. For 1e-5 to 10 bar and 190 to 380 K
inline double leaves(double p, double T) {
    const double f = std::log(p / 3.3e-4), f2 = f * f, f3 = f2 * f, f4 = f3 * f, T2 = T * T, T3 = T2 * T;
    return 9.468980 - 7.714727e-5 * f - 2.794778 * T - 3.244753e-3 * f * T - 3.547406e-4 * f2 + 2.212108e-2 * T2 + 2.229142e-3 * f2 * T + 3.088497e-5 * f * T2
         - 2.789815e-5 * f2 * T2 - 3.442973e-3 * f3 - 3.361939e-5 * T3 + 9.173169e-3 * f3 * T - 7.775195e-5 * f3 * T2 - 1.679112e-7 * f * T3 + 6.590999e-8 * f2 * T3
         + 1.528125e-7 * f3 * T3 - 3.367567e-2 * f4 - 1.631909e-4 * f4 * T + 3.663871e-6 * f4 * T2 - 9.255646e-9 * f4 * T3 - 14.06;
}
// The greenhouse of carbon dioxide over ground of this warmth: that of the Earth, and how much more or less leaves by the
// equation above. That for other air the root of carbon dioxide times pressure counts, in Pa, is a free choice, and so is
// that it goes to nothing evenly below their 1e-5 bar.
inline double carbonDepth(double root, double T, double earth) {
    constexpr double least = 316.2, ours = 2038; // Pa: of 1e-5 bar in 1 bar, and of the Earth
    const auto depth = [&](double x) { x /= 1e5; const double t = std::clamp(T, 210., 310.); return sigma * t * t * t * t / leaves((std::sqrt(1 + 4 * x * x) - 1) / 2, t) / .75; };
    return std::max(0., earth + depth(std::max(root, least)) - depth(ours)) * std::min(1., root / least);
}

struct Band {
    double lat = 0, sea = 0;                 // of its middle, in radians
    std::vector<double> land, water, snow, frost; // over the year: K at sea level on land and at sea, kg/m2 of what falls, kg/m2 of frozen air on land
    std::vector<double> floe;                // share of the sea under ice
};

struct Result {
    std::vector<Band> bands;
    double mean = 0, albedo = 0, out = 0; int years = 0; bool settled = false;
    double weathers = 0;                     // how fast rock that is bare and not frozen takes up carbon dioxide, without the part of the pressure
    double white = 0, cloud = 0;             // shares of the ball under snow or ice and under cloud, in the mean of the year
};

inline double positive(double x, double spread) { // mean of max(0, x + a chance of this spread)
    const double z = x / spread;
    return z > 6 ? x : z < -6 ? 0 : spread * (std::exp(-z * z / 2) / std::sqrt(tau) + z * .5 * std::erfc(-z / M_SQRT2));
}
inline double below(double x, double spread) { return .5 * std::erfc(x / spread / M_SQRT2); }

class Model {
public:
    Model(const Causes& causes, const Constants& constants = {}, int bands = 45, int steps = 36) : c(causes), k(constants), n(bands), m(steps) {
        for (int i = 0; i < tableSize; ++i) {
            const double t = 20 + i * .5, e = c.falls.full(t);
            vapor[i] = std::min(e, 1e8), wet[i] = std::pow(k.humid * vapor[i], k.wetPower) * k.grayWet;
        }
        const double root = std::sqrt(c.carbon * c.pressure);
        for (int i = 0; i < 12; ++i) carbon[i] = carbonDepth(root, 205 + 10 * i, k.grayDry);
        frostAt = c.carbon > 0 ? dioxide.frost(c.carbon) : 0;
        if (c.faces) k.white *= 1 - (1 - k.redWhite) * std::clamp((5772 - c.star) / (5772 - k.redStar), 0., 1.);
    }

    double vaporAt(double t) const { return read(vapor, t); }
    double grayAt(double t) const { const double x = std::clamp((t - 205) / 10, 0., 10.999); const int i = int(x); return carbon[i] + (x - i) * (carbon[i + 1] - carbon[i]) + (hasSea() ? read(wet, t) : 0); }
    double sentAt(double t) const { return sigma * t * t * t * t / (1 + .75 * grayAt(t)); }
    double cloudOver(double t) const { const double e = hasSea() ? vaporAt(t) : 0; return k.cloudShare * e / (e + k.cloudAt); }
    bool hasSea() const { return c.sea > 0 || !c.seas.empty(); }
    // Falls in a day, kg/m2, where the air at the ground has this warmth. Ice gives vapor as well as water does, and
    // how little it gives when it is cold is in the vapor already
    double fallsAt(double t) const { return k.falls * std::min(3., vaporAt(t) / water.full(288)) * seaShare / .71; }

    Result run(int yearsMost = 400) {
        Result r; r.bands.resize(n);
        const double full = c.year * 86400, dt = full / m, step = M_PI / n;
        std::vector<double> area(n), edge(n + 1), land(n, c.start), sea(n, c.start), snow(n, 0.), frost(n, 0.), floeFrost(n, 0.), sun(n * m), slant(n * m);
        for (int i = 0; i <= n; ++i) edge[i] = std::cos(-M_PI / 2 + i * step);
        double all = 0;
        for (int i = 0; i < n; ++i) {
            Band& b = r.bands[i]; b.lat = -M_PI / 2 + (i + .5) * step;
            area[i] = (std::sin(b.lat + step / 2) - std::sin(b.lat - step / 2)) / 2;
            b.sea = c.seas.empty() ? c.sea : c.seas[std::min<size_t>(c.seas.size() - 1, size_t((i + .5) / n * c.seas.size()))];
            for (auto* v : {&b.land, &b.water, &b.snow, &b.frost, &b.floe}) v->assign(m, 0.);
            all += area[i] * b.sea;
        }
        seaShare = all, light(r, sun, slant);
        // How much the air carries, by the rule of Williams and Kasting, and how it holds warmth
        const double carry = k.carry * std::pow(c.day / 24, 2) * (c.pressure / 101325) * (c.heat / 1005) * std::pow(.02897 / c.molar, 2);
        // Where one side always faces the star the air mixes over the whole ball: Checlair and others 2017, equation 1, but
        // with the warmth in the vapor beside that of the air. The thinner the air, the more vapor there is for each part of it
        const double mixes = k.mixes / 1005 * std::pow(.02897 / c.molar, 2) * c.pressure / 101325, holdsVapor = hasSea() ? c.falls.boils * c.falls.molar / c.molar * k.humid / c.pressure : 0;
        const auto inAir = [&](double t) { return c.heat * t + holdsVapor * vaporAt(t); }; // J for each kg of air
        const double exchange = k.exchange * (c.pressure / 101325) * (c.heat / 1005);
        const double air = .5 * c.pressure * c.heat / c.gravity, onLand = air + k.ground * std::sqrt(full / tau), onSea = k.mixed * 4.2e6 + air;
        const double clearX = k.clear * c.pressure / 101325 * 9.81 / c.gravity, clear = clearX / (1 + clearX), melts = c.falls.triple;

        double before = 1e9; int calm = 0;
        std::vector<double> a(n), b(n), al(n), bl(n), as(n), bs(n), up(n), rhs(n), sent(n);
        int y = 0;
        for (; y < yearsMost; ++y) {
            double sum = 0, back = 0, in = 0, out = 0, whiteAll = 0, cloudAll = 0, rock = 0;
            for (int s = 0; s < m; ++s) {
                for (int i = 0; i < n; ++i) {
                    Band& band = r.bands[i];
                    const double S = sun[i * m + s], lie = slant[i * m + s], fs = band.sea, fl = 1 - fs;
                    const double floe = hasSea() ? std::clamp(1 - std::exp((sea[i] - melts) / 10), 0., 1.) : 0;
                    const double lies = snow[i] + (c.carbon < dioxide.pressure ? frost[i] : 0), covered = lies / (lies + 20);
                    const auto top = [&](double ground, double t) {
                        const double cloud = cloudOver(t) * (k.cloudWhite + k.cloudSlant * (1 - lie));
                        const double sky = 1 - (1 - clear) * (1 - cloud);
                        return sky + (1 - sky) * (1 - sky) * ground / (1 - sky * ground);
                    };
                    const double seaDark = k.seaDark + .25 * std::pow(1 - lie, 4);
                    const double albedoL = top(k.landDark + (k.white - k.landDark) * covered, land[i]), albedoS = top(seaDark + (k.white - seaDark) * floe, sea[i]);
                    // One step for both surfaces. What leaves is made linear around the present warmth. Q is what the air brings.
                    const double gl = sentAt(land[i]), gs = sentAt(sea[i]), dl = (sentAt(land[i] + .5) - sentAt(land[i] - .5)), ds = (sentAt(sea[i] + .5) - sentAt(sea[i] - .5));
                    const double melt = snow[i] > 0 && land[i] > melts ? k.melting : 0; // warmth that goes into melting
                    const double holdsS = floe > 0 ? 1 / ((1 - floe) / onSea + floe / ((2 + 7.2 * std::clamp((sea[i] - melts) / 10 + 1, 0., 1.)) * onLand)) : onSea;
                    const double Al = onLand / dt + dl + exchange * fs + melt, As = holdsS / dt + ds + exchange * fl;
                    const double Rl = onLand / dt * land[i] + S * (1 - albedoL) - gl + dl * land[i] + melt * melts, Rs = holdsS / dt * sea[i] + S * (1 - albedoS) - gs + ds * sea[i];
                    // Al Tl - x fs Ts = Rl + Q, As Ts - x fl Tl = Rs + Q
                    const double xs = exchange * fs, xl = exchange * fl, det = Al * As - xs * xl;
                    al[i] = (Rl * As + xs * Rs) / det, bl[i] = (As + xs) / det, as[i] = (Rs * Al + xl * Rl) / det, bs[i] = (Al + xl) / det;
                    a[i] = fl * al[i] + fs * as[i], b[i] = fl * bl[i] + fs * bs[i];
                    in += area[i] * S, back += area[i] * S * (fl * albedoL + fs * albedoS), out += area[i] * (fl * gl + fs * gs);
                    whiteAll += area[i] * (fl * covered + fs * floe), cloudAll += area[i] * (fl * cloudOver(land[i]) + fs * cloudOver(sea[i]));
                    if (land[i] > 273.15) rock += area[i] * fl * (1 - covered) * std::exp((land[i] - 288) / 13.7); // Walker, Hays and Kasting 1981, equation 1
                    band.floe[s] = floe;
                }
                if (c.faces) { // T = a + b Q with Q = mixes (mean of inAir - inAir(T)), made linear around the present warmth
                    double flat = 0, slope = 0;
                    for (int i = 0; i < n; ++i) {
                        const double t = (1 - r.bands[i].sea) * land[i] + r.bands[i].sea * sea[i], h = inAir(t), dh = inAir(t + .5) - inAir(t - .5), w = 1 + mixes * b[i] * dh;
                        up[i] = mixes * b[i] / w, rhs[i] = (a[i] - mixes * b[i] * (h - dh * t)) / w; // T = rhs + up * mean
                        flat += area[i] * (h + dh * (rhs[i] - t)), slope += area[i] * dh * up[i];
                    }
                    const double mean = flat / (1 - slope);
                    for (int i = 0; i < n; ++i) rhs[i] += up[i] * mean;
                } else {
                    // The air between the bands, all at once: T - b L T = a, with L the difference of the flows over the edges
                    for (int i = 0; i < n; ++i) {
                        const double lo = i ? carry * edge[i] / step / (2 * area[i]) : 0, hi = i < n - 1 ? carry * edge[i + 1] / step / (2 * area[i]) : 0;
                        const double A = -b[i] * lo, B = 1 + b[i] * (lo + hi), C = -b[i] * hi, w = i ? B - A * up[i - 1] : B;
                        up[i] = C / w, rhs[i] = (a[i] - (i ? A * rhs[i - 1] : 0)) / w;
                    }
                    for (int i = n - 2; i >= 0; --i) rhs[i] -= up[i] * rhs[i + 1];
                }
                for (int i = 0; i < n; ++i) {
                    const double Q = (rhs[i] - a[i]) / b[i]; Band& band = r.bands[i];
                    land[i] = al[i] + bl[i] * Q, sea[i] = as[i] + bs[i] * Q;
                    // Air that freezes holds the warmth of the ground at its own frost point, until it is gone again
                    const auto hold = [&](double& t, double& lies, double holds) {
                        const double heat = dioxide.melts + dioxide.boils;
                        if (t < frostAt) lies += holds * (frostAt - t) / heat, t = frostAt;
                        else if (lies > 0) { const double gone = std::min(lies, holds * (t - frostAt) / heat); lies -= gone, t -= gone * heat / holds; }
                    };
                    hold(land[i], frost[i], onLand); if (band.sea > 0) hold(sea[i], floeFrost[i], 2 * onLand);
                    if (hasSea()) {
                        const double days = dt / 86400, warm = positive(land[i] - melts, k.changes);
                        snow[i] = std::clamp(snow[i] + days * fallsAt(land[i]) * below(land[i] - melts, k.changes) - dt * k.melting * warm / c.falls.melts, 0., 3000.);
                    }
                    band.land[s] = land[i], band.water[s] = sea[i], band.snow[s] = snow[i], band.frost[s] = frost[i];
                    sum += area[i] * ((1 - band.sea) * land[i] + band.sea * sea[i]) / m;
                }
            }
            r.mean = sum, r.albedo = back / in, r.out = out / m, r.white = whiteAll / m, r.cloud = cloudAll / m, r.weathers = rock / m;
            calm = std::abs(sum - before) < .005 ? calm + 1 : 0, before = sum;
            if (calm >= 4) { r.settled = true; ++y; break; }
            // Thick air takes centuries. What comes in and what leaves tell how far it still has to go, so it is moved
            // most of that way at once. Only where a year changes little, or a planet could be carried over an edge
            const double gives = sentAt(sum + .5) - sentAt(sum - .5);
            if (y % 5 == 4 && onLand > 3 * full * gives) {
                const double way = .8 * (in - back - out) / m / gives;
                for (int i = 0; i < n; ++i) land[i] = std::max(30., land[i] + way), sea[i] = std::max(30., sea[i] + way);
                calm = 0;
            }
        }
        r.years = y;
        return r;
    }

    // What a year does to land of a band at one height: kg/m2 it adds, and the share of the year under snow or frost
    struct Year { double adds = 0, covered = 0; };
    // For heights 0, rise, 2 rise ... Each month climbs once: along dry air until its vapor condenses, then along moist air.
    // `warmth`, if given, gets the K of each height and step of the year.
    std::vector<Year> heights(const Band& band, double rise, int count, std::vector<double>* warmth = nullptr) const {
        std::vector<Year> out(count); std::vector<double> change(size_t(count) * m); std::vector<char> frozen(size_t(count) * m); if (warmth) warmth->assign(size_t(count) * m, 0.);
        const double R = gas / c.molar, Rv = gas / c.falls.molar, dry = c.gravity / c.heat, days = c.year / m, melts = c.falls.triple, most = c.falls.boils, more = c.falls.melts;
        for (int s = 0; s < m; ++s) {
            double t = band.land[s], p = c.pressure; const double held0 = k.humid * vaporAt(t);
            for (int h = 0; h < count; ++h) {
                const size_t at = size_t(h) * m + s; if (warmth) (*warmth)[at] = t;
                if (hasSea()) change[at] = days * (fallsAt(t) * below(t - melts, k.changes) - 86400 * k.melting * positive(t - melts, k.changes) / c.falls.melts);
                frozen[at] = band.frost[s] > 1 || (c.carbon > 0 && t <= dioxide.frost(c.carbon * p / c.pressure));
                const int parts = std::max(1, int(std::ceil(rise / 250)));
                for (int q = 0; q < parts; ++q) {
                    const double e = vaporAt(t), step = rise / parts; double fall = dry;
                    if (hasSea() && e < held0 * p / c.pressure && e < .5 * p) {
                        const double L = most + (t < melts ? more : 0), w = c.falls.molar / c.molar * e / (p - e);
                        fall = c.gravity * (1 + L * w / (R * t)) / (c.heat + L * L * w / (Rv * t * t));
                    }
                    p *= std::exp(-c.gravity * step / (R * t)), t = std::max(20., t - fall * step);
                }
            }
        }
        for (int h = 0; h < count; ++h) {
            double lies = 0; Year y;
            for (int round = 0; round < 3; ++round) { y = {}; for (int s = 0; s < m; ++s) { const size_t at = size_t(h) * m + s; y.adds += change[at], lies = std::clamp(lies + change[at], 0., 5000.), y.covered += (frozen[at] ? 1 : lies / (lies + 20)) / m; } }
            if (y.adds > 0) y.covered = 1; // it grows from year to year, however slowly
            out[h] = y;
        }
        return out;
    }
    static double line(const std::vector<Year>& column, double rise) { // m, the lowest height where a year adds more than it takes
        for (size_t h = 0; h < column.size(); ++h) if (column[h].adds > 0) return !h ? 0 : rise * (h - 1 + column[h - 1].adds / (column[h - 1].adds - column[h].adds));
        return 1e9;
    }
    double snowLine(const Band& band) const { return hasSea() ? line(heights(band, 200, 61), 200) : -1; }

private:
    static constexpr int tableSize = 4000;
    Causes c; Constants k; int n, m; double frostAt, seaShare = 0, carbon[12]; double vapor[tableSize], wet[tableSize];
    double read(const double* table, double t) const { const double x = std::clamp((t - 20) * 2, 0., tableSize - 1.001); const int i = int(x); return table[i] + (x - i) * (table[i + 1] - table[i]); }

    // Mean light of a day at the top of the air, and the mean height of the star over the part of the day it is up
    void light(const Result& r, std::vector<double>& sun, std::vector<double>& slant) const {
        const double e = c.round, obliquity = c.tilt * tau / 360, near = c.nearest * tau / 360;
        const auto sweep = [&](double place) { // time since the nearest point, as an angle, for a place on the orbit
            const double E = 2 * std::atan2(std::sqrt(1 - e) * std::sin(place / 2), std::sqrt(1 + e) * std::cos(place / 2)); return E - e * std::sin(E);
        };
        const double begins = sweep(-near); // spring of the north is time 0
        for (int s = 0; s < m; ++s) {
            const double M = begins + tau * (s + .5) / m; double E = M; for (int q = 0; q < 12; ++q) E -= (E - e * std::sin(E) - M) / (1 - e * std::cos(E));
            const double place = 2 * std::atan2(std::sqrt(1 + e) * std::sin(E / 2), std::sqrt(1 - e) * std::cos(E / 2)), away = 1 - e * std::cos(E);
            const double down = std::asin(std::sin(obliquity) * std::sin(place + near));
            if (c.faces) {
                for (int i = 0; i < n; ++i) slant[i * m + s] = std::max(0., std::sin(r.bands[i].lat)), sun[i * m + s] = c.light / (away * away) * slant[i * m + s];
                continue;
            }
            for (int i = 0; i < n; ++i) {
                const double lat = r.bands[i].lat, x = std::clamp(-std::tan(lat) * std::tan(down), -1., 1.), half = std::acos(x);
                const double mean = (half * std::sin(lat) * std::sin(down) + std::cos(lat) * std::cos(down) * std::sin(half)) * 2 / tau;
                sun[i * m + s] = c.light / (away * away) * std::max(0., mean), slant[i * m + s] = half > 1e-6 ? std::clamp(mean * tau / 2 / half, 0., 1.) : 0;
            }
        }
    }
};

// ---- The short way in. Names and units are those of tools/system
struct Body {
    double light = 1;              // a year's mean, the Earth gets 1
    double eccentricity = 0, tilt = 0; // the tilt in degrees
    double day = 24, period = 365.25;  // hours for one turn, days for a year. A moon has the year of its planet
    bool faces = false;            // one side always faces the star
    double star = 5772;            // K, how hot the star is. Counts only for a body that faces it
    double dimmest = .356;         // the light below which no amount of carbon dioxide keeps water liquid. For the Sun, Kopparapu and others 2014
    double gravity = 9.81, pressure = 1.013; // m/s2, and bar at the ground
    double nitrogen = 1, carbonDioxide = 4e-4, methane = 0, airWeight = 28.97; // shares of the molecules, and g/mol
    double sea = 0;                // share of the ground under a sea
    std::string falls = "water";   // what the sea is made of: water, ammonia or methane
    double volcanoes = 0;          // carbon dioxide that they give, the Earth's give 1. Above 0 it follows the warmth, and carbonDioxide is only where it begins
    bool warm = true;              // the state it started from. For the same air and light a planet can be green or white
};
struct Climate {
    static constexpr int places = 19, heights = 25; // each 10 degrees from the south pole to the north, and each 500 m from the height of the sea up
    static constexpr double rise = 500;
    std::string outside;           // why the model does not hold for this body, or empty. Then every number is NaN
    std::string note;              // what to know about the numbers, or empty
    double warmth = NAN;           // K, of the ground at the height of the sea, mean of the ball and the year
    std::array<double, places> latitudes; // the same for each latitude
    std::array<std::array<double, heights>, places> snow; // share of the year under snow or frost, for land of a latitude and height
    std::array<std::array<std::array<float, 12>, heights>, places> months; // K, of land of a latitude and height, for each twelfth of the year from the spring of the north
    std::array<double, places> snowLine;  // m, where snow of a year outlasts it. HUGE_VAL if that is above all heights here
    double equator = NAN, poles = NAN;    // K
    double warmest = NAN;          // K, the warmest half month of any latitude, on low land or at sea
    double white = NAN, cloud = NAN, albedo = NAN; // shares of the ball under snow or ice and under cloud, and of the light sent back
    double carbonDioxide = NAN, pressure = NAN;    // bar, as given or as they came to be
    std::string freezes;           // which substances lie frozen somewhere in the year: water, carbon dioxide, both or none
    bool settled = false;          // the years repeat
    // Only where one side always faces the star. Such a body has no latitudes, heights and months
    std::array<double, places> fromNoon; // K, each 10 degrees from the point under the star to the one opposite
    double thawed = NAN;           // share of the ball where the mean lies above the freezing point of water
    std::string noEye;             // why neither this nor `white` is known, though the warmth is, or empty
    bool faces() const { return !std::isnan(fromNoon[0]); }
    Climate() { fromNoon.fill(NAN), latitudes.fill(NAN), snowLine.fill(NAN); for (auto& s : snow) s.fill(NAN); for (auto& at : months) for (auto& s : at) s.fill(NAN); }
};
inline Climate nothing(const char* why) { Climate out; out.outside = why; return out; }
// Would air of carbon dioxide freeze onto the side that never sees the star? Wordsworth 2015, equation 43 and table 2,
// from a model of the whole air for .2 to 3 times the Earth's light and for 1 and 10 Earth masses. Between the two it
// goes by gravity here, and beyond them the nearer one holds: free choices.
inline bool fallsOut(double light, double gravity, double pressure) { // W/m2, m/s2, Pa
    const double F = std::min(light, 3 * 1366.);
    if (F <= .2 * 1366) return true; // at every pressure that was tried, up to 10 bar
    const double one = ((-.84e-10 * F + .73e-6) * F - .0022) * F + 6.01, ten = ((-.81e-10 * F + .63e-6) * F - .0017) * F + 6.34;
    return std::log10(pressure) < one + (ten - one) * std::clamp((gravity - 9.8) / (27.8 - 9.8), 0., 1.);
}
// What the balance by angle leaves out, where that counts, or nullptr. Each line was found against a model of the whole
// air, and none of them says anything about a body that turns under its star. README.md, "One side always faces the star".
inline const char* missing(const Causes& c, const Result& r) {
    constexpr double mostCarbon = 141500; // Pa, the root of carbon dioxide times pressure: 1 bar of it in 1 bar of other air, the most that was tried
    if (c.carbon > .5 * c.pressure && fallsOut(c.light, c.gravity, c.pressure)) return "its air of carbon dioxide would freeze on the side that never sees the star";
    if (std::sqrt(c.carbon * c.pressure) > mostCarbon) return "one side always faces the star, and there is more carbon dioxide than the model was tried on";
    if (!(c.sea > 0)) return "one side always faces the star, and without a sea the model makes the other side too warm";
    if (c.pressure < 1000) return "one side always faces the star, and there is less air than the model was tried on";
    double coldest = 1e9; for (const Band& b : r.bands) for (size_t s = 0; s < b.land.size(); ++s) coldest = std::min({coldest, b.water[s], b.sea < 1 ? b.land[s] : 1e9});
    if (c.carbon > 0 && coldest <= dioxide.frost(c.carbon) + .5) return "the carbon dioxide in its air would freeze on the side that never sees the star";
    if (c.pressure > c.carbon && coldest <= nitrogen.frost(c.pressure - c.carbon) + .5) return "its air would freeze on the side that never sees the star";
    return nullptr;
}
inline Climate workedOut(const Body& body) { // for any body. climateOf and climateFacing are the ways in
    constexpr int bands = 18, steps = 24, years = 400; constexpr double most = 2e5, least = .1; // Pa of carbon dioxide between which it may move
    Climate out;
    if (body.pressure > 2) return nothing("denser air than the model was tried on");
    if (body.pressure > 0 && !(body.airWeight > 0)) return nothing("a pressure is stated for an air that the body does not keep, so nothing says what it is made of");
    if (body.methane > .001 || body.falls != "water") return nothing("the greenhouse of methane is not in the model");
    double sea = body.sea; if (sea > 0 && body.pressure * 1e5 < water.pressure) sea = 0, out.note = "no sea lies under so little air";
    const double given = body.carbonDioxide * body.pressure * 1e5, rest = body.pressure * 1e5 - given; // Pa
    const auto causes = [&](double carbon, bool warm) {
        Causes c; c.light = 1361 * body.light, c.round = body.eccentricity, c.nearest = 0, c.tilt = body.tilt, c.day = body.day, c.year = body.period, c.gravity = body.gravity, c.sea = sea, c.start = warm ? 288 : 210, c.faces = body.faces, c.star = body.star;
        const double all = rest + carbon, more = all > 0 ? (carbon - given) / all : 0; // what came to the air as it was given
        c.pressure = all, c.carbon = carbon, c.molar = (body.airWeight * (1 - more) + 44.01 * more) / 1000;
        const double n = std::max(0., 1 - (all > 0 ? carbon / all : 0)) * 28.01, o = (all > 0 ? carbon / all : 0) * 44.01; c.heat = n + o > 0 ? (n * 1040 + o * 790) / (n + o) : 1005; // J/(kg K), each gas by its weight, near 250 K
        return c;
    };
    double carbon = given; bool warm = body.warm, swings = false;
    if (body.volcanoes > 0 && sea > 0 && sea < 1) {
        // What volcanoes give, rock takes up again: faster where it is warm and wet, and not at all under ice. So a cold
        // planet gathers carbon dioxide until it is warm enough. The Earth of today is where both are taken as even
        constexpr double even = .3657; // Result::weathers of that Earth, by this coarse model
        const auto takes = [&](double pa, bool start) { return Model(causes(pa, start), {}, bands, steps).run(years).weathers / even * std::pow(pa / 41, .3) / body.volcanoes; };
        if (!warm && Model(causes(most, false), {}, bands, steps).run(years).white < .5) warm = true; // it thaws, and what follows is as if it had never been white
        double low = std::log(least), high = std::log(most);
        if ((!warm || takes(most, true) < 1) && body.light < body.dimmest) carbon = std::max(given, 1e5), out.note = "with so little light no amount of carbon dioxide would thaw it. The numbers are for 1 bar";
        else if (!warm || takes(most, true) < 1) return nothing("its volcanoes would give it more than 2 bar of carbon dioxide before it is warm enough for rock to take that up, which is denser air than the model was tried on");
        else if (takes(least, true) > 1) carbon = least, out.note = "rock takes up more carbon dioxide than the volcanoes give, so next to none is left";
        else {
            for (int i = 0; i < 9; ++i) { const double middle = (low + high) / 2; (takes(std::exp(middle), true) < 1 ? low : high) = middle; }
            carbon = std::exp(high), swings = takes(carbon, true) > 1.5;
        }
    }
    const Causes c = causes(carbon, warm); Model model(c, {}, bands, steps); const Result r = model.run(years);
    if (body.faces) if (const char* why = missing(c, r)) return nothing(why);
    if (sea > 0 && r.mean > 330) return nothing("hotter than any sea the model was tried on");
    if (c.pressure < 100 && out.note.empty() && !body.faces) out.note = "with so little air days are far hotter than nights, and this is their mean";
    if (swings) out.note = "it swings between green and white, and this is the green state";
    out.warmth = r.mean, out.white = r.white, out.cloud = r.cloud, out.albedo = r.albedo, out.settled = r.settled && !swings, out.carbonDioxide = c.carbon / 1e5, out.pressure = c.pressure / 1e5;
    bool wet = false, dry = false; out.warmest = 0;
    for (const Band& b : r.bands) for (int s = 0; s < steps; ++s) out.warmest = std::max({out.warmest, b.sea < 1 ? b.land[s] : 0., b.sea > 0 ? b.water[s] : 0.}), wet |= b.snow[s] > 1 || (b.sea > 0 && b.floe[s] > .01), dry |= b.frost[s] > 1 && c.carbon < dioxide.pressure;
    out.freezes = wet && dry ? "water, carbon dioxide" : wet ? "water" : dry ? "carbon dioxide" : "none";
    if (body.faces) {
        std::vector<double> mean(bands, 0.); // by band, from the point opposite to the star
        for (int i = 0; i < bands; ++i) for (int s = 0; s < steps; ++s) mean[i] += ((1 - sea) * r.bands[i].land[s] + sea * r.bands[i].water[s]) / steps;
        const auto at = [&](double angle) { // degrees from the point under the star, evenly between the middles of the bands
            const double x = std::clamp((180 - angle) / 180 * bands - .5, 0., bands - 1.); const int i = std::min(int(x), bands - 2);
            return mean[i] + (x - i) * (mean[i + 1] - mean[i]);
        };
        for (int i = 0; i < Climate::places; ++i) out.fromNoon[i] = at(10 * i);
        out.thawed = 0;
        for (int i = 0; i < 720; ++i) if (at((i + .5) / 4) > water.triple) out.thawed += (std::cos(i / 720. * M_PI) - std::cos((i + 1) / 720. * M_PI)) / 2;
        if (water.full(out.fromNoon[0]) > .1 * c.pressure) // a free choice between 1 bar, where the eye is right, and .01 bar, where it is too large
            out.thawed = out.white = NAN, out.noEye = "one side always faces the star, and under so little air the model makes the open water under it too large";
        out.note += std::string(out.note.empty() ? "" : ". ") + "by the angle from the point under the star, without winds, currents and the clouds that gather there";
        return out;
    }
    for (int i = 0; i < Climate::places; ++i) { // each place lies on the edge of two bands
        const Band &a = r.bands[std::max(0, i - 1)], &b = r.bands[std::min(bands - 1, i)]; Band here = a; double sum = 0;
        for (int s = 0; s < steps; ++s) here.land[s] = (a.land[s] + b.land[s]) / 2, here.frost[s] = (a.frost[s] + b.frost[s]) / 2, sum += ((1 - a.sea) * a.land[s] + a.sea * a.water[s] + (1 - b.sea) * b.land[s] + b.sea * b.water[s]) / 2;
        std::vector<double> warm; const auto column = model.heights(here, Climate::rise, Climate::heights, &warm);
        for (int h = 0; h < Climate::heights; ++h) { out.snow[i][h] = column[h].covered; for (int s = 0; s < 12; ++s) out.months[i][h][s] = float((warm[h * steps + 2 * s] + warm[h * steps + 2 * s + 1]) / 2); }
        out.latitudes[i] = sum / steps, out.snowLine[i] = Model::line(column, Climate::rise); if (out.snowLine[i] > 1e8) out.snowLine[i] = HUGE_VAL;
    }
    out.equator = out.latitudes[9], out.poles = (out.latitudes[0] + out.latitudes[18]) / 2;
    return out;
}
// By latitude, for whoever draws a map or a table of snow. None where one side always faces the star.
inline Climate climateOf(const Body& body) {
    Climate c = workedOut(body); return body.faces && c.outside.empty() ? nothing("one side always faces the star, so nothing goes by latitude") : c;
}
// Where one side always faces the star: by the angle from the point under it. Any other body as above.
inline Climate climateFacing(const Body& body) {
    if (body.faces && !(body.pressure > 0)) return nothing("one side always faces the star, and without air the other is as cold as space");
    return workedOut(body);
}

} // namespace climate
