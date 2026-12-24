// Lands in many places after flights high above, as a person did who found that
// the forest never got sharp. Sizes of tiles are those of the planet, seed 1.
#include "../src/apps/ray/tile_pages.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <map>
#include <random>
#include <unordered_map>

namespace {
// For each level the sizes that 0, 10, 25, 40, 50, 60, 75, 90 and 100 % of 160
// tiles at random places stay below.
constexpr uint32_t near[2][9] = {{0, 0, 615, 20388, 24991, 27270, 31683, 36349, 42309}, {0, 0, 2007, 19042, 38029, 42952, 47571, 52712, 58594}};
constexpr uint32_t far[9] = {0, 1021, 2234, 2954, 3867, 4636, 5267, 5475, 5496};
constexpr uint32_t deck[9] = {4, 3132, 4862, 5298, 5385, 5428, 5460, 5461, 5461};
constexpr double at[9] = {0, .1, .25, .4, .5, .6, .75, .9, 1};
uint32_t buffer = 24000000;
// High clouds around a thunderstorm on explore/sky at db87f1b, levels 7 to 12.
constexpr uint32_t storms[6][9] = {{203, 341, 501, 1194, 2109, 2906, 5123, 8078, 121705}, {282, 1389, 3294, 10315, 15166, 20353, 26287, 33683, 69185},
                                 {2183, 5500, 6946, 8089, 8463, 10258, 10920, 18695, 35867}, {4757, 7358, 8041, 10736, 14408, 19554, 28507, 45364, 55546},
                                 {3237, 4618, 6835, 9108, 9639, 10013, 10802, 11225, 11857}, {3542, 4850, 6798, 8108, 8673, 9069, 9897, 10292, 10970}};
enum Kind { Forest, Sky, High };

struct Tile : TilePages::Guest { Kind kind; int level; long x, z; uint32_t count; uint64_t split = 0; };

// As it was: a tile lies in one piece, and free room is only added up. It has
// the same calls as TilePages.
struct Gaps {
    std::map<uint32_t, uint32_t> gaps;
    std::deque<std::array<uint64_t, 3>> freed;
    void reset(uint32_t, uint32_t count) { gaps = {{0, count / PageLayout::size}}; }
    uint64_t now = 0;
    void settle() {
        for (; !freed.empty() && freed.front()[0] + 5 < now; freed.pop_front()) {
            auto next = gaps.emplace(uint32_t(freed.front()[1]), uint32_t(freed.front()[2])).first;
            if (auto after = std::next(next); after != gaps.end() && next->first + next->second == after->first) next->second += after->second, gaps.erase(after);
            if (next != gaps.begin())
                if (auto prior = std::prev(next); prior->first + prior->second == next->first) prior->second += next->second, gaps.erase(next);
        }
    }
    bool take(TilePages::Guest& t, uint64_t) {
        for (auto g = gaps.begin(); g != gaps.end(); ++g) {
            const auto [first, count] = *g;
            if (count < t.needs) continue;
            gaps.erase(g);
            if (count > t.needs) gaps[first + uint32_t(t.needs)] = count - uint32_t(t.needs);
            for (uint32_t k = 0; k < t.needs; ++k) t.pages.push_back((first + k) * PageLayout::size);
            return true;
        }
        return false;
    }
    void give(TilePages::Guest& t) {
        if (!t.pages.empty()) freed.push_back({now, t.pages[0] / PageLayout::size, t.pages.size()});
        t.pages.clear(), t.ready = false;
    }
    bool barred(const TilePages::Guest&) const { return false; }
    size_t room() const {
        size_t sum = 0;
        for (auto [first, count] : gaps) sum += count;
        for (auto& f : freed) sum += f[2];
        return sum;
    }
    int clear(std::vector<TilePages::Guest*> tiles, const std::vector<TilePages::Guest*>& wanted, uint64_t frame, bool) {
        now = frame, settle();
        std::sort(tiles.begin(), tiles.end(), [](auto* a, auto* b) { return a->used < b->used; });
        size_t left = room();
        for (auto* t : tiles)
            if (left < TilePages::enough && t->used + 5 < now) left += t->pages.size(), give(*t);
        return wanted.empty() ? 1 : -1;
    }
};

// A flat world with the tiles that LiveLand would ask for.
template <class Room> struct World {
    std::unordered_map<uint64_t, std::unique_ptr<Tile>> tiles;
    Room room;
    std::vector<Tile*> asked, drawn;
    std::vector<uint64_t> read = std::vector<uint64_t>(buffer / PageLayout::size); // the last frame that drew each page
    uint64_t now = 0;
    double x = 0, z = 0, high = 100;
    double toX = 1, toZ = 0; // where the camera looks
    double lens = 1;         // 1.8 for a picture of 2,160 lines
    float extra = 1;    // of the detail in the middle of the picture, as in LiveLand
    bool storm = false; // with high clouds everywhere
    size_t given = 0;   // tiles that stay coarse for lack of room
    uint64_t late = 3;  // how many frames before this one may still read
    size_t unsafe = 0;  // writes to a page that one of them reads

    World() { room.reset(0, buffer); }
    static uint32_t sizeOf(const Tile& t) {
        std::mt19937_64 r(uint64_t(t.x) * 0x9e3779b97f4a7c15u ^ uint64_t(t.z) * 0xc2b2ae3d27d4eb4fu ^ uint64_t(t.level * 4 + t.kind) << 57);
        const double q = std::uniform_real_distribution<>(0, 1)(r);
        const auto* row = t.kind == High ? storms[std::min(t.level, 12) - 7] : t.kind == Sky ? deck : t.level < 3 ? near[t.level - 1] : far;
        int k = 0;
        while (k < 7 && at[k + 1] < q) ++k;
        return uint32_t(row[k] + (q - at[k]) / (at[k + 1] - at[k]) * (row[k + 1] - row[k]));
    }
    std::unique_ptr<Tile>& find(Kind kind, int level, long tx, long tz) { return tiles[uint64_t(kind) << 62 | uint64_t(level) << 56 | uint64_t(tx + (1 << 27)) << 28 | uint64_t(tz + (1 << 27))]; }
    Tile& want(Kind kind, int level, long tx, long tz) {
        auto& t = find(kind, level, tx, tz);
        if (!t) {
            t = std::make_unique<Tile>();
            t->kind = kind, t->level = level, t->x = tx, t->z = tz, t->count = sizeOf(*t);
            t->needs = size_t(std::ceil(t->count * 1.03 / PageLayout::size)); // with about what the ends of pages waste
        }
        t->used = now;
        if (!t->ready) asked.push_back(t.get());
        return *t;
    }
    // As LiveLand::closer and magnified, with half of the detail in the corners.
    double closer(const Tile& t, double size) const {
        const double dx = t.x * size + size / 2 - x, dz = t.z * size + size / 2 - z, radius = .7 * size, length = std::sqrt(dx * dx + high * high + dz * dz);
        const double ahead = dx * toX + dz * toZ, off = std::hypot(dz * toX - dx * toZ, high), past = std::clamp((off - radius) / (ahead * .816), 0., 1.);
        const double focus = length <= radius ? 1 : ahead <= 0 ? .5 : std::pow(.5, past * past);
        const bool inside = length <= radius || off <= ahead * .816 + radius * 1.29;
        return (inside ? 1 + extra * (lens - 1) : 1) * (1 + extra * (focus - .5) / .5) * (t.split && t.split + 1 >= now ? 1.1 : 1);
    }
    // As LiveLand::splits, with clouds from 1 to 9 or 19 km.
    void visit(Tile& t) {
        const double size = 128. * (1L << t.level), half = size / 2;
        const double dx = std::max(0., std::abs(x - (t.x * size + half)) - half), dz = std::max(0., std::abs(z - (t.z * size + half)) - half);
        const double dy = t.kind ? std::max({0., high - (t.kind == High ? 19000 : 9000), 1000 - high}) : high, away = std::sqrt(dx * dx + dy * dy + dz * dz);
        const bool splits = t.kind == High ? t.level > 7 && away < (t.level == 8 ? .6 : t.level == 9 ? 1.4 : 2.5) * size
                            : t.kind == Sky ? t.level > 7 && away < 5 * size : t.level > 1 && away < (t.level == 2 ? 1800 : 3.25 * size) * closer(t, size);
        if (splits) {
            bool all = true;
            Tile* child[4];
            for (int i = 0; i < 4; ++i)
                if (const auto& c = find(t.kind, t.level - 1, 2 * t.x + (i & 1), 2 * t.z + (i >> 1))) all &= !room.barred(*c);
            given += !all;
            const bool asks = all;
            for (int i = 0; i < 4 && asks; ++i) child[i] = &want(t.kind, t.level - 1, 2 * t.x + (i & 1), 2 * t.z + (i >> 1)), all &= child[i]->ready;
            if (all) { t.split = now; for (auto* c : child) visit(*c); return; }
        }
        drawn.push_back(&t);
    }
    void frame() {
        ++now;
        auto made = std::move(asked);
        asked.clear();
        std::sort(made.begin(), made.end(), [](auto* a, auto* b) { return a->level > b->level; });
        std::vector<TilePages::Guest*> wanted;
        int put = 0;
        for (auto* t : made) {
            if (put == 40) break; // about what 3 ms are good for
            if (t->ready || room.barred(*t)) continue;
            if (t->needs && !room.take(*t, now)) { wanted.push_back(t); continue; }
            t->ready = true, ++put;
            for (const uint32_t page : t->pages) unsafe += read[page / PageLayout::size] && read[page / PageLayout::size] + late >= now;
        }
        given = 0, drawn.clear();
        for (const Kind kind : {Forest, Sky, High}) {
            if (kind == High && !storm) continue;
            const int top = kind ? 13 : 9;
            const double size = 128. * (1L << top), reach = kind ? 400000 : 120000;
            for (long j = std::lround(std::floor((z - reach) / size)); j <= (z + reach) / size; ++j)
                for (long i = std::lround(std::floor((x - reach) / size)); i <= (x + reach) / size; ++i)
                    if (auto& t = want(kind, top, i, j); t.top = true, t.ready) visit(t);
        }
        std::vector<TilePages::Guest*> all;
        for (auto& [key, t] : tiles) if (t && !t->pages.empty()) all.push_back(t.get());
        const int way = room.clear(all, wanted, now, extra <= 0);
        extra = way > 0 ? std::min(1.f, extra + .002f) : way < 0 ? std::max(0.f, extra - .05f) : extra;
        for (auto* t : drawn) {
            if (!t->ready || (t->needs && t->pages.size() != t->needs)) printf("a tile in view was dropped\n"), std::exit(1);
            for (const uint32_t page : t->pages) {
                auto& last = read[page / PageLayout::size];
                if (last == now) printf("two tiles share a page\n"), std::exit(1);
                last = now;
            }
        }
        if (now % 64 == 0)
            for (auto it = tiles.begin(); it != tiles.end();) {
                if (it->second && it->second->used + 1200 >= now) { ++it; continue; }
                if (it->second) room.give(*it->second);
                it = tiles.erase(it);
            }
    }
    // Frames until nothing is missing, or -1.
    int settle(int most) {
        for (int k = 0; k < most; ++k) {
            frame();
            if (k > 1 && std::all_of(asked.begin(), asked.end(), [&](auto* t) { return room.barred(*t); })) return k;
        }
        return -1;
    }
    // With the camera at rest: how often the set of tiles in the picture changes
    // in the last 1,000 of 3,000 frames.
    int restless() {
        int changes = 0;
        std::vector<Tile*> before;
        for (int k = 0; k < 3000; ++k) {
            frame();
            changes += k >= 2000 && drawn != before;
            before = drawn;
        }
        return changes;
    }
};

// Three landings for each of some worlds, every one after a flight that fills the
// buffer with other tiles.
template <class Room> int trips(const char* name, int worlds, double lens, bool storm = false) {
    int worst = 0, stuck = 0, coarse = 0, wrong = 0, changes = 0;
    size_t unsafe = 0;
    double least = 1;
    for (int seed = 1; seed <= worlds; ++seed) {
        World<Room> w;
        w.storm = storm, w.lens = lens;
        std::mt19937_64 r(200 + uint64_t(seed));
        std::uniform_real_distribution<> u(-1, 1);
        w.settle(400);
        for (int trip = 0; trip < 3; ++trip) {
            const double toX = w.x + u(r) * 3e6, toZ = w.z + u(r) * 3e6, fromX = w.x, fromZ = w.z, top = std::pow(10, 4.5 + 1.5 * u(r)), turn = 3 * u(r);
            w.toX = std::cos(turn), w.toZ = std::sin(turn);
            for (int k = 1; k <= 400; ++k) { // up, over and down
                const double s = k / 400., along = std::clamp((s - .25) / .5, 0., 1.);
                w.x = fromX + (toX - fromX) * along, w.z = fromZ + (toZ - fromZ) * along;
                w.high = 100 + top * std::pow(std::sin(M_PI * s), 3);
                w.frame();
            }
            const int took = w.settle(600);
            if (took < 0) { ++stuck; continue; }
            worst = std::max(worst, took);
            if (!trip) changes += w.restless();
            else for (int k = 0; k < 600; ++k) w.frame();
            coarse += w.given > 0, wrong += w.given && w.extra > 0;
            least = std::min(least, double(w.extra));
        }
        unsafe += w.unsafe;
    }
    printf("%s, lens %.1f: %d landings, %d never settle, the others take up to %d frames. %d keep coarse tiles, %d of them with detail to give (which goes down to %.2f). At rest %d changes. %zu unsafe writes\n",
           name, lens, 3 * worlds, stuck, worst, coarse, wrong, least, changes, unsafe);
    // Tiles that nobody asks for are forgotten after 1,200 frames, and with them
    // that they were refused. So with storms a few more fit now and then.
    return stuck || worst > 60 || changes > (storm ? worlds : 0) || unsafe || wrong || (coarse && !storm);
}

// Writes tiles into scattered pages with the code of the engine, reads each
// level as the shaders do, and compares it with the tile itself.
int layout() {
    std::mt19937 r(3);
    std::uniform_real_distribution<float> u(0, 1);
    size_t records = 0, room = 0, levels = 0;
    constexpr uint32_t end = 1u << 25, first = end - (1u << 20); // the last places that 25 bits can name
    std::vector<SplatLevels::Splat> memory(end - first);
    const auto read = [&](uint32_t at) { return at < first || at >= end ? nullptr : &memory[at - first]; };
    const auto same = [](SplatLevels::Splat a, SplatLevels::Splat b) { a.below = b.below = 0; return !memcmp(&a, &b, sizeof a); };
    for (const int count : {1, 2, 3, 5, 64, 65, 255, 256, 257, 4000, 4097, 20000, 95000})
        for (const int materials : {1, 7, 40}) {
            std::map<uint32_t, std::vector<SplatLevels::Piece>> pieces;
            for (int i = 0; i < count; ++i) {
                SplatLevels::Piece p;
                p.at = QVector3D(u(r), u(r), u(r)), p.area = 1 + u(r), p.cov = {.01, 0, 0, .01, 0, .01}, p.facing = {.3, 0, 0, .3, 0, .3};
                pieces[uint32_t(u(r) * float(materials))].push_back(p);
            }
            LevelAsset asset;
            SplatLevels s;
            s.build(pieces, packNormal);
            const PageLayout l(s);
            std::vector<uint32_t> pages(memory.size() / PageLayout::size);
            for (uint32_t k = 0; k < pages.size(); ++k) pages[k] = first + k * PageLayout::size;
            if (materials > 1) std::shuffle(pages.begin(), pages.end(), r); // and once in a row
            pages.resize(l.pages);
            asset.levels = s.levels;
            asset.parts = l.place(s, pages, memory.data() - std::ptrdiff_t(first));
            for (size_t k = 0; k < s.levels.size(); ++k, ++levels) {
                uint32_t group = s.levels[k + 3 >= s.levels.size() ? k : k + 3].first, next = s.levels[k].first, entries = 0;
                bool right = true;
                asset.groupsOf(k, [&](uint32_t from, uint32_t groups, bool alone) {
                    ++entries;
                    for (uint32_t i = 0; i < groups; ++i, ++group) {
                        const auto* g = read(from + i);
                        if (!g || !same(*g, s.splats[group])) { right = false; return; }
                        for (uint32_t lane = 0; lane < (alone ? 1 : g->below & 127); ++lane, ++next)
                            if (const auto* one = read((alone ? from + i : g->below >> 7) + lane); !one || next >= s.splats.size() || !same(*one, s.splats[next])) right = false;
                    }
                });
                if (!right || next != s.levels[k].first + s.levels[k].count) return printf("level %zu of %d reads other records\n", k, count), 1;
                if (entries > l.pages) return printf("more entries than pages\n"), 1;
            }
            if (count > 1000) records += s.splats.size(), room += l.pages * PageLayout::size;
        }
    printf("%zu levels read as they should, pages waste %.1f %% of the buffer\n", levels, 100. * double(room - records) / double(records));
    return room > records * 1.05;
}

// A storm comes close: one large tile gives way to four, the largest of them
// 121,705 Gaussians, in a buffer full of small tiles of which every second one
// is in use.
int storm() {
    TilePages room;
    room.reset(0, buffer);
    std::deque<TilePages::Guest> tiles;
    std::vector<TilePages::Guest*> all, four;
    for (uint64_t k = 0;; ++k) {
        auto& t = tiles.emplace_back();
        t.needs = 1 + k % 2, t.ready = true, t.used = k % 4 < 2 ? 100 : 1;
        if (!room.take(t, 100)) { tiles.pop_back(); break; }
        all.push_back(&t);
    }
    std::deque<TilePages::Guest> storm(4);
    for (int i = 0; i < 4; ++i) storm[i].needs = std::array{486, 300, 1, 1}[i], four.push_back(&storm[i]);
    room.clear(all, four, 100, true);
    for (auto* t : four)
        if (t->refused || !room.take(*t, 100)) return printf("no room for a tile of a storm\n"), 1;
    return 0;
}
} // namespace

