#pragma once
#include "residency.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <algorithm>
#include <unordered_map>
#include <vector>

// Owns the tiles of a land: the threads that make them, their places in video
// memory, and the memory they take. Residency decides what stays, and this
// class does it. Nothing here knows Qt, Vulkan or what a tile shows.
class TileStore {
  public:
    // The kinds of places. Trees, clouds and ground have slots. Gaussians have
    // pages, and with them a slot for their anchor.
    enum Pool : uint32_t { Ground, Trees, Clouds, Pages, Grass };
    static_assert(Grass + 1 == Residency::pools);
    using Setup = std::array<Residency::Limit, Residency::pools>;

    struct Tile {
        virtual ~Tile() = default;
        uint64_t key = 0;
        Pool pool = Ground;
        bool top = false;                 // it has no coarser one that could stand in for it, so it stays while it is wanted
        bool always = false;              // and also when it is not
        std::atomic<float> urgency{0};    // how large it looks from here, roughly. Threads make the largest first
        std::atomic<bool> early{false};   // no view needs it yet, so it comes after all others. The store writes it
        float order = 0;                  // and those with the most are sent first
        // Written by the thread that makes it.
        uint32_t needs = 0;               // slots or pages. With 0 it is ready as soon as it is made
        size_t bytes = 0;                 // in system memory
        // From here on for the thread of the frames alone.
        bool made = false;                // the thread is done with it
        bool ready = false;               // to be drawn in this frame
        bool refused = false;             // it is too large for what is left
        uint64_t used = 0;                // the last frame that asked for it
        int slot = -1, small = -1;        // of the tile or its anchor, and of its small plants
        std::vector<uint32_t> pages;      // their numbers

      private:
        friend class TileStore;
        Residency::Handle at, parent, grass;
        uint64_t round = 0;               // the last walk that asked for it
        bool shown = false;
        uint64_t since = 0;               // the first frame that wanted it, until it counts in delay
        bool foreseen = false;            // it was asked for early
        bool busy = false;                // threads have it, or it waits in their line
    };

    // `make` runs on the threads, for different tiles at a time. At most half of
    // them make early tiles, so that one that a view needs never waits for all.
    // Without threads the owner calls work.
    TileStore(const Setup& setup, std::function<void(Tile&)> make, int threads);
    ~TileStore();
    // Forgets all tiles, and waits for those that are being made. No frame may
    // read a place any more.
    void clear();
    // Gives a kind another number of places. True if all tiles had to go for it.
    bool resize(Pool p, uint32_t units);

    // ---- A frame, in this order

    // `done` is the last frame that the card has finished.
    void begin(uint64_t now, uint64_t done);
    // Puts made tiles into video memory, by their order, until there is no more
    // room or `enough` says so. Calls put(tile) for each.
    template <class Put, class Enough> void send(Put&& put, Enough&& enough) {
        finish();
        do {
            orders.clear();
            table->plan(1, 0, orders, 512, ~(1u << Grass)); // one at a time, since a large one can take .5 ms
        } while (follow(put) && !enough());
    }
    // Before each walk through the trees. A frame can have several.
    void walk() { ++round, asked.clear(), early.clear(); }
    // The tile that is known by this key, or null.
    Tile* find(uint64_t key) const { const auto it = tiles.find(key); return it == tiles.end() ? nullptr : it->second.get(); }
    Tile& add(uint64_t key, std::unique_ptr<Tile> tile);
    // The walk asks for it. False if it has done so already.
    bool want(Tile& t, const Tile* parent);
    void show(Tile& t) { t.shown = true; }
    // Nothing needs it now, but soon it may. It takes only what is left, counts for
    // nothing in wanted, left and balance, and holds no parent. Where the walk also
    // wants the tile, before or after this, that counts. False if so, or if the tile
    // was refused.
    bool wantEarly(Tile& t);
    // Its small plants show too.
    void wantGrass(Tile& t, float urgency) { grass.push_back({&t, urgency}); }
    void mow(Tile& t); // and now they do not
    // Tells the table what the walk asked for, and starts what is missing.
    void ask();
    // After the last walk of a frame. Calls put(tile) for each tile that gets its
    // small plants, or loses them.
    template <class Put> void askGrass(Put&& put) {
        tellGrass();
        orders.clear();
        table->plan(64, 0, orders, 512, 1u << Grass);
        for (const auto& [t, urgency] : grass) // another tile may have got the place
            if (t->small >= 0 && table->state(t->grass) != Residency::State::Video) t->small = -1, put(*t);
        follow(put);
        grass.clear();
    }

    // Frames from the first that wants a tile to the one that can draw it, on
    // average over the last dozens that had to be made and that nobody asked for
    // early. 0 before the first.
    float delay() const { return late; }

    // ---- When too much is wanted

