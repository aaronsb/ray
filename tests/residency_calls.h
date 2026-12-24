#pragma once
// What the tests of residency.h share: both versions called side by side, and a
// caller that keeps its own books of what lies where.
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

#ifdef RAY_RUST_TRIAL
// Calls C++ and Rust with the same input, and stops at the first difference.
struct Both {
    ResTable *a, *b;
    static const ResApi& A() { return *residency_cpp(); }
    static const ResApi& B() { return *residency_rust(); }
    static uint32_t same(uint32_t a, uint32_t b, const char* call) {
        if (a != b) fail(std::string("C++ and Rust differ in ") + call + ": " + std::to_string(a) + " and " + std::to_string(b));
        return a;
    }
    static Both& of(ResTable* t) { return *reinterpret_cast<Both*>(t); }
    static const Both& of(const ResTable* t) { return *reinterpret_cast<const Both*>(t); }
    static const ResApi* api() {
        static const ResApi both{
            [](const ResSetup* s) -> ResTable* {
                Both two{A().create(s), B().create(s)};
                same(two.a != nullptr, two.b != nullptr, "create");
                return two.a ? reinterpret_cast<ResTable*>(new Both(two)) : nullptr;
            },
            [](ResTable* t) { A().destroy(of(t).a), B().destroy(of(t).b), delete &of(t); },
            [](ResTable* t, uint64_t now, uint64_t done) { return same(A().begin(of(t).a, now, done), B().begin(of(t).b, now, done), "begin"); },
            [](ResTable* t, ResWant* w, uint32_t n) {
                std::vector<ResWant> other(w, w + n);
                same(A().want(of(t).a, w, n), B().want(of(t).b, other.data(), n), "want");
                for (uint32_t k = 0; k < n; ++k)
                    if (w[k].state != other[k].state || w[k].at.place != other[k].at.place || w[k].at.version != other[k].at.version) fail("C++ and Rust differ in a handle or state of want");
                return A().state(of(t).a, {}); // 0
            },
            [](ResTable* t, uint32_t sends, uint32_t makes, ResOrder* o, uint32_t room) {
                std::vector<ResOrder> other(room);
                const uint32_t n = same(A().plan(of(t).a, sends, makes, o, room), B().plan(of(t).b, sends, makes, other.data(), room), "the number of orders");
                static_assert(sizeof(ResOrder) == 24); // no gaps, so bytes can be compared
                if (n && std::memcmp(o, other.data(), n * sizeof *o)) fail("C++ and Rust differ in an order");
                return n;
            },
            [](ResTable* t, ResHandle h, uint32_t size) { return same(A().made(of(t).a, h, size), B().made(of(t).b, h, size), "made"); },
            [](ResTable* t, ResHandle h) { return same(A().invalidate(of(t).a, h), B().invalidate(of(t).b, h), "invalidate"); },
            [](const ResTable* t, ResHandle h) { return same(A().state(of(t).a, h), B().state(of(t).b, h), "state"); },
            [](const ResTable* t) {
                const auto x = A().totals(of(t).a), y = B().totals(of(t).b);
                static_assert(sizeof x == 32);
                if (std::memcmp(&x, &y, sizeof x)) fail("C++ and Rust differ in totals");
                return x;
            },
        };
        return &both;
    }
};
#endif

// Follows the orders, and checks each against its own books. Places in video
// memory are numbers here. The one that came free last is used first, which
// shows best when it came free too early.
struct Caller {
    enum Where { Asked, Making, System, Video };
    struct Tile { ResHandle at{}, parent{}; Where where = Asked; uint32_t size = 0; bool root = false; uint64_t held = 0, asked = 0; };
    struct Place { uint32_t version; uint32_t slot, size; };
    struct Tally { uint64_t makes = 0, again = 0, sends = 0, drops = 0, forgets = 0; };

