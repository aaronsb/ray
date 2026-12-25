// How a system is written and read. This is the one place that knows the form.
//
// One body on a line, as JSON:
//   {"id":"p3","kind":"planet","parent":"star","mass":{"value":1.2,"unit":"earth","origin":"drawn"},...}
// Read again, only what is stated counts, and the rest is worked out anew. A
// bare value, "mass":2, is a stated one, and "mass":"2 jupiter" brings its unit.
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
double unitOf(const std::string& from, const std::string& to) {
    static const std::map<std::string, std::map<std::string, double>> known{
        {"earth", {{"sun", 332946}, {"jupiter", 317.8}, {"moon", .0123}, {"kg", 1 / 5.9722e24}}}, {"au", {{"km", 1 / 1.495978707e8}}},
        {"day", {{"hour", 1 / 24.}, {"year", 365.25}}}, {"hour", {{"day", 24}, {"minute", 1 / 60.}}}, {"Gyr", {{"Myr", 1e-3}}}};
    if (from == to) return 1;
    const auto row = known.find(to);
    if (row != known.end()) if (const auto it = row->second.find(from); it != row->second.end()) return it->second;
    throw std::runtime_error("no way from " + from + " to " + (to.empty() ? "a number without unit" : to));
}
double toUnit(const std::string& property, const std::string& from, const std::string& to) {
    if (property == "radius" && from == "km") return 1 / 6371.;
    if (property == "radius" && from == "sun") return 109.076;
    if (property == "radius" && from == "jupiter") return 10.97;
    return unitOf(from, to);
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

const Rule* ruleOf(Kind kind, const std::string& name) {
    static const auto table = rules();
    for (const auto& r : table) if (r.bodies & kind && r.name == name) return &r;
    return nullptr;
}
Value valueOf(const Rule& rule, const std::string& written) { // "2 jupiter", ".5", "lost"
    double x = 0;
    const char *a = written.data(), *b = a + written.size();
    if (a < b && *a == '+') ++a;
    const auto got = std::from_chars(a, b, x);
    if (written == "none") return Value::nothing("stated");
    if (got.ec != std::errc()) return written;
    std::string unit(got.ptr, b);
    unit.erase(0, unit.find_first_not_of(' '));
    return unit.empty() ? x : x * toUnit(rule.name, unit, rule.unit);
}

} // namespace

// All bodies, or one with what it goes around and all below it.
static std::vector<Body*> seenFrom(System& system, const std::string& at, bool all) {
    std::vector<Body*> list = system.bodies(all), out;
    if (at.empty() || at == "star") return list;
    const auto it = std::find_if(list.begin(), list.end(), [&](Body* b) { return b->id == at; });
    if (it == list.end()) throw std::runtime_error("there is no body " + at);
    out.push_back((*it)->parent);
    for (Body* b : list) if (b == *it || b->parent == *it) out.push_back(b);
    return out;
}

std::string asLines(System& system, bool all, const std::string& at) {
    std::string out;
    for (Body* b : seenFrom(system, at, all)) {
        out += "{\"id\":" + quoted(b->id) + ",\"kind\":\"" + nameOf(b->kind) + '"';
        if (b->parent) out += ",\"parent\":" + quoted(b->parent->id); else out += ",\"seed\":" + std::to_string(system.seed);
        // Of a body that is not there, only what was stated: enough to read it again.
        const bool gone = !all && b->parent && !system.get(*b, "room").is();
        for (const Rule& r : system.table()) {
            if (gone && r.name != "room" && !b->stated.count(r.name) && !b->limits.count(r.name)) continue;
            if (!(r.bodies & b->kind) || (r.shown && !b->limits.count(r.name) && !r.shown(system, *b))) continue;
            const Value& v = system.get(*b, r.name);
            out += "," + quoted(r.name) + ":{";
            if (!v.is()) out += "\"value\":null,\"none\":" + quoted(v.none);
            else out += "\"value\":" + (v.isText ? quoted(v.text) : shortest(v.number));
            if (!r.unit.empty()) out += ",\"unit\":" + quoted(r.unit);
            if (!v.note.empty()) out += ",\"note\":" + quoted(v.note);
            out += std::string(",\"origin\":\"") + nameOf(v.origin) + '"' + v.beside;
            if (const auto held = b->limits.find(r.name); held != b->limits.end()) {
                if (std::isfinite(held->second.least)) out += ",\"least\":" + shortest(held->second.least);
                if (std::isfinite(held->second.most)) out += ",\"most\":" + shortest(held->second.most);
                out += held->second.beside;
            }
            out += "}";
        }
        out += b->beside + "}\n";
    }
    return out;
}

