// The made-up stars against the numbers that the densities give, which were worked out once
// by adding up the tables over all distances, and are not worked out here again.
#include "neighborhood.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

int main() {
    int bad = 0;
    const auto check = [&](bool good, const char* what, double is = 0, double should = 0) { if (!good) ++bad, std::printf("wrong: %s: %g, not %g\n", what, is, should); };
    constexpr int many = 40;
    // How many are brighter than a magnitude. Odds alone move a count by about its root.
    const std::map<double, double> brighter{{0, 2.8}, {1, 10.6}, {2, 39.3}, {3, 141.3}, {4, 491.5}, {5, 1643}, {6, 5244}, {6.5, 9187}};
    std::map<double, double> found;
    double near = 0, dwarfs = 0, dwarfsHigh = 0, giants = 0, giantsHigh = 0, ahead = 0;
    std::vector<double> nearest;
    std::set<std::string> kinds;
    for (int seed = 1; seed <= many; ++seed) {
        const auto sky = neighborhood::of(std::uint64_t(seed));
        std::map<double, double> here;
        double least = 1e9;
        std::set<std::string> ids;
        for (const auto& s : sky.stars) {
            for (const auto& [m, n] : brighter) here[m] += s.magnitude < m && s.magnitude <= neighborhood::visible;
            const double up = std::abs(s.distance * places::dot(s.toward, sky.pole));
            near += s.distance <= neighborhood::close, least = std::min(least, s.distance), kinds.insert(s.kind), ids.insert(s.id);
            if (s.magnitude <= neighborhood::visible && s.absolute >= -1 && s.absolute < 2) (s.giant ? giants : dwarfs) += 1, (s.giant ? giantsHigh : dwarfsHigh) += up > 100;
            ahead += places::dot(s.toward, sky.center);
            if (std::abs(places::length(s.toward) - 1) > 1e-9) check(false, "a direction has another length", places::length(s.toward), 1);
            if (s.magnitude > neighborhood::visible && s.distance > neighborhood::close) check(false, "a star that is neither visible nor close", s.magnitude, 6.5);
        }
        check(ids.size() == sky.stars.size(), "two stars have one name", double(ids.size()), double(sky.stars.size()));
        check(std::abs(places::dot(sky.center, sky.pole)) < 1e-9, "the center lies outside of the plane");
        check(std::is_sorted(sky.stars.begin(), sky.stars.end(), [](const auto& a, const auto& b) { return a.magnitude < b.magnitude; }), "the brightest is not the first");
        nearest.push_back(least);
        for (const auto& [m, n] : brighter) check(std::abs(here[m] - n) < 5 * std::sqrt(n) + 2, "stars of one seed brighter than a magnitude", here[m], n), found[m] += here[m];
    }
    for (const auto& [m, n] : brighter) {
        std::printf("brighter than %3.1f: %7.1f, by the tables %7.1f\n", m, found[m] / many, n);
        check(std::abs(found[m] / many - n) < 4 * std::sqrt(n / many) + .002 * n, "stars brighter than a magnitude", found[m] / many, n);
    }
    // The shares beyond 100 parsecs from the plane.
    std::printf("beyond 100 pc from the plane: %.4f of the main sequence, %.4f of the giants\n", dwarfsHigh / dwarfs, giantsHigh / giants);
    check(std::abs(dwarfsHigh / dwarfs - .0689) < .004, "the main sequence above the plane", dwarfsHigh / dwarfs, .0689);
    check(std::abs(giantsHigh / giants - .1813) < .005, "giants above the plane", giantsHigh / giants, .1813);
    // .101 stars in a cubic parsec, so 52.9 in 5 parsecs, and half of the time one within 1.18.
    std::sort(nearest.begin(), nearest.end());
    std::printf("within 5 pc: %.1f, the nearest at %.2f pc in the middle of the seeds\n", near / many, nearest[many / 2]);
    check(std::abs(near / many - 52.9) < 4 * std::sqrt(52.9 / many), "stars within 5 parsecs", near / many, 52.9);
    check(std::abs(nearest[many / 2] - 1.18) < .25, "the nearest star", nearest[many / 2], 1.18);
    check(std::abs(ahead / many / 9240) < .01, "the stars lean to one side", ahead / many / 9240, 0);
    check(kinds == std::set<std::string>{"A", "B", "F", "G", "K", "M", "O"}, "a class is missing");

    // The same seed gives the same stars, and another one others. Who looks for fainter ones finds more, and all from before.
    const auto one = neighborhood::of(190), again = neighborhood::of(190), other = neighborhood::of(191), deeper = neighborhood::of(190, 7.5);
    const auto same = [](const auto& a, const auto& b) { return a.id == b.id && a.toward == b.toward && a.distance == b.distance && a.magnitude == b.magnitude && a.temperature == b.temperature && a.kind == b.kind; };
    check(one.center == again.center && std::equal(one.stars.begin(), one.stars.end(), again.stars.begin(), again.stars.end(), same), "the same seed gives another sky");
    check(one.center != other.center && one.stars[0].distance != other.stars[0].distance, "two seeds give one sky");
    std::map<std::string, neighborhood::Star> all;
    for (const auto& s : deeper.stars) all[s.id] = s;
    check(deeper.stars.size() > 2 * one.stars.size() && std::all_of(one.stars.begin(), one.stars.end(), [&](const auto& s) { return all.count(s.id) && same(all[s.id], s); }), "looking deeper moves a star", double(deeper.stars.size()), double(one.stars.size()));
    // And the same as on the day it was made, so that nobody changes a sky by accident.
    const auto& star = one.stars[0];
    check(one.stars.size() == 9352 && star.id == "s6-1" && std::abs(star.magnitude + 3.107739) < 1e-5 && std::abs(star.distance - 3.60326) < 1e-5 && std::abs(star.toward[0] + .321609) < 1e-5 && std::abs(one.center[1] - .28607) < 1e-5, "the sky of seed 190 is another one than on the day it was made", star.magnitude, -3.107739);
    check(std::abs(neighborhood::lux(0) - 2.128e-6) < 1e-9, "the light of magnitude 0", neighborhood::lux(0), 2.128e-6);
    std::puts(bad ? "failed" : "The stars are as many, as bright and as close to the plane as the tables say.");
    return bad != 0;
}
