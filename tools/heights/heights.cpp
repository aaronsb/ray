// heights FILE COMMIT: the ground of Ray's own planet in cells of half a degree, for programs that do not have Ray's
// sources. heights --check FILE looks whether the planet is still the one in the file. README.md has the form.
#include "land/globe.h"
#include "land/planet.h"
#include <QByteArray>
#include <QFile>
#include <algorithm>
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

// As in scenes/planet/continents.scene.
Planet own() {
    PlanetSpec spec;
    spec.seed = 1, spec.landforms = "plates", spec.sea = .71;
    return planetOf(spec);
}
// Meters above the sea, or that the sea is there. Every `each`th cell, the others stay 0.
std::vector<int16_t> cells(int each) {
    const Planet planet = own();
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
                    out[k] = planet.water(up, 8192, false).wet() ? sea : int16_t(std::clamp(std::lround(planet.height(up, 50000) - planet.seaLevel()), -32767l, 32767l));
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
} // namespace

int main(int count, char** given) {
    const std::string first = count > 1 ? given[1] : "";
    if (count != 3 || (first != "--check" && first[0] == '-')) return std::fprintf(stderr, "heights FILE COMMIT, or heights --check FILE\n"), 2;
    if (first == "--check") {
        QFile in(given[2]);
        const auto old = in.open(QIODevice::ReadOnly) ? unpacked(in.readAll()) : std::vector<int16_t>();
        if (old.size() != size_t(wide) * high) return std::fprintf(stderr, "%s holds no such heights\n", given[2]), 1;
        constexpr int each = 97; // no part of a row, so all longitudes get their turn
        const auto now = cells(each);
        long other = 0, all = 0;
        for (size_t k = 0; k < now.size(); k += each) other += now[k] != old[k], ++all;
        std::printf("%ld of %ld cells are others now\n", other, all);
        return other != 0;
    }
    const auto cell = cells(1);
    QFile out(QString::fromStdString(first));
    const QByteArray data = "heights 1\nsize 720 360\nnote Ray's own planet: seed 1, plates, sea .71\nray " + QByteArray(given[2]) + "\ndata\n" + packed(cell);
    if (unpacked(data) != cell || !out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.flush()) return std::fprintf(stderr, "%s cannot be written\n", given[1]), 1;
    std::printf("%s: %lld bytes\n", given[1], static_cast<long long>(data.size()));
    return 0;
}
