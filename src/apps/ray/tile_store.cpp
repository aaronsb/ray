#include "tile_store.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iterator>
#include <utility>
#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace {
constexpr uint32_t entries = 1 << 16;
constexpr uint64_t staleJob = 30; // frames
// What the system could give to programs, in bytes, or 0 if it does not say.
uint64_t available() {
    unsigned long long kib = 0;
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[128];
        while (std::fgets(line, sizeof line, f) && std::sscanf(line, "MemAvailable: %llu", &kib) != 1) {}
        std::fclose(f);
    }
    return kib * 1024;
}
} // namespace

TileStore::TileStore(const Setup& s, std::function<void(Tile&)> how, int count) : setup(s), make(std::move(how)), named(entries), places(entries), farsighted(std::max(1, count / 2)) {
    clear();
    for (int i = 0; i < count; ++i) threads.emplace_back([this] { run(); });
}

TileStore::~TileStore() {
    {
        std::lock_guard hold(lock);
        stop = true;
    }
    wake.notify_all();
    for (auto& t : threads) t.join();
}

void TileStore::clear() {
    { // Only tiles in work have to be waited for.
        std::unique_lock hold(lock);
        for (auto* t : line) t->busy = false;
        line.clear();
        done.wait(hold, [this] { return !making.load(std::memory_order_relaxed); });
        finished.clear(), trash.clear();
    }
    tiles.clear(), gone.clear(), asked.clear(), early.clear(), grass.clear(), fresh.clear();
    table = std::make_unique<Residency>(Residency::Setup{entries, 0, setup, allowed});
    table->trade(trading);
    std::fill(named.begin(), named.end(), nullptr);
    for (auto& p : places) p = {};
    const auto all = [](std::vector<uint32_t>& to, uint32_t count) {
        to.clear();
        while (count--) to.push_back(count);
    };
    for (uint32_t p = 0; p < Residency::pools; ++p) {
        all(unused[p], setup[p].units);
        owners[p].assign(std::min(setup[p].units, setup[p].tiles), nullptr);
    }
    all(anchors, uint32_t(owners[Pages].size()));
    demand = {}, open = 0, least = pinned = false, now = earlier = 0;
}

bool TileStore::resize(Pool p, uint32_t units) {
    if (units == setup[p].units) return false;
    setup[p].units = units;
    clear();
    return true;
}

// ---- Threads

bool TileStore::due() const {
    if (line.empty()) return false;
    return foresight < farsighted ||
           std::any_of(line.begin(), line.end(), [](auto* t) { return !t->early.load(std::memory_order_relaxed); });
}

TileStore::Tile* TileStore::best() {
    // What fills most of the view comes first.
    const auto it = std::max_element(line.begin(), line.end(), [](auto* a, auto* b) {
        const bool x = a->early.load(std::memory_order_relaxed), y = b->early.load(std::memory_order_relaxed);
        return x != y ? x : a->urgency.load(std::memory_order_relaxed) < b->urgency.load(std::memory_order_relaxed);
    });
    auto* t = *it;
    *it = line.back();
    line.pop_back();
    return t;
}

void TileStore::run() {
    std::unique_lock hold(lock);
    for (;;) {
        wake.wait(hold, [this] { return stop || due() || !trash.empty() || trim; });
        if (stop) return;
        if (trash.empty() && due()) {
            auto* t = best();
            const bool early = t->early.load(std::memory_order_relaxed);
            foresight += early;
            making.fetch_add(1, std::memory_order_relaxed);
            hold.unlock();
            make(*t);
            hold.lock();
            making.fetch_sub(1, std::memory_order_relaxed);
            finished.push_back(t);
            done.notify_all();
            foresight -= early;
            if (early) wake.notify_one();
            continue;
        }
        // To free a tile can take as long as to send one, so no frame waits for it.
        std::vector<std::unique_ptr<Tile>> old;
        old.swap(trash);
        [[maybe_unused]] const bool give = old.empty() && std::exchange(trim, false);
        hold.unlock();
        old.clear();
#ifdef __GLIBC__
        if (give) malloc_trim(0); // else the memory would stay with this program
#endif
        hold.lock();
    }
}

void TileStore::work(size_t n) {
    std::unique_lock hold(lock);
    while (n-- && !line.empty()) {
        auto* t = best();
        make(*t);
        finished.push_back(t);
    }
    trash.clear();
}

void TileStore::wait() {
    std::unique_lock hold(lock);
    if (finished.empty()) done.wait_for(hold, std::chrono::milliseconds(2));
}

// ---- A frame

