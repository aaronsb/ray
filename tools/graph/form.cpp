// How a graph is written and read. This is the one place that knows the form.
//
// One entry on a line, as JSON:
//   {"id":"a3","kind":"KIND","parent":"PARENT","NAME":{"value":1.2,"unit":"UNIT","origin":"drawn"},...}
// Read again, only what is stated counts, and the rest is worked out anew. A
// bare value, "NAME":2, is a stated one, and "NAME":"2 UNIT" brings its unit.
#include "graph.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>

namespace graph {
namespace {

std::string shortest(double x) {
    char text[40];
    return {text, std::to_chars(text, text + sizeof text, x).ptr};
}
std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 32) { char code[8]; std::snprintf(code, sizeof code, "\\u%04x", c); out += code; } else out += c;
    }
    return out + '"';
}

// What a person may write, in the unit of the table.
double toUnit(const Module& module, const std::string& property, const std::string& from, const std::string& to) {
    if (from == to) return 1;
    const Unit* any = nullptr;
    for (const Unit& u : module.units) if (u.from == from && u.to == to) { if (u.property == property) return u.times; if (u.property.empty()) any = &u; }
    if (any) return any->times;
    throw std::runtime_error("no way from " + from + " to " + (to.empty() ? "a number without unit" : to));
}

// ---- A small reader of JSON, for objects of values and of objects
struct Json {
    enum { Null, Number, Text, Object, Other } kind = Null;
    double number = 0;
    std::string text, raw; // raw: as it stood in the file
    std::vector<std::pair<std::string, Json>> members;
    const Json* find(const std::string& name) const { for (const auto& [k, v] : members) if (k == name) return &v; return nullptr; }
};
class Reader {
  public:
    explicit Reader(const std::string& s) : at(s.data()), end(s.data() + s.size()) {}
    Json whole() { Json v = value(0); space(); if (at != end) wrong("more after the end"); return v; }
  private:
    const char *at, *end;
    [[noreturn]] void wrong(const std::string& what) { throw std::runtime_error(what + (at < end ? " before " + std::string(at, std::min(end, at + 20)) : "")); }
    void space() { while (at < end && (*at == ' ' || *at == '\t' || *at == '\r')) ++at; }
    bool take(char c) { space(); if (at < end && *at == c) return ++at, true; return false; }
    std::string word() {
        if (!take('"')) wrong("a name in quotes is missing");
        std::string out;
        for (; at < end && *at != '"'; ++at) {
            if (*at != '\\') { out += *at; continue; }
            if (++at == end) break;
            if (*at == 'n') out += '\n'; else if (*at == 't') out += '\t';
            else if (*at == 'u') {
                const auto four = [&] { unsigned code = 0; if (end - at < 5 || std::from_chars(at + 1, at + 5, code, 16).ptr != at + 5) wrong("four digits are missing after \\u"); return at += 4, code; };
                unsigned code = four();
                if (code >= 0xD800 && code < 0xDC00) { // the first half of a letter that takes two
                    if (end - at < 3 || at[1] != '\\' || at[2] != 'u') wrong("the second half of a letter is missing");
                    at += 2;
                    const unsigned low = four();
                    if (low < 0xDC00 || low > 0xDFFF) wrong("the second half of a letter is missing");
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                } else if (code >= 0xDC00 && code < 0xE000) wrong("the first half of a letter is missing");
                if (code < 0x80) out += char(code);
                else if (code < 0x800) out += char(0xC0 | code >> 6), out += char(0x80 | (code & 63));
                else if (code < 0x10000) out += char(0xE0 | code >> 12), out += char(0x80 | (code >> 6 & 63)), out += char(0x80 | (code & 63));
                else out += char(0xF0 | code >> 18), out += char(0x80 | (code >> 12 & 63)), out += char(0x80 | (code >> 6 & 63)), out += char(0x80 | (code & 63));
            }
            else out += *at;
        }
        if (at == end) wrong("a quote does not end");
        ++at;
        return out;
    }
    Json value(int deep) {
        if (deep > 8) wrong("too deep");
        Json v;
        space();
        if (at == end) wrong("a value is missing");
        if (*at == '"') return v.kind = Json::Text, v.text = word(), v;
        if (take('[')) { // nothing here has a list, but titles and sources may
            v.kind = Json::Other;
            if (take(']')) return v;
            do value(deep + 1); while (take(','));
            if (!take(']')) wrong("a ] is missing");
            return v;
        }
        if (take('{')) {
            v.kind = Json::Object;
            if (take('}')) return v;
            do { std::string name = word(); if (!take(':')) wrong("a colon is missing"); if (v.find(name)) wrong(name + " stands twice"); space(); const char* begin = at; Json x = value(deep + 1); x.raw.assign(begin, at); v.members.emplace_back(name, std::move(x)); } while (take(','));
            if (!take('}')) wrong("a } is missing");
            return v;
        }
        for (const char* w : {"null", "true", "false"})
            if (const std::string s = w; size_t(end - at) >= s.size() && std::equal(s.begin(), s.end(), at)) return at += s.size(), v.kind = s == "null" ? Json::Null : Json::Other, v;
        const auto got = std::from_chars(at, end, v.number);
        if (got.ec != std::errc()) wrong("this is no value");
        return at = got.ptr, v.kind = Json::Number, v;
    }
};

