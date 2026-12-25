#include "graph.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace graph {

const char* nameOf(Kind kind) { return kind == Star ? "star" : kind == Planet ? "planet" : "moon"; }
const char* nameOf(Origin origin) { return origin == Origin::Stated ? "stated" : origin == Origin::Drawn ? "drawn" : "follows"; }

uint64_t mixed(uint64_t x) { // the finalizer of SplitMix64 (Steele and others 2014)
    x += 0x9E3779B97F4A7C15u;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9u;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBu;
    return x ^ (x >> 31);
}
uint64_t keyed(uint64_t seed, const std::string& name) {
    uint64_t h = mixed(seed);
    for (const unsigned char c : name) h = mixed(h ^ c);
    return h;
}

// Six digits are more than any relation here is good for. What follows reads the
// rounded number, so a file holds all there is to know, and a last digit that
// two processors work out differently is nearly always gone.
static double settled(double x) {
    if (!std::isfinite(x) || x == 0) return x;
    char text[40];
    const auto end = std::to_chars(text, text + sizeof text, x, std::chars_format::scientific, 5).ptr;
    std::from_chars(text, end, x);
    return x;
}

System::System(uint64_t seed, std::vector<Statement> said, std::vector<Rule> table) : seed(seed), statements(std::move(said)), rows(std::move(table)) {
    for (size_t k = 0; k < rows.size(); ++k)
        for (const Kind kind : {Star, Planet, Moon})
            if (rows[k].bodies & kind && !index[kind].emplace(rows[k].name, k).second) throw std::runtime_error("Two rules for " + rows[k].name);
    root = std::make_unique<Body>();
    root->id = "star", root->kind = Star, root->seed = keyed(seed, "star");
    for (const auto& s : statements) if (s.id == "star") root->stated = s.values, root->given = s.given, root->beside = s.beside, root->limits = s.limits, root->pinned = true;
}

const Value& System::get(Body& body, const std::string& name) {
    const auto row = index[body.kind].find(name);
    if (row == index[body.kind].end()) throw std::runtime_error(std::string("A ") + nameOf(body.kind) + " has no property " + name);
    Body::Known& k = body.known[name];
    if (k.state == 2) return k.value;
    if (k.state == 1) throw std::runtime_error("A circle: " + body.id + "." + name + " needs itself");
    k.state = 1;
    if (const auto it = body.stated.find(name); it != body.stated.end()) {
        k.value = it->second, k.value.origin = Origin::Stated;
    } else if (const auto was = body.given.find(name); was != body.given.end()) {
        k.value = was->second, k.value.origin = Origin::Drawn;
    } else {
        Ask ask(*this, body, k, name);
        Value v = rows[row->second].work(ask);
        if (const auto held = body.limits.find(name); held != body.limits.end() && k.dice >= 0 && v.is() && !v.isText) v = within(body, k, rows[row->second], held->second), ask.remark = v.note;
        v.origin = k.dice >= 0 ? Origin::Drawn : Origin::Follows, v.number = settled(v.number), v.note = ask.remark;
        k.value = std::move(v);
    }
    k.state = 2;
    return k.value;
}

// One draw from the part of the odds that lies within the limits. The formula is
// asked for many even steps of the dice, and the dice of this value then choose
// among the steps that fit. So it is the same odds, cut, and nothing is rolled twice.
Value System::within(Body& body, Body::Known& known, const Rule& rule, const Limits& limits) {
    constexpr int steps = 4096;
    const auto at = [&](double dice) { Ask ask(*this, body, known, rule.name); ask.forced = dice; Value v = rule.work(ask); v.note = ask.remark; return v; };
    const double dice = known.dice;
    std::vector<int> fit;
    for (int k = 0; k < steps; ++k) if (limits.hold(settled(at((k + .5) / steps).number))) fit.push_back(k);
    Value v;
    if (!fit.empty()) {
        const double place = dice * double(fit.size());
        const int k = fit[std::min(size_t(place), fit.size() - 1)];
        v = at((k + place - std::floor(place)) / steps);
        if (!limits.hold(settled(v.number))) v = at((k + .5) / steps); // a step on the border
        char text[80];
        std::snprintf(text, sizeof text, "drawn within its limits, which hold %.3g %% of the odds", 100. * double(fit.size()) / steps);
        known.said = text;
    } else {
        const bool both = std::isfinite(limits.least) && std::isfinite(limits.most);
        v = both ? limits.least + dice * (limits.most - limits.least) : std::isfinite(limits.least) ? limits.least : limits.most;
        v.note = "the odds never reach its limits";
    }
    known.dice = dice;
    return v;
}

