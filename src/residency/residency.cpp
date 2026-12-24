// Which tiles stay in memory. residency.h says what the caller has to do.
#include "residency.h"
#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <cstring>
#include <new>
#include <vector>

namespace {
constexpr uint32_t none = ~0u, placeBits = 24, placeMask = (1u << placeBits) - 1;
constexpr uint64_t lastFrame = (uint64_t(1) << 31) - 1;
// A wanted tile gives way only to one that counts this much more. Else two
// tiles of about the same rank would take turns.
constexpr float clearly = 1.25f;

enum class State : uint8_t {
    Free,
    Asked, Making, System, Leaving, Video, // as in the header
    Gone, // dropped, but a frame may still read its place in video memory
};

struct Entry {
    uint64_t key = 0;
    ResHandle parent{};
    uint32_t version = 0;
    uint32_t used = 0; // the last frame that asked for it
    float rank = 0;
    uint32_t bytes = 0, units = 0;
    State state = State::Free;
    uint8_t pool = 0;
    bool held = false; // in the frame `used`, as a parent of what is shown
    bool root : 1, early : 1; // early: sent at the start of the frame after `used`
    Entry() : root(false), early(false) {}
    // The last frame whose commands may read its place in video memory, or write it.
    uint32_t reader() const { return used + early; }
};
static_assert(sizeof(Entry) == 40);

// Entries in the order in which they are served or have to go.
struct Turn {
    uint64_t order;
    uint32_t place;
    bool operator<(const Turn& o) const { return order != o.order ? order < o.order : place < o.place; }
    bool operator>(const Turn& o) const { return o < *this; }
};
struct Left { uint32_t place, version, frame; }; // a place in video memory that is read until then

uint32_t bits(float rank) { // in the same order as the numbers, none of which is negative
    uint32_t out;
    std::memcpy(&out, &rank, sizeof out);
    return out;
}
float sane(float rank) { return rank > 0 ? std::min(rank, FLT_MAX) : 0; } // 0 for what is no number

enum class Room { Now, Later, No };
} // namespace

struct ResTable {
    explicit ResTable(const ResSetup& s)
        : number(s.number), systemMost(s.system), entries(s.entries), left(s.entries) {
        uint32_t size = 4;
        while (size < 2 * s.entries) size *= 2;
        slots.assign(size, none);
        for (auto* list : {&free, &askers}) list->reserve(s.entries);
        for (auto* list : {&asking, &systemTurns, &picked}) list->reserve(s.entries);
        for (uint32_t p = 0; p < RES_POOLS; ++p) {
            pools[p].most = s.video[p];
            if (s.video[p]) pools[p].turns.reserve(s.entries);
        }
        for (uint32_t i = s.entries; i--;) entries[i].version = s.first ? s.first : 1, free.push_back(i);
    }

    bool begin(uint64_t frame, uint64_t finished) {
        if (frame <= now || frame > lastFrame || finished < done || finished >= frame) return false;
        now = uint32_t(frame), done = uint32_t(finished);
        return true;
    }

    uint32_t want(ResWant* wants, uint32_t count) {
        if (asked != now) asked = now, askers.clear(), missing = 0;
        uint32_t lost = 0, wrong = 0;
        for (uint32_t k = 0; k < count; ++k) {
            auto& w = wants[k];
            uint32_t i = placeOf(w.at);
            if (i == none || entries[i].key != w.key) i = find(w.key);
            if (i == none && w.pool < RES_POOLS) i = add(w);
            if (i == none) {
                w.at = {}, w.state = RES_STALE;
                ++(w.pool < RES_POOLS ? lost : wrong);
                continue;
            }
            auto& e = entries[i];
            touch(i);
            e.rank = std::max(e.rank, sane(w.rank));
            e.parent = w.parent;
            if (w.flags & RES_ROOT) e.root = true;
            if (w.flags & RES_SHOWN) hold(w.parent);
            w.at = handle(i), w.state = uint32_t(e.state);
        }
        missing += lost;
        return lost + wrong;
    }

