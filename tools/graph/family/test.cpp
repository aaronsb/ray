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
        // Whoever looks at one grandchild works out the way there, and none of the cousins below.
        Graph look(family(), seed);
        if (Entry* e = look.find("c1.c1")) {
            look.get(*e, "eyes");
            for (const auto& c : look.root().children) if (c->id != "c1") check(!c->made && c->known.empty(), "a look at c1.c1 worked out " + c->id);
        }
    }
    const auto refuses = [](const std::string& word, const std::function<void()>& what) { try { what(); check(false, "taken without a word: " + word); } catch (const std::exception& e) { check(std::string(e.what()).find(word) != std::string::npos, std::string("wrong words: ") + e.what()); } };
    refuses("state that first", [] { Read r; state(family(), r, "anna.c1.born=1790"); });
    refuses("nobody knows that", [] { fromLines(family(), "{\"id\":\"x\",\"parent\":\"y\"}"); });
    refuses("grows out of itself", [] { fromLines(family(), "{\"id\":\"x\",\"parent\":\"y\"}\n{\"id\":\"y\",\"parent\":\"x\"}"); });
    {   // Somebody of one's own, whose child stands before the mother in the file.
        const Read r = fromLines(family(), "{\"id\":\"ben\",\"parent\":\"anna\",\"born\":1790}\n{\"id\":\"anna\",\"born\":1760,\"age\":50}");
        Graph g(family(), 1, r.statements);
        Entry* ben = g.find("ben");
        check(ben && ben->parent->id == "anna" && g.conflicts().empty(), "a child that stands before its mother is lost");
    }
    {   // A search finds whom one finds by asking everybody, in the same order, and counts all of them.
        std::string by;
        long blue = 0, families = 0;
        for (uint64_t seed = 1; seed <= 60; ++seed) {
            Graph g(family(), seed);
            const long before = blue;
            for (Entry* e : g.entries()) if (g.get(*e, "eyes").text == "blue" && g.get(*e, "age").number < 50 && g.get(*e, "children").number != 0 && g.get(g.root(), "born").number >= 1725 && ++blue <= 5) by += std::to_string(seed) + " " + e->id + "\n";
            families += blue > before;
        }
        const std::string out = search(family(), {queryOf(family(), "young: eyes=BLUE age<50 children founder.born>=1725"), queryOf(family(), "eyes=blu"), queryOf(family(), "eyes!=blue kind=child")}, {}, 60, {}, 5);
        std::string got, line;
        std::vector<std::string> counts;
        for (std::istringstream lines(out); std::getline(lines, line);) {
            if (line.find("{\"query\"") == 0) { counts.push_back(line); continue; }
            if (line.find("\"found\":\"young\"") == std::string::npos) continue;
            const auto after = [&](const std::string& what) { const size_t at = line.find(what) + what.size(); return line.substr(at, line.find_first_of(",\"", at) - at); };
            got += after("\"seed\":") + " " + after("\"id\":\"") + "\n";
        }
        check(blue > 5 && got == by, "a search finds others than one who asks everybody:\n" + got + "and not\n" + by);
        check(counts.size() == 3 && counts[0] == "{\"query\":\"young\",\"conditions\":\"eyes=BLUE age<50 children founder.born>=1725\",\"looked\":60,\"bodies\":" + std::to_string(blue) + ",\"systems\":" + std::to_string(families) + "}", "a search counts wrong: " + (counts.empty() ? out : counts[0]));
        check(counts.size() == 3 && counts[1].find("\"bodies\":0,") == std::string::npos && counts[2].find("\"bodies\":0,") == std::string::npos, "a part of a word finds nobody, or what is not a word does");
        refuses("There is no property hats", [] { queryOf(family(), "hats>2"); }), refuses("There is no property founder.lived", [] { queryOf(family(), "founder.lived"); });
        refuses("needs a number", [] { queryOf(family(), "age<old"); }), refuses("is no condition", [] { queryOf(family(), "age=>3"); }), refuses("needs a condition", [] { queryOf(family(), " "); });
    }
    check(deep > 0, "nobody has great-grandchildren");
    check(brown > people * .7 && brown < people * .8, "brown eyes are not three in four");
    std::printf("%ld people, %.1f %% with brown eyes\n", people, 100. * double(brown) / double(people));
    std::printf(bad ? "%d checks FAILED\n" : "all is well\n", bad);
    return bad != 0;
} catch (const std::exception& e) {
    return std::printf("FAILED: %s\n", e.what()), 1;
}
