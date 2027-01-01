// The clouds of a planet: that all who ask get the same, that near and far
// show the same clouds, and that the sky has the character it should.
#include "land/weather.h"
#include "land/high_clouds.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>

using parametric::Planet;
using parametric::Weather;
using Tile = Planet::Tile;
using Vec = Planet::Vec;
static std::atomic<int> failures{0};
static void check(bool ok, const char* what) {
    if (!ok && ++failures < 20) printf("FAILED: %s\n", what);
}
template <class T> static bool same(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && (a.empty() || !std::memcmp(a.data(), b.data(), a.size() * sizeof(T)));
}
static double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static Vec times(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
static Vec plus(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
static Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
static Vec unit(const Vec& a) { return times(a, 1 / std::sqrt(dot(a, a))); }
static Vec wide(const float* a) { return {a[0], a[1], a[2]}; }

static void parallel(size_t count, const std::function<void(size_t)>& work) {
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int k = 0; k < 12; ++k)
        pool.emplace_back([&] { for (size_t i; (i = next++) < count;) work(i); });
    for (auto& t : pool) t.join();
}

// Places spread evenly over the ball, on a spiral.
static Vec spread(int k, int count) {
    const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), a = k * M_PI * (3 - std::sqrt(5.));
    return {r * std::cos(a), y, r * std::sin(a)};
}

