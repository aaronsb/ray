// The rules that a generated system keeps, beside those of tools/graph/checks.h. test [HOW MANY SYSTEMS] [folder of the files]
#include "../graph/checks.h"
#include "places.h"
#include "stars.h"
#include <cmath>
#include <fstream>
#include <iterator>
#include <sstream>
#include <tuple>

using namespace stars;
using namespace checks;
using Body = Entry;
// The climate takes long, so all but its own test go without.
static const Module bare = [] {
    Module m = systems();
    m.rules.erase(std::remove_if(m.rules.begin(), m.rules.end(), [](const Rule& r) { return !r.part.empty(); }), m.rules.end());
    return m;
}();
struct System : Graph {
    explicit System(uint64_t seed, std::vector<Statement> statements = {}, std::string kept = {}) : Graph(bare, seed, std::move(statements), std::move(kept)) {}
};
static Read fromLines(const std::string& text) { return graph::fromLines(systems(), text); }
static void state(Read& to, const std::string& said) { graph::state(systems(), to, said); }
static std::string keeping(const std::string& date) { return graph::keeping(systems(), date); }
static const std::vector<Rule>& table = bare.rules;

// A planet far out gets 30 Earths. It may empty the rings around it and push its
// neighbors away, but close to the star nothing moves, to the last digit.
static long farTried = 0, farMoved = 0;
static void farSide(uint64_t seed) {
    System before(seed);
    Body* far = nullptr;
    for (Body* b : before.entries()) if (b->kind == Planet) far = b;
    if (!far || before.get(*far, "mass").number > 25) return;
    const double at = before.get(*far, "orbit").number;
    Read read;
    state(read, far->id + ".mass=30");
    System after(seed, read.statements);
    const All old = everything(before), now = everything(after);
    bool any = false;
    std::set<std::string> close;
    for (Body* b : before.entries(true)) if (b->kind == Planet && before.get(*b, "orbit").number < at / 30) close.insert(b->id);
    if (close.empty()) return;
    ++farTried;
    for (const auto& name : differences(old, now)) any |= close.count(name.substr(0, name.find('.'))) > 0;
    farMoved += any;
}

static void plainSeed(uint64_t seed) {
    System plain(seed);
    const std::string one = asLines(plain);
    for (const char* name : {"view", "least-mass", "transits", "found-pull", "found-period", "fits"}) check(one.find("\"" + std::string(name) + "\"") == std::string::npos, std::string("a plain seed shows ") + name);
}

// Belts came later than the rest. Without them the star and all other bodies are the same, to the last digit.
static void besideBelts(uint64_t seed, const std::vector<Statement>& said = {}, const std::string& kept = {}) {
    static const Module none = [] { Module m = bare; m.kinds.at(0).growths.pop_back(); return m; }();
    Graph with(bare, seed, said, kept), without(none, seed, said, kept);
    All now = everything(with), old = everything(without);
    for (auto* all : {&now, &old}) for (auto it = all->begin(); it != all->end();) {
        const std::string id = it->first.substr(0, it->first.rfind('.')), name = it->first.substr(it->first.rfind('.') + 1);
        it = with.find(id)->kind == Belt || name == "belts" ? all->erase(it) : std::next(it);
    }
    check(now.size() > 20 && differences(old, now).empty(), "belts change something else in seed " + std::to_string(seed));
}

