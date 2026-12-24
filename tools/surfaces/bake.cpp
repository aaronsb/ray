// Bakes texture sets from pictures of grain, by Omar. Released under the MIT
// license. Distances in the layout are in texels. The maps repeat on all sides.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <QImage>
#include <cstring>
#include <stdexcept>
#include <vector>

using namespace std;
using RGB = array<double, 3>;
double linear(double t) { return t <= .04045 ? t / 12.92 : pow((t + .055) / 1.055, 2.4); }
constexpr int N = 2048;
constexpr double mix(double a, double b, double t) { return a + (b - a) * t; }
double smooth(double t) {
    t = clamp(t, 0., 1.);
    return t * t * (3 - 2 * t);
}

double randomValue(uint32_t n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    n ^= n >> 16;
    return (n / 2147483648.) - 1;
}

// Wrap the noise lattice too, including at the corners of the tile.
double noise(double x, double y, int step, unsigned seed) {
    x /= step;
    y /= step;
    int i = floor(x), j = floor(y);
    auto at = [=](int u, int v) {
        int mask = N / step - 1;
        return randomValue((u & mask) + N * (v & mask) + seed * 1919191u);
    };
    double a = smooth(x - i), b = smooth(y - j);
    return mix(mix(at(i, j), at(i + 1, j), a), mix(at(i, j + 1), at(i + 1, j + 1), a), b);
}

struct Sample {
    int w, h;
    vector<uint8_t> pixels;
    explicit Sample(const char *path) {
        const auto image = QImage(QString::fromLocal8Bit(path)).convertToFormat(QImage::Format_RGB888);
        if (image.isNull())
            throw runtime_error(string("Cannot read ") + path);
        w = image.width();
        h = image.height();
        pixels.resize(size_t(3) * w * h);
        for (int y = 0; y < h; y++)
            memcpy(&pixels[size_t(3) * w * y], image.constScanLine(y), size_t(3) * w);
    }
    RGB stone(int id, double dx, double dy) const {
        // Each stone draws from an interior patch. Its ends can cross tile edges.
        auto rng = [id](int k) { return randomValue(71 * id + k); };
        double u = w * 0.5 + (w * 0.5 - 420) * rng(1) + dx * (rng(2) < 0 ? -1 : 1);
        double v = h * 0.5 + (h * 0.5 - 200) * rng(3) + dy * (rng(4) < 0 ? -1 : 1);
        return at(u, v);
    }
    RGB at(double u, double v) const {
        if (u < 0 || v < 0 || u >= w - 1 || v >= h - 1)
            throw runtime_error("Sample too small");
        int index = (int(v) * w + int(u)) * 3;
        RGB result;
        for (int c = 0; c < 3; c++) {
            const auto *p = &pixels[index + c];
            double a = u - int(u);
            result[c] = mix(mix(p[0], p[3], a), mix(p[3 * w], p[3 * w + 3], a), v - int(v));
        }
        return result;
    }
};

struct Block {
    int id;
    double dx, dy, edge;
};

Block layout(double x, double y) {
    // Stagger both ends of the last course against the first.
    static const int beds[] = {0, 276, 580, 864, 1150, 1472, 1740, N};
    static const int joints[][4] = {{70, 555, 1100, 1570},  {335, 840, 1370, 1860},
                                    {142, 656, 1139, 1642}, {400, 891, 1371, 1931},
                                    {94, 536, 1092, 1630},  {264, 743, 1271, 1808},
                                    {465, 973, 1445, 1982}};
    double yWarp = 1.8 * noise(x, y, 128, 9) + 0.9 * noise(x, y, 32, 4) + 0.5 * noise(x, y, 8, 3);
    double xWarp = 2.1 * noise(x, y, 128, 8) + 1.2 * noise(x, y, 32, 5) + 0.6 * noise(x, y, 8, 2);
    double v = y + yWarp;
    v -= N * floor(v / N);
    int row = upper_bound(begin(beds), end(beds), v) - beds - 1;
    const auto &r = joints[row];
    double u = x + xWarp;
    u -= N * floor((u - r[0]) / N);
    int col = upper_bound(begin(r), end(r), u) - r - 1;
    int left = r[col], right = col == 3 ? r[0] + N : r[col + 1];
    double a = min(u - left, right - u), b = min(v - beds[row], beds[row + 1] - v);
    // Rounded corners, with small losses along the arrises.
    double radius = 11 + 7 * noise(x, y, 32, 34);
    double d = min(a, b);
    if (max(a, b) < radius)
        d = radius - hypot(radius - a, radius - b);
    double chips =
        max(0., noise(x, y, 16, 71) + .55 * noise(x, y, 8, 6) + .33 * noise(x, y, 4, 17) - .44);
    d -= 7 * chips * chips + 1.4 * noise(x, y, 4, 25) + .76 * noise(x, y, 2, 29);
    return {row * 4 + col + 1, u - (left + right) * .5 - xWarp,
            v - (beds[row] + beds[row + 1]) * .5 - yWarp, d};
}