const std::vector<std::unique_ptr<Body>>& System::around(Body& body) {
    if (body.made || body.kind == Moon) return body.around;
    const int count = kept.empty() ? int(get(body, "candidates").number) : 0;
    const auto add = [&](const std::string& id) {
        auto b = std::make_unique<Body>();
        b->id = id, b->kind = body.kind == Star ? Planet : Moon, b->parent = &body, b->seed = keyed(body.seed, id);
        body.around.push_back(std::move(b));
    };
    for (int k = 1; k <= count; ++k) add(body.kind == Star ? "p" + std::to_string(k) : body.id + ".m" + std::to_string(k));
    for (const auto& s : statements) {
        if (s.parent != body.id) continue;
        auto it = std::find_if(body.around.begin(), body.around.end(), [&](const auto& b) { return b->id == s.id; });
        if (it == body.around.end()) add(s.id), it = body.around.end() - 1, (*it)->pinned = true;
        (*it)->stated = s.values, (*it)->given = s.given, (*it)->beside = s.beside, (*it)->limits = s.limits;
        // Whoever states what it weighs or where it goes wants it to be there.
        // Another color or another tilt pushes nobody away.
        for (const char* being : {"room", "mass", named::leastMass, "orbit", "period", "eccentricity"}) if (s.values.count(being) || s.limits.count(being)) (*it)->pinned = true;
    }
    body.made = true;
    return body.around;
}

std::vector<Body*> System::bodies(bool all) {
    std::vector<Body*> out{root.get()};
    const auto shown = [&](Body& of) {
        std::vector<Body*> list;
        for (const auto& b : around(of)) if (all || get(*b, "room").is() || !b->stated.empty()) list.push_back(b.get());
        std::sort(list.begin(), list.end(), [&](Body* a, Body* b) {
            const double x = get(*a, "orbit").number, y = get(*b, "orbit").number;
            return x != y ? x < y : a->id < b->id;
        });
        return list;
    };
    for (Body* p : shown(*root)) {
        out.push_back(p);
        if (all || get(*p, "room").is()) for (Body* m : shown(*p)) out.push_back(m);
    }
    return out;
}

Body* System::find(const std::string& id) {
    for (Body* b : bodies(true)) if (b->id == id) return b;
    return nullptr;
}

double Ask::dice() { return to.dice = forced >= 0 ? forced : double(keyed(body.seed, name) >> 11) * 0x1p-53; }

const Value& Ask::value(Body& of, const std::string& label, const char* property) {
    const Value& v = system.get(of, property);
    if (std::find(to.asked.begin(), to.asked.end(), label + property) == to.asked.end()) to.asked.push_back(label + property);
    return v;
}
double Ask::number(Body& of, const std::string& label, const char* property) {
    const Value& v = value(of, label, property);
    if (v.isText) throw std::runtime_error(name + " wants a number from " + label + property);
    return v.is() ? v.number : 0;
}

