// What holds for any module, for the tests of each.
#pragma once
#include "graph.h"
#include <algorithm>
#include <cstdio>
#include <set>
#include <sstream>
#include <stdexcept>

namespace checks {
using namespace graph;

inline int bad = 0;
inline void check(bool ok, const std::string& what) {
    if (!ok && ++bad <= 40) std::printf("FAILED: %s\n", what.c_str());
}

// All values of a graph, also of what found no room.
using All = std::map<std::string, Value>;
inline All everything(Graph& g) {
    All out;
    for (Entry* e : g.entries(true)) for (const Rule& r : g.module.rules) if (r.kinds & e->kind) out[e->id + "." + r.name] = g.get(*e, r.name);
    return out;
}
inline std::vector<std::string> differences(const All& a, const All& b) {
    std::vector<std::string> out;
    for (const auto& [name, v] : a) if (const auto it = b.find(name); it == b.end() || !it->second.same(v)) out.push_back(name);
    for (const auto& [name, v] : b) if (!a.count(name)) out.push_back(name);
    return out;
}
inline std::string idOf(const std::string& name) { return name.substr(0, name.rfind('.')); }
inline std::string propertyOf(const std::string& name) { return name.substr(name.rfind('.') + 1); }

// Ask for everything in an order of its own, on a graph that knows nothing yet.
inline void anyOrder(const Module& module, uint64_t seed) {
    Graph first(module, seed);
    const std::string expected = asLines(first, true);
    std::vector<std::string> asks;
    for (const auto& [name, v] : everything(first)) asks.push_back(name);
    for (uint64_t round = 1; round < 4; ++round) {
        Graph g(module, seed);
        std::sort(asks.begin(), asks.end(), [&](const auto& a, const auto& b) { return keyed(round, a) < keyed(round, b); });
        for (const auto& name : asks) {
            Entry* e = g.find(idOf(name));
            if (!e) throw std::runtime_error("no " + name);
            g.get(*e, propertyOf(name));
        }
        check(asLines(g, true) == expected, "seed " + std::to_string(seed) + " depends on the order of asking");
    }
}

// Two new rows, one that rolls dice, at the front and at the back of the table.
inline void newProperty(const Module& module, uint64_t seed) {
    Graph before(module, seed);
    for (const bool front : {true, false}) {
        Module more = module;
        const std::vector<Rule> rows{{"luck", "", ~0u, "test", [](Ask& a) { return a.dice(); }}, {"twice", "", ~0u, "test", [](Ask& a) { return 2 * a("luck"); }}};
        more.rules.insert(front ? more.rules.begin() : more.rules.end(), rows.begin(), rows.end());
        Graph after(more, seed);
        All now = everything(after);
        for (auto it = now.begin(); it != now.end();) it = propertyOf(it->first) == "luck" || propertyOf(it->first) == "twice" ? now.erase(it) : std::next(it);
        check(differences(everything(before), now).empty(), "a new property changes old values of seed " + std::to_string(seed));
    }
}

// Another kind that grows beside the others, two of it on every entry, and one that somebody
// stated.
inline void newKind(const Module& module, uint64_t seed) {
    constexpr Kinds extra = 1u << 31;
    Module more = module;
    for (Kind& k : more.kinds) k.growths.push_back({extra, "extras", "x"});
    more.kinds.push_back({extra, "extra", {}});
    for (Rule& r : more.rules) r.kinds &= ~extra;
    more.rules.push_back({"extras", "", ~extra, "test", [](Ask&) { return 2.; }});
    more.rules.push_back({module.there, "", extra, "test", [](Ask&) { return "yes"; }});
    more.rules.push_back({module.order, "", extra, "test", [](Ask& a) { return a.dice(); }});
    Graph before(module, seed), after(more, seed);
    All now = everything(after);
    size_t found = 0;
    for (auto it = now.begin(); it != now.end();) {
        const std::string id = idOf(it->first), last = id.substr(id.rfind('.') + 1);
        const bool one = last == "x1" || last == "x2";
        found += one, it = one || propertyOf(it->first) == "extras" ? now.erase(it) : std::next(it);
    }
    check(found == 4 * before.entries(true).size(), "the new kind does not grow on every entry of seed " + std::to_string(seed));
    check(differences(everything(before), now).empty(), "a new kind changes old values of seed " + std::to_string(seed));
    const Read mine = fromLines(more, asLines(after) + "{\"id\":\"mine\",\"kind\":\"extra\",\"" + module.order + "\":3}\n");
    Graph with(more, mine.seed, mine.statements);
    const std::string out = asLines(with);
    const Read back = fromLines(more, out);
    Graph again(more, back.seed, back.statements);
    check(with.find("mine") && with.find("mine")->kind == extra && asLines(again) == out, "somebody's own entry of the second kind is lost");
    bool wrong = false;
    try { fromLines(more, "{\"id\":\"x1\",\"kind\":\"" + module.kind(module.kinds[0].growths[0].kind).name + "\"}"); } catch (const std::exception&) { wrong = true; }
    check(wrong, "an id of one kind passes for another");
}

// What needs a value, all the way down, as the formulas themselves asked.
inline std::set<std::string> below(Graph& g, const std::string& changed) {
    std::map<std::string, std::vector<std::string>> readers;
    for (Entry* e : g.entries(true)) for (const auto& [name, k] : e->known) for (const std::string& a : k.asked)
        readers[a.find('.') == std::string::npos ? e->id + "." + a : a].push_back(e->id + "." + name);
    std::set<std::string> out{changed};
    std::vector<std::string> todo{changed};
    while (!todo.empty()) {
        const std::string at = todo.back();
        todo.pop_back();
        for (const auto& r : readers[at]) if (out.insert(r).second) todo.push_back(r);
    }
    return out;
}

// One cause is stated anew. Only what asked for it, before or after, may move. fits:
// what is settled entry by entry, if anything is. shares: numbers that stay below 1.
inline void oneCause(const Module& module, uint64_t seed, const std::string& fits = {}, const std::set<std::string>& shares = {}) {
    Graph before(module, seed);
    const All old = everything(before);
    const auto counts = [&](const Entry& e, const std::string& property) { for (const Growth& g : module.kind(e.kind).growths) if (g.count == property) return true; return false; };
    std::vector<std::string> drawn;
    for (const auto& [name, v] : old) if (v.origin == Origin::Drawn && v.is() && !v.isText && !counts(*before.find(idOf(name)), propertyOf(name))) drawn.push_back(name);
    if (drawn.empty()) return;
    const std::string cause = drawn[keyed(seed, "which") % drawn.size()], id = idOf(cause);
    const double was = old.at(cause).number;
    Read read;
    char text[64];
    std::snprintf(text, sizeof text, "=%.6g", was * (shares.count(propertyOf(cause)) ? .7 : 1.3) + (was == 0 ? .01 : 0));
    state(module, read, cause + text);
    Graph after(module, seed, read.statements);
    const All now = everything(after);
    std::set<std::string> may = below(before, cause);
    const auto add = [&](const std::set<std::string>& s) { may.insert(s.begin(), s.end()); };
    add(below(after, cause));
    Entry* changed = after.find(id);
    if (!fits.empty() && changed->parent && std::count(module.placing.begin(), module.placing.end(), propertyOf(cause))) // it goes first now, and every neighbor may ask it
        for (const auto& e : after.children(*changed->parent)) for (Graph* g : {&before, &after}) add(below(*g, e->id + "." + fits));
    int moved = 0;
    for (const auto& name : differences(old, now)) {
        bool allowed = may.count(name);
        Entry* e = after.find(idOf(name));
        if (!e) e = before.find(idOf(name));
        for (Entry* up = e->parent; up && !allowed; up = up->parent) // it comes and goes with what it grows out of
            for (const Rule& r : module.rules) if (const std::string of = up->id + "." + r.name; r.name == module.there || counts(*up, r.name)) allowed |= may.count(of) && !(old.count(of) && now.count(of) && old.at(of).same(now.at(of)));
        check(allowed, "seed " + std::to_string(seed) + ": " + cause + " changed " + name + ", which never asked for it"), ++moved;
    }
    check(moved > 0, "seed " + std::to_string(seed) + ": " + cause + " changed nothing");
}

// Read again, a file gives the same text, also with things that somebody stated.
inline void outAndIn(const Module& module, uint64_t seed, const std::vector<std::string>& stated) {
    Read read;
    Graph plain(module, seed);
    const std::string one = asLines(plain);
    const Read back = fromLines(module, one);
    check(back.seed == seed && back.statements.empty(), "a generated file states something, seed " + std::to_string(seed));
    Graph again(module, back.seed, back.statements);
    check(asLines(again) == one, "out and in again differs, seed " + std::to_string(seed));
    for (const auto& s : stated) state(module, read, s);
    Graph changed(module, seed, read.statements);
    const std::string two = asLines(changed);
    const Read third = fromLines(module, two);
    Graph same(module, third.seed, third.statements);
    check(asLines(same) == two, "stated things do not survive out and in, seed " + std::to_string(seed));
    for (const auto& s : read.statements) check(two.find("{\"id\":\"" + s.id + "\"") != std::string::npos, s.id + " was stated and is not there, seed " + std::to_string(seed));
    check(two != one, "stated things change nothing, seed " + std::to_string(seed));
    const Read kept = fromLines(module, keeping(module, "2026-12-25") + one);
    Graph held(module, kept.seed, kept.statements, kept.kept);
    check(asLines(held) == one, "keeping changes seed " + std::to_string(seed));
}

// One entry as the root: its line, that of its parent, and all below, word for word.
inline void anyRoot(const Module& module, uint64_t seed) {
    Graph g(module, seed);
    const auto id = [](const std::string& line) { return line.substr(7, line.find('"', 7) - 7); };
    std::map<std::string, std::string> lines;
    std::istringstream all(asLines(g));
    for (std::string l; std::getline(all, l);) lines[id(l)] = l;
    for (Entry* e : g.entries()) {
        if (!e->parent) continue;
        std::istringstream some(asLines(g, false, e->id));
        size_t count = 0, expected = 1;
        for (std::string l; std::getline(some, l); ++count) check(lines[id(l)] == l, "another line from " + e->id);
        for (Entry* other : g.entries()) for (Entry* up = other; up; up = up->parent) expected += up == e;
        check(count == expected, "a wrong number of lines from " + e->id);
    }
}

inline void circle(const Module& module) {
    Module odd = module;
    odd.rules.push_back({"egg", "", ~0u, "", [](Ask& a) { return a("hen"); }}), odd.rules.push_back({"hen", "", ~0u, "", [](Ask& a) { return a("egg"); }});
    Graph g(odd, 1);
    bool found = false;
    try { g.get(g.root(), "egg"); } catch (const std::exception&) { found = true; }
    check(found, "a circle of properties is not noticed");
}

// The names fit together, and each add-on asks others for just what its contract says.
inline std::set<std::string> beyondContract(const Module& module, const std::vector<uint64_t>& seeds) {
    std::set<std::string> used, out;
    for (const uint64_t seed : seeds) {
        Graph g(module, seed);
        everything(g);
        for (Entry* e : g.entries(true)) for (const auto& [name, known] : e->known) {
            const std::string by = module.rule(e->kind, name)->by;
            if (by.empty()) continue;
            for (const std::string& a : known.asked) {
                const bool own = a.find('.') == std::string::npos;
                const Entry* of = own ? e : g.find(idOf(a));
                const std::string property = own ? a : propertyOf(a);
                if (module.rule(of->kind, property)->by == by) continue;
                bool said = false;
                for (const Need& n : module.contracts.at(by)) if (n.property == property && n.kinds & of->kind) said = true, used.insert(by + " " + property);
                if (!said) out.insert(by + " asks for " + property + " of " + module.kind(of->kind).name + ", which its contract does not say");
            }
        }
    }
    for (const auto& [by, needs] : module.contracts) for (const Need& n : needs) if (!used.count(by + " " + n.property)) out.insert(by + " says that it needs " + n.property + ", and never asks for it");
    return out;
}
inline void contracts(const Module& module, const std::vector<uint64_t>& seeds) {
    for (const auto& f : module.faults()) check(false, f);
    for (const auto& f : beyondContract(module, seeds)) check(false, f);
}

// All of it, for one seed.
inline void any(const Module& module, uint64_t seed, const std::vector<std::string>& stated, const std::string& fits = {}, const std::set<std::string>& shares = {}) {
    anyOrder(module, seed), newProperty(module, seed), newKind(module, seed), oneCause(module, seed, fits, shares), outAndIn(module, seed, stated), anyRoot(module, seed);
}

} // namespace checks
