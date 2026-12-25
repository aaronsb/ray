#include "graph.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace graph {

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

const Kind& Module::kind(Kinds bit) const {
    for (const Kind& k : kinds) if (k.bit == bit) return k;
    throw std::runtime_error(program + " has no kind " + std::to_string(bit));
}
const Rule* Module::rule(Kinds kind, const std::string& name) const {
    for (const Rule& r : rules) if (r.kinds & kind && r.name == name) return &r;
    return nullptr;
}

static std::string named(const Module& module, Kinds kinds) {
    std::string out;
    for (const Kind& k : module.kinds) if (k.bit & kinds) out += (out.empty() ? "" : ",") + k.name;
    return out;
}
static std::string unitCalled(const std::string& unit) { return unit.empty() ? "no unit" : unit; }

std::vector<std::string> Module::faults() const {
    std::vector<std::string> out;
    std::map<std::string, const Rule*> first;
    for (const Rule& r : rules) {
        if (const auto [it, fresh] = first.emplace(r.name, &r); !fresh && it->second->unit != r.unit) out.push_back(r.name + " comes in " + unitCalled(it->second->unit) + " and in " + unitCalled(r.unit));
        for (const Rule& o : rules) if (&o < &r && o.name == r.name && o.kinds & r.kinds) out.push_back(r.name + " of " + named(*this, o.kinds & r.kinds) + " has two rules" + (o.by == r.by ? "" : ", by " + (o.by.empty() ? program : o.by) + " and by " + (r.by.empty() ? program : r.by)));
        if (!r.work) out.push_back(r.name + " has no formula");
    }
    const auto has = [&](Kinds kind, const std::string& name, const char* use) { if (!rule(kind, name)) out.push_back(named(*this, kind) + " has no " + (name.empty() ? std::string("property") : name) + ", " + use); };
    if (kinds.empty()) out.push_back(program + " has no kinds");
    for (const Kind& k : kinds) for (const Growth& g : k.growths) {
        has(k.bit, g.count, "which counts what grows out of it");
        if (named(*this, g.kind).empty()) out.push_back("what grows out of " + k.name + " is of no kind");
        else has(g.kind, there, "which says whether it is there"), has(g.kind, order, "which sorts");
    }
    for (const auto& name : placing) if (!first.count(name)) out.push_back("nothing has " + name + ", which is said to place an entry");
    if (!rank.empty() && !first.count(rank)) out.push_back("nothing has " + rank + ", by which the table goes");
    for (const auto& [who, needs] : contracts) for (const Need& n : needs) {
        Kinds missing = 0;
        for (const Kind& k : kinds) if (k.bit & n.kinds) {
            const Rule* r = rule(k.bit, n.property);
            if (!r) missing |= k.bit;
            else if (r->unit != n.unit) out.push_back(who + " needs " + n.property + " in " + unitCalled(n.unit) + ", and it comes in " + unitCalled(r->unit));
        }
        if (missing) out.push_back(who + " needs " + n.property + " of " + named(*this, missing) + ", and nobody gives it");
    }
    for (size_t k = 0; k < bettered.size(); ++k) {
        const auto& [who, b] = bettered[k];
        for (const Kind& kind : kinds) if (kind.bit & b.kinds && !rule(kind.bit, b.property)) out.push_back(who + " knows " + b.property + " of " + kind.name + " better, and nobody gives it");
        for (size_t j = 0; j < k; ++j) if (bettered[j].second.property == b.property && bettered[j].second.kinds & b.kinds) out.push_back(bettered[j].first + " and " + who + " both know " + b.property + " better");
    }
    std::vector<std::string> once; // several kinds may show the same fault
    for (auto& f : out) if (std::find(once.begin(), once.end(), f) == once.end()) once.push_back(std::move(f));
    return once;
}
void Module::join(Addon addon) {
    if (addon.name.empty() || !contracts.emplace(addon.name, std::move(addon.needs)).second) throw std::runtime_error("an add-on needs a name of its own: " + addon.name);
    for (Rule& r : addon.rules) r.by = addon.name, rules.push_back(std::move(r));
    for (Column& c : addon.columns) columns.push_back(std::move(c));
    for (Better& b : addon.betters) {
        for (Rule& r : rules) if (r.name == b.property && r.kinds & b.kinds && r.by != addon.name)
            r.work = [was = r.work, b](Ask& a) { Value v = was(a); return a.wants(b.part.c_str()) && a.kind() & b.kinds ? b.work(a, v) : v; };
        bettered.emplace_back(addon.name, std::move(b));
    }
}

