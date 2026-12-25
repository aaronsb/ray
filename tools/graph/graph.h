// A graph of entries that grow out of each other, worked out from one number.
//
// This folder knows how, and not what: a module brings the kinds of entries, what
// grows out of what, the rules, the units and the words (see Module).
//
// Every property is a row of the module's table: a name, a unit, the kinds that
// have it, where it comes from, and a formula. A formula asks for what it needs,
// of its own entry or of another, and the answers are worked out when asked. So
// no order is written down anywhere, and none can matter.
//
// A dice roll is a function of the entry's seed and the property's name. There is
// no stream of numbers, so a new property moves no old one.
#pragma once
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace graph {

// Kinds as bits, so that a rule can name several.
using Kinds = unsigned;

// Where a value comes from. A formula does not say it: a value is drawn if its
// formula rolled dice, and follows if it did not.
enum class Origin { Stated, Drawn, Follows };
const char* nameOf(Origin origin);

struct Value {
    double number = 0;
    std::string text;     // for the few properties that are words
    std::vector<double> list; // for several numbers at once. What is not finite is written as null
    std::shared_ptr<const void> whole; // what a module hands on to its other rules, and never writes
    std::string none;     // why there is no such thing, or empty
    std::string note;     // where a relation was used outside of its range, or empty
    std::string beside;   // what else a file says about a stated value, such as its source, word for word
    Origin origin = Origin::Follows;
    bool isText = false;
    Value() = default;
    Value(double x) : number(x) {}
    Value(const char* word) : text(word), isText(true) {}
    Value(std::string word) : text(std::move(word)), isText(true) {}
    Value(std::vector<double> numbers) : list(std::move(numbers)) {}
    static Value nothing(std::string why) { Value v; v.none = std::move(why); return v; }
    bool is() const { return none.empty(); }
    bool same(const Value& o) const { return number == o.number && text == o.text && list == o.list && none == o.none && note == o.note && origin == o.origin; }
};

// What somebody knows about a value that nobody measured: at least, at most, or both.
struct Limits { double least = -HUGE_VAL, most = HUGE_VAL; std::string beside; bool hold(double x) const { return x >= least && x <= most; } };

class Ask;
class Graph;
struct Entry;
struct Rule {
    std::string name;
    std::string unit;                  // empty for shares and words
    Kinds kinds;                       // which have it
    std::string from;                  // the odds or the relation, with its source
    std::function<Value(Ask&)> work;
    std::function<bool(Graph&, Entry&)> shown = {}; // rows that most entries have no use for. Without it a row is always printed
    std::string part = {};             // rows that take long, printed only if somebody wants this part (Graph::parts)
    std::string by = {};               // the add-on that brought it, or empty
};
// What grows out of an entry: a kind, the property that says how many may begin, and
// their ids: letter and number, after the id of the parent.
struct Growth { Kinds kind; std::string count, letter; };
struct Kind {
    Kinds bit = 0;
    std::string name;                  // as the data has it
    std::vector<Growth> growths = {};  // a name of one's own, without a kind, is of the first
};
struct Unit { std::string property, to, from; double times; }; // property: empty if it holds for all
struct Column { std::string head, unit; bool left; std::function<std::string(Graph&, Entry&)> cell; std::string part = {}; };

// The contract of an add-on: a property that others have to give, in this unit, for each
// of these kinds. Names are all that modules know of each other.
struct Need { std::string property, unit; Kinds kinds; };
// A property of others that the add-on knows better while its part is wanted. It gets the
// value as it was.
struct Better { std::string property; Kinds kinds; std::string part; std::function<Value(Ask&, const Value&)> work; };
struct Addon {
    std::string name;
    std::vector<Need> needs;
    std::vector<Rule> rules;
    std::vector<Column> columns = {};
    std::vector<Better> betters = {};
};

// All that a subject brings along. The names in it are its own.
struct Module {
    std::string program;               // what people call it by
    int version = 1;                   // goes up when odds or relations change, so that a seed gives another graph
    std::string root;                  // the id of the entry that all others grow out of. Its kind is the first one
    std::vector<Kind> kinds;
    std::vector<Rule> rules;
    std::vector<Unit> units;           // what a person may write, beside the units of the table
    std::string there;                 // the property that says whether an entry is there, or why not
    std::string order;                 // the property that sorts what grows out of one entry
    std::vector<std::string> placing;  // whoever states one of these wants the entry to be there
    std::function<void(Graph&, Entry&, std::vector<std::string>&)> check = {}; // adds what contradicts itself in one entry
    // For people
    std::vector<Column> columns;
    std::function<std::string(Graph&)> title;
    std::string rank;                  // the table goes by this property, the largest first
    std::string ranked, ordered;       // both orders in words
    std::string example, examples;     // of a stated value, and more of them
    std::map<std::string, std::vector<Need>> contracts = {}; // of the add-ons that joined
    std::vector<std::pair<std::string, Better>> bettered = {}; // and who they are

    const Kind& kind(Kinds bit) const;
    const Rule* rule(Kinds kind, const std::string& name) const; // or null
    void join(Addon addon);            // whether its contract holds is up to faults()
    // What does not fit together by the names alone. A program looks at it when it starts.
    std::vector<std::string> faults() const;
};

struct Entry {
    std::string id;
    Kinds kind = 0;
    Entry* parent = nullptr;
    uint64_t seed = 0;
    bool pinned = false;               // somebody put it there, so it never gives way
    std::map<std::string, Value> stated;
    std::string beside;
    std::map<std::string, Limits> limits;
    std::map<std::string, Value> given; // drawn once, and kept in a file since
    std::vector<std::unique_ptr<Entry>> children; // made when first asked for
    bool made = false;
    struct Known { Value value; int state = 0; double dice = -1; std::vector<std::string> asked; std::string said; }; // said: a remark for --why
    std::map<std::string, Known> known;
    const std::map<std::string, const Rule*>* rules = nullptr; // of its kind
};

// What somebody states about one entry. An id that the seed does not make is an
// entry of its own.
struct Statement { std::string id, parent; std::map<std::string, Value> values, given; std::string beside; std::map<std::string, Limits> limits; Kinds kind = 0; }; // beside: what nobody here knows, passed on word for word. kind: 0 if the id or the parent gives it

// Who grows out of whom, by the ids alone and what was stated about them.
struct Ids {
    const Module* module;
    struct Said { std::string parent; Kinds kind = 0; };
    std::map<std::string, Said> stated = {};
    std::string parentOf(const std::string& id, int deep = 0) const; // empty if nothing gives it
    Kinds kindOf(const std::string& id, int deep = 0) const;         // 0 if nothing gives it
    static std::string child(const Module& module, const std::string& parent, const Growth& growth, int number);
    // How a seed gives this id by itself, once there are enough of them, or null.
    const Growth* grown(const std::string& id, const std::string& parent) const;
};

class Graph {
  public:
    // The module has to outlive the graph. With kept, which says when and by which
    // version for people, the entries are those of the statements and no others, and
    // what was drawn then counts as given. What follows is worked out by today's relations.
    Graph(const Module& module, uint64_t seed, std::vector<Statement> statements = {}, std::string kept = {});
    const Module& module;
    uint64_t seed;
    std::vector<Statement> statements;
    std::string kept;
    std::set<std::string> parts;       // of the table that are printed beside the rest
    Entry& root() { return *top; }
    // Worked out once, and kept.
    const Value& get(Entry& entry, const std::string& name);
    bool there(Entry& entry);
    // Everything that may grow out of an entry, also what found no room.
    const std::vector<std::unique_ptr<Entry>>& children(Entry& entry);
    // An entry, or the root, and all that grew out of it, each with its own behind it.
    std::vector<Entry*> entries(bool all = false, Entry* from = nullptr);
    // One entry with its parent and all below it, or everything if at is empty. Nothing
    // else is worked out but what the rules ask for.
    std::vector<Entry*> seen(const std::string& at, bool all = false);
    // Works out only the way to this entry and what the rules on it ask for.
    Entry* find(const std::string& id);
    // What contradicts itself in these entries, or in all. Nothing is changed because of it.
    std::vector<std::string> conflicts() { return conflicts(entries()); }
    std::vector<std::string> conflicts(const std::vector<Entry*>& in);

  private:
    Ids ids;
    std::map<Kinds, std::map<std::string, const Rule*>> index;
    std::unique_ptr<Entry> top;
    Value within(Entry& entry, Entry::Known& known, const Rule& rule, const Limits& limits);
    friend class Ask;
};

// What a formula sees.
class Ask {
  public:
    Ask(Graph& graph, Entry& entry, Entry::Known& to, const std::string& name) : graph(graph), entry(entry), to(to), name(name) {}
    double operator()(const char* property) { return number(entry, "", property); }
    double up(const char* property) { return number(parent(), parent().id + ".", property); }
    double root(const char* property) { return number(graph.root(), graph.root().id + ".", property); }
    double of(const Entry& of, const char* property) { Entry& other = const_cast<Entry&>(of); return number(other, other.id + ".", property); }
    const Value& valueOf(const Entry& of, const char* property) { return value(const_cast<Entry&>(of), of.id + ".", property); }
    const Value& value(const char* property) { return value(entry, "", property); }
    const Value& upValue(const char* property) { return value(parent(), parent().id + ".", property); }
    const Value& rootValue(const char* property) { return value(graph.root(), graph.root().id + ".", property); }
    Kinds kind() const { return entry.kind; }
    bool pinned() const { return entry.pinned; }
    const Entry& self() const { return entry; }
    // Whether somebody gave this value of the entry, so that others can follow from it.
    bool stated(const char* property) const { return entry.stated.count(property) || entry.given.count(property); }
    // What somebody gave of an entry, or null.
    static const Value* given(const Entry& of, const char* property);
    bool rootStates(const char* property) { return given(graph.root(), property) != nullptr; }
    void say(const std::string& what) { to.said = what; }
    // Whether somebody wants this part of the table (Graph::parts), for a rule that a part knows better.
    bool wants(const char* part) const { return graph.parts.count(part) > 0; }
    // One number from 0 to 1 for this entry and this property, always the same.
    double dice();
    std::vector<Entry*> children();
    std::vector<Entry*> beside(Kinds of); // the others of these kinds that grow out of the same parent
    int count(Kinds of); // of the children that are there
    // Entries of one kind beside each other are settled one after the other: stated ones before all
    // others, then by weight, the heaviest first. These went before and found a place.
    std::vector<Entry*> ahead(const char* weight, const char* fits);
    void note(bool outside, const std::string& what) { if (outside) remark = what; }
    std::string remark;

  private:
    Graph& graph;
    Entry& entry;
    Entry::Known& to;
    std::string name;
    double forced = -1; // the dice of a trial, see Graph::within
    friend class Graph;
    Entry& parent() const;
    const Value& value(Entry& of, const std::string& label, const char* property);
    double number(Entry& of, const std::string& label, const char* property);
};

// Integer hashes, the same on every machine.
uint64_t mixed(uint64_t x);
uint64_t keyed(uint64_t seed, const std::string& name);

// form.cpp: how it is written and read. All of it is in that file.
std::string asLines(Graph& graph, bool all = false, const std::string& at = {}); // at: one entry, its parent, and all below it
std::string asTable(Graph& graph, bool byRank, const std::string& at = {});
std::string why(Graph& graph, const std::string& id, const std::string& property);
struct Read { uint64_t seed = 1; std::vector<Statement> statements; std::vector<std::string> remarks; std::string about, kept; };
// about: lines without an entry, such as a title, as they came. kept: see Graph
Read fromLines(const Module& module, const std::string& text); // throws a runtime_error that names the line
void state(const Module& module, Read& to, const std::string& assignment); // id.property=value
std::string keeping(const Module& module, const std::string& date); // the first line of a kept file
// For the cells of a table: three digits that count, and ! behind a stated value. Empty
// if this kind has no such property.
std::string three(double x);
std::string cell(Graph& graph, Entry& entry, const char* property, double times = 1);

// program.cpp: the command line of a module.
int run(const Module& module, int count, char** given);

} // namespace graph