// A stated value that can be, or a reason why it cannot.
Value possible(const Module& module, const Rule& rule, Value v) {
    if (!v.is()) return v;
    if (v.isText) {
        if (!rule.unit.empty()) throw std::runtime_error(rule.name + " wants a number, in " + rule.unit + ", and not " + v.text);
        return v;
    }
    const auto it = module.ranges.find(rule.name);
    const Range r = it == module.ranges.end() ? Range{} : it->second;
    if (std::isfinite(v.number) && (r.open ? v.number > r.least && v.number < r.most : v.number >= r.least && v.number <= r.most)) return v;
    const std::string low = r.open ? "more than " : "at least ", high = r.open ? "less than " : "at most ", unit = rule.unit.empty() ? "" : " " + rule.unit;
    throw std::runtime_error(rule.name + " cannot be " + shortest(v.number) + unit + (!std::isfinite(v.number) ? "" : ": it has to be " + (std::isfinite(r.least) ? low + shortest(r.least) : "") +
                             (std::isfinite(r.least) && std::isfinite(r.most) ? " and " : "") + (std::isfinite(r.most) ? high + shortest(r.most) : "")));
}
Value valueOf(const Module& module, const Rule& rule, const std::string& written) { // "2 jupiter", ".5", "lost"
    double x = 0;
    const char *a = written.data(), *b = a + written.size();
    if (a < b && *a == '+') ++a;
    const auto got = std::from_chars(a, b, x);
    if (written == "none") return Value::nothing("stated");
    if (got.ec != std::errc()) return written;
    std::string unit(got.ptr, b);
    unit.erase(0, unit.find_first_not_of(' '));
    return unit.empty() ? x : x * toUnit(module, rule.name, unit, rule.unit);
}

} // namespace

// A value that is there: a number, a word or a list.
static std::string written(const Value& v, bool quotes) {
    if (v.isText) return quotes ? quoted(v.text) : v.text;
    if (v.list.empty()) return shortest(v.number);
    std::string out;
    for (const double x : v.list) out += (out.empty() ? "[" : ",") + (std::isfinite(x) ? shortest(x) : "null");
    return out + "]";
}

// All entries, or one with its parent and all below it.
static std::vector<Entry*> seenFrom(Graph& graph, const std::string& at, bool all) {
    std::vector<Entry*> list = graph.entries(all), out;
    if (at.empty() || at == graph.root().id) return list;
    const auto it = std::find_if(list.begin(), list.end(), [&](Entry* e) { return e->id == at; });
    if (it == list.end()) throw std::runtime_error("there is no " + at);
    out.push_back((*it)->parent);
    for (Entry* e : list) for (Entry* up = e; up; up = up->parent) if (up == *it) { out.push_back(e); break; }
    return out;
}

