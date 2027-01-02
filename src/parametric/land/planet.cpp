#include "planet.h"
#include "world_map.h"
#include "rules.h"
#include <atomic>
#include <optional>
#include <stdexcept>
#include <thread>
#include <string_view>
#include <unordered_set>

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

// The weight of a face in a band, before the squares are made to sum to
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
    // The axes of a chart at the place, from those of the first one. All
    // charts keep angles, so this is a turn.
    std::array<double, 3> cosine{1, 1, 1}, sine{};
    explicit Spot(const Vec& up) : up(up) {
        for (int f = 0; f < 6; ++f) {
            const Face& g = faces[f];
            const double n = g.sn * up[g.n], p = (n - std::abs(up[g.x])) * M_SQRT1_2, q = (n - std::abs(up[g.z])) * M_SQRT1_2;
            if (std::min(p, q) <= -widest / Planet::radius) continue;
            face[count] = f, a[count] = p, b[count] = q;
            x[count] = chart * g.sx * up[g.x] / (1 + n), z[count++] = chart * g.sz * up[g.z] / (1 + n);
        }
        for (int i = 1; i < count; ++i) {
            const Vec own = east(i);
            cosine[i] = dot(own, east(0)), sine[i] = dot(own, cross(east(0), up));
        }
    }
    // Where x grows on a chart.
    Vec east(int i) const {
        const Face& g = faces[face[i]];
        Vec x{}, n = up;
        x[g.x] = g.sx, n[g.n] += g.sn;
        return x - n * (g.sx * up[g.x] / (1 + g.sn * up[g.n]));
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

// The direction of a place on the chart of a face.
Vec fromChart(int face, double x, double z) {
    const Face& g = faces[face];
    const double a = x / chart, b = z / chart, r = 1 / (1 + a * a + b * b);
    Vec up;
    up[g.n] = g.sn * (2 * r - 1), up[g.x] = g.sx * 2 * r * a, up[g.z] = g.sz * 2 * r * b;
    return up;
}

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

    // How it changes along the axes of the planet, per meter.
    Vec slope(const Vec& up) const {
        const Band::Spline s[3]{{up[0] * scale, first[0]}, {up[1] * scale, first[1]}, {up[2] * scale, first[2]}};
        double turn[3][4];
        for (int a = 0; a < 3; ++a) {
            const double t = up[a] * scale - std::floor(up[a] * scale);
            turn[a][0] = -.5 * (1 - t) * (1 - t), turn[a][1] = 1.5 * t * t - 2 * t, turn[a][2] = .5 + t - 1.5 * t * t, turn[a][3] = .5 * t * t;
        }
        Vec out{};
        for (int p = 0; p < 4; ++p)
            for (int q = 0; q < 4; ++q) {
                const double* v = &values[(size_t(s[0].at + p) * size[1] + s[1].at + q) * size[2] + s[2].at];
                double sum = 0, rise = 0;
                for (int r = 0; r < 4; ++r) sum += s[2].w[r] * v[r], rise += turn[2][r] * v[r];
                out[0] += turn[0][p] * s[1].w[q] * sum, out[1] += s[0].w[p] * turn[1][q] * sum, out[2] += s[0].w[p] * s[1].w[q] * rise;
            }
        return out * (5.2 * scale / Planet::radius);
    }

  private:
    double scale;
    std::array<int64_t, 3> first;
    std::array<int, 3> size;
    std::vector<double> values;
};

// Waves with crests that run along a direction, which turns from place to
// place. Each cell has a pivot somewhere in it, and the waves of the pivots
// around a place are added up. Where they disagree, crests split and join, as
// ridges and valleys do. What comes out is a sum of (cos, sin) of phases.
class Stripes {
  public:
    static constexpr double cells = .7; // the width of one, in wavelengths
    struct Sum { double c = 0, s = 0, cx = 0, cz = 0, sx = 0, sz = 0; };
    int first = 0; // of the pivots, on their sheet
    std::vector<std::array<double, 2>> pivots;
    Stripes(int64_t seed, double wave, int layer, const Band::Area& a) : size(cells * wave) {
        i0 = int64_t(std::floor(a.x0 / size)) - 1, j0 = int64_t(std::floor(a.z0 / size)) - 1;
        m = int(int64_t(std::floor(a.x1 / size)) + 3 - i0);
        const int n = int(int64_t(std::floor(a.z1 / size)) + 3 - j0);
        const uint64_t key = tupleHash({seed, int64_t(wave), layer, 5});
        px.resize(size_t(n) * m), pz.resize(px.size());
        for (size_t k = 0; k < px.size(); ++k) {
            const uint64_t h = mixed(uint64_t(i0 + int64_t(k % m)) * 0x9E3779B97F4A7C15u ^ uint64_t(j0 + int64_t(k / m)) * 0xC2B2AE3D27D4EB4Fu ^ key);
            px[k] = float(uint32_t(h)) * .9f * 0x1p-32f - .45f, pz[k] = float(uint32_t(h >> 32)) * .9f * 0x1p-32f - .45f;
        }
    }
    // For waves so long that the way down turns about within one, each pivot
    // has a direction of its own.
    void findPivots() {
        for (size_t k = 0; k < px.size(); ++k) pivots.push_back({(double(i0 + int64_t(k % m)) + px[k]) * size, (double(j0 + int64_t(k / m)) + pz[k]) * size});
        kx.resize(px.size()), kz.resize(px.size());
    }
    void aim(size_t pivot, double dx, double dz) { kx[pivot] = float(-dz * turn), kz[pivot] = float(dx * turn); }
    // Adds the waves of the pivots around (x, z), for crests along the unit vector
    // (dx, dz) at this place, or else as they are aimed. Then it comes with
    // the way across the crests: what cos and sin of each are multiplied with.
    template <bool aimed> void add(double x, double z, double dx, double dz, double weight, Sum& out) const {
        const double u = x / size, w = z / size, cu = std::floor(u), cw = std::floor(w);
        const float fu = float(u - cu), fw = float(w - cw), ox = float(-dz * turn), oz = float(dx * turn);
        const size_t at = size_t(int64_t(cw) - j0 - 1) * m + size_t(int64_t(cu) - i0 - 1);
        const Four shift{1, 0, -1, -2};
        Four sum{}, sumC{}, sumS{}, cx{}, cz{}, sx{}, sz{}, tx = ox - Four{}, tz = oz - Four{};
        for (int j = 0; j < 4; ++j) {
            const size_t k = at + size_t(j) * m;
            const Four a = fu + shift - four(&px[k]), b = fw + float(1 - j) - four(&pz[k]);
            if (aimed) tx = four(&kx[k]), tz = four(&kz[k]);
            // A smooth bell that ends at 1.5 cells, as far as all pivots are
            // seen from.
            Four near = 1 - (a * a + b * b) * (1 / 2.25f);
            near = near > 0 ? near : Four{};
            near *= near, near *= near;
            // An eighth of the phase, and the angle doubled three times.
            const Four p = a * tx + b * tz, q = p * p;
            Four c = 1 - q * (.5f - q * (1 / 24.f - q * (1 / 720.f - q * (1 / 40320.f)))), s = p * (1 - q * (1 / 6.f - q * (1 / 120.f - q * (1 / 5040.f))));
            for (int i = 0; i < 3; ++i) {
                const Four d = 2 * s * c;
                c = 1 - 2 * s * s, s = d;
            }
            c *= near, s *= near, sum += near, sumC += c, sumS += s;
            if (aimed) cx += c * tx, cz += c * tz, sx += s * tx, sz += s * tz;
        }
        const double scaled = weight / all(sum), side = scaled / turn;
        out.c += scaled * all(sumC), out.s += scaled * all(sumS);
        if (aimed) out.cx += side * all(cx), out.cz += side * all(cz), out.sx += side * all(sx), out.sz += side * all(sz);
    }

  private:
    typedef float Four __attribute__((vector_size(16)));
    static Four four(const float* from) {
        Four out;
        std::memcpy(&out, from, sizeof out);
        return out;
    }
    static double all(const Four& a) { return double(a[0] + a[1] + a[2] + a[3]); }
    static constexpr double turn = 2 * M_PI * cells / 8;
    double size;
    int64_t i0, j0;
    int m;
    std::vector<float> px, pz, kx, kz;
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
    explicit Sheet(int64_t seed) : seed(seed) {}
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
    // One band at every place.
    std::vector<double> band(double wave, int layer) {
        std::vector<double> out(size());
        if (wave >= deepest) {
            const Deep noise(seed, wave, layer, up);
            for (size_t k = 0; k < size(); ++k) out[k] = noise(up[k]);
            return out;
        }
        const auto& weights = weightsOf(wave);
        for (int f = 0; f < 6; ++f) {
            const View& v = views[f];
            const auto& weight = weights[f];
            if (weight.empty()) continue;
            const auto [x0, x1] = rangeOf(v.x, weight);
            const auto [z0, z1] = rangeOf(v.z, weight);
            Band(seed, wave, layerOf(layer, f), {x0, x1, z0, z1}).add(v.x.data(), v.z.data(), weight.data(), v.spot.data(), weight.size(), out.data());
        }
        return out;
    }

