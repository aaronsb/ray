// The rules that a generated system keeps. test [HOW MANY SYSTEMS] [folder of the files]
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
        for (Body* b : after.bodies(true)) if ((b->kind == Moon) == moon && b->kind != Star && b->id.rfind(parent, 0) == 0) for (const auto& s : {below(before, b->id + ".fits"), below(after, b->id + ".fits")}) may.insert(s.begin(), s.end());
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

// A planet far out gets 30 Earths. It may empty the rings around it and push its
// neighbors away, but close to the star nothing moves, to the last digit.
static long farTried = 0, farMoved = 0;
static void farSide(uint64_t seed) {
    System before(seed);
    Body* far = nullptr;
    for (Body* b : before.bodies()) if (b->kind == Planet) far = b;
    if (!far || before.get(*far, "mass").number > 25) return;
    const double at = before.get(*far, "orbit").number;
    Read read;
    state(read, far->id + ".mass=30");
    System after(seed, read.statements);
    const All old = everything(before), now = everything(after);
    bool any = false;
    std::set<std::string> close;
    for (Body* b : before.bodies(true)) if (b->kind == Planet && before.get(*b, "orbit").number < at / 30) close.insert(b->id);
    if (close.empty()) return;
    ++farTried;
    for (const auto& name : differences(old, now)) any |= close.count(name.substr(0, name.find('.'))) > 0;
    farMoved += any;
}

