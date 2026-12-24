// The table that decides which tiles stay in memory, see residency.h. Without
// an argument this checks the rules. `flights` replays paths of a camera over
// the planet and counts the tiles that have to be made again and how long tiles
// are waited for, with this table and with the rule of today.
#include "residency_calls.h"
#include "../src/apps/ray/focus.h"
#include "../src/apps/ray/ground_split.h"
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <thread>

using Handle = Residency::Handle;
using State = Residency::State;
using What = Residency::What;
using Want = Residency::Want;
using Order = Residency::Order;
using Setup = Residency::Setup;
constexpr uint32_t plenty = 1000;
static void check(bool ok, const char* what) { if (!ok) fail(what); }

// ---- The rules

static Setup setup(uint32_t entries, uint32_t number, std::array<Residency::Limit, Residency::pools> video, uint64_t system, uint32_t first = 1) { return {entries, number, video, system, first}; }
static Want wish(uint64_t key, float rank, uint32_t bytes = 100, uint32_t flags = 0, Handle parent = {}, uint32_t pool = 0, uint32_t units = 1) { return {key, {}, parent, rank, pool, bytes, units, flags}; }

// A table in which everything is made at once.
struct Small {
    Residency t;
    uint64_t now = 0, done = 0;
    std::vector<Order> orders;
    explicit Small(const Setup& s) : t(s) {}
    // A frame that asks for these. The card is `lag` frames behind.
    void frame(std::vector<Want>& w, uint64_t lag = 1) {
        ++now;
        done = std::max(done, now - std::min(now, lag));
        check(t.begin(now, done), "begin");
        t.want(w.data(), w.size());
        orders.clear();
        t.plan(100, 100, orders, 64);
        for (const auto& o : orders) if (o.what == What::Make) check(t.made(o.at, o.bytes, o.units), "made");
    }
    int count(What what) const { return int(std::count_if(orders.begin(), orders.end(), [&](auto& o) { return o.what == what; })); }
    bool gave(What what, uint64_t key) const { return std::any_of(orders.begin(), orders.end(), [&](auto& o) { return o.what == what && o.key == key; }); }
};

