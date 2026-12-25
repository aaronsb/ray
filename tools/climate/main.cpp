// climate NAME=VALUE ...: the climate of one body, for people. Without anything it is the Earth.
#include "climate.h"
#include <cstdio>
#include <cstdlib>
using namespace climate;
int main(int n, char** a) {
    Body b; b.eccentricity = .0167, b.tilt = 23.44, b.sea = .71; double distance = 0;
    for (int i = 1; i < n; ++i) {
        const std::string all = a[i]; const auto at = all.find('='); const std::string name = all.substr(0, at), text = at == std::string::npos ? "" : all.substr(at + 1); const double v = std::atof(text.c_str());
        const std::pair<const char*, double*> numbers[] = {{"light", &b.light}, {"distance", &distance}, {"eccentricity", &b.eccentricity}, {"tilt", &b.tilt}, {"day", &b.day}, {"period", &b.period}, {"gravity", &b.gravity}, {"pressure", &b.pressure},
            {"nitrogen", &b.nitrogen}, {"carbon-dioxide", &b.carbonDioxide}, {"methane", &b.methane}, {"air-weight", &b.airWeight}, {"sea", &b.sea}};
        bool known = name == "falls" || name == "start"; for (const auto& [word, place] : numbers) if (name == word) *place = v, known = true;
        if (name == "falls") b.falls = text;
        if (name == "start") b.warm = text != "cold";
        if (!known || at == std::string::npos) { std::fprintf(stderr, "climate [light= or distance= from a star like the Sun, eccentricity= tilt= day= period= gravity= pressure= nitrogen= carbon-dioxide= methane= air-weight= sea= falls=water|ammonia|methane start=warm|cold]\n"); return 1; }
    }
    if (distance > 0) b.light = 1 / (distance * distance);
    const Climate c = climateOf(b);
    std::printf("warmth %.1f K, equator %.1f, poles %.1f\nwhite %.0f %%, cloud %.0f %%, albedo %.2f\nfrom the south pole to the north:", c.warmth, c.equator, c.poles, 100 * c.white, 100 * c.cloud, c.albedo);
    for (double t : c.latitudes) std::printf(" %.0f", t);
    std::printf("\n%s%s%s\n", c.settled ? "" : "not settled. ", c.doubt.empty() ? "" : "a guess: ", c.doubt.c_str());
}
