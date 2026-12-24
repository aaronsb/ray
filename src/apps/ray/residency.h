#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Decides which tiles stay in memory. It knows keys and numbers, and holds no
// tile, starts no thread, reads no clock and allocates only when it is made.
//
// Nothing is dropped because time has passed. When room is needed, tiles that
// nobody wants go, those out of use for longest before the others. A place in
// video memory is free again when the card has finished the last frame that could
// read or write it.
//
// With trade, a wanted tile gives way too when its pool has no other room, the
// lowest rank first, to one that counts so many times as much. Parents of what is
// shown stay, so there is always something coarser to show in its place.
//
// A tile can also be asked for early, before a view needs it. It gets what is left:
// a place that is free or out of use, and room below the limit. It gives way to
// every wanted tile that finds no other room, and holds no parent.
//
// The limit on system memory counts for tiles out of use only, and is no limit of
// the whole. A wanted tile is made in any case. Else a machine with little free
// memory would show coarser land, and a picture for a file would wait forever for
// its last tiles. The pools bound what the wanted ones take, see TileStore.
//
// A frame goes like this:
//   begin
//   made    for each tile that is finished
//   plan    to send them, by what the last frame wanted. They can be drawn at once
//   ...     the caller walks through its trees and draws what is in Video
//   want    in every frame, also when it wants nothing
//   plan    to make what is missing
// All calls come from one thread at a time.
class Residency {
  public:
    // Video memory is divided into pools, since a slot for ground is of no use to
    // Gaussians. Each counts in units of its own, such as slots or pages, and can
    // limit the number of tiles as well. System memory is shared and counts bytes.
    static constexpr uint32_t pools = 5;
    struct Limit { uint32_t units = 0, tiles = ~0u; };
    struct Setup {
        uint32_t entries;     // room in the table, less than 1 << 24
        uint32_t number = 0;  // of this table, below 256, so that a handle of another one is noticed
        std::array<Limit, pools> video{};
        uint64_t system = 0;  // bytes, see limit. A tile in video memory also has its copy here
        uint32_t first = 1;   // version of a new entry. Tests start close to the end
    };
    // Names a tile. Once it is forgotten or invalidated, its version differs from
    // that of the entry, and each call that gets the old handle says so. A version
    // of 0 names nothing.
    struct Handle {
        uint32_t place = 0; // the index in the low 24 bits, the number of the table above
        uint32_t version = 0;
        uint32_t index() const { return place & 0xffffff; }
        explicit operator bool() const { return version; }
        bool operator==(const Handle& o) const { return place == o.place && version == o.version; }
        bool operator!=(const Handle& o) const { return !(*this == o); }
    };
    enum class State : uint8_t {
        Stale,   // no such tile: forgotten, invalidated, or of another table
        Asked,   // it has an entry and waits for its turn
        Making,  // ordered
        System,  // made, and in system memory
        Leaving, // as System. An earlier frame may still read its old place in video memory, but no new one may
        Video,   // in both, and may be drawn in this frame, also if plan drops it then
    };
    enum Flags : uint32_t {
        Shown = 1, // so its parents stay in this frame
        Held = 2,  // it stays in this frame itself
        Root = 4,  // it stays for good
        Early = 16, // no view needs it yet. Where a frame also wants it without this, that counts
        Copy = 8,  // there is nothing to make, so it can be sent at once
    };
    struct Want {
        uint64_t key;
        Handle at;      // from an earlier call, or none. Written by want
        Handle parent;  // the coarser tile that stands in for it, or none
        float rank;     // size on the screen times uncertainty
        uint32_t pool;  // these three hold for a new entry. Later ones are ignored
        uint32_t bytes; // in system memory, as a guess until it is made
        uint32_t units; // in its pool, as a guess until it is made. 0 needs no place
        uint32_t flags;
    };
    enum class What : uint32_t {
        Make,   // start to make it, then call made
        Send,   // copy it to video memory now. There is room
        Leave,  // its place in video memory is free from now on. No frame reads it any more
        Forget, // delete the copy in system memory, or stop making it. The handle is stale
    };
    struct Order {
        uint64_t key;
        Handle at;
        What what;
        uint32_t pool, bytes, units;
    };
    struct Totals {
        std::array<uint32_t, pools> units{}, tiles{}, leaving{}; // in use, those included that are leaving
        uint64_t system = 0;   // bytes in use
        uint32_t entries = 0;  // in use, those included whose place a frame may still read
        uint32_t making = 0;   // tiles
    };