// ---- Ids
std::string Ids::child(const Module& module, const std::string& parent, const Growth& growth, int number) { return (parent == module.root ? "" : parent + ".") + growth.letter + std::to_string(number); }
const Growth* Ids::grown(const std::string& id, const std::string& parent) const {
    const Kinds of = kindOf(parent);
    if (of) for (const Growth& g : module->kind(of).growths) {
        const std::string begin = child(*module, parent, g, 0); // ends with one digit
        if (id.size() >= begin.size() && !id.compare(0, begin.size() - 1, begin, 0, begin.size() - 1) && id.find_first_not_of("0123456789", begin.size() - 1) == std::string::npos) return &g;
    }
    return nullptr;
}
std::string Ids::parentOf(const std::string& id, int deep) const {
    if (deep > 1000) throw std::runtime_error(id + " grows out of itself");
    if (const auto it = stated.find(id); it != stated.end()) return it->second.parent;
    const size_t dot = id.rfind('.');
    const std::string from = dot == std::string::npos ? module->root : id.substr(0, dot);
    return kindOf(from, deep + 1) && grown(id, from) ? from : "";
}
Kinds Ids::kindOf(const std::string& id, int deep) const {
    if (id == module->root) return module->kinds.at(0).bit;
    const std::string from = parentOf(id, deep + 1);
    const Kinds of = from.empty() ? 0 : kindOf(from, deep + 1);
    if (!of || module->kind(of).growths.empty()) return 0;
    if (const auto it = stated.find(id); it != stated.end() && it->second.kind) return it->second.kind;
    const Growth* g = grown(id, from);
    return (g ? *g : module->kind(of).growths[0]).kind;
}

// ---- The graph
Graph::Graph(const Module& module, uint64_t seed, std::vector<Statement> said, std::string kept) : module(module), seed(seed), statements(std::move(said)), kept(std::move(kept)), ids{&module} {
    for (const Kind& kind : module.kinds) for (const Rule& r : module.rules)
        if (r.kinds & kind.bit && !index[kind.bit].emplace(r.name, &r).second) throw std::runtime_error("Two rules for " + r.name);
    top = std::make_unique<Entry>();
    top->id = module.root, top->kind = module.kinds.at(0).bit, top->seed = keyed(seed, top->id), top->rules = &index[top->kind];
    for (const auto& s : statements) {
        if (s.id == top->id) top->stated = s.values, top->given = s.given, top->beside = s.beside, top->limits = s.limits, top->pinned = true;
        else ids.stated[s.id] = {s.parent, s.kind};
    }
}

const Value& Graph::get(Entry& entry, const std::string& name) {
    const auto row = entry.rules->find(name);
    if (row == entry.rules->end()) throw std::runtime_error("no " + module.kind(entry.kind).name + " has a property " + name);
    const Rule& rule = *row->second;
    Entry::Known& k = entry.known[name];
    if (k.state == 2) return k.value;
    if (k.state == 1) throw std::runtime_error("A circle: " + entry.id + "." + name + " needs itself");
    k.state = 1;
    if (const auto it = entry.stated.find(name); it != entry.stated.end()) {
        k.value = it->second, k.value.origin = Origin::Stated;
    } else if (const auto was = entry.given.find(name); was != entry.given.end()) {
        k.value = was->second, k.value.origin = Origin::Drawn;
    } else {
        Ask ask(*this, entry, k, name);
        Value v = rule.work(ask);
        if (const auto held = entry.limits.find(name); held != entry.limits.end() && k.dice >= 0 && v.is() && !v.isText) v = within(entry, k, rule, held->second), ask.remark = v.note;
        v.origin = k.dice >= 0 ? Origin::Drawn : Origin::Follows, v.number = settled(v.number), v.note = ask.remark;
        for (double& x : v.list) x = settled(x);
        k.value = std::move(v);
    }
    k.state = 2;
    return k.value;
}