Read fromLines(const std::string& text) {
    Read out;
    size_t from = 0;
    std::set<std::string> seen;
    for (int line = 1; from < text.size(); ++line) {
        const size_t to = std::min(text.find('\n', from), text.size());
        const std::string one = text.substr(from, to - from);
        from = to + 1;
        if (one.find_first_not_of(" \t\r") == std::string::npos) continue;
        std::string property;
        try {
            const Json j = Reader(one).whole();
            const Json *id = j.find("id"), *parent = j.find("parent"), *kind = j.find("kind");
            if (!id && (j.find("title") || j.find("sources") || j.find("kept"))) { // about the file and no body
                out.about += one + "\n";
                if (const Json* when = j.find("kept")) {
                    if (when->kind != Json::Text || when->text.empty()) throw std::runtime_error("kept needs a date, as in \"kept\":\"2026-12-25\"");
                    if (!seen.empty()) throw std::runtime_error("kept has to stand before the first body");
                    const Json* by = j.find("generator");
                    out.kept = when->text + (by && by->kind == Json::Number ? ", by version " + shortest(by->number) : "");
                }
                continue;
            }
            if (!id || id->kind != Json::Text || id->text.empty()) throw std::runtime_error("a body needs an id");
            Statement s{id->text, parent ? parent->text : id->text == "star" ? "" : "star", {}, {}, {}, {}};
            const Kind is = s.id == "star" ? Star : s.parent == "star" ? Planet : Moon;
            if (kind && kind->text != nameOf(is)) throw std::runtime_error(s.id + " goes around " + s.parent + ", so it is a " + nameOf(is) + " and no " + kind->text);
            if (!seen.insert(s.id).second) throw std::runtime_error(s.id + " stands twice");
            for (const auto& [name, v] : j.members) {
                property = name;
                if (name == "id" || name == "parent" || name == "kind") continue;
                if (name == "seed" && is == Star) { if (v.kind != Json::Number || v.number < 0 || v.number > 9e15 || v.number != std::floor(v.number)) throw std::runtime_error("a seed is a whole number"); out.seed = uint64_t(v.number); continue; }
                const Rule* rule = ruleOf(is, name);
                if (const Json* from = v.find("origin"); !rule && from && from->text == "follows") continue; // a later version may not have it
                if (!rule) { out.remarks.push_back("line " + std::to_string(line) + ": " + s.id + "." + name + " is not known and only passed on"), s.beside += "," + quoted(name) + ":" + v.raw; continue; }
                const Json* origin = v.find("origin");
                // Limits count in any file, beside null or beside a value that was drawn within them.
                if (const Json *least = v.find("least"), *most = v.find("most"); (least || most) && !(origin && origin->text == "stated" && v.find("value") && v.find("value")->kind != Json::Null)) {
                    Limits held;
                    const Json* unit = v.find("unit");
                    const double times = unit ? toUnit(name, unit->text, rule->unit) : 1;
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
                else if (x.kind == Json::Text) values[name] = valueOf(*rule, x.text);
                else if (x.kind == Json::Number) values[name] = x.number * (unit ? toUnit(name, unit->text, rule->unit) : 1);
                else throw std::runtime_error("this is no value");
                if (const auto it = values.find(name); it != values.end() && !drawn) for (const auto& [key, x] : v.members)
                    if (key != "value" && key != "unit" && key != "origin" && key != "none" && key != "note") it->second.beside += "," + quoted(key) + ":" + x.raw;
                if (const Json* note = drawn ? v.find("note") : nullptr) values[name].note = note->text;
            }
            property.clear();
            // A line of the generator with nothing stated is what the seed gives anyway.
            const bool own = s.id.size() > 1 && s.id[0] == 'p' && s.id.find_first_not_of("0123456789.m", 1) == std::string::npos;
            if (!s.values.empty() || !s.limits.empty() || !out.kept.empty() || !(own || is == Star)) out.statements.push_back(std::move(s));
        } catch (const std::exception& e) {
            throw std::runtime_error("line " + std::to_string(line) + (property.empty() ? "" : ", " + property) + ": " + e.what());
        }
    }
    return out;
}

std::string keeping(const std::string& date) { return "{\"kept\":" + quoted(date) + ",\"generator\":" + std::to_string(version) + "}\n"; }

void state(Read& to, const std::string& said) {
    const size_t is = said.find('='), dot = said.rfind('.', is);
    if (is == std::string::npos || dot == std::string::npos) throw std::runtime_error(said + ": write it as p3.mass=2");
    const std::string id = said.substr(0, dot), name = said.substr(dot + 1, is - dot - 1), value = said.substr(is + 1);
    auto it = std::find_if(to.statements.begin(), to.statements.end(), [&](const Statement& s) { return s.id == id; });
    if (it == to.statements.end()) {
        if (!to.kept.empty()) throw std::runtime_error(said + ": the kept file has no body " + id);
        const size_t m = id.rfind(".m");
        to.statements.push_back({id, id == "star" ? "" : m == std::string::npos ? "star" : id.substr(0, m), {}, {}, {}, {}}), it = to.statements.end() - 1;
    }
    const Rule* rule = ruleOf(id == "star" ? Star : it->parent == "star" ? Planet : Moon, name);
    if (!rule) throw std::runtime_error(said + ": there is no property " + name);
    it->values[name] = valueOf(*rule, value);
}

// ---- For people
namespace {
std::string three(double x) { // three digits that count
    if (x == std::floor(x) && std::abs(x) < 1000) return shortest(x);
    char text[40];
    const double a = std::abs(x);
    if (a >= 1e6 || a < 1e-3) std::snprintf(text, sizeof text, "%.1e", x);
    else std::snprintf(text, sizeof text, "%.*f", std::max(0, 2 - int(std::floor(std::log10(a * (1 + 1e-9))))), x);
    return text;
}
} // namespace

std::string asTable(System& system, bool byWell, const std::string& at) {
    std::vector<Body*> list;
    for (Body* b : seenFrom(system, at, false)) if (b->kind == Star || system.get(*b, "room").is()) list.push_back(b);
    if (byWell) std::stable_sort(list.begin(), list.end(), [&](Body* a, Body* b) { return system.get(*a, "escape").number > system.get(*b, "escape").number; });
    std::vector<std::vector<std::string>> rows{{"body", "class", "mass", "radius", "gravity", "escape", "orbit", "period", "day", "tilt", "light", "balance", "air", "bar", "water", "moons"},
                                               {"", "", "Earths", "km", "m/s2", "km/s", "au, km", "days", "hours", "deg", "Earth=1", "K", "", "", "", ""}};
    for (Body* b : list) {
        const auto number = [&](const char* name, double times = 1) { const Value& v = system.get(*b, name); return v.is() ? three(v.number * times) + (v.origin == Origin::Stated ? "!" : "") : std::string("none"); };
        const auto text = [&](const char* name) { return system.get(*b, name).text; };
        std::vector<std::string> r{b->id, text("class"), number("mass"), three(system.get(*b, "radius").number * 6371) + (system.get(*b, "radius").origin == Origin::Stated ? "!" : ""), number("gravity"), number("escape")};
        if (b->kind == Star) r.insert(r.end(), {"", "", "", "", "", number("temperature"), "", "", "", ""});
        else r.insert(r.end(), {number("orbit", b->kind == Moon ? 1.495978707e8 : 1) + (b->kind == Moon ? " km" : " au"), number("period"), number("day"), number("tilt"), number("light"), number("balance"), text("air"), system.get(*b, "pressure").is() ? number("pressure") : "", text("water"), b->kind == Planet ? number("moons") : ""});
        rows.push_back(std::move(r));
    }
    std::vector<size_t> wide(rows[0].size());
    for (const auto& r : rows) for (size_t k = 0; k < r.size(); ++k) wide[k] = std::max(wide[k], r[k].size());
    Body& star = system.star();
    const auto s = [&](const char* name) { return three(system.get(star, name).number); };
    std::string out = "seed " + std::to_string(system.seed) + ": a star of class " + system.get(star, "class").text + " with " + three(system.get(star, "mass").number / 332946) + " suns, " + s("age") + " of " + s("life") + " billion years old, " +
                      s("planets") + " planets from " + s("candidates") + " candidates, frost line at " + s("frost-line") + " au, solids for " + s("solids") + " Earths\n\n";
    for (const auto& r : rows) {
        std::string l;
        for (size_t k = 0; k < r.size(); ++k) { const std::string pad(wide[k] - r[k].size(), ' '); l += (k ? "  " : "") + (k < 2 || k == 12 || k == 14 ? r[k] + pad : pad + r[k]); }
        l.erase(l.find_last_not_of(' ') + 1);
        out += l + "\n";
    }
    return out;
}

std::string why(System& system, const std::string& id, const std::string& property) {
    Body* b = system.find(id);
    if (!b) throw std::runtime_error("there is no body " + id);
    const Value& v = system.get(*b, property);
    const Rule* rule = nullptr;
    for (const auto& r : system.table()) if (r.bodies & b->kind && r.name == property) rule = &r;
    std::string out = id + "." + property + " = " + (!v.is() ? "none, " + v.none : v.isText ? v.text : shortest(v.number) + (rule->unit.empty() ? "" : " " + rule->unit)) + "  (" + nameOf(v.origin) + ")\n";
    if (v.origin == Origin::Stated) return out + "  somebody stated it\n";
    if (b->given.count(property)) return out + "  drawn once and kept: " + system.kept + "\n  " + rule->from + "\n";
    out += "  " + rule->from + "\n";
    if (!v.note.empty()) out += "  note: " + v.note + "\n";
    const auto& known = b->known.at(property);
    if (known.dice >= 0) out += "  dice " + three(known.dice) + "\n";
    if (!known.said.empty()) out += "  " + known.said + "\n";
    for (const auto& a : known.asked) {
        const size_t dot = a.rfind('.');
        Body* of = dot == std::string::npos ? b : system.find(a.substr(0, dot));
        const Value& x = system.get(*of, a.substr(dot == std::string::npos ? 0 : dot + 1));
        out += "  asked " + a + " = " + (!x.is() ? "none, " + x.none : x.isText ? x.text : shortest(x.number)) + "\n";
    }
    return out;
}

} // namespace graph
