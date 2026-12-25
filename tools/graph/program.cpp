// The command line of any module.
#include "graph.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace graph {

static std::string usageOf(const Module& m) {
    const std::string order = "  --" + m.order, pad(order.size() < 19 ? 20 - order.size() : 1, ' ');
    std::string parts;
    for (const Rule& r : m.rules) if (!r.part.empty() && parts.find(" " + r.part) == std::string::npos) parts += " " + r.part;
    return m.program + R"( [SEED | -] [options]
  SEED              a whole number, 1 if left out
  -                 reads entries from standard input, one JSON object on a line.
                    What is stated there stays, and the rest follows
  --set ID.NAME=X   states one value: )" + m.examples + R"(
  --table           for people, )" + m.ranked + R"( first. ! marks stated values
)" + order + pad + "with --table: " + m.ordered + R"(
  --keep            marks the output as kept: read again, also by a later version,
                    its entries and drawn values stay, and only what follows is new
  --at ID           only that entry, its parent, and all below it
  --why ID.NAME     where one value comes from
  --all             also candidates that found no room, and why
  --rules           the table of all properties
  --contract        what each add-on needs from the others, and what it gives
)" + (parts.empty() ? "" : "  --with PART       also what takes longer:" + parts + "\n");
}

int run(const Module& module, int count, char** given) try {
    if (const auto faults = module.faults(); !faults.empty()) {
        for (const auto& f : faults) std::fprintf(stderr, "%s does not fit together: %s\n", module.program.c_str(), f.c_str());
        return 3;
    }
    Read read;
    std::vector<std::string> said, asked;
    std::string at;
    std::set<std::string> parts;
    bool table = false, ordered = false, all = false, rules = false, contract = false, keep = false;
    for (int k = 1; k < count; ++k) {
        const std::string a = given[k];
        const auto next = [&] { if (++k == count) throw std::runtime_error(a + " needs something after it"); return std::string(given[k]); };
        if (a == "-") read = fromLines(module, {std::istreambuf_iterator<char>(std::cin), {}});
        else if (a == "--set") said.push_back(next());
        else if (a == "--keep") keep = true;
        else if (a == "--at") at = next();
        else if (a == "--with") {
            const std::string part = next();
            if (std::none_of(module.rules.begin(), module.rules.end(), [&](const Rule& r) { return !part.empty() && r.part == part; })) throw std::runtime_error("there is no part " + part);
            parts.insert(part);
        }
        else if (a == "--why") asked.push_back(next());
        else if (a == "--table") table = true;
        else if (a == "--" + module.order) ordered = true;
        else if (a == "--all") all = true;
        else if (a == "--rules") rules = true;
        else if (a == "--contract") contract = true;
        else if (a == "--help" || a == "-h") return std::fputs(usageOf(module).c_str(), stdout), 0;
        else if (!a.empty() && a.find_first_not_of("0123456789") == std::string::npos) read.seed = std::strtoull(a.c_str(), nullptr, 10);
        else return std::fprintf(stderr, "%s is not known.\n\n%s", a.c_str(), usageOf(module).c_str()), 2;
    }
    const auto kindsOf = [&](Kinds kinds) { std::string who; for (const Kind& kind : module.kinds) if (kinds & kind.bit) who += (who.empty() ? "" : ",") + kind.name; return who; };
    if (contract) {
        for (const auto& [name, needs] : module.contracts) {
            for (const Need& n : needs) std::printf("%s\tneeds\t%s\t%s\t%s\n", name.c_str(), n.property.c_str(), kindsOf(n.kinds).c_str(), n.unit.c_str());
            for (const auto& [who, b] : module.bettered) if (who == name) std::printf("%s\tbetters\t%s\t%s\twith --with %s\n", name.c_str(), b.property.c_str(), kindsOf(b.kinds).c_str(), b.part.c_str());
            for (const Rule& r : module.rules) if (r.by == name) std::printf("%s\tgives\t%s\t%s\t%s\n", name.c_str(), r.name.c_str(), kindsOf(r.kinds).c_str(), r.unit.c_str());
        }
        return 0;
    }
    if (rules) {
        for (const auto& r : module.rules) {
            std::printf("%s\t%s\t%s\t%s\n", r.name.c_str(), kindsOf(r.kinds).c_str(), r.unit.c_str(), r.from.c_str());
        }
        return 0;
    }
    for (const auto& s : said) state(module, read, s);
    for (const auto& r : read.remarks) std::fprintf(stderr, "%s\n", r.c_str());
    if (keep && read.kept.empty()) {
        char date[16];
        const std::time_t now = std::time(nullptr);
        std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&now));
        read.about = keeping(module, date) + read.about;
    }
    Graph graph(module, read.seed, read.statements, read.kept);
    graph.parts = parts;
    for (const auto& a : asked) {
        const size_t dot = a.rfind('.');
        if (dot == std::string::npos) throw std::runtime_error(a + ": write it as " + module.example.substr(0, module.example.find('=')));
        std::fputs(why(graph, a.substr(0, dot), a.substr(dot + 1)).c_str(), stdout);
    }
    if (asked.empty()) std::fputs((table ? asTable(graph, !ordered, at) : read.about + asLines(graph, all, at)).c_str(), stdout);
    std::vector<Entry*> looked; // only at what was shown
    for (const auto& a : asked) if (Entry* e = graph.find(a.substr(0, a.rfind('.')))) looked.push_back(e);
    for (const auto& c : graph.conflicts(asked.empty() ? graph.seen(at) : looked)) std::fprintf(stderr, "conflict: %s\n", c.c_str());
    return 0;
} catch (const std::exception& e) {
    return std::fprintf(stderr, "%s\n", e.what()), 1;
}

} // namespace graph