    uint32_t plan(uint32_t sends, uint32_t makes, ResOrder* to, uint32_t most) {
        orders = to, room = most, given = 0;
        release();
        asking.clear();
        for (const uint32_t i : askers) asking.push_back({~uint64_t(bits(entries[i].rank)), i});
        std::sort(asking.begin(), asking.end());
        systemListed = false, systemTooMuch = ~uint64_t(0);
        for (auto& p : pools) p.listed = false, p.claimed = 0, p.tooMuch = ~uint64_t(0);
        while (free.size() < missing && dropOldest(0)) {} // only what nobody wants
        while (system > systemMost && dropOldest(FLT_MAX)) {}
        // Later than the frame after the last want, nobody knows what is wanted.
        if (asked + 1 < now) sends = makes = 0;
        for (const auto& turn : asking) {
            if (given + 3 > room) break;
            auto& e = entries[turn.place];
            if (e.used != asked) continue;
            if (e.state == State::Asked && making < makes) {
                if (!systemRoom(e.bytes, e.rank)) continue;
                e.state = State::Making, ++making, system += e.bytes;
                give(turn.place, handle(turn.place), RES_MAKE);
            } else if (e.state == State::System && sends) {
                if (videoRoom(pools[e.pool], e.units, e.rank) != Room::Now) continue;
                e.state = State::Video, e.early = asked != now;
                --sends, pools[e.pool].used += e.units;
                give(turn.place, handle(turn.place), RES_SEND);
            }
        }
        return given;
    }

    bool made(ResHandle at, uint32_t bytes, uint32_t units) {
        const uint32_t i = placeOf(at);
        if (i == none || entries[i].state != State::Making) return false;
        auto& e = entries[i];
        --making, system += bytes, system -= e.bytes;
        e.bytes = bytes, e.units = units, e.state = State::System;
        return true;
    }

    bool invalidate(ResHandle at) {
        const uint32_t i = placeOf(at);
        if (i == none) return false;
        // Commands of this frame may be recorded already, so it counts as a reader.
        if (entries[i].state == State::Video) leave(i, now);
        forget(i);
        return true;
    }

    uint32_t stateOf(ResHandle at) const {
        const uint32_t i = placeOf(at);
        return i == none ? uint32_t(RES_STALE) : uint32_t(entries[i].state);
    }

    ResTotals totals() const {
        ResTotals t{{}, {}, system, uint32_t(entries.size() - free.size()) - worn, making};
        for (uint32_t p = 0; p < RES_POOLS; ++p) t.video[p] = pools[p].used, t.leaving[p] = pools[p].leaving;
        return t;
    }

  private:
    struct Pool {
        uint64_t most = 0, used = 0, leaving = 0;
        uint64_t claimed = 0;    // by tiles that wait until a frame is done
        uint64_t tooMuch = 0;    // so many units could not be found in this call
        bool listed = false;
        std::vector<Turn> turns; // of its tiles, those first that have to go first
    };

    ResHandle handle(uint32_t i) const { return {number << placeBits | i, entries[i].version}; }

    // The entry that a handle names, or none if it is out of date.
    uint32_t placeOf(ResHandle at) const {
        const uint32_t i = at.place & placeMask;
        if (!at.version || at.place >> placeBits != number || i >= entries.size()) return none;
        const auto& e = entries[i];
        return e.version == at.version && e.state != State::Free && e.state != State::Gone ? i : none;
    }

    // ---- Keys, in a hash table with open addresses

    uint32_t slotFor(uint64_t key) const {
        key = (key ^ key >> 30) * 0xbf58476d1ce4e5b9u;
        key = (key ^ key >> 27) * 0x94d049bb133111ebu;
        return uint32_t(key ^ key >> 31) & uint32_t(slots.size() - 1);
    }
    uint32_t next(uint32_t slot) const { return (slot + 1) & uint32_t(slots.size() - 1); }
    uint32_t find(uint64_t key) const {
        for (uint32_t s = slotFor(key); slots[s] != none; s = next(s))
            if (entries[slots[s]].key == key) return slots[s];
        return none;
    }
    uint32_t add(const ResWant& w) {
        if (free.empty()) return none;
        const uint32_t i = free.back();
        free.pop_back();
        auto& e = entries[i];
        e.key = w.key, e.bytes = w.bytes, e.units = w.units, e.pool = uint8_t(w.pool);
        e.used = 0, e.state = State::Asked, e.root = false;
        uint32_t s = slotFor(w.key);
        while (slots[s] != none) s = next(s);
        slots[s] = i;
        return i;
    }
    void unlist(uint64_t key) {
        uint32_t hole = slotFor(key);
        while (entries[slots[hole]].key != key) hole = next(hole);
        // Those behind it move up, unless they would come before their place.
        for (uint32_t s = next(hole); slots[s] != none; s = next(s)) {
            const uint32_t home = slotFor(entries[slots[s]].key), mask = uint32_t(slots.size() - 1);
            if (((s - home) & mask) >= ((s - hole) & mask)) slots[hole] = slots[s], hole = s;
        }
        slots[hole] = none;
    }

