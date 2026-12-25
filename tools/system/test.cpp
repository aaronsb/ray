// The rules that a generated system keeps. test [HOW MANY SYSTEMS] [sun.jsonl]
#include "graph.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>

using namespace graph;
static int bad = 0;
static void check(bool ok, const std::string& what) {
    if (!ok && ++bad <= 40) std::printf("FAILED: %s\n", what.c_str());
}
static const std::vector<Rule> table = rules();

// All values of a system, also of what found no room.
using All = std::map<std::string, Value>;
static All everything(System& s) {
    All out;
    for (Body* b : s.bodies(true)) for (const Rule& r : s.table()) if (r.bodies & b->kind) out[b->id + "." + r.name] = s.get(*b, r.name);
    return out;
}
static std::vector<std::string> differences(const All& a, const All& b) {
    std::vector<std::string> out;
    for (const auto& [name, v] : a) if (const auto it = b.find(name); it == b.end() || !it->second.same(v)) out.push_back(name);
    for (const auto& [name, v] : b) if (!a.count(name)) out.push_back(name);
    return out;
}

// Ask for everything in an order of its own, on a system that knows nothing yet.
static void anyOrder(uint64_t seed) {
    System first(seed);
    const std::string expected = asLines(first, true);
    std::vector<std::pair<std::string, std::string>> asks;
    for (const auto& [name, v] : everything(first)) asks.emplace_back(name.substr(0, name.rfind('.')), name.substr(name.rfind('.') + 1));
    for (uint64_t round = 1; round < 4; ++round) {
        System s(seed);
        std::sort(asks.begin(), asks.end(), [&](const auto& a, const auto& b) { return keyed(round, a.first + a.second) < keyed(round, b.first + b.second); });
        const auto reach = [&](const std::string& id) -> Body& { // without a look at any other value
            if (id == "star") return s.star();
            const size_t dot = id.find('.');
            for (const auto& p : s.around(s.star())) {
                if (p->id == id) return *p;
                if (dot != std::string::npos && p->id == id.substr(0, dot)) for (const auto& m : s.around(*p)) if (m->id == id) return *m;
            }
            throw std::runtime_error("no " + id);
        };
        for (const auto& [id, name] : asks) s.get(reach(id), name);
        check(asLines(s, true) == expected, "seed " + std::to_string(seed) + " depends on the order of asking");
    }
}

// Two new rows, one that rolls dice, at the front and at the back of the table.
static void newProperty(uint64_t seed) {
    System before(seed);
    for (const bool front : {true, false}) {
        auto more = table;
        const std::vector<Rule> rows{{"luck", "", Star | Planet | Moon, "test", [](Ask& a) { return a.dice(); }}, {"twice", "", Star | Planet | Moon, "test", [](Ask& a) { return 2 * a("luck") + a("mass"); }}};
        more.insert(front ? more.begin() : more.end(), rows.begin(), rows.end());
        System after(seed, {}, more);
        All now = everything(after);
        for (auto it = now.begin(); it != now.end();) it = it->first.find(".luck") != std::string::npos || it->first.find(".twice") != std::string::npos ? now.erase(it) : std::next(it);
        check(differences(everything(before), now).empty(), "a new property changes old values of seed " + std::to_string(seed));
    }
}

// What needs a value, all the way down, as the formulas themselves asked.
static std::set<std::string> below(System& s, const std::string& changed) {
    std::map<std::string, std::vector<std::string>> readers;
    for (Body* b : s.bodies(true)) for (const auto& [name, k] : b->known) for (const std::string& a : k.asked)
        readers[a.find('.') == std::string::npos ? b->id + "." + a : a].push_back(b->id + "." + name);
    std::set<std::string> out{changed};
    std::vector<std::string> todo{changed};
    while (!todo.empty()) {
        const std::string at = todo.back();
        todo.pop_back();
        for (const auto& r : readers[at]) if (out.insert(r).second) todo.push_back(r);
    }
    return out;
}
static bool isNumber(const Value& v) { return v.is() && !v.isText; }