struct Count { long systems = 0, planets = 0, moons = 0, bare = 0, giants = 0, withMoons = 0, crowded = 0, rings = 0, clear = 0, innerBelts = 0, outerBelts = 0, worn = 0; std::map<std::string, long> noBelt, refused, classes, stars; long red = 0, redSmall = 0, yellow = 0, yellowGiants = 0, yellowSmall = 0, wet = 0; } found;
static void keepsRules(uint64_t seed) {
    System s(seed);
    const std::string at = "seed " + std::to_string(seed) + ": ";
    for (const auto& c : s.conflicts()) check(false, at + c);
    const auto number = [&](Body& b, const char* name) { return s.get(b, name).number; };
    Body& star = s.root();
    const std::string star_ = s.get(star, "class").text;
    double mass = 0, solids = 0;
    bool giant = false, moons = false;
    std::vector<Body*> planets, belts, all = s.entries(true);
    for (Body* b : all) {
        for (const Rule& r : table) if (r.kinds & b->kind) {
            const Value& v = s.get(*b, r.name);
            check(!v.is() || v.isText || std::isfinite(v.number), at + b->id + "." + r.name + " is no number");
            check(v.isText || !v.is() || v.number >= 0 || r.name == "metals", at + b->id + "." + r.name + " is below 0");
        }
        if (b->kind == Ring) {
            if (!s.get(*b, "room").is() || !s.get(*b->parent, "room").is()) continue;
            ++found.rings, found.clear += number(*b, "lets-through") > .99;
            check(number(*b, "inner") > number(*b->parent, "radius") * 6371 && number(*b, "outer") > number(*b, "inner"), at + b->id + " does not lie around its planet");
            check(number(*b, "outer") * 1000 < number(*b->parent, "inner-edge") * 1.495978707e11, at + b->id + " reaches to where moons are");
            check(number(*b, "lets-through") >= 0 && number(*b, "lets-through") <= 1 && number(*b, "smallest") < number(*b, "largest"), at + b->id + " has odd pieces");
            continue;
        }
        if (b->kind == Belt) {
            if (s.get(*b, "room").is()) belts.push_back(b); else ++found.noBelt[s.get(*b, "room").none.substr(0, 22)];
            continue;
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
        if (b->kind & (Star | Ring | Belt) || !s.get(*b, "room").is()) continue;
        if (Body*& inner = last[b->parent]; inner) check(number(*b, "orbit") * (1 - number(*b, "eccentricity")) > number(*inner, "orbit") * (1 + number(*inner, "eccentricity")), at + "paths of " + b->id + " and " + inner->id + " cross"), inner = b;
        else inner = b;
    }
    // A belt lies between the paths of two neighbors, or beyond all, and holds what they left.
    double left = 0;
    for (Body* b : belts) {
        const double from = number(*b, "inner") / 1.495978707e8, to = number(*b, "outer") / 1.495978707e8, middle = number(*b, "orbit");
        left += number(*b, "leftover");
        check(from < to && to <= 4.0001 * from && from < middle && middle < to, at + b->id + " has odd edges");
        for (Body* p : planets) check(number(*p, "orbit") * (1 + number(*p, "eccentricity")) < from || number(*p, "orbit") * (1 - number(*p, "eccentricity")) > to, at + p->id + " runs through " + b->id);
        const bool last = std::none_of(planets.begin(), planets.end(), [&](Body* p) { return number(*p, "orbit") > middle; });
        check(last == (b->id == "b1") && to <= number(star, "outer-edge") * 1.00001, at + b->id + " lies in the wrong place");
        check(number(*b, "mass") >= 1e-6 && number(*b, "mass") <= number(*b, "leftover") * number(*b, "survives") * 1.0001, at + b->id + " weighs more than what survived");
        check(s.get(*b, "survives").origin == Origin::Drawn && (s.get(*b, "class").text == "rock") == (number(*b, "ice") <= .1) && (middle > .8 * number(star, "frost-line") || s.get(*b, "class").text == "rock"), at + b->id + " is of the wrong matter");
        // Its bodies have met for as long as the star is old, so it is no heavier than equation 19 of Wyatt and others 2007 leaves it.
        const double size = 2 * std::cbrt(3 * number(*b, "leftover") * number(*b, "survives") * 5.9722e24 / 2 / (4000 * M_PI / (number(*b, "ice") / .92 + (1 - number(*b, "ice")) / 3))) / 1000;
        const double most = 1.4e-9 * std::pow(middle, 10. / 3) * (to - from) * std::min(size, 2000.) * std::pow(1e4, 5. / 6) / std::pow(number(*b, "eccentricity"), 5. / 3) / std::pow(number(star, "mass") / 332946, 4. / 3) / (number(star, "age") * 1000);
        check(number(*b, "mass") <= most * 1.001, at + b->id + " outlived its own collisions"), found.worn += number(*b, "mass") > most * .999;
        // Half of the mass in the largest, and the number by the square of the size.
        const double wide = number(*b, "largest"), ball = M_PI / 6 * wide * wide * wide * 1000 / (number(*b, "ice") / .92 + (1 - number(*b, "ice")) / 3);
        check(std::abs(ball / (number(*b, "mass") * 5.9722e24) - .5) < 1e-3 && std::abs(number(*b, "bodies") / (wide * wide / 1e6) - 1) < 1e-3, at + b->id + " has odd bodies");
        ++(last ? found.outerBelts : found.innerBelts);
    }
    check(solids + left <= number(star, "solids") * 1.0001, at + "planets and belts hold more solid matter than there was");
    check(double(belts.size()) == number(star, "belts"), at + "the star counts its belts wrong");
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
    // The color of bare ground, against what is measured at 640, 550 and 440 nm. The hues of the Moon and
    // of Mars were taken for the rule, so Mercury and the deserts of the Earth are what tests it.
    struct Ground { const char* id; double red, green, blue, hue, bright; }; // within: of red and blue over green, and of the mean
    for (const Ground& g : {Ground{"moon", .155, .136, .113, .02, .25}, {"mercury", .158, .142, .105, .13, .4}, {"mars", .250, .170, .088, .02, .05}, {"earth", .244, .165, .100, .15, .3}}) {
        const auto c = s.get(*s.find(g.id), "ground-color").list;
        if (c.size() != 3) { check(false, std::string(g.id) + " has no color of its ground"); continue; }
        const double red = c[0] / c[1] / (g.red / g.green) - 1, blue = c[2] / c[1] / (g.blue / g.green) - 1, bright = (c[0] + c[1] + c[2]) / (g.red + g.green + g.blue) - 1;
        std::printf("our own system: ground of %s %.3f %.3f %.3f, red %+.0f %%, blue %+.0f %%, brightness %+.0f %%\n", g.id, c[0], c[1], c[2], 100 * red, 100 * blue, 100 * bright);
        check(std::max(std::abs(red), std::abs(blue)) <= g.hue && std::abs(bright) <= g.bright, std::string("the ground of ") + g.id + " has another color");
    }
    const auto venus = s.get(*s.find("venus"), "ground-color").list, ganymede = s.get(*s.find("ganymede"), "ground-color").list;
    check(venus.size() == 3 && venus[0] == venus[2] && venus[0] < .15, "the ground of Venus is not dark and gray");
    check(ganymede.size() == 3 && ganymede[0] == ganymede[2] && ganymede[0] > .3, "the ice of Ganymede has a hue");
    check(!s.get(*s.find("jupiter"), "ground-color").is(), "Jupiter has a ground");
    // The four rings are stated. Worked out instead, their outer edges come close.
    Read without = read;
    without.statements.erase(std::remove_if(without.statements.begin(), without.statements.end(), [](const Statement& s) { return s.kind == Ring; }), without.statements.end());
    check(without.statements.size() + 4 == read.statements.size(), "four rings are not in the file");
    System free(without.seed, without.statements);
    double wide = 0;
    for (const char* id : {"jupiter.r1", "saturn.r1", "uranus.r1", "neptune.r1"}) {
        Body *seen = s.find(id), *made = free.find(id);
        if (!seen || !made || !free.there(*made)) { check(false, std::string("there is no ") + id); continue; }
        const double off = std::abs(free.get(*made, "outer").number / s.get(*seen, "outer").number - 1);
        wide = std::max(wide, off), check(off < .2, std::string(id) + " ends elsewhere");
    }
    for (const char* id : {"earth.r1", "mars.r1"}) check(!s.find(id), std::string(id) + " is there");
    // Neither are the two belts. Worked out from the planets, the edges come close, but Uranus and Neptune,
    // where they are now, use up all that lay beyond (README.md).
    std::vector<Statement> alone;
    for (const Statement& b : read.statements) if (b.kind != Belt) alone.push_back(b);
    check(alone.size() + 2 == read.statements.size(), "two belts are not in the file");
    Read rule{read.seed, alone, {}, {}, {}};
    state(rule, "star.belt-places=2"), state(rule, "star.outer-edge=59");
    System worked(rule.seed, rule.statements);
    for (const auto& [id, name, within] : {std::tuple{"main-belt", "b2", .2}, {"kuiper-belt", "b1", .3}}) for (const char* edge : {"inner", "outer"}) {
        const double off = worked.get(*worked.find(name), edge).number / s.get(*s.find(id), edge).number - 1;
        std::printf("our own system: the %s edge of the %s is %+.0f %% off\n", edge, id, 100 * off);
        check(std::abs(off) < within, std::string("the ") + id + " lies elsewhere");
    }
    check(worked.there(*worked.find("b2")) && worked.get(*worked.find("b1"), "leftover").number == 0, "what the README says about the belts of the Sun is not so");
    std::printf("our own system: rings end within %.0f %% of where they do\n", 100 * wide);
    std::printf("our own system: periods within %.2f %%\n", 100 * worst);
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
    { const Read r = fromLines(text); besideBelts(r.seed, r.statements, r.kept); System s(r.seed, r.statements, r.kept); check(asLines(s).find("belt") == std::string::npos, "a kept system from before the belts speaks of them"); }
    for (const bool tuned : {false, true}) {
        Read read = fromLines(text);
        check(!read.kept.empty(), "the kept file is not taken as kept");
        if (tuned) state(read, "p12.tilt=23");
        System s(read.seed, read.statements, read.kept);
        check(s.entries(true).size() == bodies, "a kept system won or lost a body");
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
        const Value& view = s.get(s.root(), "view");
        const double mass = s.get(*s.find("b"), "mass").number, sine = std::sin(view.number * M_PI / 180);
        check(view.origin == Origin::Drawn && s.get(*s.find("b"), "mass").origin == Origin::Follows && std::abs(mass * sine / 5 - 1) < 1e-4, "a mass does not follow from least-mass and view, seed " + std::to_string(k));
        sum += std::cos(view.number * M_PI / 180), light += mass < 5 * 2 / std::sqrt(3.);
        // Neighbors that would come too close at a small angle, and one that would be a star.
        const Read many_ = system(uint64_t(k), three);
        System t(many_.seed, many_.statements);
        const auto of = [&](const char* id, const char* name) { return t.get(*t.find(id), name).number; };
        lowest = std::min(lowest, t.get(t.root(), "view").number);
        const double gap = (of("c", "orbit") * (1 - of("c", "eccentricity")) - of("b", "orbit")) / (std::cbrt((of("b", "mass") + of("c", "mass")) / (3 * t.get(t.root(), "mass").number)) * (of("b", "orbit") + of("c", "orbit")) / 2);
        check(gap > 3.45 && of("d", "mass") < 13.001 * 317.8, "the angle of seed " + std::to_string(k) + " makes a system that cannot last");
        { const Read h = system(uint64_t(k), heavy); System u(h.seed, h.statements); check(u.get(*u.find("d"), "mass").number < 13.001 * 317.8, "a planet weighs as much as a star, seed " + std::to_string(k)); }
        // Two that are too close at any angle, as in a resonance.
        { const Read h = system(uint64_t(k), one + "{\"id\":\"c\",\"orbit\":0.104,\"eccentricity\":0,\"least-mass\":9}\n"); System u(h.seed, h.statements); check(u.get(*u.find("c"), "mass").number < 18.001, "a close pair gets any mass, seed " + std::to_string(k)); }
        check(t.entries().size() >= 4 && t.conflicts().empty(), "a measured planet has no room, seed " + std::to_string(k));
    }
    const double n = double(many), off = 3 / std::sqrt(n);
    check(std::abs(sum / n - .5) < off && std::abs(light / n - .5) < 1.5 * off, "the angles do not spread evenly in their cosine");
    std::printf("least masses, %ld seeds: mean cosine %.3f, %.1f %% under 1.155 times the least, lowest angle beside a close neighbor %.0f degrees\n", many, sum / n, 100 * light / n, lowest);
    {   // One planet knows its angle, by its true mass. No dice, and the others take it over.
        const Read r = system(5, one + "{\"id\":\"c\",\"orbit\":0.9,\"mass\":20,\"least-mass\":10}\n{\"id\":\"d\",\"orbit\":3,\"least-mass\":4,\"view\":80}\n");
        System s(r.seed, r.statements);
        const Value& view = s.get(s.root(), "view");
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
    for (Body* b : watched.entries()) now[b->id] = b;
    size_t left = 0;
    for (Body* b : open.entries()) {
        if (b->kind & (Moon | Ring | Belt)) continue;
        const auto it = now.find(b->id);
        if (b->kind == Planet) {
            const double m = open.get(*b, "mass").number, period = open.get(*b, "period").number, e = open.get(*b, "eccentricity").number, view = watched.get(watched.root(), "view").number * M_PI / 180;
            const double newton = 6.6743e-11, star = open.get(open.root(), "mass").number * 5.9722e24, mass = m * 5.9722e24; // K from its definition
            const double pull = std::cbrt(2 * M_PI * newton / (period * 86400)) * mass * std::sin(view) / std::pow(star + mass, 2. / 3) / std::sqrt(1 - e * e);
            if (std::abs(pull - 1) > .01) check((it == now.end()) == (pull > 1 && period <= 1000), "seed " + std::to_string(seed) + ": " + b->id + " pulls with " + std::to_string(pull) + " m/s and is " + (it == now.end() ? "gone" : "there"));
            ++(it == now.end() ? gone : stayed);
            if (it == now.end()) { check(watched.get(*watched.find(b->id), "room").none == "it would have been found", "a planet gave way for another reason"); continue; }
        }
        ++left;
        for (const Rule& r : table) if (r.kinds & b->kind && r.name != "planets" && r.name != "belts" && !r.shown) check(open.get(*b, r.name).same(watched.get(*it->second, r.name)), "a complete list changed " + b->id + "." + r.name + " of seed " + std::to_string(seed));
    }
    size_t planets = 0;
    for (const auto& [id, b] : now) planets += !(b->kind & (Moon | Ring | Belt));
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

// What the climate makes of our own system, and of any other.
static void climates(const std::string& folder) {
    std::ifstream in(folder + "sun.jsonl");
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    Read read = fromLines(text);
    state(read, "earth.volcanoes=1"), state(read, "mars.volcanoes=0");
    Graph sun(systems(), read.seed, read.statements);
    const auto of = [&](const char* id, const char* name) -> const Value& { return sun.get(*sun.find(id), name); };
    const double warm = of("earth", "warmth").number, sea = of("earth", "sea").number, mars = of("mars", "warmth").number;
    std::printf("our own system: the Earth %.1f C with %.2f under the sea, Mars %.0f K\n", warm - 273.15, sea, mars);
    check(warm > 273.15 + 13 && warm < 273.15 + 17, "the Earth is too warm or too cold");
    check(sea > .66 && sea < .76, "the sea of the Earth is too large or too small"); // .71, and its width was chosen so
    check(mars > 205 && mars < 215 && of("mars", "sea").number == 0, "Mars is not as measured");
    check(of("earth", "latitudes").list.size() == 19 && of("earth", "latitudes").list[9] > of("earth", "latitudes").list[0] + 20, "the poles of the Earth are not colder");
    for (const char* id : {"venus", "titan", "jupiter"}) check(!of(id, "warmth").is() && !of(id, "warmth").none.empty() && !of(id, "latitudes").is(), std::string("a climate for ") + id + ", which the model does not hold for");
    check(asLines(sun).find("\"warmth\"") == std::string::npos, "the climate shows without being asked for");
    { Read r = fromLines(text); for (const char* s : {"earth.warmth=300", "earth.ice=0"}) state(r, s); Graph g(systems(), r.seed, r.statements);
      check(asLines(g).find("\"warmth\":{\"value\":300,\"unit\":\"K\",\"origin\":\"stated\"}") != std::string::npos && g.get(*g.find("earth"), "sea").number == 0, "a stated warmth is lost, or a sea without water"); }
    {   // One kept planet in three states. Without the climate the word goes by the light, with it all rows agree.
        std::ifstream kept(folder + "kept-190.jsonl");
        const std::string was{std::istreambuf_iterator<char>(kept), {}};
        for (const auto& [said, word, low, high] : {std::tuple{"", "may be liquid", 255., 268.}, {"star.mass=0.6 sun", "frozen", 205., 230.}, {"p12.orbit=1.2", "may be liquid", 200., 225.}}) {
            Read r = fromLines(was);
            if (*said) state(r, said);
            Graph g(systems(), r.seed, r.statements, r.kept);
            g.parts = {"climate"};
            Entry& p = *g.find("p12");
            check(g.get(p, "water").text == word && g.get(p, "warmth").number > low && g.get(p, "warmth").number < high, std::string("p12 is ") + g.get(p, "water").text + " after " + said);
            check((g.get(p, "white").number > .9) == (std::string(word) == "frozen"), std::string("water and ice of p12 do not agree after ") + said);
            check(why(g, "p12", "water").find("by the climate") != std::string::npos, "nobody says that the climate decides about water");
        }
    }
    long there = 0, facing = 0;
    for (uint64_t seed : {1, 12, 66, 989, 14, 17, 276, 312, 539, 1120, 1338, 4074}) {
        Graph g(systems(), seed);
        g.parts = {"climate"};
        const std::string out = asLines(g);
        check(out.find("nan") == std::string::npos && out.find("inf") == std::string::npos, "a climate that is no number, seed " + std::to_string(seed));
        const Read back = fromLines(out);
        Graph again(systems(), back.seed, back.statements);
        again.parts = g.parts;
        check(back.statements.empty() && asLines(again) == out, "a climate changes when it goes out and in again, seed " + std::to_string(seed));
        for (Entry* e : g.entries()) if (e->kind & (Planet | Moon) && g.get(*e, "warmth").is()) {
            const auto number = [&](const char* name) { return g.get(*e, name).number; };
            ++there;
            const bool faces = !g.get(*e, "sun-day").is(); facing += faces;
            check(g.get(*e, "latitudes").is() != faces && g.get(*e, "snow-line").is() != faces && g.get(*e, "from-noon").is() == faces && (faces || !g.get(*e, "thawed").is()), e->id + " goes by latitude and by the angle from noon, or by neither, seed " + std::to_string(seed));
            if (faces) {
                const Value& eye = g.get(*e, "thawed");
                check(eye.is() == g.get(*e, "white").is() && eye.is() == eye.none.empty(), e->id + " has half an eye or no reason, seed " + std::to_string(seed));
                check((g.get(*e, "water").text == "may be liquid") == (g.get(*e, "from-noon").list[0] > 273.16) && (!eye.is() || (eye.number > 0) == (g.get(*e, "water").text == "may be liquid")), e->id + " has another word for water than its eye, seed " + std::to_string(seed));
                check(g.get(*e, "from-noon").list.size() == 19 && !g.get(*e, "latitudes").none.empty() && !g.get(*e, "warmth").note.empty(), e->id + " does not say what is missing, seed " + std::to_string(seed));
                continue;
            }
            const auto& hot = g.get(*e, "latitudes").list;
            if (const std::string word = g.get(*e, "water").text; word == "frozen") check(*std::max_element(hot.begin(), hot.end()) < 273.16 || number("white") > .9 || number("climate-pressure") < .0062, e->id + " is frozen and warm, seed " + std::to_string(seed));
            else if (word == "may be liquid") check(number("white") <= .9, e->id + " is wet and white, seed " + std::to_string(seed));
            check(number("warmth") > 0 && number("warmth") < 1500 && number("white") >= 0 && number("white") <= 1 && number("cloud") >= 0 && number("cloud") <= 1 && number("sea") >= 0 && number("sea") <= 1, e->id + " has an odd climate, seed " + std::to_string(seed));
        }
    }
    check(there > 5, "hardly any body has a climate"), check(facing > 1, "no body that always faces its star has a climate");
}

// An air that is stated where none can stay has a pressure, but nothing says of what. This crashed the climate.
static void airOfNothing(const std::string& folder) {
    std::ifstream in(folder + "kinds.jsonl");
    Read bare = fromLines({std::istreambuf_iterator<char>(in), {}});
    state(bare, "desert.orbit=0.17");
    Graph g(systems(), bare.seed, bare.statements);
    const Value& warm = g.get(*g.find("desert"), "warmth");
    check(!warm.is() && warm.none.find("does not keep") != std::string::npos, "a pressure without an air gets a climate");
}

// Where the bodies stand, as somebody reads it who knows nothing of places.h: by the lists alone.
static void stand(const std::string& folder) {
    using places::Vec, places::operator+, places::operator-, places::operator*;
    const auto listOf = [](Graph& g, Entry& e, const char* name) {
        const Value& v = g.get(e, name);
        check(v.list.size() == 3 && v.note.find("made up") == 0, e.id + "." + name + " is no place, or nobody says that it is made up");
        return v.list.size() == 3 ? Vec{v.list[0], v.list[1], v.list[2]} : Vec{};
    };
    double off = 0, bent = 0;
    long there = 0;
    const auto look = [&](Graph& g) {
        for (Entry* e : g.entries()) {
            if (!(e->kind & (Planet | Moon))) continue;
            const auto number = [&](const char* name) { return g.get(*e, name).number; };
            places::Path p;
            p.eccentricity = std::min(number("eccentricity"), .99), p.lean = number("inclination") * places::pi / 180;
            places::invent(p, e->id);
            const Vec nearest = listOf(g, *e, "to-nearest"), ahead = listOf(g, *e, "ahead"), place = listOf(g, *e, "place") * (1 / number("orbit")), axis = listOf(g, *e, "axis");
            const auto far = [&](const Vec& a, const Vec& b) { off = std::max(off, places::length(a - b)); };
            const double ecc = p.eccentricity, flat = std::sqrt(1 - ecc * ecc);
            for (double t = 0; t < 6.2; t += .7) far(nearest * (std::cos(t) - ecc) + ahead * (flat * std::sin(t)), p.at(t));
            far(place, p.body()), far(axis, places::axisOf(p, number("tilt") * places::pi / 180));
            // And without places.h: an ellipse, right-handed, and an axis that leans as the tilt says.
            const double x = places::dot(place, nearest) + ecc, y = places::dot(place, ahead) / flat;
            bent = std::max({bent, std::abs(x * x + y * y - 1), std::abs(places::dot(nearest, ahead)), std::abs(places::length(axis) - 1), std::abs(places::dot(places::cross(nearest, ahead), axis) - std::cos(number("tilt") * places::pi / 180)),
                             std::abs(places::cross(nearest, ahead)[1] - std::cos(p.lean))});
            ++there;
        }
    };
    for (uint64_t seed = 1; seed <= 200; ++seed) { Graph g(systems(), seed); look(g); }
    for (const char* file : {"kept-190.jsonl", "kept-1797.jsonl", "sun.jsonl"}) {
        std::ifstream in(folder + file);
        const Read r = fromLines({std::istreambuf_iterator<char>(in), {}});
        Graph g(systems(), r.seed, r.statements, r.kept);
        look(g);
        check(asLines(g).find("\"to-nearest\"") == std::string::npos, "the places show without being asked for");
        g.parts = {"places"};
        const std::string out = asLines(g);
        check(out.find("\"place\":{\"value\":[") != std::string::npos && out.find("\"warmth\"") == std::string::npos, "the places do not show, or the climate does");
        const Read back = fromLines(r.about + out); // the first line says that it is kept
        Graph again(systems(), back.seed, back.statements, back.kept);
        again.parts = g.parts;
        check(asLines(again) == out, std::string(file) + ": a place changes when it goes out and in again");
    }
    // The graph settles each number to six digits, for these lists as for all.
    check(there > 1000 && off < 2e-5 && bent < 5e-5, "the places of " + std::to_string(there) + " bodies are off by up to " + std::to_string(off) + ", bent by " + std::to_string(bent));
    // These are known to people by now, from the orbits tab and Ray's sky. They were taken down once.
    struct Known { const char *id, *said; Vec place, axis; };
    for (const Known& k : {Known{"p12", "orbit=2 eccentricity=.046 inclination=2.1886987771629 tilt=78.879099554606", {-1.891335502788, -.072459085929, .249567183099}, {.377298089058, .215286754168, -.900720692264}},
                           Known{"p1", "orbit=2 eccentricity=.6 inclination=45.836623610466 tilt=143.23944878271", {1.660185312211, 1.660600350469, -1.849076489858}, {.105866175494, -.977354601001, -.183222096887}}}) {
        Read r;
        std::istringstream words(k.said);
        for (std::string word; words >> word;) state(r, std::string(k.id) + "." + word);
        Graph g(systems(), 1, r.statements);
        Entry& e = *g.find(k.id);
        check(places::length(listOf(g, e, "place") - k.place) < 2e-5 && places::length(listOf(g, e, "axis") - k.axis) < 2e-5, std::string(k.id) + " stands elsewhere than before, or its axis does");
    }
    std::printf("%ld bodies stand where places.h says\n", there);
}

static void refuses() {
    const auto says = [](const std::string& text, const std::string& word) {
        try { fromLines(text); check(false, "this was read without a word: " + text); } catch (const std::exception& e) { check(std::string(e.what()).find(word) != std::string::npos, std::string("wrong words: ") + e.what()); }
    };
    check(fromLines("{\"title\":\"mine\",\"sources\":[\"a\",{\"b\":[1,2]}]}\n{\"id\":\"p1\",\"mass\":null}").statements.empty(), "a title or a bare null counts as a statement");
    check(!fromLines("{\"id\":\"p1\",\"room\":\"none\"}").statements.at(0).values.at("room").is(), "none is not read as none");
    says("{\"id\":\"p1\",\"mass\":2", "line 1"), says("\n{\"mass\":2}", "line 2"), says("{\"id\":\"p1\",\"mass\":\"2 parsec\"}", "mass"), says("{\"id\":\"p1\"}\n{\"id\":\"p1\"}", "twice"), says("{\"id\":\"p1\",\"kind\":\"moon\"}", "planet");
    { Read r; state(r, "star.radius=2 sun"), state(r, "star.mass=2 sun"), state(r, "p1.radius=6371 km"); System s(1, r.statements);
      check(std::abs(s.get(s.root(), "radius").number - 218.152) < 1e-9 && std::abs(s.get(s.root(), "mass").number - 665892) < 1e-6 && std::abs(s.get(*s.find("p1"), "radius").number - 1) < 1e-9, "a unit is turned with the number of another property"); }
    check(!fromLines("{\"id\":\"p1\",\"mood\":2}").remarks.empty(), "an unknown property is passed on without a word");
}

// How many bodies a search finds for a query.
static long count(const std::string& conditions, uint64_t seeds, const std::set<std::string>& parts = {}, const Read& in = {}) {
    const std::string out = search(systems(), {queryOf(systems(), conditions)}, in, seeds, parts, 0);
    return std::atol(out.c_str() + out.find("\"bodies\":") + 9);
}
// Each planet of kinds.jsonl is found by the query of its name in kinds.txt, and by no other.
// And each hangs on a value that the file states: without that one it is another kind, or none.
// Far from the star the dice make the same two kinds again, so those get an opposite value.
static void namedKinds(const std::string& folder) {
    std::ifstream in(folder + "kinds.jsonl"), named(folder + "kinds.txt");
    const Read made = fromLines({std::istreambuf_iterator<char>(in), {}});
    std::vector<Query> queries;
    for (std::string line; std::getline(named, line);) if (line.erase(std::min(line.find('#'), line.size())); !line.empty()) queries.push_back(queryOf(systems(), line));
    const auto kindsOf = [&](const Read& read) {
        std::map<std::string, std::string> kinds;
        std::istringstream lines(search(systems(), queries, read, 1, {"climate"}, 100));
        for (std::string line; std::getline(lines, line);) {
            const auto after = [&](const std::string& what) { const size_t at = line.find(what) + what.size(); return line.substr(at, line.find('"', at) - at); };
            if (line.find("{\"found\"") == 0 && after("\"kind\":\"") == "planet") kinds[after("\"id\":\"")] += after("\"found\":\"") + " ";
        }
        return kinds;
    };
    const std::map<std::string, std::string> hangs{{"lava", "orbit"}, {"hot-giant", "orbit"}, {"iron", "iron"}, {"rock", "mass"}, {"hull", "mass"}, {"desert", "ice"}, {"lakes", "ice"},
        {"continents", "mass"}, {"ocean", "ice"}, {"frozen", "orbit"}, {"ice", "ice=0"}, {"giant", "mass=1"}, {"ice-giant", "mass"}};
    const auto kinds = kindsOf(made);
    check(queries.size() == hangs.size() && kinds.size() == hangs.size(), "kinds.txt, kinds.jsonl and the test do not have the same number of kinds");
    for (const auto& [id, found_] : kinds) check(found_ == id + " ", "the planet " + id + " is found as " + found_);
    {   // The dice gave the giant a ring that hardly anybody would see, so the file states a heavy one.
        Graph g(systems(), made.seed, made.statements);
        Entry* ring = g.find("giant.r1");
        check(ring && g.there(*ring) && g.get(*ring, "lets-through").number < .5, "the ring of the giant is gone, or as good as clear");
    }
    for (const auto& [id, name] : hangs) {
        Read other = made;
        if (name.find('=') != std::string::npos) state(other, id + "." + name);
        else for (auto& s : other.statements) if (s.id == id) check(s.values.erase(name) == 1, "kinds.jsonl does not state " + id + "." + name);
        const auto now = kindsOf(other);
        const auto it = now.find(id);
        check(it == now.end() || it->second != id + " ", "the planet " + id + " is of its kind whatever becomes of " + name);
    }
}
static void searches() {
    // A word that some body has stands for that alone, and else for all that contain it.
    long rock = 0, ice = 0, all = 0;
    for (uint64_t seed = 1; seed <= 100; ++seed) {
        System s(seed);
        for (Body* b : s.entries()) if (b->kind & (Planet | Moon)) ++all, rock += s.get(*b, "class").text == "rock", ice += s.get(*b, "class").text == "ice and rock";
    }
    check(rock > 50 && count("class=rock kind!=belt kind!=ring", 100) == rock, "class=rock finds other bodies than those of rock");
    check(ice > 50 && count("class=ice kind!=belt kind!=ring", 100) == ice, "class=ice does not find ice and rock");
    check(count("class!=rock kind!=belt kind!=ring kind!=star", 100) == all - rock, "class!=rock leaves out others than those of rock");
    check(count("class!=ice kind!=belt kind!=ring kind!=star", 100) == all - ice, "class!=ice keeps ice and rock");
    // With the climate its values count, and without it they can be asked for as well.
    check(count("water=liquid", 1000) != count("water=liquid", 1000, {"climate"}) && count("warmth>270 air=stay", 100) > 0, "a search does not know the climate");
    // What somebody states is looked through as it is.
    Read own;
    state(own, "p1.mass=2 jupiter"), state(own, "p1.orbit=.02"), state(own, "star.mass=1 sun");
    check(count("class=giant mass>600 balance>900 star.mass>300000", 1000, {}, own) == 1, "a stated system is not looked through, or others are");
    state(own, "p1.room=none");
    check(count("mass=635.6", 1, {}, own) == 0 && count("star.mass>300000 kind=star", 1, {}, own) == 1, "a body that somebody took away is found");
}

int main(int count, char** given) try {
    const long many = count > 1 ? std::atol(given[1]) : 10000;
    for (long k = 1; k <= many; ++k) keepsRules(uint64_t(k));
    for (long k = 1; k <= std::max(1l, many / 20); ++k) any(bare, uint64_t(k), {"p2.mass=2 jupiter", "p1.room=none", "home.orbit=1", "home.mass=1", "p2.m3.mass=.01", "p3.albedo=.5", "p4.tilt=10", "star.age=.2"}, "fits", {"ice", "iron", "albedo", "tilt", "carbon-dioxide", "methane", "eccentricity"}),
        plainSeed(uint64_t(k)), besideBelts(uint64_t(k)), farSide(uint64_t(k)), completeList(uint64_t(k)), sparse(uint64_t(k));
    {   // What cannot be is refused, by hand and in a file, and a range has no name that nobody gives.
        const auto wrong = [](const std::string& said, const std::string& why) { Read r; try { state(r, said); check(false, said + " was taken"); } catch (const std::exception& e) { check(std::string(e.what()).find(why) != std::string::npos, std::string("wrong words: ") + e.what()); } };
        wrong("p1.mass=-3 earth", "mass cannot be -3 earth: it has to be more than 0"), wrong("p1.mass=0", "more than 0"), wrong("p1.light=-1", "at least 0"), wrong("star.age=-2", "at least 0"), wrong("p1.eccentricity=1.2", "at least 0 and at most 0.999");
        wrong("p1.ice=1.5", "at most 1"), wrong("p1.mass=banana", "wants a number, in earth, and not banana"), wrong("p1.mass=nan", "cannot be nan"), wrong("p1.mass=inf", "cannot be inf"), wrong("p1.tilt=200", "at most 180");
        Read r; for (const char* s : {"p1.mass=.1", "star.metals=-1", "p1.room=none", "p1.pressure=0", "p1.air=none", "p1.tilt=177.4", "star.age=0"}) state(r, s);
        try { fromLines("{\"id\":\"p1\",\"tilt\":3}\n{\"id\":\"p2\",\"orbit\":-1}"); check(false, "a file with a negative orbit is taken"); } catch (const std::exception& e) { check(std::string(e.what()).find("line 2, orbit: orbit cannot be -1") == 0, e.what()); }
        for (const auto& [name, range] : systems().ranges) check(std::any_of(systems().rules.begin(), systems().rules.end(), [&](const Rule& rule) { return rule.name == name; }), "a range for " + name + ", which nothing has");
    }
    searches(), circle(systems()), refuses(), fromLists(), leastMasses(many), limits(std::max(1l, many / 10));
    check(gone > 0 && stayed > 0, "no planet gave way to a list, or all did");
    { Read r; state(r, "star.found-pull=1"); System s(1, r.statements); check(s.conflicts().size() == 1, "half of a completeness passes without a word"); }
    // A neighbor that is pushed away may let another one in, and so on inward. That is rare.
    check(farMoved * 50 <= farTried, "a heavy planet far out empties the inside");
    { Read read; read.seed = 14; System before(14); state(read, "p3.mass=30"); System after(14, read.statements);
      const All old = everything(before), now = everything(after); for (const auto& name : differences(old, now)) check(name.rfind("p6", 0) && name.rfind("p7", 0) && name.rfind("p9", 0), "seed 14: 30 Earths at 11 au changed " + name); }
    std::printf("a planet of 30 Earths far out: something moved 30 times closer in %ld of %ld systems\n", farMoved, farTried);
    const std::string folder = count > 2 ? std::string(given[2]) + "/" : "";
    keptFile(folder + "kept-190.jsonl"), namedKinds(folder);
    { std::ifstream in(folder + "kept-1797.jsonl"); const Read r = fromLines({std::istreambuf_iterator<char>(in), {}}); besideBelts(r.seed, r.statements, r.kept); System s(r.seed, r.statements, r.kept); check(asLines(s).find("belt") == std::string::npos, "kept 1797 speaks of belts"); }
    {   // One that was kept with its belts has them for good.
        std::ifstream in(folder + "kept-278.jsonl");
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        const Read r = fromLines(text);
        System s(r.seed, r.statements, r.kept);
        Body *outer = s.find("b1"), *inner = s.find("b2");
        check(outer && inner && s.there(*outer) && s.there(*inner) && s.get(s.root(), "belts").number == 2, "the belts of kept 278 are gone");
        const Read again = fromLines(r.about + asLines(s));
        System second(again.seed, again.statements, again.kept);
        check(asLines(second) == asLines(s), "kept 278 changes when it goes out and in again");
    }
    ownSystem(folder + "sun.jsonl"), climates(folder), airOfNothing(folder), stand(folder);
    const auto share = [&](long n) { return 100. * double(n) / double(found.systems); };
    std::printf("%ld systems: %.1f planets and %.1f moons each. No planet %.1f %%, a giant %.1f %%, moons %.1f %%\n", found.systems, double(found.planets) / double(found.systems), double(found.moons) / double(found.systems), share(found.bare), share(found.giants), share(found.withMoons));
    std::printf("  %.2f rings for each system, %.0f %% of them let 99 %% of the light through\n", double(found.rings) / double(found.systems), 100. * double(found.clear) / double(found.rings));
    std::printf("  a belt beyond the planets in %.1f %%, one between them in %.1f %%. %.0f %% of them have ground themselves down\n", share(found.outerBelts), share(found.innerBelts), 100. * double(found.worn) / double(found.outerBelts + found.innerBelts));
    if (many >= 1000) check(share(found.innerBelts) > 20 && share(found.innerBelts) < 25, "inner belts are not in a fifth to a quarter of the systems, as they were chosen");
    for (const auto& [why, n] : found.noBelt) std::printf("  no belt: %-28s %ld\n", why.c_str(), n);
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