struct Material {
    RGB color;
    double mm, rough;
    int id = 0;
};

Material material(const Sample &source, double x, double y) {
    const auto [id, dx, dy, edge] = layout(x, y);
    auto rng = [id = id](int k) { return randomValue(71 * id + k); };
    auto band = [=](int step, int seed) { return noise(x, y, step, seed); };
    RGB face = source.stone(id, dx, dy);
    double grain = (face[1] - 202) / 40.;
    double pit = max(0., -grain - .48);
    double cloud = band(128, 39) + .62 * band(64, 31) + .38 * band(32, 32);
    double wear = band(16, 37) + .64 * band(8, 2) + .46 * band(4, 11);
    double grit = band(2, 48) + .65 * band(1, 51);
    double variation = 7 * rng(8) + 4.5 * cloud + 2.2 * wear;
    double warmth = 5 * rng(10) + 2 * cloud;
    double fraction = smooth((edge - 3.4) / 2.3);
    double lip = smooth((edge - 3.2) / (7 + 3 * band(16, 26)));
    double dust = 8 * cloud + 10 * wear + 18 * grit;
    RGB mortar = {176 + dust, 166 + dust, 148 + dust};
    RGB tint = {211 + warmth, 199., 178 - warmth};
    constexpr RGB mean = {218, 202, 176};
    for (int c = 0; c < 3; c++) {
        double stone = tint[c] + variation + .82 * (face[c] - mean[c]) + 3 * grit;
        face[c] = mix(mortar[c], stone, fraction);
    }

    // Set the large-scale relief from geometry. Only the fine grain and pits
    // follow the source pigment, so a paler block need not protrude.
    double bed = 2.45 + .54 * cloud + .44 * wear + .29 * grit;
    double top =
        8.6 + 1.28 * rng(11) + .59 * cloud + .24 * wear + .14 * grain - .53 * pit + .055 * grit;
    double mm = mix(bed, top, lip) + fraction * (1 - lip) * (.33 * wear + .16 * grit);
    double rough = mix(.91 + .035 * grit,
                       .762 + .041 * rng(12) - .065 * grain + .023 * wear + .019 * grit, lip);
    return {face, mm, rough, fraction >= .5 ? id : 0};
}

void save(const string &path, const vector<uint8_t> &data, int channels, int bits) {
    // Qt keeps 16 bits in the order of the machine, the maps have the high byte first.
    vector<uint8_t> own;
    if (bits == 16) {
        own.resize(data.size());
        for (size_t i = 0; i < data.size(); i += 2) {
            const uint16_t value = data[i] << 8 | data[i + 1];
            memcpy(&own[i], &value, 2);
        }
    }
    const QImage image((bits == 16 ? own : data).data(), N, N, N * channels * (bits / 8),
                       channels == 3  ? QImage::Format_RGB888
                       : bits == 16 ? QImage::Format_Grayscale16
                                    : QImage::Format_Grayscale8);
    if (!image.save(QString::fromStdString(path), "PNG"))
        throw runtime_error("Cannot write " + path);
}

#include "finishes.h"
#include "tiles.h"

// A recipe: how to make a texel, where the pattern starts, how deep it is in
// mm, and how many pieces it numbers.
struct Recipe {
    Material (*make)(const Sample &, double, double);
    double x, y, depth;
    int pieces;
};
const map<string, Recipe> recipes{{"ashlar", {material, 217.5, 145.5, 12, 28}}, {"rooftile", {clay, 51.5, 65.5, 20, 160}},
                                  {"plaster", {plaster, .5, .5, 6, 0}},         {"stone", {cut, .5, .5, 3, 0}},
                                  {"slabs", {slabs, 77.5, 90.5, 5, 12}},        {"oak", {oak, .5, .5, 1, 0}}};

void bake(const string &kind, const char *grain, const string &out) {
    const auto found = recipes.find(kind);
    if (found == recipes.end())
        throw invalid_argument("Unknown recipe " + kind);
    const Recipe &r = found->second;
    Sample source(grain);
    filesystem::create_directories(out);
    Maps maps(r.depth);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x)
            maps.put(y * N + x, r.make(source, x + r.x, y + r.y));
    if (r.pieces)
        maps.neutralize(out, r.pieces);
    maps.write(out, r.pieces != 0);
}

int main(int argc, char **argv) try {
    if (argc != 4)
        throw invalid_argument("Usage: bake_surfaces RECIPE GRAIN.png FOLDER");
    bake(argv[1], argv[2], argv[3]);
} catch (const exception &e) {
    fprintf(stderr, "Bake failed (%s)\n", e.what());
    return 1;
}