// One cause is stated anew. Only what asked for it, before or after, may move.
static void oneCause(uint64_t seed) {
    System before(seed);
    const All old = everything(before);
    std::vector<std::string> drawn;
    for (const auto& [name, v] : old) if (v.origin == Origin::Drawn && isNumber(v) && name.find("candidates") == std::string::npos) drawn.push_back(name);
    const std::string cause = drawn[keyed(seed, "which") % drawn.size()];
    const Value& was = old.at(cause);
    Read read;
    char text[64];
    std::snprintf(text, sizeof text, "=%.6g", was.number * (cause.find("ice") != std::string::npos || cause.find("iron") != std::string::npos ? .7 : 1.3) + (was.number == 0 ? .01 : 0));
    state(read, cause + text);
    System after(seed, read.statements);
    const All now = everything(after);
    std::set<std::string> may = below(before, cause);
    const std::string id = cause.substr(0, cause.rfind('.'));
    { const auto s = below(after, cause); may.insert(s.begin(), s.end()); }
    bool puts = false;
    for (const char* being : {".mass", ".orbit", ".eccentricity"}) puts |= cause == id + being;
    if (puts) { // it goes first now, and every neighbor may ask it
        const bool moon = id.find('.') != std::string::npos;
        const std::string parent = moon ? id.substr(0, id.find('.')) + "." : "";
        for (Body* b : after.bodies(true)) if ((b->kind == Moon) == moon && b->kind != Star && b->id.rfind(parent, 0) == 0) for (const auto& s : {below(before, b->id + ".room"), below(after, b->id + ".room")}) may.insert(s.begin(), s.end());
    }
    int moved = 0;
    for (const auto& name : differences(old, now)) {
        bool allowed = may.count(name);
        if (const size_t m = name.find(".m"); !allowed && m != std::string::npos && name[1 + m + 1] >= '0' && name[1 + m + 1] <= '9') // a moon comes and goes with its planet
            for (const char* of : {".room", ".candidates"}) allowed |= may.count(name.substr(0, m) + of) && !(old.count(name.substr(0, m) + of) && now.count(name.substr(0, m) + of) && old.at(name.substr(0, m) + of).same(now.at(name.substr(0, m) + of)));
        check(allowed, "seed " + std::to_string(seed) + ": " + cause + " changed " + name + ", which never asked for it"), ++moved;
    }
    check(moved > 0, "seed " + std::to_string(seed) + ": " + cause + " changed nothing");
}

static void outAndIn(uint64_t seed) {
    Read read;
    read.seed = seed;
    System plain(seed);
    const std::string one = asLines(plain);
    const Read back = fromLines(one);
    check(back.seed == seed && back.statements.empty(), "a generated file states something, seed " + std::to_string(seed));
    System again(back.seed, back.statements);
    check(asLines(again) == one, "out and in again differs, seed " + std::to_string(seed));
    // With stated things: a mass, a removed planet, a planet and a moon of one's own.
    for (const char* s : {"p2.mass=2 jupiter", "p1.room=none", "home.orbit=1", "home.mass=1", "p2.m3.mass=.01", "p3.albedo=.5", "p4.tilt=10", "star.age=.2"}) state(read, s);
    System changed(seed, read.statements);
    const std::string two = asLines(changed);
    const Read third = fromLines(two);
    System same(third.seed, third.statements);
    check(asLines(same) == two, "stated things do not survive out and in, seed " + std::to_string(seed));
    check(two != one && two.find("\"home\"") != std::string::npos, "stated things are not there, seed " + std::to_string(seed));
}