    const ResApi& api;
    ResTable* table;
    ResSetup setup;
    std::unordered_map<uint64_t, Tile> tiles;
    std::unordered_map<uint32_t, Place> places; // by the index of the handle
    std::vector<uint64_t> lastRead;             // of each slot, by a frame
    std::vector<uint32_t> freeSlots;
    std::unordered_map<uint64_t, uint32_t> madeBefore;
    std::vector<ResOrder> orders;
    uint64_t now = 0, done = 0, video = 0, system = 0;
    Tally tally;

    Caller(const ResApi* a, const ResSetup& s, uint32_t room) : api(*a), table(a->create(&s)), setup(s), orders(room) {
        if (!table) fail("create gives no table");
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
        lastRead[places.at(t.at.place).slot] = now;
    }
    void want(std::vector<ResWant>& wants) {
        for (auto& w : wants) {
            const auto it = tiles.find(w.key);
            w.at = it == tiles.end() ? ResHandle{} : it->second.at;
        }
        api.want(table, wants.data(), uint32_t(wants.size()));
        for (const auto& w : wants) {
            if (!w.at.version) continue;
            auto& t = tiles[w.key];
            if (t.at.version && (t.at.version != w.at.version || t.at.place != w.at.place)) fail("a tile lost its entry and nobody was told");
            if (!t.at.version) t.size = w.size;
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
                if (t.where != Asked || (t.asked != now && t.held != now)) fail("a tile is made that nobody asks for, or twice");
                t.where = Making, system += t.size, ++tally.makes;
                tally.again += madeBefore[o.key]++ > 0;
                out.push_back(o);
            } else if (o.what == RES_SEND) {
                auto& t = it->second;
                if (t.where != System || (t.asked != now && t.held != now)) fail("a tile is sent that is not made, or that nobody asks for");
                if (places.count(o.at.place)) fail("a tile is sent into a place that is still in use");
                if (freeSlots.empty()) freeSlots.push_back(uint32_t(lastRead.size())), lastRead.push_back(0);
                const uint32_t slot = freeSlots.back();
                freeSlots.pop_back();
                if (lastRead[slot] > done) fail("a place is written while a frame reads it");
                places[o.at.place] = {o.at.version, slot, t.size};
                t.where = Video, video += t.size, ++sent, ++tally.sends;
            } else if (o.what == RES_LEAVE) {
                const auto p = places.find(o.at.place);
                if (p == places.end() || p->second.version != o.at.version) fail("a place is given back that was not in use");
                if (lastRead[p->second.slot] > done) fail("a place is given back while a frame reads it");
                video -= p->second.size, freeSlots.push_back(p->second.slot), places.erase(p), ++tally.drops;
                if (current) it->second.where = System;
            } else {
                if (it->second.held == now || it->second.root) fail("a parent of what is shown, or a root, is forgotten");
                if (it->second.where != Asked) system -= it->second.size;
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
    bool made(ResHandle at, uint64_t key, uint32_t size) {
        const auto it = tiles.find(key);
        const bool waits = it != tiles.end() && it->second.at.place == at.place && it->second.at.version == at.version && it->second.where == Making;
        if (bool(api.made(table, at, size)) != waits) fail(waits ? "a made tile is refused" : "a tile is taken that nobody waits for");
        if (waits) system += size, system -= it->second.size, it->second.size = size, it->second.where = System;
        return waits;
    }
    void invalidate(uint64_t key) {
        const auto t = tiles.at(key);
        if (!api.invalidate(table, t.at)) fail("a valid handle is refused");
        if (api.state(table, t.at) != RES_STALE || api.invalidate(table, t.at) || api.made(table, t.at, t.size)) fail("a handle is valid after its tile was invalidated");
        if (t.where != Asked) system -= t.size;
        tiles.erase(key);
    }
    void check() const {
        const auto s = api.totals(table);
        if (s.video != video || s.system != system) fail("the bytes in use differ from those of the caller");
        if (video > setup.video) fail("more is in video memory than allowed");
        if (s.entries > setup.entries) fail("more entries are in use than there are");
    }
};
