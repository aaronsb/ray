// A star, its planets and their moons as a graph of named properties.
//
// Every property is a row of one table (rules.cpp): a name, a unit, the bodies
// that have it, where it comes from, and a formula. A formula asks for what it
// needs, for its own body or the one it goes around, and the answers are worked
// out when asked. So no order is written down anywhere, and none can matter.
//
// A dice roll is a function of the body's seed and the property's name. There is
// no stream of numbers, so a new property moves no old one.
#pragma once
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace graph {

enum Kind : unsigned { Star = 1, Planet = 2, Moon = 4 };
const char* nameOf(Kind kind);

// Where a value comes from. A formula does not say it: a value is drawn if its
// formula rolled dice, and follows if it did not.
enum class Origin { Stated, Drawn, Follows };
const char* nameOf(Origin origin);

struct Value {
    double number = 0;
    std::string text;     // for the few properties that are words
    std::string none;     // why there is no such thing, or empty
    std::string note;     // where a relation was used outside of its range, or empty
    std::string beside;   // what else a file says about a stated value, such as its source, word for word
    Origin origin = Origin::Follows;
    bool isText = false;
    Value() = default;
    Value(double x) : number(x) {}
    Value(const char* word) : text(word), isText(true) {}
    Value(std::string word) : text(std::move(word)), isText(true) {}
    static Value nothing(std::string why) { Value v; v.none = std::move(why); return v; }
    bool is() const { return none.empty(); }
    bool same(const Value& o) const { return number == o.number && text == o.text && none == o.none && note == o.note && origin == o.origin; }
};

// What somebody knows about a value that nobody measured: at least, at most, or both.
struct Limits { double least = -HUGE_VAL, most = HUGE_VAL; std::string beside; bool hold(double x) const { return x >= least && x <= most; } };

class Ask;
class System;
struct Body;
// Names of what observers bring along. They stand here once, so that they are easy to change.
namespace named {
constexpr const char *leastMass = "least-mass", *view = "view", *transits = "transits", *foundPull = "found-pull", *foundPeriod = "found-period", *fits = "fits";
}
struct Rule {
    std::string name;
    std::string unit;                  // empty for shares and words
    unsigned bodies;                   // which kinds have it
    std::string from;                  // the odds or the relation, with its source
    std::function<Value(Ask&)> work;
    std::function<bool(System&, Body&)> shown = {}; // rows that most bodies have no use for. Without it a row is always printed
};
std::vector<Rule> rules();             // rules.cpp
// Goes up when odds or relations change, so that a seed gives another system.
constexpr int version = 3;

struct Body {
    std::string id;
    Kind kind = Star;
    Body* parent = nullptr;
    uint64_t seed = 0;
    bool pinned = false;               // somebody put it there, so it never gives way
    std::map<std::string, Value> stated;
    std::string beside;
    std::map<std::string, Limits> limits;
    std::map<std::string, Value> given; // drawn once, and kept in a file since
    std::vector<std::unique_ptr<Body>> around; // what goes around it, made when first asked for
    bool made = false;
    struct Known { Value value; int state = 0; double dice = -1; std::vector<std::string> asked; std::string said; }; // said: a remark for --why
    std::map<std::string, Known> known;
};

// What somebody states about one body. An id that the seed does not make is a
// body of its own.
struct Statement { std::string id, parent; std::map<std::string, Value> values, given; std::string beside; std::map<std::string, Limits> limits; }; // beside: what nobody here knows, passed on word for word

class System {
  public:
    System(uint64_t seed, std::vector<Statement> statements = {}, std::vector<Rule> table = rules());
    // A kept system: its bodies are those of the file and no others, and what was
    // drawn then counts as given. What follows is worked out by today's relations.
    // kept says when and by which version, for people.
    System(uint64_t seed, std::vector<Statement> statements, std::string kept) : System(seed, std::move(statements)) { this->kept = std::move(kept); }
    std::string kept;
    const std::vector<Rule>& table() const { return rows; }
    Body& star() { return *root; }
    // Worked out once, and kept.
    const Value& get(Body& body, const std::string& name);
    // Everything that goes around a body, also what found no room.
    const std::vector<std::unique_ptr<Body>>& around(Body& body);
    // The star, each planet from the inside out, and after it its moons.
    std::vector<Body*> bodies(bool all = false);
    Body* find(const std::string& id);
    // What contradicts itself, for example a stated star older than it can get.
    // Nothing is changed because of it.
    std::vector<std::string> conflicts();
    uint64_t seed;
    std::vector<Statement> statements;

  private:
    std::vector<Rule> rows;
    std::map<std::string, size_t> index[8]; // by kind
    std::unique_ptr<Body> root;
    Value within(Body& body, Body::Known& known, const Rule& rule, const Limits& limits);
    friend class Ask;
};

// What a formula sees.
class Ask {
  public:
    Ask(System& system, Body& body, Body::Known& to, const std::string& name) : system(system), body(body), to(to), name(name) {}
    double operator()(const char* property) { return number(body, "", property); }
    double up(const char* property) { return number(*body.parent, body.parent->id + ".", property); }
    double star(const char* property) { return number(system.star(), "star.", property); }
    const Value& value(const char* property) { return value(body, "", property); }
    const Value& starValue(const char* property) { return value(system.star(), "star.", property); }
    const Value& upValue(const char* property) { return value(*body.parent, body.parent->id + ".", property); }
    Kind kind() const { return body.kind; }
    Kind upKind() const { return body.parent->kind; }
    bool pinned() const { return body.pinned; }
    // Whether somebody gave this value of the body, so that others can follow from it.
    bool stated(const char* property) const { return body.stated.count(property) || body.given.count(property); }
    // What goes around this body, and what somebody gave of one of them, or null.
    std::vector<Body*> around();
    static const Value* given(const Body& of, const char* property);
    double of(Body& other, const char* property) { return number(other, other.id + ".", property); }
    const Body& self() const { return body; }
    bool starStates(const char* property) { return given(system.star(), property) != nullptr; }
    void say(const std::string& what) { to.said = what; }
    // One number from 0 to 1 for this body and this property, always the same.
    double dice();
    // The heavier neighbors that have room, heaviest first. Stated ones come
    // before all others.
    struct Neighbor { std::string id; double mass, orbit, eccentricity, hydrogen; };
    std::vector<Neighbor> heavier();
    int count(); // of what goes around this body and has room
    void note(bool outside, const std::string& what) { if (outside) remark = what; }
    std::string remark;

  private:
    System& system;
    Body& body;
    Body::Known& to;
    std::string name;
    double forced = -1; // the dice of a trial, see System::within
    friend class System;
    const Value& value(Body& of, const std::string& label, const char* property);
    double number(Body& of, const std::string& label, const char* property);
};

// Integer hashes, the same on every machine.
uint64_t mixed(uint64_t x);
uint64_t keyed(uint64_t seed, const std::string& name);

// form.cpp: how it is written and read. All of it is in that file.
std::string asLines(System& system, bool all = false, const std::string& at = {}); // at: one body, what it goes around, and all below it
std::string asTable(System& system, bool byWell, const std::string& at = {});
std::string why(System& system, const std::string& id, const std::string& property);
struct Read { uint64_t seed = 1; std::vector<Statement> statements; std::vector<std::string> remarks; std::string about, kept; };
// about: lines without a body, such as a title, as they came. kept: see System
Read fromLines(const std::string& text); // throws a runtime_error that names the line
void state(Read& to, const std::string& assignment); // body.property=value
std::string keeping(const std::string& date); // the first line of a kept file

} // namespace graph
