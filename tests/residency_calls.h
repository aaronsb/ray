#pragma once
// A caller of residency.h that keeps its own books of what lies where, for tests.
#include "../src/apps/ray/residency.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

[[noreturn]] inline void fail(const std::string& what) {
    printf("FAILED: %s\n", what.c_str());
    std::fflush(stdout);
    std::exit(1);
}

// Follows the orders, and checks each against its own books. Each unit of a pool
// has a number here, as a slot or a page. The one that came free last is used
// first, which shows best when it came free too early.
struct Caller {
    using Handle = Residency::Handle;
    using State = Residency::State;
    using What = Residency::What;
    using Want = Residency::Want;
    using Order = Residency::Order;
    static constexpr uint32_t pools = Residency::pools;
    enum Where { Asked, Making, System, Video };
    struct Tile { Handle at, parent; Where where = Asked; uint32_t pool = 0, bytes = 0, units = 0; bool root = false; uint64_t held = 0, asked = 0, needed = 0; }; // needed: asked for, and not only early
    struct Place { uint32_t version, pool; std::vector<uint32_t> units; };
    struct Tally { uint64_t makes = 0, again = 0, sends = 0, drops = 0, forgets = 0; };

    Residency table;
    Residency::Setup setup;
    std::unordered_map<uint64_t, Tile> tiles;
    std::unordered_map<uint32_t, Place> places; // by the index of the handle
    std::vector<uint64_t> lastRead[pools];  // of each unit, by a frame
    std::vector<uint32_t> freeUnits[pools];
    std::unordered_map<uint64_t, uint32_t> madeBefore;
    std::vector<Order> orders;
    uint32_t room; // for orders in one call
    uint64_t now = 0, done = 0, asked = 0, system = 0;
    Tally tally;

    Caller(const Residency::Setup& s, uint32_t most) : table(s), setup(s), room(most) {
        for (uint32_t p = 0; p < pools; ++p) {
            lastRead[p].resize(s.video[p].units);
            for (uint32_t k = s.video[p].units; k--;) freeUnits[p].push_back(k);
        }
    }
    Caller(const Caller&) = delete;

    void begin(uint64_t frame, uint64_t finished) {
        now = frame, done = finished;
        if (!table.begin(now, done)) fail("begin refuses a frame");
    }
    State state(uint64_t key) const {
        const auto it = tiles.find(key);
        return it == tiles.end() ? State::Stale : table.state(it->second.at);
    }
    // This frame draws it, so the card reads its place until the frame is done.
    void draw(uint64_t key) {
        const auto& t = tiles.at(key);
        if (table.state(t.at) != State::Video) fail("a tile is drawn that is not there");
        reads(places.at(t.at.place));
    }
    void reads(const Place& p) { for (const uint32_t k : p.units) lastRead[p.pool][k] = now; }
    bool read(const Place& p) const { return std::any_of(p.units.begin(), p.units.end(), [&](uint32_t k) { return lastRead[p.pool][k] > done; }); }
    void want(std::vector<Want>& wants) {
        asked = now;
        for (auto& w : wants) {
            const auto it = tiles.find(w.key);
            w.at = it == tiles.end() ? Handle{} : it->second.at;
        }
        table.want(wants.data(), wants.size());
        for (const auto& w : wants) {
            if (!w.at.version) continue;
            auto& t = tiles[w.key];
            if (t.at.version && (t.at.version != w.at.version || t.at.place != w.at.place)) fail("a tile lost its entry and nobody was told");
            if (!t.at.version) {
                t.pool = w.pool, t.bytes = w.bytes, t.units = w.units;
                if (w.flags & Residency::Copy) t.where = System, system += t.bytes;
            }
            t.at = w.at, t.asked = now, keys[w.at.place] = w.key;
            if (w.flags & Residency::Early && t.needed == now) continue; // what the view wants counts
            t.parent = w.parent;
            if (w.flags & Residency::Early) continue;
            t.needed = now, t.root |= (w.flags & Residency::Root) != 0;
        }
        kept.clear(); // what is in video memory and must not go in this frame
        for (const auto& w : wants) {
            if (w.flags & Residency::Early) continue;
            if (w.flags & Residency::Root && w.at.version) keep(w.key);
            if (w.flags & Residency::Shown)
                for (const Tile* up = named(w.parent); up; up = named(up->parent)) keep(keys.at(up->at.place));
        }
    }
    void keep(uint64_t key) {
        auto& t = tiles.at(key);
        if (t.held == now) return;
        t.held = now;
        if (table.state(t.at) == State::Video) kept.push_back(key);
    }
    // The tile that a handle names, by the books.
    const Tile* named(Handle h) const {
        const auto key = keys.find(h.place);
        if (!h.version || key == keys.end()) return nullptr;
        const auto it = tiles.find(key->second);
        return it != tiles.end() && it->second.at.place == h.place && it->second.at.version == h.version ? &it->second : nullptr;
    }
    std::vector<uint64_t> kept;
    std::unordered_map<uint32_t, uint64_t> keys; // by the index of the handle