// One draw from the part of the odds that lies within the limits. The formula is
// asked for many even steps of the dice, and the dice of this value then choose
// among the steps that fit. So it is the same odds, cut, and nothing is rolled twice.
Value Graph::within(Entry& entry, Entry::Known& known, const Rule& rule, const Limits& limits) {
    constexpr int steps = 4096;
    const auto at = [&](double dice) { Ask ask(*this, entry, known, rule.name); ask.forced = dice; Value v = rule.work(ask); v.note = ask.remark; return v; };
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

bool Graph::there(Entry& entry) { return !entry.parent || get(entry, module.there).is(); }

const std::vector<std::unique_ptr<Entry>>& Graph::children(Entry& entry) {
    if (entry.made) return entry.children;
    const Kind& kind = module.kind(entry.kind);
    std::vector<int> counts; // all of them before the first entry is made
    for (const Growth& g : kind.growths) counts.push_back(kept.empty() ? int(get(entry, g.count).number) : 0);
    const auto add = [&](const std::string& id, Kinds of) {
        auto e = std::make_unique<Entry>();
        e->id = id, e->kind = of, e->parent = &entry, e->seed = keyed(entry.seed, id), e->rules = &index[of];
        entry.children.push_back(std::move(e));
    };
    for (size_t g = 0; g < counts.size(); ++g) for (int k = 1; k <= counts[g]; ++k) add(Ids::child(module, entry.id, kind.growths[g], k), kind.growths[g].kind);
    for (const auto& s : statements) {
        if (s.parent != entry.id || kind.growths.empty()) continue;
        auto it = std::find_if(entry.children.begin(), entry.children.end(), [&](const auto& e) { return e->id == s.id; });
        if (it == entry.children.end()) add(s.id, ids.kindOf(s.id)), it = entry.children.end() - 1, (*it)->pinned = true;
        (*it)->stated = s.values, (*it)->given = s.given, (*it)->beside = s.beside, (*it)->limits = s.limits;
        for (const auto& being : module.placing) if (s.values.count(being) || s.limits.count(being)) (*it)->pinned = true;
    }
    entry.made = true;
    return entry.children;
}

std::vector<Entry*> Graph::entries(bool all, Entry* from) {
    std::vector<Entry*> out;
    const std::function<void(Entry&)> add = [&](Entry& e) {
        out.push_back(&e);
        if (!all && !there(e)) return; // it is listed for what was stated about it
        std::vector<Entry*> list;
        for (const auto& c : children(e)) if (all || there(*c) || !c->stated.empty()) list.push_back(c.get());
        std::sort(list.begin(), list.end(), [&](Entry* a, Entry* b) {
            const double x = get(*a, module.order).number, y = get(*b, module.order).number;
            return x != y ? x < y : a->id < b->id;
        });
        for (Entry* c : list) add(*c);
    };
    add(from ? *from : *top);
    return out;
}

std::vector<Entry*> Graph::seen(const std::string& at, bool all) {
    if (at.empty() || at == top->id) return entries(all);
    Entry* from = find(at);
    // Listed as in entries(): it is there or somebody stated it, and all above it is there.
    if (from && !all && !there(*from) && from->stated.empty()) from = nullptr;
    for (Entry* up = from; up && !all && (up = up->parent);) if (!there(*up)) from = nullptr;
    if (!from) throw std::runtime_error("there is no " + at);
    std::vector<Entry*> out = entries(all, from);
    out.insert(out.begin(), from->parent);
    return out;
}

Entry* Graph::find(const std::string& id) {
    if (id == top->id) return top.get();
    const std::string from = ids.parentOf(id);
    if (Entry* parent = from.empty() ? nullptr : find(from)) for (const auto& c : children(*parent)) if (c->id == id) return c.get();
    return nullptr;
}

std::vector<std::string> Graph::conflicts(const std::vector<Entry*>& in) {
    std::vector<std::string> out;
    for (Entry* e : in) {
        for (const auto& [name, limits] : e->limits) if (const Value& v = get(*e, name); v.is() && !v.isText && !limits.hold(v.number)) out.push_back(e->id + "." + name + " lies outside of its limits, since it " + (v.origin == Origin::Follows ? "follows from other values" : "was stated"));
        if (there(*e)) { if (module.check) module.check(*this, *e, out); }
        else if (const Value& v = get(*e, module.there); v.origin != Origin::Stated && !e->stated.empty()) out.push_back(e->id + " is not there (" + v.none + "), so what is stated about it shows nowhere");
    }
    return out;
}

// ---- What a formula asks
double Ask::dice() { return to.dice = forced >= 0 ? forced : double(keyed(entry.seed, name) >> 11) * 0x1p-53; }
Entry& Ask::parent() const {
    if (!entry.parent) throw std::runtime_error(entry.id + "." + name + " asks for a parent, and there is none");
    return *entry.parent;
}
const Value& Ask::value(Entry& of, const std::string& label, const char* property) {
    const Value& v = graph.get(of, property);
    if (std::find(to.asked.begin(), to.asked.end(), label + property) == to.asked.end()) to.asked.push_back(label + property);
    return v;
}
double Ask::number(Entry& of, const std::string& label, const char* property) {
    const Value& v = value(of, label, property);
    if (v.isText || !v.list.empty()) throw std::runtime_error(name + " wants a number from " + label + property);
    return v.is() ? v.number : 0;
}
std::vector<Entry*> Ask::ahead(const char* weight, const char* fits) {
    const auto before = [&](Entry& a, Entry& b) { // a comes before b
        if (a.pinned != b.pinned) return a.pinned;
        const double x = graph.get(a, weight).number, y = graph.get(b, weight).number;
        return x != y ? x > y : a.id < b.id;
    };
    value(entry, "", weight);
    std::vector<Entry*> list, out;
    for (const auto& e : graph.children(parent())) if (e.get() != &entry && e->kind == entry.kind && before(*e, entry)) list.push_back(e.get());
    std::sort(list.begin(), list.end(), [&](Entry* a, Entry* b) { return before(*a, *b); });
    for (Entry* e : list) {
        value(*e, e->id + ".", weight);
        if (value(*e, e->id + ".", fits).is()) out.push_back(e);
    }
    return out;
}
std::vector<Entry*> Ask::children() {
    std::vector<Entry*> out;
    for (const auto& e : graph.children(entry)) out.push_back(e.get());
    return out;
}
std::vector<Entry*> Ask::beside(Kinds of) {
    std::vector<Entry*> out;
    for (const auto& e : graph.children(parent())) if (e.get() != &entry && e->kind & of) out.push_back(e.get());
    return out;
}
const Value* Ask::given(const Entry& of, const char* property) {
    for (const auto* from : {&of.stated, &of.given}) if (const auto it = from->find(property); it != from->end() && it->second.is()) return &it->second;
    return nullptr;
}
int Ask::count(Kinds of) {
    int n = 0;
    for (const auto& e : graph.children(entry)) if (e->kind & of) n += value(*e, e->id + ".", graph.module.there.c_str()).is();
    return n;
}

} // namespace graph