    // The same with its slopes, along the axes of the first chart of each
    // place, all times `scale` and added to what is there.
    struct Field {
        std::vector<double> y, dx, dz;
        explicit Field(size_t n) : y(n), dx(n), dz(n) {}
    };
    void addSlopes(double wave, int layer, double scale, Field& out) {
        if (wave >= deepest) {
            const Deep noise(seed, wave, layer, up);
            for (size_t k = 0; k < size(); ++k) {
                const Vec g = noise.slope(up[k]), z = cross(east[k], up[k]);
                out.y[k] += scale * noise(up[k]), out.dx[k] += scale * dot(g, east[k]), out.dz[k] += scale * dot(g, z);
            }
            return;
        }
        const auto& weights = weightsOf(wave);
        std::vector<double> y(size()), dx(size()), dz(size());
        for (int f = 0; f < 6; ++f) {
            const View& v = views[f];
            if (weights[f].empty()) continue;
            const size_t count = v.spot.size();
            const auto [x0, x1] = rangeOf(v.x, weights[f]);
            const auto [z0, z1] = rangeOf(v.z, weights[f]);
            std::fill(y.begin(), y.end(), 0), std::fill(dx.begin(), dx.end(), 0), std::fill(dz.begin(), dz.end(), 0);
            Band(seed, wave, layerOf(layer, f), {x0, x1, z0, z1}).addSlopes(v.x.data(), v.z.data(), weights[f].data(), v.spot.data(), count, y.data(), dx.data(), dz.data());
            for (size_t i = 0; i < count; ++i) {
                const int k = v.spot[i];
                out.y[k] += scale * y[k], out.dx[k] += scale * (dx[k] * v.cosine[i] - dz[k] * v.sine[i]), out.dz[k] += scale * (dx[k] * v.sine[i] + dz[k] * v.cosine[i]);
            }
        }
    }
    // How the mountains of a source rise, across 30 km, along the same axes.
    void slopesOf(const Landforms& forms, double scale, Field& out) const;
    // What an area on each face must hold to be asked for all places, moved by
    // up to `spare`.
    void widen(double wave, double spare, std::array<Band::Area, 6>& area) const {
        for (int f = 0; f < 6; ++f) {
            const View& v = views[f];
            auto& a = area[f];
            for (size_t i = 0; i < v.x.size(); ++i)
                if (weightOf(wave, v.a[i], v.b[i]) > 0)
                    a = {std::min(a.x0, v.x[i] - spare), std::max(a.x1, v.x[i] + spare), std::min(a.z0, v.z[i] - spare), std::max(a.z1, v.z[i] + spare)};
        }
    }
    // Stripes of one wavelength for the places of some sheets, on the faces that
    // see any of them.
    using Set = std::array<std::optional<Stripes>, 6>;
    static Set stripesFor(double wave, int layer, double spare, std::initializer_list<const Sheet*> sheets) {
        std::array<Band::Area, 6> area;
        area.fill({1e30, -1e30, 1e30, -1e30});
        Set out;
        for (const Sheet* s : sheets) {
            s->widen(wave, spare, area);
            for (int f = 0; f < 6; ++f)
                if (area[f].x0 <= area[f].x1) out[f].emplace(s->seed, wave, layerOf(layer, f), area[f]);
        }
        return out;
    }
    // Puts the pivots of a set on this sheet.
    void addPivots(Set& set) {
        for (int f = 0; f < 6; ++f)
            if (set[f]) {
                set[f]->findPivots(), set[f]->first = int(size());
                for (const auto& [x, z] : set[f]->pivots) add(Spot(fromChart(f, x, z)));
            }
    }
    // Lets crests run along vectors at the pivots.
    void aim(Set& set, const std::vector<double>& dx, const std::vector<double>& dz) const {
        for (int f = 0; f < 6; ++f) {
            const View& v = views[f];
            for (size_t k = 0; set[f] && k < set[f]->pivots.size(); ++k) {
                const int at = set[f]->first + int(k);
                const size_t i = size_t(std::lower_bound(v.spot.begin(), v.spot.end(), at) - v.spot.begin()); // they are in order
                const double c = v.cosine[i], s = v.sine[i], x = dx[at] * c + dz[at] * s, z = dz[at] * c - dx[at] * s, r = 1 / std::sqrt(x * x + z * z + 1e-30);
                set[f]->aim(k, x * r, z * r);
            }
        }
    }
    // (cos, sin) of the phase at each place, and as slopes of the sine the way
    // across the crests to where it grows. If the stripes are aimed, places
    // are moved by the slopes of `along`. If not, crests run along them. Only
    // for the first places, as many as the results hold.
    template <bool aimed> void stripes(double wave, const Set& set, const Field& along, Field& cosine, Field& sine) {
        std::vector<Stripes::Sum> sum(cosine.y.size());
        const auto& weights = weightsOf(wave);
        for (int f = 0; f < 6; ++f) {
            const View& v = views[f];
            const auto& weight = weights[f];
            for (size_t i = 0; i < weight.size() && size_t(v.spot[i]) < sum.size(); ++i) {
                if (weight[i] <= 0) continue;
                const int k = v.spot[i];
                const double c = v.cosine[i], s = v.sine[i], w = weight[i] * weight[i], x = along.dx[k] * c + along.dz[k] * s, z = along.dz[k] * c - along.dx[k] * s;
                Stripes::Sum& o = sum[k];
                if (!aimed) {
                    set[f]->template add<false>(v.x[i], v.z[i], x, z, w, o);
                    continue;
                }
                Stripes::Sum here;
                set[f]->template add<true>(v.x[i] + x, v.z[i] + z, 0, 0, w, here);
                o.c += here.c, o.s += here.s, o.cx += here.cx * c - here.cz * s, o.cz += here.cx * s + here.cz * c;
                o.sx += here.sx * c - here.sz * s, o.sz += here.sx * s + here.sz * c;
            }
        }
        for (size_t k = 0; k < sum.size(); ++k) {
            const Stripes::Sum& o = sum[k];
            const double all = o.c * o.c + o.s * o.s;
            // Where pivots disagree the sum is short. Most of that is made up
            // for.
            const double r = 1.08 / std::sqrt(all + .16);
            cosine.y[k] = o.c * r, sine.y[k] = o.s * r;
            if (aimed) sine.dx[k] = (o.c * o.cx + o.s * o.sx) / (all + .02), sine.dz[k] = (o.c * o.cz + o.s * o.sz) / (all + .02);
            else sine.dx[k] = -along.dz[k], sine.dz[k] = along.dx[k];
        }
    }
    void add(const Spot& s) {
        for (int i = 0; i < s.count; ++i) {
            View& v = views[s.face[i]];
            v.spot.push_back(int(up.size())), v.x.push_back(s.x[i]), v.z.push_back(s.z[i]), v.a.push_back(s.a[i]), v.b.push_back(s.b[i]);
            v.cosine.push_back(s.cosine[i]), v.sine.push_back(s.sine[i]);
        }
        up.push_back(s.up), east.push_back(s.east(0));
    }
    // Calls back for each place and each face that has a weight there, with where
    // the place is on its chart, and with its share. The shares sum to 1.
    template <class Each> void onFaces(double wave, const Each& each) {
        const auto& weights = weightsOf(wave);
        for (int f = 0; f < 6; ++f)
            for (size_t i = 0; i < weights[f].size(); ++i)
                if (weights[f][i] > 0) each(f, size_t(views[f].spot[i]), views[f].x[i], views[f].z[i], weights[f][i] * weights[f][i]);
    }

  private:
    std::vector<Vec> east; // the x of the first chart
    // The spots that a face sees.
    struct View {
        std::vector<int> spot;
        std::vector<double> x, z, a, b, cosine, sine;
    };
    std::array<View, 6> views;
    using Weights = std::array<std::vector<double>, 6>;
    std::vector<std::pair<double, Weights>> known; // by wave, since many layers share one
    // Empty for a face without weight at all places.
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

void Sheet::slopesOf(const Landforms& forms, double scale, Field& out) const {
    constexpr double off = 15000;
    Sheet around(seed);
    for (size_t k = 0; k < size(); ++k) {
        const Vec z = cross(east[k], up[k]);
        for (const Vec& way : {east[k], east[k] * -1., z, z * -1.}) around.add(Spot(unit(up[k] + way * (off / Planet::radius))));
    }
    const auto land = forms.at(around.up, 8192, [&](int layer, double from, double to, double less) { return bandsOf(around, 8192, layer, from, to, less); });
    const auto high = [&](size_t i) { return land[i].mountains + land[i].height * 2e-4; };
    for (size_t k = 0; k < size(); ++k) out.dx[k] += scale * (high(4 * k) - high(4 * k + 1)) / (2 * off), out.dz[k] += scale * (high(4 * k + 2) - high(4 * k + 3)) / (2 * off);
}

// ---- Heights

double mix(double a, double b, double t) { return a + (b - a) * t; }

// What changes over tens of kilometers or more: where mountains are and of
// what kind. That takes many bands, so they are only asked for on a wide grid
// that is the same for all tiles, and splines go between its nodes. Tiles with
// cells as wide as that do without.
class Regions {
  public:
    enum { mount, old, mesa, base, relief, open, detail, finish, fields = 8 };
    using Values = std::array<double, fields>;
    const Landforms* forms; // or none, for the land as the scenes know it
    Regions(Sheet& at, double cell, const Landforms* forms) : forms(forms), cell(cell), direct(cell > 1024 || (forms && forms->finalHeights())) {
        if (direct) return;
        std::array<Band::Area, 6> area;
        area.fill({1e30, -1e30, 1e30, -1e30});
        at.widen(blended, step, area);
        for (int f = 0; f < 6; ++f) {
            Grid& g = grids[f];
            if (area[f].x0 > area[f].x1) continue;
            const auto node = [](double x) { return int64_t(std::floor(x / step)); };
            g.i0 = node(area[f].x0) - 1, g.j0 = node(area[f].z0) - 1, g.m = int(node(area[f].x1) + 3 - g.i0);
            Sheet nodes(at.seed);
            for (int64_t j = g.j0; j < node(area[f].z1) + 3; ++j)
                for (int i = 0; i < g.m; ++i) nodes.add(Spot(fromChart(f, double(g.i0 + i) * step, double(j) * step)));
            g.values = make(nodes, 0, forms);
        }
    }
    std::vector<Values> at(Sheet& places) const {
        if (direct) return make(places, cell, forms);
        std::vector<Values> out(places.size(), Values{});
        places.onFaces(blended, [&](int f, size_t k, double x, double z, double weight) {
            const Grid& g = grids[f];
            const Band::Spline s(x / step, g.i0), t(z / step, g.j0);
            Four low{}, high{};
            for (int q = 0; q < 4; ++q)
                for (int p = 0; p < 4; ++p) {
                    Four a, b;
                    const double w = weight * t.w[q] * s.w[p], *v = g.values[size_t(t.at + q) * g.m + s.at + p].data();
                    std::memcpy(&a, v, sizeof a), std::memcpy(&b, v + 4, sizeof b);
                    low += w * a, high += w * b;
                }
            for (int i = 0; i < 4; ++i) out[k][i] += low[i], out[k][i + 4] += high[i];
        });
        return out;
    }

