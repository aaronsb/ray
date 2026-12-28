// Where a formula has a twin in tools/landscape, the twin explains it.
#include "rules.h"

namespace parametric {
using namespace rules;
namespace {

// The valley around the origin: how far up its sides a place is, and how much
// the land outside has taken over, both 0 to 1.
struct Valley {
    double side, part;
    Valley(double x, double z) {
        const double bend = 70 * std::sin(z / 200 + .6);
        side = step(30, 430, std::abs(x - bend));
        part = step(650, 4200, std::hypot(x, z < 0 ? .55 * z : z));
    }
    bool river() const { return side <= .004 && part <= 0; } // nothing grows in its bed
};

// Where mountains rise: beyond a plain to the north, and to the sides.
double mountains(double x, double z, double wide, double mid) {
    const double north = -z / 1000;
    return step(24, 52, north + 5 * wide) + .75 * step(9, 24, std::abs(x) / 1000 - .25 * north + 4 * mid);
}

// cover() for n x n cells of the size c, from heights at their corners that
// are `row` apart.
std::vector<Land::Cover> covers(int64_t seed, const double* y, int row, double x, double z, double c, int n) {
    const Band::Area area{x, x + n * c, z, z + n * c};
    const auto band = [&](double wave, int layer) { return Band(seed, wave, layer, area).grid(x + c / 2, z + c / 2, c, n); };
    const auto wide = band(4096, 11), mid = band(1024, 12);
    // Bands smaller than a cell would only make it flicker.
    const auto fine = c <= 64 ? band(256, 13) : std::vector<double>(size_t(n) * n);
    std::vector<Land::Cover> out(size_t(n) * n);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const double *a = y + size_t(j) * row + i, *b = a + row;
            const double dx = (a[1] + b[1] - a[0] - b[0]) / (2 * c), dz = (b[0] + b[1] - a[0] - a[1]) / (2 * c);
            const size_t k = size_t(j) * n + i;
            out[k] = coverOf((a[0] + a[1] + b[0] + b[1]) / 4, std::hypot(dx, dz), wide[k], mid[k], fine[k]);
        }
    return out;
}

// Patches of the forest, 64 to 256 m wide.
class Patches {
  public:
    Patches(int64_t seed, const Band::Area& a, double cell) {
        for (int k = 0; k < kinds + 3; ++k)
            for (double wave : {256., 64.}) {
                // Places further apart than a patch find values that have
                // nothing to do with each other. Chance gives the same mix.
                if (wave < cell) continue;
                bands.emplace_back(seed, wave, 20 + (k < kinds ? k : k + wetness - kinds), a);
            }
        each = int(bands.size()) / (kinds + 3);
    }
    double operator()(int k, double x, double z, Random& random) const {
        const Band* band = bands.data() + (k < kinds ? k : k + kinds - wetness) * each;
        double out = 0;
        for (int w = 0; w < 2; ++w)
            out += (w ? .4 : .55) * (w < each ? band[w](x, z) : 2.315 * (random.uniform() + random.uniform() - 1));
        return out;
    }

  private:
    std::vector<Band> bands;
    int each;
};

// The valley tells wetness and height by its shape. Outside, water stays where
// the ground is flat, and trees grow from the plain to about 1300 m.
Site siteOf(double x, double z, double y, double dx, double dz) {
    const Valley v(x, z);
    return {clip((y - 400) / 240, 0, 1) * (1 - v.part) + v.part * clip((y - 60) / 1250, 0, 1),
            v.side * (1 - v.part) + v.part * std::min(1., .3 + .7 * std::hypot(dx, dz)), dz};
}

} // namespace

const std::array<std::array<float, 3>, 11> Land::coverColors{{{.17f, .13f, .07f}, {.040f, .072f, .034f}, {.050f, .082f, .036f},
    {.034f, .060f, .032f}, {.150f, .120f, .035f}, {.27f, .23f, .10f}, {.21f, .21f, .09f}, {.36f, .29f, .13f}, {.25f, .23f, .21f},
    {.18f, .17f, .16f}, {.80f, .83f, .88f}}};
