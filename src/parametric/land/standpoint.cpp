#include "standpoint.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace parametric {
namespace {
constexpr double degree = M_PI / 180, glow = 5.67e-8, gas = 8.314, hour = 3600, yearly = 8766 * hour;
constexpr double shines = .95; // of a black body, for bare ground

// Light on level ground: the mean of a day, over that of a star overhead.
double dayMean(double lat, double sun) {
    const double c = -std::tan(lat) * std::tan(sun), half = std::acos(std::clamp(c, -1., 1.));
    return std::max(0., (half * std::sin(lat) * std::sin(sun) + std::cos(lat) * std::cos(sun) * std::sin(half)) / M_PI);
}

// The ground through a day: light comes in, the ground glows, and heat goes
// into it and comes back. Nothing gets colder than `floor`.
struct Range { double low, high, mean; };
Range groundOver(const Body& b, double lat, double sun, double floor) {
    constexpr int layers = 48, steps = 1000, days = 30;
    constexpr double depth = .13; // of a layer, in the depth to which a day reaches
    const double turn = 2 * M_PI / (b.day * hour), light = b.light * (1 - b.reflects);
    const double mean = light * dayMean(lat, sun) + b.below, conducts = b.inertia * std::sqrt(turn) / depth, flows = 2 * M_PI / steps / (depth * depth);
    std::array<double, layers> warm;
    warm.fill(std::max(floor, std::pow(std::max(mean, 1e-6) / (shines * glow), .25)));
    Range out{1e9, 0, 0};
    for (int d = 0; d < days; ++d)
        for (int s = 0; s < steps; ++s) {
            const double in = light * std::max(0., std::sin(lat) * std::sin(sun) + std::cos(lat) * std::cos(sun) * std::cos(2 * M_PI * s / steps)) + b.below;
            auto next = warm;
            for (int k = 1; k + 1 < layers; ++k) next[k] += flows * (warm[k + 1] - 2 * warm[k] + warm[k - 1]);
            next[layers - 1] = next[layers - 2];
            double& top = next[0];
            for (int k = 0; k < 3; ++k) top += (in - shines * glow * std::pow(top, 4) - conducts * (top - next[1])) / (4 * shines * glow * std::pow(top, 3) + conducts);
            top = std::max(top, floor), warm = next;
            if (d + 1 == days) out.low = std::min(out.low, top), out.high = std::max(out.high, top), out.mean += top / steps;
        }
    return out;
}
} // namespace

double Substance::saturated(double warmth) const {
    return pressure * std::exp((warmth < triple ? sublimes : boils) * molar / gas * (1 / triple - 1 / warmth));
}
double Substance::settles() const {
    if (vapor <= 0) return 0;
    return 1 / (1 / triple - std::log(vapor / pressure) * gas / ((vapor < pressure ? sublimes : boils) * molar));
}