  private:
    typedef double Four __attribute__((vector_size(32)));
    static constexpr double step = 4096, blended = 16384;
    double cell;
    bool direct;
    struct Grid { int64_t i0, j0; int m; std::vector<Values> values; };
    std::array<Grid, 6> grids;
    static std::vector<Values> make(Sheet& at, double cell, const Landforms* forms) {
        const auto sum = [&](int layer, double from, double to, double less) { return bandsOf(at, cell, layer, from, to, less); };
        if (forms) {
            const auto land = forms->at(at.up, cell, sum);
            if (forms->finalHeights()) {
                std::vector<Values> out(at.size(), Values{});
                for (size_t k = 0; k < out.size(); ++k) {
                    out[k][base] = land[k].height;
                    const auto& rgb = land[k].finish;
                    if (rgb[3] >= 0) {
                        // Keep the high byte finite and above the existing
                        // ocean and legacy ground flags. The direct survey
                        // path copies the integer without interpolation.
                        uint32_t packed = uint32_t(64+std::lround(62*rgb[3])) << 24;
                        for (int i=0; i<3; ++i)
                            packed |= uint32_t(std::lround(255*std::sqrt(rgb[i]))) << (8*i);
                        out[k][finish] = packed;
                    }
                }
                return out;
            }
            const auto table = sum(37, 1 << 20, 1 << 19, .6), lift = sum(2, 1 << 18, 1 << 15, .85), fields = sum(14, 1 << 20, 1 << 15, .8);
            std::vector<Values> out(at.size(), Values{});
            for (size_t k = 0; k < out.size(); ++k) {
                Values& o = out[k];
                const Landform& l = land[k];
                o[mount] = l.mountains, o[old] = l.worn, o[detail] = l.detail;
                o[mesa] = rules::step(.7, 1.5, table[k]) * rules::step(.45, .15, l.mountains) * rules::step(150, 500, l.height), o[base] = l.height + 300 * o[mesa];
                o[relief] = l.detail * (mix(.004 + .014 * rules::step(-1, 1.5, lift[k]), mix(.092, .05, l.worn), l.mountains) + .06 * o[mesa]);
                o[open] = fields[k];
            }
            return out;
        }
        // Uplands the size of countries, and chains of mountains along the
        // lines where one noise crosses zero, broken where another is low.
        const auto upland = sum(31, 1 << 22, 1 << 17, .6), chain = sum(32, 1 << 22, 1 << 16, .55), breaks = sum(33, 1 << 21, 1 << 18, .6);
        // Some mountains are higher than others, and some are old and worn.
        // Some land outside of them is a plateau with canyons.
        const auto tall = sum(34, 1 << 20, 1 << 18, .7), worn = sum(36, 1 << 20, 1 << 18, .6), table = sum(37, 1 << 20, 1 << 19, .6);
        const auto lift = sum(2, 1 << 18, 1 << 15, .85), fields = sum(14, 1 << 20, 1 << 15, .8);
        std::vector<Values> out(at.size(), Values{});
        for (size_t k = 0; k < out.size(); ++k) {
            Values& o = out[k];
            const double near = 1 - std::sqrt(chain[k] * chain[k] + .01) / .6, core = rules::step(.15, .95, near + .17 * lift[k]);
            o[mount] = rules::step(-.35, .6, near + .13 * lift[k]) * rules::step(-1.2, .5, breaks[k]);
            o[old] = rules::step(.1, 1, worn[k]), o[mesa] = rules::step(.7, 1.5, table[k]) * rules::step(.45, .15, o[mount]);
            const double high = 550 + 1050 * core + 450 * clip(tall[k], -.7, 1.3) + 200 * lift[k] - 550 * o[old];
            o[base] = 150 + 700 * rules::step(-.6, 2.4, upland[k]) * (1 - .5 * o[mount]) + o[mount] * high + 300 * o[mesa];
            o[relief] = mix(.004 + .014 * rules::step(-1, 1.5, lift[k]), mix(.092, .05, o[old]), o[mount]) + .06 * o[mesa];
            o[open] = fields[k];
        }
        return out;
    }
};

// Rain shapes land that has a slope: gullies run down it side by side, and
// smaller ones run down their sides. No water flows here. Each octave is a set
// of stripes along the slope of the ground so far, which the octaves before it
// have turned, so its valleys join theirs like branches of a tree. Clay John,
// Felix Westin and Rune Skovbo Johansen found this out. On crests and valley
// floors an octave fades to a share of its height or depth, which makes the
// first sharp and the second flat. The faded part gets half as wide with each
// octave.

// Every octave has half the wavelength of the one before. Its height is this
// times the wavelength, times what a place has of relief.
constexpr double firstWave = 12288, octaves[] = {.8, .95, 1.1, 1.15, 1.1, 1, .85, .7, .55, .45, .4, .35};
constexpr double range = 40000; // from one range of mountains to the next
constexpr double depth = .62;   // of the stripes of an octave, against its crests

// Soil and age smooth the small shapes, and bare rock is rough.
constexpr double small = 800;
double softness(double y, double old) { return .5 + .8 * (1 - old) * step(500, 1900, y); }

// Height of the ground, and at what share of their wavelength octaves stand.
// Where there is water, `shore` is the level of its surface, and elsewhere far
// below.
struct Heights {
    std::vector<double> y, relief, shore;
    std::vector<Regions::Values> land; // if a source of landforms has made it, since that takes time
};

// 0 at 0 with no slope there, then rising like x beyond `round`, and at last
// bending to 1 at 1.
double opened(double x, double round) {
    const double t = std::min(1., x < round ? .5 * x * x / round : x - .5 * round);
    return t * (2 - t);
}
// The greater of two, without a fold.
double over(double a, double b, double round) { return .5 * (a + b + std::sqrt((a - b) * (a - b) + round * round)); }

// Ranges, and the widest valleys between their side ridges. Each octave of
// these turns within about one of its waves, so every pivot looks up the slope
// at its own place. There are few of them around a tile.
class Drainage {
  public:
    static constexpr double farthest = 4000; // that ridges are bent
    static constexpr int most = 3;
    Sheet::Set ranges;
    std::array<Sheet::Set, most> valleys;
    Drainage(const Sheet& at, double cell, const Landforms* forms) {
        if (shown(range, cell) <= 0) return;
        Sheet narrow(at.seed), wide(at.seed);
        // The pivots of an octave need the result of all wider ones, so the finest
        // come first.
        size_t finer[most]; // how many pivots have a use for an octave
        for (int o = most; o-- > 0;)
            if (const double wave = firstWave / (1 << o); shown(wave, cell) > 0) {
                finer[o] = narrow.size(), valleys[o] = Sheet::stripesFor(wave, 41, farthest, {&at, &narrow});
                narrow.addPivots(valleys[o]);
            }
        ranges = Sheet::stripesFor(range, 40, farthest, {&at, &narrow}), wide.addPivots(ranges);
        // Ranges run along the chain, more or less.
        Sheet::Field chain(wide.size());
        double a = 1;
        if (forms) wide.slopesOf(*forms, 2.5, chain);
        else for (double wave = 1 << 22; wave >= 1 << 16; wave /= 2, a *= .55) wide.addSlopes(wave, 32, a, chain);
        wide.addSlopes(1 << 18, 35, .08, chain), wide.addSlopes(1 << 17, 35, .06, chain);
        for (double& d : chain.dx) d = -d;
        wide.aim(ranges, chain.dz, chain.dx);
        if (!narrow.size()) return;
        Sheet::Field up(narrow.size()), cosine(narrow.size()), sine(narrow.size());
        const auto bend = bent(narrow);
        narrow.addSlopes(32768, 1, 245, up), narrow.addSlopes(16384, 1, 123, up);
        narrow.stripes<true>(range, ranges, bend, cosine, sine);
        for (size_t k = 0; k < narrow.size(); ++k) {
            const double turn = -640 * 2 * M_PI / range * sine.y[k];
            up.dx[k] += turn * sine.dx[k], up.dz[k] += turn * sine.dz[k];
            const double r = 1 / (std::sqrt(up.dx[k] * up.dx[k] + up.dz[k] * up.dz[k]) + 1e-6);
            up.dx[k] *= r, up.dz[k] *= r;
        }
        for (int o = 0; o < most && shown(firstWave / (1 << o), cell) > 0; ++o) {
            const double wave = firstWave / (1 << o);
            narrow.aim(valleys[o], up.dx, up.dz);
            cosine = sine = Sheet::Field(finer[o]);
            narrow.stripes<true>(wave, valleys[o], bend, cosine, sine);
            follow(up, sine), narrow.addSlopes(wave / 1.5, 3, .04 * wave, up);
        }
    }
    // Turns the way up by the sides of the valleys of an octave. They all
    // count as equally steep.
    static void follow(Sheet::Field& up, const Sheet::Field& sine) {
        for (size_t k = 0; k < sine.y.size(); ++k) {
            const double turn = sine.y[k] > 0 ? -1.1 : 1.1;
            up.dx[k] += turn * sine.dx[k], up.dz[k] += turn * sine.dz[k];
        }
    }
    // How far the lines of ridges are moved, as the slopes of a field.
    static Sheet::Field bent(Sheet& at) {
        Sheet::Field out(at.size());
        at.addSlopes(20000, 4, 6.4e6, out), at.addSlopes(8192, 4, 1.1e6, out);
        for (size_t k = 0; k < out.y.size(); ++k) {
            const double r = 1 / std::sqrt(1 + (out.dx[k] * out.dx[k] + out.dz[k] * out.dz[k]) / (farthest * farthest));
            out.dx[k] *= r, out.dz[k] *= r;
        }
        return out;
    }
};

Heights freeHeightsOf(Sheet& at, const Regions& regions, double cell, double sea) {
    const size_t count = at.size();
    auto land = regions.at(at);
    Heights out{std::vector<double>(count), std::vector<double>(count), std::vector<double>(count, sea), {}};
    if (regions.forms && regions.forms->finalHeights()) {
        for (size_t k = 0; k < count; ++k) out.y[k] = land[k][Regions::base];
        out.land = std::move(land);
        return out;
    }
    const Drainage drainage(at, cell, regions.forms);
    auto& y = out.y;
    std::vector<double> mask(count), target(count), slopes(count, 1); // all but floors of valleys
    Sheet::Field cosine(count), sine(count), bend(0), up(count), along(count);
    const auto& c = cosine.y;
    const auto& s = sine.y;
    // The large shape: ranges, and noise that makes them higher and lower.
    for (double wave : {32768., 16384.})
        if (const double a = .0075 * wave * shown(wave, cell); a > 0) {
            const auto noise = at.band(wave, 1);
            for (size_t k = 0; k < count; ++k) y[k] += a * noise[k];
        }
    if (const double seen = shown(range, cell); seen > 0) {
        bend = Drainage::bent(at);
        at.stripes<true>(range, drainage.ranges, bend, cosine, sine);
        for (size_t k = 0; k < count; ++k) y[k] += 640 * seen * c[k];
    }
    // The weight of an octave, or else what it fades to: 1 on crests
    // and -1 on floors.
    for (size_t k = 0; k < count; ++k) {
        const auto& l = land[k];
        target[k] = y[k] / std::sqrt(y[k] * y[k] + 5e5) * (1 - l[Regions::mesa]), mask[k] = mix(.4, 1, opened(2.6 * std::abs(s[k]), .3));
        const double rises = y[k] * (.12 + .88 * l[Regions::mount]);
        y[k] = l[Regions::base] + (regions.forms ? rises * l[Regions::detail] : rises);
        out.relief[k] = l[Regions::relief];
    }
    double wave = firstWave;
    for (size_t o = 0; o < std::size(octaves); ++o, wave /= 2) {
        const double weight = shown(wave, cell);
        if (weight > 0 && o < Drainage::most) at.stripes<true>(wave, drainage.valleys[o], bend, cosine, sine);
        else if (weight > 0) {
            for (size_t k = 0; k < count; ++k) {
                const double g = std::sqrt(up.dx[k] * up.dx[k] + up.dz[k] * up.dz[k]), r = 1 / (g + 1e-6);
                along.dx[k] = up.dx[k] * r, along.dz[k] = up.dz[k] * r;
                mask[k] *= step(.5, 1.2, g); // nothing runs down where it is flat
            }
            at.stripes<false>(wave, Sheet::stripesFor(wave, 41, 0, {&at}), along, cosine, sine);
        }
        // No crest is sharper than a cell. Wide valleys have a floor.
        const double blunt = 2 * M_PI * 2 * cell / wave, round = clip(40 * cell / wave, .05, 1), low = wave > 10000 ? -.93 : wave > 5000 ? -.97 : -1.2;
        for (size_t k = 0; k < count; ++k) {
            const auto& l = land[k];
            const double a = octaves[o] * wave * l[Regions::relief] * (wave < small ? softness(y[k], l[Regions::old]) : 1);
            const double fade = .5 * target[k], rest = mask[k] * (2 - mask[k]);
            if (weight <= 0) {
                target[k] = fade * (1 - mask[k]), y[k] += a * target[k], mask[k] = rest * .6;
                continue;
            }
            const double dull = std::max(blunt, .03 + .8 * l[Regions::old]), top = wave > 2000 ? l[Regions::mesa] : 0;
            const double crest = 1 - 2 * (std::sqrt(2 * std::max(0., 1 - c[k]) + dull * dull) - dull) / (std::sqrt(4 + dull * dull) - dull);
            // Its mean is 0, so nothing rises or sinks where it is not seen. On
            // a plateau, only the valleys are left of it.
            double p = over(crest, low, .15);
            p += .273 / (1 + dull * (1.35 + .7 * dull)) - top * (over(p, -.1, .3) - .22);
            target[k] = fade + (weight * depth * p - fade) * mask[k], y[k] += a * target[k];
            // Where crests split, a wave has no phase and no side, and an octave
            // that has no pivots of its own cannot follow it.
            const double length = s[k] * s[k] + c[k] * c[k];
            const double side = o + 1 < Drainage::most ? std::sqrt(s[k] * s[k] + .5 * std::max(0., .8 - length)) : std::abs(s[k]) * step(.05, .6, length);
            const double floor = step(low + .25, low, crest);
            slopes[k] *= 1 - floor;
            mask[k] = rest * opened(2.2 * side, round) * (1 - floor) * (1 - .85 * top * step(-.4, .1, crest));
        }
        // The slope that the next octave follows, at first that along the last
        // stripes with pivots of their own. It turns at once on a crest, but
        // the next octave is not seen there.
        if (o + 1 == Drainage::most)
            for (size_t k = 0; k < count; ++k) up.dx[k] = sine.dz[k], up.dz[k] = -sine.dx[k];
        if (weight > 0 && o + 1 >= Drainage::most) Drainage::follow(up, sine);
        // Uneven ground. On crests it is made of pointed summits with round
        // passes between them, and small shapes fill in for missing gullies.
        if (const double size = wave / 1.5, seen = shown(size, cell); wave > 20 && seen > 0) {
            const auto noise = at.band(size, 3);
            const double tip = std::max(.05, 12 * cell / size), mean = std::sqrt(.58 + tip * tip);
            for (size_t k = 0; k < count; ++k) {
                const auto& l = land[k];
                const double sharp = (wave > 4000 ? .7 : wave > 200 ? 1.5 : .3) * (1 - mask[k]) * step(-.05, .25, target[k]) * (1 - l[Regions::old]) * l[Regions::mount];
                const double part = (wave > 700 ? std::max(.04, .5 + 1.1 * target[k]) : (1 - mask[k]) * (.08 + .92 * slopes[k])) * (1 - .8 * l[Regions::mesa]);
                y[k] += seen * .22 * wave * l[Regions::relief] * (part * noise[k] + sharp * (mean - std::sqrt(noise[k] * noise[k] + tip * tip)));
            }
        }
    }
    // Layers of rock make steps of the sides of canyons.
    if (const double seen = shown(150, cell); seen > 0)
        for (size_t k = 0; k < count; ++k) y[k] += seen * land[k][Regions::mesa] * (8 * std::sin(y[k] * (2 * M_PI / 83)) + 4 * std::sin(y[k] * (2 * M_PI / 47)));
    // Land is made as if there were no seas, so hollows flatten out above 0. Few
    // summits reach far above the others.
    if (regions.forms) {
        for (double& h : y) h -= .6 * over(h - 4600, 0, 500);
        out.land = land;
    } else
        for (double& h : y) h = over(h, 14, 60) - .6 * over(h - 3400, 0, 500);
    return out;
}

// The same with hollows for lakes. A shore winds in and out with noise. Inside
// of it the ground is a bowl, and outside it rises to where it was before.
Heights heightsOf(Sheet& at, const Regions& regions, double cell, double sea, const std::vector<Planet::Body>& lakes) {
    Heights out = freeHeightsOf(at, regions, cell, sea);
    for (const auto& lake : lakes) {
        std::vector<double> far(at.size());
        double nearest = 1e30;
        for (size_t k = 0; k < at.size(); ++k) {
            const Vec d = at.up[k] - lake.middle;
            nearest = std::min(nearest, far[k] = std::sqrt(dot(d, d)) * Planet::radius / lake.radius);
        }
        // The noise below brings places nearer by up to 1.53 times. No shore may
        // go further out than `reach` for that, so 2.6 of them are the end of all
        // that a lake changes, for each tile and place alike.
        constexpr double reach = Planet::Body::reach;
        if (nearest > 2.6 * reach) continue;
        const auto plain = far;
        for (const auto& [share, strength] : {std::pair{1.1, .10}, {.55, .06}, {.28, .035}}) {
            // Whole powers of 2 let bands meet on all tiles.
            const double wave = std::exp2(std::round(std::log2(share * lake.radius))), seen = shown(wave, cell);
            if (seen <= 0) continue;
            const auto noise = at.band(wave, 51);
            for (size_t k = 0; k < at.size(); ++k) far[k] *= 1 + seen * strength * clip(noise[k], -2, 2);
        }
        for (size_t k = 0; k < at.size(); ++k) {
            const double x = std::max(far[k], plain[k] / reach);
            if (x > 2.6) continue;
            double& y = out.y[k];
            // The rim holds the surface in, also where the land falls away.
            const double rim = step(2.6, 1.7, x), high = lake.level + .8 + .06 * lake.depth;
            y = mix(y, over(y, high, 3), rim);
            const double bowl = lake.level + lake.depth * (x < 1 ? x * x - 1 : 1.6 * (x - 1)), inside = step(Planet::Body::most, 1, x);
            y = mix(y, bowl, inside);
            if (x < Planet::Body::most) out.shore[k] = std::max(sea, lake.level);
        }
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

// Trees up to a line, then meadows, then snow. Rock shows where it is too steep
// for them, scree lies below that, and fields are on low and even ground.
// `snow` counts from the middle of that line, for ground above it and below.
constexpr double treeLine = 1350;
constexpr Snow::From snowEverywhere{600, 1e9};
Land::Cover coverAt(double y, double slope, double wide, double mid, double fine, double fields, const Snow::From& snow) {
    const double tone = wide * .5 + mid + fine, line = treeLine + 110 * mid + 60 * fine, above = y - line, bare = step(-300, 700, above);
    if (slope > .85 - .17 * bare + .08 * fine) return tone > 0 ? Land::Rock1 : Land::Rock0;
    if (above > (above > 0 ? snow.open : snow.forest) + 500 * std::max(0., slope - .5)) return Land::Snow;
    if (above > 0) return slope > .72 - .12 * bare + .06 * mid ? Land::Rock0 : Land::Meadow1;
    if (y < fields && slope < .2 && wide + .7 * mid > 0) return tone > .9 ? Land::Field : mid > 0 ? Land::Meadow0 : Land::Meadow1;
    if (mid + .8 * fine > 1.9 && y < 900) return Land::Forest3;
    return tone < -.9 ? Land::Forest2 : tone > .9 ? Land::Forest1 : Land::Forest0;
}

// Gravel along a shore, and darker stones below it. Nothing grows on either.
Land::Cover shoreAt(double above) { return above < -.3 ? Land::Rock1 : Land::Rock0; }

// Covers of n x n cells, from points and heights at their corners that are
// `row` apart. A wide cell has many: one of them by chance, so that all cells
// together have the right shares, and the mean of their colors. `bare` is that
// mean where no tree stands in the forest, for cells wide enough to have many.
struct Covers { std::vector<Land::Cover> kind; std::vector<Small> color, bare; };
// On `barren` ground there is only rock of that color, and snow.
Covers coversOf(Sheet& middle, const Regions& regions, const Vec* p, const Heights& h, int row, const Snow* snow, double sea, const std::optional<Small>& barren, bool scattered = false) {
    const auto left = [&](Land::Cover kind, double tone) {
        // Explicit placements replace the procedural canopy at every scale,
        // including the averaged ground colour and its forest litter.
        if (scattered && forested(kind)) return Land::Meadow0;
        return !barren || kind == Land::Snow ? kind : tone > 0 ? Land::Rock1 : Land::Rock0;
    };
    const auto paint = [&](Land::Cover kind) {
        if (!barren || kind == Land::Snow) return Land::coverColors[kind];
        const float light = kind == Land::Rock1 ? .85f : 1.15f; // as far apart as the two rocks of coverColors
        return Small{std::min(1.f, light * (*barren)[0]), std::min(1.f, light * (*barren)[1]), std::min(1.f, light * (*barren)[2])};
    };
    const double c = middle.cell;
    // Some regions are open, and some are all forest. No map shows a line at
    // one height where fields end.
    std::vector<Regions::Values> wide;
    if (h.land.empty()) wide = regions.at(middle);
    else
        for (size_t k = 0; k < middle.size(); ++k) {
            // What a source says of the corners does for the middle as well.
            const size_t a = k / middle.n * row + k % middle.n + row + 1;
            wide.push_back({});
            for (int i = 0; i < Regions::fields; ++i) wide[k][i] = (h.land[a][i] + h.land[a + 1][i] + h.land[a + row][i] + h.land[a + row + 1][i]) / 4;
        }
    const auto near = bandsOf(middle, c, 14, 1 << 14, 1 << 13, .8);
    // The share of a band that the middle of a cell can show. The rest is random.
    double known[3], chance[3];
    std::vector<double> bands[3];
    for (int b = 0; b < 3; ++b) {
        const double wave = 4096 >> 2 * b;
        known[b] = step(1, 2, wave / (2 * c)), chance[b] = .95 * std::sqrt(1 - known[b] * known[b]);
        bands[b] = known[b] > 0 ? middle.band(wave, 11 + b) : std::vector<double>(middle.size());
    }
    // Squares of the slopes and heights that ranges and octaves still missing
    // would add, against those of the 8 m that trees go by, for a relief of 1.
    // The factors are measured. Small octaves count apart, for their softness.
    const int samples = c < 16 ? 1 : 8;
    double steeper[2]{}, higher = 0, wave = firstWave;
    for (const auto& [size, all] : {std::pair{range, 4800.}, {32768., 3300.}, {16384., 1600.}}) {
        const double seen = shown(size, c);
        higher += (1 - seen * seen) * all * all;
    }
    for (const double strength : octaves) {
        const double a = shown(wave, 8), b = shown(wave, c), more = (a * a - b * b) * strength * strength;
        steeper[wave < small] += 4 * more, higher += .1 * wave * wave * more, wave /= 2;
    }
    higher = std::sqrt(std::max(0., higher));
    const auto tiny = samples == 1 ? middle.band(64, 15) : std::vector<double>();
    const size_t count = middle.size();
    Covers out{std::vector<Land::Cover>(count), std::vector<Small>(count), std::vector<Small>(samples > 1 ? count : 0)};
    const auto& first = middle.up[0];
    Random random{tupleHash({middle.seed, int64_t(c), int64_t(first[0] * 0x1p40), int64_t(first[1] * 0x1p40), int64_t(first[2] * 0x1p40), 10})};
    const auto normal = [&](double spread) { return 2.45 * spread * (random.uniform() + random.uniform() - 1); };
    for (size_t k = 0; k < count; ++k) {
        const size_t a = k / middle.n * row + k % middle.n + row + 1, b = a + row;
        const Vec slope = slopeOf(cross(p[b] + p[b + 1] - p[a] - p[a + 1], p[a + 1] + p[b + 1] - p[a] - p[b]), middle.up[k]);
        const double region = wide[k][Regions::open] + .26 * near[k];
        const double y = (h.y[a] + h.y[a + 1] + h.y[b] + h.y[b + 1]) / 4, steep = std::sqrt(dot(slope, slope)), fields = 400 + 130 * region;
        Snow::From white = snowEverywhere;
        if (snow) white = snow->at(std::asin(std::clamp(middle.up[k][1], -1., 1.))), white.open += sea - treeLine, white.forest += sea - treeLine;
        if (samples == 1) {
            // Borders are irregular, not smooth lines.
            const Vec& q = middle.up[k];
            Random own{mixed(uint64_t(int64_t(q[0] * 0x1p40)) ^ mixed(uint64_t(int64_t(q[1] * 0x1p40)) ^ mixed(uint64_t(int64_t(q[2] * 0x1p40)) ^ 11)))};
            const double fray = 2.45 * (own.uniform() + own.uniform() - 1), spot = own.uniform(-.12, .12);
            out.kind[k] = left(coverAt(y + 6 * fray, steep + .015 * fray, bands[0][k] + .5 * region, bands[1][k], bands[2][k] + spot + .5 * tiny[k], fields, white), bands[1][k] + bands[2][k]);
            if (const double above = y - h.shore[a]; above < 1.1 + .5 * fray) out.kind[k] = shoreAt(above + .4 * fray);
            out.color[k] = paint(out.kind[k]);
            continue;
        }
        const double relief = (h.relief[a] + h.relief[b + 1]) / 2, soft = softness(y, wide[k][Regions::old]);
        const double more = std::sqrt(std::max(0., steeper[0] + soft * soft * steeper[1])) * relief, rise = 12 + higher * relief;
        const double above = y - h.shore[a];
        double sum[3]{}, soil[3]{};
        for (int s = 0; s < samples; ++s) {
            double tone[3];
            for (int b = 0; b < 3; ++b) tone[b] = known[b] * bands[b][k] + (known[b] < 1 ? normal(chance[b]) : 0);
            // Some places are even and some rough.
            const double rough = random.uniform(0, 1.7) * more, a = steep + normal(rough), b = normal(rough);
            const auto kind = left(coverAt(y + normal(rise), std::sqrt(a * a + b * b), tone[0] + .5 * region, tone[1], tone[2], fields, white), tone[1] + tone[2]);
            const auto shown = above < 1.1 ? shoreAt(above) : kind;
            if (!s) out.kind[k] = shown;
            const auto seen = paint(shown), below = forested(shown) ? Land::coverColors[Land::Soil] : seen;
            for (int i = 0; i < 3; ++i) sum[i] += seen[i], soil[i] += below[i];
        }
        out.color[k] = small3({sum[0] / samples, sum[1] / samples, sum[2] / samples});
        out.bare[k] = small3({soil[0] / samples, soil[1] / samples, soil[2] / samples});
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
        const double size = tile.size(), spare = 10 + size / 50; // a tile is bent on the chart of its neighbor
        for (int k = 0; k < 9; ++k) {
            const Spot s(direction(tile.face, tile.west() + k % 3 * size / 2, tile.north() + k / 3 * size / 2));
            for (int i = 0; i < s.count; ++i) {
                auto& a = area[s.face[i]];
                far[s.face[i]] = std::max(far[s.face[i]], std::min(s.a[i], s.b[i]) * Planet::radius + spare);
                a = {std::min(a.x0, s.x[i] - spare), std::max(a.x1, s.x[i] + spare), std::min(a.z0, s.z[i] - spare), std::max(a.z1, s.z[i] + spare)};
            }
        }
        for (double wave : {256., 64.}) {
            // Random values replace patches smaller than a cell, as in Land.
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

// Whole trees stand on soil, and coarse ground has the green of the forest
// instead. Clearings have to show their soil there too, or they would turn
// green at the border of two tiles. Wide cells hold clearings and dense forest
// alike, so they stay green, and that comes on over a few levels.
void clearGround(Sheet& middle, Covers& covers) {
    const double clear = clip(std::log2(256 / middle.cell) / 3, 0, 1);
    if (clear <= 0 || covers.bare.empty() || covers.bare == covers.color) return;
    const auto wide = middle.band(256, 20 + closeness), small = middle.band(64, 20 + closeness); // as in Patches
    for (size_t k = 0; k < covers.color.size(); ++k) {
        const double soil = clear * (1 - greenOf(.55 * wide[k] + .4 * small[k]));
        for (int i = 0; i < 3; ++i) covers.color[k][i] += float(soil) * (covers.bare[k][i] - covers.color[k][i]);
    }
}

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

Planet::Tile Planet::Tile::sampleOwner(int i, int j, int& sample) const {
    const int64_t m = 8*count();
    int64_t a = 8*x+i, b = 8*z+j;
    const bool offX = a<0 || a>=m, offZ = b<0 || b>=m;
    Tile owner{face,level,std::clamp<int64_t>(a,0,m-1),std::clamp<int64_t>(b,0,m-1)};
    // At a cube vertex there are only three owners. The ignored fourth
    // corner has a finite measurement from the nearest real sample.
    if (offX != offZ) {
        owner.level -= 3; // neighbor uses the lattice count only
        owner = owner.neighbor(offX ? (a<0 ? 0 : 1) : (b<0 ? 2 : 3));
        owner.level = level;
    }
    sample = int((owner.z%8)*8 + owner.x%8);
    owner.x /= 8;
    owner.z /= 8;
    return owner;
}

Planet::Vec Planet::Tile::origin(double datum) const {
    const Vec p = direction(face, west() + size() / 2, north() + size() / 2) * datum;
    return {std::nearbyint(p[0]), std::nearbyint(p[1]), std::nearbyint(p[2])};
}

std::array<double, 2> Planet::within(const Vec& place, const Tile& tile) {
    const Face& a = faces[tile.face];
    const auto along = [&](double across) { return perAngle * std::atan(across / std::abs(place[a.n])); };
    return {along(a.sx * place[a.x]) - tile.west(), along(a.sz * place[a.z]) - tile.north()};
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

Planet::Ground::Contact Planet::Ground::contact(double x, double z) const {
    const double u = std::clamp(x / tile.cell(), 0., double(cells));
    const double v = std::clamp(z / tile.cell(), 0., double(cells));
    const int i = std::min(int(u), cells - 1), j = std::min(int(v), cells - 1);
    const double s = u - i, t = v - j;
    const int a = j * row + i, b = a + 1, c = a + row, d = c + 1;
    const auto sample = [&](int k, int l, int m, double f, double g) {
        const auto p = wide(point[k]);
        return Contact{p + (wide(point[l]) - p) * f + (wide(point[m]) - p) * g,
                       height[k] + (height[l] - height[k]) * f + (height[m] - height[k]) * g, {k, l, m}};
    };
    if (cutOther(point[a], point[b], point[c], point[d], small3(unit(origin))))
        return s + t <= 1 ? sample(a, b, c, s, t) : sample(d, b, c, 1 - t, 1 - s);
    return s >= t ? sample(a, b, d, s - t, t) : sample(a, c, d, t - s, s);
}

std::array<Planet::Ground::Sample, 64> Planet::Ground::surfaceSamples() const {
    std::array<Sample, 64> samples;
    // The centres are exactly grid vertices. Use their terrain normals so
    // grade takes account of physical cell spacing on each cube face.
    for (int j = 0; j < 8; ++j)
        for (int i = 0; i < 8; ++i) {
            const int k = ((j * 8 + 4) * row + i * 8 + 4);
            const auto up = unit(origin + wide(point[k])), n = wide(normal[k]);
            const double cosine = std::abs(dot(n, up));
            const auto tangent = cross(n, up);
            samples[j * 8 + i] = {height[k], std::sqrt(dot(tangent, tangent)) / std::max(cosine, 1.e-6)};
        }
    return samples;
}

Planet::Vec Planet::Ground::at(double x, double z) const {
    return onGrid(x, z, tile.cell(), [&](int i, int j) { return wide(point[size_t(j) * row + i]); });
}
double Planet::Ground::heightAt(double x, double z) const {
    return onGrid(x, z, tile.cell(), [&](int i, int j) { return double(height[size_t(j) * row + i]); });
}

Planet::Planet(int64_t seed, double sea, std::shared_ptr<const Landforms> forms) : seed(seed), forms(std::move(forms)) {
    if (sea < 0 && this->forms) level = 0;
    fraction = sea;
    if (this->forms && this->forms->finalHeights()) {
        level = 0;
        began = Vec{0, 0, radius};
        return;
    }
    if (fullSea()) {
        level = 0;
        began = Vec{0, 0, radius};
        return;
    }
    if (!(sea > 0)) return;
    // The level that so many of these places lie below, evenly spread.
    constexpr int count = 10000;
    std::vector<double> y(count);
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    const auto work = [&] {
        for (int k; (k = next++) < count;) {
            const double up = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - up * up), turn = k * M_PI * (3 - std::sqrt(5.));
            y[k] = height({r * std::cos(turn), up, r * std::sin(turn)}, 8);
        }
    };
    for (int k = std::min(16u, std::thread::hardware_concurrency() / 2); k > 1; --k) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
    std::sort(y.begin(), y.end());
    const double at = std::min(sea, 1.) * (count - 1);
    const int low = std::min(int(at), count - 2);
    level = mix(y[low], y[low + 1], at - low);
}

std::shared_ptr<const Landforms> platesFor(int64_t seed, double sea, int plateCount) {
    constexpr int count = 4000;
    Sheet places(seed);
    for (int k = 0; k < count; ++k) {
        const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), turn = k * M_PI * (3 - std::sqrt(5.));
        places.add(Spot(unit({r * std::cos(turn), y, r * std::sin(turn)})));
    }
    const auto tooDry = [&](double edge) {
        const auto land = plates(seed, edge, plateCount)->at(places.up, 4096, [&](int layer, double from, double to, double less) { return bandsOf(places, 4096, layer, from, to, less); });
        const auto wet = std::count_if(land.begin(), land.end(), [](const Landform& l) { return l.height < 0; });
        return double(wet) < sea * count;
    };
    double low = -2500, high = 4500;
    // Few plates, or little sea, need continents that reach further.
    while (high < 1e5 && !tooDry(high)) low = high, high *= 2;
    for (int step = 0; step < 12; ++step) {
        const double edge = (low + high) / 2;
        (tooDry(edge) ? high : low) = edge;
    }
    return plates(seed, (low + high) / 2, plateCount);
}

std::shared_ptr<const WorldMap> PlanetSpec::HeightMap::read() const {
    auto map = std::make_shared<const WorldMap>(path);
    map->requireTerrain(id, scale);
    return map;
}

std::optional<Planet::MapSample> Planet::mapSample(const Vec& up) const {
    if (!source) return {};
    return MapSample{mapSpec->id, source->read("height", up), mapSpec->scale};
}

Planet planetOf(const PlanetSpec& spec) {
    const auto value = [&](const char* key, double otherwise) { const auto it = spec.values.find(key); return it == spec.values.end() ? otherwise : it->second; };
    std::shared_ptr<const Landforms> forms;
    if (spec.radiusM && (*spec.radiusM < 100000 || *spec.radiusM > 20000000 ||
                         !spec.scalableSurface()))
        throw std::invalid_argument("radius needs a bare or streamed signed survey, height-map or continuous liquid or frozen sea and 100000 to 20000000 metres");
    if (spec.landforms != "noise" && spec.landforms != "plates") throw std::invalid_argument("There are no landforms called " + spec.landforms);
    if (spec.sea == 1 && !spec.lakes.empty()) throw std::invalid_argument("A continuous sea has no land for a lake");
    if (spec.landforms == "plates" && spec.sea != 1) forms = platesFor(int64_t(value("seed", double(spec.seed))), spec.sea, int(value("count", 0)));
    std::shared_ptr<const WorldMap> source;
    if (spec.heights) {
        if (forms || !spec.heights->finalHeights() || !spec.lakes.empty() || !(spec.sea > 0 && spec.sea < 1))
            throw std::invalid_argument("conflicting height-source settings");
        forms = spec.heights;
    }
    if (const auto& file = spec.heightMap) {
        if (forms || spec.sea != 0) throw std::invalid_argument("height-map needs a dry surface without other landforms");
        source = file->loaded ? file->loaded : file->read();
        forms = landformsFrom(source, file->scale);
    }
    Planet out = Planet(spec.seed, spec.sea, std::move(forms)).snowed(spec.snow).bared(spec.bare).iced(spec.ice);
    if (source) {
        out.source = std::move(source);
        out.mapSpec = spec.heightMap;
    }
    if (spec.heights) out.revision = spec.heightRevision;
    if (spec.heightMap || (spec.heights && spec.radiusM) || out.fullSea()) {
        // Use the datum at zero longitude and latitude as the authored frame.
        out.datum = spec.radiusM.value_or(int(Planet::radius));
        out.began = Vec{0, 0, out.datum};
    }
    // Groundless scenes can explicitly choose a seed-independent origin.
    if (spec.canonicalFrame) out.began = Vec{0, 0, out.datum};
    out.seaOf = spec.seaOf;
    if (spec.lakes.empty()) {
        out.placeScatter(spec.scatter);
        return out;
    }
    // Lakes lie around the start, which stays where it is without them.
    const Vec home = out.home(), up = unit(home), side = cross({0, 1, 0}, up);
    const Vec east = dot(side, side) > 1e-18 ? unit(side) : Vec{1, 0, 0}, south = cross(east, up);
    std::vector<Planet::Body> lakes;
    for (const auto& lake : spec.lakes) {
        Planet::Body body{unit(up * Planet::radius + east * lake.x + south * lake.z), lake.radius, lake.depth, lake.level, lake.liquid};
        if (body.level < 0) {
            // The lowest place around it, on the land as it was.
            const Vec a = unit(cross(body.middle, std::abs(body.middle[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), b = cross(body.middle, a);
            body.level = 1e30;
            for (int k = 0; k < 64; ++k) {
                const double turn = k * 2 * M_PI / 64, off = 1.3 * body.radius / Planet::radius;
                body.level = std::min(body.level, out.height(body.middle + (a * std::cos(turn) + b * std::sin(turn)) * off, 8) - 1);
            }
            body.level = std::max(1., body.level);
        }
        lakes.push_back(std::move(body));
    }
    out.lakes = std::move(lakes), out.began = home;
    out.placeScatter(spec.scatter);
    return out;
}

std::vector<Planet::Body> Planet::bodies() const {
    std::vector<Body> out;
    if (level != none && !ice) out.push_back({{0, 1, 0}, 0, 0, level, seaOf});
    out.insert(out.end(), lakes.begin(), lakes.end());
    return out;
}

Planet Planet::cleared(std::shared_ptr<const Clearing> boxes) const {
    Planet out = *this;
    out.clearing = std::move(boxes);
    out.placeScatter(sourcePatch);
    return out;
}

Planet Planet::snowed(std::shared_ptr<const Snow> table) const {
    Planet out = *this;
    out.snow = std::move(table);
    return out;
}

Planet Planet::bared(std::optional<Small> color) const {
    Planet out = *this;
    out.bare = color;
    return out;
}

Planet Planet::iced(std::optional<Small> color) const {
    Planet out = *this;
    out.ice = color;
    return out;
}

Vec Planet::home() const {
    if (began) return *began;
    if (!forms && (level == none || height(start, 2) > level + 2)) return start;
    if (const auto named = forms ? forms->start() : std::nullopt) return unit(*named) * (radius + height(*named, 2));
    const double sea = level == none ? 0 : level;
    // Rough land first, at a height and a latitude that are kind to a visitor.
    struct Place { Vec up; double score; };
    std::vector<Place> some;
    constexpr int count = 6000;
    for (int k = 0; k < count; ++k) {
        const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), turn = k * M_PI * (3 - std::sqrt(5.));
        if (std::abs(y) < .42 || std::abs(y) > .82) continue;
        const Vec up{r * std::cos(turn), y, r * std::sin(turn)};
        const double here = height(up, 4096) - sea, wide = height(up, 32768) - sea;
        if (here < 80 || here > 900 || wide < 100) continue;
        const Vec side = unit(cross(up, {0, 1, 0})), other = cross(up, side);
        double top = -1e9, low = 1e9;
        for (int i = 0; i < 8; ++i) {
            const double t = i * M_PI / 4, h = height(unit(up + (side * std::cos(t) + other * std::sin(t)) * (9000 / radius)), 2048) - sea;
            top = std::max(top, h), low = std::min(low, h);
        }
        if (low > 30 && top - here > 500) some.push_back({up, top - here});
    }
    std::stable_sort(some.begin(), some.end(), [](const Place& a, const Place& b) { return a.score > b.score; });
    // Then the best floor of a valley on tiles 16 km wide: it rises to both
    // sides, goes on along its length, and has a ridge near by.
    Place best{unit(start), -1e9};
    for (size_t k = 0; k < std::min(some.size(), size_t(40)); ++k) {
        Place here{{}, -1e9};
        const Tile tile = Planet::under(some[k].up, 7);
        const auto g = ground(tile);
        if (g.low < sea + 10) continue;
        const auto at = [&](int i, int j) { return double(g.height[size_t(j) * row + i]); };
        for (int j = 12; j <= cells - 12; ++j)
            for (int i = 12; i <= cells - 12; ++i) {
                const double h = at(i, j);
                if (h > sea + 700 || std::abs(at(i + 1, j) - at(i - 1, j)) + std::abs(at(i, j + 1) - at(i, j - 1)) > 60) continue;
                for (const auto& [a, b] : {std::pair{1, 0}, {0, 1}, {1, 1}, {1, -1}}) {
                    double sides = 1e9, along = 0, ridge = 0;
                    for (const int s : {-1, 1}) {
                        sides = std::min(sides, std::max(at(i + 4 * s * a, j + 4 * s * b), at(i + 6 * s * a, j + 6 * s * b)) - h);
                        along = std::max(along, std::abs(at(i - 6 * s * b, j + 6 * s * a) - h));
                        for (const int far : {8, 10, 12}) ridge = std::max(ridge, at(i + far * s * a, j + far * s * b) - h);
                    }
                    const double score = std::min(sides, 350.) + .5 * std::min(ridge, 900.) - 2 * along;
                    if (score > here.score && sides > 120) here = {unit(g.origin + wide(g.point[size_t(j) * row + i])), score};
                }
            }
        if (here.score < 0) continue;
        // Finer ground can fill a valley, so look at the sides again.
        const Vec side = unit(cross(here.up, {0, 1, 0})), other = cross(here.up, side);
        const double floor = height(here.up, 32);
        double sides = 0;
        for (int i = 0; i < 16; ++i) {
            const double t = i * M_PI / 16;
            const auto at = [&](double far) { return height(unit(here.up + (side * std::cos(t) + other * std::sin(t)) * (far / radius)), 32) - floor; };
            sides = std::max(sides, std::min(std::max(at(1000), at(1500)), std::max(at(-1000), at(-1500))));
        }
        here.score += 3 * std::min(sides, 200.);
        if (here.score > best.score) best = here;
    }
    if (best.score < 0 || height(best.up, 2) < sea + 2) {
        // No such valley: dry land about 200 m high, outside of the tropics and
        // the polar circles if there is some.
        double most = -1e9;
        for (int k = 0; k < count; ++k) {
            const double y = 1 - (2 * k + 1.) / count, r = std::sqrt(1 - y * y), turn = k * M_PI * (3 - std::sqrt(5.));
            const Vec up{r * std::cos(turn), y, r * std::sin(turn)};
            const double here = height(up, 8) - sea, kind = here < 10 ? here - 1e5 : -std::abs(here - 200) - (std::abs(y) < .42 || std::abs(y) > .82 ? 1000 : 0);
            if (kind > most) most = kind, best.up = up;
        }
    }
    return best.up * (radius + height(best.up, 2));
}

double Planet::height(const Vec& place, double cell) const {
    if (fullSea()) return -assumedDepth;
    // Noise and chart filtering use nominal metres. External probes specify physical cell widths.
    cell /= metresPerNominal();
    Sheet at(seed, place);
    return heightsOf(at, Regions(at, cell, forms.get()), cell, level, lakes).y[0];
}

int Planet::lakeAt(const Vec& up, double atLevel) const {
    for (size_t i = 0; i < lakes.size(); ++i) {
        const auto& lake = lakes[i];
        if (lake.level <= level || (atLevel != none && lake.level != atLevel)) continue;
        const Vec d = (up - lake.middle) * (datum + lake.level);
        const double reach = lake.radius * Body::reach;
        if (dot(d,d) <= reach*reach) return int(i);
    }
    return -1;
}

Planet::Water Planet::water(const Vec& place, double cell, bool shore) const {
    if (level == none && lakes.empty()) return {};
    // Use the usual no-shore search limit, half the circumference.
    if (fullSea()) return {level, assumedDepth, shore ? M_PI * datum : -1e9};
    Sheet here(seed, place);
    const auto h = heightsOf(here, Regions(here, cell, forms.get()), cell, level, lakes);
    Water out{h.shore[0], h.shore[0] - h.y[0]};
    if (!shore) return out;
    // Rings of places around this one, each wider than the one before, until
    // one is wet where this is dry or the other way. The ground is hardly
    // steeper than 1, so they can start as far away as the water is deep.
    constexpr int spokes = 16;
    constexpr double wider = 1.3, last = M_PI * radius;
    const Vec up = unit(place), side = unit(cross(up, std::abs(up[1]) < .9 ? Vec{0, 1, 0} : Vec{1, 0, 0})), other = cross(up, side);
    using Row = std::array<double, spokes>;
    double first = 0; // where the spokes start, a little further around with each ring
    const auto differs = [&](const Row& far, double wide) {
        Sheet at(seed);
        for (int k = 0; k < spokes; ++k) {
            const double turn = 2 * M_PI * (k + first) / spokes, a = far[k] / radius;
            at.add(Spot(unit(up * std::cos(a) + (side * std::cos(turn) + other * std::sin(turn)) * std::sin(a))));
        }
        const auto h = heightsOf(at, Regions(at, wide, forms.get()), wide, level, lakes);
        std::array<bool, spokes> found;
        for (int k = 0; k < spokes; ++k) found[k] = (h.shore[k] > h.y[k]) != out.wet();
        return found;
    };
    double far = last, before = 0;
    for (double r = std::max(2 * cell, .7 * std::abs(out.depth)); r < last; before = r, r *= wider, first += .382) {
        Row high;
        high.fill(r);
        const double fine = std::max(cell, r / 16);
        const auto found = differs(high, fine);
        if (std::none_of(found.begin(), found.end(), [](bool f) { return f; })) continue;
        Row low;
        low.fill(before);
        for (int step = 0; step < 5; ++step) {
            Row half;
            for (int k = 0; k < spokes; ++k) half[k] = (low[k] + high[k]) / 2;
            const auto past = differs(half, fine);
            for (int k = 0; k < spokes; ++k) (past[k] ? high : low)[k] = half[k];
        }
        for (int k = 0; k < spokes; ++k) if (found[k]) far = std::min(far, (low[k] + high[k]) / 2);
        break;
    }
    out.shore = out.wet() ? far : -far;
    return out;
}

namespace {
// What comes back out of water of a depth in meters, as a share of the light in
// red, green and blue: a pale green over a shallow floor and a dark blue where
// the floor no longer shows. Chosen by eye for a sea without reflections.
Small waterColor(double depth) {
    const double floor = std::exp(-depth / 12);
    return small3(Vec{.018, .050, .095} * (1 - floor) + Vec{.10, .20, .18} * floor);
}
} // namespace

// The boxes of the clearing that reach into a tile. Tiles are squares with a half
// diagonal of .71 of their size, but skewed ones near a corner of the cube reach
// up to .974. Up leans away from that of the scene, and so do mountains.
Clearing::Near Planet::clear(const Tile& tile) const {
    if (!clearing) return {};
    const Vec o = tile.origin(datum);
    const auto [x, z] = clearing->place(o);
    return clearing->around(o, tile.size() + 10 + 5000 * std::hypot(x, z) / radius);
}

// The corners of a cell in x and z of the scene.
static std::array<std::array<double, 2>, 4> corners(const Clearing& clearing, const Planet::Ground& g, int i, int j) {
    constexpr int row = Planet::cells + 1;
    const Small* a = &g.point[size_t(j) * row + i];
    const auto at = [&](const Small& p) { return clearing.place(wide(p) + g.origin); };
    return {at(a[0]), at(a[1]), at(a[row]), at(a[row + 1])};
}
// And what it lies in, a little wider, from two of them.
static Clearing::Box about(const Clearing& clearing, const Planet::Ground& g, int i, int j) {
    constexpr int row = Planet::cells + 1;
    const Small* a = &g.point[size_t(j) * row + i];
    const auto p = clearing.place(wide(a[0]) + g.origin), q = clearing.place(wide(a[row + 1]) + g.origin);
    const double x = (p[0] + q[0]) / 2, z = (p[1] + q[1]) / 2, r = .75 * std::hypot(p[0] - q[0], p[1] - q[1]);
    return {x - r, z - r, x + r, z + r};
}

Planet::Ground Planet::groundOf(const Tile& tile, bool trees, bool filled) const {
    // One more point on each side gives normals that all neighbors agree on.
    constexpr int n = row, wider = n + 2;
    Sheet at(seed, tile, tile.x * cells - 1, tile.z * cells - 1, wider, false);
    std::vector<Vec> p(at.size());
    Heights h;
    Covers covers;
    if (fullSea()) {
        // Use the same tile grid and normals as the surrounding terrain path.
        // No quantile search, plate fitting or land cover generation is needed.
        const double y = filled ? level : -assumedDepth;
        h.y.assign(p.size(), y);
        for (size_t k = 0; k < p.size(); ++k) p[k] = at.up[k] * (datum + y);
        covers.kind.assign(cells * cells, Land::Rock1);
        const auto color = filled ? ice.value_or(waterColor(assumedDepth)) : bare.value_or(Land::coverColors[Land::Rock1]);
        covers.color.assign(cells * cells, color);
    } else {
        const Regions regions(at, tile.cell(), forms.get());
        h = heightsOf(at, regions, tile.cell(), level, lakes);
        for (size_t k = 0; k < p.size(); ++k) p[k] = at.up[k] * (datum + h.y[k]);
        Sheet middle(seed, tile, tile.x * cells, tile.z * cells, cells, true);
        covers = coversOf(middle, regions, p.data(), h, wider, snow.get(), level == none ? 0 : level, bare, bool(patch));
        clearGround(middle, covers);
        if (filled) {
            for (size_t k = 0; k < covers.color.size(); ++k) {
                const size_t a = k / cells * wider + k % cells + wider + 1;
                if (const double depth = level - (h.y[a] + h.y[a + 1] + h.y[a + wider] + h.y[a + wider + 1]) / 4; depth > 0) covers.color[k] = ice ? *ice : waterColor(depth);
            }
            for (size_t k = 0; k < p.size(); ++k)
                if (h.y[k] < level) h.y[k] = level, p[k] = at.up[k] * (datum + level);
        }
    }
    Ground out{tile, tile.origin(datum), 1e30f, -1e30f, {}, {}, {}, {}, {}};
    // Points keep to a grid that all tiles of the level share, fine enough for
    // it and coarse enough for a float to hold them without rounding again.
    // Larger radii need a wider grid for the same angular extent. Coarse
    // tiles still fit in 24 bits with integral offsets at the upper limit.
    const int extra = datum > 2 * radius ? 2 : datum > radius ? 1 : 0;
    const double grid = std::ldexp(1., std::clamp(tile.level + extra, 5, 16) - 16);
    for (int j = 1; j <= n; ++j)
        for (int i = 1; i <= n; ++i) {
            const size_t k = size_t(j) * wider + i;
            Vec q;
            for (int a = 0; a < 3; ++a) q[a] = std::nearbyint(p[k][a] / grid) * grid - out.origin[a];
            out.point.push_back(small3(q));
            out.normal.push_back(small3(unit(cross(p[k + wider] - p[k - wider], p[k + 1] - p[k - 1]))));
            out.height.push_back(float(h.y[k]));
            if (!h.land.empty() && h.land[0][Regions::finish] > 0)
                out.finish.push_back(uint32_t(h.land[k][Regions::finish]));
            out.low = std::min(out.low, out.height.back()), out.high = std::max(out.high, out.height.back());
        }
    out.cover = std::move(covers.kind), out.color = std::move(covers.color);
    if (trees)
        for (size_t k = 0; k < out.cover.size(); ++k)
            if (forested(out.cover[k])) out.color[k] = Land::coverColors[out.cover[k] = Land::Soil];
    // From afar the ground has the color of its forest. In a clearing it is
    // soil, as it is close by.
    if (const auto around = clear(tile); !trees && around)
        for (int j = 0; j < cells; ++j)
            for (int i = 0; i < cells; ++i) {
                const size_t k = size_t(j) * cells + i;
                if (!forested(out.cover[k]) || !around->near(about(*clearing, out, i, j))) continue;
                const Remains left(*around, corners(*clearing, out, i, j));
                if (left.whole) continue;
                for (int c = 0; c < 3; ++c) out.color[k][c] = float(mix(Land::coverColors[Land::Soil][c], out.color[k][c], left.share));
                out.cut.emplace_back(int(k), left);
            }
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

namespace {
// Stable priority independent of input order, camera and tile load order.
// Mix FNV-1a over the UTF-8 ID so sequential suffixes spread across ranks.
uint64_t scatterRank(const std::string& id) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char c : id) h = (h ^ c) * 1099511628211ULL;
    return mixed(h);
}

uint32_t limitSmall(std::vector<ScatterPatch::Item>& items, const std::vector<Land::Model>& models) {
    if (items.size() <= Land::mostSmall) return 0;
    // The reader sorts trees first, then small meshes. Filtering preserves that order.
    const auto first = std::find_if(items.begin(), items.end(), [&](const auto& i) { return models[i.model].small(); });
    // Splitting the budgets preserves the primary subset when secondary
    // detail is added. Select after support tests, even across cell edges.
    const auto middle = std::partition(first, items.end(), [](const auto& i) { return !i.secondary; });
    const auto keep = [](auto begin, auto end, int count) {
        if (end - begin <= count) return end;
        std::nth_element(begin, begin + count, end, [](const auto& a, const auto& b) {
            const auto x = scatterRank(a.id), y = scatterRank(b.id);
            return x == y ? a.id < b.id : x < y;
        });
        return begin + count;
    };
    const auto mainEnd = keep(first, middle, Land::mostSmall);
    const auto extraEnd = keep(middle, items.end(), (ScatterPatch::layerFactor - 1) * Land::mostSmall);
    auto end = mainEnd;
    for (auto i = middle; i != extraEnd; ++i, ++end)
        if (end != i) *end = std::move(*i);
    const auto dropped = uint32_t(items.end() - end);
    items.erase(end, items.end());
    std::sort(first, items.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return dropped;
}
} // namespace

// Sample roots at one fixed resolution. Batching within each L0 tile keeps
// the terrain evaluation local even if two entries lie on opposite faces.
void Planet::placeScatter(const std::shared_ptr<const ScatterPatch>& supplied) {
    sourcePatch = patch = supplied;
    const bool filter = level != none || !lakes.empty() || clearing;
    if (!supplied || (!filter && !supplied->sampleSmall)) return;
    auto accepted = std::make_shared<ScatterPatch>();
    if (!filter) *accepted = *supplied;
    else {
        accepted->id = supplied->id;
        accepted->stream = supplied->stream;
        accepted->heightRevision = supplied->heightRevision;
        accepted->detailSpan = supplied->detailSpan;
        accepted->bareStream = supplied->bareStream;
        accepted->frozenStream = supplied->frozenStream;
        accepted->supplied = supplied->supplied;
        accepted->sampleSmall = supplied->sampleSmall;
        accepted->layered = supplied->layered;
        accepted->meadow = supplied->meadow;
        accepted->prototypeCount = supplied->prototypeCount;
        accepted->models = supplied->models;
        accepted->secondarySupplied = supplied->secondarySupplied;
    }
    if (filter && supplied->frozenStream && fullSea() && frozenSea()) {
        // Authored positions and streamed positions use the same ice datum.
        for (const auto& [home, items] : supplied->tiles) {
            const auto around = clear({int(home[0]), 0, home[1], home[2]});
            for (const auto& item : items) {
                if (around && around->holds(clearing->place(item.up * (datum + level)))) continue;
                accepted->tiles[home].push_back(item);
                ++accepted->accepted;
            }
        }
    } else if (filter && !fullSea()) {
        for (const auto& [home, items] : supplied->tiles) {
            const Tile tile{int(home[0]), 0, home[1], home[2]};
            const auto around = clear(tile);
            Sheet at(seed);
            for (const auto& item : items) at.add(Spot(item.up));
            const auto h = heightsOf(at, Regions(at, tile.cell(), forms.get()), tile.cell(), level, lakes);
            for (size_t i = 0; i < items.size(); ++i) {
                if (!(h.y[i] > h.shore[i])) continue;
                const auto& item = items[i];
                if (around && around->holds(clearing->place(item.up * (datum + h.y[i])))) continue;
                accepted->tiles[home].push_back(item);
                ++accepted->accepted;
            }
        }
    }
    // Ineligible roots must not use the bounded mesh slots. Keep the
    // original snapshot so changing clearings can restore any skipped ID.
    if (accepted->sampleSmall) {
        for (auto& tile : accepted->tiles) accepted->capacityDropped += limitSmall(tile.second, accepted->palette());
        accepted->accepted -= accepted->capacityDropped;
        if (accepted->layered) {
            accepted->secondaryAccepted = 0;
            for (const auto& [key, items] : accepted->tiles)
                for (const auto& item : items) accepted->secondaryAccepted += item.secondary;
        }
    }
    patch = std::move(accepted);
}

Planet Planet::withSurfaceSource(std::shared_ptr<SurfaceSource> provider) const {
    Planet out = *this;
    out.surfaceSource = std::move(provider);
    return out;
}

bool Planet::streamed(const Tile& home) const {
    if (!surfaceSource || !patch || patch->stream.empty() || home.level != 0) return false;
    if (fullSea() && !(patch->frozenStream && frozenSea())) return false;
    // Even a fully submerged or cleared authored tile owns its footprint.
    return !sourcePatch->tiles.count({home.face, home.x, home.z});
}

std::shared_ptr<const Planet::SurfaceRegion> Planet::surfaceRegion(const Tile& home, bool fetch, bool woodyOnly) const {
    if (!streamed(home)) return {};
    return surfaceSource->region(*this, home, fetch, woodyOnly);
}

bool Planet::prepareSurfaceRegion(SurfaceRegion& region, const Ground& ground,
                                  std::array<int,4> focus, int secondaryLimit, std::string* decisions) const {
    region.resolved.clear();
    region.firstId.clear();
    region.secondaryAccepted=0;
    if (!patch || patch->stream.empty() || ground.tile.level || region.items.size() > 32768 ||
        secondaryLimit < 0 || secondaryLimit > SurfaceRegion::secondaryCapacity) return false;
    // One byte per input, only during a diagnostic. Support, then clearing,
    // then the layer budget can remove a record before final acceptance.
    if (decisions) decisions->assign(region.items.size(), 'W');
    const auto& models = patch->palette();
    std::unordered_set<std::string_view> ids;
    ids.reserve(region.items.size());
    // Resolve against the L0 contact once, before thinning. Changing the
    // displayed level must not change eligibility or consume extra slots.
    struct Candidate { SurfaceRegion::Placement root; std::string_view id; bool local = false; };
    std::array<std::vector<Candidate>, 3> groups;
    const auto cleared = clear(ground.tile);
    for (const auto& item : region.items) {
        if (item.id.empty() || item.id.size() > 128 || !ids.insert(item.id).second ||
            !(item.x >= 0 && item.x < 128 && item.z >= 0 && item.z < 128 &&
              item.scale >= .01 && item.scale <= 2 && item.turn >= -360 && item.turn <= 360)) return false;
        const auto m = std::find_if(models.begin(), models.end(), [&](const auto& model) {
            return model.variant == item.variant && model.name == item.model;
        });
        if (m == models.end() || m->height * item.scale > ScatterPatch::maxHeightM ||
            (item.secondary && (!patch->layered || !m->small()))) return false;
        const auto hit = ground.contact(item.x, item.z);
        if (patch->frozenStream ? !(fullSea() && frozenSea() && hit.height == level) : hit.height <= level) continue;
        if (!lakes.empty()) {
            const int lake = lakeAt(unit(ground.origin + hit.point));
            if (lake >= 0 && hit.height <= lakes[lake].level) continue;
        }
        if (cleared && cleared->holds(clearing->place(direction(ground.tile.face, ground.tile.west()+item.x,
                                                           ground.tile.north()+item.z) * (datum + hit.height)))) {
            if (decisions) (*decisions)[&item-region.items.data()] = 'C';
            continue;
        }
        if (decisions) (*decisions)[&item-region.items.data()] = 'B';
        const size_t group = !m->small() ? 0 : item.secondary ? 2 : 1;
        groups[group].push_back({{uint32_t(m - models.begin()), uint32_t(scatterRank(item.id)), item.x, item.z,
                                  float(item.scale), float(item.turn), float(hit.height),
                                  uint32_t(&item-region.items.data())}, item.id});
    }
    const size_t limits[]{Land::mostTrees, Land::mostSmall, size_t(secondaryLimit)};
    for (size_t i = 0; i < groups.size(); ++i) {
        auto& group = groups[i];
        if (!limits[i]) continue;
        std::sort(group.begin(), group.end(), [](const auto& a, const auto& b) {
            return a.root.rank == b.root.rank ? a.id < b.id : a.root.rank < b.root.rank;
        });
        // A dense population of one small model can otherwise erase a
        // sparse neighbour. Protect rare shapes within a quarter of this
        // layer's slots. Keep rank order within both sets and the same cap.
        if (i && group.size() > limits[i]) {
            std::vector<size_t> frequency(models.size());
            size_t distinct = 0;
            for (const auto& candidate : group)
                if (++frequency[candidate.root.model] == 1) ++distinct;
            const size_t share = limits[i] / (4 * distinct);
            if (distinct > 1 && share)
                std::stable_partition(group.begin(), group.end(), [&](const auto& candidate) {
                    return frequency[candidate.root.model] <= share;
                });
            // Secondary detail competes across a full page. Prefer the
            // requested footprint while leaving a quarter for ordinary
            // selection. Keep the rare-model and ID ordering within each.
            if (i == 2 && focus[2] > focus[0] && focus[3] > focus[1]) {
                size_t left = (limits[i] * 3 + 3) / 4;
                for (auto& candidate : group) {
                    const auto& r = candidate.root;
                    if (r.x >= focus[0] && r.z >= focus[1] && r.x < focus[2] && r.z < focus[3]) {
                        candidate.local = true;
                        if (!--left) break;
                    }
                }
                std::stable_partition(group.begin(), group.end(), [](const auto& c) { return c.local; });
            }
        }
        for (size_t j = 0; j < std::min(group.size(), limits[i]); ++j) {
            if (region.resolved.empty()) region.firstId=group[j].id;
            if (i==2) ++region.secondaryAccepted;
            if (decisions) (*decisions)[group[j].root.sourceIndex] = 'A';
            region.resolved.push_back(group[j].root);
        }
    }
    return true;
}

std::array<double, 2> Planet::SurfaceRegion::sample(double x, double z) const {
    const double u = clip(x / 16 - .5, 0, 7), v = clip(z / 16 - .5, 0, 7);
    const int i = std::min(int(u), 6), j = std::min(int(v), 6);
    const auto channel = [&](int c) {
        const auto at = [&](int a, int b) { return rg8[2 * (8 * b + a) + c] / 255.; };
        return mix(mix(at(i, j), at(i+1, j), u-i), mix(at(i, j+1), at(i+1, j+1), u-i), v-j);
    };
    return {channel(0), channel(1)};
}

// Procedural trees come from tiles of level 0 and from ground with cells
// of 8 nominal meters, so that levels 0 to 2 find the same ones.
std::vector<Planet::Tree> Planet::trees(const Tile& tile, bool fetch, bool* missingLeaf, std::string* digest) const {
    constexpr double c = 8, size = 128;
    const int span = 1 << tile.level, n = 16 * span, wider = n + 3;
    if (patch) {
        std::vector<Tree> out;
        if (tile.level > 2 && patch->tiles.empty()) return out;
        for (int z = 0; z < span; ++z)
            for (int x = 0; x < span; ++x) {
                const auto home = patch->tiles.find({tile.face, tile.x * span + x, tile.z * span + z});
                if (home == patch->tiles.end()) {
                    if (!surfaceSource || tile.level > 2) continue;
                    const Tile child{tile.face, 0, tile.x * span + x, tile.z * span + z};
                    const auto region = surfaceRegion(child, fetch && tile.level < 2, tile.level != 0);
                    if (!region) {
                        if (missingLeaf && !tile.level) *missingLeaf = streamed(child);
                        continue;
                    }
                    if (digest && !tile.level) *digest = region->digest;
                    const auto around = clear(child);
                    for (const auto& root : region->resolved) {
                        // Bare streams already supply a reduced primary set at
                        // L1. Keep those silhouettes. Rooted undergrowth still
                        // uses nested 1/4 and 1/16 samples at L1 and L2.
                        if (tile.level && !(patch->bareStream && tile.level == 1) && patch->palette()[root.model].small() && (root.rank & (span * span - 1))) continue;
                        const double u = child.west() + root.x, v = child.north() + root.z;
                        if (around && around->holds(clearing->place(direction(tile.face, u, v) * (datum + root.height)))) continue;
                        out.push_back({root.model, u, v, root.scale, root.turn});
                    }
                    continue;
                }
                for (const auto& item : home->second) {
                    if (tile.level && !patch->layered && patch->palette()[item.model].small()) break;
                    out.push_back({item.model, item.x, item.z, item.scale, item.turn});
                }
            }
        return out;
    }
    const Tile coarse{tile.face, 2, 0, 0};
    Sheet at(seed, coarse, tile.x * n - 1, tile.z * n - 1, wider, false);
    const Regions regions(at, c, forms.get());
    const auto h = heightsOf(at, regions, c, level, lakes);
    std::vector<Vec> p(at.size()), slope(at.size());
    for (size_t k = 0; k < p.size(); ++k) p[k] = at.up[k] * (datum + h.y[k]);
    for (int j = 1; j <= n + 1; ++j)
        for (int i = 1; i <= n + 1; ++i) {
            const size_t k = size_t(j) * wider + i;
            slope[k] = slopeOf(cross(p[k + wider] - p[k - wider], p[k + 1] - p[k - 1]), at.up[k]);
        }
    Sheet middle(seed, coarse, tile.x * n, tile.z * n, n, true);
    const auto kind = coversOf(middle, regions, p.data(), h, wider, snow.get(), level == none ? 0 : level, bare).kind;
    std::vector<Tree> out;
    if (std::none_of(kind.begin(), kind.end(), forested)) return out;
    const Patches patches(seed, tile, 0);
    const auto around = clear(tile);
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
                const double y = mix(h.y);
                if (y < level) continue; // a steep bank
                const auto [s, variant] = pickTree(patch, siteOf(spot.up, y, mix(slope)), random);
                // Big trees keep others at a distance.
                bool& full = taken[variant][size_t(int(b * stretch.z / room(variant))) * rooms + size_t(int(a * stretch.x / room(variant)))];
                if (full) continue;
                full = true, --left;
                const Tree tree{uint32_t(firstOf[s] + variant), x, z, random.uniform(.88, 1.12), random.uniform(0, 360)};
                // Asked last, and at a height that all levels share, so nothing
                // changes for the others and all levels agree.
                if (!around || !around->holds(clearing->place(spot.up * (radius + mix(h.y))))) out.push_back(tree);
            }
        }
    return out;
}

std::vector<Planet::Plant> Planet::plants(const Ground& ground, bool fetch, bool* missingLeaf, std::string* digest) const {
    if (digest) digest->clear();
    if (missingLeaf) *missingLeaf = false;
    const Tile& tile = ground.tile;
    std::vector<Plant> out;
    if (fullSea() && !(patch && patch->frozenStream && frozenSea())) return out;
    if (tile.level > (patch && patch->meadow ? ScatterPatch::fieldLevel : 2)) return out;
    const double west = tile.west(), north = tile.north(), size = tile.size();
    const auto add = [&](uint32_t model, double x, double z, double scale, double turn) {
        Vec p;
        double embed = .1;
        if (patch) {
            const auto hit = ground.contact(x - west, z - north);
            if (patch->frozenStream ? hit.height != level : level != none && hit.height <= level) return;
            p = hit.point;
            // Small meshes already extend below the root. A second trunk
            // allowance here cuts off much of a short blade.
            embed = patch->palette()[model].small() ? 0. : .1 * std::min(1., scale);
        } else p = ground.at(x - west, z - north);
        const Vec up = unit(p + ground.origin);
        out.push_back({model, small3(p - up * embed), small3(up), float(scale), float(turn)});
    };
    for (const auto& t : trees(tile, fetch, missingLeaf, digest)) add(t.model, t.x, t.z, t.scale, t.turn);
    if (tile.level || patch) return out;
    const auto around = clear(tile);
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
        const double turn = random.uniform(0, 360);
        if (!around || !around->holds(clearing->place(ground.at(a, b) + ground.origin))) add(model, west + a, north + b, scale, turn);
    }
    return out;
}

std::vector<Land::Gaussian> Planet::forest(const Ground& ground, bool fetch) const {
    const Tile& tile = ground.tile;
    std::vector<Land::Gaussian> out;
    if (fullSea() || (patch && tile.level > 2)) return out;
    // `low` is the shape across, a sum over a a^T, and up^2 is added to it.
    const auto add = [&](const Vec& at, const Vec& up, double tall, const std::array<double, 6>& low, double area, int color) {
        const std::array<double, 6> up2{up[0] * up[0], up[0] * up[1], up[0] * up[2], up[1] * up[1], up[1] * up[2], up[2] * up[2]};
        Land::Gaussian g{{float(at[0]), float(at[1]), float(at[2])}, {}, float(area), float(color + 1)};
        for (int k = 0; k < 6; ++k) g.shape[k] = float(low[k] + tall * up2[k]);
        out.push_back(g);
    };
    const double c = tile.cell(), west = tile.west(), north = tile.north();
    if (tile.level <= 2) {
        const auto& models = patch ? patch->palette() : Land::models();
        for (const auto& t : trees(tile, fetch)) {
            const auto& m = models[t.model];
            if (m.leaves <= 0) continue;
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
    auto cut = ground.cut.begin();
    const int samples = c > 32 ? 4 : 1; // wide stands hold many patches
    Random random{tupleHash({seed, tile.face, tile.level, tile.x, tile.z, 9})};
    for (int j = 0; j < cells; ++j)
        for (int i = 0; i < cells; ++i) {
            if (!forested(ground.cover[size_t(j) * cells + i])) continue;
            const double x = (i + random.uniform(.08, .92)) * c, z = (j + random.uniform(.08, .92)) * c, y = ground.heightAt(x, z);
            if (y < level) continue; // a wide cell can lie on both sides of a shore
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
            const auto stand = [&, sum = sum, high = high, color = color](double x, double z, double along, double across, double share) {
                std::array<double, 6> low;
                for (int k = 0, u = 0; u < 3; ++u)
                    for (int v = u; v < 3; ++v) low[k++] = .46 * .46 * (along * (e[u] * e[v]) + across * (f[u] * f[v]));
                add(ground.at(x, z) + spot.up * (.52 * high), spot.up, .24 * .24 * high * high, low, sum / samples * area * share, color);
            };
            while (cut != ground.cut.end() && cut->first < j * cells + i) ++cut;
            const auto left = cut != ground.cut.end() && cut->first == j * cells + i ? cut->second : Remains();
            if (left.whole) stand(x, z, 1, 1, 1);
            // A whole cell has a spread of 1/12, and stands reach a little further.
            for (int k = 0; k < left.count; ++k) {
                const auto& p = left.part[k];
                stand((i + p.s) * c, (j + p.t) * c, 12 * p.ss, 12 * p.tt, p.share);
            }
        }
    return out;
}

} // namespace parametric