static void rules() {
    using W = std::vector<Want>;
    { // Time alone drops nothing. When room is needed, the one out of use for longest goes.
        Small s(setup(16, 0, {{{3}}}, 400));
        W a{wish(1, 1)}, b{wish(2, 1)}, c{wish(3, 1)}, d{wish(4, 1)}, e{wish(5, 1)}, nobody;
        for (auto* w : {&a, &b, &c}) s.frame(*w), s.frame(*w);
        for (int k = 0; k < 5000; ++k) s.frame(nobody), check(s.orders.empty(), "nothing is dropped because time has passed");
        s.frame(d), check(s.count(What::Make) == 1 && s.orders.size() == 1, "there is room in system memory");
        s.frame(d), check(s.gave(What::Leave, 1) && s.gave(What::Send, 4) && !s.count(What::Forget), "video memory drops the oldest, and its copy stays");
        s.frame(e), check(s.gave(What::Forget, 1) && s.gave(What::Make, 5), "system memory drops the oldest");
        s.frame(a), check(a[0].at.version && s.gave(What::Forget, 2), "a tile that comes back is a new one");
    }
    { // Rank decides who is served first. A wanted tile gives way to none.
        Small s(setup(16, 0, {{{2}}}, 1000));
        W w{wish(1, 4), wish(2, 8), wish(3, 4.5f)}, v{wish(1, 4), wish(2, 8)};
        for (int k = 0; k < 4; ++k) s.frame(w);
        check(s.t.state(w[0].at) == State::System && s.t.state(w[2].at) == State::Video, "the lowest rank waits");
        w[0].rank = 1000;
        for (int k = 0; k < 4; ++k) s.frame(w), check(s.orders.empty(), "and goes on waiting, whatever its rank, as long as the others are wanted");
        v[0].at = w[0].at, v[1].at = w[1].at;
        s.frame(v, 3), check(s.orders.empty() && s.t.state(w[2].at) == State::Leaving, "a tile that a frame may read keeps its place");
        s.frame(v, 3), check(!s.count(What::Send), "also in the frame after it");
        s.frame(v, 3), check(s.gave(What::Leave, 3) && s.gave(What::Send, 1), "and then gives it to the one that waits");
    }
    { // With trade, a wanted tile gives way to one that counts clearly more.
        Small s(setup(16, 0, {{{2}}}, 1000));
        s.t.trade(1.25f);
        W w{wish(1, 4), wish(2, 8), wish(3, 4.5f)};
        for (int k = 0; k < 4; ++k) s.frame(w);
        w[0].rank = 5;
        for (int k = 0; k < 4; ++k) s.frame(w), check(s.orders.empty(), "tiles of about the same rank do not take turns");
        w[0].rank = 6;
        for (int k = 0; k < 6; ++k) s.frame(w);
        check(s.t.state(w[0].at) == State::Video && s.t.state(w[2].at) == State::System, "the one that counts more has taken the place");
        w[0].rank = 4.5f;
        for (int k = 0; k < 6; ++k) s.frame(w), check(s.orders.empty(), "and the other does not come back at the same rank");
        w[2].rank = 6;
        for (int k = 0; k < 6; ++k) s.frame(w);
        check(s.t.state(w[2].at) == State::Video, "but when it counts clearly more in turn");
    }
    { // Parents of what is shown give way to none.
        Small s(setup(16, 0, {{{3}}}, 1000));
        s.t.trade(1.25f);
        W w{wish(1, 0, 100, Residency::Held), wish(2, 0), wish(3, 1)};
        for (int k = 0; k < 3; ++k) w[2].flags = Residency::Shown, w[1].parent = w[0].at, w[2].parent = w[1].at, s.frame(w);
        w.push_back(wish(4, 100));
        s.frame(w), s.frame(w);
        check(s.t.state(w[0].at) == State::Video && s.t.state(w[1].at) == State::Video && s.t.state(w[2].at) == State::Leaving, "the shown tile goes, and not those above it");
    }
    { // An early tile takes what is left, and gives way to every wanted one, whatever their ranks.
        Small s(setup(16, 0, {{{3}}}, 1000));
        W w{wish(1, 1), wish(2, 1), wish(3, 9, 100, Residency::Early), wish(4, 8, 100, Residency::Early)};
        for (int k = 0; k < 4; ++k) s.frame(w);
        check(s.t.state(w[2].at) == State::Video && s.t.state(w[3].at) == State::System, "the third place goes to the early tile of the higher rank, and none gives way to another");
        W v{w[0], w[1], w[2], wish(5, 0)};
        s.frame(v), s.frame(v);
        check(s.gave(What::Leave, 3) && s.gave(What::Send, 5), "a wanted tile gets its place at once, since no frame reads it");
        for (int k = 0; k < 4; ++k) s.frame(v), check(s.orders.empty(), "and it does not come back while there is no room");
    }
    { // It is served after all wanted ones, and not at all where one of them waits.
        Residency t(setup(16, 0, {{{10}}}, 1000));
        std::vector<Order> o;
        W w{wish(1, 99, 100, Residency::Early), wish(2, 1, 100, 0, {}, 0, 9), wish(3, 1, 100, 0, {}, 0, 5)};
        t.begin(1, 0), t.want(w.data(), 3), t.plan(9, 9, o, 64);
        check(o.size() == 3 && o[2].key == 1, "it is made last");
        for (const auto& x : o) t.made(x.at, x.bytes, w[x.key - 1].units);
        t.begin(2, 1), t.want(w.data(), 3), o.clear(), t.plan(9, 9, o, 64);
        check(o.size() == 1 && o[0].what == What::Send && t.state(w[0].at) == State::System, "and gets nothing, though it would fit, in a pool where a wanted tile waits");
    }
    { // It holds no parent, and what the view wants counts, before it or after.
        Small s(setup(16, 0, {{{2}}}, 1000));
        W up{wish(1, 1)}, child{wish(2, 1, 100, Residency::Early | Residency::Shown | Residency::Held | Residency::Root)}, other{wish(3, 1), wish(4, 1)};
        s.frame(up), s.frame(up);
        child[0].parent = up[0].at;
        s.frame(child), s.frame(child);
        check(s.t.state(up[0].at) == State::Video && s.t.state(child[0].at) == State::Video, "both have a place");
        other.push_back(child[0]);
        s.frame(other), s.frame(other);
        check(s.t.state(other[0].at) == State::Video && s.t.state(other[1].at) == State::Video && s.t.state(up[0].at) == State::System, "neither it nor its parent keeps a place against a wanted tile");
        for (const bool first : {true, false}) {
            Small both(setup(16, 0, {{{1}}}, 1000));
            W w{wish(1, 1, 100, first ? uint32_t(Residency::Early) : 0u), wish(1, 1, 100, first ? 0u : uint32_t(Residency::Early)), wish(2, 9, 100, Residency::Early)};
            for (int k = 0; k < 4; ++k) both.frame(w);
            check(both.t.state(w[0].at) == State::Video && both.t.state(w[2].at) == State::System, "a tile that is wanted as well is no early one");
        }
    }
    { // It is made only below the limit of system memory.
        Small s(setup(16, 0, {{{9}}}, 250));
        W w{wish(1, 1), wish(2, 1), wish(3, 9, 100, Residency::Early)}, nobody;
        for (int k = 0; k < 3; ++k) s.frame(w);
        check(s.t.state(w[2].at) == State::Asked && s.t.totals().system == 200, "the limit holds for an early tile");
        W v{wish(3, 9, 100, Residency::Early)};
        for (int k = 0; k < 3; ++k) s.frame(v);
        check(s.t.state(v[0].at) == State::Video && s.t.totals().system <= 250, "and the oldest out of use makes room for it");
    }
    { // Roots stay when nobody asks for them.
        Small s(setup(16, 0, {{{3}}}, 300));
        W w{wish(1, 0, 100, Residency::Root), wish(2, 0), wish(3, 1)}, far{wish(5, 1), wish(6, 1), wish(7, 1)};
        for (int k = 0; k < 2; ++k) s.frame(w);
        for (int k = 0; k < 5; ++k) s.frame(far);
        check(s.t.state(w[0].at) == State::Video && s.t.state(w[1].at) == State::Stale, "a root stays, and the others go");
    }
    { // With next to no memory, all that is wanted is made and sent. Nothing more is kept.
        Small s(setup(200, 0, {{{100}}}, 1));
        W w, v;
        for (uint64_t k = 1; k <= 60; ++k) w.push_back(wish(k, float(k))), v.push_back(wish(100 + k, float(k)));
        for (int k = 0; k < 4; ++k) s.frame(w);
        check(std::all_of(w.begin(), w.end(), [&](auto& x) { return s.t.state(x.at) == State::Video; }), "the limit holds back no wanted tile");
        for (int k = 0; k < 6; ++k) s.frame(v);
        check(std::all_of(v.begin(), v.end(), [&](auto& x) { return s.t.state(x.at) == State::Video; }) && s.t.totals().system == 6000, "and those out of use are gone");
    }
    { // An old handle is noticed, also one of another table.
        Small s(setup(4, 7, {{{10}}}, 1000)), other(setup(4, 8, {{{10}}}, 1000));
        W w{wish(1, 1)}, v{wish(1, 1)};
        s.frame(w), other.frame(v);
        const auto old = w[0].at;
        check(s.t.state(old) == State::System && other.t.state(old) == State::Stale && !other.t.invalidate(old), "a handle of another table is refused");
        check(s.t.invalidate(old) && !s.t.invalidate(old) && s.t.state(old) == State::Stale, "an invalidated handle is refused");
        s.frame(w);
        check(w[0].at.place == old.place && w[0].at.version != old.version && s.t.state(old) == State::Stale, "its entry serves again, with another version");
        for (int k = 0; k < 70000; ++k) {
            check(s.t.invalidate(w[0].at), "invalidate");
            s.frame(w);
            if (s.t.state(old) != State::Stale) fail("an old handle is valid again after " + std::to_string(k + 2) + " versions");
        }
        check(!s.t.begin(s.now, 0) && !s.t.begin(s.now + 1, s.now + 1) && !s.t.begin(1ull << 31, 0), "frames only go forward");
    }
    { // An entry whose versions are used up is never used again.
        Small s(setup(2, 0, {{{10}}}, 1000, ~0u - 1));
        W w{wish(1, 1)};
        std::vector<Handle> seen;
        for (int k = 0; k < 4; ++k) {
            s.frame(w), check(w[0].at.version, "four versions are left in two entries");
            for (const auto h : seen) check(h.place != w[0].at.place || h.version != w[0].at.version, "a handle is given out twice");
            seen.push_back(w[0].at);
            check(s.t.invalidate(w[0].at), "invalidate");
        }
        s.frame(w), check(!w[0].at.version && !s.t.totals().entries, "then the table is full, and empty");
    }
    { // Pools do not touch each other, and share system memory.
        Small s(setup(16, 0, {{{2}, {10}}}, 700));
        W ground{wish(1, 1), wish(2, 1)}, forest{wish(3, 5, 100, 0, {}, 1, 6), wish(4, 5, 100, 0, {}, 1, 4)}, more{wish(5, 9, 300, 0, {}, 1, 5)}, nobody;
        for (auto* w : {&ground, &forest, &nobody}) s.frame(*w), s.frame(*w);
        s.frame(more), check(s.orders.size() == 1 && s.gave(What::Make, 5), "there is room in system memory");
        s.frame(more), check(s.gave(What::Leave, 3) && s.count(What::Leave) == 1 && s.gave(What::Send, 5), "pages come from the pool of pages, although slots are out of use for longer");
        const auto sum = s.t.totals();
        check(sum.units[0] == 2 && sum.units[1] == 9 && sum.system == 700, "each pool counts its own units");
        W last{wish(6, 9, 100, 0, {}, 1, 1)}, bad{wish(7, 1, 100, 0, {}, Residency::pools)};
        s.frame(last), check(s.gave(What::Forget, 1) && s.gave(What::Leave, 1), "system memory drops the oldest of all pools");
        s.frame(bad), check(!bad[0].at.version && s.orders.empty(), "a pool that does not exist gets nothing");
    }
    { // No tile is dropped in vain.
        Small s(setup(16, 0, {{{0}, {10}}}, 1000));
        W w{wish(1, 1, 100, 0, {}, 1, 3), wish(2, 8, 100, 0, {}, 1, 7), wish(3, 4, 100, 0, {}, 1, 5)};
        for (int k = 0; k < 6; ++k) s.frame(w), check(!s.count(What::Leave), "what goes would not be enough, so nothing goes");
        check(s.t.state(w[0].at) == State::Video && s.t.state(w[2].at) == State::System, "the smaller one keeps its place");
        W large{wish(4, 99, 100, 0, {}, 1, 11)};
        s.frame(large), s.frame(large), check(!s.count(What::Leave), "nothing goes for a tile that is larger than its pool");
    }
    { // A plan before want sends by what the last frame wanted.
        Residency t(setup(16, 0, {{{1}}}, 1000));
        std::vector<Order> o;
        W w{wish(1, 1)}, v{wish(2, 1)};
        const auto plan = [&](uint32_t sends, uint32_t makes) { return o.clear(), t.plan(sends, makes, o, 16), o.size(); };
        t.begin(1, 0), t.want(w.data(), 1);
        check(plan(0, 9) == 1 && o[0].what == What::Make, "the tile is made");
        t.begin(2, 0), t.made(o[0].at, 100, 1);
        check(plan(9, 0) == 1 && o[0].what == What::Send && t.state(w[0].at) == State::Video, "a tile made before the walk can be drawn in it");
        t.want(v.data(), 1), check(plan(0, 9) == 1 && o[0].what == What::Make, "the camera has moved on");
        t.begin(3, 1), t.made(o[0].at, 100, 1);
        check(!plan(9, 0) && t.state(w[0].at) == State::Leaving, "frame 2 has written the place, though it did not ask for the tile");
        t.want(v.data(), 1);
        t.begin(4, 2), check(plan(9, 0) == 2 && o[0].what == What::Leave && o[1].what == What::Send, "when frame 2 is done the place is free");
        t.begin(6, 5), check(!plan(9, 9), "without a want nothing is known, and nothing is done");
    }
    { // A pool can also limit the number of tiles, and a tile without units needs no place.
        Small s(setup(16, 0, {{{100, 2}}}, 1000));
        W w{wish(1, 3, 100, 0, {}, 0, 1), wish(2, 2, 100, 0, {}, 0, 1), wish(3, 1, 100, 0, {}, 0, 1), wish(4, 1, 100, 0, {}, 0, 0)}, v{wish(5, 1, 100, 0, {}, 0, 1)};
        for (int k = 0; k < 4; ++k) s.frame(w);
        check(s.t.state(w[2].at) == State::System && s.t.state(w[3].at) == State::Video && s.t.totals().tiles[0] == 2, "two tiles at most, and those without units do not count");
        s.frame(v), s.frame(v);
        check(s.count(What::Leave) == 1 && s.gave(What::Send, 5), "one place comes free for the next");
    }
    { // Nothing to make, only some pools, and less memory than before.
        Residency t(setup(16, 0, {{{4}, {4}}}, 1000));
        std::vector<Order> o;
        W w{wish(1, 1, 0, Residency::Copy), wish(2, 1, 0, Residency::Copy, {}, 1), wish(3, 1, 400)}, nobody;
        t.begin(1, 0), t.want(w.data(), 3), t.plan(9, 9, o, 16, 1);
        check(o.size() == 2 && o[0].what == What::Send && o[0].key == 1 && o[1].what == What::Make, "a copy is sent at once, into the pools that are named");
        t.made(o[1].at, 400, 1), t.limit(300), o.clear(), t.plan(9, 9, o, 16);
        check(o.size() == 2 && t.totals().system == 400, "a wanted tile stays when memory gets short");
        t.begin(2, 1), t.want(nobody.data(), 0), o.clear(), t.plan(9, 9, o, 16);
        check(t.totals().system <= 300, "and goes when nobody wants it");
    }
}

