#include "../checks.h"
#include "family.h"

using namespace checks;

int main() try {
    circle(family());
    long people = 0, brown = 0, deep = 0;
    for (uint64_t seed = 1; seed <= 300; ++seed) {
        any(family(), seed, {"founder.age=80", "c1.lived=yes", "c1.age=70", "c2.lived=none", "anna.born=1760", "anna.age=60", "anna.c1.genes=bb"}, "lived");
        Graph g(family(), seed);
        for (const auto& c : g.conflicts()) check(false, c);
        for (Entry* e : g.entries()) {
            const auto number = [&](Entry& of, const char* name) { return g.get(of, name).number; };
            ++people, brown += g.get(*e, "eyes").text == "brown", deep += std::count(e->id.begin(), e->id.end(), '.') == 2;
            if (!e->parent) continue;
            Entry& mother = *e->parent;
            check(number(*e, "born") <= number(mother, "died") && number(*e, "born") >= number(mother, "born") + 18, e->id + " has a mother who was dead or a child");
            check(g.get(mother, "genes").text.find(g.get(*e, "genes").text[0]) != std::string::npos, e->id + " has a gene from nowhere");
        }
        // Somebody stated comes before all who were drawn, however young she died.
        if (Entry* c1 = g.find("c1"); c1 && g.there(*c1)) {
            Read r;
            for (const auto& s : std::vector<std::string>{"anna.age=0", "anna.born=" + std::to_string(int(g.get(*c1, "born").number))}) state(family(), r, s);
            Graph with(family(), seed, r.statements);
            check(with.get(*with.find("c1"), "lived").none == "anna was born that year", "a drawn child stays beside a stated one of the same year");
        }
        for (Entry* e : g.entries(true)) check(g.conflicts({e}).empty(), "a contradiction in " + e->id + ", of which nothing was stated");
        // Whoever looks at one grandchild works out the way there, and none of the cousins below.
        Graph look(family(), seed);
        if (Entry* e = look.find("c1.c1")) {
            look.get(*e, "eyes");
            for (const auto& c : look.root().children) if (c->id != "c1") check(!c->made && c->known.empty(), "a look at c1.c1 worked out " + c->id);
            // Its line asks who else was born that year, so aunts are asked, but not for their children.
            if (look.there(*e) && look.there(*e->parent)) asLines(look, false, "c1.c1"), look.conflicts(look.seen("c1.c1"));
            for (const auto& c : look.root().children) if (c->id != "c1") check(!c->made, "the line of c1.c1 worked out what is below " + c->id);
        }
    }
    const auto refuses = [](const std::string& word, const std::function<void()>& what) { try { what(); check(false, "taken without a word: " + word); } catch (const std::exception& e) { check(std::string(e.what()).find(word) != std::string::npos, std::string("wrong words: ") + e.what()); } };
    // An add-on that knows the family only by names, and what is said of one that does not fit.
    const auto town = [](std::vector<Need> needs, const char* gives, const char* asks) {
        Module m = family();
        m.join({"town", std::move(needs), {{gives, "", ~0u, "from the year", [asks](Ask& a) { return a(asks) < 1800 ? "farm" : "town"; }}}});
        return m;
    };
    const Module fits = town({{"born", "year", 3}}, "home", "born");
    contracts(fits, {1, 2, 3}), any(fits, 3, {"c1.lived=yes", "c1.home=boat"}, "lived");
    const auto says = [](const Module& m, const std::string& word) {
        const auto faults = m.faults();
        check(faults.size() == 1 && faults[0].find(word) != std::string::npos, "expected \"" + word + "\" and got " + std::to_string(faults.size()) + " faults, " + (faults.empty() ? "" : faults[0]));
    };
    says(town({{"birth", "year", 3}}, "home", "born"), "needs birth of founder,child"), says(town({{"born", "month", 3}}, "home", "born"), "in month, and it comes in year"), says(town({}, "eyes", "born"), "two rules, by family and by town");
    { Module m = family(); m.there = "alive"; says(m, "child has no alive"); }
    { Module m = family(); m.rules.push_back({"died", "month", 1u << 5, "", [](Ask&) { return 1.; }}); says(m, "died comes in year and in month"); }
    { Module m = family(); m.placing.push_back("brith"); says(m, "nothing has brith"); }
    { Module m = town({}, "home", "born"); check(beyondContract(m, {1}).size() == 2, "a question outside of the contract passes"); }
    {   // One that knows a property of others better, and two that both do.
        Module m = family();
        const auto poet = [](const char* name, const char* of) { return Addon{name, {}, {{name, "", ~0u, "", [](Ask&) { return "yes"; }, {}, "verse"}}, {}, {{of, 3, "verse", [](Ask&, const Value& was) { return "sky " + was.text; }}}}; };
        m.join(poet("poet", "eyes"));
        Graph plain(m, 3), sung(m, 3);
        sung.parts = {"verse"};
        check(m.faults().empty() && plain.get(plain.root(), "eyes").text == "blue" && sung.get(sung.root(), "eyes").text == "sky blue", "nobody listens to who knows better");
        m.join(poet("singer", "eyes")), says(m, "poet and singer both know eyes better");
        Module n = family();
        n.join(poet("poet", "hair")), check(n.faults().size() == 2, "somebody knows better what nobody gives");
    }
    { Module m = town({{"born", "year", 3}, {"died", "year", 3}}, "home", "born"); check(beyondContract(m, {1}).size() == 1, "a need that nobody asks for passes"); }
    refuses("state that first", [] { Read r; state(family(), r, "anna.c1.born=1790"); });
    refuses("nobody knows that", [] { fromLines(family(), "{\"id\":\"x\",\"parent\":\"y\"}"); });
    refuses("grows out of itself", [] { fromLines(family(), "{\"id\":\"x\",\"parent\":\"y\"}\n{\"id\":\"y\",\"parent\":\"x\"}"); });
    {   // Somebody of one's own, whose child stands before the mother in the file.
        const Read r = fromLines(family(), "{\"id\":\"ben\",\"parent\":\"anna\",\"born\":1790}\n{\"id\":\"anna\",\"born\":1760,\"age\":50}");
        Graph g(family(), 1, r.statements);
        Entry* ben = g.find("ben");
        check(ben && ben->parent->id == "anna" && g.conflicts().empty(), "a child that stands before its mother is lost");
    }
    check(deep > 0, "nobody has great-grandchildren");
    check(brown > people * .7 && brown < people * .8, "brown eyes are not three in four");
    std::printf("%ld people, %.1f %% with brown eyes\n", people, 100. * double(brown) / double(people));
    std::printf(bad ? "%d checks FAILED\n" : "all is well\n", bad);
    return bad != 0;
} catch (const std::exception& e) {
    return std::printf("FAILED: %s\n", e.what()), 1;
}
