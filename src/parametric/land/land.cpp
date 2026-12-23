// Where a formula has a twin in tools/landscape, the twin explains it.
#include "land.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace parametric {
namespace {

double clip(double x, double lo, double hi) { return std::min(std::max(x, lo), hi); }
double step(double a, double b, double x) {
    const double t = clip((x - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}

uint64_t mixed(uint64_t h) {
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9u;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBu;
    return h ^ (h >> 31);
}

// The hash that Python gives a tuple of whole numbers, so that both programs
// make the same land from a seed.
uint64_t tupleHash(std::initializer_list<int64_t> items) {
    constexpr uint64_t p1 = 11400714785074694791u, p2 = 14029467366897019727u, p5 = 2870177450012600261u;
    uint64_t sum = p5;
    for (int64_t item : items) {
        const uint64_t size = (item < 0 ? -uint64_t(item) : uint64_t(item)) % ((uint64_t(1) << 61) - 1);
        uint64_t lane = item < 0 ? -size : size;
        if (lane == ~uint64_t(0)) lane = -uint64_t(2);
        sum += lane * p2;
        sum = (sum << 31 | sum >> 33) * p1;
    }
    sum += items.size() ^ (p5 ^ 3527539u);
    return sum == ~uint64_t(0) ? 1546275796 : sum;
}

// Terrain.band(): detail of one size. All noise comes from here, as a function
// of seed, wave, layer and place. Whoever wraps the land onto a ball puts noise
// in three dimensions here and leaves the rest alone.
//
// The area only says which places will be asked for. It never changes a value,
// since every sum takes the same terms in the same order.
class Band {
  public:
    struct Area { double x0, x1, z0, z1; };
    Band(int64_t seed, double wave, int layer, const Area& a) : scale(2 / wave) {
        i0 = int64_t(std::floor(a.x0 * scale)) - 1, j0 = int64_t(std::floor(a.z0 * scale)) - 1;
        const int n = int(int64_t(std::floor(a.x1 * scale)) + 3 - i0);
        m = int(int64_t(std::floor(a.z1 * scale)) + 3 - j0);
        const uint64_t key = tupleHash({seed, int64_t(wave), layer}) & 0xFFFFFFFFFFFF;
        const int rows = n + 6, wide = m + 6;
        std::vector<double> raw(size_t(rows) * wide), half(size_t(rows) * m);
        for (int i = 0; i < rows; ++i)
            for (int j = 0; j < wide; ++j) {
                const uint64_t h = uint64_t(i0 - 3 + i) * 0x9E3779B97F4A7C15u ^ uint64_t(j0 - 3 + j) * 0xC2B2AE3D27D4EB4Fu ^ key;
                raw[size_t(i) * wide + j] = double(mixed(h)) * 0x1p-63 - 1;
            }
        // What a grid of half as many points shows: halve() and double().
        for (int i = 0; i < rows; ++i)
            for (int j = 0; j < m; ++j) half[size_t(i) * m + j] = smooth(&raw[size_t(i) * wide + j + 3], 1, (j0 + j) & 1);
        values.resize(size_t(n) * m);
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < m; ++j)
                values[size_t(i) * m + j] = raw[size_t(i + 3) * wide + j + 3] - smooth(&half[size_t(i + 3) * m + j], m, (i0 + i) & 1);
    }
    double operator()(double x, double z) const {
        const Spline s(x * scale, i0), t(z * scale, j0);
        double out = 0;
        for (int p = 0; p < 4; ++p) out += s.w[p] * across(s.at + p, t);
        return 4.5 * out;
    }
    // The same for n x n places, x first. Sharing the work of rows and columns
    // is what makes a tile cheap.
    std::vector<double> grid(double x, double z, double step, int n) const {
        std::vector<Spline> s, t;
        for (int k = 0; k < n; ++k) s.emplace_back((x + k * step) * scale, i0), t.emplace_back((z + k * step) * scale, j0);
        const int first = s[0].at, count = s[n - 1].at + 4 - first;
        std::vector<double> rows(size_t(count) * n), out(size_t(n) * n);
        for (int b = 0; b < n; ++b)
            for (int i = 0; i < count; ++i) rows[size_t(b) * count + i] = across(first + i, t[b]);
        for (int b = 0; b < n; ++b)
            for (int a = 0; a < n; ++a) {
                double sum = 0;
                for (int p = 0; p < 4; ++p) sum += s[a].w[p] * rows[size_t(b) * count + s[a].at - first + p];
                out[size_t(b) * n + a] = 4.5 * sum;
            }
        return out;
    }

  private:
    double scale;
    int64_t i0, j0;
    int m;
    std::vector<double> values;
    struct Spline {
        int at;
        double w[4];
        Spline(double u, int64_t first) {
            const double c = std::floor(u), t = u - c;
            at = int(int64_t(c) - first) - 1;
            w[0] = (1 - t) * (1 - t) * (1 - t) / 6;
            w[1] = (3 * t * t * t - 6 * t * t + 4) / 6;
            w[2] = (-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6;
            w[3] = t * t * t / 6;
        }
    };
    double across(int i, const Spline& t) const {
        const double* v = &values[size_t(i) * m + t.at];
        return t.w[0] * v[0] + t.w[1] * v[1] + t.w[2] * v[2] + t.w[3] * v[3];
    }
    static double smooth(const double* a, ptrdiff_t s, bool odd) {
        if (!odd) s = -s; // the weights of even places are mirrored
        return (3 * a[-2 * s] + 9 * a[-s] + 10 * a[0] + 6 * a[s] + 3 * a[2 * s] + a[3 * s]) / 32;
    }
};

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

Land::Cover coverOf(double y, double slope, double wide, double mid, double fine) {
    const double tone = wide * .5 + mid + fine, line = 1350 + 160 * mid + 90 * fine;
    if (y > line + 420 + 350 * std::max(0., slope - .5) && slope < 1.5) return Land::Snow;
    if (slope > 1.05 + .15 * mid || y > line + 260) return tone > 0 ? Land::Rock0 : Land::Rock1;
    if (y > line && slope < .9) return Land::Meadow1;
    if (y < 260 && slope < .25 && wide + .7 * mid > .1) return tone > .9 ? Land::Field : mid > 0 ? Land::Meadow0 : Land::Meadow1;
    if (mid + .8 * fine > 1.9 && y < 900) return Land::Forest3;
    return tone < -.9 ? Land::Forest2 : tone > .9 ? Land::Forest1 : Land::Forest0;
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
bool forested(Land::Cover c) { return c <= Land::Forest3; }

struct Random {
    uint64_t state;
    double uniform(double lo = 0, double hi = 1) {
        return lo + (hi - lo) * (double(mixed(state += 0x9E3779B97F4A7C15u) >> 11) * 0x1p-53);
    }
    double normal(double spread) {
        const double r = std::sqrt(-2 * std::log(1 - uniform()));
        return spread * r * std::cos(2 * M_PI * uniform());
    }
};

// plants.py: how many models, height, crown width and leaf area, and HOMES of
// generate.py: height, wetness, tolerance and how common the species is.
struct Species {
    const char* name;
    int count;
    double stems[4], tallest, slender, width[3], cover;
    int colors[4];
    double tall, wet, minds, common;
};
constexpr int kinds = 9;
constexpr Species species[kinds] = {
    {"douglas-fir", 4, {22, 48, 75, 110}, 62, 1.55, {5.7753, 1.0639, -.0109}, 6.5, {0, 2, 2, 2}, .40, .45, .30, 1},
    {"hemlock", 3, {18, 40, 65}, 50, 1.9, {5.0036, 1.1808, -.0107}, 7, {1, 0, 2}, .45, .65, .22, .8},
    {"redcedar", 3, {25, 60, 100}, 48, 1.35, {8.1993, 1.1134, -.0165}, 6.5, {1, 0, 0}, .12, .85, .20, .8},
    {"ponderosa", 3, {25, 55, 90}, 46, 1.45, {2.3089, 1.1388, -.0089}, 3.2, {3, 0, 0}, .35, .10, .20, .9},
    {"lodgepole", 3, {14, 24, 34}, 28, 4.0, {-1.1994, 1.5154, -.0232}, 3.0, {3, 0, 0}, .70, .25, .20, .8},
    {"subalpine-fir", 3, {12, 26, 42}, 32, 2.7, {3.9629, .6469, 0}, 6, {0, 2, 2}, .92, .55, .22, 1.2},
    {"maple", 3, {20, 45, 70}, 27, 3.2, {10.0915, 1.1139, 0}, 4.5, {3, 5, 4}, .05, .70, .18, .7},
    {"aspen", 3, {10, 20, 32}, 25, 5.0, {2.5515, 1.2029, 0}, 2.8, {5, 4, 4}, .45, .35, .16, .35},
    {"snag", 2, {}, 0, 0, {}, 0, {}, .6, .4, .5, .05}};
constexpr int firstOf[kinds] = {0, 4, 7, 10, 13, 16, 19, 22, 25}, treeModels = 27;
constexpr struct { const char* name; int count, first; } small[] = {{"bush", 3, 27}, {"fern", 2, 30}, {"grass", 3, 32}};

// Patches of generate.place(), 64 to 256 m wide: one for each species, then
// wetness, how closely trees stand, and their age.
constexpr int wetness = 20, closeness = 21, age = 22;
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

// Tries per square meter. Clearings and big trees leave .029 trees of them.
constexpr double tries = .048, undergrowth = .07;
static_assert(int(tries * 128 * 128) <= Land::mostTrees, "every try may become a tree");
double room(int variant) { return 2.2 + 1.3 * variant; }
double crowded(double patch) { return clip(.8 + .8 * patch, .03, 1); }

// How much each species likes a place, as a running sum.
std::array<double, kinds> likes(const Patches& patch, double x, double z, double y, double dx, double dz, Random& random) {
    // The valley tells wetness and height by its shape. Outside, water stays
    // where the ground is flat, and trees grow from the plain to about 1300 m.
    const Valley v(x, z);
    const double lie = v.side * (1 - v.part) + v.part * std::min(1., .3 + .7 * std::hypot(dx, dz));
    const double tall = clip((y - 400) / 240, 0, 1) * (1 - v.part) + v.part * clip((y - 60) / 1250, 0, 1);
    const double wet = clip(.95 - 1.1 * lie + .25 * patch(wetness, x, z, random) + .7 * dz, 0, 1);
    std::array<double, kinds> out;
    double sum = 0;
    for (int k = 0; k < kinds; ++k) {
        const auto& s = species[k];
        const double a = tall - s.tall, b = wet - s.wet;
        out[k] = sum += s.common * std::exp(1.1 * patch(k, x, z, random) - (a * a + b * b) / (2 * s.minds * s.minds));
    }
    return out;
}

// The leaf area of each model over a square meter, if trees() grew a whole
// forest around this place.
std::array<double, treeModels> leavesOf(const Patches& patch, double x, double z, double y, double dx, double dz, Random& random) {
    const double dense = tries * crowded(patch(closeness, x, z, random));
    const auto like = likes(patch, x, z, y, dx, dz, random);
    // The share of trees younger than each border between two models.
    const double old = .5 + .4 * patch(age, x, z, random);
    const auto below = [&](double border) { return .5 * std::erfc((old - border) / (.16 * std::sqrt(2.))); };
    const double t4[] = {0, below(.25), below(.5), below(.75), 1}, t3[] = {0, below(1 / 3.), below(2 / 3.), 1};
    const double t2[] = {0, t4[2], 1};
    std::array<double, treeModels> out;
    double tried[4]{};
    for (int k = 0; k < kinds; ++k) {
        const double* t = species[k].count == 4 ? t4 : species[k].count == 3 ? t3 : t2;
        for (int v = 0; v < species[k].count; ++v)
            tried[v] += out[firstOf[k] + v] = dense * (like[k] - (k ? like[k - 1] : 0)) / like[kinds - 1] * (t[v + 1] - t[v]);
    }
    // Of all tries in one cell of the spacing, the first becomes a tree.
    for (int v = 0; v < 4; ++v)
        if (const double crowd = tried[v] * room(v) * room(v); crowd > 0) tried[v] = (1 - std::exp(-crowd)) / crowd;
    for (int m = 0; m < treeModels; ++m) {
        const auto& model = Land::models()[m];
        out[m] *= tried[model.variant] * model.leaves * (1 + .24 * .24 / 12); // scales are .88 to 1.12
    }
    return out;
}

} // namespace

const std::array<std::array<float, 3>, 11> Land::coverColors{{{.17f, .13f, .07f}, {.040f, .072f, .034f}, {.050f, .082f, .036f},
    {.034f, .060f, .032f}, {.150f, .120f, .035f}, {.27f, .23f, .10f}, {.21f, .21f, .09f}, {.36f, .29f, .13f}, {.25f, .23f, .21f},
    {.18f, .17f, .16f}, {.80f, .83f, .88f}}};
const std::array<std::array<float, 3>, 8> Land::forestColors{{{.050f, .098f, .045f}, {.064f, .112f, .046f}, {.042f, .080f, .040f},
    {.078f, .110f, .042f}, {.36f, .24f, .045f}, {.27f, .27f, .060f}, {.106f, .131f, .045f}, {.185f, .178f, .048f}}};

const std::vector<Land::Model>& Land::models() {
    static const auto list = [] {
        std::vector<Model> out;
        for (const auto& s : species)
            for (int v = 0; v < s.count; ++v) {
                Model m{s.name, v, 0, 0, 0, s.colors[v]};
                if (const double stem = s.stems[v]; stem > 0) {
                    const double d = stem / 100 / .0254, wide = .3048 * (s.width[0] + s.width[1] * d + s.width[2] * d * d);
                    m.height = 1.3 + s.tallest * (1 - std::exp(-s.slender * stem / 100));
                    m.crown = wide / 2;
                    m.leaves = s.cover * M_PI / 4 * wide * wide;
                }
                out.push_back(m);
            }
        for (const auto& s : small)
            for (int v = 0; v < s.count; ++v) out.push_back({s.name, v, 0, 0, 0, 0});
        return out;
    }();
    return list;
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
    std::vector<double> x(count), z(count), high(count), u(count), w(count), peaks(count), carry(count, 1), hills(count), rough(count);
    Band::Area bent{1e30, -1e30, 1e30, -1e30};
    for (size_t k = 0; k < count; ++k) {
        x[k] = x0 + double(k % n) * step_, z[k] = z0 + double(k / n) * step_;
        high[k] = clip(mountains(x[k], z[k], wide[k], mid[k]) + .22 * lift[k], 0, 1);
        u[k] = x[k] + 1500 * bendX[k] + 420 * curlX[k];
        w[k] = z[k] + 1500 * bendZ[k] + 420 * curlZ[k];
        bent = {std::min(bent.x0, u[k]), std::max(bent.x1, u[k]), std::min(bent.z0, w[k]), std::max(bent.z1, w[k])};
        peaks[k] = 950 + 330 * top[k];
    }
    for (double wave = 65536; wave >= 4; wave /= 2) {
        // The weight of a band: none if the mesh cannot show it.
        const double weight = step(1, 2, wave / (4 * cell));
        if (wave <= 8192) {
            const double tall = .115 * std::pow(wave, 1.01);
            const auto ridges = [&](auto&& ridgeAt) {
                for (size_t k = 0; k < count; ++k) {
                    const double ridge = ridgeAt(k);
                    peaks[k] += tall * carry[k] * (ridge - .30);
                    carry[k] = clip(carry[k] * (.35 + 1.25 * ridge), 0, 1.2);
                }
            };
            if (weight > 0) {
                const Band noise(seed, wave, 3, bent);
                ridges([&](size_t k) {
                    return .42 + weight * (std::pow(1 - std::min(1., .62 * std::abs(noise(u[k], w[k]))), 1.6) - .42);
                });
            } else ridges([](size_t) { return .42; });
        }
        if (wave <= 4096 && weight > 0) {
            const auto noise = band(wave, 0);
            const double a = .013 * std::pow(wave, .97) * weight, b = wave <= 256 ? .05 * std::pow(wave, .92) * weight : 0;
            for (size_t k = 0; k < count; ++k) hills[k] += a * noise[k], rough[k] += b * noise[k];
        }
    }
    std::vector<double> y(count);
    for (size_t k = 0; k < count; ++k) {
        const Valley v(x[k], z[k]);
        const double world = 40 + 1.2 * hills[k] * (1 - .6 * high[k]) + std::pow(high[k], 1.2) * std::max(peaks[k], 0.);
        const double valley = 420 + 190 * v.side + .045 * clip(z[k], -4000, 1500) + (.15 + .85 * v.side) * rough[k];
        y[k] = valley * (1 - v.part) + world * v.part;
    }
    return y;
}

double Land::height(double x, double z, double cell) const { return heights(x, z, 0, 1, cell)[0]; }

std::vector<float> Land::grid(double west, double north, double cell, int n) const {
    const auto y = heights(west, north, cell, n, cell);
    return {y.begin(), y.end()};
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
                const auto like = likes(patch, x, z, mix(at), dx, dz, random);
                const double pick = random.uniform() * like[kinds - 1];
                const int s = std::min(int(std::upper_bound(like.begin(), like.end(), pick) - like.begin()), kinds - 1);
                // Trees of one age stand together, with some younger ones among them.
                const double old = clip(.5 + .4 * patch(age, x, z, random) + random.normal(.16), 0, .999);
                const int variant = int(old * species[s].count);
                // Big trees keep others at a distance.
                bool& full = taken[variant][size_t(int(b / room(variant))) * 60 + size_t(int(a / room(variant)))];
                if (full) continue;
                full = true;
                out.push_back({uint32_t(firstOf[s] + variant), x, z, random.uniform(.88, 1.12), random.uniform(0, 360)});
            }
        }
    return out;
}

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
    Random random{tupleHash({seed, tile.face, tile.level, tile.x, tile.z, 8})};
    for (int k = 0; k < int(undergrowth * size * size); ++k) {
        const double a = random.uniform(0, size), b = random.uniform(0, size), x = west + a, z = north + b;
        const Cover cover = ground.cover[size_t(int(b / tile.cell())) * cells + size_t(int(a / tile.cell()))];
        const bool open = cover == Meadow0 || cover == Meadow1 || cover == Field;
        if (!forested(cover) && !open) continue;
        const double shade = .55 * wide(x, z) + .4 * mid(x, z) + random.normal(.4);
        const auto& kind = small[open || shade < 0 || random.uniform() < .3 ? 2 : random.uniform() < .6 ? 1 : 0];
        const int variant = int(random.uniform(0, kind.count));
        const double scale = random.uniform(.7, 1.4);
        add(uint32_t(kind.first + variant), x, z, scale, random.uniform(0, 360));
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
            // A narrow top on a wider middle and foot.
            if (high > 0)
                for (const auto& [up, wide, tall, share] :
                     {std::array{.84, .30, .085, .16}, {.60, .58, .115, .40}, {.36, .72, .105, .44}}) {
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
            auto grown = leavesOf(patch, x, z, y, dx, dz, random);
            for (int k = 1; k < samples; ++k) {
                const double a = west + (i + random.uniform()) * c, b = north + (j + random.uniform()) * c;
                const auto more = leavesOf(patch, a, b, y, dx, dz, random);
                for (int m = 0; m < treeModels; ++m) grown[m] += more[m];
            }
            double leaves = 0, high = 0, share[6]{};
            for (int m = 0; m < treeModels; ++m) {
                const auto& model = models()[m];
                leaves += grown[m], high += grown[m] * model.height, share[model.color] += grown[m];
            }
            // Pick a color by chance, so that many stands look like the trees
            // on average. Mixed colors keep a wide stand from turning gold as
            // a whole for the few gold trees in it.
            const double gold = (share[4] + share[5]) / leaves, pick = random.uniform();
            const auto either = [&](int from, int to) {
                double sum = 0;
                const double left = random.uniform() * std::accumulate(share + from, share + to, 0.);
                for (int k = from; k < to; ++k)
                    if ((sum += share[k]) > left) return k;
                return to - 1;
            };
            const int color = gold < .2 ? (pick < gold / .2 ? 6 : either(0, 4))
                            : gold < .5 ? (pick < (gold - .2) / .3 ? 7 : 6)
                                        : (pick < (gold - .5) / .5 ? either(4, 6) : 7);
            // Stands of several trees differ less in height than single trees.
            high = std::max(6., high / leaves + random.normal(5.5 / std::sqrt(std::max(1., c / 12))));
            const double wide = .46 * .46 * c * c, tall = .24 * .24 * high * high;
            // A stand leans with its slope, or it would stick out of the hill.
            out.push_back({{float(x), float(y + .52 * high), float(z)},
                           {float(wide), float(wide * dx), 0, float(tall + wide * (dx * dx + dz * dz)), float(wide * dz), float(wide)},
                           float(leaves / samples * c * c), float(color + 1)});
        }
    return out;
}

} // namespace parametric