// ---- Chance

// Any order of calls, with the books of the caller beside it.
static void chance(uint32_t seed, int frames) {
    std::mt19937 r(seed);
    const auto upTo = [&](uint32_t n) { return uint32_t(r() % n); };
    const auto one = [&] { return float(r() % 10000) / 10000; };
    const Setup small = setup(40 + upTo(300), upTo(256), {{{20 + upTo(60)}, {100 + upTo(400), 5 + upTo(30)}, {0}, {5}}}, 8000 + upTo(60000));
    const bool early = seed % 2;
    Caller c(small, 3 + upTo(200));
    if (seed % 3) c.table.trade(1 + one());
    struct Job { Handle at; uint64_t key; uint32_t bytes, units; };
    std::vector<Job> jobs;
    std::vector<Job> old;
    uint64_t done = 0;
    uint32_t middle = 0;
    for (uint64_t now = 1; now <= uint64_t(frames); ++now) {
        if (upTo(3)) done = std::max(done, now - 1 - std::min<uint64_t>(now - 1, upTo(5)));
        c.begin(now, done);
        if (early && upTo(8)) c.plan(upTo(12), 0, 1 + upTo(15));
        if (!upTo(40)) c.table.limit(4000 + upTo(70000));
        if (!upTo(60)) middle = upTo(1300);
        std::vector<Want> wants;
        const uint32_t count = upTo(150);
        for (uint32_t k = 0; k < count; ++k) {
            const uint64_t key = 1 + (upTo(4) ? middle + upTo(120) : upTo(1400));
            float rank = one() * 100;
            if (!upTo(50)) rank = std::array<float, 5>{NAN, INFINITY, -INFINITY, -1, std::numeric_limits<float>::denorm_min()}[upTo(5)];
            // Most ground takes a slot, and forest up to 30 pages. Pool 2 has no room at all.
            const uint32_t pool = uint32_t(key % 9 == 8 ? 2 + key / 9 % 2 : key % 2);
            Want w = wish(key, rank, 20 + upTo(200), key < 5 ? uint32_t(Residency::Root) : 0u, {}, pool, pool == 1 ? upTo(30) : 1);
            const auto it = c.tiles.find(key);
            if (it != c.tiles.end() && c.state(key) == State::Video && upTo(2)) w.flags |= Residency::Shown;
            if (!upTo(3)) w.flags = Residency::Early;
            // Numbers are the keys of a tree with four children each.
            if (const auto p = c.tiles.find(key / 4); p != c.tiles.end()) w.parent = p->second.at;
            wants.push_back(w);
        }
        std::vector<uint64_t> shown;
        for (auto& w : wants) if (w.flags & Residency::Shown) shown.push_back(w.key);
        // Parents come before their children, as a walk finds them.
        std::stable_sort(wants.begin(), wants.end(), [](auto& a, auto& b) { return a.key < b.key; });
        c.want(wants);
        for (const uint64_t key : shown) c.draw(key);
        if (!upTo(4) && !c.tiles.empty()) {
            auto it = std::next(c.tiles.begin(), upTo(uint32_t(c.tiles.size())));
            const uint64_t key = it->first;
            old.push_back({it->second.at, key, 0, 0});
            c.invalidate(key);
            c.kept.erase(std::remove(c.kept.begin(), c.kept.end(), key), c.kept.end());
        }
        for (const auto& o : c.plan(upTo(12), upTo(40))) jobs.push_back({o.at, o.key, o.bytes, o.units});
        for (size_t k = 0; k < jobs.size();) {
            if (upTo(3)) { ++k; continue; }
            c.made(jobs[k].at, jobs[k].key, upTo(4) ? jobs[k].bytes : 20 + upTo(300), c.tiles.count(jobs[k].key) && upTo(4) ? jobs[k].units : 1 + upTo(40));
            old.push_back(jobs[k]), jobs[k] = jobs.back(), jobs.pop_back();
        }
        for (int k = 0; k < 3 && !old.empty(); ++k) { // no handle becomes valid again
            const auto& h = old[upTo(uint32_t(old.size()))];
            const auto it = c.tiles.find(h.key);
            const bool current = it != c.tiles.end() && it->second.at.place == h.at.place && it->second.at.version == h.at.version;
            if ((c.table.state(h.at) != State::Stale) != current) fail("an old handle is valid");
        }
    }
}

