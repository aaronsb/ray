// heights FILE COMMIT [SEA]: the ground of Ray's own planet in cells of half a degree, for programs that do not have Ray's
// sources, with so many percent of sea. heights --check FILE looks whether the planet is still the one in the file.
// heights --shares: for each share of sea where that planet starts, and a coast, as a header. README.md has the forms.
#include "land/globe.h"
#include "land/planet.h"
#include <QByteArray>
#include <QFile>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace parametric;
namespace {
constexpr int wide = 720, high = 360;
constexpr int16_t sea = -32768;

constexpr int usual = 71; // percent, as in scenes/planet/continents.scene
// Without a sea it is another planet, with no plates, as in scenes/planet/planet.scene.
Planet own(int percent) {
    PlanetSpec spec;
    spec.seed = 1;
    if (percent) spec.landforms = "plates", spec.sea = percent / 100.;
    return planetOf(spec);
}
double zeroOf(const Planet& planet) { return planet.seaLevel() == Planet::none ? 0 : planet.seaLevel(); }
// Meters above the sea, or that the sea is there. Every `each`th cell, the others stay 0.
std::vector<int16_t> cells(int percent, int each) {
    const Planet planet = own(percent);
    const double zero = zeroOf(planet);
    std::vector<int16_t> out(size_t(wide) * high);
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16); t; --t)
        pool.emplace_back([&] {
            for (int j; (j = next++) < high;)
                for (int i = 0; i < wide; ++i) {
                    const size_t k = size_t(j) * wide + i;
                    if (k % each) continue;
                    const auto up = globe::direction(((j + .5) * 180 / high - 90) * M_PI / 180, ((i + .5) * 360 / wide - 180) * M_PI / 180);
                    out[k] = planet.water(up, 8192, false).wet() ? sea : int16_t(std::clamp(std::lround(planet.height(up, 50000) - zero), -32767l, 32767l));
                }
        });
    for (auto& t : pool) t.join();
    return out;
}

// Each cell as what it adds to the one before it, all upper bytes and then all lower ones, which packs well.
QByteArray packed(const std::vector<int16_t>& cell) {
    QByteArray plain(qsizetype(2 * cell.size()), '\0');
    uint16_t before = 0;
    for (size_t k = 0; k < cell.size(); ++k) {
        const uint16_t is = uint16_t(cell[k]), more = uint16_t(is - before);
        plain[qsizetype(k)] = char(more >> 8), plain[qsizetype(k + cell.size())] = char(more & 255), before = is;
    }
    return qCompress(plain, 9);
}
std::vector<int16_t> unpacked(const QByteArray& file) {
    const auto at = file.indexOf("\ndata\n");
    const auto plain = at < 0 || !file.startsWith("heights 1\nsize 720 360\n") ? QByteArray() : qUncompress(file.mid(at + 6));
    std::vector<int16_t> cell(size_t(plain.size()) / 2);
    uint16_t before = 0;
    for (size_t k = 0; k < cell.size(); ++k) cell[k] = int16_t(before = uint16_t(before + (uint8_t(plain[qsizetype(k)]) << 8 | uint8_t(plain[qsizetype(k + cell.size())]))));
    return cell;
}

