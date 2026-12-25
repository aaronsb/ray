// system: a star with its planets and moons from one number.
#include "graph.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <iterator>
#include <stdexcept>

static const char* usage = R"(system [SEED | -] [options]
  SEED              a whole number, 1 if left out
  -                 reads bodies from standard input, one JSON object on a line.
                    What is stated there stays, and the rest follows
  --set BODY.NAME=X states one value: p3.mass=2, "p1.mass=1 jupiter", p2.room=none
  --table           for people, the deepest gravity well first. ! marks stated values
  --orbit           with --table: from the star outward
  --keep            marks the output as kept: read again, also by a later version,
                    its bodies and drawn values stay, and only what follows is new
  --at BODY         only that body, what it goes around, and all below it
  --why BODY.NAME   where one value comes from
  --all             also candidates that found no room, and why
  --rules           the table of all properties
)";

int main(int count, char** given) try {
    graph::Read read;
    std::vector<std::string> said, asked;
    std::string at;
    bool table = false, orbit = false, all = false, rules = false, keep = false;
    for (int k = 1; k < count; ++k) {
        const std::string a = given[k];
        const auto next = [&] { if (++k == count) throw std::runtime_error(a + " needs something after it"); return std::string(given[k]); };
        if (a == "-") read = graph::fromLines({std::istreambuf_iterator<char>(std::cin), {}});
        else if (a == "--set") said.push_back(next());
        else if (a == "--keep") keep = true;
        else if (a == "--at") at = next();
        else if (a == "--why") asked.push_back(next());
        else if (a == "--table") table = true;
        else if (a == "--orbit") orbit = true;
        else if (a == "--all") all = true;
        else if (a == "--rules") rules = true;
        else if (a == "--help" || a == "-h") return std::fputs(usage, stdout), 0;
        else if (!a.empty() && a.find_first_not_of("0123456789") == std::string::npos) read.seed = std::strtoull(a.c_str(), nullptr, 10);
        else return std::fprintf(stderr, "%s is not known.\n\n%s", a.c_str(), usage), 2;
    }
    if (rules) {
        for (const auto& r : graph::rules()) {
            std::string who;
            for (const auto kind : {graph::Star, graph::Planet, graph::Moon}) if (r.bodies & kind) who += (who.empty() ? "" : ",") + std::string(graph::nameOf(kind));
            std::printf("%s\t%s\t%s\t%s\n", r.name.c_str(), who.c_str(), r.unit.c_str(), r.from.c_str());
        }
        return 0;
    }
    for (const auto& s : said) graph::state(read, s);
    for (const auto& r : read.remarks) std::fprintf(stderr, "%s\n", r.c_str());
    if (keep && read.kept.empty()) {
        char date[16];
        const std::time_t now = std::time(nullptr);
        std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&now));
        read.about = graph::keeping(date) + read.about;
    }
    graph::System system(read.seed, read.statements, read.kept);
    for (const auto& a : asked) {
        const size_t dot = a.rfind('.');
        if (dot == std::string::npos) throw std::runtime_error(a + ": write it as p3.mass");
        std::fputs(graph::why(system, a.substr(0, dot), a.substr(dot + 1)).c_str(), stdout);
    }
    if (asked.empty()) std::fputs((table ? graph::asTable(system, !orbit, at) : read.about + graph::asLines(system, all, at)).c_str(), stdout);
    for (const auto& c : system.conflicts()) std::fprintf(stderr, "conflict: %s\n", c.c_str());
    return 0;
} catch (const std::exception& e) {
    return std::fprintf(stderr, "%s\n", e.what()), 1;
}