Standpoint standAt(const Body& b, double latitude, double noon, bool shade) {
    Standpoint out;
    const double lat = latitude * degree, tilt = b.tilt * degree, light = b.light * (1 - b.reflects), all = light / 4 + b.below;
    const double outside = std::pow(all / glow, .25), gives = 4 * glow * std::pow(outside, 3); // K as seen from space, and W/m2 more for each K
    const double keeps = b.air * b.heat / gives; // seconds
    double star = 0, least = 1e30, most = 0;     // light that is taken here, over the year
    constexpr int seasons = 24;
    for (int k = 0; k < seasons; ++k) {
        const double taken = shade ? 0 : light * dayMean(lat, std::asin(std::sin(tilt) * std::sin(2 * M_PI * k / seasons)));
        star += taken / seasons, least = std::min(least, taken), most = std::max(most, taken);
    }

    bool even = false;
    if (b.day <= 0) {
        // The wind brings warmth from the lit side to the dark one, as much as
        // the air keeps on the way.
        out.keeps = b.wind > 0 ? keeps * b.wind / (M_PI * b.radius) : 0;
        even = out.keeps > 1, out.clock = Standpoint::Clock::Place;
        const double shared = out.keeps / (1 + out.keeps);
        const auto at = [&](double up) { return std::pow(((1 - shared) * light * std::max(0., up) + shared * light / 4 + b.below) / glow, .25); };
        const double up = shade ? 0 : std::cos(lat) * std::cos(noon * degree);
        star = (1 - shared) * light * std::max(0., up) + shared * light / 4;
        out.coldest = at(0), out.warmest = at(1), out.here = at(up);
    } else {
        out.keeps = keeps / (b.day * hour), even = out.keeps > 1;
        double byDay, byYear;
        if (even) {
            // How far the warmth of the air follows a wave of light.
            const auto follows = [&](double wave, double period) { return wave / gives / std::sqrt(1 + std::pow(2 * M_PI * keeps / (period * hour), 2)); };
            byDay = shade ? 0 : follows(light * std::cos(lat), b.day), byYear = follows(most - least, b.year);
            out.here = b.warmth - b.contrast * (1.5 * std::pow(std::sin(lat), 2) - .5);
            const double half = std::max(byDay, byYear) / 2;
            out.coldest = out.here - half, out.warmest = out.here + half;
        } else {
            // Air that settles keeps the ground from getting colder.
            double floor = 0;
            for (const auto& s : b.substances)
                if (s.vapor > .5 * b.pressure && b.air * s.sublimes > glow * std::pow(s.settles(), 4) * b.day * hour) floor = std::max(floor, s.settles());
            if (shade) {
                out.coldest = out.warmest = out.here = std::max(floor, std::pow(b.below / (shines * glow), .25)), byDay = byYear = 0;
            } else {
                const Range summer = groundOver(b, lat, tilt, floor), winter = groundOver(b, lat, -tilt, floor), spring = groundOver(b, lat, 0, floor);
                byDay = 0, out.coldest = 1e9;
                for (const auto& r : {summer, winter, spring}) byDay = std::max(byDay, r.high - r.low), out.coldest = std::min(out.coldest, r.low), out.warmest = std::max(out.warmest, r.high);
                byYear = std::abs(summer.mean - winter.mean), out.here = (summer.mean + winter.mean + 2 * spring.mean) / 4;
            }
        }
        out.clock = byYear > byDay ? Standpoint::Clock::Year : Standpoint::Clock::Day;
    }
    out.light = star;
    const double swing = out.warmest - out.coldest;
    out.size = swing < 10 ? Standpoint::Size::Even : swing > 50 ? Standpoint::Size::Strong : Standpoint::Size::Marked;
    out.heat = star > 3 * b.below ? Standpoint::Heat::Star : b.below > 3 * star ? Standpoint::Heat::Below : Standpoint::Heat::Both;

    for (const auto& s : b.substances) {
        auto kind = Standpoint::Falls::Bare;
        const double coldest = out.clock == Standpoint::Clock::Place ? out.here : out.coldest;
        if (even && b.day > 0) {
            // Air holds more vapor where it is warm, and is about as full
            // everywhere. What falls gets down through air that is a third full
            // or more.
            if (s.vapor > s.saturated(b.warmth) / 3)
                kind = out.warmest < s.triple ? Standpoint::Falls::Frost : s.falls > b.reaches * star * yearly / s.boils ? Standpoint::Falls::Wet : Standpoint::Falls::Dry;
        } else if (s.vapor > 0 && s.settles() >= coldest) {
            kind = Standpoint::Falls::Frost;
        }
        // Ground of ice keeps a clean face where less than a meter of it is lost
        // in a billion years. Elsewhere it hides below what the ice leaves.
        if (s.ground && s.saturated(out.warmest) * std::sqrt(s.molar / (2 * M_PI * gas * out.warmest)) * 1e9 * yearly < 1000) kind = std::max(kind, Standpoint::Falls::Frost);
        if (kind != Standpoint::Falls::Bare) out.what.push_back(s.name);
        out.falls = std::max(out.falls, kind);
    }
    return out;
}

std::vector<std::pair<std::string, double>> classesOf(const Body& body) {
    // Bands of equal area from pole to pole, and if one side is lit for good,
    // all around as well.
    constexpr int bands = 60, turns = 24;
    const int around = body.day > 0 ? 1 : turns;
    std::vector<std::pair<std::string, double>> out;
    for (int k = 0; k < bands * around; ++k) {
        const double latitude = std::asin(2 * (k / around + .5) / bands - 1) / degree;
        const auto words = standAt(body, latitude, (k % around + .5) * 360 / around - (around > 1 ? 180 : 0)).words();
        auto it = std::find_if(out.begin(), out.end(), [&](const auto& c) { return c.first == words; });
        if (it == out.end()) it = out.insert(it, {words, 0});
        it->second += 1. / (bands * around);
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& c) { return a.second > c.second; });
    return out;
}

std::string Standpoint::words() const {
    std::string all;
    for (const auto& w : what) all += (all.empty() ? "" : " and ") + w;
    const std::string first = falls == Falls::Bare ? "bare" : falls == Falls::Frost ? "frost of " + all : falls == Falls::Dry ? "dry with rain of " + all : "wet with " + all;
    const std::string wide = size == Size::Even ? "even" : size == Size::Marked ? "marked" : "strong";
    const std::string by = clock == Clock::Day ? " by day" : clock == Clock::Year ? " by year" : " by place";
    return first + ", " + wide + by + ", warmed " + (heat == Heat::Star ? "by the star" : heat == Heat::Below ? "from below" : "from both");
}

} // namespace parametric
