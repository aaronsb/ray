#pragma once
// What the flat land and the planet have in common: noise in bands, and the
// rules for ground cover and plants. Where a formula has a twin in
// tools/landscape, the twin explains it.
#include "land.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace parametric::rules {

inline double clip(double x, double lo, double hi) { return std::min(std::max(x, lo), hi); }
inline double step(double a, double b, double x) {
    const double t = clip((x - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}

inline uint64_t mixed(uint64_t h) {
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9u;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBu;
    return h ^ (h >> 31);
}

// The hash that Python gives a tuple of whole numbers, so that both programs
// make the same land from a seed.
inline uint64_t tupleHash(std::initializer_list<int64_t> items) {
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
// of seed, wave, layer and place. On a ball, each face of the cube has its own,
// and planet.cpp blends them.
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
    // The same up to rounding, four additions at a time. The flat land keeps
    // the order that its files were made with.
    double quick(double x, double z) const {
        double out = 0;
        const double one = 1;
        const int first = 0;
        add(&x, &z, &one, &first, 1, &out);
        return out;
    }
    // For many places: adds the noise, times a weight, to out[to[k]]. Places
    // without a weight may lie outside the area.
    void add(const double* x, const double* z, const double* weight, const int* to, size_t count, double* out) const {
        for (size_t k0 = 0; k0 < count; k0 += 4) {
            const size_t n = std::min(size_t(4), count - k0);
            const Splines s(x + k0, n, scale, double(i0) + 1), t(z + k0, n, scale, double(j0) + 1);
            for (size_t k = 0; k < n; ++k) {
                if (weight[k0 + k] <= 0) continue;
                const double* v = &values[size_t(s.at[k]) * m + t.at[k]];
                const Four rows = s.w[0][k] * four(v) + s.w[1][k] * four(v + m) + s.w[2][k] * four(v + 2 * m) + s.w[3][k] * four(v + 3 * m);
                out[to[k0 + k]] += weight[k0 + k] * 4.5 * (t.w[0][k] * rows[0] + t.w[1][k] * rows[1] + t.w[2][k] * rows[2] + t.w[3][k] * rows[3]);
            }
        }
    }
    // The same with the slopes along x and z, per meter.
    void addSlopes(const double* x, const double* z, const double* weight, const int* to, size_t count, double* out, double* dx, double* dz) const {
        for (size_t k = 0; k < count; ++k) {
            if (weight[k] <= 0) continue;
            const Spline s(x[k] * scale, i0), t(z[k] * scale, j0);
            const double a = x[k] * scale - std::floor(x[k] * scale), b = z[k] * scale - std::floor(z[k] * scale);
            const double ds[4]{-.5 * (1 - a) * (1 - a), 1.5 * a * a - 2 * a, .5 + a - 1.5 * a * a, .5 * a * a};
            const Four dt{-.5 * (1 - b) * (1 - b), 1.5 * b * b - 2 * b, .5 + b - 1.5 * b * b, .5 * b * b}, tw = four(t.w);
            const double* v = &values[size_t(s.at) * m + t.at];
            const Four r0 = four(v), r1 = four(v + m), r2 = four(v + 2 * m), r3 = four(v + 3 * m);
            const Four rows = s.w[0] * r0 + s.w[1] * r1 + s.w[2] * r2 + s.w[3] * r3, turn = ds[0] * r0 + ds[1] * r1 + ds[2] * r2 + ds[3] * r3;
            const Four y = tw * rows, yx = tw * turn, yz = dt * rows;
            const double w = weight[k] * 4.5;
            out[to[k]] += w * (y[0] + y[1] + y[2] + y[3]);
            dx[to[k]] += w * scale * (yx[0] + yx[1] + yx[2] + yx[3]), dz[to[k]] += w * scale * (yz[0] + yz[1] + yz[2] + yz[3]);
        }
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

    // The four coefficients around a place, and their weights.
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

  private:
    // GCC and Clang know such numbers, with or without a processor for them.
    typedef double Four __attribute__((vector_size(32)));
    typedef int Whole __attribute__((vector_size(16)));
    static Four four(const double* from, size_t n = 4) {
        Four out{};
        std::memcpy(&out, from, n * sizeof(double));
        return out;
    }
    struct Splines { // Spline for up to four places
        Whole at;
        Four w[4];
        Splines(const double* x, size_t n, double scale, double first) {
            const Four u = four(x, n) * scale, cut = __builtin_convertvector(__builtin_convertvector(u, Whole), Four);
            const Four c = cut > u ? cut - 1 : cut, t = u - c, r = 1 - t, t2 = t * t, t3 = t2 * t;
            at = __builtin_convertvector(c - first, Whole);
            w[0] = r * r * r * (1 / 6.), w[1] = (3 * t3 - 6 * t2 + 4) * (1 / 6.), w[2] = (3 * (t2 + t - t3) + 1) * (1 / 6.), w[3] = t3 * (1 / 6.);
        }
    };
    double scale;
    int64_t i0, j0;
    int m;
    std::vector<double> values;
    double across(int i, const Spline& t) const {
        const double* v = &values[size_t(i) * m + t.at];
        return t.w[0] * v[0] + t.w[1] * v[1] + t.w[2] * v[2] + t.w[3] * v[3];
    }
    static double smooth(const double* a, ptrdiff_t s, bool odd) {
        if (!odd) s = -s; // the weights of even places are mirrored
        return (3 * a[-2 * s] + 9 * a[-s] + 10 * a[0] + 6 * a[s] + 3 * a[2 * s] + a[3 * s]) / 32;
    }
};

// The wind that all longitudes share, to the east, from the square of the sine
// of the latitude: westerlies in the middle latitudes, trades near the equator.
template <class F> F jetOf(const F& y2) { return 1.1f * y2 * (1 - y2) * 4 * (1 - .55f * y2) - .30f; }

// Fields and meadows lie below the height `fields`.
inline Land::Cover coverOf(double y, double slope, double wide, double mid, double fine, double fields = 260) {
    const double tone = wide * .5 + mid + fine, line = 1350 + 160 * mid + 90 * fine;
    if (y > line + 420 + 350 * std::max(0., slope - .5) && slope < 1.5) return Land::Snow;
    if (slope > 1.05 + .15 * mid || y > line + 260) return tone > 0 ? Land::Rock0 : Land::Rock1;
    if (y > line && slope < .9) return Land::Meadow1;
    if (y < fields && slope < .25 && wide + .7 * mid > .1) return tone > .9 ? Land::Field : mid > 0 ? Land::Meadow0 : Land::Meadow1;
    if (mid + .8 * fine > 1.9 && y < 900) return Land::Forest3;
    return tone < -.9 ? Land::Forest2 : tone > .9 ? Land::Forest1 : Land::Forest0;
}

inline bool forested(Land::Cover c) { return c <= Land::Forest3; }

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
inline constexpr Species species[kinds] = {
    {"douglas-fir", 4, {22, 48, 75, 110}, 62, 1.55, {5.7753, 1.0639, -.0109}, 6.5, {0, 2, 2, 2}, .40, .45, .30, 1},
    {"hemlock", 3, {18, 40, 65}, 50, 1.9, {5.0036, 1.1808, -.0107}, 7, {1, 0, 2}, .45, .65, .22, .8},
    {"redcedar", 3, {25, 60, 100}, 48, 1.35, {8.1993, 1.1134, -.0165}, 6.5, {1, 0, 0}, .12, .85, .20, .8},
    {"ponderosa", 3, {25, 55, 90}, 46, 1.45, {2.3089, 1.1388, -.0089}, 3.2, {3, 0, 0}, .35, .10, .20, .9},
    {"lodgepole", 3, {14, 24, 34}, 28, 4.0, {-1.1994, 1.5154, -.0232}, 3.0, {3, 0, 0}, .70, .25, .20, .8},
    {"subalpine-fir", 3, {12, 26, 42}, 32, 2.7, {3.9629, .6469, 0}, 6, {0, 2, 2}, .92, .55, .22, 1.2},
    {"maple", 3, {20, 45, 70}, 27, 3.2, {10.0915, 1.1139, 0}, 4.5, {3, 5, 4}, .05, .70, .18, .7},
    {"aspen", 3, {10, 20, 32}, 25, 5.0, {2.5515, 1.2029, 0}, 2.8, {5, 4, 4}, .45, .35, .16, .35},
    {"snag", 2, {}, 0, 0, {}, 0, {}, .6, .4, .5, .05}};
inline constexpr int firstOf[kinds] = {0, 4, 7, 10, 13, 16, 19, 22, 25}, treeModels = 27;
inline constexpr struct { const char* name; int count, first; } small[] = {{"bush", 3, 27}, {"fern", 2, 30}, {"grass", 3, 32}};

// Patches of generate.place(), 64 to 256 m wide: one for each species, then
// wetness, how closely trees stand, and their age.
constexpr int wetness = 20, closeness = 21, age = 22;

// Tries per square meter. Clearings and big trees leave .029 trees of them.
constexpr double tries = .048, undergrowth = .07;
inline double room(int variant) { return 2.2 + 1.3 * variant; }
inline double crowded(double patch) { return clip(.8 + .8 * patch, .03, 1); }
// How green the ground below it looks from afar: less where crowns cover less
// than about .45 of it. On average they cover .63, and next to nothing in
// clearings.
inline double greenOf(double patch) { return clip(2.3 + 2.2 * patch, .1, 1); }

// What a place offers to trees: how high it lies between the lowest and the
// highest forest, how fast water leaves it, both 0 to 1, and how steeply it
// falls away from the equator, where the sun reaches it less.
struct Site { double tall, lie, shade; };

// How well a place suits each species, as a running sum.
template <class Patch> std::array<double, kinds> likes(const Patch& patch, const Site& site, Random& random) {
    const double wet = clip(.95 - 1.1 * site.lie + .25 * patch(wetness, random) + .7 * site.shade, 0, 1);
    std::array<double, kinds> out;
    double sum = 0;
    for (int k = 0; k < kinds; ++k) {
        const auto& s = species[k];
        const double a = site.tall - s.tall, b = wet - s.wet;
        out[k] = sum += s.common * std::exp(1.1 * patch(k, random) - (a * a + b * b) / (2 * s.minds * s.minds));
    }
    return out;
}

// A try that found room in the forest becomes a tree of this kind.
struct Pick { int species, variant; };
template <class Patch> Pick pickTree(const Patch& patch, const Site& site, Random& random) {
    const auto like = likes(patch, site, random);
    const double pick = random.uniform() * like[kinds - 1];
    const int s = std::min(int(std::upper_bound(like.begin(), like.end(), pick) - like.begin()), kinds - 1);
    // Trees of one age stand together, with some younger ones among them.
    const double old = clip(.5 + .4 * patch(age, random) + random.normal(.16), 0, .999);
    return {s, int(old * species[s].count)};
}

// A small plant for a place with this much shade.
struct Sprout { uint32_t model; double scale; };
inline Sprout pickSprout(double shade, bool open, Random& random) {
    const auto& kind = small[open || shade < 0 || random.uniform() < .3 ? 2 : random.uniform() < .6 ? 1 : 0];
    const int variant = int(random.uniform(0, kind.count));
    return {uint32_t(kind.first + variant), random.uniform(.7, 1.4)};
}

// The leaf area of each model over a square meter, if trees() grew a whole
// forest around this place.
template <class Patch> std::array<double, treeModels> leavesOf(const Patch& patch, const Site& site, Random& random) {
    const double dense = tries * crowded(patch(closeness, random));
    const auto like = likes(patch, site, random);
    // The share of trees younger than each border between two models.
    const double old = .5 + .4 * patch(age, random);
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

// One Gaussian for the trees of a cell of the width c: how high they are, and
// one of forestColors.
struct Stand { double leaves, high; int color; };
inline Stand standOf(const std::array<double, treeModels>& grown, double c, Random& random) {
    double leaves = 0, high = 0, share[6]{};
    for (int m = 0; m < treeModels; ++m) {
        const auto& model = Land::models()[m];
        leaves += grown[m], high += grown[m] * model.height, share[model.color] += grown[m];
    }
    // Pick a color by chance, so that many stands look like the trees on
    // average. Mixed colors keep a wide stand from turning gold as a whole for
    // the few gold trees in it.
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
    return {leaves, high, color};
}

// A tree as three Gaussians, a narrow top on a wider middle and foot: height
// above the foot, width, height and share of the leaves.
inline constexpr double treeParts[3][4] = {{.84, .30, .085, .16}, {.60, .58, .115, .40}, {.36, .72, .105, .44}};

// Terrain.height() without the valley: ridges with gullies on them, and the
// hills between. Ridges want bent noise and hills straight noise, each as the
// values of one band at all places. A band has no weight if a mesh of such
// cells cannot show it. A crest sharper than a cell would make a saw of the
// mesh, so `round` widens it by so many cells.
struct Relief { std::vector<double> peaks, hills, rough; };
template <class Bent, class Straight> Relief relief(double cell, double round, std::vector<double> peaks, const Bent& bent, const Straight& straight) {
    const size_t count = peaks.size();
    std::vector<double> carry(count, 1), hills(count), rough(count);
    for (double wave = 8192; wave >= 4; wave /= 2) {
        const double weight = step(1, 2, wave / (4 * cell)), tall = .115 * std::pow(wave, 1.01), blunt = 3.5 * round * cell / wave;
        const auto ridges = [&](auto&& ridgeAt) {
            for (size_t k = 0; k < count; ++k) {
                const double ridge = ridgeAt(k);
                peaks[k] += tall * carry[k] * (ridge - .30);
                carry[k] = clip(carry[k] * (.35 + 1.25 * ridge), 0, 1.2);
            }
        };
        if (weight > 0) {
            const std::vector<double> noise = bent(wave, 3);
            ridges([&](size_t k) { return .42 + weight * (std::pow(1 - std::min(1., .62 * (blunt > 0 ? std::sqrt(noise[k] * noise[k] + blunt * blunt) : std::abs(noise[k]))), 1.6) - .42); });
        } else ridges([](size_t) { return .42; });
        if (wave <= 4096 && weight > 0) {
            const std::vector<double> noise = straight(wave, 0);
            const double a = .013 * std::pow(wave, .97) * weight, b = wave <= 256 ? .05 * std::pow(wave, .92) * weight : 0;
            for (size_t k = 0; k < count; ++k) hills[k] += a * noise[k], rough[k] += b * noise[k];
        }
    }
    return {std::move(peaks), std::move(hills), std::move(rough)};
}

} // namespace parametric::rules
