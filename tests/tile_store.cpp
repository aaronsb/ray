// Threads make real tiles of a planet while a camera flies and jumps, frames
// drop them again for lack of memory, and something beside the frames reads what
// is shown, as the maps of light do. Meant for the thread sanitizer as well.
#include "land_frame.h"
#include "tile_store.h"
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <numeric>

using parametric::Planet;
using namespace land_math;

namespace {
struct Node : TileStore::Tile {
    Planet::Tile tile;
    Vec origin{};
    std::vector<float> heights;
};
Node& node(TileStore::Tile& t) { return static_cast<Node&>(t); }
uint64_t keyOf(const Planet::Tile& t) { return uint64_t(t.face) << 59 | uint64_t(t.level) << 54 | uint64_t(t.x) << 27 | uint64_t(t.z); }
[[noreturn]] void fail(const char* what) { printf("FAILED: %s\n", what), std::exit(1); }
void check(bool ok, const char* what) { if (!ok) fail(what); }

constexpr uint32_t places = 700;
struct World {
    Planet planet = parametric::planetOf({});
    std::vector<Node*> shown;
    std::vector<uint64_t> written = std::vector<uint64_t>(places); // the key of the tile in each slot
    Vec eye{};
    uint64_t now = 0;
    std::future<double> reader;
    TileStore store{setup(), [this](TileStore::Tile& t) {
                        auto& n = node(t);
                        const auto g = planet.surface(n.tile);
                        n.origin = g.origin, n.heights.assign(g.height.begin(), g.height.end());
                        n.heights.push_back(float(n.tile.level));
                        n.needs = 1, n.bytes = 283000;
                    }, 6};
    static TileStore::Setup setup() {
        TileStore::Setup s;
        s[TileStore::Ground] = {places};
        return s;
    }