// A coast to stand on: open sea from north-east to south-east, where the sun rises, and a beach that is not steep.
// Every wet place of an even net looks west for its shore, and the best of them all is taken.
using Vec = Planet::Vec;
Vec unitOf(const Vec& v) { const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); return {v[0] / l, v[1] / l, v[2] / l}; }
struct Coast { double latitude = 0, longitude = 0, height = 0, score = -1e9, open = 0, trees = 0; };
Vec beside(const Vec& up, double azimuth, double meters) { // clockwise from north
    const Vec east = unitOf(Vec{up[2], 0, -up[0]}), north{up[1] * east[2] - up[2] * east[1], up[2] * east[0] - up[0] * east[2], up[0] * east[1] - up[1] * east[0]};
    const double a = meters / Planet::radius, s = std::sin(azimuth), c = std::cos(azimuth);
    Vec out;
    for (int k = 0; k < 3; ++k) out[k] = up[k] * std::cos(a) + (east[k] * s + north[k] * c) * std::sin(a);
    return unitOf(out);
}
// How much of the view to the sea trees take, from 0 to 1. One close to the eye takes all.
double hidden(const Planet& planet, const Vec& at) {
    std::vector<Planet::Tile> tiles;
    for (int a = 45; a <= 135; a += 30)
        for (const double far : {0., 90., 180.})
            if (const auto tile = Planet::under(beside(at, a * M_PI / 180, far), 1); std::find(tiles.begin(), tiles.end(), tile) == tiles.end()) tiles.push_back(tile);
    double angle = 0;
    const Vec east = unitOf({at[2], 0, -at[0]}), north{at[1] * east[2] - at[2] * east[1], at[2] * east[0] - at[0] * east[2], at[0] * east[1] - at[1] * east[0]};
    for (const auto& tile : tiles) {
        const auto ground = planet.ground(tile, true);
        for (const auto& t : planet.plants(ground)) {
            const Vec p{ground.origin[0] + t.at[0] - at[0] * Planet::radius, ground.origin[1] + t.at[1] - at[1] * Planet::radius, ground.origin[2] + t.at[2] - at[2] * Planet::radius};
            const double x = p[0] * east[0] + p[1] * east[1] + p[2] * east[2], y = p[0] * north[0] + p[1] * north[1] + p[2] * north[2], far = std::hypot(x, y);
            if (far < 6) return 1;
            if (far < 250 && std::abs(std::atan2(y, x)) < M_PI / 4) angle += 5 / far; // a crown is about 5 m wide
        }
    }
    return std::min(1., angle / (M_PI / 2));
}
Coast coastOf(const Planet& planet) {
    const double sea_ = planet.seaLevel(), west = -M_PI / 2;
    const auto over = [&](const Vec& at, double cell) { return planet.height(at, cell) - sea_; };
    constexpr int count = 20000, most = 240; // finer ground takes ten times as long to work out
    std::vector<Vec> wet;
    for (int k = 0; k < count; ++k) {
        const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), turn = k * M_PI * (3 - std::sqrt(5.));
        if (std::abs(y) > .7) continue; // the sun has to rise there all year
        if (const Vec up{r * std::cos(turn), y, r * std::sin(turn)}; over(up, 4096) < 0) wet.push_back(up);
    }
    struct Found { Coast coast; Vec at; };
    std::vector<Found> found;
    for (size_t n = 0; n < std::min(wet.size(), size_t(most)); ++n) {
        Vec sea_side = wet[wet.size() <= most ? n : n * wet.size() / most], land = sea_side;
        bool dry = false;
        for (int k = 0; k < 200 && !dry; ++k) land = beside(sea_side, west, 4000), dry = over(land, 2048) > 0, sea_side = dry ? sea_side : land;
        if (!dry) continue;
        for (double wide = 4000; wide > 4; wide /= 2) { // from the wet side to the dry one
            const auto middle = beside(sea_side, west, wide / 2);
            if (over(middle, std::max(8., wide / 16)) > 0) land = middle;
            else sea_side = middle;
        }
        // Up the beach, until a wave is no danger and the eye sees over the edge.
        double back = 0, high = 0;
        for (; back < 300 && high < 4; back += 20) land = beside(land, west, 20), high = over(land, 8);
        if (high < 4 || high > 12) continue;
        int open = 0, all = 0;
        for (int a = 45; a <= 135; a += 10)
            for (const double far : {back + 60, back + 200, 600., 1500., 4000., 10000.}) open += over(beside(land, a * M_PI / 180, far), std::max(16., far / 40)) < 0, ++all;
        const double north = globe::latitude(land) * 180 / M_PI, share = double(open) / all;
        const double score = 100 * share - back / 10 - .2 * std::abs(std::abs(north) - 25);
        if (over(land, 2) > 2) found.push_back({{north, globe::longitude(land) * 180 / M_PI, planet.height(land, 2), score, share}, land});
    }
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.coast.score > b.coast.score; });
    Coast best;
    for (const auto& one : found) {
        if (one.coast.score <= best.score) break; // trees only make it worse
        auto with = one.coast;
        with.trees = hidden(planet, one.at), with.score -= 100 * with.trees;
        if (with.score > best.score) best = with;
    }
    return best;
}

