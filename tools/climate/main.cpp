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
            {"nitrogen", &b.nitrogen}, {"carbon-dioxide", &b.carbonDioxide}, {"methane", &b.methane}, {"air-weight", &b.airWeight}, {"sea", &b.sea}, {"volcanoes", &b.volcanoes}, {"star", &b.star}};
        bool known = name == "falls" || name == "start" || name == "faces"; for (const auto& [word, place] : numbers) if (name == word) *place = v, known = true;
        if (name == "falls") b.falls = text;
        if (name == "start") b.warm = text != "cold";
        if (name == "faces") b.faces = v != 0;
        if (!known || at == std::string::npos) { std::fprintf(stderr, "climate [light= or distance= from a star like the Sun, eccentricity= tilt= day= period= gravity= pressure= nitrogen= carbon-dioxide= methane= air-weight= sea= volcanoes= falls=water|ammonia|methane start=warm|cold faces=1 star=]\n"); return 1; }
    }
    if (distance > 0) b.light = 1 / (distance * distance);
    const Climate c = climateFacing(b);
    if (!c.outside.empty()) { std::printf("outside of its range: %s\n", c.outside.c_str()); return 0; }
    if (b.faces) {
        std::printf("warmth %.1f K, %.0f %% white, water may be liquid on %.0f %%, carbon dioxide %.5f bar\nangle from the point under the star  warmth\n", c.warmth, 100 * c.white, 100 * c.thawed, c.carbonDioxide);
        if (!c.noEye.empty()) std::printf("(no shares: %s)\n", c.noEye.c_str());
        for (int i = 0; i < Climate::places; ++i) std::printf("  %3d  %5.1f K\n", 10 * i, c.fromNoon[i]);
        std::printf("note: %s%s\n", c.note.c_str(), c.settled ? "" : ". The years did not repeat within 400");
        return 0;
    }
    std::printf("warmth %.1f K, equator %.1f, poles %.1f\nwhite %.0f %%, cloud %.0f %%, light sent back %.2f, carbon dioxide %.5f bar, frozen: %s\n", c.warmth, c.equator, c.poles, 100 * c.white, 100 * c.cloud, c.albedo, c.carbonDioxide, c.freezes.c_str());
    std::printf("latitude  warmth  snow stays above  share of the year under snow at 0, 1, 2, 4, 6, 8 km\n");
    for (int i = Climate::places - 1; i >= 0; --i) {
        std::printf("  %4d    %5.1f K  ", 10 * (i - 9), c.latitudes[i]); if (std::isinf(c.snowLine[i])) std::printf("         nowhere"); else std::printf("%14.0f m", c.snowLine[i]);
        for (int h : {0, 2, 4, 8, 12, 16}) std::printf("  %4.2f", c.snow[i][h]);
        std::printf("\n");
    }
    if (!c.settled || !c.note.empty()) std::printf("note: %s%s\n", c.note.c_str(), c.settled || !c.note.empty() ? "" : "the years did not repeat within 400");
}