void TileStore::begin(uint64_t frame, uint64_t finishedFrame) {
    now = frame;
    table->begin(frame, finishedFrame);
    if (frame % 64 == 1) {
        const uint64_t own = held(), free = fixed ? 0 : available();
        if (!fixed) table->limit(allowed = free ? share(free, own) : most / 4);
        // Tiles had to go, so the system can have their memory.
        if (own < earlier && earlier > allowed) {
            std::lock_guard hold(lock);
            trim = true;
            wake.notify_one();
        }
        earlier = own;
    }
    // Tiles that a fast camera has left behind need not be made. Nothing is lost.
    std::vector<Tile*> left;
    {
        std::lock_guard hold(lock);
        const auto end = std::partition(line.begin(), line.end(), [&](Tile* t) { return t->used + staleJob >= now; });
        left.assign(end, line.end());
        line.erase(end, line.end());
    }
    for (auto* t : left) {
        t->busy = false;
        named[t->at.index()] = nullptr;
        table->invalidate(t->at);
        tiles.erase(t->key);
    }
}

void TileStore::finish() {
    std::vector<Tile*> ready;
    {
        std::lock_guard hold(lock);
        ready.swap(finished);
    }
    for (auto* t : ready) {
        t->busy = false, t->made = true;
        // False for one that was forgotten meanwhile, which waits in `gone`.
        if (table->made(t->at, uint32_t(std::min<size_t>(t->bytes, ~0u)), t->needs)) learn(*t);
    }
    if (pinned || gone.empty()) return;
    std::lock_guard hold(lock);
    const auto end = std::partition(gone.begin(), gone.end(), [](auto& t) { return t->busy; });
    if (end == gone.end()) return;
    std::move(end, gone.end(), std::back_inserter(trash));
    gone.erase(end, gone.end());
    wake.notify_one();
}

void TileStore::learn(const Tile& t) {
    auto& w = weight[sort(t.key)];
    w = w ? uint32_t((uint64_t(w) * 7 + t.bytes) / 8) : uint32_t(t.bytes);
}
uint32_t TileStore::guess(const Tile& t) const {
    const auto w = weight[sort(t.key)];
    return w ? w : 300000;
}

TileStore::Tile& TileStore::add(uint64_t key, std::unique_ptr<Tile> tile) {
    tile->key = key;
    return *(tiles[key] = std::move(tile));
}

bool TileStore::want(Tile& t, const Tile* parent) {
    if (t.round == round && !t.early.load(std::memory_order_relaxed)) return false;
    t.round = round, t.used = now, t.shown = false;
    hurry |= t.early.load(std::memory_order_relaxed) && t.busy;
    t.early.store(false, std::memory_order_relaxed);
    if (!t.since && !t.made) t.since = now;
    t.parent = parent ? parent->at : Residency::Handle{};
    t.ready = table->state(t.at) == Residency::State::Video;
    asked.push_back(&t);
    return true;
}

bool TileStore::wantEarly(Tile& t) {
    if (t.round == round || barred(t)) return false;
    t.round = round, t.used = now, t.shown = false;
    t.early.store(true, std::memory_order_relaxed);
    t.foreseen = true;
    t.parent = {};
    t.ready = table->state(t.at) == Residency::State::Video;
    early.push_back(&t);
    return true;
}

void TileStore::ask() {
    early.erase(std::remove_if(early.begin(), early.end(), [](auto* t) { return !t->early.load(std::memory_order_relaxed); }), early.end());
    wants.clear();
    for (const auto* t : asked)
        wants.push_back({t->key, t->at, t->parent, t->order, t->pool, guess(*t), 1,
                         (t->shown ? Residency::Shown : 0u) | (t->top ? Residency::Held : 0u) | (t->always ? Residency::Root : 0u)});
    for (const auto* t : early) wants.push_back({t->key, t->at, {}, t->order, t->pool, guess(*t), 1, Residency::Early});
    table->want(wants.data(), wants.size());
    size_t at = 0;
    for (auto* list : {&asked, &early}) {
        size_t kept = 0;
        for (auto* t : *list)
            if ((t->at = wants[at++].at)) named[t->at.index()] = t, (*list)[kept++] = t;
            else tiles.erase(t->key); // the table is full, so another frame asks again
        list->resize(kept);
    }
    demand = {};
    for (const auto* t : asked)
        if (t->made) demand[t->pool] += t->needs;
    orders.clear();
    table->plan(0, ~0u, orders, 4096);
    follow([](Tile&) {});
    if (std::exchange(hurry, false)) {
        std::lock_guard hold(lock);
        wake.notify_all();
    }
}

