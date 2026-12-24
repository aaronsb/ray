#include "residency.h"
#include <algorithm>
#include <cfloat>
#include <cstring>
#include <functional>

namespace {
constexpr uint64_t lastFrame = (uint64_t(1) << 31) - 1;
uint32_t bits(float rank) { // in the same order as the numbers, none of which is negative
    uint32_t out;
    std::memcpy(&out, &rank, sizeof out);
    return out;
}
float sane(float rank) { return rank > 0 ? std::min(rank, FLT_MAX) : 0; } // 0 for what is no number
} // namespace

Residency::Residency(const Setup& s) : number(s.number), systemMost(s.system), entries(s.entries), left(s.entries) {
    uint32_t size = 4;
    while (size < 2 * s.entries) size *= 2;
    buckets.assign(size, none);
    for (auto* list : {&unused, &touched, &askers, &before, &empties, &picked}) list->reserve(s.entries);
    asking.reserve(s.entries);
    for (uint32_t p = 0; p < pools; ++p) {
        pool[p].most = s.video[p];
        if (s.video[p].units) pool[p].givers.reserve(s.entries);
    }
    for (uint32_t i = s.entries; i--;) entries[i].version = std::max(1u, s.first), unused.push_back(i);
}

bool Residency::begin(uint64_t frame, uint64_t finished) {
    if (frame <= now || frame > lastFrame || finished < done || finished >= frame) return false;
    now = uint32_t(frame), done = uint32_t(finished);
    return true;
}

uint32_t Residency::want(Want* wants, size_t count) {
    if (asked != now) {
        settle();
        asked = now, missing = 0;
        std::swap(touched, before);
        touched.clear(), askers.clear();
    }
    uint32_t lost = 0;
    for (size_t k = 0; k < count; ++k) {
        auto& w = wants[k];
        uint32_t i = placeOf(w.at);
        if (i == none || entries[i].key != w.key) i = find(w.key);
        if (i == none) i = add(w);
        const bool early = w.flags & Early;
        if (i == none) {
            w.at = {}, ++lost, missing += !early;
            continue;
        }
        touch(i, early);
        w.at = handle(i);
        auto& e = entries[i];
        if (early && !e.early) continue; // the view wants it too
        e.rank = std::max(e.rank, sane(w.rank));
        e.parent = w.parent;
        if (early) continue;
        if (w.flags & Root) e.root = true;
        if (w.flags & Held) e.held = true;
        if (w.flags & Shown) hold(w.parent);
    }
    return lost;
}

void Residency::plan(uint32_t sends, uint32_t makes, std::vector<Order>& orders, uint32_t room, uint32_t into) {
    out = &orders, most = orders.size() + room;
    settle();
    release();
    for (auto& p : pool) p.listed = false, p.claimed = {}, p.tooMuch = ~uint64_t(0);
    // What nobody wants, and what holds nothing, only takes an entry.
    while (!empties.empty() && orders.size() + 3 <= most) {
        const uint32_t i = empties.back();
        empties.pop_back();
        entries[i].empty = false;
        if (entries[i].state == State::Asked && entries[i].used != asked && !entries[i].root) drop(i);
    }
    makeRoom(0);
    // Later than the frame after the last want, nobody knows what is wanted.
    if (asked + 1 < now) return;
    asking.clear();
    for (const uint32_t i : askers) {
        const auto& e = entries[i];
        if (e.used == asked && ((e.state == State::Asked && makes) || (e.state == State::System && sends && into >> e.pool & 1))) asking.push_back({(~bits(e.rank) & 0x7fffffffu) | uint32_t(e.early) << 31, i}); // early ones last
    }
    std::sort(asking.begin(), asking.end());
    for (const auto& turn : asking) {
        if (orders.size() + 3 > most) break;
        auto& e = entries[turn.place];
        if (e.state == State::Asked && making < makes) {
            makeRoom(e.bytes);
            if (e.early && system + e.bytes > systemMost) continue;
            e.state = State::Making, ++making, system += e.bytes;
            give(turn.place, handle(turn.place), What::Make);
        } else if (e.state == State::System && sends) {
            if (videoRoom(e) != Room::Now) continue;
            e.state = State::Video, e.read = now, --sends;
            pool[e.pool].used.units += e.units, pool[e.pool].used.tiles += e.units > 0;
            give(turn.place, handle(turn.place), What::Send);
        }
    }
}