// Threads make tiles and hand them to the one that calls the table.
static void makers() {
    Caller c(setup(500, 0, {{{200}}}, 40000), 500);
    std::mutex lock;
    std::vector<Order> jobs, ready;
    bool stop = false;
    std::vector<std::thread> threads;
    for (int k = 0; k < 4; ++k)
        threads.emplace_back([&] {
            for (;;) {
                std::unique_lock hold(lock);
                if (stop) return;
                if (jobs.empty()) { hold.unlock(); std::this_thread::yield(); continue; }
                const auto o = jobs.back();
                jobs.pop_back();
                hold.unlock();
                // Here a tile would be made.
                hold.lock();
                ready.push_back(o);
            }
        });
    for (uint64_t now = 1; now <= 2000; ++now) {
        c.begin(now, now - 1);
        std::vector<Order> made;
        { std::lock_guard hold(lock); made.swap(ready); }
        for (const auto& o : made) c.made(o.at, o.key, o.bytes, o.units);
        std::vector<Want> wants;
        for (uint64_t k = 0; k < 100; ++k) wants.push_back(wish(1 + now / 3 + k, float(k)));
        c.want(wants);
        const auto more = c.plan(20, 50);
        std::lock_guard hold(lock);
        jobs.insert(jobs.end(), more.begin(), more.end());
    }
    { std::lock_guard hold(lock); stop = true; }
    for (auto& t : threads) t.join();
}