std::string asLines(Graph& graph, bool all, const std::string& at) {
    std::string out;
    for (Entry* e : seenFrom(graph, at, all)) {
        out += "{\"id\":" + quoted(e->id) + ",\"kind\":" + quoted(graph.module.kind(e->kind).name);
        if (e->parent) out += ",\"parent\":" + quoted(e->parent->id); else out += ",\"seed\":" + std::to_string(graph.seed);
        // Of an entry that is not there, only what was stated: enough to read it again.
        const bool gone = !all && !graph.there(*e);
        for (const Rule& r : graph.module.rules) {
            if (gone && r.name != graph.module.there && !e->stated.count(r.name) && !e->limits.count(r.name)) continue;
            if (!(r.kinds & e->kind) || (r.shown && !e->limits.count(r.name) && !r.shown(graph, *e))) continue;
            if (!r.part.empty() && !graph.parts.count(r.part) && !e->stated.count(r.name) && !e->given.count(r.name) && !e->limits.count(r.name)) continue;
            const Value& v = graph.get(*e, r.name);
            out += "," + quoted(r.name) + ":{";
            if (!v.is()) out += "\"value\":null,\"none\":" + quoted(v.none);
            else out += "\"value\":" + written(v, true);
            if (!r.unit.empty()) out += ",\"unit\":" + quoted(r.unit);
            if (!v.note.empty()) out += ",\"note\":" + quoted(v.note);
            out += std::string(",\"origin\":\"") + nameOf(v.origin) + '"' + v.beside;
            if (const auto held = e->limits.find(r.name); held != e->limits.end()) {
                if (std::isfinite(held->second.least)) out += ",\"least\":" + shortest(held->second.least);
                if (std::isfinite(held->second.most)) out += ",\"most\":" + shortest(held->second.most);
                out += held->second.beside;
            }
            out += "}";
        }
        out += e->beside + "}\n";
    }
    return out;
}

Read fromLines(const Module& module, const std::string& text) {
    Read out;
    struct Line { int number; std::string text; Json json; };
    std::vector<Line> lines;
    Ids ids{&module};
    const auto wrong = [](int line, const std::string& property, const std::exception& e) { return std::runtime_error("line " + std::to_string(line) + (property.empty() ? "" : ", " + property) + ": " + e.what()); };
    size_t from = 0;
    for (int line = 1; from < text.size(); ++line) {
        const size_t to = std::min(text.find('\n', from), text.size());
        const std::string one = text.substr(from, to - from);
        from = to + 1;
        if (one.find_first_not_of(" \t\r") == std::string::npos) continue;
        try { lines.push_back({line, one, Reader(one).whole()}); } catch (const std::exception& e) { throw wrong(line, "", e); }
        const Json *id = lines.back().json.find("id"), *parent = lines.back().json.find("parent"), *kind = lines.back().json.find("kind");
        if (id && id->text != module.root) {
            Kinds of = 0; // an unknown word is an error below, where its line is known
            for (const Kind& k : module.kinds) if (kind && k.name == kind->text) of = k.bit;
            ids.stated.emplace(id->text, Ids::Said{parent ? parent->text : module.root, of});
        }
    }
    std::set<std::string> seen;
    for (const auto& [line, one, j] : lines) {
        std::string property;
        try {
            const Json *id = j.find("id"), *kind = j.find("kind");
            if (!id && (j.find("title") || j.find("sources") || j.find("kept"))) { // about the file and no entry
                out.about += one + "\n";
                if (const Json* when = j.find("kept")) {
                    if (when->kind != Json::Text || when->text.empty()) throw std::runtime_error("kept needs a date, as in \"kept\":\"2026-12-25\"");
                    if (!seen.empty()) throw std::runtime_error("kept has to stand before the first line with an id");
                    const Json* by = j.find("generator");
                    out.kept = when->text + (by && by->kind == Json::Number ? ", by version " + shortest(by->number) : "");
                }
                continue;
            }
            if (!id || id->kind != Json::Text || id->text.empty()) throw std::runtime_error("an id is missing");
            Statement s{id->text, id->text == module.root ? "" : ids.stated.at(id->text).parent, {}, {}, {}, {}};
            const Kinds is = s.kind = ids.kindOf(s.id);
            if (!is) throw std::runtime_error(s.id + " belongs to " + s.parent + ", and " + (ids.kindOf(s.parent) ? "nothing grows out of that" : "nobody knows that"));
            std::vector<Kinds> may; // what it can be there
            if (s.parent.empty()) may = {is};
            else if (const Growth* g = ids.grown(s.id, s.parent)) may = {g->kind};
            else for (const Growth& g : module.kind(ids.kindOf(s.parent)).growths) may.push_back(g.kind);
            if (kind && std::none_of(may.begin(), may.end(), [&](Kinds k) { return module.kind(k).name == kind->text; })) {
                std::string names;
                for (const Kinds k : may) names += (names.empty() ? "" : " or a ") + module.kind(k).name;
                throw std::runtime_error(s.id + (s.parent.empty() ? "" : " belongs to " + s.parent + ", so it") + " is a " + names + " and no " + kind->text);
            }
            if (!seen.insert(s.id).second) throw std::runtime_error(s.id + " stands twice");
            for (const auto& [name, v] : j.members) {
                property = name;
                if (name == "id" || name == "parent" || name == "kind") continue;
                if (name == "seed" && s.parent.empty()) { if (v.kind != Json::Number || v.number < 0 || v.number > 9e15 || v.number != std::floor(v.number)) throw std::runtime_error("a seed is a whole number"); out.seed = uint64_t(v.number); continue; }
                const Rule* rule = module.rule(is, name);
                if (const Json* from = v.find("origin"); !rule && from && from->text == "follows") continue; // a later version may not have it
                if (!rule) { out.remarks.push_back("line " + std::to_string(line) + ": " + s.id + "." + name + " is not known and only passed on"), s.beside += "," + quoted(name) + ":" + v.raw; continue; }
                const Json* origin = v.find("origin");
                // Limits count in any file, beside null or beside a value that was drawn within them.
                if (const Json *least = v.find("least"), *most = v.find("most"); (least || most) && !(origin && origin->text == "stated" && v.find("value") && v.find("value")->kind != Json::Null)) {
                    Limits held;
                    const Json* unit = v.find("unit");
                    const double times = unit ? toUnit(module, name, unit->text, rule->unit) : 1;
                    for (const auto& [x, to] : {std::pair{least, &held.least}, {most, &held.most}}) if (x && x->kind != Json::Null) { if (x->kind != Json::Number) throw std::runtime_error("a limit is a number"); *to = x->number * times; }
                    if (held.least > held.most) throw std::runtime_error("least is more than most");
                    for (const auto& [key, x] : v.members) if (key != "value" && key != "unit" && key != "origin" && key != "none" && key != "note" && key != "least" && key != "most") held.beside += "," + quoted(key) + ":" + x.raw;
                    if (std::isfinite(held.least) || std::isfinite(held.most)) s.limits[name] = held;
                }
                const bool drawn = origin && origin->text == "drawn" && !out.kept.empty();
                if (origin && origin->text != "stated" && !drawn) continue; // worked out again
                auto& values = drawn ? s.given : s.values;
                const Json &x = v.kind == Json::Object ? (v.find("value") ? *v.find("value") : throw std::runtime_error("no value")) : v, *unit = v.find("unit"), *none = v.find("none");
                if (x.kind == Json::Null) { if (none) values[name] = Value::nothing(none->text); } // null alone: not stated
                else if (x.kind == Json::Text) values[name] = valueOf(module, *rule, x.text);
                else if (x.kind == Json::Number) values[name] = x.number * (unit ? toUnit(module, name, unit->text, rule->unit) : 1);
                else throw std::runtime_error("this is no value");
                if (const auto it = values.find(name); it != values.end() && !drawn) it->second = possible(module, *rule, std::move(it->second));
                if (const auto it = values.find(name); it != values.end() && !drawn) for (const auto& [key, x] : v.members)
                    if (key != "value" && key != "unit" && key != "origin" && key != "none" && key != "note") it->second.beside += "," + quoted(key) + ":" + x.raw;
                if (const Json* note = drawn ? v.find("note") : nullptr) values[name].note = note->text;
            }
            property.clear();
            // A line of the generator with nothing stated is what the seed gives anyway.
            const bool own = s.parent.empty() || ids.grown(s.id, s.parent);
            if (!s.values.empty() || !s.limits.empty() || !out.kept.empty() || !own) out.statements.push_back(std::move(s));
        } catch (const std::exception& e) {
            throw wrong(line, property, e);
        }
    }
    return out;
}