struct Count { long systems = 0, planets = 0, moons = 0, bare = 0, giants = 0, withMoons = 0, crowded = 0; std::map<std::string, long> refused, classes; } found;
static void keepsRules(uint64_t seed) {
    System s(seed);
    const std::string at = "seed " + std::to_string(seed) + ": ";
    for (const auto& c : s.conflicts()) check(false, at + c);
    const auto number = [&](Body& b, const char* name) { return s.get(b, name).number; };
    Body& star = s.star();
    double mass = 0, solids = 0;
    bool giant = false, moons = false;
    std::vector<Body*> planets, all = s.bodies(true);
    for (Body* b : all) {
        for (const Rule& r : table) if (r.bodies & b->kind) {
            const Value& v = s.get(*b, r.name);
            check(!v.is() || v.isText || std::isfinite(v.number), at + b->id + "." + r.name + " is no number");
            check(v.isText || !v.is() || v.number >= 0 || r.name == "metals", at + b->id + "." + r.name + " is below 0");
        }
        if (b->kind == Star) continue;
        const Value& room = s.get(*b, "room");
        if (!room.is()) { ++found.refused[room.none.rfind("too close", 0) == 0 ? "too close to a heavier one" : room.none]; continue; }
        if (b->kind == Moon) { ++found.moons, moons = true; check(number(*b, "orbit") >= number(*b, "innermost") * .999999 && number(*b, "orbit") <= number(*b, "outermost") * 1.000001, at + b->id + " is outside of its room"); continue; }
        planets.push_back(b), mass += number(*b, "mass"), solids += number(*b, "mass") * (1 - number(*b, "hydrogen"));
        const std::string c = s.get(*b, "class").text;
        giant |= c == "giant", ++found.classes[c];
    }
    check(mass <= number(star, "disk") * 1.0001, at + "planets weigh more than the disk");
    check(solids <= number(star, "solids") * 1.0001, at + "planets hold more solid matter than there was");
    check(double(planets.size()) == number(star, "planets"), at + "the star counts its planets wrong");
    for (size_t k = 1; k < planets.size(); ++k) // sorted by orbit
        check(number(*planets[k], "orbit") * (1 - number(*planets[k], "eccentricity")) > number(*planets[k - 1], "orbit") * (1 + number(*planets[k - 1], "eccentricity")), at + "paths of " + planets[k]->id + " and " + planets[k - 1]->id + " cross");
    ++found.systems, found.planets += long(planets.size()), found.bare += planets.empty(), found.giants += giant, found.withMoons += moons;
}

// Our own system: masses, orbits, matter and days are stated, the rest is compared.
static void ownSystem(const std::string& file) {
    std::ifstream in(file);
    if (!in) { check(false, file + " cannot be read"); return; }
    const Read read = fromLines({std::istreambuf_iterator<char>(in), {}});
    System s(read.seed, read.statements);
    struct Row { const char *id, *name; double real, within; };
    double worst = 0;
    for (const Row& r : std::initializer_list<Row>{
             {"mercury", "period", 87.969, .01}, {"venus", "period", 224.70, .01}, {"earth", "period", 365.256, .01}, {"mars", "period", 686.98, .01}, {"jupiter", "period", 4332.6, .01}, {"saturn", "period", 10759, .01}, {"uranus", "period", 30685, .01}, {"neptune", "period", 60189, .01},
             {"moon", "period", 27.322, .01}, {"io", "period", 1.7691, .01}, {"europa", "period", 3.5512, .01}, {"ganymede", "period", 7.1546, .01}, {"callisto", "period", 16.689, .01}, {"rhea", "period", 4.5182, .01}, {"titan", "period", 15.945, .01}, {"iapetus", "period", 79.32, .01}, {"titania", "period", 8.7059, .01}, {"oberon", "period", 13.463, .01}, {"triton", "period", 5.8769, .01},
             {"mercury", "radius", .3830, .06}, {"venus", "radius", .9499, .06}, {"earth", "radius", 1, .06}, {"mars", "radius", .5320, .06}, {"jupiter", "radius", 10.973, .06}, {"saturn", "radius", 9.140, .06}, {"uranus", "radius", 3.981, .1}, {"neptune", "radius", 3.865, .12}, {"moon", "radius", .2727, .06}, {"ganymede", "radius", .4135, .06}, {"titan", "radius", .4041, .06},
             {"star", "escape", 617.6, .01}, {"earth", "escape", 11.186, .02}, {"earth", "gravity", 9.82, .02}, {"earth", "balance", 254, .01}, {"venus", "sun-day", 2802, .01}, {"earth", "sun-day", 24, .01}, {"mercury", "sun-day", 4222.6, .01}, {"mars", "sun-day", 24.66, .01}, {"moon", "sun-day", 708.7, .01}}) {
        Body* b = s.find(r.id);
        if (!b) { check(false, std::string("there is no ") + r.id); continue; }
        const double x = s.get(*b, r.name).number, off = std::abs(x / r.real - 1);
        if (std::string(r.name) == "period") worst = std::max(worst, off);
        char text[160];
        std::snprintf(text, sizeof text, "%s.%s is %.5g and not %.5g, %.1f %% off", r.id, r.name, x, r.real, 100 * off);
        check(off <= r.within, text);
    }
    for (const auto& [id, air] : std::map<std::string, std::string>{{"mercury", "lost"}, {"venus", "can stay"}, {"earth", "can stay"}, {"mars", "can stay"}, {"moon", "lost"}, {"io", "lost"}, {"titan", "can stay"}, {"jupiter", "hydrogen"}})
        check(s.get(*s.find(id), "air").text == air, "the air of " + id + " is " + s.get(*s.find(id), "air").text);
    std::printf("our own system: periods within %.2f %%\n", 100 * worst);
}

