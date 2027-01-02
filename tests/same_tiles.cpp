// A tile is a function of the world's seed and its own place. So the same tiles
// come out to the last bit in any order, on one thread and on several, from
// another object of the same world, and once more after all of them were
// forgotten. Tells for each kind of content in how many tiles it differs. The
// models of single clouds are compared between processes.
#include "tile_store.h"
#include "../src/parametric/land/high_clouds.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <type_traits>

#ifdef __linux__
#include <sched.h>
#endif

using namespace parametric;
using Tile = Planet::Tile;

namespace {
int failures = 0;

// What a tile holds: for each kind of content its records, each as bytes.
using Content = std::map<std::string, std::vector<std::string>>;

template <class... Parts> std::string bytes(const Parts&... parts) { // without the gaps inside of structures
    std::string out;
    (out.append(reinterpret_cast<const char*>(&parts), sizeof parts), ...);
    return out;
}
// Names every field, so that a new one stops the build here and gets compared.
std::string record(float a) { return bytes(a); }
std::string record(uint32_t a) { return bytes(a); }
std::string record(Land::Cover a) { return bytes(a); }
std::string record(const std::array<float, 3>& a) { return bytes(a); }
std::string record(const Planet::Plant& p) {
    const auto& [model, at, up, scale, turn] = p;
    return bytes(model, at, up, scale, turn);
}
std::string record(const Land::Plant& p) {
    const auto& [model, x, y, z, scale, turn] = p;
    return bytes(model, x, y, z, scale, turn);
}
std::string record(const Land::Gaussian& p) {
    const auto& [at, shape, area, kind] = p;
    return bytes(at, shape, area, kind);
}
std::string record(const Weather::Puff& p) {
    const auto& [at, shape, area] = p;
    return bytes(at, shape, area);
}
// This one has a base and cannot be taken apart, so its parts are counted.
template <class T, class = void> struct HasFourParts : std::false_type {};
template <class T> struct HasFourParts<T, std::void_t<decltype(T{{}, {}, {}, {}})>> : std::true_type {};
static_assert(!HasFourParts<HighClouds::Puff>::value, "Compare the new field of HighClouds::Puff too");
std::string record(const HighClouds::Puff& p) { return record(static_cast<const Weather::Puff&>(p)) + bytes(p.substance, p.heap); }
std::string record(const Weather::Thunderstorm& s) {
    const auto& [up, next, axis, ahead, base, top, age, substance, anvil, line, room, upper, opacity] = s;
    return bytes(up, next, axis, ahead, base, top, age, substance, anvil, line, room, upper, opacity);
}
std::string record(const std::pair<int, Remains>& cell) {
    const auto& [part, count, whole, share] = cell.second;
    auto out = bytes(cell.first, count, whole, share);
    for (int k = 0; k < count; ++k) { // the others hold anything
        const auto& [s, t, ss, tt, left] = part[k];
        out += bytes(s, t, ss, tt, left);
    }
    return out;
}
template <class T> std::vector<std::string> list(const std::vector<T>& all) {
    std::vector<std::string> out;
    for (const auto& one : all) out.push_back(record(one));
    return out;
}

// Boxes without plants around the start, for tiles of several levels.
std::shared_ptr<const Clearing> clearingAt(const Planet::Vec& home) {
    const auto unit = [](const Planet::Vec& a) { const double n = std::hypot(a[0], a[1], a[2]); return Planet::Vec{a[0] / n, a[1] / n, a[2] / n}; };
    const auto cross = [](const Planet::Vec& a, const Planet::Vec& b) { return Planet::Vec{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
    const auto up = unit(home), east = unit(cross({0, 1, 0}, up));
    return std::make_shared<Clearing>(std::vector<Clearing::Box>{{-20, -15, 20, 15}, {100, 60, 700, 400}, {-6000, 1000, -1000, 4000}}, home, east, up, cross(east, up));
}

struct World {
    Land land;
    Planet planet;
    Weather weather;
    HighClouds high;
    World(const PlanetSpec& spec, const std::string& look, bool cleared)
        : land(spec.seed), planet(cleared ? clearedAt(planetOf(spec)) : planetOf(spec)), weather(spec.seed, loadSkyPreset(look), planet),
          high({[this](const std::vector<Weather::Vec>& up, double cell, Weather::Column* out) { weather.columns(up, cell, out); },
                [this](const Weather::Vec& up) { return weather.along(up); }, [this](const Tile& t) { return weather.storms(t); }, spec.seed}) {}
    World(const World&) = delete;
    static Planet clearedAt(const Planet& whole) { return whole.cleared(clearingAt(whole.home())); }

    Content make(const Tile& t) const {
        Content c;
        const auto g = planet.surface(t, t.level <= 2);
        const auto& [tile, origin, low, high_, height, point, normal, cover, color, cut, finish] = g;
        c["ground"] = {bytes(tile.face, tile.level, tile.x, tile.z, origin, low, high_)};
        for (const auto& more : {list(height), list(point), list(normal)}) c["ground"].insert(c["ground"].end(), more.begin(), more.end());
        c["covers"] = list(cover), c["colors of the ground"] = list(color), c["cells cut by a clearing"] = list(cut);
        c["ground finish"] = list(finish);
        if (t.level <= 2) c["plants"] = list(planet.plants(g));
        c["far forest"] = list(planet.forest(g));
        if (t.level == Weather::cloudLevel) c["single clouds"] = list(weather.clouds(t));
        if (t.level >= Weather::firstDeck) c["far clouds"] = list(weather.deck(t));
        if (t.level >= HighClouds::closest) c["high clouds"] = list(high.tile(t));
        if (t.level >= HighClouds::closest && t.level <= HighClouds::lastStorm) c["thunderstorms"] = list(weather.storms(t));
        if (t.level < Land::levels) { // the same numbers as a tile of the flat land, near its middle
            const auto middle = (int64_t(1) << (Land::levels - 1 - t.level)) / 2;
            const Land::Tile flat{0, t.level, std::max<int64_t>(0, middle - 1 + t.x % 2), std::max<int64_t>(0, middle - 1 + t.z % 2)};
            const auto l = land.ground(flat, t.level <= 2);
            const auto& [tile, height, normal, cover] = l;
            c["flat land"] = {bytes(tile.face, tile.level, tile.x, tile.z)};
            for (const auto& more : {list(height), list(normal), list(cover)}) c["flat land"].insert(c["flat land"].end(), more.begin(), more.end());
            c["far forest of the flat land"] = list(land.forest(l));
            if (!t.level) c["plants of the flat land"] = list(land.plants(l));
        }
        return c;
    }
};

// All tiles above one place down to the finest, those beside them, and some from
// other parts of the ball.
std::vector<Tile> some(const Planet& planet) {
    std::vector<Tile> out;
    const auto home = planet.home();
    for (int level = 0; level < Planet::levels; ++level) {
        const auto t = Planet::under(home, level);
        out.push_back(t);
        if (level < Planet::levels - 1) out.push_back(t.neighbor(0)), out.push_back(t.neighbor(3));
    }
    std::mt19937_64 r(7);
    for (int k = 0; k < 24; ++k) {
        Tile t{int(r() % 6), int(r() % 14)};
        t.x = int64_t(r() % uint64_t(t.count())), t.z = int64_t(r() % uint64_t(t.count()));
        out.push_back(t);
    }
    return out;
}

std::vector<Content> made(const World& world, const std::vector<Tile>& tiles, std::vector<size_t> order, int threads) {
    std::vector<Content> out(tiles.size());
    std::atomic<size_t> next{0};
    const auto work = [&] { for (size_t k; (k = next++) < order.size();) out[order[k]] = world.make(tiles[order[k]]); };
    std::vector<std::thread> pool;
    for (int k = 1; k < threads; ++k) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
    return out;
}

void compare(const std::string& what, const std::vector<Content>& a, const std::vector<Content>& b) {
    std::map<std::string, std::array<int, 3>> found; // tiles that have such content, that differ, and that differ in order alone
    for (size_t k = 0; k < a.size(); ++k) {
        auto kinds = a[k];
        kinds.insert(b[k].begin(), b[k].end());
        for (const auto& [kind, unused] : kinds) {
            const auto left = a[k].find(kind), right = b[k].find(kind);
            auto x = left == a[k].end() ? std::vector<std::string>() : left->second, y = right == b[k].end() ? std::vector<std::string>() : right->second;
            auto& f = found[kind];
            f[0] += !x.empty() || !y.empty();
            if (x == y) continue;
            std::sort(x.begin(), x.end()), std::sort(y.begin(), y.end());
            ++f[1], f[2] += x == y;
        }
    }
    int differ = 0;
    for (const auto& [kind, f] : found)
        if (f[1]) ++differ, printf("FAILED: %s differ in %d of %d tiles, in %d of them only in their order\n", kind.c_str(), f[1], f[0], f[2]);
    printf("%s: %d of %zu kinds of content differ\n", what.c_str(), differ, found.size());
    failures += differ;
}

// The models of single clouds grow once in a process, on several threads, and all
// worlds share them. So other processes have to say whether they come out alike.
// Each gets another number of cores, so that the threads take turns differently.
std::string modelsOfClouds() {
    uint64_t sum = 0xcbf29ce484222325u;
    size_t puffs = 0;
    const auto add = [&](const std::string& bytes) { for (unsigned char b : bytes) sum = (sum ^ b) * 0x100000001b3u; };
    for (const auto& model : Weather::models()) {
        const auto& [all, wide, tall, hidden, mean, flat] = model;
        add(bytes(wide, tall, hidden, mean, flat)), puffs += all.size();
        for (const auto& p : all) add(record(p));
    }
    return std::to_string(puffs) + " puffs, sum " + std::to_string(sum);
}
void keepToCores(int count) {
#ifdef __linux__
    cpu_set_t may, use;
    CPU_ZERO(&use);
    if (sched_getaffinity(0, sizeof may, &may)) return;
    for (int k = 0; k < CPU_SETSIZE && count > 0; ++k)
        if (CPU_ISSET(k, &may)) CPU_SET(k, &use), --count;
    sched_setaffinity(0, sizeof use, &use);
#endif
}
void compareModels(const std::string& program) {
    const auto here = modelsOfClouds();
    int differ = 0;
    constexpr int processes = 8;
    for (int k = 0; k < processes; ++k) {
        char line[128] = "";
        if (FILE* other = popen(('"' + program + "\" models " + std::to_string(k + 1)).c_str(), "r")) {
            if (!fgets(line, sizeof line, other)) line[0] = 0;
            pclose(other);
        }
        differ += line != here + "\n";
    }
    if (differ) ++failures, printf("FAILED: models of single clouds differ in %d of %d processes\n", differ, processes);
    printf("models of single clouds: %s, compared with %d processes\n", here.c_str(), processes);
}

// Content that no tile has would be the same in every order.
void expect(const std::vector<Content>& made, const std::vector<std::string>& kinds) {
    std::map<std::string, std::pair<int, size_t>> found; // tiles with such content, and its records
    for (const auto& content : made)
        for (const auto& [kind, records] : content) found[kind].first += !records.empty(), found[kind].second += records.size();
    for (const auto& kind : kinds) {
        const auto [tiles, records] = found[kind];
        printf("%s: %zu in %d tiles\n", kind.c_str(), records, tiles);
        if (!tiles) ++failures, printf("FAILED: no tile has %s\n", kind.c_str());
    }
}

// The same through the store that Ray uses: made on its threads, all forgotten,
// and made again.
void revisit(const World& world, const std::vector<Tile>& tiles, const std::vector<Content>& before) {
    struct Node : TileStore::Tile { ::Tile tile; size_t number; Content content; };
    TileStore::Setup rooms;
    rooms[TileStore::Ground] = {uint32_t(tiles.size())};
    TileStore store(rooms, [&](TileStore::Tile& t) {
        auto& n = static_cast<Node&>(t);
        n.content = world.make(n.tile), n.needs = 1, n.bytes = 1000;
    }, 6);
    for (int visit = 0; visit < 2; ++visit) {
        std::vector<Content> seen(tiles.size());
        size_t arrived = 0;
        for (uint64_t now = 1; arrived < tiles.size(); ++now) {
            store.begin(now, now - 1);
            store.send([&](TileStore::Tile& t) { auto& n = static_cast<Node&>(t); seen[n.number] = n.content, ++arrived; }, [] { return false; });
            store.walk();
            for (size_t k = 0; k < tiles.size(); ++k) {
                auto* t = store.find(k + 1);
                if (!t) {
                    auto fresh = std::make_unique<Node>();
                    fresh->tile = tiles[k], fresh->number = k, fresh->urgency = float(visit ? k : tiles.size() - k);
                    t = &store.add(k + 1, std::move(fresh));
                }
                store.want(*t, nullptr);
            }
            store.ask(), store.wait();
        }
        compare(visit ? "through the store, all forgotten and made again" : "through the store", before, seen);
        store.clear();
    }
}
} // namespace

int main(int argc, char** argv) {
    const std::string name = argc > 1 ? argv[1] : "";
    PlanetSpec spec;
    std::string look;
    std::vector<std::string> kinds{"ground", "covers", "colors of the ground", "plants", "far forest", "single clouds", "far clouds", "flat land", "far forest of the flat land", "plants of the flat land"};
    if (name == "models") {
        if (argc > 2) keepToCores(atoi(argv[2]));
        return printf("%s\n", modelsOfClouds().c_str()), 0;
    }
    const bool plains = name == "plains";
    if (plains) kinds.push_back("cells cut by a clearing");
    else if (name == "sea") spec.landforms = "plates", spec.sea = .6, look = "thunderstorm", kinds.insert(kinds.end(), {"high clouds", "thunderstorms"});
    else return printf("same_tiles_test plains: plains and mountains with a clearing\nsame_tiles_test sea: continents, a sea and thunderstorms\nsame_tiles_test models [CORES]: a sum over the models of single clouds\n"), 2;

    const World world(spec, look, plains);
    auto tiles = some(world.planet);
    if (!plains) {
        const auto field = loadSkyPreset(look);
        for (const auto& storm : field->storms) {
            auto t = Planet::under(storm.up, 9);
            if (std::find(tiles.begin(), tiles.end(), t) == tiles.end()) tiles.push_back(t);
        }
    }
    printf("%zu tiles\n", tiles.size());
    std::vector<size_t> forward(tiles.size());
    for (size_t k = 0; k < tiles.size(); ++k) forward[k] = k;
    const std::vector<size_t> backward(forward.rbegin(), forward.rend());
    auto mixed = forward;
    std::shuffle(mixed.begin(), mixed.end(), std::mt19937(3));
    const auto first = made(world, tiles, forward, 1);
    expect(first, kinds);
    compare("the same world, backward", first, made(world, tiles, backward, 1));
    compare("the same world again, 8 threads", first, made(world, tiles, mixed, 8));
    {
        const World other(spec, look, plains);
        compare("another object, 8 threads from the start", first, made(other, tiles, mixed, 8));
        compare("the other object, backward", first, made(other, tiles, backward, 1));
    }
    revisit(world, tiles, first);
    compareModels(argv[0]);
    if (!failures) printf("same tiles ok\n");
    return failures > 0;
}
