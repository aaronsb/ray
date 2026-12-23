#include "planet.h"
#include "rules.h"

namespace parametric {
using namespace rules;
namespace {
using Vec = Planet::Vec;
using Small = Planet::Small;

Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec operator*(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec unit(const Vec& a) { return a * (1 / std::sqrt(dot(a, a))); }
Vec wide(const Small& a) { return {a[0], a[1], a[2]}; }
Small small3(const Vec& a) { return {float(a[0]), float(a[1]), float(a[2])}; }

// The axes of the planet that are the normal, x and z of each face.
constexpr struct Face { int n, x, z; double sn, sx, sz; } faces[6] = {
    {0, 2, 1, 1, -1, -1}, {0, 2, 1, -1, 1, -1}, {1, 0, 2, 1, 1, 1}, {1, 0, 2, -1, 1, -1}, {2, 0, 1, 1, 1, -1}, {2, 0, 1, -1, -1, -1}};
constexpr double edge = Planet::side / 2, perAngle = Planet::side / (M_PI / 2);

// The direction of a place on a face, in nominal meters from its middle.
Vec direction(int face, double x, double z) {
    const Face& a = faces[face];
    Vec up;
    up[a.n] = a.sn, up[a.x] = a.sx * std::tan(x / perAngle), up[a.z] = a.sz * std::tan(z / perAngle);
    return unit(up);
}

// Each face has noise of its own, flat on a stereographic projection around
// its middle. That keeps shapes, so the land has no grain that would turn at a
// corner of the cube, and faces agree on the scale where they meet: 1.13 m for
// a meter of noise in the middle, .97 at an edge and .89 in a corner. A slice
// through noise in three dimensions would do without faces, but it is not
// limited to its band: it has waves of all greater lengths, and the ground
// would shift with each level.
constexpr double chart = 2 * Planet::radius / 1.13;
// Around the edges, up to this many wavelengths away, the noises of two or
// three faces blend.
constexpr double blend = 1.5;
// Bands from 1,000 km up would blend everywhere. No level drops them, so they
// may come from three dimensions.
constexpr double deepest = 1 << 20, widest = blend * deepest / 2;

// How much a face has to say in a band, before the squares are made to sum to
// 1, from how far a place is within its borders, over the radius.
double weightOf(double wave, double a, double b) {
    const double far = blend * wave / Planet::radius;
    return step(-far, far, a) * step(-far, far, b);
}

// A place on the ball, as up to three faces see it. All follows from its
// direction, so it is the same for all tiles that share the place.
struct Spot {
    Vec up;
    int count = 0;
    std::array<int, 3> face;
    std::array<double, 3> x, z, a, b; // noise coordinates, and distances from the borders
    explicit Spot(const Vec& up) : up(up) {
        for (int f = 0; f < 6; ++f) {
            const Face& g = faces[f];
            const double n = g.sn * up[g.n], p = (n - std::abs(up[g.x])) * M_SQRT1_2, q = (n - std::abs(up[g.z])) * M_SQRT1_2;
            if (std::min(p, q) <= -widest / Planet::radius) continue;
            face[count] = f, a[count] = p, b[count] = q;
            x[count] = chart * g.sx * up[g.x] / (1 + n), z[count++] = chart * g.sz * up[g.z] / (1 + n);
        }
    }
    std::array<double, 3> weights(double wave) const {
        std::array<double, 3> w{1};
        if (count == 1) return w;
        double sum = 0;
        for (int i = 0; i < count; ++i) w[i] = weightOf(wave, a[i], b[i]), sum += w[i] * w[i];
        for (int i = 0; i < count; ++i) w[i] /= std::sqrt(sum);
        return w;
    }
};

// Noise in three dimensions, for the widest bands.
class Deep {
  public:
    Deep(int64_t seed, double wave, int layer, const std::vector<Vec>& places) : scale(2 / wave * Planet::radius) {
        Vec lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
        for (const auto& p : places)
            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
        for (int a = 0; a < 3; ++a) first[a] = int64_t(std::floor(lo[a] * scale)) - 1, size[a] = int(int64_t(std::floor(hi[a] * scale)) + 3 - first[a]);
        const uint64_t key = tupleHash({seed, int64_t(wave), layer, 3});
        for (int i = 0; i < size[0]; ++i)
            for (int j = 0; j < size[1]; ++j)
                for (int k = 0; k < size[2]; ++k)
                    values.push_back(double(mixed(uint64_t(first[0] + i) * 0x9E3779B97F4A7C15u ^ uint64_t(first[1] + j) * 0xC2B2AE3D27D4EB4Fu ^
                                                  uint64_t(first[2] + k) * 0x165667B19E3779F9u ^ key)) * 0x1p-63 - 1);
    }
    double operator()(const Vec& up) const {
        const Band::Spline a(up[0] * scale, first[0]), b(up[1] * scale, first[1]), c(up[2] * scale, first[2]);
        double rows[4]{};
        for (int p = 0; p < 4; ++p)
            for (int q = 0; q < 4; ++q) {
                const double* v = &values[(size_t(a.at + p) * size[1] + b.at + q) * size[2] + c.at];
                for (int r = 0; r < 4; ++r) rows[r] += a.w[p] * b.w[q] * v[r];
            }
        return 5.2 * (c.w[0] * rows[0] + c.w[1] * rows[1] + c.w[2] * rows[2] + c.w[3] * rows[3]);
    }

  private:
    double scale;
    std::array<int64_t, 3> first;
    std::array<int, 3> size;
    std::vector<double> values;
};

int layerOf(int layer, int face) { return layer + 100 * (face + 1); }

// The least and greatest of the values that have a weight. Eight of each, so
// that a processor can do them at a time.
std::array<double, 2> rangeOf(const std::vector<double>& x, const std::vector<double>& weight) {
    double lo[8], hi[8];
    std::fill_n(lo, 8, 1e30), std::fill_n(hi, 8, -1e30);
    const auto take = [&](size_t k, size_t i) {
        const double low = weight[k] > 0 ? x[k] : 1e30, high = weight[k] > 0 ? x[k] : -1e30;
        lo[i] = low < lo[i] ? low : lo[i], hi[i] = high > hi[i] ? high : hi[i];
    };
    size_t k = 0;
    for (; k + 8 <= x.size(); k += 8)
        for (size_t i = 0; i < 8; ++i) take(k + i, i);
    for (; k < x.size(); ++k) take(k, 0);
    return {*std::min_element(lo, lo + 8), *std::max_element(hi, hi + 8)};
}

// Places that want noise together: n x n corners or middles of cells, or one.
class Sheet {
  public:
    int64_t seed;
    int n = 1;
    double cell = 0;
    std::vector<Vec> up;
    Sheet(int64_t seed, const Vec& place) : seed(seed) { add(Spot(unit(place))); }
    // From cell i0, j0 of a level on, counted from the corner of the face.
    // Places that tiles share follow from whole numbers in the axes of the
    // planet, so that they are the same from all sides. A place beyond the
    // face is one of the neighbor's, with the same count along their edge.
    Sheet(int64_t seed, const Planet::Tile& level, int64_t i0, int64_t j0, int n, bool middle) : seed(seed), n(n), cell(level.cell()) {
        const Face& a = faces[level.face];
        const int64_t m = level.count() * Planet::cells;
        const auto along = [&](int64_t k) { return k == m ? 1 : k == -m ? -1 : std::tan(double(k) / double(m) * (M_PI / 4)); };
        up.reserve(size_t(n) * n);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                int64_t x = 2 * (i0 + i) + middle - m, z = 2 * (j0 + j) + middle - m, high = m;
                for (int64_t* s : {&x, &z})
                    if (const int64_t past = std::abs(*s) - m; past > 0) *s = *s > 0 ? m : -m, high -= past;
                Vec c;
                c[a.n] = a.sn * along(high), c[a.x] = a.sx * along(x), c[a.z] = a.sz * along(z);
                add(Spot(unit(c)));
            }
    }
    size_t size() const { return up.size(); }
    // One band at every place, moved by dx and dz if they are given.
    std::vector<double> band(double wave, int layer, const std::vector<double>* dx = nullptr, const std::vector<double>* dz = nullptr) {
        std::vector<double> out(size());
        if (wave >= deepest) {
            const Deep noise(seed, wave, layer, up);
            for (size_t k = 0; k < size(); ++k) out[k] = noise(up[k]);
            return out;
        }
        const auto& weights = weightsOf(wave);
        std::vector<double> x, z;
        for (int f = 0; f < 6; ++f) {
            const View& v = views[f];
            const auto& weight = weights[f];
            const size_t count = weight.size();
            if (!count) continue;
            x.assign(v.x.begin(), v.x.end()), z.assign(v.z.begin(), v.z.end());
            if (dx)
                for (size_t k = 0; k < count; ++k) x[k] += (*dx)[v.spot[k]], z[k] += (*dz)[v.spot[k]];
            const auto [x0, x1] = rangeOf(x, weight);
            const auto [z0, z1] = rangeOf(z, weight);
            Band(seed, wave, layerOf(layer, f), {x0, x1, z0, z1}).add(x.data(), z.data(), weight.data(), v.spot.data(), count, out.data());
        }
        return out;
    }

  private:
    // The spots that a face sees.
    struct View { std::vector<int> spot; std::vector<double> x, z, a, b; };
    std::array<View, 6> views;
    using Weights = std::array<std::vector<double>, 6>;
    std::vector<std::pair<double, Weights>> known; // by wave, since many layers share one
    void add(const Spot& s) {
        for (int i = 0; i < s.count; ++i) {
            View& v = views[s.face[i]];
            v.spot.push_back(int(up.size())), v.x.push_back(s.x[i]), v.z.push_back(s.z[i]), v.a.push_back(s.a[i]), v.b.push_back(s.b[i]);
        }
        up.push_back(s.up);
    }
    // Empty for a face that has nothing to say.
    const Weights& weightsOf(double wave) {
        for (const auto& [w, list] : known)
            if (w == wave) return list;
        Weights out;
        std::vector<double> sum(size());
        for (int f = 0; f < 6; ++f) {
            const View& v = views[f];
            bool any = false;
            out[f].resize(v.spot.size());
            for (size_t k = 0; k < v.spot.size(); ++k) {
                const double w = out[f][k] = weightOf(wave, v.a[k], v.b[k]);
                sum[v.spot[k]] += w * w, any |= w > 0;
            }
            if (!any) out[f].clear();
        }
        for (int f = 0; f < 6; ++f)
            for (size_t k = 0; k < out[f].size(); ++k) out[f][k] /= std::sqrt(sum[views[f].spot[k]]);
        known.emplace_back(wave, std::move(out));
        return known.back().second;
    }
};

// The weight of a band: none if the mesh cannot show it.
double shown(double wave, double cell) { return step(1, 2, wave / (4 * cell)); }

// Several bands of a layer, each weaker than the one before.
std::vector<double> bandsOf(Sheet& at, double cell, int layer, double from, double to, double less) {
    std::vector<double> out(at.size());
    double a = 1;
    for (double wave = from; wave >= to; wave /= 2, a *= less) {
        const double w = a * shown(wave, cell);
        if (w <= 0) break;
        const auto noise = at.band(wave, layer);
        for (size_t k = 0; k < out.size(); ++k) out[k] += w * noise[k];
    }
    return out;
}

// Height of the ground, and how much of a mountain each place is, 0 to 1.
struct Heights { std::vector<double> y, high; };
Heights heightsOf(Sheet& at, double cell) {
    const size_t count = at.size();
    const auto sum = [&](int layer, double from, double to, double less) { return bandsOf(at, cell, layer, from, to, less); };
    const auto one = [&](double wave, int layer) { return sum(layer, wave, wave, 1); };
    // Uplands the size of countries, and chains of mountains along the lines
    // where one noise crosses zero, broken where another is low.
    const auto upland = sum(31, 1 << 22, 1 << 17, .6), chain = sum(32, 1 << 22, 1 << 16, .55), breaks = sum(33, 1 << 21, 1 << 18, .6);
    // Some ranges stand higher than others, on the same slopes.
    const auto tall = sum(34, 1 << 20, 1 << 18, .7);
    const auto broad = one(32768, 1), mid = one(16384, 1), lift = sum(2, 1 << 18, 1 << 15, .85), top = one(16384, 6);
    // What bends the ridges stays as long as there are any, or they would move.
    const auto bend = [&](double wave, int layer) { return shown(8192, cell) > 0 ? at.band(wave, layer) : std::vector<double>(count); };
    const auto bendX = bend(8192, 4), bendZ = bend(8192, 5), curlX = bend(2048, 4), curlZ = bend(2048, 5);
    std::vector<double> dx(count), dz(count), peaks(count);
    Heights out{std::vector<double>(count), std::vector<double>(count)};
    for (size_t k = 0; k < count; ++k) {
        const double near = 1 - std::abs(chain[k]) / .6 + .13 * broad[k] + .06 * mid[k];
        out.high[k] = clip(step(.05, .85, near) * step(-1.2, .5, breaks[k]) + .13 * lift[k], 0, 1);
        dx[k] = 1500 * bendX[k] + 420 * curlX[k], dz[k] = 1500 * bendZ[k] + 420 * curlZ[k];
        peaks[k] = 950 + 330 * top[k];
    }
    const auto bent = [&](double wave, int layer) { return at.band(wave, layer, &dx, &dz); };
    const Relief r = relief(cell, 1, std::move(peaks), bent, [&](double wave, int layer) { return at.band(wave, layer); });
    for (size_t k = 0; k < count; ++k) {
        const double y = 80 + 700 * step(-.6, 2.4, upland[k]) + 1.2 * r.hills[k] * (1 - .6 * out.high[k]) +
                         std::pow(out.high[k], 1.2) * (std::max(r.peaks[k], 0.) + 400 + 400 * clip(tall[k], -1, 1.5));
        // There are no seas yet, so hollows flatten out above 0.
        out.y[k] = y > 40 ? y : 40 * std::exp(y / 40 - 1);
    }
    return out;
}

// How steeply the ground rises, and to where, from a normal of any length.
Vec slopeOf(const Vec& normal, const Vec& up) { return up - normal * (1 / dot(normal, up)); }

// Water stays where the ground is flat, and trees grow from the plain to about
// 1300 m, as outside the valley of the flat land.
Site siteOf(const Vec& up, double y, const Vec& slope) {
    // At the equator the sun is overhead, and no side is in shade.
    const Vec north = Vec{0, 1, 0} - up * up[1];
    const double shade = -dot(slope, north) / std::max(1e-9, std::sqrt(dot(north, north))) * clip(3 * up[1], -1, 1);
    return {clip((y - 60) / 1250, 0, 1), std::min(1., .3 + .7 * std::sqrt(dot(slope, slope))), shade};
}

// Covers of n x n cells, from points and heights at their corners that are
// `row` apart. A wide cell has many: one of them by chance, so that all cells
// together have the right shares, and the mean of their colors.
struct Covers { std::vector<Land::Cover> kind; std::vector<Small> color; };
Covers coversOf(Sheet& middle, const Vec* p, const Heights& h, int row) {
    const double c = middle.cell;
    // Some regions are open, and some are all forest. No map shows a line at
    // one height where fields end.
    const auto region = bandsOf(middle, c, 14, 1 << 20, 1 << 13, .8);
    // How much of a band the middle of a cell can tell. Chance has the rest.
    double known[3], chance[3];
    std::vector<double> bands[3];
    for (int b = 0; b < 3; ++b) {
        const double wave = 4096 >> 2 * b;
        known[b] = step(1, 2, wave / (2 * c)), chance[b] = .95 * std::sqrt(1 - known[b] * known[b]);
        bands[b] = known[b] > 0 ? middle.band(wave, 11 + b) : std::vector<double>(middle.size());
    }
    // Squares of the slopes that the bands still missing would add on average,
    // as measured over the ball, to those of the 8 m that trees go by.
    const int samples = c < 16 ? 1 : 8;
    const auto missing = [&](double all, double power) { return std::max(0., std::min(1., std::pow(c / all, power)) - std::pow(8 / all, power)); };
    const double hill = .15 * .15 * missing(300, .4), rock = missing(900, .9);
    const size_t count = middle.size();
    Covers out{std::vector<Land::Cover>(count), std::vector<Small>(count)};
    const auto& first = middle.up[0];
    Random random{tupleHash({middle.seed, int64_t(c), int64_t(first[0] * 0x1p40), int64_t(first[1] * 0x1p40), int64_t(first[2] * 0x1p40), 10})};
    const auto normal = [&](double spread) { return 2.45 * spread * (random.uniform() + random.uniform() - 1); };
    for (size_t k = 0; k < count; ++k) {
        const size_t a = k / middle.n * row + k % middle.n + row + 1, b = a + row;
        const Vec slope = slopeOf(cross(p[b] + p[b + 1] - p[a] - p[a + 1], p[a + 1] + p[b + 1] - p[a] - p[b]), middle.up[k]);
        const double y = (h.y[a] + h.y[a + 1] + h.y[b] + h.y[b + 1]) / 4, steep = std::sqrt(dot(slope, slope)), fields = 330 + 110 * region[k];
        if (samples == 1) {
            out.color[k] = Land::coverColors[out.kind[k] = coverOf(y, steep, bands[0][k] + .5 * region[k], bands[1][k], bands[2][k], fields)];
            continue;
        }
        const double mount = std::pow((h.high[a] + h.high[b + 1]) / 2, 1.2);
        const double more = std::sqrt((hill + rock * mount * mount) / 2), rise = std::min(52., .055 * c) + mount * std::min(500., .25 * c);
        double sum[3]{};
        for (int s = 0; s < samples; ++s) {
            double tone[3];
            for (int b = 0; b < 3; ++b) tone[b] = known[b] * bands[b][k] + (known[b] < 1 ? normal(chance[b]) : 0);
            const auto kind = coverOf(y + normal(rise), std::hypot(steep + normal(more), normal(more)), tone[0] + .5 * region[k], tone[1], tone[2], fields);
            if (!s) out.kind[k] = kind;
            for (int i = 0; i < 3; ++i) sum[i] += Land::coverColors[kind][i];
        }
        out.color[k] = small3({sum[0] / samples, sum[1] / samples, sum[2] / samples});
    }
    return out;
}

// Square meters of a nominal one, and the length of a nominal meter along x
// and z. The angle between x and z is made square, so that the lengths give
// the area.
struct Stretch {
    double area, x, z;
    Stretch(double east, double south) {
        const double a = std::tan(east / perAngle), b = std::tan(south / perAngle), d = 1 + a * a + b * b, r = Planet::radius / perAngle;
        area = r * r * (1 + a * a) * (1 + b * b) / (d * std::sqrt(d));
        x = r * (1 + a * a) * std::sqrt(1 + b * b) / d, z = r * (1 + b * b) * std::sqrt(1 + a * a) / d;
        const double skew = std::sqrt(area / (x * z));
        x *= skew, z *= skew;
    }
};

// Patches of the forest, 64 to 256 m wide, on a tile and as far as places on
// it see the neighbors.
class Patches {
  public:
    Patches(int64_t seed, const Planet::Tile& tile, double cell) {
        std::array<Band::Area, 6> area;
        area.fill({1e30, -1e30, 1e30, -1e30});
        std::array<double, 6> far; // the most that the tile is inside of a face
        far.fill(-1e30);
        const double size = tile.size(), spare = 10 + size / 50; // a tile is bent in the eyes of its neighbor
        for (int k = 0; k < 9; ++k) {
            const Spot s(direction(tile.face, tile.west() + k % 3 * size / 2, tile.north() + k / 3 * size / 2));
            for (int i = 0; i < s.count; ++i) {
                auto& a = area[s.face[i]];
                far[s.face[i]] = std::max(far[s.face[i]], std::min(s.a[i], s.b[i]) * Planet::radius + spare);
                a = {std::min(a.x0, s.x[i] - spare), std::max(a.x1, s.x[i] + spare), std::min(a.z0, s.z[i] - spare), std::max(a.z1, s.z[i] + spare)};
            }
        }
        for (double wave : {256., 64.}) {
            // Chance stands in for patches smaller than a cell, as in Land.
            if (wave < cell) continue;
            for (int f = 0; f < 6; ++f) {
                const auto& a = area[f];
                first[each][f] = bands.size();
                if (a.x0 > a.x1 || far[f] < -blend * wave) continue;
                for (int k = 0; k < kinds + 3; ++k) bands.emplace_back(seed, wave, layerOf(20 + (k < kinds ? k : k + wetness - kinds), f), a);
            }
            waves[each++] = wave;
        }
    }
    // The patches at a place.
    struct Here {
        const Patches& from;
        const Spot& spot;
        std::array<std::array<double, 3>, 2> weight;
        double operator()(int k, Random& random) const {
            k = k < kinds ? k : k + kinds - wetness;
            double out = 0;
            for (int w = 0; w < 2; ++w) {
                double value = 0;
                if (w >= from.each) value = 2.315 * (random.uniform() + random.uniform() - 1);
                else
                    for (int i = 0; i < spot.count; ++i)
                        if (weight[w][i] > 0) value += weight[w][i] * from.bands[from.first[w][spot.face[i]] + k].quick(spot.x[i], spot.z[i]);
                out += (w ? .4 : .55) * value;
            }
            return out;
        }
    };
    Here at(const Spot& spot) const {
        Here out{*this, spot, {}};
        for (int w = 0; w < each; ++w) out.weight[w] = spot.weights(waves[w]);
        return out;
    }