    // ---- What a frame asks for

    void touch(uint32_t i) {
        auto& e = entries[i];
        if (e.used == now) return;
        e.used = now, e.rank = 0, e.held = e.early = false;
        // One that is being made may be ready to be sent when plan comes.
        if (e.state != State::Video && e.state != State::Leaving && askers.size() < entries.size()) askers.push_back(i);
    }
    void hold(ResHandle at) {
        for (uint32_t i = placeOf(at); i != none; i = placeOf(entries[i].parent)) {
            touch(i);
            if (entries[i].held) return;
            entries[i].held = true;
        }
    }

    // ---- What has to go

    void give(uint32_t i, ResHandle at, uint32_t what) { const auto& e = entries[i]; orders[given++] = {e.key, at, what, e.pool, e.bytes, e.units}; }

    // The place in video memory is free once the card is done with `frame`.
    void leave(uint32_t i, uint32_t frame) {
        pools[entries[i].pool].leaving += entries[i].units;
        entries[i].state = State::Leaving;
        left[(leftFirst + leftCount++) % left.size()] = {i, entries[i].version, frame};
    }
    void release() {
        for (; leftCount && left[leftFirst].frame <= done && given < room; --leftCount) {
            const auto [i, version, frame] = left[leftFirst];
            auto& e = entries[i];
            leftFirst = (leftFirst + 1) % uint32_t(left.size());
            pools[e.pool].leaving -= e.units, pools[e.pool].used -= e.units;
            give(i, {number << placeBits | i, version}, RES_LEAVE);
            if (e.state == State::Gone) freeEntry(i);
            else e.state = State::System;
        }
    }
    // Drops the copy in system memory, or stops the making. Old handles are out
    // of date from now on.
    void forget(uint32_t i) {
        auto& e = entries[i];
        if (e.state != State::Asked) system -= e.bytes;
        if (e.state == State::Making) --making;
        const bool read = e.state == State::Leaving;
        unlist(e.key);
        ++e.version;
        e.state = State::Gone;
        if (!read) freeEntry(i);
    }
    void freeEntry(uint32_t i) {
        entries[i].state = State::Free;
        // After the last version an entry is never used again.
        if (entries[i].version) free.push_back(i);
        else ++worn;
    }

    // Tiles that nobody wants come first, those out of use for longest before
    // the others. Then those that are wanted, by rank.
    Turn turnOf(uint32_t i) const {
        const auto& e = entries[i];
        return {(e.used == asked ? uint64_t(1) << 63 : uint64_t(e.used) << 32) | bits(e.rank), i};
    }
    template <class Pick> void list(std::vector<Turn>& turns, Pick pick) {
        turns.clear();
        for (uint32_t i = 0; i < entries.size(); ++i) {
            const auto& e = entries[i];
            const bool wanted = e.used == asked;
            if (!e.root && !(wanted && e.held) && pick(e, wanted)) turns.push_back(turnOf(i));
        }
        std::make_heap(turns.begin(), turns.end(), std::greater<>());
    }
    // The next one to go, if a tile of this rank may take its room.
    uint32_t pop(std::vector<Turn>& turns, float rank) {
        if (turns.empty()) return none;
        const uint32_t i = turns.front().place;
        if (entries[i].used == asked && rank <= entries[i].rank * clearly) return none;
        std::pop_heap(turns.begin(), turns.end(), std::greater<>());
        turns.pop_back();
        return i;
    }
    // Picks tiles until they hold `need`, or puts all of them back. So none is
    // dropped for a tile that finds no room anyway.
    template <class Holds> bool pick(std::vector<Turn>& turns, uint64_t need, float rank, Holds holds) {
        picked.clear();
        for (uint64_t sum = 0; sum < need;) {
            const uint32_t i = given + 2 * picked.size() + 3 > room ? none : pop(turns, rank);
            if (i == none) {
                for (const auto& turn : picked) turns.push_back(turn), std::push_heap(turns.begin(), turns.end(), std::greater<>());
                return false;
            }
            // What it holds may have changed since it was listed.
            if (const uint64_t own = holds(entries[i])) sum += own, picked.push_back(turnOf(i));
        }
        return true;
    }