bool Residency::made(Handle at, uint32_t bytes, uint32_t units) {
    const uint32_t i = placeOf(at);
    if (i == none || entries[i].state != State::Making) return false;
    auto& e = entries[i];
    --making, system += bytes, system -= e.bytes;
    e.bytes = bytes, e.units = units, e.state = State::System;
    return true;
}

bool Residency::invalidate(Handle at) {
    const uint32_t i = placeOf(at);
    if (i == none) return false;
    // Commands of this frame may be recorded already, so it counts as a reader.
    if (entries[i].state == State::Video) leave(i, now);
    forget(i);
    return true;
}

Residency::Totals Residency::totals() const {
    Totals t;
    for (uint32_t p = 0; p < pools; ++p) t.units[p] = uint32_t(pool[p].used.units), t.tiles[p] = uint32_t(pool[p].used.tiles), t.leaving[p] = uint32_t(pool[p].leaving.units);
    t.system = system, t.making = making, t.entries = uint32_t(entries.size() - unused.size()) - worn;
    return t;
}

// ---- Keys, in a hash table with open addresses

uint32_t Residency::slotFor(uint64_t key) const {
    key = (key ^ key >> 30) * 0xbf58476d1ce4e5b9u;
    key = (key ^ key >> 27) * 0x94d049bb133111ebu;
    return uint32_t(key ^ key >> 31) & uint32_t(buckets.size() - 1);
}

uint32_t Residency::find(uint64_t key) const {
    for (uint32_t s = slotFor(key); buckets[s] != none; s = next(s))
        if (entries[buckets[s]].key == key) return buckets[s];
    return none;
}

uint32_t Residency::add(const Want& w) {
    if (unused.empty() || w.pool >= pools) return none;
    const uint32_t i = unused.back();
    unused.pop_back();
    auto& e = entries[i];
    e.key = w.key, e.bytes = w.bytes, e.units = w.units, e.pool = uint8_t(w.pool);
    e.used = 0, e.root = e.early = false, e.state = State::Asked;
    if (w.flags & Copy) e.state = State::System, system += e.bytes;
    uint32_t s = slotFor(w.key);
    while (buckets[s] != none) s = next(s);
    buckets[s] = i;
    return i;
}

void Residency::unlist(uint64_t key) {
    uint32_t hole = slotFor(key);
    while (entries[buckets[hole]].key != key) hole = next(hole);
    // Those behind it move up, unless they would come before their place.
    for (uint32_t s = next(hole); buckets[s] != none; s = next(s)) {
        const uint32_t home = slotFor(entries[buckets[s]].key), mask = uint32_t(buckets.size() - 1);
        if (((s - home) & mask) >= ((s - hole) & mask)) buckets[hole] = buckets[s], hole = s;
    }
    buckets[hole] = none;
}

// ---- What a frame asks for

void Residency::touch(uint32_t i, bool early) {
    auto& e = entries[i];
    if (!early) {
        e.read = now; // the frame may draw it
        if (e.used == now && e.early) e.early = false, e.rank = 0;
    }
    if (e.used == now) return;
    if (e.resting) wake(i);
    e.used = now, e.rank = 0, e.held = false, e.early = early;
    if (touched.size() == entries.size()) return;
    touched.push_back(i);
    if (e.state != State::Video) askers.push_back(i);
}

