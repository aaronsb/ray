// A search over seeds: which entries hold all conditions, in how many graphs.
//
// A condition is a name with a sign and a value, "class=rock", "sea<.2", or a name
// alone, which means that there is some of it. What a word means is not known before
// all is looked through: a value that is just that, or if none is, those that contain it.
// A graph works out only what somebody asks for, so conditions that need much come last.
#include "graph.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <exception>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace graph {
namespace {

std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
std::string plain(double x) { char text[40]; return {text, std::to_chars(text, text + sizeof text, x).ptr}; }

// Whether a value needs a row that takes long, by what the formulas asked for in a few graphs.
bool heavy(const Module& module, const std::set<std::string>& parts, const Condition& c) {
    for (uint64_t seed = 1; seed <= 5; ++seed) {
        Graph g(module, seed);
        g.parts = parts;
        std::set<std::string> seen;
        const std::function<bool(Entry&, const std::string&)> asks = [&](Entry& e, const std::string& name) {
            const auto row = e.rules->find(name);
            if (row == e.rules->end() || !seen.insert(e.id + "." + name).second) return false;
            if (!row->second->part.empty()) return true;
            g.get(e, name);
            for (const std::string& a : std::vector<std::string>(e.known[name].asked)) {
                const size_t dot = a.rfind('.');
                Entry* of = dot == std::string::npos ? &e : g.find(a.substr(0, dot));
                if (of && asks(*of, dot == std::string::npos ? a : a.substr(dot + 1))) return true;
            }
            return false;
        };
        for (Entry* e : g.entries()) if (asks(c.root ? g.root() : *e, c.name)) return true;
    }
    return false;
}

// What one graph gives for one query.
struct Hit { std::string id, kind, values; std::vector<char> firm; }; // firm: for each condition with a word, whether it holds in the strict sense
struct Part { std::vector<Hit> hits; std::vector<char> equal; };      // equal: whether any value was just the word

enum class Holds { No, Loosely, Firmly };
Holds holds(const Module& module, const Condition& c, const Value& v, char& equal) {
    if (!v.is() || !v.list.empty() || v.whole) return Holds::No;
    const bool nothing = v.isText ? v.text.empty() || std::count(module.nothing.begin(), module.nothing.end(), v.text) : v.number == 0;
    if (c.sign.empty()) return nothing ? Holds::No : Holds::Firmly;
    if (!v.isText) {
        if (!c.isNumber) return Holds::No;
        const double x = v.number, y = c.number;
        return (c.sign == "<" ? x < y : c.sign == ">" ? x > y : c.sign == "<=" ? x <= y : c.sign == ">=" ? x >= y : (x == y) == (c.sign == "=")) ? Holds::Firmly : Holds::No;
    }
    if (c.sign != "=" && c.sign != "!=") return Holds::No;
    const std::string is = lower(v.text), word = lower(c.value);
    const bool same = is == word, inside = is.find(word) != std::string::npos;
    equal |= same;
    if (c.sign == "=") return same ? Holds::Firmly : inside ? Holds::Loosely : Holds::No;
    return same ? Holds::No : inside ? Holds::Loosely : Holds::Firmly;
}

} // namespace

Query queryOf(const Module& module, const std::string& text) {
    Query q;
    const size_t colon = text.find(':');
    std::string rest = colon == std::string::npos ? text : text.substr(colon + 1);
    if (colon != std::string::npos) q.name = text.substr(0, colon);
    std::istringstream words(rest);
    for (std::string word; words >> word;) {
        Condition c;
        const size_t sign = word.find_first_of("<>=!");
        c.name = word.substr(0, sign);
        if (sign != std::string::npos) {
            const size_t end = word.find_first_not_of("<>=!", sign);
            c.sign = word.substr(sign, end == std::string::npos ? end : end - sign), c.value = end == std::string::npos ? "" : word.substr(end);
            if ((c.sign != "<" && c.sign != ">" && c.sign != "<=" && c.sign != ">=" && c.sign != "=" && c.sign != "!=") || c.value.empty()) throw std::runtime_error(word + " is no condition. Write it as NAME=WORD, NAME<NUMBER or NAME");
            const std::string number = c.value[0] == '+' ? c.value.substr(1) : c.value;
            const auto got = std::from_chars(number.data(), number.data() + number.size(), c.number);
            c.isNumber = got.ec == std::errc() && got.ptr == number.data() + number.size();
            if ((c.sign[0] == '<' || c.sign[0] == '>') && !c.isNumber) throw std::runtime_error(c.name + c.sign + " needs a number");
        }
        if (c.name.compare(0, module.root.size() + 1, module.root + ".") == 0) c.root = true, c.name = c.name.substr(module.root.size() + 1);
        const bool known = c.name == "kind" || std::any_of(module.rules.begin(), module.rules.end(), [&](const Rule& r) { return r.name == c.name && (!c.root || r.kinds & module.kinds.at(0).bit); });
        if (!known) throw std::runtime_error("There is no property " + std::string(c.root ? module.root + "." : "") + c.name);
        q.conditions.push_back(std::move(c)), q.text += (q.text.empty() ? "" : " ") + word;
    }
    if (q.conditions.empty()) throw std::runtime_error(q.name.empty() ? "a search needs a condition" : q.name + " has no condition");
    return q;
}