static void outAndIn(uint64_t seed) {
    Read read;
    read.seed = seed;
    System plain(seed);
    const std::string one = asLines(plain);
    for (const char* name : {"view", "least-mass", "transits", "found-pull", "found-period", "fits"}) check(one.find("\"" + std::string(name) + "\"") == std::string::npos, std::string("a plain seed shows ") + name);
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

struct Count { long systems = 0, planets = 0, moons = 0, bare = 0, giants = 0, withMoons = 0, crowded = 0; std::map<std::string, long> refused, classes, stars; long red = 0, redSmall = 0, yellow = 0, yellowGiants = 0, yellowSmall = 0, wet = 0; } found;
static void keepsRules(uint64_t seed) {
    System s(seed);
    const std::string at = "seed " + std::to_string(seed) + ": ";
    for (const auto& c : s.conflicts()) check(false, at + c);
    const auto number = [&](Body& b, const char* name) { return s.get(b, name).number; };
    Body& star = s.star();
    const std::string star_ = s.get(star, "class").text;
    double mass = 0, solids = 0;
    bool giant = false, moons = false;
    std::vector<Body*> planets, all = s.bodies(true);
    for (Body* b : all) {
        for (const Rule& r : table) if (r.bodies & b->kind) {
            const Value& v = s.get(*b, r.name);
            check(!v.is() || v.isText || std::isfinite(v.number), at + b->id + "." + r.name + " is no number");
            check(v.isText || !v.is() || v.number >= 0 || r.name == "metals", at + b->id + "." + r.name + " is below 0");
        }
        if (b->kind != Star && s.get(*b, "pressure").is()) {
            check(s.get(*b, "air").text == "can stay" && s.get(*b, "ground").text == "yes", at + b->id + " has a pressure without air or ground");
            check(std::abs(number(*b, "carbon-dioxide") + number(*b, "methane") + number(*b, "nitrogen") - 1) < 1e-4, at + "the gases of " + b->id + " do not add up to 1");
        } else if (b->kind != Star) check(s.get(*b, "air").text != "can stay" && s.get(*b, "water").text != "may be liquid", at + b->id + " has air without pressure, or water without air");
        if (b->kind == Star) continue;
        const Value& room = s.get(*b, "room");
        if (!room.is()) { ++found.refused[room.none.rfind("too close", 0) == 0 ? "too close to a heavier one" : room.none]; continue; }
        if (b->kind == Moon) { if (s.get(*b->parent, "room").is()) ++found.moons, moons = true; check(number(*b, "orbit") >= number(*b->parent, "inner-edge") * .99999 && number(*b, "orbit") <= number(*b->parent, "outer-edge") * 1.00001, at + b->id + " is outside of its room"); continue; }
        planets.push_back(b), mass += number(*b, "mass"), solids += std::min(number(*b, "mass") * (1 - number(*b, "hydrogen")), number(*b, "mass") >= 50 ? 20. : 1e9);
        const std::string c = s.get(*b, "class").text;
        giant |= c == "giant", ++found.classes[c];
        const bool small = number(*b, "radius") >= 1 && number(*b, "radius") <= 4;
        found.redSmall += star_ == "M" && small && number(*b, "period") < 200, found.yellowSmall += star_ == "G" && small && number(*b, "period") < 85;
        found.wet += s.get(*b, "water").text == "may be liquid";
    }
    ++found.stars[star_], found.red += star_ == "M", found.yellow += star_ == "G", found.yellowGiants += star_ == "G" && giant;
    check(mass <= number(star, "disk") * 1.0001, at + "planets weigh more than the disk");
    check(solids <= number(star, "solids") * 1.0001, at + "planets hold more solid matter than there was");
    check(double(planets.size()) == number(star, "planets"), at + "the star counts its planets wrong");
    std::map<Body*, Body*> last; // of those around one body, which come sorted by orbit
    for (Body* b : all) {
        if (b->kind == Star || !s.get(*b, "room").is()) continue;
        if (Body*& inner = last[b->parent]; inner) check(number(*b, "orbit") * (1 - number(*b, "eccentricity")) > number(*inner, "orbit") * (1 + number(*inner, "eccentricity")), at + "paths of " + b->id + " and " + inner->id + " cross"), inner = b;
        else inner = b;
    }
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
             {"star", "escape", 617.6, .01}, {"earth", "escape", 11.186, .02}, {"earth", "gravity", 9.82, .02}, {"earth", "balance", 254, .01}, {"venus", "sun-day", 2802, .01}, {"earth", "sun-day", 24, .01}, {"mercury", "sun-day", 4222.6, .01}, {"mars", "sun-day", 24.66, .01}, {"moon", "sun-day", 708.7, .01},
             {"earth", "air-weight", 28.97, .05}, {"venus", "air-weight", 43.45, .01}, {"mars", "air-weight", 43.34, .01}, {"mars", "air-height", 11.1, .1}, {"titan", "air-weight", 27.3, .01}}) {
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

// One body as the root: its line, that of what it goes around, and all below, word for word.
static void anyRoot(uint64_t seed) {
    System s(seed);
    std::map<std::string, std::string> lines;
    std::istringstream all(asLines(s));
    for (std::string l; std::getline(all, l);) lines[l.substr(7, l.find('"', 7) - 7)] = l;
    for (Body* b : s.bodies()) {
        if (b->kind == Star) continue;
        std::istringstream some(asLines(s, false, b->id));
        size_t count = 0;
        for (std::string l; std::getline(some, l); ++count) check(lines[l.substr(7, l.find('"', 7) - 7)] == l, "another line from " + b->id);
        check(count == 2 + size_t(b->kind == Planet ? s.get(*b, "moons").number : 0), "a wrong number of lines from " + b->id);
    }
}

// A file that version 1 wrote, read today: the same bodies with the same drawn
// values. Then one value is stated, and all that was drawn still stays.
static void keptFile(const std::string& file) {
    std::ifstream in(file);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    check(!text.empty(), file + " cannot be read");
    std::map<std::string, std::string> drawn; // from the text itself, and not by the reader that is on trial
    size_t bodies = 0;
    std::istringstream lines(text);
    for (std::string l; std::getline(lines, l);) {
        if (l.rfind("{\"id\":\"", 0)) continue;
        const std::string id = l.substr(7, l.find('"', 7) - 7), sign = ",\"origin\":\"drawn\"}";
        ++bodies;
        for (size_t at = l.find(sign); at != std::string::npos; at = l.find(sign, at + 1)) {
            const size_t open = l.rfind(":{\"value\":", at), name = l.rfind('"', open - 2);
            drawn[id + "." + l.substr(name + 1, open - name - 2)] = l.substr(open + 10, l.find(',', open) - open - 10);
        }
    }
    check(bodies > 5 && drawn.size() > 100, "the kept file holds nothing to test");
    for (const bool tuned : {false, true}) {
        Read read = fromLines(text);
        check(!read.kept.empty(), "the kept file is not taken as kept");
        if (tuned) state(read, "p12.tilt=23");
        System s(read.seed, read.statements, read.kept);
        check(s.bodies(true).size() == bodies, "a kept system won or lost a body");
        const std::string now = asLines(s);
        for (const auto& [name, was] : drawn) {
            const size_t dot = name.rfind('.');
            const std::string id = name.substr(0, dot), property = name.substr(dot + 1);
            const size_t line = now.find("{\"id\":\"" + id + "\""), at = line == std::string::npos ? line : now.find("\"" + property + "\":{\"value\":" + was + ",", line);
            const bool there = at != std::string::npos && at < now.find('\n', line), mine = tuned && name == "p12.tilt";
            check(there != mine, "kept " + name + (there ? " did not take what was stated" : " is no longer " + was));
        }
        const Read again = fromLines(read.about + now);
        System second(again.seed, again.statements, again.kept);
        check(asLines(second) == now && again.about == read.about, "a kept system changes when it goes out and in again");
        check(why(s, "p12", "mass").find("version 1") != std::string::npos, "nobody says by which version it was kept");
    }
    // Without the mark the seed decides, and today it gives another system.
    const Read open = fromLines(text.substr(text.find('\n') + 1));
    check(open.kept.empty() && open.statements.empty(), "a file without the mark is taken as kept");
}
static void keepNow(uint64_t seed) {
    System s(seed);
    const std::string one = asLines(s);
    const Read read = fromLines(keeping("2026-12-25") + one);
    System kept(read.seed, read.statements, read.kept);
    check(asLines(kept) == one, "keeping changes seed " + std::to_string(seed));
}

// Things that lists of real planets bring along.
static void fromLists() {
    const std::string text = "{\"id\":\"star\",\"candidates\":0,\"mass\":\"1 sun\"}\n{\"id\":\"home\",\"mass\":{\"value\":1,\"unit\":\"earth\",\"origin\":\"stated\",\"source\":\"Su\\u00e1rez, \\\"2020\\\"\",\"error\":[0.1,-0.2],\"at\":{\"page\":3}},\"period\":365.25,\"remark\":\"disputed\"}\n";
    const Read read = fromLines(text);
    System s(read.seed, read.statements);
    const std::string out = asLines(s);
    check(out.find("\"source\":\"Su\\u00e1rez, \\\"2020\\\"\",\"error\":[0.1,-0.2],\"at\":{\"page\":3}}") != std::string::npos, "what stands beside a stated value is lost");
    check(out.find(",\"remark\":\"disputed\"}") != std::string::npos, "what nobody knows about a stated body is lost");
    check(std::abs(s.get(*s.find("home"), "orbit").number - 1) < 1e-3, "an orbit does not follow from a stated period");
    { Read both = read; state(both, "home.orbit=2"); System odd(both.seed, both.statements); check(odd.conflicts().size() == 1, "an orbit and a period that do not fit pass without a word"); }
    check(s.conflicts().empty(), "a world like ours is called a conflict");
    System again(read.seed, fromLines(out).statements);
    check(asLines(again) == out, "values with a source change when they go out and in again");
    check(fromLines("{\"id\":\"\\u00e1\\ud83d\\ude00\"}").statements.at(0).id == "\xc3\xa1\xf0\x9f\x98\x80", "escaped letters are read wrong");
}

// Planets of which only the pull on their star is known. All numbers are made up.
static void leastMasses(long many) {
    const auto system = [](uint64_t seed, const std::string& planets) { return fromLines("{\"id\":\"star\",\"seed\":" + std::to_string(seed) + ",\"mass\":\"1 sun\",\"candidates\":0}\n" + planets); };
    const std::string one = "{\"id\":\"b\",\"orbit\":0.1,\"eccentricity\":0,\"least-mass\":5}\n", three = one + "{\"id\":\"c\",\"orbit\":0.114,\"eccentricity\":0.01,\"least-mass\":9}\n{\"id\":\"d\",\"period\":300,\"least-mass\":\"2 jupiter\"}\n", heavy = "{\"id\":\"d\",\"period\":300,\"least-mass\":\"4 jupiter\"}\n";
    double sum = 0, light = 0, lowest = 90;
    for (long k = 1; k <= many; ++k) {
        const Read r = system(uint64_t(k), one);
        System s(r.seed, r.statements);
        const Value& view = s.get(s.star(), "view");
        const double mass = s.get(*s.find("b"), "mass").number, sine = std::sin(view.number * M_PI / 180);
        check(view.origin == Origin::Drawn && s.get(*s.find("b"), "mass").origin == Origin::Follows && std::abs(mass * sine / 5 - 1) < 1e-4, "a mass does not follow from least-mass and view, seed " + std::to_string(k));
        sum += std::cos(view.number * M_PI / 180), light += mass < 5 * 2 / std::sqrt(3.);
        // Neighbors that would come too close at a small angle, and one that would be a star.
        const Read many_ = system(uint64_t(k), three);
        System t(many_.seed, many_.statements);
        const auto of = [&](const char* id, const char* name) { return t.get(*t.find(id), name).number; };
        lowest = std::min(lowest, t.get(t.star(), "view").number);
        const double gap = (of("c", "orbit") * (1 - of("c", "eccentricity")) - of("b", "orbit")) / (std::cbrt((of("b", "mass") + of("c", "mass")) / (3 * t.get(t.star(), "mass").number)) * (of("b", "orbit") + of("c", "orbit")) / 2);
        check(gap > 3.45 && of("d", "mass") < 13.001 * 317.8, "the angle of seed " + std::to_string(k) + " makes a system that cannot last");
        { const Read h = system(uint64_t(k), heavy); System u(h.seed, h.statements); check(u.get(*u.find("d"), "mass").number < 13.001 * 317.8, "a planet weighs as much as a star, seed " + std::to_string(k)); }
        // Two that are too close at any angle, as in a resonance.
        { const Read h = system(uint64_t(k), one + "{\"id\":\"c\",\"orbit\":0.104,\"eccentricity\":0,\"least-mass\":9}\n"); System u(h.seed, h.statements); check(u.get(*u.find("c"), "mass").number < 18.001, "a close pair gets any mass, seed " + std::to_string(k)); }
        check(t.bodies().size() >= 4 && t.conflicts().empty(), "a measured planet has no room, seed " + std::to_string(k));
    }
    const double n = double(many), off = 3 / std::sqrt(n);
    check(std::abs(sum / n - .5) < off && std::abs(light / n - .5) < 1.5 * off, "the angles do not spread evenly in their cosine");
    std::printf("least masses, %ld seeds: mean cosine %.3f, %.1f %% under 1.155 times the least, lowest angle beside a close neighbor %.0f degrees\n", many, sum / n, 100 * light / n, lowest);
    {   // One planet knows its angle, by its true mass. No dice, and the others take it over.
        const Read r = system(5, one + "{\"id\":\"c\",\"orbit\":0.9,\"mass\":20,\"least-mass\":10}\n{\"id\":\"d\",\"orbit\":3,\"least-mass\":4,\"view\":80}\n");
        System s(r.seed, r.statements);
        const Value& view = s.get(s.star(), "view");
        check(view.origin == Origin::Follows && std::abs(view.number - 30) < 1e-3, "a known angle is not taken for the system");
        check(std::abs(s.get(*s.find("b"), "mass").number - 10) < 1e-3 && std::abs(s.get(*s.find("d"), "mass").number - 4 / std::sin(80 * M_PI / 180)) < 1e-3, "a planet does not use the angle that counts for it");
        check(why(s, "b", "mass").find("measured at least 5, angle of view known for the system 30 degrees") != std::string::npos, "nobody says how a mass came from a least one");
        const Read passes = system(5, one + "{\"id\":\"c\",\"orbit\":0.9,\"transits\":\"yes\"}\n");
        System edge(passes.seed, passes.statements);
        check(edge.get(*edge.find("b"), "mass").number == 5, "a planet that passes before its star does not give the angle");
    }
    for (const char* planets : {one.c_str(), three.c_str()}) { // out and in, and kept
        const Read r = system(7, planets);
        System s(r.seed, r.statements);
        const std::string out = asLines(s);
        const Read plain = fromLines(out), kept = fromLines(keeping("2026-12-25") + out);
        System again(plain.seed, plain.statements), held(kept.seed, kept.statements, kept.kept);
        check(asLines(again) == out && asLines(held) == out, "a measured system changes when it goes out and in again");
    }
}
// A star whose list of planets is complete down to a pull. Drawn planets that it
// would hold give way, and nothing else moves.
static long gone = 0, stayed = 0;
static void completeList(uint64_t seed) {
    Read read;
    read.seed = seed;
    System open(seed);
    for (const char* s : {"star.found-pull=1", "star.found-period=1000"}) state(read, s);
    System watched(seed, read.statements);
    std::map<std::string, Body*> now;
    for (Body* b : watched.bodies()) now[b->id] = b;
    size_t left = 0;
    for (Body* b : open.bodies()) {
        if (b->kind == Moon) continue;
        const auto it = now.find(b->id);
        if (b->kind == Planet) {
            const double m = open.get(*b, "mass").number, period = open.get(*b, "period").number, e = open.get(*b, "eccentricity").number, view = watched.get(watched.star(), "view").number * M_PI / 180;
            const double newton = 6.6743e-11, star = open.get(open.star(), "mass").number * 5.9722e24, mass = m * 5.9722e24; // K from its definition
            const double pull = std::cbrt(2 * M_PI * newton / (period * 86400)) * mass * std::sin(view) / std::pow(star + mass, 2. / 3) / std::sqrt(1 - e * e);
            if (std::abs(pull - 1) > .01) check((it == now.end()) == (pull > 1 && period <= 1000), "seed " + std::to_string(seed) + ": " + b->id + " pulls with " + std::to_string(pull) + " m/s and is " + (it == now.end() ? "gone" : "there"));
            ++(it == now.end() ? gone : stayed);
            if (it == now.end()) { check(watched.get(*watched.find(b->id), "room").none == "it would have been found", "a planet gave way for another reason"); continue; }
        }
        ++left;
        for (const Rule& r : table) if (r.bodies & b->kind && r.name != "planets" && !r.shown) check(open.get(*b, r.name).same(watched.get(*it->second, r.name)), "a complete list changed " + b->id + "." + r.name + " of seed " + std::to_string(seed));
    }
    size_t planets = 0;
    for (const auto& [id, b] : now) planets += b->kind != Moon;
    check(planets == left, "a planet moved up, seed " + std::to_string(seed));
}

// At least and at most: the same odds, cut.
static void limits(long many) {
    long below = 0, all = 0;
    double mean = 0, reference = 0;
    long inside = 0;
    for (long k = 1; k <= many; ++k) {
        const std::string star = "{\"id\":\"star\",\"seed\":" + std::to_string(k) + ",\"mass\":\"1 sun\",\"candidates\":0}\n";
        const auto draw = [&](const std::string& mass, const char* what) {
            const Read r = fromLines(star + "{\"id\":\"b\",\"orbit\":0.5,\"mass\":" + mass + "}\n");
            System s(r.seed, r.statements);
            const Value v = s.get(*s.find("b"), "mass");
            check(v.origin == Origin::Drawn, std::string(what) + " is not drawn");
            const std::string out = asLines(s);
            const Read b = fromLines(out);
            System again(b.seed, b.statements);
            check(asLines(again) == out, std::string(what) + " changes when it goes out and in again");
            return v.number;
        };
        const double x = draw("{\"value\":null,\"least\":2,\"most\":8,\"unit\":\"earth\",\"source\":\"me\"}", "a mass between limits");
        check(x >= 2 && x <= 8, "a mass lies outside of its limits, seed " + std::to_string(k));
        below += x < 4, ++all, mean += std::log(x);
        // The odds without limits, where they happen to lie inside.
        const Read free = fromLines(star + "{\"id\":\"b\",\"orbit\":0.5}\n");
        System s(free.seed, free.statements);
        if (const double y = s.get(*s.find("b"), "mass").number; y >= 2 && y <= 8) reference += std::log(y), ++inside;
        const double most = draw("{\"value\":null,\"most\":0.0001,\"unit\":\"jupiter\"}", "a mass under a limit");
        check(most <= .0001 * 317.8, "a limit in another unit does not hold");
        const double out = draw("{\"value\":null,\"least\":30000}", "a mass that the odds never reach");
        check(out == 30000, "a limit beyond all odds is not kept");
    }
    check(inside > 0 && std::abs(mean / double(all) - reference / double(inside)) < 4 * .4 / std::sqrt(double(inside)), "limits do not cut the odds, they change them");
    check(std::abs(double(below) / double(all) - .5) < 2 / std::sqrt(double(all)), "masses between limits do not spread as their odds say"); // evenly in the logarithm: half of them under 4
    { const Read known = fromLines("{\"id\":\"b\",\"mass\":5,\"view\":{\"value\":null,\"most\":89,\"unit\":\"degree\"}}\n"); System held(known.seed, known.statements); check(asLines(held).find("\"most\":89") != std::string::npos, "a limit is lost where its row is not shown"); }
    bool wrong = false;
    try { fromLines("{\"id\":\"b\",\"mass\":{\"value\":null,\"least\":3,\"most\":2}}"); } catch (const std::exception&) { wrong = true; }
    check(wrong, "least above most is taken");
    Read r = fromLines("{\"id\":\"star\",\"mass\":\"1 sun\",\"candidates\":0}\n{\"id\":\"b\",\"mass\":1,\"radius\":{\"value\":null,\"least\":3}}\n");
    System s(r.seed, r.statements);
    check(s.conflicts().size() == 1, "a radius that follows breaks its limit without a word");
}

// A period and nothing else, and a body that somebody took away.
static void sparse(uint64_t seed) {
    const Read r = fromLines("{\"id\":\"star\",\"seed\":" + std::to_string(seed) + ",\"mass\":\"1 sun\"}\n{\"id\":\"b\",\"period\":365.25}\n{\"id\":\"p1\",\"room\":\"none\",\"tilt\":5}\n");
    System s(r.seed, r.statements);
    check(std::abs(s.get(*s.find("b"), "orbit").number - 1) < .005 && s.get(*s.find("b"), "mass").origin == Origin::Drawn, "a stated period alone gives no orbit");
    const std::string out = asLines(s);
    const size_t at = out.find("{\"id\":\"p1\"");
    check(at != std::string::npos && out.substr(at, out.find('\n', at) - at) == "{\"id\":\"p1\",\"kind\":\"planet\",\"parent\":\"star\",\"room\":{\"value\":null,\"none\":\"stated\",\"origin\":\"stated\"},\"tilt\":{\"value\":5,\"unit\":\"degree\",\"origin\":\"stated\"}}", "a body that was taken away leaves more than a short line");
    const Read b = fromLines(out);
    System again(b.seed, b.statements);
    check(asLines(again) == out, "a system with a gap changes when it goes out and in again");
}

static void refuses() {
    const auto says = [](const std::string& text, const std::string& word) {
        try { fromLines(text); check(false, "this was read without a word: " + text); } catch (const std::exception& e) { check(std::string(e.what()).find(word) != std::string::npos, std::string("wrong words: ") + e.what()); }
    };
    check(fromLines("{\"title\":\"mine\",\"sources\":[\"a\",{\"b\":[1,2]}]}\n{\"id\":\"p1\",\"mass\":null}").statements.empty(), "a title or a bare null counts as a statement");
    check(!fromLines("{\"id\":\"p1\",\"room\":\"none\"}").statements.at(0).values.at("room").is(), "none is not read as none");
    says("{\"id\":\"p1\",\"mass\":2", "line 1"), says("\n{\"mass\":2}", "line 2"), says("{\"id\":\"p1\",\"mass\":\"2 parsec\"}", "mass"), says("{\"id\":\"p1\"}\n{\"id\":\"p1\"}", "twice"), says("{\"id\":\"p1\",\"kind\":\"moon\"}", "planet");
    check(!fromLines("{\"id\":\"p1\",\"mood\":2}").remarks.empty(), "an unknown property is passed on without a word");
    bool circle = false;
    try { auto t = table; t.push_back({"egg", "", Star, "", [](Ask& a) { return a("hen"); }}), t.push_back({"hen", "", Star, "", [](Ask& a) { return a("egg"); }}); System s(1, {}, t); s.get(s.star(), "egg"); } catch (const std::exception&) { circle = true; }
    check(circle, "a circle of properties is not noticed");
}

int main(int count, char** given) try {
    const long many = count > 1 ? std::atol(given[1]) : 10000;
    for (long k = 1; k <= many; ++k) keepsRules(uint64_t(k));
    for (long k = 1; k <= std::max(1l, many / 20); ++k) anyOrder(uint64_t(k)), newProperty(uint64_t(k)), oneCause(uint64_t(k)), outAndIn(uint64_t(k)), farSide(uint64_t(k)), anyRoot(uint64_t(k)), keepNow(uint64_t(k)), completeList(uint64_t(k)), sparse(uint64_t(k));
    refuses(), fromLists(), leastMasses(many), limits(std::max(1l, many / 10));
    check(gone > 0 && stayed > 0, "no planet gave way to a list, or all did");
    { Read r; state(r, "star.found-pull=1"); System s(1, r.statements); check(s.conflicts().size() == 1, "half of a completeness passes without a word"); }
    // A neighbor that is pushed away may let another one in, and so on inward. That is rare.
    check(farMoved * 50 <= farTried, "a heavy planet far out empties the inside");
    { Read read; read.seed = 14; System before(14); state(read, "p3.mass=30"); System after(14, read.statements);
      const All old = everything(before), now = everything(after); for (const auto& name : differences(old, now)) check(name.rfind("p6", 0) && name.rfind("p7", 0) && name.rfind("p9", 0), "seed 14: 30 Earths at 11 au changed " + name); }
    std::printf("a planet of 30 Earths far out: something moved 30 times closer in %ld of %ld systems\n", farMoved, farTried);
    const std::string folder = count > 2 ? std::string(given[2]) + "/" : "";
    keptFile(folder + "kept-190.jsonl");
    ownSystem(folder + "sun.jsonl");
    const auto share = [&](long n) { return 100. * double(n) / double(found.systems); };
    std::printf("%ld systems: %.1f planets and %.1f moons each. No planet %.1f %%, a giant %.1f %%, moons %.1f %%\n", found.systems, double(found.planets) / double(found.systems), double(found.moons) / double(found.systems), share(found.bare), share(found.giants), share(found.withMoons));
    for (const auto& [name, n] : found.classes) std::printf("  %-14s %5.1f %% of the planets\n", name.c_str(), 100. * double(n) / double(found.planets));
    std::printf("  stars, in 100:");
    for (const auto& [name, n] : found.stars) std::printf(" %s %.2f", name.c_str(), share(n));
    std::printf("\n  planets of 1 to 4 Earth radii within 200 days, for each red dwarf: %.2f (2.5 are seen)\n  the same within 85 days, for each G star: %.2f. G stars with a giant: %.0f %%\n  planets where water may be liquid, for each star: %.2f\n",
                double(found.redSmall) / double(found.red), double(found.yellowSmall) / double(found.yellow), 100. * double(found.yellowGiants) / double(found.yellow), double(found.wet) / double(found.systems));
    for (const auto& [why, n] : found.refused) std::printf("  no room: %-28s %ld\n", why.c_str(), n);
    if (many >= 1000) for (const auto& [name, real] : std::map<std::string, double>{{"M", 76.5}, {"K", 12.1}, {"G", 7.6}, {"F", 3}, {"A", .6}}) // LeDrew 2001, table 2
        check(share(found.stars[name]) > real / 3 && share(found.stars[name]) < real * 2, "stars of class " + name + " are too rare or too common");
    if (many >= 1000) check(found.giants > 0 && found.giants < found.systems, "giants are nowhere or everywhere"), check(found.withMoons > 0 && found.withMoons < found.systems, "moons are nowhere or everywhere"), check(found.bare > 0, "no star is without a planet");
    std::printf(bad ? "%d checks FAILED\n" : "all is well\n", bad);
    return bad != 0;
} catch (const std::exception& e) {
    return std::printf("FAILED: %s\n", e.what()), 1;
}