const std::array<std::array<float, 3>, 8> Land::forestColors{{{.137f, .165f, .085f}, {.123f, .184f, .081f}, {.093f, .134f, .084f},
    {.185f, .240f, .085f}, {.442f, .288f, .090f}, {.313f, .303f, .088f}, {.167f, .184f, .085f}, {.235f, .215f, .086f}}};

const std::vector<Land::Model>& Land::models(bool layered, bool meadow) {
    static const auto list = [] {
        std::vector<Model> out;
        for (const auto& s : species)
            for (int v = 0; v < s.count; ++v) {
                Model m{s.name, v, 0, 0, 0, s.colors[v]};
                if (const double stem = s.stems[v]; stem > 0) {
                    const double d = stem / 100 / .0254, wide = .3048 * (s.width[0] + s.width[1] * d + s.width[2] * d * d);
                    m.height = 1.3 + s.tallest * (1 - std::exp(-s.slender * stem / 100));
                    m.crown = wide / 2, m.trunk = stem / 200;
                    m.leaves = s.cover * M_PI / 4 * wide * wide;
                } else
                    m.trunk = .2;
                out.push_back(m);
            }
        for (const auto& s : small)
            for (int v = 0; v < s.count; ++v) out.push_back({s.name, v, 0, 0, 0, 0});
        return out;
    }();
    // Preserve the legacy indices and resource list in ordinary scenes.
    static const auto extended = [] {
        auto out = list;
        for (int v = 0; v < 3; ++v) out.push_back({"sward", v, 0, 0, 0, 0});
        return out;
    }();
    static const auto stands = [] {
        auto out = extended;
        for (const char* name : {"meadow", "tall-grass"})
            for (int v = 0; v < 3; ++v) out.push_back({name, v, 0, 0, 0, 0, 0, true});
        return out;
    }();
    if (!layered) return list;
    return meadow ? stands : extended;
}

double Land::Ground::at(double x, double z) const {
    const double c = tile.cell(), u = (x - tile.west()) / c, w = (z - tile.north()) / c;
    const int i = int(clip(std::floor(u), 0, cells - 1)), j = int(clip(std::floor(w), 0, cells - 1));
    const double f = u - i, g = w - j;
    const float *a = &height[size_t(j) * (cells + 1) + i], *b = a + cells + 1;
    return f > g ? a[0] + f * (double(a[1]) - a[0]) + g * (double(b[1]) - a[1])
                 : a[0] + g * (double(b[0]) - a[0]) + f * (double(b[1]) - b[0]);
}