void Residency::hold(Handle at) {
    for (uint32_t i = placeOf(at); i != none; i = placeOf(entries[i].parent)) {
        touch(i);
        if (entries[i].held) return;
        entries[i].held = true;
    }
}

// ---- Tiles out of use, in two lists: all of them, and for each pool those in
// video memory. They join when a frame does not ask for them any more. So both
// are in order of last use, and a view that stays the same costs nothing.

void Residency::settle() {
    for (const uint32_t i : before) {
        const auto& e = entries[i];
        if (e.used != asked && !e.resting && e.state != Free && e.state != Gone) rest(i);
    }
    before.clear();
}

void Residency::rest(uint32_t i) {
    auto& e = entries[i];
    if (e.root) return;
    if (e.state == State::Asked) {
        if (!e.empty) e.empty = true, empties.push_back(i);
        return;
    }
    e.resting = true;
    link(resting, i, 0);
    if (e.state == State::Video) link(pool[e.pool].idle, i, 1);
}

void Residency::wake(uint32_t i) {
    auto& e = entries[i];
    unlink(resting, i, 0);
    if (e.state == State::Video) unlink(pool[e.pool].idle, i, 1);
    e.resting = false;
}

void Residency::link(Idle& list, uint32_t i, int which) {
    entries[i].idle[which] = {list.last, none};
    (list.last == none ? list.first : entries[list.last].idle[which].after) = i;
    list.last = i;
}

void Residency::unlink(Idle& list, uint32_t i, int which) {
    const auto [prior, after] = entries[i].idle[which];
    (prior == none ? list.first : entries[prior].idle[which].after) = after;
    (after == none ? list.last : entries[after].idle[which].before) = prior;
}

// ---- What has to go

void Residency::give(uint32_t i, Handle at, What what) { const auto& e = entries[i]; out->push_back({e.key, at, what, e.pool, e.bytes, e.units}); }

// The place in video memory is free once the card is done with `frame`.
void Residency::leave(uint32_t i, uint32_t frame) {
    auto& e = entries[i];
    if (e.resting) unlink(pool[e.pool].idle, i, 1);
    pool[e.pool].leaving.units += e.units, pool[e.pool].leaving.tiles += e.units > 0;
    e.state = State::Leaving;
    left[(leftFirst + leftCount++) % left.size()] = {i, e.version, frame};
}

void Residency::release() {
    for (; leftCount && left[leftFirst].frame <= done && out->size() < most; --leftCount) {
        const auto [i, version, frame] = left[leftFirst];
        auto& e = entries[i];
        auto& p = pool[e.pool];
        leftFirst = (leftFirst + 1) % uint32_t(left.size());
        for (auto* a : {&p.leaving, &p.used}) a->units -= e.units, a->tiles -= e.units > 0;
        give(i, {number << 24 | i, version}, What::Leave);
        if (e.state == Gone) freeEntry(i);
        else e.state = State::System;
    }
}

// Drops the copy in system memory, or stops the making. Old handles are out of
// date from now on.
void Residency::forget(uint32_t i) {
    auto& e = entries[i];
    if (e.resting) wake(i);
    if (e.state != State::Asked) system -= e.bytes;
    if (e.state == State::Making) --making;
    const bool read = e.state == State::Leaving;
    unlist(e.key);
    ++e.version;
    e.state = Gone;
    if (!read) freeEntry(i);
}

void Residency::freeEntry(uint32_t i) {
    entries[i].state = Free;
    // After the last version an entry is never used again.
    if (entries[i].version) unused.push_back(i);
    else ++worn;
}

// Drops tiles out of use until so many more bytes fit, or none is left.
void Residency::makeRoom(uint64_t bytes) {
    while ((unused.size() < missing || system + bytes > systemMost) && resting.first != none && out->size() + 3 <= most) drop(resting.first);
}