// 40 of 100 pages are free and 60 are wanted. Detail falls first. Then the
// largest tile that has a coarser one is refused, and no other.
int refusals() {
    TilePages room;
    room.reset(0, 100 * PageLayout::size);
    TilePages::Guest used, top, large, small;
    used.needs = 60, top.needs = 30, large.needs = 25, small.needs = 5;
    top.top = true, used.used = 10;
    room.take(used, 10);
    if (room.clear({&used}, {&small, &top, &large}, 10, false) != -1 || top.refused || large.refused || small.refused) return printf("a tile is refused while detail can fall\n"), 1;
    if (room.clear({&used}, {&small, &top, &large}, 10, true) != -1 || top.refused || !large.refused || small.refused) return printf("the wrong tile is refused\n"), 1;
    if (!room.barred(large)) return printf("a refused tile is asked for again at once\n"), 1;
    room.clear({&used}, {}, 11, false);
    if (room.barred(large)) return printf("a tile is kept out while detail can fall\n"), 1;
    return used.pages.size() != 60;
}

// The check above has to see a frame that reads for longer than is allowed. A
// tile last read in frame 0 is dropped in frame 6 and written over in frame 7.
int lateReader() {
    size_t seen[2];
    for (const int k : {0, 1}) {
        World<TilePages> w;
        w.late = TilePages::flight + 1 + k;
        w.settle(3000);
        for (int step = 0; step < 600; ++step) w.x += 300, w.frame();
        seen[k] = w.unsafe;
    }
    printf("a reader %d frames late touches %zu pages, one frame later %zu\n", int(TilePages::flight) + 1, seen[0], seen[1]);
    return seen[0] || !seen[1];
}

int main(int argc, char**) {
    if (argc > 1) return trips<Gaps>("one piece for each tile, as it was", 2, 1); // any word
    return layout() || storm() || refusals() || lateReader() || trips<TilePages>("pages", 5, 1) || trips<TilePages>("pages", 5, 1.8) ||
           trips<TilePages>("pages with storms everywhere, more than fits", 2, 1, true);
}