// ---- Flights over the planet

using namespace land_math;
using parametric::Planet;
using Tile = Planet::Tile;
static uint64_t keyOf(const Tile& t) { return uint64_t(t.face) << 61 | uint64_t(t.level) << 56 | uint64_t(t.x) << 28 | uint64_t(t.z); }

// What the walk needs of a tile, as in tests/ground_split.cpp. Kept for all flights.
struct Box { bool coast; Vec origin; QVector3D axis[3], lo, hi; };
class Boxes {
  public:
    explicit Boxes(const Planet& p) : planet(p) {}
    const Box& at(const Tile& t) {
        {
            std::lock_guard hold(lock);
            if (const auto it = made.find(keyOf(t)); it != made.end()) return *it->second;
        }
        const auto g = planet.surface(t);
        auto n = std::make_unique<Box>();
        n->coast = g.low == float(planet.seaLevel()) && g.high > g.low, n->origin = g.origin;
        const Vec up = unit(g.origin), z = unit(cross({g.point[64][0] - g.point[0][0], g.point[64][1] - g.point[0][1], g.point[64][2] - g.point[0][2]}, up));
        n->axis[0] = narrow(cross(up, z)), n->axis[1] = narrow(up), n->axis[2] = narrow(z);
        n->lo = QVector3D(1e30f, 1e30f, 1e30f), n->hi = -n->lo;
        for (const auto& p : g.point)
            for (int k = 0; k < 3; ++k) {
                const float along = QVector3D::dotProduct(narrow(p), n->axis[k]);
                n->lo[k] = std::min(n->lo[k], along), n->hi[k] = std::max(n->hi[k], along);
            }
        std::lock_guard hold(lock);
        return *made.emplace(keyOf(t), std::move(n)).first->second;
    }
    size_t count() const { return made.size(); }

  private:
    const Planet& planet;
    std::mutex lock;
    std::unordered_map<uint64_t, std::unique_ptr<Box>> made;
};

constexpr uint32_t tileBytes = 283000; // vertices and triangles of one tile of ground, ADR-022
constexpr uint32_t sendsEach = 40;     // tiles a frame, about what 3 ms are good for
constexpr size_t makesEach = 22;       // 8 threads, 6 ms a tile, 60 frames a second
constexpr uint32_t making = 4096;      // as in Ray, where all wait in one line

struct Ask { Tile tile; uint64_t parent; float rank; bool root, shown; };

