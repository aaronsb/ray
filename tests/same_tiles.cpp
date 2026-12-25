// A tile is a function of the world's seed and its own place. So the same tiles
// come out to the last bit in any order, on any number of threads, from another
// object of the same world, and once more after all of them were forgotten. Tells
// for each kind of content in how many tiles it differs.
#include "tile_store.h"
#include "../src/parametric/land/high_clouds.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <thread>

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
template <class T> std::vector<std::string> list(const std::vector<T>& all) {
    std::vector<std::string> out;
    for (const auto& one : all) out.push_back(bytes(one));
    return out;
}

struct World {
    Land land;
    Planet planet;
    Weather weather;
    HighClouds high;
    World(const PlanetSpec& spec, const std::string& look)
        : land(spec.seed), planet(planetOf(spec)), weather(spec.seed, Weather::Look{look}, planet, planet.home()),
          high({[this](const std::vector<Weather::Vec>& up, double cell, Weather::Column* out) { weather.columns(up, cell, out); },
                [this](const Weather::Vec& up) { return weather.along(up); }, [this](const Tile& t) { return weather.storms(t); }, spec.seed}) {}
    World(const World&) = delete;

    Content make(const Tile& t) const {
        Content c;
        const auto g = planet.surface(t, t.level <= 2);
        c["ground"] = {bytes(g.origin, g.low, g.high)};
        for (const auto& more : {list(g.height), list(g.point), list(g.normal)}) c["ground"].insert(c["ground"].end(), more.begin(), more.end());
        c["covers"] = list(g.cover), c["colors of the ground"] = list(g.color);
        if (t.level <= 2) for (const auto& p : planet.plants(g)) c["plants"].push_back(bytes(p.model, p.at, p.up, p.scale, p.turn));
        for (const auto& p : planet.forest(g)) c["far forest"].push_back(bytes(p.at, p.shape, p.area, p.kind));
        if (t.level == Weather::cloudLevel) for (const auto& p : weather.clouds(t)) c["single clouds"].push_back(bytes(p.model, p.at, p.up, p.scale, p.turn));
        if (t.level >= Weather::firstDeck) for (const auto& p : weather.deck(t)) c["far clouds"].push_back(bytes(p.at, p.shape, p.area));
        if (weather.kinds() && t.level >= HighClouds::closest)
            for (const auto& p : high.tile(t)) c["high clouds"].push_back(bytes(p.at, p.shape, p.area, p.substance, p.heap));
        if (t.level < Land::levels) { // the same numbers as a tile of the flat land, near its middle
            const auto middle = (int64_t(1) << (Land::levels - 1 - t.level)) / 2;
            const Land::Tile flat{0, t.level, std::max<int64_t>(0, middle - 1 + t.x % 2), std::max<int64_t>(0, middle - 1 + t.z % 2)};
            const auto l = land.ground(flat, t.level <= 2);
            c["flat land"] = list(l.height);
            for (const auto& more : {list(l.normal), list(l.cover), list(land.forest(l))}) c["flat land"].insert(c["flat land"].end(), more.begin(), more.end());
            if (!t.level) for (const auto& p : land.plants(l)) c["plants of the flat land"].push_back(bytes(p.model, p.x, p.y, p.z, p.scale, p.turn));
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
            ++f[0];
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

int main() {
    PlanetSpec plain, plates;
    plates.landforms = "plates", plates.sea = .6;
    for (const auto& [name, spec, look] : {std::tuple{"plains and mountains", plain, ""}, std::tuple{"continents, a sea and storms", plates, "thunderstorm"}}) {
        const World world(spec, look);
        const auto tiles = some(world.planet);
        printf("---- %s, %zu tiles\n", name, tiles.size());
        std::vector<size_t> forward(tiles.size());
        for (size_t k = 0; k < tiles.size(); ++k) forward[k] = k;
        const std::vector<size_t> backward(forward.rbegin(), forward.rend());
        auto mixed = forward;
        std::shuffle(mixed.begin(), mixed.end(), std::mt19937(3));
        const auto first = made(world, tiles, forward, 1);
        compare("the same world, backward", first, made(world, tiles, backward, 1));
        compare("the same world again, 8 threads", first, made(world, tiles, mixed, 8));
        { const World other(spec, look); compare("another object, backward", first, made(other, tiles, backward, 1)); }
        { const World other(spec, look); compare("another object, 8 threads from the start", first, made(other, tiles, mixed, 8)); }
        revisit(world, tiles, first);
    }
    if (!failures) printf("same tiles ok\n");
    return failures > 0;
}