    Node& want(const Planet::Tile& t, const Node* parent) {
        auto* n = store.find(keyOf(t));
        if (!n) {
            auto fresh = std::make_unique<Node>();
            fresh->tile = t, fresh->top = fresh->always = !parent;
            n = &store.add(keyOf(t), std::move(fresh));
        }
        n->urgency = float(t.size() / std::max(.3 * t.size(), away(t)));
        store.want(*n, parent);
        return node(*n);
    }
    double away(const Planet::Tile& t) const {
        const Vec o = t.origin(), d{o[0] - eye[0], o[1] - eye[1], o[2] - eye[2]};
        return std::max(0., std::sqrt(dot(d, d)) - .7 * t.size());
    }
    void visit(Node& n) {
        if (n.tile.level && away(n.tile) < 1.5 * n.tile.size()) {
            Node* child[4];
            bool all = true;
            for (int i = 0; i < 4; ++i) child[i] = &want(n.tile.child(i), &n), all &= child[i]->ready;
            if (all) { for (auto* c : child) visit(*c); return; }
        }
        shown.push_back(&n), store.show(n);
    }
    void frame() {
        ++now;
        if (reader.valid() && reader.wait_for(std::chrono::seconds(0)) == std::future_status::ready) check(reader.get() >= 0, "a tile that is read changes");
        store.begin(now, now - std::min<uint64_t>(now, 2));
        store.pin(reader.valid());
        store.send([&](TileStore::Tile& t) {
            check(t.made && t.slot >= 0 && node(t).heights.back() == float(node(t).tile.level), "a tile is sent that is not made");
            written[size_t(t.slot)] = t.key;
        }, [] { return false; });
        store.walk(), shown.clear();
        for (int face = 0; face < 6; ++face)
            if (auto& n = want({face, Planet::levels - 1, 0, 0}, nullptr); n.ready) visit(n);
        store.ask();
        for (const auto* n : shown) check(written[size_t(n->slot)] == n->key, "the slot of a shown tile holds another one");
        if (now % 7 == 0 && !reader.valid())
            reader = std::async(std::launch::async, [list = std::vector<const Node*>(shown.begin(), shown.end())] {
                double sum = 0;
                for (int turn = 0; turn < 20; ++turn)
                    for (const auto* n : list) {
                        if (n->heights.back() != float(n->tile.level)) return -1.;
                        sum += std::accumulate(n->heights.begin(), n->heights.end(), 0.) * 1e-12;
                    }
                return std::abs(sum);
            });
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    bool settled() const { return std::all_of(store.wanted().begin(), store.wanted().end(), [](auto* t) { return t->ready; }); }
};
} // namespace

// Early tiles come last and count for nothing that the view is judged by.
static void early() {
    TileStore::Setup s;
    s[TileStore::Pages] = {100000, 3};
    std::vector<uint64_t> made;
    TileStore store(s, [&](TileStore::Tile& t) { t.needs = 1, t.bytes = 100, made.push_back(t.key); }, 0);
    store.limit(1000000);
    const auto add = [&](uint64_t key, float urgency) {
        auto t = std::make_unique<TileStore::Tile>();
        t->urgency = t->order = urgency, t->pool = TileStore::Pages;
        return &store.add(key, std::move(t));
    };
    auto *a = add(1, 1), *b = add(2, 2), *soon = add(3, 90), *later = add(4, 80);
    uint64_t now = 0;
    const auto frame = [&](const std::vector<TileStore::Tile*>& wanted, size_t jobs) {
        ++now;
        store.begin(now, now - 1), store.work(jobs);
        store.send([](TileStore::Tile&) {}, [] { return false; });
        store.walk();
        store.wantEarly(*soon), store.wantEarly(*later);
        for (auto* t : wanted) store.want(*t, nullptr);
        store.ask();
    };
    frame({a, b}, 0), frame({a, b}, 2);
    check(made == std::vector<uint64_t>({2, 1}), "threads make early tiles only after all others");
    check(a->ready && b->ready && store.wanted().size() == 2 && !soon->ready, "a picture waits only for wanted tiles");
    frame({a, b}, 9), frame({a, b}, 9);
    check(soon->ready && !later->ready && store.left(TileStore::Pages) == 99998 && store.balance(false) == 1, "early tiles count for no demand");
    frame({a, b, later}, 9), frame({a, b, later}, 9);
    check(later->ready && !soon->ready && store.wanted().size() == 3 && store.left(TileStore::Pages) == 99997, "one that the walk wants as well is a wanted one");
    // a and b were wanted in frame 1 and there in frame 2. What was foreseen does not count.
    const float before = store.delay();
    check(before == 1, "the store knows how many frames a tile takes");
    auto* c = add(5, 1);
    frame({a, b, c}, 0), frame({a, b, c}, 0), frame({a, b, c}, 0), frame({a, b, c}, 9), frame({a, b, c}, 9);
    check(c->ready && store.delay() > before && store.delay() < 2, "and follows it slowly");
}

// Early tiles leave half of the threads free, for tiles that a view needs.
static void half() {
    TileStore::Setup s;
    s[TileStore::Ground] = {100};
    std::mutex lock;
    std::condition_variable change;
    std::vector<uint64_t> begun;
    bool open = false; // no tile gets done before
    TileStore store(s, [&](TileStore::Tile& t) {
        std::unique_lock hold(lock);
        begun.push_back(t.key), change.notify_all();
        change.wait(hold, [&] { return open; });
        t.needs = 1, t.bytes = 100;
    }, 4);
    store.limit(100000000); // so that all early tiles get into the line at once
    const auto begins = [&](uint64_t key, size_t count) {
        std::unique_lock hold(lock);
        return change.wait_for(hold, std::chrono::seconds(20), [&] { return begun.size() >= count && (!key || begun.back() == key); });
    };
    std::vector<TileStore::Tile*> soon, wanted;
    const auto add = [&](uint64_t key) {
        auto t = std::make_unique<TileStore::Tile>();
        t->urgency = t->order = float(key);
        return &store.add(key, std::move(t));
    };
    uint64_t now = 0;
    const auto frame = [&] {
        ++now;
        store.begin(now, now - 1);
        store.send([](TileStore::Tile&) {}, [] { return false; });
        store.walk();
        for (auto* t : wanted) store.want(*t, nullptr);
        for (auto* t : soon) store.wantEarly(*t);
        store.ask();
    };
    for (uint64_t key = 1; key <= 8; ++key) soon.push_back(add(key));
    frame();
    check(begins(0, 2), "threads begin early tiles");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    {
        std::lock_guard hold(lock);
        check(begun.size() == 2, "early tiles take at most half of the threads");
    }
    wanted.push_back(add(9)), frame();
    check(begins(9, 3), "a wanted tile does not wait for early ones");
    wanted.push_back(soon[0]), frame(); // it waits in the line, and nothing else is new
    check(begins(1, 4), "an early tile that a view needs now is begun at once");
    {
        std::lock_guard hold(lock);
        open = true;
    }
    change.notify_all();
    const auto ready = [&] { return wanted[0]->ready && std::all_of(soon.begin(), soon.end(), [](auto* t) { return t->ready; }); };
    for (int k = 0; !ready(); ++k) check(k < 5000, "all early tiles are made in the end"), frame(), store.wait();
}

int main() {
    early(), half();
    World w;
    const Vec home = unit(w.planet.home()), side = unit(cross(home, {0, 1, 0}));
    const auto fly = [&](double angle) {
        for (int k = 0; k < 3; ++k) w.eye[k] = (home[k] * std::cos(angle) + side[k] * std::sin(angle)) * (Planet::radius + 2000);
    };
    w.store.limit(190000000), w.store.counting = true; // for about 670 tiles
    uint64_t most = 0;
    for (int trip = 0; trip < 3; ++trip) {
        for (int k = 0; k < 150; ++k) fly(trip + k * 1e-4), w.frame(), most = std::max(most, w.store.held());
        if (trip == 1) { // as when the window goes away
            if (w.reader.valid()) w.reader.wait();
            w.shown.clear(), w.store.clear(), w.now = 0;
        }
    }
    const auto settle = [&] {
        int waited = 0;
        for (; !w.settled() || waited < 3; w.frame())
            if (++waited == 5000) {
                const auto& all = w.store.wanted();
                printf("%zu tiles are wanted, %td of them not there, and %llu bytes held\n", all.size(), std::count_if(all.begin(), all.end(), [](auto* t) { return !t->ready; }), (unsigned long long)w.store.held());
                fail("a camera at rest gets all of its tiles");
            }
    };
    settle();
    const size_t wanted = w.store.wanted().size();
    check(most <= 190000000, "tiles hold more than allowed");
    check(w.store.started > 600, "the test makes few tiles");
    // Other programs take all memory. What is wanted stays, and is made elsewhere too.
    w.store.limit(1);
    for (int k = 0; k < 20; ++k) w.frame();
    check(w.settled() && w.store.count() <= wanted + 6 && w.store.held() <= (wanted + 6) * 283000, "without memory to spare only wanted tiles stay, and all of those");
    fly(-1), settle();
    for (int k = 0; k < 20; ++k) w.frame();
    check(w.settled() && w.store.held() <= (w.store.wanted().size() + 6) * 283000, "without memory to spare all tiles of another place are made");
    if (w.reader.valid()) w.reader.wait();
    printf("%llu tiles made, %llu of them again, at most %.0f MB, %zu wanted at rest\ntile store ok\n", (unsigned long long)w.store.started, (unsigned long long)w.store.again, double(most) * 1e-6, wanted);
}