std::string keeping(const Module& module, const std::string& date) { return "{\"kept\":" + quoted(date) + ",\"generator\":" + std::to_string(module.version) + "}\n"; }

void state(const Module& module, Read& to, const std::string& said) {
    const size_t is = said.find('='), dot = said.rfind('.', is);
    if (is == std::string::npos || dot == std::string::npos) throw std::runtime_error(said + ": write it as " + module.example);
    const std::string id = said.substr(0, dot), name = said.substr(dot + 1, is - dot - 1), value = said.substr(is + 1);
    Ids ids{&module};
    for (const auto& s : to.statements) if (s.id != module.root) ids.stated[s.id] = {s.parent, s.kind};
    auto it = std::find_if(to.statements.begin(), to.statements.end(), [&](const Statement& s) { return s.id == id; });
    if (it == to.statements.end()) {
        if (!to.kept.empty()) throw std::runtime_error(said + ": the kept file has no " + id);
        std::string parent = id == module.root ? "" : ids.parentOf(id);
        if (id != module.root && parent.empty()) { // a name of one's own grows out of the root
            if (id.find('.') != std::string::npos) throw std::runtime_error(said + ": nobody knows " + id.substr(0, id.rfind('.')) + " yet, so state that first");
            parent = module.root;
        }
        if (id != module.root) ids.stated[id] = {parent};
        to.statements.push_back({id, parent, {}, {}, {}, {}}), it = to.statements.end() - 1;
    }
    const Rule* rule = module.rule(ids.kindOf(id), name);
    if (!rule) throw std::runtime_error(said + ": there is no property " + name);
    it->values[name] = possible(module, *rule, valueOf(module, *rule, value));
}