// Terrain.height() at n x n places, x first.
std::vector<double> Land::heights(double x0, double z0, double step_, int n, double cell) const {
    const size_t count = size_t(n) * n;
    const Band::Area area{x0, x0 + (n - 1) * step_, z0, z0 + (n - 1) * step_};
    const auto band = [&](double wave, int layer) { return Band(seed, wave, layer, area).grid(x0, z0, step_, n); };
    const auto wide = band(32768, 1), mid = band(16384, 1), lift = band(32768, 2), top = band(16384, 6);
    const auto bendX = band(8192, 4), bendZ = band(8192, 5), curlX = band(2048, 4), curlZ = band(2048, 5);
    std::vector<double> x(count), z(count), high(count), u(count), w(count), peaks(count);
    Band::Area bent{1e30, -1e30, 1e30, -1e30};
    for (size_t k = 0; k < count; ++k) {
        x[k] = x0 + double(k % n) * step_, z[k] = z0 + double(k / n) * step_;
        high[k] = clip(mountains(x[k], z[k], wide[k], mid[k]) + .22 * lift[k], 0, 1);
        u[k] = x[k] + 1500 * bendX[k] + 420 * curlX[k];
        w[k] = z[k] + 1500 * bendZ[k] + 420 * curlZ[k];
        bent = {std::min(bent.x0, u[k]), std::max(bent.x1, u[k]), std::min(bent.z0, w[k]), std::max(bent.z1, w[k])};
        peaks[k] = 950 + 330 * top[k];
    }
    const auto ridges = [&](double wave, int layer) {
        const Band noise(seed, wave, layer, bent);
        std::vector<double> out(count);
        for (size_t k = 0; k < count; ++k) out[k] = noise(u[k], w[k]);
        return out;
    };
    const Relief r = relief(cell, 0, std::move(peaks), ridges, band);
    std::vector<double> y(count);
    for (size_t k = 0; k < count; ++k) {
        const Valley v(x[k], z[k]);
        const double world = 40 + 1.2 * r.hills[k] * (1 - .6 * high[k]) + std::pow(high[k], 1.2) * std::max(r.peaks[k], 0.);
        const double valley = 420 + 190 * v.side + .045 * clip(z[k], -4000, 1500) + (.15 + .85 * v.side) * r.rough[k];
        y[k] = valley * (1 - v.part) + world * v.part;
    }
    return y;
}

double Land::height(double x, double z, double cell) const { return heights(x, z, 0, 1, cell)[0]; }

std::vector<float> Land::grid(double west, double north, double cell, int n) const {
    const auto y = heights(west, north, cell, n, cell);
    return {y.begin(), y.end()};
}

// The boxes of the clearing that reach into a tile.
Clearing::Near Land::clear(const Tile& tile) const {
    if (!clearing) return {};
    const double half = tile.size() / 2;
    return clearing->around(tile.west() + half, tile.north() + half, half + 1);
}
static std::array<std::array<double, 2>, 4> corners(const Land::Tile& t, int i, int j) {
    const double c = t.cell(), x = t.west() + i * c, z = t.north() + j * c;
    return {{{x, z}, {x + c, z}, {x, z + c}, {x + c, z + c}}};
}

Land::Ground Land::ground(const Tile& tile, bool trees) const {
    // One more point on each side gives slopes that both neighbors agree on.
    constexpr int n = cells + 1, row = n + 2;
    const double c = tile.cell(), x = tile.west(), z = tile.north();
    const auto y = heights(x - c, z - c, c, row, c);
    Ground out{tile, {}, {}, covers(seed, &y[row + 1], row, x, z, c, cells)};
    out.height.reserve(n * n), out.normal.reserve(n * n);
    for (int j = 1; j <= n; ++j)
        for (int i = 1; i <= n; ++i) {
            const double* a = &y[size_t(j) * row + i];
            const double dx = (a[1] - a[-1]) / (2 * c), dz = (a[row] - a[-row]) / (2 * c), size = std::sqrt(1 + dx * dx + dz * dz);
            out.height.push_back(float(a[0]));
            out.normal.push_back({float(-dx / size), float(1 / size), float(-dz / size)});
        }
    // The river bed looks alike from near and far.
    for (int j = 0; j < cells; ++j)
        for (int i = 0; i < cells; ++i) {
            auto& kind = out.cover[size_t(j) * cells + i];
            if (forested(kind) && (trees || Valley(x + (i + .5) * c, z + (j + .5) * c).river())) kind = Soil;
        }
    // From afar the ground has the color of its forest. In a clearing it is
    // soil, as it is close by.
    if (const auto around = clear(tile); !trees && around)
        for (int j = 0; j < cells; ++j)
            for (int i = 0; i < cells; ++i)
                if (auto& kind = out.cover[size_t(j) * cells + i]; forested(kind) && Remains(*around, corners(tile, i, j)).share < .5) kind = Soil;
    return out;
}

