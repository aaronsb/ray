#pragma once
// A caller of residency.h that keeps its own books of what lies where, for tests.
#include "../src/residency/residency.h"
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
    enum Where { Asked, Making, System, Video };
    struct Tile { ResHandle at{}, parent{}; Where where = Asked; uint32_t pool = 0, bytes = 0, units = 0; bool root = false; uint64_t held = 0, asked = 0; };
    struct Place { uint32_t version, pool; std::vector<uint32_t> units; };
    struct Tally { uint64_t makes = 0, again = 0, sends = 0, drops = 0, forgets = 0; };

    const ResApi& api;
    ResTable* table;
    ResSetup setup;
    std::unordered_map<uint64_t, Tile> tiles;
    std::unordered_map<uint32_t, Place> places; // by the index of the handle
    std::vector<uint64_t> lastRead[RES_POOLS];  // of each unit, by a frame
    std::vector<uint32_t> freeUnits[RES_POOLS];
    std::unordered_map<uint64_t, uint32_t> madeBefore;
    std::vector<ResOrder> orders;
    uint64_t now = 0, done = 0, asked = 0, system = 0;
    Tally tally;

    Caller(const ResApi* a, const ResSetup& s, uint32_t room) : api(*a), table(a->create(&s)), setup(s), orders(room) {
        if (!table) fail("create gives no table");
        for (uint32_t p = 0; p < RES_POOLS; ++p) {
            lastRead[p].resize(s.video[p]);
            for (uint32_t k = uint32_t(s.video[p]); k--;) freeUnits[p].push_back(k);
        }
    }
    Caller(const Caller&) = delete;
    ~Caller() { api.destroy(table); }

    void begin(uint64_t frame, uint64_t finished) {
        now = frame, done = finished;
        if (!api.begin(table, now, done)) fail("begin refuses a frame");
    }
    uint32_t state(uint64_t key) const {
        const auto it = tiles.find(key);
        return it == tiles.end() ? uint32_t(RES_STALE) : api.state(table, it->second.at);
    }
    // This frame draws it, so the card reads its place until the frame is done.
    void draw(uint64_t key) {
        const auto& t = tiles.at(key);
        if (api.state(table, t.at) != RES_VIDEO) fail("a tile is drawn that is not there");
        reads(places.at(t.at.place));
    }
    void reads(const Place& p) { for (const uint32_t k : p.units) lastRead[p.pool][k] = now; }
    bool read(const Place& p) const { return std::any_of(p.units.begin(), p.units.end(), [&](uint32_t k) { return lastRead[p.pool][k] > done; }); }
    void want(std::vector<ResWant>& wants) {
        asked = now;
        for (auto& w : wants) {
            const auto it = tiles.find(w.key);
            w.at = it == tiles.end() ? ResHandle{} : it->second.at;
        }
        api.want(table, wants.data(), uint32_t(wants.size()));
        for (const auto& w : wants) {
            if (!w.at.version) continue;
            auto& t = tiles[w.key];
            if (t.at.version && (t.at.version != w.at.version || t.at.place != w.at.place)) fail("a tile lost its entry and nobody was told");
            if (!t.at.version) t.pool = w.pool, t.bytes = w.bytes, t.units = w.units;
            t.at = w.at, t.parent = w.parent, t.asked = now, keys[w.at.place] = w.key, t.root |= (w.flags & RES_ROOT) != 0;
        }
        kept.clear(); // what is in video memory and must not go in this frame
        for (const auto& w : wants) {
            if (w.flags & RES_ROOT && w.at.version) keep(w.key);
            if (w.flags & RES_SHOWN)
                for (const Tile* up = named(w.parent); up; up = named(up->parent)) keep(keys.at(up->at.place));
        }
    }
    void keep(uint64_t key) {
        auto& t = tiles.at(key);
        if (t.held == now) return;
        t.held = now;
        if (api.state(table, t.at) == RES_VIDEO) kept.push_back(key);
    }
    // The tile that a handle names, by the books.
    const Tile* named(ResHandle h) const {
        const auto key = keys.find(h.place);
        if (!h.version || key == keys.end()) return nullptr;
        const auto it = tiles.find(key->second);
        return it != tiles.end() && it->second.at.place == h.place && it->second.at.version == h.version ? &it->second : nullptr;
    }
    std::vector<uint64_t> kept;
    std::unordered_map<uint32_t, uint64_t> keys; // by the index of the handle

    // Returns the tiles to be made.
    std::vector<ResOrder> plan(uint32_t sends, uint32_t makes) {
        const uint32_t n = api.plan(table, sends, makes, orders.data(), uint32_t(orders.size()));
        std::vector<ResOrder> out;
        uint32_t sent = 0;
        for (uint32_t k = 0; k < n; ++k) {
            const auto& o = orders[k];
            const auto it = tiles.find(o.key);
            const bool current = it != tiles.end() && it->second.at.place == o.at.place && it->second.at.version == o.at.version;
            if (o.what != RES_LEAVE && !current) fail("an order for a tile that is not there");
            if (o.what == RES_MAKE) {
                auto& t = it->second;
                if (t.where != Asked || (t.asked != asked && t.held != asked)) fail("a tile is made that nobody asks for, or twice");
                t.where = Making, system += t.bytes, ++tally.makes;
                tally.again += madeBefore[o.key]++ > 0;
                out.push_back(o);
            } else if (o.what == RES_SEND) {
                auto& t = it->second;
                if (t.where != System || (t.asked != asked && t.held != asked)) fail("a tile is sent that is not made, or that nobody asks for");
                if (places.count(o.at.place)) fail("a tile is sent into a place that is still in use");
                if (freeUnits[t.pool].size() < t.units) fail("a tile is sent for which its pool has no room");
                Place p{o.at.version, t.pool, {}};
                for (uint32_t u = 0; u < t.units; ++u) p.units.push_back(freeUnits[t.pool].back()), freeUnits[t.pool].pop_back();
                if (read(p)) fail("a place is written while a frame reads it");
                reads(p); // the commands of this frame write it
                places[o.at.place] = p, t.where = Video, ++sent, ++tally.sends;
            } else if (o.what == RES_LEAVE) {
                const auto p = places.find(o.at.place);
                if (p == places.end() || p->second.version != o.at.version) fail("a place is given back that was not in use");
                if (read(p->second)) fail("a place is given back while a frame reads it");
                for (const uint32_t u : p->second.units) freeUnits[p->second.pool].push_back(u);
                places.erase(p), ++tally.drops;
                if (current) it->second.where = System;
            } else {
                if (it->second.held == now || it->second.root) fail("a parent of what is shown, or a root, is forgotten");
                if (it->second.where != Asked) system -= it->second.bytes;
                if (api.state(table, o.at) != RES_STALE) fail("a handle is valid after its tile was dropped");
                tiles.erase(it), ++tally.forgets;
            }
        }
        for (const uint64_t key : kept)
            if (const auto it = tiles.find(key); it == tiles.end() || api.state(table, it->second.at) != RES_VIDEO) fail("a parent of what is shown, or a root, is dropped");
        if (sent > sends) fail("more is sent than allowed");
        check();
        return out;
    }
    bool made(ResHandle at, uint64_t key, uint32_t bytes, uint32_t units) {
        const auto it = tiles.find(key);
        const bool waits = it != tiles.end() && it->second.at.place == at.place && it->second.at.version == at.version && it->second.where == Making;
        if (bool(api.made(table, at, bytes, units)) != waits) fail(waits ? "a made tile is refused" : "a tile is taken that nobody waits for");
        if (waits) system += bytes, system -= it->second.bytes, it->second.bytes = bytes, it->second.units = units, it->second.where = System;
        return waits;
    }
    void invalidate(uint64_t key) {
        const auto t = tiles.at(key);
        if (!api.invalidate(table, t.at)) fail("a valid handle is refused");
        if (api.state(table, t.at) != RES_STALE || api.invalidate(table, t.at) || api.made(table, t.at, t.bytes, t.units)) fail("a handle is valid after its tile was invalidated");
        if (t.where != Asked) system -= t.bytes;
        tiles.erase(key);
    }
    void check() const {
        const auto s = api.totals(table);
        if (s.system != system) fail("the bytes in use differ from those of the caller");
        for (uint32_t p = 0; p < RES_POOLS; ++p)
            if (s.video[p] + freeUnits[p].size() != setup.video[p] || s.leaving[p] > s.video[p]) fail("the units in use differ from those of the caller");
        if (s.entries > setup.entries) fail("more entries are in use than there are");
    }
};