// Who keeps the tiles of a flight.
struct Keeper {
    std::unordered_map<uint64_t, uint64_t> before; // how often each was made
    uint64_t makes = 0, again = 0, waits = 0, peak = 0;
    uint64_t shown = 0; // tiles
    double behind = 0;  // how many levels too coarse the picture is, on average over its pixels, summed over frames
    uint64_t longest = 0; // frames that a tile on more than 1 % of the picture stayed two levels or more too coarse
    uint64_t returns = 0;  // tiles that were wanted all the time, left the card and came back within 600 frames
    uint64_t unsettled = 0; // frames in which a tile was missing
    virtual ~Keeper() = default;
    virtual void begin(uint64_t now) = 0;
    virtual bool ready(uint64_t key) = 0;
    virtual void end(std::vector<Ask>& asks) = 0;
    void count(uint64_t key) { ++makes, again += before[key]++ > 0; }
};

// The table, driven by a caller that checks each order.
struct ByTable : Keeper {
    Caller c;
    std::vector<Order> jobs;
    std::unordered_map<uint64_t, float> ranks;
    uint64_t done = 0;
    bool early; // sends at the start of a frame, as Ray does
    std::unordered_map<uint64_t, uint64_t> left; // when a tile that is wanted lost its place
    std::unordered_map<uint64_t, std::pair<uint64_t, bool>> there; // the last frame that asked, and whether it was there
    bool trades;
    ByTable(uint64_t slotsOfGround, uint64_t system, bool atStart, float trade = 0) : c(setup(40000, 1, {{{uint32_t(slotsOfGround)}}}, system), 4096), early(atStart), trades(trade > 0) { if (trades) c.table.trade(trade); }
    void begin(uint64_t now) override {
        done = std::max(done, now - std::min<uint64_t>(now, 1 + now / 97 % 4)); // the card is 1 to 4 frames behind
        c.begin(now, done);
        // A thread takes what counts most at that moment.
        std::sort(jobs.begin(), jobs.end(), [&](auto& a, auto& b) { const float x = ranks[a.key], y = ranks[b.key]; return x != y ? x > y : a.key < b.key; });
        const size_t n = std::min(makesEach, jobs.size());
        for (size_t k = 0; k < n; ++k) c.made(jobs[k].at, jobs[k].key, jobs[k].bytes, jobs[k].units);
        jobs.erase(jobs.begin(), jobs.begin() + std::ptrdiff_t(n));
        if (early) c.plan(sendsEach, 0);
    }
    bool ready(uint64_t key) override { return c.state(key) == State::Video; }
    void end(std::vector<Ask>& asks) override {
        // Parents come before their children, as the walk finds them.
        std::vector<Want> wants;
        wants.reserve(asks.size());
        for (const auto& a : asks) {
            const uint64_t key = keyOf(a.tile);
            ranks[key] = a.rank;
            Handle parent{};
            if (const auto it = c.tiles.find(a.parent); a.parent && it != c.tiles.end()) parent = it->second.at;
            // As in LiveLand: coarse tiles first, and the four of a parent together, since
            // only all four can show. With trade, rank decides who stays.
            const float together = a.parent ? ranks[a.parent] : a.rank;
            wants.push_back(wish(key, trades ? a.rank : float(a.tile.level) + together / (1 + together), tileBytes, (a.root ? Residency::Root : 0u) | (a.shown ? Residency::Shown : 0u), parent));
        }
        c.want(wants);
        for (const auto& a : asks) if (a.shown) c.draw(keyOf(a.tile));
        for (const auto& o : c.plan(early ? 0 : sendsEach, making)) jobs.push_back(o), count(o.key);
        peak = std::max(peak, c.system);
        for (const auto& a : asks) {
            const uint64_t key = keyOf(a.tile);
            const bool is = c.state(key) == State::Video;
            auto& [when, was] = there[key];
            if (when + 1 != c.now) left.erase(key); // nobody wanted it in between
            else if (was && !is) left[key] = c.now;
            else if (!was && is)
                if (const auto it = left.find(key); it != left.end()) returns += c.now - it->second < 600, left.erase(it);
            when = c.now, was = is;
        }
    }
};

// The rules of LiveLand::update, take and drop for ground.
struct ByAge : Keeper {
    struct Node { uint64_t key; int level; float rank; uint64_t used = 0; int slot = -1; bool made = false, ready = false; };
    std::unordered_map<uint64_t, std::unique_ptr<Node>> nodes;
    std::vector<Node*> owners, jobs;
    uint64_t now = 0;
    explicit ByAge(uint64_t count) : owners(size_t(count)) {}
    void begin(uint64_t frame) override {
        now = frame;
        std::sort(jobs.begin(), jobs.end(), [](auto* a, auto* b) { return a->rank != b->rank ? a->rank > b->rank : a->key < b->key; });
        const size_t n = std::min(makesEach, jobs.size());
        for (size_t k = 0; k < n; ++k) jobs[k]->made = true, count(jobs[k]->key);
        jobs.erase(jobs.begin(), jobs.begin() + std::ptrdiff_t(n));
        jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](Node* j) { return j->used + 30 < now && nodes.erase(j->key); }), jobs.end());
        std::vector<Node*> wait;
        for (auto& [key, j] : nodes) if (!j->ready && j->used + 2 >= now && j->made) wait.push_back(j.get());
        // Those of one level come in any order, as from the map in LiveLand.
        std::sort(wait.begin(), wait.end(), [](auto* a, auto* b) { return a->level != b->level ? a->level > b->level : a->key * 0x9e3779b97f4a7c15u < b->key * 0x9e3779b97f4a7c15u; });
        if (wait.size() > sendsEach) wait.resize(sendsEach);
        for (auto* j : wait) {
            int best = -1;
            for (size_t i = 0; i < owners.size(); ++i) {
                if (!owners[i]) { best = int(i); break; }
                if (owners[i]->used + 5 < now && (best < 0 || owners[i]->used < owners[size_t(best)]->used)) best = int(i);
            }
            if (best < 0) break;
            if (auto* o = owners[size_t(best)]) o->slot = -1, o->ready = false;
            owners[size_t(best)] = j, j->slot = best, j->ready = true;
        }
    }
    bool ready(uint64_t key) override { const auto it = nodes.find(key); return it != nodes.end() && it->second->ready; }
    void end(std::vector<Ask>& asks) override {
        for (const auto& a : asks) {
            auto& n = nodes[keyOf(a.tile)];
            if (!n) n = std::make_unique<Node>(Node{keyOf(a.tile), a.tile.level, a.rank}), jobs.push_back(n.get());
            n->used = now, n->rank = a.rank;
        }
        if (now % 64) return;
        size_t held = 0;
        for (const auto& [key, n] : nodes) held += n->made;
        peak = std::max(peak, uint64_t(held) * tileBytes);
        for (auto it = nodes.begin(); it != nodes.end();) {
            auto& n = *it->second;
            if (n.used + 1200 >= now || !n.made) { ++it; continue; }
            if (n.slot >= 0) owners[size_t(n.slot)] = nullptr;
            it = nodes.erase(it);
        }
    }
};