int shares() {
    constexpr int last = 95;
    struct Row { Vec start{}; Coast coast; double level = 0; };
    std::array<Row, last + 1> rows;
    std::atomic<int> next{1};
    std::vector<std::thread> pool;
    for (int t = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16); t; --t)
        pool.emplace_back([&] {
            for (int p; (p = next++) <= last;) {
                const auto planet = own(p);
                rows[size_t(p)] = {planet.home(), coastOf(planet), planet.seaLevel()};
                std::fprintf(stderr, "%d ", p);
            }
        });
    for (auto& t : pool) t.join();
    // The coast that people know from continents.scene stays.
    rows[usual].coast = {26.2541144, -162.4922130, 5.79, 0, 1, 0};
    std::printf("// Made by tools/heights --shares. Ray's own planet of seed 1 with plates, for each whole percent of sea: where it starts\n"
                "// (Planet::home(), in meters from its middle, along its axes), and a coast with the sea in the east: degrees, and the meters\n"
                "// of the ground there above the zero level. No program without Ray's sources can work these out.\n#pragma once\n#include <algorithm>\n\nnamespace looks {\n"
                "struct Share { double start[3]; double latitude, longitude, height; };\ninline const Share& shareOf(int percent) { // of 1 to %d\n    static constexpr Share all[] = {\n", last);
    for (int p = 1; p <= last; ++p) {
        const auto& r = rows[size_t(p)];
        std::printf("        {{%.17g, %.17g, %.17g}, %.7f, %.7f, %.2f},%s\n", r.start[0], r.start[1], r.start[2], r.coast.latitude, r.coast.longitude, r.coast.height, p % 5 ? "" : (" // " + std::to_string(p)).c_str());
        std::fprintf(stderr, "%2d %%: sea level %.1f m, coast %.2f %.2f, %.0f %% of the view open, trees before %.0f %%\n", p, r.level, r.coast.latitude, r.coast.longitude, 100 * r.coast.open, 100 * r.coast.trees);
    }
    std::printf("    };\n    return all[std::clamp(percent, 1, %d) - 1];\n}\n} // namespace looks\n", last);
    return 0;
}
int seaOf(const QByteArray& file) { // which share a file holds. The first ones did not say it
    const auto at = file.indexOf("\nsea "), data = file.indexOf("\ndata\n");
    return at < 0 || at > data ? usual : file.mid(at + 5, file.indexOf('\n', at + 5) - at - 5).toInt();
}
} // namespace

int main(int count, char** given) {
    const std::string first = count > 1 ? given[1] : "";
    if (count == 2 && first == "--shares") return shares();
    if (count < 3 || count > 4 || (first == "--check" ? count != 3 : first[0] == '-')) return std::fprintf(stderr, "heights FILE COMMIT [PERCENT OF SEA], heights --check FILE, or heights --shares\n"), 2;
    if (first == "--check") {
        QFile in(given[2]);
        const auto file = in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
        const auto old = unpacked(file);
        if (old.size() != size_t(wide) * high) return std::fprintf(stderr, "%s holds no such heights\n", given[2]), 1;
        constexpr int each = 97; // no part of a row, so all longitudes get their turn
        const auto now = cells(seaOf(file), each);
        long other = 0, all = 0;
        for (size_t k = 0; k < now.size(); k += each) other += now[k] != old[k], ++all;
        std::printf("%ld of %ld cells are others now\n", other, all);
        return other != 0;
    }
    const int percent = count == 4 ? QByteArray(given[3]).toInt() : usual;
    if (percent < 0 || percent > 95 || (count == 4 && !percent && std::string(given[3]) != "0")) return std::fprintf(stderr, "the sea takes 0 to 95 percent\n"), 2;
    const auto cell = cells(percent, 1);
    QFile out(QString::fromStdString(first));
    const QByteArray data = "heights 1\nsize 720 360\nsea " + QByteArray::number(percent) + "\nnote Ray's own planet: seed 1" + (percent ? ", plates" : ", no plates and no sea") + "\nray " + QByteArray(given[2]) + "\ndata\n" + packed(cell);
    if (unpacked(data) != cell || !out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.flush()) return std::fprintf(stderr, "%s cannot be written\n", given[1]), 1;
    std::printf("%s: %lld bytes\n", given[1], static_cast<long long>(data.size()));
    return 0;
}