// The trees of a tile of level 0 to 2. They come from tiles of level 0 and
// from ground with cells of 8 m, so that every level finds the same ones.
std::vector<Land::Tree> Land::trees(const Tile& tile) const {
    constexpr double c = 8, size = 128;
    const double west = tile.west(), north = tile.north();
    const int n = 16 << tile.level, row = n + 3;
    const auto y = heights(west - c, north - c, c, row, c);
    const auto kind = covers(seed, &y[row + 1], row, west, north, c, n);
    const Patches patch(seed, {west, west + tile.size(), north, north + tile.size()}, 0);
    const auto around = clear(tile);
    std::vector<Tree> out;
    const int span = 1 << tile.level;
    for (int tz = 0; tz < span; ++tz)
        for (int tx = 0; tx < span; ++tx) {
            const Tile home{tile.face, 0, tile.x * span + tx, tile.z * span + tz};
            Random random{tupleHash({seed, home.face, home.level, home.x, home.z, 7})};
            std::array<std::array<bool, 60 * 60>, 4> taken{};
            for (int k = 0; k < int(tries * size * size); ++k) {
                const double a = random.uniform(0, size), b = random.uniform(0, size), x = home.west() + a, z = home.north() + b;
                const double keep = random.uniform(), u = (x - west) / c, w = (z - north) / c;
                const int i = std::min(int(u), n - 1), j = std::min(int(w), n - 1);
                if (!forested(kind[size_t(j) * n + i]) || keep >= crowded(patch(closeness, x, z, random))) continue;
                if (Valley(x, z).river()) continue;
                const auto at = [&](int i, int j) { return y[size_t(j + 1) * row + i + 1]; };
                const auto mix = [&](auto&& f) {
                    const double s = u - i, t = w - j;
                    return (f(i, j) * (1 - s) + f(i + 1, j) * s) * (1 - t) + (f(i, j + 1) * (1 - s) + f(i + 1, j + 1) * s) * t;
                };
                const double dx = mix([&](int i, int j) { return (at(i + 1, j) - at(i - 1, j)) / (2 * c); });
                const double dz = mix([&](int i, int j) { return (at(i, j + 1) - at(i, j - 1)) / (2 * c); });
                const auto [s, variant] = pickTree([&](int kind, Random& r) { return patch(kind, x, z, r); }, siteOf(x, z, mix(at), dx, dz), random);
                // Big trees keep others at a distance.
                bool& full = taken[variant][size_t(int(b / room(variant))) * 60 + size_t(int(a / room(variant)))];
                if (full) continue;
                full = true;
                const Tree tree{uint32_t(firstOf[s] + variant), x, z, random.uniform(.88, 1.12), random.uniform(0, 360)};
                if (!around || !around->holds(x, z)) out.push_back(tree); // asked last, so nothing changes for the others
            }
        }
    return out;
}

static_assert(int(tries * 128 * 128) <= Land::mostTrees, "every try may become a tree");

std::vector<Land::Plant> Land::plants(const Ground& ground) const {
    const Tile& tile = ground.tile;
    std::vector<Plant> out;
    const auto add = [&](uint32_t model, double x, double z, double scale, double turn) {
        out.push_back({model, float(x), float(ground.at(x, z) - .1), float(z), float(scale), float(turn)});
    };
    for (const auto& t : trees(tile)) add(t.model, t.x, t.z, t.scale, t.turn);
    const double west = tile.west(), north = tile.north(), size = tile.size();
    const Band::Area area{west, west + size, north, north + size};
    const Band wide(seed, 256, 20 + closeness, area), mid(seed, 64, 20 + closeness, area);
    const auto around = clear(tile);
    Random random{tupleHash({seed, tile.face, tile.level, tile.x, tile.z, 8})};
    for (int k = 0; k < int(undergrowth * size * size); ++k) {
        const double a = random.uniform(0, size), b = random.uniform(0, size), x = west + a, z = north + b;
        const Cover cover = ground.cover[size_t(int(b / tile.cell())) * cells + size_t(int(a / tile.cell()))];
        const bool open = cover == Meadow0 || cover == Meadow1 || cover == Field;
        if (!forested(cover) && !open) continue;
        const double shade = .55 * wide(x, z) + .4 * mid(x, z) + random.normal(.4);
        const auto [model, scale] = pickSprout(shade, open, random);
        const double turn = random.uniform(0, 360);
        if (!around || !around->holds(x, z)) add(model, x, z, scale, turn);
    }
    return out;
}