struct Pose { Vec eye, to; }; // in the world, and where it looks
struct Flight { const char* name; int frames; uint64_t room; std::function<Pose(int)> at; };

// The walk through the tree of ground, as LiveLand::visit does it.
struct Walk {
    Boxes& boxes;
    Keeper& keeper;
    ground_split::View view;
    Vec eye{};
    uint64_t now = 0;
    bool waits = false;
    std::unordered_map<uint64_t, uint64_t> split;
    std::vector<Ask> asks;
    double area = 0, coarse = 0; // of this frame
    std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> poor; // since when a large tile is far too coarse, and the last such frame
    static constexpr float film = .8f; // 24 mm behind a lens of 30

    float rank(const Tile& t, const Box& n) const { // as LiveLand::rank
        const double size = double(t.size()), away = std::sqrt(dot(to(n), to(n))) - .7 * size;
        const auto d = narrow(to(n));
        const float look = std::max(view.focus.at(d, float(.7 * size)), view.soon.at(d, float(.7 * size)));
        return float(size / std::max(away, .3 * size)) * 2 * look * look * view.magnified(d, float(.7 * size));
    }
    Vec to(const Box& n) const { return {n.origin[0] - eye[0], n.origin[1] - eye[1], n.origin[2] - eye[2]}; }
    bool ask(const Tile& t, uint64_t parent, bool root) {
        const bool is = keeper.ready(keyOf(t));
        asks.push_back({t, parent, rank(t, boxes.at(t)), root, false});
        if (!is) waits = true, ++keeper.waits;
        return is;
    }
    void visit(const Tile& t, size_t self) {
        const Box& n = boxes.at(t);
        const uint64_t key = keyOf(t);
        QVector3D middle = narrow(to(n));
        const float away = ground_split::outside(-middle, n.axis, n.lo, n.hi).length(), radius = (n.hi - n.lo).length() / 2;
        for (int k = 0; k < 3; ++k) middle += (n.lo[k] + n.hi[k]) / 2 * n.axis[k];
        const auto last = split.find(key);
        if (view.splits(t, n.coast, middle, radius, away, last != split.end() && last->second + 1 >= now)) {
            bool all = true;
            std::array<size_t, 4> at{};
            for (int i = 0; i < 4; ++i)
                if (!ground_split::hidden(t.child(i), eye)) at[size_t(i)] = asks.size(), all &= ask(t.child(i), key, false);
            if (all) {
                split[key] = now;
                for (int i = 0; i < 4; ++i)
                    if (at[size_t(i)]) visit(t.child(i), at[size_t(i)]);
                return;
            }
        }
        asks[self].shown = true, ++keeper.shown;
        if (!view.focus.covers(middle, radius)) return;
        // The share of the picture that it covers, about: its square, seen at a slant.
        const double size = double(t.size()), far = std::max(double(away), .3 * size), slant = std::abs(double(QVector3D::dotProduct(middle.normalized(), n.axis[1])));
        const double part = std::min(1., size * size * std::max(slant, .02) / (far * far * film * film * 1833 / 997));
        const double levels = std::clamp(std::log2(ground_split::fine * view.lens * size / std::max(double(away), 1.)), 0., double(t.level));
        area += part, coarse += part * levels;
        if (part <= .01 || levels < 2) return;
        auto& [from, latest] = poor[key];
        if (latest + 1 != now) from = now;
        latest = now, keeper.longest = std::max(keeper.longest, now - from + 1);
    }
    void frame(const Pose& p, float lines) {
        ++now;
        keeper.begin(now);
        eye = p.eye;
        view.pixel = film / lines, view.lens = std::max(1.f, 1 / view.pixel / 1500);
        const auto before = view.focus.forward;
        view.focus.forward = narrow(unit({p.to[0] - eye[0], p.to[1] - eye[1], p.to[2] - eye[2]}));
        view.focus.right = QVector3D::crossProduct(view.focus.forward, narrow(unit(eye))).normalized();
        view.focus.down = QVector3D::crossProduct(view.focus.forward, view.focus.right);
        view.focus.corner = .5f * film * std::hypot(1.f, 1833.f / 997), view.focus.edge = .5f;
        view.soon = now > 1 ? view.focus.leading(before, 18) : view.focus; // .3 seconds ahead
        asks.clear(), waits = false, area = coarse = 0;
        for (int face = 0; face < 6; ++face) {
            const Tile whole{face, Planet::levels - 1, 0, 0};
            if (ground_split::hidden(whole, eye)) continue;
            const size_t self = asks.size();
            if (ask(whole, 0, true)) visit(whole, self);
        }
        keeper.unsettled += waits;
        if (area > 0) keeper.behind += coarse / area;
        view.share = ground_split::coastShare(view.share, int(asks.size()), waits);
        keeper.end(asks);
    }
};