    Room videoRoom(Pool& p, uint64_t units, float rank) {
        const uint64_t taken = p.used - p.leaving + p.claimed;
        if (taken + units > p.most) {
            // Those that ask later have a lower rank and find no more than this one.
            if (units > p.most || units >= p.tooMuch) return Room::No;
            const uint32_t own = uint32_t(&p - pools);
            if (!p.listed) list(p.turns, [&](const Entry& e, bool) { return e.state == State::Video && e.pool == own; }), p.listed = true;
            if (!pick(p.turns, taken + units - p.most, rank, [](const Entry& e) { return e.state == State::Video ? e.units : 0; })) {
                p.tooMuch = units;
                return Room::No;
            }
            for (const auto& turn : picked) dropVideo(turn.place);
        }
        if (p.used + p.claimed + units <= p.most) return Room::Now;
        p.claimed += units; // so that no tile of lower rank takes what it waits for
        return Room::Later;
    }
    void dropVideo(uint32_t i) {
        auto& e = entries[i];
        if (e.reader() > done) return leave(i, e.reader());
        pools[e.pool].used -= e.units, e.state = State::System;
        give(i, handle(i), RES_LEAVE);
    }
    void listSystem() {
        if (systemListed) return;
        list(systemTurns, [](const Entry& e, bool wanted) { return e.state != State::Free && e.state != State::Gone && !(wanted && e.state == State::Asked); });
        systemListed = true;
    }
    bool systemRoom(uint64_t bytes, float rank) {
        if (system + bytes <= systemMost) return true;
        if (bytes > systemMost || bytes >= systemTooMuch) return false;
        listSystem();
        if (!pick(systemTurns, system + bytes - systemMost, rank, [](const Entry& e) { return e.state == State::Free || e.state == State::Gone || e.state == State::Asked ? 0 : e.bytes; })) {
            systemTooMuch = bytes;
            return false;
        }
        for (const auto& turn : picked) drop(turn.place);
        return true;
    }
    // Drops a tile from both memories. This one has to be made again.
    void drop(uint32_t i) {
        if (entries[i].state == State::Video) dropVideo(i);
        give(i, handle(i), RES_FORGET);
        forget(i);
    }
    bool dropOldest(float rank) {
        listSystem();
        const uint32_t i = given + 3 > room ? none : pop(systemTurns, rank);
        if (i != none) drop(i);
        return i != none;
    }

    uint32_t number, now = 0, done = 0;
    uint32_t asked = 0; // the last frame with a call of want. Tiles used then are the wanted ones
    uint64_t systemMost, system = 0, systemTooMuch = 0;
    Pool pools[RES_POOLS];
    uint32_t making = 0, missing = 0, worn = 0;
    std::vector<Entry> entries;
    std::vector<uint32_t> slots, free, askers; // places of entries
    std::vector<Turn> asking, systemTurns, picked;
    std::vector<Left> left; // a ring, by frame
    uint32_t leftFirst = 0, leftCount = 0;
    bool systemListed = false;
    ResOrder* orders = nullptr; // of the present call of plan
    uint32_t room = 0, given = 0;
};

const ResApi* residency_cpp(void) {
    static const ResApi api{
        [](const ResSetup* s) -> ResTable* {
            if (!s || !s->entries || s->entries > placeMask || s->number > 255) return nullptr;
            try { return new ResTable(*s); } catch (const std::bad_alloc&) { return nullptr; }
        },
        [](ResTable* t) { delete t; },
        [](ResTable* t, uint64_t now, uint64_t done) { return uint32_t(t->begin(now, done)); },
        [](ResTable* t, ResWant* wants, uint32_t count) { return t->want(wants, count); },
        [](ResTable* t, uint32_t sends, uint32_t makes, ResOrder* orders, uint32_t room) { return t->plan(sends, makes, orders, room); },
        [](ResTable* t, ResHandle at, uint32_t bytes, uint32_t units) { return uint32_t(t->made(at, bytes, units)); },
        [](ResTable* t, ResHandle at) { return uint32_t(t->invalidate(at)); },
        [](const ResTable* t, ResHandle at) { return t->stateOf(at); },
        [](const ResTable* t) { return t->totals(); },
    };
    return &api;
}