  private:
    std::vector<Band> bands;
    size_t first[2][6]{};
    double waves[2]{};
    int each = 0;
};

constexpr int row = Planet::cells + 1;

} // namespace

// ---- Tiles

Planet::Tile Planet::Tile::neighbor(int to) const {
    // As for the places of a Sheet, the middle of the tile, a step further.
    const int64_t m = count();
    int64_t a = 2 * x + 1 - m, b = 2 * z + 1 - m, up = m;
    (to < 2 ? a : b) += to & 1 ? 2 : -2;
    for (int64_t* s : {&a, &b})
        if (std::abs(*s) > m) *s = *s > 0 ? m : -m, --up;
    const Face& from = faces[face];
    std::array<int64_t, 3> c;
    c[from.n] = int64_t(from.sn) * up, c[from.x] = int64_t(from.sx) * a, c[from.z] = int64_t(from.sz) * b;
    for (int f = 0; f < 6; ++f)
        if (const Face& g = faces[f]; int64_t(g.sn) * c[g.n] == m)
            return {f, level, (int64_t(g.sx) * c[g.x] + m - 1) / 2, (int64_t(g.sz) * c[g.z] + m - 1) / 2};
    return *this;
}

Planet::Vec Planet::Tile::origin() const {
    const Vec p = direction(face, west() + size() / 2, north() + size() / 2) * radius;
    return {std::nearbyint(p[0]), std::nearbyint(p[1]), std::nearbyint(p[2])};
}

Planet::Tile Planet::under(const Vec& place, int level) {
    int best = 0;
    for (int f = 1; f < 6; ++f)
        if (faces[f].sn * place[faces[f].n] > faces[best].sn * place[faces[best].n]) best = f;
    const Face& a = faces[best];
    const Tile t{best, level, 0, 0};
    const auto count = [&](double across) {
        const double x = perAngle * std::atan(across / std::abs(place[a.n]));
        return std::clamp(int64_t(std::floor((x + edge) / t.size())), int64_t(0), t.count() - 1);
    };
    return {best, level, count(a.sx * place[a.x]), count(a.sz * place[a.z])};
}

// ---- Ground

namespace {
// On the triangles of a grid of cells of the size c: a corner, and the shares
// of the ways along x and z.
template <class Corner> auto onGrid(double x, double z, double c, const Corner& corner) {
    const double u = x / c, w = z / c;
    const int i = int(clip(std::floor(u), 0, Planet::cells - 1)), j = int(clip(std::floor(w), 0, Planet::cells - 1));
    const double f = u - i, g = w - j;
    const auto a = corner(i, j), d = corner(i + 1, j + 1);
    if (f > g) {
        const auto b = corner(i + 1, j);
        return a + (b - a) * f + (d - b) * g;
    }
    const auto b = corner(i, j + 1);
    return a + (b - a) * g + (d - b) * f;
}
} // namespace

Planet::Vec Planet::Ground::at(double x, double z) const {
    return onGrid(x, z, tile.cell(), [&](int i, int j) { return wide(point[size_t(j) * row + i]); });
}
double Planet::Ground::heightAt(double x, double z) const {
    return onGrid(x, z, tile.cell(), [&](int i, int j) { return double(height[size_t(j) * row + i]); });
}

double Planet::height(const Vec& place, double cell) const {
    Sheet at(seed, place);
    return heightsOf(at, cell).y[0];
}

Planet::Ground Planet::ground(const Tile& tile, bool trees) const {
    // One more point on each side gives normals that all neighbors agree on.
    constexpr int n = row, wider = n + 2;
    Sheet at(seed, tile, tile.x * cells - 1, tile.z * cells - 1, wider, false);
    const auto h = heightsOf(at, tile.cell());
    std::vector<Vec> p(at.size());
    for (size_t k = 0; k < p.size(); ++k) p[k] = at.up[k] * (radius + h.y[k]);
    Ground out{tile, tile.origin(), 1e30f, -1e30f, {}, {}, {}, {}, {}};
    // Points keep to a grid that all tiles of the level share, fine enough for
    // it and coarse enough for a float to hold them without rounding again.
    const double grid = std::ldexp(1., std::max(tile.level, 5) - 16);
    for (int j = 1; j <= n; ++j)
        for (int i = 1; i <= n; ++i) {
            const size_t k = size_t(j) * wider + i;
            Vec q;
            for (int a = 0; a < 3; ++a) q[a] = std::nearbyint(p[k][a] / grid) * grid - out.origin[a];
            out.point.push_back(small3(q));
            out.normal.push_back(small3(unit(cross(p[k + wider] - p[k - wider], p[k + 1] - p[k - 1]))));
            out.height.push_back(float(h.y[k]));
            out.low = std::min(out.low, out.height.back()), out.high = std::max(out.high, out.height.back());
        }
    Sheet middle(seed, tile, tile.x * cells, tile.z * cells, cells, true);
    auto covers = coversOf(middle, p.data(), h, wider);
    out.cover = std::move(covers.kind), out.color = std::move(covers.color);
    if (trees)
        for (size_t k = 0; k < out.cover.size(); ++k)
            if (forested(out.cover[k])) out.color[k] = Land::coverColors[out.cover[k] = Land::Soil];
    return out;
}

// ---- Plants

std::array<Planet::Small, 3> Planet::axes(int face, const Plant& plant) {
    const Face& a = faces[face];
    const Vec up = wide(plant.up);
    Vec x{}, z;
    x[a.x] = a.sx;
    x = unit(x - up * dot(x, up)), z = cross(x, up);
    const double turn = plant.turn * M_PI / 180, c = std::cos(turn), s = std::sin(turn);
    return {small3(x * c - z * s), plant.up, small3(z * c + x * s)};
}

// They come from tiles of level 0 and from ground with cells of 8 nominal
// meters, so that levels 0 to 2 find the same ones.
std::vector<Planet::Tree> Planet::trees(const Tile& tile) const {
    constexpr double c = 8, size = 128;
    const int span = 1 << tile.level, n = 16 * span, wider = n + 3;
    const Tile coarse{tile.face, 2, 0, 0};
    Sheet at(seed, coarse, tile.x * n - 1, tile.z * n - 1, wider, false);
    const auto h = heightsOf(at, c);
    std::vector<Vec> p(at.size()), slope(at.size());
    for (size_t k = 0; k < p.size(); ++k) p[k] = at.up[k] * (radius + h.y[k]);
    for (int j = 1; j <= n + 1; ++j)
        for (int i = 1; i <= n + 1; ++i) {
            const size_t k = size_t(j) * wider + i;
            slope[k] = slopeOf(cross(p[k + wider] - p[k - wider], p[k + 1] - p[k - 1]), at.up[k]);
        }
    Sheet middle(seed, coarse, tile.x * n, tile.z * n, n, true);
    const auto kind = coversOf(middle, p.data(), h, wider).kind;
    std::vector<Tree> out;
    if (std::none_of(kind.begin(), kind.end(), forested)) return out;
    const Patches patches(seed, tile, 0);
    const double west = tile.west(), north = tile.north();
    for (int tz = 0; tz < span; ++tz)
        for (int tx = 0; tx < span; ++tx) {
            const Tile home{tile.face, 0, tile.x * span + tx, tile.z * span + tz};
            const Stretch stretch(home.west() + size / 2, home.north() + size / 2);
            Random random{tupleHash({seed, home.face, home.level, home.x, home.z, 7})};
            constexpr int rooms = 72;
            std::array<std::array<bool, rooms * rooms>, 4> taken{};
            int left = Land::mostTrees;
            for (int k = 0; k < int(tries * size * size * stretch.area) && left; ++k) {
                const double a = random.uniform(0, size), b = random.uniform(0, size), x = home.west() + a, z = home.north() + b;
                const double keep = random.uniform(), u = (x - west) / c, w = (z - north) / c;
                const int i = std::min(int(u), n - 1), j = std::min(int(w), n - 1);
                if (!forested(kind[size_t(j) * n + i])) continue;
                const Spot spot(direction(tile.face, x, z));
                const auto patch = patches.at(spot);
                if (keep >= crowded(patch(closeness, random))) continue;
                const auto mix = [&](const auto& list) {
                    const size_t k = size_t(j + 1) * wider + i + 1;
                    const double s = u - i, t = w - j;
                    return (list[k] * (1 - s) + list[k + 1] * s) * (1 - t) + (list[k + wider] * (1 - s) + list[k + wider + 1] * s) * t;
                };
                const auto [s, variant] = pickTree(patch, siteOf(spot.up, mix(h.y), mix(slope)), random);
                // Big trees keep others at a distance.
                bool& full = taken[variant][size_t(int(b * stretch.z / room(variant))) * rooms + size_t(int(a * stretch.x / room(variant)))];
                if (full) continue;
                full = true, --left;
                out.push_back({uint32_t(firstOf[s] + variant), x, z, random.uniform(.88, 1.12), random.uniform(0, 360)});
            }
        }
    return out;
}

std::vector<Planet::Plant> Planet::plants(const Ground& ground) const {
    const Tile& tile = ground.tile;
    std::vector<Plant> out;
    if (tile.level > 2) return out;
    const double west = tile.west(), north = tile.north(), size = tile.size();
    const auto add = [&](uint32_t model, double x, double z, double scale, double turn) {
        const Vec p = ground.at(x - west, z - north), up = unit(p + ground.origin);
        out.push_back({model, small3(p - up * .1), small3(up), float(scale), float(turn)});
    };
    for (const auto& t : trees(tile)) add(t.model, t.x, t.z, t.scale, t.turn);
    if (tile.level) return out;
    const Patches patches(seed, tile, 0);
    Random random{tupleHash({seed, tile.face, tile.level, tile.x, tile.z, 8})};
    for (int k = 0; k < int(undergrowth * size * size * Stretch(west + size / 2, north + size / 2).area); ++k) {
        const double a = random.uniform(0, size), b = random.uniform(0, size);
        const auto cover = ground.cover[size_t(int(b / tile.cell())) * cells + size_t(int(a / tile.cell()))];
        const bool open = cover == Land::Meadow0 || cover == Land::Meadow1 || cover == Land::Field;
        if (!forested(cover) && !open) continue;
        const Spot spot(direction(tile.face, west + a, north + b));
        const double shade = patches.at(spot)(closeness, random) + random.normal(.4);
        const auto [model, scale] = pickSprout(shade, open, random);
        add(model, west + a, north + b, scale, random.uniform(0, 360));
    }
    return out;
}

std::vector<Land::Gaussian> Planet::forest(const Ground& ground) const {
    const Tile& tile = ground.tile;
    std::vector<Land::Gaussian> out;
    // `low` is the shape across, a sum over a a^T, and up^2 is added to it.
    const auto add = [&](const Vec& at, const Vec& up, double tall, const std::array<double, 6>& low, double area, int color) {
        const std::array<double, 6> up2{up[0] * up[0], up[0] * up[1], up[0] * up[2], up[1] * up[1], up[1] * up[2], up[2] * up[2]};
        Land::Gaussian g{{float(at[0]), float(at[1]), float(at[2])}, {}, float(area), float(color + 1)};
        for (int k = 0; k < 6; ++k) g.shape[k] = float(low[k] + tall * up2[k]);
        out.push_back(g);
    };
    const double c = tile.cell(), west = tile.west(), north = tile.north();
    if (tile.level <= 2) {
        for (const auto& t : trees(tile)) {
            const auto& m = Land::models()[t.model];
            const double high = m.height * t.scale, crown = m.crown * t.scale;
            const Vec foot = ground.at(t.x - west, t.z - north), up = unit(foot + ground.origin);
            if (high > 0)
                for (const auto& [part, across, along, share] : treeParts) {
                    const double r = across * across * crown * crown;
                    add(foot + up * (part * high), up, along * along * high * high - r, {r, 0, 0, r, 0, r}, share * m.leaves * t.scale * t.scale, m.color);
                }
        }
        return out;
    }
    // A stand is what trees() would grow around it, on average.
    if (std::none_of(ground.cover.begin(), ground.cover.end(), forested)) return out;
    const Patches patches(seed, tile, c);
    const int samples = c > 32 ? 4 : 1; // wide stands hold many patches
    Random random{tupleHash({seed, tile.face, tile.level, tile.x, tile.z, 9})};
    for (int j = 0; j < cells; ++j)
        for (int i = 0; i < cells; ++i) {
            if (!forested(ground.cover[size_t(j) * cells + i])) continue;
            const double x = (i + random.uniform(.08, .92)) * c, z = (j + random.uniform(.08, .92)) * c, y = ground.heightAt(x, z);
            const Spot spot(direction(tile.face, west + x, north + z));
            // The sides of the cell lean with the ground, and so does a stand
            // that they span, or it would stick out of the hill.
            const Small* a = &ground.point[size_t(j) * row + i];
            const Vec p = wide(a[0]), q = wide(a[1]), r = wide(a[row]), s = wide(a[row + 1]);
            const Vec e = (q + s - p - r) * .5, f = (r + s - p - q) * .5, normal = cross(f, e), slope = slopeOf(normal, spot.up);
            const double area = dot(normal, spot.up);
            const auto leaves = [&](const Spot& here) { return leavesOf(patches.at(here), siteOf(here.up, y, slope), random); };
            auto grown = leaves(spot);
            for (int k = 1; k < samples; ++k) {
                const double dx = (i + random.uniform()) * c, dz = (j + random.uniform()) * c;
                const auto more = leaves(Spot(direction(tile.face, west + dx, north + dz)));
                for (int m = 0; m < treeModels; ++m) grown[m] += more[m];
            }
            const auto [sum, high, color] = standOf(grown, std::sqrt(area), random);
            std::array<double, 6> low;
            for (int k = 0, u = 0; u < 3; ++u)
                for (int v = u; v < 3; ++v) low[k++] = .46 * .46 * (e[u] * e[v] + f[u] * f[v]);
            add(ground.at(x, z) + spot.up * (.52 * high), spot.up, .24 * .24 * high * high, low, sum / samples * area, color);
        }
    return out;
}

} // namespace parametric