    // Returns the tiles to be made.
    std::vector<Order> plan(uint32_t sends, uint32_t makes, uint32_t into = ~0u) {
        orders.clear();
        table.plan(sends, makes, orders, room, into);
        if (orders.size() > room) fail("there are more orders than allowed");
        std::vector<Order> out;
        uint32_t sent = 0;
        for (const auto& o : orders) {
            const auto it = tiles.find(o.key);
            const bool current = it != tiles.end() && it->second.at.place == o.at.place && it->second.at.version == o.at.version;
            if (o.what != What::Leave && !current) fail("an order for a tile that is not there");
            if (o.what == What::Make) {
                auto& t = it->second;
                if (t.where != Asked || (t.asked != asked && t.held != asked)) fail("a tile is made that nobody asks for, or twice");
                t.where = Making, system += t.bytes, ++tally.makes;
                tally.again += madeBefore[o.key]++ > 0;
                out.push_back(o);
            } else if (o.what == What::Send) {
                auto& t = it->second;
                if (t.where != System || (t.asked != asked && t.held != asked)) fail("a tile is sent that is not made, or that nobody asks for");
                if (places.count(o.at.place)) fail("a tile is sent into a place that is still in use");
                if (freeUnits[t.pool].size() < t.units) fail("a tile is sent for which its pool has no room");
                Place p{o.at.version, t.pool, {}};
                for (uint32_t u = 0; u < t.units; ++u) p.units.push_back(freeUnits[t.pool].back()), freeUnits[t.pool].pop_back();
                if (read(p)) fail("a place is written while a frame reads it");
                reads(p); // the commands of this frame write it
                if (!(into >> t.pool & 1)) fail("a tile is sent into a pool that was left out");
                places[o.at.place] = p, t.where = Video, ++sent, ++tally.sends;
            } else if (o.what == What::Leave) {
                const auto p = places.find(o.at.place);
                if (p == places.end() || p->second.version != o.at.version) fail("a place is given back that was not in use");
                if (read(p->second)) fail("a place is given back while a frame reads it");
                for (const uint32_t u : p->second.units) freeUnits[p->second.pool].push_back(u);
                places.erase(p), ++tally.drops;
                if (current) it->second.where = System;
            } else {
                if (it->second.held == now || it->second.root) fail("a parent of what is shown, or a root, is forgotten");
                if (it->second.where != Asked) system -= it->second.bytes;
                if (table.state(o.at) != State::Stale) fail("a handle is valid after its tile was dropped");
                tiles.erase(it), ++tally.forgets;
            }
        }
        for (const uint64_t key : kept)
            if (const auto it = tiles.find(key); it == tiles.end() || table.state(it->second.at) != State::Video) fail("a parent of what is shown, or a root, is dropped");
        if (sent > sends) fail("more is sent than allowed");
        // Early tiles must not hold places that a wanted one waits for.
        if (asked == now && sent < sends && orders.size() + 200 < room) {
            std::array<uint32_t, pools> early{};
            for (const auto& [key, t] : tiles)
                if (t.asked == now && t.needed != now && t.held != now && !t.root && t.units && table.state(t.at) == State::Video) early[t.pool] += t.units;
            for (const auto& [key, t] : tiles)
                if ((t.needed == now || t.held == now) && t.where == System && table.state(t.at) == State::System && t.units && (into >> t.pool & 1) && early[t.pool] >= t.units) fail("an early tile holds a place that a wanted one waits for");
        }
        check();
        return out;
    }
    bool made(Handle at, uint64_t key, uint32_t bytes, uint32_t units) {
        const auto it = tiles.find(key);
        const bool waits = it != tiles.end() && it->second.at.place == at.place && it->second.at.version == at.version && it->second.where == Making;
        if (bool(table.made(at, bytes, units)) != waits) fail(waits ? "a made tile is refused" : "a tile is taken that nobody waits for");
        if (waits) system += bytes, system -= it->second.bytes, it->second.bytes = bytes, it->second.units = units, it->second.where = System;
        return waits;
    }
    void invalidate(uint64_t key) {
        const auto t = tiles.at(key);
        if (!table.invalidate(t.at)) fail("a valid handle is refused");
        if (table.state(t.at) != State::Stale || table.invalidate(t.at) || table.made(t.at, t.bytes, t.units)) fail("a handle is valid after its tile was invalidated");
        if (t.where != Asked) system -= t.bytes;
        tiles.erase(key);
    }
    void check() const {
        const auto s = table.totals();
        if (s.system != system) fail("the bytes in use differ from those of the caller");
        for (uint32_t p = 0; p < pools; ++p)
            if (s.units[p] + freeUnits[p].size() != setup.video[p].units || s.leaving[p] > s.units[p]) fail("the units in use differ from those of the caller");
        std::array<uint32_t, pools> held{};
        for (const auto& [at, p] : places) held[p.pool] += !p.units.empty();
        for (uint32_t p = 0; p < pools; ++p)
            if (held[p] != s.tiles[p] || held[p] > setup.video[p].tiles) fail("a pool holds more tiles than allowed, or counts them wrong");
        if (s.entries > setup.entries) fail("more entries are in use than there are");
    }
};
