// The standalone compatibility forms project the same bytes as the
// corresponding Atmos exports, without a procedural sky in Ray.
#include "land/weather.h"
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace parametric;

int main() {
    const auto check = [](bool pass, const char* what) {
        if (!pass) throw std::runtime_error(what);
    };
    const struct { const char* name; const char* snapshot; } cases[] = {
        {"fair","fair"}, {"today","fair"}, {"trades","fair"}, {"showers","fair"},
        {"high","wisps"}, {"polar","wisps"}, {"wisps","wisps"},
        {"tropics","tropical"}, {"storm","tropical"},
        {"warm-front","warm-front"}, {"warm-sector","warm-front"},
        {"low","overcast"}, {"overcast","overcast"},
        {"cold-front","squall"}, {"thunderstorm","squall"}
    };
    for (const auto& [name, snapshot] : cases) {
        const auto field = loadSkyPreset(name);
        const auto revision = field->revision;
        const auto source = revision.substr(revision.rfind('/') + 1);
        check(source == snapshot, "wrong standalone snapshot");
        const auto file = loadWeatherGrid("scenes/planet/sky/" + source + ".cloud", field->digest, true);
        check(field->rows == file->rows && field->seed == file->seed && field->storms.size() == file->storms.size(),
              "embedded bytes differ from the shipped Atmos resource");
        const Weather sky(1, field);
        const Weather replay(1, file);
        for (const Weather::Vec up : {Weather::Vec{0,1,0}, {0,0,1}, {0,-1,0}, {1,0,0}}) {
            Weather::Column column{};
            sky.columns({up}, 500, &column);
            const auto& row = field->rows.front();
            const auto& upper = column.layers[Weather::Upper];
            check(sky.cover(up, 1000) == row[0] && upper.cover == row[3] && upper.depth == row[WeatherGrid::UpperTau],
                  "sounding changed during projection");
            check(sky.along(up) == replay.along(up), "upper wind changed on replay");
        }
        std::cout << name << " -> " << revision << '\n';
    }
    for (auto name : {"fair", "wisps"}) {
        const auto low = loadSkyPreset(name, .05), high = loadSkyPreset(name, .95);
        const auto original = loadSkyPreset(name);
        check(low->digest != high->digest && low->digest != original->digest, "missing cover in digest");
        const auto& a = low->rows[0];
        const auto& b = high->rows[0];
        const int changed = a[2] > 0 ? 0 : 3;
        check(a[changed] > 0 && std::abs(b[changed] / a[changed] - 19) < .0001, "wrong projected cover");
        for (size_t i = 0; i < a.size(); ++i)
            if (int(i) != changed) check(a[i] == b[i], "cover changed sounding");
    }
    const auto rejected = [](std::shared_ptr<const WeatherGrid> grid) {
        try { Weather invalid(1, grid); }
        catch (const std::invalid_argument&) { return true; }
        return false;
    };
    check(rejected(nullptr), "absent weather accepted");
    auto partial = std::make_shared<WeatherGrid>();
    partial->rows.resize(128 * 65);
    partial->detail.resize(1);
    check(rejected(partial), "incomplete weather inset accepted");
    partial->detail.clear();
    partial->seaIce.resize(1);
    check(rejected(partial), "incomplete sea ice accepted");
    partial->seaIce.clear();
    partial->storms.resize(129);
    check(rejected(partial), "unbounded storm field accepted");
}
