// Threads make real tiles of a planet while a camera flies and jumps, frames
// drop them again for lack of memory, and something beside the frames reads what
// is shown, as the maps of light do. Meant for the thread sanitizer as well.
#include "land_frame.h"
#include "tile_store.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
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

// Merged tiles take pages and an anchor each. Here the anchors run short: six
// tiles, room for four, and nearly all of 100,000 pages free.
static void anchors() {
    const auto play = [](bool picture) {
        TileStore::Setup s;
        s[TileStore::Pages] = {100000, 4};
        TileStore store(s, [](TileStore::Tile& t) { t.needs = 1, t.bytes = 100; }, 2);
        std::vector<TileStore::Tile*> all;
        for (uint64_t key = 1; key <= 6; ++key) {
            auto t = std::make_unique<TileStore::Tile>();
            t->pool = TileStore::Pages, t->top = key == 1, t->order = float(7 - key);
            all.push_back(&store.add(key, std::move(t)));
        }
        const auto turn = [&] { // how many tiles are waited for
            store.send([](TileStore::Tile&) {}, [] { return false; });
            store.walk();
            store.want(*all[0], nullptr); // the others are finer, so they come after it
            for (auto* t : all) if (t != all[0] && all[0]->ready && !store.barred(*t)) store.want(*t, all[0]);
            store.ask();
            return std::count_if(store.wanted().begin(), store.wanted().end(), [&](auto* t) { return !t->ready && !store.barred(*t); });
        };
        // The first frame of a picture for a file has only one way out while tiles wait.
        store.begin(1, 0);
        for (int k = 0; turn() && store.left(TileStore::Pages) >= 0; store.wait())
            check(++k < 5000, "a picture for a file does not wait for tiles without an anchor");
        for (int k = 0; store.left(TileStore::Pages) != -2; turn(), store.wait()) check(++k < 5000, "each tile without an anchor is missing room");
        if (picture) return;
        check(store.balance(false) == -1, "detail falls when anchors run short");
        uint64_t now = 1;
        for (int k = 0; k < 10; ++k) ++now, store.begin(now, now - 1), turn(), store.balance(true);
        check(!turn(), "a window comes to rest when anchors run short");
        check(all[0]->ready && std::count_if(all.begin(), all.end(), [](auto* t) { return t->ready; }) == 4, "all anchors are used, and the top level has one");
        all.resize(2);
        for (int k = 0; k < 3; ++k) ++now, store.begin(now, now - 1), turn(), store.balance(true);
        check(store.left(TileStore::Pages) == 2 && store.balance(false) == 1, "detail rises again when there are anchors");
    };
    play(true), play(false);
}

// Retiring a leaf unlinks both owners. Map readers can keep its CPU data
// alive, and a frame can still hold its slots after that data is gone.
static void retirement(bool trade) {
    struct Leaf : TileStore::Tile { std::shared_ptr<int> life = std::make_shared<int>(); };
    TileStore::Setup s;
    s[TileStore::Trees] = {2};
    s[TileStore::Grass] = {1};
    TileStore store(s, [](TileStore::Tile& t) { t.needs = 1, t.bytes = 100; }, 0);
    if (trade) store.trade(2);
    const auto add = [&](uint64_t key) -> Leaf& {
        auto t = std::make_unique<Leaf>();
        t->pool = TileStore::Trees;
        return static_cast<Leaf&>(store.add(key, std::move(t)));
    };
    auto& leaf = add(1);
    auto& root = add(2);
    root.always = root.top = true;
    std::weak_ptr<int> reader = leaf.life;
    const auto put = [](TileStore::Tile&) {};
    const auto send = [&] { store.send(put, [] { return false; }); };
    const auto ask = [&](Leaf& t) {
        store.walk();
        store.want(root, nullptr);
        store.want(t, &root);
        store.ask();
    };
    store.begin(1, 0);
    ask(leaf);
    check(!store.reweigh(leaf, 150), "updated a queued tile");
    check(!store.retire(1), "retired a queued job");
    store.work(2);
    send();
    store.wantGrass(leaf, 1);
    store.askGrass(put);
    const int slot = leaf.slot;
    check(slot >= 0 && leaf.small == 0, "missing initial tree or grass slot");
    check(store.reweigh(leaf, 150) && store.held() == 250 && leaf.bytes == 150 &&
          store.of(TileStore::Trees)[slot] == &leaf && store.of(TileStore::Grass)[0] == &leaf,
          "resident update changed slots or lost its memory charge");

    store.begin(2, 0);
    send();
    ask(leaf);
    store.wantGrass(leaf, 1);
    if (trade) store.wantGrass(root, 10);
    store.askGrass(put);
    check((leaf.small < 0) == trade, "grass trade did not wait for the old frame");
    store.begin(3, 0);
    check(!store.retire(1), "retired a recently shown tile");
    send();
    store.walk();
    store.ask();

    store.begin(4, 1);
    store.pin(true);
    check(!store.retire(2), "retired a permanent root");
    check(store.retire(1) && !store.retire(1) && !store.find(1), "retired leaf still indexed");
    check(store.held() == 100 && !store.of(TileStore::Trees)[slot] && !store.of(TileStore::Grass)[0],
          "retired leaf still counted or owns a slot");
    send();
    store.work(0); // drain discarded tiles deterministically without worker threads
    check(!reader.expired(), "lost data while a map reader held it");
    store.pin(false);
    send();
    store.work(0);
    check(reader.expired(), "retired data survived the last reader");

    auto& replacement = add(1);
    ask(replacement);
    store.work(1);
    send();
    check(replacement.made && replacement.slot < 0, "reused a slot while a frame still held it");
    store.begin(5, 4);
    send();
    ask(replacement);
    store.wantGrass(replacement, 1);
    store.askGrass(put);
    check(replacement.slot == slot && replacement.small == 0 && store.of(TileStore::Grass)[0] == &replacement,
          "replacement did not recover both slots");
    check(!store.retire(1, true), "replaced a tile during its active walk");
    store.begin(6, 4);
    check(store.retire(1, true), "could not replace the previous frame's provisional tile");
    auto& complete = add(1);
    ask(complete);
    store.work(1);
    send();
    check(complete.made && complete.slot < 0, "replacement overwrote an in-flight slot");
    store.begin(7, 6);
    send();
    ask(complete);
    store.wantGrass(complete, 1);
    store.askGrass(put);
    check(complete.slot == slot && complete.small == 0, "replacement failed to reacquire released slots");
}

int main() {
    retirement(false);
    retirement(true);
    anchors();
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
    // The window rests or is hidden, and other programs need memory again.
    w.store.limit(uint64_t(1) << 40), fly(0), settle();
    if (w.reader.valid()) w.reader.wait();
    w.store.pin(false);
    const uint64_t full = w.store.held();
    w.store.limit(1), w.store.rest();
    check(w.store.held() < full && w.store.count() == w.store.wanted().size() && w.settled(), "tiles out of use go without a frame, and no others");
    w.reader = {}, w.frame();
    check(w.settled(), "the next frame has all that it had before");
    if (w.reader.valid()) w.reader.wait();
    printf("%llu tiles made, %llu of them again, at most %.0f MB, %zu wanted at rest\ntile store ok\n", (unsigned long long)w.store.started, (unsigned long long)w.store.again, double(most) * 1e-6, wanted);
}