// Picks tiles of a pool that hold `need` together: those out of use, then for a
// wanted tile the early ones, and with trade wanted ones of a rank clearly below.
// False if there are not enough, and then none is dropped.
bool Residency::pick(Pool& from, Amount need, const Entry& to) {
    picked.clear();
    const auto open = [&] { return (need.units || need.tiles) && out->size() + 2 * picked.size() + 3 <= most; };
    const auto take = [&](uint32_t i) {
        need.units -= std::min<uint64_t>(need.units, entries[i].units), need.tiles -= std::min<uint64_t>(need.tiles, 1);
        picked.push_back(i);
    };
    for (uint32_t i = from.idle.first; i != none && open(); i = entries[i].idle[1].after)
        if (entries[i].units) take(i);
    const size_t idle = picked.size();
    const auto turnOf = [&](uint32_t i) { return Turn{bits(entries[i].rank) | uint32_t(!entries[i].early) << 31, i}; };
    if (!to.early && open()) {
        if (!from.listed) {
            from.givers.clear();
            const auto own = uint8_t(&from - pool.data());
            for (const uint32_t i : touched) {
                const auto& e = entries[i];
                if (e.used == asked && e.state == State::Video && e.pool == own && e.units && !e.root && (e.early || (clearly > 0 && !e.held))) from.givers.push_back(turnOf(i));
            }
            std::make_heap(from.givers.begin(), from.givers.end(), std::greater<>());
            from.listed = true;
        }
        while (open() && !from.givers.empty()) {
            const uint32_t i = from.givers.front().place;
            if (!entries[i].early && to.rank <= entries[i].rank * clearly) break;
            take(i);
            std::pop_heap(from.givers.begin(), from.givers.end(), std::greater<>());
            from.givers.pop_back();
        }
    }
    if (!need.units && !need.tiles) return true;
    for (size_t k = idle; k < picked.size(); ++k) from.givers.push_back(turnOf(picked[k])), std::push_heap(from.givers.begin(), from.givers.end(), std::greater<>());
    return false;
}

Residency::Room Residency::videoRoom(const Entry& e) {
    if (!e.units) return Room::Now;
    auto& p = pool[e.pool];
    if (e.early && (p.tooMuch != ~uint64_t(0) || p.claimed.units)) return Room::No; // a wanted one still waits for room here
    const Amount taken{p.used.units - p.leaving.units + p.claimed.units + e.units, p.used.tiles - p.leaving.tiles + p.claimed.tiles + 1};
    if (taken.units > p.most.units || taken.tiles > p.most.tiles) {
        // Those that ask later have a lower rank and find no more than this one.
        if (e.units > p.most.units || e.units >= p.tooMuch) return Room::No;
        if (!pick(p, {taken.units - std::min<uint64_t>(taken.units, p.most.units), taken.tiles - std::min<uint64_t>(taken.tiles, p.most.tiles)}, e)) {
            p.tooMuch = e.units;
            return Room::No;
        }
        for (const uint32_t i : picked) dropVideo(i);
    }
    if (p.used.units + p.claimed.units + e.units <= p.most.units && p.used.tiles + p.claimed.tiles < p.most.tiles) return Room::Now;
    if (e.early) return Room::No;
    p.claimed.units += e.units, ++p.claimed.tiles; // so that no tile of lower rank takes what it waits for
    return Room::Later;
}

void Residency::dropVideo(uint32_t i) {
    auto& e = entries[i];
    if (e.read > done) return leave(i, e.read);
    if (e.resting) unlink(pool[e.pool].idle, i, 1);
    pool[e.pool].used.units -= e.units, pool[e.pool].used.tiles -= e.units > 0;
    e.state = State::System;
    give(i, handle(i), What::Leave);
}

// Drops a tile from both memories. This one has to be made again.
void Residency::drop(uint32_t i) {
    if (entries[i].state == State::Video) dropVideo(i);
    give(i, handle(i), What::Forget);
    forget(i);
}
