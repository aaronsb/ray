// The Gaussians of high clouds: that near and far tiles hide the same share of
// the sky, that storms keep their places, and that any source of layers will
// do, not only our own weather.
#include "kinds_maps.h"
#include "land/high_clouds.h"
#include "scene/compose.h"
#include <algorithm>
#include <cstring>
#include <mutex>

using namespace maps;
using parametric::HighClouds;
using W = Weather;
using Tile = Planet::Tile;
static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok && ++failures < 20) printf("FAILED: %s\n", what);
}

// Optical depths straight down, on a grid over a part of the ground.
class View {
  public:
    View(const Vec& up, double half) : half(half), up(up), x(unit(cross(up, {0, 1, 0}))), z(cross(x, up)), depth(size_t(n) * n) {}
    void add(const Tile& t, const std::vector<HighClouds::Puff>& puffs) {
        const Vec o = t.origin();
        for (const auto& p : puffs) {
            const Vec at{o[0] + p.at[0], o[1] + p.at[1], o[2] + p.at[2]};
            const float* s = p.shape;
            const auto along = [&](const Vec& a, const Vec& b) {
                return a[0] * (s[0] * b[0] + s[1] * b[1] + s[2] * b[2]) + a[1] * (s[1] * b[0] + s[3] * b[1] + s[4] * b[2]) + a[2] * (s[2] * b[0] + s[4] * b[1] + s[5] * b[2]);
            };
            const double c = 2 * half / n, blur = c * c / 12, xx = along(x, x) + blur, xz = along(x, z), zz = along(z, z) + blur, det = xx * zz - xz * xz;
            // Down along the way to the center, as a cloud lies above its ground.
            const double r = dot(at, up), u = (dot(at, x) * Planet::radius / r + half) / c - .5, v = (dot(at, z) * Planet::radius / r + half) / c - .5;
            const double a = 4 * std::sqrt(xx) / c, b = 4 * std::sqrt(zz) / c, peak = p.area / (2 * M_PI * std::sqrt(det));
            for (int j = std::max(0, int(std::ceil(v - b))); j <= std::min(n - 1, int(v + b)); ++j)
                for (int i = std::max(0, int(std::ceil(u - a))); i <= std::min(n - 1, int(u + a)); ++i) {
                    const double e = (i - u) * c, f = (j - v) * c;
                    depth[size_t(j) * n + i] += peak * std::exp(-.5 * (zz * e * e - 2 * xz * e * f + xx * f * f) / det);
                }
        }
    }
    double hides() const {
        double sum = 0;
        for (double d : depth) sum += (1 - std::exp(-d)) / double(depth.size());
        return sum;
    }
    double half;

  private:
    static constexpr int n = 200;
    Vec up, x, z;
    std::vector<double> depth;
};

static double seen(const HighClouds& high, const Vec& up, double half, int level) {
    View view(up, half);
    std::vector<Tile> tiles;
    const double wide = half + 25e3, step = .4 * 128 * double(1 << level);
    const int m = int(2 * wide / step) + 2;
    for (int k = 0; k < m * m; ++k) {
        const Tile t = Planet::under(beside(up, ((k % m + .5) / m * 2 - 1) * wide, ((k / m + .5) / m * 2 - 1) * wide), level);
        if (std::find(tiles.begin(), tiles.end(), t) == tiles.end()) tiles.push_back(t);
    }
    for (const Tile& t : tiles) view.add(t, high.tile(t));
    return view.hides();
}