// The sky over a tile as a camera far above sees it: optical depths on a grid
// of its own, from all Gaussians that reach it.
class Sky {
  public:
    // A square around a place, of half as many meters.
    Sky(const Vec& middle, double half, int n) : half(half), n(n), up(unit(middle)), depth(size_t(n) * n) {
        x = unit(cross(up, std::abs(up[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), z = cross(up, x);
    }
    // Inside a tile, whatever its shape.
    Sky(const Tile& tile, int n) : Sky(tile.origin(), .4 * tile.size(), n) {}
    void add(const Vec& at, const float* shape, double area) {
        const auto along = [&](const Vec& a, const Vec& b) {
            return a[0] * (shape[0] * b[0] + shape[1] * b[1] + shape[2] * b[2]) + a[1] * (shape[1] * b[0] + shape[3] * b[1] + shape[4] * b[2]) +
                   a[2] * (shape[2] * b[0] + shape[4] * b[1] + shape[5] * b[2]);
        };
        const double c = 2 * half / n, xx = along(x, x), xz = along(x, z), zz = along(z, z), det = xx * zz - xz * xz;
        const double u = (dot(at, x) + half) / c - .5, v = (dot(at, z) + half) / c - .5, a = 4 * std::sqrt(xx) / c, b = 4 * std::sqrt(zz) / c;
        const double peak = area / (2 * M_PI * std::sqrt(det));
        for (int j = std::max(0, int(std::ceil(v - b))); j <= std::min(n - 1, int(std::floor(v + b))); ++j)
            for (int i = std::max(0, int(std::ceil(u - a))); i <= std::min(n - 1, int(std::floor(u + a))); ++i) {
                const double s = (i - u) * c, t = (j - v) * c;
                depth[size_t(j) * n + i] += peak * std::exp(-.5 * (zz * s * s - 2 * xz * s * t + xx * t * t) / det);
            }
    }
    double cover() const {
        double sum = 0;
        for (double d : depth) sum += 1 - std::exp(-d);
        return sum / double(depth.size());
    }
    // The same for parts of it, k x k.
    std::vector<double> parts(int k) const {
        std::vector<double> out(size_t(k) * k);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) out[size_t(j * k / n) * k + i * k / n] += (1 - std::exp(-depth[size_t(j) * n + i])) * k * k / (double(n) * n);
        return out;
    }
    // Directions from the center of the ball to places on a grid of m x m.
    std::vector<Vec> places(int m) const {
        std::vector<Vec> out;
        for (int k = 0; k < m * m; ++k)
            out.push_back(unit(plus(times(up, Planet::radius), plus(times(x, ((k % m + .5) / m * 2 - 1) * half), times(z, ((k / m + .5) / m * 2 - 1) * half)))));
        return out;
    }
    double half;

  private:
    int n;
    Vec up, x, z;
    std::vector<double> depth;
};

// A checksum that forgives the last digits, in which math libraries differ.
struct Sum {
    double sum = 0, size = 0;
    size_t count = 0;
    void add(double v) {
        const double w = 1 + double(count++ * 7919 % 1000) / 1000;
        sum += w * v, size += w * std::abs(v);
    }
    void is(const char* what, size_t many, double want) const {
        printf("  %-12s %zu numbers, sum %.9g\n", what, count, sum);
        check(count == many && std::abs(sum - want) < 1e-6 * size, "the sky without a name stays as it was");
    }
};
static void unchanged() {
    printf("The sky of seed 1 without a name:\n");
    const Weather weather(1);
    std::vector<Vec> up;
    for (int k = 0; k < 400; ++k) up.push_back(spread(k, 400));
    Sum covers, clouds, models, decks;
    for (double cell : {500., 8000., 60000.}) {
        std::vector<float> cover(up.size()), thick(up.size());
        weather.covers(up, cell, cover.data(), thick.data());
        for (size_t k = 0; k < up.size(); ++k) covers.add(cover[k]), covers.add(thick[k] / 1000);
    }
    for (const Vec& u : up)
        for (const auto& c : weather.clouds(Planet::under(u, Weather::cloudLevel))) {
            for (float v : c.at) clouds.add(v / 1000);
            clouds.add(c.scale), clouds.add(double(c.model));
        }
    const auto puff = [](Sum& to, const Weather::Puff& p, double unit) {
        for (float v : p.at) to.add(v / unit);
        for (float v : p.shape) to.add(v / unit / unit);
        to.add(p.area / unit / unit);
    };
    for (const auto& m : Weather::models())
        for (const auto& p : m.puffs) puff(models, p, m.wide);
    for (size_t k = 0; k < up.size(); k += 9) {
        const Tile t = Planet::under(up[k], Weather::firstDeck + int(k) % 6);
        for (const auto& p : weather.deck(t)) puff(decks, p, t.size());
    }
    // The first three as before ADR-025, and the decks since then.
    covers.is("covers", 2400, 2770.17386), clouds.is("clouds", 81665, 296667.076), models.is("models", 1404460, 83372.7193), decks.is("decks", 1439920, -81.7961757);
}

// Tiles of a level that have something to show over the sky.
static std::vector<Tile> tilesOver(const Sky& sky, int level) {
    std::vector<Tile> out;
    Sky wider = sky;
    wider.half += level < 7 ? 4500 : 5. * double(1 << level);
    // Close enough together that none falls between.
    const int m = int(2 * wider.half / (.3 * 128 * double(1 << level))) + 2;
    for (const Vec& p : wider.places(m)) {
        const Tile t = Planet::under(p, level);
        if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    }
    return out;
}
static Sky seen(const Weather& weather, Sky sky, int level) {
    for (const Tile& t : tilesOver(sky, level)) {
        const Vec origin = t.origin();
        if (level >= Weather::firstDeck) {
            for (const auto& p : weather.deck(t)) sky.add(plus(origin, wide(p.at)), p.shape, p.area);
            continue;
        }
        for (const auto& c : weather.clouds(t)) {
            const auto axes = Planet::axes(t.face, c);
            const Vec at = plus(origin, wide(c.at.data())), a[3] = {wide(axes[0].data()), wide(axes[1].data()), wide(axes[2].data())};
            for (const auto& p : Weather::models()[c.model].puffs) {
                Vec place = at;
                for (int i = 0; i < 3; ++i) place = plus(place, times(a[i], p.at[i] * c.scale));
                float shape[6];
                for (int i = 0, k = 0; i < 3; ++i)
                    for (int j = i; j < 3; ++j, ++k) {
                        double sum = 0;
                        for (int u = 0, q = 0; u < 3; ++u)
                            for (int v = u; v < 3; ++v, ++q) sum += p.shape[q] * (a[u][i] * a[v][j] + (u == v ? 0 : a[v][i] * a[u][j]));
                        shape[k] = float(sum * c.scale * c.scale);
                    }
                sky.add(place, shape, p.area * c.scale * c.scale);
            }
        }
    }
    return sky;
}

static void providerGrid() {
    parametric::WeatherGrid grid{};
    grid.center = {0,0,1};
    grid.east = {1,0,0};
    grid.north = {0,1,0};
    grid.rows.resize(128*65);
    grid.layered = true;
    grid.detail.resize(97*97);
    grid.rows.back()[13] = 28;
    check(!grid.hasClouds(), "waves without clouds");
    grid.detail.back()[0] = .3f;
    check(grid.hasClouds(), "inset alone can carry clouds");
    grid.detail.back()[0] = 0;
    grid.rows.back()[3] = .2f;
    check(!grid.hasClouds(), "transparent veil");
    grid.rows.back()[parametric::WeatherGrid::UpperTau] = .5f;
    check(grid.hasClouds(), "distant veil alone");
    grid.rows.back() = {};
    grid.layered = false;
    grid.rows.front()[0] = .2f;
    check(grid.hasClouds(), "archived lower layer");
    for (auto& row : grid.rows) {
        row[0] = .2f;
        row[1] = 1000;
        row[2] = 500;
        row[14] = 3;
        row[15] = .75f;
    }
    grid.detail.assign(97*97, {.6f,1200,200});
    const auto sample = [&](double cell) {
        return grid.at(unit({cell*M_PI/4096,0,1}));
    };
    const auto center = sample(0);
    check(center[0] == .6f && center[2] == 200, "inset at anchor");
    // Inset index 40, halfway through the radial blend.
    for (int sign : {-1, 1}) {
        const auto edge = sample(sign*(40 + 24*24/4));
        check(std::abs(edge[0] - .4f) < 1e-5 && std::abs(edge[1] - 1150) < .001,
              "inset blends height weighted by cover");
        check(std::abs(edge[14] - 4) < 1e-5, "swell energy per wet area");
    }
    check(std::abs(sample(305)[0] - .2f) < 1e-5, "global cover outside inset");
    grid.rows[32*128+127][0] = .4f;
    grid.rows[32*128][0] = .8f;
    const double a = -M_PI/128;
    check(std::abs(grid.at({std::sin(a),0,std::cos(a)})[0] - .6f) < 1e-5, "wrapped longitude");
    const Vec coast{std::sin(a),0,std::cos(a)};
    check(grid.iceFraction(coast)==0, "legacy liquid is open");
    grid.seaIce.resize(grid.rows.size());
    grid.rows[32*128+127][15] = 0;
    grid.seaIce[32*128] = .75f;
    check(grid.iceFraction(coast)==1, "dry coast cannot dilute ice");
    grid.rows[32*128+127][15] = .75f;
    check(std::abs(grid.iceFraction(coast)-.5f)<1e-5, "ice and open water straddle longitude zero");
    grid.rows[32*128][15] = grid.rows[32*128+127][15] = 0;
    grid.seaIce[32*128] = 0;
    check(grid.iceFraction(coast)==0, "no ice on dry ground");
}

// A provider can supply a transported upper sheet even over clear ground.
static void providerLayers() {
    using Grid = parametric::WeatherGrid;
    auto g = std::make_shared<Grid>();
    g->center = {0,0,1};
    g->east = {1,0,0};
    g->north = {0,1,0};
    g->layered = true;
    g->rows.resize(128*65);
    g->detail.resize(97*97);
    for (auto& a : g->rows) {
        a[3]=.4f;
        a[Grid::UpperBase]=9000;
        a[Grid::UpperDepth]=1200;
        a[Grid::UpperTau]=.5f;
        a[Grid::WindY]=20;
    }
    Weather::Look look;
    look.grid=g;
    Weather weather(23,look);
    const Vec up{0,0,1};
    Weather::Column column{};
    weather.columns({up},500,&column);
    const auto& sheet=column.layers[Weather::Upper];
    check(sheet.cover==.4f && sheet.top==10200 && sheet.depth==.5f && sheet.substance==1, "provider ice layer");
    check(weather.along(up)[1]>.999, "provider wind at height");
    check(weather.cover(up,500)==0, "upper sheet cannot create lower heaps");
    weather.columns({up},500,&column,1u<<Weather::Lower);
    check(sheet.cover==0, "upper sheet respects request mask");
    parametric::HighClouds high({[&](const std::vector<Vec>& points, double cell, Weather::Column* c) {
        weather.columns(points,cell,c);
    }, [&](const Vec& p) {return weather.along(p);}, {}, 23});
    for (int level : {7,8,9,12}) {
        const auto tile=Planet::under(up,level);
        const auto puffs=high.tile(tile);
        check(!puffs.empty(), "provider upper sheet survives LOD");
        for (const auto& puff : puffs)
            check(puff.substance==1 && puff.area>0 && std::isfinite(puff.area), "ice optics on every puff");
    }
    // A mixed bank and sheet must preserve the original transmission.
    for (float tau : {.1f, .35f, .7f, 1.f, 1.5f, 3.f}) {
        const float c = .4f * -std::expm1(-tau);
        g->detail.assign(97*97,{c,900,150,tau,.5f,0,0});
        weather.columns({up},500,&column,1u<<Weather::Lower);
        const auto& low = column.layers[Weather::Lower];
        const double f = std::clamp((tau-.35)/1.15,0.,1.);
        const double bank = c * f*f*(3-2*f);
        check(std::abs((1-bank)*std::exp(-low.depth) - (1-c)) < 1e-6, "bank and sheet share one optical budget");
        check(std::abs(weather.cover(up,500)-c)<1e-6, "probe still reports the total coverage");
        if (tau < 1.5f) check(low.genus==Weather::Stratus && std::abs(low.base-900)<.001 && std::abs(low.top-1050)<.001 && low.substance==0,
                               "thin layer follows the lower provider");
        weather.columns({up},500,&column,1u<<Weather::Upper);
        check(column.layers[Weather::Lower].cover==0, "lower sheet respects request mask");
    }
    // Equal total cover and depth. Change only the vertical moments.
    for (auto& row : g->rows) {
        row[0]=.4f; row[1]=900; row[2]=1200;
        row[Grid::Center]=.5f;
    }
    g->detail.assign(97*97,{.4f,900,1200,3,.3f,0,0});
    const Tile tile=Planet::under(up,Weather::cloudLevel);
    const auto low=weather.clouds(tile);
    g->detail.assign(97*97,{.4f,900,1200,3,.8f,1,0});
    const auto raised=weather.clouds(tile);
    check(!low.empty() && low.size()==raised.size() && !same(low,raised),"vertical moments change cloud geometry");
}

// Same projected coverage, two very different physical depths.
static void cloudShapes() {
    const auto field = [](float cover, float depth) {
        auto g = std::make_shared<parametric::WeatherGrid>();
        g->center = {0,0,1};
        g->east = {1,0,0};
        g->north = {0,1,0};
        g->rows.assign(128*65, {cover, 900, depth, 0, 20});
        g->detail.assign(97*97, {cover, 900, depth});
        Weather::Look look;
        look.grid = g;
        return Weather(1, look);
    };
    const Weather shallow = field(.32f, 228), tall = field(.32f, 1400);
    const auto& models = shallow.cloudModels();
    for (const auto& m : models) {
        // A needle at the very top can pass the mean height check.
        check(m.tall < 1.4*std::sqrt(m.hidden), "column tops spread across their footprint");
    }
    double weight[2]{}, height[2]{};
    double smallest = 1e12, largest = 0;
    size_t count = 0;
    for (int i = 0; i < 12; ++i) {
        const Tile tile{4, Weather::cloudLevel, 510+i%4, 510+i/4};
        const auto a = shallow.clouds(tile), b = tall.clouds(tile);
        check(a.size() == b.size() && a.size() <= Weather::mostClouds, "depth keeps slot budget");
        check(same(a, shallow.clouds(tile)), "cloud scale and position repeat");
        for (int k : {0,1}) {
            for (const auto& c : k ? b : a) {
                const auto& model = models.at(c.model);
                const double area = model.hidden * c.scale * c.scale;
                weight[k] += area;
                height[k] += area * model.mean * c.scale;
                if (!k) {
                    ++count;
                    smallest = std::min(smallest, area);
                    largest = std::max(largest, area);
                }
            }
        }
    }
    check(count > 150 && largest > 10*smallest, "a bank contains large clouds and small clouds");
    check(std::abs(weight[1] - weight[0]) < 1e-5*weight[0], "depth preserves optical area");
    check(height[0] < 350*weight[0] && height[1] > 750*weight[1], "broken layers stay shallow");
    const Tile tile{4, Weather::firstDeck, 255, 255};
    const auto deck = shallow.deck(tile);
    check(!deck.empty() && same(deck, field(.32f, 228).deck(tile)), "repeat after reconstruction");
    check(field(0, 0).deck(tile).empty(), "a clear column stays clear");
}

int main() {
    providerGrid();
    providerLayers();
    cloudShapes();
    unchanged();
    const auto begin = std::chrono::steady_clock::now();
    const auto& models = Weather::models();
    const auto after = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count(); };
    const double grown = after();
    const Weather weather(1);
    printf("%zu models in %.0f ms, the weather in %.0f ms\n", models.size(), grown, after() - grown);
    size_t least = 1 << 30, most = 0;
    for (const auto& m : models) {
        printf("  %5zu puffs, reach %5.0f m, top %5.0f m, mean %5.0f m, hides %6.2f km2%s\n", m.puffs.size(), m.wide, m.tall, m.mean, m.hidden / 1e6, m.flat ? ", flat" : "");
        least = std::min(least, m.puffs.size()), most = std::max(most, m.puffs.size());
        for (const auto& p : m.puffs) {
            const float* s = p.shape;
            const double det = s[0] * (double(s[3]) * s[5] - double(s[4]) * s[4]) - s[1] * (double(s[1]) * s[5] - double(s[4]) * s[2]) + s[2] * (double(s[1]) * s[4] - double(s[3]) * s[2]);
            check(p.area > 0 && s[0] > 0 && s[3] > 0 && s[5] > 0 && det > 0, "puffs have a shape");
            check(p.at[1] > 0, "puffs lie above the base");
        }
    }
    check(models.size() == 24 && least >= 1500 && most <= 9000, "models have 1,500 to 9,000 puffs");

    // Threads get the same as one that asks alone, and so does another Weather.
    const Weather other(1), third(2);
    constexpr int some = 60;
    std::vector<std::vector<Weather::Puff>> decks(some);
    std::vector<std::vector<Weather::Cloud>> clouds(some);
    const auto tileOf = [&](int k) { return Planet::under(spread(k, some), 7 + k % 10); };
    parallel(some, [&](size_t k) { decks[k] = weather.deck(tileOf(int(k))), clouds[k] = weather.clouds(Planet::under(spread(int(k), some), 6)); });
    size_t unlike = 0;
    for (int k = 0; k < some; ++k) {
        const Tile six = Planet::under(spread(k, some), 6);
        check(same(decks[k], other.deck(tileOf(k))) && same(clouds[k], other.clouds(six)), "a seed always gives the same clouds");
        check(weather.cover(spread(k, some), 700) == other.cover(spread(k, some), 700), "a seed always gives the same cover");
        unlike += !same(clouds[k], third.clouds(six));
    }
    check(unlike > some / 3, "another seed gives other clouds");
    std::vector<Vec> many;
    for (int k = 0; k < 3000; ++k) many.push_back(k % 3 ? spread(k, 3000) : unit(plus(Planet::start, times(spread(k, 3000), 1.2e6))));
    std::vector<float> together(many.size());
    weather.covers(many, 700, together.data());
    for (size_t k = 0; k < many.size(); ++k) check(std::abs(weather.cover(many[k], 700) - together[k]) < 1e-6, "a place has the same cover in any company");

    // Counts, places and bases of single clouds.
    {
        std::atomic<int> tiles{0}, all{0}, fullest{0}, low{1 << 20}, high{0}, checked{0}, sunk{0};
        parallel(400, [&](size_t k) {
            const Tile t = Planet::under(spread(int(k), 400), 6);
            const auto list = weather.clouds(t);
            const Vec origin = t.origin();
            ++tiles, all += int(list.size());
            for (int f = fullest; f < int(list.size()) && !fullest.compare_exchange_weak(f, int(list.size()));) {}
            check(list.size() <= Weather::mostClouds, "a tile holds no more clouds than it says");
            for (const auto& c : list) {
                const Vec at = plus(origin, wide(c.at.data()));
                const double base = std::sqrt(dot(at, at)) - Planet::radius, ground = Planet(1).height(at, 128);
                check(base > ground + 40 && base > 1150 && base < 7000, "bases lie above the ground");
                check(dot(unit(at), wide(c.up.data())) > 1 - 1e-6 && c.model < models.size() && c.scale > .3 && c.scale < 1.6, "clouds stand upright, about as large as their model");
                check(Planet::under(at, 6) == t, "clouds belong to their tile");
                for (int l = low; l > int(base) && !low.compare_exchange_weak(l, int(base));) {}
                for (int h = high; h < int(base) && !high.compare_exchange_weak(h, int(base));) {}
            }
            // Those of the fields too, half a slab below their middle. A peak may
            // rise between the places where a very wide tile asks for the ground.
            const Tile wideTile = Planet::under(spread(int(k), 400), 7 + int(k) % 10);
            const auto deck = weather.deck(wideTile);
            const Vec from = wideTile.origin(), up = unit(from);
            check(deck.size() <= size_t(Planet::cells) * Planet::cells, "a deck has a Gaussian for a cell at most");
            for (size_t i = 0; i < deck.size(); i += 97) {
                const auto& p = deck[i];
                const Vec at = plus(from, wide(p.at)), n = unit(at);
                const float* s = p.shape;
                const double tall = std::sqrt(n[0] * (s[0] * n[0] + s[1] * n[1] + s[2] * n[2]) + n[1] * (s[1] * n[0] + s[3] * n[1] + s[4] * n[2]) + n[2] * (s[2] * n[0] + s[4] * n[1] + s[5] * n[2])) / .29;
                const double base = std::sqrt(dot(at, at)) - Planet::radius - tall / 2;
                check(tall > 50 && tall < 3500 && p.area > 0, "fields are as thick as clouds");
                const bool above = base > Planet(1).height(at, wideTile.cell());
                check(base > 1100 && base < 7000 && (above || wideTile.level > 12), "fields lie above the ground");
                ++checked, sunk += !above;
                check(dot(n, up) > .5, "fields lie on their tile");
            }
        });
        printf("%.1f clouds on a tile, at most %d, bases from %d to %d m\n", double(all) / tiles, fullest.load(), low.load(), high.load());
        printf("%d of %d places in fields lie below the ground\n", sunk.load(), checked.load());
        check(sunk < .002 * checked, "nearly all fields lie above the ground");
    }

    // Near and far show the same clouds: means over regions, of what a camera
    // sees and not of what the numbers say.
    const auto compare = [&](const char* name, int regions, int size, std::vector<int> levels, int n, double limit, double worst) {
        std::vector<std::vector<double>> found(regions, std::vector<double>(levels.size()));
        std::vector<std::vector<double>> parts(regions);
        std::vector<double> alike(levels.size());
        std::mutex lock;
        parallel(regions, [&](size_t k) {
            std::vector<std::vector<double>> fine;
            for (size_t l = 0; l < levels.size(); ++l) {
                const Sky sky = seen(weather, Sky(Planet::under(spread(int(k), regions), size), n), levels[l]);
                found[k][l] = sky.cover(), fine.push_back(sky.parts(8));
            }
            std::lock_guard hold(lock);
            for (size_t l = 0; l < levels.size(); ++l)
                for (int i = 0; i < 64; ++i) alike[l] += std::pow(fine[l][i] - fine[0][i], 2) / (64. * regions);
        });
        printf("%s\n", name);
        for (size_t l = 0; l < levels.size(); ++l) {
            double mean = 0, off = 0, most = 0;
            for (const auto& f : found) mean += f[l] / regions, off += std::pow(f[l] - f[0], 2) / regions, most = std::max(most, std::abs(f[l] - f[0]));
            printf("  level %2d: cover %.3f, regions differ by %.3f and at most %.3f, their 64 parts by %.3f\n", levels[l], mean, std::sqrt(off), most, std::sqrt(alike[l]));
            double first = 0;
            for (const auto& f : found) first += f[0] / regions;
            check(std::abs(mean - first) < limit && most < worst, "levels cover the same share of the sky");
        }
    };
    compare("Regions 26 km wide, against single clouds:", 120, 8, {6, 7, 8, 9}, 200, .02, .06);
    compare("Regions 105 km wide, against the last level that shows single clouds:", 120, 10, {9, 8, 10, 11}, 160, .02, .06);
    compare("Regions 840 km wide, against level 10:", 60, 13, {10, 11, 12, 13, 14, 15}, 256, .02, .05);

    // The same in small skies around edges and corners of the cube, and around
    // other places. A gap or a double row would change what they cover.
    {
        std::mutex lock;
        double off[2][2]{}, sum[2][2]{};
        constexpr int skies = 2800;
        parallel(skies, [&](size_t k) {
            const int level = 6 + int(k) % 7, inside = k / 7 % 2;
            Vec p = {1, 1, k % 5 < 2 ? 1 : std::fmod(double(k) * .618034, 2) - 1};
            if (inside) p = spread(int(k), skies);
            for (int a = 0; a < 3; ++a) if (k / 14 >> a & 1) p[a] = -p[a];
            std::rotate(p.begin(), p.begin() + k % 3, p.end());
            const Sky sky(p, level == 6 ? 1000 : (level < 10 ? 3. : 12.) * double(1 << level), 96);
            // Decks show single clouds up to level 9, and then the field.
            const double a = seen(weather, sky, level).cover();
            double b = 0;
            if (level < 10) b = seen(weather, sky, level == 6 ? 7 : 6).cover();
            else {
                std::vector<float> c(48 * 48);
                weather.covers(sky.places(48), 128 * double(1 << level) / 64, c.data());
                for (float x : c) b += x / double(c.size());
            }
            std::lock_guard hold(lock);
            off[level > 9][inside] += (a - b) * (a - b), sum[level > 9][inside] += 1;
        });
        for (int i = 0; i < 2; ++i) {
            const double edge = std::sqrt(off[i][0] / sum[i][0]), inner = std::sqrt(off[i][1] / sum[i][1]);
            printf("Levels %s: small skies differ by %.4f at edges and corners of the cube, %.4f elsewhere\n", i ? "10 to 12" : " 6 to 9 ", edge, inner);
            check(edge < 1.15 * inner, "clouds go on across the edges of the cube");
        }
    }
    // Steps of the field across an edge are like those beside it.
    {
        double steps[2]{};
        for (int k = 0; k < 6000; ++k) {
            const double t = std::fmod(k * .618034, 2) - 1, d = k % 2 ? 30 / Planet::radius : 3000 / Planet::radius;
            for (int side = 0; side < 2; ++side) {
                Vec a{1, 1 + side * .06, t}, b = a;
                a[0] += d, b[1] += d;
                for (Vec* p : {&a, &b}) {
                    if (k >> 1 & 1) (*p)[0] = -(*p)[0];
                    if (k >> 2 & 1) (*p)[1] = -(*p)[1];
                    std::rotate(p->begin(), p->begin() + k % 3, p->end());
                }
                std::vector<float> c(2);
                weather.covers({unit(a), unit(b)}, 100, c.data());
                steps[side] += std::pow((c[0] - c[1]) / (k % 2 ? .01 : 1), 2);
            }
        }
        printf("Steps of the cover across edges are %.2f times those beside them\n", std::sqrt(steps[0] / steps[1]));
        check(steps[0] < 1.3 * steps[1], "the field goes on across the edges of the cube");
    }

    // The character of the sky.
    {
        constexpr int places = 40000;
        for (double cell : {500., 4000., 32000., 256000.}) {
            double bands[9]{}, count[9]{}, mean = 0;
            const int n = cell > 1e5 ? 4000 : places;
            for (int k = 0; k < n; ++k) {
                const Vec p = spread(k, n);
                const double c = weather.cover(p, cell);
                const int b = std::min(8, int((std::asin(p[1]) / M_PI + .5) * 9));
                bands[b] += c, ++count[b], mean += c / n;
                check(c >= 0 && c <= 1, "a cover is a share");
            }
            printf("Cells of %6.0f m: cover %.3f, from south to north", cell, mean);
            for (int b = 0; b < 9; ++b) printf(" %.2f", bands[b] / count[b]);
            printf("\n");
            check(mean > .45 && mean < .55, "about half of the sky is covered");
            const double dry = (bands[3] / count[3] + bands[5] / count[5]) / 2, storms = (bands[1] / count[1] + bands[7] / count[7]) / 2;
            check(dry < storms && dry < bands[4] / count[4], "the sky is clearest between the tropics and the lows");
        }
        for (int seed = 2; seed < 8; ++seed) {
            const Weather another(seed);
            double mean = 0;
            for (int k = 0; k < 4000; ++k) mean += another.cover(spread(k, 4000), 8000) / 4000;
            printf("Seed %d: cover %.3f\n", seed, mean);
            check(mean > .44 && mean < .56, "about half of the sky is covered with any seed");
        }

        // Where wide cells say that some share is covered, small ones agree.
        std::vector<Vec> up;
        for (int k = 0; k < places; ++k) up.push_back(spread(k, places));
        std::vector<float> fine(places), coarse(places);
        weather.covers(up, 500, fine.data()), weather.covers(up, 30000, coarse.data());
        double sums[10][3]{}, off = 0;
        for (int k = 0; k < places; ++k) {
            auto& s = sums[std::min(9, int(coarse[k] * 10))];
            s[0] += fine[k], s[1] += coarse[k], ++s[2];
        }
        for (const auto& s : sums) off = std::max(off, std::abs(s[0] - s[1]) / s[2]);
        printf("Shares that cells of 30 km show are right to %.3f\n", off);
        check(off < .03, "wide cells know what they cannot show");

        std::vector<Vec> near = Sky(Planet::start, 60000, 1).places(240);
        std::vector<float> c(near.size());
        weather.covers(near, 500, c.data());
        double sum = 0, all = 0;
        for (size_t k = 0; k < near.size(); ++k)
            if (dot(near[k], unit(Planet::start)) > std::cos(60000 / Planet::radius)) sum += c[k], ++all;
        const double fair = seen(weather, Sky(Planet::start, 50000, 400), 6).cover();
        printf("Around the start %.3f is covered, and %.3f by the clouds there\n", sum / all, fair);
        check(sum / all > .1 && sum / all < .24 && fair > .08 && fair < .26, "the weather is fair at the start");
    }

    // Not checked, since other programs may keep the processor busy.
    printf("Milliseconds on average and at most, and how many:\n");
    for (int level = 6; level < Planet::levels; ++level) {
        double mean = 0, slow = 0, count = 0;
        for (int k = 0; k < 40; ++k) {
            const Tile t = Planet::under(spread(k, 40), level);
            const auto start = std::chrono::steady_clock::now();
            const size_t n = level == 6 ? weather.clouds(t).size() : weather.deck(t).size();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            mean += ms / 40, slow = std::max(slow, ms), count += double(n) / 40;
        }
        printf("  level %2d: %.2f %.2f  %.0f\n", level, mean, slow, count);
    }
    printf(failures ? "%d checks failed\n" : "Weather: all checks passed\n", failures.load());
    return failures != 0;
}