    explicit Residency(const Setup& s);
    // `now` counts frames from 1 and grows, up to 2^31. `done` is the last frame
    // that the card has finished. Changes nothing if the numbers go backward.
    bool begin(uint64_t now, uint64_t done);
    // How many bytes tiles may take from now on. The next plans drop what is too
    // much, but nothing that is wanted.
    void limit(uint64_t bytes) { systemMost = bytes; }
    // How many times the rank has to be, or 0 so that no wanted tile gives way. A
    // tile that gave way comes back only when the ranks have changed by the square
    // of it, so two of about the same rank do not take turns.
    void trade(float times) { clearly = times; }
    // The tiles that this frame asks for, parents before their children. Returns
    // how many found no entry.
    uint32_t want(Want* wants, size_t count);
    // Decides, and adds at most `room` orders. At most `sends` of them say to
    // send, only into pools with their bit in `into`, and at most `makes` tiles are
    // being made at a time. What finds no room among the orders waits for the next
    // call. A tile that drops others can need two orders for each of them.
    void plan(uint32_t sends, uint32_t makes, std::vector<Order>& orders, uint32_t room, uint32_t into = ~0u);
    // A tile is made, and takes this much. False if nobody waits for it any more.
    bool made(Handle at, uint32_t bytes, uint32_t units);
    // What was made of it is no longer right. False if the handle was stale already.
    bool invalidate(Handle at);
    State state(Handle at) const {
        const uint32_t i = placeOf(at);
        return i == none ? State::Stale : entries[i].state;
    }
    Totals totals() const;

  private:
    static constexpr uint32_t none = ~0u;
    // A tile that is forgotten while a frame may still read its place.
    static constexpr auto Gone = State(6);
    static constexpr auto Free = State::Stale;
    struct Link { uint32_t before = none, after = none; };
    struct Entry {
        uint64_t key = 0;
        Handle parent;
        uint32_t version = 0;
        uint32_t used = 0; // the last frame that asked for it
        float rank = 0;
        uint32_t bytes = 0, units = 0;
        uint32_t read = 0; // the last frame whose commands may read its place in video memory, or write it
        Link idle[2]; // in the lists of tiles out of use, for system and for video memory
        State state = Free;
        uint8_t pool = 0;
        bool held : 1, root : 1; // held: in the frame `used`, such as a parent of what is shown
        bool early : 1;          // in the frame `used`, asked for early and by nobody else
        bool resting : 1;        // out of use, and in the lists
        bool empty : 1;          // in the list of those that wait for nothing
        Entry() : held(false), root(false), early(false), resting(false), empty(false) {}
    };
    struct Idle { uint32_t first = none, last = none; }; // the one out of use for longest first
    struct Turn { // in the order in which tiles are served or have to go
        uint32_t order, place;
        bool operator<(const Turn& o) const { return order != o.order ? order < o.order : place < o.place; }
        bool operator>(const Turn& o) const { return o < *this; }
    };
    struct Amount { uint64_t units = 0, tiles = 0; };
    struct Pool {
        Idle idle;
        std::vector<Turn> givers;      // its tiles that may give way: early ones, then with trade wanted ones, the lowest rank first
        bool listed = false;
        uint64_t tooMuch = 0;          // so many units could not be found in this call
        Limit most;
        Amount used, leaving, claimed; // claimed by tiles that wait until a frame is done
    };
    struct Left { uint32_t place, version, frame; }; // a place in video memory that is read until then
    enum class Room { Now, Later, No };

    Handle handle(uint32_t i) const { return {number << 24 | i, entries[i].version}; }
    uint32_t placeOf(Handle at) const {
        const uint32_t i = at.index();
        if (!at || at.place >> 24 != number || i >= entries.size()) return none;
        const auto& e = entries[i];
        return e.version == at.version && e.state != Free && e.state != Gone ? i : none;
    }
    uint32_t slotFor(uint64_t key) const;
    uint32_t next(uint32_t slot) const { return (slot + 1) & uint32_t(buckets.size() - 1); }
    uint32_t find(uint64_t key) const;
    uint32_t add(const Want& w);
    void unlist(uint64_t key);
    void touch(uint32_t i, bool early = false);
    void hold(Handle at);
    void settle();
    void rest(uint32_t i);
    void wake(uint32_t i);
    void link(Idle& list, uint32_t i, int which);
    void unlink(Idle& list, uint32_t i, int which);
    void give(uint32_t i, Handle at, What what);
    void leave(uint32_t i, uint32_t frame);
    void release();
    void forget(uint32_t i);
    void freeEntry(uint32_t i);
    bool pick(Pool& from, Amount need, const Entry& to);
    Room videoRoom(const Entry& e);
    void dropVideo(uint32_t i);
    void makeRoom(uint64_t bytes);
    void drop(uint32_t i);

    uint32_t number, now = 0, done = 0;
    uint32_t asked = 0; // the last frame with a call of want. Tiles used then are the wanted ones
    uint64_t systemMost, system = 0;
    Idle resting; // all tiles out of use
    std::array<Pool, pools> pool;
    uint32_t making = 0, missing = 0, worn = 0;
    float clearly = 0;
    std::vector<Entry> entries;
    std::vector<uint32_t> buckets, unused, touched, askers, before, empties; // places of entries
    std::vector<Turn> asking;
    std::vector<uint32_t> picked;
    std::vector<Left> left; // a ring, by frame
    uint32_t leftFirst = 0, leftCount = 0;
    std::vector<Order>* out = nullptr; // of the present call of plan
    size_t most = 0;
};