static int flights(uint64_t system) {
    parametric::PlanetSpec spec;
    spec.landforms = "plates", spec.sea = .71;
    const Planet planet = planetOf(spec);
    const LandFrame home = LandFrame::above(planet.home());
    const Vec side = unit(cross(unit(planet.home()), {0, 1, 0}));
    const LandFrame far = LandFrame::above({-planet.home()[0] * .6 + side[0] * Planet::radius * .8, -planet.home()[1] * .6 + side[1] * Planet::radius * .8, -planet.home()[2] * .6 + side[2] * Planet::radius * .8});
    // Along the ground from a place, at a height over it, and looking ahead.
    const auto over = [&](const LandFrame& f, double z, double high, double turn) {
        const Vec flat = f.toWorld({0, 0, float(z)});
        const Vec up = unit(flat);
        const double r = Planet::radius + std::max(planet.height(flat, 2), planet.seaLevel()) + high;
        const Vec eye{up[0] * r, up[1] * r, up[2] * r}, ahead = f.toWorld({float(1000 * std::sin(turn)), 0, float(z - 1000 * std::cos(turn))});
        const double s = (r - high * .1) / std::sqrt(dot(ahead, ahead));
        return Pose{eye, {ahead[0] * s, ahead[1] * s, ahead[2] * s}};
    };
    const auto there = [](int f, int half) { return f < half ? f : 2 * half - f; }; // and back
    constexpr uint64_t all = ground_split::room;
    const std::vector<Flight> list{
        {"walk, 45 s out and back", 5400, all, [&](int f) { return over(home, -1.4 / 60 * there(f, 2700), 1.8, f < 2700 ? 0 : M_PI); }},
        {"flight, 60 s out and back", 7200, all, [&](int f) { return over(home, -150. / 60 * there(f, 3600), 300, f < 3600 ? 0 : M_PI); }},
        {"three turns on the spot", 5400, all, [&](int f) { return over(home, 0, 100, 2 * M_PI * f / 1800); }},
        {"jump around the planet and back", 5400, all, [&](int f) { return over(f < 1800 || f >= 3600 ? home : far, 0, 100, 0); }},
        {"flight with a third of the room", 7200, all / 3, [&](int f) { return over(home, -150. / 60 * there(f, 3600), 300, f < 3600 ? 0 : M_PI); }},
    };
    Boxes boxes(planet);
    // The same flight for the rule of today and for the table, with as much memory
    // as that rule took at most and with what is asked for.
    std::vector<std::string> said(list.size());
    std::vector<std::thread> pool;
    for (size_t i = 0; i < list.size(); ++i)
        pool.emplace_back([&, i] {
            const auto& f = list[i];
            const auto fly = [&](Keeper& k) {
                Walk w{boxes, k, {}, {}, 0, false, {}, {}, 0, 0, {}};
                for (int n = 0; n < f.frames; ++n) w.frame(f.at(n), 2160);
            };
            ByAge age(f.room);
            fly(age);
            const uint64_t same = std::max(age.peak, f.room * tileBytes);
            char line[512];
            const auto row = [&](const char* who, const Keeper& k) {
                std::snprintf(line, sizeof line, "%-33s %-28s made %5llu, again %5llu, waited for %7llu tiles x frames, in %4llu frames, %4.0f shown, %.4f levels too coarse, two or more for up to %4llu frames, at most %5.2f GB, %llu gave way and came back\n", f.name, who, (unsigned long long)k.makes, (unsigned long long)k.again, (unsigned long long)k.waits, (unsigned long long)k.unsettled, double(k.shown) / f.frames, k.behind / f.frames, (unsigned long long)k.longest, double(k.peak) * 1e-9, (unsigned long long)k.returns);
                said[i] += line;
            };
            row("after 1,200 frames", age);
            for (const uint64_t memory : {same, system}) {
                ByTable table(f.room, memory, true);
                fly(table);
                row(memory == same ? "table, same memory" : "table, as asked", table);
            }
            for (const float times : {1.25f, 1.5f, 2.f}) {
                ByTable table(f.room, system, true, times);
                fly(table);
                row(("trade at " + std::to_string(times).substr(0, 4)).c_str(), table);
            }
        });
    for (auto& t : pool) t.join();
    for (const auto& s : said) printf("%s", s.c_str());
    printf("%zu tiles of the planet\n", boxes.count());
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "flights") return flights(argc > 2 ? uint64_t(std::atof(argv[2]) * 1e9) : 2000000000);
    rules();
    makers();
    for (uint32_t seed = 1; seed <= 40; ++seed) chance(seed, 1500);
    printf("residency ok\n");
}