std::vector<Ask::Neighbor> Ask::heavier() {
    std::vector<Neighbor> out;
    const auto mass = [&](Body& b) { return system.get(b, "mass").number; };
    const auto before = [&](Body& a, Body& b) { // a comes before b
        if (a.pinned != b.pinned) return a.pinned;
        const double x = mass(a), y = mass(b);
        return x != y ? x > y : a.id < b.id;
    };
    std::vector<Body*> list;
    for (const auto& b : system.around(*body.parent)) if (b.get() != &body && before(*b, body)) list.push_back(b.get());
    std::sort(list.begin(), list.end(), [&](Body* a, Body* b) { return before(*a, *b); });
    for (Body* b : list) {
        to.asked.push_back(b->id + "." + named::fits), to.asked.push_back(b->id + ".mass"), to.asked.push_back(b->id + ".orbit");
        if (!system.get(*b, named::fits).is()) continue;
        out.push_back({b->id, mass(*b), system.get(*b, "orbit").number, system.get(*b, "eccentricity").number, system.get(*b, "hydrogen").number});
    }
    return out;
}
std::vector<Body*> Ask::around() {
    std::vector<Body*> out;
    for (const auto& b : system.around(body)) out.push_back(b.get());
    return out;
}
const Value* Ask::given(const Body& of, const char* property) {
    for (const auto* from : {&of.stated, &of.given}) if (const auto it = from->find(property); it != from->end() && it->second.is()) return &it->second;
    return nullptr;
}
int Ask::count() {
    int n = 0;
    for (const auto& b : system.around(body)) to.asked.push_back(b->id + ".room"), n += system.get(*b, "room").is();
    return n;
}

} // namespace graph

// ---- What contradicts itself
namespace graph {
std::vector<std::string> System::conflicts() {
    std::vector<std::string> out;
    const auto number = [&](Body& b, const char* name) { return get(b, name).number; };
    Body& s = star();
    if (s.stated.count(named::foundPull) != s.stated.count(named::foundPeriod)) out.push_back(std::string("a list is complete down to a pull and up to a period, so ") + named::foundPull + " and " + named::foundPeriod + " count only together");
    if (number(s, "age") > number(s, "life")) out.push_back("the star is older than the time it burns hydrogen, and the generator knows no later life");
    for (Body* b : bodies()) {
        if (number(*b, "mass") <= 0 || number(*b, "radius") <= 0) out.push_back(b->id + " has no mass or no size");
        for (const auto& [name, limits] : b->limits) if (const Value& v = get(*b, name); v.is() && !v.isText && !limits.hold(v.number)) out.push_back(b->id + "." + name + " lies outside of its limits, since it " + (v.origin == Origin::Follows ? "follows from other values" : "was stated"));
        if (b->kind == Star) continue;
        if (const Value& room = get(*b, "room"); !room.is()) {
            if (room.origin != Origin::Stated) out.push_back(b->id + " is not there (" + room.none + "), so what is stated about it shows nowhere");
            continue;
        }
        Body& p = *b->parent;
        if (b->stated.count("orbit") && b->stated.count("period")) {
            // Kepler, in years, au and masses of the Sun
            const double year = std::sqrt(std::pow(number(*b, "orbit"), 3) * 332946 / (number(p, "mass") + number(*b, "mass"))) * 365.25;
            if (std::abs(number(*b, "period") / year - 1) > .02) out.push_back("orbit and period of " + b->id + " do not fit the mass of " + p.id);
        }
        if (number(*b, "mass") >= number(p, "mass")) out.push_back(b->id + " outweighs " + p.id);
        const double solid = number(*b, "ice") + number(*b, "iron") + number(*b, "rock");
        if (std::abs(solid - 1) > 1e-4) out.push_back("the solid parts of " + b->id + " do not add up to 1");
        if (number(*b, "orbit") * (1 - number(*b, "eccentricity")) * 1.495978707e8 <= (number(p, "radius") + number(*b, "radius")) * 6371) out.push_back(b->id + " runs into " + p.id);
        if (b->kind == Moon && number(*b, "orbit") > .5 * number(p, "hill")) out.push_back(b->id + " is so far out that the star takes it away");
    }
    return out;
}
} // namespace graph