int main() {
    const Tile parent{0, HighClouds::finest + 1, 0, 0};
    const float split = HighClouds::splitRange(parent);
    check(HighClouds::parentShadow(parent, 0) == 0, "near streaks cast alone");
    check(HighClouds::parentShadow(parent, split) == 1, "the sheet owns the full depth at retirement");
    check(HighClouds::parentShadow(parent.child(0), split) == 0, "no extra depth at the next split");
    float previous = 0;
    for (int k = 0; k <= 1024; ++k) {
        const float w = HighClouds::parentShadow(parent, split * k / 1024);
        check(w >= previous && w - previous < .012f, "smooth transfer to a coarser cloud shadow");
        previous = w;
    }
    // ---- A source that is no weather: one veil, one field of rolls
    {
        const auto layers = [](W::Genus g, float cover, float depth) {
            return [=](const std::vector<Vec>& up, double, W::Column* out) {
                for (size_t k = 0; k < up.size(); ++k) {
                    out[k] = {};
                    out[k].layers[g < W::Altocumulus ? W::Upper : g < W::Stratocumulus ? W::Middle : W::Towers] = {g, cover, 6000, 7000, depth};
                }
            };
        };
        const auto wind = [](const Vec& up) { return unit(cross(up, {0, 1, 0})); };
        const Vec place = at(20, 40);
        for (W::Genus g : {W::Cirrus, W::Cirrocumulus, W::Cirrostratus, W::Altocumulus, W::Altostratus})
            for (float cover : {.2f, .5f, .9f}) {
                const HighClouds high({layers(g, cover, 2), wind, {}, 3});
                const double want = cover * (1 - std::exp(-2.)), near = seen(high, place, 30e3, 8), far = seen(high, place, 30e3, 9);
                printf("%-13s cover %.1f hides %.3f close by and %.3f far away, wanted %.3f\n", W::name(g), cover, near, far, want);
                check(std::abs(near - want) < .07 && std::abs(far - want) < .03, "a layer hides what its source says");
            }
        // Apply the same projected coverage bounds to a provider grid
        // carrying a thin ice layer and no lower clouds.
        using Grid = parametric::WeatherGrid;
        auto grid = std::make_shared<Grid>();
        grid->layered = true;
        grid->rows.resize(128*65);
        grid->center = {0,0,1};
        grid->east = {1,0,0};
        grid->north = {0,1,0};
        grid->detail.resize(97*97);
        for (auto& a : grid->rows) {
            a[3] = .4f;
            a[Grid::UpperBase] = 9000;
            a[Grid::UpperDepth] = 1200;
            a[Grid::UpperTau] = .5f;
            a[Grid::WindY] = 20;
        }
        W::Look look;
        look.grid = grid;
        const W sky(23, look);
        const HighClouds ice({[&](const std::vector<Vec>& up, double cell, W::Column* out) { sky.columns(up, cell, out); },
                              [&](const Vec& up) { return sky.along(up); }, {}, 23});
        const double target = .4 * (1 - std::exp(-.5));
        double resolved = 0;
        for (int level : {7, 8, 9, 10}) {
            const double projected = seen(ice, place, 30e3, level);
            printf("Provider ice level %d hides %.4f, expected %.4f\n", level, projected, target);
            check(std::abs(projected - target) < .012, "provider veil matches projected coverage");
            if (level == 8) resolved = projected;
            if (level == 9) check(std::abs(projected - resolved) < .006, "cirrus streaks and sheets agree");
        }
        // Keep layer altitude in metres. The same angular cell on a
        // smaller planet covers proportionately less physical area.
        const double radius = 3902524.;
        const HighClouds small({[&](const std::vector<Vec>& up, double cell, W::Column* out) { sky.columns(up, cell, out); },
                                [&](const Vec& up) { return sky.along(up); }, {}, 23, radius});
        const auto tile = Planet::under(place, 9);
        const auto origin = tile.origin(radius);
        const auto scaled = small.tile(tile);
        double area = 0, normal = 0;
        for (const auto& p : ice.tile(tile)) normal += p.area;
        for (const auto& p : scaled) {
            const Vec at{origin[0] + p.at[0], origin[1] + p.at[1], origin[2] + p.at[2]};
            const double height = std::sqrt(dot(at, at)) - radius;
            check(std::abs(height - 9600) < 1200, "ice stays above the local datum");
            area += p.area;
        }
        check(normal > 0 && std::abs(area / normal - std::pow(radius / Planet::radius, 2)) < .001,
              "sheet area scales with the local ground footprint");
        // A thin lower cloud with 18% fractional cover and optical
        // depth .0675 was breaking up into a rectangular patch of dots.
        const float projected = .18f * -std::expm1(-.0675f);
        for (auto& a : grid->rows) {
            a[0] = projected;
            a[1] = 1490;
            a[2] = 43;
            a[3] = 0;
            a[Grid::Tau] = .0675f;
            a[Grid::Center] = .62f;
        }
        grid->detail.assign(97*97, {projected,1490,43,.0675f,.62f,0,0});
        for (int level : {7, 8, 9, 10}) {
            const double thin = seen(ice, place, 30e3, level);
            printf("Thin layer level %d hides %.5f, expected %.5f\n", level, thin, projected);
            check(std::abs(thin - projected) < .001, "thin sheet preserves footprint");
            check(sky.deck(Planet::under(place, level)).empty(), "no duplicate deck");
        }
        check(sky.clouds(Planet::under(place, W::cloudLevel)).empty(), "no opaque banks in thin layer");
        const HighClouds none({layers(W::Cirrus, 0, 1), wind, {}, 3});
        check(none.tile(Planet::under(place, 8)).empty() && none.tile(Planet::under(place, 12)).empty(), "a clear sky costs nothing");
    }

    // A provider tower shares a tile at every level with its own position.
    // Lookup must never start the legacy front survey or add a second cell.
    {
        const Vec up = at(45, 179.99), east = unit(cross({0,1,0},up)), north = cross(up,east);
        auto field = std::make_shared<parametric::WeatherGrid>();
        field->layered = true;
        field->rows.resize(1);
        field->storms.push_back({up,up,north,east,1300,9600,.62f,0,.9f,false,0,1,.5f});
        W::Look look;
        look.grid = field;
        const W sky(7,look);
        const auto sample = [&](float opacity, const Tile& tile) {
            const HighClouds high({[&](const std::vector<Vec>& p,double c,W::Column* out){ sky.columns(p,c,out); },
                [&](const Vec& p){ return sky.along(p); },[&](const Tile& t){
                    auto cells = sky.storms(t);
                    for (auto& cell : cells) cell.opacity = opacity;
                    return cells;
                },7});
            return high.tile(tile);
        };
        for (int level : {7,10,12}) {
            const auto t = Planet::under(up,level);
            const auto cells = sky.storms(t);
            check(cells.size()==1 && cells.front().up==up && cells.front().opacity==.5f,"stable provider storm");
            check(sky.storms(Planet::under(at(-45,0),level)).empty(),"no inherited storms outside provider cell");
            const auto full = sample(1,t), half = sample(.5f,t);
            check(full.size()==half.size() && (level==12 ? full.size()==2 : full.size()>2),"storm LOD");
            for (size_t i=0; i<std::min(full.size(),half.size()); ++i)
                check(half[i].area==full[i].area*.5f && std::isfinite(half[i].area),"one opacity factor");
        }
    }
    // ---- Our own weather, near and far
    const W weather(1, {"fair", .6});
    const HighClouds high({[&](const std::vector<Vec>& up, double cell, W::Column* out) { weather.columns(up, cell, out, ~(1u << W::Lower)); },
                           [&](const Vec& up) { return weather.along(up); }, [&](const Tile& t) { return weather.storms(t); }, 1});
    {
        double mean[4]{}, off[4]{};
        int regions = 0;
        size_t puffs[4]{}, most = 0;
        for (int k = 0; k < 40; ++k) {
            const double y = 1 - (2 * k + 1.) / 40, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
            const Vec up{r * std::cos(a), y, r * std::sin(a)};
            double c[4];
            for (int l = 0; l < 4; ++l) {
                c[l] = seen(high, up, 60e3, 8 + l);
                const Tile t = Planet::under(up, 8 + l);
                const auto tile = high.tile(t);
                puffs[l] += tile.size() / 40, most = std::max(most, tile.size());
                const Vec o = t.origin();
                for (const auto& p : tile) {
                    const float* s = p.shape;
                    const double det = s[0] * (double(s[3]) * s[5] - double(s[4]) * s[4]) - s[1] * (double(s[1]) * s[5] - double(s[4]) * s[2]) + s[2] * (double(s[1]) * s[4] - double(s[3]) * s[2]);
                    const Vec at{o[0] + p.at[0], o[1] + p.at[1], o[2] + p.at[2]};
                    const double height = std::sqrt(dot(at, at)) - Planet::radius;
                    check(p.area > 0 && s[0] > 0 && s[3] > 0 && s[5] > 0 && det > 0, "puffs have a shape");
                    check(height > 200 && height < W::highest, "puffs lie in the weather");
                }
            }
            ++regions;
            for (int l = 0; l < 4; ++l) mean[l] += c[l], off[l] = std::max(off[l], std::abs(c[l] - c[1]));
        }
        printf("Regions 120 km wide, by level:");
        for (int l = 0; l < 4; ++l) printf("  %d hides %.3f, at most %.3f from level 9, %zu puffs a tile;", 8 + l, mean[l] / regions, off[l], puffs[l]);
        printf(" at most %zu\n", most);
        check(most <= HighClouds::mostPuffs, "a tile has a largest size");
        for (int l = 0; l < 4; ++l) check(std::abs(mean[l] - mean[1]) < .03 * regions && off[l] < .1, "near and far tiles hide the same");
    }

    // ---- The highest storms of a sky stay below the height that others count on
    for (const char* name : {"tropics", "fair"}) {
        const W sky(1, {name, .6});
        const HighClouds h({[&](const std::vector<Vec>& up, double cell, W::Column* out) { sky.columns(up, cell, out); }, [&](const Vec& up) { return sky.along(up); }, [&](const Tile& t) { return sky.storms(t); }, 1});
        std::vector<W::Thunderstorm> all;
        for (int face = 0; face < 6; ++face)
            for (const auto& s : sky.storms({face, 16, 0, 0})) all.push_back(s);
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.top > b.top; });
        double top = 0;
        for (size_t k = 0; k < std::min<size_t>(all.size(), 60); ++k)
            for (int level : {7, 8, 10}) {
                const Tile t = Planet::under(all[k].up, level);
                const Vec o = t.origin();
                for (const auto& p : h.tile(t)) {
                    const Vec at{o[0] + p.at[0], o[1] + p.at[1], o[2] + p.at[2]};
                    top = std::max(top, std::sqrt(dot(at, at)) - Planet::radius);
                }
            }
        printf("%-10s highest storm %.0f m, highest Gaussian %.0f m\n", name, all[0].top, top);
        check(top > 15000 && top < W::highest, "no cloud is higher than the engine expects");
    }

    // ---- Close by, four tiles share the sheets of the one around them
    for (const char* name : {"fair", "wisps", "warm-front"}) {
        const W sky(1, {name, .6});
        const HighClouds h({[&](const std::vector<Vec>& up, double cell, W::Column* out) { sky.columns(up, cell, out); }, [&](const Vec& up) { return sky.along(up); }, {}, 1});
        using Piece = std::array<double, 11>; // what it is, and where on the planet
        const auto pieces = [&](const Tile& t, std::vector<Piece>& to) {
            const Vec o = t.origin();
            for (const auto& p : h.tile(t)) to.push_back({p.area, p.shape[0], p.shape[1], p.shape[2], p.shape[3], p.shape[4], p.shape[5], double(p.substance), o[0] + p.at[0], o[1] + p.at[1], o[2] + p.at[2]});
        };
        size_t count = 0, lost = 0, moved = 0;
        // Around the start, and at an edge and at a corner of the cube.
        for (int k = 0; k < 24; ++k) {
            const Vec middle = k < 16 ? unit(Planet::start) : k < 20 ? unit(Vec{1, .2, 1}) : unit(Vec{1, 1, 1});
            const Tile t = Planet::under(beside(middle, (k % 4 - 1.5) * 34e3, (k / 4 % 4 - 1.5) * 34e3), 8);
            std::vector<Piece> whole, parts;
            pieces(t, whole);
            for (int i = 0; i < 4; ++i) pieces(t.child(i), parts);
            count += whole.size(), lost += whole.size() > parts.size() ? whole.size() - parts.size() : parts.size() - whole.size();
            std::sort(whole.begin(), whole.end()), std::sort(parts.begin(), parts.end());
            for (size_t i = 0; i < std::min(whole.size(), parts.size()); ++i)
                for (size_t c = 0; c < 11; ++c)
                    if (std::abs(whole[i][c] - parts[i][c]) > (c < 8 ? 0 : .02)) { ++moved; break; }
        }
        printf("%-10s %zu Gaussians in 24 tiles of 33 km, their quarters differ by %zu, and %zu lie elsewhere\n", name, count, lost, moved);
        check(count > 1000 && !lost && !moved, "four tiles close by hold what the one around them holds");
    }

    // ---- Storms stand where they stood, in tiles of any level
    {
        const W front(1, {"thunderstorm", .6});
        const HighClouds h({[&](const std::vector<Vec>& up, double cell, W::Column* out) { front.columns(up, cell, out); }, [&](const Vec& up) { return front.along(up); }, [&](const Tile& t) { return front.storms(t); }, 1});
        size_t near = 0, far = 0, same = 0;
        const Tile wide = Planet::under(Planet::start, 11);
        const auto all = front.storms(wide);
        far = all.size();
        for (int k = 0; k < 64; ++k)
            for (const auto& s : front.storms({wide.face, 8, wide.x * 8 + k % 8, wide.z * 8 + k / 8})) {
                ++near;
                for (const auto& o : all) same += o.up == s.up && o.age == s.age && o.top == s.top;
            }
        printf("%zu storms in a tile of 262 km, %zu in the 64 tiles below it, %zu the same\n", far, near, same);
        check(far > 5 && near == far && same == far, "storms do not depend on the level");

        // Storms are nearly never lonely, and those side by side differ in age.
        std::vector<W::Thunderstorm> many;
        for (int k = 0; k < 25; ++k) {
            const Tile t = Planet::under(beside(unit(Planet::start), (k % 5 - 2) * 2.6e5, (k / 5 - 2) * 2.6e5), 11);
            for (const auto& s : front.storms(t))
                if (std::none_of(many.begin(), many.end(), [&](const auto& o) { return o.up == s.up; })) many.push_back(s);
        }
        size_t lonely = 0;
        double young = 0, old = 0, youngs = 0, olds = 0, step = 0;
        for (const auto& s : many) {
            double nearest = 1e9, other = 0;
            for (const auto& o : many) {
                const double d = std::acos(std::min(1., dot(o.up, s.up))) * Planet::radius;
                if (o.up != s.up && d < nearest) nearest = d, other = std::abs(o.age - s.age);
            }
            lonely += nearest > 45e3, step += other;
            (s.age < .3 ? young : old) += s.top - s.base, (s.age < .3 ? youngs : olds) += 1;
            check(s.age >= 0 && s.age <= 1 && s.top > s.base + 1500, "a storm has an age and a height");
        }
        printf("%zu storms, %zu of them alone, neighbors %.2f apart in age; young ones %.1f km tall and older ones %.1f\n", many.size(), lonely, step / double(many.size()), young / youngs / 1000, old / olds / 1000);
        check(double(lonely) < .05 * double(many.size()), "storms stand in families");
        check(step > .08 * double(many.size()) && old / olds > 1.4 * young / youngs, "neighbors differ in age, and age gives the height");

        // The older and the higher, the more of it is ice. Below them lies a bank.
        double ice[2]{}, all2[2]{}, bank = 0;
        for (const auto& s : many) {
            const Tile t = Planet::under(s.up, 11);
            const Vec o = t.origin();
            for (const auto& p : h.tile(t)) {
                if (!p.heap) continue;
                const Vec at{o[0] + p.at[0], o[1] + p.at[1], o[2] + p.at[2]};
                const double r = std::sqrt(dot(at, at)), away = std::acos(std::min(1., dot(at, s.up) / r)) * Planet::radius;
                if (away > 9000) continue;
                const double height = (r - Planet::radius - s.base) / (s.top - s.base);
                if (height < .15) bank += 1. / double(many.size());
                if (height > .3) ice[s.age > .75] += p.substance == 1, all2[s.age > .75] += 1;
            }
            if (&s - many.data() > 40) break;
        }
        printf("Of the pieces above the bank %.0f %% are ice in storms before their end, and %.0f %% in fading ones\n", 100 * ice[0] / all2[0], 100 * ice[1] / all2[1]);
        check(ice[1] / all2[1] > 1.3 * ice[0] / all2[0], "clouds freeze as they age");
    }
    // ---- One storm alone in a clear sky: what age does to its anvil
    {
        const auto clear = [](const std::vector<Vec>& up, double, W::Column* out) { for (size_t k = 0; k < up.size(); ++k) out[k] = {}; };
        const Vec place = at(20, 40), east = unit(cross({0, 1, 0}, place)), north = cross(place, east);
        for (float age : {.1f, .6f, 1.f}) {
            const W::Thunderstorm storm{place, place, north, east, 1400, age < .3f ? 7000.f : 11400.f, age, 0, 1, false, 0};
            const HighClouds one({clear, [&](const Vec&) { return east; }, [&](const Tile&) { return std::vector<W::Thunderstorm>{storm}; }, 1});
            const Tile t = Planet::under(place, 8);
            const Vec o = t.origin();
            double lee = 0, luff = 0, across = 0, area = 0;
            for (const auto& p : one.tile(t)) {
                const Vec u{o[0] + p.at[0], o[1] + p.at[1], o[2] + p.at[2]};
                const double r = std::sqrt(dot(u, u)), height = (r - Planet::radius - storm.base) / (storm.top - storm.base);
                if (p.heap || height < .8) continue;
                const double x = dot(u, east), z = dot(u, north);
                check(p.substance == 1 && height < 1.1, "an anvil is of ice and lies at the top");
                lee = std::max(lee, x), luff = std::max(luff, -x), across = std::max(across, std::abs(z)), area += p.area / 1e6;
            }
            printf("A storm of age %.1f: its anvil reaches %.0f km downwind, %.0f against the wind and %.0f to the side, %.0f km2 of depth 1\n", age, lee / 1000, luff / 1000, across / 1000, area);
            if (age < .3f) check(area == 0, "a young storm has no anvil");
            else check(lee > 25e3 && lee < 110e3 && luff < 12e3 && across > 5e3 && area > 100, "an anvil spreads downwind");
        }
    }
    // ---- Five storms in one tile share its room, and hide as much as each alone
    {
        const auto clear = [](const std::vector<Vec>& up, double, W::Column* out) { for (size_t k = 0; k < up.size(); ++k) out[k] = {}; };
        const Tile t = Planet::under(at(20, 40), HighClouds::closest);
        const Vec middle = unit(t.origin()), east = unit(cross({0, 1, 0}, middle)), north = cross(middle, east);
        std::vector<W::Thunderstorm> five;
        for (int k = 0; k < 5; ++k) {
            const Vec up = beside(middle, (k % 2 * 2 - 1) * (k < 4) * 4000., (k / 2 * 2 - 1) * (k < 4) * 4000.);
            five.push_back({up, up, north, east, 1400, 9000, .28f, 0, 1, false, 0}); // too young for an anvil, which would hide all
        }
        const auto wind = [&](const Vec&) { return east; };
        View whole(middle, 9e3), alone(middle, 9e3);
        const auto shared = HighClouds({clear, wind, [&](const Tile&) { return five; }, 1}).tile(t);
        whole.add(t, shared);
        // How much skin the bubbles make: the squares of their widths. Seen from
        // above, the cores would hide it if they shrank.
        const auto skin = [](const std::vector<HighClouds::Puff>& puffs) {
            double sum = 0;
            for (const auto& p : puffs) sum += p.heap ? (p.shape[0] + p.shape[3] + p.shape[5]) / 3e6 : 0;
            return sum;
        };
        size_t each = 0;
        double skins = 0;
        for (const auto& s : five) {
            const auto own = HighClouds({clear, wind, [&](const Tile&) { return std::vector<W::Thunderstorm>{s}; }, 1}).tile(t);
            each += own.size(), skins += skin(own), alone.add(t, own);
        }
        printf("Five storms take %zu Gaussians alone and %zu in one tile, hide %.3f and %.3f, and have a skin of %.0f and %.0f km2\n", each, shared.size(), alone.hides(), whole.hides(), skins, skin(shared));
        check(each > HighClouds::mostPuffs && shared.size() <= HighClouds::mostPuffs, "a tile has a largest size");
        check(std::abs(alone.hides() - whole.hides()) < .02 && std::abs(skin(shared) / skins - 1) < .1, "thinned storms hide as much");
    }
    // ---- A bank close by, of many small pieces, hides as much as one far away
    {
        const auto clear = [](const std::vector<Vec>& up, double, W::Column* out) { for (size_t k = 0; k < up.size(); ++k) out[k] = {}; };
        double hides[4]{};
        for (int place = 0; place < 8; ++place) {
            const Vec here = at(20 + 3 * place, 40 + 11 * place), east = unit(cross({0, 1, 0}, here)), north = cross(here, east);
            const HighClouds h({clear, [&](const Vec&) { return east; }, [&](const Tile&) { return std::vector<W::Thunderstorm>{{here, beside(here, 0, 24e3), north, east, 1400, 9000, .28f, 0, 1, false, 0}}; }, 1});
            for (int l = 0; l < 4; ++l) {
                const Tile t = Planet::under(here, HighClouds::closest + l);
                View view(beside(here, 0, 12e3), 2500);
                view.add(t, h.tile(t));
                hides[l] += view.hides() / 8;
            }
        }
        printf("The middle of a bank hides %.3f, %.3f, %.3f and %.3f, from near to far\n", hides[0], hides[1], hides[2], hides[3]);
        check(hides[2] > .4 && std::abs(hides[1] - hides[2]) < .06 && std::abs(hides[0] - hides[1]) < .02, "a bank hides the same near and far");
    }
    // ---- The bank between a storm and its neighbor, alone and where room is short
    {
        const auto clear = [](const std::vector<Vec>& up, double, W::Column* out) { for (size_t k = 0; k < up.size(); ++k) out[k] = {}; };
        const Tile t = Planet::under(at(20, 40), HighClouds::closest);
        const Vec middle = unit(t.origin()), east = unit(cross({0, 1, 0}, middle)), north = cross(middle, east), o = t.origin();
        std::vector<W::Thunderstorm> five;
        for (int k = 0; k < 5; ++k) // small ones close together, each with its neighbor 40 km to the north
            five.push_back({beside(middle, (k - 2) * 1500., 0), beside(middle, (k - 2) * 1500., 40e3), north, east, 1400, 4400, .28f, 0, 1, false, 0});
        const auto wind = [&](const Vec&) { return east; };
        const Vec there = beside(middle, 0, 20e3);
        View whole(there, 6e3), alone(there, 6e3);
        const auto far = [&](const std::vector<HighClouds::Puff>& puffs) { // away from the towers there is only bank
            return size_t(std::count_if(puffs.begin(), puffs.end(), [&](const auto& p) { return dot({o[0] + p.at[0], o[1] + p.at[1], o[2] + p.at[2]}, north) > 12e3; }));
        };
        const auto shared = HighClouds({clear, wind, [&](const Tile&) { return five; }, 1}).tile(t);
        whole.add(t, shared);
        size_t each = 0;
        for (const auto& s : five) {
            const auto own = HighClouds({clear, wind, [&](const Tile&) { return std::vector<W::Thunderstorm>{s}; }, 1}).tile(t);
            each += far(own), alone.add(t, own);
        }
        printf("Five banks have %zu Gaussians alone and %zu in one tile of %zu, and hide %.3f and %.3f\n", each, far(shared), shared.size(), alone.hides(), whole.hides());
        check(each > 100000 && shared.size() <= HighClouds::mostPuffs, "a tile has a largest size with its banks as well");
        check(far(shared) > 15000 && far(shared) < HighClouds::mostPuffs / 3, "a bank takes its share of the room");
        check(alone.hides() > .5 && whole.hides() > .8 * alone.hides(), "a bank with less room still hides");
    }
    // ---- Composing things of parts
    {
        using namespace parametric::compose;
        const Map ball{Vec{3, .5, 0}, Vec{.4, 2, .3}, Vec{0, -.6, 1}}, back = chain(ball, inverse(ball));
        double off = 0;
        for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) off += std::abs(back[size_t(c)][size_t(r)] - (c == r));
        Outline one(.1), two(.1);
        one.add({1, 0, 0}, ball), two.add({1, 0, 0}, ball), two.add({4, 0, 0}, ball);
        Vec edge = times(ball, unit(Vec{1, 2, -1}));
        edge[0] += 1;
        check(off < 1e-9 && std::abs(one.to(0, edge)) < 1e-9, "the surface of a part is where its map puts the ball");
        // From the middle, the least way out over many ways.
        double thin = 1e9;
        for (int k = 0; k < 20000; ++k) {
            const double y = 1 - (2 * k + 1.) / 20000, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
            const Vec e = times(ball, {r * std::cos(a), y, r * std::sin(a)});
            thin = std::min(thin, std::sqrt(dot(e, e)));
        }
        check(std::abs(one.to(0, {1, 0, 0}) + thin) < 1e-3 * thin && one.at({1, 0, 0}).joined < -.9 * thin, "the middle of a part lies deep inside");
        check(two.at({2.5, 0, 0}).joined <= two.at({2.5, 0, 0}).nearest, "parts grow together where they meet");
        // Bubbles lie on the surface of the whole, none inside, and each small one
        // sits on a larger one.
        struct { uint64_t state; double uniform() { state = state * 6364136223846793005u + 1442695040888963407u; return double(state >> 40) / double(1 << 24); } } random{7};
        const std::vector<Vec> middles{{1, 0, 0}, {4, 0, 0}};
        const auto bubbles = cover(two, middles, {ball, ball}, .4, 1, 3, random);
        double deepest = 0, highest = 0, most = 0;
        size_t many[3]{};
        for (size_t k = 0; k < bubbles.size(); ++k) {
            const auto& b = bubbles[k];
            ++many[b.level];
            deepest = std::min(deepest, two.at(b.at).joined + .8 * b.reach), highest = std::max(highest, two.at(b.at).joined);
            if (!b.level) continue;
            double nearest = 1e9;
            for (const auto& o : bubbles)
                if (o.level == b.level - 1) nearest = std::min(nearest, std::sqrt(std::pow(o.at[0] - b.at[0], 2) + std::pow(o.at[1] - b.at[1], 2) + std::pow(o.at[2] - b.at[2], 2)) / o.reach);
            most = std::max(most, nearest);
        }
        printf("%zu bubbles on two parts, with %zu and %zu on them, at %.2f to %.2f from the surface\n", many[0], many[1], many[2], deepest, highest);
        check(many[0] > 40 && many[1] > 3 * many[0] && many[2] > 3 * many[1], "bubbles have bubbles on them");
        check(deepest > -.3 && highest < 1, "bubbles lie at the surface");
        check(most < 1, "none hangs free");
    }
    {
        const Tile t = Planet::under(Planet::start, 8);
        const auto a = high.tile(t), b = high.tile(t);
        check(a.size() == b.size() && !std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])), "a tile is always the same");
    }
    printf(failures ? "%d checks failed\n" : "High clouds: all checks passed\n", failures);
    return failures != 0;
}