std::string search(const Module& module, std::vector<Query> queries, const Read& in, uint64_t seeds, const std::set<std::string>& parts, size_t most) {
    const bool one = !in.statements.empty() || !in.kept.empty(); // a graph that somebody gives, and no others
    if (one) seeds = 1;
    for (Query& q : queries) {
        for (Condition& c : q.conditions) c.late = c.name != "kind" && heavy(module, parts, c);
        std::stable_partition(q.conditions.begin(), q.conditions.end(), [](const Condition& c) { return !c.late; });
    }
    std::vector<std::vector<Part>> all(seeds, std::vector<Part>(queries.size()));
    const auto look = [&](uint64_t k) {
        Graph g(module, one ? in.seed : k + 1, in.statements, in.kept);
        g.parts = parts;
        for (size_t n = 0; n < queries.size(); ++n) {
            const Query& q = queries[n];
            Part& part = all[k][n];
            part.equal.assign(q.conditions.size(), 0);
            for (Entry* e : g.entries()) {
                if (!g.there(*e)) continue;
                Hit hit{e->id, module.kind(e->kind).name, {}, {}};
                bool stays = true;
                for (size_t i = 0; i < q.conditions.size() && stays; ++i) {
                    const Condition& c = q.conditions[i];
                    Entry& of = c.root ? g.root() : *e;
                    if (c.name != "kind" && !of.rules->count(c.name)) { stays = false; break; }
                    const Holds so = holds(module, c, c.name == "kind" ? Value(module.kind(of.kind).name) : g.get(of, c.name), part.equal[i]);
                    stays = so != Holds::No, hit.firm.push_back(so == Holds::Firmly);
                }
                if (!stays) continue;
                std::set<std::string> told;
                const auto tell = [&](Entry& of, const std::string& name, const std::string& as) {
                    if (name == "kind" || !of.rules->count(name) || !told.insert(as).second) return;
                    const Value& v = g.get(of, name);
                    if (v.is() && v.list.empty() && !v.whole) hit.values += (hit.values.empty() ? "" : ",") + ("\"" + as + "\":") + (v.isText ? "\"" + v.text + "\"" : plain(v.number));
                };
                for (const std::string& name : module.tells) tell(*e, name, name);
                for (const Condition& c : q.conditions) tell(c.root ? g.root() : *e, c.name, (c.root ? module.root + "." : "") + c.name);
                part.hits.push_back(std::move(hit));
            }
        }
    };
    std::atomic<uint64_t> next{0};
    std::exception_ptr wrong;
    std::atomic<bool> stop{false};
    const auto work = [&] { try { for (uint64_t k; !stop && (k = next++) < seeds;) look(k); } catch (...) { if (!stop.exchange(true)) wrong = std::current_exception(); } };
    std::vector<std::thread> others;
    for (unsigned k = 1; k < std::min({4u, std::max(1u, std::thread::hardware_concurrency()), unsigned(std::min<uint64_t>(seeds, 4))}); ++k) others.emplace_back(work);
    work();
    for (std::thread& t : others) t.join();
    if (wrong) std::rethrow_exception(wrong);

    std::string out;
    for (size_t n = 0; n < queries.size(); ++n) {
        const Query& q = queries[n];
        std::vector<char> strict(q.conditions.size(), 0);
        for (size_t i = 0; i < q.conditions.size(); ++i) for (const auto& graph : all) {
            if (q.conditions[i].sign == "!=") strict[i] |= graph[n].equal[i];
            else for (const Hit& h : graph[n].hits) strict[i] |= h.firm[i];
        }
        size_t bodies = 0, graphs = 0;
        std::string rows;
        for (uint64_t k = 0; k < seeds; ++k) {
            size_t here = 0;
            for (const Hit& h : all[k][n].hits) {
                bool stays = true;
                // A word that some value is stands for that alone. "Not that word" is then met by all others, and else by none that contains it.
                for (size_t i = 0; i < strict.size(); ++i) stays = stays && (h.firm[i] || (q.conditions[i].sign == "!=" ? strict[i] : !strict[i]));
                if (!stays) continue;
                ++here;
                if (++bodies <= most) rows += "{\"found\":\"" + q.name + "\",\"seed\":" + std::to_string(one ? in.seed : k + 1) + ",\"id\":\"" + h.id + "\",\"kind\":\"" + h.kind + "\",\"values\":{" + h.values + "}}\n";
            }
            graphs += here > 0;
        }
        out += rows + "{\"query\":\"" + q.name + "\",\"conditions\":\"" + q.text + "\",\"looked\":" + std::to_string(seeds) + ",\"bodies\":" + std::to_string(bodies) + ",\"systems\":" + std::to_string(graphs) + "}\n";
    }
    return out;
}

} // namespace graph