static void refuses() {
    const auto says = [](const std::string& text, const std::string& word) {
        try { fromLines(text); check(false, "this was read without a word: " + text); } catch (const std::exception& e) { check(std::string(e.what()).find(word) != std::string::npos, std::string("wrong words: ") + e.what()); }
    };
    says("{\"id\":\"p1\",\"mass\":2", "line 1"), says("\n{\"mass\":2}", "line 2"), says("{\"id\":\"p1\",\"mass\":\"2 parsec\"}", "mass"), says("{\"id\":\"p1\"}\n{\"id\":\"p1\"}", "twice"), says("{\"id\":\"p1\",\"kind\":\"moon\"}", "planet");
    check(!fromLines("{\"id\":\"p1\",\"mood\":2}").remarks.empty(), "an unknown property is left out without a word");
    bool circle = false;
    try { auto t = table; t.push_back({"egg", "", Star, "", [](Ask& a) { return a("hen"); }}), t.push_back({"hen", "", Star, "", [](Ask& a) { return a("egg"); }}); System s(1, {}, t); s.get(s.star(), "egg"); } catch (const std::exception&) { circle = true; }
    check(circle, "a circle of properties is not noticed");
}

int main(int count, char** given) try {
    const long many = count > 1 ? std::atol(given[1]) : 10000;
    for (long k = 1; k <= many; ++k) keepsRules(uint64_t(k));
    for (long k = 1; k <= std::max(1l, many / 20); ++k) anyOrder(uint64_t(k)), newProperty(uint64_t(k)), oneCause(uint64_t(k)), outAndIn(uint64_t(k));
    refuses();
    ownSystem(count > 2 ? given[2] : "sun.jsonl");
    const auto share = [&](long n) { return 100. * double(n) / double(found.systems); };
    std::printf("%ld systems: %.1f planets and %.1f moons each. No planet %.1f %%, a giant %.1f %%, moons %.1f %%\n", found.systems, double(found.planets) / double(found.systems), double(found.moons) / double(found.systems), share(found.bare), share(found.giants), share(found.withMoons));
    for (const auto& [name, n] : found.classes) std::printf("  %-14s %5.1f %% of the planets\n", name.c_str(), 100. * double(n) / double(found.planets));
    for (const auto& [why, n] : found.refused) std::printf("  no room: %-28s %ld\n", why.c_str(), n);
    if (many >= 1000) check(found.giants > 0 && found.giants < found.systems, "giants are nowhere or everywhere"), check(found.withMoons > 0 && found.withMoons < found.systems, "moons are nowhere or everywhere"), check(found.bare > 0, "no star is without a planet");
    std::printf(bad ? "%d checks FAILED\n" : "all is well\n", bad);
    return bad != 0;
} catch (const std::exception& e) {
    return std::printf("FAILED: %s\n", e.what()), 1;
}