// ---- For people
std::string three(double x) {
    if (x == std::floor(x) && std::abs(x) < 1000) return shortest(x);
    char text[40];
    const double a = std::abs(x);
    if (a >= 1e6 || a < 1e-3) std::snprintf(text, sizeof text, "%.1e", x);
    else std::snprintf(text, sizeof text, "%.*f", std::max(0, 2 - int(std::floor(std::log10(a * (1 + 1e-9))))), x);
    return text;
}
std::string cell(Graph& graph, Entry& entry, const char* property, double times) {
    if (!entry.rules->count(property)) return "";
    const Value& v = graph.get(entry, property);
    return !v.is() ? "none" : (v.isText ? v.text : three(v.number * times)) + (v.origin == Origin::Stated ? "!" : "");
}

std::string asTable(Graph& graph, bool byRank, const std::string& at) {
    const std::string& rank = graph.module.rank;
    std::vector<Column> columns;
    for (const Column& c : graph.module.columns) if (c.part.empty() || graph.parts.count(c.part)) columns.push_back(c);
    std::vector<Entry*> list;
    for (Entry* e : seenFrom(graph, at, false)) if (graph.there(*e)) list.push_back(e);
    const auto ranked = [&](Entry* e) { return e->rules->count(rank) ? graph.get(*e, rank).number : -HUGE_VAL; };
    if (byRank) std::stable_sort(list.begin(), list.end(), [&](Entry* a, Entry* b) { return ranked(a) > ranked(b); });
    std::vector<std::vector<std::string>> rows(2);
    for (const Column& c : columns) rows[0].push_back(c.head), rows[1].push_back(c.unit);
    for (Entry* e : list) {
        rows.emplace_back();
        for (const Column& c : columns) rows.back().push_back(c.cell(graph, *e));
    }
    std::vector<size_t> wide(columns.size());
    for (const auto& r : rows) for (size_t k = 0; k < r.size(); ++k) wide[k] = std::max(wide[k], r[k].size());
    std::string out = "seed " + std::to_string(graph.seed) + ": " + graph.module.title(graph) + "\n\n";
    for (const auto& r : rows) {
        std::string l;
        for (size_t k = 0; k < r.size(); ++k) { const std::string pad(wide[k] - r[k].size(), ' '); l += (k ? "  " : "") + (columns[k].left ? r[k] + pad : pad + r[k]); }
        l.erase(l.find_last_not_of(' ') + 1);
        out += l + "\n";
    }
    return out;
}

std::string why(Graph& graph, const std::string& id, const std::string& property) {
    Entry* e = graph.find(id);
    if (!e) throw std::runtime_error("there is no " + id);
    const Value& v = graph.get(*e, property);
    const Rule* rule = graph.module.rule(e->kind, property);
    std::string out = id + "." + property + " = " + (!v.is() ? "none, " + v.none : written(v, false) + (v.isText || rule->unit.empty() ? "" : " " + rule->unit)) + "  (" + nameOf(v.origin) + ")\n";
    if (v.origin == Origin::Stated) return out + "  somebody stated it\n";
    if (e->given.count(property)) return out + "  drawn once and kept: " + graph.kept + "\n  " + rule->from + "\n";
    out += "  " + rule->from + "\n";
    if (!v.note.empty()) out += "  note: " + v.note + "\n";
    const auto& known = e->known.at(property);
    if (known.dice >= 0) out += "  dice " + three(known.dice) + "\n";
    if (!known.said.empty()) out += "  " + known.said + "\n";
    for (const auto& a : known.asked) {
        const size_t dot = a.rfind('.');
        Entry* of = dot == std::string::npos ? e : graph.find(a.substr(0, dot));
        const Value& x = graph.get(*of, a.substr(dot == std::string::npos ? 0 : dot + 1));
        out += "  asked " + a + " = " + (!x.is() ? "none, " + x.none : written(x, false)) + "\n";
    }
    return out;
}

} // namespace graph
