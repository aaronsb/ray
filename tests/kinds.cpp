// Which kinds of clouds occur where: that they follow the weather as in the
// atlas of the WMO, and cover about as much as satellites and ships find.
// `kinds_test --maps folder` also writes what tools/sky/maps.py draws.
#include "kinds_maps.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <ctime>
#include <functional>
#include <thread>

using namespace maps;
using W = Weather;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) printf("FAILED: %s\n", what), ++failures;
}
static void parallel(size_t count, const std::function<void(size_t)>& work) {
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int k = 0; k < 8; ++k)
        pool.emplace_back([&] { for (size_t i; (i = next++) < count;) work(i); });
    for (auto& t : pool) t.join();
}
// Places spread evenly over the ball, on a spiral.
static std::vector<Vec> spread(int count) {
    std::vector<Vec> out;
    for (int k = 0; k < count; ++k) {
        const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
        out.push_back({r * std::cos(a), y, r * std::sin(a)});
    }
    return out;
}
static std::vector<W::Column> columns(const W& weather, const std::vector<Vec>& up, double cell) {
    std::vector<W::Column> out(up.size());
    parallel((up.size() + 4095) / 4096, [&](size_t k) {
        const std::vector<Vec> some(up.begin() + k * 4096, up.begin() + std::min(up.size(), (k + 1) * 4096));
        weather.columns(some, cell, &out[k * 4096]);
    });
    return out;
}
static float cover(const W::Column& c, W::Genus g) {
    float sum = 0;
    for (const auto& l : c.layers) sum += l.genus == g ? l.cover : 0;
    return sum;
}

// Li and others 2015, doi:10.5194/acp-15-519-2015, tables 1 and 2: single and
// in several layers, mean of day and night, over land and over ocean, percent.
// The planet has no sea yet, so land is what counts.
struct Seen { const char* name; std::vector<W::Genus> kinds; double land, ocean; };
static const std::vector<Seen> satellite = {
    {"Ci, Cc, Cs", {W::Cirrus, W::Cirrocumulus, W::Cirrostratus}, 26.4, 27.4}, {"As", {W::Altostratus}, 13.8, 10.3}, {"Ac", {W::Altocumulus}, 12.7, 10.4},
    {"St, Sc", {W::Stratus, W::Stratocumulus}, 14.1, 33.6}, {"Cu", {W::Cumulus}, 7.2, 12.7}, {"Ns", {W::Nimbostratus}, 5.6, 5.7}, {"Cb", {W::Cumulonimbus}, 1.2, 1.2}};

// Warren and others 1988, NCAR/TN-317, figure 11 (d): what ships saw from below
// in September to November, over the ocean, percent, read from the curves by
// eye. St holds Sc and fog, As holds Ac.
static const std::array<double, 11> ships{-60, -45, -30, -15, 0, 8, 15, 30, 45, 60, 75};
struct Zones { const char* name; std::vector<W::Genus> kinds; std::array<double, 11> amount; double alike; };
static const std::vector<Zones> zones = {
    {"Ci, Cc, Cs", {W::Cirrus, W::Cirrocumulus, W::Cirrostratus}, {16, 13.5, 11, 8, 12, 18, 14, 11, 12, 13, 15}, .3},
    {"As, Ac", {W::Altostratus, W::Altocumulus}, {25, 24, 22.5, 18, 21, 32.5, 20, 19, 25, 26.5, 25}, .5},
    {"St, Sc", {W::Stratus, W::Stratocumulus}, {62, 47, 33, 26.5, 18, 25, 17, 22, 50, 50, 57}, .6},
    {"Cu", {W::Cumulus}, {5.5, 7, 11.5, 15, 17, 15.5, 17, 15, 8.5, 6, 2.5}, .6},
    {"Ns", {W::Nimbostratus}, {17, 10, 3.5, 2, 2, 5, 2, 2.5, 8.5, 14, 14.5}, .5},
    {"Cb", {W::Cumulonimbus}, {2, 5.5, 5, 6, 6, 10, 7, 5.5, 4, 8, 6}, .3}};