std::vector<Land::Gaussian> Land::forest(const Ground& ground) const {
    const Tile& tile = ground.tile;
    std::vector<Gaussian> out;
    if (tile.level <= 2) {
        for (const auto& t : trees(tile)) {
            const auto& m = models()[t.model];
            const double high = m.height * t.scale, crown = m.crown * t.scale, y = ground.at(t.x, t.z);
            if (high > 0)
                for (const auto& [up, wide, tall, share] : treeParts) {
                    const float across = float(wide * wide * crown * crown), along = float(tall * tall * high * high);
                    out.push_back({{float(t.x), float(y + up * high), float(t.z)}, {across, 0, 0, along, 0, across},
                                   float(share * m.leaves * t.scale * t.scale), float(m.color + 1)});
                }
        }
        return out;
    }
    // A stand is what trees() would grow around it, on average.
    const double c = tile.cell(), west = tile.west(), north = tile.north();
    const Patches patch(seed, {west, west + tile.size(), north, north + tile.size()}, c);
    const auto around = clear(tile);
    const int samples = c > 32 ? 4 : 1; // wide stands hold many patches
    Random random{tupleHash({seed, tile.face, tile.level, tile.x, tile.z, 9})};
    for (int j = 0; j < cells; ++j)
        for (int i = 0; i < cells; ++i) {
            if (!forested(ground.cover[size_t(j) * cells + i])) continue;
            const double x = west + (i + random.uniform(.08, .92)) * c, z = north + (j + random.uniform(.08, .92)) * c;
            if (Valley(x, z).river()) continue;
            const double y = ground.at(x, z);
            const auto& normal = ground.normal[size_t(j) * (cells + 1) + i];
            const double dx = -normal[0] / normal[1], dz = -normal[2] / normal[1];
            const auto leaves = [&](double x, double z) {
                return leavesOf([&](int kind, Random& r) { return patch(kind, x, z, r); }, siteOf(x, z, y, dx, dz), random);
            };
            auto grown = leaves(x, z);
            for (int k = 1; k < samples; ++k) {
                const double a = west + (i + random.uniform()) * c, b = north + (j + random.uniform()) * c;
                const auto more = leaves(a, b);
                for (int m = 0; m < treeModels; ++m) grown[m] += more[m];
            }
            const auto [area, high, color] = standOf(grown, c, random);
            const double wide = .46 * .46 * c * c, tall = .24 * .24 * high * high;
            // A stand leans with its slope, or it would stick out of the hill.
            const auto stand = [&, area = area, high = high, color = color](double x, double z, double y, double along, double across, double share) {
                out.push_back({{float(x), float(y + .52 * high), float(z)},
                               {float(wide * along), float(wide * along * dx), 0, float(tall + wide * (along * (dx * dx) + across * (dz * dz))), float(wide * across * dz), float(wide * across)},
                               float(area / samples * c * c * share), float(color + 1)});
            };
            const auto left = !around ? Remains() : Remains(*around, corners(tile, i, j));
            if (left.whole) stand(x, z, y, 1, 1, 1);
            // A whole cell has a spread of 1/12, and stands reach a little further.
            for (int k = 0; k < left.count; ++k) {
                const auto& p = left.part[k];
                const double a = west + (i + p.s) * c, b = north + (j + p.t) * c;
                stand(a, b, ground.at(a, b), 12 * p.ss, 12 * p.tt, p.share);
            }
        }
    return out;
}

} // namespace parametric