    // Pages that are kept free of wanted tiles, so that detail comes to rest.
    static constexpr uint32_t spare = 1500000 / 256;
    // Once a frame, after ask. Says whether detail should fall (-1), stay (0) or may
    // rise (1). Between the first and the last lies more than one step. Once detail
    // has nothing to give, the largest tiles that wait are refused, so that the
    // fewest are, and none at the top.
    int balance(bool nothingToGive);
    // One that was refused is not asked for again before there is plenty, or it
    // would come and go. None is kept out while detail has more to give.
    bool barred(const Tile& t) const { return t.refused && least && open < spare / 2; }
    // Lets a wanted tile give way to one whose order is so many times as high, when
    // there is no other room. Then the order has to be kept up for all tiles that
    // are wanted. With 0, as it is at first, none gives way.
    void trade(float times) { table->trade(trading = times); }
    // Places that wanted tiles leave free, or below 0 how many are missing.
    int64_t left(Pool p) const { return int64_t(setup[p].units) - demand[p]; }

    // ---- Memory

    // By default a quarter of what is free on this machine, at most 8 GB. What
    // tiles hold counts as free, or they would crowd themselves out. This is for
    // tiles out of use, and no limit of the whole. Those that are wanted are made and
    // stay in any case. For a planet they take about 1.7 GB when every place on the
    // card is in use: 24 million Gaussians of 56 bytes, 1,536 tiles of ground with
    // 164 KB each, and little for trees. Tiles that wait for a place come on top.
    void limit(uint64_t bytes) { table->limit(fixed = allowed = bytes); }
    static uint64_t share(uint64_t available, uint64_t held) { return std::min(most, (available + held) / 4); }
    static constexpr uint64_t most = 8'000'000'000;
    uint64_t held() const { return table->totals().system; }
    uint64_t budget() const { return allowed; }
    // While something outside of the frames reads tiles, none is deleted.
    void pin(bool on) { pinned = on; }

    // ---- For others

    const std::vector<Tile*>& of(Pool p) const { return owners[p]; } // by slot, null where there is none
    const std::vector<Tile*>& wanted() const { return asked; }       // by the last walk
    template <class F> void each(F&& f) const { for (auto& [key, t] : tiles) f(*t); }
    int working() const { return making.load(std::memory_order_relaxed); }
    size_t workers() const { return threads.size(); }
    size_t count() const { return tiles.size(); }
    uint64_t again = 0, started = 0; // tiles that were made more than once, and all, if counting is on
    bool counting = false;
    // Waits a moment for a tile to be made.
    void wait();
    // Makes up to `n` tiles on this thread.
    void work(size_t n);

  private:
    struct Place { Pool pool = Ground; int slot = -1; std::vector<uint32_t> pages; };
    template <class Put> bool follow(Put&& put) {
        bool sent = false;
        for (const auto& o : orders)
            if (o.what == Residency::What::Send) put(send(o)), sent = true;
            else carry(o);
        if (!orders.empty()) flush();
        return sent;
    }
    Tile& send(const Residency::Order& o);
    void carry(const Residency::Order& o);
    void flush();
    void finish();
    void tellGrass();
    void discard(std::unique_ptr<Tile> t);
    void run();
    bool due() const; // whether the line has a tile that may be begun, with the lock
    Tile* best();     // of the line, with the lock
    void learn(const Tile& t);
    uint32_t guess(const Tile& t) const;
    static size_t sort(uint64_t key) { return size_t(key >> 54 & 31) | size_t(key >> 62) << 5; } // its kind and level

    Setup setup;
    const std::function<void(Tile&)> make;
    std::unique_ptr<Residency> table;
    std::unordered_map<uint64_t, std::unique_ptr<Tile>> tiles;
    std::vector<Tile*> named;                    // by the index of the handle
    std::vector<Place> places;                   // the same, and they stay until no frame reads them
    std::vector<Tile*> owners[Residency::pools];
    std::vector<uint32_t> unused[Residency::pools]; // slots, and pages
    std::vector<uint32_t> anchors;
    std::vector<Residency::Order> orders;
    std::vector<Residency::Want> wants;
    std::vector<Tile*> asked, early, fresh;      // fresh: to be made
    std::vector<std::pair<Tile*, float>> grass;
    std::vector<std::unique_ptr<Tile>> gone;     // forgotten, and still read by somebody
    std::array<uint32_t, 128> weight{};          // bytes of tiles by kind and level, on average
    std::array<int64_t, Residency::pools> demand{};
    std::unordered_map<uint64_t, uint32_t> before;
    int64_t open = 0;
    bool least = false, pinned = false, hurry = false; // hurry: a tile in the line is not early any more
    float trading = 0, late = 0;
    uint64_t now = 0, round = 0, allowed = 0, fixed = 0;
    uint64_t earlier = 0; // bytes held 64 frames ago

    std::vector<std::thread> threads;
    std::atomic<int> making{0}; // threads that have a tile in work
    std::mutex lock;            // for all below
    std::condition_variable wake, done;
    std::vector<Tile*> line, finished;
    std::vector<std::unique_ptr<Tile>> trash;
    int foresight = 0;           // threads that make an early tile
    const int farsighted;        // so many may do so at a time
    bool stop = false, trim = false;
};
