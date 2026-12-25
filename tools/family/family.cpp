// A family over some generations, from one number. It shows that tools/graph knows
// nothing of space: here a child asks its mother, as a moon asks its planet.
// All odds are free choices, and nobody in it is real.
#include "family.h"
#include <algorithm>
#include <cmath>

using namespace graph;
namespace {
enum : Kinds { Founder = 1, Child = 2, All = 3 };

double between(double u, double low, double high) { return std::floor(low + u * (high - low + 1)); }
// Of each two genes for the eyes one is handed on, as a throw of a coin. B is brown and hides b.
char handedOn(const std::string& genes, double u) { return genes[u < .5 ? 0 : 1]; }

Module make() {
    Module m;
    m.program = "family";
    m.root = "founder";
    m.kinds = {{Founder, "founder", Child, "births", "c"}, {Child, "child", Child, "births", "c"}}; // a child has children of the same kind
    m.rules = {
        {"born", "year", Founder, "odds: evenly from 1700 to 1750", [](Ask& a) { return between(a.dice(), 1700, 1750); }},
        {"born", "year", Child, "odds: when the mother was 18 to 42", [](Ask& a) { return a.up("born") + between(a.dice(), 18, 42); }},
        {"age", "year", All, "odds: one of four dies within ten years, the others at 40 to 90. The founder grew up", [](Ask& a) {
            const double u = a.dice(), young = a.kind() == Founder ? 0 : .25; return u < young ? std::floor(10 * u / young) : between((u - young) / (1 - young), 40, 90); }},
        {"died", "year", All, "from born and age", [](Ask& a) { return a("born") + a("age"); }},
        {"births", "", All, "odds: 0 to 6, none for who died as a child, and none for who was born after 1800, where this tale ends", [](Ask& a) {
            const double n = between(a.dice(), 0, 6); return a("age") < 18 || a("born") > 1800 ? 0. : n; }},
        {"lived", "", Child, "a mother has to be alive, and has one child a year at most. Who was stated comes first", [](Ask& a) -> Value {
            if (a.pinned()) return "yes";
            if (a.up("died") < a("born")) return Value::nothing("the mother had died");
            for (Entry* other : a.ahead("age", "lived")) if (a.of(*other, "born") == a("born")) return Value::nothing(other->id + " was born that year");
            return "yes"; }},
        {"genes", "", Founder, "odds: each of the two is brown (B) or blue (b), evenly", [](Ask& a) { const double u = a.dice(); return u < .25 ? "BB" : u < .5 ? "Bb" : u < .75 ? "bB" : "bb"; }},
        {"genes", "", Child, "odds: one of the two of the mother, and one of a father whom nobody drew, B or b evenly", [](Ask& a) {
            const double u = a.dice(), twice = 2 * u - std::floor(2 * u); return std::string{handedOn(a.upValue("genes").text, u), twice < .5 ? 'B' : 'b'}; }},
        {"eyes", "", All, "from the genes: one B is enough for brown (Mendel; real eyes follow more than one gene)", [](Ask& a) { return a.value("genes").text.find('B') == std::string::npos ? "blue" : "brown"; }},
        {"children", "", All, "how many lived", [](Ask& a) { return double(a.count()); }},
    };
    m.units = {{"", "year", "month", 1 / 12.}};
    m.there = "lived", m.order = "born", m.placing = {"lived", "born"};
    m.check = [](Graph& g, Entry& e, std::vector<std::string>& out) {
        if (e.parent && g.get(e, "born").number <= g.get(*e.parent, "born").number) out.push_back(e.id + " is older than the mother");
    };
    const auto column = [](const char* name, bool left) { return Column{name, "", left, [name](Graph& g, Entry& e) { return cell(g, e, name); }}; };
    m.columns = {{"who", "", true, [](Graph&, Entry& e) { return e.id; }}, column("born", false), column("died", false), column("genes", true), column("eyes", true), column("children", false)};
    m.title = [](Graph& g) { return std::to_string(g.entries().size()) + " people in the family of somebody born in " + three(g.get(g.root(), "born").number); };
    m.rank = "children", m.ranked = "most children", m.ordered = "by birth";
    m.example = "c1.eyes=blue", m.examples = "c1.genes=bb, c2.lived=none, founder.age=90";
    return m;
}
} // namespace

const Module& family() {
    static const Module m = make();
    return m;
}