int main(int argc, char** argv) {
    const W weather(1, {"fair", .6});
    const auto ball = spread(240000);
    const auto all = columns(weather, ball, 4000);
    const double many = double(all.size());

    // ---- What a front brings, one after the other
    {
        const auto some = spread(120000);
        const auto near = columns(weather, some, 30000);
        const std::array<W::Genus, 4> order{W::Nimbostratus, W::Altostratus, W::Cirrostratus, W::Cirrus};
        std::array<double, 4> middle{};
        double off = 0, steps = 0;
        int walks = 0, right = 0, tried = 0;
        for (size_t k = 0; k < some.size() && walks < 120; k += 1) {
            if (std::abs(near[k].front) > 25 || near[k].warm < .7) continue;
            ++tried;
            // Straight into the cold air, over 1600 km.
            const auto side = columns(weather, {beside(some[k], 6e4, 0), beside(some[k], -6e4, 0), beside(some[k], 0, 6e4), beside(some[k], 0, -6e4)}, 30000);
            const double e = side[0].front - side[1].front, n = side[2].front - side[3].front, r = std::hypot(e, n) + 1e-9;
            std::vector<Vec> path;
            for (int i = 0; i < 64; ++i)
                for (int j = -4; j <= 4; ++j) path.push_back(beside(some[k], e / r * i * 25e3 - n / r * j * 2e4, n / r * i * 25e3 + e / r * j * 2e4));
            const auto sky = columns(weather, path, 20000);
            // Not where the path meets another front.
            bool plain = true;
            for (int i = 0; i < 64; ++i) plain &= std::abs(sky[size_t(i) * 9 + 4].front - i * 25.) < 100 + 8. * i && (i > 50 || sky[size_t(i) * 9 + 4].warm > .25);
            if (!plain) continue;
            ++walks;
            std::array<double, 4> sum{}, place{};
            for (size_t i = 0; i < sky.size(); ++i)
                for (int g = 0; g < 4; ++g) {
                    const double c = cover(sky[i], order[size_t(g)]);
                    sum[size_t(g)] += c, place[size_t(g)] += c * double(i / 9) * 25;
                }
            for (int i = 0; i < 64; ++i) off += std::pow(sky[size_t(i) * 9 + 4].front - i * 25., 2), ++steps;
            bool ordered = true;
            for (size_t g = 0; g < 4; ++g) place[g] /= sum[g] + 1e-9, middle[g] += place[g], ordered &= sum[g] > 5 && (!g || place[g] > place[g - 1]);
            right += ordered;
        }
        printf("%d straight paths ahead of warm fronts (of %d tried): distances to the front are right to %.0f km\n  the middle of", walks, tried, std::sqrt(off / std::max(1., steps)));
        for (size_t g = 0; g < 4; ++g) printf(" %s %.0f km%s", W::name(order[g]), middle[g] / std::max(1, walks), g < 3 ? "," : "");
        printf("\n  in this order on %d\n", right);
        check(walks >= 20, "there are warm fronts");
        check(right >= .9 * walks, "nimbostratus, altostratus, cirrostratus and cirrus follow each other ahead of a warm front");
        for (size_t g = 1; g < 4; ++g) check(middle[g] - middle[g - 1] > 100 * walks, "they are some hundred km apart");
    }

    // A low sits on the crest of the wave in its front. Its warm front reaches
    // out to the east, and its cold front toward the equator and the west, on both
    // halves of the planet. East is where the planet turns to.
    {
        const Vec east = cross({0, 1, 0}, at(0, 0));
        check(east[0] > .99 && beside(at(0, 0), 1e5, 0)[0] > 0 && at(0, 1)[0] > 0, "the maps have east on the right side");
        double warm[2][8]{}, count[2][8]{}, wind[2][2]{}, winds[2][2]{};
        for (int seed = 1; seed <= 5; ++seed) {
            const W sky(seed, {"fair", .6});
            const auto places = spread(80000);
            const auto here = columns(sky, places, 60000);
            for (size_t k = 0; k < places.size(); ++k) {
                const auto& c = here[k];
                if (std::abs(places[k][1]) < .5 || c.pressure > -.12 || c.pressure < -.6) continue;
                const Vec &p = places[k], e = unit(cross({0, 1, 0}, p)), n = cross(p, e);
                const int south = p[1] < 0, pole = south ? -1 : 1;
                W::Column s[4];
                sky.columns({beside(p, 1e5, 0), beside(p, -1e5, 0), beside(p, 0, 1e5), beside(p, 0, -1e5)}, 60000, s, 0);
                // Pressure rises away from the low, which gives the way from it.
                const double x = s[0].pressure - s[1].pressure, y = pole * (s[2].pressure - s[3].pressure);
                if (std::abs(x) > 2 * std::abs(y)) wind[south][x > 0] += pole * dot(sky.along(p), n), ++winds[south][x > 0];
                if (std::abs(c.front) > 60 || std::abs(c.warm) < .3) continue;
                const int side = int(std::floor(std::atan2(x, y) / (M_PI / 4) + 8.5)) % 8; // 0 toward the pole, 2 east, 4 equator, 6 west
                warm[south][side] += c.warm > 0, ++count[south][side];
            }
        }
        for (int s = 0; s < 2; ++s) {
            const double ahead = (warm[s][1] + warm[s][2]) / (count[s][1] + count[s][2]), behind = (warm[s][4] + warm[s][5]) / (count[s][4] + count[s][5]);
            printf("In the %s, wind blows toward the pole on the east side of a low (%.2f) and away from it on the west (%.2f). Of the fronts to its east %.0f %% are warm, of those toward the equator and the west %.0f %%\n", s ? "south" : "north", wind[s][1] / winds[s][1], wind[s][0] / winds[s][0], 100 * ahead, 100 * behind);
            check(wind[s][1] / winds[s][1] > .2 && wind[s][0] / winds[s][0] < -.1, "air turns around a low as the planet turns");
            check(ahead > .65 && behind < .35, "warm fronts lie to the east of a low, and cold ones toward the equator and the west");
        }
    }

    // Where one stretch of front ends and another begins, the sky on the cold
    // side changes too. That border bends with the flow: followed from 250 km to
    // some 1,100 km from the front, it strays from the straight line.
    {
        const auto look = [&](const Vec& p) {
            std::vector<W::Column> c(5);
            weather.columns({p, beside(p, 3e4, 0), beside(p, -3e4, 0), beside(p, 0, 3e4), beside(p, 0, -3e4)}, 60000, c.data(), 0);
            struct { double warm, front, we, wn, fe, fn; } out{c[0].warm, c[0].front, (c[1].warm - c[2].warm) / 60, (c[3].warm - c[4].warm) / 60, (c[1].front - c[2].front) / 60, (c[3].front - c[4].front) / 60};
            return out;
        };
        std::vector<double> strays, widths;
        std::vector<Vec> begun;
        for (size_t k = 0; k < all.size(); ++k) {
            if (std::abs(all[k].warm) > .1 || std::abs(all[k].front - 300) > 60) continue;
            Vec p = ball[k];
            bool near = false;
            for (const Vec& b : begun) near |= dot(b, p) > std::cos(300e3 / Planet::radius);
            if (near) continue;
            std::vector<Vec> line{p};
            double go[2]{}, steep = 0;
            for (int step = 0; step < 45; ++step) {
                const auto at = look(p);
                const double g = std::hypot(at.we, at.wn) + 1e-9;
                double e = -at.wn / g, n = at.we / g;
                // Away from the front at first, and then onward.
                const double sign = step ? e * go[0] + n * go[1] : e * at.fe + n * at.fn;
                if (sign < 0) e = -e, n = -n;
                go[0] = e, go[1] = n, steep += g;
                const double back = std::clamp(-at.warm / g, -20., 20.);
                p = beside(p, (e * 25 + at.we / g * back) * 1e3, (n * 25 + at.wn / g * back) * 1e3);
                line.push_back(p);
                if (look(p).front > 1100 || look(p).front < 200) break;
            }
            if (look(p).front < 700) continue;
            begun.push_back(ball[k]);
            const Vec side = unit(cross(line.front(), line.back()));
            double most = 0;
            for (const Vec& q : line) most = std::max(most, std::abs(dot(q, side)));
            strays.push_back(most / std::acos(std::min(1., dot(line.front(), line.back())))), widths.push_back(.7 * double(line.size() - 1) / steep); // from -.35 to .35
        }
        std::sort(strays.begin(), strays.end()), std::sort(widths.begin(), widths.end());
        const double middle = strays.empty() ? 0 : strays[strays.size() / 2], wide = widths.empty() ? 0 : widths[widths.size() / 2];
        printf("%zu borders between stretches of front stray from a straight line by %.0f %% of their length, and are %.0f km wide\n", strays.size(), 100 * middle, wide);
        check(strays.size() >= 8, "there are borders to follow");
        check(middle > .1, "borders behind a front bend with the flow");
        check(wide > 80 && wide < 300, "one air shades into the other over some 100 to 200 km");
    }

    // ---- Kinds that do not belong together
    {
        const std::array<W::Genus, 2> pairs[] = {{W::Nimbostratus, W::Cumulus}, {W::Nimbostratus, W::Cirrocumulus}, {W::Nimbostratus, W::Stratocumulus}, {W::Stratus, W::Cumulonimbus}, {W::Cumulonimbus, W::Cirrocumulus}};
        for (const auto& [a, b] : pairs) {
            double both = 0;
            for (const auto& c : all) both += cover(c, a) > .3 && cover(c, b) > .3;
            printf("%s with %s in %.3f %% of the sky\n", W::name(a), W::name(b), 100 * both / many);
            check(both / many < .0015, "kinds that need other weather do not share a place");
        }
        // Towers need air that rises freely.
        double high = 0, towers = 0;
        for (const auto& c : all) {
            const float t = cover(c, W::Cumulonimbus);
            towers += t, high += c.state == W::High && c.weight > .7 ? t : 0;
        }
        check(high < .01 * towers, "a high has no thunderstorms");
    }

    // Over the tropics the tropopause is flat. Cirrus still changes
    // height across a region, but neighboring wisps travel together.
    {
        std::vector<Vec> sites;
        for (size_t k = 0; k < ball.size(); k += 4) {
            if (std::abs(ball[k][1]) > .18 || cover(all[k], W::Cirrus) < .1) continue;
            for (double east : {0., 5000., 200000.}) sites.push_back(beside(ball[k], east, 0));
        }
        const auto layers = columns(weather, sites, 4000);
        double near = 0, far = 0;
        int pairs = 0;
        for (size_t i = 0; i < layers.size(); i += 3) {
            if (cover(layers[i+1], W::Cirrus) < .1 || cover(layers[i+2], W::Cirrus) < .1) continue;
            const float base = layers[i].layers[W::Upper].base;
            near += std::abs(layers[i+1].layers[W::Upper].base - base);
            far += std::abs(layers[i+2].layers[W::Upper].base - base);
            ++pairs;
        }
        printf("Cirrus in %d groups: %.0f m apart in height over 5 km, %.0f m over 200 km\n", pairs, near / std::max(1, pairs), far / std::max(1, pairs));
        check(pairs > 20 && far > 200 * pairs && near < .25 * far, "cirrus heights vary gradually across banks");
    }

    // ---- Heights: the table of levels of the WMO, by region
    {
        double wrong = 0, bases = 0, tops = 0, pairs = 0;
        std::vector<Vec> two;
        for (size_t k = 0; k < all.size(); ++k) {
            const double lat = std::abs(std::asin(ball[k][1])) * 180 / M_PI;
            const int zone = lat < 23.5 ? 2 : lat < 66.5 ? 1 : 0;
            // Heights shift gradually, so near a limit either side will do.
            const auto fits = [&](float h, std::array<std::array<float, 2>, 3> range) {
                bool ok = false;
                for (int z = 0; z < 3; ++z) ok |= (z == zone || (z == 1 && std::abs(lat - (zone ? 66.5 : 23.5)) < 12) || (z == 0 && zone == 1 && lat > 54.5) || (z == 2 && zone == 1 && lat < 35.5)) && h >= range[size_t(z)][0] && h <= range[size_t(z)][1];
                return ok;
            };
            for (const auto& l : all[k].layers) {
                if (l.cover < .02) continue;
                bool ok = l.top > l.base + 100;
                if (l.genus <= W::Cirrostratus) ok &= fits(l.base, {{{3000, 8000}, {5000, 13000}, {6000, 18000}}}) && l.top < 18500;
                else if (l.genus == W::Altocumulus || l.genus == W::Altostratus) ok &= fits(l.base, {{{2000, 4000}, {2000, 7000}, {2000, 8000}}});
                else ok &= l.base < 2400;
                wrong += !ok;
            }
        }
        printf("%.0f layers of %.0f places lie at a height that the atlas does not give\n", wrong, many);
        check(wrong < .002 * many, "clouds lie at the heights of their level");
        for (size_t k = 0; k < ball.size(); k += 40) two.push_back(ball[k]), two.push_back(beside(ball[k], 15000, 0));
        const auto next = columns(weather, two, 500);
        for (size_t k = 0; k < next.size(); k += 2) {
            const auto &a = next[k].layers[W::Lower], &b = next[k + 1].layers[W::Lower];
            if (a.genus != W::Cumulus || b.genus != W::Cumulus) continue;
            bases += std::abs(a.base - b.base), tops += std::abs(a.top - b.top), ++pairs;
        }
        printf("Cumulus 15 km apart: bases differ by %.0f m and tops by %.0f m on average\n", bases / pairs, tops / pairs);
        check(bases < 15 * pairs && tops < 60 * pairs, "cumulus has one base and one lid");
    }

    // ---- Thunderstorms belong to fronts
    {
        const W sky(1, {"fair", .6});
        std::vector<W::Thunderstorm> storms;
        for (int face = 0; face < 6; ++face)
            for (const auto& s : sky.storms({face, Planet::levels - 1, 0, 0})) storms.push_back(s);
        std::vector<Vec> up;
        for (const auto& s : storms) up.push_back(s.up);
        const auto here = columns(sky, up, 60000);
        double middle = 0, good = 0, lines = 0, along = 0, warm = 0;
        std::vector<char> ok(up.size(), 0);
        parallel(up.size(), [&](size_t k) {
            int near = 0;
            for (const Vec& o : up) near += dot(o, up[k]) > std::cos(50e3 / Planet::radius);
            ok[k] = near >= 3 || std::abs(here[k].front) < 250;
        });
        for (size_t k = 0; k < up.size(); ++k) {
            const double lat = std::abs(std::asin(up[k][1])) * 180 / M_PI;
            if (lat > 25 && lat < 65) ++middle, good += ok[k];
            if (storms[k].line) ++lines, along += std::abs(here[k].front) < 250, warm += here[k].warm > .1;
        }
        printf("%zu thunderstorms, %.0f in lines. In the middle latitudes %.0f %% are within 250 km of a front or in a group of three. Of those in lines %.0f %% are, and %.0f %% at a warm front\n", up.size(), lines, 100 * good / middle, 100 * along / lines, 100 * warm / lines);
        check(good > .8 * middle, "storms of the middle latitudes belong to a front or a group");
        check(lines > 500 && along > .97 * lines && warm < .03 * lines, "lines of storms follow cold fronts");
        // A tile of any level finds the same ones.
        size_t found = 0;
        for (size_t k = 0; k < up.size(); k += 97)
            for (int level = 8; level < 14; ++level)
                for (const auto& s : sky.storms(Planet::under(up[k], level))) found += s.up == up[k] && s.age == storms[k].age;
        check(found == 6 * ((up.size() + 96) / 97), "all tiles agree on the storms");
        W::Look dry;
        dry.name = "fair", dry.spread = [](const Vec&) { return 20.f; };
        size_t left = 0;
        const W desert(1, dry);
        for (int face = 0; face < 6; ++face)
            for (const auto& s : desert.storms({face, Planet::levels - 1, 0, 0})) left += s.line;
        check(left == 0, "dry air gives no lines, however much it is lifted");
    }

    // ---- Moist air has low clouds, and dry air high ones
    {
        W::Look look;
        look.spread = [](const Vec& up) { return up[2] > 0 ? 20.f : 4.f; }; // a dry half and a wet one
        const W half(1, look);
        const auto places = spread(20000);
        const auto sky = columns(half, places, 4000);
        double sum[2]{}, count[2]{};
        for (size_t k = 0; k < sky.size(); ++k)
            if (std::abs(places[k][2]) > .2) sum[places[k][2] > 0] += sky[k].layers[W::Lower].genus == W::Stratus ? 0 : sky[k].layers[W::Lower].base - Planet(1).height(places[k], 100e3), count[places[k][2] > 0] += sky[k].layers[W::Lower].genus != W::Stratus;
        printf("Heaps begin %.0f m over the ground where the dew point lies 4 degrees below the warmth, and %.0f m where it is 20\n", sum[0] / count[0], sum[1] / count[1]);
        check(std::abs(sum[0] / count[0] - 500) < 100 && std::abs(sum[1] / count[1] - 2500) < 100, "the height of heaps follows from the moisture");
    }

    // ---- How much of each kind
    {
        std::array<double, W::genera> sum{};
        std::array<double, W::states> states{};
        double open = 0, several = 0;
        for (const auto& c : all) {
            double through = 1, one = 0;
            for (const auto& l : c.layers) sum[l.genus] += l.cover / many, through *= 1 - l.cover;
            for (int i = 0; i < W::sheets; ++i) {
                double only = c.layers[i].cover;
                for (int j = 0; j < W::sheets; ++j) only *= j == i ? 1 : 1 - c.layers[j].cover;
                one += only;
            }
            open += through / many, several += (1 - through - one) / many, states[c.state] += 1 / many;
        }
        printf("State of the weather, percent:");
        for (int s = 0; s < W::states; ++s) printf(" %s %.1f", W::name(W::State(s)), 100 * states[size_t(s)]);
        printf("\nClouds cover %.1f %%, and several sheets %.1f %%\n", 100 * (1 - open), 100 * several);
        for (int g = 0; g < W::genera; ++g) printf("  %-14s %5.1f %%\n", W::name(W::Genus(g)), 100 * sum[size_t(g)]);
        // Satellites find 25 to 28 %, but count two layers of one kind too. Their
        // pairs of different kinds add up to 22 % over land by day.
        check(several > .14 && several < .28, "several layers are about as frequent as satellites find");
        for (const auto& s : satellite) {
            double here = 0;
            for (auto g : s.kinds) here += 100 * sum[g];
            printf("  %-11s %5.1f %% here, land %.1f, ocean %.1f\n", s.name, here, s.land, s.ocean);
            check(here > .75 * s.land && here < 1.3 * s.land, "each kind covers about as much as satellites find");
        }
        // With sea everywhere the shares are those over the sea.
        W::Look wet;
        wet.sea = [](const Vec&) { return 1.f; };
        const auto places = spread(60000);
        std::array<double, W::genera> there{};
        for (const auto& c : columns(W(1, wet), places, 4000))
            for (const auto& l : c.layers) there[l.genus] += 100 * l.cover / 60000;
        printf("Over a sea without land, percent (satellites):");
        for (const auto& s : satellite) {
            double here = 0;
            for (auto g : s.kinds) here += there[g];
            printf(" %s %.1f (%.1f)", s.name, here, s.ocean);
            check(here > .72 * s.ocean && here < 1.3 * s.ocean, "the sea has the clouds that satellites find there");
        }
        printf("\n");
        // Ships saw many years, and one sky is one day. So the mean is that of
        // five skies.
        const auto spots = spread(48000);
        std::vector<std::vector<W::Column>> days;
        for (int seed = 1; seed <= 5; ++seed) days.push_back(columns(W(seed, {"fair", .6}), spots, 4000));
        printf("By latitude, percent here (over the ocean, by ships):\n             ");
        for (double lat : ships) printf("   %4.0f     ", lat);
        printf("\n");
        FILE* table = argc > 2 ? fopen((std::string(argv[2]) + "/zones.csv").c_str(), "w") : nullptr;
        if (table) fprintf(table, "kind;latitude;percent here, planet without a sea;percent over the ocean seen from ships, September to November, Warren and others 1988 figure 11 d\n");
        for (const auto& z : zones) {
            std::array<double, 11> here{};
            double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
            printf("  %-11s", z.name);
            for (size_t i = 0; i < 11; ++i) {
                double n = 0;
                for (size_t k = 0; k < spots.size(); ++k) {
                    if (std::abs(std::asin(spots[k][1]) * 180 / M_PI - ships[i]) > (i > 3 && i < 7 ? 3 : 6)) continue;
                    n += double(days.size());
                    for (const auto& day : days)
                        for (auto g : z.kinds) here[i] += 100 * cover(day[k], g);
                }
                here[i] /= n;
                printf(" %4.1f (%4.1f)", here[i], z.amount[i]);
                if (table) fprintf(table, "%s;%g;%g;%g\n", z.name, ships[i], here[i], z.amount[i]);
                a += here[i] / 11, b += z.amount[i] / 11, aa += here[i] * here[i] / 11, bb += z.amount[i] * z.amount[i] / 11, ab += here[i] * z.amount[i] / 11;
            }
            const double alike = (ab - a * b) / std::sqrt((aa - a * a) * (bb - b * b) + 1e-12);
            printf("  alike %.2f\n", alike);
            check(alike > z.alike, "kinds go with latitude as ships find");
        }
        if (table) fclose(table);
    }

    // ---- Wide cells know what they cannot show
    {
        const auto fine = columns(weather, ball, 500), wide = columns(weather, ball, 30000);
        for (int s = 0; s < W::sheets; ++s) {
            double a = 0, b = 0, off = 0;
            std::array<std::array<double, 3>, 5> bins{};
            for (size_t k = 0; k < ball.size(); ++k) {
                const float x = fine[k].layers[s].cover, y = wide[k].layers[s].cover;
                a += x / many, b += y / many;
                auto& bin = bins[size_t(std::min(4, int(y * 5)))];
                bin[0] += x, bin[1] += y, ++bin[2];
            }
            for (const auto& bin : bins) if (bin[2] > 1000) off = std::max(off, std::abs(bin[0] - bin[1]) / bin[2]);
            printf("Sheet %d covers %.3f in cells of 500 m and %.3f in cells of 30 km, shares are right to %.3f\n", s, a, b, off);
            check(std::abs(a - b) < .006 && off < .05, "near and far cells show the same cover");
        }
    }

    // ---- A seed gives the same sky, and any seed one like it
    {
        const auto few = spread(6000);
        const auto once = columns(weather, few, 700), again = columns(W(1, {"fair", .6}), few, 700);
        bool same = true;
        for (size_t k = 0; k < few.size(); ++k)
            for (int s = 0; s < W::sheets; ++s) same &= once[k].layers[s].cover == again[k].layers[s].cover && once[k].layers[s].genus == again[k].layers[s].genus && once[k].layers[s].base == again[k].layers[s].base;
        check(same, "a seed always gives the same kinds");
        for (int seed = 2; seed < 6; ++seed) {
            const auto other = columns(W(seed, {"fair", .6}), spread(40000), 4000);
            std::array<double, W::genera> sum{};
            double open = 0;
            for (const auto& c : other) {
                double through = 1;
                for (const auto& l : c.layers) sum[l.genus] += 100 * l.cover / 40000, through *= 1 - l.cover;
                open += through / 40000;
            }
            printf("Seed %d: cover %.3f,", seed, 1 - open);
            for (int g = 0; g < W::genera; ++g) printf(" %.1f", sum[size_t(g)]);
            printf("\n");
            check(open > .32 && open < .5, "any seed covers about as much");
        }
        // The start stays fair, as scenes expect.
        std::vector<Vec> home;
        for (int k = 0; k < 10000; ++k) home.push_back(beside(unit(Planet::start), (k % 100 - 49.5) * 1000, (k / 100 - 49.5) * 1000));
        double low = 0, upper = 0;
        for (const auto& c : columns(weather, home, 500)) low += std::max(c.layers[W::Lower].cover, c.layers[W::Middle].cover) / 1e4, upper += c.layers[W::Upper].cover / 1e4;
        printf("Within 50 km of the start low and middle clouds cover %.3f, and high ones %.3f\n", low, upper);
        check(low > .05 && low < .35, "the weather is fair at the start");
    }

    // ---- What the far field costs, before any of it is drawn
    // From 50 km on, a tile holds one Gaussian for each cell of a sheet, and a
    // tile splits nearer than five times its size. So a ring from r to 2 r has
    // the same number of cells at any r. Upper and middle sheets would use
    // cells twice as wide, and none below 1 km, since their noise ends at some
    // km. Cells that hide less than 2 % of the sky, and sheets behind one that
    // hides them, are left out.
    {
        printf("Gaussians in the far field around a place on the ground, thousands, today and in sheets:\n");
        const W older(1); // the sky without a name
        const auto count = [&](const Vec& eye, bool today) {
            std::vector<Vec> up;
            std::vector<double> far;
            for (int k = 0; k < 6000; ++k) {
                const double r = 50e3 * std::pow(8., (k + .5) / 6000), a = k * M_PI * (3 - std::sqrt(5.));
                up.push_back(beside(eye, r * std::cos(a), r * std::sin(a))), far.push_back(r);
            }
            const double each = 2 * M_PI * std::pow(64 * 7., 2) * std::log(8.) / 6000 / 1000;
            const auto shows = [](double r, double top) { return r < std::sqrt(2 * Planet::radius * top); };
            double sum = 0;
            if (today) {
                std::vector<float> c(up.size());
                for (int part = 0; part < 6; ++part) {
                    const std::vector<Vec> ring(up.begin() + part * 1000, up.begin() + (part + 1) * 1000);
                    older.covers(ring, far[size_t(part) * 1000 + 500] / 450, &c[size_t(part) * 1000]);
                }
                for (size_t k = 0; k < up.size(); ++k) sum += c[k] > .012 && shows(far[k], 2500) ? each : 0;
            } else
                for (int part = 0; part < 6; ++part) {
                    const std::vector<Vec> ring(up.begin() + part * 1000, up.begin() + (part + 1) * 1000);
                    const double cell = far[size_t(part) * 1000 + 500] / 450, broad = std::max(2 * cell, 1024.);
                    const auto fine = columns(weather, ring, cell), wide = columns(weather, ring, broad);
                    for (size_t k = 0; k < ring.size(); ++k) {
                        double left = 1;
                        for (int s : {W::Lower, W::Middle, W::Upper, W::Towers}) {
                            const auto& l = (s == W::Lower || s == W::Towers ? fine : wide)[k].layers[s];
                            const double hides = l.cover * (1 - std::exp(-l.depth));
                            if (hides > .02 && left > .03 && shows(far[size_t(part) * 1000 + k], l.top)) sum += s == W::Lower || s == W::Towers ? each : each * std::pow(cell / broad, 2);
                            left *= 1 - hides;
                        }
                    }
                }
            return sum;
        };
        double before = 0, after = 0;
        for (int s = 0; s < W::states; ++s) {
            const Vec at = weather.example(W::State(s));
            const double a = count(at, true), b = count(at, false);
            const bool usual = s == W::High || s == W::Trades || s == W::WarmSector || s == W::Showers;
            if (usual) before += a, after += b;
            printf("  %-12s %5.0f %5.0f%s\n", W::name(W::State(s)), a, b, usual ? "  usual" : "");
        }
        printf("  usual skies together: %.2f times today's\n", after / before);
        check(after < 1.15 * before, "usual skies take at most 15 % more Gaussians far away");
        // For one thread, both in turn, since other programs run beside this.
        const auto cpu = [] { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return double(t.tv_sec) * 1e9 + double(t.tv_nsec); };
        const auto some = spread(40000);
        std::vector<float> c(some.size());
        std::vector<W::Column> k(some.size());
        double least[2] = {1e30, 1e30};
        for (int round = 0; round < 5; ++round) {
            const double t = cpu();
            older.covers(some, 500, c.data());
            const double u = cpu();
            weather.columns(some, 500, k.data());
            least[0] = std::min(least[0], (u - t) / 40000), least[1] = std::min(least[1], (cpu() - u) / 40000);
        }
        printf("One place takes %.0f ns today and %.0f ns with all sheets, %.2f times as long\n", least[0], least[1], least[1] / least[0]);
    }

    // ---- Maps
    if (argc > 2 && !std::strcmp(argv[1], "--maps")) {
        const std::string to = argv[2];
        std::vector<Vec> up;
        for (int j = 0; j < 720; ++j)
            for (int i = 0; i < 1440; ++i) up.push_back(at(90 - (j + .5) / 4, (i + .5) / 4 - 180));
        write(to + "/planet.bin", weather, up, 27000);
        const auto region = [&](const std::string& name, const Vec& from, double wide) {
            std::vector<Vec> up;
            for (int j = 0; j < 600; ++j)
                for (int i = 0; i < 600; ++i) up.push_back(beside(from, ((i + .5) / 300 - 1) * wide, (1 - (j + .5) / 300) * wide));
            write(to + "/" + name + ".bin", weather, up, 2 * wide / 600);
            // Storms, in km to the east and north.
            const W all(1, {"fair", .6});
            const Vec e = unit(cross({0, 1, 0}, from)), n = cross(from, e);
            FILE* f = fopen((to + "/" + name + "-storms.csv").c_str(), "w");
            for (int face = 0; face < 6; ++face)
                for (const auto& s : all.storms({face, Planet::levels - 1, 0, 0})) {
                    const double x = dot(s.up, e) * Planet::radius / 1000, y = dot(s.up, n) * Planet::radius / 1000;
                    if (dot(s.up, from) > 0 && std::max(std::abs(x), std::abs(y)) < wide / 1000) fprintf(f, "%.1f;%.1f;%.2f;%d\n", x, y, s.age, int(s.line));
                }
            fclose(f);
        };
        region("start", unit(Planet::start), 2000e3), region("start-near", unit(Planet::start), 100e3);
        FILE* places = fopen((to + "/places.csv").c_str(), "w");
        for (int s = 0; s < W::states; ++s) {
            const Vec from = weather.example(W::State(s));
            fprintf(places, "%s;%.2f;%.2f\n", W::name(W::State(s)), std::asin(from[1]) * 180 / M_PI, std::atan2(from[0], from[2]) * 180 / M_PI);
            region(W::name(W::State(s)), from, s == W::Storm ? 1200e3 : 1500e3);
        }
        fclose(places);
        // A slice from the warm sector through each front and on into cold air.
        for (auto s : {W::WarmFront, W::ColdFront}) {
            const Vec from = weather.example(s);
            const auto side = columns(weather, {from, beside(from, 6e4, 0), beside(from, -6e4, 0), beside(from, 0, 6e4), beside(from, 0, -6e4)}, 30000);
            const double e = side[1].front - side[2].front, n = side[3].front - side[4].front, r = std::hypot(e, n) + 1e-9;
            std::vector<Vec> path;
            for (int i = 0; i < 1600; ++i) {
                const double x = (i + .5) * 1250 - (s == W::WarmFront ? 500e3 : 500e3) - side[0].front * 1000;
                path.push_back(beside(from, e / r * x, n / r * x));
            }
            write(to + "/slice-" + W::name(s) + ".bin", weather, path, 1250);
        }
    }
    printf(failures ? "%d checks failed\n" : "Kinds of clouds: all checks passed\n", failures);
    return failures != 0;
}