void TileStore::tellGrass() {
    wants.clear();
    // The key of a level that no tile has.
    for (const auto& [t, urgency] : grass) wants.push_back({t->key | uint64_t(31) << 54, t->grass, {}, urgency, Grass, 0, 1, Residency::Copy});
    table->want(wants.data(), wants.size());
    for (size_t k = 0; k < grass.size(); ++k)
        if (auto& at = grass[k].first->grass = wants[k].at) named[at.index()] = grass[k].first;
}

void TileStore::mow(Tile& t) {
    if (!t.grass) return;
    const uint32_t i = t.grass.index();
    if (table->invalidate(t.grass)) named[i] = nullptr;
    if (t.small >= 0) owners[Grass][size_t(t.small)] = nullptr;
    t.small = -1, t.grass = {};
}

TileStore::Tile& TileStore::send(const Residency::Order& o) {
    auto& t = *named[o.at.index()];
    auto& p = places[o.at.index()];
    p.pool = Pool(o.pool);
    if (o.units) {
        auto& from = p.pool == Pages ? anchors : unused[p.pool];
        p.slot = int(from.back());
        from.pop_back();
        owners[p.pool][size_t(p.slot)] = &t;
    }
    if (p.pool == Grass) return t.small = p.slot, t;
    if (p.pool == Pages) {
        auto& from = unused[Pages];
        p.pages.assign(from.rbegin(), from.rbegin() + std::ptrdiff_t(o.units));
        from.resize(from.size() - o.units);
        t.pages = p.pages;
    }
    t.slot = p.slot, t.ready = true, t.refused = false;
    if (t.since && !t.foreseen) late += (float(now - t.since) - late) * (late > 0 ? 1 / 32.f : 1);
    t.since = 0;
    return t;
}

void TileStore::carry(const Residency::Order& o) {
    const uint32_t i = o.at.index();
    auto* t = named[i];
    if (o.what == Residency::What::Make) {
        t->busy = true;
        if (counting) ++started, again += before[t->key]++ > 0;
        fresh.push_back(t);
    } else if (o.what == Residency::What::Leave) {
        auto& p = places[i];
        if (p.slot >= 0) owners[p.pool][size_t(p.slot)] = nullptr, (p.pool == Pages ? anchors : unused[p.pool]).push_back(uint32_t(p.slot));
        unused[Pages].insert(unused[Pages].end(), p.pages.rbegin(), p.pages.rend());
        if (t && p.pool == Grass) t->small = -1;
        else if (t) t->slot = -1, t->pages.clear();
        p = {};
    } else {
        // The place stays until no frame reads it.
        named[i] = nullptr;
        const auto orphan = [&](uint32_t at) { if (const auto& p = places[at]; p.slot >= 0) owners[p.pool][size_t(p.slot)] = nullptr; };
        orphan(i);
        if (o.pool == Grass) { t->small = -1, t->grass = {}; return; }
        mow(*t);
        const auto it = tiles.find(t->key);
        discard(std::move(it->second));
        tiles.erase(it);
    }
}

void TileStore::discard(std::unique_ptr<Tile> t) {
    if (t->busy) {
        std::lock_guard hold(lock);
        if (const auto it = std::find(line.begin(), line.end(), t.get()); it != line.end()) *it = line.back(), line.pop_back(), t->busy = false;
    }
    gone.push_back(std::move(t)); // finish passes it on
}

void TileStore::flush() {
    if (fresh.empty()) return;
    {
        std::lock_guard hold(lock);
        line.insert(line.end(), fresh.begin(), fresh.end());
    }
    fresh.size() > 1 ? wake.notify_all() : wake.notify_one();
    fresh.clear();
}

// ---- When too much is wanted

int TileStore::balance(bool nothingToGive) {
    least = nothingToGive;
    int64_t need = 0, inUse = 0;
    std::vector<Tile*> waiting;
    for (auto* t : asked)
        if (t->pool == Pages && t->made && t->needs) {
            if (t->ready) inUse += t->needs;
            else need += t->needs, waiting.push_back(t);
        }
    const int64_t free = setup[Pages].units - inUse;
    const int way = free < need + spare / 4 ? -1 : free < need + spare ? 0 : 1;
    if (least && free < need) {
        std::sort(waiting.begin(), waiting.end(), [](auto* a, auto* b) { return a->needs != b->needs ? a->needs > b->needs : a->key < b->key; });
        for (auto* t : waiting) {
            if (free >= need) break;
            if (!t->top) t->refused = true, need -= t->needs;
        }
    }
    open = free - need;
    return way;
}
